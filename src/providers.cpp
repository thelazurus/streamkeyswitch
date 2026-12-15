#include "providers.hpp"

#include <obs-module.h>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <chrono>

namespace {

QString firstString(const QJsonObject &obj, std::initializer_list<const char *> names)
{
	for (const char *n : names) {
		auto it = obj.find(QLatin1String(n));
		if (it != obj.end() && it->isString())
			return it->toString();
	}
	return {};
}

// ---------------------------------------------------------------------------

class ManualProvider : public KeyProvider {
public:
	explicit ManualProvider(StreamKeyList list) : list(std::move(list)) {}
	void fetch(FetchCallback cb) override { cb(true, list, {}); }

private:
	StreamKeyList list;
};

// ---------------------------------------------------------------------------

class JsonFileProvider : public KeyProvider {
public:
	explicit JsonFileProvider(QString path) : path(std::move(path)) {}

	void fetch(FetchCallback cb) override
	{
		if (path.isEmpty()) {
			cb(false, {}, QString::fromUtf8(obs_module_text("Error.NoFile")));
			return;
		}
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			cb(false, {}, QString::fromUtf8(obs_module_text("Error.OpenFile")).arg(file.errorString()));
			return;
		}
		StreamKeyList list;
		QString error;
		bool ok = parseProviderJson(file.readAll(), list, error);
		cb(ok, std::move(list), error);
	}

private:
	QString path;
};

// ---------------------------------------------------------------------------

class HttpProvider : public KeyProvider {
public:
	HttpProvider(const PluginSettings &s, QObject *parent)
		: url(QString::fromStdString(s.httpUrl)),
		  headerName(QString::fromStdString(s.httpHeaderName).trimmed()),
		  headerValue(QString::fromStdString(s.httpHeaderValue)),
		  timeoutMs(std::max(1, s.httpTimeoutSec) * 1000),
		  nam(new QNetworkAccessManager(parent))
	{
	}

	~HttpProvider() override
	{
		if (nam)
			nam->deleteLater();
	}

	void fetch(FetchCallback cb) override
	{
		QUrl qurl(url, QUrl::StrictMode);
		if (url.isEmpty() || !qurl.isValid() || (qurl.scheme() != "https" && qurl.scheme() != "http")) {
			cb(false, {}, QString::fromUtf8(obs_module_text("Error.BadUrl")));
			return;
		}
		if (qurl.scheme() == "http")
			blog(LOG_WARNING, "[streamkeyswitch] fetching stream keys over plain HTTP; "
					  "keys and credentials are sent unencrypted");

		QNetworkRequest req(qurl);
		req.setRawHeader("Accept", "application/json");
		req.setRawHeader("User-Agent", "obs-streamkeyswitch/" PLUGIN_VERSION);
		if (!headerName.isEmpty() && !headerValue.isEmpty())
			req.setRawHeader(headerName.toUtf8(), headerValue.toUtf8());
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
		req.setTransferTimeout(std::chrono::milliseconds(timeoutMs));
#else
		req.setTransferTimeout(timeoutMs);
#endif
		// Never forward the auth header to another host on redirect.
		req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);

		QNetworkReply *reply = nam->get(req);
		QObject::connect(reply, &QNetworkReply::finished, reply, [reply, cb]() {
			reply->deleteLater();
			int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
			if (reply->error() != QNetworkReply::NoError) {
				QString msg = reply->errorString();
				if (status)
					msg = QString("HTTP %1: %2").arg(status).arg(msg);
				cb(false, {}, msg);
				return;
			}
			StreamKeyList list;
			QString error;
			bool ok = parseProviderJson(reply->readAll(), list, error);
			cb(ok, std::move(list), error);
		});
	}

private:
	QString url;
	QString headerName;
	QString headerValue;
	int timeoutMs;
	QPointer<QNetworkAccessManager> nam;
};

} // namespace

