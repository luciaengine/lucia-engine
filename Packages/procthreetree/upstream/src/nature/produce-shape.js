import { nature } from './catalog.js'
import { random } from '../rules.js'
const { sin, cos, abs, exp, max, min, hypot, floor, round, sqrt, PI } = Math
const tau = PI * 2

// The mesh and the texture of a fruit share this description, so grooves, eyes and scars
// of the relief land on those of the skin. All lengths are in centimetres.

// Value noise in space. Skin patterns are read at the point on the surface, which leaves
// them without a seam and without a pinch where the texture closes at the two ends.
export function solidNoise(seed) {
  const rng = random(seed),
    value = Float32Array.from({ length: 512 }, rng),
    order = new Uint8Array(512)
  for (let i = 0; i < 256; i++) order[i] = i
  for (let i = 255; i > 0; i--) {
    const j = floor(rng() * (i + 1)),
      k = order[i]
    order[i] = order[j]
    order[j] = k
  }
  order.copyWithin(256, 0, 256)
  return (x, y, z) => {
    const i = floor(x),
      j = floor(y),
      k = floor(z)
    let a = x - i,
      b = y - j,
      c = z - k
    a *= a * (3 - 2 * a)
    b *= b * (3 - 2 * b)
    c *= c * (3 - 2 * c)
    const p = order[i & 255],
      q = order[(i + 1) & 255],
      l = j & 255,
      m = (j + 1) & 255,
      f = k & 255,
      g = (k + 1) & 255
    const pl = order[p + l],
      pm = order[p + m],
      ql = order[q + l],
      qm = order[q + m]
    const w = value[pl + f] + a * (value[ql + f] - value[pl + f]),
      n = value[pm + f] + a * (value[qm + f] - value[pm + f]),
      o = value[pl + g] + a * (value[ql + g] - value[pl + g]),
      r = value[pm + g] + a * (value[qm + g] - value[pm + g])
    const s = w + b * (n - w)
    return s + c * (o + b * (r - o) - s)
  }
}

// A round outline from the foot to the crown: radius, height and a dimple [depth, width] at each end.
const ball = (r, h, { top = [0, 1], foot = [0, 1], full = 1, low = 0 } = {}) =>
  Array.from({ length: 33 }, (_, i) => {
    const a = PI * (i / 32 - 0.5),
      z = sin(a),
      x = r * max(0, cos(a)) ** full * (1 - low * z)
    const pit = z > 0 ? top : foot
    return [x, (h / 2) * (1 + z) - (z > 0 ? 1 : -1) * pit[0] * exp(-((x / pit[1]) ** 2))]
  })

