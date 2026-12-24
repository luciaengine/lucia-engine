import { up, polar, shift, mix, turn, pi } from './brush.js'
const { sin, sqrt } = Math

// Successive forks on the two sides of the stem are offset in height and
// azimuth so the silhouette remains branched from more than one direction.
export function tuft(b, root, a, len, r, depth, lean, tint, fine = false) {
  const bend = b.random() * 0.43
  const path = (t) =>
    shift(root, polar(a + bend * t), lean * len * t).addScaledVector(
      up,
      len * t * (1 + 0.08 * sin(t * pi)),
    )
  const end = path(1)
  b.sweep(path, (t) => r * (1 - (depth ? 0.38 : 0.95 * t * t) * t), tint, {
    rows: b.close ? 6 : 4,
    cols: b.close ? 7 : 5,
    minRows: 2,
    tile: 3,
    fine,
    paint: (t) => mix(tint, b.accent, t * (depth ? 0.28 : 0.93)),
  })
  if (depth) {
    const n = depth === 2 ? 3 : 2
    for (let i = 0; i < n; i++) {
      const angle = a + turn * i + 0.57 * b.random()
      tuft(
        b,
        i === 0 ? end : path(0.74 + 0.15 * b.rng()),
        angle,
        len * (0.51 + 0.34 * b.rng()),
        r * 0.68,
        depth - 1,
        0.41 + 0.52 * b.rng(),
        mix(tint, b.accent, 0.28),
        depth === 1 && i === 1,
      )
    }
  }
}

export function carpets(b) {
  const {
    sweep,
    blade,
    phase,
    base,
    accent,
    random,
    rng,
    close,
    m: { count },
  } = b
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      q = sqrt(i / count)
    // Keep the random order of the published plant.
    random()
    const foot = polar(a, q * 0.579)
    const h = (1 - 0.25 * q) * (0.68 + 0.32 * rng())
    const tint = b.varied(base, 0.59)
    for (let j = 0; j < 9; j++)
      blade(foot, a + j * turn, 0.55, 0.267, 0.118, tint, {
        rows: 5,
        cols: 2,
        edge: (t) => 0.74 + 0.26 * sin(t * 7 * pi),
      })
    const path = (t) =>
      shift(foot, polar(a + 0.33 * sin(3 * t + i)), 1.65 * t).addScaledVector(
        up,
        h * (t + 0.25 * sin(t * pi)),
      )
    sweep(path, (t) => 0.024 * (1 - 0.9 * t), tint, { rows: 11, cols: 5 })
    for (let j = 0; j < 29; j++) {
      const t = (j + 0.8) / 30,
        size = 0.36 * (1 - t * t)
      blade(
        path(t),
        a + (j % 2 ? 1 : -1) * 1.06,
        size,
        0.071,
        0.064 * (1 - 0.62 * t),
        mix(tint, accent, 0.23 + 0.59 * t),
        {
          rows: close ? 15 : 9,
          cols: 2,
          minRows: 3,
          edge: (v) => 0.64 + 0.37 * sin(9 * pi * v),
          fold: 0.51,
          arch: size * 0.29,
        },
      )
    }
  }
}
