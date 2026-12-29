// Height fields of the finishes, worked like the real ones: throw, press, prick, drag. Metres. No textures, no DOM, so a worker can run it.
export const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x))
const mix = (a, b, t) => a + (b - a) * t, smooth = (a, b, x) => { const t = clamp((x - a) / (b - a)); return t * t * (3 - 2 * t) }
export function random(seed) {
  let a = seed >>> 0
  const r = () => { a = a + 0x6d2b79f5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 }
  r.range = (lo, hi) => lo + (hi - lo) * r()
  r.bell = () => (r() + r() + r()) / 1.5 - 1
  return r
}

/** A repeating field of n x n cells that covers w x h metres. */
class Field {
  constructor(n, w, h, seed) {
    this.n = n; this.w = w; this.h = h; this.r = random(seed)
    this.z = new Float32Array(n * n); this.tone = new Float32Array(n * n).fill(1)
  }
  /** Adds smooth noise with cx x cy cells per tile, values from -gain to gain. */
  noise(cx, cy, gain, to = this.z) {
    const { n } = this, g = Float32Array.from({ length: cx * cy }, () => (this.r() * 2 - 1) * gain), ix = new Int32Array(n), jx = new Int32Array(n), fx = new Float32Array(n)
    for (let i = 0; i < n; i++) { const u = i * cx / n, a = Math.floor(u), f = u - a; ix[i] = a % cx; jx[i] = (a + 1) % cx; fx[i] = f * f * (3 - 2 * f) }
    for (let j = 0; j < n; j++) {
      const v = j * cy / n, b = Math.floor(v), f = v - b, t = f * f * (3 - 2 * f), p = b % cy * cx, q = (b + 1) % cy * cx
      for (let i = 0, k = j * n; i < n; i++, k++) { const a = g[p + ix[i]], c = g[q + ix[i]]; to[k] += mix(a + (g[p + jx[i]] - a) * fx[i], c + (g[q + jx[i]] - c) * fx[i], t) }
    }
    return this
  }
  fbm(cells, octaves, gain, to, fall = .5) { for (let o = 0; o < octaves; o++) this.noise(cells << o, Math.max(1, Math.round((cells << o) * this.h / this.w)), gain * fall ** o, to); return this }
  sand(gain, tone = .05) { for (let k = 0; k < this.z.length; k++) { const a = this.r() - .5; this.z[k] += a * gain; this.tone[k] += (this.r() - .5) * tone } return this }
  at(x, y) { const { n } = this, i = Math.floor(x / this.w * n), j = Math.floor(y / this.h * n); return ((j % n + n) % n) * n + (i % n + n) % n }
  /** Runs fn(u, v, index) inside a turned box of half sizes a x b around x, y; u and v go from -1 to 1. */
  stamp(x, y, a, b, turn, fn) {
    const { n } = this, px = this.w / n, py = this.h / n, c = Math.cos(turn), s = Math.sin(turn), ex = Math.abs(a * c) + Math.abs(b * s), ey = Math.abs(a * s) + Math.abs(b * c)
    for (let j = Math.floor((y - ey) / py); j <= (y + ey) / py; j++) for (let i = Math.floor((x - ex) / px); i <= (x + ex) / px; i++) {
      const dx = (i + .5) * px - x, dy = (j + .5) * py - y, u = (dx * c + dy * s) / a, v = (dy * c - dx * s) / b
      if (u > -1 && u < 1 && v > -1 && v < 1) fn(u, v, ((j % n + n) % n) * n + (i % n + n) % n)
    }
  }
  /** `perSquare` places on the tile, spread evenly by a jittered grid. */
  scatter(perSquare, fn, loose = 1) {
    const { r } = this, cx = Math.max(1, Math.round(this.w * Math.sqrt(perSquare))), cy = Math.max(1, Math.round(perSquare * this.w * this.h / cx)), order = Array.from({ length: cx * cy }, (_, i) => i)
    for (let i = order.length - 1; i > 0; i--) { const j = Math.floor(r() * (i + 1)); [order[i], order[j]] = [order[j], order[i]] }
    for (const k of order) fn((k % cx + .5 + (r() - .5) * loose) * this.w / cx, (Math.floor(k / cx) + .5 + (r() - .5) * loose) * this.h / cy, k)
  }
  /** A blob of mortar that lands on what is there already. */
  drop(x, y, a, b, turn, high, sit = .6, tone = 0) {
    const { z } = this, base = z[this.at(x, y)] * sit, s = this.r() * 7, k = this.r.range(.08, .2)
    this.stamp(x, y, a, b, turn, (u, v, i) => { const q = (u * u + v * v) * (1 + k * Math.sin(3 * Math.atan2(v, u) + s)); if (q < 1) { const t = base + high * Math.sqrt(1 - q) - high * .15; if (t > z[i]) { z[i] = t; this.tone[i] += tone } } })
  }
}

