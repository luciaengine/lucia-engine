// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
/** Signed distances in metres on XZ: negative inside. */
const { hypot, min, max, cos, sin } = Math

export function polygon(points) {
  if (points.length < 3) throw new RangeError('A polygon needs three points')
  return (x, z) => {
    let d = Infinity, inside = false
    for (let i = 0, j = points.length - 1; i < points.length; j = i++) {
      const [ax, az] = points[i], [bx, bz] = points[j], ex = bx - ax, ez = bz - az
      const t = max(0, min(1, ((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez || 1)))
      d = min(d, hypot(x - ax - ex * t, z - az - ez * t))
      if ((az > z) !== (bz > z) && x < ex * (z - az) / (bz - az) + ax) inside = !inside
    }
    return inside ? -d : d
  }
}

/** First-order distance: exact on the outline, good within a few decimetres of it. */
export function ellipse(cx, cz, a, b, turn = 0) {
  if (!(a > 0 && b > 0)) throw new RangeError('Ellipse radii must be positive')
  const c = cos(turn), s = sin(turn)
  return (x, z) => {
    const u = (x - cx) * c + (z - cz) * s, v = (z - cz) * c - (x - cx) * s, k = hypot(u / a, v / b)
    return k < 1e-6 ? -min(a, b) : k * (k - 1) / hypot(u / (a * a), v / (b * b))
  }
}

/** A path of constant width along a polyline. */
export function corridor(points, width) {
  if (points.length < 2) throw new RangeError('A corridor needs two points')
  return (x, z) => {
    let d = Infinity
    for (let i = 1; i < points.length; i++) {
      const [ax, az] = points[i - 1], ex = points[i][0] - ax, ez = points[i][1] - az
      const t = max(0, min(1, ((x - ax) * ex + (z - az) * ez) / (ex * ex + ez * ez || 1)))
      d = min(d, hypot(x - ax - ex * t, z - az - ez * t))
    }
    return d - width / 2
  }
}

export const union = (...shapes) => (x, z) => { let d = Infinity; for (const s of shapes) d = min(d, s(x, z)); return d }
