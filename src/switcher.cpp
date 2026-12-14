#include "switcher.hpp"
#include "plugin-state.hpp"

#include <obs-module.h>
#include <obs.hpp>

#include <QMessageBox>
#include <QTimer>
#include <QWidget>

namespace {

QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

std::string serviceString(obs_data_t *settings, const char *name)
{
	const char *v = obs_data_get_string(settings, name);
	return v ? v : "";
}

} // namespace

Switcher &Switcher::get()
{
	static Switcher instance;
	return instance;
}

bool Switcher::applyNow(const StreamKeyEntry &entry, QString &error)
{
	const bool custom = entry.isCustom();
	const char *type = custom ? "rtmp_custom" : "rtmp_common";

	OBSDataAutoRelease settings = obs_data_create();
	if (custom) {
		obs_data_set_string(settings, "server", entry.server.c_str());
		obs_data_set_bool(settings, "use_auth", entry.useAuth);
		if (entry.useAuth) {
			obs_data_set_string(settings, "username", entry.username.c_str());
			obs_data_set_string(settings, "password", entry.password.c_str());
		}
	} else {
		obs_data_set_string(settings, "service", entry.service.c_str());
		obs_data_set_string(settings, "server", entry.server.empty() ? "auto" : entry.server.c_str());
	}
	obs_data_set_string(settings, "key", entry.key.c_str());

	// OBS names the main streaming service "default_service".
	OBSServiceAutoRelease service = obs_service_create(type, "default_service", settings, nullptr);
	if (!service) {
		error = T("Error.CreateService");
		return false;
	}

	obs_frontend_set_streaming_service(service);
	obs_frontend_save_streaming_service();

	auto &state = PluginState::get();
	state.lastAppliedId = entry.id;
	state.save();

	blog(LOG_INFO, "[streamkeyswitch] switched streaming destination to '%s' (%s)", entry.name.c_str(),
	     custom ? "custom server" : entry.service.c_str());

	emit activeEntryChanged();
	return true;
}

void Switcher::requestSwitch(const StreamKeyEntry &entry, QWidget *dialogParent)
{
	auto &settings = PluginState::get().settings;
	const QString name = QString::fromStdString(entry.name);

	if (pending) {
		emit statusMessage(T("Status.RestartInProgress"), true);
		return;
	}

	if (!obs_frontend_streaming_active()) {
		if (settings.confirmSwitch &&
		    QMessageBox::question(dialogParent, T("StreamKeySwitcher"),
					  T("Confirm.Switch").arg(name)) != QMessageBox::Yes)
			return;

		QString error;
		if (applyNow(entry, error))
			emit statusMessage(T("Status.Switched").arg(name), false);
		else
			emit statusMessage(error, true);
		return;
	}

	// Currently live.
	bool restart = false;
	switch (settings.liveBehavior) {
	case LiveBehavior::Block:
		emit statusMessage(T("Status.BlockedLive"), true);
		return;
	case LiveBehavior::Restart:
		restart = true;
		break;
	case LiveBehavior::Ask:
	default:
		restart = QMessageBox::question(dialogParent, T("StreamKeySwitcher"),
						T("Confirm.RestartLive").arg(name)) == QMessageBox::Yes;
		break;
	}
	if (!restart)
		return;

	// Re-check: the stream may have ended while the dialog was open.
	if (!obs_frontend_streaming_active()) {
		QString error;
		if (applyNow(entry, error))
			emit statusMessage(T("Status.Switched").arg(name), false);
		else
			emit statusMessage(error, true);
		return;
	}

	pending = entry;
	emit statusMessage(T("Status.Restarting").arg(name), false);
	obs_frontend_streaming_stop();
}

void Switcher::handleFrontendEvent(enum obs_frontend_event event)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED: {
		if (!pending)
			return;
		StreamKeyEntry entry = std::move(*pending);
		pending.reset();

		QString error;
		if (!applyNow(entry, error)) {
			emit statusMessage(error, true);
			return;
		}
		restartedName = QString::fromStdString(entry.name);
		emit statusMessage(T("Status.SwitchedRestarting").arg(restartedName), false);
		// Let OBS finish tearing down the old output before starting again.
		QTimer::singleShot(1000, this, []() {
			if (!obs_frontend_streaming_active())
				obs_frontend_streaming_start();
		});
		break;
	}
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		if (!restartedName.isEmpty()) {
			emit statusMessage(T("Status.LiveAgain").arg(restartedName), false);
			restartedName.clear();
		}
		emit activeEntryChanged();
		break;
	case OBS_FRONTEND_EVENT_PROFILE_CHANGED:
		// Another profile may use a different service.
		emit activeEntryChanged();
		break;
	default:
		break;
	}
}

std::string Switcher::currentEntryId() const
{
	OBSService service = obs_frontend_get_streaming_service();
	if (!service)
		return {};

	OBSDataAutoRelease settings = obs_service_get_settings(service);
	const std::string key = serviceString(settings, "key");
	const std::string server = serviceString(settings, "server");
	const std::string svcName = serviceString(settings, "service");
	const bool custom = strcmp(obs_service_get_id(service), "rtmp_custom") == 0;

	const auto &state = PluginState::get();
	const StreamKeyEntry *match = nullptr;
	for (const auto &e : state.entries) {
		if (e.key != key || e.isCustom() != custom)
			continue;
		if (custom && e.server != server)
			continue;
		if (!custom && e.service != svcName)
			continue;
		match = &e;
		// Prefer the last applied entry if several share the same key.
		if (e.id == state.lastAppliedId)
			break;
	}
	return match ? match->id : std::string();
}
