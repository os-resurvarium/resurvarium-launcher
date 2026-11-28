"""The page: every file is built into the exe and served; the Node.js page tests (skipped without Node.js).

    python -m unittest discover -s tests
"""
import glob
import os
import re
import shutil
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
APP = os.path.join(ROOT, 'ui', 'app')
NODE = shutil.which('node')
NOT_SERVED = {'package.json', 'app.ico'}  # Node's module marker for the tests; the exe's icon (IDI_APP)


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding='utf-8') as file:
        return file.read()


def node(*arguments):
    return subprocess.run([NODE, *arguments], capture_output=True, text=True, encoding='utf-8', timeout=120, cwd=ROOT)


@unittest.skipUnless(NODE, 'Node.js is not installed')
class Page(unittest.TestCase):
    def test_the_page_draws_every_phase_and_failure(self):
        run = node(os.path.join(HERE, 'ui', 'page_test.mjs'))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_the_pure_modules(self):
        run = node('--test', *sorted(glob.glob(os.path.join(HERE, 'ui', '*.test.mjs'))))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class ContentSecurityPolicy(unittest.TestCase):
    """The page runs only its own files: no inline code, nothing from elsewhere, even if a text ever became HTML."""

    def test_the_page_declares_a_strict_policy(self):
        html = read('ui', 'app', 'index.html')
        found = re.search(r'<meta http-equiv="Content-Security-Policy" content="([^"]+)">', html)
        self.assertIsNotNone(found)
        rules = dict(rule.strip().split(' ', 1) for rule in found[1].split(';'))
        self.assertEqual(rules['default-src'], "'none'")
        self.assertEqual(rules['script-src'], "'self'")
        self.assertEqual(rules['style-src'], "'self'")
        self.assertNotIn('unsafe', found[1])
        self.assertLess(html.find('Content-Security-Policy'), html.find('<link'), 'before anything loads')

    def test_the_page_has_no_inline_code(self):
        html = read('ui', 'app', 'index.html')
        self.assertIsNone(re.search(r'<script(?![^>]*\bsrc=)', html), 'every script is a file')
        self.assertIsNone(re.search(r'\son[a-z]+=|\sstyle=|<style|javascript:', html))


class Packaging(unittest.TestCase):
    def page_files(self):
        found = glob.glob(os.path.join(APP, '**', '*'), recursive=True)
        names = {os.path.relpath(path, APP).replace(os.sep, '/') for path in found if os.path.isfile(path)}
        return names - NOT_SERVED

    def test_every_page_file_is_built_in_and_served(self):
        embedded = {path.replace('\\\\', '/') for path in
                    re.findall(r'^\w+ RCDATA "\.\.\\\\\.\.\\\\ui\\\\app\\\\([^"]+)"', read('src', 'app', 'app.rc'), re.M)}
        served = set(re.findall(r'\{L"([^"]+)", IDR_\w+,', read('src', 'app', 'resources.cpp')))
        served = {path for path in served if not path.startswith('fonts/')}
        self.assertEqual(embedded, self.page_files(), 'app.rc')
        self.assertEqual(served, self.page_files(), 'resources.cpp')

    def test_every_import_is_a_page_file(self):
        files = self.page_files()
        scripts = [name for name in files if name.endswith('.js')]
        missing = []
        for script in scripts:
            for target in re.findall(r'^(?:import|export)\b[^;]*?from \'([^\']+)\'', read('ui', 'app', script), re.M):
                path = os.path.normpath(os.path.join(os.path.dirname(script), target)).replace(os.sep, '/')
                if path not in files:
                    missing.append(f'{script}: {target}')
        self.assertEqual(missing, [])
        self.assertIn('<script type="module" src="main.js"></script>', read('ui', 'app', 'index.html'))


if __name__ == '__main__':
    unittest.main()
