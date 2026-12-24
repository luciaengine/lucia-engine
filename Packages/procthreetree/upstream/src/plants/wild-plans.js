import { Color, Vector3 } from 'three'
import { frame } from './surfaces.js'
import { eye, palm, ray } from './wild-organs.js'

const up = new Vector3(0, 1, 0)

// Species whose habit, leaf and flower the shared templates cannot describe.
// Lengths are metres. Petal elevations e0 and e1 are radians over the plane of
// the flower: 1.5 follows the axis, 0 lies flat and negative values reflex.
const silver = new Color('#b7c8b4')
const wine = new Color('#7d1240')
const blush = new Color('#ffe3ee')
const cream = new Color('#d9e3a4')
const lemon = new Color('#eff0a0')
const orange = new Color('#f28a1c')

// Two-lipped corolla: a slim tube, a hooded upper lip, a broad notched lower lip.
function lipped(length, narrow, mouth, { hood = 0.42, lip = 0.6, throat, stamens = true } = {}) {
  return ({ organ, base, axis, r, colour, paint }) => {
    const side = axis.clone().cross(up).normalize(),
      top = side.clone().cross(axis).normalize()
    const end = organ.lathe(base, axis, [[0.4 * r, narrow * r], [length * 0.75 * r, narrow * 1.15 * r], [length * r, mouth * r]], colour, { sides: 7 })
    const petal = { axis, panel: 1, rows: 4, cols: 4 }
    organ.strip(end.clone().addScaledVector(top, mouth * 0.5 * r), top, hood * r, 0.2 * r, colour, { ...petal, shape: 'oval', pitch: 1.35, droop: 0.5, fold: -0.3 })
    const low = throat ? colour.clone().lerp(paint(throat), 0.6) : colour
    organ.strip(end.clone().addScaledVector(top, -mouth * 0.4 * r), top.clone().negate(), lip * r, 0.36 * r, low, { ...petal, cols: 6, shape: 'heart', notch: 0.2, pitch: 0.75, droop: 0.9 })
    for (const s of [-1, 1])
      organ.strip(end.clone().addScaledVector(side, s * mouth * 0.7 * r), side.clone().multiplyScalar(s), 0.28 * r, 0.13 * r, colour, { ...petal, rows: 3, cols: 2, shape: 'oval', pitch: 0.7, droop: 0.6 })
    if (stamens) for (const s of [-1, 1]) {
      const tip = end.clone().addScaledVector(axis, 0.55 * r).addScaledVector(top, 0.28 * r).addScaledVector(side, 0.05 * s * r)
      organ.curve([end, tip], 0.02 * r, 0.015 * r, colour, { sides: 3 })
      organ.ball(tip, axis, 0.04 * r, 0.05 * r, paint('#e8b04a'), 4, 2)
    }
  }
}
// Upright bells at the tip and in the uppermost leaf axils.
function bells({ point, axis, a, size, rng, inBud, show, flower, f }) {
  for (let k = 0; k < 6; k++) {
    const b = a + k * 2.4,
      tier = k < 3 ? 1 : 0.89
    const d = ray(b)
    const at = point(tier).addScaledVector(d, 0.006)
    const lean = d.multiplyScalar(k ? 0.42 : 0.08).add(axis).normalize()
    const mouth = flower(at, lean, b, size * (0.85 + 0.25 * rng()), f, !inBud && k !== 4)
    show(mouth, 0.04, lean)
  }
}

const rose = new Color('#d0508e')
const gold = new Color('#ffcc4a')
const soot = new Color('#1d1220')

const blotch = (c, t, x) => { if (t < 0.24 - 0.05 * x * x) c.lerp(soot, 0.92) }
// Irregular soft patches painted into a finely divided leaf.
const mottle = (hex, strength, scale = 260) => {
  const c = new Color(hex)
  return (col, t, x, y = 0) => {
    const u = x * 3.1 + 1.7,
      v = (y || t) * scale / 26
    const n = Math.sin(u * 2.3 + 1.9 * Math.sin(v * 1.3)) + Math.sin(v * 1.7 + 2.1 * Math.sin(u * 1.9))
    if (n > 0.35) col.lerp(c, strength * Math.min(1, (n - 0.35) * 2))
  }
}
// A floating pad: nearly circular, with the slit behind the petiole.
const pad = Array.from({ length: 17 }, (_, i) => {
  const a = Math.PI - 0.13 - ((Math.PI - 0.13) * i) / 16
  return [Math.sin(a) * (i ? 1 : 0.97), Math.cos(a) * (i ? 1 : 0.97)]
})
pad.unshift([0, 0])

const sunflower = (r, n, hex) => ({ r, petals: [{ n, w: 0.095, shape: 'ray', e0: 0.12, e1: -0.08, from: 0.28, rows: 4, cols: 2, ragged: 0.15 }],
  disc: [0.32, 0.16, hex, 20], calyx: { n: 9, len: 0.46, w: 0.12, e0: 0.2, e1: 0.1 }, bud: [0.3, 0.24], fruit: [0.36, 0.2, '#6b5236'] })
// Goldenrod heads: a few short rays round a tiny disc.
const goldHead = (r) => ({ r, petals: [{ n: 6, w: 0.2, shape: 'ray', e0: 0.35, e1: 0, from: 0.2, rows: 2, cols: 1, ragged: 0.4, stir: 0.5 }],
  button: [0.34, 0.36, '#f6c81c'], bud: [0.26, 0.4], fruit: [0.5, 0.6, '#d8c49c'] })

// Pea flower: an upright banner over two wings that hide the keel.
function pea(size) {
  return ({ organ, base, axis, r, colour, rng, paint }) => {
    const side = axis.clone().cross(up).normalize(),
      top = side.clone().cross(axis).normalize()
    const petal = { axis, panel: 1, rows: 4, cols: 2 }
    const pale = colour.clone().lerp(paint('#f3e6ff'), 0.35 + 0.3 * rng())
    organ.strip(base.clone().addScaledVector(axis, 0.16 * r), top, 0.78 * r, size * 0.8 * r, pale, { ...petal, rows: 3, shape: 'oval', pitch: 1.05, droop: 0.9, fold: -0.3 })
    for (const s of [-1, 1])
      organ.strip(base.clone().addScaledVector(side, 0.05 * s * r), axis, 0.92 * r, 0.24 * r, colour, { ...petal, axis: side.clone().multiplyScalar(s), shape: 'oval', pitch: 0.28, droop: 0.55 })
  }
}
function poppyBud({ organ, point, a, size, green, stemColour }) {
  const top = point(1),
    d = ray(a),
    l = 0.03 * size
  const crown = top.clone().addScaledVector(d, l * 0.6).addScaledVector(up, l)
  const end = top.clone().addScaledVector(d, l * 1.2).addScaledVector(up, l * 0.35)
  organ.curve([top, crown, end], 0.0012, 0.0011, stemColour, { steps: 7 })
  organ.ball(end.clone().addScaledVector(up, -0.009 * size), up, 0.0065 * size, 0.0115 * size, green, 8, 6)
}
// One continuous spathe: a fluted tube whose back runs on into the hood.
function pulpit({ organ, point, a, size, petalColour, stemColour, paint, inBud, seed, show, rng }) {
  const base = point(1),
    f = ray(0.3 * Math.sin(a) + 0.6),
    s = f.clone().cross(up).negate()
  const pale = paint('#b9cf86')
  if (seed) {
    for (let k = 0; k < 46; k++) {
      const d = ray(k * 2.4)
      organ.ball(base.clone().addScaledVector(d, 0.012).addScaledVector(up, 0.001 * k), d, 0.0062, 0.0062, paint('#c8402a'), 5, 3)
    }
    show(base, 0.05, f)
    return
  }
  const tall = 0.07 * size,
    wide = 0.019 * size
  const stripe = (i, k, t) => (i % 2 ? petalColour : pale).clone().multiplyScalar(k + 0.2 * t)
  // Open tube. The rim rolls outwards at the front and sides.
  organ.grid(12, 24, 1, (t, u, j, i) => {
    const a = 2 * Math.PI * u,
      front = 0.5 - 0.5 * Math.cos(a),
      lip = Math.max(0, (t - 0.82) / 0.18)
    const radius = wide * (0.5 + 0.5 * t ** 0.8 + 0.45 * lip * lip * front)
    const pos = base.clone().addScaledVector(up, tall * t - 0.004 * size * lip ** 3 * front)
      .addScaledVector(f, -radius * Math.cos(a)).addScaledVector(s, radius * Math.sin(a))
    return [pos, (i % 4 === 2 ? pale.clone().lerp(petalColour, 0.55) : pale).clone().multiplyScalar(0.85 + 0.2 * t)]
  })
  // Hood: rises from the back of the rim, then folds forward over the mouth to a point.
  const length = 0.135 * size,
    bend = inBud ? 2.7 : 2.25,
    rows = 18
  const spine = [[-wide, tall * 0.97]]
  for (let j = 0; j < rows; j++) {
    const e = bend * ((j + 0.5) / rows) ** 0.95,
      [x, y] = spine[j]
    spine.push([x + (Math.sin(e) * length) / rows, y + (Math.cos(e) * length) / rows])
  }
  organ.grid(rows, 14, 1, (t, u, j, i) => {
    const e = bend * t ** 0.95,
      half = 1.75 * (1 - t ** 1.7) ** 0.9 + 0.02,
      rho = wide * (1 + 0.45 * Math.sin(Math.PI * Math.min(1, 1.15 * t))),
      phi = (2 * u - 1) * half
    const inward = f.clone().multiplyScalar(Math.cos(e)).addScaledVector(up, -Math.sin(e))
    const pos = base.clone().addScaledVector(f, spine[j][0]).addScaledVector(up, spine[j][1])
      .addScaledVector(s, rho * Math.sin(phi)).addScaledVector(inward, rho * (1 - Math.cos(phi)))
    return [pos, stripe(i, 0.85, t).lerp(petalColour, 0.4 + 0.6 * t)]
  })
  // The club stands clear of the tube, under the hood.
  const club = paint('#c9cf86'),
    crown = base.clone().addScaledVector(up, 1.26 * tall)
  organ.curve([base, base.clone().addScaledVector(up, 0.7 * tall), crown], 0.0032 * size, 0.0046 * size, club, { sides: 8, steps: 5 })
  organ.ball(crown, up, 0.0047 * size, 0.006 * size, club, 8, 4)
  show(base.clone().addScaledVector(up, 1.05 * tall), 0.085, f)
}
// Swollen two-lipped tube with a beaked upper lip closing over the lower one.
function turtle({ organ, base, axis, r, colour, paint }) {
  const side = axis.clone().cross(up).normalize(),
    top = side.clone().cross(axis).normalize()
  const end = organ.lathe(base, axis, [[0.1 * r, 0.14 * r], [0.5 * r, 0.34 * r], [1 * r, 0.42 * r], [1.4 * r, 0.4 * r]], colour, { sides: 9 })
  const petal = { axis, panel: 1, rows: 6, cols: 6, shape: 'oval' }
  organ.strip(end.clone().addScaledVector(top, 0.38 * r).addScaledVector(axis, -0.35 * r), top, 0.95 * r, 0.44 * r, colour, { ...petal, pitch: 1.75, droop: -0.85, fold: -0.5 })
  organ.strip(end.clone().addScaledVector(top, -0.34 * r).addScaledVector(axis, -0.2 * r), top.clone().negate(), 0.72 * r, 0.4 * r, colour, { ...petal, pitch: 1.5, droop: 0.9, fold: -0.35, notch: 0.12 })
  organ.ball(end, axis, 0.3 * r, 0.06 * r, paint('#8d8a4c'), 8, 3)
}
// Inflated penstemon tube with two short upper lobes and three lower ones.
function trumpet(organ, base, axis, r, colour, vein) {
  const side = axis.clone().cross(up).normalize(),
    top = side.clone().cross(axis).normalize()
  const end = organ.lathe(base, axis, [[0, 0.13 * r], [0.45 * r, 0.17 * r], [0.9 * r, 0.36 * r], [1.5 * r, 0.42 * r]], colour, { sides: 9, shade: (c, t, u, i) => { if (i % 3 === 0 && t > 0.4) c.lerp(vein, 0.5) } })
  for (const [k, a] of [0.55, -0.55, 2.2, Math.PI, -2.2].entries()) {
    const d = top.clone().multiplyScalar(Math.cos(a)).addScaledVector(side, Math.sin(a))
    organ.strip(end.clone().addScaledVector(d, 0.38 * r), d, (k < 2 ? 0.34 : 0.42) * r, 0.23 * r, colour, { axis, panel: 1, shape: 'round', pitch: k < 2 ? 1.1 : 0.75, droop: 0.7, rows: 4, cols: 2 })
  }
}
// Three veined falls with a yellow signal, three upright standards, three styles.
function iris({ organ, base, axis, around, spin, r, colour, paint }) {
  const signal = paint('#ffd23c'),
    dark = colour.clone().multiplyScalar(0.42),
    pale = paint('#f1eaff')
  organ.lathe(base, axis, [[-0.3 * r, 0.05 * r], [-0.1 * r, 0.09 * r], [0.05 * r, 0.06 * r]], paint('#6d8a58'), { sides: 6 })
  for (let i = 0; i < 3; i++) {
    const a = spin + (i * 2 * Math.PI) / 3,
      d = around(a),
      e = around(a + Math.PI / 3)
    organ.strip(base, d, 1.12 * r, 0.33 * r, colour, { axis, panel: 1, shape: 'wedge', pitch: 0.75, droop: 1.75, rows: 11, cols: 8, fold: 0.1, ripple: 0.05, shade: (c, t, x) => {
      if (t < 0.2) c.lerp(dark, 0.4)
      const mark = Math.max(0, 1 - Math.hypot((t - 0.36) / 0.17, x / 0.5))
      if (Math.abs(x) > 0.05 && Math.round((x + 1) * 4) % 2) c.lerp(t < 0.62 ? pale : dark, t < 0.62 ? 0.32 : 0.35)
      c.lerp(signal, Math.min(1, 1.7 * mark))
    } })
    organ.strip(base, e, 0.86 * r, 0.17 * r, colour, { axis, panel: 1, shape: 'obovate', pitch: 1.3, droop: 0.3, rows: 6, cols: 4, fold: 0.25 })
    organ.strip(base.clone().addScaledVector(axis, 0.03 * r), d, 0.58 * r, 0.12 * r, colour.clone().lerp(pale, 0.35), { axis, panel: 1, shape: 'strap', pitch: 0.9, droop: 0.75, rows: 6, cols: 4, fold: -0.4 })
  }
}
// Loose star-lobed disc florets with long forked styles.
function florets({ organ, base, axis, around, r, colour, vary }) {
  const top = base.clone().addScaledVector(axis, 1.42 * r)
  for (let k = 0; k < 13; k++) {
    const d = around(k * 2.4),
      q = 0.3 * Math.sqrt(k / 13)
    const mouth = top.clone().addScaledVector(d, (q * 1.7 + 0.05) * r).addScaledVector(axis, 0.55 * r * vary(0.3))
    const out = d.clone().multiplyScalar(q * 2.2).add(axis).normalize()
    organ.curve([top.clone().addScaledVector(d, q * r), mouth], 0.05 * r, 0.08 * r, colour, { sides: 4 })
    const ring = frame(out)
    for (let j = 0; j < 5; j++) organ.strip(mouth, ring(j * 1.257), 0.3 * r, 0.05 * r, colour, { axis: out, panel: 1, shape: 'lance', pitch: 0.5, droop: 0.9, rows: 2, cols: 1 })
    organ.curve([mouth, mouth.clone().addScaledVector(out, 0.6 * r).addScaledVector(d, 0.12 * r)], 0.022 * r, 0.012 * r, colour.clone().multiplyScalar(1.3), { sides: 3 })
  }
}
// Milkweed umbels droop from the upper axils while the leafy tip grows on.
function axillary({ umbel, point, a, size }) {
  // Heavy, crowded umbels on stout stalks from the upper leaf axils.
  for (let k = 0; k < 5; k++)
    umbel(point(0.955 - 0.07 * k), a + 0.8 + k * 2.2, 0.05 + 0.007 * k, { n: 72, reach: 0.056, low: -0.55, pack: 0.95, loose: 0.1, sag: 0.3,
      closed: k < 1 ? 0.4 : 0.06, girth: 0.0008, zoom: 1.5, tilt: k < 1 ? 0.65 : 0.15 }, size)
}

// Meadowsweet: ascending arms of unequal length, each set with small dense
// clusters at different heights. The outer arms often overtop the centre.
function froth({ organ, point, axis, a, size, rng, vary, stemColour, inBud, show, flower, f }) {
  const pale = stemColour.clone().lerp(new Color('#c3c888'), 0.6)
  const arms = 8
  for (let k = 0; k < arms; k++) {
    const node = point(1 - 0.115 * (k / arms)),
      b = a + k * 2.4,
      l = (k ? 0.065 + 0.08 * rng() : 0.05) * size,
      e = k ? 0.4 + 0.65 * rng() : 1.45
    const at = (t) => node.clone().addScaledVector(ray(b), l * Math.cos(e) * t).addScaledVector(up, l * Math.sin(e) * t ** 1.3)
    organ.curve([node, at(0.5), at(1)], 0.0013, 0.0008, pale, { sides: 4, steps: 4 })
    for (let j = 0; j < 4; j++) {
      const c = b + j * 2.4,
        out = j ? (0.016 + 0.012 * rng()) * size : 0
      const from = at(1 - 0.2 * j),
        hub = from.clone().addScaledVector(ray(c), out).addScaledVector(up, 0.55 * out)
      if (j) organ.curve([from, hub], 0.0007, 0.0005, pale, { sides: 3 })
      const ball = 0.0175 * size * vary(0.5)
      for (let m = 0; m < 11; m++) {
        const y = 1 - (1.15 * (m + 0.5)) / 11,
          q = Math.sqrt(1 - y * y)
        const d = ray(c + m * 2.4).multiplyScalar(q).addScaledVector(up, y)
        flower(hub.clone().addScaledVector(d, ball * vary(0.35)), d.clone().addScaledVector(up, 0.7).normalize(), m, size ** 0.3 * vary(0.3), f, !inBud && rng() > 0.08 + 0.35 * (j === 0))
      }
    }
  }
  show(point(1).addScaledVector(up, 0.03 * size), 0.13 * size, axis.clone().addScaledVector(ray(a), 0.4).normalize())
}

const violetInk = new Color('#8c74b8')
const slate = new Color('#4d5fd2')
const white = new Color('#ffffff')
// Radiating pencil lines within a petal.
const pencil = (hex, strength, lines = 2) => {
  const c = new Color(hex)
  return (col, t, x) => { if (t < 0.92 && Math.abs(Math.sin(lines * Math.PI * x + Math.PI / 2)) > 0.9) col.lerp(c, strength) }
}
const peltate = Array.from({ length: 15 }, (_, i) => {
  const a = Math.PI - (Math.PI * i) / 14,
    r = i % 2 ? 1 : 0.965
  return [Math.sin(a) * r, Math.cos(a) * r]
})
const celery = [[0, 0], [0.1, 0.16], [0.27, 0.42], [0.45, 0.72], [0.3, 0.68], [0.24, 0.9], [0.13, 0.8], [0, 1]]
// Tiny umbel floret; the cards carry thousands, so four triangles per petal.
const floret = (r, hex) => ({ r, petals: [{ n: 5, w: 0.46, shape: 'heart', e0: 0.2, e1: -0.1, from: 0.05, rows: 2, cols: 1, stir: 0.3 }], bud: [0.4, 0.4], button: [0.2, 0.16, hex], fruit: [0.3, 0.75] })
const campion = (r, w, notch, calyx, extra) => ({ r, calyx, petals: [{ n: 5, w, shape: 'heart', e0: 0.16, e1: -0.05, notch, from: 0.12, rows: 6, cols: 6, fold: 0.05 },
  { n: 10, w: 0.05, len: 0.24, shape: 'oval', e0: 1.1, e1: 0.9, from: 0.11, rows: 2, cols: 1 }], bud: [0.16, 0.3], ...extra })