const rough = (f, gain, cells = 90) => f.noise(cells, cells, gain).noise(cells * 2, cells * 2, gain * .7)
/** A trowel pressed flat: it takes the high spots down to a plane and leaves the hollows as they were. */
function press(f, x, y, a, b, turn, { lift = 0, tilt = 0, ridge = 0, drag = 0, hard = 1, bend = 0, soft = .3 } = {}) {
  const { z, r } = f, wave = r() * 9, lines = Float32Array.from({ length: 40 }, () => r() - .5)
  let mean = 0, count = 0
  f.stamp(x, y, a * .8, b * .8, turn, (u, v, i) => { mean += z[i]; count++ })
  mean = mean / (count || 1) + lift
  f.stamp(x, y, a, b, turn, (u, v0, i) => {
    const v = clamp(v0 * (1 + Math.abs(bend)) - bend * u * u, -1, 1), e = 1 - (Math.abs(u) ** 3.2 + Math.abs(v) ** 5) * (1 + .22 * Math.sin(u * 5 + wave) * Math.sin(v * 3 + wave * 2)); if (e <= 0) return
    const m = smooth(0, soft, e) * hard, q = (v + 1) * 19.5, l = Math.floor(q), line = lines[l] + ((lines[l + 1] ?? 0) - lines[l]) * (q - l)
    const plane = mean + tilt * v + line * drag + ridge * Math.exp(-(((Math.abs(v) - .9) / .07) ** 2)) * (.5 + .5 * Math.sign(v)) * (.6 + .4 * u)
    z[i] = drag || ridge ? mix(z[i], plane, m) : mix(z[i], Math.min(z[i], plane), m)
  })
}

