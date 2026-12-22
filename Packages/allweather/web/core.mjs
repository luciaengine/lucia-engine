// Dependency-free helpers and verbatim upstream re-exports for AllWeatherJS.
import { createPrecipitationField } from '../upstream/precipitation-core.js';
import { createLeafRunoff } from '../upstream/runoff.js';
import { rainSkinGLSL } from '../upstream/rain-skin.js';

export { createPrecipitationField, createLeafRunoff, rainSkinGLSL };

/**
 * Build groundAt(x, z) and roofAt(x, z) height samplers from scene meshes
 * (or axis-aligned bounding boxes). Objects marked userData.isRoof or above
 * defaultGroundY + roofThreshold act as roof occluders.
 */
export function buildSurfaceSamplersFromMeshes(meshes = [], options = {}) {
  const defaultGroundY = Number.isFinite(options.defaultGroundY) ? options.defaultGroundY : 0;
  const roofThreshold = Number.isFinite(options.roofThreshold) ? options.roofThreshold : 0.35;
  const entries = [];

  for (const item of meshes) {
    if (!item) continue;
    let minX, maxX, minY, maxY, minZ, maxZ;
    if (item.box) {
      ({ x: minX, z: minZ, y: minY } = item.box.min);
      ({ x: maxX, z: maxZ, y: maxY } = item.box.max);
    } else if (item.min && item.max) {
      [minX, minY, minZ] = Array.isArray(item.min) ? item.min : [item.min.x, item.min.y, item.min.z];
      [maxX, maxY, maxZ] = Array.isArray(item.max) ? item.max : [item.max.x, item.max.y, item.max.z];
    } else if (item.geometry?.boundingBox || typeof item.geometry?.computeBoundingBox === 'function') {
      if (!item.geometry.boundingBox) item.geometry.computeBoundingBox();
      const bb = item.geometry.boundingBox.clone();
      if (item.matrixWorld) bb.applyMatrix4(item.matrixWorld);
      minX = bb.min.x; minY = bb.min.y; minZ = bb.min.z;
      maxX = bb.max.x; maxY = bb.max.y; maxZ = bb.max.z;
    } else {
      continue;
    }
    const isRoof = Boolean(item.isRoof ?? item.userData?.isRoof ?? (maxY > defaultGroundY + roofThreshold));
    entries.push({ minX, maxX, minY, maxY, minZ, maxZ, isRoof });
  }

  function groundAt(x, z) {
    let best = defaultGroundY;
    for (const e of entries) {
      if (e.isRoof) continue;
      if (x >= e.minX && x <= e.maxX && z >= e.minZ && z <= e.maxZ && e.maxY > best) {
        best = e.maxY;
      }
    }
    return best;
  }

  function roofAt(x, z) {
    let best = null;
    for (const e of entries) {
      if (!e.isRoof) continue;
      if (x >= e.minX && x <= e.maxX && z >= e.minZ && z <= e.maxZ) {
        if (best === null || e.maxY > best) best = e.maxY;
      }
    }
    return best;
  }

  return { groundAt, roofAt };
}
