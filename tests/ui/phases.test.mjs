// The phases, the progress and the notices as pure functions (ui/app/page/phases.js, notices.js), without a page.
//     node --test tests/ui/        (tests/test_ui.py runs it when Node.js is installed)
import assert from 'node:assert/strict';
import test from 'node:test';

import {TEXTS} from '../../ui/app/page/i18n.js';
import {connectionLine, movePlanText, patchNote, updateRows} from '../../ui/app/page/notices.js';
import {currentView, nextProgress, playButton, playCommand, progressBar, progressLines, stageChanged, startsNewRun,
        statusLines} from '../../ui/app/page/phases.js';

const GB = 2 ** 30;

function state(phase, extra = {}) {
  return {
    phase, problem: '', version: '1.2.0',
    game: {path: 'D:\\Game', source: 'C:\\Steam\\Survarium'},
    setup: {files: 3, removals: 1, download_bytes: 0, copy_bytes: 23 * GB, free_bytes: 10 * GB, linked: false},
    update: {checked_online: true, launcher: {}, mods: {}, error: ''},
    settings: {visual_patch: false},
    patch: {}, source: {},
    ...extra,
  };
}

test('Play: what it says and when it is pressed', () => {
  assert.deepEqual(playButton('ready', null), {label: 'play', disabled: false, alert: false});
  assert.deepEqual(playButton('stuck', null), {label: 'close_game', disabled: false, alert: true});
  assert.equal(playButton('running', null).disabled, true);
  assert.equal(playButton('something new', null).label, 'wait');
  for (const stage of ['checking', 'linking', 'copying', 'download']) {
    assert.deepEqual(playButton('working', stage), {label: 'cancel', disabled: false, alert: false}, stage);
  }
  assert.deepEqual(playButton('working', 'swapping'), {label: 'wait', disabled: true, alert: false});
  assert.deepEqual(playButton('working', undefined), {label: 'wait', disabled: true, alert: false});
});

test('Play sends the phase\'s command; a stuck game asks first', () => {
  assert.equal(playCommand('ready'), 'play');
  assert.equal(playCommand('update'), 'prepare');
  assert.equal(playCommand('working'), 'cancel');
  assert.equal(playCommand('stuck'), '');
  assert.equal(playCommand('checking'), '');
});

test('the status line names the setup\'s size and the free space', () => {
  assert.deepEqual(statusLines(state('setup'), 'en'), {
    title: 'Ready to set up the game',
    detail: 'The launcher copies your game files into its own game folder on another drive: 23 GB (10 GB free there).',
    warn: false,
  });
  const linked = state('setup', {setup: {files: 3, removals: 0, download_bytes: 0, free_bytes: -1, linked: true}});
  assert.equal(statusLines(linked, 'en').detail, 'The launcher builds its own game folder from your game files: ' +
               'hard links, no extra space.');
  assert.equal(statusLines(state('update'), 'en').detail, '4 files to update from your game files.');
});

test('a launcher that could not install itself says so above Play, with the logs', () => {
  const rows = updateRows(state('ready', {install: 'no_place'}), 'en');
  assert.equal(rows.length, 1);
  assert.ok(rows[0].warn && rows[0].text.startsWith('The launcher could not install itself'), rows[0].text);
  assert.equal(rows[0].action.cmd, 'open_logs');
  assert.equal(updateRows(state('ready'), 'en').length, 0);
});

test('another launcher holding the folder is said plainly and blocks Play; a failed job leaves Play open', () => {
  assert.deepEqual(playButton('busy', null), {label: 'wait', disabled: true, alert: false});
  assert.equal(playCommand('busy'), '');
  const busy = statusLines(state('busy'), 'en');
  assert.equal(busy.title, 'The game folder is in use by another launcher');
  assert.ok(busy.detail.startsWith('Another Resurvarium Launcher is working on this game folder'), busy.detail);
  const failed = state('ready', {problem: 'write', problem_info: {count: 0, file: 'game/resources.01.db', reason: 'in_use'}});
  assert.deepEqual(playButton('ready', null), {label: 'play', disabled: false, alert: false});
  assert.equal(statusLines(failed, 'en').warn, true);
  assert.ok(statusLines(failed, 'en').detail.includes('game/resources.01.db'), statusLines(failed, 'en').detail);
});

