#pragma once

#include "plugin-state.hpp"

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class QNetworkAccessManager;

using FetchCallback = std::function<void(bool ok, StreamKeyList entries, QString error)>;

// A source of stream keys. fetch() may complete synchronously or
// asynchronously, but always invokes the callback on the UI thread.
class KeyProvider {
public:
	virtual ~KeyProvider() = default;
	virtual void fetch(FetchCallback cb) = 0;
};

// Builds the provider described by the given settings. `parent` owns any Qt
// objects (e.g. the network manager) the provider needs.
std::unique_ptr<KeyProvider> createProvider(const PluginSettings &settings, QObject *parent);

// Parses the provider JSON format. Accepted shapes:
//   [ {entry}, ... ]
//   { "keys": [ {entry}, ... ] }      ("entries" / "destinations" also accepted)
// Entry fields: name, key, server, service, id, use_auth, username, password
// (aliases: label, stream_key/streamKey, url/rtmp_url).
// `skipped`, if given, receives the number of unusable entries that were left out.
bool parseProviderJson(const QByteArray &json, StreamKeyList &out, QString &error, int *skipped = nullptr);

// Serializes entries in the format parseProviderJson reads ({"keys": [...]}).
QByteArray writeProviderJson(const StreamKeyList &entries);
