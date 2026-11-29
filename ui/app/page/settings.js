// The settings drawer: the folders, voice, hiding, the patch switch, the maintenance buttons and the About line.
import {send} from './bridge.js';
import {ask, tell} from './dialog.js';
import {byId, setText} from './dom.js';
import {t} from './i18n.js';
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
  return {voice: byId('set_voice').value, hide: byId('set_hide').checked, visual_patch: byId('set_patch').checked,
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
  byId('set_patch').checked = Boolean(state.settings.visual_patch);
  byId('set_patch').disabled = phase === 'running';  // a change applies at the next start
  setText('set_about', t('about', {v: state.version}));
  renderConnection(state);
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
  for (const id of ['set_voice', 'set_hide', 'set_patch', 'set_entry']) {
    byId(id).onchange = saveSettings;
  }
}
