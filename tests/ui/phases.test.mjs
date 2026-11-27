// The phases, the progress and the notices as pure functions (ui/app/page/phases.js, notices.js), without a page.
//     node --test tests/ui/        (tests/test_ui.py runs it when Node.js is installed)
import assert from 'node:assert/strict';
import test from 'node:test';

import {patchNote, updateRows} from '../../ui/app/page/notices.js';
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
    detail: 'The launcher copies your Steam copy into its own game folder on another drive: 23 GB (10 GB free there).',
    warn: false,
  });
  const linked = state('setup', {setup: {files: 3, removals: 0, download_bytes: 0, free_bytes: -1, linked: true}});
  assert.equal(statusLines(linked, 'en').detail, 'The launcher builds its own game folder from your Steam copy: ' +
               'hard links, no extra space.');
  assert.equal(statusLines(state('update'), 'en').detail, '4 files to update from your Steam copy.');
  assert.equal(statusLines(state('ready', {update: {checked_online: false}}), 'en').title,
               'Game checked (server not reachable)');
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

test('Steam moved the game: Rebuild where links reach, a notice where Steam\'s copy is gone', () => {
  const moved = state('ready', {source: {moved: true, rebuild: true, own_bytes: 23 * GB}});
  const [row] = updateRows(moved, 'en');
  assert.ok(row.text.includes('23 GB') && row.text.includes('C:\\Steam\\Survarium'), row.text);
  assert.deepEqual(row.action, {cmd: 'rebuild', label: 'Rebuild', disabled: false});
  assert.equal(updateRows(state('ready', {source: {moved: true, own_bytes: GB}}), 'en')[0].action, null);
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