test('a ready game says what the check compared, never more', () => {
  const full = state('ready', {verified: {level: 'full', reason: '', online: true, checked: 1764000000}});
  assert.deepEqual(statusLines(full, 'en'), {title: 'Game files verified', detail: '', warn: false});
  const kept = state('ready', {verified: {level: 'full', reason: '', online: false, checked: 1764000000}});
  const date = new Date(1764000000 * 1000).toLocaleDateString('en');
  assert.equal(statusLines(kept, 'en').title,
               `Game files verified against the file list checked on ${date} (server not reachable)`);
  for (const reason of ['offline', 'no_list', 'refused', 'list_failed']) {
    const partial = statusLines(state('ready', {verified: {level: 'partial', reason, online: false, checked: 0}}), 'en');
    assert.equal(partial.title, 'Only the game program was checked');
    assert.ok(partial.detail.includes('not compared') && !partial.detail.includes('{'), partial.detail);
  }
  // a state without the field (an older native side) claims the least
  assert.equal(statusLines(state('ready'), 'en').title, 'Only the game program was checked');
});

test('game files that do not verify are counted and the first is named, with the folder they are missing in', () => {
  const failed = state('update', {problem: 'game_files', problem_info: {count: 3, file: 'game/resources.00.db'}});
  const detail = statusLines(failed, 'en').detail;
  assert.equal(detail, '3 game files are missing or different in C:\\Steam\\Survarium (the first: ' +
               'game/resources.00.db). Choose a complete game folder to repair from (Settings, Game files), then ' +
               'try again.');
});

test('moving the game folder: the question says where, how much and that the old folder goes; refusals say why', () => {
  const plan = {to: 'C:\\Games\\Survarium', from: 'G:\\Resurvarium\\Survarium', source: 'G:\\Game', refusal: '',
                linked: false, copy_bytes: 23 * GB, needed_bytes: 24 * GB, free_bytes: 34 * GB};
  const copy = movePlanText(plan, 'en');
  assert.equal(copy.question, true);
  assert.equal(copy.title, 'Move the game folder?');
  assert.equal(copy.text, 'The game folder will be built at C:\\Games\\Survarium. That is another drive than your game ' +
               'files, so every file is copied: 23 GB (34 GB free there). The current game folder ' +
               'G:\\Resurvarium\\Survarium is removed afterwards.');
  const linked = movePlanText({...plan, to: 'G:\\New', linked: true, copy_bytes: 4096}, 'en');
  assert.ok(linked.question && linked.text.includes('linked') && linked.text.includes('1 MB') &&
            linked.text.includes('removed afterwards'), linked.text);
  const space = movePlanText({...plan, refusal: 'space', free_bytes: 10 * GB}, 'en');
  assert.equal(space.question, false);
  assert.ok(space.text.includes('24 GB') && space.text.includes('10 GB'), space.text);  // the copy and its reserve
  for (const language of ['en', 'ru', 'uk']) {
    for (const refusal of ['same', 'inside_folder', 'inside_source', 'not_empty', 'space']) {
      const refused = movePlanText({...plan, refusal}, language);
      assert.ok(!refused.question && refused.text.length > 15 && !refused.text.includes('{') &&
                !refused.text.startsWith('move_'), `${language} ${refusal}: ${refused.text}`);
    }
    for (const way of [true, false]) {
      const text = movePlanText({...plan, linked: way}, language).text;
      assert.ok(text.includes(plan.to) && text.includes(plan.from) && !text.includes('{'), `${language}: ${text}`);
    }
  }
});

test('a file that could not be put in place is named with the reason, in every language', () => {
  const failed = state('update', {problem: 'write', problem_info: {count: 0, file: 'game/resources.07.db', reason: 'in_use'}});
  assert.equal(statusLines(failed, 'en').detail, 'A file could not be put in place: game/resources.07.db (another ' +
               'program has it open). Close the game and any program that uses this file, then try again. Details: ' +
               'Settings, Open logs folder.');
  for (const language of ['en', 'ru', 'uk']) {
    for (const reason of ['in_use', 'denied', 'too_long', 'full', 'other', '']) {
      const info = {count: 0, file: 'game/a.db', reason};
      const detail = statusLines(state('update', {problem: 'write', problem_info: info}), language).detail;
      assert.ok(detail.includes('game/a.db') && !detail.includes('{') && !detail.includes('write_'), `${language} ${reason}: ${detail}`);
    }
  }
});

// Only the Steam integration's own settings (keys steam*) name Steam: the game itself may come from anywhere.
test('the texts name folders and files, never a store', () => {
  for (const language of ['en', 'ru', 'uk']) {
    for (const [key, text] of Object.entries(TEXTS[language])) {
      assert.ok(key.startsWith('steam') || !/steam/i.test(text), `${language} ${key}: ${text}`);
    }
  }
});

