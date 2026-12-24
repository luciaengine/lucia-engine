import { Color, Vector3 } from 'three'
import { frame } from './surfaces.js'
import { presetHeight } from '../rules.js'
import { isTreeMesh } from './catalog.js'
import { random } from '../random.js'
import { forestFruit, forestForms } from './countries/new-zealand/forest-models.js'

const { PI, sin, cos, sqrt, abs, max, min, floor, ceil, round, hypot } = Math
const TURN = PI * (3 - sqrt(5))
const down = new Vector3(0, -1, 0)
const add = (a, b, t) => a.clone().addScaledVector(b, t)

// Fruit that defines a species but does not sit on the leaf cards: pods on
// cords, figs and jackfruit on old wood, berry clusters at the shoot tips.
// [form, site, count, fruit size in metres, colour, second colour, per cluster]
// Sizes are those of large ripe fruit. Sites: trunk = bole and heavy limbs,
// bough = heavy limbs, tip = outer shoots, twig = shoots throughout the crown.
const rows = {
  Jackfruit: ['knobbly', 'trunk', 26, 0.52, '#a9a03c', '#6f7f2c', 2],
  Chempedak: ['knobbly', 'trunk', 28, 0.4, '#c59a34', '#8f7a2a', 2],
  Durian: ['spiny', 'bough', 44, 0.3, '#96983f', '#59682a', 1],
  Breadfruit: ['round', 'tip', 34, 0.21, '#9dae48', '#74883a', 1],
  Soursop: ['soursop', 'trunk', 17, 0.21, '#86ad4f', '#4c7433', 1],
  Cherimoya: ['scaled', 'tip', 44, 0.14, '#93ad62', '#66833f', 1],
  'Sugar Apple': ['scaled', 'twig', 54, 0.07, '#b5c983', '#71904a', 1],
  Rambutan: ['hairy', 'tip', 64, 0.07, '#bd1c26', '#c98a44', 7],
  Lychee: ['bunch', 'tip', 80, 0.045, '#c8323a', '#d9775a', 13],
  Longan: ['bunch', 'tip', 64, 0.034, '#b08a4d', '#cdaa68', 17],
  Mangosteen: ['round', 'tip', 60, 0.068, '#4d1730', '#7a3446', 1],
  Guava: ['round', 'tip', 60, 0.075, '#b9c654', '#8fa83e', 1],
  'Strawberry Guava': ['round', 'tip', 90, 0.036, '#a32232', '#c2603f', 1],
  'Rose Apple': ['round', 'tip', 60, 0.05, '#e4d58c', '#d9a77c', 1],
  'Wax Apple': ['bell', 'tip', 75, 0.075, '#c62f4a', '#eaa3a0', 4],
  Cashew: ['cashew', 'tip', 110, 0.095, '#d8402b', '#e6a838', 1],
  Sapodilla: ['round', 'tip', 60, 0.075, '#8a6440', '#6e4e32', 1],
  Cupuaçu: ['pod', 'tip', 26, 0.24, '#8a5a34', '#6d4527', 1],
  'Black Sapote': ['round', 'tip', 48, 0.09, '#6e8a3b', '#4c662c', 1],
  Tamarind: ['bean', 'tip', 80, 0.13, '#8b6242', '#6e4b32', 3],
  Carob: ['bean', 'tip', 60, 0.17, '#4d2f24', '#36211b', 4],
  'Long-tail Cassia': ['bean', 'tip', 34, 0.5, '#5a4231', '#3f2d22', 1],
  'Sausage Tree': ['sausage', 'bough', 34, 0.56, '#ada07f', '#8a7c5e', 1],
  'European Rowan': ['corymb', 'tip', 95, 0.015, '#dd3b12', '#e85a1a', 26],
  'American Mountain Ash': ['corymb', 'tip', 95, 0.015, '#e0401c', '#e8641f', 26],
  'English Holly': ['axil', 'tip', 210, 0.0135, '#c5131b', '#a90e18', 9],
  'American Holly': ['axil', 'tip', 185, 0.014, '#c9191c', '#ad1119', 6],
  'Longstalk Holly': ['stalked', 'tip', 170, 0.013, '#d8161d', '#c0131a', 3],
  'Peruvian Pepper Tree': ['string', 'twig', 100, 0.011, '#d8465c', '#e88890', 20],
  'African Holly': ['axil', 'tip', 150, 0.014, '#b91c1c', '#a01717', 7],
  'Lilly Pilly': ['corymb', 'tip', 90, 0.018, '#c58fc4', '#e3c6e0', 11],
  'Broom Cluster Fig': ['figs', 'trunk', 46, 0.052, '#a83c2c', '#a3ab4c', 18],
  'African Wild Fig': ['figs', 'trunk', 60, 0.05, '#d08a3e', '#a3ab54', 15],
  'Purple-pod Cluster-leaf': ['wings', 'twig', 240, 0.046, '#8c2850', '#ad4366', 5],
  'Large-fruited Bushwillow': ['fourwing', 'tip', 150, 0.085, '#b9954f', '#9c7f3a', 2],
  'Forest Bushwillow': ['fourwing', 'tip', 120, 0.028, '#b06a46', '#c99a62', 5],
  'River Bushwillow': ['fourwing', 'tip', 115, 0.026, '#b08d4e', '#8a6c3a', 6],
  'Velvet Bushwillow': ['fourwing', 'tip', 120, 0.03, '#a5713f', '#8a5a32', 5],
  'Red Bushwillow': ['fourwing', 'tip', 115, 0.034, '#9c4c30', '#7a3a25', 5],
  Leadwood: ['fourwing', 'tip', 110, 0.022, '#c0b06a', '#a39452', 6],
  'Bushveld Red Balloon': ['balloon', 'tip', 48, 0.062, '#c4322b', '#de6a4c', 3],
  Kiaat: ['disc', 'tip', 150, 0.125, '#c9b27a', '#7c5c34', 3],
  'Round-leaved Bloodwood': ['disc', 'tip', 95, 0.06, '#a88d50', '#75582f', 4],
  'Spine-leaved Monkey Orange': ['round', 'tip', 34, 0.125, '#a9b04c', '#d39a33', 1],
  'Black Monkey Orange': ['round', 'tip', 34, 0.11, '#87a05c', '#cf9330', 1],
  'Chinese Quince': ['egg', 'tip', 30, 0.15, '#e0c03a', '#b8ac3a', 1],
  'African Baobab': ['pod', 'tip', 26, 0.24, '#8f8a55', '#6f6b3f', 1],
  ...forestFruit,
}
const specs = Object.fromEntries(
  Object.entries(rows).map(([name, [form, site, count, size, colour, second, group]]) => [
    name,
    { form, site, count, size, colour, second, group },
  ]),
)
// Share of fruiting shoots for card fruit that is not as common as apples.
export const fruitRate = { 'Annona crassiflora': 0.09, 'Sweet Cherry Tree': 0.3 }
export const fruitingTrees = Object.freeze(Object.keys(specs))

