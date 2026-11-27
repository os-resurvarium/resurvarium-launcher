// Draws the soldier's parts with plain WebGL 1: the game's DXT textures as they are, a key light and a warm rim.
import {camera, lightDirection} from './camera.js';

const SUPERSAMPLE = 2;  // drawn at twice the screen's pixels and scaled down: smooth edges without multisampling
const KEY_LIGHT = {angle: -0.6, height: 0.45};
const RIM_LIGHT = {angle: 2.4, height: 0.3};
const DDS_HEADER_BYTES = 128;
const DXT_BLOCK_BYTES = {DXT1: 8, DXT5: 16};

const VERTEX_SHADER = `attribute vec3 position; attribute vec3 normal; attribute vec2 uv;
  uniform mat4 view; varying vec3 lit; varying vec2 texel;
  void main() { gl_Position = view * vec4(position, 1.0); texel = uv; lit = normal; }`;
const FRAGMENT_SHADER = `precision mediump float; uniform sampler2D albedo; uniform float textured;
  uniform vec3 keyLight; uniform vec3 rimLight; varying vec3 lit; varying vec2 texel;
  void main() {
    vec3 base = textured > 0.5 ? texture2D(albedo, texel).rgb : vec3(0.45, 0.42, 0.38);
    vec3 normal = normalize(lit);
    float key = max(dot(normal, keyLight), 0.0);
    float rim = max(dot(normal, rimLight), 0.0);
    vec3 colour = base * (0.32 + 0.85 * key) + vec3(0.88, 0.63, 0.2) * 0.35 * rim;
    gl_FragColor = vec4(colour, 1.0); }`;

function program(gl) {
  const shader = (kind, source) => {
    const made = gl.createShader(kind);
    gl.shaderSource(made, source);
    gl.compileShader(made);
    return made;
  };
  const linked = gl.createProgram();
  gl.attachShader(linked, shader(gl.VERTEX_SHADER, VERTEX_SHADER));
  gl.attachShader(linked, shader(gl.FRAGMENT_SHADER, FRAGMENT_SHADER));
  gl.linkProgram(linked);
  return linked;
}

// Mipmaps only with the whole chain down to 1 x 1: WebGL 1 has no max level.
export function dxtLevels(buffer) {
  const fourcc = String.fromCharCode(...new Uint8Array(buffer, 84, 4));
  if (!Object.hasOwn(DXT_BLOCK_BYTES, fourcc)) {
    return null;
  }
  const view = new DataView(buffer);
  const height = view.getUint32(12, true);
  const width = view.getUint32(16, true);
  const fullChain = Math.floor(Math.log2(Math.max(width, height))) + 1;
  const count = view.getUint32(28, true) >= fullChain ? fullChain : 1;
  const levels = [];
  let offset = DDS_HEADER_BYTES;
  for (let level = 0; level < count; level++) {
    const levelWidth = Math.max(1, width >> level);
    const levelHeight = Math.max(1, height >> level);
    const size = Math.ceil(levelWidth / 4) * Math.ceil(levelHeight / 4) * DXT_BLOCK_BYTES[fourcc];
    if (offset + size > buffer.byteLength) {
      return null;
    }
    levels.push({width: levelWidth, height: levelHeight, offset, size});
    offset += size;
  }
  return {fourcc, levels};
}

function texture(gl, s3tc, buffer) {
  const dxt = buffer && s3tc ? dxtLevels(buffer) : null;
  if (!dxt) {
    return null;
  }
  const format = dxt.fourcc === 'DXT1' ? s3tc.COMPRESSED_RGB_S3TC_DXT1_EXT : s3tc.COMPRESSED_RGBA_S3TC_DXT5_EXT;
  const made = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, made);
  dxt.levels.forEach((level, index) => {
    const bytes = new Uint8Array(buffer, level.offset, level.size);
    gl.compressedTexImage2D(gl.TEXTURE_2D, index, format, level.width, level.height, 0, bytes);
  });
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, dxt.levels.length > 1 ? gl.LINEAR_MIPMAP_LINEAR : gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  const anisotropic = gl.getExtension('EXT_texture_filter_anisotropic');
  if (anisotropic) {
    gl.texParameterf(gl.TEXTURE_2D, anisotropic.TEXTURE_MAX_ANISOTROPY_EXT, 8);  // sharp on surfaces seen at a slant
  }
  return made;
}

