/**
 * Physically tuned water appearance presets for Three.js & FeldenEngine.
 */

export const WATER_PRESETS = Object.freeze({
  lagoon: Object.freeze({
    shallowColor: 0x3ad6cc,
    deepColor: 0x0a5d7a,
    clarity: 0.92,
    foamStrength: 0.55,
    causticsStrength: 0.88,
    waterDepth: 3.2,
    shoreFade: 0.42,
    ior: 1.333,
    shaftStrength: 0.72,
  }),
  river: Object.freeze({
    shallowColor: 0x3b8f7a,
    deepColor: 0x13434a,
    clarity: 0.68,
    foamStrength: 0.85,
    causticsStrength: 0.55,
    waterDepth: 2.0,
    shoreFade: 0.28,
    ior: 1.333,
    shaftStrength: 0.38,
  }),
  pond: Object.freeze({
    shallowColor: 0x457554,
    deepColor: 0x162e22,
    clarity: 0.42,
    foamStrength: 0.25,
    causticsStrength: 0.3,
    waterDepth: 1.5,
    shoreFade: 0.25,
    ior: 1.333,
    shaftStrength: 0.2,
  }),
  ocean: Object.freeze({
    shallowColor: 0x1b7fa3,
    deepColor: 0x051f3b,
    clarity: 0.78,
    foamStrength: 0.95,
    causticsStrength: 0.62,
    waterDepth: 8.0,
    shoreFade: 0.55,
    ior: 1.338,
    shaftStrength: 0.6,
  }),
  moor: Object.freeze({
    shallowColor: 0x4a432b,
    deepColor: 0x1a170e,
    clarity: 0.22,
    foamStrength: 0.18,
    causticsStrength: 0.12,
    waterDepth: 1.2,
    shoreFade: 0.2,
    ior: 1.335,
    shaftStrength: 0.1,
  }),
  glacier: Object.freeze({
    shallowColor: 0x6fd2e8,
    deepColor: 0x11496b,
    clarity: 0.86,
    foamStrength: 0.48,
    causticsStrength: 0.75,
    waterDepth: 4.5,
    shoreFade: 0.35,
    ior: 1.331,
    shaftStrength: 0.68,
  }),
})

/**
 * Return a fresh copy of a named water preset.
 * Throws a RangeError if the preset name is unknown.
 *
 * @param {string} name
 */
export function getWaterPreset(name) {
  if (typeof name !== 'string' || !Object.prototype.hasOwnProperty.call(WATER_PRESETS, name)) {
    throw new RangeError(
      `Unknown water preset "${String(name)}". Available presets: ${Object.keys(WATER_PRESETS).join(', ')}`
    )
  }
  return { ...WATER_PRESETS[name] }
}