// Saplings, bare and cut trees carry no fruit. Leaves-only recipes and custom
// organs replace it.
export function treeFruit(p) {
  if (!Object.hasOwn(specs, p.species) || p.organ !== 'native' || p.season) return null
  if (p.asset || !(p.density > 0.05) || (p.cutHeight && p.cutBranches === 'clear') || (p.development ?? 1) < 0.45) return null
  if (['sapling', 'winter', 'dead', 'charred', 'pollarded', 'uprooted'].includes(p.habit)) return null
  return specs[p.species]
}

// Close-up trees already hold a pale opaque panel for solid organs. Other
// atlases reserve a few texels beside the first petiole. Every vertex of a
// fruit uses one point of that patch, so its mip level never changes.
const PATCH = 3 / 128
export const fruitPatch = (p) => !isTreeMesh(p) && !!treeFruit(p)
export function paintFruitPatch({ albedo, normal, orm }, n) {
  // Keep the transparent border texel round the tile.
  const size = ceil((5 * n) / 128)
  for (let y = 1; y <= size; y++)
    for (let x = 1; x <= size; x++) {
      const k = (y * n + x) * 4
      albedo.set([255, 255, 255, 255], k)
      normal.set([128, 128, 255, 255], k)
      orm.set([255, 130, 0, 255], k)
    }
}

