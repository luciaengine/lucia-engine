import { Color, Vector3 } from 'three'
const { sin, cos, abs, sqrt, min, max, floor, round, PI } = Math
const clamp = (x) => max(0, min(1, x))
const up = new Vector3(0, 1, 0)

// Tree ferns of New Zealand. Lengths are metres on a plant of the listed
// height. trunk is the share of the height below the crown.
// wood is the colour of the bark map, the palest wood on the plant. Every other
// wood colour is a tint below one, so exports keep it.
// young and old give the slope of a frond at its foot and at its tip.
export const treeFerns = {
  mamaku: {
    size: 13, trunk: 0.755, wood: '#6b6858', trunkColour: '#2a2320',
    bole: (t) => 0.86 + 0.75 * (1 - t) ** 9 + 0.12 * cos(8 * t) * (1 - t) + 0.42 * t ** 14,
    frond: 5, stalk: 0.039, bare: 0.17, pairs: 25, pinna: 0.95, sweep: [0.12, 0.62], hang: 0.3,
    young: [1.36, 0.42], old: [0.34, -0.9], bend: 1.9, erect: 0.9, tint: ['#0f0d0c', '#5b6236'], underside: '#cfdcb4',
    koru: [4, 1.75, 0.19, 0.064, '#1a1411'], stubs: 14, stubLength: 0.4,
  },
  wheki: {
    size: 4.6, trunk: 0.77, wood: '#80633f', trunkColour: '#4a3020', canes: 3, splay: 0.55,
    bole: (t) => 0.9 + 0.35 * (1 - t) ** 8 + 0.25 * t ** 9,
    frond: 1.72, stalk: 0.013, bare: 0.12, pairs: 23, pinna: 0.33, sweep: [0.2, 0.68], hang: 0.04,
    young: [1.24, 0.42], old: [0.2, -0.42], bend: 1.15, tint: ['#2a1710', '#4c4a28'],
    koru: [3, 0.52, 0.06, 0.017, '#4a2a18'], stubs: 170, stubLength: 0.17, rough: true, dead: 5, deadLength: 1.35, dry: '#9c7654',
  },
  ponga: {
    size: 4.3, trunk: 0.6, wood: '#967c4e', trunkColour: '#6e4a30',
    bole: (t) => 0.92 + 0.3 * (1 - t) ** 4 + 0.06 * sin(9 * t) - 0.42 * t ** 12,
    frond: 1.95, stalk: 0.014, bare: 0.07, pairs: 29, pinna: 0.27, sweep: [0.14, 0.6], hang: 0.06, narrow: true,
    young: [1.42, 0.5], old: [0.72, -0.42], bend: 1.4, tint: ['#5a3a22', '#7c7a3a'],
    koru: [3, 0.6, 0.055, 0.016, '#7a5430'], dead: 68, deadLength: 1.95, dry: '#a88564',
  },
  katote: {
    size: 5.2, trunk: 0.8, wood: '#d6c6a8', trunkColour: '#4b382a',
    bole: (t) => 0.9 + 0.5 * (1 - t) ** 7 + 0.2 * t ** 8,
    frond: 2.25, stalk: 0.017, bare: 0.12, pairs: 20, pinna: 0.45, sweep: [0.1, 0.55], hang: 0.16,
    young: [1.0, -0.12], old: [0.24, -0.34], bend: 1.1, tint: ['#5a3c22', '#8a7a3c'],
    koru: [3, 0.62, 0.07, 0.019, '#a5743c'], ribs: 190, ribLength: 2.7, dry: '#c4b294',
  },
}

