// Unit tests for stream key providers: JSON parsing, the JSON-file provider
// and the HTTP provider (against an in-process scripted HTTP server).

// Qt headers first: QtTest pulls in compiler intrinsics that clash with
// libobs's SIMDe shims if those are included earlier.
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include "providers.hpp"

#include <obs-module.h>

// The plugin gets this from OBS_MODULE_USE_DEFAULT_LOCALE. Tests return the
// key plus a "%1" placeholder, like the real strings that take an argument.
extern "C" const char *obs_module_text(const char *lookup)
{
	static QHash<QByteArray, QByteArray> texts;
	QByteArray &t = texts[lookup];
	if (t.isEmpty())
		t = QByteArray(lookup) + ": %1";
	return t.constData();
}

namespace {

// Test JSON is written with single quotes to keep it readable (and moc-safe).
QByteArray J(const char *singleQuoted)
{
	return QByteArray(singleQuoted).replace('\'', '"');
}

struct Response {
	int status = 200;
	QByteArray body;
	QByteArray extraHeaders;
	bool hang = false; // accept the request but never answer
};

// Minimal HTTP/1.1 server: one canned response per path, records requests.
class FakeServer : public QObject {
public:
	QHash<QString, Response> routes;
	QList<QByteArray> requests; // raw request heads

	FakeServer()
	{
		server.listen(QHostAddress::LocalHost, 0);
		QObject::connect(&server, &QTcpServer::newConnection, this, [this]() {
			while (QTcpSocket *sock = server.nextPendingConnection()) {
				QObject::connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { handle(sock); });
				QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
			}
		});
	}

	quint16 port() const { return server.serverPort(); }
	QString url(const QString &path) const { return QString("http://127.0.0.1:%1%2").arg(port()).arg(path); }

private:
	void handle(QTcpSocket *sock)
	{
		QByteArray &buf = buffers[sock];
		buf += sock->readAll();
		qsizetype end = buf.indexOf("\r\n\r\n");
		if (end < 0)
			return;
		QByteArray head = buf.left(end);
		buf.clear();
		requests << head;

		QByteArray path = head.split(' ').value(1);
		auto it = routes.find(QString::fromLatin1(path));
		Response r = it != routes.end() ? *it : Response{404, "not found", {}, false};
		if (r.hang)
			return;

		QByteArray out = "HTTP/1.1 " + QByteArray::number(r.status) + " X\r\n";
		out += "Content-Type: application/json\r\n";
		out += r.extraHeaders;
		out += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\n";
		out += "Connection: close\r\n\r\n";
		out += r.body;
		sock->write(out);
		sock->disconnectFromHost();
	}

	QTcpServer server;
	QHash<QTcpSocket *, QByteArray> buffers;
};

struct FetchResult {
	bool done = false;
	bool ok = false;
	StreamKeyList entries;
	QString error;
	qint64 elapsedMs = 0;
};

FetchResult runFetch(KeyProvider &provider, int waitMs = 10000)
{
	FetchResult res;
	QEventLoop loop;
	QElapsedTimer timer;
	timer.start();
	provider.fetch([&](bool ok, StreamKeyList entries, QString error) {
		res.done = true;
		res.ok = ok;
		res.entries = std::move(entries);
		res.error = error;
		res.elapsedMs = timer.elapsed();
		loop.quit();
	});
	if (!res.done) {
		QTimer::singleShot(waitMs, &loop, &QEventLoop::quit);
		loop.exec();
	}
	return res;
}

PluginSettings httpSettings(const QString &url)
{
	PluginSettings s;
	s.provider = ProviderType::Http;
	s.httpUrl = url.toStdString();
	s.httpHeaderName = "Authorization";
	s.httpHeaderValue = "Bearer secret-token";
	s.httpTimeoutSec = 2;
	return s;
}

const QByteArray GOOD_JSON = J("{'keys':[{'name':'A','server':'rtmp://a/live','key':'k1'}]}");

} // namespace

class TestProviders : public QObject {
	Q_OBJECT

private slots:
	// ---- parser ---------------------------------------------------------