// Every surface is a grid, so the mesh levels can thin it like the wood.
function brush(batch, grids, fine, flat) {
  const p = new Vector3()
  function grid(rows, cols, flags, at) {
    if (!fine) {
      rows = max(1, round(rows * 0.6))
      cols = max(cols > 2 ? 3 : 1, round(cols * 0.6))
    }
    grids.push(rows, cols, flags)
    for (let j = 0; j <= rows; j++)
      for (let i = 0; i <= cols; i++) {
        const c = at(j / rows, i / cols, j, i, p, cols)
        batch.vertex(
          p,
          down,
          flat ? PATCH : 0.85 + (0.05 * i) / cols,
          flat ? PATCH * flat : 0.6 + (0.05 * j) / rows,
          c,
        )
        if (i && j) {
          // Turn alternate quads so raised points stay pyramids, not ridges.
          const k = batch.count - 1
          if ((i + j) % 2) batch.quad(k - 1, k - cols - 2, k - cols - 1, k)
          else batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
        }
      }
  }
  const tone = new Color()
  // A cord that leaves along dir, then hangs.
  function cord(a, b, r, colour, sag = 0, sides = 4, steps = 1) {
    const axis = b.clone().sub(a).normalize(),
      ray = frame(axis)
    grid(steps, sides, 8192 | (sag ? 2 << 6 : 0), (t, u, j, i, q) => {
      q.copy(a).lerp(b, t).addScaledVector(down, -sag * 4 * t * (1 - t))
      q.addScaledVector(ray((i % sides) * ((2 * PI) / sides)), r)
      return tone.copy(colour)
    })
  }
  // Solid of revolution from its stalk end along axis. shape(t, angle, j, i)
  // returns the radius and paint(t, angle, j, i) mixes the two colours.
  function solid(base, axis, length, radius, shape, paint, a, b, rows, cols, bend = 0, least = 4) {
    const ray = frame(axis),
      side = ray(0)
    grid(rows, cols, 8192 | (3 << 6) | least, (t, u, j, i, q, n) => {
      const k = i % n,
        angle = (k * 2 * PI) / n
      const end = t === 0 || t === 1
      q.copy(base).addScaledVector(axis, length * (0.5 - 0.5 * cos(PI * t)))
      if (bend) q.addScaledVector(side, bend * length * sin(PI * t))
      q.addScaledVector(ray(angle), radius * max(0.012, end ? 0.012 : shape(t, angle, j, k)))
      return tone.copy(a).lerp(b, max(0, min(1, paint(t, angle, j, k))))
    })
  }
  // A thin papery wing between two edges.
  function sheet(base, axis, side, normal, length, width, colour, edge, cup = 0) {
    grid(length < 0.09 ? 4 : 7, 2, 3 << 6, (t, u, j, i, q) => {
      const x = u * 2 - 1
      const w = width * (0.06 + 0.94 * sin(PI * (0.04 + 0.92 * t)) ** 0.62)
      q.copy(base).addScaledVector(axis, length * t).addScaledVector(side, x * w)
      q.addScaledVector(normal, cup * width * (x * x + 0.4 * sin(5 * t)))
      return tone.copy(colour).lerp(edge, abs(x))
    })
  }
  return { cord, solid, sheet }
}

const egg = (t) => sin(PI * t) ** 0.92
const ball = (t) => sin(PI * t)
const drupe = (b, base, axis, r, a, c, i, rows = 4, cols = 6) =>
  b.solid(base, axis, 2 * r, r, ball, () => ((i * 0.618) % 1) ** 2, a, c, rows, cols, 0, 3)

