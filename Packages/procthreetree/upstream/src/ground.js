import * as T from 'three'
import { random } from './rules.js'

// Dimensions are metres. Density counts candidate tufts per square metre.
// prettier-ignore
export const grassPresets={
  meadow:{name:'Spring meadow',soil:'loam',density:124,height:.235,width:.013,bend:.53,patchiness:.46,dryness:.18,green:'#619438',tips:'#bacc61'},
  lawn:{name:'Mown lawn',soil:'loam',density:250,height:.082,width:.008,bend:.17,patchiness:.06,dryness:.03,green:'#478737',tips:'#91c454'},
  pasture:{name:'Dry pasture',soil:'clay',density:84,height:.36,width:.012,bend:.64,patchiness:.66,dryness:.79,green:'#847735',tips:'#ddbd68'},
  tussock:{name:'Coastal tussock',soil:'sand',density:44,height:.54,width:.017,bend:.88,patchiness:.78,dryness:.4,green:'#858545',tips:'#d9cb85'},
  prairie:{name:'Tall prairie',soil:'loam',density:92,height:.63,width:.014,bend:.48,patchiness:.4,dryness:.42,green:'#7e8e3f',tips:'#dec264'},
  sedge:{name:'Wetland sedge',soil:'mud',density:69,height:.44,width:.021,bend:.3,patchiness:.62,dryness:.07,green:'#3f793b',tips:'#8fbc4b'},
  woodland:{name:'Forest floor',soil:'litter',density:64,height:.21,width:.014,bend:.65,patchiness:.82,dryness:.36,green:'#527932',tips:'#b4ba50'},
  alpine:{name:'Alpine heath',soil:'gravel',density:86,height:.14,width:.009,bend:.49,patchiness:.72,dryness:.28,green:'#54704a',tips:'#adc172'},
  dirt:{name:'Bare dirt',soil:'loam',density:0,height:.18,width:.012,bend:.45,patchiness:.55,dryness:.35,green:'#75813f',tips:'#acbb69'},
}
// Base soil albedo and perceptual roughness.
export const soils = {
  loam: ['Rich dirt', 117, 81, 55, 0.87],
  sand: ['Dune sand', 204, 171, 122, 0.91],
  clay: ['Cracked clay', 168, 95, 60, 0.84],
  gravel: ['Stony ground', 134, 122, 105, 0.88],
  litter: ['Leaf litter', 90, 65, 42, 0.93],
  mud: ['Wet mud', 81, 59, 44, 0.47],
}
export const groundRanges = {
  seed: [0, 999999, 1],
  size: [1, 8, 1],
  density: [0, 300, 1],
  height: [0.035, 1.2, 0.005],
  width: [0.003, 0.04, 0.001],
  bend: [0, 1, 0.01],
  patchiness: [0, 1, 0.01],
  dryness: [0, 1, 0.01],
  variation: [0, 1, 0.01],
  wind: [0, 2, 0.01],
}
export const groundControls = {
  preset: { type: 'string', enum: Object.keys(grassPresets) },
  soil: { type: 'string', enum: Object.keys(soils) },
  quality: { type: 'string', enum: ['mobile', 'balanced', 'high'] },
  ...Object.fromEntries(
    Object.entries(groundRanges).map(([key, [minimum, maximum, step]]) => [
      key,
      { type: step === 1 ? 'integer' : 'number', minimum, maximum },
    ]),
  ),
  green: { type: 'string', pattern: '^#[0-9a-fA-F]{6}$' },
  tips: { type: 'string', pattern: '^#[0-9a-fA-F]{6}$' },
}
export function groundSettings(input = {}) {
  if (!input || typeof input !== 'object' || Array.isArray(input))
    throw TypeError('Invalid ground settings')
  const preset = input.preset ?? 'meadow'
  if (!Object.hasOwn(grassPresets, preset)) throw RangeError('Unknown grass preset')
  const { name, ...defaults } = grassPresets[preset]
  const out = {
    preset,
    seed: 734,
    size: 4,
    quality: 'balanced',
    variation: 0.68,
    wind: 0.52,
    ...defaults,
  }
  for (const [key, v] of Object.entries(input)) {
    if (!Object.hasOwn(groundControls, key)) throw RangeError('Unknown grass parameter ' + key)
    const rule = groundControls[key]
    if (
      (rule.type === 'string' ? typeof v !== 'string' : !Number.isFinite(v)) ||
      (rule.type === 'integer' && !Number.isInteger(v)) ||
      v < rule.minimum ||
      v > rule.maximum ||
      (rule.enum && !rule.enum.includes(v)) ||
      (rule.pattern && !new RegExp(rule.pattern).test(v))
    )
      throw RangeError('Invalid grass ' + key)
    out[key] = v
  }
  return out
}

