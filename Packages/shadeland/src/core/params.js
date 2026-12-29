// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { clamp } from './math.js';

// Every tunable the user can change. The panel builds its sliders from this table.
export const SCHEMA = {
  tide: { group: 'Water', label: 'Tide', value: 0, min: -1.2, max: 2, step: 0.01 },
  waveSize: { group: 'Water', label: 'Wave size', value: 1, min: 0, max: 2.2, step: 0.01 },
  wavePeriod: { group: 'Water', label: 'Wave period', value: 5.4, min: 3, max: 11, step: 0.1 },
  breakers: { group: 'Water', label: 'Breakers', value: 1, min: 0, max: 2, step: 0.01 },
  foam: { group: 'Water', label: 'Foam', value: 1, min: 0, max: 2, step: 0.01 },
  caustics: { group: 'Water', label: 'Caustics', value: 1, min: 0, max: 2, step: 0.01 },
  clarity: { group: 'Water', label: 'Clarity', value: 1, min: 0.3, max: 2.5, step: 0.01 },
  sunAzimuth: { group: 'Light', label: 'Sun direction', value: 312, min: 0, max: 360, step: 1 },
  sunElevation: { group: 'Light', label: 'Sun height', value: 54, min: 12, max: 88, step: 1 },
  clouds: { group: 'Light', label: 'Clouds', value: 1, min: 0, max: 2, step: 0.01 },
  wind: { group: 'Light', label: 'Wind', value: 1, min: 0, max: 2.5, step: 0.01 },
  ink: { group: 'Paint', label: 'Ink lines', value: 1, min: 0, max: 2, step: 0.01 },
  wash: { group: 'Paint', label: 'Brush wash', value: 1, min: 0, max: 2, step: 0.01 },
  grain: { group: 'Paint', label: 'Paper grain', value: 1, min: 0, max: 2, step: 0.01 },
  resolution: { group: 'Paint', label: 'Resolution', value: 1, min: 0.5, max: 2, step: 0.05 },
  wild: { group: 'World', label: 'Wild growth', value: 0.5, min: 0, max: 1, step: 0.05 }, // how readily plants settle on newly made land
};

/** Plain numbers by key, plus `on(fn)` for change notifications. */
export function createParams(overrides = {}) {
  const values = Object.fromEntries(Object.entries(SCHEMA).map(([k, s]) => [k, s.value]));
  const listeners = new Set();
  const params = {
    ...values,
    set(key, value) {
      if (params[key] === value) return;
      params[key] = value;
      listeners.forEach((fn) => fn(key, value));
    },
    on(fn) {
      listeners.add(fn);
      return () => listeners.delete(fn);
    },
  };
  for (const [k, s] of Object.entries(SCHEMA)) {
    const v = parseFloat(overrides[k]);
    if (Number.isFinite(v)) params[k] = clamp(v, s.min, s.max);
  }
  return params;
}
