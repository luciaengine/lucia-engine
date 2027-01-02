import { counts, measures } from '../limits.js'
// Painted glass: pictures drawn from flat shapes, a small herald's workshop, figures under canopies, and panes that fit a traceryWindow.
import { DataTexture, LinearFilter, LinearMipmapLinearFilter, SRGBColorSpace } from 'three'

const TAU = Math.PI * 2, clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x)), mix = (a, b, t) => a + (b - a) * t
const rgb = c => [c >> 16 & 255, c >> 8 & 255, c & 255]
const hash = (a, b) => { let h = Math.imul(a + 374761393, 668265263) ^ Math.imul(b + 982451653, 2147483647); h = Math.imul(h ^ h >>> 13, 1274126177); return ((h ^ h >>> 16) >>> 0) / 4294967296 }
const LEAD = 0x24221f, WHITE = 0xf2ecd8, STAIN = 0xf0c02e
/** Heraldic tinctures as glass. */
export const TINCTURES = { or: 0xf2c43a, argent: 0xf3eedd, gules: 0xb51f2b, azure: 0x27489c, sable: 0x2a2523, vert: 0x2c8544, purpure: 0x6d3a88, tenne: 0x9a5a2a, murrey: 0x7a2448, steel: 0xaebccb }
const tint = t => rgb(typeof t === 'number' ? t : TINCTURES[t] ?? bad('tincture', t))
const bad = (what, name) => { throw new RangeError(`unknown ${what} ${name}`) }

/** A picture of w x h units, y up. Shapes are lists of points; colours are numbers, tincture names or functions of x and y. */
export class Painting {
  constructor(w, h, scale) {
    measures({ w, h, scale }, .000001, 100000)
    this.w = w; this.h = h; this.scale = scale; this.nx = Math.max(1, Math.round(w * scale)); this.ny = Math.max(1, Math.round(h * scale))
    if (this.nx * this.ny > 16777216) throw new RangeError('Choose w, h and scale for at most 16777216 pixels.')
    this.data = new Uint8Array(this.nx * this.ny * 4).fill(255); this.mask = null; this.frame = [1, 1, 0, 0]
  }

  /** Coverage of one shape, or of several with the inner ones cut out: calls put(index, share, x, y) for every pixel it touches. */
  cover(shapes, put) {
    const [ax, ay, bx, by] = this.frame, s = this.scale, edges = [], one = typeof shapes[0]?.[0] === 'number'; let lo = Infinity, hi = -Infinity
    for (const o of one ? [shapes] : shapes) for (let i = 0; i < o.length; i++) {
      const p = o[i], q = o[(i + 1) % o.length], y0 = (p[1] * ay + by) * s, y1 = (q[1] * ay + by) * s
      if (y0 === y1) continue
      edges.push([(p[0] * ax + bx) * s, y0, (q[0] * ax + bx) * s, y1]); lo = Math.min(lo, y0, y1); hi = Math.max(hi, y0, y1)
    }
    const { nx, ny } = this, row = new Float32Array(nx + 1), SUB = 4
    for (let j = Math.max(0, Math.floor(lo)); j < Math.min(ny, Math.ceil(hi)); j++) {
      let a = nx, b = -1
      for (let k = 0; k < SUB; k++) {
        const y = j + (k + .5) / SUB, cuts = []
        for (const e of edges) if (e[1] > y !== e[3] > y) cuts.push([e[0] + (y - e[1]) / (e[3] - e[1]) * (e[2] - e[0]), e[3] > e[1] ? 1 : -1])
        cuts.sort((p, q) => p[0] - q[0]); let turns = 0
        for (let c = 0; c + 1 < cuts.length; c++) {
          turns += cuts[c][1]; if (one ? !turns : c % 2) continue
          const x0 = clamp(cuts[c][0], 0, nx), x1 = clamp(cuts[c + 1][0], 0, nx); if (x1 <= x0) continue
          const i0 = Math.floor(x0), i1 = Math.min(nx - 1, Math.floor(x1)); a = Math.min(a, i0); b = Math.max(b, i1)
          for (let i = i0; i <= i1; i++) row[i] += (Math.min(x1, i + 1) - Math.max(x0, i)) / SUB
        }
      }
      for (let i = a; i <= b; i++) { if (row[i] > .002) put(j * nx + i, Math.min(1, row[i]), i, j); row[i] = 0 }
    }
  }

  fill(shapes, colour, share = 1) {
    const f = typeof colour === 'function', c = f ? null : tint(colour), { data, mask, scale: s, frame: [ax, ay, bx, by] } = this
    this.cover(shapes, (k, t, i, j) => {
      if (mask) t *= mask[k]; if (!t) return
      const q = f ? colour(((i + .5) / s - bx) / ax, ((j + .5) / s - by) / ay) : c; t *= share; k *= 4
      for (let n = 0; n < 3; n++) data[k + n] = clamp(mix(data[k + n], q[n], t), 0, 255)
    })
    return this
  }

  /** Everything `draw` paints stays inside the shape. */
  clip(shapes, draw) {
    const old = this.mask, m = new Float32Array(this.nx * this.ny); this.cover(shapes, (k, t) => { m[k] = old ? t * old[k] : t }); this.mask = m; draw(this); this.mask = old
    return this
  }

  /** Draws in a frame of its own: origin at x, y and unit `size`; a negative `flip` mirrors it. */
  place(x, y, size, draw, flip = 1) {
    const old = this.frame, [ax, ay, bx, by] = old; this.frame = [ax * size * flip, ay * size, ax * x + bx, ay * y + by]; draw(this); this.frame = old
    return this
  }

  /** Lets `draw` work on a picture of its own size, w units wide, that fills this one. */
  zoom(w, draw) { const o = Object.create(this), k = this.w / w; o.w = w; o.h = this.h / k; o.scale = this.scale * k; draw(o); return this }

  line(points, width, colour, { closed = false, share = 1 } = {}) { return this.fill(stroke(closed ? [...points, points[0], points[1]] : points, width), colour, share) }
}

