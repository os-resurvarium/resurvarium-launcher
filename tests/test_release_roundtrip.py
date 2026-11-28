"""release.py signs, the launcher's own verifier (release_check) reads. TEST key only; no network.

    RESURVARIUM_BUILD=build python -m unittest discover -s tests -p test_release_roundtrip.py
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import release  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402

BUILD = os.environ.get('RESURVARIUM_BUILD', '')
CHECK = os.path.join(BUILD, 'release_check.exe')
# TEST ONLY: a throwaway key pair for these tests (its private number is public on purpose)
TEST_KEY = ec.derive_private_key(0xfa3449d1489d63cca3ac05409ebcd4efbb3c10aa5d7eddd7d7ce9c2c0bbcb918, ec.SECP256R1())
TEST_PUBLIC = release.public_xy(TEST_KEY.public_key()).hex()
# TEST ONLY: the offline backup key of a build that embeds two
BACKUP_KEY = ec.derive_private_key(0x5be2b05c2f8a1d6ef0a9c4d73e1b28f6a7c0d5e4b3a29180f7e6d5c4b3a29181, ec.SECP256R1())
BACKUP_PUBLIC = release.public_xy(BACKUP_KEY.public_key()).hex()
PACKAGE = dict(id='resurvarium-1', version=2, size=10768775,
               sha256='e2ebf09256b8ec1bea412bf919aca37689f7b4769e57ee288a86332f2c661421',
               url='https://example.org/patches/resurvarium-1-2.db')
EXE_SHA256 = '1e1ae04dc981fc4f5734c56559fb0f2e0e74c787bcc53ebbfdc233f440d65448'
SEQUENCE = 100


def package_line(package):
    """The line release_check prints for a package the launcher would install."""
    return f"package {package['id']} {package['version']} {package['size']} {package['sha256']} {package['url']}"


@unittest.skipUnless(BUILD, 'RESURVARIUM_BUILD is not set (ctest sets it)')
class RoundTrip(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.exe = os.path.join(self.folder.name, 'launcher.exe')
        version = (0xFEEF04BD).to_bytes(4, 'little') + b'\0' * 4 + (1 << 16 | 2).to_bytes(4, 'little')
        with open(self.exe, 'wb') as file:
            file.write(b'MZ' + version + (3 << 16).to_bytes(4, 'little') + b'\0' * 4)  # version 1.2.3
        self.manifest = dict(launcher='1.0.0', game=dict(build='0.69d', exe_sha256=EXE_SHA256, packages=[PACKAGE]))

    def tearDown(self):
        self.folder.cleanup()

    def signed(self, key=TEST_KEY, sequence=SEQUENCE):
        return release.make_manifest(self.manifest, self.exe, 'https://example.org/l.exe', key, sequence=sequence)

    def signed_text(self, text, key=TEST_KEY):
        """A launcher.json around any signed text (release.py's own checks skipped: the launcher must refuse it)."""
        return dict(self.manifest, signed=text, signature=release.sign(text, key))

    def changed_body(self, **changes):
        body = json.loads(self.signed()['signed'])
        body.update(changes)
        return json.dumps(body, separators=(',', ':'))

    def check(self, manifest, newest_seen=0, key=TEST_PUBLIC):
        path = os.path.join(self.folder.name, 'launcher.json')
        with open(path, 'w', encoding='utf-8', newline='\n') as file:
            file.write(manifest if isinstance(manifest, str) else json.dumps(manifest, indent=1))
        arguments = [CHECK, path, str(newest_seen)] + ([key] if key else [])
        done = subprocess.run(arguments, capture_output=True, text=True, timeout=30)
        self.assertIn(done.returncode, (0, 1), done.stderr)
        return done.stdout.splitlines()

    def assertRefused(self, lines, why):
        self.assertEqual(len(lines), 1, lines)
        self.assertTrue(lines[0].startswith(f'refused {why}: '), lines)
        self.assertGreater(len(lines[0]), len(f'refused {why}: '), 'a refusal names its detail')

    def test_a_signed_release_is_accepted_with_its_packages(self):
        lines = self.check(self.signed())
        self.assertEqual(lines, [f'valid sequence {SEQUENCE} launcher 1.2.3 exe {EXE_SHA256}', package_line(PACKAGE)])

    def test_the_websites_answer_is_accepted(self):
        answer = dict(status=dict(online=3), news=[dict(id=1, title='t', summary='s', body='b', url='')],
                      manifest=self.signed())
        self.assertEqual(self.check(json.dumps(answer))[0], f'valid sequence {SEQUENCE} launcher 1.2.3 exe {EXE_SHA256}')

    def test_the_same_release_again_is_accepted(self):
        self.assertTrue(self.check(self.signed(), newest_seen=SEQUENCE)[0].startswith('valid'))

    def test_a_changed_signed_text_is_refused(self):
        manifest = self.signed()
        changes = [(PACKAGE['sha256'], 'f' * 64), (str(PACKAGE['size']), str(PACKAGE['size'] + 1)),
                   (PACKAGE['url'], PACKAGE['url'].replace('example.org', 'example.net')),
                   ('"launcher_version":"1.2.3"', '"launcher_version":"9.9.9"')]
        for old, new in changes:
            with self.subTest(changed=new):
                self.assertIn(old, manifest['signed'])
                tampered = dict(manifest, signed=manifest['signed'].replace(old, new))
                self.assertRefused(self.check(tampered), 'signature_mismatch')

    def test_the_unsigned_fields_are_not_read(self):
        manifest = self.signed()
        manifest['game'] = dict(manifest['game'], packages=[dict(PACKAGE, sha256='0' * 64)], exe_sha256='0' * 64)
        manifest['launcher'] = '9.9.9'
        self.assertEqual(self.check(manifest)[1], package_line(PACKAGE))

    def test_another_key_is_refused(self):
        other = ec.generate_private_key(ec.SECP256R1())
        self.assertRefused(self.check(self.signed(key=other)), 'signature_mismatch')
        self.assertRefused(self.check(self.signed(key=other), key=f'{TEST_PUBLIC},{BACKUP_PUBLIC}'), 'signature_mismatch')

    def test_either_embedded_key_may_sign(self):
        keys = f'{TEST_PUBLIC},{BACKUP_PUBLIC}'
        for key in (TEST_KEY, BACKUP_KEY):
            with self.subTest(key=release.public_xy(key.public_key()).hex()[:8]):
                lines = self.check(self.signed(key=key), key=keys)
                self.assertTrue(lines[0].startswith(f'valid sequence {SEQUENCE}'), lines)
        self.assertRefused(self.check(self.signed(key=BACKUP_KEY)), 'signature_mismatch')  # only the test key given

    def test_an_unsigned_manifest_is_refused(self):
        self.assertRefused(self.check(dict(self.manifest, signed='', signature='')), 'unsigned')
        self.assertRefused(self.check(self.manifest), 'unsigned')

    def test_a_malformed_signature_is_refused(self):
        manifest = self.signed()
        short = base64.b64encode(base64.b64decode(manifest['signature'])[:63]).decode('ascii')
        for signature in (short, 'not base64 at all!'):
            with self.subTest(signature=signature):
                self.assertRefused(self.check(dict(manifest, signature=signature)), 'malformed_signature')

    def test_a_rollback_is_refused(self):
        lines = self.check(self.signed(), newest_seen=SEQUENCE + 1)
        self.assertRefused(lines, 'rollback')
        self.assertIn(f'sequence {SEQUENCE} is older than {SEQUENCE + 1}', lines[0])

    def test_an_unknown_format_is_refused(self):
        lines = self.check(self.signed_text(self.changed_body(format=3)))
        self.assertRefused(lines, 'format')
        self.assertIn('format 3', lines[0])

    def test_a_bad_field_is_refused(self):
        lines = self.check(self.signed_text(self.changed_body(launcher_url='http://example.org/l.exe')))
        self.assertRefused(lines, 'malformed')
        self.assertIn('launcher_url', lines[0])

    def test_format_2_with_a_file_list_is_accepted(self):
        text = self.changed_body(format=2, files_url='https://example.org/game/' + 'a' * 64, files_size=1000,
                                 files_sha256='a' * 64)
        self.assertTrue(self.check(self.signed_text(text))[0].startswith('valid'))

    def test_the_builds_own_key(self):
        """A build without a key refuses every release; one with a key never trusts the test key."""
        embedded = subprocess.run([CHECK, '--embedded-key'], capture_output=True, text=True, check=True).stdout.strip()
        lines = self.check(self.signed(), key=None)
        if embedded == 'none':
            self.assertRefused(lines, 'no_key')
        else:
            self.assertNotIn(TEST_PUBLIC, embedded.split(','))
            self.assertRefused(lines, 'signature_mismatch')


if __name__ == '__main__':
    unittest.main()
