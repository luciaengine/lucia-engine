import { v, up, polar, shift, mix, shade, colour, turn, pi, tau, clamp } from './brush.js'
const { sin, cos, abs, sqrt, pow, max, min } = Math

function valves(b, foot, angle, size) {
  const {
    patch,
    base,
    accent,
    close,
    rng,
  } = b
  const length = size * 1.84
  const ribs = 21
  const rise = 0.076
  const forward = polar(angle, cos(rise), sin(rise)),
    side = polar(angle + pi / 2)
  const normal = side.clone().cross(forward)
  const tint = b.varied(base, 0.58),
    phase = rng() * tau
  for (const sign of [1, -1]) {
    patch(
      close ? 32 : 18,
      close ? 84 : 48,
      3,
      (u, t) => {
        const x = 2 * u - 1,
          rib = 0.5 + 0.5 * cos(u * tau * ribs),
          edge = abs(x)
        const ripple = 0.066 * (rib - 0.5)
        const y = 0.206 * sqrt(max(0, sin(t * pi))) * (1 - x * x)
        const w = pow(0.001 + sin(pi * t), 0.43) * (0.56 + t * 0.52)
        const z = t * (1 - 0.097 * edge * edge + ripple * 0.51)
        const at = shift(foot, forward, length * z).addScaledVector(side, length * 0.594 * x * w)
        at.addScaledVector(
          normal,
          length * (sign * (y + w * ripple) + 0.164),
        )
        const bands = sin(79 * t + 1.4 * sin(7 * u) + phase)
        const c = mix(
          tint,
          accent,
          clamp(0.12 + 0.31 * rib + 0.13 * bands + 0.44 * t ** 7 + 0.08 * cos(u * 24)),
        )
        return [at, shade(c, 0.62 + 0.54 * t)]
      },
      { minRows: 10, minCols: 20 },
    )
  }
}

// Convex disc with rounded ribs, a gently scalloped edge and two hinge ears.
function scallop(b, foot, angle, size) {
  const { patch, base, accent, close, rng } = b
  const forward = polar(angle),
    side = polar(angle + pi / 2),
    tint = b.varied(base, 0.58),
    phase = rng() * tau
  const spread = 0.93,
    ribs = 19,
    length = size * 1.75
  patch(
    close ? 34 : 20,
    close ? 120 : 76,
    3,
    (u, t) => {
      const x = 2 * u - 1,
        a = x * spread,
        rib = 0.5 + 0.5 * cos(x * pi * ribs)
      const r = t * length * cos(a) ** 0.62 * (1 + 0.022 * (rib - 0.5) * t ** 3)
      const dome = (1 - t ** 2.6) ** 0.8 * min(1, t * 3.2) ** 0.7 * sqrt(max(0, 1 - 0.96 * x ** 6))
      const pt = shift(foot, forward, cos(a) * r).addScaledVector(side, sin(a) * r)
      pt.y += length * (0.22 * dome + 0.017 * rib * min(1, 4 * t) * (1 - 0.5 * t) + 0.006)
      const ring = 0.5 + 0.5 * sin(16 * t ** 1.4 + phase + 0.2 * rib)
      return [
        pt,
        shade(mix(tint, accent, clamp(0.1 + 0.3 * rib + 0.34 * ring * t + 0.4 * (1 - t) ** 5)), 0.88 + 0.16 * rib),
      ]
    },
    { minRows: 9, minCols: 38 },
  )
  for (const s of [-1, 1])
    patch(
      4,
      5,
      3,
      (u, t) => {
        const wide = length * ((1 - u) * 0.27 * t + u * (0.27 - 0.03 * sin(pi * t))),
          along = length * 0.21 * t
        const pt = shift(foot, forward, along).addScaledVector(side, s * wide)
        pt.y += length * (0.05 * (1 - u * 0.6) + 0.006 * cos(u * 16) + 0.004)
        return [pt, shade(mix(tint, accent, 0.45), 0.86 + 0.1 * t)]
      },
      { minRows: 2, minCols: 2 },
    )
}