const work = {
  smooth(f) { f.fbm(3, 3, .0011); f.scatter(34, (x, y) => press(f, x, y, f.r.range(.1, .2), .045, f.r() * 3.1, { ridge: .00022, drag: .00012, hard: .5, bend: .2 })); f.sand(.00022).fbm(5, 4, .035, f.tone) },
  trowelSmoothed(f) {
    f.fbm(5, 2, .0028); rough(f, .0016); f.sand(.0007)
    f.scatter(75, (x, y) => press(f, x, y, f.r.range(.07, .14), f.r.range(.035, .055), f.r.bell() * 1.1, { lift: -.0009, tilt: f.r.bell() * .0012 }))
    f.scatter(30, (x, y) => press(f, x, y, f.r.range(.08, .13), .045, f.r.bell(), { ridge: .0009, drag: .0002, tilt: f.r.bell() * .0008, hard: .75 })); f.sand(.00025).fbm(5, 4, .05, f.tone)
  },
  trowelDrawn(f) {
    // Thrown in one uneven coat, rubbed in long strokes and slurried with a wet brush: soft swells, sandy skin, here and there the torn rim of a throw.
    const { z, n, r } = f, swell = new Float32Array(n * n), skin = new Float32Array(n * n), torn = new Float32Array(n * n); f.noise(38, 38, 1, torn).noise(90, 90, .7, torn); f.fbm(4, 3, .0042, swell); f.noise(150, 150, .0005, skin).noise(300, 300, .0006, skin)
    f.scatter(46, (x, y) => { const a = r.range(.09, .19), b = a * r.range(.5, .85), high = r.range(.0012, .0036), turn = r.range(.2, 1.4), s = r() * 7, sharp = r() < .26 ? r.range(.03, .07) : r.range(.25, .6)
      f.stamp(x, y, a, b, turn, (u, v, k) => { const d = Math.sqrt(u * u + v * v) * (1 + .13 * Math.sin(3 * Math.atan2(v, u) + s)) + torn[k] * .035, side = clamp(.5 - u * .7 - v * .5), e = smooth(1, 1 - mix(.55, sharp, side), d); swell[k] = mix(swell[k], swell[k] * .55 + high, e) }) }, 1.2)
    for (let k = 0; k < n * n; k++) z[k] = swell[k] + skin[k]
    f.scatter(5200, (x, y) => { const a = r.range(.0009, .0021) + r() ** 9 * .003; f.stamp(x, y, a, a * r.range(.7, 1), r() * 3, (u, v, k) => { const d = u * u + v * v; if (d < 1) z[k] += a * .5 * (1 - d) }) })
    f.scatter(1500, (x, y) => { const a = r.range(.001, .0032); f.stamp(x, y, a * r.range(1, 2.4), a, r() * 3, (u, v, k) => { const d = u * u + v * v; if (d < 1) z[k] -= a * .45 * (1 - d) }) })
    f.sand(.0006).fbm(5, 4, .05, f.tone)
  },
  trowelThrown(f) {
    // Every throw lands as a flat tongue with a lip of lumps and a sandy skin. They overlap until no ground is left.
    const { z, r } = f; f.fbm(5, 2, .0022); rough(f, .0012, 60)
    f.scatter(120, (x, y) => { const turn = r.range(.35, 1.35), c = Math.cos(turn), s = Math.sin(turn), big = r.range(.75, 1.25), a = .085 * big, b = .055 * big, high = r.range(.003, .0062), base = z[f.at(x, y)] * .45, wave = r() * 9
      f.stamp(x, y, a, b, turn, (u, v, k) => { const q = Math.hypot(u, v) * (1 + .13 * Math.sin(3 * Math.atan2(v, u) + wave) + .07 * Math.sin(7 * Math.atan2(v, u) + wave * 2)), h = base + high * (.55 + .6 * smooth(-.9, .85, u)) * smooth(1, .78, q); if (q < 1) z[k] = Math.max(z[k] * .9, h) })
      for (let i = 0; i < 15; i++) { const e = r.bell() * 1.9, m = r.range(.62, .98), p = Math.cos(e) * a * m, q = Math.sin(e) * b * m, l = r.range(.003, .012) * big; f.drop(x + p * c - q * s, y + p * s + q * c, l * r.range(1, 1.8), l, turn + 1.57 + r.bell() * .7, l * r.range(.2, .38), .82) } })
    f.scatter(9000, (x, y) => { const a = r.range(.001, .0036); f.drop(x, y, a * r.range(1, 1.5), a, r() * 3, a * .6, 1) })
    f.noise(110, 110, .0008).noise(330, 330, .0007).sand(.0009).fbm(5, 4, .05, f.tone)
  },
  sprayed(f) { f.fbm(4, 3, .0008); f.scatter(42000, (x, y) => { const a = f.r.range(.0014, .0042) * f.r.range(.6, 1); f.drop(x, y, a * f.r.range(1, 1.4), a, f.r() * 3, a * .85, .72) }, 1.8); f.sand(.0003).fbm(5, 4, .04, f.tone) },
  crankSprayed(f) { f.fbm(5, 3, .0007); for (let k = 0; k < 3; k++) f.scatter(38000, (x, y) => { const a = f.r.range(.0009, .0021); f.drop(x, y, a, a * f.r.range(1, 1.5), .15, a * 1.25, .85) }, 1.7); f.sand(.00025).fbm(5, 4, .04, f.tone) },
  trickled(f) {
    // Fine gravel and coarse sand thrown with little lime: grains of mixed size sit close and proud, with dark gaps, and keep their own grey.
    f.fbm(4, 3, .0014); rough(f, .0008)
    f.scatter(11500, (x, y) => { if (f.r() < .1) return; const a = f.r.range(.0024, .0052) + f.r() ** 5 * .0028; f.drop(x, y, a * f.r.range(1, 1.45), a, f.r() * 3, a * 1.1, .45, (f.r() - .5) * .2) }, 1.3); f.noise(260, 260, .0003).sand(.0005).fbm(5, 4, .04, f.tone)
  },
  nested(f) {
    // Blobs of mortar rubbed together: their tops join to flat islands with ragged rims, the hollows between keep the raw throw like nests.
    const { z, n } = f, way = new Float32Array(n * n), top = new Float32Array(n * n); f.fbm(13, 2, .9, way).fbm(40, 4, .75, way); f.fbm(4, 3, .0009, top)
    f.scatter(5200, (x, y) => { const a = f.r.range(.001, .0052); f.drop(x, y, a * f.r.range(1, 2.2), a, f.r() * 3, a * .5, .9) }); f.noise(150, 150, .0009).noise(330, 330, .0007).sand(.0016)
    for (let k = 0; k < n * n; k++) { const t = smooth(-.42, -.22, way[k]), lip = Math.exp(-(((way[k] + .2) / .08) ** 2)) * .0005; z[k] = mix(z[k] - .0008 + .0022 * smooth(-1.1, -.3, way[k]), .0062 + top[k] + lip, t); f.tone[k] += .03 * t }
    f.scatter(2600, (x, y) => { const a = f.r.range(.0007, .0024); f.stamp(x, y, a * f.r.range(1, 2), a, f.r() * 3, (u, v, k) => { const d = u * u + v * v; if (d < 1) z[k] -= a * .6 * (1 - d) }) })
    f.sand(.0003).fbm(5, 4, .04, f.tone)
  },
  rodBeaten(f) {
    // A coarse broom of birch and hazel twigs struck flat into the wet coat, blow over blow: short lying gashes, steep on one side, with torn lips of mortar pushed up on the other.
    const { z, n, r } = f, torn = new Float32Array(n * n); f.noise(110, 110, .8, torn).noise(230, 230, .8, torn); f.fbm(5, 3, .003); rough(f, .0013, 60)
    f.scatter(900, (x, y) => { const turn = r() < .12 ? r.range(.8, 2) : .18 + r.bell() * .7, c = Math.cos(turn), s = Math.sin(turn), force = r.range(.6, 1.3)
      for (let i = 0; i < 4; i++) { const t = turn + r.bell() * .6, o = r.bell() * .03, slide = r.bell() * .03, l = r.range(.008, .03), wide = r.range(.0016, .0036) + r() ** 4 * .004, deep = r.range(.0014, .004) * force, bend = r.bell() * .008, b = wide * 3 + Math.abs(bend)
        f.stamp(x - o * s + slide * c, y + o * c + slide * s, l, b, t, (u, v, k) => { const d = (v * b - bend * (u * u - .4)) / wide + torn[k] * .95, e = smooth(1, .55, Math.abs(u) + torn[k] * .3); if (e > 0) z[k] += e * deep * (.75 * Math.exp(-((d - 1.5) ** 2) * 2) * (1 + torn[k] * .8) - smooth(-1.1, -.6, d) * smooth(1.1, -.4, d)) }) } })
    for (let k = 0; k < n * n; k++) z[k] += .0009 * torn[k]
    f.sand(.0008).fbm(5, 4, .05, f.tone)
  },
  broomThrown(f) {
    // Mortar flicked off a broom: showers of drops of very different size, the ground stays visible between them.
    f.fbm(5, 3, .0013); rough(f, .0008, 70)
    f.scatter(210, (x, y) => { const turn = f.r.range(-.3, 1.1), c = Math.cos(turn), s = Math.sin(turn), many = 14 + f.r() * 40; for (let i = 0; i < many; i++) { const p = f.r.bell() * .11, q = f.r.bell() * .075, a = f.r.range(.0011, .0028) + f.r() ** 6 * .0075; f.drop(x + p * c - q * s, y + p * s + q * c, a * f.r.range(1, 2), a, turn + f.r.bell() * .4, a * f.r.range(.4, .75), .85) } })
    f.noise(300, 300, .0004).sand(.0007).fbm(5, 4, .045, f.tone)
  },
  stippled(f) {
    // Blunt ends of a bundle of twigs pressed in again and again: deep hole beside deep hole, thin torn ridges between them, some pulled up where the bundle came away.
    const { z, n, r } = f, torn = new Float32Array(n * n); f.noise(170, 170, 1, torn).noise(330, 330, .7, torn); f.fbm(6, 3, .0022)
    f.scatter(9400, (x, y) => { const a = r.range(.0019, .0034), deep = a * r.range(.9, 1.6); f.stamp(x, y, a * 2.2, a * r.range(1.8, 2.2), r() * 3, (u, v, k) => { const d = Math.hypot(u, v) * 2.1 + torn[k] * .32; z[k] += deep * (.3 * Math.exp(-((d - 1.4) ** 2) * 6) - smooth(1.6, 0, d)) }) }, .8)
    f.scatter(1300, (x, y) => { const h = r.range(.0008, .003); f.stamp(x, y, r.range(.005, .016), r.range(.0016, .0036), 1.45 + r.bell() * .4, (u, v, k) => { z[k] += h * smooth(1, .2, Math.hypot(u, v) + torn[k] * .2) }) })
    for (let k = 0; k < n * n; k++) z[k] += .0007 * torn[k]
    f.sand(.0006).fbm(5, 4, .04, f.tone)
  },
  nailBoard(f) {
    // A board of nails pressed in, board beside board: clear round holes in staggered rows on a grainy rubbed skin.
    f.fbm(5, 3, .0012); rough(f, .0005, 150); const cx = 7, cy = 10
    for (let j = 0; j < cy; j++) for (let i = 0; i < cx; i++) { const x = (i + .5 + f.r.bell() * .13) * f.w / cx, y = (j + .5 + f.r.bell() * .1) * f.h / cy, t = f.r.bell() * .13, deep = f.r.range(.0032, .0056)
      for (let q = -3; q < 4; q++) for (let p = -5; p < 6; p++) { const a = (p + (q & 1) / 2 - .25) * .0143 * f.w / 1.1 + f.r.bell() * .0008, b = q * .0156 * f.h / 1.1 + f.r.bell() * .0008, hole = f.r.range(.0021, .003), d1 = deep * f.r.range(.75, 1.1)
        f.stamp(x + a * Math.cos(t) - b * Math.sin(t), y + a * Math.sin(t) + b * Math.cos(t), hole * 2.2, hole * 2.2, 0, (u, v, k) => { const d = Math.hypot(u, v) * 2.2; f.z[k] += d1 * (.16 * Math.exp(-((d - 1.35) ** 2) * 9) - smooth(1.2, .6, d)) }) } }
    f.sand(.00035).fbm(5, 4, .04, f.tone)
  },
  scratched(f) {
    // Half-set render scraped with a board of nails: the skin goes, a ragged sandy face stays, and wherever a coarse grain jumped out there is a small deep pit.
    const { z, n, r } = f, torn = new Float32Array(n * n), loose = new Float32Array(n * n); f.noise(210, 210, 1, torn).noise(420, 420, .8, torn); f.fbm(7, 3, 1, loose)
    f.fbm(4, 3, .0009); rough(f, .0006, 170); for (let k = 0; k < n * n; k++) z[k] += .00055 * torn[k]
    f.scatter(15000, (x, y) => { const a = r.range(.0009, .0022); if (r() < .4) f.drop(x, y, a, a * .8, r() * 3, a * .7, .8, .04); else f.stamp(x, y, a * 1.3, a, r() * 3, (u, v, k) => { const d = u * u + v * v; if (d < 1) z[k] -= a * .6 * (1 - d) }) }, 1.6)
    f.scatter(6500, (x, y) => { if (r() > .62 + loose[f.at(x, y)] * .22) return; const a = r.range(.0013, .0025) + r() ** 5 * .0016, deep = a * r.range(.9, 1.5); f.stamp(x, y, a * r.range(1.5, 2.3), a * 1.4, r.bell() * .9, (u, v, k) => { const e = smooth(1, .45, Math.hypot(u, v) + torn[k] * .22); z[k] -= deep * e; f.tone[k] -= .1 * e }) }, 1.4)
    f.scatter(200, (x, y) => { const t = r() * 3.2; f.stamp(x, y, .05, .0012, t, (u, v, k) => { z[k] -= .0006 * (1 - u * u) * (1 - v * v) }) }); f.sand(.0007, .1).fbm(5, 4, .035, f.tone)
  },
  stoneFaced(f) {
    // Hard render with stone grit, bush-hammered until the grains show. Level brushed-out hollows imitate shell limestone.
    const { z, n, r } = f, way = new Float32Array(n * n), few = new Float32Array(n * n); f.fbm(5, 3, .0005).noise(230, 230, .0004); f.noise(9, 60, .8, way).noise(26, 130, .7, way).noise(80, 260, .45, way); f.fbm(4, 2, 1, few)
    f.scatter(21000, (x, y) => { const a = r.range(.0009, .0026) + r() ** 4 * .0018, t = r() < .62 ? r.range(.08, .3) : -r.range(.1, .34), up = r.range(-.0004, .0006); f.stamp(x, y, a * r.range(1, 1.6), a, r() * 3, (u, v, k) => { const d = u * u + v * v; if (d < 1) { f.tone[k] += t; z[k] += up * (1 - d) } }) }, 1.5)
    f.scatter(9000, (x, y) => { const a = r.range(.001, .002); f.stamp(x, y, a, a, .78, (u, v, k) => { z[k] -= a * .4 * (1 - Math.max(Math.abs(u), Math.abs(v))) }) })
    for (let k = 0; k < n * n; k++) { const t = smooth(.94, 1.26, way[k] + few[k] * .5); z[k] -= .003 * t; f.tone[k] -= .16 * t }
    f.sand(.0005, .08).fbm(5, 4, .04, f.tone)
  },
  stamped(f) {
    // Bush-hammered or rolled with a studded stamp.
    f.fbm(5, 3, .0006); const c = 128, step = f.w / c; for (let j = 0; j < c; j++) for (let i = 0; i < c; i++) { const x = (i + .5 + f.r.bell() * .22) * step, y = (j + .5 + f.r.bell() * .22) * step, d = f.r.range(.0011, .0021); f.stamp(x, y, step * .62, step * .62, .78 + f.r.bell() * .2, (u, v, k) => { f.z[k] -= d * (1 - Math.max(Math.abs(u), Math.abs(v))) }) }
    f.scatter(7000, (x, y) => { const a = f.r.range(.001, .002), t = (f.r() - .5) * .24; f.stamp(x, y, a, a, 0, (u, v, k) => { if (u * u + v * v < 1) f.tone[k] += t }) }); f.sand(.0004, .06).fbm(5, 4, .03, f.tone)
  },
  lambsTail(f) {
    // Lämmer- or Zopfputz: a coarse comb walks down in small steps. The ribs lean to one side, thin layers lie on each other, and every halt leaves a ledge, like the wool of a lamb's tail.
    const { z, n, r } = f, ribs = 60, pass = 10, lanes = ribs / pass, layer = new Float32Array(n * n), crumb = new Float32Array(n * n), sway = new Float32Array(n * n); f.noise(ribs * 2, 300, 1, layer).noise(ribs * 4, 500, .5, layer); f.noise(300, 260, 1, crumb); f.noise(lanes, 6, 1, sway).noise(lanes, 17, .4, sway)
    const halts = Array.from({ length: lanes }, () => { const list = []; let y = r() * .02; while (y < .985) { list.push([y, r.range(.35, 1.2)]); y += r.range(.011, .034) } return list }), saw = halts.map(list => { const line = new Float32Array(n); for (let j = 0; j < n; j++) { const y = j / n; let a = list.at(-1), from = a[0] - 1, to = list[0][0]; for (let i = 0; i < list.length && list[i][0] <= y; i++) { a = list[i]; from = a[0]; to = list[i + 1]?.[0] ?? list[0][0] + 1 } line[j] = a[1] * (1 - (y - from) / (to - from)) * smooth(0, .003, y - from) } return line })
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
      const k = j * n + i, x = i * ribs / n, lane = Math.floor(x / pass) % lanes, u = x + sway[j * n + Math.floor((lane + .5) * n / lanes)] * .3 * smooth(0, 1.2, Math.min(x % pass, pass - x % pass)), q = u - Math.floor(u), sag = Math.round((q - .45) ** 2 * 22 + (u - x) * 2 + (x % pass) * .9), row = ((j - sag) % n + n) % n, l = layer[row * n + i], edge = .86 + l * .05 + crumb[k] * .008
      const body = smooth(-.08, .24, q) * (.6 + .4 * q / .86) * smooth(edge + .08, edge - .05, q); z[k] = .0068 * body + body * (.0007 * l + .0021 * saw[lane][row]) + crumb[k] * .0003
    }
    f.fbm(4, 3, .0011).sand(.0005).fbm(5, 4, .04, f.tone)
  },
  erlwein(f) {
    // Thrown twice by hand, then drawn upwards with the edge of a wide lath over gauges. Coarse grains are dragged along: each cuts a ragged upright furrow and often stays at its upper end. Low places keep the throw.
    const { z, n, r } = f, up = Math.PI / 2, band = new Float32Array(n * n), torn = new Float32Array(n * n); f.noise(150, 70, 1, torn).noise(330, 190, .8, torn); f.fbm(5, 3, .003); rough(f, .0012, 60)
    f.scatter(9000, (x, y) => { const a = r.range(.0011, .0032); f.drop(x, y, a, a * r.range(1, 1.5), r() * 3, a * .6, .85) })
    f.noise(9, 4, .5, band).noise(90, 11, 1, band).noise(200, 24, .9, band)
    for (let k = 0; k < n * n; k++) { const face = .0036 + band[k] * .001; if (z[k] > face) z[k] = mix(z[k], face, .72); z[k] += .0008 * torn[k] }
    f.scatter(760, (x, y) => { const grain = r.range(.0018, .0038) + r() ** 3 * .0042, long = r.range(.012, .035) + r() ** 3 * .07, deep = grain * r.range(.6, 1.05), wob = r() * 9, lean = up + r.bell() * .07
      f.stamp(x, y, long, grain * 2.4, lean, (u, v, k) => { const w = v * 2.4 + .3 * Math.sin(u * long * 130 + wob) + torn[k] * .5, d = Math.abs(w), e = smooth(-1, .75, u) * smooth(1, .93, u) * clamp(1.05 + torn[k] * .6); z[k] += deep * e * (.3 * Math.exp(-((d - 1.45) ** 2) * 5) - smooth(1.5, 0, d)) })
      if (r() < .6) f.drop(x + long * .95 * Math.cos(lean), y + long * .95 * Math.sin(lean), grain * r.range(.85, 1.2), grain * r.range(.75, 1), r() * 3, grain * 1.05, .7, r.range(.02, .26)) }, 1.6)
    f.noise(400, 400, .0005).sand(.0012).fbm(5, 4, .045, f.tone)
  },
  combed(f, { rows = 128 } = {}) {
    // A toothed board pulled along a lath. One pass covers 16 grooves; neighbouring passes wander against each other.
    const { n, r } = f, pass = 16, lanes = Math.round(rows / pass), low = new Float32Array(n * n), crumb = new Float32Array(n * n)
    f.noise(5, lanes, 1, low); f.noise(19, lanes, .35, low); f.noise(170, 260, 1, crumb); f.noise(60, rows, .6, crumb); const deep = Float32Array.from({ length: rows }, () => r.range(.85, 1.08))
    for (let j = 0; j < n; j++) { const v = j * rows / n, lane = Math.floor(v / pass) % lanes; for (let i = 0; i < n; i++) { const k = j * n + i, slip = low[Math.floor((lane + .5) * n / lanes) * n + i] * .2, q = v + slip + crumb[k] * .055, c = (Math.floor(q) % rows + rows) % rows, t = Math.abs(q - Math.floor(q) - .5) * 2; f.z[k] = .0034 * deep[c] * (smooth(.3, .72, t) - .12 * crumb[k] * t) } }
    f.fbm(4, 3, .0007).sand(.0005).fbm(5, 4, .04, f.tone)
  },
  broomed(f) {
    // Twigs of a blunt broom drawn once through the wet coat: ridges and furrows of uneven width that waver, meet and part again.
    const { z, n } = f, sway = new Float32Array(n * n), line = new Float32Array(n * n); f.noise(5, 11, .012, sway).noise(13, 31, .005, sway).noise(34, 80, .0014, sway)
    f.noise(5, 170, .55, line).noise(11, 300, .5, line).noise(21, 512, .3, line)
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) { const y = j + sway[j * n + i] * n / f.h, a = Math.floor(y), t = y - a, at = m => line[((m % n) + n) % n * n + i], v = mix(at(a), at(a + 1), t); z[j * n + i] = .0034 * smooth(-.42, .34, v) + .0007 * v }
    f.scatter(2400, (x, y) => { const a = f.r.range(.0008, .0022); f.drop(x, y, a * f.r.range(1.2, 3), a, 0, a * .6, .95) })
    f.fbm(4, 3, .0008).noise(210, 260, .0004).sand(.0007).fbm(5, 4, .04, f.tone)
  },
  brick(f) {
    // Old large format, about 250 x 65 mm, with worn joints. Courses of stretchers and headers alternate.
    const { n, r } = f, rows = 12, noise = new Float32Array(n * n); f.noise(60, 60, 1, noise); f.noise(140, 140, .6, noise)
    const key = Float32Array.from({ length: rows * 8 }, r), lean = Float32Array.from({ length: rows * 8 }, r.bell)
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) { const k = j * n + i, y = j * rows / n, row = Math.floor(y), head = row % 2, count = head ? 8 : 4, x = i * count / n + (head ? .25 : row % 4 ? .5 : 0), c = Math.floor(x) % count, fx = (x - Math.floor(x)) * f.w / count, fy = (y - row) * f.h / rows
      const e = Math.min(fx, f.w / count - fx, fy, f.h / rows - fy) - .006 + noise[k] * .0016, t = smooth(-.001, .0035, e), id = row * 8 + c; f.z[k] = t * (.009 + lean[id] * .0014) + noise[k] * .0007; f.tone[k] = t ? .78 + key[id] * .36 + noise[k] * .07 : .95 + noise[k] * .08 }
    f.sand(.0008, .06)
  },
  rubble(f) {
    const { n, r } = f, cx = 6, cy = 10, pts = [], noise = new Float32Array(n * n); f.noise(24, 24, 1, noise); f.noise(80, 80, .5, noise)
    for (let j = 0; j < cy; j++) for (let i = 0; i < cx; i++) { if (r() < .22) continue; pts.push([(i + .5 + (j % 2) * .5 + r.bell() * .38) / cx, (j + .5 + r.bell() * .34) / cy, r(), r.bell(), r.bell(), r.range(.8, 1.25)]) }
    const wrap = d => d - Math.round(d)
    for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) { const k = j * n + i, u = i / n + noise[k] * .006, v = j / n + noise[k] * .004; let a = 9, b = 9, id = 0
      for (let p = 0; p < pts.length; p++) { const dx = wrap(u - pts[p][0]) * cx, dy = wrap(v - pts[p][1]) * cy; if (Math.abs(dx) > 2 || Math.abs(dy) > 2) continue; const d = Math.hypot(dx, dy) * pts[p][5]; if (d < a) { b = a; a = d; id = p } else if (d < b) b = d }
      const t = smooth(.05, .24, b - a), s = pts[id]; f.z[k] = t * (.013 + s[3] * wrap(u - s[0]) * .05 + s[4] * wrap(v - s[1]) * .05) + noise[k] * .0014; f.tone[k] = t > .3 ? .72 + s[2] * .5 + noise[k] * .06 : .95 }
    f.sand(.0012, .07)
  }
}

