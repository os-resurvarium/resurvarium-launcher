"""release.py: the game's file list (files) and a signed release that names it (sign --files).

    python -m unittest discover -s tests
"""
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import release  # noqa: E402
from cryptography.hazmat.primitives import serialization  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402

BASE = 'https://dl.example.org/game/'
BACKSLASH = chr(92)
PASSPHRASE = 'correct horse battery staple'  # TEST ONLY


def with_passphrase(secret=PASSPHRASE):
    return mock.patch.dict(os.environ, {release.PASSPHRASE_VARIABLE: secret})


def embedded(key):
    """How a build carries the key: its hex text (LAUNCHER_RELEASE_KEYS)."""
    return release.public_xy(key.public_key()).hex().encode('ascii')


def proxy_image(signed=True):
    """A minimal 64-bit PE image as the launcher embeds its proxy: with a PKCS#7 WIN_CERTIFICATE, or without one."""
    header = bytearray(0x40)
    header[0:2] = b'MZ'
    struct.pack_into('<I', header, 0x3C, 0x40)
    optional = bytearray(240)
    struct.pack_into('<H', optional, 0, 0x20B)
    size = 0x40 + 24 + len(optional)
    if signed:
        struct.pack_into('<II', optional, 112 + 4 * 8, size, 16)  # the security directory: where the table is
    certificate = struct.pack('<IHH', 16, 0x0200, 0x0002) + b'\0' * 8 if signed else b''
    return bytes(header) + b'PE\0\0' + b'\0' * 20 + bytes(optional) + certificate


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as file:
        file.write(data)