// Outlines run from the end that hung lowest, or the root, to the stalk.
// wobble: unevenness, firm: how little the weight flattens the underside, lie: rests on its side.
// prettier-ignore
export const forms = {
  apple:{line:ball(4.05,7.4,{top:[1.75,1.25],foot:[1.15,1.1],full:.86,low:-.1}),grid:[52,64],floor:[44,48],wobble:.05,lobes:[5,.035,1],tip:.25},
  pear:{line:[[0,.75],[.7,.45],[1.7,.04],[2.8,.7],[3.6,2.4],[3.62,4.1],[2.95,6],[2.05,7.6],[1.55,8.9],[1.1,9.75],[.5,10],[0,9.9]],grid:[48,44],wobble:.06,lobes:[5,.018,1],bend:.013},
  peach:{line:ball(3.55,6.7,{top:[1.1,.72],foot:[.2,.5],full:.97}),grid:[50,64],floor:[44,48],wobble:.04,tip:.5},
  orange:{line:ball(3.8,7.3,{top:[.16,.55],foot:[.22,.5],full:.98}),grid:[52,68],floor:[36,44],wobble:.035,tip:.75},
  lemon:{line:[[0,0],[.32,.05],[.62,.34],[.86,.78],[1.65,1.35],[2.6,2.45],[3.02,4],[2.86,5.6],[2.1,6.95],[1.15,7.75],[.75,8.1],[.5,8.32],[0,8.25]],grid:[56,60],floor:[44,40],wobble:.05,lie:1},
  lime:{line:[[0,0],[.24,.04],[.46,.26],[.95,.62],[1.8,1.4],[2.36,2.8],[2.36,3.9],[1.85,5.15],[1.05,5.85],[.45,6.02],[0,5.95]],grid:[50,58],floor:[38,40],wobble:.045,lie:1},
  banana:{line:[[0,0],[.42,.02],[.55,.25],[.62,.6],[1.05,1.3],[1.5,2.8],[1.72,5.5],[1.76,8.5],[1.66,11.5],[1.35,13.8],[.85,15.3],[.62,16.5],[.6,18],[.62,19.4],[0,19.5]],grid:[30,20],wobble:.03,flute:[5,.1],firm:1.6},
  pineapple:{line:[[0,.3],[2.6,.05],[4.7,.6],[6.05,3],[6.5,7],[6.4,11],[5.7,15],[4.2,17.7],[2.2,18.5],[0,18.6]],grid:[54,64],wobble:.025,upright:1},
  mango:{line:[[0,0],[1.1,.16],[2.4,1],[3.55,2.9],[4.05,5.4],[3.85,7.9],[2.95,10],[1.7,11.05],[.75,11.25],[.3,11.1],[0,11]],grid:[46,44],wobble:.045,lie:1,flat:.86,belly:.22},
  avocado:{line:[[0,0],[1.1,.12],[2.35,.95],[3.2,2.7],[3.28,4.5],[2.75,6.5],[2.05,8.2],[1.45,9.5],[.8,10.1],[.3,10.15],[0,10.05]],grid:[46,44],wobble:.05,lie:1,belly:.06},
  coconut:{line:[[0,0],[1.4,.18],[3.4,1.35],[4.85,3.6],[5.3,6],[4.9,8.5],[3.6,10.6],[1.9,11.7],[.7,12.05],[0,12.05]],grid:[48,60],floor:[42,48],wobble:.05,lobes:[3,.035,.8],lie:1},
  pomegranate:{line:ball(4.3,8,{top:[.1,.8],foot:[.3,.8],full:.86}),grid:[42,48],wobble:.05,lobes:[6,.045,.9],tip:.35},
  strawberry:{line:[[0,0],[.28,.06],[.72,.5],[1.22,1.35],[1.58,2.35],[1.58,3.05],[1.2,3.55],[.55,3.68],[0,3.55]],grid:[38,40],wobble:.09,lie:1},
  watermelon:{line:ball(11.8,33,{top:[.3,1.4],foot:[.35,1.5],full:.82}),grid:[46,52],wobble:.03,lie:1,firm:.7},
  pumpkin:{line:ball(15.6,20.5,{top:[4.4,4.2],foot:[2.2,4.6],full:.68}),grid:[46,72],wobble:.035,lobes:[9,.115,.62],firm:.7},
  butternut:{line:[[0,.55],[.8,.32],[1.9,.02],[3.9,.75],[5.25,2.9],[5.35,5.2],[4.5,7.9],[3.55,10.4],[3.3,13.5],[3.42,17],[3.3,19.6],[2.5,21.2],[1.1,21.5],[0,21.2]],grid:[56,46],wobble:.04,lie:1,bend:.012,lobes:[10,.012,1]},
  tomato:{line:ball(3.75,5.9,{top:[.95,1.05],foot:[.15,.7],full:.8}),grid:[42,60],wobble:.04,lobes:[5,.045,.75],crest:1},
  aubergine:{line:[[0,0],[1.5,.16],[2.95,1.1],[3.85,3.3],[3.95,5.9],[3.45,9],[2.75,12.4],[2.2,15.8],[1.85,18.3],[1.3,19.3],[0,19.4]],grid:[54,44],wobble:.03,lie:1,bend:.016,keep:'top'},
  pepper:{line:[[0,1.15],[.7,1],[1.5,.35],[2.35,.02],[3.1,.6],[3.5,2.5],[3.95,5.2],[4.12,7.3],[3.6,8.9],[2.4,9.3],[1.3,8.55],[0,8.1]],grid:[50,64],wobble:.05,lobes:[4,.2,.55],crest:1,upright:1},
  cucumber:{line:[[0,0],[.7,.08],[1.45,.7],[1.95,2.2],[2.15,5.5],[2.2,11],[2.15,16.5],[1.85,20.6],[1.3,22.6],[.75,23.4],[.42,23.7],[0,23.72]],grid:[56,36],wobble:.03,lie:1,side:.014,flute:[3,.02]},
  courgette:{line:[[0,.1],[.55,0],[1.25,.2],[1.85,1.3],[2.12,3.5],[2.1,9],[1.95,14],[1.65,17.3],[1.42,18.6],[.9,18.9],[0,18.95]],grid:[50,40],wobble:.03,lie:1,side:.01,flute:[5,.03]},
  maize:{line:[[0,0],[.45,.08],[1.05,.7],[1.65,2.4],[2.1,5.6],[2.35,10],[2.45,14.5],[2.25,17.6],[1.5,18.9],[0,19.2]],grid:[56,64],wobble:.02,lie:1},
  potato:{line:ball(3.35,9.6,{full:.76}),grid:[44,44],wobble:.17,lie:1,flat:.86},
  carrot:{line:[[0,0],[.12,.4],[.2,1.6],[.42,3.6],[.85,6.4],[1.25,10],[1.56,14],[1.8,16.6],[1.86,17.7],[1.68,18.5],[1.2,18.95],[.72,18.9],[.5,18.62],[0,18.5]],grid:[86,36],floor:[70,32],wobble:.075,lie:1,side:.008,tail:3.8,keep:'top'},
  beetroot:{line:[[0,-4.6],[.09,-4.2],[.16,-2.8],[.32,-1.3],[.85,-.25],[2.3,.7],[3.6,2.4],[3.85,4.1],[3.25,5.8],[2,6.7],[1.1,6.95],[0,7]],grid:[56,46],wobble:.06,lie:1,tail:-.3,keep:'top'},
  onion:{line:[[0,.35],[.75,.12],[1.5,.18],[2.9,1.15],[3.85,3.1],[3.7,5],[2.6,6.5],[1.35,7.35],[.72,8.1],[.55,9],[.62,9.9],[.35,10.15],[0,9.9]],grid:[54,46],wobble:.04,tip:.2},
  garlic:{line:[[0,.4],[.8,.22],[1.55,.06],[2.55,.75],[2.95,1.95],[2.6,3.15],[1.6,4.05],[.85,4.75],[.58,5.6],[.52,6.6],[.5,7.3],[0,7.35]],grid:[52,70],wobble:.03,lobes:[10,.15,.62]},
  finger:{line:[[0,0],[.42,.02],[.55,.25],[.62,.6],[1.05,1.3],[1.5,2.8],[1.72,5.5],[1.76,8.5],[1.66,11.5],[1.35,13.8],[.85,15.3],[.62,16.5],[.6,18],[.68,19.2],[.62,19.45],[0,19.5]],grid:[46,30],wobble:.03,flute:[5,.1],lie:2,bend:.074},
  kiwi:{line:[[0,.12],[.35,0],[1.1,.22],[2,1.15],[2.5,2.7],[2.55,3.6],[2.3,5],[1.6,6.2],[.8,6.75],[.35,6.7],[0,6.6]],grid:[40,44],wobble:.04,lie:1,flat:.94},
  dragon:{line:[[0,.3],[.8,.02],[2,.55],[3.5,2.3],[4.3,5],[4.3,6.9],[3.7,9.3],[2.3,11.1],[1.1,11.6],[0,11.3]],grid:[46,44],wobble:.06,lie:1},
  lychee:{line:ball(1.75,3.7,{top:[.22,.4],full:.96,low:-.05}),grid:[52,60],wobble:.04,lie:1,eyes:300},
  fig:{line:[[0,.1],[.35,0],[1.2,.22],[2.2,1.15],[2.6,2.45],[2.3,3.7],[1.5,4.8],[.85,5.6],[.52,6.3],[.42,6.7],[0,6.75]],grid:[46,48],wobble:.05,lobes:[11,.03,.8],tip:.9},
  grapes:{line:ball(.94,2.15,{full:.94}),grid:[10,13],wobble:.03,lie:1},
  chilli:{line:[[0,0],[.1,.12],[.2,.6],[.42,1.8],[.66,3.6],[.84,5.8],[.95,7.9],[.98,9.2],[.8,9.85],[.4,9.95],[0,9.8]],grid:[60,30],wobble:.07,lie:1,bend:.05,side:.02,flute:[3,.05]},
  beanpod:{line:[[0,0],[.06,.25],[.12,.6],[.34,1.2],[.5,2],[.53,4],[.54,7],[.53,10],[.48,11.6],[.3,12.4],[.16,12.8],[0,12.85]],grid:[72,24],wobble:.05,lie:1,bend:.03,side:.01,flat:.72},
  leek:{line:[[0,.5],[.7,.25],[1.5,.05],[1.95,.6],[1.9,1.6],[1.75,3.4],[1.72,8],[1.8,14],[1.95,19],[2.05,21.5],[0,21.8]],grid:[50,40],wobble:.02,lie:2,flat:.95},
  mushroom:{line:[[0,.15],[.55,.02],[1.02,.2],[1.08,.7],[.92,1.6],[.9,2.3],[1,2.55],[1.5,2.62],[2.3,2.45],[2.62,2.6],[2.7,3.05],[2.45,3.9],[1.75,4.7],[.9,5.05],[0,5.12]],grid:[62,44],wobble:.035,upright:1},
  cabbage:{line:ball(7.4,14,{full:.95}),grid:[16,20],wobble:.02},
  broccoli:{line:ball(3,3.4,{full:.8}),grid:[14,22],wobble:.05,upright:1},
}

