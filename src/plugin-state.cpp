#include "plugin-state.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

const char *CONFIG_FILE = "config.json";

std::string moduleConfigPath(const char *file)
{
	char *path = obs_module_config_path(file);
	std::string result = path ? path : "";
	bfree(path);
	return result;
}

// The config holds stream keys and the HTTP auth header, so keep it private to
// the current user. (On Windows the per-user AppData folder already is.)
void restrictPermissions(const std::string &path, bool isDir)
{
#ifndef _WIN32
	if (!path.empty())
		chmod(path.c_str(), isDir ? 0700 : 0600);
#else
	(void)path;
	(void)isDir;
#endif
}

std::string getStr(obs_data_t *data, const char *name)
{
	const char *v = obs_data_get_string(data, name);
	return v ? v : "";
}

} // namespace

PluginState &PluginState::get()
{
	static PluginState instance;
	return instance;
}

obs_data_array_t *entriesToArray(const StreamKeyList &list)
{
	obs_data_array_t *array = obs_data_array_create();
	for (const auto &e : list) {
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "id", e.id.c_str());
		obs_data_set_string(item, "name", e.name.c_str());
		obs_data_set_string(item, "service", e.service.c_str());
		obs_data_set_string(item, "server", e.server.c_str());
		obs_data_set_string(item, "key", e.key.c_str());
		obs_data_set_bool(item, "use_auth", e.useAuth);
		obs_data_set_string(item, "username", e.username.c_str());
		obs_data_set_string(item, "password", e.password.c_str());
		obs_data_array_push_back(array, item);
		obs_data_release(item);
	}
	return array;
}

StreamKeyList entriesFromArray(obs_data_array_t *array)
{
	StreamKeyList list;
	if (!array)
		return list;
	size_t count = obs_data_array_count(array);
	for (size_t i = 0; i < count; i++) {
		obs_data_t *item = obs_data_array_item(array, i);
		StreamKeyEntry e;
		e.id = getStr(item, "id");
		e.name = getStr(item, "name");
		e.service = getStr(item, "service");
		e.server = getStr(item, "server");
		e.key = getStr(item, "key");
		e.useAuth = obs_data_get_bool(item, "use_auth");
		e.username = getStr(item, "username");
		e.password = getStr(item, "password");
		if (e.id.empty())
			e.id = e.name;
		list.push_back(std::move(e));
		obs_data_release(item);
	}
	return list;
}

std::string maskKey(const std::string &key)
{
	if (key.empty())
		return "(no key)";
	if (key.size() <= 4)
		return "••••";
	return "••••" + key.substr(key.size() - 4);
}

void PluginState::load()
{
	std::string path = moduleConfigPath(CONFIG_FILE);
	obs_data_t *data = obs_data_create_from_json_file_safe(path.c_str(), "bak");
	if (!data)
		return;

	obs_data_set_default_bool(data, "refresh_on_startup", true);
	obs_data_set_default_int(data, "http_timeout_sec", 15);
	obs_data_set_default_string(data, "http_header_name", "Authorization");

	settings.provider = static_cast<ProviderType>(obs_data_get_int(data, "provider"));
	settings.jsonFilePath = getStr(data, "json_file_path");
	settings.httpUrl = getStr(data, "http_url");
	settings.httpHeaderName = getStr(data, "http_header_name");
	settings.httpHeaderValue = getStr(data, "http_header_value");
	settings.httpTimeoutSec = (int)obs_data_get_int(data, "http_timeout_sec");
	settings.refreshOnStartup = obs_data_get_bool(data, "refresh_on_startup");
	settings.confirmSwitch = obs_data_get_bool(data, "confirm_switch");

	obs_data_array_t *manual = obs_data_get_array(data, "manual_entries");
	settings.manualEntries = entriesFromArray(manual);
	obs_data_array_release(manual);

	obs_data_array_t *cached = obs_data_get_array(data, "cached_entries");
	entries = entriesFromArray(cached);
	obs_data_array_release(cached);

	lastAppliedId = getStr(data, "last_applied_id");

	obs_data_release(hotkeyData);
	hotkeyData = obs_data_get_obj(data, "hotkeys");

	obs_data_release(data);
}

void PluginState::save()
{
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		// Restricting the folder also covers the temporary file written
		// before the config is atomically replaced.
		restrictPermissions(dir, true);
		bfree(dir);
	}

	obs_data_t *data = obs_data_create();
	obs_data_set_int(data, "provider", static_cast<int>(settings.provider));
	obs_data_set_string(data, "json_file_path", settings.jsonFilePath.c_str());
	obs_data_set_string(data, "http_url", settings.httpUrl.c_str());
	obs_data_set_string(data, "http_header_name", settings.httpHeaderName.c_str());
	obs_data_set_string(data, "http_header_value", settings.httpHeaderValue.c_str());
	obs_data_set_int(data, "http_timeout_sec", settings.httpTimeoutSec);
	obs_data_set_bool(data, "refresh_on_startup", settings.refreshOnStartup);
	obs_data_set_bool(data, "confirm_switch", settings.confirmSwitch);

	obs_data_array_t *manual = entriesToArray(settings.manualEntries);
	obs_data_set_array(data, "manual_entries", manual);
	obs_data_array_release(manual);

	obs_data_array_t *cached = entriesToArray(entries);
	obs_data_set_array(data, "cached_entries", cached);
	obs_data_array_release(cached);

	obs_data_set_string(data, "last_applied_id", lastAppliedId.c_str());

	if (hotkeyData)
		obs_data_set_obj(data, "hotkeys", hotkeyData);

	std::string path = moduleConfigPath(CONFIG_FILE);
	if (!obs_data_save_json_safe(data, path.c_str(), "tmp", "bak"))
		blog(LOG_WARNING, "[streamkeyswitch] failed to save %s", path.c_str());
	restrictPermissions(path, false);
	restrictPermissions(path + ".bak", false);

	obs_data_release(data);
}

obs_data_t *PluginState::takeHotkeyData()
{
	if (hotkeyData)
		obs_data_addref(hotkeyData);
	return hotkeyData;
}

void PluginState::setHotkeyData(obs_data_t *data)
{
	if (data)
		obs_data_addref(data);
	obs_data_release(hotkeyData);
	hotkeyData = data;
}
