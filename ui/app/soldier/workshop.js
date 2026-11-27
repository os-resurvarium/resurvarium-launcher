// The workshop's rules for a weapon's attachments. Pure: `moduleOf(key)` looks a module up in game.options.
import {asList} from './config.js';

export function workshopRules(moduleOf) {
  // the attach_params an attachment uses on a slot: the last match wins, as in the client
  const attachParams = (key, slot) => {
    const module = key && moduleOf(key);
    if (!module) {
      return {};
    }
    let name = 'attach_params';
    for (const target of asList(module.slots_to_attach_to)) {
      if (target && target.slot === slot) {
        name = target.attach_params || name;
      }
    }
    return module[name] || {};
  };
  // the slots an attachment adds on a slot (a rail's own slots)
  const addedSlots = (key, slot) => asList(attachParams(key, slot).slots_to_add)
    .filter(child => child.accept_module !== false);
  return {moduleOf, attachParams, addedSlots};
}

// A module's setting, as the weapon's own exception table overrides it.
export function moduleField(module, weaponKey, name) {
  return ((module.exceptions || {})[weaponKey] || {})[name] ?? module[name];
}

export function defaultModules(entry) {
  return Object.fromEntries(asList(entry.default_modules).map(row => [row.slot, row.module]));
}

export function ownSlots(entry, locators, defaults) {
  return asList(entry.slots).filter(slot => locators[slot.locator] && (slot.accept_module || defaults[slot.id]));
}

// Fitting empties the slots the attachment disables, except one carrying the slot fitted;
// a slot without accept_module never empties.
export function fitModules(own, defaults, fittedModules, rules) {
  const fixed = new Set(own.filter(slot => !slot.accept_module).map(slot => slot.id));
  const choice = {...defaults};
  const provides = (id, target) => Boolean(choice[id])
    && rules.addedSlots(choice[id], id).some(child => child.id === target || provides(child.id, target));
  const clear = id => {
    const key = choice[id];
    if (!key || fixed.has(id)) {
      return;
    }
    choice[id] = '';
    rules.addedSlots(key, id).forEach(child => clear(child.id));
  };
  const ownIds = new Set(own.map(slot => slot.id));
  const fitted = Object.entries(fittedModules || {}).filter(([, key]) => rules.moduleOf(key));
  fitted.sort((left, right) => ownIds.has(right[0]) - ownIds.has(left[0]));  // a rail before what sits on it
  for (const [id, key] of fitted) {
    clear(id);
    for (const disabled of asList(rules.attachParams(key, id).slots_to_disable)) {
      if (!provides(disabled.id, id)) {
        clear(disabled.id);
      }
    }
    choice[id] = key;  // last: scopes list their own slot among those to disable
  }
  return choice;
}

// An added slot replaces the weapon's slot of that id.
export function activeSlots(own, choice, rules) {
  const active = new Map();
  const walk = (slot, owner, path) => {
    if (path.includes(slot.id) || (!owner && active.has(slot.id) && active.get(slot.id).owner)) {
      return;
    }
    active.set(slot.id, {...slot, owner});
    rules.addedSlots(choice[slot.id], slot.id).forEach(child => walk(child, slot.id, [...path, slot.id]));
  };
  own.forEach(slot => walk(slot, null, []));
  return active;
}

// The slots whose module shows its folded model (model_param1): another attachment changes their param 1.
export function foldedSlots(active, choice, rules) {
  const changes = [...active.values()].flatMap(slot => asList(rules.attachParams(choice[slot.id], slot.id)
    .slots_to_change_param));
  return new Set(changes.filter(change => change.param === 1).map(change => change.id));
}
