import { counts, measures } from '../limits.js'
const lerp = (a, b, t) => a + (b - a) * t
/** Points on an arc, angles in radians, anticlockwise from the right. */
export function arc(cx, cy, r, from, to, n = Math.max(3, Math.ceil(Math.abs(to - from) / .2)), ry = r) {
  counts({ n }, 1, 16384)
  measures({ cx, cy, r, from, to, ry })
  return Array.from({ length: n + 1 }, (_, i) => { const a = lerp(from, to, i / n); return [cx + r * Math.cos(a), cy + ry * Math.sin(a)] })
}
const mirror = left => [...left, ...left.slice(0, -1).reverse().map(([x, y]) => [-x, y])]
const check = (half, rise) => { if (!(half > 0 && rise > 0)) throw new RangeError('An arch needs a positive span and rise.') }

/**
 * Arch heads, listed from the left springing over the crown to the right one. The middle of the springing line is [0, 0].
 * Two-centred arch. A rise below half the span is drawn as a squeezed equilateral arch.
 */
export function pointedArch(half, rise, n = 20) {
  check(half, rise)
  const k = rise < half ? rise / half : 1, h = rise / k, r = (half * half + h * h) / (2 * half), c = r - half
  const left = arc(c, 0, r, Math.PI, Math.atan2(h, -c), n).map(([x, y]) => [x, y * k])
  left[n] = [0, rise]
  return mirror(left)
}
/** Convex haunches that turn outwards into a drawn-up tip. `turn` is the height of the turn as a share of the rise. */
export function ogeeArch(half, rise, { turn = .7, n = 20 } = {}) {
  check(half, rise)
  if (!(turn > .2 && turn < .95)) throw new RangeError('Set the turn between 0.2 and 0.95.')
  const tx = -half * (1 - turn), ty = rise * turn, dx = tx + half, r = (dx * dx + ty * ty) / (2 * dx), a = Math.PI - Math.atan2(ty, r - dx)
  const low = arc(r - half, 0, r, Math.PI, a, n), dir = [Math.sin(a), -Math.cos(a)]
  const k = Math.min((rise - ty) * .55 / Math.max(dir[1], .2), -tx / Math.max(dir[0], .2) * .8), mx = tx + dir[0] * k, my = ty + dir[1] * k
  for (let i = 1; i <= n; i++) { const t = i / n, u = 1 - t; low.push([u * u * tx + 2 * t * u * mx, u * u * ty + 2 * t * u * my + t * t * rise]) }
  return mirror(low)
}
/** Two round side lobes and a pointed upper one. `cusp` is the reach of the cusps, `height` their level, both as shares. */
export function trefoilArch(half, rise, { cusp = .5, height = .42, n = 12 } = {}) {
  check(half, rise)
  if (!(cusp > .2 && cusp < .9 && height > .1 && height < .8)) throw new RangeError('The cusps lie outside the arch.')
  const cx = -half * cusp, cy = rise * height
  const bulge = (x0, y0, x1, y1, depth) => {                 // arc to the left of the chord
    const l = Math.hypot(x1 - x0, y1 - y0) / 2, r = (l * l + depth * depth) / (2 * depth), nx = (y0 - y1) / (2 * l), ny = (x1 - x0) / (2 * l)
    const mid = Math.atan2(ny, nx), a = Math.asin(Math.min(1, l / r))
    return arc((x0 + x1) / 2 - nx * (r - depth), (y0 + y1) / 2 - ny * (r - depth), r, mid + a, mid - a, n)
  }
  const left = [...bulge(-half, 0, cx, cy, Math.hypot(cx + half, cy) * .24), ...bulge(cx, cy, 0, rise, Math.hypot(cx, rise - cy) * .14).slice(1)]
  for (const p of left) p[0] = Math.max(p[0], -half)         // tall lobes would swell past the jamb
  left[left.length - 1] = [0, rise]
  return mirror(left)
}
/** Closed outline of a trefoil, quatrefoil or cinquefoil. The lobes of radius `lobe` sit at `reach` from the centre. */
export function foil(cx, cy, r, { count = 4, turn = Math.PI / 2, lobe = .5, n = 12 } = {}) {
  counts({ count }, 3, 256)
  measures({ r, turn, lobe })
  const half = Math.PI / count, reach = r * (1 - lobe), q = r * lobe, off = reach * Math.sin(half)
  if (!(count >= 3) || q <= off) throw new RangeError('The lobes of the foil do not meet.')
  const a = Math.PI / 2 + half - Math.acos(off / q), out = []
  for (let i = 0; i < count; i++) { const m = turn + 2 * half * i; out.push(...arc(cx + reach * Math.cos(m), cy + reach * Math.sin(m), q, m - a, m + a, n).slice(0, -1)) }
  return out
}
/** Closed outline of a star. `inner` is the radius of the notches as a share of r. */
export function starOutline(cx, cy, r, { points = 8, inner = .66, turn = Math.PI / 8 } = {}) {
  counts({ points }, 2, 4096)
  measures({ cx, cy, r, inner, turn })
  return Array.from({ length: points * 2 }, (_, i) => { const q = i % 2 ? r * inner : r, a = turn + i * Math.PI / points; return [cx + q * Math.cos(a), cy + q * Math.sin(a)] })
}
export const heads = { pointed: pointedArch, ogee: ogeeArch, trefoil: trefoilArch }
