// Which models make the soldier: worn gear, bare body parts where nothing is worn, and the head.
import {GAME_OPTIONS, readConfig} from './files.js';

// the client's build order: slot, body part
const SLOTS = [[5, 'gloves'], [2, 'torso'], [6, 'boots'], [4, 'pants'], [22, 'mask'], [1, 'mask'], [21, 'helmet'],
               [0, 'helmet'], [3, 'back']];
const MASK_SLOTS = [1, 22];
const HELMET_SLOTS = [0, 21];
const COSMETIC_SLOTS = [21, 22];  // worn over the mask and helmet slots; no bare body part
// a length variant: a slot's model_type chooses the model of later slots (gloves -> torso, boots -> pants,
// mask -> helmet)
const VARIANT_FOR = {5: [2], 6: [4], 1: [0, 21], 22: [0, 21]};

export function chooseModels(entry, key, face) {
  const models = (entry && entry.models) || {};
  const chosen = models[key] || models.base;
  if (!chosen) {
    return null;
  }
  const main = chosen['base_model_' + (face + 1)] || chosen.base_model;
  const extra = (chosen.additional_models || []).map(model => model.base_model);
  return {chosen, paths: [main, ...extra].filter(Boolean)};
}

// `itemOf(key)` looks an item up in game.options; `parts` is bodyparts/default's body_parts table.
export function wornModelPaths(gear, face, itemOf, parts) {
  const keys = {2: 'base', 4: 'base', 0: 'base', 21: 'base'};
  let headKind = 'base';
  let keepHead = true;
  const paths = [];
  for (const [slot, part] of SLOTS) {
    if ((slot === 1 && gear['22']) || (slot === 0 && gear['21'])) {
      continue;  // the cosmetic slot is worn instead
    }
    let entry = gear[slot] ? itemOf(gear[slot]) : null;
    if (entry && MASK_SLOTS.includes(slot)) {
      headKind = 'mask';
    } else if (entry && HELMET_SLOTS.includes(slot) && headKind === 'base') {
      headKind = 'helmet';
    }
    if (!entry && !COSMETIC_SLOTS.includes(slot) && parts[part] && !('nodefault' in parts[part])) {
      entry = parts[part];  // nothing worn: the bare body part
    }
    const found = chooseModels(entry, MASK_SLOTS.includes(slot) ? 'head_' + face : keys[slot] || 'base', face);
    if (!found) {
      continue;
    }
    paths.push(...found.paths);
    keepHead = keepHead && !found.chosen.remove_head_model;
    for (const later of VARIANT_FOR[slot] || []) {
      keys[later] = found.chosen.model_type;
    }
  }
  return keepHead ? [...paths, ...headModelPaths(parts, face, headKind)] : paths;
}

function headModelPaths(parts, face, headKind) {
  if (!parts.heads || !parts.heads.length) {
    return [];
  }
  const found = chooseModels(parts.heads[Math.min(face, parts.heads.length - 1)], headKind, face);
  return found ? found.paths : [];
}

export async function modelPaths(gear, face) {
  const options = await readConfig(GAME_OPTIONS);
  const equipmentAt = options.child(0, 'equipment');
  const itemOf = key => {
    const itemAt = equipmentAt >= 0 ? options.child(equipmentAt, key) : -1;
    return itemAt >= 0 ? options.value(itemAt) : null;
  };
  const parts = (await readConfig('gameplay/bodyparts/default')).value().body_parts;
  const paths = wornModelPaths(gear, face, itemOf, parts);
  return {paths, skeleton: parts.skeleton.replace(/^resources\//, '') + '.skeleton'};
}
