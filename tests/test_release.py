"""release.py: the game's file list (files) and a signed release that names it (sign --files).

    python -m unittest discover -s tests
"""
import hashlib
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import release  # noqa: E402
from cryptography.hazmat.primitives import serialization  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402

BASE = 'https://dl.example.org/game/'
PASSPHRASE = 'correct horse battery staple'  # TEST ONLY


def with_passphrase(secret=PASSPHRASE):
    return mock.patch.dict(os.environ, {release.PASSPHRASE_VARIABLE: secret})


def embedded(key):
    """How a build carries the key: its hex text (LAUNCHER_RELEASE_KEYS)."""
    return release.public_xy(key.public_key()).hex().encode('ascii')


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
                     'game/binaries/x64/BattlEye/EULA.txt', 'game/launcher/public/a.css',
                     'game/resources/sources/splash_screens/logo.png'):
            self.assertTrue(release.game_path(path), path)
        for path in ('notes.txt', 'backup.zip', 'my project/src/main.cpp', 'gameplay/drops.options', 'projects/a',
                     'player_input_stats/x', 'game/my save.txt', 'game/mods/readme.txt', 'game/resources.7.db',
                     'game/resources.100.db', 'game/resources.aa.db', 'game/resources.00.db.bak', 'launcher.cfg.bak',
                     'game/binariesx/a', 'resources.00.db', 'game/resources.76.db', 'game/resources.99.db'):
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
            with self.assertRaises(AssertionError):
                release.make_files(self.game, BASE, self.out, removed=[bad])
        self.assertTrue(release.safe_path('game/a b.db'))
        self.assertFalse(release.safe_path('game//a'))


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
        self.check(b'MZ' + b'0' * 129 + b',' + embedded(self.key) + b'\0' * 8)  # the backup key second

    def test_a_launcher_without_the_key_is_refused(self):
        with self.assertRaises(ValueError):
            self.check(b'MZ' + b'\0' * 64)
        with self.assertRaises(ValueError):
            self.check(b'MZ' + release.public_xy(self.key.public_key()))  # the raw bytes are not the build's setting

    def test_a_development_build_is_refused(self):
        with self.assertRaises(ValueError):
            self.check(b'MZ' + embedded(self.key) + release.NOT_FOR_RELEASE)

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
