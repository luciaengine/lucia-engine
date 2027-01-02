// Lucia Engine Three.js runtime adapter for the vendored animaJS package.
// Re-exports verbatim upstream modules and adds a convenience lifecycle wrapper
// supporting GLB packs (when hosted) and zero-asset procedural geometry fallback.
export {
  animalLibrary,
  disposeAnimalLibrary,
  insectLibrary,
  disposeInsectLibrary,
  makeAnimalView,
  makeInsectView,
  makeAnimalGroup,
  makeFishSchool,
  makeInsectGroup,
  makeAnimalMotion,
  makeFieldInsect,
  makeFrame,
  makeSurface,
  makeDragonfly,
  makeBumblebee,
  makeGroundBeetle,
  makeDamselfly,
  makeCaddisfly,
  makeHoverfly,
  makeHawkMoth,
  makeWhirligig,
} from '../upstream/index.js';

export {
  animalPacks,
  animalPackFiles,
  animalSpecies,
  birdKeys,
  farmAnimalKeys,
  regionalAnimalKeys,
  insectPacks,
  insectSpecies,
  centralEuropeanKeys,
  packFiles,
  biomes,
  habitatRules,
  animalActivity,
  selectAnimals,
  createWildlifeModule,
  listAnimaSpecies,
  getAnimaSpecies,
  filterSpeciesForBiome,
  getAnimaArchetype,
  evaluateAnimaPhasePose,
} from './core.mjs';

import {
  getAnimaArchetype,
  getAnimaSpecies,
  evaluateAnimaPhasePose,
} from './core.mjs';

/**
 * Unified Lucia animaJS creature controller for Three.js exports.
 * Drives an upstream animaJS group when a GLTF model is supplied, or updates a
 * lightweight procedural articulated rig transform callback when running without GLB assets.
 */
export function createLuciaAnima({
  speciesKey = 'robin',
  animationSpeed = 1.0,
  wingbeatScale = 1.0,
  strideAmplitude = 1.0,
  wingSpread = 1.0,
  tailSway = 1.0,
  gaitDuty = 0.62,
  activity,
  onPose,
} = {}) {
  const species = getAnimaSpecies(speciesKey);
  if (!species) throw new RangeError(`Unknown animaJS species: ${speciesKey}`);
  const archetype = getAnimaArchetype(speciesKey);
  let elapsed = 0;

  function update(dt = 1 / 60, overrides = {}) {
    if (Number.isFinite(dt) && dt > 0) elapsed += dt;
    const pose = evaluateAnimaPhasePose(speciesKey, elapsed, {
      animationSpeed: overrides.animationSpeed ?? animationSpeed,
      wingbeatScale: overrides.wingbeatScale ?? wingbeatScale,
      strideAmplitude: overrides.strideAmplitude ?? strideAmplitude,
      wingSpread: overrides.wingSpread ?? wingSpread,
      tailSway: overrides.tailSway ?? tailSway,
      gaitDuty: overrides.gaitDuty ?? gaitDuty,
      activity: overrides.activity ?? activity ?? species.activity,
    });
    if (typeof onPose === 'function') onPose(pose, species, archetype);
    return pose;
  }

  function reset(seconds = 0) {
    elapsed = Number.isFinite(seconds) ? seconds : 0;
  }

  return { species, archetype, update, reset };
}