const steps = 256
// Points along the outline at an even pace, slower where it turns, so that a dimple
// or a tip gets its share of rows and texels.
function trace(line) {
  const fine = [],
    n = line.length,
    at = (i) => (i < 0 ? [-line[1][0], line[1][1]] : i >= n ? [-line[n - 2][0], line[n - 2][1]] : line[i])
  for (let i = 0; i < n - 1; i++) {
    const [a, b, c, d] = [at(i - 1), at(i), at(i + 1), at(i + 2)]
    // Centripetal knots keep the curve from swinging past close points.
    const k = [a, b, c, d].map((p, j, all) => (j ? sqrt(hypot(p[0] - all[j - 1][0], p[1] - all[j - 1][1])) + 1e-6 : 0))
    const t1 = k[1],
      t2 = t1 + k[2],
      t3 = t2 + k[3]
    for (let j = 0; j < 20; j++) {
      const t = t1 + ((t2 - t1) * j) / 20
      const mixed = (p, q, s, e) => [0, 1].map((x) => (p[x] * (e - t) + q[x] * (t - s)) / (e - s))
      const e = mixed(a, b, 0, t1),
        f = mixed(b, c, t1, t2),
        g = mixed(c, d, t2, t3)
      fine.push(mixed(mixed(e, f, 0, t2), mixed(f, g, t1, t3), t1, t2))
    }
  }
  fine.push(line[n - 1])
  const pace = [0],
    arc = [0]
  for (let i = 1; i < fine.length; i++) {
    const [p, q, s] = [fine[max(0, i - 2)], fine[i - 1], fine[i]]
    const d = hypot(s[0] - q[0], s[1] - q[1])
    let turn = Math.atan2(s[1] - q[1], s[0] - q[0]) - Math.atan2(q[1] - p[1], q[0] - p[0])
    turn = i > 1 ? abs(turn - tau * round(turn / tau)) : 0
    arc.push(arc[i - 1] + d)
    pace.push(pace[i - 1] + d)
    pace[i] += turn
  }
  // Turning weighs against length in proportion to the size of the whole outline.
  const length = arc.at(-1),
    turned = pace.at(-1) - length,
    speed = arc.map((s, i) => s / length + ((pace[i] - s) / max(turned, PI)) * 0.55)
  const R = new Float32Array(steps + 1),
    Y = new Float32Array(steps + 1),
    S = new Float32Array(steps + 1)
  for (let i = 0, j = 1; i <= steps; i++) {
    const want = (speed.at(-1) * i) / steps
    while (j < speed.length - 1 && speed[j] < want) j++
    const f = min(1, max(0, (want - speed[j - 1]) / (speed[j] - speed[j - 1] || 1)))
    R[i] = max(0, fine[j - 1][0] + f * (fine[j][0] - fine[j - 1][0]))
    Y[i] = fine[j - 1][1] + f * (fine[j][1] - fine[j - 1][1])
    S[i] = arc[j - 1] + f * (arc[j] - arc[j - 1])
  }
  R[0] = R[steps] = 0
  return { R, Y, S, length }
}
export function read(table, t) {
  const x = min(steps - 1e-4, max(0, t * steps)),
    i = floor(x)
  return table[i] + (x - i) * (table[i + 1] - table[i])
}

