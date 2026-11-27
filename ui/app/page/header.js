// The title bar: the window's own buttons, dragging the frameless window, and the website and community links.
import {send} from './bridge.js';
import {byId, setHidden} from './dom.js';
import {page} from './store.js';

export function siteUrl() {
  return (page.state && page.state.links && page.state.links.site) || '';
}

function communityUrl() {
  return (page.state && page.state.links && page.state.links.community) || '';
}

export function openLink(url) {
  if (url) {
    send('open_url', {url});
  }
}

export function renderLinks() {
  setHidden('l_site', !siteUrl());
  setHidden('l_community', !communityUrl());
}

export function wireHeader() {
  byId('titlebar').addEventListener('mousedown', event => {
    if (event.button === 0 && !event.target.closest('button, select')) {
      send('drag');
    }
  });
  byId('l_site').onclick = () => openLink(siteUrl());
  byId('l_community').onclick = () => openLink(communityUrl());
  byId('b_min').onclick = () => send('minimize');
  byId('b_close').onclick = () => send('close');
}