const cache = new Map()
const colour = (hex) => cache.get(hex) ?? cache.set(hex, new Color(hex)).get(hex)
// Express a colour as a factor on top of the bark or leaf map.
const over = (hex, map, k = 1) => {
  const a = colour(hex), b = colour(map)
  return [0, 1, 2].map((i) => min(1, (k * a.toArray()[i]) / max(0.012, b.toArray()[i])))
}
function tintRows(batch, start, rows, from, to, light = 1) {
  const { tint } = batch, n = batch.count - start, width = n / (rows + 1)
  for (let i = 0; i < n; i++) {
    const t = floor(i / width) / rows, k = (start + i) * 3
    const shade = light * (0.85 + 0.15 * t)
    tint[k] = (from[0] + (to[0] - from[0]) * t) * shade
    tint[k + 1] = (from[1] + (to[1] - from[1]) * t) * shade
    tint[k + 2] = (from[2] + (to[2] - from[2]) * t) * shade
  }
}

// A midrib starts at `foot` and bends in the upright plane of its azimuth.
function arc(foot, a, length, slope, steps, sway = 0) {
  const line = [foot], x = cos(a), z = sin(a)
  let run = 0, rise = 0
  for (let i = 1; i <= steps; i++) {
    const t = i / steps, q = slope((i - 0.5) / steps)
    run += (cos(q) * length) / steps
    rise += (sin(q) * length) / steps
    const drift = sway * length * t * t
    line.push(new Vector3(foot.x + x * run - z * drift, foot.y + rise, foot.z + z * run + x * drift))
  }
  return line
}

const base = new Vector3(), along = new Vector3(), normal = new Vector3(), dir = new Vector3(), across = new Vector3()

