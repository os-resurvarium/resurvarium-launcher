// The soldier's pure parts on small hand-made inputs; no browser, no game files.
//     node --test tests/ui/        (tests/test_ui.py runs it when Node.js is installed)
import assert from 'node:assert/strict';
import test from 'node:test';

import {wornModelPaths} from '../../ui/app/soldier/body.js';
import {boundsOf, camera, lightDirection, lookAt} from '../../ui/app/soldier/camera.js';
import {asList, Config} from '../../ui/app/soldier/config.js';
import {animationStart, bindPose, halfFloat, mesh} from '../../ui/app/soldier/formats.js';
import {cutDxt5, decodeDxt5Block} from '../../ui/app/soldier/icons.js';
import {boneMatrix, IDENTITY, invert, multiply, transform} from '../../ui/app/soldier/matrix.js';
import {dxtLevels, normalsOf} from '../../ui/app/soldier/renderer.js';
import {frameUnder, parentsOf, poseWorld, skinMatrices, skinVertex} from '../../ui/app/soldier/skeleton.js';
import {activeSlots, defaultModules, fitModules, foldedSlots, moduleField, ownSlots, workshopRules}
  from '../../ui/app/soldier/workshop.js';

function assertNear(actual, expected, what = '') {
  assert.equal(actual.length, expected.length, what);
  actual.forEach((value, index) => assert.ok(Math.abs(value - expected[index]) < 1e-5,
                                             `${what} [${index}]: ${value} != ${expected[index]}`));
}

// Bytes from little-endian fields: [kind, value] with kind u8, u16, u32, u64, f32 or text (zero-ended).
function bytesOf(fields) {
  const parts = fields.map(([kind, value]) => {
    if (kind === 'text') {
      return Buffer.from(value + '\0', 'utf8');
    }
    const buffer = Buffer.alloc({u8: 1, u16: 2, u32: 4, u64: 8, f32: 4}[kind]);
    ({u8: () => buffer.writeUInt8(value), u16: () => buffer.writeUInt16LE(value), u32: () => buffer.writeUInt32LE(value),
      u64: () => buffer.writeBigUInt64LE(BigInt(value)), f32: () => buffer.writeFloatLE(value)})[kind]();
    return buffer;
  });
  const whole = Buffer.concat(parts);
  return whole.buffer.slice(whole.byteOffset, whole.byteOffset + whole.byteLength);
}

test('a binary config reads as tables, lists, numbers, texts and vectors', () => {
  // entries: root table (2 children at 16), "n" = int -7, "list" = list of 2 at 48: "a" and true; names after
  const entry = (value, type, count, name) => [['u32', value], ['u8', 0], ['u8', type], ['u16', count], ['u32', name],
                                               ['u32', 0]];
  const names = 80;
  const buffer = bytesOf([
    ...entry(16, 0x30, 2, names), ...entry(2 ** 32 - 7, 0x10, 0, names + 1), ...entry(48, 0x40, 2, names + 3),
    ...entry(names + 8, 0x50, 0, names), ...entry(1, 0x00, 0, names),
    ['text', ''], ['text', 'n'], ['text', 'list'], ['text', 'a'],
  ]);
  const config = new Config(buffer);
  assert.deepEqual(config.value(), {n: -7, list: ['a', true]});
  assert.equal(config.child(0, 'list'), 32);
  assert.equal(config.child(0, 'none'), -1);
  assert.deepEqual(asList({}), []);  // an empty list reads as a table
});

test('a half float reads as its number', () => {
  assert.equal(halfFloat(0x3c00), 1);
  assert.equal(halfFloat(0xc000), -2);
  assert.equal(halfFloat(0x0001), 2 ** -24);
  assert.equal(halfFloat(0x3800), 0.5);
});

test('3x4 bone frames: a turn, a shift, and the inverse undoes the frame', () => {
  const quarter = boneMatrix([0, 0, 0], [0, 0, Math.PI / 2], [1, 1, 1]);
  assertNear(transform(quarter, 1, 0, 0), [0, -1, 0], 'z turn');
  assertNear(transform(boneMatrix([1, 2, 3], [0, 0, 0], [2, 2, 2]), 1, 1, 1), [3, 4, 5], 'scale then shift');
  const frame = boneMatrix([1, -2, 0.5], [0.3, -1.1, 2.0], [1.5, 1, 0.5]);
  assertNear(multiply(invert(frame), frame), IDENTITY, 'inverse');
  assertNear(multiply(frame, IDENTITY), frame, 'identity');
});