/** Outline of a limb: a curve with a width of its own at every point. */
export function limb(points, widths, steps = 5) {
  counts({ steps })
  const p = smooth(points, steps), n = p.length - 1, l = [], r = []
  p.forEach((q, i) => {
    const a = p[Math.max(0, i - 1)], b = p[Math.min(n, i + 1)], d = Math.hypot(b[0] - a[0], b[1] - a[1]) || 1, t = i / n * (widths.length - 1), k = Math.min(widths.length - 2, Math.floor(t))
    const w = mix(widths[k], widths[k + 1], t - k) / 2, u = -(b[1] - a[1]) / d * w, v = (b[0] - a[0]) / d * w; l.push([q[0] + u, q[1] + v]); r.push([q[0] - u, q[1] - v])
  })
  return [...l, ...r.reverse()]
}
const smooth = (p, steps) => p.length < 3 ? p : p.slice(0, -1).flatMap((b, i) => { const a = p[Math.max(0, i - 1)], c = p[i + 1], d = p[Math.min(p.length - 1, i + 2)]; return Array.from({ length: steps }, (_, k) => { const t = k / steps; return [0, 1].map(j => .5 * (2 * b[j] + (c[j] - a[j]) * t + (2 * a[j] - 5 * b[j] + 4 * c[j] - d[j]) * t * t + (3 * b[j] - a[j] - 3 * c[j] + d[j]) * t ** 3)) }) }).concat([p.at(-1)])
const stroke = (p, w) => limb(p, [w, w], 1)
const oval = (x, y, a, b = a, n = 22) => Array.from({ length: n }, (_, i) => [x + a * Math.cos(i / n * TAU), y + b * Math.sin(i / n * TAU)])
const box = (x0, y0, x1, y1) => [[x0, y0], [x1, y0], [x1, y1], [x0, y1]]
const star = (n, inner, r = .5, turn = Math.PI / 2) => Array.from({ length: n * 2 }, (_, i) => { const a = turn + i * Math.PI / n, q = i % 2 ? r * inner : r; return [q * Math.cos(a), q * Math.sin(a)] })
const petals = (n, r = .5, depth = .3, turn = Math.PI / 2) => Array.from({ length: n * 10 }, (_, i) => { const a = i / n / 10 * TAU, q = r * (1 - depth + depth * Math.sqrt(Math.abs(Math.cos(a * n / 2)))); return [q * Math.cos(a + turn), q * Math.sin(a + turn)] })

// ---- heraldry -------------------------------------------------------------------------------------------------------------

