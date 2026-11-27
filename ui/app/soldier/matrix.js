// Affine 3x4 matrices, row-major (12 numbers: three rows of x, y, z, shift), as the game's bones use them.
// A bone: T * Rz(-z) * Ry(-y) * Rx(-x) * S.

export const IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0];
export const HALF_TURN = [-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0];  // half a turn about y

export function multiply(left, right) {
  const out = new Array(12);
  for (let row = 0; row < 3; row++) {
    for (let column = 0; column < 4; column++) {
      let sum = column === 3 ? left[row * 4 + 3] : 0;
      for (let k = 0; k < 3; k++) {
        sum += left[row * 4 + k] * right[k * 4 + column];
      }
      out[row * 4 + column] = sum;
    }
  }
  return out;
}

export function boneMatrix(position, angles, scale) {
  const [cosX, cosY, cosZ] = angles.map(angle => Math.cos(-angle));
  const [sinX, sinY, sinZ] = angles.map(angle => Math.sin(-angle));
  const turnZ = [cosZ, -sinZ, 0, 0, sinZ, cosZ, 0, 0, 0, 0, 1, 0];
  const turnY = [cosY, 0, sinY, 0, 0, 1, 0, 0, -sinY, 0, cosY, 0];
  const turnX = [1, 0, 0, 0, 0, cosX, -sinX, 0, 0, sinX, cosX, 0];
  const turned = multiply(multiply(turnZ, turnY), turnX);
  return [
    turned[0] * scale[0], turned[1] * scale[1], turned[2] * scale[2], position[0],
    turned[4] * scale[0], turned[5] * scale[1], turned[6] * scale[2], position[1],
    turned[8] * scale[0], turned[9] * scale[1], turned[10] * scale[2], position[2],
  ];
}

export function invert(matrix) {
  // a..i: the 3x3 part's entries row by row, as the textbook adjugate names them
  const [a, b, c, , d, e, f, , g, h, i] = matrix;
  const determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
  const top = [
    (e * i - f * h) / determinant, (c * h - b * i) / determinant, (b * f - c * e) / determinant,
    (f * g - d * i) / determinant, (a * i - c * g) / determinant, (c * d - a * f) / determinant,
    (d * h - e * g) / determinant, (b * g - a * h) / determinant, (a * e - b * d) / determinant,
  ];
  const out = [];
  for (let row = 0; row < 3; row++) {
    const shift = -(top[row * 3] * matrix[3] + top[row * 3 + 1] * matrix[7] + top[row * 3 + 2] * matrix[11]);
    out.push(top[row * 3], top[row * 3 + 1], top[row * 3 + 2], shift);
  }
  return out;
}

export function transform(matrix, x, y, z) {
  return [
    matrix[0] * x + matrix[1] * y + matrix[2] * z + matrix[3],
    matrix[4] * x + matrix[5] * y + matrix[6] * z + matrix[7],
    matrix[8] * x + matrix[9] * y + matrix[10] * z + matrix[11],
  ];
}
