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
MAIN = dict(name='main', host='play.example.org', login=65000, lobby=65001, match=[65002, 65004])
LOW = dict(name='low', host='play.example.org', login=27015, lobby=27016, match=[27017, 27019])
SEQUENCE = 100


# the game's, the launcher's own, both (the proxy's name) and neither: release.py and the launcher must agree on each
CLASSIFIED = (['launcher.cfg', 'uninstall.sus', 'game/resources.00.db', 'game/resources.75.db', 'game/resources.76.db',
               'game/resources.99.db', 'GAME/Resources.07.DB', 'game/binaries/x64/survarium.exe', 'notes.txt',
               'game/mods/a.txt', 'game/launcher/a.css', 'game/resources/a/b.png', 'game/binaries/x64/x.bat',
               'game/binaries/x64/survarium.exe.resurvarium-part', 'my project/x.resurvarium-old', 'resources.00.db',
               'Game/Binaries/X64/Runtime.cfg'] + release.LAYOUT['LAUNCHER_FILES'] +
              ['game/resources.01.db' + ending for ending in release.LAYOUT['LAUNCHER_ENDINGS']])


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

    def test_release_py_and_the_launcher_classify_alike(self):
        """Both read src/app/layout.h; this checks they also apply it alike, path by path."""
        done = subprocess.run([CHECK, '--classify', *CLASSIFIED], capture_output=True, text=True, timeout=60)
        launcher = [line.split(' ', 2) for line in done.stdout.splitlines()]
        self.assertEqual(len(launcher), len(CLASSIFIED))
        for (game, own, path) in launcher:
            self.assertEqual((game == '1', own == '1'), (release.game_path(path), release.launcher_path(path)), path)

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

    def with_sections(self):
        self.manifest['entries'] = [MAIN, LOW]
        self.manifest['check'] = dict(timeout_ms=900, valid_minutes=30)
        self.manifest['features_off'] = [dict(name='victory_banner'), {'name': 'old_only', 'to': '1.2.1'}]

    def test_entries_check_values_and_feature_switches_reach_the_launcher(self):
        self.with_sections()
        signed = self.signed()
        lines = self.check(signed)
        self.assertEqual(lines[:2], [f'valid sequence {SEQUENCE} launcher 1.2.3 exe {EXE_SHA256}', package_line(PACKAGE)])
        self.assertEqual(lines[2:], ['entry main play.example.org 65000 65001 65002,65004',
                                     'entry low play.example.org 27015 27016 27017,27019',
                                     'check 900 4 2 1200 30',
                                     'feature_off victory_banner', 'feature_off old_only'])
        body = signed['signed']
        self.assertLess(body.find('"packages"'), body.find('"entries_format"'))  # where older launchers stop reading
        self.assertEqual(json.loads(body)['entries_format'], 1)
        self.assertEqual(signed['entries'], [MAIN, LOW])  # kept beside the signed text for the next sign or amend

    def test_a_feature_switch_holds_for_its_launcher_versions_only(self):
        self.with_sections()
        path = os.path.join(self.folder.name, 'launcher.json')
        with open(path, 'w', encoding='utf-8', newline='\n') as file:
            json.dump(self.signed(), file)
        environment = dict(os.environ, RELEASE_CHECK_LAUNCHER='1.2.2')
        done = subprocess.run([CHECK, path, '0', TEST_PUBLIC], capture_output=True, text=True, timeout=30, env=environment)
        switched = [line for line in done.stdout.splitlines() if line.startswith('feature_off')]
        self.assertEqual(switched, ['feature_off victory_banner'])

    def test_a_release_without_the_sections_reads_as_before(self):
        self.assertNotIn('entries', self.signed()['signed'])
        self.assertEqual(len(self.check(self.signed())), 2)  # the release line and the package: nothing else

    def test_entries_of_another_format_are_not_read(self):
        self.with_sections()
        text = self.changed_body(entries_format=2)
        lines = self.check(self.signed_text(text))
        self.assertTrue(lines[0].startswith('valid'))  # the release still installs and updates
        self.assertFalse([line for line in lines if line.startswith('entry')])

    def test_an_unsound_entry_is_left_out_and_the_rest_is_read(self):
        self.with_sections()
        body = json.loads(self.signed()['signed'])
        body['entries'][0]['host'] = 'play.example.org -evil=1'  # it would reach the game's command line
        lines = self.check(self.signed_text(json.dumps(body, separators=(',', ':'))))
        self.assertEqual([line for line in lines if line.startswith('entry')],
                         ['entry low play.example.org 27015 27016 27017,27019'])

    def test_amend_signs_the_same_launcher_with_new_switches_and_a_higher_sequence(self):
        first = self.signed()
        self.assertEqual(self.check(first, newest_seen=SEQUENCE)[2:], [])
        release.switch_feature(first, 'victory_banner')
        release.switch_feature(first, 'window', '1.2.2', '1.2.9')
        first['entries'] = [MAIN]
        second = release.amend_manifest(first, TEST_KEY)
        old, new = json.loads(first['signed']), json.loads(second['signed'])
        self.assertGreater(new['sequence'], old['sequence'])
        for key in ('format', 'launcher_version', 'launcher_url', 'launcher_size', 'launcher_sha256', 'exe_sha256'):
            self.assertEqual(new[key], old[key], key)
        lines = self.check(second, newest_seen=SEQUENCE)  # a launcher that has the first takes the second
        self.assertIn('feature_off victory_banner', lines)
        self.assertIn('entry main play.example.org 65000 65001 65002,65004', lines)
        self.assertRefused(self.check(first, newest_seen=new['sequence']), 'rollback')  # and never goes back
        release.switch_feature(second, 'victory_banner', on=True)
        third = release.amend_manifest(second, TEST_KEY, sequence=new['sequence'] + 1)
        self.assertEqual([switch['name'] for switch in json.loads(third['signed'])['features_off']], ['window'])

    def test_amend_keeps_the_signed_packages_unless_told(self):
        first = self.signed()
        first['game']['packages'] = [dict(PACKAGE, sha256='b' * 64)]  # the unsigned copy, as a panel could save it
        kept = json.loads(release.amend_manifest(first, TEST_KEY)['signed'])
        self.assertEqual(kept['packages'], [PACKAGE])
        taken = json.loads(release.amend_manifest(first, TEST_KEY, packages=True)['signed'])
        self.assertEqual(taken['packages'][0]['sha256'], 'b' * 64)
        lines = release.changes(first['signed'], taken)
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].startswith('packages:'))

    def test_sections_come_from_a_file_and_replace_the_manifests(self):
        self.manifest['entries'] = [LOW]
        path = os.path.join(self.folder.name, 'sections.json')
        with open(path, 'w', encoding='utf-8') as file:
            json.dump(dict(entries=[MAIN, LOW], check=dict(timeout_ms=900), features_off=[]), file)
        release.take_sections(self.manifest, path)
        lines = self.check(self.signed())
        self.assertEqual([line.split()[1] for line in lines if line.startswith('entry')], ['main', 'low'])
        self.assertNotIn('features_off', self.signed()['signed'])  # an empty list is left out of the signed text
        with open(path, 'w', encoding='utf-8') as file:
            json.dump(dict(launcher='9.9.9'), file)
        with self.assertRaises(ValueError):
            release.take_sections(self.manifest, path)  # nothing but the three sections comes from this file

    def test_the_signing_tool_refuses_unsound_sections(self):
        for bad in (dict(entries=[dict(MAIN, login=0)]), dict(entries=[dict(MAIN, host='a b')]),
                    dict(entries=[MAIN, MAIN]), dict(check=dict(pings=99)), dict(check=dict(unknown=1)),
                    dict(features_off=[dict(name='Bad Name')]), dict(features_off=[{'name': 'x', 'from': 'soon'}])):
            self.manifest.update(entries=[], check={}, features_off=[])
            self.manifest.update(bad)
            with self.assertRaises((release.Refused, KeyError), msg=bad):
                self.signed()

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
