# Releases: the signed text and the file list

A launcher installs only what the project's **release key** signed (ECDSA P-256 over SHA-256). Whoever controls the
website or the download host can withhold an update, never push one. The private key stays on the release manager's
PC; the launcher build embeds the public half from its `LAUNCHER_RELEASE_KEY` setting (README.md, "Your own
server"). A build without one accepts no release.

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

A refused release is logged once per reason in `session\launcher.log` as `signed release refused (<reason>: <detail>)`:

| Reason | Meaning |
|---|---|
| `no_key` | the build has no release key (`LAUNCHER_RELEASE_KEY`): it accepts no release |
| `unsigned` | `signed` or `signature` is empty |
| `malformed_signature` | the signature is not 64 bytes of base64 |
| `signature_mismatch` | signed with another key, or the text changed after signing |
| `format` | a `format` this launcher does not read (a newer launcher is needed) |
| `malformed` | the signed text is not ASCII up to 64 KB, or a field is missing or wrong (the detail names it) |
| `rollback` | a lower `sequence` than this PC accepted before |

`tests/test_release_roundtrip.py` signs with `release.py` and a test key and checks each reason with the C++
verifier (`release_check`, built with the tests).

## The file list

UTF-8 text, one entry per line, `#` lines are comments:

```
base https://<host>/<folder>/
<sha256> <size> <path>      a game file: taken from the player's Steam copy, downloaded only when that differs
?<sha256> <size> <path>     a file the player's settings change: written only when missing, never compared
!<sha256> <size> <path>     one of our files: written in the launcher's own game folders only, never expected in Steam's
-<path>                     a file a release no longer needs: deleted from the launcher's own game folders
```

Every file is served at `base` + its SHA-256. Paths are relative to the game folder, `/` between folders; a path
with a drive or stream (`:`), `\`, an empty, `.` or `..` part, a trailing dot or space, a control character or a
duplicate (letter case ignored) refuses the whole list (`src/app/file_list.cpp`, the same rule in `release.py`).

**Rolling out format 2.** A format-1 launcher refuses a format-2 text, and with it the self-update the text names.
So a launcher that reads format 2 (1.2.0 and later) is first released inside a format-1 text; every launcher
updates itself to it. Only then may a release carry `!` or `-` lines. Launchers older than that step show the
unsigned "a new launcher is available" notice and must be downloaded again by hand.

## Making a release (`tools/release.py`)

```
python tools/release.py keygen                                  once: the key pair; prints the public half
python tools/release.py files --game <clean game folder> --base https://<host>/game/ --out <upload folder>
                              [--ours <pattern>]... [--removed <path>]...
python tools/release.py sign --manifest <launcher.json now> --launcher-exe <signed exe>
                             --launcher-url https://<site>/download/ResurvariumLauncher-<version>.exe
                             [--files <upload folder>/game_files.txt] --out <new launcher.json>
python tools/release.py verify <launcher.json> [--public-key <hex>]
```

1. Build with `build.bat` (tests included) and your `LAUNCHER_*` settings. `sign` refuses a launcher that does not
   carry the signing key's public half, and a development build: one that carries the text
   `NOT FOR RELEASE: development build` (put it into a build of your own that must never ship).
2. Sign the exe with the project's Authenticode certificate (the launcher exe; the proxy DLL is inside it).
3. `files` (only when the game files change): upload the folder's content to `--base`.
4. `sign`, then `verify`. Upload the exe and any packages first, the new `launcher.json` last.

A fork that runs its own server makes its own key with `keygen` and builds its own launcher: official launchers
never accept its releases, and its launchers never accept ours.
