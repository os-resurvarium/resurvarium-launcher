#!/usr/bin/env python3
"""Signs what the launcher may install: keys, the game's file list, launcher.json (docs/release.md)."""
import argparse
import base64
import fnmatch
import getpass
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import time

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_KEY = os.path.join(os.path.expanduser('~'), '.resurvarium', 'release_key.pem')
# automation only: an interactive run asks for the passphrase without echo
PASSPHRASE_VARIABLE = 'RESURVARIUM_RELEASE_PASSPHRASE'
MIN_PASSPHRASE = 16  # the key file's KDF is PBKDF2: a long passphrase (several random words) carries it
NOT_FOR_RELEASE = b'NOT FOR RELEASE: development build'
FORMATS = (1, 2)  # 2: the file list may hold "!" and "-" lines
HEX64 = re.compile(r'[0-9a-f]{64}')
EXE = 'game/binaries/x64/survarium.exe'
LAYOUT_H = os.path.join(HERE, '..', 'src', 'app', 'layout.h')
# what a played install collects
SKIPPED = ['game_log.txt', 'survarium_logs/*', 'temp/*', '*.bat', '*.vbs']
# written only when missing: it holds the player's settings
KEPT = ['launcher.cfg']
FILE_LINE = re.compile(r'([?!]?)([0-9a-f]{64}) (\d+) (.+)')
REMOVED_LINE = re.compile(r'-(.+)')
# the sections after the packages (docs/release.md): launchers up to 1.2.1 stop reading at the packages' "]"
ENTRIES_FORMAT = 1
ENTRIES_MAX, MATCH_PORTS_MAX = 8, 16
ENTRY_NAME = re.compile(r'[a-z0-9_-]{1,20}')
HOST_NAME = re.compile(r'[A-Za-z0-9.-]{1,253}')
FEATURE_NAME = re.compile(r'[a-z0-9_]{1,40}')
VERSION = re.compile(r'\d{1,4}(\.\d{1,4}){0,3}')
CHECK_RANGES = {'timeout_ms': (200, 10000), 'pings': (1, 16), 'large_pings': (0, 8), 'large_bytes': (64, 1232),
                'valid_minutes': (0, 1440), 'loss_step': (1, 100), 'delay_step_ms': (1, 1000), 'retry_days': (0, 365)}


class Refused(ValueError):
    """A value release.py will not write or sign: raised by require(), never skipped (unlike assert under python -O)."""


def require(condition, what):
    if not condition:
        raise Refused(str(what))


