import { Color, Vector3 } from 'three'
import { random } from './random.js'
import { flowerColour } from './tree-flowers.js'

// One description per inflorescence feeds three representations: a detailed
// mesh for the inspected sprays, a reduced mesh for the rest of the crown and
// a painted cutout for card crowns and distant levels of detail.
const { PI, sin, cos, sqrt, abs, min, max } = Math
const turn = PI * (3 - sqrt(5))
const white = new Color('#ffffff')
const brown = new Color('#6d4a30')
const v = (x, y, z) => new Vector3(x, y, z)
const mix = (a, b, t) => a + (b - a) * t
const add = (a, b, l) => a.clone().addScaledVector(b, l)
const colour = (value, fallback) => new Color(value ?? fallback)

// Half width at each station from the claw to the tip.
const outlines = {
  round: [[[0.5, 0.94], [0.87, 0.82], [1, 0.36]], [[0.2, 0.44], [0.45, 0.88], [0.7, 1], [0.9, 0.78], [1, 0.36]]],
  notch: [[[0.56, 0.92], [0.92, 0.9], [1, 0.62]], [[0.2, 0.42], [0.45, 0.84], [0.72, 1], [0.93, 0.86], [1, 0.58]]],
  claw: [[[0.3, 0.16], [0.68, 1], [1, 0.5]], [[0.18, 0.13], [0.36, 0.2], [0.58, 0.88], [0.8, 1], [1, 0.46]]],
  strap: [[[0.55, 1], [1, 0.42]], [[0.24, 0.72], [0.6, 1], [0.88, 0.8], [1, 0.36]]],
  point: [[[0.48, 1], [1, 0.05]], [[0.22, 0.72], [0.45, 1], [0.76, 0.62], [1, 0.05]]],
  lobe: [[[0.12, 0.9], [0.6, 1], [1, 0.36]], [[0.06, 0.86], [0.35, 1], [0.7, 0.92], [0.9, 0.66], [1, 0.28]]],
  veil: [[[0.3, 0.86], [0.66, 0.9], [1, 0.12]], [[0.14, 0.6], [0.34, 0.96], [0.6, 1], [0.82, 0.6], [1, 0.06]]],
}

// Solid of revolution: station along the axis, then radius.
const lathes = {
  ball: [[-1, 0], [-0.6, 0.8], [0.35, 0.94], [1, 0]],
  sphere: [[-1, 0], [-0.78, 0.62], [-0.25, 0.97], [0.35, 0.94], [0.82, 0.57], [1, 0]],
  drop: [[-1, 0], [-0.75, 0.3], [0.1, 0.72], [0.6, 1], [1, 0]],
  sausage: [[-1, 0], [-0.88, 0.62], [-0.3, 0.92], [0.55, 1], [0.92, 0.62], [1, 0]],
  pod: [[-1, 0], [-0.8, 0.9], [0.8, 1], [1, 0]],
  cylinder: [[-1, 0], [-0.93, 0.78], [-0.2, 1], [0.7, 0.93], [1, 0]],
  nut: [[-1, 0], [-0.72, 0.72], [0, 1], [0.6, 0.72], [1, 0]],
  star: [[-1, 0], [-0.35, 0.94], [0.45, 0.9], [1, 0]],
  bead: [[-1, 0], [0.05, 1], [1, 0]],
  acorn: [[-1, 0], [-0.86, 0.94], [-0.35, 1], [0.4, 0.74], [1, 0]],
}

const reduced = new WeakMap()
function far(spec) {
  if (!reduced.has(spec)) reduced.set(spec, { ...spec, ...spec.far })
  return reduced.get(spec)
}