test('the connection: what is blocked is named with its ports, and a start whose lobby did not open is said', () => {
  const result = {known: true, entry: 'main', problem: 'match', ports: 'UDP 65002, 65004', loss: 0, delay: 30};
  const blocked = state('ready', {connection: {names: ['main', 'low'], setting: 'auto', result, note: '', next: 'main'}});
  const [row] = updateRows(blocked, 'en');
  assert.ok(row.warn && row.text.includes('UDP 65002, 65004') && !row.text.includes('{'), row.text);
  assert.deepEqual(row.action, {cmd: 'check_connection', label: 'Check connection', disabled: false});
  const fine = {known: true, entry: 'low', problem: '', ports: '', loss: 0, delay: 31};
  assert.deepEqual(updateRows(state('ready', {connection: {names: ['main', 'low'], result: fine}}), 'en'), []);
  assert.equal(connectionLine({result: fine}, 'en'), 'Server reachable through "low": 31 ms, 0% loss.');
  assert.equal(connectionLine({result: {...fine, others: [{entry: 'main', ports: 'UDP 65001'}]}}, 'en'),
               'Server reachable through "low": 31 ms, 0% loss. "main" is blocked on your connection: UDP 65001.');
  assert.equal(connectionLine({result: {known: false}}, 'en'), 'Not checked yet.');
  assert.equal(connectionLine(undefined, 'en'), 'Not checked yet.');
  const failed = {names: ['main', 'low'], result: fine, note: 'lobby_failed', note_entry: 'main', next: 'low'};
  const [switched] = updateRows(state('ready', {connection: failed}), 'en');
  assert.ok(switched.text.includes('"main"') && switched.text.includes('"low"') && switched.action === null, switched.text);
  const same = updateRows(state('ready', {connection: {...failed, next: 'main'}}), 'en')[0];
  assert.ok(same.text.includes('send us the logs'), same.text);
  const all = updateRows(state('ready', {connection: {...failed, note: 'lobby_failed_all'}}), 'en')[0];
  assert.deepEqual(all.action, {cmd: 'open_logs', label: 'Open logs folder', disabled: false});
  for (const language of ['en', 'ru', 'uk']) {
    for (const problem of ['tcp', 'lobby', 'match', 'large', 'none', 'down']) {
      const line = connectionLine({result: {...result, problem}}, language);
      assert.ok(line.length > 20 && !line.includes('{') && !line.startsWith('reach_'), `${language} ${problem}: ${line}`);
    }
  }
});

test('a failure replaces the detail in the phases that show one, never while a job runs', () => {
  const failed = statusLines(state('update', {problem: 'space'}), 'uk');
  assert.ok(failed.warn);
  assert.ok(failed.detail.includes('23 GB') && failed.detail.includes('10 GB'), failed.detail);
  assert.equal(statusLines(state('working', {problem: 'space'}), 'en').warn, false);
});

test('the bar: a sweep while busy, the share once it is known, full when ready', () => {
  assert.deepEqual(progressBar('checking', null), {reporting: false, known: false, share: 0, busy: true, width: ''});
  assert.equal(progressBar('ready', null).width, '100%');
  assert.equal(progressBar('setup', null).width, '0');
  const copying = progressBar('working', {stage: 'copying', done: GB, total: 4 * GB});
  assert.deepEqual(copying, {reporting: true, known: true, share: 0.25, busy: false, width: '25.0%'});
  assert.equal(progressBar('working', {stage: 'copying', done: 5, total: 4}).width, '100.0%');
  assert.equal(progressBar('checking', {stage: 'download', done: 1, total: 2}).reporting, false);
});

test('a reporting stage shows its share, then files or bytes with the speed', () => {
  const copying = {stage: 'copying', done: GB, total: 4 * GB, rate: 0};
  assert.deepEqual(progressLines(copying, progressBar('working', copying), 'en'),
                   {title: 'Copying game files… 25%', detail: '1 GB of 4 GB · –/s'});
  const linking = {stage: 'linking', done: 40, total: 120, rate: 0};
  assert.equal(progressLines(linking, progressBar('working', linking), 'en').detail, '40 of 120 files');
  const unknown = {stage: 'download', done: 0, total: 0, rate: 0};
  assert.deepEqual(progressLines(unknown, progressBar('working', unknown), 'en'),
                   {title: 'Downloading… 0%', detail: ''});
});