const clamp = (x) => Math.max(0, Math.min(x, 1))
const smooth = (x) => x * x * (3 - 2 * x)
const mix = (a, b, t) => a + (b - a) * t
const wrap = (i, n) => ((i % n) + n) % n
function hash(x, y, seed) {
  let h = Math.imul(x, 374761393) ^ Math.imul(y, 668265263) ^ Math.imul(seed, 1274126177)
  h = Math.imul(h ^ (h >>> 13), 1274126177)
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296
}
function noise(u, v, n, seed) {
  const x = u * n,
    y = v * n,
    i = Math.floor(x),
    j = Math.floor(y)
  const a = wrap(i, n),
    b = wrap(j, n),
    c = (a + 1) % n,
    d = (b + 1) % n
  const t = smooth(x - i)
  return mix(
    mix(hash(a, b, seed), hash(c, b, seed), t),
    mix(hash(a, d, seed), hash(c, d, seed), t),
    smooth(y - j),
  )
}
// Shared continuous field for the texture, the grass roots and distant cover.
// Indexing the lattice modulo its period keeps both value and slope continuous.
export function groundSample(p, u, v, out = {}) {
  const n = Math.max(2, p.size),
    s = p.seed
  const moisture =
    0.62 * noise(u, v, n, s) + 0.26 * noise(u, v, 3 * n, s + 31) + 0.12 * noise(u, v, 11 * n, s + 47)
  out.cover = p.density ? smooth(clamp((moisture - 0.7 * p.patchiness + 0.23) * 4.2)) : 0
  out.dry = clamp(
    p.dryness + p.variation * ((0.49 - moisture) * 1.07 + 0.41 * (noise(u, v, n + 1, s + 4) - 0.5)),
  )
  out.vigor = clamp((moisture - 0.19) * 1.56)
  return out
}
function tex(bytes, n, srgb = false) {
  const t = new T.DataTexture(bytes, n, n)
  t.wrapS = t.wrapT = T.RepeatWrapping
  t.minFilter = T.LinearMipmapLinearFilter
  t.magFilter = T.LinearFilter
  t.generateMipmaps = true
  if (srgb) t.colorSpace = T.SRGBColorSpace
  t.needsUpdate = true
  return t
}

