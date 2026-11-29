"""The page laid out by a real browser engine at the window's size, in every language: nothing is cut off.

Runs the page's own files in a headless Microsoft Edge (the engine WebView2 uses; no window opens) and measures
the settings drawer, the notices above Play, the sign-in gate and the dialog. Skipped without Edge.

    python -m unittest discover -s tests -p test_layout.py
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
UI = os.path.join(HERE, '..', 'ui')
WIDTH, HEIGHT = 1080, 640  # src/app/window.cpp: the window's fixed size in CSS pixels at every display scale
EDGE_PLACES = [os.path.join(os.environ.get(variable, ''), 'Microsoft', 'Edge', 'Application', 'msedge.exe')
               for variable in ('ProgramFiles(x86)', 'ProgramFiles', 'LOCALAPPDATA')]
EDGE = next((place for place in EDGE_PLACES if os.path.isfile(place)), '')

# before the page's own code: the native side's two calls, so the page's handlers can be fed a state
BEFORE = '''
window.pageHandlers = [];
window.chrome = window.chrome || {};
window.chrome.webview = {postMessage() {}, addEventListener(type, handler) { window.pageHandlers.push(handler); }};
'''

# after it: a state with everything shown at once, then the measurements, left in the document for --dump-dom
AFTER = '''
const language = new URLSearchParams(location.search).get('lang');
const long_path = 'D:\\\\Games\\\\A rather long folder name\\\\Resurvarium\\\\Survarium';
const connection = {names: ['main', 'low'], setting: 'auto', custom: false, note: 'lobby_failed', note_entry: 'main',
                    next: 'low', result: {known: true, entry: 'main', problem: 'match', ports: 'UDP 65002, 65004, 65006, 65008',
                                          loss: 0, delay: 31, when: 1}};
const state = {
  type: 'state', version: '1.2.1', phase: 'ready', problem: '', job: '',
  game: {path: long_path, source: long_path, build_ok: true, installed: true},
  setup: {files: 0, removals: 0, download_bytes: 0, copy_bytes: 0, free_bytes: 1, linked: true},
  update: {checked_online: true, signed: true, launcher: {available: true, version: '9.9.9'}, mods: {available: true},
           error: 'network'},
  settings: {voice: 'auto', hide: true, visual_patch: true, ui_lang: language},
  patch: {active: false, problem: 'selftest', checking: false},
  source: {moved: true, rebuild: true, from: long_path, own_bytes: 23 * 2 ** 30},
  connection, verified: {level: 'partial', reason: 'refused', online: false, checked: 1764000000},
  problem_info: {count: 0, file: ''}, art: false,
};
for (const handler of window.pageHandlers) {
  handler({data: state});
}
const box = id => document.getElementById(id);
const rect = node => node.getBoundingClientRect();
const inside = (inner, outer) => inner.top >= outer.top - 1 && inner.bottom <= outer.bottom + 1 &&
                                 inner.left >= outer.left - 1 && inner.right <= outer.right + 1;
const view = {top: 0, left: 0, right: window.innerWidth, bottom: window.innerHeight};

function measureDrawer() {
  box('settings').classList.remove('hidden');
  for (const animation of document.getAnimations()) {
    animation.finish();  // the drawer slides in: measured where it comes to rest
  }
  const body = box('set_body');
  const reached = [];
  for (const child of body.children) {
    if (child.classList.contains('hidden')) {
      continue;
    }
    child.scrollIntoView({block: 'nearest'});
    reached.push({id: child.id || child.className, inside: inside(rect(child), rect(body))});
  }
  const about = box('set_about');
  about.scrollIntoView({block: 'nearest'});
  return {
    drawer_in_view: inside(rect(body.parentElement), view),
    close_in_view: inside(rect(box('b_set_close')), view),
    scrolls: getComputedStyle(body).overflowY === 'auto',
    content: body.scrollHeight, room: body.clientHeight, reached,
    connection_shown: !box('connection_field').classList.contains('hidden'),
    about_text: about.textContent.length, about_inside: inside(rect(about), rect(body)),
    about_width_fits: about.scrollWidth <= about.clientWidth + 1,
  };
}

function measureDock() {
  box('settings').classList.add('hidden');
  const updates = box('updates');
  const rows = [...updates.children];
  rows.at(-1).scrollIntoView({block: 'nearest'});
  return {
    rows: rows.length, play_in_view: inside(rect(box('b_play')), view),
    updates_in_view: inside(rect(updates), view), last_row_reached: inside(rect(rows.at(-1)), rect(updates)),
    stage_height: Math.round(rect(document.querySelector('.stage')).height),
  };
}

function measureOverlays() {
  const gate = box('gate');
  gate.classList.remove('hidden');
  for (const id of ['g_wait', 'si_form', 'g_locate']) {
    box(id).classList.toggle('hidden', id !== 'g_locate');
  }
  const gate_in_view = inside(rect(gate.firstElementChild), view);
  gate.classList.add('hidden');
  const modal = box('modal');
  modal.classList.remove('hidden');
  box('modal_title').textContent = box('set_title').textContent;
  box('modal_text').textContent = box('set_about').textContent.repeat(3);
  const modal_in_view = inside(rect(modal.firstElementChild), view);
  modal.classList.add('hidden');
  return {gate_in_view, modal_in_view};
}

await document.fonts.ready;
const result = {language: document.documentElement.lang, width: window.innerWidth, height: window.innerHeight,
                drawer: measureDrawer(), dock: measureDock(), overlays: measureOverlays()};
document.body.setAttribute('data-layout', JSON.stringify(result));
'''


def harness(folder):
    """The page's files with the two measuring scripts; the page's own policy (no inline code) is kept."""
    shutil.copytree(os.path.join(UI, 'app'), os.path.join(folder, 'app'))
    shutil.copytree(os.path.join(UI, 'fonts'), os.path.join(folder, 'app', 'fonts'))
    index = os.path.join(folder, 'app', 'index.html')
    with open(index, encoding='utf-8') as file:
        page = file.read()
    # file: pages have no origin of their own, so 'self' admits nothing there: the test page names file: instead
    page = page.replace("'self'", 'file:')
    page = page.replace('<link rel="stylesheet" href="app.css">', '<link rel="stylesheet" href="app.css">\n'
                        '<script src="layout_before.js"></script>')
    page = page.replace('<script type="module" src="main.js"></script>',
                        '<script type="module" src="main.js"></script>\n'
                        '<script type="module" src="layout_after.js"></script>')
    for name, text in ((index, page), (os.path.join(folder, 'app', 'layout_before.js'), BEFORE),
                       (os.path.join(folder, 'app', 'layout_after.js'), AFTER)):
        with open(name, 'w', encoding='utf-8', newline='\n') as file:
            file.write(text)
    return index


def measure(index, profile, language, window):
    """The page's report in a headless browser window of `window` (width, height), or None."""
    address = 'file:///' + index.replace('\\', '/') + '?lang=' + language
    done = subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--no-first-run', '--allow-file-access-from-files',
                           f'--user-data-dir={profile}', f'--window-size={window[0]},{window[1]}',
                           '--virtual-time-budget=4000', '--dump-dom', address], capture_output=True, timeout=120)
    found = re.search(r'data-layout="([^"]*)"', done.stdout.decode('utf-8', 'replace'))
    if not found:
        return None
    return json.loads(found[1].replace('&quot;', '"').replace('&amp;', '&'))


