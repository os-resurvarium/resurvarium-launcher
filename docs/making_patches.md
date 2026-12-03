# Making patches of your own

This project ships the runtime's bug fixes and what you need to build your own changes and run your own server. This
page is the outline for a code patch: a change the runtime makes to the running game. It does not teach reverse
engineering and names no places in the game's code; finding them is your part.

## The rules first

- **Survarium's assets never go into another game or product.** Patches and packages exist for Survarium only.
- **No sales of any kind.** Nothing made with this project is sold, and nothing is put behind a payment.
- **Players use their own game files.** Never ship the game or any of its files; a patch changes the player's own
  running copy in memory.

## Code patch or package?

- A **package** adds or replaces game content (maps, models, textures, texts, mode scripts): an archive the runtime
  mounts beside the game's own. No code involved. See `packages.md`.
- A **code patch** changes what the game's program does: a fix, a limit raised, a behaviour the content cannot
  reach. That is a feature of the runtime, below. Prefer a package when content can do the job.

## A patch is a feature

Every change the runtime makes is a feature (`runtime/feature.h`): one file in `runtime/features/` with a
name, an install step, an optional deferred step and an optional self-test, registered by one line at its end.

```cpp
// my_fix.cpp: what the bug was and what the patch does, in a sentence or two.
#include "../core/log.h"
#include "../core/memory.h"
#include "../feature.h"

namespace runtime::features::my_fix {
namespace {

bool installed = false;

bool install(const Start& start) {
    // decide whether this start needs the patch (start.packages, start.settings.option("my_fix"), ...)
    // check the original bytes, then change them (below); log what happened either way
    log::line("patch 'my fix': %s", installed ? "on" : "not applied (unexpected bytes)");
    return installed;
}

bool self_test() {
    return installed;  // better: read back that the change is really in place
}

}  // namespace

const Registration registration{{"my_fix", install, nullptr, self_test}};

}  // namespace runtime::features::my_fix
```

Add the file to `runtime/sources.cmake` (or to the `runtime_objects` library with `target_sources` from a build of
your own); nothing else needs to know about it.

- **install** runs while Windows holds the loader lock: change memory, redirect imports, read small files. Nothing
  else.
- **deferred** runs once at the game's own start, after a good install: loading a library, a delayed import, anything
  that waits.
- **self_test** answers whether the change is in place. The launcher runs the self-test before it trusts a new set of
  packages; a failed feature keeps the packages out.
- A feature that wants a switch reads its own key from `runtime.cfg` with `start.settings.option("...")`.
- A feature that works with the game's menus and HUD uses `flash/hooks.h` (`watch_frames`, `filter_calls`) and
  `flash/bridge.h`.

## Finding the place, and changing it safely

- The runtime starts only in the 0.69d `survarium.exe`: before any feature it checks the exe's load address, link
  time and image size (`runtime/core/build.cpp`, `src/common.h`), and in another build it changes nothing.
- Find the code you want to change by a **byte pattern**: a run of the game's bytes around it that occurs once and
  says what the code is. Never trust an address alone: write down the bytes you expect there.
- **Check the original bytes before every change.** `memory::apply` (byte patches, all or nothing),
  `memory::redirect_call` (send a call to your function) and `imports::redirect` (replace an imported function) all
  check first and write nothing when the bytes differ. Use them instead of writing memory yourself.
- Keep the game's own work going: a redirected call usually ends by calling the original.
- Reading the game's objects can fault when they are freed under you: guard such reads (`memory::any_fault`).

## How a patch behaves

- **One feature per file**, about one job. Keep functions short and names plain; comment why, not what.
- **Log** every decision in a line: on, off and why, how many places were changed. The log (`log =` in
  `runtime.cfg`) is the first thing anyone reads when something goes wrong.
- **Fail safe.** When the expected bytes are not there (another build, another patch was first), change nothing,
  log one line and return `false`. The game must start unpatched rather than half patched.
- **Never write into a game file or a linked file.** The launcher's game folder is built from hard links to the
  player's game files: a write into one of those files writes into the player's own. Change the game in memory only; keep
  your own files (settings, logs) in your own folders.

## runtime.cfg

The proxy reads `runtime.cfg` beside itself (`game\binaries\x64`); without it the game runs as shipped. UTF-8, one
`key = value` per line, `#` comments. Keys the runtime does not know are kept for features (`Settings::option`).

| Key | Meaning |
|---|---|
| `game` | the game's `game` folder (where `resources.NN.db` live) |
| `mount` | `resources.NN.db \| <package file>`, repeated: see `packages.md` |
| `log` | the runtime's log file (never a hard-linked file) |
| `server`, `localization`, `profile` | added to a direct start's command line when it lacks them |
| `release` | the signed release whose files are in place |
| `launcher`, `checked` | the launcher's exe, and when it last checked the files (unix seconds) |
| `stale_check`, `stale_after_hours` | `1`: a direct start longer than `stale_after_hours` (default 24) after the last check opens the launcher instead |
| `texts` | the packages' texts file (`key<TAB>text` per line); the launcher does not write it yet: add it by hand |
| `steam` | `1`: the game starts Steam itself (shown as played, the overlay) and syncs its achievements, a Steam counter never lowered |
| `match_cost_N` | the server's running cost by item, in parts: the lobby's match cost box shows each loadout's cost |

## Testing

- Test on a **copy of the game**, never on the copy you play with, and start it with **your own server** (`server =`
  in `runtime.cfg`, or the launcher's settings).
- `build.bat` builds with warnings as errors and runs the tests; `build.bat --analyze` must stay clean.
- `RESURVARIUM_GAME_COPY=<your copy>` adds the runtime's self-test in the real client to `build.bat`: the game
  starts, the runtime installs every feature and checks it, and the process ends before the game opens a window.
- Then play: watch the log, and try the case the patch is for and the cases it must leave alone.
