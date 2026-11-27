// The server's side of the page: its status in the title bar, the maintenance notice and the news.
import {send} from './bridge.js';
import {byId, setHidden, setText} from './dom.js';
import {t} from './i18n.js';
import {page} from './store.js';

export function renderServer() {
  const server = page.server;
  const dot = byId('s_dot');
  dot.className = 'dot';
  setHidden('s_maint', true);
  if (!server) {
    if (server === null) {
      dot.classList.add('bad');
    }
    setText('s_state', server === null ? t('state_offline') : '…');
    setText('s_online', '–');
    setText('s_matches', '–');
    renderNews([]);
    return;
  }
  const status = server.status || {};
  const offered = ((server.manifest || {}).game || {}).packages || [];
  setHidden('patch_box', !offered.length);  // the switch only while the server offers a patch
  const minutes = status.maintenance_minutes;
  const planned = minutes !== null && minutes !== undefined;
  dot.classList.add(planned ? 'warn' : 'ok');
  setText('s_state', t(planned ? 'state_maint' : 'state_online'));
  setText('s_online', String(status.online ?? '–'));
  setText('s_matches', String(status.matches ?? '–'));
  if (planned) {
    setText('s_maint', minutes > 0 ? t('maint_in', {m: minutes}) : t('maint_now'));
    setHidden('s_maint', false);
  }
  renderNews(server.news || []);
}

function renderNews(items) {
  const news = items.length ? items : [{title: t('no_news'), summary: '', body: t('no_news_body'), url: ''}];
  page.newsIndex = Math.min(page.newsIndex, news.length - 1);
  const shown = news[page.newsIndex];
  setText('f_title', shown.title);
  setText('f_summary', shown.summary || '');
  setText('f_body', shown.body || '');
  setHidden('f_more', !shown.url);
  byId('f_more').onclick = () => send('open_url', {url: shown.url});
  const cards = news.length < 2 ? [] : news.map((item, index) => newsCard(item, index === page.newsIndex, () => {
    page.newsIndex = index;
    renderNews(news);
  }));
  byId('news_list').replaceChildren(...cards);
}

function newsCard(item, selected, onClick) {
  const card = document.createElement('button');
  card.className = 'item' + (selected ? ' on' : '');
  const title = document.createElement('b');
  title.textContent = item.title;
  const summary = document.createElement('span');
  summary.textContent = item.summary || item.body || '';
  card.append(title, summary);
  card.onclick = onClick;
  return card;
}