// The outline after the settings for its proportions. Y runs from foot to stalk.
function outline(p, shape, tall, heavy) {
  const { length = 1, girth = 1, taper = 0, shoulder = 0, tail = 1 } = p
  const top = max(...shape.line.map(([, y]) => y))
  return shape.line.map(([r, y]) => {
    const q = y / top
    let k = (1 - heavy * (q - 0.5) * 2) * girth
    k *= max(0.25, 1 + taper * 0.75 * (q - 0.5))
    k *= 1 + 0.32 * shoulder * exp(-(((q - 0.9) / 0.13) ** 2))
    if (shape.tail !== undefined && y < shape.tail) y = shape.tail - (shape.tail - y) * tail
    return [r * k, y * tall * length]
  })
}
const settings = ['length', 'girth', 'taper', 'shoulder', 'bow', 'bumps', 'tail', 'ageing', 'produceCut', 'cutAt', 'cutSize']
const cache = new Map()
export function figure(p) {
  const { form, height } = nature[p.species]
  const key = [form, p.seed, p.variant, p.variation, ...settings.map((k) => p[k])].join()
  if (cache.has(key)) return cache.get(key)
  const shape = forms[form],
    rng = random(p.seed + 401),
    // -1 is unripe, 1 is old and 2 is spoilt. The slider ends just short of that.
    age = ({ young: -1, aged: 1 }[p.variant] ?? 0) + 1.7 * (p.ageing ?? 0),
    vary = 0.35 + 1.05 * p.variation
  const uneven = () => rng() * 2 - 1
  // Every fruit of a kind is a little taller, fuller or more tapered than the next.
  const tall = 1 + 0.05 * vary * uneven(),
    heavy = 0.05 * vary * uneven()
  const line = outline(p, shape, tall, heavy)
  const f = {
    ...trace(line),
    form,
    shape,
    height: height * 100,
    top: max(...line.map(([, y]) => y)),
    age,
    old: min(2, max(0, age)),
    unripe: max(0, -age),
    vary,
    bumps: p.bumps ?? 1,
    wide: max(...line.map(([r]) => r)),
    solid: solidNoise(p.seed + 77),
    seed: p.seed,
    phase: rng() * tau,
    cut: cutOf(p),
  }
  const [ribs = 0, deep = 0] = shape.lobes ?? []
  f.ribs = ribs
  f.depths = Array.from({ length: ribs }, () => deep * (1 + 0.55 * vary * uneven()))
  f.shift = [uneven(), uneven(), uneven()].map((x) => 0.05 * vary * x)
  f.bend = (shape.bend ?? 0) * (1 + (form === 'finger' ? 0.25 : 1.1) * vary * uneven()) + (1.1 * (p.bow ?? 0)) / f.top
  f.side = (shape.side ?? 0) * (0.3 + 1.6 * vary * rng()) * (rng() < 0.5 ? -1 : 1)
  // A knife goes straight through, so both halves of the cut lie in one plane.
  if (f.cut?.around) {
    f.shift = [0, 0, 0]
    f.side = 0
  }
  if (cache.size > 23) cache.delete(cache.keys().next().value)
  cache.set(key, f)
  return f
}
// What is left of the fruit: a share of the way round, or a stretch from foot to stalk.
function cutOf({ produceCut: cut, cutAt = 0.5, cutSize = 0.17 }) {
  if (!cut || cut === 'whole') return null
  if (cut === 'half') return { kind: cut, around: 0.5 }
  if (cut === 'wedge') return { kind: cut, around: cutSize }
  return { kind: cut, at: cutAt, size: cutSize }
}
// The knife's place along the outline, for a height given as a share of the whole.
export function level(f, share) {
  const low = min(f.Y[0], ...f.Y),
    want = low + (f.top - low) * share
  // Search the flank only: a dimple passes some heights twice.
  let a = 0,
    b = steps
  while (f.R[a + 1] > f.R[a] && f.Y[a + 1] <= f.Y[a]) a++
  while (b > a + 1 && f.Y[b - 1] >= f.Y[b]) b--
  while (b - a > 1) {
    const m = (a + b) >> 1
    if (f.Y[m] <= want) a = m
    else b = m
  }
  return (a + max(0, min(1, (want - f.Y[a]) / (f.Y[b] - f.Y[a] || 1)))) / steps
}
// The stretch of the outline that a cut across leaves.
export function stretch(f) {
  const c = f.cut
  if (!c || c.around) return [0, 1]
  if (c.kind === 'slice') return [level(f, max(0.04, c.at - c.size / 2)), level(f, min(0.96, c.at + c.size / 2))]
  return f.shape.keep === 'top' ? [level(f, c.at), 1] : [0, level(f, c.at)]
}
// The line down the middle from which the flesh is drawn. Its ends stay clear of the dimples.
export function core(f, t) {
  const low = f.Y[0],
    high = f.Y[steps],
    inset = min(0.5 * (high - low), 0.9 * f.wide)
  return min(high - inset, max(low + inset, read(f.Y, t)))
}

