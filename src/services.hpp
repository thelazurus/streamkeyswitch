#pragma once

#include <QStringList>

// Names of every built-in OBS streaming service (rtmp_common), including the
// ones hidden behind "Show all services" in Settings → Stream.
const QStringList &knownServiceNames();

// True if `name` is "Custom"/empty or a service OBS knows about.
bool isKnownService(const QString &name);
