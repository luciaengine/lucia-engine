/**
 * Zero-dependency FeldenEngine ModuleHost adapter for animaJS.
 */

function readSignal(signals, key, fallback) {
  if (!signals) return fallback;
  const val = typeof signals.get === 'function' ? signals.get(key) : signals[key];
  return typeof val === 'number' && Number.isFinite(val) ? val : fallback;
}

export function createWildlifeModule({
  id = 'animajs',
  priority = 10,
  cadence = 1,
  onUpdate,
} = {}) {
  if (typeof id !== 'string' || !id) throw new TypeError('Wildlife module id must be a non-empty string');
  if (typeof priority !== 'number' || !Number.isFinite(priority)) throw new TypeError('priority must be a finite number');
  if (!Number.isInteger(cadence) || cadence < 1) throw new RangeError('cadence must be a positive integer');
  if (onUpdate !== undefined && typeof onUpdate !== 'function') throw new TypeError('onUpdate must be a function');

  const env = {
    time: 0,
    season: 0,
    rainIntensity: 0,
    temperatureC: 15,
    windSpeed: 0,
  };

  let hostCtx = null;
  let disposed = false;

  return {
    id,
    version: '0.7.1',
    priority,
    cadence,

    init(ctx) {
      disposed = false;
      hostCtx = ctx ?? null;
    },

    update(dt, ctx) {
      if (disposed) return;
      const activeCtx = ctx ?? hostCtx;
      const signals = activeCtx?.signals;

      env.time = readSignal(signals, 'time', env.time);
      env.season = readSignal(signals, 'season', env.season);
      env.rainIntensity = readSignal(signals, 'rainIntensity', env.rainIntensity);
      env.temperatureC = readSignal(signals, 'temperatureC', env.temperatureC);
      env.windSpeed = readSignal(signals, 'windSpeed', env.windSpeed);

      onUpdate?.(env, dt, activeCtx);
    },

    dispose() {
      disposed = true;
      hostCtx = null;
    },
  };
}
