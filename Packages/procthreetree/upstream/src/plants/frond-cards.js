import { Vector3 } from 'three'
import { presets } from '../rules.js'
import { fronds } from './fronds.js'
import { countryTrees } from './countries/index.js'

// A frond card is one bent strip with a whole feather frond painted on it. It
// replaces some fifty to two hundred separate leaflets; the stalk stays solid.
const { sin, cos, min, max, floor, PI, hypot } = Math
export const cardRows = 9

export const isFrond = (species) => {
  const shape = presets[species]?.shape
  return shape === 'frond' || shape === 'fern' || countryTrees[species]?.shape === 'frond'
}
// The leaf of a fan palm fills its tile already. It only needs fewer ribs.
export const isFan = (species) => presets[species]?.shape === 'pleated'

// Outline of a frond, shared by the painted leaflets and the strip under them.
// `h` runs from the first leaflet to the last, `lean` turns them to the tip.
function outline(species) {
  const p = { forks: 4, density: 1, leafSize: 1, ...presets[species] }, form = fronds[species]
  if (form?.bole)
    return {
      start: form.bare, pairs: form.pairs, length: form.frond, reach: form.pinna,
      envelope: (h) => form.narrow ? min(1, 0.22 + 2.3 * h) * (1 - h ** 3.4) ** 0.8 : min(1, 0.52 + 1.7 * h) * (1 - h ** 2.7) ** 0.75,
      lean: (h) => form.sweep[0] + (form.sweep[1] - form.sweep[0]) * h * h,
    }
  const length = p.height * p.spread, unit = p.height * 0.1 * p.leafSize
  if (form) {
    const fern = p.shape === 'fern'
    const [foot, rise, power] = fern ? [0.48, 4.68, 0.75] : [0.62, 2.47, 0.62]
    return {
      start: form.start, length, pairs: p.density * (fern ? 12 + p.forks : 41 + 2 * p.forks), reach: unit * (foot + rise),
      envelope: (h) => (foot + rise * sin(PI * h) ** power) / (foot + rise),
      lean: (h) => Math.atan(fern ? 0.18 + 0.59 * h : 0.26 + 0.89 * h * h),
    }
  }
  const wax = species === 'Quindío Wax Palm'
  const [foot, rise, power] = wax ? [0.63, 2.67, 0.63] : [0.98, 2.8, 0.68]
  return {
    start: 0.105, length, pairs: p.density * (wax ? 42 + 3 * p.forks : 26 + 2 * p.forks), reach: unit * (foot + rise),
    envelope: (h) => (foot + rise * sin(PI * h) ** power) / (foot + rise),
    lean: (h) => PI / 2 - (wax ? 1.49 - 0.91 * h : 1.22 - 0.88 * h),
  }
}
const known = new Map()
export function frondShape(species) {
  if (known.has(species)) return known.get(species)
  const s = outline(species)
  let wide = 0, top = 0
  const stalk = s.length * (1 - s.start)
  for (let i = 0; i <= 40; i++) {
    const h = i / 40, long = s.reach * s.envelope(h)
    wide = max(wide, long * cos(s.lean(h)))
    top = max(top, h * stalk + long * sin(s.lean(h)))
  }
  // Half the width of the strip, and how far it goes past the stalk, both as
  // shares of the longest leaflet.
  const shape = { ...s, wide: wide / s.reach, over: max(0.02, (top - stalk) / s.reach), stalk, total: max(top, stalk + 0.02 * s.reach) }
  known.set(species, shape)
  return shape
}

// Leaflets from the back of the frond to its tip, for a tile `room` wide on
// either side of the stalk and one high.
export function frondLeaflets(species, amount, room, rand) {
  const s = frondShape(species)
  const count = max(6, Math.round(s.pairs * amount)), tip = s.stalk / s.total
  const leaflets = []
  for (let k = 0; k < count; k++)
    for (const side of k % 2 ? [-1, 1] : [1, -1]) {
      const h = min(1, max(0, (k + 0.5 + 0.13 * side + 0.16 * (rand() - 0.5)) / count))
      const long = s.envelope(h) * (0.94 + 0.06 * rand()), lean = s.lean(h) + 0.05 * (rand() - 0.5)
      const y = 0.006 + 0.985 * tip * h
      const dx = side * room * min(1, long * cos(lean) / s.wide)
      const dy = min(0.99 - y, long * s.reach * sin(lean) / s.total)
      leaflets.push([0, y, dx, dy])
    }
  return { leaflets, tip: 0.985 * tip }
}

const along = new Vector3(), lateral = new Vector3(), normal = new Vector3(), centre = new Vector3(), pos = new Vector3(), lit = new Vector3()
// The strip follows the stalk and folds along it, as the two ranks of leaflets
// do. `bank` lifts both wings and `hang` bends their margins down.
export function growFrondCard(foliage, species, line, { azimuth, start, reach, bank, light, tile, colour }) {
  const s = frondShape(species), first = foliage.count
  const wide = reach * s.wide, over = reach * s.over
  const share = s.stalk / s.total, last = line.length - 1
  lateral.set(-sin(azimuth), 0, cos(azimuth))
  for (let row = 0; row < cardRows; row++) {
    const v = row / (cardRows - 1), h = min(1, v / share)
    const t = start + (1 - start) * h, k = min(last - 1, floor(t * last))
    along.copy(line[k + 1]).sub(line[k]).normalize()
    centre.copy(line[k]).lerp(line[k + 1], t * last - k)
    if (v > share) centre.addScaledVector(along, over * (v - share) / (1 - share))
    normal.crossVectors(lateral, along).normalize()
    const lift = bank(h)
    for (const side of [-1, 0, 1]) {
      pos.copy(centre).addScaledVector(lateral, side * wide * cos(lift)).addScaledVector(normal, side * side * wide * sin(lift))
      lit.copy(normal).addScaledVector(lateral, side * (0.32 - sin(lift))).addScaledVector(along, 0.24 * (h - 0.4)).normalize()
      colour.setScalar(light * (0.8 + 0.26 * h) * (side ? 1.04 : 0.93))
      foliage.vertex(pos, lit, ((tile % 2) + 0.5 + side * 0.495) * 0.5, (floor(tile / 2) + 0.005 + v * 0.99) * 0.5, colour)
      if (row && side >= 0) {
        const q = foliage.count - 1
        foliage.quad(q - 4, q - 3, q, q - 1)
      }
    }
  }
  return { first, size: hypot(line[0].distanceTo(line.at(-1)) * (1 - start), over), width: 2 * wide }
}