const forms = {
  ...forestForms,
  // Checkered rows of raised points. The amplitude ranges from the low,
  // close warts of a jackfruit to the pyramidal thorns of a durian.
  knobbly: (b, s) => {
    const len = s.size * (0.72 + 0.36 * s.rng())
    s.hang(s.size * (0.18 + 0.3 * s.rng()), s.size * 0.028)
    const lean = 0.07 * (s.rng() - 0.5)
    b.solid(s.tip, s.axis, len, len * 0.29,
      (t, a, j, i) => egg(t) * (1 + 0.09 * cos(2 * a + s.phase) + ((i + j) % 2 ? 0.055 : -0.055)),
      (t, a, j, i) => ((i + j) % 2 ? 0 : 0.85), s.a, s.b, 16, 22, lean, 6)
  },
  spiny: (b, s) => {
    const len = s.size * (0.82 + 0.25 * s.rng())
    s.hang(s.size * 0.75, s.size * 0.032)
    b.solid(s.tip, s.axis, len, len * 0.4,
      (t, a, j, i) => egg(t) * ((i + j) % 2 ? 1.17 : 0.84),
      (t, a, j, i) => ((i + j) % 2 ? 0 : 0.95), s.a, s.b, 13, 20, 0, 6)
  },
  soursop: (b, s) => {
    const len = s.size * (0.78 + 0.34 * s.rng())
    s.hang(s.size * 0.34, s.size * 0.045)
    // Broad shoulders, a blunt lower point and short soft spines.
    b.solid(s.tip, s.axis, len, len * 0.4,
      (t, a, j, i) => egg(t) * (1.12 - 0.34 * t) * (1 + 0.07 * cos(a + s.phase)) *
        ((i + j) % 2 ? 1.05 : 0.97),
      (t, a, j, i) => ((i + j) % 2 ? 0.9 : 0.1), s.a, s.b, 15, 18, 0.04, 6)
    if (s.fine) {
      const ray = frame(s.axis)
      for (let k = 0; k < 60; k++) {
        const t = 0.08 + 0.84 * ((k + 0.5) / 60), out = ray(k * TURN)
        const q = add(add(s.tip, s.axis, len * (0.5 - 0.5 * cos(PI * t))), out, len * 0.385 * egg(t) * (1.12 - 0.34 * t))
        b.hair(q, out.clone().addScaledVector(s.axis, 0.45).normalize(), out.clone().cross(s.axis), len * 0.1, len * 0.028, s.b, s.b)
      }
    }
  },
  // Rounded segments with dark grooves between them.
  scaled: (b, s) => {
    const len = s.size * (0.85 + 0.25 * s.rng())
    s.hang(s.size * (s.site === 'twig' ? 0.2 : 0.42), s.size * 0.045)
    b.solid(s.tip, s.axis, len, len * 0.52,
      (t, a, j, i) => egg(t) * (1.09 - 0.24 * t) * ((i + j) % 2 ? 1.07 : 0.92),
      (t, a, j, i) => ((i + j) % 2 ? 0 : 1), s.a, s.b, 10, 14, 0, 5)
  },
  round: (b, s) => {
    const len = s.size * (0.85 + 0.25 * s.rng()), ripe = s.rng()
    s.hang(s.size * 0.4, s.size * 0.05)
    b.solid(s.tip, s.axis, len, len * 0.5,
      (t) => ball(t), (t, a) => 0.5 * ripe + 0.45 * (1 - t) * (0.6 + 0.4 * cos(a + s.phase)),
      s.a, s.b, 8, 12, 0, 5)
    b.solid(add(s.tip, s.axis, len * 0.965), s.axis, len * 0.055, len * 0.11, () => 1, () => 1,
      s.wood, s.wood, 2, 5, 0, 3)
  },
  egg: (b, s) => {
    const len = s.size * (0.85 + 0.25 * s.rng())
    s.hang(s.size * 0.12, s.size * 0.03)
    b.solid(s.tip, s.axis, len, len * 0.36, egg, (t, a) => 0.8 - t + 0.15 * cos(3 * a),
      s.a, s.b, 9, 12, 0, 5)
  },
  pod: (b, s) => {
    const len = s.size * (0.85 + 0.25 * s.rng())
    s.hang(s.size * 0.42, s.size * 0.035)
    b.solid(s.tip, s.axis, len, len * 0.29,
      (t, a) => sin(PI * t) ** 0.7 * (1 + 0.035 * cos(5 * a)),
      (t, a, j, i) => 0.35 + 0.3 * sin(i * 7 + j * 11), s.a, s.b, 10, 12, 0, 5)
  },
  bell: (b, s) => {
    const n = round(s.group * (0.7 + 0.6 * s.rng()))
    s.hang(s.size * 0.5, s.size * 0.035)
    for (let i = 0; i < n; i++) {
      const len = s.size * (0.8 + 0.3 * s.rng())
      const ax = s.fan(i, n, 0.75)
      const foot = add(s.tip, ax, s.size * 0.32)
      b.cord(s.tip, foot, s.size * 0.02, s.wood)
      // The broad end is hollow round the four dark calyx points.
      b.solid(foot, ax, len, len * 0.46,
        (t, a) => (t < 0.93 ? 0.14 + 0.9 * sin(PI * 0.5 * min(1, t * 1.24)) ** 1.4 : 0.62) *
          (1 + 0.05 * cos(4 * a)),
        (t) => (1 - t) ** 1.6, s.a, s.b, 8, 10, 0, 5)
      b.solid(add(foot, ax, len * 0.96), ax, len * 0.08, len * 0.2, () => 1, () => 0,
        s.wood, s.wood, 2, 5, 0, 3)
    }
  },
  cashew: (b, s) => {
    const len = s.size * (0.85 + 0.3 * s.rng()), ripe = s.rng()
    s.hang(s.size * 0.9, s.size * 0.035)
    b.solid(s.tip, s.axis, len, len * 0.36,
      (t) => (0.42 + 0.62 * t) * sin(PI * t) ** 0.42,
      (t) => (ripe > 0.62 ? 0.9 : 0.55 * (1 - t)), s.a, s.b, 8, 11, 0, 5)
    // The kidney-shaped nut hangs crosswise from the swollen stalk.
    const side = frame(s.axis)(s.phase)
    b.solid(add(add(s.tip, s.axis, len * 1.05), side, -len * 0.24), side, len * 0.48, len * 0.15,
      egg, () => 0.3, s.nut, s.wood, 6, 7, -0.18, 4)
  },
  star: (b, s) => {
    const n = 1 + floor(s.group * s.rng())
    s.hang(s.size * 0.35, s.size * 0.02)
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 0.5)
      b.solid(s.tip, ax, s.size * (0.85 + 0.25 * s.rng()), s.size * 0.31,
        (t, a, j, i) => egg(t) * (i % 2 ? 0.47 : 1), (t, a, j, i) => (i % 2 ? 0.75 : 0.1),
        s.a, s.b, 7, 10, 0, 10)
    }
  },
  hairy: (b, s) => {
    s.hang(s.size * 0.9, s.size * 0.05)
    const n = round(s.group * (0.7 + 0.6 * s.rng()))
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 1), r = s.size * 0.42
      const foot = add(add(s.tip, down, (i / n) * s.size * 1.5), ax, s.size * 0.4)
      b.cord(add(s.tip, down, (i / n) * s.size * 1.2), foot, s.size * 0.025, s.wood, 0, 3)
      b.solid(foot, ax, 2.2 * r, r, ball, () => 0.1, s.a, s.b, 5, 7)
      const ray = frame(ax)
      for (let k = 0; k < 22; k++) {
        const z = 1 - (2 * (k + 0.5)) / 22, w = sqrt(1 - z * z)
        const out = ray(k * TURN).multiplyScalar(w).addScaledVector(ax, z)
        const root = add(add(foot, ax, 1.1 * r), out, 0.9 * r)
        const side = out.clone().cross(ax).normalize()
        b.hair(root, out, side, r * 0.9, r * 0.1, s.a, s.b)
      }
    }
  },
  bunch: (b, s) => {
    const n = round(s.group * (0.7 + 0.6 * s.rng()))
    const drop = s.size * sqrt(n) * 1.15
    s.hang(drop, s.size * 0.06)
    for (let i = 0; i < n; i++) {
      const t = (i + 0.5) / n
      const node = add(s.root, s.tip.clone().sub(s.root), 0.35 + 0.65 * t)
      const ax = s.fan(i, 7, 1.3)
      const foot = add(node, ax, s.size * (0.75 + 0.5 * (i % 2)))
      b.cord(node, foot, s.size * 0.03, s.wood, 0, 3)
      drupe(b, foot, ax, s.size * 0.5, s.a, s.b, i, 5, 7)
    }
  },
  // Flat-topped heads of small pomes above a forked stalk.
  corymb: (b, s) => {
    const n = round(s.group * (s.fine ? 1 : 0.66) * (0.7 + 0.5 * s.rng()))
    const reach = s.size * sqrt(n) * 1.05
    s.hang(reach * 0.75, s.size * 0.09)
    for (let i = 0; i < n; i++) {
      const t = sqrt((i + 0.5) / n)
      const q = add(s.tip, s.level(i * TURN + s.phase), reach * t).addScaledVector(down, reach * (0.62 * t * t - 0.35))
      if (i % 3 === 0) b.cord(s.tip, q, s.size * 0.06, s.wood, 0, 3)
      drupe(b, q, down, s.size * 0.54, s.a, s.b, i, 3, 4)
    }
  },
  // Short-stalked berries packed round a leafy node.
  axil: (b, s) => {
    const n = round(s.group * (0.6 + 0.7 * s.rng()))
    for (let i = 0; i < n; i++) {
      const out = s.level(i * TURN + s.phase)
      out.y = 0.7 * cos(i * 2.1)
      const q = add(s.root, out.normalize(), s.size * (0.75 + 0.22 * (i % 4)))
      q.y -= s.size * 1.1
      if (i % 2) b.cord(s.root, q, s.size * 0.07, s.wood, 0, 3)
      drupe(b, q, down, s.size * 0.52, s.a, s.b, i, 4, 6)
    }
  },
  stalked: (b, s) => {
    const n = round(s.group * (0.7 + 0.6 * s.rng()))
    for (let i = 0; i < n; i++) {
      const q = add(s.root, s.fan(i, n, 0.7), s.size * (3.4 + 1.6 * s.rng()))
      b.cord(s.root, q, s.size * 0.07, s.wood, 0, 3)
      drupe(b, q, down, s.size * 0.55, s.a, s.b, i, 5, 7)
    }
  },
  string: (b, s) => {
    const n = round(s.group * (s.fine ? 1 : 0.66) * (0.7 + 0.5 * s.rng()))
    const drop = s.size * n * 0.62
    s.hang(drop, s.size * 0.08)
    for (let i = 0; i < n; i++) {
      const t = (i + 0.4) / n
      const node = add(s.root, s.tip.clone().sub(s.root), t)
      const q = add(node, s.level(i * TURN + s.phase), s.size * (2.1 - 1.4 * t))
      drupe(b, q, down, s.size * 0.5, s.a, s.b, i, 3, 4)
    }
  },
  // Leafless, branched stalks from old wood, loaded with figs.
  figs: (b, s) => {
    const arms = 3, each = round((s.group / arms) * (0.7 + 0.6 * s.rng()))
    s.hang(s.size * 3.2, s.size * 0.17)
    for (let a = 0; a < arms; a++) {
      const from = add(s.root, s.tip.clone().sub(s.root), 0.45 + 0.27 * a)
      const end = add(from, s.level(a * TURN + s.phase).multiplyScalar(0.72).add(s.out.clone().multiplyScalar(0.3)), s.size * 4.2)
      end.y -= s.size * (2.4 + 2 * s.rng())
      b.cord(from, end, s.size * 0.1, s.wood, 0, 4)
      for (let i = 0; i < each; i++) {
        const node = from.clone().lerp(end, 0.2 + (0.8 * (i + 0.7)) / each)
        const ax = s.level(i * TURN + a).addScaledVector(down, 0.5).normalize()
        const ripe = (i * 0.618 + a * 0.37 + s.phase) % 1
        b.solid(add(node, ax, s.size * 0.12), ax, s.size, s.size * 0.52,
          (t) => (0.45 + 0.6 * t) * sin(PI * t) ** 0.55, () => (ripe > 0.5 ? 0.95 : 0.1), s.a, s.b, 5, 7)
      }
    }
  },
  wings: (b, s) => {
    const n = round(s.group * (0.6 + 0.8 * s.rng()))
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 2.1), len = s.size * (0.8 + 0.35 * s.rng())
      const foot = add(add(s.root, down, i * s.size * 0.12), ax, s.size * 0.3)
      b.cord(s.root, foot, s.size * 0.022, s.wood, 0, 3)
      const side = frame(ax)(s.phase + i * 2.2)
      const nrm = ax.clone().cross(side)
      b.sheet(foot, ax, side, nrm, len, len * 0.36, i % 2 ? s.a : s.b, s.b, 0.16)
      // The seed body thickens the middle of the wing.
      if (s.fine) b.solid(add(foot, ax, len * 0.18), ax, len * 0.6, len * 0.075, egg, () => 0, s.dark, s.a, 3, 3)
    }
  },
  fourwing: (b, s) => {
    const n = round(s.group * (0.7 + 0.6 * s.rng()))
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 0.85), len = s.size * (0.85 + 0.3 * s.rng())
      const foot = add(add(s.root, down, i * s.size * 0.18), ax, s.size * 0.32)
      b.cord(s.root, foot, s.size * 0.022, s.wood, 0, 3)
      b.solid(foot, ax, len, len * 0.43,
        (t, a, j, i) => sin(PI * t) ** 0.5 * (i % 2 ? 0.17 : 1), (t, a, j, i) => (i % 2 ? 1 : 0),
        s.a, s.b, s.size < 0.06 ? 4 : 6, 8, 0, 8)
    }
  },
  // Three inflated, keeled lobes narrowing to a point.
  balloon: (b, s) => {
    const n = 1 + floor(s.group * s.rng())
    s.hang(s.size * 0.45, s.size * 0.035)
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 0.6), len = s.size * (0.85 + 0.3 * s.rng())
      const foot = add(s.tip, ax, s.size * 0.3)
      b.cord(s.tip, foot, s.size * 0.025, s.wood, 0, 3)
      b.solid(foot, ax, len, len * 0.46,
        (t, a) => sin(PI * t ** 0.6) * (0.86 + 0.24 * cos(3 * a)),
        (t, a) => 0.3 + 0.35 * cos(3 * a) + 0.25 * t, s.a, s.b, 8, 12, 0, 6)
    }
  },
  disc: (b, s) => {
    const n = 1 + floor(s.group * s.rng())
    s.hang(s.size * 0.4, s.size * 0.025)
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 0.75), len = s.size * (0.85 + 0.25 * s.rng())
      const ray = frame(ax), a = s.phase + i * 2.2
      const nrm = ray(a + PI / 2)
      b.sheet(s.tip, ax, ray(a), nrm, len, len * 0.5, s.a, s.a, 0.12)
      // Bristles make the seed case look dark and much thicker than the wing.
      b.solid(add(add(s.tip, ax, len * 0.5), nrm, -len * 0.12), nrm, len * 0.24, len * 0.21,
        (t, q, j, i) => ball(t) * ((i + j) % 2 ? 1.12 : 0.9), () => 1, s.a, s.b, 4, 12, 0, 6)
    }
  },
  bean: (b, s) => {
    const n = max(1, round(s.group * (0.6 + 0.8 * s.rng())))
    s.hang(s.size * 0.2, s.size * 0.02)
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 0.42), len = s.size * (0.7 + 0.45 * s.rng())
      const slim = s.size > 0.4 ? 0.026 : 0.075
      b.solid(s.tip, ax, len, len * slim,
        (t, a) => sin(PI * t) ** 0.3 * (0.75 + 0.3 * cos(2 * a)) * (1 + (s.size > 0.4 ? 0 : 0.12 * sin(t * 26))),
        (t) => 0.5 + 0.4 * sin(t * 31), s.a, s.b, 9, 6, 0.1 * (s.rng() - 0.5) + 0.05, 4)
    }
  },
  // Heavy fruit well below the branch on a rope-like stalk.
  sausage: (b, s) => {
    const len = s.size * (0.75 + 0.4 * s.rng())
    s.hang(s.size * (2.2 + 3 * s.rng()), s.size * 0.022, 0.02)
    b.solid(s.tip, s.axis, len, len * 0.125, (t) => sin(PI * t) ** 0.4,
      (t, a, j, i) => 0.4 + 0.4 * sin(5 * i + 3 * j), s.a, s.b, 10, 12, 0.03, 5)
  },
}

