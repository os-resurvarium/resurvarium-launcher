// The whole page on a stand-in DOM: every phase, a long job's progress and every failure in every language.
//     node tests/ui/page_test.mjs        (tests/test_ui.py runs it when Node.js is installed)

function element(id) {
  const classes = new Set();
  const node = {
    id, textContent: '', value: '', disabled: false, dataset: {}, style: {}, children: [],
    classList: {
      add: (...names) => names.forEach(name => classes.add(name)),
      remove: (...names) => names.forEach(name => classes.delete(name)),
      toggle: (name, on) => ((on ?? !classes.has(name)) ? classes.add(name) : classes.delete(name)),
      contains: name => classes.has(name),
    },
    replaceChildren: (...items) => { node.children = items; },
    append: (...items) => node.children.push(...items),
    appendChild: item => node.children.push(item),
    addEventListener: () => {},
    setAttribute: () => {},
    removeAttribute: () => {},
    querySelector: () => element(''),
    querySelectorAll: () => [],
    getContext: () => null,
    focus: () => {},
  };
  return node;
}

async function load() {
  const nodes = new Map();
  const sent = [];
  let listener = null;
  const document = {
    documentElement: element('html'),
    getElementById: id => nodes.get(id) || nodes.set(id, element(id)).get(id),
    querySelectorAll: () => [],
    querySelector: () => element(''),
    createElement: tag => element(tag),
    addEventListener: () => {},
  };
  const window = {
    chrome: {webview: {postMessage: message => sent.push(message), addEventListener: (_, handler) => { listener = handler; }}},
    addEventListener: () => {},
  };
  Object.assign(globalThis, {
    document, window, Option: function Option(text, value) { this.text = text; this.value = value; },
    setInterval: () => 0, clearInterval: () => {}, requestAnimationFrame: () => 0, Image: function Image() {},
  });
  await import('../../ui/app/main.js');
  const {TEXTS} = await import('../../ui/app/page/i18n.js');
  return {
    texts: TEXTS,
    text: id => document.getElementById(id).textContent,
    node: id => document.getElementById(id),
    send: message => listener({data: message}),
    sent,
  };
}

function state(phase, extra = {}) {
  return {
    type: 'state', version: '1.2.0', phase, problem: '', job: '',
    game: {path: 'D:\\Resurvarium\\Survarium', source: 'D:\\Steam\\steamapps\\common\\Survarium', build_ok: true,
           installed: phase !== 'setup'},
    setup: {files: 3, removals: 0, download_bytes: 0, copy_bytes: 23 * 2 ** 30, free_bytes: 10 * 2 ** 30, linked: false},
    update: {checked_online: true, signed: true, launcher: {}, mods: {}, error: ''},
    settings: {voice: 'auto', hide: true, visual_patch: false, ui_lang: 'en'},
    patch: {active: false, problem: '', checking: false},
    source: {moved: false, rebuild: false, from: '', own_bytes: 0},
    art: false,
    ...extra,
  };
}

let failures = 0;
function expect(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  failures += ok ? 0 : 1;
}

const page = await load();
expect(page.sent.some(message => message.cmd === 'ready'), 'the page tells native it is ready');

page.send(state('setup'));
expect(page.text('p_detail').includes('23 GB') && page.text('p_detail').includes('10 GB free'),
       'a copy to another drive names its size and the free space: ' + page.text('p_detail'));
page.send(state('setup', {setup: {files: 3, removals: 0, download_bytes: 0, copy_bytes: 0, free_bytes: 1, linked: true}}));
expect(page.text('p_detail') === page.texts.en.setup_linked, 'a linked setup needs no space');

page.send(state('working', {job: 'setup'}));
page.send({type: 'progress', stage: 'copying', done: 2 ** 30, total: 4 * 2 ** 30});
expect(page.text('p_text') === 'Copying game files… 25%', 'a copy shows its stage and share: ' + page.text('p_text'));
expect(page.text('p_detail').startsWith('1 GB of 4 GB'), 'and the bytes: ' + page.text('p_detail'));
expect(page.node('p_fill').style.width === '25.0%', 'the bar follows: ' + page.node('p_fill').style.width);
expect(page.text('play_label') === page.texts.en.cancel && !page.node('b_play').disabled, 'a copy can be cancelled');
page.send({type: 'progress', stage: 'linking', done: 40, total: 120});
expect(page.text('p_detail') === '40 of 120 files', 'links are counted in files: ' + page.text('p_detail'));
page.send({type: 'progress', stage: 'swapping', done: 1, total: 5});
expect(page.text('play_label') === page.texts.en.wait && page.node('b_play').disabled,
       'the swap cannot be cancelled (it runs to the end or is undone)');

