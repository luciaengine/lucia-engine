// Colours that change along the wood: a darker or rougher looking foot, and
// patches of another colour. They are vertex colours, so every export has them.
import { noiseSource } from './noise.js'

export const barkColourLimits = {
  footHeight: [0.02, 1],
  patches: [0, 1],
  patchSize: [0.2, 3],
  patchLength: [1, 8],
}
const colours = ['foot', 'patch']
export function barkColours(input) {
  if (!input || typeof input !== 'object' || Array.isArray(input))
    throw TypeError('Invalid bark colours')
  const settings = { footHeight: 0.18, patches: 0.35, patchSize: 1, patchLength: 2.4 }
  for (const [key, v] of Object.entries(input)) {
    if (v === undefined || (v === null && colours.includes(key))) continue
    if (Object.hasOwn(barkColourLimits, key) && Number.isFinite(v)) {
      const [lo, hi] = barkColourLimits[key]
      settings[key] = Math.min(hi, Math.max(lo, v))
    } else if (colours.includes(key) && typeof v === 'string' && /^#[0-9a-f]{6}$/i.test(v))
      settings[key] = v
    else throw RangeError('Invalid bark colour ' + key)
  }
  return settings
}

const smooth = (a, b, x) => {
  const t = Math.min(1, Math.max(0, (x - a) / (b - a)))
  return t * t * (3 - 2 * t)
}
// Returns a function that shifts a vertex colour from the base bark colour. It
// takes the place in the tree, and the same place seen along its own limb.
export function barkPainter(settings, base, seed, height) {
  const linear = (hex) =>
    [1, 3, 5].map((i) => {
      const v = parseInt(hex.slice(i, i + 2), 16) / 255
      return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4
    })
  const own = linear(base)
  const shift = (hex) => hex && linear(hex).map((v, k) => Math.min(5, v / Math.max(0.02, own[k])))
  const foot = shift(settings.foot),
    patch = settings.patches > 0 && shift(settings.patch)
  if (!foot && !patch) return
  const cloud = noiseSource(seed + 71)
  const top = settings.footHeight * height
  // Shedding bark leaves patches that are longer than wide.
  const wide = 3.1 / (settings.patchSize * Math.max(0.35, height / 14)),
    size = 64
  const field = (x, y, z) =>
    cloud.noise(
      (x * wide + 0.5 * z * wide) / size,
      ((y * wide) / settings.patchLength + 0.61 * z * wide) / size,
      size,
      size,
    )
  const level = 0.74 - 0.48 * settings.patches
  return (colour, { x, y, z }, limb = [x, y, z]) => {
    const mix = (to, t) => {
      colour.r *= 1 + (to[0] - 1) * t
      colour.g *= 1 + (to[1] - 1) * t
      colour.b *= 1 + (to[2] - 1) * t
    }
    let low = 0
    if (foot) {
      const edge = 1 + 0.75 * (field(x * 1.7 + 9, y * 0.6, z * 1.7) - 0.5)
      low = 1 - smooth(top * 0.55 * edge, top * 1.1 * edge, y)
      mix(foot, low)
    }
    if (patch) mix(patch, (1 - low) * smooth(level - 0.045, level + 0.045, field(...limb)))
  }
}
