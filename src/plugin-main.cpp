#include "plugin-state.hpp"
#include "switcher-dock.hpp"
#include "switcher.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QMainWindow>
#include <QMetaObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <string>
#include <vector>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("streamkeyswitch", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Switch the streaming service / stream key from a list provided manually, by a JSON file, or by "
	       "an HTTP(S) endpoint.";
}

MODULE_EXPORT const char *obs_module_name(void)
{
	return "Stream Key Switcher";
}

namespace {

const char *DOCK_ID = "streamkeyswitch-dock";
const int SLOT_HOTKEYS = 10;

QPointer<SwitcherDock> dock;

struct HotkeyDef {
	std::string name;
	std::string description;
	std::function<void(SwitcherDock *)> action;
	obs_hotkey_id id = OBS_INVALID_HOTKEY_ID;
};

std::vector<HotkeyDef> hotkeys;

void runOnUi(std::function<void(SwitcherDock *)> fn)
{
	SwitcherDock *d = dock.data();
	if (!d)
		return;
	QMetaObject::invokeMethod(
		d,
		[fn = std::move(fn)]() {
			if (dock)
				fn(dock.data());
		},
		Qt::QueuedConnection);
}

void hotkeyPressed(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	auto *def = static_cast<HotkeyDef *>(data);
	runOnUi(def->action);
}

void registerHotkeys()
{
	hotkeys.clear();
	hotkeys.push_back({"streamkeyswitch.next", obs_module_text("Hotkey.Next"), [](SwitcherDock *d) {
				   d->applyRelative(1);
			   }});
	hotkeys.push_back({"streamkeyswitch.previous", obs_module_text("Hotkey.Previous"), [](SwitcherDock *d) {
				   d->applyRelative(-1);
			   }});
	hotkeys.push_back({"streamkeyswitch.refresh", obs_module_text("Hotkey.Refresh"), [](SwitcherDock *d) {
				   d->refresh();
			   }});
	for (int i = 0; i < SLOT_HOTKEYS; i++) {
		std::string desc = QString::fromUtf8(obs_module_text("Hotkey.Slot")).arg(i + 1).toStdString();
		hotkeys.push_back({"streamkeyswitch.slot" + std::to_string(i + 1), desc, [i](SwitcherDock *d) {
					   d->applyIndex(i);
				   }});
	}

	// Register after the vector is complete so element addresses are stable.
	for (auto &def : hotkeys)
		def.id = obs_hotkey_register_frontend(def.name.c_str(), def.description.c_str(), hotkeyPressed, &def);

	obs_data_t *saved = PluginState::get().takeHotkeyData();
	if (saved) {
		for (auto &def : hotkeys) {
			obs_data_array_t *binding = obs_data_get_array(saved, def.name.c_str());
			if (binding) {
				obs_hotkey_load(def.id, binding);
				obs_data_array_release(binding);
			}
		}
		obs_data_release(saved);
	}
}

void saveHotkeys()
{
	obs_data_t *data = obs_data_create();
	for (auto &def : hotkeys) {
		obs_data_array_t *binding = obs_hotkey_save(def.id);
		obs_data_set_array(data, def.name.c_str(), binding);
		obs_data_array_release(binding);
	}
	PluginState::get().setHotkeyData(data);
	obs_data_release(data);
}

void onFrontendSave(obs_data_t *, bool saving, void *)
{
	if (!saving)
		return;
	saveHotkeys();
	PluginState::get().save();
}

void onFrontendEvent(enum obs_frontend_event event, void *)
{
	Switcher::get().handleFrontendEvent(event);

	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		if (dock) {
			dock->updateActive();
			if (PluginState::get().settings.refreshOnStartup)
				dock->refresh();
		}
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		saveHotkeys();
		PluginState::get().save();
		break;
	default:
		break;
	}
}

} // namespace

bool obs_module_load(void)
{
	PluginState::get().load();

	auto *mainWindow = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *widget = new SwitcherDock(mainWindow);
	if (!obs_frontend_add_dock_by_id(DOCK_ID, obs_module_text("StreamKeySwitcher"), widget)) {
		blog(LOG_ERROR, "[streamkeyswitch] failed to add dock");
		delete widget;
		return false;
	}
	dock = widget;

	registerHotkeys();
	obs_frontend_add_event_callback(onFrontendEvent, nullptr);
	obs_frontend_add_save_callback(onFrontendSave, nullptr);

	blog(LOG_INFO, "[streamkeyswitch] loaded version %s", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
	obs_frontend_remove_save_callback(onFrontendSave, nullptr);
	for (auto &def : hotkeys)
		obs_hotkey_unregister(def.id);
	hotkeys.clear();
}
