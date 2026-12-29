// Lucia Engine Three.js runtime adapter for the vendored KonstruktJS package.
// Re-exports verbatim upstream modules and adds createLuciaKonstrukt() for
// wiring terrain heightAt/waterAt callbacks, shared finishes, and disposal.
export {
  buildStructure,
  kinds,
  createFinishes,
  createTerrainMesh,
  createWalkSurface,
  createWetness,
  createCoverRig,
  createRainBarrelRig,
  createAssemblyRig,
  createGateRig,
  createMotionRig,
  planFenceSection,
  buildWireRun,
  planWireRun,
  axisLimits,
  roadOnBridge,
  createRadialSite,
  createDrainCut,
  drainAlongRoad,
  createBasinWater,
  createRillWater,
  createSnapIndex,
  prepareStructure,
  describePlacement,
  spanBetween,
  approachTo,
} from '../upstream/index.js';

export {
  KONSTRUKT_UPSTREAM_COMMIT,
  KONSTRUKT_UPSTREAM_VERSION,
  STRUCTURE_CATALOG,
  STRUCTURE_FAMILIES,
  STRUCTURE_KINDS,
  getStructurePreset,
  listStructuresByFamily,
  solveTerrainFit,
} from './catalog.mjs';

import { buildStructure, createFinishes } from '../upstream/index.js';
import { getStructurePreset } from './catalog.mjs';

/**
 * Create a Lucia-managed KonstruktJS structure builder sharing one finish library.
 * Accepts terrain `{ heightAt, waterAt, meshes, ceiling }` or a plain `heightAt(x, z)` callback.
 */
export function createLuciaKonstrukt({ scene = null, terrain = undefined, finishOptions = undefined } = {}) {
  const finishes = createFinishes(finishOptions);
  const owned = new Set();

  function add(kind, points, options = {}) {
    const preset = getStructurePreset(kind);
    const mergedPoints = Array.isArray(points) && points.length >= 2
      ? points
      : [
          { x: -(preset?.defaultLength ?? 4) * 0.5, z: 0 },
          { x: (preset?.defaultLength ?? 4) * 0.5, z: 0 },
        ];
    const model = buildStructure(kind, mergedPoints, options, terrain);
    finishes.apply(model.group);
    if (scene && typeof scene.add === 'function') {
      scene.add(model.group);
    }
    owned.add(model);
    return model;
  }

  function remove(model) {
    if (!model || !owned.has(model)) return;
    owned.delete(model);
    model.dispose();
  }

  function dispose() {
    for (const model of owned) {
      model.dispose();
    }
    owned.clear();
    finishes.dispose();
  }

  return { add, remove, dispose, finishes, count: () => owned.size };
}