/** Tile edge in metres, and the number of repeats across it that a shift must respect: 1 keeps long lines unbroken, 0 allows any. Powers of two average out cleanly in the mipmaps, so far walls stay calm. */
const measures = {
  smooth: [2], trowelSmoothed: [1.6], trowelDrawn: [1.6], trowelThrown: [1.4], sprayed: [1], crankSprayed: [.8], trickled: [1], nested: [1.4], rodBeaten: [1.2], broomThrown: [1.2], stippled: [1], nailBoard: [1.1, 1.1, 0, 0, .014], scratched: [.9],
  stoneFaced: [1.2], stamped: [1.1, 1.1, 128, 128], lambsTail: [1.6, 1.6, 1, 1, .02], erlwein: [1.2], combed: [1.216, 1.216, 128], broomed: [2, 2, 1, 1, .012], brick: [1.048, .924], rubble: [1.6]
}
export const tileNames = Object.keys(measures)

/**
 * Bakes one repeating tile. `data` holds RGBA bytes: slope along the wall, slope up the wall, height, tone.
 * Slopes run from -`slope` to `slope`, height from 0 to `relief` metres, tone from 0.5 to 1.5. `spread` is the mean slope and `pitch` the usual size of the bumps in metres.
 */
export function plasterTile(name, { size = 1024, seed = 1 } = {}) {
  if (!Object.hasOwn(work, name)) throw new RangeError('Unknown plaster tile: ' + name)
  if (![128, 256, 512, 1024, 2048].includes(size)) throw new RangeError('Choose 128, 256, 512, 1024 or 2048 texels.')
  if (!Number.isInteger(seed)) throw new TypeError('Expected an integer seed.')
  // Small tiles are worked at 512 and reduced, so that they keep the pattern of the large ones.
  const n = Math.max(512, size), [w, h = w, rows = 0, columns = 0, known = rows && h / rows] = measures[name], f = new Field(n, w, h, seed * 7919 + name.length * 131 + name.charCodeAt(0)), { z, tone } = f
  work[name](f)
  // Hollows gather shade: compare each spot with its surroundings.
  const reach = Math.max(1, Math.round(.0045 * n / w)), wide = blur(blur(z, n, reach), n, reach), depth = Float32Array.from(z, (v, i) => wide[i] - v)
  let lo = Infinity, hi = -Infinity
  for (const v of z) { if (v < lo) lo = v; if (v > hi) hi = v }
  const relief = Math.max(hi - lo, 1e-5), px = w / n, py = h / n, sx = new Float32Array(n * n), sy = new Float32Array(n * n), steep = new Uint32Array(400); let sum = 0
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
    const k = j * n + i, a = (z[j * n + (i + 1) % n] - z[j * n + (i + n - 1) % n]) / (2 * px), b = (z[(j + 1) % n * n + i] - z[(j + n - 1) % n * n + i]) / (2 * py)
    sx[k] = a; sy[k] = b; sum += a * a + b * b; steep[Math.min(399, Math.floor(Math.max(Math.abs(a), Math.abs(b)) * 100))]++
  }
  let slope = 0; for (let i = 0, seen = 0; i < 400 && seen < n * n * .998; i++) { seen += steep[i]; slope = (i + 1) / 100 }
  const step = n / size, data = new Uint8Array(size * size * 4), share = 1 / (step * step), dark = 1 / Math.max(.0008, relief * .3)
  for (let j = 0; j < size; j++) for (let i = 0; i < size; i++) {
    let a = 0, b = 0, c = 0, t = 0
    for (let q = 0; q < step; q++) for (let p = 0; p < step; p++) { const k = (j * step + q) * n + i * step + p; a += sx[k]; b += sy[k]; c += z[k]; t += tone[k] * (1 - .3 * clamp(depth[k] * dark, -.35, 1)) }
    data.set([a, b].map(v => Math.round(clamp(v * share / slope, -1, 1) * 127 + 128)).concat(Math.round((c * share - lo) / relief * 255), Math.round(clamp(t * share - .5) * 255)), (j * size + i) * 4)
  }
  return { name, size, width: w, height: h, rows, columns, relief, slope, spread: Math.sqrt(sum / (n * n)), pitch: known || Math.min(.05, 2 * Math.PI * Math.sqrt(variance(depth) / (sum / (n * n)))), data }
}
const variance = a => { let s = 0; for (const v of a) s += v * v; return s / a.length }
function blur(z, n, r) {
  const out = new Float32Array(n * n), pass = new Float32Array(n * n), s = 1 / (2 * r + 1)
  for (let j = 0; j < n; j++) { let sum = 0; for (let i = -r; i <= r; i++) sum += z[j * n + (i + n) % n]; for (let i = 0; i < n; i++) { pass[j * n + i] = sum * s; sum += z[j * n + (i + r + 1) % n] - z[j * n + (i - r + n) % n] } }
  for (let i = 0; i < n; i++) { let sum = 0; for (let j = -r; j <= r; j++) sum += pass[(j + n) % n * n + i]; for (let j = 0; j < n; j++) { out[j * n + i] = sum * s; sum += pass[(j + r + 1) % n * n + i] - pass[(j - r + n) % n * n + i] } }
  return out
}

