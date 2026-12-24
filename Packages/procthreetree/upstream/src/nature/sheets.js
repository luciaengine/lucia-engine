import { v, up, polar, shift, shade, mix, turn, pi, tau, clamp } from './brush.js'
const { sin, cos, sqrt, max, min } = Math

// A thin sheet that fans out of a narrow holdfast. The folds grow toward a rounded
// margin, so neighbouring sheets read as ruffles and never as pointed blades.
export function ruffle(
  b,
  root,
  a,
  size,
  { spread = 1.2, rise = 1, curl = 0.4, fold = 0.2, waves = 3, seed = 0, tile = 1, rows, cols, paint },
) {
  const side = polar(a + pi / 2)
  b.patch(
    rows,
    cols,
    tile,
    (u, t) => {
      const x = 2 * u - 1,
        ang = x * spread,
        k = t ** 0.85
      const lobe = 0.06 * sin(5 * x + seed) + 0.035 * sin(11 * x - seed)
      const r = size * k * (0.78 + 0.22 * cos(1.45 * x) + lobe * k)
      const lift = rise - curl * k * k
      const e = polar(a, cos(lift), sin(lift)),
        n = polar(a, -sin(lift), cos(lift))
      const wave =
        sin(waves * pi * x + seed + 1.2 * k) * k ** 1.7 +
        0.42 * sin((waves * 2 + 1) * pi * x - 1.7 * seed) * k ** 4 +
        0.35 * sin(4 * k + seed) * k
      const pt = shift(root, side, sin(ang) * r)
        .addScaledVector(e, cos(ang) * r + size * 0.02)
        .addScaledVector(n, size * fold * wave)
      return [pt, paint(k, x, wave)]
    },
    { minRows: 5, minCols: 10 },
  )
}

// Fucus: one strap that keeps its width and forks again and again, with a raised
// midrib and paired air bladders set into the blade. The two arms of a fork start on
// the two halves of the edge they grow from, so the blade reads as one sheet.
export function bladderwrack(b) {
  const {
    patch,
    bead,
    base,
    accent,
    phase,
    rng,
    random,
    close,
    varied,
    m: { count, width },
  } = b
  const levels = 3
  function strap(from, dir, face, lean, len, start, w, depth, tint) {
    const last = !depth,
      twist = 0.35 * random()
    const side = dir.clone().cross(face).normalize()
    const end = shift(dir, side, lean).normalize()
    const bow = len * 0.09
    const path = (t) =>
      shift(from, dir, len * (t - 0.5 * t * t))
        .addScaledVector(end, len * 0.5 * t * t)
        .addScaledVector(face, bow * sin(pi * t) * t)
    const frameAt = (t) => {
      const along = path(min(1, t + 0.01)).sub(path(max(0, t - 0.01))).normalize()
      if (t === 0) along.copy(dir)
      const across = along.clone().cross(face).normalize()
      const normal = across.clone().cross(along)
      const q = twist * t * t
      return {
        along,
        across: across.clone().multiplyScalar(cos(q)).addScaledVector(normal, sin(q)),
        normal: normal.multiplyScalar(cos(q)).addScaledVector(across, -sin(q)),
      }
    }
    const blister = depth && depth < levels ? 0.62 : -1
    const wide = (t) => {
      const k = min(1, t * 2.6)
      const body = start + (w - start) * k * k * (3 - 2 * k)
      if (last) return body * (1 + 0.3 * sin(pi * min(1, t * 1.2)) * t) * sqrt(max(0.0004, 1 - t ** 9))
      const swell = blister > 0 ? 0.24 * Math.exp(-(((t - blister) * 6) ** 2)) : 0
      return body * (1 + 0.45 * t ** 4 + swell)
    }
    // Tone follows the distance from the holdfast and never jumps at a fork.
    const age = (t) => (levels - depth + t) / (levels + 1)
    const tone = (t) => mix(tint, accent, 0.12 + 0.62 * age(t) ** 1.5)
    let f
    patch(
      close ? 10 : last ? 7 : 5,
      close ? 8 : 4,
      1,
      (u, t, j, i) => {
        const x = 2 * u - 1,
          s = last ? 1 - (1 - t) ** 1.6 : t
        if (!i) f = { ...frameAt(s), at: path(s), w: wide(s) }
        const free = last ? min(1, 3 * s) : min(1, 4 * s, 4 * (1 - s))
        const pt = shift(f.at, f.across, x * f.w).addScaledVector(
          f.normal,
          w * free * (0.2 * (1 - x * x) ** 2 + 0.1 * sin(9 * s + 5 * x) * x * x + (last ? 0.22 * s * (1 - x * x) : 0)),
        )
        return [pt, shade(tone(s), 0.8 + 0.26 * age(s) - 0.12 * free * (1 - x * x) ** 4)]
      },
      { minRows: 2, minCols: 2 },
    )
    if (blister > 0) {
      const { along, across } = frameAt(blister),
        at = path(blister)
      for (const sign of [-1, 1])
        bead(
          shift(at, across, sign * w * 0.68).addScaledVector(along, sign * w * 0.12),
          w * 0.68,
          w * 0.98,
          shade(mix(tone(blister), accent, 0.8), 1.35),
          { axis: along, rows: 5, cols: 7, tile: 3 },
        )
    }
    if (last) return
    const tip = path(1),
      edge = frameAt(1),
      half = wide(1) / 2
    for (const sign of [-1, 1])
      strap(
        shift(tip, edge.across, sign * half),
        edge.along,
        edge.normal,
        sign * (0.42 + 0.3 * rng()),
        len * (0.76 + 0.2 * rng()),
        half,
        w * 0.92,
        depth - 1,
        tint,
      )
  }
  for (let i = 0; i < count; i++) {
    const a = phase + (i * tau) / count + 0.4 * random(),
      open = 0.12 + 0.55 * rng()
    const dir = polar(a, sin(open), cos(open)),
      face = polar(a, -cos(open), sin(open))
    // Each plant narrows to a short stipe above the holdfast.
    const w = width * 0.68
    strap(polar(a, 0.025), dir, face, 0.25 * random(), 0.22 + 0.08 * rng(), w * 0.3, w, levels, varied(base))
  }
}