// Closed, lopsided teardrop: narrow at the beak, straight below and round at the end.
function mussel(b, foot, axis, spin, size) {
  const { base, accent, close, rng } = b
  const flat = (Math.abs(axis.y) > 0.9 ? polar(spin) : up).clone().cross(axis).normalize()
  const cross = axis.clone().cross(flat)
  const wide = flat.clone().multiplyScalar(cos(spin)).addScaledVector(cross, sin(spin)),
    thick = axis.clone().cross(wide)
  const tint = b.varied(base, 0.7),
    worn = mix(base, colour('#6f5f7a'), 0.5 * rng())
  b.patch(
    close ? 24 : 13,
    close ? 32 : 18,
    3,
    (u, s) => {
      const a = u * tau,
        t = 1 - (1 - s) ** 2.2
      const body = t ** 0.52 * sqrt(max(0, 1 - t ** 5))
      const x = cos(a),
        y = Math.sign(sin(a)) * Math.abs(sin(a)) ** 0.8
      const w = size * (0.235 + 0.06 * (x > 0 ? 1 : 0)) * body
      const pt = shift(foot, axis, size * t * (1 - 0.05 * x * body))
        .addScaledVector(wide, w * x + size * 0.07 * sin(pi * t))
        .addScaledVector(thick, size * 0.17 * body * (1 - 0.25 * t) * y)
      const seam = 1 - Math.abs(sin(a)),
        growth = 0.5 + 0.5 * sin(52 * t * (1 - 0.05 * x))
      const c = mix(mix(tint, worn, (1 - t) ** 2), accent, 0.05 * growth + 0.4 * seam ** 14 * t + 0.3 * (1 - t) ** 8)
      return [pt, shade(c, 0.86 + 0.14 * growth)]
    },
    { wrap: true, minRows: 6, minCols: 8 },
  )
}

// Logarithmic coil: `grow` is the expansion of each turn, `pitch` the fall along the axis.
function spiral(b, foot, axis, end, r, long) {
  const { patch, base, accent, close } = b
  const side = end.clone().addScaledVector(axis, -end.dot(axis)).normalize(),
    cross = side.clone().cross(axis)
  const turns = long ? 12 : 5,
    grow = long ? 1.21 : 1.75
  const tube = long ? { centre: 0.53, across: 0.47, along: 0.74 } : { centre: 0.66, across: 0.63, along: 0.84 }
  const length = long ? 7.4 : 1.3
  const profile = (t, u, inner) => {
    const theta = (t - 1) * turns * tau,
      g = grow ** ((t - 1) * turns)
    const out = side.clone().multiplyScalar(cos(theta)).addScaledVector(cross, sin(theta))
    // Spiral cords on the turret, only fine growth lines on the moon snail.
    const cord = long ? 1 + 0.045 * cos(5 * u) : 1 + 0.004 * sin(31 * theta)
    const flare = 1 + (long ? 0.05 : 0.03) * clamp((t - 0.985) * 66)
    return shift(foot, axis, r * length * (1 - g))
      .addScaledVector(out, r * g * (tube.centre + tube.across * cos(u) * cord * inner * flare))
      .addScaledVector(axis, r * g * tube.along * sin(u) * cord * inner * flare)
  }
  const cols = close ? 28 : long ? 14 : 28
  patch(
    long ? (close ? 250 : 170) : close ? 150 : 92,
    cols,
    3,
    (u, t) => {
      const a = u * tau,
        g = grow ** ((t - 1) * turns)
      const band = 0.5 + 0.5 * cos(3 * a + 0.6)
      const streak = 0.5 + 0.5 * sin(t * turns * tau * (long ? 4 : 5) + 1.2 * cos(2 * a))
      const c = long
        ? clamp(0.12 + 0.42 * band + 0.26 * streak)
        : clamp(0.2 + 0.24 * band + 0.1 * streak + 0.5 * clamp(sin(a) * -1) ** 2)
      return [profile(t, a, 1), shade(mix(base, accent, c), long ? 0.8 + 0.2 * g : 0.94)]
    },
    { wrap: true, minRows: long ? 63 : 54, minCols: long ? 8 : 14 },
  )
  // A pale lip turns in and darkens into the mouth.
  patch(
    long ? 7 : 16,
    cols,
    3,
    (u, t) => [
      profile(1 - (long ? 0.02 : 0.085) * t, u * tau, (1 - 0.13 * t ** 0.3) * (long && t === 1 ? 0.02 : 1)),
      shade(mix(accent, base, clamp(t * 1.6)), 1.04 - (long ? 0.86 : 0.62) * t ** 0.7),
    ],
    { wrap: true, minCols: long ? 8 : 14, minRows: 4 },
  )
}