test('the speed is smoothed within a stage and starts afresh with a new one', () => {
  const first = nextProgress(null, {stage: 'download', done: 0, total: 100}, 1000);
  assert.equal(first.rate, 0);
  const second = nextProgress(first, {stage: 'download', done: 1000, total: 10000}, 2000);
  assert.equal(second.rate, 1000);  // bytes a second
  const third = nextProgress(second, {stage: 'download', done: 3000, total: 10000}, 3000);
  assert.equal(third.rate, 1000 * 0.8 + 2000 * 0.2);
  assert.equal(nextProgress(third, {stage: 'swapping', done: 1, total: 5}, 4000).rate, 0);
  assert.equal(nextProgress(third, {stage: 'download', done: 10, total: 10000}, 4000).rate, 0);  // went back: anew
  assert.ok(stageChanged(null, {stage: 'download'}));
  assert.ok(stageChanged(third, {stage: 'swapping'}));
  assert.ok(!stageChanged(third, {stage: 'download'}));
});

test('a new check or job drops the last one\'s progress', () => {
  assert.ok(startsNewRun(state('ready'), state('working')));
  assert.ok(startsNewRun(state('working'), state('checking')));
  assert.ok(!startsNewRun(state('working'), state('working')));
  assert.ok(!startsNewRun(state('working'), state('ready')));
  assert.ok(!startsNewRun(null, state('working')));
});

test('the screen: wait, sign in, find the game, then the launcher', () => {
  const signedIn = {email: 'player@example.test'};
  assert.equal(currentView(null, signedIn), 'wait');
  assert.equal(currentView(state('ready'), null), 'wait');
  assert.equal(currentView(state('checking', {game: {path: ''}}), signedIn), 'wait');
  assert.equal(currentView(state('ready'), {email: ''}), 'sign_in');
  assert.equal(currentView(state('no_game'), signedIn), 'locate');
  assert.equal(currentView(state('checking'), signedIn), 'main');
});

test('the update bar: each update with its button, nothing installs while the game runs', () => {
  const update = {launcher: {available: true, version: '1.3.0'}, mods: {available: true}, error: 'HTTP 500'};
  const rows = updateRows(state('ready', {update}), 'en');
  assert.deepEqual(rows.map(row => row.text), ['Launcher update available: version 1.3.0',
                                               'Client mods update available',
                                               'Update failed (HTTP 500). Try again later; details are in the logs folder.']);
  assert.deepEqual(rows[0].action, {cmd: 'update_launcher', label: 'Update', disabled: false});
  assert.equal(rows[2].warn, true);
  const running = updateRows(state('running', {update}), 'en');
  assert.ok(running[0].text.endsWith(' Close the game to update.') && running[0].action.disabled);
  const busy = updateRows(state('ready', {update: {launcher: {busy: true}, mods: {available: true}, error: 'x'}}), 'en');
  assert.deepEqual(busy.map(row => row.text), ['Updating the launcher… it restarts by itself.',
                                               'Client mods update available']);
  assert.equal(busy[1].action.disabled, true);
});

test('the source folder moved: Rebuild where links reach, a notice without a size where it is gone', () => {
  const moved = state('ready', {source: {moved: true, rebuild: true, own_bytes: 23 * GB}});
  const [row] = updateRows(moved, 'en');
  assert.ok(row.text.includes('23 GB') && row.text.includes('C:\\Steam\\Survarium'), row.text);
  assert.deepEqual(row.action, {cmd: 'rebuild', label: 'Rebuild', disabled: false});
  const gone = updateRows(state('ready', {source: {moved: true, own_bytes: GB}}), 'en')[0];
  assert.equal(gone.action, null);
  assert.ok(!/\d/.test(gone.text), 'no size is claimed for a folder whose source is gone: ' + gone.text);
  assert.deepEqual(updateRows(state('working', {source: {moved: true, rebuild: true}}), 'en'), []);
});

test('the patch note says why the visual patch is not applied, only while it is switched on', () => {
  const on = {visual_patch: true};
  assert.deepEqual(patchNote(state('ready', {patch: {problem: 'download'}}), 'en'), {text: '', warn: false});
  assert.equal(patchNote(state('ready', {settings: on, patch: {checking: true}}), 'en').text, 'Preparing the visual patch…');
  assert.equal(patchNote(state('ready', {settings: on, patch: {active: true}}), 'en').warn, false);
  const failed = patchNote(state('ready', {settings: on, patch: {problem: 'selftest'}}), 'ru');
  assert.ok(failed.warn && failed.text.includes('session\\launcher.log'), failed.text);
  assert.deepEqual(patchNote(state('running', {settings: on, patch: {problem: 'selftest'}}), 'en'), {text: '', warn: false});
});