// Cellular distances create embedded stones and fissures in dry clay.
function cells(u, v, n, seed, result) {
  const x = u * n,
    y = v * n,
    i = Math.floor(x),
    j = Math.floor(y)
  let a = 8,
    b = 8,
    tone = 0
  for (let dy = -1; dy <= 1; dy++)
    for (let dx = -1; dx <= 1; dx++) {
      const ix = wrap(i + dx, n),
        iy = wrap(j + dy, n)
      const tx = x - i - dx - 0.09 - 0.82 * hash(ix, iy, seed)
      const ty = y - j - dy - 0.09 - 0.82 * hash(ix, iy, seed + 2)
      const d = tx * tx + ty * ty
      if (d < a) {
        b = a
        a = d
        tone = hash(ix, iy, seed + 7)
      } else if (d < b) b = d
    }
  result.r = Math.sqrt(a)
  result.gap = Math.sqrt(b) - result.r
  result.tone = tone
}
export function generateGroundMaps(input = {}, n = 256) {
  const p = groundSettings(input)
  if (![64, 128, 256, 512, 1024].includes(n)) throw RangeError('Unsupported ground resolution')
  const albedo = new Uint8ClampedArray(n * n * 4),
    orm = new Uint8ClampedArray(n * n * 4)
  const normal = new Uint8ClampedArray(n * n * 4),
    mask = new Uint8ClampedArray(n * n * 4)
  const [, r, g, b, rough] = soils[p.soil]
  const clay = p.soil === 'clay',
    gravel = p.soil === 'gravel',
    sand = p.soil === 'sand',
    mud = p.soil === 'mud',
    litter = p.soil === 'litter'
  const s = p.seed,
    c = {},
    a = {},
    green = new T.Color(p.green).convertLinearToSRGB().multiplyScalar(255)
  const count = p.size * (clay ? 4 : gravel ? 19 : 11)
  const strength = clamp(p.density / 92)
  for (let y = 0; y < n; y++)
    for (let x = 0; x < n; x++) {
      const u = (x + 0.5) / n,
        v = (y + 0.5) / n,
        i = (y * n + x) * 4
      groundSample(p, u, v, a)
      const base = noise(u, v, p.size * 3, s + 1) - 0.5
      const grit = noise(u, v, p.size * 27, s + 11) - 0.5
      const fleck = hash(x, y, s + 9) - 0.5
      const middle = noise(u, v, p.size * 9, s + 8) - 0.5
      cells(u + (grit * 0.05) / count, v + (middle * 0.12) / count, count, s + 17, c)
      const crack = clay ? 1 - smooth(clamp(c.gap * 14)) : 0
      const pebble =
        !sand && !mud && !clay && (gravel || c.tone > 0.69)
          ? smooth(clamp(1 - c.r / (gravel ? 0.29 + 0.25 * c.tone : 0.16)))
          : 0
      const ripple = sand ? Math.sin(6.283185 * (u * 9 * p.size + base + middle * 0.22)) * 0.048 : 0
      const soil =
        1 +
        base * 0.37 +
        middle * 0.23 +
        grit * 0.29 +
        fleck * (sand ? 0.16 : 0.28) +
        ripple -
        0.54 * crack +
        (clay ? 0.22 * (c.tone - 0.5) : 0)
      const lift = pebble * (0.2 + 0.74 * c.tone)
      const cover = a.cover * strength * clamp(0.79 + grit * 0.45 + fleck * 0.26)
      const tint = 0.71 + 0.31 * base + 0.33 * grit + 0.32 * fleck
      albedo[i] = mix(r * soil + lift * 86, mix(green.r, 184, a.dry) * tint, cover)
      albedo[i + 1] = mix(g * soil + lift * 89, mix(green.g, 147, a.dry) * tint, cover)
      albedo[i + 2] = mix(b * soil + lift * 92, mix(green.b, 73, a.dry) * tint, cover)
      albedo[i + 3] = 255
      const h =
        0.43 +
        base * 0.19 +
        middle * 0.14 +
        grit * 0.22 +
        fleck * (sand ? 0.045 : 0.122) +
        ripple -
        0.275 * crack +
        lift * 0.46 +
        0.135 * cover
      orm[i] = 222 + grit * 26 + fleck * 19 - 92 * crack + lift * 30
      orm[i + 1] =
        255 * clamp(mix(rough, 0.89, cover) + 0.1 * grit - 0.13 * lift + (mud ? 0.28 * base : 0))
      orm[i + 3] = 255 * h
      mask[i] = a.cover * 255
      mask[i + 1] = a.dry * 255
      mask[i + 2] = a.vigor * 255
      mask[i + 3] = 255
    }
  // Flattened straw, leaf fragments and short grass blended into the far field.
  // Wrap every stroke, including fragments overlapping the corners.
  const rand = random(s + 438)
  const strokes = Math.round((litter ? 128 : 0) * p.size * p.size + strength * n * n * 0.14)
  for (let k = 0; k < strokes; k++) {
    const x = rand() * n,
      y = rand() * n,
      angle = rand() * Math.PI * 2
    const dead = litter && k < 128 * p.size * p.size
    const l = (((dead ? 0.1 : 0.054) * n) / p.size) * (0.45 + rand())
    const at = 4 * (Math.floor(y) * n + Math.floor(x))
    if (!dead && mask[at] < 255 * rand()) continue
    const dx = Math.cos(angle),
      dy = Math.sin(angle),
      shade = 0.76 + 0.51 * rand(),
      dry = rand() < mask[at + 1] / 255
    const rr = dead ? 105 + rand() * 80 : dry ? 177 : green.r,
      gg = dead ? rr * 0.64 : dry ? 152 : green.g,
      bb = dead ? rr * 0.33 : dry ? 78 : green.b
    for (let t = 0; t <= l; t++) {
      const w = dead ? Math.round(l * 0.19 * Math.sin((Math.PI * t) / l)) : 0
      for (let d = -w; d <= w; d++) {
        const i =
          4 * (wrap(Math.floor(y + t * dy + d * dx), n) * n + wrap(Math.floor(x + t * dx - d * dy), n))
        const m = dead ? 0.74 : 0.36
        albedo[i] = mix(albedo[i], rr * shade, m)
        albedo[i + 1] = mix(albedo[i + 1], gg * shade, m)
        albedo[i + 2] = mix(albedo[i + 2], bb * shade, m)
        orm[i + 3] += dead ? 16 : 8
      }
    }
  }
  const h = (x, y) => orm[4 * (wrap(y, n) * n + wrap(x, n)) + 3] / 255
  const scale = ((0.5 * n) / p.size) * (sand ? 0.009 : gravel ? 0.034 : 0.019)
  for (let y = 0; y < n; y++)
    for (let x = 0; x < n; x++) {
      const i = (y * n + x) * 4
      const dx = scale * (h(x - 1, y) - h(x + 1, y)),
        dy = scale * (h(x, y - 1) - h(x, y + 1))
      const norm = 127.5 / Math.sqrt(1 + dx * dx + dy * dy)
      normal[i] = 127.5 + dx * norm
      normal[i + 1] = 127.5 + dy * norm
      normal[i + 2] = 127.5 + norm
      normal[i + 3] = 255
    }
  return {
    albedo: tex(new Uint8Array(albedo.buffer), n, true),
    normal: tex(new Uint8Array(normal.buffer), n),
    orm: tex(new Uint8Array(orm.buffer), n),
    mask: tex(new Uint8Array(mask.buffer), n),
  }
}