// Macrocystis: flexible stipes bend over in the current. Every blade leaves its own
// pear-shaped float and trails downstream.
export function giantKelp(b) {
  const {
    sweep,
    bead,
    blade,
    base,
    accent,
    phase,
    rng,
    random,
    varied,
    m: { count, width },
  } = b
  // The holdfast is a tangled cone of forked roots under the bundle.
  bead(v(0, 0.012, 0), 0.05, 0.034, shade(base, 0.62), { rows: 4, cols: 9 })
  for (let i = 0; i < 26; i++) {
    const a = i * turn,
      from = polar(a, 0.03, 0.045 * rng()),
      to = polar(a + 0.7 * random(), 0.085 + 0.045 * rng())
    sweep(
      (t) => mix(from, to, t).addScaledVector(up, 0.022 * sin(pi * t)),
      (t) => 0.0075 * (1 - 0.6 * t),
      shade(base, 0.62 + 0.25 * rng()),
      { rows: 3, cols: 4, fine: i % 2 === 0 },
    )
  }
  const current = polar(phase + 0.8)
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      l = 0.76 + 0.24 * rng(),
      foot = polar(a, sqrt(i / count) * 0.045, 0.02),
      spread = 0.05 + 0.12 * rng(),
      reach = 0.15 + 0.14 * rng(),
      arch = (t) => clamp((t - 0.8) / 0.2)
    // Stipes rise in a loose bundle and lie over into a canopy at the surface.
    const path = (t) =>
      shift(foot, up, l * (t - 0.1 * arch(t) ** 2))
        .addScaledVector(polar(a), spread * sin(pi * 0.5 * t) + reach * arch(t) ** 1.6)
        .addScaledVector(polar(a + pi / 2), 0.022 * sin(t * 9 + i * 2))
        .addScaledVector(current, 0.05 * t * t)
    sweep(path, (t) => 0.0055 * (1 - 0.5 * t), mix(base, accent, 0.4), { rows: 19, cols: 5, minRows: 6 })
    const n = 20
    for (let j = 1; j <= n; j++) {
      const t = min(1, (j + 0.4 * random()) / n),
        at = path(t)
      // Blades leave on alternating sides while the stipe slowly twists.
      const side = a + 1.9 * t + (j % 2) * pi + 0.45 * random(),
        out = polar(side, 1, 0.35).normalize()
      const float = shift(at, out, 0.022)
      bead(float, 0.0105, 0.023, accent, { axis: out, cols: 6, rows: 5, shape: (z) => 1 - 0.3 * z })
      const len = (0.25 - 0.1 * t ** 3) * (0.8 + 0.35 * rng()),
        dip = 0.3 + 0.5 * rng(),
        ph = rng() * tau,
        start = shift(float, out, 0.02)
      const lateral = polar(side + pi / 2)
      blade(start, polar(side), len, 0, width * 0.68, varied(mix(base, accent, 0.2 + 0.35 * t)), {
        // Each blade lifts from its float, then its free end sinks.
        mid: (q) =>
          shift(start, polar(side), len * (0.88 * q - 0.18 * q * q))
            .addScaledVector(up, len * (0.3 * q - dip * q * q) + 0.012 * sin(6 * q + ph) * q)
            .addScaledVector(current, len * 0.18 * q * q)
            .addScaledVector(lateral, 0.02 * sin(6 * q + ph) * q),
        axis: shift(up, lateral, 0.7 * random()).normalize(),
        rows: 11,
        cols: 4,
        power: 0.42,
        ripple: 0.3,
        fold: 0.12,
        twist: 0.9 * random(),
      })
    }
  }
}
