// The dock at the page's foot: the status line, the progress bar, the update bar, the patch note and Play.
import {send} from './bridge.js';
import {ask} from './dialog.js';
import {byId, setText} from './dom.js';
import {t} from './i18n.js';
import {patchNote, updateRows} from './notices.js';
import {playButton, playCommand, progressBar, progressLines, statusLines} from './phases.js';
import {page} from './store.js';

export function renderDock() {
  const state = page.state;
  const button = playButton(state.phase, page.progress && page.progress.stage);
  setText('play_label', t(button.label));
  byId('b_play').disabled = button.disabled;
  byId('b_play').classList.toggle('alert', button.alert);
  const lines = statusLines(state, page.lang);
  setText('p_text', lines.title);
  setText('p_detail', lines.detail);
  byId('p_detail').classList.toggle('warn', lines.warn);
  renderBar();
  renderUpdates(state);
  renderPatchNote(state);
  setText('m_game', state.game.path ? t('game', {v: state.game.build_ok ? '0.69d' : '?'}) : '');
  setText('m_version', t('version', {v: state.version}));
}

// The bar alone: a progress report of the same stage changes nothing else.
export function renderBar() {
  const bar = progressBar(page.state.phase, page.progress);
  const fill = byId('p_fill');
  fill.classList.toggle('busy', bar.busy);
  fill.style.width = bar.width;
  if (bar.reporting) {
    const lines = progressLines(page.progress, bar, page.lang);
    setText('p_text', lines.title);
    setText('p_detail', lines.detail);
  }
}

function renderUpdates(state) {
  const rows = updateRows(state, page.lang);
  const box = byId('updates');
  box.replaceChildren(...rows.map(row => {
    const line = document.createElement('div');
    line.className = 'upd' + (row.warn ? ' warn' : '');
    const text = document.createElement('span');
    text.textContent = row.text;
    line.append(text);
    if (row.action) {
      const button = document.createElement('button');
      button.className = 'btn main';
      button.textContent = row.action.label;
      button.disabled = row.action.disabled;
      button.onclick = () => send(row.action.cmd);
      line.append(button);
    }
    return line;
  }));
  box.hidden = !rows.length;
}

function renderPatchNote(state) {
  const note = patchNote(state, page.lang);
  const box = byId('patch_note');
  box.textContent = note.text;
  box.classList.toggle('hidden', !note.text);
  box.classList.toggle('notice', note.warn);
}

export function wireDock() {
  byId('b_play').onclick = () => {
    if (!page.state) {
      return;
    }
    if (page.state.phase === 'stuck') {
      ask(t('stuck_title'), t('stuck_text'), t('yes_close'), () => send('close_stuck'));
      return;
    }
    const command = playCommand(page.state.phase);
    if (command) {
      send(command);
    }
  };
}
