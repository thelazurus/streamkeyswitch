#include "switcher.hpp"
#include "plugin-state.hpp"
#include "services.hpp"

#include <obs-module.h>
#include <obs.hpp>

#include <QMessageBox>
#include <QWidget>

#include <cstring>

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
	if (!custom && !isKnownService(QString::fromStdString(entry.service))) {
		error = T("Error.UnknownService").arg(QString::fromStdString(entry.service));
		return false;
	}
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
		const QString server = resolveServiceServer(QString::fromStdString(entry.service),
							    QString::fromStdString(entry.server));
		obs_data_set_string(settings, "server", server.toUtf8().constData());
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

bool Switcher::isLive() const
{
	return streamBusy || obs_frontend_streaming_active();
}

void Switcher::requestSwitch(const StreamKeyEntry &entry, QWidget *dialogParent)
{
	const QString name = QString::fromStdString(entry.name);

	// Stream keys are never changed on a live (or starting/stopping) stream.
	if (isLive()) {
		emit statusMessage(T("Status.BlockedLive"), true);
		return;
	}

	if (PluginState::get().settings.confirmSwitch) {
		if (QMessageBox::question(dialogParent, T("StreamKeySwitcher"), T("Confirm.Switch").arg(name)) !=
		    QMessageBox::Yes)
			return;
		// The stream may have been started while the dialog was open.
		if (isLive()) {
			emit statusMessage(T("Status.BlockedLive"), true);
			return;
		}
	}

	QString error;
	if (applyNow(entry, error))
		emit statusMessage(T("Status.Switched").arg(name), false);
	else
		emit statusMessage(error, true);
}

void Switcher::handleFrontendEvent(enum obs_frontend_event event)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_STREAMING_STARTING:
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
	case OBS_FRONTEND_EVENT_STREAMING_STOPPING:
		streamBusy = true;
		emit liveStateChanged(true);
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		streamBusy = false;
		emit liveStateChanged(false);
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
