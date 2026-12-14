#pragma once

#include "stream-key-entry.hpp"

#include <obs-frontend-api.h>

#include <QObject>
#include <QString>


class QWidget;

// Applies stream key entries to OBS's streaming service, handling the case
// where a stream is already live. Lives on the UI thread.
class Switcher : public QObject {
	Q_OBJECT

public:
	static Switcher &get();

	// Switch to `entry`. Refused while streaming: keys are only ever changed
	// when OBS is not live. `dialogParent` is used for confirmation prompts.
	void requestSwitch(const StreamKeyEntry &entry, QWidget *dialogParent);

	// Id of the entry matching OBS's current streaming service, or "".
	std::string currentEntryId() const;

	// True while a stream is starting, live, or stopping.
	bool isLive() const;

	void handleFrontendEvent(enum obs_frontend_event event);

signals:
	void statusMessage(const QString &message, bool isError);
	void activeEntryChanged();
	void liveStateChanged(bool live);

private:
	Switcher() = default;

	bool applyNow(const StreamKeyEntry &entry, QString &error);

	bool streamBusy = false;
};