// Append after detailed blades, in the layout of the seasonal clusters.
export function growFruit(batch, p, { tips, limbs, wood }) {
  const spec = treeFruit(p)
  if (!spec) return null
  const rng = random(p.seed + 60607)
  const fine = p.detail === 'closeup'
  const scale = min(1, max(0.3, p.height / presetHeight(p.species)))
  const sites = spec.site === 'tip' || spec.site === 'twig' ? outerTips(p, tips, spec) : oldWood(p, limbs, wood, spec, rng)
  if (!sites.length) return null
  const grids = [], mounts = []
  const first = batch.count, firstTriangle = batch.triangles
  // The epiphyte strip compresses the leaf atlas into its lower seven eighths.
  const shrink = p.epiphytes ? 0.875 : 1
  const b = brush(batch, grids, fine, isTreeMesh(p) ? 0 : shrink)
  b.hair = (root, out, side, len, w, a, c) => {
    grids.push(1, 1, 4096)
    const k = batch.count, u = isTreeMesh(p) ? 0.875 : PATCH
    for (const [t, x, colour] of [[0, -1, a], [0, 1, a], [1, -0.15, c], [1, 0.15, c]])
      batch.vertex(add(root, out, len * t).addScaledVector(side, w * x).addScaledVector(down, len * 0.2 * t), out,
        u, u === PATCH ? PATCH * shrink : 0.625, colour)
    batch.quad(k, k + 1, k + 3, k + 2)
  }
  const a = new Color(spec.colour), c = new Color(spec.second)
  // A little larger than life, like the leaves beside them.
  const size = spec.size * scale * (spec.size < 0.03 ? 1.6 : spec.size < 0.15 ? 1.4 : 1.2)
  const wood0 = new Color('#6b5638'), nut = new Color('#7f8468')
  for (const { base: twig, out, branch, t, extra, clear } of sites) {
    // Thin out the distant models instead of dropping every tip fruit.
    const keep = spec.size >= 0.06 && mounts.length % 3 === 0
    mounts.push({ branch, t, keep, start: batch.count, gridStart: grids.length })
    let base = twig
    if (clear) {
      // Rowan heads stand among the end leaves. Everything else hangs.
      const fall = spec.form === 'corymb' ? -0.06 : 0.12 + 0.22 * rng()
      base = add(add(twig, out, clear * 0.3), down, clear * fall)
      b.cord(twig, base, min(size * 0.05, 0.004 + clear * 0.008), wood0, 0, 3)
    }
    const phase = rng() * 2 * PI
    const s = {
      ...spec,
      size,
      a, b: c, wood: wood0, nut, dark: a.clone().multiplyScalar(0.92),
      fine, rng, phase, out, root: base, tip: base,
      axis: new Vector3(0.12 * cos(phase), -1, 0.12 * sin(phase)).normalize(),
      level: (x) => new Vector3(cos(x), 0, sin(x)),
      fan(i, n, spread) {
        const w = n === 1 ? 0.12 : spread * sqrt((i % 7 + 0.6) / min(n, 7))
        return new Vector3(cos(phase + i * TURN) * w, -1, sin(phase + i * TURN) * w).normalize()
      },
      // Leave the bark at right angles, then hang by the fruit's weight.
      hang(drop, r, sag = 0) {
        s.tip = add(base, down, drop).addScaledVector(out, extra)
        b.cord(base, s.tip, r, wood0, extra * 0.25 + sag * drop, 5, extra ? 3 : 1)
      },
    }
    forms[spec.form](b, s)
  }
  // The panel itself moves with the rest of the atlas.
  if (shrink < 1 && isTreeMesh(p)) for (let i = first; i < batch.count; i++) batch.uv[2 * i + 1] *= shrink
  normals(batch, first, firstTriangle, grids)
  return { first, grids, mounts }
}