bool parseProviderJson(const QByteArray &json, StreamKeyList &out, QString &error, int *skipped)
{
	if (skipped)
		*skipped = 0;
	auto skip = [skipped]() {
		if (skipped)
			(*skipped)++;
	};

	QJsonParseError perr;
	QJsonDocument doc = QJsonDocument::fromJson(json, &perr);
	if (perr.error != QJsonParseError::NoError) {
		error = QString::fromUtf8(obs_module_text("Error.InvalidJson")).arg(perr.errorString());
		return false;
	}

	QJsonArray array;
	bool found = false;
	if (doc.isArray()) {
		array = doc.array();
		found = true;
	} else if (doc.isObject()) {
		QJsonObject root = doc.object();
		for (const char *k : {"keys", "entries", "destinations"}) {
			if (root.value(QLatin1String(k)).isArray()) {
				array = root.value(QLatin1String(k)).toArray();
				found = true;
				break;
			}
		}
	}
	if (!found) {
		error = QString::fromUtf8(obs_module_text("Error.NoEntries"));
		return false;
	}

	out.clear();
	QSet<QString> seenIds;
	int index = 0;
	for (const QJsonValue v : array) { // by value: QJsonArray yields temporaries
		index++;
		if (!v.isObject()) {
			skip();
			continue;
		}
		QJsonObject o = v.toObject();

		StreamKeyEntry e;
		QString key = firstString(o, {"key", "stream_key", "streamKey"});

		QString name = firstString(o, {"name", "label", "title"});
		if (name.isEmpty())
			name = QString("Key %1").arg(index);

		QString id = firstString(o, {"id"});
		if (id.isEmpty())
			id = name;
		// Make ids unique so hotkeys/selection stay unambiguous.
		QString uniqueId = id;
		for (int n = 2; seenIds.contains(uniqueId); n++)
			uniqueId = QString("%1#%2").arg(id).arg(n);
		seenIds.insert(uniqueId);

		e.id = uniqueId.toStdString();
		e.name = name.toStdString();
		e.key = key.toStdString();
		e.server = firstString(o, {"server", "url", "rtmp_url"}).toStdString();
		e.service = firstString(o, {"service"}).toStdString();
		e.useAuth = o.value("use_auth").toBool(false);
		e.username = firstString(o, {"username"}).toStdString();
		e.password = firstString(o, {"password"}).toStdString();

		// Custom destinations need a server URL; an entry without a key is
		// useless (except SRT/RIST).
		if ((e.isCustom() && e.server.empty()) || (e.key.empty() && !e.keyOptional())) {
			skip();
			continue;
		}

		out.push_back(std::move(e));
	}
	return true;
}

QByteArray writeProviderJson(const StreamKeyList &entries)
{
	QJsonArray array;
	for (const auto &e : entries) {
		QJsonObject o;
		o.insert("id", QString::fromStdString(e.id));
		o.insert("name", QString::fromStdString(e.name));
		if (!e.service.empty())
			o.insert("service", QString::fromStdString(e.service));
		if (!e.server.empty())
			o.insert("server", QString::fromStdString(e.server));
		o.insert("key", QString::fromStdString(e.key));
		if (e.useAuth)
			o.insert("use_auth", true);
		if (!e.username.empty())
			o.insert("username", QString::fromStdString(e.username));
		if (!e.password.empty())
			o.insert("password", QString::fromStdString(e.password));
		array.append(o);
	}
	QJsonObject root;
	root.insert("keys", array);
	return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

std::unique_ptr<KeyProvider> createProvider(const PluginSettings &settings, QObject *parent)
{
	switch (settings.provider) {
	case ProviderType::JsonFile:
		return std::make_unique<JsonFileProvider>(QString::fromStdString(settings.jsonFilePath));
	case ProviderType::Http:
		return std::make_unique<HttpProvider>(settings, parent);
	case ProviderType::Manual:
	default:
		return std::make_unique<ManualProvider>(settings.manualEntries);
	}
}