	void acceptedShapes_data()
	{
		QTest::addColumn<QByteArray>("json");
		const QByteArray e = J("{'name':'A','server':'rtmp://a/live','key':'k'}");
		QTest::newRow("array") << "[" + e + "]";
		QTest::newRow("keys") << J("{'keys':[") + e + "]}";
		QTest::newRow("entries") << J("{'entries':[") + e + "]}";
		QTest::newRow("destinations") << J("{'destinations':[") + e + "]}";
	}
	void acceptedShapes()
	{
		QFETCH(QByteArray, json);
		StreamKeyList out;
		QString err;
		QVERIFY2(parseProviderJson(json, out, err), qPrintable(err));
		QCOMPARE(out.size(), size_t(1));
		QCOMPARE(out[0].key, std::string("k"));
	}

	// ---- export -----------------------------------------------------------

	void exportRoundTrips()
	{
		StreamKeyList in(4);
		in[0].id = "twitch";
		in[0].name = "Twitch “main” ✓";
		in[0].service = "Twitch";
		in[0].server = "auto";
		in[0].key = "live_123";
		in[1].id = "custom";
		in[1].name = "Custom";
		in[1].service = "Custom";
		in[1].server = "rtmp://example.com/live";
		in[1].key = "abc";
		in[1].useAuth = true;
		in[1].username = "user";
		in[1].password = "p\"w";
		in[2].id = "srt";
		in[2].name = "SRT";
		in[2].server = "srt://example.com:9000";
		in[2].password = "passphrase123";
		in[3].id = "custom#2"; // de-duplicated ids survive as-is
		in[3].name = "Custom";
		in[3].server = "rtmps://example.com/app";
		in[3].key = "def";

		StreamKeyList out;
		QString err;
		QVERIFY2(parseProviderJson(writeProviderJson(in), out, err), qPrintable(err));
		QCOMPARE(out.size(), in.size());
		for (size_t i = 0; i < in.size(); i++) {
			QCOMPARE(out[i].id, in[i].id);
			QCOMPARE(out[i].name, in[i].name);
			QCOMPARE(out[i].service, in[i].service);
			QCOMPARE(out[i].server, in[i].server);
			QCOMPARE(out[i].key, in[i].key);
			QCOMPARE(out[i].useAuth, in[i].useAuth);
			QCOMPARE(out[i].username, in[i].username);
			QCOMPARE(out[i].password, in[i].password);
		}
	}

	void skippedCount()
	{
		StreamKeyList out;
		QString err;
		int skipped = -1;
		// usable, no key, custom without server, not an object, SRT without key (usable)
		QVERIFY(parseProviderJson(J("[{'name':'A','server':'rtmp://a/live','key':'k'},"
					    "{'name':'B','server':'rtmp://b/live'},"
					    "{'name':'C','key':'k'},"
					    "42,"
					    "{'name':'D','server':'srt://d:9000'}]"),
					  out, err, &skipped));
		QCOMPARE(out.size(), size_t(2));
		QCOMPARE(skipped, 3);
		QVERIFY(parseProviderJson("[]", out, err, &skipped));
		QCOMPARE(skipped, 0);
	}

	void exportShape()
	{
		StreamKeyList in(1);
		in[0].id = "a";
		in[0].name = "A";
		in[0].server = "rtmp://a/live";
		in[0].key = "k";
		QJsonDocument doc = QJsonDocument::fromJson(writeProviderJson(in));
		QVERIFY(doc.isObject());
		QJsonObject o = doc.object().value("keys").toArray().at(0).toObject();
		// Defaults and empty fields are left out to keep the file readable.
		QCOMPARE(o.keys(), QStringList({"id", "key", "name", "server"}));
		QVERIFY(writeProviderJson({}).contains("\"keys\": ["));
	}