const mark = (p, shapes, c, line = .025) => { for (const s of shapes) p.fill(s, c); if (line) for (const s of shapes) p.line(s, line, LEAD, { closed: true, share: .55 }) }
/** Charges in a square of one unit. Each gets the painting, its tincture and a second one for details. */
export const CHARGES = {
  lion(p, c, detail = 'sable') { // rampant
    p.fill(limb([[.17, -.2], [.36, -.2], [.27, .02], [.38, .2], [.32, .36]], [.05, .045, .04, .045, .1]), c); p.fill(oval(.33, .39, .07, .06), c)
    p.fill(limb([[.12, -.18], [.24, -.34], [.08, -.45]], [.17, .09, .06]), c); p.fill(limb([[.1, -.2], [-.1, -.24], [-.12, -.4], [-.27, -.4]], [.2, .12, .07, .08]), c)
    p.fill(limb([[.13, -.24], [.08, 0], [-.06, .2]], [.22, .17, .25]), c); p.fill(limb([[-.06, .2], [-.22, .16], [-.37, .27]], [.13, .08, .08]), c); p.fill(limb([[-.02, .08], [-.2, -.02], [-.36, .04]], [.13, .08, .08]), c)
    p.fill(star(9, .72, .19).map(([x, y]) => [x - .07, y + .3]), c); p.fill(limb([[-.08, .34], [-.24, .32]], [.17, .08]), c); p.fill([[-.02, .43], [.04, .52], [.06, .4]], c)
    p.fill(oval(-.13, .37, .018), detail); p.line([[-.2, .29], [-.3, .26]], .022, detail === 'sable' ? 'gules' : detail); for (const [x, y] of [[-.39, .28], [-.38, .04], [-.28, -.42], [.05, -.47]]) p.line([[x + .02, y], [x - .05, y - .01]], .025, detail)
  },
  passant(p, c, detail = 'sable') {
    p.fill(limb([[.3, .06], [.46, .12], [.36, .26], [.2, .28]], [.045, .04, .04, .08]), c); p.fill(limb([[.3, .03], [.02, .02], [-.24, .06]], [.2, .15, .22]), c)
    for (const [a, b, d] of [[[.3, 0], [.36, -.14], [.3, -.28]], [[.24, -.02], [.18, -.16], [.12, -.28]], [[-.16, 0], [-.12, -.16], [-.18, -.28]], [[-.26, .02], [-.4, -.02], [-.44, -.12]]]) { p.fill(limb([a, b, d], [.13, .07, .06]), c); p.fill(oval(d[0] - .03, d[1], .05, .03), c) }
    p.fill(star(9, .72, .16).map(([x, y]) => [x - .28, y + .16]), c); p.fill(limb([[-.28, .18], [-.43, .15]], [.14, .07]), c); p.fill(oval(-.35, .2, .016), detail); p.line([[-.38, .13], [-.47, .1]], .02, detail)
  },
  demilion(p, c, detail) { p.clip(box(-.6, -.2, .6, .7), () => CHARGES.lion(p, c, detail)) },
  eagle(p, c, detail = 'or') {
    for (const k of [-1, 1]) { p.fill([[0, .22], [k * .14, .34], [k * .34, .42], [k * .5, .26], [k * .47, .02], [k * .4, -.2], [k * .34, -.02], [k * .29, -.22], [k * .23, -.02], [k * .16, -.16], [k * .08, .02]], c); p.line([[k * .1, -.18], [k * .2, -.34]], .04, detail) }
    p.fill(limb([[0, .3], [0, 0], [0, -.2]], [.12, .22, .1]), c); p.fill([[-.05, -.16], [.05, -.16], [.16, -.44], [.05, -.4], [0, -.5], [-.05, -.4], [-.16, -.44]], c); p.fill(oval(-.02, .38, .08), c); p.fill([[-.07, .42], [-.19, .36], [-.07, .34]], detail)
  },
  martlet(p, c) { p.fill(limb([[-.24, .12], [-.06, .02], [.16, -.06], [.42, -.16]], [.14, .26, .2, .03]), c); p.fill(oval(-.26, .17, .1), c); p.fill([[-.33, .2], [-.46, .14], [-.32, .11]], c); p.fill([[0, .1], [.18, .32], [.4, .3], [.22, -.02]], c); p.fill([[.0, -.1], [-.04, -.24], [.06, -.18], [.1, -.26], [.14, -.1]], c) },
  fleur(p, c) { p.fill(limb([[0, -.16], [0, .16], [0, .5]], [.08, .26, .01]), c); for (const k of [-1, 1]) p.fill(limb([[k * .04, -.1], [k * .1, .1], [k * .3, .26], [k * .44, .1], [k * .32, .02]], [.08, .1, .15, .1, .05]), c); p.fill([[-.05, -.12], [.05, -.12], [.1, -.34], [0, -.48], [-.1, -.34]], c); p.fill(box(-.2, -.17, .2, -.08), c) },
  cinquefoil(p, c, detail = 'or') { mark(p, [petals(5, .48, .5)], c); p.fill(oval(0, 0, .1), detail) },
  quatrefoil(p, c, detail = 'or') { p.fill(petals(4, .48, .5), c); p.fill(oval(0, 0, .09), detail) },
  rose(p, c, detail = 'or') { p.fill(star(5, .5, .5, -Math.PI / 2), 'vert'); mark(p, [petals(5, .46, .32)], c); mark(p, [petals(5, .26, .32, -Math.PI / 2)], c, .02); p.fill(oval(0, 0, .09), detail) },
  mullet(p, c) { p.fill(star(5, .42), c) },
  estoile(p, c) { p.fill(star(8, .45), c) },
  sun(p, c) { p.fill(star(16, .6), c); p.fill(oval(0, 0, .26), WHITE, .35) },
  crescent(p, c) { const o = Array.from({ length: 17 }, (_, i) => { const a = Math.PI * (.86 + 1.28 * i / 16); return [.44 * Math.cos(a), .44 * Math.sin(a)] }), q = Array.from({ length: 13 }, (_, i) => { const a = Math.PI * (2.1 - 1.2 * i / 12); return [.34 * Math.cos(a), .13 + .34 * Math.sin(a)] }); p.fill([...o, ...q], c) },
  roundel(p, c) { p.fill(oval(0, 0, .42), c) },
  boar(p, c, detail = 'argent') { p.fill([[.4, .3], [.18, .3], [.06, .42], [.02, .24], [-.42, .1], [-.46, -.04], [-.3, -.1], [-.1, -.14], [.08, -.3], [.4, -.3], [.32, -.2], [.4, -.1], [.32, 0], [.4, .1], [.32, .2]], c); p.fill([[-.26, -.08], [-.24, .1], [-.17, -.09]], detail); p.fill(oval(-.02, .1, .03), 'gules') },
  castle(p, c, detail = 'azure') { p.fill([[-.42, -.42], [.42, -.42], [.42, .12], [.36, .12], [.36, .3], [.18, .3], [.18, .1], [.1, .1], [.1, .46], [-.1, .46], [-.1, .1], [-.18, .1], [-.18, .3], [-.36, .3], [-.36, .12], [-.42, .12]], c); p.fill([[-.09, -.42], [.09, -.42], [.09, -.18], [0, -.08], [-.09, -.18]], detail); for (const x of [-.27, .27]) p.fill(box(x - .035, -.05, x + .035, .1), detail) },
  crown(p, c, detail = 'gules') { p.fill([[-.42, -.3], [.42, -.3], [.48, .2], [.3, 0], [.2, .3], [.08, 0], [0, .38], [-.08, 0], [-.2, .3], [-.3, 0], [-.48, .2]], c); p.fill(box(-.42, -.24, .42, -.17), detail) },
  ship(p, c, detail = 'gules') { p.fill([[-.48, -.05], [-.36, -.32], [.36, -.32], [.48, -.05], [.36, -.12], [-.36, -.12]], c); p.line([[0, -.1], [0, .42]], .05, c); p.fill([[-.26, .3], [.26, .3], [.2, .02], [-.2, .02]], c); p.fill([[0, .5], [.24, .44], [0, .38]], detail) },
  fish(p, c) { p.fill(limb([[0, .46], [0, .1], [0, -.34]], [.05, .2, .05]), c); p.fill([[0, -.3], [.14, -.5], [-.14, -.5]], c); p.fill([[.06, .12], [.18, 0], [.08, -.04]], c) },
  ram(p, c, detail = 'or') { p.fill(box(-.34, -.07, .48, .07), c); p.fill(box(-.48, -.11, -.32, .11), detail) },
  crosslet(p, c) { p.fill(box(-.05, -.5, .05, .44), c); p.fill(box(-.36, .07, .36, .17), c); for (const [x0, y0, x1, y1] of [[-.13, .29, .13, .37], [-.29, -.01, -.21, .25], [.21, -.01, .29, .25]]) p.fill(box(x0, y0, x1, y1), c) },
  flory(p, c) { for (let i = 0; i < 4; i++) { const t = ([x, y]) => i === 0 ? [x, y] : i === 1 ? [-y, x] : i === 2 ? [-x, -y] : [y, -x]; p.fill([[-.07, 0], [.07, 0], [.08, .24], [.22, .3], [.16, .38], [.08, .36], [0, .5], [-.08, .36], [-.16, .38], [-.22, .3], [-.08, .24]].map(t), c) } },
  portcullis(p, c) { for (let i = 0; i < 4; i++) { p.fill(box(-.36 + i * .22, -.42, -.3 + i * .22, .4), c); p.fill([[-.38 + i * .22, -.4], [-.28 + i * .22, -.4], [-.33 + i * .22, -.52]], c); if (i < 3) p.fill(box(-.38, -.2 + i * .24, .38, -.13 + i * .24), c) } p.fill(box(-.42, .36, .42, .44), c) },
  book(p, c, detail = 'gules') { p.fill([[-.46, -.28], [0, -.36], [.46, -.28], [.46, .3], [0, .22], [-.46, .3]], detail); p.fill([[-.4, -.2], [0, -.28], [0, .24], [-.4, .32]], c); p.fill([[.4, -.2], [0, -.28], [0, .24], [.4, .32]], c); p.line([[0, -.28], [0, .24]], .03, LEAD); for (let i = 0; i < 4; i++) for (const k of [-1, 1]) p.line([[k * .07, .13 - i * .1], [k * .33, .19 - i * .1]], .022, LEAD, { share: .6 }) },
  sword(p, c, detail = 'or') { p.fill([[-.045, -.2], [.045, -.2], [.045, .4], [0, .5], [-.045, .4]], c); p.fill(box(-.2, -.26, .2, -.19), detail); p.fill(box(-.03, -.42, .03, -.24), detail); p.fill(oval(0, -.44, .055), detail) },
  feather(p, c, detail = 'or') { p.fill(limb([[0, -.4], [-.03, 0], [.02, .3], [.2, .36]], [.04, .3, .28, .06]), c); p.line([[0, -.5], [-.02, 0], [.05, .34]], .035, detail) },
  ermine(p, c) { p.fill([[0, .1], [.16, -.42], [0, -.3], [-.16, -.42]], c); for (const [x, y] of [[0, .32], [-.13, .2], [.13, .2]]) p.fill(oval(x, y, .06), c) }
}
const spots = n => ({ 1: [[0, 0, .82]], 2: [[0, .24, .44], [0, -.24, .44]], 3: [[-.24, .24, .4], [.24, .24, .4], [0, -.26, .4]], 6: [[-.3, .3, .28], [0, .3, .28], [.3, .3, .28], [-.17, 0, .28], [.17, 0, .28], [0, -.3, .28]] })[n] ?? bad('number of charges', n)

/**
 * Paints a coat of arms into the rectangle [x0, y0, x1, y1]. A coat is a tincture name or
 * `{ field, quarterly | grid + of, impaling, charges, over }`. `field` may also be `[pattern, a, b, n]` with the patterns
 * paly, barry, bendy, chequy, fretty, pale, saltire or semy (`['semy', field, charge, tincture]`), or 'ermine'.
 * `charges` lists ordinaries as [name, tincture] and other charges as [name, tincture, number, detail].
 */
