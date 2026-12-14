#pragma once

#include <string>
#include <vector>

// One switchable streaming destination.
//
// If `service` is empty or "Custom", the entry is applied as a custom RTMP
// server (rtmp_custom) using `server` as the URL. Otherwise it is applied as
// one of OBS's built-in services (rtmp_common), e.g. "Twitch" or "YouTube - RTMPS",
// and `server` is the server entry for that service ("auto" if left empty).
struct StreamKeyEntry {
	std::string id; // stable identifier, provider-supplied or derived
	std::string name;
	std::string service;
	std::string server;
	std::string key;
	bool useAuth = false;
	std::string username;
	std::string password;

	bool isCustom() const { return service.empty() || service == "Custom"; }
};

using StreamKeyList = std::vector<StreamKeyEntry>;
