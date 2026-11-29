# Resurvarium Launcher

The launcher of [Resurvarium](https://resurvarium.net), an unofficial community server for **Survarium**, the online
shooter whose official servers closed on 31 May 2022. It keeps a player's game files up to date, signs them in, and
starts the game against the community server. The runtime it puts into the game fixes client bugs in memory only.

Resurvarium is an unofficial, non-commercial fan project. It is not affiliated with, endorsed by or connected to
VG Entertainment (formerly Vostok Games) in any way. "Survarium" is their trademark. This repository contains only our
own code: no game files, no game assets.

## Requirements

- Windows 10 or 11 and Visual Studio 2022 or later (or its Build Tools) with the C++ x64 tools (they include CMake
  and Ninja).
- Python 3 with `cryptography` for the release tool and its tests (`pip install -r tools/requirements.txt`).
- Node.js for the page tests (skipped without it).
- To play: the Survarium 0.69d client on your PC.

## Build

```
build.bat              build everything into build\ and run the tests
build.bat --no-tests   build only
build.bat --analyze    the same with MSVC's static analysis (warnings are errors), into build-analyze\
build.bat --fuzz [s]   the parsers' fuzz targets (libFuzzer), each run for s seconds (default 60)
build.bat --replica G  launchers 1.2.1 and this tree over a player's folder rebuilt from the Survarium folder G
                       (only read: its files get a second name on the same drive) with foreign files around the game
```

`build.bat` fetches the WebView2 SDK on the first run and checks its SHA-256. In any shell set up for MSVC x64:

```
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Output: `ResurvariumLauncher.exe` (the proxy `vostok_scaleform.dll` is built into it), and for development the
starter `resurvarium.exe` with its injected `resurvarium_hook.dll`.

## Run

Start `ResurvariumLauncher.exe`. It installs itself per user (no administrator rights) to
`%LOCALAPPDATA%\Programs\Resurvarium`, keeps its data in `%LOCALAPPDATA%\Resurvarium` (`launcher.cfg`, logs,
packages) and builds its own game folder from your game files: hard links on the same drive, a copy elsewhere. The
folder it builds from is only read. `ResurvariumLauncher.exe --uninstall` removes what it made.

Before the game starts the launcher checks that this PC reaches the server: a TCP connection to the sign-in port and a
probe on the lobby and match UDP ports of every way in ("entry") the signed release lists. It starts the game through
the best one, says which ports are blocked when none works, and never keeps you from pressing Play. Settings,
Connection fixes an entry or leaves the choice automatic; the result is in `session\connection.txt` and in every
log zip. A probe carries a random number and a counter, nothing about you or the PC.

Signed in to the launcher, Play opens the game on the same account: when the game remembers another login
(`account_name` in `%LOCALAPPDATA%\Survarium-Steam\user.cfg`), the launcher writes its own address there and removes
the old account's remembered sign-in (`account_digest`), so the game asks for the password once. Nothing else in that
file changes. Signed out, the launcher leaves the file alone, and a game started without the launcher signs in as
before.

## Your own server

A build takes its addresses and its release key from CMake settings:

| Setting | Meaning |
|---|---|
| `LAUNCHER_SITE` | the website host: `/launcher.json` (the signed release), the account, the page's links |
| `LAUNCHER_SERVER` | the game's login server, `host:port` |
| `LAUNCHER_RELEASE_KEYS` | the public halves of your release keys, 128 hex digits each, separated by commas: the working key and an offline backup key (`tools/release.py keygen`, `docs/release.md`) |
| `LAUNCHER_COMMUNITY_URL` | an `https://` link for the page's community button (empty: no button) |
| `LAUNCHER_DISCORD_APPLICATION` | a Discord application id for the player's status (empty: none) |

```
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release -DLAUNCHER_SITE=example.org -DLAUNCHER_SERVER=play.example.org:65000 -DLAUNCHER_RELEASE_KEYS=<hex>,<hex>
```

A player can override the site and server in `%LOCALAPPDATA%\Resurvarium\launcher.cfg` (`site =` a host name,
`server =` host:port; other values are ignored). The launcher writes them there only when they differ from the
build's settings, so a new build's addresses reach every install.
Without a release key the launcher accepts no signed release.

## Tests

`build.bat` runs them all through ctest: the unit tests (no game, no network), the page tests, the release tool's
tests and the binaries' hardening check. Separately:

```
python -m unittest discover -s tests        the Python tests (the page tests need Node.js)
node --test tests/ui/*.test.mjs             the page's pure modules
node tests/ui/page_test.mjs                 the whole page on a stand-in DOM
```

- `python -m unittest discover -s tests -p test_layout.py` lays the page out in a headless Microsoft Edge at the
  window's size in every language and fails when anything is cut off (it runs with the other Python tests).
- `RESURVARIUM_GAME_COPY=<a Survarium 0.69d folder>` adds the runtime's self-test in the real client (the folder is
  only read).
- `RESURVARIUM_ONLINE_PACKAGE="<host> <path> <size> <sha256>"` adds a resumed download of a real package to the file test.
- `RESURVARIUM_LEAK_WORDS=<file>` makes `tests/test_leaks.py` search the tree for the patterns in that file.

## Layout

| Path | Contents |
|---|---|
| `src/app/` | the launcher, one module per job: `check` (the check before every start), `update` and `staging` (all-or-nothing updates), `owned` and `disk` (the game folder; never writes into a file linked to the folder it was built from), `reach`, `entries` and `network` (the connection check), `release` (signed releases), `patches` (packages), `play`, `window` and `ui_bridge` (the WebView2 page) |
| `ui/app/` | the launcher's page (HTML, CSS, ES modules), built into the exe; a new file needs a line in `resource.h`, `app.rc` and `resources.cpp` |
| `runtime/` | the code that runs inside the game: `runtime.cpp` (the start), `feature.h` (one file per change in `features/`), `core/` (log, settings, checked memory changes), `vfs/` (package mounts), `flash/` (the game's menus), `shells/` (the proxy DLL and the injector) |
| `src/launcher.cpp` | the development starter: injects the runtime into a paused game; mounts the folders of `first_mounts` next to it before the mods |
| `src/core.*` | SHA-256, UTF-8 and file helpers shared by all programs |
| `tools/` | `release.py` (keys, file lists, signing), `gen_forwarders.py` (the proxy's export list) |
| `docs/` | `release.md` (signed releases and the file list), `packages.md`, `making_patches.md` |

## Licence

Mozilla Public License 2.0 (`LICENSE`); third-party parts in `THIRD_PARTY_NOTICES.md`. Report security problems
privately to support@resurvarium.net.