// Low cone of six overlapping plates. Two inner plates close the diamond opening.
function barnacles(b, pt, r, h, seed) {
  const { patch, base, accent, close } = b
  const white = mix(accent, colour('#ffffff'), 0.35)
  const ridge = (a) => Math.abs(sin(3 * (a + 0.16 * sin(a * 2 + seed)) + seed)) ** 0.4
  const mouth = (a) => 0.4 / (Math.abs(cos(a - seed)) ** 1.1 + 1.45 * Math.abs(sin(a - seed)) ** 1.1)
  const cols = close ? 48 : 30
  patch(
    close ? 9 : 5,
    cols,
    3,
    (u, t) => {
      const a = (1 - u) * tau,
        plate = ridge(a),
        fine = sin(13 * a + seed)
      const rim = mouth(a),
        q = t ** 0.8
      const at = shift(pt, polar(a), r * ((1 - q) * (0.96 + 0.05 * sin(5 * a + seed) + 0.03 * fine) + q * rim) * (0.9 + 0.1 * plate))
      at.y += h * (q * (0.86 + 0.14 * plate) - 0.12)
      return [at, shade(mix(base, white, 0.45 + 0.55 * plate), 0.72 + 0.26 * t + 0.06 * fine)]
    },
    { wrap: true, minRows: 2, minCols: 12 },
  )
  patch(
    3,
    cols,
    3,
    (u, t) => {
      const a = u * tau,
        slit = Math.abs(cos(a - seed))
      const at = shift(pt, polar(a), r * mouth(a) * (0.94 - 0.92 * t))
      // The closing plates rise into a ridge that is split along its length.
      at.y += h * ((0.86 + 0.14 * ridge(a)) * (1 - Math.min(1, t * 3)) + Math.min(1, t * 3) * (0.52 + 0.16 * t) - 0.12)
      return [at, t < 0.2 ? shade(white, 0.7) : shade(mix(base, white, 0.25), t > 0.9 || slit > 0.985 ? 0.22 : 0.42 + 0.2 * t)]
    },
    { wrap: true, minRows: 2, minCols: 10 },
  )
}

