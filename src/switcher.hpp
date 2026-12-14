#pragma once

#include "stream-key-entry.hpp"

#include <obs-frontend-api.h>

#include <QObject>
#include <QString>

#include <optional>

class QWidget;

// Applies stream key entries to OBS's streaming service, handling the case
// where a stream is already live. Lives on the UI thread.
class Switcher : public QObject {
	Q_OBJECT

public:
	static Switcher &get();

	// Switch to `entry`. If OBS is live, behaves according to the
	// "when live" setting. `dialogParent` is used for confirmation prompts.
	void requestSwitch(const StreamKeyEntry &entry, QWidget *dialogParent);

	// Id of the entry matching OBS's current streaming service, or "".
	std::string currentEntryId() const;

	bool restartPending() const { return pending.has_value(); }

	void handleFrontendEvent(enum obs_frontend_event event);

signals:
	void statusMessage(const QString &message, bool isError);
	void activeEntryChanged();

private:
	Switcher() = default;

	bool applyNow(const StreamKeyEntry &entry, QString &error);

	std::optional<StreamKeyEntry> pending;
	QString restartedName; // set between auto-stop and the stream coming back
};