	void emptyListIsValid()
	{
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(J("{'keys':[]}"), out, err));
		QVERIFY(out.empty());
		QVERIFY(parseProviderJson("[]", out, err));
	}

	void rejectsBadInput_data()
	{
		QTest::addColumn<QByteArray>("json");
		QTest::newRow("malformed") << QByteArray("{\"keys\": [");
		QTest::newRow("empty body") << QByteArray("");
		QTest::newRow("html") << QByteArray("<html>login</html>");
		QTest::newRow("object without list") << QByteArray(J("{'data':{}}"));
		QTest::newRow("keys not array") << QByteArray(J("{'keys':'nope'}"));
		QTest::newRow("scalar") << QByteArray("42");
	}
	void rejectsBadInput()
	{
		QFETCH(QByteArray, json);
		StreamKeyList out;
		QString err;
		QVERIFY(!parseProviderJson(json, out, err));
		QVERIFY(!err.isEmpty());
	}

	void fieldsAndAliases()
	{
		const QByteArray json = J(
			"[\n"
			"			{'label':'L','url':'rtmp://u/live','stream_key':'s1'},\n"
			"			{'title':'T','rtmp_url':'rtmps://r/app','streamKey':'s2','use_auth':true,'username':'u','password':'p'},\n"
			"			{'name':'Twitch','service':'Twitch','key':'s3'},\n"
			"			{'name':'Explicit custom','service':'Custom','server':'srt://h:9000','key':'s4'}\n"
			"		]");
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(out.size(), size_t(4));
		QCOMPARE(out[0].name, std::string("L"));
		QCOMPARE(out[0].server, std::string("rtmp://u/live"));
		QCOMPARE(out[0].key, std::string("s1"));
		QVERIFY(out[0].isCustom());
		QCOMPARE(out[1].name, std::string("T"));
		QCOMPARE(out[1].server, std::string("rtmps://r/app"));
		QVERIFY(out[1].useAuth);
		QCOMPARE(out[1].username, std::string("u"));
		QCOMPARE(out[1].password, std::string("p"));
		QVERIFY(!out[2].isCustom());
		QCOMPARE(out[2].service, std::string("Twitch"));
		QVERIFY(out[2].server.empty()); // applied as "auto"
		QVERIFY(out[3].isCustom());
	}

	void skipsUnusableEntries()
	{
		const QByteArray json = J("[\n"
					  "			{'name':'no key','server':'rtmp://a'},\n"
					  "			{'name':'empty key','server':'rtmp://a','key':''},\n"
					  "			{'name':'numeric key','server':'rtmp://a','key':123},\n"
					  "			{'name':'custom without server','key':'k'},\n"
					  "			'not an object',\n"
					  "			null,\n"
					  "			{'name':'ok','server':'rtmp://a','key':'k'}\n"
					  "		]");
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(out.size(), size_t(1));
		QCOMPARE(out[0].name, std::string("ok"));
	}

	void srtAndRistKeyOptional()
	{
		const QByteArray json = J("["
					  "{'name':'srt','server':'srt://h:9000?streamid=x'},"
					  "{'name':'rist','server':'rist://h:8000','key':''},"
					  "{'name':'rtmp no key','server':'rtmp://h/live'},"
					  "{'name':'twitch no key','service':'Twitch'}"
					  "]");
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(out.size(), size_t(2));
		QCOMPARE(out[0].name, std::string("srt"));
		QVERIFY(out[0].key.empty());
		QCOMPARE(out[1].name, std::string("rist"));
	}

	void defaultNamesAndUniqueIds()
	{
		const QByteArray json =
			J("[\n"
			  "			{'server':'rtmp://a','key':'k1'},\n"
			  "			{'name':'Dup','server':'rtmp://a','key':'k2'},\n"
			  "			{'name':'Dup','server':'rtmp://a','key':'k3'},\n"
			  "			{'name':'Dup','server':'rtmp://a','key':'k4'},\n"
			  "			{'id':'main','name':'X','server':'rtmp://a','key':'k5'},\n"
			  "			{'id':'main','name':'Y','server':'rtmp://a','key':'k6'}\n"
			  "		]");
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(out.size(), size_t(6));
		QCOMPARE(out[0].name, std::string("Key 1"));
		QCOMPARE(out[1].id, std::string("Dup"));
		QCOMPARE(out[2].id, std::string("Dup#2"));
		QCOMPARE(out[3].id, std::string("Dup#3"));
		QCOMPARE(out[4].id, std::string("main"));
		QCOMPARE(out[5].id, std::string("main#2"));
	}

	void unicodeNames()
	{
		const QByteArray json = J("[{'name':'Ünïcødé 配信 🎮','server':'rtmp://a','key':'k'}]");
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(QString::fromStdString(out[0].name), QString::fromUtf8("Ünïcødé 配信 🎮"));
	}

	void largeList()
	{
		QByteArray json = "[";
		for (int i = 0; i < 5000; i++)
			json += QString::fromUtf8(J("%1{'name':'N%2','server':'rtmp://a','key':'k%2'}"))
					.arg(i ? "," : "")
					.arg(i)
					.toUtf8();
		json += "]";
		StreamKeyList out;
		QString err;
		QVERIFY(parseProviderJson(json, out, err));
		QCOMPARE(out.size(), size_t(5000));
	}

	// ---- manual / JSON file providers -------------------------------------

	void manualProvider()
	{
		PluginSettings s;
		StreamKeyEntry e;
		e.id = "x";
		e.name = "X";
		e.server = "rtmp://a";
		e.key = "k";
		s.manualEntries = {e};
		QObject parent;
		auto p = createProvider(s, &parent);
		FetchResult r = runFetch(*p);
		QVERIFY(r.ok);
		QCOMPARE(r.entries.size(), size_t(1));
	}

	void jsonFileProvider()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath("keys.json");
		QObject parent;
		PluginSettings s;
		s.provider = ProviderType::JsonFile;

		s.jsonFilePath = "";
		FetchResult r = runFetch(*createProvider(s, &parent));
		QVERIFY(!r.ok);
		QVERIFY(r.error.startsWith("Error.NoFile"));

		s.jsonFilePath = path.toStdString();
		r = runFetch(*createProvider(s, &parent));
		QVERIFY(!r.ok); // missing file
		QVERIFY(r.error.startsWith("Error.OpenFile"));

		QFile f(path);
		QVERIFY(f.open(QIODevice::WriteOnly));
		f.write(GOOD_JSON);
		f.close();
		r = runFetch(*createProvider(s, &parent));
		QVERIFY2(r.ok, qPrintable(r.error));
		QCOMPARE(r.entries.size(), size_t(1));

		// Re-read on every fetch.
		auto provider = createProvider(s, &parent);
		QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
		f.write("[]");
		f.close();
		r = runFetch(*provider);
		QVERIFY(r.ok);
		QVERIFY(r.entries.empty());
	}

	// ---- HTTP provider ----------------------------------------------------

	void httpSuccessSendsHeaders()
	{
		FakeServer srv;
		srv.routes["/keys"] = {200, GOOD_JSON, {}, false};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/keys")), &parent));
		QVERIFY2(r.ok, qPrintable(r.error));
		QCOMPARE(r.entries.size(), size_t(1));
		QCOMPARE(srv.requests.size(), 1);
		const QByteArray head = srv.requests[0];
		QVERIFY(head.contains("Authorization: Bearer secret-token"));
		QVERIFY(head.contains("User-Agent: obs-streamkeyswitch/"));
		QVERIFY(head.contains("Accept: application/json"));
	}

	void httpCustomHeaderName()
	{
		FakeServer srv;
		srv.routes["/keys"] = {200, GOOD_JSON, {}, false};
		PluginSettings s = httpSettings(srv.url("/keys"));
		s.httpHeaderName = "X-Api-Key";
		s.httpHeaderValue = "abc";
		QObject parent;
		QVERIFY(runFetch(*createProvider(s, &parent)).ok);
		QVERIFY(srv.requests[0].contains("X-Api-Key: abc"));
		QVERIFY(!srv.requests[0].contains("Authorization"));
	}

	void httpNoHeaderWhenValueEmpty()
	{
		FakeServer srv;
		srv.routes["/keys"] = {200, GOOD_JSON, {}, false};
		PluginSettings s = httpSettings(srv.url("/keys"));
		s.httpHeaderValue = "";
		QObject parent;
		QVERIFY(runFetch(*createProvider(s, &parent)).ok);
		QVERIFY(!srv.requests[0].contains("Authorization"));
	}

	void httpErrorStatus_data()
	{
		QTest::addColumn<int>("status");
		QTest::newRow("401") << 401;
		QTest::newRow("403") << 403;
		QTest::newRow("404") << 404;
		QTest::newRow("500") << 500;
		QTest::newRow("503") << 503;
	}
	void httpErrorStatus()
	{
		QFETCH(int, status);
		FakeServer srv;
		srv.routes["/keys"] = {status, J("{'error':'nope'}"), {}, false};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/keys")), &parent));
		QVERIFY(r.done);
		QVERIFY(!r.ok);
		QVERIFY2(r.error.contains(QString::number(status)), qPrintable(r.error));
	}

	void httpMalformedBody()
	{
		FakeServer srv;
		srv.routes["/keys"] = {200, "<html>Please log in</html>", {}, false};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/keys")), &parent));
		QVERIFY(!r.ok);
		QVERIFY(r.error.startsWith("Error.InvalidJson"));
	}

	void httpTimeout()
	{
		FakeServer srv;
		srv.routes["/keys"] = {200, {}, {}, true};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/keys")), &parent), 10000);
		QVERIFY2(r.done, "callback never fired");
		QVERIFY(!r.ok);
		QVERIFY2(r.elapsedMs >= 1500 && r.elapsedMs < 6000, qPrintable(QString::number(r.elapsedMs)));
	}

	void httpConnectionRefused()
	{
		quint16 port;
		{
			QTcpServer tmp;
			tmp.listen(QHostAddress::LocalHost, 0);
			port = tmp.serverPort();
		}
		QObject parent;
		FetchResult r =
			runFetch(*createProvider(httpSettings(QString("http://127.0.0.1:%1/keys").arg(port)), &parent));
		QVERIFY(r.done);
		QVERIFY(!r.ok);
		QVERIFY(!r.error.isEmpty());
	}

	void httpSameOriginRedirectFollowed()
	{
		FakeServer srv;
		srv.routes["/old"] = {302, {}, "Location: /keys\r\n", false};
		srv.routes["/keys"] = {200, GOOD_JSON, {}, false};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/old")), &parent));
		QVERIFY2(r.ok, qPrintable(r.error));
		QCOMPARE(srv.requests.size(), 2);
		QVERIFY(srv.requests[1].contains("Authorization: Bearer secret-token"));
	}

	void httpCrossOriginRedirectNotFollowed()
	{
		FakeServer evil;
		evil.routes["/steal"] = {200, GOOD_JSON, {}, false};
		FakeServer srv;
		srv.routes["/keys"] = {302, {}, "Location: " + evil.url("/steal").toUtf8() + "\r\n", false};
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(srv.url("/keys")), &parent));
		QVERIFY(r.done);
		QVERIFY(!r.ok);
		QCOMPARE(evil.requests.size(), 0); // token never reaches the other origin
	}

	void httpRejectsBadUrls_data()
	{
		QTest::addColumn<QString>("url");
		QTest::newRow("empty") << "";
		QTest::newRow("ftp") << "ftp://example.com/keys.json";
		QTest::newRow("file") << "file:///etc/passwd";
		QTest::newRow("no scheme") << "example.com/keys";
		QTest::newRow("garbage") << "http://exa mple.com/";
	}
	void httpRejectsBadUrls()
	{
		QFETCH(QString, url);
		QObject parent;
		FetchResult r = runFetch(*createProvider(httpSettings(url), &parent));
		QVERIFY(r.done);
		QVERIFY(!r.ok);
		QVERIFY(r.error.startsWith("Error.BadUrl"));
	}

	void httpProviderDestroyedMidFetch()
	{
		// Reconfiguring while a fetch is in flight must not crash.
		FakeServer srv;
		srv.routes["/keys"] = {200, {}, {}, true};
		QObject parent;
		bool called = false;
		{
			auto p = createProvider(httpSettings(srv.url("/keys")), &parent);
			p->fetch([&](bool, StreamKeyList, QString) { called = true; });
			QTest::qWait(200);
		}
		QTest::qWait(3000);
		Q_UNUSED(called); // either outcome is fine; we only require no crash
	}
};

QTEST_MAIN(TestProviders)
#include "test-providers.moc"
