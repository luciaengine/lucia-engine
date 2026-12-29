// Lucia Engine Three.js runtime adapter for the vendored GeoloJS core package.
// Re-exports verbatim upstream zero-dependency modules and adds Three.js geometry,
// mesh, gravel/surface texture, and site compilation helpers.
import {
  Corridor,
  auditMesh,
  bakeOcclusion,
  batch,
  bed,
  cliffLine,
  columnWidth,
  compile,
  createGorgeQuery,
  createHeightfieldKernelAdapter,
  elbeBed,
  finish,
  fixedSurface,
  formation,
  formations,
  fractureData,
  gorge,
  gorgeAnchors,
  gorgeMorph,
  grain,
  gravelData,
  growthSites,
  heightAt,
  hull,
  laminaData,
  lithologies,
  outcrop,
  piece,
  processOf,
  sandstonePores,
  sediment,
  settle,
  slateFace,
  soilProfile,
  stream,
  surfaceData,
  surfaceTypes,
  tsingyCrest,
  visibleIndices,
  waterDistance,
} from '../upstream/index.js';

export {
  Corridor,
  auditMesh,
  bakeOcclusion,
  batch,
  bed,
  cliffLine,
  columnWidth,
  compile,
  createGorgeQuery,
  createHeightfieldKernelAdapter,
  elbeBed,
  finish,
  fixedSurface,
  formation,
  formations,
  fractureData,
  gorge,
  gorgeAnchors,
  gorgeMorph,
  grain,
  gravelData,
  growthSites,
  heightAt,
  hull,
  laminaData,
  lithologies,
  outcrop,
  piece,
  processOf,
  sandstonePores,
  sediment,
  settle,
  slateFace,
  soilProfile,
  stream,
  surfaceData,
  surfaceTypes,
  tsingyCrest,
  visibleIndices,
  waterDistance,
};

export const GEOLO_STONE_KINDS = Object.freeze([
  'field',
  'boulder',
  'slab',
  'talus',
  'pebble',
  'chip',
  'menhir',
  'capstone',
  'drum',
]);

export const GEOLO_LOD_TIERS = Object.freeze(['near', 'mid', 'far']);

export function listGeoloCatalog() {
  return {
    lithologies: Object.keys(lithologies),
    formations: Object.fromEntries(
      Object.entries(formations).map(([kind, spec]) => [
        kind,
        {
          rock: spec.rock,
          process: spec.process,
          defaultProcess: spec.value,
          forms: Object.keys(spec.forms),
        },
      ]),
    ),
    stoneKinds: [...GEOLO_STONE_KINDS],
    surfaces: Object.keys(surfaceTypes),
    lods: [...GEOLO_LOD_TIERS],
  };
}

/**
 * Convert a compiled GeoloJS cell/piece buffer into a Three.js BufferGeometry.
 * Accepts the caller's THREE namespace so no hard runtime dependency is required
 * in headless Node pipelines.
 */
export function createGeoloBufferGeometry(data, THREE) {
  if (!THREE || typeof THREE.BufferGeometry !== 'function') {
    throw new TypeError('Expected a Three.js namespace with BufferGeometry');
  }
  const geo = new THREE.BufferGeometry();
  for (const [name, source] of [
    ['position', 'positions'],
    ['normal', 'normals'],
    ['color', 'colors'],
  ]) {
    if (data[source]) {
      geo.setAttribute(name, new THREE.BufferAttribute(data[source], 3));
    }
  }
  geo.setIndex(new THREE.BufferAttribute(data.indices, 1));
  if (data.joints) {
    geo.setAttribute('jointTrace', new THREE.BufferAttribute(data.joints, 2));
  }
  if (data.rockPositions) {
    geo.setAttribute('rockPosition', new THREE.BufferAttribute(data.rockPositions, 3));
  }
  if (data.waterDistance) {
    geo.setAttribute('waterDistance', new THREE.BufferAttribute(data.waterDistance, 1));
  }
  if (data.visibility) {
    geo.setAttribute('visibility', new THREE.BufferAttribute(data.visibility, 1));
  }
  if (data.exposure) {
    geo.setAttribute(
      'rockExposure',
      new THREE.BufferAttribute(Float32Array.from(data.exposure, (v) => v / 255), 1),
    );
  }
  if (typeof geo.computeBoundingBox === 'function') geo.computeBoundingBox();
  if (typeof geo.computeBoundingSphere === 'function') geo.computeBoundingSphere();
  return geo;
}

