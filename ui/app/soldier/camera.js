// The camera and lights around the soldier: 4x4 column-major matrices as WebGL takes them. Pure.

const FIELD_OF_VIEW = 0.35;  // radians, a long lens: little perspective, like the lobby's preview
const HEIGHT_FILLED = 0.53;  // half the picture's height, as a share of the soldier's: a little room above and below

function product(left, right) {
  const out = new Float32Array(16);
  for (let column = 0; column < 4; column++) {
    for (let row = 0; row < 4; row++) {
      let sum = 0;
      for (let k = 0; k < 4; k++) {
        sum += left[k * 4 + row] * right[column * 4 + k];
      }
      out[column * 4 + row] = sum;
    }
  }
  return out;
}

export function lookAt(eye, target) {
  const forward = [0, 1, 2].map(axis => eye[axis] - target[axis]);
  const length = Math.hypot(...forward);
  const back = forward.map(value => value / length);
  const right = [back[2], 0, -back[0]].map(value => value / Math.hypot(back[2], back[0]));
  const up = [back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
              back[0] * right[1] - back[1] * right[0]];
  const along = axes => -(axes[0] * eye[0] + axes[1] * eye[1] + axes[2] * eye[2]);
  return new Float32Array([right[0], up[0], back[0], 0, right[1], up[1], back[1], 0, right[2], up[2], back[2], 0,
                           along(right), along(up), along(back), 1]);
}

export function perspective(fieldOfView, aspect, near, far) {
  const focal = 1 / Math.tan(fieldOfView / 2);
  return new Float32Array([focal / aspect, 0, 0, 0, 0, focal, 0, 0, 0, 0, (far + near) / (near - far), -1,
                           0, 0, 2 * far * near / (near - far), 0]);
}

export function boundsOf(parts) {
  const box = {min: [Infinity, Infinity, Infinity], max: [-Infinity, -Infinity, -Infinity]};
  for (const part of parts) {
    for (let index = 0; index < part.positions.length; index++) {
      box.min[index % 3] = Math.min(box.min[index % 3], part.positions[index]);
      box.max[index % 3] = Math.max(box.max[index % 3], part.positions[index]);
    }
  }
  return box;
}

export function camera(aspect, box, turn, centreX) {
  const height = box.max[1] - box.min[1];
  const distance = height * HEIGHT_FILLED / Math.tan(FIELD_OF_VIEW / 2);
  const focus = [(box.min[0] + box.max[0]) / 2, box.min[1] + height / 2, (box.min[2] + box.max[2]) / 2];
  const eye = [focus[0] + Math.sin(turn) * distance, focus[1], focus[2] + Math.cos(turn) * distance];
  const shift = new Float32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, centreX * 2 - 1, 0, 0, 1]);
  const lens = perspective(FIELD_OF_VIEW, aspect, distance / 10, distance * 3);
  return product(shift, product(lens, lookAt(eye, focus)));
}

// The light moves with the camera, so he is lit the same from every side.
export function lightDirection(turn, angle, height) {
  const flat = Math.sqrt(1 - height * height);
  return [Math.sin(turn + angle) * flat, height, Math.cos(turn + angle) * flat];
}