/** Edge of the ageing tile in metres and the reach of its two distance channels. */
export const ageTile = { width: 6, crack: .03, patch: .12 }
/**
 * Shared ageing tile: distance to the next crack, order in which render falls off (0 first, evenly spread), signed distance to repairs (shallow ones vanish first), soft stains.
 */
export function plasterAge({ size = 1024, seed = 1 } = {}) {
  if (!Number.isInteger(size) || size < 1 || size > 2048) throw new RangeError('Choose a whole number for size between 1 and 2048.')
  const W = ageTile.width, f = new Field(size, W, W, seed * 104729 + 17), { r } = f, n = size, far = new Float32Array(n * n).fill(1)
  const line = (x0, y0, x1, y1) => { const l = Math.hypot(x1 - x0, y1 - y0), R = ageTile.crack; f.stamp((x0 + x1) / 2, (y0 + y1) / 2, l / 2 + R, R, Math.atan2(y1 - y0, x1 - x0), (u, v, k) => { const d = Math.hypot(Math.max(0, Math.abs(u) * (l / 2 + R) - l / 2), v * R) / R; if (d < far[k]) far[k] = d }) }
  const crack = (x, y, turn, length, wander, branch) => { for (let s = 0; s < length;) { const l = r.range(.02, .07), t = turn + r.bell() * wander, a = x + Math.cos(t) * l, b = y + Math.sin(t) * l; line(x, y, a, b); x = a; y = b; s += l; turn += r.bell() * .16; if (branch && r() < .05) crack(x, y, turn + (r() < .5 ? 1 : -1) * r.range(.5, 1.1), length * r.range(.15, .4), wander, false) } }
  f.scatter(.55, (x, y) => crack(x, y, (r() < .6 ? Math.PI / 2 : 0) + r.bell() * .7, r.range(.7, 2.6), .75, true))
  // Crazing: a net of short cracks in a few areas, drawn as the borders of random cells.
  for (let i = 0; i < 6; i++) { const cx = r() * W, cy = r() * W, R = r.range(.35, .8), m = 7, at = [], cell = 2 * R / m
    for (let q = 0; q <= m; q++) for (let p = 0; p <= m; p++) at.push([cx - R + (p + (q % 2) * .5 + r.bell() * .3) * cell, cy - R + (q + r.bell() * .3) * cell])
    const wavy = (a, b) => { let p = a; for (let k = 1; k <= 4; k++) { const t = k / 4, n = k < 4 ? [a[0] + (b[0] - a[0]) * t + r.bell() * .012, a[1] + (b[1] - a[1]) * t + r.bell() * .012] : b; line(...p, ...n); p = n } }
    for (let q = 0; q < m; q++) for (let p = 0; p < m; p++) { const k = q * (m + 1) + p, a = at[k]; if (Math.hypot(a[0] - cx, a[1] - cy) > R * r.range(.6, 1)) continue; if (r() < .85) wavy(a, at[k + 1]); if ((p + q) % 2) wavy(a, at[k + m + 1]) } }
  const fall = new Float32Array(n * n), stain = new Float32Array(n * n), patch = new Float32Array(n * n).fill(-1)
  f.fbm(4, 7, 1, fall, .56); f.fbm(3, 7, 1, stain, .58)
  const rank = a => { const order = Uint32Array.from(a, (_, i) => i).sort((p, q) => a[p] - a[q]), out = new Float32Array(n * n); order.forEach((k, i) => { out[k] = i / (n * n) }); return out }
  const edge = new Float32Array(n * n); f.fbm(10, 5, .022, edge, .6)
  // A repair is one to three overlapping fields, cut out by hand.
  f.scatter(.42, (x, y) => { const R = ageTile.patch, deep = r.range(.25, 1); for (let m = 1 + Math.floor(r() * 3); m--;) { const a = r.range(.09, .36), b = r.range(.09, .4), t = r.bell() * .22, c = r.range(.03, .09), cx = x + r.bell() * .22, cy = y + r.bell() * .26; f.stamp(cx, cy, a + R, b + R, t, (u, v, k) => { const p = Math.abs(u) * (a + R) - a + c, q = Math.abs(v) * (b + R) - b + c, d = Math.min(deep, -(Math.hypot(Math.max(p, 0), Math.max(q, 0)) + Math.min(Math.max(p, q), 0) - c + edge[k]) / R); if (d > patch[k]) patch[k] = d }) } })
  const order = rank(fall), soft = rank(stain), data = new Uint8Array(n * n * 4)
  for (let k = 0; k < n * n; k++) { data[k * 4] = Math.round(far[k] * 255); data[k * 4 + 1] = Math.round(order[k] * 255); data[k * 4 + 2] = Math.round((patch[k] * .5 + .5) * 255); data[k * 4 + 3] = Math.round(soft[k] * 255) }
  return { size, width: W, height: W, data }
}