// Prefer shoots at the edge of the crown, and spread them round it evenly.
function outerTips(p, tips, { count, site }) {
  if (!tips.length) return []
  if (site === 'twig') {
    // Short stalks among the leaves. The lowest strands stay clear.
    const all = tips.filter(({ base }) => base.y > 0.24 * p.height), n = min(count, all.length)
    return Array.from({ length: n }, (_, k) => {
      const { base, branch } = all[floor(((k + 0.5) * all.length) / n)]
      return { base, out: new Vector3(base.x, 0, base.z).normalize(), branch, extra: 0, clear: 0 }
    })
  }
  // Compare each shoot with the widest one in its own height band and bearing.
  const bin = ({ x, y, z }) =>
    12 * floor((8 * y) / p.height) + floor((Math.atan2(z, x) / PI + 1) * 5.99)
  const widest = new Map()
  for (const { base } of tips)
    widest.set(bin(base), max(widest.get(bin(base)) ?? 0, hypot(base.x, base.z)))
  const ranked = tips
    .map((tip, i) => ({ tip, i, reach: hypot(tip.base.x, tip.base.z) - widest.get(bin(tip.base)) }))
    .sort((m, n) => n.reach - m.reach || m.i - n.i)
  const n = min(count, tips.length)
  const outer = ranked.slice(0, max(n, ceil(tips.length * 0.3))).sort((m, n) => m.i - n.i)
  // Leaves are drawn larger than life. Hang the fruit clear of the end tuft.
  const clear = p.height * 0.1 * p.leafSize
  return Array.from({ length: n }, (_, k) => {
    const { base, branch } = outer[floor(((k + 0.5) * outer.length) / n)].tip
    const out = new Vector3(base.x, 0, base.z).normalize()
    return { base, out, branch, extra: 0, clear }
  })
}