// A violet faces sideways: two raised petals, two at the sides, a veined lip
// and a blunt spur behind.
const violet = (spurHex) => ({ organ, base, axis, r, colour, green, paint }) => {
  const side = axis.clone().cross(up).normalize(),
    top = side.clone().cross(axis).normalize()
  const ink = paint('#2c1650'),
    pale = paint('#f2ecff')
  for (const [k, a] of [0.42, -0.42, 1.75, -1.75, Math.PI].entries()) {
    const d = top.clone().multiplyScalar(Math.cos(a)).addScaledVector(side, Math.sin(a))
    const lip = k === 4
    organ.strip(base.clone().addScaledVector(d, 0.05 * r), d, (lip ? 1.08 : k < 2 ? 0.98 : 0.92) * r, (lip ? 0.36 : 0.27) * r, colour, { axis, panel: 1, shape: 'obovate', pitch: k < 2 ? 0.25 : 0.42, droop: k < 2 ? 0.5 : 0.35, rows: 8, cols: lip ? 8 : 4, fold: 0.06,
      shade: (c, t, x) => {
        if (k > 1 && t < 0.42) c.lerp(pale, 0.75 * (1 - t / 0.42))
        if (lip && t > 0.12 && t < 0.62 && Math.round((x + 1) * 4) % 2) c.lerp(ink, 0.75)
      } })
  }
  organ.curve([base.clone().addScaledVector(axis, 0.02 * r), base.clone().addScaledVector(axis, -0.34 * r), base.clone().addScaledVector(axis, -0.66 * r).addScaledVector(top, 0.14 * r)], 0.12 * r, 0.1 * r, spurHex ? paint(spurHex) : colour, { sides: 6, steps: 4 })
  organ.ball(base.clone().addScaledVector(axis, 0.06 * r), axis, 0.07 * r, 0.07 * r, paint('#f5a52c'), 5, 3)
  for (let k = 0; k < 5; k++) organ.strip(base.clone().addScaledVector(axis, -0.1 * r), frame(axis)(k * 1.257), 0.36 * r, 0.09 * r, green, { axis, pitch: 0.3, droop: 0.2, rows: 3, cols: 1 })
}
// Foxglove bell: a hanging tube with a pale, spotted lower lip.
const bell = (lip, spot) => ({ organ, base, axis, r, colour, paint }) => {
  const side = axis.clone().cross(up).normalize(),
    top = side.clone().cross(axis).normalize()
  const pale = paint(lip),
    dark = paint(spot)
  const end = organ.lathe(base, axis, [[0, 0.16 * r], [0.25 * r, 0.27 * r], [0.7 * r, 0.33 * r], [1.35 * r, 0.44 * r], [1.75 * r, 0.52 * r]], colour, { sides: 12, shade: (c, t) => c.lerp(pale, 0.35 * (1 - t) ** 2) })
  for (const a of [0, 1.5, -1.5, 2.45, -2.45, Math.PI]) {
    const low = Math.abs(a) > 2.9
    const d = top.clone().multiplyScalar(Math.cos(a)).addScaledVector(side, Math.sin(a))
    organ.strip(end.clone().addScaledVector(d, 0.47 * r), d, (low ? 0.42 : 0.22) * r, 0.32 * r, low ? colour.clone().lerp(pale, 0.5) : colour, { axis, panel: 1, shape: 'round', pitch: 1.05, droop: 0.75, rows: 4, cols: 4 })
  }
  for (let k = 0; k < 9; k++)
    organ.ball(end.clone().addScaledVector(top, -0.37 * r + 0.012 * r * (k % 3)).addScaledVector(axis, (-0.12 - 0.13 * k) * r * 0.8).addScaledVector(side, ((k * 5) % 7 - 3) * 0.07 * r), top, 0.035 * r, 0.02 * r, dark, 5, 2)
}
// Hooked bracts round a burr, with a brush of purple florets.
const burr = ({ organ, base, axis, around, r, colour, green, vary, paint }) => {
  const centre = base.clone().addScaledVector(axis, 0.75 * r)
  organ.ball(centre, axis, 0.72 * r, 0.72 * r, green, 9, 6, 3)
  const tip = green.clone().lerp(paint('#d9c08a'), 0.45)
  for (let k = 0; k < 44; k++) {
    const y = 1 - (1.75 * (k + 0.5)) / 44,
      d = around(k * 2.4).multiplyScalar(Math.sqrt(1 - y * y)).addScaledVector(axis, y).normalize()
    organ.strip(centre.clone().addScaledVector(d, 0.66 * r), d, 0.42 * r, 0.03 * r, tip, { axis: Math.abs(d.y) > 0.9 ? new Vector3(1, 0, 0) : up, pitch: 0, droop: 0.8, rows: 2, cols: 1, shape: 'linear' })
  }
  for (let k = 0; k < 16; k++)
    organ.strip(centre.clone().addScaledVector(axis, 0.6 * r).addScaledVector(around(k * 2.4), 0.24 * r * Math.sqrt(k / 16)), around(k * 2.4), 0.62 * r * vary(0.3), 0.05 * r, colour, { axis, panel: 1, shape: 'strap', pitch: 1.4 - 0.45 * Math.sqrt(k / 16), droop: 0.3, rows: 2, cols: 1 })
}
// Spurred corydalis floret held sideways.
// Conical plume that carries the line of the arching stem beyond its last leaf.
function creamPlume({ organ, point, axis, a, size, rng, inBud, show, flower, f, green }) {
  const foot = point(0.985),
    way = axis.clone().multiplyScalar(0.8).addScaledVector(up, 0.75).normalize(),
    around = frame(way),
    long = 0.115 * size
  const at = (t) => foot.clone().addScaledVector(way, long * t).addScaledVector(up, 0.1 * long * t * t)
  organ.curve([foot, at(0.5), at(1)], 0.0017, 0.0007, green, { sides: 5, steps: 4 })
  for (let k = 0; k < 20; k++) {
    const t = 0.1 + (0.9 * k) / 20,
      ring = around(a + k * 2.4),
      reach = 0.05 * size * (1 - 0.86 * t) * (0.8 + 0.4 * rng())
    const node = at(t),
      tip = node.clone().addScaledVector(ring, reach).addScaledVector(way, reach * 0.75)
    organ.curve([node, tip], 0.0007, 0.0004, green, { sides: 3 })
    const n = Math.max(2, Math.round(11 * (1 - 0.72 * t)))
    for (let j = 0; j < n; j++) {
      const out = around(j * 2.4 + k).multiplyScalar(0.8).addScaledVector(ring, 0.5).addScaledVector(up, 0.3).normalize()
      const spot = node.clone().lerp(tip, 0.25 + (0.75 * (j + 1)) / n).addScaledVector(out, 0.0045)
      flower(spot, out, j, size * (0.85 + 0.3 * rng()), f, !inBud && rng() > 0.06)
    }
  }
  show(at(0.5), 0.07, way.clone().addScaledVector(ray(a), 0.5).normalize())
}
// Few-flowered pinkish umbels on short stalks at the joints of the runner.
function pennywortUmbels({ organ, point, rng, show, stemColour, paint, green }) {
  for (const t of [0.3, 0.62, 0.9]) {
    const foot = point(t), d = ray(6.28 * rng())
    const top = foot.clone().addScaledVector(d, 0.01).addScaledVector(up, 0.026 + 0.012 * rng())
    organ.curve([foot, foot.clone().lerp(top, 0.5).addScaledVector(d, -0.002), top], 0.0005, 0.0004, stemColour, { sides: 3, steps: 3 })
    for (let k = 0; k < 5; k++) {
      const out = ray(k * 2.4)
      const at = top.clone().addScaledVector(out, k ? 0.0026 : 0).addScaledVector(up, k ? 0.0006 : 0.0024)
      organ.ball(at, up, 0.0019, 0.0016, k === 3 ? green : paint(k % 2 ? '#f1cdd2' : '#e3a3ae'), 5, 3)
    }
  }
  show(point(0.7).addScaledVector(up, 0.05), 0.05, new Vector3(0, 0.6, 0.8))
}
const corydalis = ({ organ, base, axis, r, colour, paint }) => {
  const side = axis.clone().cross(up).normalize(),
    top = side.clone().cross(axis).normalize()
  const soft = colour.clone().lerp(white, 0.04),
    pale = colour.clone().lerp(white, 0.5)
  // A slim body with a long, down-curled spur; two broad lips flare at the mouth.
  const at = (y, x) => base.clone().addScaledVector(axis, y * r).addScaledVector(top, x * r)
  organ.curve([at(-1.02, -0.1), at(-1.08, 0.08), at(-0.8, 0.24), at(-0.1, 0.12), at(0.52, 0.02)], 0.08 * r, 0.17 * r, soft, { sides: 5, steps: 6, end: colour.clone().lerp(white, 0.3) })
  const lip = { axis, panel: 1, shape: 'ray', rows: 5, cols: 4, fold: -0.16, shade: (c, t) => c.lerp(pale, 0.8 * Math.max(0, 1 - 2 * t)) }
  organ.strip(at(0.46, 0.08), top, 0.52 * r, 0.27 * r, colour, { ...lip, pitch: 1.15, droop: 1.6, notch: 0.12 })
  organ.strip(at(0.46, -0.04), top.clone().negate(), 0.58 * r, 0.32 * r, colour, { ...lip, pitch: 1.1, droop: 1.3, notch: 0.16 })
  organ.curve([at(0.48, 0.02), at(0.74, 0.01)], 0.09 * r, 0.05 * r, pale, { sides: 4 })
}
// Wedge-shaped corydalis leaflet, cut into three blunt, notched lobes.
const cutWedge = [[0, 0], [0.07, 0.24], [0.3, 0.42], [0.5, 0.56], [0.52, 0.7], [0.4, 0.75], [0.36, 0.86], [0.24, 0.83], [0.12, 0.56], [0.2, 0.78], [0.2, 0.95], [0.08, 0.99], [0, 0.88]]
// Bell of the wild ginger: a short brownish urn, a dark throat and three pointed lobes.
const gingerBell = ({ organ, base, axis, around, spin, r, colour, paint }) => {
  const skin = paint('#a27a5c')
  organ.lathe(base, axis, [[-0.1 * r, 0.12 * r], [0.12 * r, 0.42 * r], [0.5 * r, 0.5 * r], [0.85 * r, 0.42 * r]], skin, { sides: 9 })
  organ.lathe(base, axis, [[0.85 * r, 0.42 * r], [0.6 * r, 0.02 * r]], paint('#35161a'), { sides: 9 })
  for (let k = 0; k < 3; k++) {
    const d = around(spin + (k * 2 * Math.PI) / 3)
    organ.strip(base.clone().addScaledVector(axis, 0.83 * r).addScaledVector(d, 0.33 * r), d, 0.85 * r, 0.4 * r, paint('#8d4a50'), { axis, panel: 1, shape: 'tepal', pitch: 0.75, droop: 0.9, rows: 5, cols: 4, shade: (c, t) => c.lerp(skin, 0.7 * t * t) })
  }
}
// Clover floret: a slim keeled tube with one narrow folded standard.
const cloverFloret = ({ organ, base, axis, r, colour, rng, paint }) => {
  const c = colour.clone().lerp(paint('#ffe3ee'), 0.05 + 0.32 * rng())
  const end = organ.lathe(base, axis, [[0, 0.1 * r], [0.62 * r, 0.12 * r]], c.clone().lerp(white, 0.35), { sides: 4 })
  const out = axis.clone().cross(new Vector3(0.3, 1, 0.2)).normalize()
  organ.strip(end, axis, 0.72 * r, 0.12 * r, c, { axis: out, panel: 1, shape: 'lance', pitch: 0.12, droop: -0.3, rows: 3, cols: 2, fold: 0.6 })
}
// Soft cylinder of silky hairs over minute pink florets.
function hareTail({ organ, point, axis, a, size, rng, show, green, petalColour, inBud }) {
  const top = point(1),
    l = 0.0098 * size,
    w = 0.0036 * size
  const centre = top.clone().addScaledVector(axis, l)
  organ.ball(centre, axis, w, l, inBud ? green : petalColour.clone().lerp(white, 0.2), 6, 4)
  const hair = petalColour.clone().lerp(white, 0.68),
    around = frame(axis)
  // Long soft calyx teeth, brushed towards the tip, hide the florets.
  for (let k = 0; k < 56; k++) {
    const y = 1 - (2 * (k + 0.5)) / 56
    const d = around(k * 2.4 + a)
    const at = centre.clone().addScaledVector(axis, l * y * 0.95).addScaledVector(d, w * 0.85 * Math.sqrt(1 - y * y * 0.9))
    organ.strip(at, d, (0.0042 + 0.0028 * rng()) * size, 0.00065, hair.clone().multiplyScalar(0.82 + 0.3 * rng()), { axis, panel: 1, shape: 'linear', pitch: 0.4 + 0.75 * Math.max(0, y), droop: -0.45, rows: 2, cols: 1 })
  }
  show(centre, 0.02, axis)
}
// Paired discs of a dock in fruit, whorled along the branches.
const dockFruit = (r) => ({ r, petals: [{ n: 3, w: 0.55, shape: 'round', e0: 0.6, e1: 0.4, from: 0.02, rows: 2, cols: 2, stir: 0.4 }], bud: [0.4, 0.5], fruit: [0.5, 0.6, '#a8512e'] })
const glow = (c) => c.multiplyScalar(1.5)
const picotee = (c, t, x) => c.lerp(slate, 0.1 + 0.65 * Math.max(0, (Math.max(Math.abs(x), t * 1.05) - 0.62) / 0.4))
const scarlet = new Color('#d8261c')
const leafy = new Color('#9fb76a')
const saffron = (c, t, x) => { c.lerp(white, 0.5 * Math.max(0, 1 - 2.4 * t)); if (Math.abs(x) < 0.06) c.lerp(white, 0.2) }
const cloverLeaf = (len) => ({ len, w: len * 0.3, shape: 'oval', rows: 8, cols: 4, droop: 0.35, fold: 0.14, shade: (c, t, x) => {
  // Pale chevron across the middle of every leaflet.
  if (Math.abs(t - 0.52 + 0.22 * Math.abs(x)) < 0.07) c.lerp(cream, 0.45)
} })
const robertLeaf = (len) => ({ len: len * 0.12, ternate: true, angle: 1.35, pitch: 0.25, droop: 0.4,
  leaflet: { len, w: len * 0.36, shape: 'oval', lobes: 3, depth: 0.72, sweep: 0.8, cols: 2, fold: 0.1, stalk: len * 0.12 } })
// Fleshy flat leaves carry no net of veins, so they use the smooth panel.
const sedum = (leafHex, edge, stems) => ({
  stems, stature: 0.88, uneven: 0.2, girth: 0.0038, fine: 0.7, root: 0.16, splay: 0.42, bow: 0.05, stemColour: edge ? '#8a3a52' : '#93a878',
  leaves: [{ n: 9, from: 0.06, to: 0.9, whorl: 2, taper: 0.3, leaf: { len: 0.112, w: 0.034, shape: 'oval', teeth: 0.06, rows: 9, cols: 4, panel: 1, fold: 0.1, pitch: 0.55, droop: 0.45, colour: leafHex, roll: 0.3,
    shade: (c, t, x) => { if (Math.abs(x) < 0.05) c.multiplyScalar(1.1); if (edge && Math.abs(x) > 0.9) c.lerp(new Color(edge), 0.6) } } }],
  head: { type: 'corymb', arms: 17, n: 15, reach: 0.06, cluster: 0.021, lift: 0.4, dome: 0.42, bulge: 1.1, depth: 0.045, girth: 0.0015, tilt: 0.7, closed: 0.12, stalk: edge ? '#c08a90' : '#a9bd8c' },
  flower: { r: 0.0092, petals: [{ n: 5, w: 0.27, shape: 'lance', e0: 0.5, e1: 0.1, rows: 2, cols: 1, from: 0.05 }], button: [0.2, 0.32, edge ? '#c96a80' : '#c94858'], bud: [0.32, 0.45], fruit: [0.35, 0.5, '#8a3f3a'] },
})

const strap = { shape: 'strap', fold: 0.35, rows: 9 }
const fern = (len, extra) => ({ len, pairs: 5, rank: 2, inner: 3, branch: 0.42, girth: 0.0012,
  leaflet: { len: len * 0.16, w: len * 0.034, shape: 'lance', rows: 2, cols: 1, fold: 0 }, ...extra })
// A leaf of three cut leaflets, as in anemones and columbines.
const cutLeaflet = (len, lobes = 3, depth = 0.42, extra) => ({ len, outline: palm(lobes, depth, { arc: 1.35, point: 1.3, teeth: 0.1, back: 0.86, steps: 6 }),
  palmate: true, nerve: 0.1, rings: 2, cup: 0.3, ...extra })