function shorePatch(b, radius, height, tint, cols, rows, tile = 1) {
  const { phase } = b
  const lift = (x, z) => {
    const q = Math.hypot(x, z) / radius
    return height * (max(0, 1 - q * q) ** 0.6 + 0.12 * sin(4.1 * x + phase) * cos(3.7 * z) * (1 - q))
  }
  b.patch(
    rows,
    cols,
    tile,
    (u, t) => {
      const a = (1 - u) * tau,
        r = radius * (1 - t) * (1 + 0.07 * sin(3 * a + phase) + 0.04 * sin(7 * a - phase)),
        pt = polar(a, r)
      pt.y = t ? lift(pt.x, pt.z) : 0
      return [pt, shade(tint, 0.85 + 0.12 * sin(5 * a + 9 * t))]
    },
    { wrap: true, minRows: 4, minCols: 12 },
  )
  return (x, z) => max(0, lift(x, z))
}
function wood(b) {
  const {
    sweep,
    bead,
    random,
    base,
    accent,
    phase,
    m: { width: w, count },
    close,
  } = b
  const path = (t) =>
    v((t - 0.5) * 3.46, 0.18 + 0.189 * t + 0.089 * sin(t * 7), 0.23 * cos(t * 6 + phase))
  const grain = {
    tile: 0,
    rows: close ? 40 : 22,
    cols: close ? 44 : 24,
    minCols: 9,
    minRows: 6,
    sculpt: (pt, c, t, a) =>
      mix(c, pt, 1 + 0.12 * sin(11 * a + 4 * t) + 0.053 * sin(23 * a + 7 * t + phase)),
    paint: (t, a) =>
      mix(
        base,
        accent,
        clamp(0.36 + 0.21 * sin(a * 11 + t * 4) + 0.16 * cos(a * 17 - 2 * t) + 0.44 * t),
      ),
  }
  sweep(path, (t) => w * (1.24 - 0.68 * t) * (1 - 0.91 * t ** 13), base, grain)
  bead(path(0), w * 1.23, w * 0.18, base, { axis: v(1, 0, 0), cols: 17, rows: 6 })
  for (let j = 0; j < count; j++) {
    const root = path((j + 0.23) / count),
      a = phase + turn * j
    const len = (1 + 0.52 * random()) * (j % 3 ? 0.553 : 1.06)
    const branch = (t) =>
      shift(root, polar(a + t * 0.38), len * t).addScaledVector(
        up,
        len * (0.46 * t + 0.136 * sin(t * 6)),
      )
    sweep(branch, (t) => w * (0.73 - 0.69 * t), accent, grain)
    if (j % 2 === 0) {
      const from = branch(0.56)
      const tip = shift(from, polar(a - 0.67), len * 0.45).addScaledVector(up, 0.143)
      sweep(
        (t) => mix(from, tip, t),
        (t) => w * (0.38 - 0.36 * t),
        accent,
        { ...grain, rows: 7, cols: 12 },
      )
    }
  }
}

export function tideline(b) {
  const {
    rng,
    phase,
    random,
    base,
    accent,
    blade,
    close,
    m: { form: f, width: w, count },
  } = b
  if (f === 'drift') return wood(b)
  if (f === 'barnacle') {
    // Crowded cones of mixed size on their own dark stone.
    const n = Math.round(count * 1.5),
      radius = w * 5.6
    const ground = shorePatch(b, radius, w * 1.9, colour('#565450'), close ? 48 : 30, close ? 14 : 9)
    for (let i = 0; i < n; i++) {
      const a = i * turn + phase,
        q = sqrt((i + 0.4) / n) * 0.93,
        r = w * (i % 5 === 3 ? 0.42 : 0.62 + 0.36 * rng()),
        at = polar(a, radius * q * (1 + 0.03 * random()))
      at.y = ground(at.x, at.z)
      barnacles(b, at, r, r * (0.72 + 0.32 * rng()), i * 1.7 + phase)
    }
    return
  }
  if (f === 'mussel') {
    // A tight bed. The beaks point down and the rounded ends face up and out.
    const n = Math.round(count * 2.4),
      radius = w * 3
    const ground = shorePatch(b, radius * 1.22, w * 1.2, colour('#66625a'), close ? 40 : 26, close ? 10 : 7)
    for (let i = 0; i < n; i++) {
      const a = i * turn + phase,
        q = sqrt((i + 0.3) / n),
        at = polar(a, radius * q)
      const tilt = 0.42 + 0.55 * rng() + 0.3 * (1 - q),
        dir = a + 1.5 * random() * (1.15 - q * 0.5)
      // Byssus threads hold the beak in the rock, so sink it a little.
      at.y = ground(at.x, at.z) - w * 0.16
      mussel(b, at, polar(dir, cos(tilt), sin(tilt)), rng() * pi, w * (2 + 1.1 * rng()))
    }
    return
  }
  if (f === 'wrackline') return kelpLine(b)
  const laid = []
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      dir = a + random() * 0.49,
      q = sqrt(i)
    const r = w * (0.76 + 0.44 * rng())
    if (f === 'turret') {
      // The shell rests on its last whorl and on the tip of the spire.
      const slope = 0.128,
        point = polar(dir + 1.2, cos(slope), -sin(slope)),
        s = r * 0.62
      // Move each shell outwards until it lies clear of the ones before it.
      const line = (d) => Array.from({ length: 9 }, (_, k) => polar(a, d).addScaledVector(point, (k - 4) * 0.95 * s).setY(0))
      let far = q * 2.2 * w
      while (laid.some(([o, size]) => line(far).some((p, k) => o.some((c, h) => p.distanceTo(c) < (s * (12 - k) + size * (12 - h)) * 0.115)))) far += 0.2 * w
      laid.push([line(far), s])
      spiral(b, polar(a, far, s * 1.02).addScaledVector(point, -3.4 * s), point, polar(dir - 0.37, 0.8, 0.6), s, true)
    } else if (f === 'snail') {
      spiral(b, v(0, r * 1.7, 0), v(-0.36, 0.9, -0.22).normalize(), v(0.95, 0.1, 0.28), r, false)
    } else if (f === 'scallop') scallop(b, polar(a, q * r * 1.35), dir + pi * 0.36, r)
    else valves(b, polar(a, q * r * 1.21), dir + pi * 0.36, r)
  }
}

