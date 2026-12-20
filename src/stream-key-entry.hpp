#pragma once

#include <string>
#include <vector>

// One switchable streaming destination.
//
// If `service` is empty or "Custom", the entry is applied as a custom RTMP
// server (rtmp_custom) using `server` as the URL. Otherwise it is applied as
// one of OBS's built-in services (rtmp_common), e.g. "Twitch" or "YouTube - RTMPS",
// and `server` is the server for that service: a URL or name from OBS's list,
// or empty/"auto" for the service's default (see resolveServiceServer).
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

	// SRT/RIST servers often need no key. For SRT, OBS sends the key as the
	// stream ID and takes the encryption passphrase from the password (or a
	// "passphrase=" URL parameter); RIST uses username/password.
	bool keyOptional() const
	{
		return isCustom() && (server.rfind("srt://", 0) == 0 || server.rfind("rist://", 0) == 0);
	}
};

using StreamKeyList = std::vector<StreamKeyEntry>;