@unittest.skipUnless(EDGE, 'Microsoft Edge is not installed')
class Layout(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.index = harness(cls.folder.name)
        cls.profile = os.path.join(cls.folder.name, 'profile')
        # a headless window keeps room for a frame it never draws: how much is measured once, then added
        probe = measure(cls.index, cls.profile, 'en', (WIDTH, HEIGHT)) or dict(width=WIDTH, height=HEIGHT)
        cls.frame = (WIDTH - probe['width'], HEIGHT - probe['height'])

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def check(self, language, height):
        found = measure(self.index, self.profile, language, (WIDTH + self.frame[0], height + self.frame[1]))
        self.assertIsNotNone(found, 'the page did not report its layout (did its scripts load?)')
        where = f'{language} at {WIDTH}x{height}'
        self.assertEqual((found['language'], found['width'], found['height']), (language, WIDTH, height), where)
        drawer, dock, overlays = found['drawer'], found['dock'], found['overlays']
        self.assertTrue(drawer['drawer_in_view'] and drawer['close_in_view'], f'{where}: the drawer and its close button')
        self.assertTrue(drawer['scrolls'], f'{where}: the drawer scrolls when its content is taller than its room')
        self.assertTrue(drawer['connection_shown'], f'{where}: the connection setting is part of the measured content')
        self.assertGreater(len(drawer['reached']), 6, where)
        for child in drawer['reached']:
            self.assertTrue(child['inside'], f"{where}: {child['id']} cannot be brought into view")
        self.assertGreater(drawer['about_text'], 40, where)
        self.assertTrue(drawer['about_inside'] and drawer['about_width_fits'],
                        f'{where}: the "not affiliated" notice is cut off (content {drawer["content"]}, room {drawer["room"]})')
        self.assertGreaterEqual(dock['rows'], 5, where)  # launcher, mods, failure, connection, lobby, source
        self.assertTrue(dock['play_in_view'] and dock['updates_in_view'] and dock['last_row_reached'],
                        f'{where}: the notices above Play')
        if height == HEIGHT:
            self.assertGreater(dock['stage_height'], 250, f'{where}: the notices leave the news its room')
        self.assertTrue(overlays['gate_in_view'] and overlays['modal_in_view'], f'{where}: the gate and the dialog')
        return drawer

    def test_nothing_is_cut_off_in_any_language(self):
        for language in ('en', 'ru', 'uk'):
            with self.subTest(language=language):
                self.check(language, HEIGHT)

    def test_a_shorter_window_scrolls_instead_of_cutting(self):
        drawer = self.check('ru', 480)
        self.assertGreater(drawer['content'], drawer['room'])  # this height does need the scroll: the test bites


if __name__ == '__main__':
    unittest.main()
