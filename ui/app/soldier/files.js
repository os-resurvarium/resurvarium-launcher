// The player's own game files, which the native side serves at game/<path> (src/app/archive.h); each is fetched once.
import {Config} from './config.js';
import {animationStart} from './formats.js';

export const GAME_OPTIONS = 'gameplay/game.options';
// the lobby's pose without a weapon, and the pose when a weapon's own cannot be read
export const DEFAULT_POSE = 'animations/single/weapons/ak/player/stand/3rd_view/on_site/idle_lobby_nogunshands';

const cache = new Map();

// The promise is shared, so parts asking for the same texture fetch it once.
export function fetchFile(path) {
  if (!cache.has(path)) {
    cache.set(path, fetch('game/' + path).then(response => {
      if (!response.ok) {
        throw new Error('missing ' + path);
      }
      return response.arrayBuffer();
    }));
  }
  return cache.get(path);
}

export async function readConfig(path) {
  return new Config(await fetchFile(path));
}

// An animation's curves and its bone names are two files.
export async function readPose(path) {
  const curves = await fetchFile(path + '.b-spline');
  const names = (await readConfig(path + '.bones_names')).value().bones_names;
  return animationStart(curves, names);
}

// Config paths name their files from the resources folder; the native side serves them from inside it.
export function unprefixed(path) {
  return (path || '').replace(/^resources\//, '');
}
