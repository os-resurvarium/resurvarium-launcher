// The tabs beside the player: News (server_view.js), Players online and My stats.
import {send} from './bridge.js';
import {byId, listRow, setHidden, setText} from './dom.js';
import {formatNumber} from './format.js';
import {hasText, t} from './i18n.js';
import {page} from './store.js';

const PANES = ['news', 'players', 'stats'];
const PLAYERS_MS = 20000;  // the list is asked again this often while its tab is open (the server caches it 10 s)
let playersTimer = 0;
let clockTimer = 0;  // the matches' time left, redrawn each second while the tab is open

function number(value) {
  return formatNumber(value, page.lang);
}

function modeName(mode) {
  return hasText('mode_' + mode) ? t('mode_' + mode) : '';
}

function leagueName(league) {
  return hasText('league_' + league) ? t('league_' + league) : String(league);
}

// m:ss of a match's time left (the server's `left`, counted down since the list came), '' without a clock
function leftText(player) {
  if (typeof player.left !== 'number') {
    return '';
  }
  const seconds = Math.max(0, Math.round(player.left - (Date.now() - (page.playersAt || Date.now())) / 1000));
  const minutes = Math.floor(seconds / 60);
  return t('match_left', {time: minutes + ':' + String(seconds % 60).padStart(2, '0')});
}

function whereText(player) {
  if (player.where === 'match') {
    return [modeName(player.mode), player.map, leftText(player)].filter(Boolean).join(' · ');
  }
  if (player.where === 'training') {
    return t('where_training', {map: player.map});
  }
  return t('where_' + player.where);
}

function showTab(name) {
  for (const button of document.querySelectorAll('.tab')) {
    const on = button.dataset.tab === name;
    button.classList.toggle('on', on);
    button.setAttribute('aria-selected', String(on));
  }
  for (const pane of PANES) {
    setHidden('pane_' + pane, pane !== name);
  }
  clearInterval(playersTimer);
  clearInterval(clockTimer);
  if (name === 'players') {
    send('players');
    playersTimer = setInterval(() => send('players'), PLAYERS_MS);
    clockTimer = setInterval(renderPlayers, 1000);
  }
  renderPlayers();
  renderStats();
}

export function renderPlayers() {
  const players = page.players;
  const rows = byId('pl_rows');
  if (!players) {
    setText('pl_head', players === null ? t('players_offline') : t('wait'));
    rows.replaceChildren();
    return;
  }
  const list = players.players || [];
  setText('pl_head', list.length ? t('players_head', {n: number(players.total)}) : t('players_none'));
  const lines = list.map(player => listRow([['b', player.name], ['span', whereText(player), player.where]]));
  if (players.total > list.length) {
    lines.push(listRow([['span', t('players_more', {n: number(players.total - list.length)}), 'more_rows']]));
  }
  rows.replaceChildren(...lines);
}

export function renderStats() {
  const account = page.account;
  const stats = account && account.email && account.profile ? account.profile.stats : null;
  if (!stats) {
    byId('st_tiles').replaceChildren(listRow([['span', t('no_stats')]]));
    byId('st_last').replaceChildren();
    return;
  }
  byId('st_tiles').replaceChildren(...statTiles(stats).map(statTile));
  const matches = stats.last || [];
  const lines = matches.map(match => listRow([
    ['b', t(match.won ? 'won' : 'lost'), match.won ? 'won' : 'lost'],
    ['span', [modeName(match.mode), match.map].filter(Boolean).join(' · ')],
    ['span', `${match.kills} / ${match.deaths}`, 'score'],
  ]));
  byId('st_last').replaceChildren(...(lines.length ? lines : [listRow([['span', t('no_matches')]])]));
}

function statTiles(stats) {
  return [
    [t('st_matches'), number(stats.matches)],
    [t('st_wins', {n: stats.recent}), number(stats.wins)],
    [t('st_kills'), number(stats.kills)],
    [t('st_deaths'), number(stats.deaths)],
    [t('st_kd'), (stats.kills / Math.max(1, stats.deaths)).toFixed(2)],
    [t('st_league'), leagueName(stats.league)],
    [t('st_points'), number(stats.points)],
    [t('st_clan'), stats.clan ? `[${stats.tag}]` : '–', stats.clan || ''],
  ];
}

function statTile([label, value, tip]) {
  const tile = document.createElement('div');
  tile.className = 'tile';
  tile.title = tip || '';
  const name = document.createElement('small');
  name.textContent = label;
  const shown = document.createElement('b');
  shown.textContent = value;
  tile.append(name, shown);
  return tile;
}

export function wireTabs() {
  for (const button of document.querySelectorAll('.tab')) {
    button.onclick = () => showTab(button.dataset.tab);
  }
}
