"""No private names in the tree. RESURVARIUM_LEAK_WORDS names a file of case-insensitive regular expressions,
one per line (# starts a comment), kept outside the tree; without it the test is skipped.

    RESURVARIUM_LEAK_WORDS=<file> python -m unittest discover -s tests
"""
import os
import re
import subprocess
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORDS = os.environ.get('RESURVARIUM_LEAK_WORDS', '')


def patterns(path):
    with open(path, encoding='utf-8') as file:
        lines = [line.strip() for line in file]
    return [re.compile(line, re.IGNORECASE) for line in lines if line and not line.startswith('#')]


def tree_files():
    """Every file git would publish from this tree: tracked ones and new ones that are not ignored."""
    listed = subprocess.run(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'], cwd=ROOT,
                            capture_output=True, check=True).stdout.decode('utf-8')
    return sorted({name for name in listed.split('\0') if name and os.path.isfile(os.path.join(ROOT, name))})


def text_lines(path):
    with open(path, 'rb') as file:
        data = file.read()
    if b'\0' in data:
        return []  # a binary file (fonts, pictures)
    return data.decode('utf-8', errors='replace').splitlines()


@unittest.skipUnless(WORDS, 'RESURVARIUM_LEAK_WORDS is not set')
class Leaks(unittest.TestCase):
    def test_no_private_name_in_the_tree(self):
        words = patterns(WORDS)
        self.assertTrue(words, f'{WORDS} holds no patterns')
        found = []
        for name in tree_files():
            for number, line in enumerate(text_lines(os.path.join(ROOT, name)), 1):
                found += [f'{name}:{number}: {word.pattern}' for word in words if word.search(line)]
        self.assertEqual(found, [], 'private names in the tree:\n' + '\n'.join(found))


if __name__ == '__main__':
    unittest.main()
