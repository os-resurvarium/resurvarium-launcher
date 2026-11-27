// The lobby's own icons: one picture cut out of a DXT5 atlas of the player's game (lobby_menu.gfx sub-images).
import {fetchFile} from './files.js';

const DDS_HEADER_BYTES = 128;
const BLOCK_BYTES = 16;  // a DXT5 block: 4 x 4 pixels, 8 bytes of alpha and 8 of colour

function colour565(value) {
  return [(value >> 11) * 255 / 31, ((value >> 5) & 63) * 255 / 63, (value & 31) * 255 / 31];
}

function alphaOf(code, alpha0, alpha1) {
  if (code < 2) {
    return code ? alpha1 : alpha0;
  }
  if (alpha0 > alpha1) {
    return ((8 - code) * alpha0 + (code - 1) * alpha1) / 7;
  }
  return code > 5 ? (code - 6) * 255 : ((6 - code) * alpha0 + (code - 1) * alpha1) / 5;
}

export function decodeDxt5Block(view, offset) {
  const alpha0 = view.getUint8(offset);
  const alpha1 = view.getUint8(offset + 1);
  // 48 bits of alpha codes: past 32 bits, so counted in a plain number, not with bit operators
  const alphaBits = view.getUint32(offset + 2, true) + view.getUint16(offset + 6, true) * 2 ** 32;
  const ends = [colour565(view.getUint16(offset + 8, true)), colour565(view.getUint16(offset + 10, true))];
  const palette = [ends[0], ends[1], ends[0].map((value, channel) => (2 * value + ends[1][channel]) / 3),
                   ends[0].map((value, channel) => (value + 2 * ends[1][channel]) / 3)];
  const colourBits = view.getUint32(offset + 12, true);
  return Array.from({length: 16}, (unused, pixel) => [
    ...palette[(colourBits >>> (2 * pixel)) & 3],
    alphaOf(Math.floor(alphaBits / 2 ** (3 * pixel)) & 7, alpha0, alpha1),
  ]);
}

export function cutDxt5(buffer, [left, top, right, bottom]) {
  const view = new DataView(buffer);
  const atlasWidth = view.getUint32(16, true);
  const width = right - left;
  const height = bottom - top;
  const pixels = new Uint8ClampedArray(4 * width * height);
  for (let blockY = top >> 2; blockY <= (bottom - 1) >> 2; blockY++) {
    for (let blockX = left >> 2; blockX <= (right - 1) >> 2; blockX++) {
      const block = decodeDxt5Block(view, DDS_HEADER_BYTES + BLOCK_BYTES * (blockY * (atlasWidth >> 2) + blockX));
      block.forEach((colour, pixel) => {
        const pixelX = blockX * 4 + (pixel & 3) - left;
        const pixelY = blockY * 4 + (pixel >> 2) - top;
        if (pixelX >= 0 && pixelY >= 0 && pixelX < width && pixelY < height) {
          pixels.set(colour, 4 * (pixelY * width + pixelX));
        }
      });
    }
  }
  return {width, height, pixels};
}

export async function cutIcon(path, rectangle) {
  const buffer = await fetchFile(path);
  if (String.fromCharCode(...new Uint8Array(buffer, 84, 4)) !== 'DXT5') {
    throw new Error('not DXT5: ' + path);
  }
  const {width, height, pixels} = cutDxt5(buffer, rectangle);
  const canvas = document.createElement('canvas');
  canvas.width = width;
  canvas.height = height;
  const image = new ImageData(width, height);
  image.data.set(pixels);
  canvas.getContext('2d').putImageData(image, 0, 0);
  return canvas.toDataURL();
}
