// Lucia Engine Three.js runtime adapter for the vendored FireyJS package.
// Re-exports verbatim upstream modules and adds a unified Lucia weather/clock
// wrapper for scene exports.
export * from './core.mjs';
export { createFire, fireDebug } from '../upstream/fire.js';
export { createFireArea } from '../upstream/area.js';
export { createChimneySmoke } from '../upstream/chimney.js';
export { createStackPlume, stackKinds } from '../upstream/stack.js';
export { createFireFront } from '../upstream/spread.js';
export { createLava, createAshFlow } from '../upstream/volcanic.js';
export { createFireSound, prepareFireSound } from '../upstream/sound.js';

import { createFire } from '../upstream/fire.js';
import { createFireModule, readFireWeather } from '../upstream/host.js';

/**
 * Create a Lucia-managed FireyJS emitter wired to Lucia's shared clock and
 * optional weather blackboard signals.
 */
export async function createLuciaFireEffect({
  scene,
  renderer,
  id = 'fireyjs',
  preset = 'campfire',
  quality = 'balanced',
  seed = 6138,
  palette,
  intensity = 1,
  smoke,
  sparks = 1,
  wind = [0, 0],
  light = true,
  width,
  height,
  depth,
  pressure,
  ports,
  weather = true,
} = {}) {
  const fire = await createFire({
    renderer,
    preset,
    quality,
    seed,
    palette,
    intensity,
    smoke,
    sparks,
    wind,
    light,
    width,
    height,
    depth,
    pressure,
    ports,
  });
  const mod = createFireModule({
    effect: fire,
    scene,
    id,
    kind: 'fire',
    weather,
  });
  if (scene) mod.init({ scene });

  function update(elapsedSeconds, signals) {
    const resolved = signals ? { ...readFireWeather(signals), time: elapsedSeconds } : { time: elapsedSeconds };
    return mod.update(resolved);
  }

  function dispose() {
    mod.dispose();
  }

  return { fire, module: mod, object: fire.object, update, dispose };
}