test('a bind pose lists each bone with its frame', () => {
  const buffer = bytesOf([['u16', 2], ['text', 'root'], ...[0, 0, 0, 0, 0, 0, 1, 1, 1].map(value => ['f32', value]),
                          ['text', 'arm'], ...[0, 1, 0, 0, 0, 0, 1, 1, 1].map(value => ['f32', value])]);
  const bones = bindPose(buffer);
  assert.deepEqual(bones.map(bone => bone.name), ['root', 'arm']);
  assertNear(transform(bones[1].matrix, 0, 0, 0), [0, 1, 0]);
});

test('an animation\'s first frame: each curve\'s first value, the rest value for an empty curve', () => {
  // one bone; the curves start 12 bytes after byte 4 (the offset itself and a version's extra header); x starts at 2,
  // the other channels are empty
  const curves = [];
  for (let curve = 0; curve < 9; curve++) {
    curves.push(...(curve === 0 ? [['u32', 2], ['f32', 0], ['f32', 2], ['f32', 1], ['f32', 3]]
                                : [['u32', 1], ['f32', 0], ['f32', 9]]));
  }
  const pose = animationStart(bytesOf([['u16', 1], ['u16', 0], ['u64', 12], ['u32', 0], ...curves]), ['hip', 'unused']);
  assert.deepEqual(Object.keys(pose), ['hip']);
  assertNear(pose.hip, [1, 0, 0, 2, 0, 1, 0, 0, 0, 0, 1, 0]);  // scale curves rest at 1, the others at 0
});

test('a converted model\'s vertices, weights and triangles', () => {
  const vertex = (x, bone) => [['f32', x], ['f32', 0], ['f32', 0], ['u8', bone], ['u8', 1], ['u8', 0], ['u8', 0],
                               ['f32', 0.25], ['f32', 0], ['f32', 0], ['f32', 0], ['u16', 0x3800], ['u16', 0x3c00]];
  const stride = 36;  // 32 + one stored weight
  const buffer = bytesOf([['u32', 3], ['u32', 4 + 2 * stride], ['u32', 2], ...vertex(1, 0), ...vertex(2, 1),
                          ['u32', 4], ['u32', 4 + 6], ['u32', 3], ['u16', 0], ['u16', 1], ['u16', 0]]);
  const shape = mesh(buffer);
  assert.equal(shape.vertices.length, 2);
  assert.deepEqual(shape.vertices[1], {position: [2, 0, 0], bones: [1, 1, 0, 0], weights: [0.25, 0.75], uv: [0.5, 1]});
  assert.deepEqual([...shape.indices], [0, 1, 0]);
});

test('bones: parents, a bone\'s frame in a pose, and its frame below a weapon\'s root', () => {
  const parents = parentsOf({hip: {spine: {hand: {}}, leg: {}}, scale: 2, names: ['x']});
  assert.deepEqual(parents, {hip: null, spine: 'hip', hand: 'spine', leg: 'hip'});
  const shift = (x, y, z) => boneMatrix([x, y, z], [0, 0, 0], [1, 1, 1]);
  const pose = {hip: shift(1, 0, 0), spine: shift(0, 1, 0), hand: shift(0, 0, 1)};
  assertNear(transform(poseWorld(pose, parents, 'hand'), 0, 0, 0), [1, 1, 1]);
  assert.equal(poseWorld({hand: pose.hand}, parents, 'hand'), null);
  assertNear(transform(frameUnder(pose, parents, 'hand', 'hip'), 0, 0, 0), [0, 1, 1]);
});

test('skinning moves each vertex with its bones; a bone the pose lacks follows its parent', () => {
  const shift = (x, y, z) => boneMatrix([x, y, z], [0, 0, 0], [1, 1, 1]);
  const bones = [{name: 'root', matrix: shift(0, 0, 0)}, {name: 'arm', matrix: shift(0, 1, 0)}];
  const parents = {root: null, arm: 'root'};
  const still = skinMatrices(bones, {root: shift(0, 0, 0), arm: shift(0, 1, 0)}, parents);
  still.forEach(matrix => assertNear(matrix, IDENTITY, 'bind pose'));
  const moved = skinMatrices(bones, {root: shift(5, 0, 0)}, parents);
  assertNear(transform(moved[1], 0, 1, 0), [5, 1, 0], 'arm follows root');
  const vertex = {position: [0, 1, 0], bones: [0, 1, 0, 0], weights: [0.5, 0.5, 0, 0]};
  assertNear(skinVertex(moved, vertex), [5, 1, 0]);
  assertNear(skinVertex(still, {...vertex, weights: [0.00001, 0, 0, 0]}), [0, 0, 0], 'a left-over weight moves nothing');
});

