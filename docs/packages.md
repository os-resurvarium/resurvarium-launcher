# Packages

A package adds or replaces game content without touching a game file: an archive the runtime shows to the game as
one more of its own archives. Packages are optional for players (the launcher's "visual patch" switch) and are only
installed when the signed release lists them.

## The archive

A package is one file in the game's own archive format, the format of `game\resources.NN.db` (it starts with the
text `little-endian`). The game mounts its archives in name order and a later one wins, so a package can replace any
file of the shipped ones (`00` to `75`). This repository holds no builder for the format. The game normally checks
the archives' RSA signature; the runtime switches that check off while packages are mounted.

## The mount table

`runtime.cfg` (beside the proxy in `game\binaries\x64`) names each package with the archive name it takes:

```
mount = resources.76.db | C:\Users\<you>\AppData\Local\Resurvarium\packages\resurvarium-1-3.db
```

Slots `76` to `99` are free for packages; the launcher fills them in the release's order. The game lists and opens
the package as if it were `game\resources.76.db` (the runtime answers its file functions); nothing is written into
the game folder. To try a package of your own, add a `mount =` line by hand and start `survarium.exe`; the log
(`log =`) says whether it mounted.

## The release entry

The signed text's `packages` (see `release.md`) lists each package as a flat object:

```json
{"id": "resurvarium-1", "version": 3, "size": 10813440, "sha256": "<64 hex>", "url": "https://<host>/patches/resurvarium-1-3.db"}
```

- `id`: `a`-`z`, `0`-`9` and `-`, at most 40 characters; `version`: a whole number, higher is newer.
- `size`: at most 256 MB; `sha256`: the file's SHA-256; `url`: `https://` only.

The launcher downloads a missing or newer package into `%LOCALAPPDATA%\Resurvarium\packages\<id>-<version>.db`,
checks its size and SHA-256, and removes older versions and packages the release no longer lists. Before the first
start with a new set of packages it runs the runtime's self-test with them; if it fails, the game starts with the
runtime's fixes alone (and the page says why), never with an unproven package.
