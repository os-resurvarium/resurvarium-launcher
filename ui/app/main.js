// The launcher's page (index.html's one script): draws what the native side reports and sends it the player's clicks.
import {renderAccount, wireAccount} from './page/account.js';
import {listen, send} from './page/bridge.js';
import {ask, closeDialog} from './page/dialog.js';
import {renderBar, renderDock, wireDock} from './page/dock.js';
import {byId} from './page/dom.js';
import {renderLinks, wireHeader} from './page/header.js';
import {isLanguage, t} from './page/i18n.js';
import {nextProgress, stageChanged, startsNewRun} from './page/phases.js';
import {labelWalletIcons} from './page/player_card.js';
import {renderServer} from './page/server_view.js';
import {closeSettings, renderSettings, renderVoiceOptions, saveSettings, showMovePlan, wireSettings} from './page/settings.js';
import {page} from './page/store.js';
import {renderPlayers, wireTabs} from './page/tabs.js';

function renderState() {
  if (!page.state) {
    return;
  }
  renderLinks();
  renderDock();
  renderSettings(page.state);
}

function renderAll() {
  document.documentElement.lang = page.lang;
  for (const node of document.querySelectorAll('[data-t]')) {
    node.textContent = t(node.dataset.t);
  }
  labelWalletIcons();
  byId('ui_lang').value = page.lang;
  renderVoiceOptions();
  renderState();
  renderServer();
  renderAccount();
  renderPlayers();
}

function takeState(message) {
  const first = !page.state;
  if (startsNewRun(page.state, message)) {
    page.progress = null;
  }
  page.state = message;
  if (first && isLanguage(message.settings.ui_lang)) {
    page.lang = message.settings.ui_lang;  // the saved language arrives with the first state
    renderAll();
  } else {
    renderState();
    renderAccount();  // the pictures may have arrived, the screen may change
  }
}

function takeProgress(message) {
  const changed = stageChanged(page.progress, message);
  page.progress = nextProgress(page.progress, message, performance.now());
  if (!page.state) {
    return;
  }
  if (changed) {
    renderState();  // the button may become Cancel, or stop being one
  } else {
    renderBar();
  }
}

// A server's answer arrives as text: whatever it holds, it is a value here, never a message of its own.
function parsed(text) {
  if (typeof text !== 'string') {
    return null;
  }
  try {
    const value = JSON.parse(text);
    return value && typeof value === 'object' ? value : null;
  } catch {
    return null;
  }
}

const HANDLERS = {
  state: takeState,
  progress: takeProgress,
  move_plan: showMovePlan,
  server: message => {
    page.server = parsed(message.data);
    renderServer();
  },
  account: message => {
    page.account = {...message, profile: parsed(message.profile)};
    renderAccount();
  },
  // a Discord Join: nothing starts before the player said yes
  join_ask: () => ask(t('join_title'), t('join_text'), t('join_yes'), () => send('join_confirm'), () => send('join_cancel')),
  players: message => {
    page.players = parsed(message.data);
    page.playersAt = Date.now();  // each match's time left counts down from here
    renderPlayers();
  },
};

function wireLanguage() {
  byId('ui_lang').onchange = () => {
    page.lang = byId('ui_lang').value;
    renderAll();
    saveSettings();
    send('refresh', {lang: page.lang});
  };
}

function wirePage() {
  document.addEventListener('keydown', event => {
    if (event.key === 'Escape') {
      closeSettings();
      closeDialog();
    }
  });
  document.addEventListener('contextmenu', event => event.preventDefault());
}

wireHeader();
wireSettings();
wireLanguage();
wireAccount();
wireTabs();
wireDock();
wirePage();
listen(message => {
  if (Object.hasOwn(HANDLERS, message.type)) {
    HANDLERS[message.type](message);
  }
});
renderAll();
send('ready');
