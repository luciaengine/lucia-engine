import { Color, Vector3 } from 'three'
import { project, inset, clamp, stoneField } from './field.js'
import { formations } from './catalog.js'
import { chart, wall, span, drip, beds } from './formations.js'
const { abs, max, min, floor } = Math
const rgb = (hex) => new Color(hex).convertLinearToSRGB().toArray()
const mix = (a, b, t) => a + (b - a) * t
const edge = (x, k) => clamp(1 - abs(x) * k) ** 2

const COBBLES = ['#7b7a78', '#b5a68e', '#8d5a45', '#d9d0bd', '#55504d', '#a98a66', '#9a9c98', '#c2a58c'].map(rgb)
// Dark, red, tan, grey and cream stops, one ramp for each colour channel.
const STOPS = ['#4a3630', '#8a4a37', '#b5825c', '#8d8480', '#e6d6bd'].map(rgb)
const CHERT = [0, 1, 2].map((c) => STOPS.map((stop) => stop[c]))
const ramp = (stops, t) => {
  const q = clamp(t) * (stops.length - 1),
    i = min(stops.length - 2, floor(q))
  return mix(stops[i], stops[i + 1], q - i)
}

// Jittered, variable-radius inclusions. A centre moves at most .29
// from its lattice point, so eight corners cover every sphere (r <= .5).
function cells(lattice, x, y, z, f) {
  x *= f
  y *= f
  z *= f
  let best = 0
  for (let i = 0; i < 8; i++) {
    const a = floor(x) + (i & 1),
      b = floor(y) + ((i >> 1) & 1),
      c = floor(z) + (i >> 2)
    const dx = x - a - 0.29 * lattice(a, b, c)
    const dy = y - b - 0.29 * lattice(a + 31, b, c)
    const dz = z - c - 0.29 * lattice(a, b - 11, c)
    const r = 0.35 + 0.15 * lattice(a, b, c + 71)
    best = max(best, 1 - (dx * dx + dy * dy + dz * dz) / (r * r))
  }
  return best
}

// Rounded pebbles packed against each other. Returns the dome of the nearest
// pebble and a steady value that gives every pebble its own colour.
function pebbles(lattice, x, y, z, f, out) {
  x *= f
  y *= f
  z *= f
  let best = -1
  for (let i = 0; i < 27; i++) {
    const a = floor(x) - 1 + (i % 3),
      b = floor(y) - 1 + (floor(i / 3) % 3),
      c = floor(z) - 1 + floor(i / 9)
    const dx = x - a - 0.5 - 0.42 * lattice(a, b, c)
    const dy = y - b - 0.5 - 0.42 * lattice(a + 31, b, c)
    const dz = z - c - 0.5 - 0.42 * lattice(a, b - 11, c)
    const r = 0.54 + 0.24 * lattice(a, b, c + 71)
    const dome = 1 - (dx * dx + dy * dy + dz * dz) / (r * r)
    if (dome > best) {
      best = dome
      out.id = lattice(a + 7, b + 3, c)
      out.hue = lattice(a, b + 17, c + 5)
    }
  }
  out.dome = best
  return out
}

