// The game's model and animation files, parsed from their bytes: bind poses, animation starts and meshes.
import {boneMatrix} from './matrix.js';

const VALUES_PER_BONE = 9;  // position, rotation, scale

function readCString(bytes, offset) {
  let end = offset;
  while (bytes[end]) {
    end++;
  }
  return [new TextDecoder().decode(bytes.subarray(offset, end)), end + 1];
}

function frameOf(values) {
  return boneMatrix(values.slice(0, 3), values.slice(3, 6), values.slice(6, 9));
}

// render/bind_pose: u16 bones, per bone name + f32 x9 (position, rotation, scale) in model space.
export function bindPose(buffer) {
  const view = new DataView(buffer);
  const bytes = new Uint8Array(buffer);
  const bones = [];
  let offset = 2;
  for (let left = view.getUint16(0, true); left > 0; left--) {
    const [name, next] = readCString(bytes, offset);
    const values = Array.from({length: VALUES_PER_BONE}, (unused, index) => view.getFloat32(next + 4 * index, true));
    bones.push({name, matrix: frameOf(values)});
    offset = next + 4 * VALUES_PER_BONE;
  }
  return bones;
}

// .b-spline: each curve's first value is the start pose, local to the parent bone; the curves start
// where the u64 at byte 4 points, whatever the extra header.
export function animationStart(buffer, names) {
  const view = new DataView(buffer);
  const boneCount = view.getUint16(0, true);
  let offset = 4 + Number(view.getBigUint64(4, true));
  const firsts = [];
  for (let curve = 0; curve < boneCount * VALUES_PER_BONE; curve++) {
    const pairs = view.getUint32(offset, true);
    // one pair is only the end marker: the channel keeps its rest value (scale 1, else 0)
    firsts.push(pairs > 1 ? view.getFloat32(offset + 8, true) : Number(curve % VALUES_PER_BONE >= 6));
    offset += 4 + 8 * pairs;
  }
  const pose = {};
  names.slice(0, boneCount).forEach((name, bone) => {
    pose[name] = frameOf(firsts.slice(bone * VALUES_PER_BONE, (bone + 1) * VALUES_PER_BONE));
  });
  return pose;
}

export function halfFloat(bits) {
  const exponent = (bits >> 10) & 0x1f;
  const fraction = bits & 0x3ff;
  const sign = bits & 0x8000 ? -1 : 1;
  if (exponent === 0) {
    return sign * fraction * 2 ** -24;
  }
  return sign * (1 + fraction / 1024) * 2 ** (exponent - 15);
}

// chunk 3 vertex: position, u8 x4 bones, (stride - 32) / 4 weights, ..., half x2 uv; the last weight is 1 - the rest.
function readVertex(view, base, stride) {
  const weightCount = (stride - 32) / 4;
  const weights = Array.from({length: weightCount}, (unused, index) => view.getFloat32(base + 16 + 4 * index, true));
  weights.push(Math.max(0, 1 - weights.reduce((sum, weight) => sum + weight, 0)));
  return {
    position: [0, 4, 8].map(offset => view.getFloat32(base + offset, true)),
    bones: [0, 1, 2, 3].map(index => view.getUint8(base + 12 + index)),
    weights,
    uv: [halfFloat(view.getUint16(base + stride - 4, true)), halfFloat(view.getUint16(base + stride - 2, true))],
  };
}

// converted_model: chunks of u32 id, u32 size; chunk 3 the vertices, chunk 4 the u16 triangle indices.
export function mesh(buffer) {
  const view = new DataView(buffer);
  const out = {vertices: [], indices: null};
  for (let offset = 0; offset + 8 <= buffer.byteLength;) {
    const chunk = view.getUint32(offset, true);
    const size = view.getUint32(offset + 4, true);
    const count = size >= 4 ? view.getUint32(offset + 8, true) : 0;
    if (chunk === 3 && count) {
      const stride = (size - 4) / count;
      for (let index = 0; index < count; index++) {
        out.vertices.push(readVertex(view, offset + 12 + index * stride, stride));
      }
    } else if (chunk === 4) {
      out.indices = new Uint16Array(buffer.slice(offset + 12, offset + 12 + 2 * count));
    }
    offset += 8 + size;
  }
  return out;
}