// 0 in the groove between two ribs, 1 on their backs.
export function rib(f, u) {
  if (!f.ribs) return 1
  const x = (u - floor(u)) * f.ribs
  return sin(PI * (x - floor(x))) ** f.shape.lobes[2]
}
export function groove(f, u) {
  if (!f.ribs) return 0
  return f.depths[round((u - floor(u)) * f.ribs) % f.ribs] * (1 - rib(f, u))
}
// The seam down one side of a peach.
export const suture = (u) => exp(-abs(sin((u - 0.79) * PI)) / 0.1)
// The surface before it is bent or laid down. U runs round the fruit, T from foot to stalk.
export function skinPoint(f, u, t) {
  const { shape, solid } = f
  const a = u * tau + f.shift[0] * sin(u * tau + 1) + f.shift[1] * sin(2 * u * tau)
  const r = read(f.R, t),
    y = read(f.Y, t),
    ends = min(1, (3.2 * r) / f.wide)
  let k = 1 - groove(f, u) * ends
  if (shape.flute) k *= 1 - shape.flute[1] * (0.5 - 0.5 * cos(shape.flute[0] * u * tau)) * ends
  if (shape.belly) k *= 1 + shape.belly * cos(a - 1.57) * sin(PI * t) * (0.35 + t)
  if (f.form === 'peach') k *= 1 - 0.08 * suture(u) * ends
  if (f.form === 'pineapple') k *= 0.975 + 0.05 * eye(f, u, t).dome * ends
  if (f.form === 'maize') k *= 0.985 + 0.03 * abs(sin(16 * PI * u)) * ends
  if (f.form === 'lychee') k *= 0.965 + 0.06 * sqrt(eye(f, u, t).dome) * ends
  if (creases[f.form]) k *= 1 - crease(f, u, t) * ends
  const q = 1.35 / f.wide,
    x = cos(a) * r,
    z = -sin(a) * r
  const lump = solid(x * q + 9, y * q, z * q) + 0.45 * solid(2.3 * x * q, 2.3 * y * q + 4, 2.3 * z * q) - 0.725
  k *= 1 + shape.wobble * f.vary * f.bumps * 1.7 * lump * ends
  // Rings of a carrot swell unevenly between its grooves.
  if (f.form === 'carrot') k *= 1 + 0.05 * f.bumps * (solid(3 + x * 0.3, y * 1.5, 5 + z * 0.3) - 0.5) * ends
  // Old fruit dries out and its skin falls into folds.
  if (f.old) {
    const fold = abs(2 * solid(x * q * 2.6 + 3, y * q * 1.1, z * q * 2.6 + 7) - 1)
    k *= 1 - f.old * (0.02 + (wither[f.form] ?? 0.05) * (1 - fold) ** 2) * ends
  }
  return [x * k, y + (shape.crest && t > 0.5 ? groove(f, u) * -3 * ends * exp(-r) : 0), z * k * (shape.flat ?? 1)]
}

