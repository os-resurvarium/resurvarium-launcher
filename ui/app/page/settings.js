// The settings drawer: the folders, voice, hiding, the patch switch, the maintenance buttons and the About line.
import {send} from './bridge.js';
import {ask, tell} from './dialog.js';
import {byId, setText} from './dom.js';
import {hasText, t} from './i18n.js';
import {connectionLine, movePlanText} from './notices.js';
import {page} from './store.js';

// the game's voice-over languages (-localization), as the website's installer offers them
const VOICES = ['english', 'russian', 'ukrainian', 'german', 'polish', 'french', 'spanish', 'chinese', 'portuguese',
                'turkish'];

export function closeSettings() {
  byId('settings').classList.add('hidden');
}

// Must match ui_bridge.cpp save_settings.
function currentSettings() {
  return {voice: byId('set_voice').value, hide: byId('set_hide').checked,
          visual_patch: byId('set_patch').checked,
          entry: byId('set_entry').value || 'auto', ui_lang: page.lang};
}

export function saveSettings() {
  send('save', {settings: currentSettings()});
}

export function renderVoiceOptions() {
  const voice = byId('set_voice');
  const chosen = page.state ? page.state.settings.voice : 'auto';
  const named = VOICES.map(name => new Option(name[0].toUpperCase() + name.slice(1), name));
  voice.replaceChildren(new Option(t('voice_auto'), 'auto'), ...named);
  voice.value = chosen;
}

// Buttons that would disturb a job or the game wait for it.
export function renderSettings(state) {
  const phase = state.phase;
  setText('set_folder', state.game.path || '–');
  setText('set_source', state.game.source || '–');
  byId('b_folder').disabled = phase === 'working' || phase === 'running';
  byId('b_repair').disabled = !state.game.installed || ['working', 'running', 'checking'].includes(phase);
  byId('set_hide').checked = Boolean(state.settings.hide);
  renderSteam(state.settings, phase);
  byId('set_patch').checked = Boolean(state.settings.visual_patch);
  byId('set_patch').disabled = phase === 'running';  // a change applies at the next start
  setText('set_about', t('about', {v: state.version}));
  renderConnection(state);
}

// Steam connection: the checkbox shows the setting; while Steam closes for a change it waits, and a change that did not
// take says why. Locked while Steam started the launcher (Steam is not closed under the game it counts as running).
function renderSteam(settings, phase) {
  const box = byId('set_steam');
  box.checked = Boolean(settings.steam);
  box.disabled = Boolean(settings.steam_busy) || phase === 'running' || Boolean(settings.started_by_steam);
  const note = settings.steam_busy ? 'steam_busy' : settings.steam_error ? 'steam_error_' + settings.steam_error :
    settings.started_by_steam ? 'steam_from_steam' : 'steam_hint';
  setText('steam_note', hasText(note) ? t(note) : t('steam_error_steam_config'));
}

// Ticked or unticked: with Steam and the game it is asked first (Steam restarts and may sign the player out), and the
// box shows the change only once it took; without them it is just the setting.
function changeSteam() {
  const box = byId('set_steam');
  const on = box.checked;
  box.checked = !on;
  if (!page.state.settings.steam_available) {
    send('steam_connect', {on});
    return;
  }
  const kind = on ? 'on' : 'off';
  ask(t('steam_ask_' + kind + '_title'), t('steam_ask_' + kind + '_text'), t('steam_ask_yes'), () => send('steam_connect', {on}));
}

// The way into the server: shown once the release lists entries (never for someone's own server).
function renderConnection(state) {
  const connection = state.connection || {};
  const names = connection.names || [];
  byId('connection_field').classList.toggle('hidden', !names.length || Boolean(connection.custom));
  const select = byId('set_entry');
  select.replaceChildren(new Option(t('reach_auto'), 'auto'), ...names.map(name => new Option(name, name)));
  select.value = connection.setting || 'auto';
  const busy = ['working', 'running', 'checking'].includes(state.phase);
  select.disabled = busy;
  byId('b_connection').disabled = busy;
  setText('set_connection', connectionLine(connection, page.lang));
}

// Nothing moves before this was read and confirmed; Cancel (or Escape) also forgets the plan on the native side.
export function showMovePlan(plan) {
  const shown = movePlanText(plan, page.lang);
  if (shown.question) {
    ask(shown.title, shown.text, t('move_yes'), () => send('move_confirm'), () => send('move_cancel'));
  } else {
    tell(shown.title, shown.text);
  }
}

export function wireSettings() {
  byId('b_settings').onclick = () => byId('settings').classList.remove('hidden');
  byId('b_set_close').onclick = closeSettings;
  byId('settings').onclick = event => {
    if (event.target.id === 'settings') {
      closeSettings();  // a click beside the drawer
    }
  };
  byId('b_folder').onclick = () => send('pick_place');
  byId('b_source').onclick = () => send('pick_folder');
  byId('b_logs').onclick = () => send('open_logs');
  byId('b_recheck').onclick = () => send('recheck');
  byId('b_connection').onclick = () => send('check_connection');
  byId('b_repair').onclick = () => send('repair');
  byId('set_steam').onchange = changeSteam;
  for (const id of ['set_voice', 'set_hide', 'set_patch', 'set_entry']) {
    byId(id).onchange = saveSettings;
  }
}
