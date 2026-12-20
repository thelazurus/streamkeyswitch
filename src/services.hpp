#pragma once

#include <QStringList>

// Names of every built-in OBS streaming service (rtmp_common), including the
// ones hidden behind "Show all services" in Settings → Stream.
const QStringList &knownServiceNames();

// True if `name` is "Custom"/empty or a service OBS knows about.
bool isKnownService(const QString &name);

// The server OBS should use for built-in `service`, given the entry's server
// field. Empty or "auto" gives the service's default (the first entry in OBS's
// own server list, which is "auto" only for services that support it); a
// server's display name gives its URL; anything else is returned unchanged.
QString resolveServiceServer(const QString &service, const QString &server);
