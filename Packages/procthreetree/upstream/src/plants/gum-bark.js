import { random } from '../rules.js'

// Scales are whole numbers of shedding patches around and along a tile.
// Contrast controls how far the exposed and retained layers differ in value.
// The editor's bark colour remains the base pigment for every layer.
const shed = (type, across, along, contrast, warm, cool, style = 'sheet') => ({
  type,
  across,
  along,
  contrast,
  warm,
  cool,
  style,
})
const pale = shed('smooth', 5, 3, 0.19, 0.065, 0.07)
const blue = shed('spotted', 6, 3, 0.42, 0.077, 0.136)
const skins = {
  'River Red Gum': shed('spotted', 6, 3, 0.41, 0.132, 0.132),
  'Blakely’s Red Gum': blue,
  'Snow Gum': shed('spotted', 7, 2, 0.44, 0.015, 0.09),
  'Sydney Red Gum': shed('spotted', 5, 4, 0.4, 0.07, 0.12),
  'Spotted Gum': shed('spotted', 12, 7, 0.2, 0.02, 0.06, 'spots'),
  'Ghost Gum': shed('spotted', 5, 2, 0.06, 0.017, 0.028, 'powder'),
  'Scribbly Gum': shed('scribbly', 6, 4, 0.16, 0.025, 0.06, 'gallery'),
  'Mountain Grey Gum': blue,
  'Sugar Gum': shed('lace', 6, 3, 0.5, 0.1, 0.15),
  Karri: shed('spotted', 4, 2, 0.42, 0.164, 0.14),
  'Salmon Gum': shed('satin', 5, 2, 0.24, 0.05, 0.075),
  'Lemon-scented Gum': pale,
  'Mountain Gum': pale,
  'Yellow Gum': pale,
  Wandoo: shed('smooth', 6, 3, 0.3, 0.095, 0.078),
  'Forest Red Gum': shed('mottled', 6, 3, 0.47, 0.115, 0.126),
}

export function gumSkin(type, species) {
  const skin = skins[species]
  return skin?.type === type ? skin : null
}

// Moth larvae turn back and forth as they tunnel, so each scribble is one
// unbroken zigzag that wanders in its own direction. Draw them on a torus.
const trailSize = 1024
function galleries(rand) {
  const mask = new Float32Array(trailSize * trailSize)
  const wrap = (i) => ((i % trailSize) + trailSize) % trailSize
  for (let i = 0; i < 34; i++) {
    let x = rand() * trailSize, y = rand() * trailSize
    let heading = rand() * 2 * Math.PI
    const turn = (rand() - 0.5) * 0.004
    const wave = 26 + 34 * rand(), sweep = 0.75 + 0.5 * rand()
    const length = 380 + 620 * rand()
    const phase = rand() * 6.28
    for (let s = 0; s < length; s += 0.7) {
      heading += turn + (rand() - 0.5) * 0.09
      // The swings open out as the larva grows.
      const swing = sweep * (0.5 + s / length) * Math.sin((s / wave) * 2 * Math.PI + phase + 2 * Math.sin(s / 71))
      x += 0.7 * Math.cos(heading + swing * 1.3)
      y += 0.7 * Math.sin(heading + swing * 1.3)
      const radius = 1 + (0.7 * s) / length
      const a = Math.floor(x), b = Math.floor(y)
      for (let j = b - 2; j <= b + 2; j++)
        for (let k = a - 2; k <= a + 2; k++) {
          const ink = Math.max(0, Math.min(1, radius + 0.5 - Math.hypot(k + 0.5 - x, j + 0.5 - y)))
          const at = wrap(j) * trailSize + wrap(k)
          if (ink > mask[at]) mask[at] = ink
        }
    }
  }
  return mask
}

export function shedBark(skin, { noise }, settings) {
  if (!skin) return null
  const period = (n) => Math.max(2, Math.round(n / (settings.grooveScale ?? 1)))
  const nx = period(skin.across),
    ny = period(skin.along)
  const depth = settings.grooveDepth ?? 1
  const { style, contrast } = skin
  const smooth = (x) => {
    const t = Math.max(0, Math.min(1, x))
    return t * t * (3 - 2 * t)
  }
  const trails = style === 'gallery' && galleries(random((settings.seed ?? 1) + 5167))
  return (sample, u, v) => {
    const { drift, grain, chip, grit, scar } = sample
    const x = u + 0.058 * drift + 0.018 * grain + 0.008 * chip
    const y = v + 0.074 * grain + 0.028 * chip
    const breakup = smooth(0.46 + 1.23 * drift + 0.24 * grain)
    const age =
      (0.64 - 0.3 * breakup) * noise(x, y, nx, ny) +
      (0.36 + 0.3 * breakup) * noise(x, y, nx * 2, ny * 2) +
      0.052 * chip +
      0.024 * grit
    const band =
      0.41 * smooth((age - 0.33) * 19) +
      0.38 * smooth((age - 0.55) * 23) +
      0.21 * smooth((age - 0.71) * 26)
    const peel = Math.min(Math.abs(age - 0.35), Math.abs(age - 0.57), Math.abs(age - 0.73))
    const edge = smooth(1 - 30 * peel) * smooth(0.7 + 0.9 * grain + 0.75 * chip)
    const seam = noise(x, y, nx * 4, Math.max(2, Math.round(ny / 2))) + 0.13 * grain
    const ribbon = style === 'sheet' ? smooth((seam - 0.72) * 12) * smooth(0.75 + 1.5 * drift) : 0
    const lip = ribbon * smooth(1 - Math.abs(seam - 0.78) * 17)
    const powder = style === 'powder' ? smooth(0.52 + 0.74 * chip + 0.58 * grit + 0.3 * drift) : 0
    let gallery = 0
    if (style === 'gallery') {
      const col = Math.floor((u - Math.floor(u)) * trailSize), row = Math.floor((v - Math.floor(v)) * trailSize)
      gallery = trails[row * trailSize + col]
    }
    // Old grey bark clings in separate, upright flakes on the pale new skin.
    const spot = style === 'spots'
      ? smooth((0.62 * noise(x, y, nx, ny) + 0.38 * noise(x, y, nx * 3, ny * 3) + 0.06 * chip - 0.57) * 26)
      : 0
    sample.groove = contrast * (edge * 0.26 + 0.21 * ribbon) + 0.1 * gallery
    sample.relief =
      scar +
      depth *
        (0.029 * drift +
          0.016 * grain +
          contrast * (0.081 * band + 0.086 * edge + 0.17 * lip - 0.038 * ribbon) -
          0.015 * gallery +
          0.05 * spot +
          0.021 * powder)
    sample.stain =
      contrast * (band - 0.5 - 0.1 * edge - 0.12 * ribbon) -
      0.3 * gallery -
      0.44 * spot +
      0.043 * powder
    sample.fleck = style === 'spots' ? spot : band
    sample.ink = gallery
    sample.peelRoughness = 0.13 * band + 0.12 * powder + 0.046 * ribbon
  }
}
