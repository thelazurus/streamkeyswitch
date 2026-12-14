#pragma once

#include "stream-key-entry.hpp"

#include <obs.h>

#include <string>

enum class ProviderType {
	Manual = 0,   // keys typed into the settings dialog
	JsonFile = 1, // keys read from a local JSON file
	Http = 2,     // keys fetched from an HTTP(S) endpoint returning JSON
};

enum class LiveBehavior {
	Ask = 0,     // ask whether to restart the stream
	Restart = 1, // stop, switch, start again automatically
	Block = 2,   // refuse to switch while live
};

struct PluginSettings {
	ProviderType provider = ProviderType::Manual;

	StreamKeyList manualEntries;

	std::string jsonFilePath;

	std::string httpUrl;
	std::string httpHeaderName = "Authorization";
	std::string httpHeaderValue;
	int httpTimeoutSec = 15;

	bool refreshOnStartup = true;
	LiveBehavior liveBehavior = LiveBehavior::Ask;
	bool confirmSwitch = false;
};

// Process-wide plugin state. All members are only touched from the UI thread.
class PluginState {
public:
	static PluginState &get();

	PluginSettings settings;

	// Entries currently offered by the active provider (cached between runs
	// so the list is available even before the first refresh completes).
	StreamKeyList entries;
	std::string lastAppliedId;

	void load();
	void save();

	// Hotkey bindings are stored alongside the settings.
	obs_data_t *takeHotkeyData(); // caller releases, may be null
	void setHotkeyData(obs_data_t *data);

private:
	PluginState() = default;
	obs_data_t *hotkeyData = nullptr;
};

obs_data_array_t *entriesToArray(const StreamKeyList &list);
StreamKeyList entriesFromArray(obs_data_array_t *array);

// Returns "••••1234"-style masked version of a key for display.
std::string maskKey(const std::string &key);
