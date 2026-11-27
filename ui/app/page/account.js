// The account: the gate before the launcher (sign in, or find the game), the account line in Settings, sign out.
import {send} from './bridge.js';
import {byId, setHidden, setText} from './dom.js';
import {siteUrl, openLink} from './header.js';
import {t} from './i18n.js';
import {currentView} from './phases.js';
import {renderPlayerCard} from './player_card.js';
import {page} from './store.js';
import {renderStats} from './tabs.js';

export function renderAccount() {
  const account = page.account;
  const signedIn = Boolean(account && account.email);
  const busy = Boolean(account && account.busy);
  const error = account ? account.error : '';
  setText('set_account', signedIn ? account.email : '–');
  byId('b_sign_out').disabled = !signedIn;
  renderPlayerCard(signedIn ? account.profile : null, Boolean(page.state && page.state.art));
  byId('si_go').disabled = busy;
  setText('si_go', t(busy ? 'signing_in' : 'sign_in'));
  if (signedIn) {
    byId('si_password').value = '';  // the native side keeps a sign-in key, never the password
  }
  showSignInError(!signedIn && !busy && error ? 'err_' + error : '');
  renderStats();
  renderGate();
}

function renderGate() {
  const view = currentView(page.state, page.account);
  setHidden('gate', view === 'main');
  setHidden('g_wait', view !== 'wait');
  setHidden('g_locate', view !== 'locate');
  const form = byId('si_form');
  const opening = view === 'sign_in' && form.classList.contains('hidden');
  setHidden('si_form', view !== 'sign_in');
  if (opening) {
    (byId('si_email').value ? byId('si_password') : byId('si_email')).focus();
  }
}

function showSignInError(key) {
  setHidden('si_error', !key);
  setText('si_error', key ? t(key) : '');
}

function signIn(event) {
  event.preventDefault();
  const email = byId('si_email').value.trim();
  const password = byId('si_password').value;
  if (!email || !password) {
    showSignInError('err_empty');
    return;
  }
  send('sign_in', {email, password});
}

export function wireAccount() {
  byId('si_form').onsubmit = signIn;
  byId('si_register').onclick = () => openLink(siteUrl() && `${siteUrl()}/${page.lang}#register`);
  byId('si_reset').onclick = () => openLink(siteUrl() && `${siteUrl()}/${page.lang}/reset`);
  byId('b_sign_out').onclick = () => send('sign_out');
  byId('g_sign_out').onclick = () => send('sign_out');
  byId('g_pick').onclick = () => send('pick_folder');
  byId('g_install').onclick = () => send('steam_install');
  byId('g_search').onclick = () => send('recheck');
}