export function buildFlower(batch, spec, p, item, full) {
  // Species may thin or thicken the heads of the rest of the crown.
  if (!full && spec.far) spec = far(spec)
  const { base, dir, len, green, tint, phase } = item
  const u = new Vector3().crossVectors(dir, abs(dir.x) < 0.9 ? v(1, 0, 0) : v(0, 1, 0)).normalize()
  const w = new Vector3().crossVectors(dir, u)
  const own = flowerColour(p, spec)
  let petal = new Color(own)
  if (spec.pale) petal.lerp(white, spec.pale)
  const shades = spec.shades && own === spec.colour ? spec.shades.map((c) => new Color(c)) : null
  const stalk = spec.stalk ? colour(spec.stalk) : green.clone()
  const out = new Vector3(),
    shade = new Color()
  // Heads of many small flowers keep simple petals even at close range.
  const fine = full && (Array.isArray(spec.n) ? spec.n[1] : 1) <= 36
  const pick = (pair, fallback = 0) => (Array.isArray(pair) ? pair[+full] : (pair ?? fallback))
  // Panel 1 carries petal veins, 3 pollen and rind, 0 the leafy ribs.
  function put(at, panel, s, t, c, light = 1) {
    out.copy(base).addScaledVector(u, at.x * len).addScaledVector(w, at.y * len).addScaledVector(dir, at.z * len)
    shade.copy(c).multiply(tint).multiplyScalar(light)
    batch.vertex(out, dir, 0.5 + 0.25 * ((panel % 2) + 0.055 + 0.89 * s), 0.5 + 0.25 * ((panel >> 1) + 0.055 + 0.89 * t), shade)
    return batch.count - 1
  }
  function across(axis) {
    const a = new Vector3().crossVectors(axis, abs(axis.z) < 0.9 ? v(0, 0, 1) : v(1, 0, 0)).normalize()
    const b = new Vector3().crossVectors(axis, a)
    return (angle) => a.clone().multiplyScalar(cos(angle)).addScaledVector(b, sin(angle))
  }
  function lathe(at, axis, rows, sides, low, high, { radius = 1, half = 1, ribs = 0, rib = 0, panel = 3, spin = 0, blend = 1 } = {}) {
    const ray = across(axis)
    const c = new Color()
    let last, wasPoint
    for (const [j, [z, r]] of rows.entries()) {
      const t = j / (rows.length - 1)
      const first = batch.count
      const point = r === 0
      c.copy(low).lerp(high, min(1, t / blend))
      for (let i = 0; i <= (point ? 0 : sides); i++) {
        const a = spin + (2 * PI * i) / sides
        const reach = r * radius * (1 + rib * cos(ribs * (a - spin)) * (ribs && r > 0.3 ? 1 : 0))
        put(add(add(at, axis, z * half), ray(a), reach), panel, i / sides, t, c, 0.9 + 0.12 * t)
      }
      if (j)
        for (let i = 0; i < sides; i++) {
          if (wasPoint) batch.tri(last, first + i, first + i + 1)
          else if (point) batch.tri(last + i, last + i + 1, first)
          else batch.quad(last + i, last + i + 1, first + i + 1, first + i)
        }
      last = first
      wasPoint = point
    }
  }
  const stem = (from, to, r, c = stalk, sides = 3) => {
    const axis = to.clone().sub(from)
    const half = axis.length()
    lathe(from, axis.normalize(), [[0, 1], [1, 0.72]], full ? sides + 1 : 3, c, c, { radius: r, half, panel: 0 })
  }
  // A single sliver per stamen, broad where the pollen or the base is.
  function filament(from, to, r, c, tip, i) {
    const axis = to.clone().sub(from).normalize()
    const side = across(axis)(i * 1.7)
    const k = put(from, 3, 0.5, 0, c, 0.92)
    put(add(to, side, r), 3, 0.2, 1, tip)
    put(add(to, side, -r), 3, 0.8, 1, tip)
    batch.tri(k, k + 1, k + 2)
  }
  const pedicel = (from, to, i) => (full ? stem(from, to, 0.007) : filament(from, to, 0.008, stalk, stalk, i))
  // Follow the curved midrib by its elevation above the open face. Folded
  // edges and a pale or dark claw separate the petals at close range.
  function lamina(at, axis, ray, reach, { glow = 1, style = 'round', wide = 0.42, cup = 0.3, curl = 0, fold = 0.18, claw, clawAt = 0.35, colour: own, tip }) {
    const rows = outlines[style][+fine]
    const side = new Vector3().crossVectors(axis, ray)
    const c = new Color()
    const pos = at.clone()
    const cols = fine ? 2 : 1
    const paint = (t) => {
      c.copy(own ?? petal)
      if (tip) c.lerp(tip, max(0, (t - 0.5) * 2))
      if (claw) c.lerp(claw, max(0, 1 - t / clawAt) ** 0.7)
      return c
    }
    let last = put(pos, 1, 0.5, 0, paint(0), 0.86),
      from = 0
    for (const [j, [t, width]] of rows.entries()) {
      const angle = cup + curl * (t + from) * 0.5
      pos.addScaledVector(ray, cos(angle) * (t - from) * reach).addScaledVector(axis, sin(angle) * (t - from) * reach)
      const half = width * wide * reach
      const first = batch.count
      for (let i = 0; i <= cols; i++) {
        const x = (2 * i) / cols - 1
        const edge = add(pos, side, x * half)
        const lift = abs(x) * fold * half
        edge.addScaledVector(axis, lift * cos(angle)).addScaledVector(ray, -lift * sin(angle))
        if (style === 'notch' && j === rows.length - 1 && !x) edge.addScaledVector(ray, -0.13 * reach)
        put(edge, 1, i / cols, t, paint(t), glow * (0.92 + 0.1 * t - (x ? 0 : 0.05)))
      }
      for (let i = 0; i < cols; i++) {
        if (j) batch.quad(last + i, first + i, first + i + 1, last + i + 1)
        else batch.tri(last, first + i + 1, first + i)
      }
      last = first
      from = t
    }
  }
  const head = spec.head ?? 'one'
  const eye = spec.eye && colour(spec.eye),
    boss = spec.boss && colour(spec.boss)
  const anther = colour(spec.anther, '#ffc94a'),
    filaments = spec.filament ? colour(spec.filament) : petal
  function stamens(at, axis, reach, count, length, spread) {
    const ray = across(axis)
    for (let i = 0; i < count; i++) {
      const t = sqrt((i + 0.5) / count)
      const a = i * turn
      const to = add(at, axis, reach * length * (1 - 0.32 * t * t)).addScaledVector(ray(a), reach * spread * t)
      filament(at, to, reach * (spec.stamenWidth ?? 0.035) * (full ? 0.6 : 1), filaments, anther, i)
    }
  }
  // Every petal of a small distant flower in two triangles.
  function rosette(at, axis, r, n, spin, cup) {
    const ray = across(axis)
    const hub = put(at, 1, 0.5, 0, eye ?? petal, 0.88)
    // Two shoulders round each petal off. Crowded heads drop to one point.
    const step = pick(spec.n, 1) > 9 ? 2 : 3
    const total = step * n
    const notch = spec.notch ?? { claw: 0.34, strap: 0.5 }[spec.style] ?? 0.68
    for (let i = 0; i < total; i++) {
      const k = i % step
      const reach = r * (k ? 1 : notch)
      const a = spin + (2 * PI * (Math.floor(i / step) + (step === 2 ? k / 2 : [0, 0.24, 0.76][k]))) / n
      const mark = spec.marked && k && i < step ? colour(spec.marked) : petal
      put(add(add(at, ray(a), reach * cos(cup)), axis, reach * sin(cup) * (k ? 1 : 0.8)), 1, 0.5, k ? 1 : 0, mark, k ? 1 : 0.92)
    }
    for (let i = 0; i < total; i++) batch.tri(hub, hub + 1 + ((i + 1) % total), hub + 1 + i)
  }
  const kinds = {
    // Separate petals, optionally on a long tube, around a boss of stamens.
    open(at, axis, r, spin) {
      const n = spec.petals ?? 5
      const crowded = !full && head !== 'one' && pick(spec.n, 1) > 9
      if (spec.tube && crowded) at = add(at, axis, r * spec.tube)
      else if (spec.tube) {
        const mouth = add(at, axis, r * spec.tube)
        lathe(at, axis, [[0, 0.4], [1, 1]], full ? 7 : 3, spec.tubeColour ? colour(spec.tubeColour) : petal, petal, { radius: r * (spec.bore ?? 0.09), half: r * spec.tube, panel: 1 })
        at = mouth
      }
      const ray = across(axis)
      const simple = !full && head !== 'one' && (crowded || ['round', 'notch', 'claw'].includes(spec.style))
      if (simple) for (let k = 0; k < (spec.whorls ?? 1); k++) rosette(at, axis, r * (1 - 0.35 * k), min(n, 6), spin + k, (spec.cup ?? 0.3) + 0.5 * k)
      else for (let k = 0; k < (spec.whorls ?? 1); k++) {
        const s = 1 - 0.17 * k
        for (let i = 0; i < n; i++) {
          const a = spin + ((i + 0.5 * k) * 2 * PI) / n
          lamina(at, axis, ray(a), r * s * (1 + 0.05 * sin(i * 7 + spin)), {
            ...spec, colour: i === 0 && spec.marked ? colour(spec.marked) : undefined,
            cup: (spec.cup ?? 0.3) + 0.42 * k + 0.07 * sin(i * 5 + spin), claw: eye,
          })
        }
      }
      if (boss) lathe(add(at, axis, r * (spec.bossAt ?? 0.06)), axis, lathes.ball, full ? 7 : 4, boss, boss, { radius: r * (spec.bossSize ?? 0.16), half: r * (spec.bossHeight ?? spec.bossSize ?? 0.16) })
      if (spec.stamens) stamens(at, axis, r, pick(spec.stamens), spec.stamen ?? 0.4, spec.stamenSpread ?? 0.24)
    },
    // Fused corolla with a ruffled or lobed lip.
    bell(at, axis, r, spin) {
      // A wide frilled mouth hides its tube at crown distance.
      if (!full && spec.frill) return rosette(at, axis, r * spec.frill, 5, spin, 0.35)
      const sides = full ? 15 : (spec.sides ?? spec.around ?? 5)
      const long = spec.long ?? 2
      const lip = spec.lip ?? 1
      const rows = full
        ? [[0, 0.24], [0.3, spec.waist ?? 0.4], [0.72, spec.throat ?? 0.6], [0.93, mix(spec.throat ?? 0.6, lip, 0.8)], [spec.reflex ? 0.9 : 1, lip]]
        : spec.sides ? [[0, 0.3], [1, lip]] : [[0, 0.3], [0.62, spec.throat ?? 0.6], [1, lip]]
      lathe(at, axis, rows, sides, eye ?? petal, petal, { radius: r, half: r * long, ribs: 5, rib: full ? 0.12 : 0, panel: 1, spin, blend: spec.eyeReach })
      if (full && spec.lobes !== 0) {
        const ray = across(axis)
        for (let i = 0; i < 5; i++) {
          const a = spin + (i * 2 * PI) / 5
          lamina(add(add(at, axis, r * long * 0.96), ray(a), r * lip * 0.84), axis, ray(a), r * (spec.lobe ?? 0.75), { style: 'lobe', wide: 0.72, cup: spec.lobeCup ?? 0.15, curl: -0.5, fold: 0.3, glow: 1.2 })
        }
      }
      if (boss) lathe(add(at, axis, r * long * 0.86), axis, lathes.ball, 4, boss, boss, { radius: r * 0.24, half: r * 0.5 })
    },
    // Coral trees: one long standard folded round the stamens.
    sabre(at, axis, r, spin) {
      const ray = across(axis)
      const c = brown.clone().lerp(petal, spec.calyx ?? 0.35)
      lathe(at, axis, [[0, 0.5], [1, 1]], full ? 6 : 3, c, c, { radius: r * 0.085, half: r * 0.24, panel: 0 })
      lamina(add(at, axis, r * 0.18), ray(spin), axis, r * 0.86, { style: 'strap', wide: spec.wide ?? 0.17, cup: 0.12, curl: -(spec.arch ?? 0.55), fold: 0.95 })
      if (full && spec.show) for (let i = 0; i < 4; i++) filament(add(at, axis, r * 0.2), add(add(at, axis, r * (0.86 + 0.05 * i)), ray(spin), -r * 0.05 * i), r * 0.013, petal, anther, i)
    },
    // Papilionoid: an upright banner over a folded keel.
    pea(at, axis, r, spin) {
      const ray = across(axis)
      const upward = ray(spin)
      if (full) lathe(at, axis, lathes.drop, 5, stalk, stalk, { radius: r * 0.17, half: r * 0.22, panel: 0 })
      const wide = spec.wide ?? 0.52
      lamina(at, axis, upward, r * 0.86, { style: 'notch', wide, cup: 0.75, curl: -0.35, fold: 0.24, claw: eye, clawAt: 0.45 })
      const keel = spec.keel ? colour(spec.keel) : petal
      lamina(at, upward, axis, r * (spec.keelLength ?? 0.74), { style: 'point', wide: 0.3, cup: -0.2, curl: 0.45, fold: 1.05, colour: keel })
      if (full) for (const s of [-1, 1]) lamina(at, axis, ray(spin + s * 1.9), r * 0.66, { style: 'round', wide: 0.34, cup: 0.95, fold: 0.3, colour: keel })
    },
    // Two lips on a short tube: a narrow hood over a broad, marked apron.
    lipped(at, axis, r, spin) {
      const ray = across(axis)
      const mouth = add(at, axis, r * 0.42)
      lathe(at, axis, [[0, 0.5], [1, 1]], full ? 7 : 3, stalk, petal, { radius: r * 0.13, half: r * 0.42, panel: 1 })
      lamina(mouth, ray(spin), axis, r * 0.62, { style: 'strap', wide: 0.24, cup: 0.35, curl: -1.1, fold: 0.6 })
      for (const s of full ? [-0.62, 0, 0.62] : [0]) lamina(mouth, axis, ray(spin + PI + s), r * (s ? 0.55 : 0.68), { style: 'lobe', wide: full ? 0.26 : 0.46, cup: 0.35, curl: -0.9, fold: -0.2, claw: eye, clawAt: 0.6 })
    },
    // A flat five-angled floret for dense heads of minute flowers.
    floret(at, axis, r, spin) {
      const n = spec.petals ?? 5
      const ray = across(axis)
      if (full) {
        for (let i = 0; i < n; i++) lamina(at, axis, ray(spin + (2 * PI * i) / n), r, { ...spec, colour: undefined, claw: eye })
        if (boss) lathe(at, axis, lathes.ball, 4, boss, boss, { radius: r * 0.24, half: r * 0.24 })
        return
      }
      const hub = put(at, 1, 0.5, 0, eye ?? petal, 0.9)
      // Separate petals, one triangle each, round an optional raised disc.
      if (spec.rays) {
        for (let i = 0; i < n; i++) {
          const a = spin + (2 * PI * i) / n
          for (const s of [-1, 1]) put(add(add(at, ray(a + s * spec.rays), r), axis, r * (0.2 + 0.1 * sin(i * 4))), 1, 0.5 + 0.4 * s, 0.9, petal)
          batch.tri(hub, hub + 1 + 2 * i, hub + 2 + 2 * i)
        }
        if (boss) {
          const q = batch.count
          for (let i = 0; i < 4; i++) put(add(add(at, ray(spin + (PI * i) / 2), r * (spec.bossSize ?? 0.3)), axis, r * 0.17), 3, i / 4, 0.5, boss)
          batch.quad(q, q + 1, q + 2, q + 3)
        }
        return
      }
      const m = min(n, 5)
      for (let i = 0; i < m; i++) put(add(add(at, ray(spin + (2 * PI * i) / m), r * (1 + 0.12 * cos(i * 9))), axis, r * 0.24 * (1 + sin(i * 4))), 1, i / m, 0.8, petal)
      for (let i = 0; i < m; i++) batch.tri(hub, hub + 1 + i, hub + 1 + ((i + 1) % m))
    },
    puff(at, axis, r, spin) {
      const ray = across(axis)
      const count = pick(spec.hairs, 24)
      const cover = spec.hairCover ?? 1
      for (let i = 0; i < count; i++) {
        const z = 1 - ((2 * i + 1) / count) * cover
        const a = spin + i * turn
        const way = ray(a).multiplyScalar(sqrt(max(0, 1 - z * z))).addScaledVector(axis, z)
        const foot = add(at, way, r * (spec.core ?? 0.1) * 0.8)
        filament(foot, add(at, way, r * (0.93 + 0.09 * sin(i * 13))), r * (spec.hair ?? 0.05) * (full ? 0.62 : 1), filaments, spec.anther ? anther : petal, i)
      }
      if (spec.core && (full || !spec.airy)) lathe(at, axis, spec.round || full ? lathes.sphere : lathes.ball, full ? 10 : spec.round ? 8 : 5, boss ?? petal, boss ?? petal, { radius: r * spec.core, half: r * spec.core, panel: spec.round ? 1 : 3 })
    },
    fruit(at, axis, r, spin) {
      const kind = spec.profile ?? 'ball'
      const deep = petal.clone().multiplyScalar(spec.shade ?? 0.82)
      const ribs = spec.ribs ?? 0
      lathe(at, axis, !full && kind === 'ball' && pick(spec.n, 1) > 9 ? lathes.bead : lathes[kind], spec.sides ? pick(spec.sides) : full ? 12 : 5, deep, petal, { radius: r * (spec.girth ?? 1), half: r, ribs, rib: ribs ? (spec.rib ?? 0.12) : 0, spin })
      if (boss) lathe(add(at, axis, r), axis, lathes.ball, full ? 6 : 3, boss, boss, { radius: r * (spec.bossSize ?? 0.2), half: r * (spec.bossSize ?? 0.2) })
    },
    // Two unequal papery bracts hang either side of a dark ball of stamens.
    veil(at, axis, r, spin) {
      const ray = across(axis)
      for (const [i, s] of [[0, 1], [1, 0.72]]) lamina(at, axis, ray(spin + i * PI), r * s, { style: 'veil', wide: 0.44, cup: 0.45, curl: 1.25, fold: -0.3, tip: petal })
      lathe(add(at, axis, r * 0.16), axis, lathes.ball, full ? 9 : 5, boss, boss, { radius: r * 0.13, half: r * 0.14 })
    },
  }
  const flower = (at, axis, reach, spin, i = 0) => {
    if (shades) petal = shades[i % shades.length]
    kinds[spec.kind](at, axis, reach, spin)
  }
  const n = pick(spec.n, 1)
  const r = spec.f ?? 0.4
  const twigs = full || n < 8
  if (head === 'one') {
    const at = v(0, 0, spec.stem ?? 0.2)
    if (spec.stem !== 0) stem(v(0, 0, 0), at, spec.stemWidth ?? 0.016)
    flower(at, v(0, 0, 1), r, phase)
    return
  }
  if (head === 'ball' || head === 'flat') {
    // Pedicels radiate from one hub into a globe, an umbel or a level cyme.
    const flat = head === 'flat'
    const hub = v(0, 0, spec.stem ?? 0.3)
    const reach = spec.r ?? 0.3
    stem(v(0, 0, 0), hub, spec.stemWidth ?? 0.014)
    if (spec.sepals) {
      const ray = across(v(0, 0, 1))
      for (let i = 0; i < 5; i++) lamina(add(hub, v(0, 0, 1), -0.02), v(0, 0, 1), ray(i * 1.2566), reach * 1.7, { style: 'round', wide: 0.42, cup: 0.25, colour: new Color(spec.sepals) })
    }
    for (let i = 0; i < n; i++) {
      const t = (i + 0.5) / n
      const a = i * turn + phase
      let at, axis
      if (flat) {
        const q = sqrt(t)
        at = v(reach * q * cos(a), reach * q * sin(a), hub.z + (spec.rise ?? 0.3) * (1 - 0.42 * q * q) + 0.02 * sin(i * 11))
        axis = v(0.5 * q * cos(a), 0.5 * q * sin(a), 1).normalize()
      } else {
        const z = 1 - 2 * t * (spec.cover ?? 0.8)
        const q = sqrt(max(0, 1 - z * z))
        axis = v(q * cos(a), q * sin(a), z)
        at = add(hub, axis, reach * (1 + 0.1 * sin(i * 17)))
      }
      if (twigs) pedicel(hub, at, i)
      flower(at, axis, r * (0.94 + 0.1 * cos(i * 5)), i * 1.9, i)
    }
    return
  }
  if (head === 'mop') {
    // Beaded fingers fan out from one stout stalk and bend over by their weight.
    const hub = v(0, 0, spec.stem ?? 0.2)
    stem(v(0, 0, 0), hub, spec.stemWidth ?? 0.03)
    const fall = v(-u.y, -w.y, -dir.y)
    const steps = full ? (spec.steps ?? 12) : (spec.coarse ?? 4), sides = spec.berries ? 3 : full ? 6 : 4
    const thick = spec.f ?? 0.03, c = new Color()
    for (let i = 0; i < n; i++) {
      const a = i * turn + phase, q = sqrt((i + 0.5) / n)
      const way = v(q * cos(a), q * sin(a), 1.15 - q).normalize()
      const long = (spec.r ?? 0.7) * (0.78 + 0.22 * sin(i * 5 + phase))
      const at = hub.clone()
      const base = shades ? shades[i % shades.length] : petal
      let last
      for (let j = 0; j <= steps; j++) {
        const t = j / steps
        if (j) at.addScaledVector(way.addScaledVector(fall, (spec.sag ?? 1) / steps).normalize(), long / steps)
        const ray = across(way)
        // Rows alternate between packed buds and the gaps that part them.
        const r = thick * (j === steps ? 0.2 : (j ? 1 : 0.55) * (j % 2 || spec.berries ? 1 : full ? 0.6 : 0.9) * (1 - 0.3 * t))
        c.copy(base).lerp(stalk, spec.berries ? 1 : j ? 0 : 0.8)
        if (spec.berries && j) {
          // Separate round berries stand on short stalks around a thin arm.
          const size = spec.berries * (0.8 + 0.4 * abs(sin(i * 7 + j * 3)))
          const q = add(at, ray(j * 2.4 + i), thick + size * 0.8)
          const c = shades ? shades[(i * 3 + j * j) % shades.length] : petal
          lathe(q, way.clone(), full ? lathes.star : lathes.bead, full ? 6 : 3, c, c, { radius: size, half: size })
        }
        const first = batch.count
        for (let k = 0; k <= sides; k++) put(add(at, ray((2 * PI * k) / sides + j), r), 3, k / sides, t, c, (j + k) % 2 ? 1.08 : 0.82)
        if (j) for (let k = 0; k < sides; k++) batch.quad(last + k, last + k + 1, first + k + 1, first + k)
        last = first
      }
    }
    return
  }
  // A central axis: wands and chains keep their width, panicles taper.
  const z0 = spec.from ?? 0.2,
    cone = head === 'cone',
    reach = spec.r ?? 0.1
  stem(v(0, 0, 0), v(0, 0, spec.end ?? 0.96), spec.stemWidth ?? 0.014)
  if (spec.solid) lathe(v(0, 0, (z0 + 1) / 2), v(0, 0, 1), lathes[spec.solid], full ? 14 : 7, colour(spec.core0, own), colour(spec.core1, own), { radius: reach, half: (1 - z0) / 2 })
  for (let i = 0; i < n; i++) {
    const t = (i + 0.5) / n
    const a = i * turn + phase
    const z = mix(z0, 1, cone ? 1 - sqrt(1 - t) * 0.98 : t)
    const near = cone ? (1 - (z - z0) / (1 - z0)) * (0.45 + 0.55 * sqrt((i * 0.618) % 1)) : 1 - (spec.taper ?? 0.35) * t
    const q = reach * near
    const lean = mix(spec.lean ?? 0.4, spec.leanTip ?? spec.lean ?? 0.4, t)
    const at = v(q * cos(a), q * sin(a), z)
    const axis = v(cos(lean) * cos(a), cos(lean) * sin(a), sin(lean))
    if (twigs && q > 0.03 && !spec.solid) pedicel(v(0, 0, max(0, z - q * 0.5)), at, i)
    flower(at, axis, r * (cone ? 1 : 1 - (spec.shrink ?? 0.35) * t), spec.spin === undefined ? i * 1.9 : spec.spin, i)
  }
}