export function coat(p, spec, r) {
  const [x0, y0, x1, y1] = r, w = x1 - x0, h = y1 - y0, X = t => x0 + w * t, Y = t => y0 + h * t, R = (a, b, c, d) => box(X(a), Y(b), X(c), Y(d))
  if (typeof spec === 'string' || Array.isArray(spec)) spec = { field: spec }
  if (spec.impaling) { coat(p, { ...spec, impaling: null }, [x0, y0, X(.5), y1]); coat(p, spec.impaling, [X(.5), y0, x1, y1]); p.line([[X(.5), y0], [X(.5), y1]], .018, LEAD); return }
  const of = spec.quarterly ?? spec.of, [nx, ny] = spec.quarterly ? [2, 2] : spec.grid ?? [1, 1]
  if (of) { for (let i = 0; i < nx * ny; i++) { const a = i % nx, b = ny - 1 - Math.floor(i / nx); coat(p, of[i % of.length], [X(a / nx), Y(b / ny), X((a + 1) / nx), Y((b + 1) / ny)]) } for (let i = 1; i < nx; i++) p.line([[X(i / nx), y0], [X(i / nx), y1]], .012, LEAD); for (let i = 1; i < ny; i++) p.line([[x0, Y(i / ny)], [x1, Y(i / ny)]], .012, LEAD) } else {
    const [kind, a, b, n = 6] = Array.isArray(spec.field) ? spec.field : ['plain', spec.field]
    p.fill(R(0, 0, 1, 1), a === 'ermine' ? 'argent' : a); p.clip(R(0, 0, 1, 1), () => {
      const scatter = (name, c, size, cols = Math.max(2, Math.round(w / size)), rows = Math.max(2, Math.round(h / size / 1.15))) => { for (let j = 0; j <= rows; j++) for (let i = 0; i <= cols; i++) p.place(X((i + (j % 2 ? .5 : 0)) / cols), Y((j + .5) / rows), Math.min(w / cols, h / rows) * .72, q => CHARGES[name](q, c)) }
      if (a === 'ermine') scatter('ermine', 'sable', w / 4.4)
      if (kind === 'paly') for (let i = 1; i < n; i += 2) p.fill(R(i / n, 0, (i + 1) / n, 1), b)
      if (kind === 'barry') for (let i = 1; i < n; i += 2) p.fill(R(0, 1 - (i + 1) / n, 1, 1 - i / n), b)
      if (kind === 'bendy') { const t = w + h; for (let i = 1; i < n; i += 2) p.fill([[x0 - h + t * i / n, y1], [x0 - h + t * (i + 1) / n, y1], [x0 + t * (i + 1) / n, y0], [x0 + t * i / n, y0]], b) }
      if (kind === 'chequy') { const m = Math.max(2, Math.round(n * h / w)); for (let j = 0; j < m; j++) for (let i = 0; i < n; i++) if ((i + j) % 2) p.fill(R(i / n, j / m, (i + 1) / n, (j + 1) / m), b) }
      if (kind === 'fretty') { const s = w / (n / 2), l = w * .055; for (let i = -n; i < n * 2; i++) for (const k of [-1, 1]) p.line([[x0 + i * s, y0], [x0 + i * s + k * h, y1]], l, b) }
      if (kind === 'pale') p.fill(R(.5, 0, 1, 1), b)
      if (kind === 'saltire') { p.fill([[x0, y0], [X(.5), Y(.5)], [x0, y1]], b); p.fill([[x1, y0], [X(.5), Y(.5)], [x1, y1]], b) }
      if (kind === 'semy') scatter(b, spec.field[3], Math.min(w, h) / 3.2)
    })
  }
  p.clip(R(0, 0, 1, 1), () => { for (const [name, c, n = 1, detail] of spec.charges ?? []) {
    const e = Math.min(w, h), paint = c === 'ermine' ? 'argent' : c, bars = { chief: R(0, .68, 1, 1), fess: R(0, .35, 1, .65), pale: R(.34, 0, .66, 1), cross: null, bars: null }
    if (bars[name]) p.fill(bars[name], paint)
    else if (name === 'bars') for (const y of [.27, .6]) p.fill(R(0, y - .08, 1, y + .08), paint)
    else if (name === 'cross') { p.fill(R(.4, 0, .6, 1), paint); p.fill(R(0, .5 - .1 * w / h, 1, .5 + .1 * w / h), paint) }
    else if (name === 'bend') p.fill([[x0, y1], [x0 + w * .24, y1], [x1, Y(.24)], [x1, y0], [X(.76), y0], [x0, Y(.76)]], paint)
    else if (name === 'saltirewise') for (const k of [0, 1]) p.line([[X(k), y0], [X(1 - k), y1]], w * .18, paint)
    else if (name === 'chevron') p.fill([[x0, Y(.2)], [X(.5), Y(.62)], [x1, Y(.2)], [x1, Y(.42)], [X(.5), Y(.84)], [x0, Y(.42)]], paint)
    else if (name === 'bordure') { const b = e * .13, i = [X(0) + b, Y(0) + b, X(1) - b, Y(1) - b]; p.fill([R(0, 0, 1, 1), box(...i)], paint); if (detail) for (let k = 0; k < 16; k += 2) { const t = k / 16; p.fill(R(t, 1 - b / h, t + 1 / 16, 1), detail); p.fill(box(x0, Y(t), x0 + b, Y(t + 1 / 16)), detail); p.fill(box(x1 - b, Y(t), x1, Y(t + 1 / 16)), detail); p.fill(R(t, 0, t + 1 / 16, b / h), detail) } }
    else if (name === 'tressure') for (const b of [.09, .15]) { const i = e * b, t = e * .025, o = [x0 + i, y0 + i, x1 - i, y1 - i]; p.fill([box(...o), box(o[0] + t, o[1] + t, o[2] - t, o[3] - t)], paint) }
    else if (name === 'label') { p.fill(R(.08, .84, .92, .9), paint); for (const x of [.16, .46, .76]) p.fill(R(x, .7, x + .09, .86), paint) }
    else if (CHARGES[name]) { const at = Array.isArray(n) ? n : spots(n); for (const [x, y, s] of at) p.place(X(.5 + x), Y(.5 + y), Math.min(w * 1.05, h) * s * (at.length === 1 ? 1 : 1.05), q => CHARGES[name](q, paint, detail)) } else bad('charge', name)
  } })
  if (spec.over) { const s = [X(.3), Y(.32), X(.7), Y(.72)], o = escutcheon((s[0] + s[2]) / 2, (s[1] + s[3]) / 2, s[2] - s[0]); p.clip(o, () => coat(p, spec.over, s)); p.line(o, .014, LEAD, { closed: true }) }
}
/** Outline of a shield of the width w around its middle; it is a fifth higher than wide. */
export const escutcheon = (x, y, w) => { measures({ w }); const h = w * 1.2, side = Array.from({ length: 9 }, (_, i) => { const t = i / 8 * Math.PI / 2; return [.5 * Math.cos(t), -.08 - .42 * Math.sin(t)] }); return [[-.5, .5], ...side.map(([a, b]) => [-a, b]), ...side.slice(0, -1).reverse(), [.5, .5]].map(([a, b]) => [x + a * w, y + b * h]) }
/** A coat on a shield with a lead line around it. */
export function shieldOf(p, spec, x, y, w, { line = w * .035 } = {}) { const o = escutcheon(x, y, w); p.clip(o, () => coat(p, spec, [x - w / 2, y - w * .6, x + w / 2, y + w * .6])); return p.line(o, line, LEAD, { closed: true }) }

