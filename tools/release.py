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
# what a played install collects
SKIPPED = ['game_log.txt', 'survarium_logs/*', 'temp/*', '*.bat', '*.vbs', '*.resurvarium-part']
# written only when missing: it holds the player's settings
KEPT = ['launcher.cfg']
FILE_LINE = re.compile(r'([?!]?)([0-9a-f]{64}) (\d+) (.+)')
REMOVED_LINE = re.compile(r'-(.+)')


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


def game_files(folder, skipped):
    found = []
    for root, _, names in os.walk(folder):
        for name in names:
            full = os.path.join(root, name)
            relative = os.path.relpath(full, folder).replace(os.sep, '/')
            if not any(fnmatch.fnmatch(relative, pattern) for pattern in skipped):
                found.append((relative, full))
    return sorted(found)


def make_files(folder, base, out, skipped=SKIPPED, kept=KEPT, ours=(), removed=()):
    assert base.startswith('https://') and base.endswith('/'), '--base must be https://... ending with /'
    os.makedirs(out, exist_ok=True)
    lines = ['# Resurvarium game files (tools/release.py files)', f'base {base}']
    total = 0
    listed = set()
    for relative, full in game_files(folder, skipped):
        assert safe_path(relative), relative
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
        assert safe_path(relative) and relative.lower() not in listed, f'--removed {relative}: not a free, safe path'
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
    assert len(xy) == 64, 'a public key is 128 hex digits'
    return ec.EllipticCurvePublicNumbers(int.from_bytes(xy[:32], 'big'), int.from_bytes(xy[32:], 'big'),
                                         ec.SECP256R1()).public_key()


def check_launcher(exe, key):
    data = open(exe, 'rb').read()
    if NOT_FOR_RELEASE in data:
        raise ValueError(f'{exe} is a development build (it carries the "not for release" marker)')
    if public_xy(key.public_key()).hex().encode('ascii') not in data:
        raise ValueError(f'{exe} does not carry this release key: it would refuse the manifest (LAUNCHER_RELEASE_KEYS)')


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
    text = json.dumps(body, separators=(',', ':'), ensure_ascii=True)
    check_body(text)
    return text, body


def check_body(text):
    body = json.loads(text)
    assert all(32 <= ord(letter) < 127 for letter in text), 'the signed text must be printable ASCII'
    assert body['format'] in FORMATS and isinstance(body['sequence'], int) and body['sequence'] >= 0
    assert re.fullmatch(r'\d{1,4}(\.\d{1,4}){0,3}', body['launcher_version']), body['launcher_version']
    assert body['launcher_url'].startswith('https://') and body['launcher_url'].endswith('.exe'), body['launcher_url']
    assert HEX64.fullmatch(body['launcher_sha256']) and HEX64.fullmatch(body['exe_sha256'])
    assert 0 < body['launcher_size'] <= 64 << 20
    if 'files_url' in body:
        assert body['files_url'].startswith('https://') and HEX64.fullmatch(body['files_sha256']), body['files_url']
        assert 0 < body['files_size'] <= 4 << 20, body['files_size']  # the launcher's limit
    for package in body['packages']:
        assert re.fullmatch(r'[a-z0-9-]{1,40}', package['id']) and HEX64.fullmatch(package['sha256']), package
        assert package['url'].startswith('https://') and '/patches/' in package['url'], package
    top = text[:text.find('"packages"')]
    for key in ('version', 'size', 'sha256', 'url', 'id'):  # the launcher finds a key by its first appearance
        assert f'"{key}"' not in top, key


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


def make_manifest(manifest, exe, url, key, sequence=None, files=None):
    text, body = signed_body(manifest, exe, url, int(time.time()) if sequence is None else sequence, files)
    signature = sign(text, key)
    assert verify_text(text, signature, key.public_key())
    out = {
        'launcher': body['launcher_version'],  # read by launchers before 1.0.3
        'game': {'build': manifest['game'].get('build', '0.69d'), 'exe_sha256': body['exe_sha256'],
                 'packages': manifest['game'].get('packages', [])},
        'signed': text,
        'signature': signature,
    }
    return out


def verify_file(path, public_key):
    manifest = json.load(open(path, encoding='utf-8'))
    ok = verify_text(manifest['signed'], manifest['signature'], public_key)
    check_body(manifest['signed'])
    body = json.loads(manifest['signed'])
    files = f", game files {body['files_url']}" if 'files_url' in body else ', no game file list'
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
    signing.add_argument('--files', help='game_files.txt from the files command (uploaded first): launchers check '
                                         'the game files against it and fetch our files')
    checking = commands.add_parser('verify')
    checking.add_argument('manifest')
    checking.add_argument('--public-key', help='the public half as keygen prints it (default: the --key file\'s)')
    checking.add_argument('--key', default=DEFAULT_KEY)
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
    elif args.command == 'files':
        make_files(args.game, args.base, args.out, SKIPPED + args.skip, ours=args.ours, removed=args.removed)
    elif args.command == 'sign':
        key = load_key(args.key)
        try:
            check_launcher(args.launcher_exe, key)
        except ValueError as refusal:
            sys.exit(f'refused: {refusal}')
        out = make_manifest(json.load(open(args.manifest, encoding='utf-8')), args.launcher_exe, args.launcher_url, key,
                            files=args.files)
        with open(args.out, 'w', encoding='utf-8', newline='\n') as file:
            json.dump(out, file, indent=1)
        verify_file(args.out, key.public_key())
    else:
        public = public_key_from_hex(args.public_key) if args.public_key else stored_public_key(args.key)
        sys.exit(0 if verify_file(args.manifest, public) else 1)


if __name__ == '__main__':
    main()
