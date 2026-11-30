# Releases: the signed text and the file list

A launcher installs only what one of the project's **release keys** signed (ECDSA P-256 over SHA-256). Whoever
controls the website or the download host can withhold an update, never push one. The launcher build embeds the keys'
public halves from its `LAUNCHER_RELEASE_KEYS` setting (README.md, "Your own server") and accepts a release signed
by any of them. A build without one accepts no release.

## The keys

Two keys, made once, before the first release:

- the **working key** signs every release. Its file is encrypted with a passphrase (PKCS#8, PBKDF2-HMAC-SHA256 and
  AES-256), so a copied file alone signs nothing;
- the **backup key** signs only when the working key is lost or exposed. It never touches the release PC: its file
  lives on removable media in a drawer, its passphrase on paper somewhere else.

```
python tools/release.py keygen                                      the working key (~/.resurvarium/release_key.pem)
python tools/release.py keygen --key E:\release_backup_key.pem      the backup key, on the removable drive
```

Each asks for its own passphrase (16 characters at least: several random words) and writes the public half beside
the key (`<key>.pub.txt`). Build every launcher with both, the working key first:
`-DLAUNCHER_RELEASE_KEYS=<working key's hex>,<backup key's hex>`. A key that `keygen` of launcher 1.2.0 or older
wrote has no passphrase; `python tools/release.py protect` encrypts it in place (the same key, so built launchers
keep accepting it). Commands that sign ask for the passphrase; `RESURVARIUM_RELEASE_PASSPHRASE` gives it to them
in automation.

**When the working key is lost or exposed:** make a new working key, build the next launcher with
`LAUNCHER_RELEASE_KEYS=<new working key>,<backup key>` and sign that release once with the backup key
(`sign --key E:\release_backup_key.pem`). Every launcher in the field accepts it and from then on trusts the new
working key. Then make a new backup key the same way in the next release, since the old one has been used. Without a
backup key, a lost working key would mean that no launcher in the field ever accepts an update again.

## launcher.json

The website serves `https://<site>/launcher.json`. Next to unsigned fields that very old launchers read, it carries:

- `signed`: a flat JSON text, printable ASCII, keys unique before `packages`;
- `signature`: r || s (64 bytes), base64.

| Key of the signed text | Meaning |
|---|---|
| `format` | `1`, or `2` when the file list holds `!` or `-` lines (launchers before 1.2.0 refuse 2) |
| `sequence` | rises with every release (`release.py` uses the time); a launcher refuses a lower one than it has seen (rollback) |
| `launcher_version`, `launcher_url`, `launcher_size`, `launcher_sha256` | the newest launcher (an `https://` `.exe`, at most 64 MB) |
| `exe_sha256` | the game build the release is for (the 0.69d `survarium.exe`) |
| `files_url`, `files_size`, `files_sha256` | the game's file list (optional, at most 4 MB) |
| `packages` | `[{id, version, size, sha256, url}]`: see `packages.md` |
| `entries_format`, `entries` | the ways into the server, `[{name, host, login, lobby, match: [ports]}]` in the order of preference: the sign-in port (TCP) and the lobby and match ports (UDP) a game that signs in there is told. Format 1; a launcher that meets another format plays through its build's server |
| `check` | optional values for the launcher's connection check: `timeout_ms`, `pings`, `large_pings`, `large_bytes`, `valid_minutes`, `loss_step`, `delay_step_ms`, `retry_days` (defaults and ranges: `src/app/entries.h`) |
| `features_off` | `[{name, from, to}]`: runtime features no launcher installs, for every launcher or for versions `from` to `to` (both optional, inclusive): the way to switch a faulty runtime change off without a new launcher |

The last four come after `packages`, where launchers up to 1.2.1 no longer read, so the format number stays and an
older launcher still takes its update from the same text. `release.py` takes them from the unsigned `entries`,
`check` and `features_off` keys of the `launcher.json` it is given and keeps them there for the next run.

A launcher keeps the last release it accepted (`%LOCALAPPDATA%\Resurvarium\release.json`: the signed text and its
signature). When the website gives none, or one that does not verify, it works with the kept one, verified again
each time: entries, switched-off features and packages stay in force, and an older text is still refused.

A refused release is logged once per reason in `session\launcher.log` as `signed release refused (<reason>: <detail>)`:

| Reason | Meaning |
|---|---|
| `no_key` | the build has no release key (`LAUNCHER_RELEASE_KEYS`): it accepts no release |
| `unsigned` | `signed` or `signature` is empty |
| `malformed_signature` | the signature is not 64 bytes of base64 |
| `signature_mismatch` | signed with none of the build's keys, or the text changed after signing |
| `format` | a `format` this launcher does not read (a newer launcher is needed) |
| `malformed` | the signed text is not ASCII up to 64 KB, or a field is missing or wrong (the detail names it) |
| `rollback` | a lower `sequence` than this PC accepted before |