// How deep the folds of an old skin become.
const wither = { coconut: 0, watermelon: 0.01, pumpkin: 0.02, butternut: 0.02, onion: 0.02, garlic: 0.02, maize: 0.015, pineapple: 0.02, carrot: 0.08, pepper: 0.1, chilli: 0.12, beanpod: 0.1, aubergine: 0.08, finger: 0.03, banana: 0.03 }
// Peel gathers in short folds where a citrus fruit hung, and a few finer ones at its foot.
const creases = { orange: [11, 0.05, 0.86], lemon: [8, 0.07, 0.84], lime: [8, 0.05, 0.86] }
export function crease(f, u, t) {
  const [n, deep, from] = creases[f.form]
  if (t < from) return 0
  const reach = (t - from) / (1 - from),
    way = u * n + 0.6 * sin(u * tau * 3 + f.phase)
  const own = 0.35 + 0.65 * abs(sin(floor(way + 0.5) * 2.4 + f.phase)),
    d = abs(way - round(way))
  const near = min(1, max(0, (reach - (1 - own) * 0.6) * 3))
  return deep * own * near * near * (3 - 2 * near) * exp(-((d / 0.17) ** 2))
}
// Kernels stand in rows that wander a little. Each has its own size, height and roundness.
export const kernelRows = 16
const kernelLong = 0.47
export function kernels(f) {
  return (f.kernels ??= (() => {
    const rng = random(f.seed + 733)
    return {
      shift: Float32Array.from({ length: kernelRows }, () => rng()),
      pace: Float32Array.from({ length: kernelRows }, () => 0.93 + 0.14 * rng()),
      own: Float32Array.from({ length: 4096 }, () => rng()),
    }
  })())
}
const wind = (f, t) => 0.03 * sin(3 * t + f.phase)
export const kernelId = (i, j) => ((i * 131 + j * 17) & 1023) * 4
// The kernel at a point: its row and place, and the way to its edges from -1 to 1.
export function kernel(f, u, t) {
  const k = kernels(f),
    c = (u + wind(f, t) + 9) % 1
  const s = read(f.S, t)
  const i = floor(c * kernelRows) % kernelRows,
    along = (s / kernelLong) * k.pace[i] + 0.5 * (i % 2) + k.shift[i],
    j = floor(along),
    n = kernelId(i, j)
  // The gaps between neighbours are never quite level.
  const x = (((c * kernelRows) % 1) - 0.5) * 2 + 0.16 * (k.own[n] - 0.5) * f.bumps,
    y = (along - j - 0.5) * 2 + 0.2 * (k.own[n + 1] - 0.5) * f.bumps
  return { i, j, n, x: x + 0.1 * y * (k.own[n + 2] - 0.5), y }
}
// Where kernel J of row I sits on the skin.
export function kernelPlace(f, i, j, x = 0, y = 0) {
  const k = kernels(f),
    n = kernelId(i, j)
  const want = ((j + 0.5 + (y - 0.2 * (k.own[n + 1] - 0.5) * f.bumps) / 2 - 0.5 * (i % 2) - k.shift[i]) / k.pace[i]) * kernelLong
  let a = 0,
    b = steps
  while (b - a > 1) {
    const m = (a + b) >> 1
    if (f.S[m] <= want) a = m
    else b = m
  }
  const t = (a + (want - f.S[a]) / (f.S[b] - f.S[a] || 1)) / steps
  return [(i + 0.5 + (x - 0.16 * (k.own[n] - 0.5) * f.bumps) / 2) / kernelRows - wind(f, t), t]
}

