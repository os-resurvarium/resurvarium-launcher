// The main weapon as the workshop assembles it; the character's Weapon bone moves its root bone.
import {asList} from './config.js';
import {DEFAULT_POSE, GAME_OPTIONS, readConfig, readPose, unprefixed} from './files.js';
import {boneMatrix, HALF_TURN, multiply, transform} from './matrix.js';
import {frameUnder, parentsOf} from './skeleton.js';
import {drawable, posedParts, surfaces} from './surfaces.js';
import {activeSlots, defaultModules, fitModules, foldedSlots, moduleField, ownSlots, workshopRules} from './workshop.js';

function optionEntry(options, section, key) {
  const sectionAt = options.child(0, section);
  const entryAt = sectionAt >= 0 && key ? options.child(sectionAt, key) : -1;
  return entryAt >= 0 ? options.value(entryAt) : null;
}

async function locatorsOf(root) {
  try {
    const listed = asList((await readConfig(root + '/render/export_properties')).value().locators);
    return Object.fromEntries(listed.map(locator => [locator.name, locator]));
  } catch (error) {
    return {};
  }
}

function locatorFrame(locator) {
  return boneMatrix(locator.position || [0, 0, 0], locator.rotation || [0, 0, 0], [1, 1, 1]);
}

async function loadBase(entry) {
  const model = 'models/' + entry.object.model + '.skinned_model';
  const locators = await locatorsOf(model);
  const idle = await readPose(unprefixed((entry.user_animations_in_place || {}).preview_item));
  const skeleton = unprefixed((await readConfig(model + '/skeleton')).value().skeleton) + '.skeleton';
  const parents = parentsOf((await readConfig(skeleton)).value());
  const root = Object.keys(parents).find(bone => parents[bone] === 'object_movement');
  return {locators, idle, parents, root};
}

async function mount(mounting, slot, frame) {
  const {weaponKey, choice, rules, active, folded, placed} = mounting;
  const module = choice[slot.id] && rules.moduleOf(choice[slot.id]);
  if (!module) {
    return;
  }
  const meshFrame = slot.owner ? frame : multiply(frame, HALF_TURN);  // turned on a weapon locator
  const folding = folded.has(slot.id) && moduleField(module, weaponKey, 'model_param1');
  const folder = 'models/' + (folding || moduleField(module, weaponKey, 'model')) + '.model';
  placed.push({matrix: meshFrame, folder});
  const carried = await locatorsOf(folder);
  for (const child of active.values()) {
    if (child.owner === slot.id && carried[child.locator]) {
      await mount(mounting, child, multiply(meshFrame, locatorFrame(carried[child.locator])));
    }
  }
}

async function placeAttachments(weapon, entry, base, rules) {
  const defaults = defaultModules(entry);
  const own = ownSlots(entry, base.locators, defaults);
  const choice = fitModules(own, defaults, weapon.modules, rules);
  const active = activeSlots(own, choice, rules);
  const mounting = {weaponKey: weapon.key, choice, rules, active, folded: foldedSlots(active, choice, rules), placed: []};
  for (const slot of active.values()) {
    if (!slot.owner) {
      const locator = base.locators[slot.locator];
      const boneFrame = frameUnder(base.idle, base.parents, locator.bone_name, base.root);
      await mount(mounting, slot, multiply(boneFrame, locatorFrame(locator)));
    }
  }
  return mounting.placed;
}

export async function weaponModels(weapon) {
  const options = await readConfig(GAME_OPTIONS);
  const entry = optionEntry(options, 'weapons', weapon.key);
  if (!entry || !entry.object) {
    return null;
  }
  const base = await loadBase(entry);
  const modules = new Map();
  const moduleOf = key => {
    if (!modules.has(key)) {
      modules.set(key, optionEntry(options, 'weapon_modules', key));
    }
    return modules.get(key);
  };
  const placed = await placeAttachments(weapon, entry, base, workshopRules(moduleOf));
  const lobby = asList((entry.user_animations_in_place || {}).preview)[0];
  return {pose: lobby ? unprefixed(lobby) : DEFAULT_POSE, body: entry.object.model, idle: base.idle,
          parents: base.parents, root: base.root, placed};
}

// skin = bone * bind^-1 with the root bone at the hand; a part that cannot be read is left out.
export async function heldParts(held, hand) {
  const pose = {...held.idle, [held.root]: hand};
  delete pose.object_movement;
  const body = posedParts(held.body, pose, held.parents).catch(() => []);
  const attachments = held.placed.map(({matrix, folder}) => {
    const whole = multiply(hand, matrix);
    const place = vertex => transform(whole, ...vertex.position);
    return surfaces(folder).then(found => found.map(surface => drawable(surface, place))).catch(() => []);
  });
  return (await Promise.all([body, ...attachments])).flat();
}