`tests/test_release_roundtrip.py` signs with `release.py` and a test key and checks each reason with the C++
verifier (`release_check`, built with the tests).

## What counts as the game

The launcher takes from the folder it builds from only what is the game's, and nothing else that lies there is ever
read, linked, copied or recorded:

- **with a signed file list**: exactly the files the list names;
- **without one**: exactly the 124 files of the final install, by name (`src/app/known_files.h`, with their sizes and
  SHA-256). The list comes from Steam's own depot manifest of the final build (app 355840, build 8244333, depot
  355841, manifest 1863142637800169028); `release.py known --manifest <Steam>/depotcache/355841_1863142637800169028.manifest
  --game <installed game folder>` writes it again, checking every installed file against the manifest's size and
  SHA-1 before it takes its SHA-256, and stops at the first that does not match. A listed file of another size is
  still taken (it is the player's game) and named in the log; an unlisted one never is, so a wrapper DLL beside
  `survarium.exe` (a DXVK `d3d11.dll`, which makes the game's swap chain fail with E_NOINTERFACE without its
  `dxgi.dll`) stays out of the launcher's folder. `release.py files` still looks at the layout of a clean install
  (`launcher.cfg`, `survarium_install_script.vdf` and `uninstall.sus` at the top, `game/resources.NN.db`, and what lies
  under `game/binaries`, `game/launcher` and `game/resources`).

A game folder that an older launcher (up to 1.3.0) filled with other files that lay beside the game is put right at
the next check: such a file, or an unfinished part of one, leaves the launcher's folder only when the folder it was
built from still holds it (as the same file under its own name: a hard link whose link count shows the second name,
or as a copy with the same bytes); otherwise it stays where it is and is only taken out of the launcher's record.
The log says how many left and how many stayed.

## The file list

UTF-8 text, one entry per line, `#` lines are comments:

```
base https://<host>/<folder>/
<sha256> <size> <path>      a game file: taken from the player's own game files only, never downloaded
?<sha256> <size> <path>     a file the player's settings change: written only when missing, never compared
!<sha256> <size> <path>     one of our files: written in the launcher's own game folders only, never expected in the player's files
-<path>                     a file a release no longer needs: deleted from the launcher's own game folders
```

The list is metadata: names, sizes and SHA-256 of the game's files (for 0.69d about 125 lines, 12 KB). A plain line
is never downloaded; `base` serves only the `!` files (ours) and the `?` file, which today is `launcher.cfg`, the
game's 1 KB settings file, written only where a player's folder lacks it. The list is made from a clean install:
`python tools/release.py files --game <game folder> --base https://<host>/game/ --out <upload folder>`, uploaded
(the list under its SHA-256 name, and those few files), and named in the signed text by `sign --files`. With it the
launcher compares every game file and says "Game files verified".

When the player's copy of a game file is missing or differs, the launcher counts and names those files and asks for a
complete game folder to repair from: the game itself is never hosted. A game folder is usable when its files are the
list's, by size and SHA-256; the page says "verified" only after that comparison, and otherwise that only the game
program was checked and why. A changed game file (a patch) is listed as one of ours (`!`, `files --ours`). The `!` and `?`
files are served at `base` + their SHA-256, and `files` puts only those into the upload folder. Paths are relative to the game folder, `/` between folders; a path
with a drive or stream (`:`), `\`, an empty, `.` or `..` part, a trailing dot or space, a control character or a
duplicate (letter case ignored) refuses the whole list (`src/app/file_list.cpp`, the same rule in `release.py`).

**Rolling out format 2.** A format-1 launcher refuses a format-2 text, and with it the self-update the text names.
So a launcher that reads format 2 (1.2.0 and later) is first released inside a format-1 text; every launcher
updates itself to it. Only then may a release carry `!` or `-` lines. Launchers older than that step show the
unsigned "a new launcher is available" notice and must be downloaded again by hand.

## Making a release (`tools/release.py`)

```
python tools/release.py keygen [--key <file>]                   once per key (see "The keys"); prints the public half
python tools/release.py protect [--key <file>]                  encrypts an older key that has no passphrase
python tools/release.py files --game <clean game folder> --base https://<host>/game/ --out <upload folder>
                              [--ours <pattern>]... [--removed <path>]...
python tools/release.py sign --manifest <launcher.json now> --launcher-exe <signed exe>
                             --launcher-url https://<site>/download/ResurvariumLauncher-<version>.exe
                             [--files <upload folder>/game_files.txt] [--sections <sections.json>]
                             --out <new launcher.json> [--yes]
python tools/release.py amend --manifest <launcher.json now> --out <new launcher.json> [--sections <sections.json>]
                              [--feature-off <name>[,<from>[,<to>]]]... [--feature-on <name>]... [--packages] [--yes]
python tools/release.py verify <launcher.json> [--public-key <hex>]
```

`amend` signs the current release again without a new launcher: the same launcher, game build, file list and
packages, a higher sequence, and `entries`, `check` and `features_off` as the given `launcher.json` now has them. The
packages stay as signed (the file's unsigned `game.packages` can be saved by the control panel); `--packages` signs the
file's list instead. Before asking for the passphrase, `sign` and `amend` print every value a launcher acts on that
the new signed text changes against the current one (launcher version, URL, size and hash, game build, file list,
packages, entries, check values, features off) and ask `sign this? [y/N]`; `--yes` skips only the question.
`--feature-off victory_banner` switches that runtime feature off for every launcher; `--feature-off name,1.2.2,1.2.4`
only for those versions. A feature's name is the one its file registers (`runtime/features/`); `command_line` cannot
be switched off, because the other features' deferred work runs through it.

1. Build with `build.bat` (tests included), your `LAUNCHER_*` settings and `LAUNCHER_SIGN_THUMBPRINT=<certificate
   thumbprint>`: the build signs the proxy DLL right after its link, before `app.rc` embeds it, and then the exe
   (`cmake -S . -B build -DLAUNCHER_SIGN_THUMBPRINT=<thumbprint>`; `signtool` must find the certificate). A build that
   adds this tree as a subdirectory takes the same `-D` on its own configure. The value stays in that build folder's
   cache, so every later build there signs too until it is cleared (`-DLAUNCHER_SIGN_THUMBPRINT=`). A proxy cannot be
   signed afterwards: it is inside the exe. `sign` refuses a launcher that does not carry the signing key's public
   half in its `LAUNCHER_RELEASE_KEYS`, a development build (one that carries the text
   `NOT FOR RELEASE: development build`), and one whose embedded proxy DLL has no Authenticode signature.
2. If the build did not sign the exe itself, sign the exe with the project's Authenticode certificate.
3. `files` (only when the files change): upload the folder's content to `--base` (our files and settings files only).
4. `sign`, then `verify`. Upload the exe and any packages first, the new `launcher.json` last.

## Entries, step by step

`sections.json` holds what the next signed text shall carry after its packages (any of the three keys; a key that is
left out stays as the manifest has it, an empty list or object takes the section out of the signed text):

```json
{"entries": [{"name": "main", "host": "play.example.org", "login": 65000, "lobby": 65001, "match": [65002, 65004]},
             {"name": "low", "host": "play.example.org", "login": 27015, "lobby": 27016, "match": [27017, 27019]}],
 "check": {"timeout_ms": 1500, "pings": 4, "large_pings": 2, "large_bytes": 1200, "valid_minutes": 10,
           "loss_step": 25, "delay_step_ms": 40, "retry_days": 7},
 "features_off": []}
```

1. **Entries first, the launcher later.** `amend --sections sections.json` signs the current release again with the
   entries: the launcher it names stays the same, so no launcher updates itself; launchers that read entries start
   to use them, older ones do not see them.
   `python tools/release.py amend --manifest launcher.json --sections sections.json --out launcher.json`
2. **The release.** `sign` with the new exe keeps the sections the manifest already has:
   `python tools/release.py sign --manifest launcher.json --launcher-exe ResurvariumLauncher-1.3.0.exe
   --launcher-url https://<site>/download/ResurvariumLauncher-1.3.0.exe --out launcher.json`
3. **Switching a feature off later.** `python tools/release.py amend --manifest launcher.json --feature-off
   victory_banner --out launcher.json` (and `--feature-on victory_banner` to take it back).
4. **Checking a list.** `python tools/release.py verify launcher.json` prints the sequence, the launcher, the
   packages, the entries and the switched-off features, and fails on a wrong signature.

Each command asks for the key's passphrase and writes a new sequence. A signed list takes effect when the website
serves it; launchers read it at their next check (every start and every Play). Upload a new exe before the list that
names it. The connection check itself runs only against a server whose status answer says `"reach_probe": 1`
(a server that answers the probe on its game ports); without it launchers start through the first entry, unmeasured.

A fork that runs its own server makes its own key with `keygen` and builds its own launcher: official launchers
never accept its releases, and its launchers never accept ours.