// Limp kelp thrown up in a line: ruffled straps, round stipes and floats.
function kelpLine(b) {
  const {
    rng,
    random,
    base,
    accent,
    blade,
    bead,
    sweep,
    close,
    varied,
    m: { width: w, count },
  } = b
  for (let i = 0; i < count; i++) {
    const pt = v((i / (count - 1) - 0.5) * 2.5, 0.02 + 0.03 * rng(), 0.24 * random())
    for (let j = 0; j < 3; j++) {
      const len = 0.62 + 0.5 * rng(),
        a = (rng() < 0.5 ? 0 : pi) + 0.75 * random(),
        bend = 1.1 * random(),
        ph = rng() * tau,
        hump = 0.06 + 0.1 * rng()
      const path = (t) => {
        const p = shift(pt, polar(a + bend * t), len * t)
        p.y = max(0.008, pt.y + hump * sin(pi * t) * (1 + 0.6 * sin(9 * t + ph)) + 0.03 * j - 0.03 * t)
        return p
      }
      blade(pt, a, len, 0, w * (0.95 + 0.55 * rng()), varied(j === 1 ? mix(base, accent, 0.65) : base, 0.5), {
        mid: path,
        rows: close ? 34 : 20,
        cols: close ? 8 : 4,
        ripple: 0.24,
        fold: 0.06,
        twist: 0.6 * random(),
        power: 0.22,
        minRows: 7,
        minCols: 2,
        edge: (t, x) => 1 + 0.09 * sin(34 * t + 3 * x + ph),
        fine: j === 2,
      })
      if (j) continue
      const stem = (t) => {
        const p = shift(pt, polar(a + 2.6 + bend * 1.3 * t), len * 0.95 * t)
        p.y = 0.022 + 0.05 * sin(pi * t) + 0.018 * sin(8 * t + ph)
        return p
      }
      const tint = mix(base, accent, 0.45)
      sweep(stem, (t) => 0.0115 * (1 - 0.4 * t), tint, { rows: 13, cols: 6, tile: 3 })
      if (i % 2 === 0)
        for (const t of [0.5, 0.78])
          bead(shift(stem(t), polar(ph, 0.02, 0.012), 1), 0.022, 0.034, accent, { axis: polar(ph), rows: 6, cols: 8 })
    }
  }
}
