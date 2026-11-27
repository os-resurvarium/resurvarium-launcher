// A model folder's LOD0 surfaces made ready to draw in the soldier's space.
import {fetchFile, readConfig} from './files.js';
import {bindPose, mesh} from './formats.js';
import {skinMatrices, skinVertex} from './skeleton.js';

async function albedoOf(materialName) {
  try {
    const material = (await readConfig(`material_instances/${materialName}.material`)).value().material;
    const value = material.g_stage.effect.t_albedo.value;
    return value ? await fetchFile(`textures/${value}.dds`) : null;
  } catch (error) {
    return null;  // glass and glow have no albedo stage: drawn plain
  }
}

// A surface without a material is skipped when others have one (a gun's leftover built-in magazine).
export async function surfaces(root) {
  const settings = (await readConfig(root + '/settings')).value();
  const names = ((settings.lod_hierrarchy || {}).LOD0 || {}).surfaces || [];
  const materials = settings.material_settings || {};
  const drawn = names.filter(name => (materials[name] || {}).material_name);
  const out = [];
  for (const surface of drawn.length ? drawn : names) {
    const shape = mesh(await fetchFile(`${root}/render/${surface}/converted_model`));
    out.push({shape, albedo: await albedoOf((materials[surface] || {}).material_name)});
  }
  return out;
}

export function drawable(surface, place) {
  const positions = new Float32Array(surface.shape.vertices.length * 3);
  const uvs = new Float32Array(surface.shape.vertices.length * 2);
  surface.shape.vertices.forEach((vertex, index) => {
    const moved = place(vertex);
    positions.set([moved[0], moved[1], -moved[2]], index * 3);  // left-handed -> WebGL
    uvs.set(vertex.uv, index * 2);
  });
  return {positions, uvs, indices: surface.shape.indices, albedo: surface.albedo};
}

export async function posedParts(path, pose, parents) {
  const root = 'models/' + path + '.skinned_model';
  const bones = bindPose(await fetchFile(root + '/render/bind_pose'));
  const skin = skinMatrices(bones, pose, parents);
  return (await surfaces(root)).map(surface => drawable(surface, vertex => skinVertex(skin, vertex)));
}
