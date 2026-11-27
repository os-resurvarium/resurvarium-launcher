// The player beside the news, above Play: soldier, level, faction and wallet; a faint crown while Premium runs.
import {byId, setHidden, setText} from './dom.js';
import {formatNumber} from './format.js';
import {t} from './i18n.js';
import {page} from './store.js';
import {cutIcon, showSoldier} from '../soldier/soldier.js';

// where the soldier stands in each faction's picture (faction_select/N_hint.png, 804 px wide), as a share of its width
const HEAD_X = {1: 69, 2: 83, 3: 78, 4: 78};
const PICTURES = 'game/flash_movies/textures/';  // the player's own game files (src/app/archive.h)
// the lobby's own icons: lobby_menu.gfx sub-images (atlas, rectangle), cut from the player's files
const LOBBY_ATLASES = 'flash_movies/lobby_menu/';
const ICONS = {
  silver: ['lobby_menu_i56.dds', [1999, 1382, 2046, 1428]],
  gold: ['lobby_menu_i56.dds', [1950, 1382, 1997, 1428]],
  details: ['lobby_menu_i56.dds', [1999, 1122, 2046, 1168]],
  league: ['lobby_menu_i10.dds', [737, 417, 789, 482]],
  premium: ['lobby_menu_ib8.dds', [1749, 1202, 1832, 1279]],
};
const ICON_NAMES = {silver: 'silver', gold: 'gold', details: 'details', league: 'tokens'};
let iconsLoaded = false;
let soldierKey = '';  // the gear, weapon and face the soldier was drawn with

function number(value) {
  return formatNumber(value, page.lang);
}

// `art`: the native side can read the game's files, so pictures and the 3D soldier can be shown.
export function renderPlayerCard(profile, art) {
  setHidden('player', !profile);
  if (!profile) {
    return;
  }
  const faction = HEAD_X[profile.faction] ? profile.faction : 0;
  const picture = byId('hero_pic');
  picture.style.backgroundImage = art && faction ? `url(${PICTURES}ui_backgrounds/faction_select/${faction}_hint.png)` : '';
  picture.style.setProperty('--head-x', (HEAD_X[faction] || 50) + '%');
  if (art) {
    drawSoldier(profile);
    loadIcons();
  }
  setHidden('p_crown', !profile.premium);
  setHidden('p_premium', !profile.premium);
  setText('h_name', profile.name || '');
  setText('h_level', String(profile.level));
  const top = !profile.xp_next;
  byId('h_xp').style.width = top ? '100%' : Math.min(100, 100 * profile.xp / profile.xp_next) + '%';
  setText('h_xp_text', top ? t('top_level') : t('xp', {xp: number(profile.xp), next: number(profile.xp_next)}));
  setHidden('p_faction_line', !faction);  // a new account has no faction until the game's choice
  setText('p_faction', faction ? t('faction_' + faction) : '');
  setText('p_faction_level', t('faction_level', {n: profile.faction_level ?? 0}));
  setText('a_silver', number(profile.silver));
  setText('a_gold', number(profile.gold));
  setText('a_details', number(profile.details));
  setText('a_tokens', number(profile.league_tokens));
}

// The icons alone name the currencies, so they carry alt text and a tooltip.
export function labelWalletIcons() {
  for (const image of document.querySelectorAll('.wallet img[data-icon]')) {
    image.alt = t(ICON_NAMES[image.dataset.icon]);
    image.title = image.alt;
  }
}

// An icon that cannot be read stays hidden; its label remains.
function loadIcons() {
  if (iconsLoaded) {
    return;
  }
  iconsLoaded = true;
  for (const [name, [atlas, rectangle]] of Object.entries(ICONS)) {
    cutIcon(LOBBY_ATLASES + atlas, rectangle).then(url => {
      for (const image of document.querySelectorAll(`img[data-icon="${name}"]`)) {
        image.src = url;
      }
    }).catch(() => {});
  }
}

// Drawn once per change; the faction picture stays while he loads or without game files.
function drawSoldier(profile) {
  const key = JSON.stringify([profile.gear || {}, profile.weapon || null, profile.face]);
  if (key === soldierKey) {
    return;
  }
  soldierKey = key;
  const figure = byId('figure');
  showSoldier(byId('soldier'), profile.gear, profile.face, {weapon: profile.weapon, turn: -0.2})
    .then(() => figure.classList.add('three_d'))
    .catch(() => figure.classList.remove('three_d'));
}