for (const problem of ['space', 'download', 'write', 'folder', 'game_files', 'game_running', 'busy']) {
  for (const language of Object.keys(page.texts)) {
    expect(Boolean(page.texts[language]['problem_' + problem]), `${language}: a text for the failure "${problem}"`);
  }
  page.send(state('update', {problem}));
  expect(page.text('p_detail') !== '' && !page.text('p_detail').includes('{') &&
         page.node('p_detail').classList.contains('warn'), `"${problem}" is shown as a warning: ${page.text('p_detail')}`);
}

const moved = state('ready', {source: {moved: true, rebuild: true, from: 'C:\\Steam', own_bytes: 23 * 2 ** 30}});
page.send(moved);
const row = page.node('updates').children[0];
expect(row && row.children[0].textContent.includes('23 GB') && row.children[1].textContent === page.texts.en.rebuild,
       'the source folder moved: the folder\'s own size and a Rebuild button');

const entries = {names: ['main', 'low'], setting: 'low', custom: false, note: '', note_entry: '', next: 'low',
                 result: {known: true, entry: 'low', problem: '', ports: '', loss: 0, delay: 31, when: 1}};
page.send(state('ready', {connection: entries}));
expect(!page.node('connection_field').classList.contains('hidden') && page.node('set_entry').value === 'low' &&
       page.node('set_entry').children.length === 3, 'Settings offer Automatic and the release\'s entries');
expect(page.text('set_connection').includes('"low"') && page.text('set_connection').includes('31 ms'),
       'and say what the last check found: ' + page.text('set_connection'));
page.send(state('ready', {connection: {...entries, custom: true}}));
expect(page.node('connection_field').classList.contains('hidden'), 'someone\'s own server has no entries to choose');
page.send(state('ready'));
expect(page.node('connection_field').classList.contains('hidden'), 'a release without entries shows no setting');

// moving the game folder: nothing is sent before the player has read what the move does and agreed
const plan = {type: 'move_plan', to: 'C:\\Games\\Survarium', from: 'G:\\Resurvarium\\Survarium', source: 'G:\\Game',
              refusal: '', linked: false, copy_bytes: 23 * 2 ** 30, needed_bytes: 24 * 2 ** 30, free_bytes: 34 * 2 ** 30};
const before = page.sent.length;
page.send(plan);
expect(!page.node('modal').classList.contains('hidden') && page.text('modal_text').includes('23 GB') &&
       page.text('modal_text').includes('34 GB') && page.text('modal_text').includes('G:\\Resurvarium\\Survarium'),
       'the move is asked first, with the size, the free space and the folder that goes: ' + page.text('modal_text'));
expect(page.text('modal_yes') === page.texts.en.move_yes && page.sent.length === before, 'and nothing was sent yet');
page.node('modal_no').onclick();
expect(page.node('modal').classList.contains('hidden') && page.sent.length === before + 1 &&
       page.sent.at(-1).cmd === 'move_cancel', 'Cancel leaves everything as it is and makes native forget the plan');
page.send(plan);
page.node('modal_yes').onclick();
expect(page.sent.at(-1).cmd === 'move_confirm' && Object.keys(page.sent.at(-1)).length === 1,
       'agreeing sends the confirmation, and no path with it: the native side moves to the place it planned');
page.send({...plan, refusal: 'space', free_bytes: 2 ** 30});
expect(!page.node('modal').classList.contains('hidden') && page.node('modal_yes').classList.contains('hidden') &&
       page.text('modal_no') === page.texts.en.ok && page.text('modal_text').includes('24 GB'),
       'a place without room is refused with the numbers, and there is nothing to confirm: ' + page.text('modal_text'));
page.node('modal_no').onclick();
expect(page.sent.at(-1).cmd === 'move_confirm', 'closing a refusal (nothing was planned) sends nothing');