// ---- figures --------------------------------------------------------------------------------------------------------------

/** Cloth with falling folds around the axis `x`. */
const folds = (c, x = 0, n = 48, k = .3) => { const b = tint(c); return (a, y) => { const q = (a - x) * n * (1.45 - y * .75) + Math.sin(y * 7 + a * 11) * .8, t = Math.sin(q), crease = Math.max(0, Math.sin(q * 1.37 + 2 + Math.sin(y * 13) * .5) - .86) / .14, s = .96 + t * k * .5 + Math.max(0, t - .5) * k * .5 - crease * k * 1.5; return b.map(v => v * s) } }
const flesh = (x, k) => (a, y) => { const t = clamp((a - x) * k * 9 + .5); return [238 - t * 38, 200 - t * 46, 164 - t * 46] }
/**
 * A standing figure one unit high above the origin, painted after a small description:
 * `robe`, `mantle`, `lining`, `collar`, `hair`, `beard` (length), `head` (mitre, crown, cowl, tonsure, hat, veil, helm), `halo`,
 * `left` and `right` (what the hands hold: book, crozier, cross, sceptre, sword, scroll, pen, dove, child, bless), `turn` -1 to 1.
 */
export function figure(p, { robe = 0x7a4020, mantle, lining = 'argent', collar, trim, hair = 0x5a4230, beard = 0, head, halo, left, right, turn = 0, girdle, stole } = {}) {
  const hx = turn * .025, hy = .885, dark = (o, w = .006, share = .7) => p.line(o, w, LEAD, { share, closed: true })
  if (halo) { p.fill(oval(hx, hy, .105), typeof halo === 'string' || typeof halo === 'number' ? halo : 'or'); dark(oval(hx, hy, .105), .007) }
  if (head === 'veil' || head === 'cowl' && !mantle) p.fill([[hx - .08, .8], [hx - .062, .93], [hx, .966], [hx + .062, .93], [hx + .08, .8]], folds(head === 'veil' ? 'argent' : robe, 0, 60))
  if (mantle) { const o = [[-.09, .81], [-.17, .7], [-.21, .4], [-.225, .03], [.225, .03], [.21, .4], [.17, .7], [.09, .81]]; p.fill(o, folds(mantle, 0, 30)); dark(o) }
  // robe
  const gown = [[-.075, .81], [-.125, .75], [-.115, .55], [-.14, .25], [-.165, .012], [-.08, 0], [0, .012], [.08, 0], [.165, .012], [.14, .25], [.115, .55], [.125, .75], [.075, .81]]
  for (const k of [-1, 1]) p.fill(limb([[k * .03, .01], [k * .06 + turn * .04, -.004]], [.035, .03]), 0x3a2a20)
  p.fill(gown, folds(robe)); dark(gown); if (trim) p.fill([[-.163, .04], [.163, .04], [.166, .012], [.08, 0], [0, .012], [-.08, 0], [-.166, .012]], trim)
  if (stole) for (const k of [-1, 1]) { const o = [[k * .02, .78], [k * .06, .78], [k * .055, .22], [k * .015, .22]]; p.fill(o, stole); dark(o, .004); for (const y of [.3, .5, .68]) p.place(k * .037, y, .034, q => CHARGES.crosslet(q, 'argent')) }
  if (girdle) { p.fill(limb([[-.115, .575], [0, .56], [.115, .575]], [.02, .02]), girdle); p.line([[.02, .565], [.03, .4], [.024, .3]], .009, girdle) }
  if (mantle) for (const k of [-1, 1]) { const o = [[k * .07, .81], [k * .15, .73], [k * .2, .4], [k * .222, .03], [k * .15, .03], [k * .13, .42], [k * .085, .72]]; p.fill(o, folds(mantle, 0, 44)); p.line([[k * .068, .8], [k * .085, .72], [k * .13, .42], [k * .15, .03]], .02, lining); dark(o, .005) }
  if (collar) { const o = [[-.085, .815], [-.15, .73], [-.08, .68], [0, .655], [.08, .68], [.15, .73], [.085, .815]]; p.fill(o, collar === 'ermine' ? 'argent' : folds(collar, 0, 50)); if (collar === 'ermine') for (const [x, y] of [[-.1, .73], [-.05, .7], [0, .69], [.05, .7], [.1, .73], [-.06, .76], [.06, .76]]) p.place(x, y, .028, q => CHARGES.ermine(q, 'sable')); dark(o, .005) }
  // arms and what they hold
  for (const [k, what] of [[-1, left], [1, right]]) {
    const up = what === 'bless', wrist = up ? [k * .15, .74] : /crozier|cross|sceptre|sword/.test(what) ? [k * .17, .6] : what ? [k * .06, .615] : [k * .035, .56], sleeve = limb([[k * .105, .76], [k * .145, .64], [k * (up ? .175 : .1), up ? .66 : .59], wrist], [.06, .08, .08, .062])
    const pole = (top, c = 'or') => p.line([[wrist[0], .02], [wrist[0], top]], .014, c)
    if (what === 'crozier') { pole(.93); p.line(Array.from({ length: 16 }, (_, i) => { const a = Math.PI - i * .38, r = .052 * (1 - i * .042); return [wrist[0] - k * .045 - k * r * Math.cos(a), .95 + r * Math.sin(a)] }), .013, 'or') }
    if (what === 'cross') { pole(1.0); p.line([[wrist[0] - .05, .94], [wrist[0] + .05, .94]], .014, 'or'); p.line([[wrist[0] - .035, .97], [wrist[0] + .035, .97]], .012, 'or') }
    if (what === 'sceptre') { p.line([[wrist[0], .52], [wrist[0] + k * .02, .86]], .013, 'or'); p.place(wrist[0] + k * .021, .885, .06, q => CHARGES.fleur(q, 'or')) }
    if (what === 'sword') { p.line([[wrist[0], .6], [wrist[0] + k * .02, .98]], .018, 'steel'); p.line([[wrist[0] - .04, .635], [wrist[0] + .04, .63]], .012, 'or') }
    if (what === 'book') { p.place(k * .035, .655, .13, q => CHARGES.book(q, WHITE)) }
    if (what === 'scroll') { p.fill(limb([[k * .02, .7], [k * .05, .62], [k * .03, .48]], [.06, .07, .06]), WHITE); for (let i = 0; i < 6; i++) p.line([[k * .01, .68 - i * .03], [k * .06, .675 - i * .03]], .004, LEAD, { share: .6 }) }
    p.fill(sleeve, folds(robe, 0, 60)); dark(sleeve, .005)
    const hand = up ? [wrist[0], wrist[1] + .03] : wrist; p.fill(oval(...hand, .02, .024), flesh(hand[0], 1)); if (up) for (const d of [-.007, .007]) p.line([[hand[0] + d, hand[1] + .01], [hand[0] + d, hand[1] + .05]], .009, 0xe9c49c)
    if (what === 'child') { const c = k * .075, o = limb([[c + k * .035, .59], [c + k * .01, .67], [c, .755]], [.075, .09, .06]); p.fill(o, folds(WHITE, 0, 90)); dark(o, .005); p.fill(oval(c, .805, .055), 'or'); dark(oval(c, .805, .055), .005); p.fill(oval(c, .803, .036, .038), 0x9a6a34); p.fill(oval(c, .796, .03, .034), flesh(c, 1)); for (const d of [-.011, .011]) p.line([[c + d - .005, .8], [c + d + .005, .8]], .006, LEAD); p.line([[c - .007, .779], [c + .007, .779]], .005, 0x9a4a40); p.line([[c - k * .03, .72], [c - k * .075, .75]], .02, flesh(c, 1)); p.fill(limb([[k * .165, .64], [k * .11, .6], [k * .04, .6]], [.08, .075, .05]), folds(robe, 0, 60)); p.fill(oval(k * .035, .6, .02, .018), flesh(k * .035, 1)) }
    if (what === 'pen') p.line([[wrist[0], wrist[1]], [wrist[0] + k * .04, wrist[1] + .1]], .012, WHITE)
    if (what === 'dove') p.place(k * .1, .67, .11, q => CHARGES.martlet(q, WHITE), k)
  }
  // head
  p.fill(limb([[0, .8], [hx, .85]], [.05, .045]), 0xcf9f78); const face = oval(hx, hy, .046, .06)
  if (head !== 'veil' && head !== 'cowl') p.fill(oval(hx - turn * .008, hy + .012, .055, .062), hair)
  p.fill(face, flesh(hx, turn || 1)); if (beard) p.fill(limb([[hx + turn * .01, hy - .03], [hx + turn * .012, hy - .05 - beard]], [.082, .02]), folds(hair, 0, 160, .25))
  const eye = hx + turn * .016; for (const k of [-1, 1]) { p.line([[eye + k * .018 - .009, hy + .012], [eye + k * .018 + .009, hy + .012]], .0065, LEAD); p.line([[eye + k * .018 - .012, hy + .024], [eye + k * .018 + .012, hy + .024]], .004, hair) }
  p.line([[eye + turn * .002, hy + .008], [eye + turn * .009, hy - .012], [eye, hy - .015]], .004, 0x8a5a40); p.line([[eye - .012, hy - .027], [eye + .012, hy - .027]], .005, 0x9a4a40)
  if (head === 'tonsure' || !head) p.fill(limb([[hx - .05, hy + .012], [hx - .035, hy + .052], [hx, hy + .06], [hx + .035, hy + .052], [hx + .05, hy + .012]], [.016, .018, head ? .012 : .03, .018, .016]), hair)
  if (head === 'cowl') { p.line([[hx - .05, hy - .04], [hx - .052, hy + .03], [hx, hy + .066], [hx + .052, hy + .03], [hx + .05, hy - .04]], .02, folds(robe, 0, 70)) }
  if (head === 'veil') p.line([[hx - .046, hy - .05], [hx - .048, hy + .03], [hx, hy + .06], [hx + .048, hy + .03], [hx + .046, hy - .05]], .02, WHITE)
  if (head === 'mitre') { const o = [[hx - .052, hy + .035], [hx - .062, hy + .09], [hx, hy + .16], [hx + .062, hy + .09], [hx + .052, hy + .035]]; p.fill(o, WHITE); p.fill(box(hx - .053, hy + .034, hx + .053, hy + .05), 'or'); p.fill(box(hx - .007, hy + .04, hx + .007, hy + .145), 'or'); dark(o, .005) }
  if (head === 'crown') p.place(hx, hy + .078, .11, q => { CHARGES.crown(q, 'or'); q.line([[-.42, -.3], [.42, -.3], [.48, .2], [.3, 0], [.2, .3], [.08, 0], [0, .38], [-.08, 0], [-.2, .3], [-.3, 0], [-.48, .2]], .06, LEAD, { closed: true, share: .7 }) })
  if (head === 'hat') { p.fill(oval(hx, hy + .045, .1, .018), 'gules'); p.fill(oval(hx, hy + .06, .05, .026), 'gules'); for (const k of [-1, 1]) p.line([[hx + k * .085, hy + .04], [hx + k * .09, hy - .06], [hx + k * .08, hy - .1]], .008, 'gules') }
  if (head === 'helm') { p.fill([[hx - .056, hy], [hx - .05, hy + .06], [hx, hy + .1], [hx + .05, hy + .06], [hx + .056, hy]], 'steel') ; dark([[hx - .056, hy], [hx - .05, hy + .06], [hx, hy + .1], [hx + .05, hy + .06], [hx + .056, hy]], .005) }
}

