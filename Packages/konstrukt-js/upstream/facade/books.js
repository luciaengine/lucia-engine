import { counts, measures } from '../limits.js'
import { noiseField, tileMaps } from './finishes.js'
import { draw } from './drapery.js'

/** Number of columns and rows in the sheet of `bindingMaps`. */
const COLS = 8, ROWS = 4, BACK = .72
/**
 * A row of bound books on a shelf from s0 to s1, standing at y with their backs at depth `d`. Volumes of one work share size and binding.
 * `height` and `thick` give smallest and largest measures in metres, `sets` the most volumes of a work, `space` the share of empty places,
 * `tidy` 1 fills the shelf upright and flush, 0 lets heights, depths and slopes wander. Zones: `binding` with `bindingMaps`, `pages`.
 * Returns the number of books.
 */
export function bookRow(mesh, frame, s0, s1, y, { height = [.18, .27], thick = [.018, .05], depth = .18, d = 0, sets = 9, space = 0, tidy = .8, seed = 1, zone = 'binding', pages = 'pages', bindings = null } = {}) {
  counts({ sets }, 0, 10000)
  measures({ depth, d, space, tidy })
  if (!(s1 > s0)) throw new RangeError('A shelf needs a width')
  if (!(height[0] > 0 && height[1] >= height[0] && thick[0] > .003 && thick[1] >= thick[0])) throw new RangeError('Books need a height and a thickness')
  let s = s0, k = 0, work = 0, count = 0; const r = n => draw(++k, seed * 977 + n)
  while (s < s1 - thick[0] * .6) {
    const volumes = 1 + Math.floor(r(1) ** 1.6 * sets), t = thick[0] + (thick[1] - thick[0]) * r(2) ** 1.3, h = height[0] + (height[1] - height[0]) * r(3), kind = bindings ? bindings[Math.floor(r(4) * bindings.length)] : Math.floor(r(4) * COLS * ROWS), back = (1 - tidy) * r(5) * .05; work++
    for (let i = 0; i < volumes && s < s1 - thick[0] * .6; i++) {
      let w = t * (.92 + r(6) * .16); if (space && r(7) < space) { s += w; continue }
      if (s + w > s1) w = s1 - s
      const lean = tidy < 1 && r(8) > .5 + tidy * .5 && i === volumes - 1 ? Math.min(.16, (s1 - s - w) / h) * r(9) : 0
      book(mesh, frame, s, y, w - .0012, h, depth - back, d - back, kind % (COLS * ROWS), lean, zone, pages); s += w + lean * h; count++
    }
  }
  return count
}
/** One book seen from the back: round back with joints, boards that stand over the pages, top edge. */
function book(mesh, f, s, y, w, h, deep, d, kind, lean, zone, pages) {
  const P = (a, b, c) => f.at(s + a + lean * b, y + b, d + c), bulge = Math.min(.012, w * .3), n = w > .03 ? 6 : 4, cu = (kind % COLS) / COLS, cv = Math.floor(kind / COLS) / ROWS, back = [], normal = []
  const U = q => cu + (.03 + .66 * q) / COLS, V = q => cv + (.02 + .96 * q) / ROWS, at = (a, b) => [cu + (BACK + .04 + .2 * a) / COLS, V(b)], out = P(0, 0, 1).sub(P(0, 0, 0)).normalize(), side = P(1, 0, 0).sub(P(0, 0, 0)).normalize(), up = side.clone().cross(out).negate()
  for (let i = 0; i <= n; i++) { const g = Math.PI * (i / n - .5); back.push([w / 2 + w / 2 * Math.sin(g), bulge * Math.cos(g) - bulge]); normal.push(side.clone().multiplyScalar(Math.sin(g) * .85).addScaledVector(out, .35 + Math.cos(g)).normalize()) }
  const quad = (z, p, no, uv) => { for (const t of [[0, 1, 2], [0, 2, 3]]) mesh.tri(z, t.map(i => p[i]), t.map(i => Array.isArray(no) ? no[i] : no), t.map(i => uv[i])) }
  for (let i = 0; i < n; i++) { const [a, b] = [back[i], back[i + 1]]; quad(zone, [P(a[0], 0, a[1]), P(b[0], 0, b[1]), P(b[0], h, b[1]), P(a[0], h, a[1])], [normal[i], normal[i + 1], normal[i + 1], normal[i]], [[U(i / n), V(0)], [U((i + 1) / n), V(0)], [U((i + 1) / n), V(1)], [U(i / n), V(1)]]) }
  if (up.y < 0) up.negate()
  const c = Math.min(.003, w * .14), z0 = -deep, z1 = -bulge, low = h - .004, one = (a, b) => quad(zone, [P(a, h, z1), P(b, h, z1), P(b, h, z0), P(a, h, z0)], up, [at(0, .2), at(.1, .2), at(.1, .8), at(0, .8)])
  one(0, c); one(w - c, w); quad(pages, [P(c, low, z1), P(w - c, low, z1), P(w - c, low, z0), P(c, low, z0)], up, [[0, 0], [w, 0], [w, deep], [0, deep]])
  for (let i = 0; i < n; i++) mesh.tri(zone, [P(w / 2, h, -bulge), P(back[i][0], h, back[i][1]), P(back[i + 1][0], h, back[i + 1][1])], [up, up, up], [at(.5, .5), at(.4, .6), at(.6, .6)])
  for (const [a, no] of [[0, side.clone().negate()], [w, side]]) { const q = [P(a, 0, z0), P(a, 0, z1), P(a, h, z1), P(a, h, z0)]; quad(zone, a ? [q[1], q[0], q[3], q[2]] : q, no, a ? [at(1, 0), at(0, 0), at(0, 1), at(1, 1)] : [at(0, 0), at(1, 0), at(1, 1), at(0, 1)]) }
}
/**
 * Maps of 32 bindings for the zone `binding`: calf, morocco in several colours and vellum with raised bands, gilt lines and flowers and
 * lettering pieces. `leathers` are pairs of an sRGB colour and its share. Returns the parameters of a MeshStandardMaterial; one sheet of U and V.
 */