// Read the finished bark surface, so a stalk starts on it even where the
// trunk is fluted. Fruit on a limb hangs from the underside.
function oldWood(p, limbs, wood, { site, count, size, form }, rng) {
  const sites = [], v = new Vector3(), c = new Vector3()
  const trunk = limbs[0], boughs = limbs.slice(1).filter((limb) => limb.path.at(-1).y > 0.2 * p.height)
  const onTrunk = site === 'trunk' ? round(count * 0.45) : 0
  for (let k = 0; k < count; k++) {
    const bole = k < onTrunk || !boughs.length
    if (bole && site !== 'trunk') break
    const limb = bole ? trunk : boughs[floor((((k - onTrunk) * 0.618034 + rng() * 0.05) % 1) * boughs.length)]
    if (!limb) continue
    const t = bole
      ? 0.17 + 0.5 * ((k + 0.6 * rng()) / max(1, onTrunk))
      : form === 'sausage' ? 0.42 + 0.5 * rng() : 0.12 + 0.42 * rng()
    const { start, sides, segments, path, branch } = limb
    const row = max(1, min(segments - 1, round(t * segments)))
    const at = (s) => v.fromArray(wood.pos, 3 * (start + row * (sides + 1) + s))
    c.set(0, 0, 0)
    for (let s = 0; s < sides; s++) c.add(at(s))
    c.divideScalar(sides)
    let pick = floor(rng() * sides)
    if (!bole) {
      // Stay clear of the exact underside, where fruit would hide in shade.
      let low = Infinity
      const lean = (rng() - 0.5) * 1.1
      for (let s = 0; s < sides; s++) {
        const d = at(s).sub(c).normalize()
        const score = d.y + lean * (d.x + d.z)
        if (score < low) [low, pick] = [score, s]
      }
    }
    const base = at(pick).clone(), out = base.clone().sub(c)
    const radius = out.length()
    if (radius < 1e-5) continue
    out.divideScalar(radius)
    if (base.y < size * 2 + 0.25) continue
    base.addScaledVector(out, -0.25 * min(radius, 0.05))
    out.y = max(0, out.y)
    sites.push({ base, out, branch, t: row / segments, extra: size * (bole ? (form === 'soursop' ? 0.62 : 0.36) : 0.12) * (0.8 + 0.4 * rng()) })
  }
  return sites
}