// ---- panels ---------------------------------------------------------------------------------------------------------------

const leadline = (p, points, w = .011) => p.line(points, w, LEAD)
/** White glass with a cross-hatching of yellow stain. */
export function hatched(p, x0, y0, x1, y1, pitch = .03) {
  measures({ pitch }, .0001, 100000)
  p.fill(box(x0, y0, x1, y1), WHITE); for (let x = x0 + pitch / 2; x < x1; x += pitch) p.line([[x, y0], [x, y1]], pitch * .32, STAIN, { share: .8 }); for (let y = y0 + pitch / 2; y < y1; y += pitch) p.line([[x0, y], [x1, y]], pitch * .32, STAIN, { share: .8 })
}
/** Upright borders of white and yellow glass with lead ties. Returns the width they take. */
export function borders(p, { width = p.w * .12, tie = .3, a = WHITE, b = STAIN } = {}) {
  measures({ width })
  measures({ tie }, .0001, 100000)
  for (const k of [0, 1]) { const X = t => k ? p.w - t : t; p.fill(box(X(0), 0, X(width), p.h), b); p.fill(box(X(width * .28), 0, X(width * .72), p.h), a); leadline(p, [[X(width), 0], [X(width), p.h]]); for (let y = tie / 2; y < p.h; y += tie) leadline(p, [[X(0), y], [X(width), y]], .008) }
  return width
}
/** Little white tabernacle that stands over a figure, its middle at x and its foot at y. */
export function canopy(p, x, y, w, h) {
  const c = (a, b) => { const s = rgb(WHITE); return s.map(v => v * (a > x ? .84 : 1)) }, u = w / 2, o = [[-1, 0], [-.72, .1], [-.5, 0], [-.25, .12], [0, 0], [.25, .12], [.5, 0], [.72, .1], [1, 0], [1, .3], [.55, .42], [.5, .46], [.1, .86], [.03, 1], [-.03, 1], [-.1, .86], [-.5, .46], [-.55, .42], [-1, .3]].map(([a, b]) => [x + a * u, y + b * h])
  p.fill(o, c); p.line(o, .006, LEAD, { closed: true, share: .7 }); for (const k of [-.98, -.5, .5, .98]) { p.fill([[x + k * u - .012, y + h * .3], [x + k * u + .012, y + h * .3], [x + k * u, y + h * .62]], c); p.line([[x + k * u, y + h * .02], [x + k * u, y + h * .34]], .004, LEAD, { share: .5 }) }
  p.line([[x - u, y + h * .3], [x + u, y + h * .3]], .005, LEAD, { share: .6 }); p.fill(oval(x, y + h * 1.0, .012), c)
}
/** Figure in a niche with a canopy: `top` is the share of the height that belongs to the cusped head of the light. */
export function figurePanel(p, who, { ground = 0x3f69a6, above = 0x7f93b4, pedestal = 0x7d6358, top = .2, name = true } = {}) {
  const b = borders(p), x0 = b, x1 = p.w - b, m = p.w / 2, y1 = p.h * (1 - top), foot = p.h * .085
  hatched(p, x0, 0, x1, y1, p.w * .055); p.fill(box(0, y1, p.w, p.h), above); canopy(p, m, y1 - p.h * .012, p.w * .8, p.h * top * .92)
  const n = p.w * .06, niche = [[x0 + n, foot], [x1 - n, foot], [x1 - n, y1 - p.h * .075], [m + p.w * .1, y1 - p.h * .03], [m, y1 - p.h * .02], [m - p.w * .1, y1 - p.h * .03], [x0 + n, y1 - p.h * .075]], g = tint(ground)
  p.fill(niche, (x, y) => g.map(v => v * (.86 + .22 * y / y1 + .05 * Math.sin(x * 90 + y * 31)))); p.line(niche, .009, LEAD, { closed: true })
  p.fill(box(x0 + n, p.h * .012, x1 - n, foot), pedestal); p.fill(box(x0 + n * .6, foot - .012, x1 - n * .6, foot + .006), 0xb9a48c); if (name) for (let i = 0; i < 9; i++) p.line([[x0 + n * 1.8 + i * (x1 - x0 - n * 3.6) / 9, p.h * .035], [x0 + n * 1.8 + (i + .55) * (x1 - x0 - n * 3.6) / 9, p.h * .035 + (i % 3 ? .012 : 0)]], .006, WHITE, { share: .8 })
  const tall = Math.min(y1 - p.h * .06 - foot, (x1 - x0 - 2 * n) / .4); p.place(m, foot + .008, tall * (who.head === 'mitre' ? .9 : .95), q => figure(q, who)); for (const t of [.36, .66]) for (const [a, c] of [[x0, x0 + n], [x1 - n, x1]]) leadline(p, [[a, y1 * t], [c, y1 * t]], .007)
}
/** Shield on hatched glass with helm, mantling and crest over it. */
export function armsPanel(p, spec, { helm = true, crest = 'lion', at = .5, cap = 0, metal = 'steel' } = {}) {
  const b = borders(p), x0 = b, x1 = p.w - b, m = p.w / 2, w = Math.min((x1 - x0) * .8, p.h * (helm ? .4 : .6)), y = p.h * at - (helm ? w * .3 : 0); hatched(p, x0, 0, x1, p.h, p.w * .055)
  if (cap) p.fill(box(0, p.h * (1 - cap), p.w, p.h), 0x8aa0be)
  leadline(p, [[x0, y + w * .62], [x1, y + w * .62]]); leadline(p, [[x0, y - w * .64], [x1, y - w * .64]])
  for (const k of [-1, 1]) { p.line([[m + k * w * .52, y + w * .58], [m + k * w * .6, y + w * .3], [m + k * w * .54, y], [m + k * w * .6, y - w * .3]], w * .03, 'or'); p.fill(oval(m + k * w * .6, y - w * .36, w * .035, w * .06), 'or') }
  shieldOf(p, spec, m, y, w)
  if (helm) p.place(m, y + w * .6, w, q => {
    for (const k of [-1, 1]) for (const o of [[[k * .06, .34], [k * .3, .42], [k * .44, .26], [k * .3, .2]], [[k * .1, .24], [k * .34, .22], [k * .5, .08], [k * .38, .02]], [[k * .12, .14], [k * .26, .06], [k * .4, -.02 + .04]]]) { const l = limb(o, [.05, .13, .07, .02]); q.fill(l, k > 0 ? 0xdfe3e6 : WHITE); q.line(l, .012, 'steel', { closed: true }) }
    q.fill([[-.13, .02], [.13, .02], [.1, .12], [.12, .3], [0, .4], [-.12, .3], [-.1, .12]], metal); q.fill(oval(-.02, .24, .075, .05), 0x4a5a6e); for (let i = -1; i < 2; i++) q.line([[-.02 + i * .035, .2], [-.02 + i * .035, .28]], .008, 'steel'); q.line([[-.12, .4], [.12, .4]], .035, 'or')
    if (crest) q.place(0, .42 + .15, .32, c => (CHARGES[crest] ?? bad('crest', crest))(c, 'argent'))
  })
}
/** Lozenge quarries, each with a mark in outline, inside a border of coloured leaves. `tones` colours the quarries by turns. */
export function quarryPanel(p, { pitch = .16, tones = [0xdfe4da, 0xd6ddd6], sign = 'quatrefoil', signs = [0xb9b49a], strewn, border = [0x9c1f2a, 0x2c8544, 0xf0c02e], width = p.w * .13 } = {}) {
  measures({ pitch }, .0001, 100000)
  const w = pitch, h = pitch * 1.45, m = p.w / 2, nx = Math.ceil(m / w) + 1, ny = Math.ceil(p.h / h) + 1, off = p.h % h / 2
  for (let j = -1; j < ny * 2; j++) for (let i = -nx; i <= nx; i++) {
    const x = m + (i + (j % 2 ? .5 : 0)) * w, y = off + j * h / 2, q = hash(i + 9, j + 5), o = [[x, y - h / 2], [x + w / 2, y], [x, y + h / 2], [x - w / 2, y]], c = tint(tones[(((i + j) % tones.length) + tones.length) % tones.length]); p.fill(o, () => c.map(v => v * (.88 + q * .2)))
    const special = strewn && (i * 3 + j * 5 + 90) % 7 === 0; if (sign || special) p.place(x, y, special ? w * .62 : w * .42, r => special ? CHARGES[strewn[0]](r, strewn[1]) : CHARGES[sign](r, signs[(j + 20) % signs.length], tones[0]))
    p.line(o, .007, LEAD, { closed: true })
  }
  if (width) for (const k of [0, 1]) { const X = t => k ? p.w - t : t, n = Math.round(p.h / (width * 1.5)), s = p.h / n; p.fill(box(X(0), 0, X(width), p.h), border[0]); for (let i = 0; i < n; i++) { p.place(X(width / 2), (i + .5) * s, width * .95, q => { q.fill(limb([[-.1, -.62], [.12, -.2], [-.1, .2], [.1, .62]], [.07, .07, .07]), border[2]); for (const t of [-1, 1]) q.fill(limb([[0, t * .1], [t * .2, t * .3], [t * .34, t * .16]], [.05, .3, .04]), i % 2 ? border[1] : border[2]) }); leadline(p, [[X(0), i * s], [X(width), i * s]], .006) } leadline(p, [[X(width), 0], [X(width), p.h]], .01); leadline(p, [[X(.004), 0], [X(.004), p.h]], .008) }
}
/** Round light of the tracery: a shield on leaves. */
export function eyePanel(p, spec, { leaf = 0x2f8a46, ground = WHITE, count = 8 } = {}) {
  counts({ count })
  const m = p.w / 2, r = m; p.fill(box(0, 0, p.w, p.h), ground); for (let i = 0; i < count; i++) { const a = i / count * TAU + Math.PI / 2, d = [Math.cos(a), Math.sin(a)], o = limb([.3, .62, .98].map(t => [m + d[0] * r * t, m + d[1] * r * t]), [r * .16, r * .42, r * .26]); p.fill(o, leaf); p.line(o, r * .03, LEAD, { closed: true }); p.line([.3, .9].map(t => [m + d[0] * r * t, m + d[1] * r * t]), r * .03, LEAD, { share: .6 }) }
  shieldOf(p, spec, m, m, r * .92)
}
/** Unevenness of old glass and paint that has gathered along the leads. */
export function mellow(p, seed = 1, amount = .1) {
  const { nx, ny, data } = p, s = p.scale, n = (x, y) => { const i = Math.floor(x), j = Math.floor(y), u = x - i, v = y - j, q = (a, b) => hash(i + a + seed * 57, j + b); return mix(mix(q(0, 0), q(1, 0), u), mix(q(0, 1), q(1, 1), u), v) }
  for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) { const x = i / s, y = j / s, f = 1 + (n(x * 14, y * 5) - .5) * amount * 1.6 + (n(x * 90, y * 60) - .5) * amount, k = (j * nx + i) * 4; for (let c = 0; c < 3; c++) data[k + c] = clamp(data[k + c] * f, 0, 255) }
  return p
}