/**
 * Wrap a GeoloJS cell/piece buffer as a Three.js Mesh using vertex colors and
 * lithology roughness defaults.
 */
export function createGeoloMesh(data, THREE, { material, name } = {}) {
  const matSpec = lithologies[data.material ?? 'sandstone'] ?? lithologies.sandstone;
  const mat =
    material ??
    new THREE.MeshStandardMaterial({
      vertexColors: true,
      roughness: matSpec.roughness,
      metalness: 0.0,
    });
  const geo = createGeoloBufferGeometry(data, THREE);
  const mesh = new THREE.Mesh(geo, mat);
  mesh.name = name ?? data.key ?? data.id ?? 'GeoloJS';
  if (mesh.userData) {
    mesh.userData.ranges = data.ranges;
    mesh.userData.material = data.material;
  }
  return mesh;
}

/**
 * Build periodic Three.js DataTextures (albedo + normalMap) from a GeoloJS
 * gravel fines array or precomputed gravelData() result.
 */
export function createGravelTextureSet(fines, THREE, options = {}) {
  const data = Array.isArray(fines) ? gravelData(fines, options) : fines;
  const makeTex = (buf) => {
    const tex = new THREE.DataTexture(buf, data.resolution, data.resolution, THREE.RGBAFormat);
    tex.wrapS = THREE.RepeatWrapping;
    tex.wrapT = THREE.RepeatWrapping;
    tex.generateMipmaps = true;
    tex.minFilter = THREE.LinearMipmapLinearFilter;
    tex.magFilter = THREE.LinearFilter;
    tex.needsUpdate = true;
    if (tex.userData) tex.userData.metersPerTile = data.tile;
    return tex;
  };
  return {
    map: makeTex(data.albedo),
    normalMap: makeTex(data.normals),
    resolution: data.resolution,
    tile: data.tile,
    rock: data.rock,
  };
}

/**
 * Build tileable Three.js DataTextures for one of the 10 procedural GeoloJS
 * stone surface finishes (gneiss, slate, marble, feldspar, dune, travertine,
 * lava, conglomerate, laterite, varnish).
 */
export function createSurfaceTextureSet(type, THREE, options = {}) {
  const data = surfaceData(type, options);
  const makeTex = (buf) => {
    const tex = new THREE.DataTexture(buf, data.size, data.size, THREE.RGBAFormat);
    tex.wrapS = THREE.RepeatWrapping;
    tex.wrapT = THREE.RepeatWrapping;
    tex.generateMipmaps = true;
    tex.minFilter = THREE.LinearMipmapLinearFilter;
    tex.magFilter = THREE.LinearFilter;
    tex.needsUpdate = true;
    if (tex.userData) tex.userData.metersPerTile = data.tile;
    return tex;
  };
  return {
    map: makeTex(data.albedo),
    normalRoughnessMap: makeTex(data.normalRoughness),
    heightRange: data.heightRange,
    size: data.size,
    tile: data.tile,
    type: data.type,
  };
}

/**
 * Compile a full Lucia geological site (formations, loose stones, slabs,
 * cobbles, and optional bedrock outcrop) and convert every batched cell into a
 * Three.js Mesh attached to a returned Group.
 */
export function createLuciaGeoloSite(options = {}, THREE) {
  if (!THREE || typeof THREE.Group !== 'function') {
    throw new TypeError('Expected a Three.js namespace with Group');
  }
  const site = compile(options);
  const group = new THREE.Group();
  group.name = options.name ?? 'GeoloJsSite';
  const meshes = [];
  for (const cell of site.cells) {
    const mesh = createGeoloMesh(cell, THREE, {
      material: options.materials?.[cell.material],
    });
    group.add(mesh);
    meshes.push(mesh);
  }
  return {
    site,
    group,
    meshes,
    metrics: site.metrics,
    dispose() {
      for (const mesh of meshes) {
        if (mesh.geometry?.dispose) mesh.geometry.dispose();
        if (!options.materials?.[mesh.userData?.material] && mesh.material?.dispose) {
          mesh.material.dispose();
        }
      }
    },
  };
}