export function growTreeFern(p, form, index, tools) {
  const { leaders, u: rank, width, at, limb, blade, r, j, wood, foliage, card } = tools
  const s = p.height / form.size, wide = p.spread / form.reach
  const leader = leaders[index % leaders.length], per = p.branches / leaders.length
  const order = floor(index / leaders.length), u = clamp((order + 0.5) / per), a = tools.a
  const L = s * wide
  const rib = form.tint.map((c) => over(c, form.wood))
  if (!index) {
    // The trunks are already drawn. Darken them from the pale bark map.
    const dark = over(form.trunkColour, form.wood)
    for (let i = 0; i < wood.count * 3; i++) wood.tint[i] *= dark[i % 3]
  }
  const rod = (line, radius, sides, end, from, to, level = 1) => {
    const start = wood.count
    const path = limb(line[0], line.at(-1).clone().sub(line[0]), radius, line.length - 1, sides, level, 0, end, false, null, line)
    tintRows(wood, start, line.length - 1, from, to)
    return path
  }
  // Pinnae stay in two ranks that follow the bend of the midrib.
  function pinnae(line, azimuth, origin, pairs, reach, start, light, old) {
    if (card) return card(line, { azimuth, origin, start, reach: L * reach, bank: () => (old ? -0.5 : -form.hang - 0.1), light: old ? 0.42 : light, tile: old ? 3 : 1 })
    const count = p.density ? max(2, round(pairs * p.density)) : 0, first = foliage.count
    const lx = -sin(azimuth), lz = cos(azimuth)
    for (let k = 0; k < count; k++)
      for (const side of [-1, 1]) {
        const h = (k + 0.5 + 0.13 * side) / count, t = start + (0.996 - start) * h
        base.copy(at(line, t))
        const m = min(line.length - 2, floor(t * (line.length - 1)))
        along.copy(line[m + 1]).sub(line[m]).normalize()
        normal.set(along.y * lz, along.z * lx - along.x * lz, -along.y * lx)
        if (normal.y < 0) normal.negate()
        const q = form.sweep[0] + (form.sweep[1] - form.sweep[0]) * h * h, lean = old ? -0.5 + 0.7 * j() : -form.hang - 0.1 + 0.12 * j()
        dir.set(lx * side * cos(q), 0, lz * side * cos(q)).addScaledVector(along, sin(q)).addScaledVector(normal, lean).normalize()
        across.copy(along).addScaledVector(dir, -along.dot(dir)).normalize()
        const shape = form.narrow ? min(1, 0.22 + 2.3 * h) * (1 - h ** 3.4) ** 0.8 : min(1, 0.52 + 1.7 * h) * (1 - h ** 2.7) ** 0.75
        // Tuck the bare foot of each pinna under the midrib.
        const size = L * reach * (0.05 + 0.95 * shape) * (1 + 0.07 * j())
        blade(at(line, t).addScaledVector(dir, -0.035 * size), dir, across, size, origin, light * (0.93 + 0.16 * h), width * (old ? 0.95 : 1))
      }
    // Live pinnae leave the third tile of the leaf map to the dead ones.
    if (form.dead && !old) for (let k = first * 2 + 1; k < foliage.count * 2; k += 2) foliage.uv[k] %= 0.5
    if (!old) return
    // Dead pinnae use the brown tile of the leaf map. Their own tint only shades it.
    for (let i = first; i < foliage.count; i++) {
      const v = 0.68 + 0.32 * abs(sin(floor((i - first) / 6) * 1.7)), k = i * 2
      foliage.tint.fill(v, i * 3, i * 3 + 3)
      foliage.uv[k] %= 0.5
      foliage.uv[k + 1] = 0.5 + (foliage.uv[k + 1] % 0.5)
    }
  }
  const foot = at(leader, 0.965 + 0.033 * u)
  const from = form.old[0] + (form.young[0] - form.old[0]) * u ** (form.erect ?? 1.15) + 0.08 * r() + 0.4 * (p.lift - 0.5)
  const to = form.old[1] + (form.young[1] - form.old[1]) * u ** 1.4 + 0.12 * r() - 0.6 * (p.droop - 0.3)
  const length = L * form.frond * (1 - 0.16 * u ** 3) * (1 + 0.07 * r())
  const line = rod(arc(foot, a, length, (t) => from + (to - from) * t ** form.bend, 22, 0.06 * r()), s * form.stalk, 7, 0.12, rib[0], rib[1])
  pinnae(line, a, foot, form.pairs, form.pinna, form.bare, 0.86 + 0.26 * u)
  if (order) return

  // Everything below is drawn once for each stem.
  const hang = (azimuth, long, top, flare, steps) => {
    const at0 = at(leader, top), out = 0.84 * p.radius * form.bole(top)
    const root = new Vector3(at0.x + cos(azimuth) * out, at0.y, at0.z + sin(azimuth) * out)
    // Old fronds bend sharply at the foot and then lie along the trunk.
    return arc(root, azimuth, min(long, at0.y * 0.96), (t) => -1.52 + flare + (1.45 - flare) * (1 - min(1, 5.5 * t)) ** 2 * 0.9 - 0.1 * t, steps, 0.05 * r())
  }
  for (let k = 0; k < (form.dead ?? 0); k++) {
    const angle = tools.a + k * 2.39996 + 0.3 * r(), q = (k + 0.5) / form.dead
    const old = rod(hang(angle, s * form.deadLength * (0.72 + 0.36 * abs(r())), 0.985 - 0.1 * q, form.canes ? 0.22 * abs(r()) : 0.02 + 0.16 * q, 10), s * form.stalk * 0.75, 4, 0.2, over(form.dry, form.wood, 0.8), over(form.dry, form.wood), 2)
    pinnae(old, angle, old[0], form.pairs * 0.74, form.pinna * 1.05, 0.08, 1, true)
  }
  // Kātote keeps only the bare midribs of its old fronds.
  for (let k = 0; k < (form.ribs ?? 0); k++) {
    const q = (k + 0.5) / form.ribs, tone = 0.6 + 0.6 * abs(r())
    rod(hang(k * 2.39996 + 0.4 * r(), s * form.ribLength * (0.62 + 0.45 * abs(r())), 0.99 - 0.16 * q, -0.05 + 0.14 * abs(r()) * (1 - 0.4 * q), 9), s * form.stalk * 0.42, 4, 0.25, over(form.dry, form.wood, 0.8 * tone), over(form.dry, form.wood, 1.25 * tone), 2)
  }
  // Short stubs of broken stalks point up around the stem.
  for (let k = 0; k < (form.stubs ?? 0); k++) {
    const q = (k + 0.5) / form.stubs, t = form.rough ? 0.03 + 0.94 * q : 0.955 + 0.035 * q, angle = k * 2.39996 + 0.35 * r()
    const c = at(leader, t), size = s * form.stubLength * (form.rough ? 0.55 + 0.6 * abs(r()) : 0.5 + abs(r()))
    const root = new Vector3(c.x + cos(angle) * p.radius * 0.72, c.y, c.z + sin(angle) * p.radius * 0.72)
    const line = arc(root, angle, size, (v) => (form.rough ? 1.12 + 0.35 * v : 0.7), 2)
    rod(line, s * form.stalk * (form.rough ? 0.72 : 1.05), form.rough ? 4 : 6, 0.6, over(form.tint[0], form.wood, 1.15), over(form.rough ? '#6b4a30' : form.tint[0], form.wood), form.rough ? 3 : 2)
  }
  const [count, rise, coil, thick, skin] = form.koru
  for (let k = 0; k < count; k++) {
    const angle = tools.a + 1.2 + k * 2.2, high = s * rise * (0.8 + 0.25 * k), turns = 1.9
    const spiral = s * coil * turns * PI, long = high + spiral, split = high / long
    const path = arc(at(leader, 0.997), angle, long, (t) => 1.32 + (t < split ? 0.1 * (t / split) : 0.1 + turns * 2 * PI * (1 - sqrt(max(0, 1 - (t - split) / (1 - split))))), 46)
    rod(path, s * thick, 9, 0.42, over(skin, form.wood), over(skin, form.wood, 1.5))
  }
}