// Smooth each grid by itself and weld the first and last column of tubes.
function normals(batch, first, triangle, grids) {
  const { pos, nor, idx } = batch
  nor.fill(0, first * 3, batch.count * 3)
  const a = new Vector3(), b = new Vector3(), c = new Vector3()
  for (let i = triangle * 3; i < batch.triangles * 3; i += 3) {
    a.fromArray(pos, idx[i] * 3)
    b.fromArray(pos, idx[i + 1] * 3).sub(a)
    c.fromArray(pos, idx[i + 2] * 3).sub(a)
    b.cross(c)
    for (let k = 0; k < 3; k++) {
      nor[idx[i + k] * 3] += b.x
      nor[idx[i + k] * 3 + 1] += b.y
      nor[idx[i + k] * 3 + 2] += b.z
    }
  }
  let start = first
  for (let k = 0; k < grids.length; k += 3) {
    const rows = grids[k], cols = grids[k + 1]
    for (let j = 0; j <= rows; j++) {
      const l = (start + j * (cols + 1)) * 3, r = l + cols * 3
      if (grids[k + 2] & 8192)
        for (let x = 0; x < 3; x++) nor[l + x] = nor[r + x] = nor[l + x] + nor[r + x]
      for (let i = 0; i <= cols; i++) a.fromArray(nor, l + 3 * i).normalize().toArray(nor, l + 3 * i)
    }
    start += (rows + 1) * (cols + 1)
  }
}