// Collects a local copy for measuring and painting.
class Sketch {
  count = 0
  triangles = 0
  pos = []
  tint = []
  idx = []
  vertex(p, n, s, t, c) {
    this.count++
    this.pos.push(p.x, p.y, p.z)
    this.tint.push(c.r, c.g, c.b)
  }
  tri(a, b, c) {
    this.triangles++
    this.idx.push(a, b, c)
  }
  quad(a, b, c, d) {
    this.tri(a, b, c)
    this.tri(a, c, d)
  }
}
const local = (p, phase = 0) => ({ base: v(0, 0, 0), dir: v(0, 0, 1), len: 1, green: new Color(p.leaf), tint: white, phase })
const sizes = new WeakMap()

// The longest side of every inflorescence is one unit, so that `size` in the
// species table always states its overall span in leaf lengths.
export function flowerSpan(spec, p) {
  let span = sizes.get(spec)
  if (!span) {
    const sketch = new Sketch()
    buildFlower(sketch, spec, p, local(p), true)
    let high = 0.01,
      wide = 0.01
    for (let i = 0; i < sketch.pos.length; i += 3) {
      high = max(high, sketch.pos[i + 2])
      wide = max(wide, Math.hypot(sketch.pos[i], sketch.pos[i + 1]))
    }
    const unit = 1 / max(high, 2 * wide)
    sizes.set(spec, (span = { unit, high: high * unit, width: min(0.5, max(0.09, wide * unit)) }))
  }
  return span
}

