// The rotating wheel and the swept contact both use this developed
// mould. Lateral coordinates are fractions of the half width. Travel
// is in pitches, so the profile can be scaled to another wheel.
export const wheelRadius = .427
export const halfWidth = .159
export const repeats = 24
export const pitchAngle = Math.PI * 2 / repeats
export const pitchLength = wheelRadius * pitchAngle
export const stagger = .43
export const chevron = (a, side) => a * (.56 + .227 * a) - (side > 0 ? stagger : 0)

// A wide road tyre: four grooves run round it, fine sipes cut the ribs and
// open slots part the shoulder blocks. The share of full tread height at a
// fraction of the half width, in pitches around the wheel.
export const roadGrooves = [.2, .57]
export function roadTread(u, cycle) {
  const a = Math.abs(u), side = u < 0 ? 0 : .5
  const ramp = (x, from, to) => Math.min(1, Math.max(0, (x - from) / (to - from)))
  let h = Math.min(ramp(Math.abs(a - roadGrooves[0]), .024, .034), ramp(Math.abs(a - roadGrooves[1]), .026, .037))
  const cut = (at, half) => {
    const d = cycle - at - side
    return ramp(Math.abs(d - Math.round(d)), half, half + .035)
  }
  // The slots lean back towards the edge and stop short of the outer groove.
  if (a > .64) h = Math.min(h, Math.max(cut(.42 * (a - .64), .085), ramp(.7, .64, a) * .35))
  else if (a > .25) h = Math.min(h, .45 + .55 * cut(.9 * a, .022))
  return h
}

export const crown = [[0, .408], [.054, .407], [.089, .405], [.115, .401], [.135, .394],
  [.146, .384], [.154, .367], [.16, .346], [.163, .321]]

export function casing(x) {
  let i = 1
  while (i < crown.length - 1 && x > crown[i][0]) i++
  const a = crown[i - 1], b = crown[i]
  return a[1] + (b[1] - a[1]) * (x - a[0]) / (b[0] - a[0])
}

export const rows = [0, .019, .064, .147, .273, .431, .57, .697, .806, .881, .935, .98, 1]
export const shoulder = [-1, -.952, -.84, -.58, -.26, .07, .42, .74, .91, 1]
export const bead = [-.21, .49, .788, .948, .991, 1, .963, .84, .55, -.2]

export function endCap(t) {
  return Math.sqrt(1 - Math.max(0, 1 - Math.min(t, 1 - t) * 7) ** 2)
}

// A row of section samples. Height is measured out from the carcass.
// The negative skirt on each edge sinks into the rubber.
export const mould = rows.map(t => {
  const x = .005 + (halfWidth - .005) * t
  const a = x / halfWidth, cap = endCap(t)
  const width = (.031 - .004 * a) * (.36 + .64 * cap) / pitchLength
  const height = bead.map(b => (.0195 - .0023 * a) * cap * b - .003 * (1 - cap))
  return { x, a, centre: chevron(a, -1), width, height }
})

// Intersect the actual diagonal of each unwrapped pair of triangles.
// This preserves the round shoulder, asymmetric bevel and taper. No
// raster stamps, angular bins or per-sample objects.
export function treadHeight(u, cycle) {
  const a = Math.abs(u)
  if (a <= mould[0].a || a >= 1) return 0
  let i = 1
  while (mould[i].a < a) i++
  const l = mould[i - 1], r = mould[i]
  const f = (a - l.a) / (r.a - l.a)
  const centre = l.centre + f * (r.centre - l.centre) - (u > 0 ? stagger : 0)
  const delta = cycle - centre
  const d = delta - Math.round(delta)
  const width = l.width + f * (r.width - l.width)
  if (Math.abs(d) >= width) return 0
  const t = d / width
  let j = 0
  while (shoulder[j + 1] < t) j++
  const s = (d - width * shoulder[j]) / (shoulder[j + 1] - shoulder[j])
  const h = s < l.width * (1 - f) ?
    (1 - f) * l.height[j] + f * r.height[j] + s / l.width * (l.height[j + 1] - l.height[j]) :
    (1 - f) * l.height[j + 1] + f * r.height[j + 1] - (width - s) / r.width * (r.height[j + 1] - r.height[j])
  return Math.max(0, h)
}