// Bark of the four stems. Every pattern repeats over the texture.
export function treeFernBark(type, settings, noise) {
  const kind = { Mamaku: 1, 'Whekī': 2, 'Whekī-ponga': 3, 'Kātote': 4 }[settings.species]
  if (!kind || type !== 'fibrous') return
  const depth = settings.grooveDepth ?? 1
  return (s, u, v) => {
    const { grain, chip, grit, drift, x, y } = s
    let cut, lift, tone
    if (kind === 1) {
      // Rows of six-sided frond scars, each with a pale rim and small pits.
      const cols = 6, rows = 6, w = v * rows + 0.05 * chip, foot = floor(w)
      let hex = 9, d = 0, e = 0
      for (let row = foot; row < foot + 2; row++) {
        const q = u * cols + (row & 1) * 0.5 + 0.06 * grain, dx = q - floor(q) - 0.5, dy = w - row
        const near = 2 * max(abs(dx), 0.5 * abs(dx) + 0.75 * abs(dy))
        if (near < hex) (hex = near), (d = dx), (e = dy)
      }
      const scar = clamp((0.66 - hex) * 9), rim = clamp(1 - abs(hex - 0.7) * 8), gap = clamp((hex - 0.86) * 7)
      const pit = clamp(1 - 8 * min(Math.hypot(d, e + 0.12), Math.hypot(abs(d) - 0.17, e - 0.04)))
      const fibre = noise(x, y, 97, 23) - 0.5
      cut = 0.62 * gap + 0.34 * pit
      lift = 0.38 * rim + 0.12 * scar + 0.24 * fibre + 0.1 * grit
      tone = 0.75 * rim + 0.42 * scar - 0.28 * gap - 0.4 * pit + 0.4 * fibre + 0.2 * drift
    } else {
      // Matted roots and fibres. Whekī-ponga has the thickest and softest mat.
      const roots = noise(x + 0.013 * grain, y, kind === 3 ? 83 : 119, kind === 3 ? 9 : 15) - 0.5
      const tangle = noise(x + 0.03 * chip, y, 47, kind === 3 ? 21 : 37) - 0.5
      const line = clamp(1 - abs(roots + 0.15 * grit) * 7), knot = clamp(1 - abs(tangle) * 9)
      cut = 0.42 * line + 0.24 * knot
      lift = 0.42 * roots + 0.3 * tangle + 0.2 * chip
      tone = 0.7 * roots + 0.42 * tangle + 0.2 * drift - 0.08
    }
    s.groove = clamp(cut)
    s.relief = s.scar + depth * (lift - 0.57 * cut)
    s.stain = tone
    s.fleck = 0
  }
}
