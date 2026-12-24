import { up, shift, shade, mix, colour, pi, tau, clamp } from './brush.js'
import { strand } from './organs.js'
const { sin, cos, abs, sqrt, max, min } = Math
const white = colour('#ffffff'),
  gold = colour('#f4b81f')

// Every orchid flower has a frame that faces out of its spray: three sepals,
// two petals, a lip at the bottom and a small smooth column in the centre.
// Tepals are [angle, length, width, fullness]. Fullness 0 is a narrow point,
// 1 a broad rounded petal. The lip has its own shape for each group.
export function orchidFlower(b, at, axis, r, options) {
  const { sepal, petal, lip, tint, petalTint = tint, lipTint = tint, throat = gold, curl = 0.1, ruffle = 0, blotch, flip = 1, column = white, small = false } = options
  const right = axis.clone().cross(up).normalize().negate(),
    top = right.clone().cross(axis).normalize()
  if (top.y < 0) top.negate()
  top.multiplyScalar(flip)
  const ray = (a) => shift(top.clone().multiplyScalar(cos(a)), right, sin(a))
  const place = (x, y, z) => shift(at, right, x * r).addScaledVector(top, y * r).addScaledVector(axis, z * r)
  const close = b.close
  function tepal([angle, length, width, full], c, z, wavy = 0, bow = curl) {
    const d = ray(angle),
      side = ray(angle + pi / 2),
      tone = b.varied(c, 0.1),
      spin = b.rng() * tau
    b.patch(
      small ? 6 : close ? 10 : 7,
      small ? 2 : close ? 8 : 4,
      2,
      (u, t) => {
        const x = 2 * u - 1
        const w = width * (0.1 * (1 - t) + (full > 0.5 ? sin(pi * min(1, 0.03 + t * 0.97) ** 0.82) ** 0.55 : sin(pi * t ** 0.62) ** 0.8 * (1 - 0.25 * t)))
        const out = length * t * (1 - 0.06 * x * x * full)
        const lift = z + bow * (sin(pi * t * 0.9) - 1.3 * t * t) + 0.35 * w * x * x * (full > 0.5 ? 0.35 : 0.7) + wavy * t * abs(x) ** 2 * sin(13 * t + 5 * x + spin)
        const pt = shift(at, d, r * out).addScaledVector(side, r * x * w).addScaledVector(axis, r * lift)
        const col = shade(tone, 1.03 + 0.09 * t - 0.04 * abs(x))
        return [pt, blotch ? blotch(col, t, x) : mix(col, shade(tone, 0.86), abs(x) < 0.04 ? 0.35 * (1 - t) : 0)]
      },
      { minRows: 4, minCols: small ? 2 : 4 },
    )
  }
  const [sl, sw, sf, spread = 2.25] = sepal,
    [pl, pw, pf, wide = 1.35] = petal
  tepal([0, sl, sw, sf], tint, 0)
  tepal([spread, sl, sw, sf], tint, 0)
  tepal([-spread, sl, sw, sf], tint, 0)
  tepal([wide, pl, pw, pf], petalTint, 0.045, ruffle)
  tepal([-wide, pl, pw, pf], petalTint, 0.045, ruffle)
  // A fan-shaped lip that narrows to a claw and may be cleft at its tip.
  function fan(length, spreadAngle, { cleft = 0, wave = 0, out = 0.25, bend = 0.3, claw = 0.3, rows = 8, cols = 10, paint, z = 0.08 } = {}) {
    b.patch(
      close && !small ? rows + 4 : rows,
      close && !small ? cols + 6 : cols,
      2,
      (u, t) => {
        const x = 2 * u - 1,
          a = x * spreadAngle * min(1, claw + 1.4 * t),
          reach = length * t * (1 - cleft * Math.exp(-((x / 0.2) ** 2)) * t ** 2) * (1 - 0.12 * x ** 4)
        const ruff = wave * t * t * sin(16 * x) * (0.3 + 0.7 * abs(x))
        const pt = place(sin(a) * reach, -cos(a) * reach, z + out * sin(pi * min(1, t * 0.8)) - bend * t * t + ruff + 0.12 * x * x * t)
        const c = shade(lipTint, 1 + 0.08 * t)
        return [pt, paint ? paint(c, t, x) : mix(throat, c, clamp(t * 3.4 - 0.5))]
      },
      { minRows: 4, minCols: 6 },
    )
  }
  if (lip === 'trumpet') {
    // Cattleya: the sides roll around the column, then open into a frilled lobe.
    // `lipSize` scales the whole tube, `lipVein` draws dark veins to the frill.
    const long = options.lipLength ?? 0.95,
      size = options.lipSize ?? 1,
      vein = options.lipVein
    b.patch(
      close ? 16 : 11,
      close ? 28 : 14,
      2,
      (u, t) => {
        const x = 2 * u - 1,
          open = clamp((t - 0.42) / 0.58),
          a = x * (pi * 0.96 - (pi * 0.42) * open ** 0.7)
        const rad = 0.13 + 0.07 * t + 0.34 * open ** 1.25 * (1 - 0.18 * x * x)
        const frill = 0.075 * open ** 1.4 * sin(21 * x + 1) * (0.5 + abs(x) * 0.6)
        const forward = 0.1 + 0.62 * sin(min(1, t * 1.15) * pi * 0.5) - 0.3 * open ** 2 * (0.4 + 0.6 * cos(a)) + frill
        const y = -0.02 - long * 0.55 * t * (0.45 + 0.55 * t) - cos(a) * rad * (1 + 0.35 * open) + 0.13
        const c = shade(lipTint, 0.96 + 0.12 * t)
        const edge = options.edge ? mix(c, options.edge, clamp((t - 0.86) * 9) * 0.8) : c
        const inner = mix(edge, throat, clamp(1.25 - abs(t - 0.45) * 5) * clamp(1.4 - 2.6 * abs(x)))
        if (vein) {
          const line = 0.5 + 0.5 * cos((close ? 14 : 7) * pi * x)
          inner.copy(abs(x) < 0.09 ? mix(c, throat, 0.95) : mix(edge, vein, (0.45 + 0.55 * line) * clamp((0.9 + 0.08 * line - t) * 9)))
        }
        return [place(sin(a) * rad * (1 + 0.3 * open) * size, y * size, forward * size), t < 0.35 ? mix(inner, options.tube ?? tint, 0.75) : inner]
      },
      { minRows: 6, minCols: 8 },
    )
  } else if (lip === 'moth') {
    // Two raised side lobes, a narrow middle lobe and a pair of fine tendrils.
    const red = colour('#b8324a')
    for (const s of [-1, 1])
      b.patch(5, 4, 2, (u, t) => {
        const x = 2 * u - 1,
          w = 0.13 * sin(pi * (0.12 + 0.84 * t)) ** 0.7
        return [place(s * (0.05 + 0.23 * t + 0.03 * x), -0.12 - 0.02 * t + x * w + 0.12 * t * t, 0.1 + 0.27 * t - 0.1 * t * t * x), mix(mix(gold, lipTint, clamp(t * 1.9 - 0.3)), red, (1 - t) * 0.5 * (abs(x) > 0.4 ? 1 : 0.2))]
      }, { minRows: 3, minCols: 3 })
    b.patch(7, 6, 2, (u, t) => {
      const x = 2 * u - 1,
        w = 0.055 + 0.17 * sin(pi * clamp((t - 0.12) / 0.8)) ** 1.1 * (1 - 0.35 * t)
      return [place(x * w * (t > 0.96 ? 0.5 : 1), -0.13 - 0.43 * t, 0.13 + 0.2 * sin(pi * t * 0.8) + 0.05 * x * x), mix(gold, lipTint, clamp(t * 2.2 - 0.6 + 0.4 * abs(x)))]
    }, { minRows: 4, minCols: 3 })
    for (const s of [-1, 1])
      strand(b, (t) => place(s * (0.03 + 0.12 * sin(t * 3.6)), -0.55 - 0.13 * sin(t * 2.6), 0.24 + 0.2 * t), 0.03 * r, lipTint, { rows: 5, side: axis, fine: false })
  } else if (lip === 'skirt') fan(options.lipLength ?? 1, options.lipSpread ?? 1.25, { cleft: 0.3, wave: 0.05, out: 0.12, bend: 0.1, claw: 0.25, rows: small ? 6 : 8, cols: small ? 8 : 12, paint: options.lipPaint })
  else if (lip === 'tongue') fan(options.lipLength ?? 0.55, options.lipSpread ?? 0.5, { out: 0.3, bend: 0.35, claw: 0.75, rows: 6, cols: 6, wave: options.lipWave ?? 0, paint: options.lipPaint })
  else if (lip === 'beak') {
    // Dendrobium: raised sides cup the column, then the lip juts out to a point.
    b.patch(close ? 12 : 8, close ? 10 : 6, 2, (u, t) => {
      const x = 2 * u - 1,
        cup = clamp(1.25 - 1.9 * t),
        w = 0.25 * sin(pi * min(1, 0.22 + 0.78 * t) ** 0.9) ** 0.7 * (1 - 0.25 * t) + 0.004
      const stripe = clamp(cos(9 * x) * 1.4) * clamp(1.5 - 1.9 * t)
      return [
        place(x * w * (1 - 0.25 * cup * x * x), -0.03 - 0.66 * t ** 1.15, 0.06 + 0.42 * sin(pi * min(1, 0.85 * t)) - 0.02 * t + (0.34 * cup + 0.05) * x * x),
        mix(mix(throat, lipTint, clamp(t * 2.6 - 0.25)), throat, 0.6 * stripe),
      ]
    }, { minRows: 4, minCols: 4 })
  } else if (lip === 'fringe') {
    fan(0.62, 1.75, { out: 0.12, bend: 0.12, claw: 1, rows: 5, cols: 14, paint: (c, t) => shade(c, 0.8 + 0.35 * t) })
    for (let i = 0; i < 46; i++) {
      const x = (i / 45) * 2 - 1,
        a = x * 1.8 + 0.05 * b.random(),
        long = 0.34 + 0.2 * b.rng(),
        wave = b.random()
      strand(b, (t) => place(sin(a) * (0.58 + long * t) + 0.05 * wave * sin(4 * t), -cos(a) * (0.58 + long * t) - 0.1 * t * t, 0.1 + 0.05 * t * wave), 0.05 * r, shade(lipTint, 0.9), { rows: 2, side: ray(a + pi / 2), fine: i % 3 === 1 })
    }
  } else if (lip === 'shell') {
    // Angraecum: one broad, waxy, boat-shaped lip ending in a short point.
    const long = options.lipLength ?? 0.85,
      wideness = options.lipWidth ?? 0.42
    b.patch(8, 8, 2, (u, t) => {
      const x = 2 * u - 1,
        w = wideness * sin(pi * min(1, 0.1 + 0.9 * t) ** 0.72) ** 0.75 * (1 - 0.15 * t)
      return [place(x * w * (1 - 0.1 * x * x), -long * t, 0.07 + 0.16 * sin(pi * t) + 0.42 * w * x * x - 0.12 * t * t), mix(mix(lipTint, colour('#dfeab0'), 0.6 * (1 - t) ** 3), white, 0.2)]
    }, { minRows: 4, minCols: 4 })
  }
  const nose = place(0, -0.02, 0.17)
  b.sweep((t) => mix(place(0, 0.02, 0.0), nose, t), (t) => r * (0.05 + 0.028 * sin(pi * t)) * sqrt(max(0.05, 1 - t ** 8)), column, { rows: 4, cols: 6, tile: 3 })
}
