import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { vessel } from './turned.js'
const { sin, cos, abs, sqrt, max, min } = Math

// A thick scale or valve: a closed, flattened section that follows a curved path.
// Each station gives distance, rise, half width and half thickness.
function wedge(b, at, d, axis, stations, { cols = 8, tile = 3, cupped = 0, paint, fine = false }) {
  const lateral = d.clone().cross(axis).normalize()
  b.patch(
    stations.length - 1,
    cols,
    tile,
    (u, t, j) => {
      const [out, rise, wide, thick] = stations[j],
        a = u * tau,
        x = cos(a)
      const pt = shift(at, d, out)
        .addScaledVector(axis, rise + thick * sin(a) + cupped * wide * x * x)
        .addScaledVector(lateral, wide * x)
      return [pt, paint(t, a)]
    },
    { wrap: true, minRows: 2, minCols: 4, fine },
  )
}

export function cone(b, foot, axis, length, girth) {
  const { base, accent, close, varied, random, phase } = b
  const side = (abs(axis.y) > 0.9 ? v(1, 0, 0) : up).clone().cross(axis).normalize(),
    other = axis.clone().cross(side)
  b.bead(shift(foot, axis, length * 0.45), girth * 0.36, length * 0.43, shade(base, 0.5), { axis, rows: 8, cols: 9 })
  const n = 78
  for (let k = 0; k < n; k++) {
    const t = (k + 0.5) / n,
      a = k * turn + phase
    // Egg-shaped outline: open scales below the middle, closing toward the tip.
    const reach = girth * (0.4 + 0.6 * sin(pi * min(1, 0.2 + 0.86 * t ** 0.8))) * (1 - 0.45 * t ** 5),
      open = 0.05 + 0.75 * t ** 1.5
    const d = side.clone().multiplyScalar(cos(a)).addScaledVector(other, sin(a))
    const w = girth * (0.33 - 0.13 * t) * (1 + 0.1 * random()),
      thick = girth * (0.085 - 0.02 * t),
      rise = reach * open
    const tint = varied(mix(base, accent, 0.25))
    wedge(
      b,
      shift(foot, axis, length * (0.03 + 0.83 * t)),
      d,
      axis,
      [
        [0.1 * reach, 0, w * 0.3, thick * 0.3],
        [0.6 * reach, rise * 0.4, w * 0.74, thick * 0.5],
        [0.93 * reach, rise * 0.92, w, thick * 0.95],
        [1.02 * reach, rise * 1.06, w * 0.6, thick * 0.75],
        [1.07 * reach, rise * 1.08, w * 0.02, thick * 0.05],
      ],
      {
        cols: close ? 14 : 8,
        cupped: 0.12,
        paint: (s) => (s > 0.9 ? shade(accent, 1.12) : shade(mix(tint, accent, s ** 3 * 0.8), 0.45 + 0.6 * s)),
      },
    )
  }
}

export function acorn(b, at, axis, length) {
  const { base, accent, close, varied, rng } = b
  const r = length * 0.36
  // Rest the nut on the ground at any tilt.
  const low = sqrt((length * 0.5 * axis.y) ** 2 + (r * 1.12) ** 2 * (1 - axis.y ** 2))
  const centre = v(at.x, low, at.z),
    nut = varied(mix(base, colour('#c08a48'), 0.35 * rng()))
  b.bead(centre, r, length * 0.55, nut, {
    axis,
    rows: close ? 24 : 16,
    cols: close ? 32 : 20,
    minRows: 7,
    minCols: 8,
    shape: (z) => (z > 0.93 ? 0.62 : 1 + 0.12 * z * (1 - z)),
    paint: (t, a, c) => mix(shade(c, 0.86 + 0.3 * t), colour('#e2c08a'), clamp((0.42 - t) * 4) * 0.5),
  })
  // The cup is a real wall with its scales in the texture and a stalk behind it.
  const side = (abs(axis.y) > 0.9 ? v(1, 0, 0) : up).clone().cross(axis).normalize(),
    other = axis.clone().cross(side),
    seat = shift(centre, axis, -length * 0.63)
  const turned = Object.create(b)
  turned.patch = (rows, cols, tile, sample, opts) =>
    b.patch(
      rows,
      cols,
      tile,
      (u, t, j, i) => {
        const [p, c] = sample(u, t, j, i)
        return [
          shift(seat, axis, p.y).addScaledVector(side, p.x).addScaledVector(other, p.z),
          c,
        ]
      },
      opts,
    )
  vessel(turned, v(), (k) => [r * 1.17 * sin(k * 1.62) ** 0.8, length * 0.42 * (1 - cos(k * 1.5))], r * 0.12, {
    rows: close ? 24 : 16,
    cols: close ? 36 : 22,
    tile: 2,
    innerTile: 3,
    paint: (k, a, inner) => shade(accent, inner ? 0.7 : 1.1 + 0.4 * k),
  })
  b.sweep(
    (t) => shift(seat, axis, 0.02 - length * 0.3 * t).addScaledVector(side, length * 0.06 * t * t),
    (t) => r * (0.13 - 0.04 * t),
    accent,
    { rows: 3, cols: 6, tile: 3 },
  )
}