def safe_path(relative):
    """The same rule as safe_path in src/app/file_list.cpp."""
    parts = relative.split('/')
    return (not re.search(r'[\x00-\x1f\x7f:\\]', relative) and relative and len(relative) <= 400 and
            all(part and part not in ('.', '..') and part[-1] not in '. ' for part in parts))


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as file:
        for chunk in iter(lambda: file.read(4 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


def read_layout(path=LAYOUT_H):
    """The lists of src/app/layout.h, the launcher's one definition of the game's files and its own:
    {name: [str] or str or int}."""
    with open(path, encoding='utf-8') as file:
        text = file.read()
    layout = {name: value for name, value in re.findall(r'constexpr char (\w+)\[\] = "([^"]*)";', text)}
    layout.update({name: int(value) for name, value in re.findall(r'constexpr int (\w+) = (\d+);', text)})
    for name, body in re.findall(r'constexpr const char\* (\w+)\[\] = \{([^}]*)\};', text):
        items = [item.strip() for item in body.split(',') if item.strip()]
        layout[name] = [item[1:-1] if item.startswith('"') else layout[item] for item in items]
    return layout


LAYOUT = read_layout()


def launcher_path(relative):
    """One of the launcher's own files in its game folder (owned::launcher_path, the same rule)."""
    lower = relative.lower()
    return lower in LAYOUT['LAUNCHER_FILES'] or lower.endswith(tuple(LAYOUT['LAUNCHER_ENDINGS']))


def layout_path(relative):
    """In the places of the layout every 0.69d install has (layout.h): what `files` and `known` look at in a clean
    install. Not the launcher's rule: that is the exact list of known_files.h (game_path)."""
    lower = relative.lower()
    if launcher_path(lower) and lower != LAYOUT['PROXY']:
        return False
    archive = re.fullmatch(r'game/resources\.(\d\d)\.db', lower)
    return (lower in LAYOUT['GAME_TOP_FILES'] or any(lower.startswith(f'game/{folder}/') for folder in LAYOUT['GAME_FOLDERS'])
            or (archive is not None and int(archive[1]) <= LAYOUT['LAST_ARCHIVE']))


KNOWN_H = os.path.join(HERE, '..', 'src', 'app', 'known_files.h')
KNOWN_LINE = re.compile(r'\{"([^"]+)", (\d+), "([0-9a-f]{64})"\}')


def read_known(path=KNOWN_H):
    """The files of the final install as src/app/known_files.h lists them: [(path, size, sha256)]."""
    with open(path, encoding='utf-8') as file:
        return [(name, int(size), sha256) for name, size, sha256 in KNOWN_LINE.findall(file.read())]


KNOWN = {name.lower(): (name, size, sha256) for name, size, sha256 in (read_known() if os.path.exists(KNOWN_H) else [])}


def game_path(relative):
    """One of the game's own files: on the exact list of the final install's files (owned::game_path, the same rule)."""
    lower = relative.lower()
    return lower in KNOWN and (not launcher_path(lower) or lower == LAYOUT['PROXY'])


def game_files(folder, skipped):
    """The game's files in a clean install by the layout: whatever else lies there (notes, tools, other projects) is
    never listed."""
    found = []
    for root, _, names in os.walk(folder):
        for name in names:
            full = os.path.join(root, name)
            relative = os.path.relpath(full, folder).replace(os.sep, '/')
            if layout_path(relative) and not any(fnmatch.fnmatch(relative, pattern) for pattern in skipped):
                found.append((relative, full))
    return sorted(found)


STEAM_PAYLOAD_MAGIC = 0x71F617D0  # a depot manifest's ContentManifestPayload section
STEAM_DIRECTORY_FLAG = 64


def protobuf_fields(data):
    """(field number, value) of a protobuf message: varints as int, length-delimited values as bytes."""
    def varint(at):
        value, shift = 0, 0
        while True:
            byte = data[at]
            at += 1
            value |= (byte & 0x7F) << shift
            if not byte & 0x80:
                return value, at
            shift += 7

    at = 0
    while at < len(data):
        key, at = varint(at)
        wire = key & 7
        if wire == 0:
            value, at = varint(at)
        elif wire == 2:
            length, at = varint(at)
            value, at = data[at:at + length], at + length
        elif wire in (1, 5):
            size = 8 if wire == 1 else 4
            value, at = data[at:at + size], at + size
        else:
            raise Refused(f'a depot manifest field of wire type {wire}')
        yield key >> 3, value


def steam_manifest_files(path):
    """The files a Steam depot manifest installs: [(name as Steam has it, '/' between folders, size, SHA-1)]."""
    with open(path, 'rb') as file:
        data = file.read()
    magic, length = struct.unpack_from('<II', data, 0)
    require(magic == STEAM_PAYLOAD_MAGIC, f'{path}: not a depot manifest payload ({magic:#x})')
    found = []
    for number, mapping in protobuf_fields(data[8:8 + length]):
        if number != 1:  # FileMapping
            continue
        values = dict(protobuf_fields(mapping))
        if values.get(3, 0) & STEAM_DIRECTORY_FLAG or 1 not in values:
            continue
        name = values[1].decode('utf-8').replace('\\', '/')
        require(safe_path(name), f'{path}: {name!r} is no safe path')
        found.append((name, values.get(2, 0), values.get(5, b'').hex()))
    return sorted(found)


def sha1_file(path):
    digest = hashlib.sha1()
    with open(path, 'rb') as file:
        for chunk in iter(lambda: file.read(4 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


def make_known(manifest, folder, out=KNOWN_H, origin=''):
    """src/app/known_files.h: the files of Steam's depot manifest of the final build, each checked in `folder` (only
    read) against Steam's size and SHA-1 before its SHA-256 is taken. One that does not match stops it."""
    entries = []
    for name, size, sha1 in steam_manifest_files(manifest):
        full = os.path.join(folder, *name.split('/'))
        require(os.path.isfile(full) and os.path.getsize(full) == size and sha1_file(full) == sha1,
                f'{full} is not the file Steam lists (size {size}, SHA-1 {sha1}): nothing written')
        entries.append((name, size, sha256_file(full)))
    require(any(name.lower() == EXE for name, _, _ in entries), f'{manifest}: no {EXE}')
    lines = [f'    {{"{name}", {size}, "{sha256}"}},' for name, size, sha256 in entries]
    text = ('// The files of the final Survarium install (0.69d): the launcher takes these into its game folder, by\n'
            '// exact name, and nothing else. Generated by tools/release.py known from Steam\'s depot manifest, each\n'
            f'// file checked against its SHA-1 there; do not edit. Source: {origin or os.path.basename(manifest)}.\n'
            '#pragma once\n\nnamespace known_files {\n\nstruct File {\n    const char* path;\n    long long size;\n'
            '    const char* sha256;\n};\n\n// clang-format off\nconstexpr File FILES[] = {\n' + '\n'.join(lines) +
            '\n};\n// clang-format on\n\n}  // namespace known_files\n')
    with open(out, 'w', encoding='utf-8', newline='\n') as file:
        file.write(text)
    print(f'{len(entries)} files -> {out}')
    return entries


def make_files(folder, base, out, skipped=SKIPPED, kept=KEPT, ours=(), removed=()):
    require(base.startswith('https://') and base.endswith('/'), '--base must be https://... ending with /')
    os.makedirs(out, exist_ok=True)
    lines = ['# Resurvarium game files (tools/release.py files)', f'base {base}']
    total = 0
    listed = set()
    for relative, full in game_files(folder, skipped):
        require(safe_path(relative), relative)
        sha256, size = sha256_file(full), os.path.getsize(full)
        marker = '?' if relative in kept else '!' if any(fnmatch.fnmatch(relative, pattern) for pattern in ours) else ''
        lines.append(f'{marker}{sha256} {size} {relative}')
        listed.add(relative.lower())
        total += size
        target = os.path.join(out, sha256)
        if marker and not os.path.exists(target):  # never a game file: launchers take those from the player's copy
            shutil.copyfile(full, target)
        print(f'{size:>12} {marker or " "}{relative}')
    for relative in removed:
        require(safe_path(relative) and relative.lower() not in listed, f'--removed {relative}: not a free, safe path')
        lines.append(f'-{relative}')
    text = '\n'.join(lines) + '\n'
    list_sha256 = hashlib.sha256(text.encode('utf-8')).hexdigest()
    for name in ('game_files.txt', list_sha256):
        with open(os.path.join(out, name), 'w', encoding='utf-8', newline='\n') as file:
            file.write(text)
    print(f'{len(lines) - 2} files, {total / 2 ** 30:.2f} GB; list {list_sha256} -> upload {out} to {base}')
    return text


def read_files(path):
    """-> (text, base, {relative path: sha256}, format it needs)"""
    with open(path, encoding='utf-8', newline='') as file:
        text = file.read()
    base = next(line[5:] for line in text.splitlines() if line.startswith('base '))
    entries = {}
    markers = False
    for line in text.splitlines():
        found = FILE_LINE.fullmatch(line)
        if found:
            entries[found[4]] = found[2]
            markers = markers or found[1] == '!'
        elif REMOVED_LINE.fullmatch(line):
            markers = True
    return text, base, entries, 2 if markers else 1


def public_xy(public_key):
    numbers = public_key.public_numbers()
    return numbers.x.to_bytes(32, 'big') + numbers.y.to_bytes(32, 'big')


def passphrase(prompt, new=False):
    """From RESURVARIUM_RELEASE_PASSPHRASE when set, else asked (twice for a new one)."""
    given = os.environ.get(PASSPHRASE_VARIABLE)
    if given is None:
        given = getpass.getpass(prompt)
        if new and getpass.getpass('the same passphrase again: ') != given:
            sys.exit('the two passphrases differ')
    if new and len(given) < MIN_PASSPHRASE:
        sys.exit(f'a passphrase of at least {MIN_PASSPHRASE} characters, please (several random words)')
    return given.encode('utf-8')


def write_key(path, key, secret):
    """PKCS#8 PEM encrypted with the passphrase (PBES2: PBKDF2-HMAC-SHA256 and AES-256-CBC); never replaces a file."""
    pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                            serialization.BestAvailableEncryption(secret))
    with open(path, 'xb') as file:
        file.write(pem)


def write_public(path, key):
    public = public_xy(key.public_key()).hex()
    with open(path + '.pub.txt', 'w', newline='\n') as file:
        file.write(public + '\n')
    return public


def keygen(path):
    if os.path.exists(path):
        sys.exit(f'{path} exists: a new key would lock out every launcher built with the old one')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    secret = passphrase(f'a new passphrase for {path}: ', new=True)
    key = ec.generate_private_key(ec.SECP256R1())
    write_key(path, key, secret)
    public = write_public(path, key)
    print(f'release key: {path}, encrypted with your passphrase (back up both, apart)\n'
          f'public half (one of LAUNCHER_RELEASE_KEYS of your launcher build):\n{public}')


def protect(path):
    """Encrypts a key that keygen of launcher 1.2.0 or older wrote without a passphrase, in place."""
    with open(path, 'rb') as file:
        pem = file.read()
    if b'ENCRYPTED' in pem:
        sys.exit(f'{path} already has a passphrase')
    key = serialization.load_pem_private_key(pem, password=None)
    secret = passphrase(f'a new passphrase for {path}: ', new=True)
    fresh = path + '.new'
    write_key(fresh, key, secret)
    with open(fresh, 'rb') as file:
        again = serialization.load_pem_private_key(file.read(), password=secret)
    if public_xy(again.public_key()) != public_xy(key.public_key()):
        os.remove(fresh)
        sys.exit('the encrypted copy does not read back: nothing changed')
    os.replace(fresh, path)
    print(f'{path} is now encrypted with your passphrase (same key: {public_xy(key.public_key()).hex()})')


def load_key(path):
    with open(path, 'rb') as file:
        pem = file.read()
    if b'ENCRYPTED' not in pem:
        print(f'warning: {path} has no passphrase; encrypt it with: release.py protect --key {path}', file=sys.stderr)
        return serialization.load_pem_private_key(pem, password=None)
    try:
        return serialization.load_pem_private_key(pem, password=passphrase(f'passphrase of {path}: '))
    except ValueError:
        sys.exit(f'{path}: wrong passphrase')


def stored_public_key(path):
    """The public half keygen wrote beside the key, so verifying needs no passphrase; else from the key itself."""
    if os.path.exists(path + '.pub.txt'):
        with open(path + '.pub.txt', encoding='ascii') as file:
            return public_key_from_hex(file.read())
    return load_key(path).public_key()


def public_key_from_hex(text):
    xy = bytes.fromhex(text.strip())
    require(len(xy) == 64, 'a public key is 128 hex digits')
    return ec.EllipticCurvePublicNumbers(int.from_bytes(xy[:32], 'big'), int.from_bytes(xy[32:], 'big'),
                                         ec.SECP256R1()).public_key()


def embedded_images(data):
    """(offset, certificate table offset, its size) of every PE image inside `data` after the file's own header: the
    proxy DLL the launcher writes into its game folder is one (app.rc embeds it)."""
    images = []
    at = data.find(b'MZ', 1)
    while at > 0:
        if at + 0x40 <= len(data):
            pe = at + struct.unpack_from('<I', data, at + 0x3C)[0]
            magic = struct.unpack_from('<H', data, pe + 24)[0] if pe + 26 <= len(data) else 0
            if data[pe:pe + 4] == b'PE\0\0' and magic in (0x10B, 0x20B):
                directory = pe + 24 + (112 if magic == 0x20B else 96) + 4 * 8  # IMAGE_DIRECTORY_ENTRY_SECURITY
                if directory + 8 <= len(data):
                    images.append((at, *struct.unpack_from('<II', data, directory)))
        at = data.find(b'MZ', at + 2)
    return images


def check_proxy_signed(data):
    """Every embedded image (the proxy) carries an Authenticode signature: a WIN_CERTIFICATE of PKCS#7 signed data."""
    images = embedded_images(data)
    if not images:
        raise ValueError('it carries no embedded proxy DLL')
    for start, table, size in images:
        header = data[start + table:start + table + 8] if table and size >= 8 else b''
        length, revision, kind = struct.unpack('<IHH', header) if len(header) == 8 else (0, 0, 0)
        if not (8 <= length <= size and revision == 0x0200 and kind == 0x0002):
            raise ValueError(f'the proxy DLL embedded at {start:#x} has no Authenticode signature: build the release '
                             'with LAUNCHER_SIGN_THUMBPRINT set, so the proxy is signed before it is embedded '
                             '(docs/release.md)')


def check_launcher(exe, key):
    """`key`: the release key or its public half."""
    data = open(exe, 'rb').read()
    public = key.public_key() if hasattr(key, 'public_key') else key
    if NOT_FOR_RELEASE in data:
        raise ValueError(f'{exe} is a development build (it carries the "not for release" marker)')
    if public_xy(public).hex().encode('ascii') not in data:
        raise ValueError(f'{exe} does not carry this release key: it would refuse the manifest (LAUNCHER_RELEASE_KEYS)')
    check_proxy_signed(data)


# what the confirmation before signing shows: everything a launcher acts on
SHOWN = ('launcher_version', 'launcher_url', 'launcher_size', 'launcher_sha256', 'exe_sha256', 'files_url', 'packages',
         'entries', 'check', 'features_off')


def changes(signed_text, body):
    """Lines naming each value the new signed body changes against the currently signed text, with both values."""
    try:
        old = json.loads(signed_text) if signed_text else {}
    except ValueError:
        old = {}
    lines = []
    for key in SHOWN:
        before, after = old.get(key), body.get(key)
        if before != after:
            lines.append(f'{key}:\n  signed now: {json.dumps(before)}\n  to sign:    {json.dumps(after)}')
    return lines


def confirm(manifest, body, yes=False):
    """Shows what signing changes against the current release and asks before the passphrase; --yes skips the
    question (automation), never the listing."""
    lines = changes(manifest.get('signed', ''), body)
    print('what this signature changes against the current release:')
    print('\n'.join(lines) if lines else '  nothing a launcher acts on (only the sequence)')
    if not yes and input('sign this? [y/N] ').strip().lower() not in ('y', 'yes'):
        sys.exit('nothing signed')


def exe_version(path):
    data = open(path, 'rb').read()
    at = data.find(struct.pack('<I', 0xFEEF04BD))
    if at < 0:
        sys.exit(f'{path}: no version resource')
    major_minor, build_private = struct.unpack_from('<II', data, at + 8)
    parts = [major_minor >> 16, major_minor & 0xFFFF, build_private >> 16]
    return '.'.join(str(part) for part in parts)


def signed_body(manifest, exe, url, sequence, files=None):
    data = open(exe, 'rb').read()
    game = manifest['game']
    packages = []
    for package in game.get('packages', []):
        packages.append({key: package[key] for key in ('id', 'version', 'size', 'sha256', 'url')})
    # flat, unique keys before the packages: the launcher's small reader finds a key by its first appearance
    body = {
        'format': 1,
        'sequence': sequence,
        'launcher_version': exe_version(exe),
        'launcher_url': url,
        'launcher_size': len(data),
        'launcher_sha256': hashlib.sha256(data).hexdigest(),
        'exe_sha256': game['exe_sha256'],
    }
    if files:
        text, base, entries, body['format'] = read_files(files)
        raw = text.encode('utf-8')
        body['exe_sha256'] = entries[EXE]  # a patched exe moves the build with it
        body['files_url'] = base + hashlib.sha256(raw).hexdigest()
        body['files_size'] = len(raw)
        body['files_sha256'] = hashlib.sha256(raw).hexdigest()
    body['packages'] = packages
    add_sections(body, manifest)
    text = json.dumps(body, separators=(',', ':'), ensure_ascii=True)
    check_body(text)
    return text, body


def add_sections(body, manifest):
    """The manifest's entries, check values and switched-off features, after the packages; an empty one is left out."""
    for key in ('entries_format', 'entries', 'check', 'features_off'):
        body.pop(key, None)
    entries = [{key: entry[key] for key in ('name', 'host', 'login', 'lobby', 'match')}
               for entry in manifest.get('entries', [])]
    switches = [{key: switch[key] for key in ('name', 'from', 'to') if key in switch}
                for switch in manifest.get('features_off', [])]
    if entries:
        body['entries_format'] = ENTRIES_FORMAT  # a launcher that reads another shape plays through its build's server
    for key, value in (('entries', entries), ('check', dict(manifest.get('check', {}))), ('features_off', switches)):
        if value:
            body[key] = value


def whole(value, lowest, highest):
    return isinstance(value, int) and not isinstance(value, bool) and lowest <= value <= highest


def check_sections(body):
    entries = body.get('entries', [])
    require(body.get('entries_format', ENTRIES_FORMAT) == ENTRIES_FORMAT, 'entries_format')
    require(len(entries) <= ENTRIES_MAX and len({entry['name'] for entry in entries}) == len(entries), 'entries')
    for entry in entries:
        require(ENTRY_NAME.fullmatch(entry['name']) and HOST_NAME.fullmatch(entry['host']), entry)
        require(whole(entry['login'], 1, 65535) and whole(entry['lobby'], 1, 65535), entry)
        require(0 < len(entry['match']) <= MATCH_PORTS_MAX and all(whole(port, 1, 65535) for port in entry['match']), entry)
    for key, value in body.get('check', {}).items():
        require(key in CHECK_RANGES and whole(value, *CHECK_RANGES[key]), f'check.{key}')
    for switch in body.get('features_off', []):
        require(FEATURE_NAME.fullmatch(switch['name']), switch)
        require(all(VERSION.fullmatch(switch[bound]) for bound in ('from', 'to') if bound in switch), switch)


def check_body(text):
    body = json.loads(text)
    require(all(32 <= ord(letter) < 127 for letter in text), 'the signed text must be printable ASCII')
    require(body['format'] in FORMATS and isinstance(body['sequence'], int) and body['sequence'] >= 0, 'format and sequence')
    require(re.fullmatch(r'\d{1,4}(\.\d{1,4}){0,3}', body['launcher_version']), body['launcher_version'])
    require(body['launcher_url'].startswith('https://') and body['launcher_url'].endswith('.exe'), body['launcher_url'])
    require(HEX64.fullmatch(body['launcher_sha256']) and HEX64.fullmatch(body['exe_sha256']), 'launcher_sha256 and exe_sha256')
    require(0 < body['launcher_size'] <= 64 << 20, 'launcher_size')
    if 'files_url' in body:
        require(body['files_url'].startswith('https://') and HEX64.fullmatch(body['files_sha256']), body['files_url'])
        require(0 < body['files_size'] <= 4 << 20, body['files_size'])  # the launcher's limit
    for package in body['packages']:
        require(re.fullmatch(r'[a-z0-9-]{1,40}', package['id']) and HEX64.fullmatch(package['sha256']), package)
        require(package['url'].startswith('https://') and '/patches/' in package['url'], package)
    top = text[:text.find('"packages"')]
    for key in ('version', 'size', 'sha256', 'url', 'id'):  # the launcher finds a key by its first appearance
        require(f'"{key}"' not in top, key)
    check_sections(body)
    for key in ('entries_format', 'entries', 'check', 'features_off'):  # after the packages: older launchers stop there
        require(f'"{key}"' not in top, key)


def sign(text, key):
    r, s = decode_dss_signature(key.sign(text.encode('ascii'), ec.ECDSA(hashes.SHA256())))
    return base64.b64encode(r.to_bytes(32, 'big') + s.to_bytes(32, 'big')).decode('ascii')


def verify_text(text, signature, public_key):
    raw = base64.b64decode(signature)
    if len(raw) != 64:
        return False
    der = encode_dss_signature(int.from_bytes(raw[:32], 'big'), int.from_bytes(raw[32:], 'big'))
    try:
        public_key.verify(der, text.encode('ascii'), ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def signed_manifest(manifest, text, body, key):
    """launcher.json around a signed text: the unsigned fields old launchers read, and the next release's inputs."""
    signature = sign(text, key)
    require(verify_text(text, signature, key.public_key()), 'the new signature does not verify')
    out = {
        'launcher': body['launcher_version'],  # read by launchers before 1.0.3
        'game': {'build': manifest['game'].get('build', '0.69d'), 'exe_sha256': body['exe_sha256'],
                 'packages': body['packages']},  # as signed: the next sign starts from these
        'signed': text,
        'signature': signature,
    }
    for section in ('entries', 'check', 'features_off'):  # kept beside the signed text: sign and amend read them
        if manifest.get(section):
            out[section] = manifest[section]
    return out


def make_manifest(manifest, exe, url, key, sequence=None, files=None):
    text, body = signed_body(manifest, exe, url, int(time.time()) if sequence is None else sequence, files)
    return signed_manifest(manifest, text, body, key)


def amended_body(manifest, sequence=None, packages=False):
    """The current signed text with the manifest's entries, check values and feature switches, and a higher sequence.

    The launcher, the game build, the file list and the packages stay as signed: the manifest's unsigned package list
    (which the control panel can save) is taken only with `packages`."""
    check_body(manifest['signed'])
    body = json.loads(manifest['signed'])
    body['sequence'] = max(int(time.time()), body['sequence'] + 1) if sequence is None else sequence
    if packages:
        body['packages'] = [{name: package[name] for name in ('id', 'version', 'size', 'sha256', 'url')}
                            for package in manifest['game'].get('packages', [])]
    add_sections(body, manifest)
    text = json.dumps(body, separators=(',', ':'), ensure_ascii=True)
    check_body(text)
    return text, body


def amend_manifest(manifest, key, sequence=None, packages=False):
    text, body = amended_body(manifest, sequence, packages)
    return signed_manifest(manifest, text, body, key)


def take_sections(manifest, path):
    """Replaces the manifest's entries, check values and feature switches by those of a JSON file (only the keys it has)."""
    with open(path, encoding='utf-8') as file:
        sections = json.load(file)
    unknown = sorted(set(sections) - {'entries', 'check', 'features_off'})
    if unknown:
        raise ValueError(f'{path}: only "entries", "check" and "features_off" belong here, not {", ".join(unknown)}')
    manifest.update(sections)


def switch_feature(manifest, name, first=None, last=None, on=False):
    """Puts a feature on the manifest's switched-off list (for launchers `first` to `last`), or takes it off it."""
    switches = [switch for switch in manifest.get('features_off', []) if switch['name'] != name]
    if not on:
        bounds = {bound: value for bound, value in (('from', first), ('to', last)) if value}
        switches.append({'name': name, **bounds})
    manifest['features_off'] = switches


def verify_file(path, public_key):
    manifest = json.load(open(path, encoding='utf-8'))
    ok = verify_text(manifest['signed'], manifest['signature'], public_key)
    check_body(manifest['signed'])
    body = json.loads(manifest['signed'])
    files = f", game files {body['files_url']}" if 'files_url' in body else ', no game file list'
    entries = ', '.join(f"{entry['name']} {entry['host']}:{entry['login']}" for entry in body.get('entries', []))
    off = ', '.join(switch['name'] + ''.join(f" {bound} {switch[bound]}" for bound in ('from', 'to') if bound in switch)
                    for switch in body.get('features_off', []))
    files += f"; entries: {entries or 'none'}; features off: {off or 'none'}"
    print(f"{path}: signature {'OK' if ok else 'BAD'}; format {body['format']}, "
          f"sequence {body['sequence']} "
          f"({time.strftime('%Y-%m-%d %H:%M', time.localtime(body['sequence']))}), launcher {body['launcher_version']} "
          f"{body['launcher_url']}, {len(body['packages'])} package(s){files}")
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    commands = parser.add_subparsers(dest='command', required=True)
    generate = commands.add_parser('keygen', help=f'a new key pair, encrypted (passphrase: asked, or {PASSPHRASE_VARIABLE})')
    generate.add_argument('--key', default=DEFAULT_KEY)
    protecting = commands.add_parser('protect', help='encrypt a key that has no passphrase yet, in place')
    protecting.add_argument('--key', default=DEFAULT_KEY)
    signing = commands.add_parser('sign')
    signing.add_argument('--key', default=DEFAULT_KEY)
    signing.add_argument('--manifest', required=True, help="the current launcher.json (game build and packages)")
    signing.add_argument('--launcher-exe', required=True)
    signing.add_argument('--launcher-url', required=True, help='where the exe is served: a new name per version')
    signing.add_argument('--out', required=True)
    signing.add_argument('--sections', help='a JSON file with "entries", "check" and / or "features_off": they '
                                            'replace the manifest\'s before signing')
    signing.add_argument('--files', help='game_files.txt from the files command (uploaded first): launchers check '
                                         'the game files against it and fetch our files')
    amending = commands.add_parser('amend', help='sign the current release again without a new launcher: its '
                                                 'entries, check values and feature switches as the manifest now has '
                                                 'them; the signed packages stay unless --packages')
    amending.add_argument('--key', default=DEFAULT_KEY)
    amending.add_argument('--manifest', required=True, help='the current launcher.json, edited where it changes')
    amending.add_argument('--out', required=True)
    amending.add_argument('--sections', help='a JSON file with "entries", "check" and / or "features_off": they '
                                             'replace the manifest\'s before signing')
    amending.add_argument('--feature-off', action='append', default=[], metavar='NAME[,FROM[,TO]]',
                          help='switch a runtime feature off, for all launchers or for versions FROM to TO')
    amending.add_argument('--feature-on', action='append', default=[], metavar='NAME',
                          help='take a feature off the switched-off list')
    amending.add_argument('--packages', action='store_true',
                          help="sign the manifest's package list (game.packages) instead of keeping the signed one")
    for command in (signing, amending):
        command.add_argument('--yes', action='store_true',
                             help='sign without asking after the list of changes (automation; the list is printed)')
    checking = commands.add_parser('verify')
    checking.add_argument('manifest')
    checking.add_argument('--public-key', help='the public half as keygen prints it (default: the --key file\'s)')
    checking.add_argument('--key', default=DEFAULT_KEY)
    knowing = commands.add_parser('known', help="src/app/known_files.h from Steam's depot manifest of the final build")
    knowing.add_argument('--manifest', required=True, help='<Steam>/depotcache/<depot>_<manifest id>.manifest')
    knowing.add_argument('--game', required=True, help='the installed game folder (only read): each file checked')
    knowing.add_argument('--origin', default='', help='where the list came from, for the header (depot, manifest, build)')
    listing = commands.add_parser('files')
    listing.add_argument('--game', required=True, help='a clean game folder (the one with launcher.cfg)')
    listing.add_argument('--base', required=True, help='https address the upload folder is served from, ending in /')
    listing.add_argument('--out', required=True,
                         help='the upload folder: our files and settings files under their SHA-256 names, never the game')
    listing.add_argument('--skip', action='append', default=[], help='another path pattern to leave out')
    listing.add_argument('--ours', action='append', default=[],
                         help='a path pattern of our own files ("!": only in the launchers\' own game folders)')
    listing.add_argument('--removed', action='append', default=[],
                         help='a path a release no longer needs ("-": deleted from the launchers\' own folders)')
    args = parser.parse_args()
    if args.command == 'keygen':
        keygen(args.key)
    elif args.command == 'protect':
        protect(args.key)
    elif args.command == 'known':
        make_known(args.manifest, args.game, origin=args.origin)
    elif args.command == 'files':
        make_files(args.game, args.base, args.out, SKIPPED + args.skip, ours=args.ours, removed=args.removed)
    elif args.command == 'sign':
        try:
            check_launcher(args.launcher_exe, stored_public_key(args.key))
        except ValueError as refusal:
            sys.exit(f'refused: {refusal}')
        manifest = json.load(open(args.manifest, encoding='utf-8'))
        if args.sections:
            try:
                take_sections(manifest, args.sections)
            except ValueError as refusal:
                sys.exit(f'refused: {refusal}')
        text, body = signed_body(manifest, args.launcher_exe, args.launcher_url, int(time.time()), args.files)
        confirm(manifest, body, args.yes)
        key = load_key(args.key)
        out = signed_manifest(manifest, text, body, key)
        with open(args.out, 'w', encoding='utf-8', newline='\n') as file:
            json.dump(out, file, indent=1)
        verify_file(args.out, key.public_key())
    elif args.command == 'amend':
        manifest = json.load(open(args.manifest, encoding='utf-8'))
        if args.sections:
            try:
                take_sections(manifest, args.sections)
            except ValueError as refusal:
                sys.exit(f'refused: {refusal}')
        for name in args.feature_on:
            switch_feature(manifest, name, on=True)
        for switch in args.feature_off:
            name, first, last = (switch.split(',') + ['', ''])[:3]
            switch_feature(manifest, name, first, last)
        text, body = amended_body(manifest, packages=args.packages)
        confirm(manifest, body, args.yes)
        key = load_key(args.key)
        out = signed_manifest(manifest, text, body, key)
        with open(args.out, 'w', encoding='utf-8', newline='\n') as file:
            json.dump(out, file, indent=1)
        verify_file(args.out, key.public_key())
    else:
        public = public_key_from_hex(args.public_key) if args.public_key else stored_public_key(args.key)
        sys.exit(0 if verify_file(args.manifest, public) else 1)


if __name__ == '__main__':
    try:
        main()
    except Refused as refusal:
        sys.exit(f'refused: {refusal}')
