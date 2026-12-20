# Stream Key Switcher for OBS Studio

> [!WARNING]
> **Vibe-coding disclosure:** this plugin was written almost entirely by an AI coding
> assistant (Claude), working from my prompts and feedback. It has automated tests and
> was tested in a real OBS instance on Linux, but the code hasn't had a careful
> line-by-line human review. It also hasn't been run on Windows or macOS yet; CI only
> builds it there. It handles your stream keys, so read the code before trusting it
> with yours. The plugin is small.

> [!NOTE]
> **This is a personal project.** I built it for one specific need of mine: switching
> OBS between stream keys from the provider I use. I'm sharing it as-is in case it's
> useful to someone else. Support is best effort, and feature requests may not get
> picked up. Forks are welcome. It comes with no warranty; see the [license](LICENSE).

An OBS Studio plugin that switches OBS's streaming destination (service, server and
stream key) to one picked from a list. The list comes from a **provider**:

| Provider | Where the keys come from |
| --- | --- |
| **Manual list** | Entered in the plugin's settings dialog. Keys and passwords are masked there (••••abcd) unless you tick **Show keys**, so they don't leak if the window is captured or screen-shared. |
| **JSON file** | A local `.json` file, re-read on every refresh. Handy for files written by a script or a password manager. |
| **HTTP(S) endpoint** | `GET` from a URL that returns JSON, with an optional auth header such as `Authorization: Bearer <token>`. Use this for a backend or a restream service that hands out keys. |

## Features

- **Dock** (*Docks → Stream Key Switcher*) showing the active destination, a dropdown of
  available keys (masked as `••••abcd`), an **Apply** button, and refresh and settings
  buttons. It uses the OBS theme's own icons and shrinks to about 180 px wide, so it fits
  alongside the built-in docks.
- **Hotkeys** (*Settings → Hotkeys*): next key, previous key, refresh, and "switch to key #1–#10".
- **Never changes the key of a live stream.** While a stream is starting, live or stopping,
  the dock's dropdown and Apply are disabled and switching hotkeys are refused. Stop the
  stream first, then switch.
- Built-in OBS services (Twitch, YouTube, …) via `rtmp_common` and any custom RTMP/RTMPS
  server via `rtmp_custom`, including optional username and password authentication.
- The switch is saved to the current profile's `service.json`, the same as changing it in
  *Settings → Stream*.