const PARTS = {
  gloves: {models: {base: {base_model: 'hands', model_type: 'short'}}},
  torso: {models: {base: {base_model: 'torso_long'}, short: {base_model: 'torso_short'}}},
  helmet: {nodefault: true, models: {base: {base_model: 'never'}}},
  heads: [{models: {base: {base_model: 'head_0'}, mask: {base_model: 'head_0_mask'}}},
          {models: {base: {base_model_2: 'head_1_face_2', base_model: 'head_1'}}}],
};

test('the body: bare parts where nothing is worn, gloves choose the sleeves, the head last', () => {
  assert.deepEqual(wornModelPaths({}, 0, () => null, PARTS), ['hands', 'torso_short', 'head_0']);
  assert.deepEqual(wornModelPaths({}, 1, () => null, PARTS), ['hands', 'torso_short', 'head_1_face_2']);
});

test('worn gear: a mask changes the head and the helmet\'s variant, a cosmetic slot replaces its slot', () => {
  const items = {
    jacket: {models: {short: {base_model: 'jacket_short', additional_models: [{base_model: 'jacket_pouch'}]}}},
    gasmask: {models: {head_0: {base_model: 'gasmask', model_type: 'masked'}}},
    helmet: {models: {masked: {base_model: 'helmet_masked'}, base: {base_model: 'helmet_plain'}}},
    hood: {models: {base: {base_model: 'hood', remove_head_model: true}}},
  };
  const itemOf = key => items[key] || null;
  assert.deepEqual(wornModelPaths({2: 'jacket', 1: 'gasmask', 0: 'helmet'}, 0, itemOf, PARTS),
                   ['hands', 'jacket_short', 'jacket_pouch', 'gasmask', 'helmet_masked', 'head_0_mask']);
  assert.deepEqual(wornModelPaths({0: 'helmet', 21: 'hood'}, 0, itemOf, PARTS), ['hands', 'torso_short', 'hood']);
});

test('the workshop: a rail carries a scope, a scope folds the magazine, a module can empty a slot', () => {
  const modules = {
    rail_mount: {attach_params: {slots_to_add: [{id: 'scope', locator: 'rail_top', accept_module: true}]}},
    scope_x4: {attach_params: {slots_to_disable: [{id: 'scope'}], slots_to_change_param: [{id: 'mag', param: 1}]}},
    mag_std: {model: 'mag', model_param1: 'mag_folded', exceptions: {ak: {model: 'mag_ak'}}},
    silencer: {slots_to_attach_to: [{slot: 'muzzle', attach_params: 'on_muzzle'}],
               on_muzzle: {slots_to_disable: [{id: 'rail'}]}},
  };
  const rules = workshopRules(key => modules[key] || null);
  const entry = {slots: [{id: 'rail', locator: 'top', accept_module: true}, {id: 'muzzle', locator: 'end', accept_module: true},
                         {id: 'mag', locator: 'well'}, {id: 'grip', locator: 'nowhere', accept_module: true}],
                 default_modules: [{slot: 'mag', module: 'mag_std'}]};
  const defaults = defaultModules(entry);
  const own = ownSlots(entry, {top: {}, end: {}, well: {}}, defaults);
  assert.deepEqual(own.map(slot => slot.id), ['rail', 'muzzle', 'mag']);
  const choice = fitModules(own, defaults, {scope: 'scope_x4', rail: 'rail_mount', grip: 'unknown'}, rules);
  assert.deepEqual(choice, {mag: 'mag_std', rail: 'rail_mount', scope: 'scope_x4'});
  const active = activeSlots(own, choice, rules);
  assert.deepEqual([...active.keys()], ['rail', 'scope', 'muzzle', 'mag']);
  assert.equal(active.get('scope').owner, 'rail');
  assert.deepEqual([...foldedSlots(active, choice, rules)], ['mag']);
  // the silencer empties the rail; the scope, fitted after it, keeps its choice but has no slot in force
  const silenced = fitModules(own, defaults, {rail: 'rail_mount', scope: 'scope_x4', muzzle: 'silencer'}, rules);
  assert.equal(silenced.rail, '');
  assert.deepEqual([...activeSlots(own, silenced, rules).keys()], ['rail', 'muzzle', 'mag']);
  assert.equal(moduleField(modules.mag_std, 'ak', 'model'), 'mag_ak');
  assert.equal(moduleField(modules.mag_std, 'm4', 'model'), 'mag');
});

