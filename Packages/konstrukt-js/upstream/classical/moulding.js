import { measures } from '../limits.js'
const RAD = Math.PI
/**
 * Section of a moulding from the foot at the wall to its top as [offset, height] points.
 * A step is [x, y] for a straight line or a named curve to that point: ['recta', x, y], ['reversa', x, y], ['ovolo', x, y], ['cove', x, y] or ['torus', x, y, bulge].
 */
export function moulding(start, ...steps) {
  const out = [[...start]], K = .56
  const curve = (p, a, b, q, n) => { for (let i = 1; i <= n; i++) { const t = i / n, u = 1 - t; out.push([0, 1].map(k => u ** 3 * p[k] + 3 * u * u * t * a[k] + 3 * u * t * t * b[k] + t ** 3 * q[k])) } }
  for (const step of [start, ...steps]) if (!step.filter(v => typeof v !== 'string').every(Number.isFinite)) throw new RangeError('A moulding needs finite points.')
  for (const s of steps) {
    if (typeof s[0] === 'number') { out.push([...s]); continue }
    const [kind, x, y, bulge = .01] = s, p = out.at(-1), dx = x - p[0], dy = y - p[1], q = [x, y]
    if (kind === 'recta') curve(p, [p[0] + dx * K, p[1]], [x - dx * K, y], q, 9)
    else if (kind === 'reversa') curve(p, [p[0], p[1] + dy * K], [x, y - dy * K], q, 9)
    else if (kind === 'ovolo') curve(p, [p[0] + dx * K, p[1]], [x, y - dy * K], q, 6)
    else if (kind === 'cove') curve(p, [p[0], p[1] + dy * K], [x - dx * K, y], q, 6)
    else if (kind === 'torus') for (let i = 1; i <= 8; i++) { const a = RAD * i / 8; out.push([p[0] + dx * i / 8 + bulge * Math.sin(a), p[1] + dy * (1 - Math.cos(a)) / 2]) }
    else throw new RangeError('Unknown moulding ' + kind)
  }
  return out
}
const ring = (r, y0, y1, b, n = 8) => Array.from({ length: n + 1 }, (_, i) => [r + b * Math.sin(RAD * i / n), y0 + (y1 - y0) * (1 - Math.cos(RAD * i / n)) / 2])
const check = (...v) => { if (!v.every(x => x > 0)) throw new RangeError('Orders need positive sizes.') }

/** Section of an attic base above its square plinth, from y = 0 to `height`; `radius` is that of the shaft. */
export function atticBase(radius, height = radius * .73) {
  measures({ radius, height })
  check(radius, height); const r = radius, y = t => height * t
  return [[r * .9, 0], ...ring(r * 1.2, 0, y(.36), r * .19), [r * 1.2, y(.42)], [r * 1.12, y(.5)], [r * 1.1, y(.6)], [r * 1.16, y(.68)], ...ring(r * 1.08, y(.7), y(.92), r * .11), [r * 1.06, y(.96)], [r, y(1)]]
}
/** Section of a shaft with entasis: straight in the lower third, `taper` times the radius at the neck, an astragal on top. */
export function shaft(radius, height, { taper = .85 } = {}) {
  measures({ radius, height, taper })
  check(radius, height, taper); if (height < radius) throw new RangeError('The shaft is too short.')
  const r = radius, H = height, n = 12, R = t => r * (t < .33 ? 1 : 1 - (1 - taper) * ((t - .33) / .67) ** 1.7), q = r * taper
  return [[r * 1.06, 0], [r * 1.06, r * .08], [r, r * .2], ...Array.from({ length: n }, (_, i) => { const t = (i + 1) / (n + 1); return [R(t), r * .2 + (H - r * .5) * t] }), [q, H - r * .24], [q * 1.05, H - r * .17], ...ring(q * 1.04, H - r * .16, H, r * .09, 6)]
}
/** Section of the turned part of a vase baluster of full `height`; foot and head are square blocks of `width`, see `vaseBaluster`. */
export function vaseProfile(height = .55, width = .2) {
  measures({ height, width })
  check(height, width); const R = width / 2
  return [[.86, .09], ...ring(.8, .09, .15, .14, 6), [.6, .17], [.52, .2], [.58, .225], [.82, .27], [.98, .33], [.99, .385], [.95, .4], [.95, .42], [.86, .45], [.68, .53], [.54, .62], [.46, .72], [.44, .8], ...ring(.46, .81, .845, .12, 5), [.48, .86], [.56, .885], [.76, .91]].map(([a, t]) => [a * R, t * height])
}
