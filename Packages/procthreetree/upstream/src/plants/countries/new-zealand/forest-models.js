import { Color, Vector3 } from 'three'

// Flowers and fruit of the lowland forest trees, merged into the shared
// tables of tree-flowers.js and plants/tree-fruit.js.
// prettier-ignore
export const forestFlowers = {
  // Waxy bells on long wands that hang straight from the bole and old limbs.
  Kohekohe: {head: 'spike', kind: 'bell', colour: '#e8f3d2', n: [18, 46], f: .046, r: .085, from: .08, lean: -.1, leanTip: -.6, taper: .45, long: 1.5,
    throat: .74, lip: 1.15, waist: .5, lobe: .85, stalk: '#a3ad72', stemWidth: .01, size: 1.75, per: 0, wood: 8, trunk: 48, pose: 'plumb', light: 2.1, far: {around: 8, n: [16, 16], f: .056, r: .02, throat: .84, lip: 1}},
  // Stout mauve fingers spread from the ring just under the crownshaft.
  Nīkau: {head: 'mop', colour: '#b0607f', shades: ['#b0607f', '#c98a9f', '#9a4a6c'], n: [18, 26], steps: 20, f: .028, r: .78, sag: .85, stem: .16, stemWidth: .05,
    stalk: '#dcd2a8', size: 2.1, per: 0, apex: 5, apexAt: [.84, .85], pose: 'out', light: 1.25},
  Whau: {head: 'flat', kind: 'open', style: 'round', colour: '#fdfdf8', petals: 5, wide: .5, cup: .22, fold: .3, n: [7, 15], f: .12, r: .27, rise: .2, stem: .72,
    boss: '#e8c33c', bossSize: .2, stamens: [6, 30], stamen: .34, stamenSpread: .34, filament: '#f6e9a0', anther: '#e9b92e', stalk: '#8fa05c',
    size: 1.7, per: 1.7, pose: 'up', light: 1.5, far: {n: [6, 6], stamens: [0, 0]}},
  Houhere: {head: 'ball', kind: 'open', style: 'strap', colour: '#ffffff', petals: 5, wide: .27, cup: .16, curl: -.2, n: [7, 10], f: .24, r: .38, stem: .1, cover: .7,
    boss: '#f1efd2', bossSize: .12, stamens: [0, 12], stamen: .3, stamenSpread: .16, filament: '#ffffff', anther: '#e9d5c4', stalk: '#9aa878',
    size: 1.15, per: 2, along: [.3, 1], outer: .5, pose: 'out', light: 1.2, far: {style: 'claw', wide: .3, n: [4, 4], f: .4, stamens: [0, 0], boss: undefined}},
  Ribbonwood: {head: 'cone', kind: 'floret', colour: '#d7d98c', shades: ['#dfe0a0', '#cdd27c', '#e4deaa'], n: [70, 96], f: .032, r: .3, from: .1, lean: .1,
    wide: .42, cup: .3, stalk: '#a5ab62', size: 2.1, per: .58, along: [.5, 1], outer: .5, pose: 'droop', light: 1.5, far: {n: [26, 26], f: .046}},
  Marbleleaf: {head: 'flat', kind: 'open', style: 'point', colour: '#fbfbef', petals: 5, wide: .3, cup: .1, n: [14, 30], f: .085, r: .42, rise: .22, stem: .3,
    boss: '#d9d58c', bossSize: .2, stalk: '#9b9c60', size: 1.3, per: .7, outer: .5, pose: 'out', light: 1.4, far: {n: [10, 10], f: .13, boss: undefined}},
  Wineberry: {head: 'cone', kind: 'open', style: 'notch', colour: '#c9506f', shades: ['#d4607c', '#b63a5c', '#e08a9c'], petals: 4, wide: .42, cup: .55, n: [34, 80], f: .062, r: .34,
    from: .14, lean: .2, stalk: '#a8455a', size: 1.3, per: .6, along: [.4, 1], outer: .4, pose: 'out', light: 1.1, far: {kind: 'floret', petals: 5, n: [26, 26], f: .062}},
  // A swollen tube with four sharp reflexed sepals hangs from a slender stalk.
  Kōtukutuku: {head: 'flat', n: [3, 4], r: .3, rise: .12, kind: 'open', style: 'point', colour: '#c42a58', shades: ['#c42a58', '#96307a', '#86a840', '#d0406a'], petals: 4, wide: .27, cup: .12, curl: -.5, fold: .3, tube: 1.2, bore: .24, f: .26, stem: .22,
    stemWidth: .014, stamens: [3, 8], stamen: .8, stamenSpread: .16, filament: '#8a4a9a', anther: '#3d55b0', stalk: '#8d5a48',
    size: 1.25, per: .7, wood: 24, along: [.1, .95], outer: .3, pose: 'plumb', light: 1.5, far: {stamens: [0, 0]}},
  'Five Finger': {head: 'cone', kind: 'fruit', colour: '#3a2038', shades: ['#3b1f3a', '#542a45', '#2c1a2c'], n: [44, 90], f: .04, r: .46, from: .4, lean: .4,
    sides: [5, 7], stalk: '#6d3f52', stemWidth: .02, size: 1.1, per: .4, outer: .4, pose: 'up'},
  Patē: {head: 'mop', colour: '#c48aa0', shades: ['#ecc9cf', '#c07a96', '#8a3f68', '#f2dfd6', '#73345c'], n: [10, 15], steps: 20, coarse: 9, f: .006, berries: .02, r: .85, sag: .75, stem: .22, stemWidth: .014,
    far: {berries: .03, f: .008},
    stalk: '#a8a070', size: 2.3, per: .6, along: [.85, 1], outer: .85, pose: 'out', light: 1.7},
  Kāpuka: {head: 'cone', kind: 'floret', colour: '#c5cc7a', n: [24, 60], f: .05, r: .24, from: .15, lean: .3, wide: .4, stalk: '#99a552', size: .55, per: .15, outer: .5, pose: 'up'},
  Puka: {head: 'mop', colour: '#7f9a46', shades: ['#7f9e44', '#5f8036', '#92a852'], n: [13, 17], steps: 8, coarse: 6, f: .012, berries: .047, r: .52, sag: -.35, stem: .38,
    stalk: '#a9ad62', stemWidth: .024, size: 1.35, per: .6, outer: .4, pose: 'up', light: 1.35},
  Tarata: {head: 'flat', kind: 'open', style: 'strap', colour: '#f3ecae', petals: 5, wide: .22, cup: .3, curl: -.8, n: [18, 34], f: .12, r: .36, rise: .34, stem: .22,
    boss: '#d9c84a', bossSize: .14, stalk: '#a9b45c', size: .8, per: .65, outer: .6, pose: 'up', light: 1.5, far: {style: 'claw', n: [13, 13], f: .14, boss: undefined}},
  Kōhūhū: {kind: 'open', style: 'round', colour: '#3c1420', petals: 5, wide: .36, cup: .75, curl: -1.5, f: .42, stem: .22, boss: '#d8b04a', bossSize: .13, bossHeight: .4, bossAt: .4,
    stalk: '#7f8a50', size: .2, per: 1.3, along: [.2, .95], pose: 'out', far: {style: 'claw', boss: undefined}},
}

