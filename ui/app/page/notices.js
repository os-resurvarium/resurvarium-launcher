// The update bar's rows and the patch note, as pure functions.
import {formatBytes} from './format.js';
import {translate} from './i18n.js';

function releaseRows(update) {
  const launcher = update.launcher || {};
  const mods = update.mods || {};
  const rows = [];
  if (launcher.busy) {
    rows.push({key: 'upd_launcher_busy'});
  } else if (launcher.available) {
    rows.push({key: 'upd_launcher', values: {v: launcher.version}, cmd: 'update_launcher'});
  }
  if (mods.busy) {
    rows.push({key: 'upd_mods_busy'});
  } else if (mods.available) {
    rows.push({key: 'upd_mods', cmd: 'update_mods'});
  }
  if (update.error && !launcher.busy && !mods.busy) {
    rows.push({key: 'upd_failed', values: {e: update.error}, warn: true});
  }
  return rows;
}

// What the native side found for the place the player chose: the dialog's title and text, and whether it is a
// question (the move may run) or a refusal.
export function movePlanText(plan, language) {
  const values = {to: plan.to, from: plan.from, source: plan.source,
                  size: formatBytes(plan.refusal === 'space' ? plan.needed_bytes : plan.copy_bytes, language),
                  free: plan.free_bytes >= 0 ? formatBytes(plan.free_bytes, language) : '?'};
  if (plan.refusal) {
    return {question: false, title: translate(language, 'move_refused_title'),
            text: translate(language, 'move_' + plan.refusal, values)};
  }
  return {question: true, title: translate(language, 'move_title'),
          text: translate(language, plan.linked ? 'move_linked' : 'move_copy', values)};
}

// The settings' line about the last connection check.
export function connectionLine(connection, language) {
  const result = (connection || {}).result || {};
  if (!result.known) {
    return translate(language, 'reach_unknown');
  }
  const key = result.problem ? 'reach_' + result.problem : 'reach_ok';
  const values = {entry: result.entry, ports: result.ports, delay: result.delay, loss: result.loss};
  // the entries the game does not go through, each with what is blocked on it
  const others = (result.others || []).map(other => translate(language, 'reach_other', other));
  return [translate(language, key, values), ...others].join(' ');
}

// What the connection check found blocked, and what the last start showed that the check did not.
function connectionRows(state) {
  const connection = state.connection || {};
  const result = connection.result || {};
  const rows = [];
  if (result.known && result.problem) {
    rows.push({key: 'reach_' + result.problem, values: {entry: result.entry, ports: result.ports}, warn: true,
               cmd: 'check_connection', button: 'reach_check'});
  }
  if (connection.note === 'lobby_failed') {
    const switched = Boolean(connection.next) && connection.next !== connection.note_entry;
    rows.push({key: switched ? 'reach_lobby_failed' : 'reach_lobby_failed_same',
               values: {entry: connection.note_entry, next: connection.next}, warn: true});
  } else if (connection.note === 'lobby_failed_all') {
    rows.push({key: 'reach_lobby_failed_all', warn: true, cmd: 'open_logs', button: 'logs'});
  }
  return rows;
}

// The folder the game folder was set up from moved or is gone.
function sourceRows(state, language) {
  const source = state.source || {};
  if (!source.moved || state.phase === 'working') {
    return [];
  }
  const values = {to: state.game.source, path: state.game.path, size: formatBytes(source.own_bytes, language)};
  return [source.rebuild ? {key: 'moved_rebuild', values, cmd: 'rebuild', button: 'rebuild'} : {key: 'source_gone', values}];
}

// While the game runs nothing installs.
export function updateRows(state, language) {
  const update = state.update || {};
  const updating = Boolean((update.launcher || {}).busy || (update.mods || {}).busy);
  const running = state.phase === 'running';
  const install = state.install ? [{key: 'install_' + state.install, warn: true, cmd: 'open_logs', button: 'logs'}] : [];
  const rows = [...releaseRows(update), ...install, ...connectionRows(state), ...sourceRows(state, language)];
  return rows.map(row => {
    const waits = row.cmd && running ? ' ' + translate(language, 'upd_after_game') : '';
    return {
      text: translate(language, row.key, row.values) + waits,
      warn: Boolean(row.warn),
      action: row.cmd ? {cmd: row.cmd, label: translate(language, row.button || 'upd_now'), disabled: running || updating}
                      : null,
    };
  });
}

export function patchNote(state, language) {
  const patch = state.patch || {};
  if (!state.settings.visual_patch || state.phase === 'running') {
    return {text: '', warn: false};
  }
  if (patch.checking) {
    return {text: translate(language, 'patch_checking'), warn: false};
  }
  if (patch.active) {
    return {text: translate(language, 'patch_ready'), warn: false};
  }
  if (patch.problem) {
    return {text: translate(language, 'patch_' + patch.problem) + ' ' + translate(language, 'patch_plain'), warn: true};
  }
  return {text: '', warn: false};
}