export const bindingMaps = ({ size = 1024, ...options } = {}) => tileMaps(size, 1, 1, bindingPaint(options))
/** The paint behind `bindingMaps`, for `tileMaps` or `tileSteps`. */
export function bindingPaint({ seed = 4, gold = 0xc9a24a, leathers = [[0x6b4023, 4], [0x7d2420, 5], [0x24482f, 3], [0x23345c, 2], [0xe0d3b0, 4], [0x8a5a2c, 2], [0x3d2418, 2], [0xa8672c, 1]] } = {}) {
  const rgb = c => [c >> 16 & 255, c >> 8 & 255, c & 255], all = leathers.flatMap(([c, n]) => Array(n).fill(c)), a = noiseField(seed), G = rgb(gold)
  const books = Array.from({ length: COLS * ROWS }, (_, i) => { const q = k => draw(i, seed * 61 + k), c = all[Math.floor(((i * .618034 + q(1) * .2) % 1) * all.length)], pale = (c >> 16) > 190; return { c: rgb(c), pale, bands: 4 + Math.floor(q(2) * 3), rich: q(3), label: rgb([0x7a1c18, 0x1f1a17, 0x2c4a35][Math.floor(q(4) * 3)]), second: q(5) > .45, flower: Math.floor(q(6) * 3), wear: q(7) } })
  return (u, v) => {
    const cx = u * COLS, cy = v * ROWS, b = books[Math.floor(cy) * COLS + Math.floor(cx)], x = cx % 1, y = ((cy % 1) - .02) / .96, n = a(u, v, 60) * .5 + a(u, v, 23) * .3 + a(u, v, 7) * .2
    let col = b.c.map(c => c * (.78 + n * .44)), z = n * .0016, rough = .42 + n * .22
    if (x < BACK) {
      const q = (x - .03) / .66, p = y * (b.bands + 1), field = Math.floor(p), f = p - field, near = Math.min(f, 1 - f) / (b.bands + 1), inner = field > 0 && field < b.bands + 1 && p > .5 && p < b.bands + .5
      const band = inner ? Math.max(0, 1 - near / .011) : 0; z += band * .0055; const edge = Math.min(q, 1 - q)
      // Rubbed joints and band tops, then gold that has worn off here and there.
      col = col.map(c => c * (1 + band * .16 + (edge < .1 ? .14 * b.wear : 0))); let gilt = 0
      if (b.rich > .15 && Math.abs(near - .019) < .0032) gilt = 1; if (y < .025 && y > .012 || y > .975 && y < .988) gilt = 1
      const tag = field === b.bands - 1 || b.second && field === b.bands - 2, X = (q - .5) * 2, Y = (f - .5) * 2
      if (tag && near > .026) { col = b.label.map(c => c * (.85 + n * .3)); rough = .4; const row = Math.abs(Y) < .5 && Math.abs((Y * 3.4 + 9) % 1 - .5) < .24, word = Math.abs(X) < .62 && draw(Math.floor(q * 26), field * 7 + Math.floor(Y * 3.4 + 9) * 13 + Math.floor(cx) * 5) > .3; if (row && word) gilt = .9 }
      else if (b.rich > .45 && near > .024) { const r = Math.hypot(X * 1.05, Y * .9), g = Math.atan2(Y, X), k = b.flower === 0 ? .32 + .16 * Math.cos(g * 4) : b.flower === 1 ? .28 + .2 * Math.abs(Math.cos(g * 3)) : .42 * Math.abs(Math.cos(g * 2)) + .08; if (r < k && r > k * .45 || r < .08) gilt = 1; if (b.rich > .7 && Math.abs(X) > .62 && Math.abs(Y) > .5 && Math.hypot(Math.abs(X) - .8, Math.abs(Y) - .74) < .15) gilt = 1 }
      gilt *= Math.min(1, Math.max(0, 1.25 - Math.abs(a(u, v, 41) - .5) * 2.6 * (.5 + b.wear))); col = col.map((c, i) => c + (G[i] * (.85 + n * .3) - c) * gilt); rough += (.3 - rough) * gilt
    }
    return [...col, z, rough]
  }
}
