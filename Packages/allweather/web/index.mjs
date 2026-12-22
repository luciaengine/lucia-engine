// Lucia Engine Three.js runtime adapter for the vendored AllWeatherJS package.
// Re-exports verbatim upstream modules and adds automatic groundAt/roofAt mesh
// samplers, shared wind coupling, and optional wet-surface material patching.
import { createPrecipitation } from '../upstream/precipitation.js';
import {
  buildSurfaceSamplersFromMeshes,
  createLeafRunoff,
  createPrecipitationField,
  rainSkinGLSL,
} from './core.mjs';

export {
  buildSurfaceSamplersFromMeshes,
  createLeafRunoff,
  createPrecipitation,
  createPrecipitationField,
  rainSkinGLSL,
};

/**
 * Patch a Three.js MeshStandardMaterial / MeshPhysicalMaterial with AllWeatherJS
 * awRainSkin wet-film and microdroplet shading. Returns an update callback for
 * per-frame uniforms.
 */
export function applyRainSkinToMaterial(material, initial = {}) {
  const uniforms = {
    uAwWetness: { value: initial.wetness ?? 0 },
    uAwSunDir: { value: initial.sunDir ?? [0.4, 0.85, 0.3] },
    uAwSunColor: { value: initial.sunColor ?? [1.0, 0.96, 0.9] },
    uAwSkyColor: { value: initial.skyColor ?? [0.35, 0.45, 0.58] },
  };
  material.customProgramCacheKey = () => 'lucia-allweather-rain-skin-v1';
  const prevCompile = material.onBeforeCompile;
  material.onBeforeCompile = (shader, renderer) => {
    if (typeof prevCompile === 'function') prevCompile(shader, renderer);
    Object.assign(shader.uniforms, uniforms);
    shader.vertexShader = shader.vertexShader
      .replace('#include <common>', '#include <common>\nvarying vec3 vAwWorldPos;\nvarying vec3 vAwWorldNormal;')
      .replace(
        '#include <worldpos_vertex>',
        `#include <worldpos_vertex>
         vAwWorldPos = (modelMatrix * vec4(transformed, 1.0)).xyz;
         vAwWorldNormal = normalize(mat3(modelMatrix) * objectNormal);`,
      );
    shader.fragmentShader = shader.fragmentShader
      .replace(
        '#include <common>',
        `#include <common>
uniform float uAwWetness;
uniform vec3 uAwSunDir;
uniform vec3 uAwSunColor;
uniform vec3 uAwSkyColor;
varying vec3 vAwWorldPos;
varying vec3 vAwWorldNormal;
${rainSkinGLSL}`,
      )
      .replace(
        '#include <opaque_fragment>',
        `{
  vec3 awN = normalize(vAwWorldNormal);
  vec3 awAbsN = abs(awN);
  vec2 awChart = awAbsN.y >= max(awAbsN.x, awAbsN.z)
    ? vAwWorldPos.xz
    : (awAbsN.x >= awAbsN.z ? vAwWorldPos.zy : vAwWorldPos.xy);
  vec3 awView = normalize(cameraPosition - vAwWorldPos);
  float awFacing = smoothstep(-0.35, 0.15, awN.y);
  outgoingLight = awRainSkin(
    outgoingLight, vAwWorldPos, awChart, awN, awView, vec3(0.0, 1.0, 0.0),
    normalize(uAwSunDir), uAwSunColor, uAwSkyColor, uAwWetness * awFacing
  );
}
#include <opaque_fragment>`,
      );
  };
  material.needsUpdate = true;
  return {
    uniforms,
    setWeather({ wetness, sunDir, sunColor, skyColor } = {}) {
      if (Number.isFinite(wetness)) uniforms.uAwWetness.value = Math.max(0, Math.min(1, wetness));
      if (sunDir) uniforms.uAwSunDir.value = sunDir;
      if (sunColor) uniforms.uAwSunColor.value = sunColor;
      if (skyColor) uniforms.uAwSkyColor.value = skyColor;
    },
  };
}

/**
 * Unified Lucia rain system for Three.js exports. Wires groundAt(x, z),
 * roofAt(x, z), falling rain with ground splash rings/jets, optional surface
 * runoff drips, wet-surface materials, and a shared wind vector for clouds
 * and foliage.
 */
export function createLuciaAllWeather({
  scene,
  groundAt,
  roofAt,
  meshes,
  defaultGroundY = 0,
  leaves,
  quality = 'medium',
  seed = 1,
  exposure = 0.015,
  ringAt,
  volume,
  rainDensity,
  snowDensity,
  dropDiameters,
  wetMaterials = [],
  onWindUpdate,
} = {}) {
  const auto = meshes ? buildSurfaceSamplersFromMeshes(meshes, { defaultGroundY }) : null;
  const resolveGround = groundAt ?? auto?.groundAt ?? (() => defaultGroundY);
  const resolveRoof = roofAt ?? auto?.roofAt;

  const runoff = Array.isArray(leaves) && leaves.length > 0
    ? createLeafRunoff({ leaves, seed: seed ^ 0x25, groundAt: resolveGround })
    : null;

  const precipitation = createPrecipitation({
    scene,
    quality,
    seed,
    groundAt: resolveGround,
    roofAt: resolveRoof,
    volume,
    exposure,
    ringAt,
    receiver: runoff ?? undefined,
    rainDensity,
    snowDensity,
    dropDiameters,
  });

  const skinHandles = wetMaterials.map((mat) => applyRainSkinToMaterial(mat));

  function update(camera, weather = {}, dt = 1 / 60, optics) {
    const sharedWind = {
      windX: weather.windX ?? 0,
      windZ: weather.windZ ?? 0,
      wind: weather.wind ?? Math.hypot(weather.windX ?? 0, weather.windZ ?? 0) / 8,
    };
    const state = { ...weather, ...sharedWind };
    if (runoff) runoff.update(state, dt);
    const precipStats = precipitation.update(camera, state, dt, optics);
    const wetness = state.wetness ?? state.rain ?? 0;
    for (const handle of skinHandles) {
      handle.setWeather({
        wetness,
        sunDir: state.sunDir,
        sunColor: state.sunColor,
        skyColor: state.skyColor,
      });
    }
    if (typeof onWindUpdate === 'function') onWindUpdate(sharedWind, state);
    return { precipitation: precipStats, runoff: runoff?.stats ?? null, wind: sharedWind };
  }

  function dispose() {
    precipitation.dispose();
  }

  return { precipitation, runoff, group: precipitation.group, update, dispose };
}