// ---- pictures on one sheet, and panes that show them ------------------------------------------------------------------------

/** Places pictures `{ name: { w, h, scale?, paint } }` on one sheet. Returns its size in pixels and the place of every picture. */
export function glassSheet(pictures, { scale = 256, gap = 8 } = {}) {
  measures({ scale }, .0001, 16384)
  counts({ gap }, 0, 4096)
  gap = Math.max(8, Math.ceil(gap / 8) * 8) // whole pixels and a free bleed at every `coarse`
  const list = Object.entries(pictures).map(([name, c]) => ({ name, ...c, nx: Math.ceil(c.w * (c.scale ?? scale) / 8) * 8, ny: Math.ceil(c.h * (c.scale ?? scale) / 8) * 8 })).sort((a, b) => b.ny - a.ny || b.nx - a.nx)
  for (let width = 256; width <= 8192; width *= 2) {
    let x = 0, y = 0, row = 0; for (const c of list) { if (x + c.nx + gap > width) { x = 0; y += row; row = 0 } c.x = x + gap / 2; c.y = y + gap / 2; x += c.nx + gap; row = Math.max(row, c.ny + gap) }
    const height = Math.ceil((y + row) / 256) * 256; if (height > width || list.some(c => c.nx + gap > width)) continue
    return { width, height, cells: Object.fromEntries(list.map(c => [c.name, { ...c, uv: [c.x / width, c.y / height, (c.x + c.nx) / width, (c.y + c.ny) / height] }])) }
  }
  throw new RangeError('the pictures do not fit on one sheet')
}
/** Paints a sheet, one picture at a time, `coarse` times smaller if asked. Returns a texture without repetition. */
export function* paintSheet({ width, height, cells }, { coarse = 1 } = {}) {
  if (![1, 2, 4].includes(coarse)) throw new RangeError('coarse must be 1, 2 or 4')
  const n = width / coarse, data = new Uint8Array(n * height / coarse * 4).fill(255)
  for (const c of Object.values(cells)) {
    const nx = c.nx / coarse, ny = c.ny / coarse, p = new Painting(c.w, c.h, nx / c.w); p.nx = nx; p.ny = ny; p.data = new Uint8Array(nx * ny * 4).fill(255); p.frame = [1, ny / p.scale / c.h, 0, 0]; const steps = c.paint(p); if (typeof steps?.next === 'function') yield* steps
    const g = 4 / coarse; for (let j = -g; j < ny + g; j++) for (let i = -g; i < nx + g; i++) { const a = (clamp(j, 0, ny - 1) * nx + clamp(i, 0, nx - 1)) * 4, b = ((c.y / coarse + j) * n + c.x / coarse + i) * 4; for (let k = 0; k < 3; k++) data[b + k] = p.data[a + k] }
    yield
  }
  const t = new DataTexture(data, n, height / coarse); t.colorSpace = SRGBColorSpace; t.magFilter = LinearFilter; t.minFilter = LinearMipmapLinearFilter; t.generateMipmaps = true; t.anisotropy = 8; t.needsUpdate = true
  return t
}
/** Flat pane s0..s1, y0..y1 at depth d that shows one picture of a sheet; `back` turns it to the room behind the front. */
export function pane(mesh, f, [s0, y0, s1, y1], { uv: [u0, v0, u1, v1] }, { d = 0, back = false, zone = 'glass', outline } = {}) {
  measures({ d })
  const o = outline ?? box(s0, y0, s1, y1), u = s => { const t = (s - s0) / (s1 - s0); return mix(u0, u1, back ? 1 - t : t) }, v = y => mix(v0, v1, (y - y0) / (y1 - y0))
  const q = o.map(([s, y]) => ({ p: f.at(s, y, d), t: [u(s), v(y)] })), nrm = q[1].p.clone().sub(q[0].p).cross(q[2].p.clone().sub(q[0].p)).normalize(); if (back) nrm.negate()
  for (let i = 1; i < q.length - 1; i++) { const t = back ? [q[0], q[i + 1], q[i]] : [q[0], q[i], q[i + 1]]; mesh.tri(zone, t.map(e => e.p), [nrm, nrm, nrm], t.map(e => e.t)) }
}
/**
 * Fills the lights and foils that traceryWindow() returned with pictures. `pick` gets `{ col, row, cols, rows }` or `{ eye }`,
 * counted from the left as seen by the viewer and from the bottom, and names a picture or returns null for none.
 */
export function glaze(mesh, f, grid, sheet, pick, { back = false, d = 0, zone = 'glass', overlap = .02 } = {}) {
  measures({ d, overlap })
  const at = name => sheet.cells[name] ?? bad('picture', name)
  for (const l of grid.lights) { const name = pick({ col: back ? l.cols - 1 - l.col : l.col, row: l.row, cols: l.cols, rows: l.rows }); if (name) pane(mesh, f, [l.s0 - overlap, l.y0 - overlap, l.s1 + overlap, l.y1 + overlap], at(name), { d, back, zone }) }
  grid.eyes.forEach(([x, y, r], eye) => { const name = pick({ eye }), k = back ? -.004 : .004; if (name) pane(mesh, f, [x - r, y - r, x + r, y + r], at(name), { d: d + k, back, zone, outline: oval(x, y, r * 1.03) }) })
}