export function husk(b, at, axis, size, spin) {
  const { base, accent, close, varied, rng, random } = b
  const side = axis.clone().cross(v(0.31, 0.2, 0.93)).normalize(),
    other = axis.clone().cross(side)
  const radial = (a) => side.clone().multiplyScalar(cos(a)).addScaledVector(other, sin(a))
  b.stem(shift(at, axis, -0.24 * size), shift(at, axis, 0.06 * size), 0.05 * size, 0.08 * size, base, { cols: 7, tile: 3 })
  for (let k = 0; k < 4; k++) {
    const a = spin + (k * pi) / 2,
      d = radial(a),
      open = 0.62 + 0.3 * rng(),
      tint = varied(mix(base, accent, 0.22))
    const path = (t) => [size * open * (0.1 + 0.62 * sin(t * 1.7) * t ** 0.35), size * (0.02 + 0.8 * t ** 1.3)]
    const wide = (t) => size * 0.31 * (0.16 + 0.84 * sin(pi * min(1, 0.09 + 0.8 * t)) ** 0.8) * (1 - t ** 7)
    const ts = [0, 0.16, 0.36, 0.56, 0.76, 0.92, 1]
    wedge(
      b,
      at,
      d,
      axis,
      ts.map((t) => [...path(t), wide(t), size * 0.055 * (1 - 0.7 * t)]),
      {
        cols: close ? 18 : 12,
        // Edges turn in around the nuts.
        cupped: 0.46,
        paint: (t, u) => shade(sin(u) > 0.1 ? mix(tint, colour('#dcb98a'), 0.55) : tint, 0.68 + 0.36 * t),
      },
    )
    for (let j = 0; j < (close ? 60 : 36); j++) {
      const t = 0.06 + 0.9 * rng(),
        x = random() * 0.9
      const [out, rise] = path(t),
        w = wide(t),
        lateral = d.clone().cross(axis)
      const pt = shift(at, d, out + size * 0.03)
        .addScaledVector(axis, rise + 0.46 * w * x * x - size * 0.04)
        .addScaledVector(lateral, w * x)
      b.blade(pt, d.clone().addScaledVector(axis, -0.35).normalize(), size * (0.1 + 0.05 * rng()), 0, size * 0.011, tint, {
        axis,
        arch: size * 0.02,
        rows: 2,
        cols: 1,
        tile: 3,
        minRows: 1,
        minCols: 1,
        fine: j % 2 === 0,
      })
    }
  }
  // Two glossy, three-sided nuts between the open valves.
  for (const s of [-1, 1])
    b.bead(shift(at, axis, 0.42 * size).addScaledVector(radial(spin + 0.7), s * 0.13 * size), 0.135 * size, 0.36 * size, colour('#8a4a22'), {
      axis: shift(axis, radial(spin + 0.7), s * 0.2).normalize(),
      angle: s,
      rows: 9,
      cols: 12,
      tile: 3,
      shape: (z, a) => (1 - 0.3 * z) * (1 + 0.24 * cos(3 * a)),
    })
}
