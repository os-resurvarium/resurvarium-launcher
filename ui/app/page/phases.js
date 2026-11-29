// Pure functions of the state and progress messages: Play, the status line, the bar and the screen.
import {formatBytes} from './format.js';
import {translate} from './i18n.js';

// Stages the player may stop: never the swap itself.
const CANCELLABLE_STAGES = ['checking', 'linking', 'copying', 'download'];
// Stages counted in files; the rest count bytes.
const COUNTED_STAGES = ['linking', 'swapping'];
const PLAY_LABELS = {checking: 'wait', busy: 'wait', no_game: 'find', wrong_build: 'unsupported', ready: 'play', starting: 'starting',
                     running: 'in_game', stuck: 'close_game', setup: 'set_up', update: 'update'};
const PLAY_COMMANDS = {no_game: 'pick_folder', ready: 'play', setup: 'prepare', update: 'prepare', working: 'cancel'};
const BLOCKED_PHASES = ['checking', 'busy', 'wrong_build', 'starting', 'running'];
// phases whose failure (state.problem) replaces the detail line until the next try
const PROBLEM_PHASES = ['setup', 'update', 'ready', 'stuck'];
const SWEEPING_PHASES = ['checking', 'starting', 'working'];  // busy without a known share: the bar sweeps
const FULL_PHASES = ['ready', 'running'];
const RUN_PHASES = ['checking', 'working'];

export function playButton(phase, stage) {
  const cancellable = phase === 'working' && CANCELLABLE_STAGES.includes(stage);
  let label = PLAY_LABELS[phase] || 'wait';
  if (phase === 'working') {
    label = cancellable ? 'cancel' : 'wait';
  }
  const disabled = BLOCKED_PHASES.includes(phase) || (phase === 'working' && !cancellable);
  return {label, disabled, alert: phase === 'stuck'};
}

// '' when Play sends nothing: the stuck game asks first.
export function playCommand(phase) {
  return PLAY_COMMANDS[phase] || '';
}

// What the last check compared, said as it was: every game file against a signed list (now, or a list kept from
// the last time the server answered), or only the game program, with the reason no list was used.
function readyKeys(state) {
  const verified = state.verified || {level: 'partial', reason: 'offline'};
  if (verified.level !== 'full') {
    return ['checked_partial', 'checked_partial_' + (verified.reason || 'offline')];
  }
  return [verified.online ? 'checked_full' : 'checked_full_kept', ''];
}

function statusKeys(state) {
  const setup = state.setup || {};
  switch (state.phase) {
    case 'no_game': return ['no_game', 'no_game_detail'];
    case 'wrong_build': return ['wrong_build', 'wrong_build_detail'];
    case 'ready': return readyKeys(state);
    case 'starting': return ['running', 'starting_detail'];
    case 'running': return ['running', ''];
    case 'stuck': return ['stuck', 'stuck_detail'];
    case 'busy': return ['busy_title', 'problem_busy'];
    case 'setup': return ['setup_title', setup.linked ? 'setup_linked' : 'setup_copy'];
    case 'update': return ['files_update', setup.download_bytes ? 'files_detail' : 'files_detail_local'];
    case 'working': return ['stage_working', ''];
    default: return ['checking', ''];
  }
}

export function statusLines(state, language) {
  const setup = state.setup || {};
  const [titleKey, detailKey] = statusKeys(state);
  // links need only the downloads on this drive; a copy needs the whole game too
  const size = formatBytes(setup.linked ? setup.download_bytes : setup.copy_bytes + setup.download_bytes, language);
  const free = setup.free_bytes >= 0 ? formatBytes(setup.free_bytes, language) : '?';
  const checked = (state.verified || {}).checked;
  const date = checked ? new Date(checked * 1000).toLocaleDateString(language) : '?';
  const title = translate(language, titleKey, {p: 0, date});
  const warn = Boolean(state.problem) && PROBLEM_PHASES.includes(state.phase);
  if (warn) {
    const about = state.problem_info || {};
    const why = translate(language, 'write_' + (about.reason || 'other'));
    const values = {size, free, n: about.count, file: about.file || '?', why, folder: (state.game || {}).source};
    return {title, detail: translate(language, 'problem_' + state.problem, values), warn};
  }
  const detail = detailKey ? translate(language, detailKey, {n: setup.files + setup.removals, size, free}) : '';
  return {title, detail, warn};
}

export function progressBar(phase, progress) {
  const reporting = Boolean(progress) && (phase === 'working' || (phase === 'checking' && progress.stage === 'checking'));
  const known = reporting && progress.total > 0;
  const share = known ? Math.min(1, progress.done / progress.total) : 0;
  const busy = !known && SWEEPING_PHASES.includes(phase);
  let width = '0';
  if (known) {
    width = (100 * share).toFixed(1) + '%';
  } else if (busy) {
    width = '';  // app.css's sweep
  } else if (FULL_PHASES.includes(phase)) {
    width = '100%';
  }
  return {reporting, known, share, busy, width};
}

export function progressLines(progress, bar, language) {
  const title = translate(language, 'stage_' + progress.stage, {p: Math.floor(100 * bar.share)});
  if (!bar.known) {
    return {title, detail: ''};
  }
  if (COUNTED_STAGES.includes(progress.stage)) {
    return {title, detail: translate(language, 'files_count', {done: progress.done, total: progress.total})};
  }
  const speed = progress.rate ? formatBytes(progress.rate, language) : '–';
  const done = formatBytes(progress.done, language);
  const total = formatBytes(progress.total, language);
  return {title, detail: translate(language, 'files_progress', {done, total, speed})};
}

// The speed is smoothed over the last few seconds; a new stage starts afresh.
export function nextProgress(previous, message, now) {
  const same = Boolean(previous) && previous.stage === message.stage && message.done >= previous.done;
  let rate = same ? previous.rate : 0;
  if (same && now > previous.at) {
    const current = (message.done - previous.done) * 1000 / (now - previous.at);
    rate = rate ? rate * 0.8 + current * 0.2 : current;
  }
  return {stage: message.stage, done: message.done, total: message.total, at: now, rate};
}

export function stageChanged(previous, message) {
  return !previous || previous.stage !== message.stage;
}

export function startsNewRun(previousState, nextState) {
  return Boolean(previousState) && RUN_PHASES.includes(nextState.phase) && nextState.phase !== previousState.phase;
}

export function currentView(state, account) {
  if (!state || !account || (state.phase === 'checking' && !state.game.path)) {
    return 'wait';
  }
  if (!account.email) {
    return 'sign_in';
  }
  return state.phase === 'no_game' ? 'locate' : 'main';
}