export function drawFlower(batch, spec, p, item, full) {
  buildFlower(batch, spec, p, { ...item, len: item.len * flowerSpan(spec, p).unit }, full)
}

// Project the same model into the two flowering quadrants of the leaf atlas.
export function paintFlowers(p, spec, { albedo, orm, height, n }) {
  const side = n / 2
  const { unit, width } = flowerSpan(spec, p)
  const depth = new Float32Array(side * side)
  for (let tile = 0; tile < 2; tile++) {
    const sketch = new Sketch()
    buildFlower(sketch, spec, p, { ...local(p, (spec.face ?? 0) + tile * 1.3), len: unit }, true)
    // Look into an open corolla, but along the side of a spike or chain.
    const tilt = spec.tilt ?? ((spec.head ?? 'one') === 'one' ? 0.95 : 0.35)
    const s = sin(tilt),
      c = cos(tilt)
    const count = sketch.count
    const xs = new Float32Array(count),
      ys = new Float32Array(count),
      zs = new Float32Array(count)
    let low = 0,
      high = 0.01,
      wide = 0.01
    const mean = [0, 0, 0]
    for (let i = 0; i < count; i++) {
      const [x, y, z] = sketch.pos.slice(3 * i, 3 * i + 3)
      xs[i] = x
      ys[i] = z * c - y * s
      zs[i] = z * s + y * c
      low = min(low, ys[i])
      high = max(high, ys[i])
      wide = max(wide, abs(x))
      for (let k = 0; k < 3; k++) mean[k] += sketch.tint[3 * i + k] / count
    }
    wide = max(wide, width * 0.98)
    // Bake the hollows between florets, which a flat card cannot shade.
    const front = zs.reduce((a, b) => max(a, b), -1e9),
      back = zs.reduce((a, b) => min(a, b), front - 1e-3)
    const px = (side - 6) / (2 * wide),
      py = (side - 6) / (high - low)
    for (let i = 0; i < count; i++) {
      xs[i] = side / 2 + xs[i] * px
      ys[i] = 3 + (ys[i] - low) * py
    }
    const rand = random(p.seed + 311 * tile)
    depth.fill(-1e9)
    const hex = new Color().fromArray(mean).convertLinearToSRGB()
    const left = tile * side
    for (let y = 0; y < side; y++)
      for (let x = 0; x < side; x++) {
        const k = ((y + side) * n + x + left) * 4
        albedo[k] = 255 * hex.r
        albedo[k + 1] = 255 * hex.g
        albedo[k + 2] = 255 * hex.b
        albedo[k + 3] = 0
        orm[k] = 235
        orm[k + 1] = 175
        orm[k + 2] = 0
        orm[k + 3] = 255
        height[k / 4] = 0
      }
    const tone = new Color()
    for (let t = 0; t < sketch.triangles; t++) {
      const [a, b, d] = sketch.idx.slice(3 * t, 3 * t + 3)
      const area = (xs[b] - xs[a]) * (ys[d] - ys[a]) - (xs[d] - xs[a]) * (ys[b] - ys[a])
      if (abs(area) < 1e-6) continue
      const steep = Math.hypot(zs[b] - zs[a], zs[d] - zs[a]) * px
      const light = 0.6 + 0.36 / (1 + (1.4 * steep) / (sqrt(abs(area)) + 1)) + 0.08 * rand()
      const x0 = max(2, Math.floor(min(xs[a], xs[b], xs[d]))),
        x1 = min(side - 3, Math.ceil(max(xs[a], xs[b], xs[d])))
      const y0 = max(2, Math.floor(min(ys[a], ys[b], ys[d]))),
        y1 = min(side - 3, Math.ceil(max(ys[a], ys[b], ys[d])))
      for (let y = y0; y <= y1; y++)
        for (let x = x0; x <= x1; x++) {
          const e = ((xs[b] - x) * (ys[d] - y) - (xs[d] - x) * (ys[b] - y)) / area
          const f = ((xs[d] - x) * (ys[a] - y) - (xs[a] - x) * (ys[d] - y)) / area
          const g = 1 - e - f
          if (e < -0.02 || f < -0.02 || g < -0.02) continue
          const z = e * zs[a] + f * zs[b] + g * zs[d]
          const q = y * side + x
          if (z <= depth[q]) continue
          depth[q] = z
          const k = (y + side) * n + x + left
          tone.setRGB(...[0, 1, 2].map((i) => min(1, light * (0.62 + (0.42 * (z - back)) / (front - back)) * (e * sketch.tint[3 * a + i] + f * sketch.tint[3 * b + i] + g * sketch.tint[3 * d + i])))).convertLinearToSRGB()
          albedo[4 * k] = 255 * tone.r
          albedo[4 * k + 1] = 255 * tone.g
          albedo[4 * k + 2] = 255 * tone.b
          albedo[4 * k + 3] = 255
          height[k] = 0.16 * z
        }
    }
  }
}