// Fruitlets of a pineapple on the spiral that packs them evenly: a cell for each eye.
const golden = (sqrt(5) - 1) / 2
export function eye(f, u, t) {
  const eyes = f.shape.eyes ?? 128,
    reach = eyes > 200 ? 40 : 22
  f.shells ??= (() => {
    const area = new Float32Array(steps + 1)
    for (let i = 1; i <= steps; i++)
      area[i] = area[i - 1] + (f.R[i] + f.R[i - 1]) * (f.S[i] - f.S[i - 1])
    const place = new Float32Array(eyes * 3)
    for (let i = 0, j = 0; i < eyes; i++) {
      while (area[j + 1] < (area[steps] * (i + 0.5)) / eyes) j++
      place[i * 3] = (i * golden) % 1
      place[i * 3 + 1] = f.S[j]
      place[i * 3 + 2] = j / steps
    }
    return { area, place, total: area[steps] }
  })()
  const { area, place, total } = f.shells
  const r = read(f.R, t) * tau,
    s = read(f.S, t),
    mid = round((read(area, t) / total) * eyes - 0.5)
  let first = 1e9,
    second = 1e9,
    id = 0,
    dx = 0,
    dy = 0
  for (let i = max(0, mid - reach); i < min(eyes, mid + reach + 1); i++) {
    const y = s - place[i * 3 + 1]
    if (y * y > second) continue
    let x = u - place[i * 3]
    x = (x - round(x)) * r
    const d = x * x + y * y
    if (d < first) {
      second = first
      first = d
      id = i
      dx = x
      dy = y
    } else if (d < second) second = d
  }
  const edge = sqrt(second) - sqrt(first)
  return { id, dx, dy, edge, dome: min(1, edge / (f.shape.eyes ? 0.3 : 1.3)) }
}
