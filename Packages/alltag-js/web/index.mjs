// Lucia Engine Three.js runtime adapter for the vendored AlltagJS package.
// Re-exports the Three-free plan, placement, and simulation layers immediately,
// and lazily loads the Three.js geometry/material/graphics builders so hosts
// without Three.js (such as Node unit tests) can still import this adapter.

export {
  availableKinds,
  checkPlan,
  collectionOf,
  describeObject,
  familyOf,
  kinds,
  planObject,
  readState,
  toMatrix,
  waterPlane,
  weinstrasse,
} from '../upstream/src/plan.js';
export { catalogue, families, isTool } from '../upstream/src/catalog.js';
export { movePlacement, placeSet } from '../upstream/src/placement.js';
export { effectsBetween, fitBicycle, stack } from '../upstream/src/use.js';
export { fromKonstrukt } from '../upstream/src/konstrukt.js';

/**
 * Dynamically import the upstream Three.js material bank factory.
 */
export async function loadMaterialsModule() {
  return import('../upstream/src/materials.js');
}

/**
 * Dynamically import the upstream Three.js sign/label graphics factory.
 */
export async function loadSignsModule() {
  return import('../upstream/src/signs.js');
}

/**
 * Dynamically import the lazy per-collection / per-family Three.js builder.
 */
export async function loadLazyBuilders() {
  return import('../upstream/src/lazy.js');
}

/**
 * Create a Lucia-managed AlltagJS prop set placed against a site survey.
 * Automatically couples material wetness to shared weather updates and disposes
 * all owned handles, palettes, and graphic banks cleanly on teardown.
 */
export async function createLuciaAlltagScene({
  scene,
  site,
  items,
  group = 'auto',
  seed = 1981,
  density = 1,
  lod = 'mid',
  wetness = 0,
  textureSize = 256,
  preserve = [],
  style,
  wear,
  labels,
  onEffects,
} = {}) {
  const { placeSet } = await import('../upstream/src/placement.js');
  const { loadObject } = await import('../upstream/src/lazy.js');
  const { createMaterials } = await import('../upstream/src/materials.js');
  const { createGraphics } = await import('../upstream/src/signs.js');

  const materials = createMaterials({ size: textureSize, wetness });
  const graphics = labels ? createGraphics({ labels }) : undefined;
  const result = placeSet(site, { items, group, seed, density, preserve, style, wear });

  const handles = new Map();
  const previousStates = new Map();

  for (const row of result.placed) {
    const model = await loadObject(row.plan, { lod, materials, graphics });
    model.group.matrixAutoUpdate = false;
    model.group.matrix.fromArray(row.matrix);
    model.group.matrixWorldNeedsUpdate = true;
    if (scene && typeof scene.add === 'function') {
      scene.add(model.group);
    }
    handles.set(row.id, { row, model });
    previousStates.set(row.id, model.state);
  }

  function setObjectState(id, patch, { wetness: nextWetness, snow = 0, dirt = 0 } = {}) {
    const entry = handles.get(id);
    if (!entry) return null;
    const prev = previousStates.get(id);
    entry.model.setState(patch);
    const curr = entry.model.state;
    previousStates.set(id, curr);
    const fx = effectsBetween(entry.row.plan, prev, curr, {
      frame: entry.row.local,
      wetness: nextWetness ?? materials.wetness,
      snow,
      dirt,
    });
    if (typeof onEffects === 'function' && (fx.events.length > 0 || fx.patches.length > 0)) {
      onEffects(id, fx);
    }
    return fx;
  }

  function setWeather({ wetness: nextWetness } = {}) {
    if (Number.isFinite(nextWetness)) {
      materials.setWetness(Math.max(0, Math.min(1, nextWetness)));
    }
  }

  function dispose() {
    for (const { model } of handles.values()) {
      model.dispose();
    }
    handles.clear();
    previousStates.clear();
    if (graphics && typeof graphics.dispose === 'function') {
      graphics.dispose();
    }
    materials.dispose();
  }

  return {
    placed: result.placed,
    rejected: result.rejected,
    handles,
    materials,
    graphics,
    setObjectState,
    setWeather,
    dispose,
  };
}
