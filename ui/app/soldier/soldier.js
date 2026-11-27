// The player's soldier as the lobby shows him, from the player's own game files, drawn with plain WebGL.
import {modelPaths} from './body.js';
import {boundsOf} from './camera.js';
import {DEFAULT_POSE, readConfig, readPose} from './files.js';
import {createScene} from './renderer.js';
import {parentsOf, poseWorld} from './skeleton.js';
import {posedParts} from './surfaces.js';
import {heldParts, weaponModels} from './weapon.js';

export {cutIcon} from './icons.js';

const FACING_CAMERA = Math.PI;  // the camera's turn that shows him from the front (options.turn 0)
const DEFAULT_TURN = -0.35;
const TURN_PER_PIXEL = 0.01;
const resizeWatchers = new WeakMap();  // canvas -> its ResizeObserver, replaced when he is drawn again

// The plain pose also when the weapon or its pose cannot be read.
async function chosenPose(weapon) {
  const held = weapon ? await weaponModels(weapon).catch(() => null) : null;
  const weaponPose = held ? await readPose(held.pose).catch(() => null) : null;
  if (weaponPose) {
    return {pose: weaponPose, held};
  }
  return {pose: await readPose(DEFAULT_POSE), held: null};
}

async function posedSoldier(gear, face, weapon) {
  const {pose, held} = await chosenPose(weapon);
  const {paths, skeleton} = await modelPaths(gear || {}, Number(face) || 0);
  const parents = parentsOf((await readConfig(skeleton)).value());
  const models = await Promise.all(paths.map(path => posedParts(path, pose, parents).catch(() => null)));
  const body = models.filter(Boolean).flat();
  if (!body.length) {
    throw new Error('no models');
  }
  const hand = held && poseWorld(pose, parents, 'Weapon');
  return {body, weapon: hand ? await heldParts(held, hand) : []};
}

function letPlayerTurn(canvas, onTurn) {
  let dragFrom = null;
  canvas.onpointerdown = event => {
    dragFrom = event.clientX;
    canvas.setPointerCapture(event.pointerId);
  };
  canvas.onpointermove = event => {
    if (dragFrom !== null) {
      onTurn(event.clientX - dragFrom);
      dragFrom = event.clientX;
    }
  };
  canvas.onpointerup = () => {
    dragFrom = null;
  };
}

// A new size (fonts, icons, the window) redraws instead of stretching the old picture.
function redrawOnResize(canvas, draw) {
  if (resizeWatchers.has(canvas)) {
    resizeWatchers.get(canvas).disconnect();
  }
  const watcher = new ResizeObserver(() => draw());
  watcher.observe(canvas);
  resizeWatchers.set(canvas, watcher);
}

// options: weapon {key, modules}, turn (radians), centreX (0.5: the middle); resolves {redraw, parts, textured}.
export async function showSoldier(canvas, gear, face, options = {}) {
  const parts = await posedSoldier(gear, face, options.weapon);
  // the camera frames the soldier: the weapon may reach past him
  const scene = createScene(canvas, [...parts.body, ...parts.weapon], boundsOf(parts.body), options.centreX ?? 0.5);
  let turn = FACING_CAMERA + (options.turn ?? DEFAULT_TURN);
  const draw = () => scene.draw(turn);
  letPlayerTurn(canvas, pixels => {
    turn -= pixels * TURN_PER_PIXEL;
    draw();
  });
  redrawOnResize(canvas, draw);
  draw();
  return {redraw: draw, parts: scene.parts, textured: scene.textured};
}