test('the camera frames the box and places it across the canvas', () => {
  const view = lookAt([0, 0, 5], [0, 0, 0]);
  assertNear([view[14]], [-5], 'the target lies ahead');
  const box = boundsOf([{positions: new Float32Array([-1, 0, -0.5, 1, 2, 0.5])}]);
  assert.deepEqual(box, {min: [-1, 0, -0.5], max: [1, 2, 0.5]});
  const matrix = camera(0.5, box, 0.7, 0.3);
  const focus = [0, 1, 0, 1];
  const clip = [0, 1, 2, 3].map(row => [0, 1, 2, 3].reduce((sum, column) => sum + matrix[column * 4 + row] * focus[column], 0));
  assertNear([clip[0] / clip[3], clip[1] / clip[3]], [0.3 * 2 - 1, 0], 'the box\'s middle at centreX');
  assertNear([Math.hypot(...lightDirection(1.2, -0.6, 0.45))], [1], 'a light is a direction');
});

test('a DDS file\'s DXT levels: the full mip chain or the top alone; other formats and short files refused', () => {
  const dds = (fourcc, width, height, mips, dataBytes) => {
    const header = Buffer.alloc(128);
    header.writeUInt32LE(height, 12);
    header.writeUInt32LE(width, 16);
    header.writeUInt32LE(mips, 28);
    header.write(fourcc, 84, 'ascii');
    const whole = Buffer.concat([header, Buffer.alloc(dataBytes)]);
    return whole.buffer.slice(whole.byteOffset, whole.byteOffset + whole.byteLength);
  };
  const full = dxtLevels(dds('DXT1', 8, 8, 4, 56));
  assert.equal(full.fourcc, 'DXT1');
  assert.deepEqual(full.levels.map(level => [level.width, level.offset, level.size]),
                   [[8, 128, 32], [4, 160, 8], [2, 168, 8], [1, 176, 8]]);
  assert.equal(dxtLevels(dds('DXT5', 8, 8, 2, 64)).levels.length, 1);
  assert.equal(dxtLevels(dds('DXT1', 8, 8, 4, 40)), null);
  assert.equal(dxtLevels(dds('ATI2', 8, 8, 1, 64)), null);
});

test('normals: the faces around a vertex, wound for WebGL', () => {
  const normals = normalsOf(new Float32Array([0, 0, 0, 1, 0, 0, 0, 1, 0]), new Uint16Array([0, 1, 2]));
  assertNear([...normals], [0, 0, -1, 0, 0, -1, 0, 0, -1]);
});

test('a DXT5 icon: colours, alpha and the cut rectangle', () => {
  // two blocks side by side (an 8 x 4 atlas): red opaque, then blue with alpha code 7 (the blend nearest alpha1)
  const block = (colourBits, alphaCodes) => [['u8', 255], ['u8', 0], ['u32', alphaCodes], ['u16', 0], ['u16', 0xf800],
                                             ['u16', 0x001f], ['u32', colourBits]];
  const header = Array.from({length: 32}, (unused, index) => ['u32', index === 4 ? 8 : 0]);
  const buffer = bytesOf([...header, ...block(0, 0), ...block(0x55555555, 0x7)]);
  const red = decodeDxt5Block(new DataView(buffer), 128);
  assert.deepEqual(red[0], [255, 0, 0, 255]);
  const blue = decodeDxt5Block(new DataView(buffer), 144);
  assertNear(blue[0], [0, 0, 255, 255 / 7], 'code 7 blends the ends');
  assertNear(blue[1], [0, 0, 255, 255], 'code 0 is alpha0');
  const icon = cutDxt5(buffer, [2, 1, 6, 3]);
  assert.deepEqual([icon.width, icon.height], [4, 2]);
  assert.deepEqual([...icon.pixels.slice(0, 4)], [255, 0, 0, 255]);
  assert.deepEqual([...icon.pixels.slice(8, 12)], [0, 0, 255, 255]);
});
