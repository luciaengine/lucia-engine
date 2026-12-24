import { evergreenPresets } from './evergreens.js'
import { marks } from './sheet-bark.js'

const { abs, sin, cos, PI, round, max, min, floor } = Math
const clamp = (x) => max(0, min(1, x))
const band = (x, width) => {
  const f = clamp(1 - abs(x - round(x)) / width)
  return f * f * (3 - 2 * f)
}

// Coordinates wrap once along each UV axis. Keep the height used by the
// trunk vertices in sync with the colour, cavity and normal maps.
export function evergreenBark(type, settings, { noise, cells }) {
  const name = settings.species
  // A stout palm or cycad keeps the stubs of its old leaves down to the ground.
  const stubs = type === 'ringed' && (name === 'Jelly Palm' || name === 'Madagascar Cycad')
  if (evergreenPresets[name]?.barkType !== type && !stubs) return
  const period = (n) => min(253, max(2, round(n / (settings.grooveScale ?? 1))))
  const depth = settings.grooveDepth ?? 1
  const cycad = name === 'Madagascar Cycad'
  const phoenix = name === 'Canary Island Date Palm' || name === 'Date Palm'
  const royal = name === 'Cuban Royal Palm'
  const washingtonia = name === 'California Fan Palm'
  const silver = name === 'Silver Tree Fern'
  const puzzle = name === 'Monkey Puzzle'
  const kauri = name === 'Kauri'
  const quiver = name === 'Quiver Tree'
  const yew = name === 'English Yew'
  const joshua = name === 'Joshua Tree'
  const pewter = [1, 1, 1]
  return (s, u, v) => {
    const { grain, chip, grit, drift, x, y } = s
    let cut,
      lift,
      colour,
      flake = 0
    if (name === 'Tasmanian Tree Fern') {
      // A dense mat of adventitious roots covers the old frond bases.
      const roots = noise(x + 0.013 * grain, y, period(97), period(19)) - 0.5
      const tangle = noise(x + 0.018 * chip, y, period(53), period(35)) - 0.5
      cut = 0.46 * band(roots + 0.17 * grit, 0.17) + 0.21 * band(tangle, 0.13)
      lift = 0.31 * roots + 0.29 * tangle + 0.21 * chip
      colour = 0.49 * roots + 0.37 * tangle + 0.12 * drift - 0.12
    } else if (phoenix || name === 'Bismarck Palm' || name === 'Doum Palm' || silver || stubs) {
      // Staggered leaf bases. Two crossing families of diagonals give a
      // continuous spiral of sockets without a step at a texture boundary.
      const canary = name === 'Canary Island Date Palm'
      const rows = period(silver ? 4 : canary ? 6 : cycad ? 25 : 8)
      const cols = period(silver ? 7 : canary ? 3 : cycad ? 7 : 4)
      const across = cols * (u + 0.074 * grain + 0.037 * chip) + 0.06 * grit + 0.14 * drift
      const along = rows * (v + 0.034 * drift + 0.021 * grain + 0.011 * chip) + 0.05 * grit
      const bow = (canary ? 0.071 : 0.049) * cos(4 * PI * across) + 0.041 * sin(2 * PI * along)
      const a = across + along + bow,
        b = along - across + bow
      const outer = max(band(a, 0.14), band(b, 0.14))
      const bevel = max(band(a - 0.1, 0.18), band(b - 0.1, 0.18))
      const top = a - floor(a) + b - floor(b) - 1
      const fibres = noise(x + 0.015 * sin(4 * PI * y), y, period(85), period(7)) - 0.5
      if (silver) {
        // Pale projecting stipe bases sit above the darker trunk fibres.
        const base = band(a - 0.48, 0.44) * band(b - 0.48, 0.46)
        const stub = clamp(2.7 * base + 0.48 * chip - 0.16) * clamp(0.81 + grain + drift)
        cut = 0.31 * outer * clamp(0.4 + grain + chip) + 0.2 * band(fibres, 0.16)
        lift = 0.42 * stub + 0.37 * fibres + 0.16 * chip
        colour = 0.65 * fibres + 0.54 * stub + 0.23 * grain
        flake = stub
      } else {
        cut = (phoenix || stubs ? 0.76 : 0.46) * outer
        lift = 0.186 * bevel + 0.194 * top + 0.19 * fibres
        colour = 0.27 * top + 0.31 * bevel - 0.24 * outer + 0.43 * fibres + 0.53 * drift
        // Old cycad stems are dark, with the scars packed close together.
        if (cycad) colour = 0.6 * colour - 0.36
        flake = clamp(0.5 + 0.46 * top - outer)
      }
    } else if (type === 'ringed' || royal || name === 'Siberian Fir' || name === "Dragon's Blood Tree") {
      const fir = name === 'Siberian Fir'
      const dragon = name === "Dragon's Blood Tree"
      const wine = name === 'Chilean Wine Palm'
      const traveller = name === 'Traveller’s Tree'
      const rows = period(royal ? 9 : fir ? 16 : traveller ? 8 : wine ? 15 : 12)
      const interruption = noise(u, v, period(9), period(14))
      const lines =
        rows * v +
        0.31 * grain +
        0.096 * chip +
        0.042 * grit +
        0.23 * drift +
        (traveller ? 0.51 * cos(2 * PI * u) : 0)
      const coverage = dragon || fir ? clamp(6 * interruption - 3.51) : 0.67 + 0.46 * interruption
      const scar = band(lines, royal ? 0.079 : 0.14) * coverage
      const lip = band(lines - 0.105, 0.125) * coverage
      const checks =
        band(period(washingtonia ? 26 : 17) * x + 0.18 * chip, 0.119) * clamp(3 * drift + 0.22)
      cut = (royal ? 0.24 : 0.56) * scar + (royal || fir ? 0.03 : 0.28) * checks
      lift = (royal ? 0.032 : 0.106) * lip + 0.058 * grain + 0.075 * drift
      colour = 0.17 * lip - 0.22 * scar + 0.142 * drift + 0.19 * (interruption - 0.5) - 0.1 * checks
      if (dragon) {
        const fissure = cells(x, y, period(12), period(4))
        const seam = clamp(1 - 6 * fissure) * clamp(0.48 - 1.62 * drift)
        cut += 0.68 * seam
        colour -= 0.19 * seam
      }
      flake = lip
    } else if (puzzle) {
      // The old whorls leave interrupted folds around the stem.
      const crease = noise(x, y, period(6), period(23)) - 0.5
      const line = period(11) * v + 0.58 * grain + 0.31 * chip + 0.31 * crease + 0.12 * grit
      const fold = band(line, 0.21) * clamp(0.63 + 1.36 * crease + 0.79 * grain)
      const scale = band(crease + 0.22 * chip, 0.13) * clamp(0.39 + 1.26 * drift)
      cut = 0.73 * fold + 0.46 * scale
      lift = 0.18 * band(line - 0.17, 0.18) + 0.21 * crease + 0.13 * chip
      colour = 0.29 * grain + 0.25 * crease - 0.2 * fold
      flake = scale
    } else if (kauri) {
      // Pale grey skin is dimpled as if by a hammer. Small round flakes drop
      // from it and leave darker or rusty scars that soon turn grey again.
      const a = u + 0.02 * grain + 0.004 * chip, b = v + 0.016 * drift + 0.004 * grit
      const dent = clamp(1.7 * cells(a, b, period(24), period(27)))
      const plate = max(
        marks(noise, a, b, period(12), period(16), 0.36),
        marks(noise, a + 0.27, b + 0.41, period(25), period(32), 0.3),
      )
      const scar = clamp(6 * plate + 1.3 * chip)
      const rim = plate > 0 ? band(clamp(plate) - 0.1, 0.1) : 0
      const rust = scar * clamp(2.6 * noise(a, b, period(12), period(16)) - 0.9)
      const line = band(period(9) * v + 0.4 * drift + 0.1 * grain, 0.022) * clamp(3 * noise(u, v, 7, period(9)) - 1.2)
      cut = 0.3 * rim + 0.3 * line
      lift = -0.07 * dent - 0.05 * scar + 0.05 * chip
      colour = 0.1 * drift + 0.08 * chip - 0.07 * dent - 0.12 * scar - 0.16 * line
      pewter[0] = 1.26 + 0.17 * rust
      pewter[1] = 1.34 - 0.09 * rust
      pewter[2] = 1.49 - 0.36 * rust
      s.tint = pewter
    } else if (quiver || name === 'Outeniqua Yellowwood') {
      // Thin exfoliating flakes on yellowwood and ochre sheets on quiver tree.
      const islands =
        noise(x, y, period(quiver ? 9 : 8), period(quiver ? 7 : 8)) + 0.12 * chip + 0.049 * grit
      const plate = islands * 3.1
      const seam = band(plate, 0.112)
      const lip = band(plate - 0.09, 0.108)
      const age = floor(plate) / 3
      const scale = quiver ? 0.72 : 0.56
      cut = scale * seam
      lift = 0.155 * lip + 0.14 * age + 0.09 * chip
      colour = (age - 0.5) * 0.46 + 0.23 * lip - 0.21 * seam
      flake = clamp(age + lip * 0.41)
    } else {
      const windmill = name === 'Windmill Palm'
      const cabbage = name === 'Cabbage Tree'
      const monterey = name === 'Monterey Cypress'
      const fibre = noise(x + 0.013 * grain, y, period(82), period(6)) - 0.5
      const columns = period(yew ? 7 : monterey ? 12 : 18)
      const folds = columns * x + 0.43 * drift + 0.083 * chip
      if (windmill) {
        // Interlaced remnants of torn leaf sheaths.
        const locks =
          band(37 * x + 15 * y + 0.48 * drift, 0.22) + band(48 * x - 17 * y + 0.64 * grain, 0.18)
        const split = band(folds, 0.175) * clamp(0.93 + 1.15 * grain)
        cut = 0.34 * split + 0.13 * locks
        lift = 0.25 * fibre + 0.13 * locks
        colour = 0.52 * fibre + 0.19 * locks + 0.18 * grain - 0.15
      } else if (yew) {
        const split = band(folds, 0.175) * clamp(0.93 + 1.15 * grain)
        const rim = band(folds - 0.136, 0.19)
        const skin = 2.67 * (noise(x, y, period(13), period(3)) + 0.088 * chip)
        const flap = band(skin - 0.105, 0.135)
        cut = 0.44 * band(skin, 0.14) + 0.33 * split
        lift = 0.21 * flap + 0.19 * rim
        flake = clamp(floor(skin) * 0.45)
        colour = 0.31 * flap + 0.46 * fibre + 0.41 * (flake - 0.48)
      } else {
        const bend = noise(x, y, columns, period(joshua ? 8 : 4)) - 0.5
        const line = folds + 0.95 * bend + 0.22 * fibre + 0.12 * grit
        const open = clamp(0.62 + 1.2 * grain + 0.72 * chip)
        const split = band(line, 0.175) * open
        const rim = band(line - 0.136, 0.19) * open
        const scale = noise(x, y, columns, period(cabbage ? 27 : joshua ? 19 : 12)) - 0.5
        const cross =
          band(scale + 0.19 * chip + 0.08 * grit, 0.12) * clamp((joshua ? 0.93 : 0.58) - 1.27 * drift)
        const checks = cabbage || joshua ? 0.81 : monterey ? 0.36 : 0.14
        cut = (monterey ? 0.46 : 0.67) * split + checks * cross
        lift = 0.17 * rim + 0.29 * fibre + 0.17 * bend + 0.22 * scale
        colour = 0.12 * rim + 0.46 * fibre + 0.21 * drift - 0.21 * cross + 0.16 * chip
        flake = rim
      }
    }
    s.groove = clamp(cut)
    s.relief = s.scar + depth * (lift - 0.57 * cut)
    s.stain = colour
    s.fleck = flake
  }
}
