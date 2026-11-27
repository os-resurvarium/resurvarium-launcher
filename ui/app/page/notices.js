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

// Steam moved or removed the game: the game folder became a full copy.
function sourceRows(state, language) {
  const source = state.source || {};
  if (!source.moved || state.phase === 'working') {
    return [];
  }
  const values = {to: state.game.source, path: state.game.path, size: formatBytes(source.own_bytes, language)};
  return [source.rebuild ? {key: 'moved_rebuild', values, cmd: 'rebuild', button: 'rebuild'} : {key: 'steam_gone', values}];
}

// While the game runs nothing installs.
export function updateRows(state, language) {
  const update = state.update || {};
  const updating = Boolean((update.launcher || {}).busy || (update.mods || {}).busy);
  const running = state.phase === 'running';
  const rows = [...releaseRows(update), ...sourceRows(state, language)];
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