// `girdle` is how far a species reaches beyond its catalogue spread. The
// distant cutouts widen by the same factor.
export const wildPlans = {
  Ramsons: {
    girdle: 1.25,
    // Paired leaves on long stalks arch over a patch of leafless scapes.
    stems: 5, stature: 0.9, uneven: 0.22, girth: 0.0017, fine: 0.8, sides: 3, root: 0.38, splay: 0.3, bow: 0.1, stemColour: '#8fa865',
    basal: { n: 17, crowns: 6, fan: 0.35, leaf: { petiole: 0.075, stand: 0.95, girth: 0.0014, len: 0.15, w: 0.029, shape: 'oval', pitch: 0.75, droop: 1.15, fold: 0.18, rows: 7, cols: 4 } },
    head: { type: 'umbel', n: 15, reach: 0.028, low: 0.05, loose: 0.3, girth: 0.0006, closed: 0.05, zoom: 1.6 },
    flower: { r: 0.0135, petals: [{ n: 6, w: 0.18, shape: 'lance', e0: 0.45, e1: 0.08, from: 0.06, rows: 3, cols: 2 }],
      stamens: { n: 6, len: 0.38, spread: 0.26, ring: true, colour: '#ffffff', anther: '#e9e2b8', fat: 0.05 }, pistil: [0.13, 0.26, '#9db262'], bud: [0.2, 0.42, '#f3f4e2'] },
  },
  'Canada Anemone': {
    girdle: 1.2,
    // A spreading colony: each scape rises through a ruff of three stalkless leaves.
    stems: 8, stature: 0.95, uneven: 0.28, girth: 0.0017, fine: 0.7, root: 0.5, splay: 0.42, bow: 0.1, stemColour: '#8f9a62',
    basal: { n: 14, crowns: 7, fan: 0.3, leaf: { petiole: 0.17, stand: 1.05, scatter: 0.6, girth: 0.0015, len: 0.085, outline: palm(5, 0.66, { arc: 2.5, point: 1.2, back: 0.82, teeth: 0.13, steps: 7 }), palmate: true, nerve: 0.14, pitch: 0.12, droop: 0.45, cup: 0.12 } },
    leaves: [{ at: 0.62, n: 1, whorl: 3, leaf: { len: 0.078, outline: palm(3, 0.6, { arc: 1.35, point: 1.2, back: 0.9, teeth: 0.14, steps: 8 }), palmate: true, nerve: 0.14, pitch: 0.35, droop: 0.6 } }],
    head: { type: 'single', lean: 0.55, zoom: 1.6 },
    flower: { r: 0.028, petals: [{ n: 5, w: 0.42, shape: 'obovate', e0: 0.35, e1: 0.02, from: 0.05, rows: 6, cols: 4, fold: 0.08, ragged: 0.14 }],
      stamens: { n: 30, len: 0.26, spread: 0.3, colour: '#f3efc0', anther: '#f0c437', fat: 0.04 }, pistil: [0.12, 0.2, '#a9bd55'], bud: [0.3, 0.4, '#e6ead0'], fruit: [0.3, 0.3] },
  },
  Pigface: {
    girdle: 1.25,
    stems: 9, stature: 0.62, uneven: 0.35, splay: 0.92, root: 0.1, creep: 0.72, curl: 0.85, girth: 0.0032, stemColour: '#a8624a', bow: 0.3,
    leaves: [{ n: 8, from: 0.14, to: 0.95, whorl: 2, taper: 0.1, leaf: { len: 0.052, w: 0.0046, thick: 1, shape: 'strap', pitch: 0.55, droop: -0.75, roll: 0.3, rows: 5, colour: '#74a86c', edge: '#c0604a' } }],
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.027, petals: [
      { n: 34, w: 0.055, shape: 'ray', e0: 0.42, e1: 0.05, from: 0.16, rows: 4, cols: 1, ragged: 0.25, stir: 0.3 },
      { n: 28, w: 0.05, shape: 'ray', e0: 0.75, e1: 0.4, len: 0.82, from: 0.14, rows: 4, cols: 1, ragged: 0.3, stir: 0.3 }],
    disc: [0.2, 0.13, '#f0d25c', 44], calyx: { n: 5, len: 0.5, w: 0.13, e0: 0.5, e1: 1, colour: '#74a86c' } },
  },
  'Common Camas': {
    girdle: 1.2,
    stems: 4, stature: 0.93, uneven: 0.22, girth: 0.0032, root: 0.15, splay: 0.3, bow: 0.05,
    basal: { n: 11, crowns: 3, leaf: { ...strap, len: 0.36, w: 0.0062, pitch: 1.35, droop: 1.1, roll: 0.5 } },
    head: { type: 'raceme', n: 22, from: 0.6, len: 0.016, rise: 0.35, buds: 0.28, taper: 0.3, bract: { len: 0.018, w: 0.0014, pitch: 0.9, rows: 3, cols: 1 } },
    flower: { r: 0.024, petals: [{ n: 6, w: 0.13, shape: 'lance', e0: 0.42, e1: -0.05, rows: 5, cols: 2, ragged: 0.2 }],
      stamens: { n: 6, len: 0.4, spread: 0.36, ring: true, colour: '#8f8cf0', anther: '#ffd23c', fat: 0.05 }, pistil: [0.09, 0.2, '#7ba04a'], bud: [0.13, 0.42] },
  },
  'Wood Anemone': {
    stems: 9, stature: 0.93, uneven: 0.35, girth: 0.0011, fine: 0.8, root: 0.62, splay: 0.35, curl: 1, bow: 0.14, stemColour: '#8a6a4c',
    leaves: [{ at: 0.68, n: 1, whorl: 3, leaf: { len: 0.004, petiole: 0.012, stand: 0.2, ternate: true, angle: 1.05, leaflet: cutLeaflet(0.026, 3, 0.55, { droop: 0.3 }) } }],
    head: { type: 'single', lean: 0.75 },
    flower: { r: 0.0185, petals: [{ n: 6, w: 0.31, shape: 'round', e0: 0.42, e1: 0.02, ragged: 0.14, cols: 4, from: 0.04 }],
      stamens: { n: 24, len: 0.3, spread: 0.32, colour: '#f4f1d8', anther: '#ffcb2e', fat: 0.04 }, pistil: [0.1, 0.16, '#a4bd4a'] },
  },
  'Crown Anemone': {
    stems: 5, stature: 0.93, uneven: 0.3, girth: 0.0026, fine: 0.8, root: 0.12, splay: 0.45, bow: 0.12,
    basal: { n: 11, leaf: { petiole: 0.05, stand: 1, ...fern(0.09, { pairs: 3, inner: 4, branch: 0.5, start: 0.3, leaflet: { len: 0.024, w: 0.0036, shape: 'lance', rows: 3, cols: 1, fold: 0 } }) }, fan: 0.7 },
    leaves: [{ at: 0.74, n: 1, whorl: 5, leaf: { len: 0.032, w: 0.009, pitch: 0.5, droop: 0.3, lobes: 3, depth: 0.75, sweep: 1.1, fold: 0.1 } }],
    head: { type: 'single', lean: 0.4 },
    flower: { r: 0.036, petals: [{ n: 7, w: 0.38, shape: 'round', e0: 0.85, e1: 0.1, ragged: 0.14, shade: eye('#fbe3df', 0.13, 0.12) }],
      disc: [0.13, 0.17, '#221730', 20], stamens: { n: 34, len: 0.22, spread: 0.36, colour: '#3a2a52', anther: '#1d1733', fat: 0.032 } },
  },
  'Hoary Sunray': {
    stems: 9, stature: 0.93, uneven: 0.35, girth: 0.0014, fine: 0.8, root: 0.2, splay: 0.62, bow: 0.16, stemColour: '#aeb5a0',
    basal: { n: 110, crowns: 9, fan: 0.9, leaf: { len: 0.085, w: 0.0026, shape: 'linear', pitch: 0.95, droop: 0.7, rows: 4, cols: 1, panel: 1, colour: '#a9b8a8' } },
    leaves: [{ n: 6, from: 0.06, to: 0.5, leaf: { len: 0.04, w: 0.0014, shape: 'linear', pitch: 1.1, droop: 0.3, rows: 3, cols: 1, panel: 1, colour: '#a9b8a8' } }],
    head: { type: 'single', lean: 0.45 },
    flower: { r: 0.0175, petals: [
      { n: 17, w: 0.13, shape: 'tepal', e0: 0.3, e1: -0.05, from: 0.2, rows: 4, cols: 2, ragged: 0.2 },
      { n: 15, w: 0.12, shape: 'tepal', e0: 0.62, e1: 0.25, len: 0.72, from: 0.18, rows: 4, cols: 2, ragged: 0.2 },
      { n: 13, w: 0.13, shape: 'tepal', e0: -0.1, e1: -0.3, len: 0.6, from: 0.1, rows: 3, cols: 2, colour: '#f4e8d4' }],
    disc: [0.29, 0.12, '#f0b51c', 36] },
  },
  'Sulphur Cosmos': {
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0038, root: 0.14, splay: 0.5, bow: 0.06,
    leaves: [{ n: 6, from: 0.08, to: 0.7, whorl: 2, taper: 0.55, leaf: { petiole: 0.03, stand: 0.7, len: 0.12, pairs: 3, girth: 0.0014, pitch: 0.55, start: 0.25, angle: 0.95,
      leaflet: { len: 0.058, w: 0.0095, lobes: 3, depth: 0.72, sweep: 1.2, fold: 0.08 } } }],
    branches: { n: 4, from: 0.45, to: 0.78, len: 0.3, rise: 1.15, size: 0.9 },
    head: { type: 'single', lean: 0.55 },
    flower: { r: 0.031, petals: [
      { n: 8, w: 0.25, shape: 'fan', e0: 0.25, e1: 0, from: 0.12, fringe: 0.07, cols: 4, rows: 4 },
      { n: 6, w: 0.22, shape: 'fan', e0: 0.55, e1: 0.25, len: 0.72, from: 0.1, fringe: 0.07, cols: 4, rows: 4 }],
    disc: [0.17, 0.12, '#eda21c', 14], calyx: { n: 8, len: 0.32, w: 0.06, e0: 0.4, e1: 0.8 } },
  },
  'Wild Columbine': {
    stems: 4, stature: 0.93, uneven: 0.3, girth: 0.0024, root: 0.16, splay: 0.5, bow: 0.12, stemColour: '#8a6a50',
    basal: { n: 9, crowns: 2, fan: 0.6, leaf: { petiole: 0.13, stand: 1, len: 0.034, girth: 0.0013, ternate: true, angle: 1.15, pitch: 0.4,
      rank: 2, branch: 1.05, inner: 1, leaflet: cutLeaflet(0.036, 3, 0.3, { len: 0.036 }) } },
    leaves: [{ n: 3, from: 0.3, to: 0.72, taper: 0.7, leaf: { petiole: 0.03, stand: 0.8, len: 0.018, ternate: true, angle: 1.1, leaflet: cutLeaflet(0.034, 3, 0.35) } }],
    branches: { n: 3, from: 0.55, to: 0.8, len: 0.13, rise: 1, size: 0.95 },
    head: { type: 'single', nod: 0.95, crook: 0.026, face: 0.25, zoom: 1.9 },
    flower: { r: 0.021, draw: ({ organ, base, axis, around, spin, r, colour, paint, vary }) => {
      const yellow = paint('#ffd95e')
      for (let i = 0; i < 5; i++) {
        const d = around(spin + (i * 2 * Math.PI) / 5),
          e = around(spin + ((i + 0.5) * 2 * Math.PI) / 5)
        const mouth = base.clone().addScaledVector(d, 0.2 * r).addScaledVector(axis, 0.15 * r)
        const tip = mouth.clone().addScaledVector(axis, -1.25 * r).addScaledVector(d, 0.1 * r)
        organ.curve([mouth, mouth.clone().lerp(tip, 0.55).addScaledVector(d, 0.05 * r), tip], 0.15 * r, 0.035 * r, colour, { sides: 6, steps: 4 })
        organ.ball(tip, axis, 0.055 * r, 0.055 * r, colour, 5, 3)
        organ.strip(mouth, d, 0.36 * r, 0.19 * r, yellow, { axis, panel: 1, shape: 'obovate', pitch: 1.2, droop: 0.3, rows: 4, cols: 2 })
        organ.strip(base.clone().addScaledVector(e, 0.16 * r), e, 0.72 * r * vary(0.1), 0.2 * r, colour, { axis, panel: 1, shape: 'oval', pitch: 0.75, droop: 0.4, rows: 5, cols: 2 })
      }
      for (let k = 0; k < 14; k++) {
        const tip = base.clone().addScaledVector(axis, (0.75 + 0.25 * (k % 3) * 0.6) * r).addScaledVector(around(k * 2.4), 0.13 * r)
        organ.curve([base, tip], 0.012 * r, 0.01 * r, yellow, { sides: 3 })
        organ.ball(tip, axis, 0.035 * r, 0.05 * r, yellow, 4, 2)
      }
    } },
  },
  'Cretan Sowbread': {
    stems: 5, stature: 0.86, uneven: 0.3, girth: 0.0009, fine: 0.85, root: 0.12, splay: 0.45, curl: 1.6, bow: 0.2, stemColour: '#8c5a50',
    basal: { n: 11, fan: 0.5, ring: 0.006, leaf: { petiole: 0.055, stand: 0.45, arch: 0.4, len: 0.044, outline: 'heart', width: 1.1, pitch: 0.12, droop: 0.35, roll: 0.35, teeth: 0.05, cup: 0.18, stalkColour: '#8c5a50',
      // Silver hastate band between a dark centre and a dark rim.
      rings: 6, shade: (c, t) => { if (t > 0.42 && t < 0.86) c.lerp(silver, 0.5) } } },
    head: { type: 'single', nod: 0.9, crook: 0.012, face: 0.3, colour: '#8c5a50', zoom: 1.7 },
    flower: { r: 0.021, tube: [[-0.02, 0.05], [0.1, 0.17], [0.27, 0.2], [0.3, 0.18]],
      petals: [{ n: 5, w: 0.19, shape: 'tepal', e0: -0.95, e1: -1.62, from: 0.17, rows: 7, cols: 4, fold: 0.18, roll: 0.45, stir: 0.2, ragged: 0.12 }],
      calyx: { n: 5, len: 0.2, w: 0.06, e0: 0.9, e1: 1.3, colour: '#7d6a4c' }, pistil: [0.035, 0.36, '#c9a26a'] },
  },
  'Japanese Anemone': {
    stems: 4, stature: 0.93, uneven: 0.22, girth: 0.0034, root: 0.16, splay: 0.42, bow: 0.05, stemColour: '#6b6c48',
    basal: { n: 12, crowns: 2, fan: 0.6, leaf: { petiole: 0.2, stand: 1, girth: 0.0022, len: 0.016, ternate: true, angle: 1.05, pitch: 0.3, leaflet: cutLeaflet(0.088, 3, 0.26, { width: 0.95 }) } },
    leaves: [{ at: 0.62, n: 1, whorl: 3, leaf: { petiole: 0.012, stand: 0.5, len: 0.055, outline: palm(3, 0.35, { arc: 1.3, teeth: 0.1, steps: 8 }), palmate: true, nerve: 0.1 } }],
    branches: { n: 4, from: 0.62, to: 0.84, len: 0.2, rise: 1.15, size: 0.92 },
    head: { type: 'cyme', n: 2, len: 0.055, rise: 1, closed: 0.5 },
    flower: { r: 0.029, petals: [{ n: 6, w: 0.42, shape: 'round', e0: 0.45, e1: 0, ragged: 0.16, from: 0.03 }],
      disc: [0.1, 0.13, '#93a544', 0], stamens: { n: 16, len: 0.2, spread: 0.3, colour: '#f3dd7a', anther: '#ffc02a', fat: 0.033 }, bud: [0.3, 0.3] },
  },
  'Himalayan Blue Poppy': {
    stems: 3, stature: 0.86, uneven: 0.25, girth: 0.0048, root: 0.18, splay: 0.4, bow: 0.05, stemColour: '#8d9355',
    basal: { n: 13, crowns: 3, fan: 0.8, leaf: { len: 0.24, w: 0.028, shape: 'spoon', pitch: 0.85, droop: 0.95, teeth: 0.07, rows: 16, cols: 4, fold: 0.18, ripple: 0.06, colour: '#66844a' } },
    leaves: [{ n: 4, from: 0.14, to: 0.62, taper: 0.35, leaf: { len: 0.17, w: 0.021, shape: 'lance', pitch: 0.75, droop: 0.8, teeth: 0.07, rows: 12, fold: 0.2, colour: '#66844a' } },
      { at: 0.76, n: 1, whorl: 3, leaf: { len: 0.1, w: 0.014, pitch: 0.5, droop: 0.7, rows: 8, colour: '#66844a' } }],
    head: { type: 'cyme', n: 2, len: 0.12, rise: 1.05, tilt: 0.35, stagger: 0.12, closed: 0.6 },
    flower: { r: 0.052, petals: [{ n: 4, w: 0.55, shape: 'round', e0: 0.6, e1: 0.05, rows: 7, cols: 6, ripple: 0.06, from: 0.02 }],
      stamens: { n: 46, len: 0.26, spread: 0.3, colour: '#e8edf0', anther: '#ffb928', fat: 0.026, thin: 0.006 }, pistil: [0.07, 0.3, '#7d9a4a'], bud: [0.26, 0.32, '#7c7a42'] },
  },
  'Drumstick Primrose': {
    stems: 4, stature: 0.86, uneven: 0.25, girth: 0.0025, fine: 0.85, root: 0.18, splay: 0.4, bow: 0.05, stemColour: '#a5b37a',
    basal: { n: 15, crowns: 2, fan: 0.9, leaf: { len: 0.13, w: 0.02, shape: 'spoon', pitch: 0.75, droop: 0.95, teeth: 0.06, rows: 14, cols: 4, fold: 0.12, ripple: 0.14 } },
    head: { type: 'umbel', n: 52, even: true, reach: 0.016, low: -0.55, pack: 0.95, loose: 0.12, hub: 0.007, closed: 0.02, rays: false, zoom: 1.6 },
    flower: { r: 0.0085, tube: [[-0.7, 0.13], [0, 0.17]], petals: [{ n: 5, w: 0.36, shape: 'wedge', e0: 0.4, e1: 0.05, notch: 0.3, rows: 3, cols: 2, from: 0.1, shade: eye('#fff0a0', 0.05, 0.3) }], bud: [0.2, 0.3] },
  },
  'Wild Garlic': {
    girdle: 1.25,
    stems: 5, stature: 0.88, uneven: 0.2, girth: 0.0023, fine: 0.85, root: 0.14, splay: 0.5, bow: 0.08, stemColour: '#6d8a5c',
    basal: { n: 26, crowns: 5, fan: 0.6, leaf: { ...strap, len: 0.27, w: 0.0036, pitch: 1.2, droop: 1.15, colour: '#5f8d6d' } },
    head: { type: 'umbel', n: 14, reach: 0.032, low: 0.2, pack: 1, loose: 0.25, bracts: { n: 2, r: 0.016, w: 0.22, e0: -0.2, e1: -0.9 }, zoom: 1.5 },
    flower: { r: 0.0125, tube: [[-0.95, 0.07], [-0.5, 0.13], [0, 0.15]], petals: [{ n: 6, w: 0.17, shape: 'tepal', e0: 0.55, e1: 0, rows: 4, cols: 2, from: 0.09 }],
      disc: [0.16, 0.09, '#efb8e8', 0], bud: [0.14, 0.45] },
  },
  'Prairie Crocus': {
    stems: 5, stature: 0.9, uneven: 0.35, girth: 0.0019, fine: 0.9, root: 0.18, splay: 0.42, bow: 0.1, stemColour: '#a3a08a',
    basal: { n: 9, fan: 0.6, crowns: 2, leaf: { petiole: 0.03, stand: 0.8, ...fern(0.052, { pairs: 3, inner: 4, branch: 0.55, start: 0.2, leaflet: { len: 0.013, w: 0.0014, shape: 'lance', rows: 3, cols: 1, fold: 0, colour: '#8fa574' } }) } },
    leaves: [{ at: 0.66, n: 2, whorl: 7, taper: 0, leaf: { len: 0.032, w: 0.0016, shape: 'linear', pitch: 1.1, droop: 0.5, rows: 4, cols: 1, colour: '#a6a78c' } }],
    head: { type: 'single', lean: 0.3 },
    flower: { r: 0.031, petals: [{ n: 6, w: 0.33, shape: 'tepal', e0: 1.2, e1: 0.6, rows: 7, from: 0.05, ragged: 0.1 }],
      calyx: { n: 6, len: 0.4, w: 0.05, e0: 0.6, e1: 1, colour: '#a6a78c' },
      stamens: { n: 40, len: 0.3, spread: 0.3, colour: '#ffd45a', anther: '#ffb924', fat: 0.028 }, pistil: [0.07, 0.42, '#9a7bb8'] },
  },
  'Pink Everlasting': {
    stems: 13, stature: 0.93, uneven: 0.35, girth: 0.0013, fine: 0.8, root: 0.24, splay: 0.62, bow: 0.08, stemColour: '#8a8f62',
    leaves: [{ n: 9, from: 0.06, to: 0.78, taper: 0.4, leaf: { len: 0.045, w: 0.0014, shape: 'linear', pitch: 0.95, droop: 0.35, rows: 4, cols: 1 } }],
    head: { type: 'single', lean: 0.4 },
    flower: { r: 0.0265, petals: [
      { n: 15, w: 0.15, shape: 'tepal', e0: 0.3, e1: 0.02, from: 0.2, rows: 4, cols: 2 },
      { n: 13, w: 0.14, shape: 'tepal', e0: 0.6, e1: 0.25, len: 0.82, from: 0.18, rows: 4, cols: 2 },
      { n: 11, w: 0.13, shape: 'tepal', e0: 0.95, e1: 0.55, len: 0.6, from: 0.16, rows: 4, cols: 2, colour: '#ffd3ee' },
      { n: 10, w: 0.14, shape: 'tepal', e0: 0, e1: 0, len: 0.5, from: 0.05, rows: 3, cols: 2, colour: '#d9b08c' }],
    disc: [0.24, 0.1, '#e8b11c', 30] },
  },
  'Swan River Daisy': {
    stems: 13, stature: 0.93, uneven: 0.4, girth: 0.0012, fine: 0.7, root: 0.2, splay: 0.8, bow: 0.14, curl: 1.1,
    leaves: [{ n: 8, from: 0.05, to: 0.72, taper: 0.45, leaf: { len: 0.034, pairs: 4, rank: 1, pitch: 0.7, girth: 0.0006, angle: 0.8, start: 0.15, leaflet: { len: 0.015, w: 0.0006, shape: 'linear', rows: 2, cols: 1, fold: 0 } } }],
    branches: { n: 3, from: 0.35, to: 0.7, len: 0.1, rise: 1.05, size: 0.85, leaves: 2 },
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.0165, petals: [{ n: 16, w: 0.135, shape: 'ray', e0: 0.15, e1: -0.05, from: 0.22, rows: 4, cols: 2, shade: eye('#f5f0ff', 0.16, 0.16) }], disc: [0.27, 0.14, '#e7ad1c', 34] },
  },
  Tormentil: {
    stems: 12, stature: 0.9, uneven: 0.45, girth: 0.0011, fine: 0.6, root: 0.2, splay: 0.85, curl: 1.05, bow: 0.2, stemColour: '#8a7a48',
    leaves: [{ n: 6, from: 0.1, to: 0.9, taper: 0.35, leaf: { len: 0.003, ternate: true, angle: 0.95, pitch: 0.6, leaflet: { len: 0.021, w: 0.0045, shape: 'spoon', teeth: 0.2, rows: 7, cols: 1 } } }],
    branches: { n: 3, from: 0.45, to: 0.8, len: 0.055, rise: 0.9, size: 0.9, leaves: 1 },
    head: { type: 'single', lean: 0.55 },
    flower: { r: 0.0075, petals: [{ n: 4, w: 0.44, shape: 'heart', e0: 0.25, e1: 0.05, notch: 0.2, from: 0.12, rows: 5 }], disc: [0.13, 0.12, '#f2b20e', 8],
      stamens: { n: 8, len: 0.2, spread: 0.32, colour: '#f3c93a', anther: '#f0a80c', ring: true }, calyx: { n: 8, len: 0.62, w: 0.12, e0: 0.2, e1: 0.05 } },
  },
  'Barberton Daisy': {
    stems: 5, stature: 0.93, uneven: 0.3, girth: 0.0034, fine: 0.8, root: 0.16, splay: 0.55, bow: 0.14, stemColour: '#8a9560',
    basal: { n: 17, crowns: 2, fan: 0.9, leaf: { petiole: 0.05, stand: 0.75, len: 0.17, w: 0.032, shape: 'oval', pitch: 0.55, droop: 1.1, lobes: 6, depth: 0.42, sweep: 0.35, cols: 2, fold: 0.12 } },
    head: { type: 'single', lean: 0.4 },
    flower: { r: 0.045, petals: [
      { n: 26, w: 0.075, shape: 'ray', e0: 0.12, e1: -0.05, from: 0.2, rows: 4, cols: 2 },
      { n: 22, w: 0.07, shape: 'ray', e0: 0.38, e1: 0.15, len: 0.75, from: 0.18, rows: 3, cols: 2 }],
    disc: [0.24, 0.09, '#6b3216', 40], calyx: { n: 12, len: 0.42, w: 0.06, e0: 0.5, e1: 0.1 } },
  },
  'Japanese Wood Poppy': {
    girdle: 1.2,
    stems: 6, stature: 0.93, uneven: 0.3, girth: 0.002, fine: 0.7, root: 0.2, splay: 0.5, bow: 0.12,
    basal: { n: 8, crowns: 3, fan: 0.5, leaf: { petiole: 0.09, stand: 0.95, len: 0.1, pairs: 2, pitch: 0.4, start: 0.42, angle: 1, even: true,
      leaflet: { len: 0.062, w: 0.018, shape: 'oval', teeth: 0.14, rows: 12, cols: 2, fold: 0.1 } } },
    leaves: [{ at: 0.7, n: 1, leaf: { petiole: 0.012, len: 0.055, pairs: 1, start: 0.6, angle: 1, leaflet: { len: 0.05, w: 0.015, shape: 'oval', teeth: 0.14, rows: 10 } } }],
    head: { type: 'single', lean: 0.55 },
    flower: { r: 0.024, petals: [{ n: 4, w: 0.42, shape: 'round', e0: 0.4, e1: 0.05, from: 0.03 }],
      stamens: { n: 34, len: 0.26, spread: 0.3, colour: '#ffd23a', anther: '#f79a12', fat: 0.034 }, pistil: [0.05, 0.32, '#9ab04a'], bud: [0.24, 0.34, '#7d9a55'] },
  },
  'Floating Water Primrose': {
    // Trailing shoots on the water, turning up at their leafy tips.
    stems: 9, stature: 0.62, uneven: 0.4, girth: 0.0022, root: 0.08, splay: 0.92, curl: 0.8, creep: 0.72, bow: 0.5, stemColour: '#a8644a',
    leaves: [{ n: 6, from: 0.12, to: 0.72, taper: 0.15, leaf: { petiole: 0.014, stand: 0.25, len: 0.042, w: 0.0105, shape: 'oval', pitch: 0.12, droop: 0.2, fold: 0.1, rows: 6 } },
      { n: 7, from: 0.8, to: 0.98, taper: 0.3, leaf: { petiole: 0.012, stand: 0.6, len: 0.036, w: 0.0098, shape: 'oval', pitch: 0.4, droop: 0.4, fold: 0.1, rows: 6 } }],
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.0195, petals: [{ n: 5, w: 0.47, shape: 'round', e0: 0.32, e1: 0.04, from: 0.06, rows: 6, cols: 6, fold: 0.06 }],
      stamens: { n: 10, len: 0.24, spread: 0.26, ring: true, colour: '#f6dc58', anther: '#e8a51a', fat: 0.05 }, pistil: [0.07, 0.24, '#c9c04a'], calyx: { n: 5, len: 0.5, w: 0.1, e0: 0.25, e1: 0.05 } },
  },
  'Tree Dahlia': {
    girdle: 1.25,
    stems: 4, stature: 0.9, uneven: 0.14, girth: 0.026, fine: 0.4, root: 0.26, splay: 0.42, bow: 0.05, stemColour: '#8f9a5e', sides: 9,
    leaves: [{ n: 5, from: 0.3, to: 0.84, whorl: 2, taper: 0.55, leaf: { petiole: 0.08, stand: 0.5, girth: 0.008, len: 0.62, pairs: 3, rank: 2, inner: 2, branch: 0.4, pitch: 0.45, droop: 0.9, start: 0.25, angle: 1,
      leaflet: { len: 0.15, w: 0.035, shape: 'oval', teeth: 0.1, rows: 5, fold: 0.1, droop: 0.6 } } }],
    branches: { n: 5, from: 0.76, to: 0.95, len: 0.42, rise: 0.8, size: 0.95 },
    head: { type: 'cyme', n: 3, len: 0.17, rise: 0.75, nod: 0.62, face: 0.75, girth: 0.004, closed: 0.3 },
    flower: { r: 0.09, petals: [{ n: 8, w: 0.23, shape: 'tepal', e0: 0.32, e1: 0, from: 0.1 }], disc: [0.13, 0.1, '#f2b41e', 14], bud: [0.22, 0.3] },
  },
  'Japanese Gentian': {
    stems: 6, stature: 0.86, uneven: 0.3, girth: 0.0028, root: 0.14, splay: 0.6, bow: 0.12, stemColour: '#7d6a48',
    leaves: [{ n: 9, from: 0.06, to: 0.94, whorl: 2, taper: 0.1, leaf: { len: 0.062, w: 0.0105, shape: 'lance', pitch: 0.45, droop: 0.7, fold: 0.22 } }],
    head: { type: 'heads', draw: bells },
    flower: { r: 0.022, calyx: { n: 5, len: 0.75, w: 0.08, e0: 1.25, e1: 1.1 }, tube: [[0, 0.12], [0.5, 0.24], [1.2, 0.36], [1.75, 0.42]], sides: 10,
      tubeShade: (c, t, u, i) => { if (i % 2) c.multiplyScalar(0.8); c.multiplyScalar(0.72 + 0.4 * t) },
      petals: [{ n: 5, w: 0.3, shape: 'tepal', e0: 1.1, e1: 0.3, len: 0.85, from: 0.38, rows: 5 }, { n: 5, w: 0.12, shape: 'tepal', e0: 1.1, e1: 0.8, len: 0.3, from: 0.38, shift: 0.5, rows: 3, cols: 2 }],
      disc: [0.3, 0.02, '#cfd3f7', 0], stamens: { n: 5, len: 0.3, spread: 0.12, colour: '#dfe3ff', anther: '#f3eec0' }, bud: [0.24, 1.1] },
  },
  'Chinese Pink': {
    stems: 9, stature: 0.93, uneven: 0.3, girth: 0.0017, fine: 0.7, root: 0.2, splay: 0.62, bow: 0.12,
    leaves: [{ n: 7, from: 0.05, to: 0.86, whorl: 2, taper: 0.45, leaf: { len: 0.055, w: 0.0036, shape: 'linear', pitch: 0.85, droop: 0.75, fold: 0.3, rows: 6 } }],
    branches: { n: 2, from: 0.6, to: 0.78, len: 0.07, rise: 1.1, size: 0.95 },
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.0205, calyx: { rows: [[-0.1, 0.05], [0, 0.13], [0.6, 0.15], [0.95, 0.12]], n: 4, len: 0.45, w: 0.09, e0: 1.2, e1: 1.3 },
      // Toothed blades on narrow claws, with a dark ring and dotted eye.
      petals: [{ n: 5, w: 0.56, shape: 'fan', e0: 0.22, e1: -0.05, from: 0.08, fringe: 0.15, cols: 14, rows: 9, fold: 0.05,
        shade: (c, t, x) => { if (t > 0.26 && t < 0.4 + 0.04 * Math.cos(x * 9)) c.lerp(wine, 0.8); else if (t < 0.26) c.lerp(blush, 0.45) } }],
      stamens: { n: 7, len: 0.3, spread: 0.16, colour: '#f6cfe0', anther: '#c58bb5', fat: 0.04 }, bud: [0.13, 0.5] },
  },
  'Scarlet Sage': {
    stems: 6, stature: 0.94, uneven: 0.25, girth: 0.0032, root: 0.12, splay: 0.45, bow: 0.08, stemColour: '#6c5a40',
    leaves: [{ n: 6, from: 0.08, to: 0.62, whorl: 2, taper: 0.4, leaf: { petiole: 0.028, stand: 0.5, len: 0.058, outline: 'heart', width: 0.92, pitch: 0.05, droop: 0.5, teeth: 0.06, cup: 0.2 } }],
    head: { type: 'raceme', n: 36, whorl: 6, from: 0.56, len: 0.005, rise: 0.45, buds: 0.2, taper: 0.4, tilt: 0.3 },
    flower: { r: 0.021, calyx: { rows: [[0, 0.08], [0.35, 0.15], [0.55, 0.14]], n: 3, len: 0.3, w: 0.12, e0: 1.2, e1: 1, colour: '#8a4a42' }, draw: lipped(1.15, 0.12, 0.2), bud: [0.13, 0.5] },
  },
  Primrose: {
    stems: 11, stature: 0.72, uneven: 0.35, girth: 0.0009, fine: 0.85, root: 0.06, splay: 0.56, curl: 1.1, bow: 0.18, stemColour: '#b9b98a',
    basal: { n: 15, fan: 0.95, leaf: { len: 0.092, w: 0.0175, shape: 'spoon', pitch: 0.5, droop: 0.75, teeth: 0.06, rows: 16, cols: 4, fold: 0.14, ripple: 0.16, roll: 0.3 } },
    head: { type: 'single', lean: 0.65 },
    flower: { r: 0.0165, calyx: { rows: [[-0.75, 0.06], [-0.6, 0.12], [-0.12, 0.12]], n: 5, len: 0.2, w: 0.08, e0: 1.2, e1: 1 },
      petals: [{ n: 5, w: 0.54, shape: 'heart', e0: 0.12, e1: -0.04, notch: 0.2, from: 0.07, rows: 6, fold: 0.05, shade: eye('#f2c02c', 0.2, 0.14) }],
      disc: [0.075, 0.015, '#8a8a2e', 0], bud: [0.18, 0.4] },
  },
  'Pink Wood Sorrel': {
    stems: 12, stature: 0.86, uneven: 0.3, girth: 0.0012, fine: 0.8, root: 0.1, splay: 0.65, curl: 1.3, bow: 0.14, stemColour: '#9a8a62',
    basal: { n: 30, crowns: 4, fan: 0.7, leaf: { petiole: 0.085, stand: 0.95, girth: 0.0008, len: 0.001, ternate: true, angle: 2.09, pitch: 0.1, droop: 0.1,
      leaflet: { len: 0.021, w: 0.0115, shape: 'heart', notch: 0.3, rows: 5, cols: 4, fold: 0.22, droop: 0.35 } } },
    head: { type: 'umbel', n: 8, reach: 0.02, low: 0.25, closed: 0.35, up: 0.4, zoom: 1.4 },
    flower: { r: 0.0095, petals: [{ n: 5, w: 0.34, shape: 'wedge', e0: 1, e1: 0.15, from: 0.05, rows: 5, cols: 2, shade: eye('#c8568f', 0.1, 0.35) }], disc: [0.09, 0.14, '#b9cc5a', 0], bud: [0.14, 0.42], calyx: { n: 5, len: 0.4, w: 0.09, e0: 1.2, e1: 1 } },
  },
  'Madagascar Periwinkle': {
    stems: 8, stature: 0.88, uneven: 0.3, girth: 0.0021, root: 0.14, splay: 0.62, bow: 0.12, stemColour: '#8a5a50',
    leaves: [{ n: 8, from: 0.08, to: 0.97, whorl: 2, taper: 0.15, leaf: { petiole: 0.006, stand: 0.5, len: 0.058, w: 0.0125, shape: 'oval', pitch: 0.4, droop: 0.65, fold: 0.18, rows: 7, cols: 4,
      shade: (c, t, x) => { if (Math.abs(x) < 0.1) c.lerp(cream, 0.4) } } }],
    head: { type: 'cyme', n: 4, len: 0.016, rise: 0.7, tilt: 0.75, closed: 0.1, stagger: 0.03 },
    flower: { r: 0.0225, tube: [[-1.1, 0.05], [-0.2, 0.07], [0, 0.06]], petals: [{ n: 5, w: 0.52, shape: 'wedge', e0: 0.1, e1: -0.06, from: 0.05, roll: 0.12, fold: 0.03, rows: 6, shade: eye('#b81854', 0.1, 0.14) }],
      disc: [0.05, 0.02, '#f4e08a', 0], bud: [0.09, 0.6] },
  },
  'Gentiana sedifolia': {
    // A cushion of tiny crowded leaves with stemless stars.
    stems: 9, stature: 0.5, uneven: 0.4, girth: 0.0009, root: 0.36, splay: 0.36, curl: 1, bow: 0.1,
    basal: { n: 330, crowns: 46, fan: 0.3, ring: 0.005, leaf: { len: 0.0135, w: 0.0017, shape: 'lance', pitch: 0.95, droop: -0.2, rows: 3, cols: 2, fold: 0.3 } },
    leaves: [{ n: 8, from: 0.08, to: 0.86, whorl: 2, taper: 0, leaf: { len: 0.0105, w: 0.0017, shape: 'lance', pitch: 0.8, droop: -0.3, rows: 3, cols: 2, fold: 0.3 } }],
    head: { type: 'single', lean: 0.35 },
    flower: { r: 0.0105, calyx: { n: 5, len: 0.7, w: 0.09, e0: 1.3, e1: 1.2 }, tube: [[0, 0.1], [0.6, 0.17], [1, 0.25]],
      tubeShade: (c, t) => c.lerp(lemon, 0.4 + 0.3 * t),
      petals: [{ n: 5, w: 0.25, shape: 'lance', e0: 0.5, e1: 0.05, from: 0.2, rows: 5, cols: 4, shade: eye('#fbf3a2', 0.12, 0.3) }, { n: 5, w: 0.13, shape: 'lance', e0: 0.55, e1: 0.1, len: 0.6, shift: 0.5, from: 0.2, rows: 4, cols: 2, shade: eye('#fbf3a2', 0.2, 0.3) }],
      stamens: { n: 5, len: 0.22, spread: 0.12, colour: '#f1e689', anther: '#f0dc50', fat: 0.05 }, bud: [0.13, 0.7] },
  },
  'Werneria nubigena': {
    girdle: 1.65,
    // Stemless heads in rosettes of long strap leaves.
    stems: 3, stature: 0.35, uneven: 0.2, girth: 0.0016, fine: 1, root: 0.55, splay: 0.12, bow: 0.05, stemColour: '#a8a070',
    basal: { n: 30, crowns: 3, fan: 0.75, ring: 0.006, leaf: { ...strap, len: 0.085, w: 0.0045, pitch: 0.7, droop: 0.65, fold: 0.3 } },
    head: { type: 'single', lean: 0.45 },
    flower: { r: 0.03, petals: [{ n: 21, w: 0.092, shape: 'ray', e0: 0.2, e1: -0.05, from: 0.26, rows: 5, cols: 2, ragged: 0.2 }], disc: [0.31, 0.12, '#efb81c', 60], calyx: { rows: [[-0.35, 0.12], [-0.2, 0.28], [0, 0.32]], sides: 10 } },
  },
  'Gentianella hirculus': {
    girdle: 1.1,
    stems: 7, stature: 0.7, uneven: 0.35, girth: 0.0014, root: 0.2, splay: 0.5, bow: 0.12, stemColour: '#7e7a3e',
    basal: { n: 34, crowns: 5, fan: 0.6, leaf: { len: 0.036, w: 0.0026, shape: 'lance', pitch: 0.8, droop: 0.5, rows: 5, cols: 2, fold: 0.25, colour: '#5e8040' } },
    leaves: [{ n: 4, from: 0.2, to: 0.85, whorl: 2, taper: 0.4, leaf: { len: 0.022, w: 0.0018, shape: 'linear', pitch: 1, droop: 0.4, rows: 4, cols: 2, colour: '#5e8040' } }],
    head: { type: 'single', lean: 0.35, zoom: 1.7 },
    // Furled bells that barely open: every lobe is half yellow, half red.
    flower: { r: 0.0185, calyx: { n: 5, len: 0.55, w: 0.11, e0: 1.2, e1: 1.3, colour: '#8a4a38' }, tube: [[0, 0.12], [0.25, 0.36], [0.55, 0.5]], sides: 10,
      petals: [{ n: 5, w: 0.44, shape: 'oval', e0: 1.2, e1: 2.15, len: 1.15, from: 0.42, rows: 7, cols: 4, fold: 0.14, roll: 0.22, stir: 0.05, shade: (c, t, x) => { if (x < 0 && t > 0.12) c.lerp(scarlet, 0.85) } }], bud: [0.36, 0.55, '#a8322c'] },
  },
  'Common Poppy': {
    stems: 8, stature: 0.9, uneven: 0.35, girth: 0.0021, fine: 0.7, root: 0.16, splay: 0.55, bow: 0.16, stemColour: '#8a9a62',
    basal: { n: 14, crowns: 3, fan: 0.7, leaf: { len: 0.15, w: 0.027, pitch: 0.8, droop: 0.9, lobes: 5, depth: 0.82, sweep: 0.9, fold: 0.12, colour: '#68853f' } },
    leaves: [{ n: 5, from: 0.12, to: 0.6, taper: 0.45, leaf: { len: 0.105, w: 0.027, pitch: 0.75, droop: 0.7, lobes: 4, depth: 0.82, sweep: 1, fold: 0.12, colour: '#68853f' } }],
    branches: { n: 1, from: 0.35, to: 0.35, len: 0.13, rise: 1.2 },
    armHead: { type: 'heads', draw: poppyBud },
    head: { type: 'single', lean: 0.6 },
    flower: { r: 0.042, petals: [
      { n: 2, w: 0.8, shape: 'wedge', e0: 0.55, e1: 0, from: 0.03, rows: 9, cols: 10, ripple: 0.09, fold: 0.16, shade: blotch },
      { n: 2, w: 0.66, shape: 'wedge', e0: 0.75, e1: 0.25, len: 0.92, from: 0.03, shift: 0.5, rows: 9, cols: 10, ripple: 0.1, fold: 0.18, shade: blotch }],
    stamens: { n: 40, len: 0.2, spread: 0.25, colour: '#2b1b30', anther: '#1f1526', fat: 0.026 }, pistil: [0.12, 0.26, '#a0a860'] },
  },
  'Large-leaved Lupine': {
    stems: 4, stature: 0.93, uneven: 0.24, girth: 0.0052, root: 0.14, splay: 0.38, bow: 0.05, stemColour: '#7a7f52',
    basal: { n: 10, crowns: 3, fan: 0.6, leaf: { petiole: 0.24, stand: 1.05, girth: 0.0026, fan: 13, leaflet: { len: 0.088, w: 0.0115, shape: 'lance', pitch: 0.35, droop: 0.6, fold: 0.25, rows: 6 } } },
    leaves: [{ n: 4, from: 0.16, to: 0.55, taper: 0.5, leaf: { petiole: 0.1, stand: 0.7, girth: 0.002, fan: 11, leaflet: { len: 0.076, w: 0.0105, shape: 'lance', pitch: 0.35, droop: 0.6, fold: 0.25, rows: 6 } } }],
    head: { type: 'raceme', n: 161, whorl: 7, from: 0.58, len: 0.011, rise: 0.5, buds: 0.16, taper: 0.5, tilt: 0.62, even: true },
    flower: { r: 0.0265, draw: pea(0.45), bud: [0.2, 0.36] },
  },
  'Common Yarrow': {
    stems: 6, stature: 0.88, uneven: 0.28, girth: 0.0028, root: 0.18, splay: 0.46, bow: 0.07, stemColour: '#8f9b70',
    basal: { n: 22, crowns: 6, fan: 0.8, leaf: { petiole: 0.02, len: 0.14, pairs: 11, start: 0.12, angle: 1.05, pitch: 0.85, droop: 0.7, girth: 0.0012, leaflet: { len: 0.018, w: 0.0052, shape: 'oval', lobes: 3, depth: 0.88, sweep: 0.9, cols: 1, fold: 0.1 } } },
    leaves: [{ n: 7, from: 0.12, to: 0.82, taper: 0.55, leaf: { len: 0.085, pairs: 9, start: 0.08, angle: 1.05, pitch: 0.75, droop: 0.5, girth: 0.001, leaflet: { len: 0.014, w: 0.0042, shape: 'oval', lobes: 3, depth: 0.88, sweep: 0.9, cols: 1, fold: 0.1 } } }],
    head: { type: 'corymb', arms: 17, n: 7, reach: 0.044, cluster: 0.0095, lift: 0.3, dome: 0.16, depth: 0.045, girth: 0.0009, closed: 0.04 },
    flower: { r: 0.0052, petals: [{ n: 5, w: 0.42, shape: 'heart', e0: 0.15, e1: -0.1, from: 0.25, rows: 2, cols: 1, len: 0.85 }], button: [0.42, 0.36, '#efe2b4'], bud: [0.3, 0.4, '#d9d8b0'] },
  },
  Edelweiss: {
    stems: 6, stature: 0.86, uneven: 0.4, girth: 0.0012, fine: 0.9, root: 0.24, splay: 0.5, bow: 0.14, stemColour: '#c3cbb8',
    basal: { n: 26, crowns: 6, fan: 0.8, leaf: { len: 0.045, w: 0.0042, shape: 'spoon', pitch: 0.75, droop: 0.6, fold: 0.2, rows: 7, colour: '#a3b4a0' } },
    leaves: [{ n: 6, from: 0.1, to: 0.86, taper: 0.2, leaf: { len: 0.026, w: 0.0024, shape: 'strap', pitch: 0.75, droop: 0.4, fold: 0.2, rows: 5, colour: '#b4c2b0' } }],
    head: { type: 'single', lean: 0.5, zoom: 1.3 },
    // Woolly unequal bracts round a cluster of small button heads.
    flower: { r: 0.0215, petals: [
      { n: 9, w: 0.135, shape: 'lance', e0: 0.12, e1: -0.12, from: 0.1, ragged: 0.6, fold: 0.35, rows: 6, cols: 4, shade: (c, t, x) => c.multiplyScalar(0.93 + 0.07 * Math.sin(40 * t + 23 * x)) },
      { n: 6, w: 0.12, shape: 'lance', e0: 0.3, e1: 0.02, from: 0.08, len: 0.68, ragged: 0.4, shift: 0.5, fold: 0.35, rows: 5, cols: 4 }],
    draw: ({ organ, base, axis, around, spin, r, rng, paint }) => {
      for (let k = 0; k < 7; k++) {
        const at = base.clone().addScaledVector(around(spin + k * 1.047), k ? 0.215 * r : 0).addScaledVector(axis, (k ? 0.07 : 0.12) * r)
        organ.ball(at, axis, 0.115 * r, 0.11 * r, paint('#e9e6c8'), 9, 4)
        for (let j = 0; j < 9; j++) organ.ball(at.clone().addScaledVector(around(j * 2.4), 0.07 * r * Math.sqrt(j / 8)).addScaledVector(axis, 0.1 * r), axis, 0.024 * r, 0.03 * r, paint(j % 3 ? '#d9b93e' : '#8d7a35'), 4, 2)
      }
    } },
  },
  Fireweed: {
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0045, root: 0.24, splay: 0.36, bow: 0.05, stemColour: '#8a5a4c',
    leaves: [{ n: 22, from: 0.06, to: 0.62, taper: 0.45, leaf: { len: 0.125, w: 0.0092, shape: 'lance', pitch: 0.45, droop: 0.6, fold: 0.15, rows: 4 } }],
    head: { type: 'raceme', n: 34, from: 0.6, len: 0.036, rise: 0.3, buds: 0.42, budRise: -0.55, taper: 0.2, shrink: 0.45, girth: 0.0011, tilt: 0.1 },
    flower: { r: 0.0265, petals: [{ n: 4, w: 0.42, shape: 'heart', e0: 0.2, e1: -0.02, notch: 0.1, from: 0.08, rows: 3, cols: 2 }, { n: 4, w: 0.09, len: 0.9, shape: 'lance', e0: 0.1, e1: -0.05, shift: 0.5, rows: 2, cols: 1, colour: '#93305f' }],
      stamens: { n: 4, len: 0.45, spread: 0.24, ring: true, colour: '#f3c9e6', anther: '#7b5a50', fat: 0.05 }, bud: [0.11, 0.42, '#a23b6a'] },
  },
  'Golden Peruvian Lily': {
    stems: 5, stature: 0.86, uneven: 0.25, girth: 0.0038, root: 0.16, splay: 0.46, bow: 0.08,
    leaves: [{ n: 16, from: 0.08, to: 0.88, taper: 0.15, leaf: { len: 0.085, w: 0.0085, shape: 'lance', pitch: 0.6, droop: 0.75, fold: 0.15, roll: 1.1 } }, { at: 0.97, n: 1, whorl: 5, leaf: { len: 0.06, w: 0.007, pitch: 0.4, droop: 0.5 } }],
    head: { type: 'cyme', n: 6, len: 0.06, rise: 0.75, tilt: 0.42, stagger: 0.005, closed: 0.12 },
    flower: { r: 0.038, calyx: { rows: [[-0.12, 0.04], [0, 0.1], [0.08, 0.07]] }, petals: [
      { n: 3, w: 0.27, shape: 'wedge', e0: 1.05, e1: 0.3, from: 0.04, rows: 7 },
      { n: 3, w: 0.15, shape: 'lance', e0: 1.1, e1: 0.4, len: 1.05, shift: 0.5, from: 0.03, rows: 14, cols: 6, shade: (c, t, x) => {
        if (t > 0.22 && t < 0.82 && Math.sin(31 * t + 9 * x) > 0.1 && Math.abs(Math.sin(5.5 * x)) > 0.3) c.lerp(wine, 0.85)
      } }],
    stamens: { n: 6, len: 0.72, spread: 0.2, ring: true, colour: '#f2a63a', anther: '#7a5a3a', fat: 0.032 }, bud: [0.14, 0.42] },
  },
  Bloodroot: {
    stems: 1, stature: 0.93, girth: 0.0021, fine: 0.8, root: 0, splay: 0.05, bow: 0.06, stemColour: '#a8886a',
    // The single blue-green leaf half wraps the flower stalk.
    basal: { n: 1, leaf: { petiole: 0.062, stand: 1.25, arch: 0.15, girth: 0.0024, stalkColour: '#a8886a', len: 0.064, outline: palm(7, 0.3, { arc: 2.75, point: 2.4, back: 0.82, steps: 8, teeth: 0.03 }), palmate: true, nerve: 0.16, rings: 5, pitch: 0.75, droop: 0.3, cup: 0.55, roll: 0.1 } },
    head: { type: 'single', lean: 0.3 },
    flower: { r: 0.0235, petals: [
      { n: 8, w: 0.17, shape: 'oval', e0: 0.32, e1: 0, from: 0.06, rows: 6 }, { n: 4, w: 0.15, shape: 'oval', e0: 0.55, e1: 0.15, len: 0.9, from: 0.05, shift: 0.5, rows: 6 }],
    stamens: { n: 26, len: 0.22, spread: 0.22, colour: '#f4e6a0', anther: '#f4b51e', fat: 0.032 }, pistil: [0.05, 0.28, '#a8b858'], fruit: [0.14, 0.6] },
  },
  Mayapple: {
    stems: 1, stature: 0.74, girth: 0.0048, fine: 0.85, root: 0, splay: 0.04, bow: 0.05, stemColour: '#9fb27a',
    leaves: [{ at: 0.985, n: 1, whorl: 2, leaf: { petiole: 0.115, stand: 0.75, arch: 0.1, girth: 0.0034, len: 0.135, outline: palm(7, 0.62, { arc: 2.95, point: 1.5, back: 0.86, steps: 8, teeth: 0.05 }), palmate: true, nerve: 0.14, rings: 4, pitch: 0.05, droop: 0.95, cup: -0.22, roll: 0.15 } }],
    head: { type: 'single', nod: 0.75, crook: 0.03, face: 0.75, zoom: 1.8 },
    flower: { r: 0.027, petals: [{ n: 4, w: 0.42, shape: 'round', e0: 0.75, e1: 0.25, from: 0.05 }, { n: 4, w: 0.38, shape: 'round', e0: 0.95, e1: 0.5, len: 0.88, from: 0.04, shift: 0.5 }],
      stamens: { n: 12, len: 0.34, spread: 0.26, ring: true, colour: '#f7ecb4', anther: '#f0c33a', fat: 0.05, long: 2.6 }, pistil: [0.14, 0.34, '#cfd36a'], fruit: [0.75, 0.95, '#d6c052'] },
  },
  'Jack-in-the-pulpit': {
    stems: 1, stature: 0.66, girth: 0.0052, fine: 0.75, root: 0, splay: 0.05, bow: 0.06, stemColour: '#8a8a5c',
    leaves: [{ at: 0.42, n: 1, whorl: 2, leaf: { petiole: 0.2, stand: 1.05, arch: 0.15, girth: 0.0038, len: 0.006, ternate: true, angle: 1.35, pitch: 0.2, leaflet: { len: 0.135, w: 0.042, shape: 'oval', pitch: 0.12, droop: 0.75, fold: 0.12, rows: 10, cols: 4 } } }],
    head: { type: 'heads', draw: pulpit },
    flower: { r: 0.03 },
  },
  "False Solomon's Seal": {
    stems: 3, stature: 0.76, uneven: 0.2, girth: 0.0032, fine: 0.6, root: 0.14, splay: 0.95, curl: 1.35, arch: 0.9, bow: 0.06, steps: 14,
    leaves: [{ n: 8, from: 0.28, to: 0.9, taper: 0.55, ranked: 1.35, leaf: { len: 0.17, w: 0.056, shape: 'oval', pitch: 0.34, droop: 0.62, fold: 0.1, rows: 10, cols: 6, roll: 0.25 } }],
    head: { type: 'heads', draw: creamPlume },
    flower: { r: 0.0082, petals: [{ n: 6, w: 0.17, shape: 'lance', e0: 0.3, e1: 0, rows: 2, cols: 1 }], stamens: { n: 5, len: 0.8, spread: 0.7, ring: true, colour: '#fffbe8', anther: '#efe0a0', fat: 0.1, thin: 0.06 }, bud: [0.25, 0.3], fruit: [0.55, 0.55, '#a8483a'] },
  },
  'Trout Lily': {
    girdle: 3,
    stems: 1, stature: 0.9, girth: 0.0012, fine: 0.8, root: 0.55, splay: 0.06, bow: 0.12, stemColour: '#8a5f45',
    basal: { n: 6, crowns: 3, fan: 0.1, leaf: { len: 0.135, w: 0.0185, shape: 'lance', pitch: 0.85, droop: 0.65, fold: 0.3, rows: 20, cols: 8, shade: mottle('#6e4a38', 0.75) } },
    leaves: [],
    head: { type: 'single', nod: 0.72, crook: 0.024, face: 0.7, zoom: 1.7 },
    flower: { r: 0.027, petals: [{ n: 3, w: 0.17, shape: 'lance', e0: 0.85, e1: -0.75, from: 0.06, rows: 7 }, { n: 3, w: 0.16, shape: 'lance', e0: 0.95, e1: -0.6, shift: 0.5, from: 0.05, rows: 7 }],
      stamens: { n: 6, len: 0.5, spread: 0.14, ring: true, colour: '#f2d56a', anther: '#a8462c', fat: 0.035, long: 3.4 }, pistil: [0.04, 0.6, '#d8dc82'], fruit: [0.25, 0.32] },
  },
  'Sharp-lobed Hepatica': {
    girdle: 3.8,
    stems: 7, stature: 0.93, uneven: 0.35, girth: 0.0009, fine: 0.9, root: 0.1, splay: 0.62, bow: 0.16, stemColour: '#a98a78',
    basal: { n: 9, fan: 0.6, leaf: { petiole: 0.05, stand: 0.95, arch: 0.35, girth: 0.001, stalkColour: '#a98a78', len: 0.038, outline: 'hepaticaSharp', pitch: 0.42, droop: 0.4, cup: 0.14, rings: 6, nerve: 0.1, shade: mottle('#38452c', 0.45, 700), roll: 0.35 } },
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.0115, petals: [{ n: 7, w: 0.23, shape: 'oval', e0: 0.35, e1: 0.02, from: 0.06, rows: 5, ragged: 0.14 }], calyx: { n: 3, len: 0.6, w: 0.2, e0: 0.2, e1: 0, colour: '#8a8a58' },
      stamens: { n: 18, len: 0.3, spread: 0.32, colour: '#f7f2ff', anther: '#f5f1e2', fat: 0.05 }, pistil: [0.1, 0.18, '#a9bd55'] },
  },
  'Spring Beauty': {
    girdle: 4.95,
    stems: 3, stature: 0.9, uneven: 0.3, girth: 0.0009, fine: 0.8, root: 0.14, splay: 0.62, bow: 0.14, stemColour: '#a8785a',
    basal: { n: 5, fan: 0.4, leaf: { len: 0.1, w: 0.0026, shape: 'linear', pitch: 0.95, droop: 0.9, fold: 0.3 } },
    leaves: [{ at: 0.5, n: 1, whorl: 2, leaf: { len: 0.075, w: 0.0034, shape: 'lance', pitch: 0.85, droop: 0.9, fold: 0.25 } }],
    head: { type: 'raceme', n: 7, from: 0.72, len: 0.022, rise: 0.75, buds: 0.3, taper: 0.15, shrink: 0.3, tilt: 0.8 },
    flower: { r: 0.0098, petals: [{ n: 5, w: 0.38, shape: 'round', e0: 0.35, e1: 0.02, from: 0.03, rows: 6, cols: 8, fold: 0.06, shade: (c, t, x) => { if (t < 0.86 && Math.abs(Math.sin(2 * Math.PI * x + 1.57)) > 0.9 && Math.abs(x) > 0.1) c.lerp(rose, 0.5); if (t < 0.2) c.lerp(lemon, 0.6) } }],
      stamens: { n: 5, len: 0.32, spread: 0.3, ring: true, colour: '#fff2f6', anther: '#e58ab0', fat: 0.05 }, calyx: { n: 2, len: 0.5, w: 0.2, e0: 0.4, e1: 0.6 }, bud: [0.24, 0.36] },
  },
  Foamflower: {
    girdle: 1.55,
    stems: 4, stature: 0.93, uneven: 0.25, girth: 0.0015, fine: 0.7, root: 0.1, splay: 0.28, bow: 0.08, stemColour: '#8f9566',
    basal: { n: 11, crowns: 2, fan: 0.6, leaf: { petiole: 0.1, stand: 0.85, girth: 0.0014, len: 0.058, outline: palm(5, 0.26, { arc: 2.7, back: 0.72, teeth: 0.07, steps: 7 }), palmate: true, nerve: 0.14, pitch: 0.25, droop: 0.45 } },
    head: { type: 'raceme', n: 40, from: 0.6, len: 0.0095, rise: 0.3, buds: 0.26, taper: 0.25, shrink: 0.35, girth: 0.0006 },
    flower: { r: 0.0082, petals: [{ n: 5, w: 0.17, shape: 'lance', e0: 0.35, e1: 0.05, rows: 3, cols: 2 }, { n: 5, w: 0.2, len: 0.62, shift: 0.5, shape: 'oval', e0: 0.45, e1: 0.25, rows: 3, cols: 2 }],
      stamens: { n: 6, len: 0.85, spread: 0.55, ring: true, colour: '#fffaf0', anther: '#f0a03c', fat: 0.07, thin: 0.025 }, bud: [0.28, 0.36, '#f6dcd8'] },
  },
  'Golden Ragwort': {
    stems: 4, stature: 0.88, uneven: 0.24, girth: 0.0026, root: 0.12, splay: 0.35, bow: 0.06, stemColour: '#8a6a58',
    basal: { n: 17, crowns: 4, fan: 0.6, leaf: { petiole: 0.075, stand: 0.85, girth: 0.0015, len: 0.058, outline: 'heart', width: 1.12, teeth: 0.06, pitch: 0.35, droop: 0.45, cup: 0.14 } },
    leaves: [{ n: 5, from: 0.2, to: 0.75, taper: 0.55, leaf: { len: 0.062, w: 0.013, shape: 'strap', lobes: 4, depth: 0.7, sweep: 0.5, pitch: 0.65, droop: 0.5 } }],
    head: { type: 'corymb', arms: 13, n: 1, reach: 0.055, cluster: 0.018, lift: 0.42, dome: 0.22, depth: 0.09, tilt: 0.5, closed: 0.1 },
    flower: { r: 0.0135, petals: [{ n: 10, w: 0.125, shape: 'ray', e0: 0.1, e1: -0.1, from: 0.26, rows: 3, cols: 2, ragged: 0.2 }], disc: [0.3, 0.2, '#e89a10', 16], calyx: { rows: [[-0.35, 0.08], [-0.25, 0.27], [0, 0.3]] }, bud: [0.24, 0.3] },
  },
  'Big-leaved Aster': {
    stems: 2, stature: 0.88, uneven: 0.2, girth: 0.0034, root: 0.12, splay: 0.32, bow: 0.06, stemColour: '#7a6a4c',
    basal: { n: 11, crowns: 3, fan: 0.6, leaf: { petiole: 0.13, stand: 0.75, girth: 0.0026, len: 0.155, outline: 'heart', width: 0.98, teeth: 0.05, pitch: 0.3, droop: 0.5, cup: 0.14, rings: 4 } },
    leaves: [{ n: 5, from: 0.22, to: 0.82, taper: 0.7, leaf: { len: 0.1, w: 0.021, shape: 'oval', teeth: 0.1, rows: 10, pitch: 0.5, droop: 0.5 } }],
    head: { type: 'corymb', arms: 13, n: 2, reach: 0.115, cluster: 0.032, lift: 0.35, dome: 0.18, depth: 0.14, tilt: 0.5, girth: 0.0015 },
    flower: { r: 0.0185, petals: [{ n: 12, w: 0.095, shape: 'ray', e0: 0.1, e1: -0.12, from: 0.24, rows: 3, cols: 2, ragged: 0.25 }], disc: [0.26, 0.2, '#e0b13a', 14], calyx: { rows: [[-0.5, 0.08], [-0.35, 0.22], [0, 0.26]] }, bud: [0.22, 0.34] },
  },
  "Jacob's Ladder": {
    girdle: 1.8,
    stems: 5, stature: 0.93, uneven: 0.35, girth: 0.0019, root: 0.12, splay: 0.6, bow: 0.12,
    basal: { n: 11, crowns: 3, fan: 0.7, leaf: { petiole: 0.055, stand: 0.9, len: 0.13, pairs: 6, start: 0.05, angle: 1.35, pitch: 0.62, droop: 0.9, girth: 0.0013, leaflet: { len: 0.027, w: 0.0066, shape: 'oval', rows: 5, droop: 0.3 } } },
    leaves: [{ n: 4, from: 0.25, to: 0.8, taper: 0.6, leaf: { petiole: 0.012, len: 0.095, pairs: 5, start: 0.08, angle: 1.3, pitch: 0.55, droop: 0.7, girth: 0.0012, leaflet: { len: 0.024, w: 0.0058, shape: 'oval', rows: 5, droop: 0.3 } } }],
    head: { type: 'cyme', n: 7, len: 0.028, nod: 0.5, face: 0.7, stagger: 0.02, closed: 0.12 },
    flower: { r: 0.0105, calyx: { rows: [[-0.3, 0.1], [0, 0.26], [0.25, 0.3]], n: 5, len: 0.25, w: 0.1, e0: 1.3, e1: 1.2 }, tube: [[0, 0.26], [0.35, 0.34], [0.5, 0.4]],
      petals: [{ n: 5, w: 0.36, shape: 'round', e0: 1.05, e1: 0.5, len: 0.75, from: 0.38, rows: 4 }], stamens: { n: 5, len: 0.7, spread: 0.14, ring: true, colour: '#f0f0ff', anther: '#fff7e0', fat: 0.05 }, bud: [0.24, 0.36] },
  },
  'Virginia Waterleaf': {
    girdle: 1.35,
    stems: 4, stature: 0.93, uneven: 0.28, girth: 0.0028, root: 0.14, splay: 0.55, bow: 0.1,
    basal: { n: 6, crowns: 2, fan: 0.5, leaf: { petiole: 0.13, stand: 0.95, girth: 0.0022, len: 0.115, pairs: 2, start: 0.2, angle: 1.05, pitch: 0.3, droop: 0.6, leaflet: { len: 0.066, w: 0.017, shape: 'oval', teeth: 0.22, rows: 10, fold: 0.1, shade: mottle('#a9bd90', 0.4, 330) } } },
    leaves: [{ n: 3, from: 0.3, to: 0.76, taper: 0.45, leaf: { petiole: 0.05, stand: 0.7, len: 0.1, pairs: 2, start: 0.2, angle: 1.05, pitch: 0.3, droop: 0.6, leaflet: { len: 0.06, w: 0.0155, shape: 'oval', teeth: 0.22, rows: 10, fold: 0.1 } } }],
    head: { type: 'umbel', n: 15, reach: 0.019, low: -0.1, pack: 0.9, closed: 0.12, zoom: 1.6 },
    flower: { r: 0.0088, calyx: { n: 5, len: 0.6, w: 0.07, e0: 1, e1: 0.7 }, petals: [{ n: 5, w: 0.28, shape: 'oval', e0: 1.35, e1: 1.05, from: 0.14, rows: 4, cols: 2 }], stamens: { n: 5, len: 1.7, spread: 0.32, ring: true, colour: '#efe6fa', anther: '#8a7a6a', fat: 0.07, thin: 0.022 }, bud: [0.24, 0.36] },
  },
  'White Turtlehead': {
    stems: 4, stature: 0.93, uneven: 0.25, girth: 0.0034, root: 0.14, splay: 0.35, bow: 0.06,
    leaves: [{ n: 9, from: 0.06, to: 0.84, whorl: 2, taper: 0.35, leaf: { len: 0.125, w: 0.0125, shape: 'lance', teeth: 0.09, rows: 12, pitch: 0.4, droop: 0.6, fold: 0.18 } }],
    head: { type: 'raceme', n: 18, whorl: 4, from: 0.86, len: 0.003, rise: 0.55, buds: 0.24, taper: 0.3, tilt: 0.5 },
    flower: { r: 0.019, calyx: { n: 5, len: 0.35, w: 0.16, e0: 1.2, e1: 1.2 }, draw: turtle, bud: [0.32, 0.5] },
  },
  'Southern Blue Flag': {
    stems: 3, stature: 0.84, uneven: 0.2, girth: 0.0042, fine: 0.75, root: 0.18, splay: 0.3, bow: 0.05,
    basal: { n: 17, crowns: 4, fan: 0.35, leaf: { ...strap, len: 0.62, w: 0.0125, pitch: 1.36, droop: 0.42, fold: 0.22, rows: 9, colour: '#5f8f62' } },
    leaves: [{ n: 2, from: 0.35, to: 0.75, leaf: { len: 0.16, w: 0.006, pitch: 1.2, droop: 0.3 } }],
    head: { type: 'cyme', n: 2, len: 0.045, rise: 1.25, tilt: 1.45, stagger: 0.12, closed: 0.45, zoom: 1.2 },
    flower: { r: 0.057, draw: iris, bud: [0.14, 0.42], fruit: [0.25, 0.5] },
  },
  'Michigan Lily': {
    stems: 1, stature: 0.86, girth: 0.0052, fine: 0.6, root: 0, splay: 0.12, bow: 0.05,
    leaves: [{ n: 9, from: 0.12, to: 0.82, whorl: 6, taper: 0.35, leaf: { len: 0.135, w: 0.0145, shape: 'lance', pitch: 0.35, droop: 0.75, fold: 0.18 } }],
    head: { type: 'cyme', n: 6, len: 0.155, nod: 0.8, face: 0.4, stagger: 0.028, girth: 0.0024, closed: 0.06, zoom: 1.5 },
    flower: { r: 0.058, petals: [{ n: 6, w: 0.155, shape: 'lance', e0: 1.05, e1: -1.75, from: 0.05, rows: 14, cols: 6, fold: 0.15, shade: (c, t, x) => {
      if (t < 0.32) c.lerp(gold, 0.5)
      if (t > 0.1 && t < 0.66 && Math.sin(47 * t + 7 * x) * Math.cos(13 * x + 21 * t) > 0.34) c.lerp(wine, 0.92)
    } }], stamens: { n: 6, len: 0.92, spread: 0.36, ring: true, colour: '#c5cf78', anther: '#8a3a22', fat: 0.032, long: 3 }, pistil: [0.03, 0.9, '#c98b4a'], bud: [0.13, 0.5], fruit: [0.2, 0.3] },
  },
  'Broad-leaved Arrowhead': {
    stems: 2, stature: 0.86, uneven: 0.18, girth: 0.0046, root: 0.06, splay: 0.14, bow: 0.05,
    basal: { n: 11, crowns: 2, fan: 0.4, ring: 0.02, leaf: { petiole: 0.3, stand: 1.12, arch: 0.14, girth: 0.0046, len: 0.165, outline: 'arrow', width: 1.12, pitch: 0.62, droop: 0.35, cup: 0.16, rings: 4, roll: 0.7 } },
    head: { type: 'raceme', n: 15, whorl: 3, from: 0.62, len: 0.026, rise: 0.4, buds: 0.24, taper: 0.2, shrink: 0.4, girth: 0.0014, tilt: 0.4 },
    flower: { r: 0.0225, petals: [{ n: 3, w: 0.52, shape: 'round', e0: 0.3, e1: 0, from: 0.05, rows: 5, cols: 6, ripple: 0.05 }], disc: [0.2, 0.2, '#f2c12c', 18], bud: [0.24, 0.26], fruit: [0.42, 0.42, '#8fa050'] },
  },
  'Fragrant White Water Lily': {
    girdle: 4.55,
    // Pads lie on the water plane, each with one narrow radial slit.
    stems: 1, stature: 0.24, girth: 0.004, root: 0, splay: 0.02,
    basal: { n: 8, fan: 0.12, lift: 0.005, leaf: { petiole: 0.165, stand: 0, scatter: 0, arch: 0, girth: 0.0009, stalkColour: '#2d5a3c', len: 0.098, outline: pad, palmate: true, rings: 4, pitch: 0, droop: 0, stir: 0, roll: 0.02, cup: 0.02 } },
    head: { type: 'single', lean: 0.15, zoom: 1.4 },
    flower: { r: 0.068, petals: [
      { n: 9, w: 0.165, shape: 'lance', e0: 0.4, e1: 0.15, from: 0.06, rows: 6, fold: 0.3 }, { n: 8, w: 0.155, shape: 'lance', e0: 0.7, e1: 0.45, len: 0.92, from: 0.06, rows: 6, fold: 0.3 },
      { n: 7, w: 0.135, shape: 'lance', e0: 0.98, e1: 0.75, len: 0.78, from: 0.05, rows: 5, fold: 0.3 }, { n: 4, w: 0.18, shape: 'lance', e0: 0.2, e1: 0.02, len: 0.98, shift: 0.5, from: 0.05, rows: 5, colour: '#8fa06a' }],
    draw: ({ organ, base, axis, around, r, paint }) => {
      for (let k = 0; k < 44; k++) {
        const q = 0.05 + 0.15 * Math.sqrt(k / 44), d = around(k * 2.4)
        organ.strip(base.clone().addScaledVector(d, q * r), d, (0.2 + 0.12 * k / 44) * r, 0.018 * r, paint('#ffc81c'), { axis, panel: 1, shape: 'strap', pitch: 1.3 - 0.5 * k / 44, droop: -0.5, rows: 3, cols: 1 })
      }
      organ.ball(base.clone().addScaledVector(axis, 0.05 * r), axis, 0.09 * r, 0.06 * r, paint('#f0b814'), 9, 4)
    }, bud: [0.24, 0.42], fruit: [0.3, 0.25] },
  },
  'Common Milkweed': {
    stems: 1, stature: 0.95, girth: 0.0062, fine: 0.6, root: 0, splay: 0.08, bow: 0.05, stemColour: '#8f9d68',
    leaves: [{ n: 12, from: 0.07, to: 0.995, whorl: 2, taper: 0.28, twist: 0.45, leaf: { petiole: 0.012, stand: 0.6, len: 0.25, w: 0.066, shape: 'oval', pitch: 0.55, droop: 0.6, fold: 0.05, stir: 0.4, rows: 12, cols: 6, roll: 0.3,
      shade: (c, t, x) => { if (Math.abs(x) < 0.05) c.lerp(cream, 0.25) } } }],
    head: { type: 'heads', draw: axillary },
    flower: { r: 0.0135, petals: [{ n: 5, w: 0.3, shape: 'oval', e0: -0.75, e1: -1.35, from: 0.1, rows: 3, cols: 1 }, { n: 5, w: 0.2, len: 0.55, shape: 'oval', e0: 1.1, e1: 1.5, shift: 0.5, from: 0.16, rows: 3, cols: 1, colour: '#f1c9d6' }], bud: [0.32, 0.36, '#c59aa4'] },
  },
  'Wild Geranium': {
    stems: 6, stature: 0.92, uneven: 0.3, girth: 0.0022, root: 0.18, splay: 0.55, bow: 0.12, stemColour: '#8a8a5a',
    basal: { n: 12, crowns: 3, fan: 0.6, leaf: { petiole: 0.16, stand: 0.9, girth: 0.0017, len: 0.075, outline: palm(5, 0.68, { arc: 2.5, point: 1.15, back: 0.8, teeth: 0.13, steps: 8 }), palmate: true, nerve: 0.14, pitch: 0.12, droop: 0.4, cup: 0.12 } },
    leaves: [{ at: 0.66, n: 1, whorl: 2, leaf: { petiole: 0.02, stand: 0.6, len: 0.066, outline: palm(5, 0.68, { arc: 2.3, point: 1.15, back: 0.75, teeth: 0.13, steps: 8 }), palmate: true, nerve: 0.14, pitch: 0.2, droop: 0.5 } }],
    head: { type: 'cyme', n: 5, len: 0.034, rise: 0.9, tilt: 0.95, stagger: 0.03, closed: 0.12 },
    flower: { r: 0.0165, petals: [{ n: 5, w: 0.45, shape: 'round', e0: 0.35, e1: 0.02, from: 0.03, rows: 6, cols: 8, fold: 0.06, shade: (c, t, x) => { if (t < 0.75 && Math.abs(Math.sin(2 * Math.PI * x + 1.57)) > 0.9) c.lerp(rose, 0.35); if (t < 0.2) c.lerp(blush, 0.6) } }],
      stamens: { n: 10, len: 0.32, spread: 0.2, colour: '#f3d9ee', anther: '#8a7f9a', fat: 0.045 }, pistil: [0.05, 0.36, '#c98fae'], calyx: { n: 5, len: 0.45, w: 0.12, e0: 0.4, e1: 0.2 }, fruit: [0.12, 0.8] },
  },
  'Showy Goldenrod': {
    stems: 5, stature: 0.95, uneven: 0.24, girth: 0.0042, root: 0.24, splay: 0.14, bow: 0.05, stemColour: '#8a5a48',
    leaves: [{ n: 26, from: 0.04, to: 0.8, taper: 0.7, leaf: { len: 0.12, w: 0.0165, shape: 'oval', pitch: 0.5, droop: 0.55, fold: 0.14, rows: 6 } }],
    head: { type: 'panicle', arms: 34, from: 0.72, reach: 0.075, n: 9, rise: 1.05, len: 0.007, taper: 0.72, bare: 0.05, closed: 0.05, zoom: 4 },
    flower: goldHead(0.0098),
  },
  'Canada Goldenrod': {
    stems: 6, stature: 0.95, uneven: 0.2, girth: 0.004, root: 0.22, splay: 0.32, bow: 0.05,
    leaves: [{ n: 42, from: 0.05, to: 0.86, taper: 0.45, leaf: { len: 0.15, w: 0.0165, shape: 'lance', pitch: 0.55, droop: 0.75, fold: 0.16, rows: 5 } }],
    // Plumes rise, arch outward and hang at the tip, with heads along the upper side.
    head: { type: 'panicle', arms: 26, from: 0.74, reach: 0.27, n: 17, rise: 0.7, fall: 0.8, stir: 0.7, len: 0.0062, taper: 0.8, bare: 0.12, closed: 0.05, lift: 1.1, zoom: 4 },
    flower: { ...goldHead(0.0145), petals: [{ n: 5, w: 0.3, shape: 'ray', e0: 0.35, e1: 0, from: 0.2, rows: 1, cols: 1, ragged: 0.4, stir: 0.5 }] },
  },
  'Foxglove Beardtongue': {
    stems: 4, stature: 0.95, uneven: 0.22, girth: 0.0032, root: 0.16, splay: 0.3, bow: 0.05, stemColour: '#7d7552',
    basal: { n: 10, crowns: 4, leaf: { len: 0.13, w: 0.021, shape: 'spoon', pitch: 0.6, droop: 0.7 } },
    leaves: [{ n: 6, from: 0.1, to: 0.62, whorl: 2, taper: 0.4, leaf: { len: 0.12, w: 0.0165, shape: 'oval', pitch: 0.4, droop: 0.6, fold: 0.16, rows: 8 } }],
    head: { type: 'raceme', n: 32, whorl: 4, from: 0.62, len: 0.034, rise: 0.75, buds: 0.2, taper: 0.25, shrink: 0.45, tilt: 0.18 },
    flower: { r: 0.0165, calyx: { n: 5, len: 0.28, w: 0.1, e0: 1.2, e1: 1.1 }, draw: ({ organ, base, axis, r, colour, paint }) => trumpet(organ, base, axis, r, colour, paint('#e6d3ea')), bud: [0.2, 0.42], fruit: [0.2, 0.34] },
  },
  'Compass Plant': {
    stems: 1, stature: 0.95, girth: 0.0105, fine: 0.5, root: 0, splay: 0.1, bow: 0.04, stemColour: '#8a9458',
    basal: { n: 10, fan: 0.35, ring: 0.035, leaf: { petiole: 0.12, stand: 1.25, arch: 0.05, girth: 0.0065, len: 0.5, w: 0.135, shape: 'oval', lobes: 7, depth: 0.86, sweep: 0.45, pitch: 1.15, droop: 0.35, fold: 0.06, roll: 0.7 } },
    leaves: [{ n: 6, from: 0.14, to: 0.6, taper: 0.75, leaf: { len: 0.3, w: 0.075, shape: 'oval', lobes: 5, depth: 0.82, sweep: 0.5, pitch: 0.85, droop: 0.5 } }],
    head: { type: 'raceme', n: 13, from: 0.6, len: 0.085, rise: 0.7, buds: 0.24, taper: 0.15, shrink: 0.4, girth: 0.0042, tilt: 0.5, bract: { len: 0.08, w: 0.015, pitch: 0.6 } },
    flower: sunflower(0.05, 22, '#c9920c'),
  },
  'Cup Plant': {
    stems: 3, stature: 0.86, uneven: 0.18, girth: 0.0098, sides: 4, root: 0.16, splay: 0.3, bow: 0.04, stemColour: '#7f9455',
    // Opposite pairs join round the square stem to make each cup.
    leaves: [{ n: 7, from: 0.1, to: 0.88, whorl: 2, taper: 0.5, leaf: { len: 0.36, w: 0.112, shape: 'oval', pitch: 0.55, droop: 0.75, teeth: 0.09, rows: 12, cols: 2, fold: 0.2, roll: 0.15 } }],
    branches: { n: 4, from: 0.8, to: 0.95, len: 0.3, rise: 1.05, pair: true, size: 0.95 },
    head: { type: 'cyme', n: 3, len: 0.12, rise: 0.95, tilt: 0.75, girth: 0.0034, closed: 0.2 },
    flower: sunflower(0.038, 21, '#d99010'),
  },
  'Cylindrical Blazing Star': {
    stems: 4, stature: 0.93, uneven: 0.3, girth: 0.0021, root: 0.12, splay: 0.36, bow: 0.06,
    leaves: [{ n: 20, from: 0.03, to: 0.92, taper: 0.6, leaf: { len: 0.105, w: 0.0024, shape: 'linear', pitch: 0.75, droop: 0.55, fold: 0.25, rows: 6 } }],
    head: { type: 'raceme', n: 9, from: 0.52, len: 0.008, rise: 0.8, buds: 0.02, taper: 0.1, tilt: 0.9 },
    flower: { r: 0.0115, calyx: { rows: [[0, 0.18], [0.3, 0.36], [1.35, 0.38], [1.5, 0.3]], sides: 8, shade: (c, t, u, i) => c.multiplyScalar(0.75 + 0.22 * ((i + Math.round(t * 6)) % 2)) },
      draw: florets, bud: [0.3, 0.3], fruit: [0.3, 0.3] },
  },
  'Prairie Phlox': {
    stems: 9, stature: 0.88, uneven: 0.3, girth: 0.0016, root: 0.14, splay: 0.62, curl: 0.85, bow: 0.12,
    leaves: [{ n: 9, from: 0.04, to: 0.92, whorl: 2, taper: 0.25, leaf: { len: 0.055, w: 0.0036, shape: 'linear', pitch: 0.55, droop: 0.4, fold: 0.22, rows: 6 } }],
    head: { type: 'cyme', n: 9, len: 0.021, rise: 0.75, stagger: 0.012, tilt: 1, closed: 0.12 },
    flower: { r: 0.0098, calyx: { rows: [[-1.35, 0.06], [-1.1, 0.13], [-0.6, 0.12]], n: 5, len: 0.35, w: 0.05, e0: 1.35, e1: 1.2 }, tube: [[-0.7, 0.06], [0, 0.08]],
      petals: [{ n: 5, w: 0.41, shape: 'obovate', e0: 0.1, e1: -0.05, from: 0.06, rows: 5, shade: eye('#a83c8e', 0.12, 0.2) }], bud: [0.13, 0.55] },
  },
  'Garlic Mustard': {
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0034, root: 0.14, splay: 0.3, bow: 0.06,
    leaves: [{ n: 4, from: 0.06, to: 0.32, taper: 0.4, leaf: { petiole: 0.07, stand: 0.7, girth: 0.0016, len: 0.075, outline: 'kidney', width: 1.05, teeth: 0.1, pitch: 0.25, droop: 0.45 } },
      { n: 6, from: 0.38, to: 0.88, taper: 0.55, leaf: { petiole: 0.022, stand: 0.6, len: 0.072, outline: 'heart', teeth: 0.13, pitch: 0.3, droop: 0.5 } }],
    branches: { n: 2, from: 0.7, to: 0.85, len: 0.11, rise: 1.1, size: 0.8 },
    head: { type: 'raceme', n: 24, from: 0.945, len: 0.018, rise: 0.75, buds: 0.24, shrink: 0.5, girth: 0.0008, tilt: 0.95, zoom: 4 },
    flower: { r: 0.0105, petals: [{ n: 4, w: 0.36, shape: 'obovate', e0: 0.45, e1: 0.05, rows: 2, cols: 2 }], button: [0.12, 0.25, '#dfd98a'], bud: [0.3, 0.4], fruit: [0.1, 2.2] },
  },
  'Musk Mallow': {
    stems: 6, stature: 0.93, uneven: 0.25, girth: 0.0036, root: 0.14, splay: 0.45, bow: 0.08,
    basal: { n: 6, crowns: 3, leaf: { petiole: 0.09, stand: 0.8, len: 0.045, outline: palm(5, 0.22, { arc: 2.7, teeth: 0.06, steps: 6 }), palmate: true, nerve: 0.1, pitch: 0.2 } },
    // Upper leaves are cut to the petiole into narrow, forked segments.
    leaves: [{ n: 9, from: 0.1, to: 0.86, taper: 0.4, leaf: { petiole: 0.028, stand: 0.7, fan: 7, leaflet: { len: 0.042, w: 0.0125, shape: 'oval', lobes: 3, depth: 0.88, sweep: 1.5, cols: 1, pitch: 0.2, droop: 0.35, fold: 0.06 } } }],
    head: { type: 'raceme', n: 8, from: 0.8, len: 0.036, rise: 0.7, buds: 0.24, taper: 0.1, shrink: 0.4, tilt: 0.6, zoom: 1.5 },
    flower: { r: 0.0265, petals: [{ n: 5, w: 0.4, shape: 'wedge', e0: 0.5, e1: 0.1, notch: 0.12, from: 0.04, rows: 6, cols: 8, fold: 0.06, shade: pencil('#c9508f', 0.4) }], calyx: { n: 5, len: 0.42, w: 0.14, e0: 0.4, e1: 0.4 },
      pistil: [0.055, 0.34, '#fff0f8'], stamens: { n: 6, len: 0.34, spread: 0.09, colour: '#fff0f8', anther: '#f3c9dd', fat: 0.032 }, bud: [0.25, 0.3], fruit: [0.3, 0.16] },
  },
  'Sweet Violet': {
    stems: 8, stature: 0.88, uneven: 0.35, girth: 0.0009, fine: 0.9, root: 0.18, splay: 0.42, curl: 1.4, bow: 0.16, stemColour: '#8a7a5a',
    basal: { n: 20, crowns: 4, fan: 0.6, leaf: { petiole: 0.05, stand: 0.8, girth: 0.001, len: 0.036, outline: 'heart', width: 1.08, teeth: 0.07, pitch: 0.6, droop: 0.5, cup: 0.2, roll: 0.4 } },
    head: { type: 'single', nod: 0.12, crook: 0.011, face: 1, zoom: 1.6 },
    flower: { r: 0.0115, draw: violet(), bud: [0.2, 0.5] },
  },
  'Common Dog-Violet': {
    stems: 7, stature: 0.88, uneven: 0.35, girth: 0.0009, fine: 0.9, root: 0.18, splay: 0.45, curl: 1.4, bow: 0.16, stemColour: '#7f8a55',
    basal: { n: 17, crowns: 4, fan: 0.6, leaf: { petiole: 0.05, stand: 0.85, girth: 0.0009, len: 0.034, outline: 'heart', teeth: 0.06, pitch: 0.6, droop: 0.5, cup: 0.2, roll: 0.4 } },
    leaves: [{ n: 2, from: 0.25, to: 0.55, leaf: { petiole: 0.018, stand: 0.6, girth: 0.0008, len: 0.025, outline: 'heart', teeth: 0.06, pitch: 0.3, droop: 0.4 } }],
    head: { type: 'single', nod: 0.12, crook: 0.013, face: 1, zoom: 1.6 },
    flower: { r: 0.0125, draw: violet('#e9e2f2'), bud: [0.2, 0.5] },
  },
  'Orlaya grandiflora': {
    stems: 5, stature: 0.88, uneven: 0.3, girth: 0.0026, root: 0.12, splay: 0.46, bow: 0.08,
    basal: { n: 6, crowns: 2, leaf: { petiole: 0.04, ...fern(0.13, { pairs: 4, inner: 4, branch: 0.5, start: 0.15 }) } },
    leaves: [{ n: 5, from: 0.12, to: 0.78, taper: 0.5, leaf: fern(0.12, { pairs: 4, inner: 3, branch: 0.45, start: 0.12 }) }],
    branches: { n: 4, from: 0.45, to: 0.8, len: 0.24, rise: 1.05, size: 0.9 },
    head: { type: 'double', rays: 9, reach: 0.032, n: 9, cluster: 0.009, open: 0.85, radiate: 0.0175, radiateWidth: 0.4, bracts: { n: 5, r: 0.018, w: 0.06, e0: 0.3, e1: 0.1 } },
    flower: floret(0.004, '#e8e6c0'),
  },
  'Black Medick': {
    stems: 13, stature: 0.72, uneven: 0.5, girth: 0.0011, fine: 0.7, root: 0.1, splay: 0.78, creep: 0.35, curl: 0.9, bow: 0.35,
    leaves: [{ n: 9, from: 0.08, to: 0.92, taper: 0.25, leaf: { petiole: 0.017, stand: 0.7, girth: 0.0007, len: 0.002, ternate: true, angle: 1.2, pitch: 0.3, leaflet: { len: 0.0145, w: 0.0056, shape: 'wedge', rows: 5, cols: 2, droop: 0.3, fold: 0.15 } } }],
    branches: { n: 4, from: 0.4, to: 0.9, len: 0.034, rise: 0.95, size: 0.9 },
    head: { type: 'umbel', n: 26, reach: 0.0032, low: -0.4, pack: 0.95, loose: 0.1, hub: 0.0018, rays: false, closed: 0.05, zoom: 2.4 },
    flower: { r: 0.0032, petals: [{ n: 3, w: 0.32, shape: 'oval', e0: 1.1, e1: 0.5, rows: 2, cols: 1 }], bud: [0.3, 0.5], fruit: [0.45, 0.5, '#4a4238'] },
  },
  Lovage: {
    girdle: 1.3,
    stems: 3, stature: 0.94, uneven: 0.22, girth: 0.011, root: 0.14, splay: 0.32, bow: 0.05, sides: 7,
    basal: { n: 8, crowns: 3, fan: 0.35, leaf: { petiole: 0.26, stand: 1.15, girth: 0.005, len: 0.4, pairs: 2, rank: 2, inner: 2, branch: 0.46, start: 0.25, angle: 1, pitch: 0.85, droop: 0.8, leaflet: { len: 0.165, outline: celery, width: 0.95, pitch: 0, droop: 0.4, rings: 2, cup: 0.15 } } },
    leaves: [{ n: 6, from: 0.16, to: 0.84, taper: 0.65, leaf: { petiole: 0.1, stand: 0.8, girth: 0.0045, len: 0.3, pairs: 2, rank: 1, start: 0.3, angle: 1, pitch: 0.6, droop: 0.7, leaflet: { len: 0.2, outline: celery, width: 0.95, pitch: 0, droop: 0.4, rings: 2, cup: 0.15 } } }],
    branches: { n: 5, from: 0.62, to: 0.88, len: 0.3, rise: 1.05, size: 0.85 },
    head: { type: 'double', rays: 13, reach: 0.055, n: 11, cluster: 0.016, open: 1.05, flat: 0.25, girth: 0.0014 },
    flower: floret(0.0085, '#d9cf3a'),
  },
  Globeflower: {
    stems: 6, stature: 0.93, uneven: 0.28, girth: 0.0032, fine: 0.7, root: 0.16, splay: 0.4, bow: 0.08,
    basal: { n: 13, crowns: 3, fan: 0.5, leaf: { petiole: 0.17, stand: 0.95, girth: 0.0021, len: 0.075, outline: palm(5, 0.8, { arc: 2.55, point: 0.85, back: 0.82, teeth: 0.17, steps: 9 }), palmate: true, nerve: 0.12, pitch: 0.25, droop: 0.4 } },
    leaves: [{ n: 2, from: 0.36, to: 0.68, taper: 0.7, leaf: { petiole: 0.012, len: 0.062, outline: palm(5, 0.8, { arc: 2.3, point: 0.85, back: 0.75, teeth: 0.17, steps: 9 }), palmate: true, nerve: 0.12, pitch: 0.35, droop: 0.5 } }],
    head: { type: 'single', lean: 0.2 },
    // Overlapping sepals curl in over the top of the globe.
    flower: { r: 0.035, petals: [
      { n: 5, w: 0.44, shape: 'round', e0: 0.35, e1: 2.3, len: 1.15, from: 0.05, rows: 7, cols: 4, fold: 0.22, shade: glow }, { n: 5, w: 0.42, shape: 'round', e0: 0.5, e1: 2.35, len: 1.02, shift: 0.5, from: 0.04, rows: 7, cols: 4, fold: 0.22, shade: glow },
      { n: 4, w: 0.4, shape: 'round', e0: 0.7, e1: 2.3, len: 0.9, shift: 0.3, from: 0.02, rows: 6, cols: 4, fold: 0.2, colour: '#fff07a' }], bud: [0.4, 0.3] },
  },
  'Marsh Pennywort': {
    girdle: 1.15,
    // Thread runners in the mud; every node lifts one round leaf.
    stems: 8, stature: 0.24, uneven: 0.3, girth: 0.00065, fine: 0.8, root: 0.3, splay: 0.72, curl: 0.9, creep: 0.995, bow: 2.2, stemColour: '#8f9c5a',
    leaves: [{ n: 6, from: 0.1, to: 0.98, taper: 0.1, jitter: 0.22, leaf: { petiole: 0.037, uneven: 1, stand: 1.15, scatter: 0.9, arch: 0.28, girth: 0.00055, len: 0.0158, outline: peltate, palmate: true, nerve: 0.08, rings: 3, pitch: 0.06, droop: 0.05, cup: 0.12, wave: 0.03, roll: 0.35, stir: 0.4 } }],
    head: { type: 'heads', draw: pennywortUmbels },
    flower: { r: 0.002 },
  },
  Foxglove: {
    stems: 3, stature: 0.95, uneven: 0.28, girth: 0.0068, fine: 0.35, root: 0.18, splay: 0.35, bow: 0.05,
    basal: { n: 18, crowns: 3, fan: 0.9, leaf: { petiole: 0.03, stand: 0.7, girth: 0.004, len: 0.29, w: 0.056, shape: 'oval', teeth: 0.05, rows: 14, cols: 4, pitch: 0.75, droop: 0.95, fold: 0.16, ripple: 0.08 } },
    leaves: [{ n: 7, from: 0.12, to: 0.44, taper: 0.8, leaf: { len: 0.17, w: 0.03, shape: 'oval', teeth: 0.05, rows: 10, pitch: 0.6, droop: 0.75, fold: 0.18 } }],
    head: { type: 'raceme', n: 54, from: 0.46, len: 0.012, rise: 0.1, tilt: -0.42, buds: 0.27, taper: 0.5, shrink: 0.4, oneSided: 1.5, girth: 0.0014, bract: { len: 0.026, w: 0.004, pitch: 0.5, rows: 3 } },
    flower: { r: 0.031, calyx: { n: 5, len: 0.36, w: 0.13, e0: 1.1, e1: 1 }, draw: bell('#fbe9f5', '#5a1246'), bud: [0.32, 0.5], fruit: [0.26, 0.4] },
  },
  'Lesser Burdock': {
    stems: 1, stature: 0.93, girth: 0.0115, fine: 0.45, root: 0, splay: 0.1, bow: 0.05, sides: 7, stemColour: '#8a6a55',
    basal: { n: 7, fan: 0.5, leaf: { petiole: 0.16, stand: 0.75, girth: 0.0065, len: 0.3, outline: 'heart', width: 1, wave: 0.03, pitch: 0.25, droop: 0.65, cup: 0.12, rings: 4 } },
    leaves: [{ n: 9, from: 0.12, to: 0.92, taper: 0.78, leaf: { petiole: 0.07, stand: 0.6, girth: 0.0035, len: 0.23, outline: 'heart', width: 0.9, wave: 0.03, pitch: 0.2, droop: 0.6, cup: 0.12 } }],
    branches: { n: 8, from: 0.34, to: 0.88, len: 0.44, rise: 0.85, size: 0.95, leaves: 2, taper: 0.55 },
    head: { type: 'raceme', n: 9, from: 0.45, len: 0.019, rise: 0.8, buds: 0.02, taper: 0.1, girth: 0.0022, tilt: 1, zoom: 3 },
    flower: { r: 0.0215, draw: burr, bud: [0.4, 0.4], fruit: [0.7, 0.7, '#8a6a42'] },
  },
  Meadowsweet: {
    stems: 4, stature: 0.93, uneven: 0.22, girth: 0.0046, root: 0.16, splay: 0.4, bow: 0.05, stemColour: '#8a5f4a',
    basal: { n: 7, crowns: 3, fan: 0.4, leaf: { petiole: 0.13, stand: 0.95, girth: 0.0028, len: 0.26, pairs: 3, start: 0.2, angle: 1.15, pitch: 0.75, droop: 0.8, leaflet: { len: 0.085, w: 0.024, shape: 'oval', teeth: 0.16, rows: 10, fold: 0.12 } } },
    leaves: [{ n: 6, from: 0.14, to: 0.84, taper: 0.6, leaf: { petiole: 0.04, stand: 0.7, girth: 0.0022, len: 0.19, pairs: 3, start: 0.15, angle: 1.15, pitch: 0.6, droop: 0.75, leaflet: { len: 0.072, w: 0.0205, shape: 'oval', teeth: 0.16, rows: 10, fold: 0.12 } } }],
    branches: { n: 2, from: 0.78, to: 0.88, len: 0.15, rise: 1.1, size: 0.75 },
    head: { type: 'heads', draw: froth },
    // Long stamens blur the outline of each tiny flower.
    flower: { r: 0.0078, petals: [{ n: 5, w: 0.42, shape: 'round', e0: 0.3, e1: 0, rows: 2, cols: 1, from: 0.05 }, { n: 7, w: 0.05, len: 1.35, shape: 'strap', e0: 1, e1: 0.7, stir: 0.7, rows: 1, cols: 1, from: 0.05 }], bud: [0.4, 0.4, '#f2ecc6'] },
  },
  'Hedge Bedstraw': {
    stems: 8, stature: 0.93, uneven: 0.24, girth: 0.0019, fine: 0.6, root: 0.14, splay: 0.42, bow: 0.12,
    leaves: [{ n: 11, from: 0.05, to: 0.8, whorl: 7, taper: 0.4, leaf: { len: 0.021, w: 0.0025, shape: 'lance', pitch: 0.2, droop: 0.25, rows: 3, cols: 2, stir: 0.4 } }],
    head: { type: 'panicle', arms: 24, from: 0.58, reach: 0.115, n: 13, rise: 0.75, len: 0.014, taper: 0.55, bare: 0.28, lift: 0.9, closed: 0.08, girth: 0.0008, zoom: 8 },
    flower: { r: 0.0092, petals: [{ n: 4, w: 0.34, shape: 'oval', e0: 0.2, e1: -0.05, rows: 2, cols: 1, from: 0.03 }], bud: [0.4, 0.35], button: [0.14, 0.12, '#e6dba0'], fruit: [0.3, 0.3] },
  },
  'Marsh Bedstraw': {
    stems: 13, stature: 0.93, uneven: 0.4, girth: 0.0011, fine: 0.6, root: 0.14, splay: 0.66, curl: 1.1, bow: 0.22,
    leaves: [{ n: 8, from: 0.06, to: 0.8, whorl: 4, taper: 0.35, leaf: { len: 0.0145, w: 0.0021, shape: 'spoon', pitch: 0.2, droop: 0.25, rows: 3, cols: 2, stir: 0.4 } }],
    head: { type: 'panicle', arms: 9, from: 0.62, reach: 0.062, n: 9, rise: 0.8, len: 0.012, taper: 0.4, bare: 0.4, lift: 0.9, closed: 0.08, girth: 0.0006, zoom: 7 },
    flower: { r: 0.0064, petals: [{ n: 4, w: 0.36, shape: 'oval', e0: 0.2, e1: -0.05, rows: 2, cols: 1, from: 0.03 }], stamens: { n: 4, len: 0.4, spread: 0.5, ring: true, colour: '#ffffff', anther: '#b05c56', fat: 0.12, thin: 0.03 }, bud: [0.4, 0.35], fruit: [0.35, 0.3] },
  },
  'Marsh Mallow': {
    girdle: 1.2,
    stems: 6, stature: 0.95, uneven: 0.3, girth: 0.0062, root: 0.2, splay: 1.05, bow: 0.08, stemColour: '#a3b08a',
    leaves: [{ n: 16, from: 0.06, to: 0.99, taper: 0.55, leaf: { petiole: 0.036, stand: 0.7, girth: 0.0022, len: 0.128, outline: palm(3, 0.2, { arc: 2.5, back: 0.72, teeth: 0.09, steps: 9, point: 1.3 }), palmate: true, nerve: 0.1, pitch: 0.2, droop: 0.65, cup: 0.18 } }],
    head: { type: 'raceme', n: 15, from: 0.52, len: 0.034, rise: 0.65, buds: 0.28, taper: 0.1, shrink: 0.4, tilt: 0.45, girth: 0.0016, zoom: 1.6 },
    flower: { r: 0.028, petals: [{ n: 5, w: 0.46, shape: 'wedge', e0: 0.45, e1: 0.08, notch: 0.08, from: 0.04, rows: 6, cols: 4, fold: 0.06, shade: eye('#d98fb4', 0.04, 0.3) }], calyx: { n: 5, len: 0.46, w: 0.16, e0: 0.45, e1: 0.4 },
      pistil: [0.05, 0.32, '#e7a9c6'], stamens: { n: 14, len: 0.36, spread: 0.11, colour: '#d98fb4', anther: '#b04d7f', fat: 0.036 }, bud: [0.3, 0.3], fruit: [0.36, 0.2] },
  },
  "Square-Stalked St John's Wort": {
    stems: 6, stature: 0.93, uneven: 0.24, girth: 0.0031, sides: 4, root: 0.12, splay: 0.34, bow: 0.05,
    leaves: [{ n: 13, from: 0.05, to: 0.84, whorl: 2, taper: 0.35, leaf: { len: 0.032, w: 0.0082, shape: 'oval', pitch: 0.35, droop: 0.35, fold: 0.14, rows: 5 } }],
    branches: { n: 4, from: 0.72, to: 0.88, len: 0.09, rise: 1.15, pair: true, size: 0.85 },
    head: { type: 'cyme', n: 10, len: 0.024, rise: 0.95, stagger: 0.012, tilt: 1.05, closed: 0.24, zoom: 2.4 },
    flower: { r: 0.0105, petals: [{ n: 5, w: 0.25, shape: 'oval', e0: 0.35, e1: 0.02, from: 0.04, rows: 4, cols: 2 }], stamens: { n: 10, len: 0.45, spread: 0.42, colour: '#ffe45a', anther: '#e8a21c', fat: 0.055 }, pistil: [0.1, 0.2, '#b8bf4a'], calyx: { n: 5, len: 0.5, w: 0.1, e0: 0.2, e1: 0 }, bud: [0.25, 0.4], fruit: [0.3, 0.42, '#a8562e'] },
  },
  'Wild Angelica': {
    girdle: 1.2,
    stems: 2, stature: 0.93, uneven: 0.2, girth: 0.0125, sides: 8, root: 0.14, splay: 0.24, bow: 0.04, stemColour: '#86425a',
    basal: { n: 5, crowns: 2, fan: 0.35, leaf: { petiole: 0.24, stand: 1.05, girth: 0.0078, stalkColour: '#8a6a58', len: 0.42, pairs: 3, rank: 2, inner: 2, branch: 0.46, start: 0.2, angle: 1.05, pitch: 0.7, droop: 0.75, leaflet: { len: 0.13, w: 0.036, shape: 'oval', teeth: 0.13, rows: 8, fold: 0.12 } } },
    leaves: [{ n: 5, from: 0.18, to: 0.8, taper: 0.72, leaf: { petiole: 0.09, stand: 0.95, girth: 0.0085, len: 0.34, pairs: 3, rank: 2, inner: 2, branch: 0.44, start: 0.2, angle: 1.05, pitch: 0.55, droop: 0.7, leaflet: { len: 0.115, w: 0.032, shape: 'oval', teeth: 0.13, rows: 8, fold: 0.12 } } }],
    branches: { n: 4, from: 0.6, to: 0.86, len: 0.36, rise: 1.05, size: 0.8 },
    head: { type: 'double', stalk: '#93925e', rays: 28, reach: 0.082, n: 13, cluster: 0.0145, open: 1.2, flat: 0.12, girth: 0.0015 },
    flower: floret(0.0098, '#e9cfd2'),
  },
  'White Campion': {
    stems: 5, stature: 0.93, uneven: 0.28, girth: 0.0032, root: 0.14, splay: 0.42, bow: 0.1,
    basal: { n: 8, crowns: 3, leaf: { len: 0.1, w: 0.0165, shape: 'spoon', pitch: 0.55, droop: 0.7 } },
    leaves: [{ n: 6, from: 0.1, to: 0.76, whorl: 2, taper: 0.5, leaf: { len: 0.082, w: 0.0135, shape: 'lance', pitch: 0.45, droop: 0.6, fold: 0.16 } }],
    branches: { n: 4, from: 0.58, to: 0.8, len: 0.13, rise: 1.05, pair: true, size: 0.95 },
    head: { type: 'cyme', n: 2, len: 0.026, rise: 0.95, tilt: 0.5, closed: 0.4 },
    flower: campion(0.0165, 0.4, 0.42, { rows: [[-0.1, 0.05], [0.1, 0.22], [0.55, 0.32], [1.05, 0.25], [1.25, 0.16]], sides: 10, n: 5, len: 0.2, w: 0.05, e0: 1.2, e1: 1, shade: (c, t, u, i) => { if (i % 2) c.multiplyScalar(0.62) } }),
  },
  'Common Mallow': {
    stems: 5, stature: 0.93, uneven: 0.28, girth: 0.0048, root: 0.18, splay: 0.85, curl: 1.15, bow: 0.14,
    basal: { n: 7, crowns: 3, fan: 0.5, leaf: { petiole: 0.13, stand: 0.85, girth: 0.0024, len: 0.068, outline: palm(7, 0.2, { arc: 2.8, back: 0.8, teeth: 0.06, steps: 6 }), palmate: true, nerve: 0.14, pitch: 0.2, droop: 0.4, wave: 0.03, cup: 0.18 } },
    leaves: [{ n: 13, from: 0.1, to: 0.99, taper: 0.5, leaf: { petiole: 0.06, stand: 0.75, girth: 0.0021, len: 0.08, outline: palm(5, 0.32, { arc: 2.65, back: 0.75, teeth: 0.07, steps: 7 }), palmate: true, nerve: 0.14, pitch: 0.2, droop: 0.45, wave: 0.03 } }],
    head: { type: 'raceme', n: 13, from: 0.36, len: 0.055, rise: 0.75, buds: 0.24, taper: 0.1, shrink: 0.4, tilt: 0.35, girth: 0.0015, zoom: 1.5 },
    // Notched petals with dark radiating veins and clear gaps at the base.
    flower: { r: 0.031, petals: [{ n: 5, w: 0.36, shape: 'heart', e0: 0.4, e1: 0.02, notch: 0.2, from: 0.06, rows: 7, cols: 8, fold: 0.05, shade: pencil('#6d1159', 0.6) }], calyx: { n: 5, len: 0.4, w: 0.15, e0: 0.45, e1: 0.4 },
      pistil: [0.05, 0.3, '#e9b6d6'], stamens: { n: 14, len: 0.34, spread: 0.1, colour: '#e2a4cb', anther: '#d8b8d0', fat: 0.036 }, bud: [0.24, 0.32], fruit: [0.34, 0.14] },
  },
  'Cow Parsley': {
    girdle: 1.15,
    stems: 4, stature: 0.93, uneven: 0.24, girth: 0.0052, root: 0.12, splay: 0.4, bow: 0.05,
    basal: { n: 7, crowns: 3, fan: 0.45, leaf: { petiole: 0.12, stand: 0.95, girth: 0.0026, len: 0.24, pairs: 4, rank: 2, inner: 3, branch: 0.44, start: 0.15, angle: 1.05, pitch: 0.7, droop: 0.75, leaflet: { len: 0.044, w: 0.0135, shape: 'lance', lobes: 3, depth: 0.62, sweep: 0.8, cols: 1, fold: 0 } } },
    leaves: [{ n: 4, from: 0.18, to: 0.78, taper: 0.6, leaf: { petiole: 0.03, len: 0.19, pairs: 3, rank: 2, inner: 3, branch: 0.46, start: 0.15, angle: 1.05, pitch: 0.55, droop: 0.7, leaflet: { len: 0.042, w: 0.0125, shape: 'lance', lobes: 3, depth: 0.62, sweep: 0.8, cols: 1, fold: 0 } } }],
    branches: { n: 5, from: 0.5, to: 0.88, len: 0.25, rise: 1.08, size: 0.9 },
    head: { type: 'double', rays: 11, reach: 0.036, n: 11, cluster: 0.0125, open: 0.95, girth: 0.0009 },
    flower: floret(0.008, '#efeccc'),
  },
  'Bladder Campion': {
    stems: 6, stature: 0.93, uneven: 0.28, girth: 0.0026, root: 0.14, splay: 0.44, bow: 0.1,
    leaves: [{ n: 7, from: 0.05, to: 0.78, whorl: 2, taper: 0.4, leaf: { len: 0.062, w: 0.0105, shape: 'lance', pitch: 0.5, droop: 0.5, fold: 0.16 } }],
    branches: { n: 3, from: 0.6, to: 0.84, len: 0.11, rise: 1, pair: true, size: 0.95 },
    head: { type: 'cyme', n: 3, len: 0.024, nod: 0.28, face: 0.9, stagger: 0.04, closed: 0.15 },
    // Papery, veined bladder behind five split petals.
    flower: campion(0.015, 0.27, 0.62, { rows: [[-0.1, 0.06], [0.08, 0.36], [0.45, 0.56], [0.95, 0.52], [1.3, 0.3], [1.36, 0.22]], colour: '#c9d3a8', sides: 14, panel: 1, n: 5, len: 0.16, w: 0.09, e0: 1.1, e1: 0.8, shade: (c, t, u, i) => { if (i % 2) c.multiplyScalar(0.84); if (t > 0.4) c.lerp(blush, 0.3 * t) } },
      { stamens: { n: 6, len: 0.95, spread: 0.34, colour: '#f6f2e6', anther: '#8a6a5c', fat: 0.05, long: 2.4 } }),
  },
  'Fringe Cups': {
    stems: 7, stature: 0.93, uneven: 0.25, girth: 0.0024, fine: 0.55, root: 0.12, splay: 0.34, bow: 0.08, stemColour: '#8f8a58',
    basal: { n: 13, crowns: 3, fan: 0.6, leaf: { petiole: 0.11, stand: 0.85, girth: 0.0019, len: 0.07, outline: palm(5, 0.17, { arc: 2.75, back: 0.8, teeth: 0.08, steps: 7 }), palmate: true, nerve: 0.14, pitch: 0.25, droop: 0.45, cup: 0.16 } },
    leaves: [{ n: 2, from: 0.24, to: 0.44, taper: 0.8, leaf: { petiole: 0.02, len: 0.045, outline: palm(3, 0.2, { arc: 2.6, back: 0.8, teeth: 0.08, steps: 8 }), palmate: true, nerve: 0.14 } }],
    head: { type: 'raceme', n: 26, from: 0.42, len: 0.006, rise: 0.2, tilt: -0.12, buds: 0.18, taper: 0.35, oneSided: 1.7 },
    flower: { r: 0.0105, calyx: { rows: [[0, 0.1], [0.15, 0.36], [0.6, 0.42], [0.85, 0.4]], colour: '#cfdba0', sides: 9, panel: 1 }, petals: [{ n: 5, w: 0.26, shape: 'wedge', e0: 0.7, e1: -1.1, len: 0.72, from: 0.38, fringe: 0.4, cols: 6, rows: 5, fold: 0, shade: (c, t) => c.lerp(blush, 0.4 * t) }], bud: [0.3, 0.45], fruit: [0.36, 0.5] },
  },
  Coltsfoot: {
    stems: 7, stature: 0.88, uneven: 0.4, girth: 0.0019, fine: 0.9, root: 0.42, splay: 0.4, bow: 0.16, stemColour: '#cbbf9c',
    // Close-pressed purplish scales on pale woolly scapes; no foliage leaves.
    leaves: [{ n: 15, from: 0.03, to: 0.8, taper: 0.1, leaf: { len: 0.0165, w: 0.0027, shape: 'lance', pitch: 1.4, droop: -0.12, fold: 0.5, rows: 4, roll: 0.1, stir: 0.1, colour: '#a87468' } }],
    head: { type: 'single', lean: 0.4 },
    flower: { r: 0.0155, petals: [
      { n: 40, w: 0.04, shape: 'ray', e0: 0.12, e1: -0.05, from: 0.26, rows: 2, cols: 1, ragged: 0.2, stir: 0.3 }, { n: 34, w: 0.038, shape: 'ray', e0: 0.4, e1: 0.2, len: 0.85, from: 0.24, rows: 2, cols: 1, ragged: 0.2, stir: 0.3 }],
    disc: [0.27, 0.16, '#f5b414', 30], calyx: { rows: [[-0.6, 0.13], [-0.4, 0.25], [0, 0.28]], sides: 9, colour: '#b39a72' }, bud: [0.32, 0.5, '#e8bf2c'], fruit: [0.7, 0.6, '#f5f0e4'] },
  },
  'Common Hogweed': {
    stems: 2, stature: 0.93, uneven: 0.2, girth: 0.0115, sides: 8, root: 0.12, splay: 0.3, bow: 0.04,
    basal: { n: 5, crowns: 2, fan: 0.4, leaf: { petiole: 0.2, stand: 0.95, girth: 0.0075, len: 0.34, pairs: 2, start: 0.28, angle: 1.15, pitch: 0.6, droop: 0.75, leaflet: { len: 0.24, outline: palm(5, 0.42, { arc: 2.1, back: 0.7, teeth: 0.13, steps: 9, point: 1.3 }), width: 0.8, palmate: true, nerve: 0.14, cup: 0.12, droop: 0.5 } } },
    leaves: [{ n: 4, from: 0.18, to: 0.74, taper: 0.7, leaf: { petiole: 0.07, stand: 0.95, girth: 0.012, len: 0.25, pairs: 2, start: 0.28, angle: 1.15, pitch: 0.5, droop: 0.7, leaflet: { len: 0.2, outline: palm(5, 0.42, { arc: 2.1, back: 0.7, teeth: 0.13, steps: 9, point: 1.3 }), width: 0.8, palmate: true, nerve: 0.14, cup: 0.12, droop: 0.5 } } }],
    branches: { n: 4, from: 0.55, to: 0.86, len: 0.34, rise: 1.08, size: 0.85 },
    head: { type: 'double', rays: 21, reach: 0.092, n: 13, cluster: 0.0195, open: 0.9, flat: 0.9, girth: 0.0017, radiate: 0.018 },
    flower: floret(0.0125, '#e6e8bd'),
  },
  Daisy: {
    stems: 6, stature: 0.88, uneven: 0.35, girth: 0.0011, fine: 0.85, root: 0.55, splay: 0.3, bow: 0.16, stemColour: '#8ba35c',
    basal: { n: 42, crowns: 4, fan: 0.5, ring: 0.003, leaf: { len: 0.029, w: 0.0056, shape: 'spoon', pitch: 0.42, droop: 0.5, teeth: 0, rows: 10, cols: 2, fold: 0.14 } },
    head: { type: 'single', lean: 0.55 },
    flower: { r: 0.0125, petals: [{ n: 26, w: 0.066, shape: 'ray', e0: 0.15, e1: -0.05, from: 0.28, rows: 4, cols: 2, ragged: 0.18, stir: 0.2, shade: (c, t) => { if (t > 0.86) c.lerp(rose, 0.22) } },
      { n: 20, w: 0.06, shape: 'ray', e0: 0.36, e1: 0.15, len: 0.86, from: 0.27, rows: 3, cols: 1, ragged: 0.18, stir: 0.2 }], disc: [0.31, 0.2, '#fbbc14', 44], calyx: { rows: [[-0.22, 0.12], [-0.12, 0.28], [0, 0.32]], n: 10, len: 0.2, w: 0.05, e0: 0.4, e1: 0.2 }, bud: [0.3, 0.3] },
  },
  'Flat Top Aster': {
    stems: 4, stature: 0.95, uneven: 0.16, girth: 0.0044, root: 0.16, splay: 0.34, bow: 0.04, stemColour: '#7a7a52',
    leaves: [{ n: 24, from: 0.05, to: 0.93, taper: 0.45, leaf: { len: 0.115, w: 0.0115, shape: 'lance', pitch: 0.45, droop: 0.6, fold: 0.16, rows: 6 } }],
    head: { type: 'corymb', stalk: '#8f9a62', arms: 22, n: 6, reach: 0.115, cluster: 0.03, lift: 0.32, dome: 0.2, depth: 0.055, girth: 0.0013, tilt: 0.45, closed: 0.06 },
    flower: { r: 0.0135, petals: [{ n: 10, w: 0.18, shape: 'ray', e0: 0.12, e1: -0.1, from: 0.24, rows: 2, cols: 1, ragged: 0.25, stir: 0.3 }], button: [0.3, 0.2, '#e9c04a'], calyx: { rows: [[-0.4, 0.1], [0, 0.26]], sides: 5 }, bud: [0.24, 0.36], fruit: [0.5, 0.5, '#e9dcc0'] },
  },
  "Astrantia 'Buckland'": {
    stems: 6, stature: 0.93, uneven: 0.25, girth: 0.0026, root: 0.12, splay: 0.42, bow: 0.06, stemColour: '#7f7a50',
    basal: { n: 14, crowns: 3, fan: 0.6, leaf: { petiole: 0.17, stand: 0.95, girth: 0.0021, len: 0.095, outline: palm(5, 0.72, { arc: 2.45, back: 0.8, point: 1, teeth: 0.1, steps: 9 }), palmate: true, nerve: 0.13, pitch: 0.25, droop: 0.4, cup: 0.14 } },
    leaves: [{ at: 0.62, n: 1, whorl: 2, leaf: { len: 0.06, outline: palm(3, 0.7, { arc: 1.6, point: 1, teeth: 0.1, steps: 9 }), palmate: true, nerve: 0.13, pitch: 0.3 } }],
    branches: { n: 3, from: 0.62, to: 0.8, len: 0.15, rise: 1.1, size: 0.9 },
    head: { type: 'cyme', n: 2, len: 0.045, rise: 1, tilt: 1, closed: 0.02, stagger: 0.06 },
    flower: { r: 0.0185, petals: [{ n: 16, w: 0.105, shape: 'lance', e0: 0.45, e1: 0.2, from: 0.05, rows: 5, cols: 2, fold: 0.3, shade: (c, t, x) => { c.lerp(white, 0.35); if (t > 0.7 || Math.abs(x) < 0.05) c.lerp(leafy, 0.35) } }],
      // Pincushion of pedicelled florets.
      draw: ({ organ, base, axis, around, r, colour, paint, rng }) => {
        for (let k = 0; k < 26; k++) {
          const q = Math.sqrt((k + 0.4) / 26),
            d = around(k * 2.4)
          const tip = base.clone().addScaledVector(d, 0.5 * q * r).addScaledVector(axis, (0.62 - 0.26 * q * q) * r)
          organ.curve([base, tip], 0.012 * r, 0.014 * r, paint('#e4d6cf'), { sides: 3 })
          organ.ball(tip, axis, 0.062 * r, 0.06 * r, k % 4 ? colour : paint('#a34e6b'), 5, 3)
          if (rng() > 0.3) organ.ball(tip.clone().addScaledVector(axis, 0.13 * r).addScaledVector(d, 0.05 * r), axis, 0.026 * r, 0.03 * r, paint('#d88aa0'), 4, 2)
        }
      }, bud: [0.4, 0.4] },
  },
  "Larkspur 'Frosted Sky'": {
    stems: 5, stature: 0.95, uneven: 0.25, girth: 0.0036, root: 0.16, splay: 0.34, bow: 0.06,
    basal: { n: 8, crowns: 3, fan: 0.4, leaf: { petiole: 0.04, stand: 0.95, ...fern(0.09, { pairs: 4, inner: 4, branch: 0.6, start: 0.1 }) } },
    leaves: [{ n: 11, from: 0.08, to: 0.62, taper: 0.45, leaf: { len: 0.075, pairs: 5, rank: 1, start: 0.1, angle: 0.75, pitch: 0.8, droop: 0.5, girth: 0.0008, leaflet: { len: 0.04, w: 0.0009, shape: 'linear', rows: 2, cols: 1, fold: 0 } } }],
    head: { type: 'raceme', n: 34, from: 0.5, len: 0.024, rise: 0.6, buds: 0.2, taper: 0.35, shrink: 0.55, tilt: 0.12 },
    flower: { r: 0.0195, petals: [
      { n: 5, w: 0.38, shape: 'oval', e0: 0.25, e1: -0.05, from: 0.05, rows: 6, cols: 4, shade: picotee },
      { n: 5, w: 0.33, shape: 'oval', e0: 0.6, e1: 0.25, len: 0.74, shift: 0.5, from: 0.04, rows: 4, cols: 4, shade: picotee }],
    draw: ({ organ, base, axis, r }) => organ.curve([base, base.clone().addScaledVector(axis, -0.6 * r).addScaledVector(up, 0.08 * r), base.clone().addScaledVector(axis, -1.1 * r).addScaledVector(up, 0.24 * r)], 0.09 * r, 0.03 * r, slate, { sides: 5, steps: 4 }), button: [0.1, 0.12, '#e8ecff'], bud: [0.22, 0.42] },
  },
  "Rose Campion 'Alba'": {
    stems: 6, stature: 0.93, uneven: 0.28, girth: 0.0036, root: 0.12, splay: 0.45, bow: 0.06, stemColour: '#d5ddd2',
    basal: { n: 24, crowns: 4, fan: 0.8, leaf: { len: 0.13, w: 0.0195, shape: 'spoon', pitch: 0.65, droop: 0.65, panel: 1, colour: '#a9b8ab', rows: 7, fold: 0.16 } },
    leaves: [{ n: 5, from: 0.12, to: 0.74, whorl: 2, taper: 0.5, leaf: { len: 0.078, w: 0.0115, shape: 'lance', pitch: 0.6, droop: 0.45, panel: 1, colour: '#a9b8ab', fold: 0.18 } }],
    branches: { n: 4, from: 0.55, to: 0.8, len: 0.19, rise: 1.1, pair: true, size: 0.95 },
    head: { type: 'cyme', n: 2, len: 0.05, rise: 1.05, tilt: 0.75, closed: 0.3 },
    flower: campion(0.0195, 0.48, 0.07, { rows: [[-0.1, 0.05], [0.05, 0.16], [0.5, 0.22], [0.8, 0.14]], colour: '#c2cfc0', sides: 10 }),
  },
  "Sedum 'Herbstfreude' (Autumn Joy)": sedum('#86a88c', null, 7),
  "Sedum 'Matrona'": sedum('#94a48f', '#9a5a6c', 6),
  "Strawflower 'Lemon Yellow'": {
    stems: 6, stature: 0.93, uneven: 0.24, girth: 0.0034, root: 0.12, splay: 0.45, bow: 0.07,
    leaves: [{ n: 16, from: 0.05, to: 0.92, taper: 0.4, leaf: { len: 0.088, w: 0.0086, shape: 'lance', pitch: 0.5, droop: 0.6, fold: 0.16, rows: 6 } }],
    branches: { n: 3, from: 0.55, to: 0.82, len: 0.19, rise: 1.08, size: 0.9, leaves: 2 },
    head: { type: 'single', lean: 0.6 },
    // Stiff papery bracts in five tight rows, cupped round the disc.
    flower: { r: 0.0275, petals: [
      { n: 18, w: 0.115, shape: 'tepal', e0: 0.2, e1: 0, from: 0.24, rows: 4, cols: 2, fold: 0.3, ragged: 0.06 },
      { n: 17, w: 0.11, shape: 'tepal', e0: 0.45, e1: 0.3, len: 0.9, shift: 0.5, from: 0.23, rows: 4, cols: 2, fold: 0.3, ragged: 0.06 },
      { n: 15, w: 0.105, shape: 'tepal', e0: 0.75, e1: 0.65, len: 0.76, from: 0.22, rows: 3, cols: 2, fold: 0.3, ragged: 0.06 },
      { n: 13, w: 0.1, shape: 'tepal', e0: 1.05, e1: 1.05, len: 0.56, shift: 0.5, from: 0.21, rows: 3, cols: 2, fold: 0.3, colour: '#ffd93a' },
      { n: 12, w: 0.13, shape: 'tepal', e0: 0, e1: 0.1, len: 0.55, from: 0.1, rows: 3, cols: 2, colour: '#d9c25a' }],
    disc: [0.22, 0.12, '#e9951a', 34], bud: [0.36, 0.34] },
  },
  'Upright Hedge-Parsley': {
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0032, root: 0.12, splay: 0.42, bow: 0.08,
    basal: { n: 5, crowns: 3, fan: 0.5, leaf: { petiole: 0.08, stand: 0.9, girth: 0.0017, len: 0.15, pairs: 3, rank: 2, inner: 2, branch: 0.42, start: 0.15, angle: 1.05, pitch: 0.65, droop: 0.65, leaflet: { len: 0.035, w: 0.0098, shape: 'lance', lobes: 3, depth: 0.55, sweep: 0.7, cols: 1, fold: 0 } } },
    leaves: [{ n: 5, from: 0.15, to: 0.8, taper: 0.55, leaf: { petiole: 0.02, len: 0.125, pairs: 3, rank: 2, inner: 2, branch: 0.42, start: 0.15, angle: 1.05, pitch: 0.55, droop: 0.65, leaflet: { len: 0.034, w: 0.009, shape: 'lance', lobes: 3, depth: 0.55, sweep: 0.7, cols: 1, fold: 0 } } }],
    branches: { n: 5, from: 0.45, to: 0.85, len: 0.2, rise: 1.08, size: 0.9 },
    head: { type: 'double', rays: 9, reach: 0.024, n: 10, cluster: 0.0092, open: 0.9, flat: 0.8, girth: 0.0008, bracts: { n: 5, r: 0.011, w: 0.06, e0: 0.8, e1: 0.6 } },
    flower: floret(0.0065, '#ecd9d0'),
  },
  'European Hepatica': {
    stems: 8, stature: 0.93, uneven: 0.35, girth: 0.00085, fine: 0.9, root: 0.12, splay: 0.5, bow: 0.18, stemColour: '#96705c',
    basal: { n: 9, fan: 0.6, leaf: { petiole: 0.05, stand: 0.85, arch: 0.3, girth: 0.001, stalkColour: '#96705c', len: 0.041, outline: 'hepatica', width: 1.02, pitch: 0.4, droop: 0.4, cup: 0.12, rings: 4, roll: 0.35 } },
    head: { type: 'single', lean: 0.5 },
    flower: { r: 0.0135, petals: [{ n: 7, w: 0.27, shape: 'oval', e0: 0.35, e1: 0.02, from: 0.05, rows: 5, ragged: 0.12 }], calyx: { n: 3, len: 0.55, w: 0.2, e0: 0.2, e1: 0, colour: '#6e7a48' },
      stamens: { n: 20, len: 0.3, spread: 0.32, colour: '#f4efff', anther: '#fbf7ec', fat: 0.045 }, pistil: [0.09, 0.16, '#a9bd55'] },
  },
  'Wood Sorrel': {
    girdle: 1.15,
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0006, fine: 0.9, root: 0.4, splay: 0.45, bow: 0.18, stemColour: '#b98a78',
    // Three inverted hearts folded along the midrib.
    basal: { n: 13, crowns: 6, fan: 0.6, leaf: { petiole: 0.052, stand: 1, girth: 0.0006, stalkColour: '#b98a78', len: 0.0005, ternate: true, angle: 2.09, pitch: 0.1, droop: 0.1,
      leaflet: { len: 0.0175, w: 0.0108, shape: 'heart', notch: 0.32, rows: 6, cols: 6, fold: 0.3, droop: 0.55 } } },
    head: { type: 'single', lean: 0.55, zoom: 1.5 },
    flower: { r: 0.0118, petals: [{ n: 5, w: 0.38, shape: 'obovate', e0: 0.75, e1: 0.15, from: 0.04, rows: 6, cols: 8, fold: 0.05, shade: (c, t, x) => { if (t < 0.16) c.lerp(gold, 0.6); else if (t < 0.88 && Math.abs(Math.sin(2 * Math.PI * x + Math.PI / 2)) > 0.9) c.lerp(violetInk, 0.42) } }],
      calyx: { n: 5, len: 0.35, w: 0.09, e0: 0.9, e1: 0.8 }, stamens: { n: 10, len: 0.3, spread: 0.12, colour: '#fffbe8', anther: '#f0dc9a', fat: 0.04 }, bud: [0.2, 0.42] },
  },
  'European Wild Ginger': {
    stems: 4, stature: 0.2, uneven: 0.2, girth: 0.0011, root: 0.38, splay: 0.62, bow: 0.05, stemColour: '#8d6a4e',
    // Glossy kidney leaves with a pale net of veins over nodding three-lobed bells.
    basal: { n: 16, crowns: 5, fan: 0.9, leaf: { petiole: 0.055, uneven: 0.8, stand: 0.95, scatter: 0.6, girth: 0.0009, stalkColour: '#8f7d55', len: 0.05, outline: 'kidney', width: 1.05, pitch: -0.12, droop: 0.4, cup: -0.1, rings: 7, roll: 0.3, stir: 0.35,
      shade: (c, t, x, y) => { c.multiplyScalar(1.25); const a = Math.atan2(x, y); if (Math.abs(Math.sin(3.2 * a)) < 0.2 * (1.15 - t) + 0.04) c.lerp(cream, 0.34) } } },
    head: { type: 'single', lean: 1.3, zoom: 2 },
    flower: { r: 0.0105, draw: gingerBell, bud: [0.5, 0.5, '#8a5a48'] },
  },
  Hollowroot: {
    girdle: 1.2,
    stems: 4, stature: 0.93, uneven: 0.25, girth: 0.0011, fine: 0.7, root: 0.18, splay: 0.42, bow: 0.22, stemColour: '#8fa565',
    leaves: [0.34, 0.46].map((at, k) => ({ at, n: 2 - k, leaf: { petiole: 0.036 - 0.012 * k, stand: 0.85, scatter: 0.7, girth: 0.0008, len: 0.02, ternate: true, angle: 1.2, pitch: 0.5, droop: 0.7, rank: 2, branch: 1.05, inner: 2,
      leaflet: { len: 0.026 - 0.003 * k, outline: cutWedge, width: 1.05, rings: 1, cup: 0.16, droop: 0.5, stir: 0.6 } } })),
    head: { type: 'raceme', n: 13, from: 0.58, len: 0.0095, rise: 0.65, tilt: -0.32, buds: 0.15, taper: 0.3, bract: { len: 0.011, w: 0.0032, shape: 'oval', pitch: 0.4, rows: 3 } },
    flower: { r: 0.0155, draw: corydalis, bud: [0.2, 0.55], fruit: [0.14, 0.9] },
  },
  'Meadow Saffron': {
    // Naked flowers: the pale stalk is the lower part of the corolla tube.
    stems: 6, stature: 0.72, uneven: 0.35, girth: 0.0024, fine: 1.25, root: 0.3, splay: 0.4, bow: 0.16, sides: 8, stemColour: '#f0e8f2',
    head: { type: 'heads', draw: ({ point, axis, a, size, inBud, show, flower, f, rng }) => {
      const top = point(1)
      const mouth = flower(top, axis, a, size, f, !inBud && !(Math.sin(a * 7) > 0.86))
      show(mouth, 0.05, axis)
      return rng
    } },
    flower: { r: 0.05, tube: [[-0.02, 0.055], [0.12, 0.1]], tubeShade: (c, t) => c.lerp(white, 0.75 - 0.35 * t),
      petals: [{ n: 3, w: 0.2, shape: 'oval', e0: 1.3, e1: 0.75, from: 0.085, rows: 8, cols: 4, fold: 0.22, shade: saffron }, { n: 3, w: 0.18, shape: 'oval', e0: 1.38, e1: 0.95, len: 0.93, shift: 0.5, from: 0.075, rows: 8, cols: 4, fold: 0.22, shade: saffron }],
      stamens: { n: 6, len: 0.45, spread: 0.16, ring: true, colour: '#f7e9c0', anther: '#f5a81c', fat: 0.028, long: 3.6 }, bud: [0.13, 0.42] },
  },
  'European Goldenrod': {
    stems: 5, stature: 0.95, uneven: 0.25, girth: 0.0027, root: 0.14, splay: 0.36, bow: 0.06, stemColour: '#7e6a48',
    basal: { n: 8, crowns: 4, leaf: { petiole: 0.03, len: 0.085, w: 0.0165, shape: 'oval', teeth: 0.08, rows: 8, pitch: 0.6, droop: 0.6 } },
    leaves: [{ n: 9, from: 0.1, to: 0.74, taper: 0.55, leaf: { len: 0.075, w: 0.0115, shape: 'lance', teeth: 0.06, rows: 7, pitch: 0.55, droop: 0.5 } }],
    head: { type: 'panicle', arms: 14, from: 0.55, reach: 0.052, n: 5, rise: 1.02, len: 0.0085, taper: 0.55, bare: 0.25, closed: 0.08, lift: 0.7, zoom: 4 },
    flower: { r: 0.0088, petals: [{ n: 8, w: 0.16, shape: 'ray', e0: 0.2, e1: -0.05, from: 0.24, rows: 2, cols: 1, ragged: 0.2 }], button: [0.28, 0.22, '#f5b414'], calyx: { rows: [[-0.6, 0.1], [-0.4, 0.27], [0, 0.27]], sides: 6 }, bud: [0.27, 0.42], fruit: [0.5, 0.6, '#d8c49c'] },
  },
  'Red Clover': {
    stems: 7, stature: 0.86, uneven: 0.35, girth: 0.0017, root: 0.12, splay: 0.6, bow: 0.14, stemColour: '#8f9a62',
    basal: { n: 7, crowns: 3, leaf: { petiole: 0.075, stand: 0.9, girth: 0.0009, len: 0.002, ternate: true, angle: 1.4, pitch: 0.3, leaflet: cloverLeaf(0.028) } },
    leaves: [{ n: 4, from: 0.2, to: 0.78, taper: 0.2, leaf: { petiole: 0.034, stand: 0.75, girth: 0.0009, len: 0.002, ternate: true, angle: 1.4, pitch: 0.3, leaflet: cloverLeaf(0.028) } },
      { at: 0.975, n: 1, whorl: 2, leaf: { petiole: 0.005, girth: 0.0009, len: 0.002, ternate: true, angle: 1.4, pitch: 0.3, leaflet: cloverLeaf(0.023) } }],
    head: { type: 'umbel', n: 78, even: true, reach: 0.0052, low: -0.45, pack: 0.95, loose: 0.1, hub: 0.0046, rays: false, up: 0.45, closed: 0.02, zoom: 2.6 },
    flower: { r: 0.0098, draw: cloverFloret, bud: [0.12, 0.42], fruit: [0.16, 0.6, '#8a6a48'] },
  },
  "Hare's-Foot Clover": {
    stems: 6, stature: 0.9, uneven: 0.35, girth: 0.0013, fine: 0.6, root: 0.12, splay: 0.5, bow: 0.12, stemColour: '#a3a578',
    leaves: [{ n: 6, from: 0.1, to: 0.88, taper: 0.3, leaf: { petiole: 0.008, girth: 0.0006, len: 0.001, ternate: true, angle: 0.8, pitch: 0.6, leaflet: { len: 0.0165, w: 0.0025, shape: 'strap', rows: 4, droop: 0.25, fold: 0.2 } } }],
    branches: { n: 4, from: 0.3, to: 0.82, len: 0.075, rise: 1, size: 0.85, leaves: 2 },
    head: { type: 'heads', draw: hareTail },
    flower: { r: 0.006 },
  },
  'Common Sorrel': {
    stems: 4, stature: 0.95, uneven: 0.22, girth: 0.0032, fine: 0.4, root: 0.14, splay: 0.36, bow: 0.06, stemColour: '#96684a',
    basal: { n: 13, crowns: 4, fan: 0.5, leaf: { petiole: 0.11, stand: 1, girth: 0.0019, len: 0.105, outline: 'sorrel', width: 1.05, pitch: 0.7, droop: 0.5, cup: 0.3, rings: 3 } },
    leaves: [{ n: 4, from: 0.14, to: 0.58, taper: 0.55, leaf: { petiole: 0.02, len: 0.085, outline: 'sorrel', width: 0.85, pitch: 0.85, droop: 0.45, cup: 0.3 } }],
    head: { type: 'panicle', arms: 13, from: 0.62, reach: 0.115, n: 14, rise: 1.12, len: 0.0058, taper: 0.55, bare: 0.06, closed: 0.1, lift: 0.1, girth: 0.0009, zoom: 7 },
    flower: dockFruit(0.0058),
  },
  'Herb Robert': {
    stems: 7, stature: 0.9, uneven: 0.4, girth: 0.0016, fine: 0.6, root: 0.12, splay: 0.6, bow: 0.16, stemColour: '#a8453c',
    basal: { n: 7, crowns: 3, fan: 0.5, leaf: { petiole: 0.062, stand: 0.85, girth: 0.0011, stalkColour: '#a8453c', ...robertLeaf(0.034) } },
    leaves: [{ n: 4, from: 0.22, to: 0.84, whorl: 2, taper: 0.35, leaf: { petiole: 0.026, stand: 0.65, girth: 0.0009, stalkColour: '#a8453c', ...robertLeaf(0.029) } }],
    branches: { n: 2, from: 0.5, to: 0.72, len: 0.085, rise: 0.95, size: 0.9, leaves: 1 },
    head: { type: 'cyme', n: 2, len: 0.03, rise: 0.95, tilt: 0.85, stagger: 0.05, closed: 0.2 },
    flower: { r: 0.0098, calyx: { rows: [[-0.55, 0.1], [-0.35, 0.2], [-0.05, 0.14]], colour: '#a5564c', sides: 6 }, petals: [{ n: 5, w: 0.3, shape: 'obovate', e0: 0.18, e1: -0.02, from: 0.08, rows: 5, cols: 4, shade: (c, t, x) => { if (Math.abs(Math.abs(x) - 0.5) < 0.05 && t < 0.8) c.lerp(blush, 0.5) } }],
      stamens: { n: 6, len: 0.24, spread: 0.1, colour: '#f3b8d2', anther: '#e08a3c', fat: 0.05 }, bud: [0.2, 0.42], fruit: [0.14, 1] },
  },
  'Meadow Saxifrage': {
    stems: 5, stature: 0.93, uneven: 0.25, girth: 0.0018, root: 0.12, splay: 0.3, bow: 0.06, stemColour: '#8d8f5c',
    basal: { n: 18, crowns: 3, fan: 0.5, leaf: { petiole: 0.024, stand: 0.7, girth: 0.0011, len: 0.021, outline: 'kidney', width: 1, teeth: 0.13, pitch: 0.3, droop: 0.35, cup: 0.18 } },
    leaves: [{ n: 3, from: 0.2, to: 0.62, taper: 0.5, leaf: { petiole: 0.005, len: 0.016, outline: palm(3, 0.4, { arc: 1.5, steps: 6 }), palmate: true, pitch: 0.4 } }],
    head: { type: 'cyme', n: 7, len: 0.034, rise: 1, tilt: 0.95, stagger: 0.045, closed: 0.14 },
    flower: { r: 0.0142, calyx: { rows: [[-0.3, 0.06], [-0.1, 0.18], [0.1, 0.2]], n: 5, len: 0.26, w: 0.09, e0: 0.9, e1: 0.7 }, petals: [{ n: 5, w: 0.31, shape: 'obovate', e0: 0.62, e1: 0.12, from: 0.06, rows: 6, cols: 4, shade: (c, t) => { if (t < 0.3) c.lerp(lemon, 0.5) } }],
      stamens: { n: 10, len: 0.36, spread: 0.24, ring: true, colour: '#f4f4da', anther: '#e8c23c', fat: 0.042 }, pistil: [0.09, 0.2, '#b9c46a'], bud: [0.24, 0.36] },
  },
  'California Poppy': {
    stems: 9, stature: 0.9, uneven: 0.35, girth: 0.0021, fine: 0.7, root: 0.14, splay: 0.6, bow: 0.14, stemColour: '#7f9d80',
    basal: { n: 13, crowns: 3, fan: 0.7, leaf: { petiole: 0.06, stand: 0.95, girth: 0.0013, ...fern(0.09, { pairs: 3, inner: 4, branch: 0.6, start: 0.1 }) } },
    leaves: [{ n: 4, from: 0.15, to: 0.6, taper: 0.4, leaf: { petiole: 0.025, stand: 0.9, ...fern(0.075, { pairs: 3, inner: 3, branch: 0.6, start: 0.1 }) } }],
    head: { type: 'single', lean: 0.55 },
    // The pink rim below the petals stays when they fall.
    flower: { r: 0.033, calyx: { rows: [[-0.22, 0.05], [-0.05, 0.12], [0, 0.22]], sides: 9 }, petals: [{ n: 2, w: 0.66, shape: 'wedge', e0: 1, e1: 0.4, from: 0.04, rows: 8, cols: 6, fold: 0.18, ripple: 0.04, shade: eye('#ff6d00', 0.18, 0.3) }, { n: 2, w: 0.6, shape: 'wedge', e0: 1.15, e1: 0.6, len: 0.94, shift: 0.5, from: 0.03, rows: 8, cols: 6, fold: 0.18, ripple: 0.04, shade: eye('#ff6d00', 0.18, 0.3) }],
      stamens: { n: 16, len: 0.36, spread: 0.2, colour: '#ffc21c', anther: '#ffb01c', fat: 0.026, long: 3.4 }, bud: [0.12, 0.6, '#8fae8a'], fruit: [0.07, 1.1] },
  },
  'Marsh Marigold': {
    stems: 6, stature: 0.9, uneven: 0.4, girth: 0.0036, root: 0.14, splay: 0.62, curl: 1, bow: 0.12,
    basal: { n: 14, crowns: 4, fan: 0.6, leaf: { petiole: 0.11, stand: 0.9, girth: 0.0028, len: 0.082, outline: 'kidney', width: 1.08, teeth: 0.04, pitch: 0.4, droop: 0.35, cup: 0.4, roll: 0.4 } },
    leaves: [{ n: 3, from: 0.45, to: 0.86, taper: 0.45, leaf: { petiole: 0.015, len: 0.06, outline: 'kidney', width: 1.08, teeth: 0.05, pitch: 0.35, droop: 0.35, cup: 0.35 } }],
    head: { type: 'cyme', n: 3, len: 0.045, rise: 0.95, tilt: 0.95, stagger: 0.05, closed: 0.12 },
    flower: { r: 0.0205, petals: [{ n: 5, w: 0.42, shape: 'round', e0: 0.6, e1: 0.15, from: 0.04, rows: 6, cols: 4 }], stamens: { n: 28, len: 0.28, spread: 0.32, colour: '#ffd52e', anther: '#ffc50c', fat: 0.045 }, pistil: [0.09, 0.2, '#a9b83a'], bud: [0.3, 0.3], fruit: [0.35, 0.3] },
  },
  'Meadow Buttercup': {
    stems: 7, stature: 0.92, uneven: 0.35, girth: 0.0019, fine: 0.5, root: 0.12, splay: 0.6, bow: 0.12,
    basal: { n: 13, crowns: 3, fan: 0.6, leaf: { petiole: 0.13, stand: 0.95, girth: 0.0014, len: 0.058, outline: palm(5, 0.8, { arc: 2.5, point: 0.9, back: 0.8, teeth: 0.18, steps: 8 }), palmate: true, nerve: 0.1, pitch: 0.3, droop: 0.4, roll: 0.4 } },
    leaves: [{ n: 2, from: 0.3, to: 0.6, taper: 0.6, leaf: { petiole: 0.015, len: 0.042, outline: palm(3, 0.86, { arc: 1.7, point: 0.8, back: 0.85, teeth: 0.1, steps: 8 }), palmate: true, pitch: 0.5 } }],
    branches: { n: 3, from: 0.5, to: 0.8, len: 0.13, rise: 1.08, size: 0.95 },
    head: { type: 'cyme', n: 2, len: 0.035, rise: 1.05, tilt: 1, stagger: 0.06, closed: 0.35 },
    flower: { r: 0.0118, petals: [{ n: 5, w: 0.44, shape: 'obovate', e0: 0.75, e1: 0.25, from: 0.06, rows: 5, cols: 4 }], stamens: { n: 18, len: 0.36, spread: 0.36, colour: '#ffe14a', anther: '#f5c81c', fat: 0.05 }, pistil: [0.13, 0.26, '#b6c23c'], calyx: { n: 5, len: 0.45, w: 0.14, e0: 0.4, e1: 0.4 }, bud: [0.3, 0.3], fruit: [0.3, 0.32] },
  },
  'Greater Stitchwort': {
    stems: 11, stature: 0.9, uneven: 0.35, girth: 0.0013, fine: 0.7, root: 0.16, splay: 0.6, bow: 0.18,
    leaves: [{ n: 8, from: 0.08, to: 0.8, whorl: 2, taper: 0.35, leaf: { len: 0.056, w: 0.0036, shape: 'lance', pitch: 0.45, droop: 0.5, fold: 0.22, rows: 5 } }],
    head: { type: 'cyme', n: 4, len: 0.052, rise: 0.95, tilt: 0.8, stagger: 0.06, closed: 0.22 },
    flower: { r: 0.0128, petals: [{ n: 5, w: 0.37, shape: 'heart', e0: 0.3, e1: 0.02, notch: 0.5, from: 0.05, rows: 6, cols: 6, fold: 0.05 }], calyx: { n: 5, len: 0.52, w: 0.11, e0: 0.15, e1: 0 }, stamens: { n: 10, len: 0.32, spread: 0.3, ring: true, colour: '#fbfbe8', anther: '#f5c542', fat: 0.045 }, pistil: [0.08, 0.16, '#b7cf6a'], bud: [0.22, 0.4] },
  },
  'Meadow Cranesbill': {
    stems: 5, stature: 0.92, uneven: 0.3, girth: 0.0034, root: 0.14, splay: 0.5, bow: 0.1,
    basal: { n: 12, crowns: 3, fan: 0.6, leaf: { petiole: 0.18, stand: 0.95, girth: 0.0022, len: 0.09, outline: palm(7, 0.8, { arc: 2.75, point: 0.9, back: 0.82, teeth: 0.18, steps: 8 }), palmate: true, nerve: 0.1, pitch: 0.3, droop: 0.4, roll: 0.4 } },
    leaves: [{ n: 2, from: 0.4, to: 0.68, whorl: 2, taper: 0.8, leaf: { petiole: 0.035, stand: 0.7, len: 0.07, outline: palm(5, 0.8, { arc: 2.4, point: 0.9, back: 0.8, teeth: 0.18, steps: 8 }), palmate: true, nerve: 0.1, pitch: 0.35 } }],
    branches: { n: 2, from: 0.58, to: 0.75, len: 0.15, rise: 1.08, pair: true, size: 0.95 },
    head: { type: 'cyme', n: 4, len: 0.042, rise: 0.9, tilt: 0.75, stagger: 0.04, closed: 0.18 },
    flower: { r: 0.0205, petals: [{ n: 5, w: 0.46, shape: 'round', e0: 0.45, e1: 0.05, from: 0.03, rows: 6, cols: 8, fold: 0.05, shade: pencil('#e6dcff', 0.4) }], stamens: { n: 10, len: 0.3, spread: 0.14, colour: '#d9b8e6', anther: '#4a3a5c', fat: 0.04 }, pistil: [0.05, 0.38, '#b0587f'], calyx: { n: 5, len: 0.42, w: 0.12, e0: 0.4, e1: 0.2 }, bud: [0.22, 0.34], fruit: [0.13, 0.9] },
  },
}
export const cutoutReach = (species) => wildPlans[species]?.girdle ?? 1