// [form, site, count, fruit size in metres, colour, second colour, per cluster]
// prettier-ignore
export const forestFruit = {
  Tītoki: ['aril', 'tip', 120, .023, '#d32218', '#7a5a34', 4],
  'Black Maire': ['axil', 'tip', 120, .013, '#b5342a', '#cf8a2c', 5],
  Whau: ['burr', 'tip', 24, .034, '#6b4f2e', '#9a7a48', 7],
  Māhoe: ['axil', 'twig', 140, .0105, '#5644b4', '#8b80d8', 9],
  Pukatea: ['axil', 'tip', 60, .012, '#7c8a48', '#a59b5a', 3],
}

const { PI, sin, cos, sqrt, max, min } = Math
const add = (a, b, t) => a.clone().addScaledVector(b, t)
const seed = new Color('#15100f'),
  bract = new Color('#8a6b45')
// Two unit vectors across an axis.
function across(axis) {
  const u = new Vector3().crossVectors(axis, Math.abs(axis.x) < 0.9 ? new Vector3(1, 0, 0) : new Vector3(0, 1, 0)).normalize()
  const w = new Vector3().crossVectors(axis, u)
  return (a) => u.clone().multiplyScalar(cos(a)).addScaledVector(w, sin(a))
}

export const forestForms = {
  // A split brown capsule holds a pitted scarlet cup with one black seed.
  aril: (b, s) => {
    const n = max(2, Math.round(s.group * (0.6 + 0.7 * s.rng())))
    s.hang(s.size * 0.8, s.size * 0.07)
    for (let i = 0; i < n; i++) {
      const ax = s.fan(i, n, 1.5)
      const foot = add(add(s.tip, new Vector3(0, -1, 0), s.size * 0.35 * i), ax, s.size * (0.7 + 0.3 * (i % 2)))
      b.cord(add(s.tip, new Vector3(0, -1, 0), s.size * 0.3 * i), foot, s.size * 0.05, bract, 0, 3)
      b.solid(foot, ax, s.size * 0.62, s.size * 0.46, (t) => sin(PI * min(0.62, t)) ** 0.7, () => 0.3, bract, s.b, 3, 6)
      b.solid(add(foot, ax, s.size * 0.18), ax, s.size * 0.8, s.size * 0.43,
        (t, a, j, k) => sin(PI * t) ** 0.8 * ((j + k) % 2 ? 1.06 : 0.92), () => 0, s.a, s.a, 4, 7)
      b.solid(add(foot, ax, s.size * 0.66), ax, s.size * 0.56, s.size * 0.33, (t) => sin(PI * t), () => 0, seed, seed, 3, 6)
    }
  },
  // Round capsules covered in stiff bristles, held in a loose open cluster.
  burr: (b, s) => {
    const n = max(3, Math.round(s.group * (0.7 + 0.6 * s.rng())))
    const spread = s.size * sqrt(n) * 0.85
    s.hang(s.size * 0.5, s.size * 0.07)
    for (let i = 0; i < n; i++) {
      const w = s.level(i * 2.4 + s.phase), q = sqrt((i + 0.5) / n)
      const at = add(s.tip, w, spread * q)
      at.y += s.size * (0.9 - 0.7 * q)
      const ax = w.clone().multiplyScalar(0.6 * q).add(new Vector3(0, 1, 0)).normalize()
      b.cord(s.tip, at, s.size * 0.045, s.wood, 0, 3)
      const r = s.size * 0.3
      b.solid(at, ax, 2 * r, r, (t) => sin(PI * t), () => 0, s.a, s.a, 5, 7)
      const ray = across(ax), spikes = s.fine ? 46 : 16
      for (let k = 0; k < spikes; k++) {
        const z = 1 - (2 * (k + 0.5)) / spikes
        const out = ray(k * 2.39996).multiplyScalar(sqrt(1 - z * z)).addScaledVector(ax, z)
        const root = add(add(at, ax, r), out, 0.86 * r)
        b.hair(root, out, out.clone().cross(ax).normalize(), r * 0.95, r * (s.fine ? 0.09 : 0.17), s.a, s.b)
      }
    }
  },
}

// A palm trunk that ends in a crownshaft: { from, swell, top, colour }. The
// sheaths bulge just above the last leaf scar and narrow to the frond bases.
export function shaftRadius({ from, swell, top }, t) {
  const bole = 0.86 + 0.3 * (1 - t) ** 9
  if (t < from) return bole
  const u = (t - from) / (1 - from)
  const rise = min(1, u / 0.2)
  const lip = rise * rise * (3 - 2 * rise)
  const body = swell + (top - swell) * u ** 1.5
  return bole + (body - bole) * lip
}
export function shaftTint(c, { from, colour }, t, angle) {
  if (t < from) return
  const u = (t - from) / (1 - from)
  // The overlapping sheaths show as faint slanting seams.
  const seam = 1 - 0.13 * max(0, sin(3 * angle + 7 * u)) ** 9
  const light = max(c.g, 0.55) * seam
  c.setRGB(colour[0] * light, colour[1] * light, colour[2] * light)
}
