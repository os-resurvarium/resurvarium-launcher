// Bones and skinning: who is whose parent, a bone's frame in a pose, and vertices moved with their bones. Pure.
import {IDENTITY, invert, multiply, transform} from './matrix.js';

const SMALLEST_WEIGHT = 1e-4;  // lighter bone weights are rounding left-overs

export function parentsOf(tree, parent = null, out = {}) {
  for (const [name, child] of Object.entries(tree)) {
    if (child && typeof child === 'object' && !Array.isArray(child)) {
      out[name] = parent;
      parentsOf(child, name, out);
    }
  }
  return out;
}

export function poseWorld(pose, parents, bone) {
  let matrix = IDENTITY;
  for (let current = bone; current; current = parents[current]) {
    if (!pose[current]) {
      return null;
    }
    matrix = multiply(pose[current], matrix);
  }
  return matrix;
}

export function frameUnder(pose, parents, bone, root) {
  let matrix = IDENTITY;
  for (let current = bone; current && current !== 'object_movement' && current !== root; current = parents[current]) {
    matrix = multiply(pose[current] || IDENTITY, matrix);
  }
  return matrix;
}

// A bone the pose lacks keeps its place relative to its parent as the bind pose has it.
export function skinMatrices(bones, pose, parents) {
  const bind = Object.fromEntries(bones.map(bone => [bone.name, bone.matrix]));
  const local = {...pose};
  for (const bone of bones) {
    if (!local[bone.name]) {
      const parent = parents[bone.name];
      local[bone.name] = bind[parent] ? multiply(invert(bind[parent]), bone.matrix) : bone.matrix;
    }
  }
  const world = {};
  const worldOf = name => {
    if (!world[name]) {
      const parent = parents[name];
      world[name] = local[parent] ? multiply(worldOf(parent), local[name]) : local[name];
    }
    return world[name];
  };
  return bones.map(bone => multiply(worldOf(bone.name), invert(bone.matrix)));
}

export function skinVertex(skin, vertex) {
  let moved = [0, 0, 0];
  vertex.bones.forEach((bone, slot) => {
    const weight = vertex.weights[slot] || 0;
    if (weight > SMALLEST_WEIGHT && skin[bone]) {
      const point = transform(skin[bone], ...vertex.position);
      moved = moved.map((value, axis) => value + weight * point[axis]);
    }
  });
  return moved;
}