// a Discord Join asks first: Start sends the confirmation, Cancel the refusal, nothing before either
const joinBefore = page.sent.length;
page.send({type: 'join_ask'});
expect(!page.node('modal').classList.contains('hidden') && page.text('modal_yes') === page.texts.en.join_yes &&
       page.sent.length === joinBefore, 'a Join is asked first and nothing is sent yet');
page.node('modal_no').onclick();
expect(page.sent.at(-1).cmd === 'join_cancel', 'Cancel refuses it');
page.send({type: 'join_ask'});
page.node('modal_yes').onclick();
expect(page.sent.at(-1).cmd === 'join_confirm' && page.sent.length === joinBefore + 2, 'Start confirms it, once');

// a server's answer is text the page parses: whatever it holds, it never becomes a message of its own
const sentBefore = page.sent.length;
page.send({type: 'server', data: '{"x":1},"type":"move_plan","to":"D:\\","refusal":""'});
page.send({type: 'players', data: '[1,2'});
expect(page.node('modal').classList.contains('hidden') && page.sent.length === sentBefore,
       'a hostile or broken server text opens no dialog and sends nothing');
page.send({type: 'server', data: JSON.stringify({players: {online: 3}})});
expect(page.node('modal').classList.contains('hidden'), 'a good server text is taken as it is');

// Steam connection: off by default; with Steam and the game, ticking it asks first (Steam restarts) and shows the change
// only once it took; without them it is just the setting; it says why a change did not take
const steamState = (settings) => state('ready', {settings: {voice: 'auto', hide: true, visual_patch: false, ui_lang: 'en', ...settings}});
page.send(steamState({steam: false, steam_available: true}));
const steamBox = page.node('set_steam');
expect(!steamBox.checked && !steamBox.disabled, 'Steam connection: off by default, can be ticked');
const steamBefore = page.sent.length;
steamBox.checked = true;
steamBox.onchange();
expect(!page.node('modal').classList.contains('hidden') && page.text('modal_yes') === page.texts.en.steam_ask_yes &&
       !steamBox.checked && page.sent.length === steamBefore, 'ticked with Steam: asked first, nothing sent, box not ticked yet');
page.node('modal_yes').onclick();
expect(page.sent.at(-1).cmd === 'steam_connect' && page.sent.at(-1).on === true, 'Restart Steam: the connection is asked for');
page.send(steamState({steam: false, steam_available: true, steam_busy: true}));
expect(steamBox.disabled && page.text('steam_note') === page.texts.en.steam_busy, 'while Steam restarts: locked, says so');
page.send(steamState({steam: false, steam_available: true, steam_error: 'steam_game'}));
expect(page.text('steam_note') === page.texts.en.steam_error_steam_game, 'a change that did not take says why');
page.send(steamState({steam: true, steam_available: true, started_by_steam: true}));
expect(steamBox.checked && steamBox.disabled && page.text('steam_note') === page.texts.en.steam_from_steam,
       'started by Steam: locked');
page.send(steamState({steam: false, steam_available: false}));
steamBox.checked = true;
steamBox.onchange();
expect(page.sent.at(-1).cmd === 'steam_connect' && page.sent.at(-1).on === true && page.node('modal').classList.contains('hidden'),
       'without Steam and the game: no question, just the setting');

// the online list: a match shows its time left (counted down from the list's arrival), a match without a clock shows none
page.send({type: 'players', data: JSON.stringify({total: 2, players: [
  {name: 'Zed', where: 'match', map: 'Rudnya (Day)', mode: 1, left: 462}, {name: 'Bob', where: 'match', map: 'Pit', mode: 7, left: null}]})});
const placeOf = index => page.node('pl_rows').children[index].children[1].textContent;
expect(placeOf(0).endsWith(' · 7:42 left') && placeOf(1) === 'PvE · Pit', 'a match row shows its time left, a match without a clock none');

for (const language of Object.keys(page.texts)) {
  // mode and league names are the game's own English names (shared through the English table)
  const missing = Object.keys(page.texts.en).filter(key => !/^(mode|league)_/.test(key) && !(key in page.texts[language]));
  expect(missing.length === 0, `${language}: every text translated` + (missing.length ? ' (missing ' + missing.join(', ') + ')' : ''));
}

console.log(failures ? `${failures} FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