// Left unnormalised: the shader normalises.
export function normalsOf(positions, indices) {
  const normals = new Float32Array(positions.length);
  for (let index = 0; index < indices.length; index += 3) {
    // the game's triangles wind the other way round in WebGL's right-handed space
    const [first, second, third] = [indices[index], indices[index + 2], indices[index + 1]].map(vertex => vertex * 3);
    const edge1 = [0, 1, 2].map(axis => positions[second + axis] - positions[first + axis]);
    const edge2 = [0, 1, 2].map(axis => positions[third + axis] - positions[first + axis]);
    const face = [edge1[1] * edge2[2] - edge1[2] * edge2[1], edge1[2] * edge2[0] - edge1[0] * edge2[2],
                  edge1[0] * edge2[1] - edge1[1] * edge2[0]];
    for (const vertex of [first, second, third]) {
      face.forEach((value, axis) => {
        normals[vertex + axis] += value;
      });
    }
  }
  return normals;
}

function uploadPart(gl, s3tc, part) {
  const upload = (data, target = gl.ARRAY_BUFFER) => {
    const made = gl.createBuffer();
    gl.bindBuffer(target, made);
    gl.bufferData(target, data, gl.STATIC_DRAW);
    return made;
  };
  return {
    position: upload(part.positions),
    normal: upload(normalsOf(part.positions, part.indices)),
    uv: upload(part.uvs),
    index: upload(part.indices, gl.ELEMENT_ARRAY_BUFFER),
    count: part.indices.length,
    albedo: texture(gl, s3tc, part.albedo),
  };
}

function drawPart(gl, linked, buffer) {
  for (const [name, source, size] of [['position', buffer.position, 3], ['normal', buffer.normal, 3],
                                      ['uv', buffer.uv, 2]]) {
    const location = gl.getAttribLocation(linked, name);
    gl.bindBuffer(gl.ARRAY_BUFFER, source);
    gl.enableVertexAttribArray(location);
    gl.vertexAttribPointer(location, size, gl.FLOAT, false, 0, 0);
  }
  gl.uniform1f(gl.getUniformLocation(linked, 'textured'), buffer.albedo ? 1 : 0);
  gl.bindTexture(gl.TEXTURE_2D, buffer.albedo);
  gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buffer.index);
  gl.drawElements(gl.TRIANGLES, buffer.count, gl.UNSIGNED_SHORT, 0);
}

export function createScene(canvas, parts, box, centreX) {
  const gl = canvas.getContext('webgl', {alpha: true, antialias: true, premultipliedAlpha: true});
  const s3tc = gl.getExtension('WEBGL_compressed_texture_s3tc');
  const linked = program(gl);
  const buffers = parts.map(part => uploadPart(gl, s3tc, part));
  const draw = turn => {
    // software WebGL (ui_bridge.cpp create_view) has no multisampling: the canvas is larger than its box
    const ratio = (window.devicePixelRatio || 1) * SUPERSAMPLE;
    canvas.width = Math.round(canvas.clientWidth * ratio);
    canvas.height = Math.round(canvas.clientHeight * ratio);
    gl.viewport(0, 0, canvas.width, canvas.height);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST);
    gl.useProgram(linked);
    gl.uniformMatrix4fv(gl.getUniformLocation(linked, 'view'), false,
                        camera(canvas.width / canvas.height, box, turn, centreX));
    gl.uniform3fv(gl.getUniformLocation(linked, 'keyLight'), lightDirection(turn, KEY_LIGHT.angle, KEY_LIGHT.height));
    gl.uniform3fv(gl.getUniformLocation(linked, 'rimLight'), lightDirection(turn, RIM_LIGHT.angle, RIM_LIGHT.height));
    for (const buffer of buffers) {
      drawPart(gl, linked, buffer);
    }
  };
  return {draw, parts: buffers.length, textured: buffers.filter(buffer => buffer.albedo).length};
}