// All relief and optical variation travels with the asset as standard maps.
export function paintStone(p, _field, tint, { n, albedo, orm, height }) {
  const { sample, noise, lattice } = stoneField(p)
  const d = new Vector3(),
    s = {},
    mineral = rgb(p.mineral)
  const polished = p.variant === 'polished'
  const grit = p.grain
  const freq = min(158, n * 0.103) * grit
  const smoothness = p.roundness ** 3
  const kind = formations.indexOf(p.species),
    shaped = kind >= 0 && kind < 4
  const form = shaped ? [wall, span, drip, drip][kind] : null
  const level = (p.seed % 311) * 0.37,
    spot = new Vector3(),
    stone = {}
  const wear = p.variant === 'worn' ? 0.64 : polished ? 0.19 : 1
  for (let j = 0, i = 0; j < n; j++)
    for (let k = 0; k < n; k++, i++) {
      const u = (3 * (k + 0.5)) / n,
        v = (2 * (j + 0.5)) / n
      project(
        floor(u) + 3 * floor(v),
        (u - floor(u) - 0.5) / (0.5 - inset),
        (v - floor(v) - 0.5) / (0.5 - inset),
        d,
      )
      sample(d, s)
      if (shaped) {
        // Read the pattern where the point ends up, with level bedding.
        chart(
          floor(u) + 3 * floor(v),
          (u - floor(u) - 0.5) / (0.5 - inset),
          (v - floor(v) - 0.5) / (0.5 - inset),
          d,
        )
        form(d, level, spot, kind === 3)
        const size = kind > 1 ? 0.8 : 0.95
        // Columns are drawn several times as tall as wide, so narrow the pattern to match.
        const slab = kind > 1 && floor(u) + 3 * floor(v) === 3
        if (slab) spot.set(2 * u - 1, 0.5, 2 * v - 3)
        const slim = kind > 1 && !slab ? 0.32 : 1
        s.x = spot.x * size * slim
        s.y = spot.y * size
        s.z = spot.z * size * slim + 3
        const broad = noise(s.x, s.y, s.z, 1.9)
        s.macro = broad
        s.warp = 0.1 * broad + 0.03 * noise(s.x, s.y, s.z, 5)
        s.bed = spot.y * 1.5 + s.warp * 0.12
        s.band = noise(0.47, s.bed, 1.93, 7.65)
        const soft = kind < 2 ? clamp((0.36 - beds(spot.y * (kind ? 1.05 : 1), level)) * 3) : 0
        s.lip = soft * p.layers
        s.cut = 0
        s.crack = (spot.gap ?? 0) * 0.7
        s.pit = 0
      }
      const { x, y, z, warp, band, bed, macro, lip, cut, crack, pit } = s
      const grain = noise(x, y, z, freq)
      const chips = noise(x, y, z, 32 * grit)
      const wash = noise(x + warp, y, z, 7)
      const fine = noise(x, y, z, freq * 2.16)
      const vein = x * 0.87 - y * 0.49 + z * 0.38 + warp * 1.46 + wash * 0.046 + chips * 0.014
      const dust = noise(x + 5.6, y + warp, z, 2.98) + 0.44 * wash + 0.21 * chips + 0.14 * grain
      let inclusion = 0
      let shade = 0.96 + 0.115 * macro + 0.11 * wash + 0.078 * chips + 0.1 * grain + 0.075 * fine
      let cavity = pit * 0.47 + p.pores * clamp((-chips - 0.36) * 3.2)
      let texture = 0,
        gloss = 0,
        tone = null
      switch (p.pattern) {
        case 'granite':
        case 'diorite': {
          const fleck = 0.27 * chips + 0.88 * grain + 0.56 * fine
          const feldspar = clamp((fleck - 0.13 + 0.24 * wash) * 3.1)
          const mica = clamp((-fleck - 0.41 - 0.16 * macro) * 4.8)
          inclusion = 0.49 * feldspar + 0.19 * clamp(dust + 0.1)
          shade *= 1 - mica * (p.pattern === 'diorite' ? 0.48 : 0.4)
          gloss = 0.18 * feldspar + 0.23 * mica
          texture = 0.019 * feldspar - 0.021 * mica
          break
        }
        case 'column':
          inclusion = edge(vein, 43) * 0.55 + 0.18 * clamp(dust)
          texture = 0.026 * noise(x, y * 0.12, z, 27)
          break
        case 'strata':
        case 'iron':
        case 'slate':
        case 'folds':
        case 'schist': {
          if (kind === 1) {
            // Massive desert sandstone: a few broad, soft-edged beds, mottled and pitted
            // stone, and open joints. Fine level streaks would read as wood grain.
            const rise = spot.y + 0.03 * macro + 0.012 * wash
            const tier = noise(0.4, rise, 2.7, 4.6),
              seam = clamp(1 - abs(noise(0.7, rise, 5.1, 5.2)) * 13) * clamp(0.55 + 1.5 * wash)
            const slant = noise(0.2, rise + 0.32 * (x + z), 7.7, 21) * clamp(1.6 * tier + 0.2)
            const joint = edge(noise(x + 0.08 * macro, y * 0.3, z, 2.7) + 0.06 * chips, 26) * clamp(0.5 + 1.6 * macro)
            const hollow = cells(lattice, x, y * 1.5, z, 9) * clamp(-2.4 * tier + 1.8 * wash),
              grit = noise(x, y, z, 74)
            inclusion = p.layers * clamp(0.32 + 0.95 * tier + 0.2 * wash + 0.13 * slant + 0.12 * chips) * 0.62
            shade += 0.13 * tier + 0.035 * slant + 0.05 * grit - 0.24 * seam - 0.1 * hollow
            texture = 0.07 * tier + 0.02 * slant + 0.05 * grit - 0.12 * seam
            cavity = 0.42 * hollow + 0.62 * joint + 0.16 * seam
            break
          }
          const slate = p.pattern === 'slate',
            folded = p.pattern === 'folds',
            // Broken scree shows bare grey faces. Full beds would look like wood grain.
            scree = p.species === 'Alpine Scree',
            layers = p.layers * (scree ? 0.22 : 1)
          const line = bed + 0.011 * wash + 0.004 * chips + 0.002 * grain
          const lamina = noise(0.73, line, 2.72, slate ? 68 : folded ? 17 : 32)
          const thin = noise(0.4, line, 3.57, 92)
          const ribbon = 0.6 * band + 0.39 * lamina + 0.21 * thin
          inclusion =
            layers * clamp(0.23 + ribbon + 0.11 * dust) * (slate ? 0.36 : folded ? 0.9 : 0.56)
          if (p.pattern === 'schist') inclusion = max(inclusion, clamp(1.37 - abs(vein) * 19))
          shade += layers * (0.11 * ribbon + 0.085 * thin - 0.09 * lip)
          if (scree) {
            shade *= 1.3
            tone = [tint[0] * 0.95, tint[1], tint[2] * 1.06].map((c, k) => mix(c, mineral[k], 0.5 * clamp(inclusion)))
          }
          texture = layers * (0.045 * ribbon + 0.027 * thin - 0.083 * lip)
          gloss = p.pattern === 'schist' ? clamp(grain * 2) * 0.32 : 0.075 * inclusion
          break
        }
        case 'chert': {
          // Dense, fine-grained bands with crisp edges, cut across the pebble.
          const line = 0.62 * x + 0.7 * y + 0.34 * z + 0.5 * warp + 0.012 * wash
          const q = line * 9 + 0.8 * noise(0.3, line, 1.1, 3),
            i = floor(q),
            f = clamp((q - i) * 9)
          const pick = (k) => 0.5 + 0.5 * lattice(k, 3, 7)
          const from = pick(i - 1),
            to = pick(i)
          const t = from + (to - from) * f
          tone = CHERT.map((stops) => ramp(stops, t))
          shade = 0.97 + 0.05 * wash + 0.03 * noise(0.4, line, 3.57, 62) + 0.02 * grain
          cavity = 0
          texture = 0.012 * wash
          gloss = 0.08
          break
        }
        case 'lava':
        case 'pumice': {
          const hole = cells(lattice, x + warp * 0.17, y, z, p.pattern === 'lava' ? 8.1 : 14)
          const rim = clamp(1 - abs(hole - 0.2) * 5)
          cavity =
            p.pores * (hole * 0.92 + clamp((grain - 0.29) * 3.7) * 0.56 + 0.36 * pit + 0.32 * cavity)
          texture = 0.058 * rim - 0.12 * hole
          shade += 0.095 * rim
          inclusion = clamp((wash + 0.6 * macro) * 0.52)
          break
        }
        case 'karst':
          if (shaped) {
            // Wet flowstone: pale calcite with drip rings and a few rusty runs.
            const ring = noise(0.3 + 0.2 * macro, y + 0.03 * warp, 1.7, 34),
              run = noise(x * 4.6, y * 0.12, z * 4.6, 6)
            inclusion = clamp(0.86 + 0.24 * ring + 0.22 * wash - 0.55 * clamp(run * 1.8 - 0.3))
            shade = 0.98 + 0.06 * wash + 0.05 * ring + 0.03 * grain
            // Fine crystal grain and small popcorn knobs keep the surface matt.
            const knob = clamp(cells(lattice, x, y * 1.4, z, 17)) * clamp(0.5 + 2 * macro)
            shade += 0.07 * grain + 0.06 * chips + 0.08 * knob
            texture = 0.16 * ring + 0.09 * chips + 0.05 * grain + 0.14 * knob
            cavity = 0.12 * clamp(-chips * 2 - 0.3)
            gloss = 0.02
            break
          }
          inclusion = clamp(macro + wash * 0.66 + 0.14) * 0.58
          shade -= 0.18 * edge(vein + wash * 0.16, 13)
          texture = -0.054 * edge(dust, 4)
          break
        case 'clasts': {
          // Packed, rounded pebbles of mixed rock in a sandy matrix.
          const wx = x + 0.05 * warp,
            wz = z + 0.004 * chips
          const large = pebbles(lattice, wx, y * 1.25, wz, 4.1, stone),
            big = large.dome > 0.05
          if (!big) pebbles(lattice, wx + 3, y * 1.2, wz, 10.5, stone)
          const dome = stone.dome,
            pebble = clamp((dome - 0.04) * 11)
          tone = COBBLES[floor((0.5 + 0.4999 * stone.id) * COBBLES.length)]
          tone = tone.map((c, k) =>
            mix(tint[k] * 0.86, c * (0.92 + 0.2 * stone.hue + 0.1 * wash + 0.12 * grain), pebble),
          )
          shade = 0.99 + 0.05 * grain + 0.07 * chips * (1 - pebble)
          texture = (big ? 0.5 : 0.24) * Math.sqrt(max(0, dome)) - 0.06 + 0.05 * chips * (1 - pebble)
          cavity = 0.3 * clamp(1 - abs(dome - 0.03) * 16)
          gloss = 0.14 * pebble
          break
        }
        case 'marble':
        case 'serpentine': {
          const seams = noise(x + warp, y, z, 2.06) + warp * 0.89 + wash * 0.17 + chips * 0.047
          inclusion =
            0.33 * edge(seams, 3) + 0.49 * edge(seams, 22) + 0.4 * edge(seams + wash * 0.29, 34)
          shade = 0.95 + 0.073 * wash + 0.035 * chips + 0.038 * grain + 0.065 * macro
          texture = -0.047 * inclusion
          break
        }
        case 'river':
          inclusion =
            clamp(1.5 - abs(bed + 0.23 * x - 0.07 + wash * 0.019 + chips * 0.005) * 63) *
            (0.6 + 0.27 * macro)
          break
        case 'glass':
          inclusion = 0.12 * clamp(band + 0.4) + 0.14 * clamp(s.ripple)
          shade = 1 + 0.09 * wash + 0.07 * macro + 0.16 * s.ripple + 0.7 * clamp(1 - s.dish * 26)
          texture = 0.5 * s.ripple
          gloss = 0.14
          break
        case 'quartz':
          inclusion = clamp(0.23 + wash * 0.39 + grain * 0.18) + 0.42 * edge(vein, 6)
          break
        case 'flint':
          inclusion = clamp((macro + wash * 0.28 - 0.16) * 8)
          gloss = -0.28 * inclusion
          break
      }
      const colony = noise(x + 4, y, z, 4.9) + 0.29 * chips + 0.24 * grain + 0.16 * fine + 0.23 * d.y
      const bloom = clamp((colony - 0.28) * 7) * p.lichen
      const rim = clamp(1 - abs(colony - 0.38) * 11) * bloom
      const stain = clamp(dust + 0.05 + 0.39 * cut - 0.19 * y)
      const occlusion = clamp(wear * (0.29 * cut + 0.63 * crack + 0.19 * lip + 0.52 * cavity))
      const rough = (1 - 0.72 * smoothness) * (p.pattern === 'glass' ? 0.14 : 1)
      const h = clamp(
        0.55 +
          wear *
            p.relief *
            rough *
            (texture +
              grain * 0.031 +
              fine * 0.017 +
              chips * 0.042 +
              wash * 0.044 -
              0.14 * cut -
              0.16 * crack -
              0.23 * cavity +
              0.075 * bloom +
              0.04 * rim),
      )
      height[i] = h
      const l = 4 * i
      for (let c = 0; c < 3; c++) {
        const matrix = tone ? tone[c] : mix(tint[c], mineral[c], clamp(inclusion))
        const oxide = matrix * (1 - (tone ? 0.3 : 1) * stain * (0.057 + 0.056 * c))
        const colour = mix(
          oxide,
          [0.53, 0.55, 0.35][c] * (0.99 + 0.38 * chips + 0.21 * fine + 0.5 * rim),
          bloom,
        )
        albedo[l + c] = 255 * colour * shade * (1 - occlusion * 0.73)
      }
      albedo[l + 3] = 255
      orm[l] = 255 * (1 - occlusion)
      orm[l + 1] =
        255 *
        clamp(
          (polished ? 0.42 : 1) *
            max(0.12, p.roughness - gloss + grain * 0.095 + 0.18 * bloom + 0.22 * cavity),
        )
      orm[l + 2] = 0
      orm[l + 3] = 255 * h
    }
}