- The last fetched list is cached, so the dock is populated even before the first refresh finishes.
- **Export** (*Export…* in the settings dialog) saves your keys to a JSON file in the
  [provider format](#provider-json-format), ready for the JSON file provider. Use it to back up
  a manual list, move it to a file, or keep a snapshot of what an HTTP endpoint returned.
- **Import** (*Import…* on the *Manual list* page) loads keys from a JSON file in the same
  format into the manual list, replacing it or adding to it. Keys already in the list are not
  added twice.

## Provider JSON format

The JSON file and the HTTP endpoint use the same format: an array of entries, or an object
with a `keys` array (`entries` and `destinations` also work).

```json
{
  "keys": [
    { "id": "twitch-main", "name": "Twitch (main)", "service": "Twitch", "server": "auto", "key": "live_..." },
    { "name": "YouTube", "service": "YouTube - RTMPS", "key": "xxxx-xxxx-xxxx-xxxx" },
    { "name": "Backup", "server": "rtmp://backup.example.com/live", "key": "abc123" }
  ]
}
```

| Field | Required | Notes |
| --- | --- | --- |
| `key` | yes | The stream key. Aliases: `stream_key`, `streamKey`. |
| `name` | no | Display name. Alias: `label`. Defaults to `Key N`. |
| `service` | no | The name of a built-in OBS service, exactly as shown in *Settings → Stream* (e.g. `Twitch`, `YouTube - RTMPS`). Omit it or use `Custom` for a custom server. |
| `server` | custom: yes | For custom servers, the full `rtmp://` or `rtmps://` URL. For built-in services, a server URL or name from that service's list in *Settings → Stream*. Leave it empty (or use `auto`) for the service's default server, the one *Settings → Stream* picks. Aliases: `url`, `rtmp_url`. |
| `id` | no | A stable identifier. Defaults to `name`. Duplicate ids get a `#2`, `#3`… suffix. |
| `use_auth`, `username`, `password` | no | RTMP authentication for custom servers. |

Entries without a key, and custom entries without a server, are skipped. The exception
is `srt://` and `rist://` servers, where the key is optional.

**SRT/RIST:** for an `srt://` server, OBS sends the key as the SRT **stream ID**. The
encryption passphrase goes in `password` (with `"use_auth": true`) or in the URL as
`?passphrase=…`. For `rist://`, use `username` and `password`. Example:
`{ "name": "SRT", "server": "srt://ingest.example.com:9000", "use_auth": true, "password": "my-passphrase" }`.
In the manual list, fill in the **Username** and **Password** columns instead; authentication
is switched on whenever either is filled in. They only apply to Custom servers and are greyed
out for built-in services.
WHIP destinations aren't supported. See
[`examples/stream-keys.json`](examples/stream-keys.json).

For the HTTP provider, the auth header is only sent to the configured host. Redirects
to other origins are not followed. `http://` URLs work but trigger a warning, because
keys would travel unencrypted. Use `https://`.

## Installing

Download the package for your platform from the
[Releases](https://github.com/thelazurus/streamkeyswitch/releases) page:

| Platform | Package |
| --- | --- |
| Windows | Unzip into `C:\ProgramData\obs-studio\plugins` (creates a `streamkeyswitch` folder). |
| macOS | Run the `.pkg` installer. |
| Ubuntu / Debian | `sudo apt install ./streamkeyswitch-*.deb` |

The Windows and macOS packages need OBS Studio 31.1 or newer, because they're built against
that version. The Ubuntu package is built against the current OBS from the official
`ppa:obsproject/obs-studio` PPA. Building from source works with OBS 30 or newer.

## Building

The build uses OBS's official [plugin template](https://github.com/obsproject/obs-plugintemplate)
tooling. CMake 3.28+ and the presets in `CMakePresets.json` do the work. On Windows and
macOS, configuring downloads the matching OBS sources, prebuilt dependencies and Qt
listed in `buildspec.json`.

| Platform | Configure | Build |
| --- | --- | --- |
| Windows (Visual Studio 2022) | `cmake --preset windows-x64` | `cmake --build --preset windows-x64` |
| macOS (Xcode 16) | `cmake --preset macos` | `cmake --build --preset macos` |
| Ubuntu 24.04 | `cmake --preset ubuntu-x86_64` | `cmake --build --preset ubuntu-x86_64` |

On Ubuntu, install `obs-studio` (or `libobs-dev`), `qt6-base-dev` and `ninja-build` first.
The CI scripts in `.github/scripts` (`build-ubuntu`, `build-macos`, `Build-Windows.ps1`)
and their `package-*` counterparts build and package exactly as GitHub Actions does.

Unit tests (Linux): configure with `-DSTREAMKEYSWITCH_TESTS=ON`, build, then run
`ctest --test-dir build_x86_64`.

### Continuous integration

Every push builds and packages Windows, macOS (universal) and Ubuntu, and runs the unit
tests. To make a release, push either a tag such as `1.0.0` (or `1.0.0-beta1`) or a
branch named `release/1.0.0`. CI then creates a draft GitHub release with the packages
attached. With a release branch, GitHub creates the tag when you publish the draft. The
version has to match `version` in `buildspec.json`.

## Usage

1. Start OBS, enable *Docks → Stream Key Switcher*, and drag it to where you want it docked.
2. Click the gear button, choose a provider, and fill in the keys, the file path, or the URL and token.
3. Click **OK**. The list refreshes.
4. Pick a destination and click **Apply** (while not streaming), or bind hotkeys in *Settings → Hotkeys*.

To export, open the settings and click **Export…**. On the *Manual list* page it saves the
table as shown, including edits you haven't confirmed with OK yet. On the *JSON file* and
*HTTP(S) endpoint* pages it saves the list the dock currently has loaded from that provider.

To import, click **Import…** on the *Manual list* page and pick a JSON file. If the list
isn't empty you can replace it or add to it. Entries without a key, or Custom entries without
a server, are left out and counted. Nothing is saved until you click **OK**.

## Where data is stored

Plugin settings, the cached key list and hotkey bindings are kept in OBS's plugin config
folder, e.g. `~/.config/obs-studio/plugin_config/streamkeyswitch/config.json`. Like OBS's
own `service.json`, this file stores stream keys and the HTTP auth header **in plain
text**. On Linux and macOS the plugin makes the folder and file readable only by your
user account. On Windows the per-user AppData folder is already private.

Exported files hold the keys in plain text too. On Linux and macOS they are created readable
only by your user account. Wherever you save them, keep them private.

## License

GPL-2.0-or-later, the same as OBS Studio.