class Files(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.game = os.path.join(self.folder.name, 'Survarium')
        self.out = os.path.join(self.folder.name, 'upload')
        write(os.path.join(self.game, *release.EXE.split('/')), b'exe')
        write(os.path.join(self.game, 'game', 'resources.00.db'), b'archive')
        write(os.path.join(self.game, 'launcher.cfg'), b'language 1')
        write(os.path.join(self.game, 'game_log.txt'), b'log')                     # a played install's leftovers
        write(os.path.join(self.game, 'survarium_logs', 'a.zip'), b'zip')

    def tearDown(self):
        self.folder.cleanup()

    def test_list_and_upload_folder(self):
        text = release.make_files(self.game, BASE, self.out)
        lines = text.splitlines()
        self.assertEqual(lines[1], 'base ' + BASE)
        paths = [line.split(' ', 2)[2] for line in lines[2:]]
        self.assertEqual(paths, [release.EXE, 'game/resources.00.db', 'launcher.cfg'])   # no logs
        self.assertTrue(lines[-1].startswith('?'))                                       # the player's settings file
        exe_sha = hashlib.sha256(b'exe').hexdigest()
        self.assertFalse(os.path.exists(os.path.join(self.out, exe_sha)))                 # the game is never uploaded
        self.assertFalse(os.path.exists(os.path.join(self.out, hashlib.sha256(b'archive').hexdigest())))
        self.assertTrue(os.path.exists(os.path.join(self.out, hashlib.sha256(b'language 1').hexdigest())))
        list_sha = hashlib.sha256(text.encode()).hexdigest()
        with open(os.path.join(self.out, list_sha), encoding='utf-8', newline='') as file:
            self.assertEqual(file.read(), text)

    def test_only_the_games_own_files_are_listed(self):
        """The cases of the launcher's own test (tests/unit/game_files_test.cpp): both sides keep one rule."""
        for path in ('launcher.cfg', 'survarium_install_script.vdf', 'uninstall.sus', 'game/resources.00.db',
                     'game/resources.75.db', 'GAME/Resources.07.DB', 'game/binaries/x64/survarium.exe',
                     'game/binaries/x64/BattlEye/EULA.txt', 'game/binaries/x64/BattlEye/Install_BattlEye.bat',
                     'game/launcher/public/style.css', 'game/resources/sources/splash_screens/development_engine.png'):
            self.assertTrue(release.game_path(path), path)
        for path in ('notes.txt', 'backup.zip', 'my project/src/main.cpp', 'gameplay/drops.options', 'projects/a',
                     'player_input_stats/x', 'game/my save.txt', 'game/mods/readme.txt', 'game/resources.7.db',
                     'game/resources.100.db', 'game/resources.aa.db', 'game/resources.00.db.bak', 'launcher.cfg.bak',
                     'game/binariesx/a', 'resources.00.db', 'game/resources.76.db', 'game/resources.99.db',
                     'game/binaries/x64/d3d11.dll', 'game/binaries/x64/dxgi.dll', 'game/binaries/x64/dxvk.conf',
                     'game/binaries/x64/survarium_d3d11.log', 'game/launcher/public/a.css', 'game/resources/x.png'):
            self.assertFalse(release.game_path(path), path)
        # the launcher's own files are never listed as the game's; the proxy carries the game DLL's own name
        for path in release.LAYOUT['LAUNCHER_FILES']:
            self.assertTrue(release.launcher_path(path), path)
            self.assertEqual(release.game_path(path), path == release.LAYOUT['PROXY'], path)
        write(os.path.join(self.game, 'my project', 'main.cpp'), b'not the game')
        write(os.path.join(self.game, 'notes.txt'), b'private')
        write(os.path.join(self.game, 'game', 'binaries', 'x64', 'runtime.cfg'), b'the launcher folder file')
        write(os.path.join(self.game, 'game', 'resources.80.db'), b'not a shipped archive')
        text = release.make_files(self.game, BASE, self.out)
        self.assertNotIn('my project', text)
        self.assertNotIn('notes.txt', text)
        self.assertNotIn('runtime.cfg', text)
        self.assertNotIn('resources.80.db', text)

    def test_signed_release_names_the_list_and_its_exe(self):
        release.make_files(self.game, BASE, self.out)
        files = os.path.join(self.out, 'game_files.txt')
        launcher = os.path.join(self.folder.name, 'launcher.exe')
        write(launcher, b'MZ' + (0xFEEF04BD).to_bytes(4, 'little') + b'\0' * 4 + (1 << 16 | 1).to_bytes(4, 'little') + b'\0' * 8)
        manifest = dict(game=dict(build='0.69d', exe_sha256='0' * 64, packages=[]))
        key = ec.generate_private_key(ec.SECP256R1())
        out = release.make_manifest(manifest, launcher, 'https://example.org/l.exe', key, sequence=7, files=files)
        body = json.loads(out['signed'])
        with open(files, 'rb') as file:
            raw = file.read()
        self.assertEqual(body['exe_sha256'], hashlib.sha256(b'exe').hexdigest())          # the list's exe is the build
        self.assertEqual((body['files_url'], body['files_size']), (BASE + hashlib.sha256(raw).hexdigest(), len(raw)))
        self.assertTrue(release.verify_text(out['signed'], out['signature'], key.public_key()))
        self.assertLess(out['signed'].find('"files_sha256"'), out['signed'].find('"packages"'))  # flat keys first
        release.check_body(out['signed'])

    def test_own_files_and_removals_make_a_format_2_release(self):
        dll = 'game/binaries/x64/vostok_scaleform.dll'
        write(os.path.join(self.game, *dll.split('/')), b'proxy')
        text = release.make_files(self.game, BASE, self.out, ours=[dll], removed=['game/old.db'])
        lines = text.splitlines()
        self.assertIn('!' + hashlib.sha256(b'proxy').hexdigest() + ' 5 ' + dll, lines)
        self.assertTrue(os.path.exists(os.path.join(self.out, hashlib.sha256(b'proxy').hexdigest())))  # served
        self.assertEqual(lines[-1], '-game/old.db')
        files = os.path.join(self.out, 'game_files.txt')
        launcher = os.path.join(self.folder.name, 'launcher.exe')
        write(launcher, b'MZ' + (0xFEEF04BD).to_bytes(4, 'little') + b'\0' * 4 + (1 << 16 | 2).to_bytes(4, 'little') + b'\0' * 8)
        manifest = dict(game=dict(build='0.69d', exe_sha256='0' * 64, packages=[]))
        key = ec.generate_private_key(ec.SECP256R1())
        out = release.make_manifest(manifest, launcher, 'https://example.org/l.exe', key, sequence=8, files=files)
        self.assertEqual(json.loads(out['signed'])['format'], 2)                          # format-1 launchers refuse it
        plain = release.make_files(self.game, BASE, os.path.join(self.folder.name, 'plain'))
        self.assertNotIn('!', ''.join(line[0] for line in plain.splitlines()[2:]))

    def test_a_removal_must_be_a_free_safe_path(self):
        for bad in ('launcher.cfg', '../x', 'game/x.', 'c:/x', 'game\\x'):
            with self.assertRaises(release.Refused):
                release.make_files(self.game, BASE, self.out, removed=[bad])
        self.assertTrue(release.safe_path('game/a b.db'))
        self.assertFalse(release.safe_path('game//a'))


def protobuf(*fields):
    """A protobuf message of (number, int or bytes) fields, as Steam's depot manifests are written."""
    def varint(value):
        out = b''
        while True:
            byte, value = value & 0x7F, value >> 7
            out += bytes([byte | (0x80 if value else 0)])
            if not value:
                return out
    message = b''
    for number, value in fields:
        if isinstance(value, int):
            message += varint(number << 3) + varint(value)
        else:
            message += varint(number << 3 | 2) + varint(len(value)) + value
    return message


class KnownFiles(unittest.TestCase):
    """release.py known: the launcher's list of the game's files from Steam's depot manifest."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.game = os.path.join(self.folder.name, 'Survarium')
        self.files = {'game/binaries/x64/survarium.exe': b'the exe', 'launcher.cfg': b'language 1'}
        mappings = []
        for name, data in self.files.items():
            write(os.path.join(self.game, *name.split('/')), data)
            steam_name = name.replace('/', BACKSLASH).encode()  # Steam's names use backslashes
            mappings.append((1, protobuf((1, steam_name), (2, len(data)), (3, 0), (5, hashlib.sha1(data).digest()))))
        mappings.append((1, protobuf((1, b'game' + BACKSLASH.encode() + b'binaries'), (2, 0), (3, 64))))  # a folder
        payload = protobuf(*mappings)
        self.manifest = os.path.join(self.folder.name, '1_2.manifest')
        with open(self.manifest, 'wb') as file:
            file.write(struct.pack('<II', release.STEAM_PAYLOAD_MAGIC, len(payload)) + payload + b'signature section')
        self.out = os.path.join(self.folder.name, 'known_files.h')

    def tearDown(self):
        self.folder.cleanup()

    def test_the_list_comes_from_the_manifest_and_is_read_back_alike(self):
        write(os.path.join(self.game, 'game', 'binaries', 'x64', 'd3d11.dll'), b'not from Steam')
        entries = release.make_known(self.manifest, self.game, self.out, origin='depot 1, manifest 2')
        self.assertEqual([name for name, _, _ in entries], ['game/binaries/x64/survarium.exe', 'launcher.cfg'])
        self.assertEqual(release.read_known(self.out), entries)
        self.assertEqual(entries[0][2], hashlib.sha256(b'the exe').hexdigest())
        with open(self.out, encoding='utf-8') as file:
            self.assertIn('depot 1, manifest 2', file.read())

    def test_a_file_that_is_not_steams_stops_it(self):
        write(os.path.join(self.game, 'launcher.cfg'), b'language 2')  # same size, other bytes
        with self.assertRaises(release.Refused):
            release.make_known(self.manifest, self.game, self.out)
        self.assertFalse(os.path.exists(self.out))

    def test_the_built_in_list_is_the_final_install(self):
        known = release.read_known()
        self.assertEqual(len(known), 124)
        self.assertEqual(len({name.lower() for name, _, _ in known}), 124)
        self.assertTrue(all(release.safe_path(name) for name, _, _ in known))
        self.assertIn(('game/binaries/x64/survarium.exe', 13386392,
                       '1e1ae04dc981fc4f5734c56559fb0f2e0e74c787bcc53ebbfdc233f440d65448'), known)


class RealChecks(unittest.TestCase):
    def test_the_checks_hold_under_python_minus_o(self):
        """python -O drops assert statements: release.py's checks are not asserts."""
        code = '\n'.join([
            'import sys',
            'sys.path.insert(0, sys.argv[1])',
            'import release',
            'try:',
            '    release.check_sections({"entries": [{"name": "Bad Name", "host": "h", "login": 1, "lobby": 2,'
            ' "match": [3]}]})',
            'except release.Refused:',
            '    sys.exit(0)',
            'sys.exit(1)',
        ])
        tools = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools')
        done = subprocess.run([sys.executable, '-O', '-c', code, tools], capture_output=True, text=True, timeout=60)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


class LauncherCheck(unittest.TestCase):
    """sign takes only a launcher that trusts the signing key and is no development build."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.exe = os.path.join(self.folder.name, 'launcher.exe')

    def tearDown(self):
        self.folder.cleanup()

    def check(self, data):
        write(self.exe, data)
        release.check_launcher(self.exe, self.key)

    def test_a_launcher_with_the_key_is_taken(self):
        self.check(b'MZ' + b'0' * 129 + b',' + embedded(self.key) + b'\0' * 8 + proxy_image())  # the backup key second

    def test_a_launcher_without_the_key_is_refused(self):
        with self.assertRaises(ValueError):
            self.check(b'MZ' + b'\0' * 64 + proxy_image())
        with self.assertRaises(ValueError):
            self.check(b'MZ' + release.public_xy(self.key.public_key()) + proxy_image())  # not the build's setting

    def test_a_development_build_is_refused(self):
        with self.assertRaises(ValueError):
            self.check(b'MZ' + embedded(self.key) + release.NOT_FOR_RELEASE + proxy_image())

    def test_a_launcher_whose_proxy_is_not_signed_is_refused(self):
        with self.assertRaisesRegex(ValueError, 'no Authenticode signature'):
            self.check(b'MZ' + embedded(self.key) + proxy_image(signed=False))
        with self.assertRaisesRegex(ValueError, 'no embedded proxy'):
            self.check(b'MZ' + embedded(self.key))

    def test_the_real_build_carries_its_proxy(self):
        build = os.environ.get('RESURVARIUM_BUILD', '')
        exe = os.path.join(build, 'ResurvariumLauncher.exe')
        if not os.path.isfile(exe):
            self.skipTest('RESURVARIUM_BUILD is not set (ctest sets it)')
        with open(exe, 'rb') as file:
            images = release.embedded_images(file.read())
        self.assertEqual(len(images), 1, 'one embedded image: the proxy')

    def test_sign_shows_the_changes_and_asks_before_the_passphrase(self):
        key_path = os.path.join(self.folder.name, 'keys', 'release_key.pem')
        with with_passphrase():
            release.keygen(key_path)
            key = release.load_key(key_path)
        version = (0xFEEF04BD).to_bytes(4, 'little') + b'\0' * 4 + (1 << 16 | 3).to_bytes(4, 'little') + b'\0' * 8
        write(self.exe, b'MZ' + version + embedded(key) + proxy_image())
        package = dict(id='resurvarium-1', version=2, size=10, sha256='a' * 64, url='https://example.org/patches/p.db')
        manifest = dict(game=dict(build='0.69d', exe_sha256='0' * 64, packages=[package]))
        current = release.make_manifest(manifest, self.exe, 'https://example.org/l-1.3.0.exe', key, sequence=5)
        current['game']['packages'] = [dict(package, sha256='b' * 64)]  # as a panel could have saved it
        path = os.path.join(self.folder.name, 'launcher.json')
        with open(path, 'w', encoding='utf-8') as file:
            json.dump(current, file)
        argv = ['release.py', 'sign', '--key', key_path, '--manifest', path, '--launcher-exe', self.exe,
                '--launcher-url', 'https://example.org/l-1.3.0.exe', '--out', path + '.new']
        shown = []
        with mock.patch.object(sys, 'argv', argv), mock.patch('builtins.input', return_value='n'), \
                mock.patch('builtins.print', side_effect=lambda *parts, **_: shown.append(' '.join(map(str, parts)))), \
                mock.patch.object(release, 'load_key', side_effect=AssertionError('asked for the passphrase')), \
                self.assertRaises(SystemExit):
            release.main()
        self.assertFalse(os.path.exists(path + '.new'), 'nothing signed')
        listing = '\n'.join(shown)
        self.assertIn('packages:', listing)
        self.assertIn('b' * 64, listing)
        self.assertNotIn('launcher_url', listing)  # unchanged values are not listed

    def test_keygen_prints_what_the_build_takes(self):
        path = os.path.join(self.folder.name, 'keys', 'release_key.pem')
        with with_passphrase():
            release.keygen(path)
            loaded = release.load_key(path)
        with open(path + '.pub.txt', encoding='ascii') as file:
            public = release.public_key_from_hex(file.read())
        self.assertEqual(release.public_xy(public), release.public_xy(loaded.public_key()))
        self.assertEqual(release.public_xy(release.stored_public_key(path)), release.public_xy(public))


class KeyFile(unittest.TestCase):
    """The private key is stored encrypted with a passphrase; a key from before keeps working."""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.folder.name, 'release_key.pem')

    def tearDown(self):
        self.folder.cleanup()

    def read(self):
        with open(self.path, 'rb') as file:
            return file.read()

    def test_keygen_encrypts_the_key(self):
        with with_passphrase():
            release.keygen(self.path)
        pem = self.read()
        self.assertTrue(pem.startswith(b'-----BEGIN ENCRYPTED PRIVATE KEY-----'))
        with self.assertRaises(TypeError):
            serialization.load_pem_private_key(pem, password=None)

    def test_a_wrong_passphrase_is_refused(self):
        with with_passphrase():
            release.keygen(self.path)
        with with_passphrase('another passphrase entirely'), self.assertRaises(SystemExit):
            release.load_key(self.path)

    def test_a_short_passphrase_is_refused(self):
        with with_passphrase('short'), self.assertRaises(SystemExit):
            release.keygen(self.path)
        self.assertFalse(os.path.exists(self.path))

    def test_keygen_never_replaces_a_key(self):
        with with_passphrase():
            release.keygen(self.path)
            before = self.read()
            with self.assertRaises(SystemExit):
                release.keygen(self.path)
        self.assertEqual(self.read(), before)

    def test_a_key_without_passphrase_still_signs_and_can_be_protected(self):
        key = ec.generate_private_key(ec.SECP256R1())
        with open(self.path, 'wb') as file:
            file.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                         serialization.NoEncryption()))
        with mock.patch('sys.stderr'):
            self.assertEqual(release.public_xy(release.load_key(self.path).public_key()), release.public_xy(key.public_key()))
        with with_passphrase():
            release.protect(self.path)
            protected = release.load_key(self.path)
        self.assertIn(b'ENCRYPTED', self.read())
        self.assertEqual(release.public_xy(protected.public_key()), release.public_xy(key.public_key()))
        self.assertFalse(os.path.exists(self.path + '.new'))


class ForwardedDll(unittest.TestCase):
    def test_the_launcher_expects_the_dll_the_proxy_forwards_to(self):
        here = os.path.dirname(os.path.abspath(__file__))
        with open(os.path.join(here, '..', 'runtime', 'shells', 'proxy', 'forwarders.def'), encoding='utf-8') as file:
            forwarded = file.readline().split()[-1]
        with open(os.path.join(here, '..', 'src', 'common.h'), encoding='utf-8') as file:
            common = file.read()
        self.assertIn(f'KNOWN_SCALEFORM_SHA256 = "{forwarded}"', common)


if __name__ == '__main__':
    unittest.main()
