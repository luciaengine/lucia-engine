// Lucia Engine Three.js runtime adapter for the vendored WeedsJS package.
// Re-exports verbatim upstream modules and adds unified ground sampling,
// shared wind coupling, and seasonal condition updates.
export {
  arableProfiles,
  biomeProfiles,
  createBiome,
  createCrop,
  createFieldPattern,
  createGrass,
  createGrassWind,
  createHedge,
  createHopYard,
  createMarginProfile,
  createMixedField,
  createObstacleMask,
  createPlantContacts,
  createPlantGeometry,
  createStandGeometry,
  createSurfaceCover,
  createSurfaceField,
  createSurfaceProxy,
  createTallGrass,
  createTrackProfile,
  createUnderstory,
  createVineyard,
  createWallPlant,
  createWildPlant,
  createWildflowers,
  cropProfiles,
  cultivationStyles,
  getBedPlan,
  getHedgePlan,
  getHopPlan,
  getLagoonPlan,
  getPlantData,
  getPlantMap,
  getPlantTemplate,
  getStandData,
  getSurfaceData,
  grassProfiles,
  hedgeProfiles,
  plantCatalog,
  plantSeasons,
  plantTaxa,
  random,
  sampleClimberPath,
  scatterFieldPoisson2D,
  surfaceProfiles,
  tallGrassProfiles,
  understoryProfiles,
  vineyardLayout,
  vineyardProfile,
  wildPlantProfiles,
  windowBoxLayout,
} from '../upstream/field.js';

export { createRowCrops, rowLevels, rowReach } from '../upstream/rows.js';
export {
  buildFieldPlacements,
  cellSeed,
  createWindCoupler,
  inSeason,
  patternFor,
  sampleGustAt,
  seasonName,
  seasonalDrying,
  undergroundEnabled,
  weedsWindSwayGLSL,
  winterFruit,
  winterLeaves,
} from './core.mjs';

import {
  createBiome,
  createCrop,
  createGrass,
  createGrassWind,
  createVineyard,
  createWildflowers,
} from '../upstream/field.js';

/**
 * Unified Lucia vegetation field builder for Three.js exports.
 * Supports grass meadows, row crops, vineyards, wildflowers, and full biomes
 * with shared wind coupling and seasonal condition updates.
 */
export function createLuciaWeedsField({
  scene,
  mode = 'grass',
  style = 'meadow',
  species = 'wheat',
  biome = 'meadow',
  training = 'arch',
  extent = 12,
  distance = 22,
  seed = 713,
  quality = 1,
  groundAt = () => 0,
  surfaceAt,
  windDirection = [0.93, 0.36],
  season = 'peak',
  wetness = 0,
  drought = 0,
  maturity = 0.59,
  growth = 1,
  cultivation = null,
  onWindUpdate,
} = {}) {
  const wind = createGrassWind(windDirection[0], windDirection[1]);
  const common = {
    seed,
    extent,
    distance,
    quality,
    heightAt: groundAt,
    surfaceAt,
    windDirection,
    season,
    wetness,
    drought,
    maturity,
    growth,
  };

  let handle;
  if (mode === 'vineyard') {
    handle = createVineyard({ ...common, training });
  } else if (mode === 'crop') {
    handle = createCrop({ ...common, species, cultivation });
  } else if (mode === 'wildflowers') {
    handle = createWildflowers(common);
  } else if (mode === 'biome') {
    handle = createBiome({ ...common, biome });
  } else {
    handle = createGrass({ ...common, style });
  }

  if (scene && handle?.group) scene.add(handle.group);

  function update(camera, time, dt = 1 / 60, weather = {}, contact = null) {
    const targetX = weather.windX ?? windDirection[0];
    const targetZ = weather.windZ ?? windDirection[1];
    wind.advance(Math.max(0, dt), targetX, targetZ);
    wind.gusts = weather.gusts ?? 1;
    if (
      typeof handle.setConditions === 'function' &&
      (weather.wetness != null || weather.drought != null || weather.maturity != null || weather.season != null)
    ) {
      handle.setConditions({
        wetness: weather.wetness,
        drought: weather.drought,
        maturity: weather.maturity,
        season: weather.season,
      });
    }
    handle.update(camera, time, wind, contact);
    if (typeof onWindUpdate === 'function') onWindUpdate(wind, weather);
    return { wind };
  }

  function dispose() {
    if (typeof handle?.dispose === 'function') handle.dispose();
  }

  return {
    group: handle.group,
    handle,
    wind,
    update,
    dispose,
  };
}
