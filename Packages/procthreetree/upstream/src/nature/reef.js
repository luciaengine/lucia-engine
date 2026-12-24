import { coralChannels } from './coral-pattern.js'
import { v, up, polar, shift, shade, mix, turn, pi, tau, clamp, origin } from './brush.js'
import { vessel } from './turned.js'
import { ruffle } from './sheets.js'
const { sin, cos, abs, sqrt, max, min } = Math

function tubes(b) {
  const {
    base,
    accent,
    phase,
    rng,
    random,
    close,
    bead,
    m: { width: w, count },
  } = b
  // The tubes rise from one encrusting base and end in smooth, rounded lips.
  for (let i = 0; i < 5; i++)
    bead(polar(phase + i * 1.26, w * (i ? 1.5 : 0), w * 0.12), w * 1.7, w * 0.42, shade(base, 0.72), {
      rows: 7,
      cols: 14,
      shape: (z, a) => 1 + 0.1 * sin(3 * a + i),
    })
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      q = sqrt(i / count),
      r = w * (0.74 + 0.36 * rng()),
      h = (1 - 0.42 * q) * (0.66 + 0.34 * rng()),
      tint = b.varied(base, 0.4),
      bow = polar(rng() * tau, 0.05 * h),
      seed = rng() * tau
    vessel(
      b,
      polar(a, w * 2.35 * q, -0.02),
      (k, d) => {
        const swell = 1 + 0.09 * sin(5 * k + seed) + 0.045 * sin(3 * d + 4 * k + seed) + 0.03 * sin(2 * d - 7 * k)
        return [r * min(1, k * 14) * (0.78 + 0.2 * k) * swell * (1 - 0.12 * max(0, k - 0.93) * 14), h * k]
      },
      r * 0.27,
      {
        rows: close ? 44 : 28,
        cols: close ? 34 : 20,
        minCols: 9,
        warp: (pt, k) => pt.addScaledVector(polar(a), q * h * 0.42 * k * k).addScaledVector(bow, sin(pi * k)),
        paint: (k, d, inner) =>
          shade(
            mix(tint, accent, clamp(0.75 * k ** 5 + 0.1 + 0.07 * sin(4 * d + 9 * k))),
            inner ? 0.12 + 0.86 * k ** 9 : 0.66 + 0.38 * k,
          ),
      },
    )
  }
}

function barrel(b) {
  const {
    base,
    accent,
    phase,
    close,
    m: { width: w },
  } = b
  // Thick, broken buttresses run up a rough wall into a deep bowl.
  const rib = (k, d) => {
    const x = d * 13 + 1.1 * sin(2 * d + phase) + 0.5 * sin(5 * k + 3 * d)
    const crest = (0.5 + 0.5 * cos(x)) ** 1.3
    const broken = 0.74 + 0.26 * sin(7 * k + 2.4 * sin(3 * d + phase) + x * 0.31)
    return crest * broken + 0.17 * sin(29 * d + 3 * sin(9 * k)) + 0.07 * sin(37 * k + 13 * d)
  }
  vessel(
    b,
    v(),
    (k, d) => {
      const ridge = rib(k, d)
      return [
        w * 0.86 * min(1, k * 12) * (0.74 + 0.36 * sin(pi * min(1, 0.12 + 0.78 * k))) * (1 + 0.17 * ridge * min(1, 8 * (1 - k) + 0.35)),
        0.98 * k + 0.035 * ridge * k ** 6,
      ]
    },
    w * 0.2,
    {
      rows: close ? 88 : 60,
      cols: close ? 144 : 104,
      minRows: 9,
      minCols: 40,
      paint: (k, d, inner) => {
        const ridge = rib(k, d)
        return shade(
          mix(base, accent, clamp(0.1 + 0.42 * ridge + 0.3 * k ** 8)),
          inner ? 0.1 + 0.85 * k ** 12 : 0.62 + 0.26 * k + 0.3 * ridge,
        )
      },
    },
  )
}

// Acropora plates: a short stalk opens into a thin, broad table of fused branches
// that is covered with short upright branchlets.
function tables(b) {
  const {
    sweep,
    phase,
    base,
    accent,
    rng,
    random,
    close,
    m: { width: w },
  } = b
  const plates = [
    [0, 0, 0.94, 0.8],
    [0.52, 2.4, 0.62, 0.42],
    [0.44, 4.7, 0.43, 0.36],
  ]
  for (const [offset, turned, height, radius] of plates) {
    const a = phase + turned,
      foot = polar(a, offset * 0.14),
      seed = rng() * tau
    const rim = (d) => 1 + 0.09 * sin(3 * d + seed) + 0.06 * sin(7 * d - seed) + 0.045 * sin(17 * d)
    const drift = (k) => offset * 0.72 * k * k
    const level = (k) => height * 0.92 * min(1, max(0, k - 0.08) * 2) ** 0.62 + 0.03 * k ** 3
    const profile = (k, d) => [
      radius * (0.2 * (1 - k) + k ** 2.5 * rim(d)),
      level(k),
    ]
    vessel(b, foot, profile, radius * 0.05, {
      rows: close ? 30 : 20,
      cols: close ? 72 : 44,
      warp: (pt, k) => pt.addScaledVector(polar(a), drift(k)),
      paint: (k, d, inner) => shade(mix(base, accent, inner ? 0.3 : 0.25 * k ** 6), inner ? 0.66 : 0.5 + 0.3 * k),
    })
    const n = Math.round((close ? 1500 : 1150) * radius * radius)
    for (let i = 0; i < n; i++) {
      const q = sqrt((i + 0.5) / n),
        d = i * turn,
        k = (0.01 + 0.99 * q) ** 0.4
      const [r] = profile(k, d)
      const at = shift(foot, polar(d), r * 0.98).addScaledVector(polar(a), drift(k)).addScaledVector(up, level(k))
      const lean = 0.18 + 0.75 * q ** 5,
        dir = polar(d + 0.7 * random(), sin(lean), cos(lean)),
        len = (0.07 + 0.045 * rng()) * (1 - 0.15 * q),
        size = w * (0.3 + 0.1 * rng()),
        tint = b.varied(base, 0.3)
      sweep(
        (t) => shift(at, dir, len * (1 - (1 - t) ** 1.6)),
        (t) => size * (1 - 0.3 * t) * sqrt(max(0, 1 - t ** 5)),
        tint,
        {
          rows: 4,
          cols: 5,
          tile: 3,
          minRows: 2,
          fine: i % 2 === 0,
          paint: (t) => shade(mix(tint, accent, 0.15 + 0.85 * t ** 2), 0.7 + 0.36 * t),
        },
      )
    }
  }
}

function brain(b) {
  const {
    patch,
    phase,
    base,
    accent,
    close,
    m: { count, width },
  } = b
  const channels = coralChannels(b.p.seed, count)
  patch(
    close ? 168 : 96,
    close ? 352 : 220,
    3,
    (u, t) => {
      const a = u * tau + phase,
        lat = t * pi * 0.582
      const k = channels(u, t)
      const r =
        width * (1 + 0.061 * k + 0.072 * cos(5 * a) * sin(lat) + 0.043 * cos(9 * a + 10 * t) * sin(lat))
      const pt = polar(a, r * (sin(lat) + 0.001), (0.28 + cos(lat)) * r * 0.87)
      return [pt, shade(mix(base, accent, k), 0.73 + 0.29 * cos(lat) + 0.12 * k)]
    },
    { wrap: true, minRows: 31, minCols: 57 },
  )
}

function colony(b) {
  const {
    sweep,
    phase,
    base,
    accent,
    rng,
    random,
    close,
    m: { count, width: w },
  } = b
  function branch(from, dir, len, r, level, fine = false) {
    const d = polar(rng() * tau, len * 0.111)
    const path = (t) => shift(from, dir, t * len).addScaledVector(d, sin(pi * t))
    sweep(path, (t) => r * (1 - (level ? 0.38 : 0.79 * t ** 6) * t), base, {
      rows: close ? 9 : 6,
      cols: close ? 9 : 6,
      tile: 3,
      minRows: 3,
      fine,
      paint: (t, a) =>
        shade(mix(base, accent, !level ? t ** 2 : 0.081 * t), 0.73 + 0.41 * t + 0.093 * cos(a * 5 + t)),
    })
    if (!level) return
    const many = level === 2 ? 5 : 3
    for (let j = 0; j < many; j++) {
      const at = path(j === 0 ? 1 : 0.26 + (0.66 * j) / many)
      const offset = polar(
        j * turn + dir.x * 17 + random() * 0.65,
        j === 0 ? 0.39 : 0.934,
        0.48 + rng() * 0.56,
      )
      const next = shift(offset, dir, 0.46).normalize()
      branch(at, next, len * (0.36 + 0.39 * rng()), r * (0.54 + 0.18 * rng()), level - 1)
    }
  }
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      k = sqrt(i / count)
    const pt = polar(a, k * 0.29)
    branch(pt, polar(a, k, 0.94 + 0.27 * random()).normalize(), 0.41 + 0.25 * rng(), w, 2)
  }
}

function fan(b) {
  const {
    stem,
    base,
    accent,
    phase,
    random,
    rng,
    close,
    m: { width: w },
  } = b
  const plane = polar(-0.15 + 0.34 * sin(phase))
  const side = polar(-0.15 + 0.34 * sin(phase) + pi / 2)
  const root = v(0, 0.122, 0)
  stem(origin, root, 0.049, 0.033, base)
  let last = [root]
  for (let j = 1; j <= 21; j++) {
    const next = [],
      n = j * 3 + 1
    for (let i = 0; i < n; i++) {
      const u = (i + 0.21 * random()) / (n - 1),
        a = (u - 0.5) * 2.368
      const h =
        ((j + 0.38 * random()) / 21) * (0.975 + 0.063 * sin(17 * u + phase) + 0.057 * cos(23 * u))
      const pt = shift(root, plane, sin(a) * h * 0.773)
        .addScaledVector(up, h * cos(a))
        .addScaledVector(side, h * 0.081 * sin(11 * u + 3 * h))
      const tint = mix(base, accent, 0.72 * h * h + 0.19 * rng())
      const prev = last[Math.round(clamp(u) * (last.length - 1))]
      const rad = w * (0.17 + 0.37 * (1 - h) ** 4)
      const width = i % 7 === 0 ? 1.26 * rad : rad
      stem(prev, pt, width, width * 0.87, tint, { cols: close ? 7 : 4 })
      if (i > 0 && rng() > 0.31)
        stem(next.at(-1), pt, rad * 0.63, rad * 0.54, tint, { cols: 4, fine: (i + j) % 3 === 0 })
      if (j === 21) stem(pt, shift(pt, up, 0.027 + 0.056 * rng()), rad, rad * 0.11, accent, { cols: 5 })
      next.push(pt)
    }
    last = next
  }
}

export function reef(b) {
  const {
    patch,
    bead,
    phase,
    base,
    accent,
    rng,
    random,
    close,
    m: { form: f, width: w, count },
  } = b
  if (f === 'brain') return brain(b)
  if (f === 'fan') return fan(b)
  if (f === 'tube') return tubes(b)
  if (f === 'barrelSponge') return barrel(b)
  if (f === 'table') return tables(b)
  if (f === 'staghorn') return colony(b)
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      k = sqrt(i / count),
      r = w * (0.91 + 0.25 * rng())
    if (f === 'bubble') {
      const centre = polar(a, k * 0.467, 0.321 * (1 - k * k) + 0.148)
      bead(centre, r * 1.1, 0.18, mix(base, accent, 0.35))
      for (let j = 0; j < 42; j++) {
        const y = 1 - j / 42,
          d = polar(j * turn, sqrt(1 - y * y), y)
        const pt = shift(centre, d, r * 1.14)
        bead(pt, r * 0.42, r * (0.5 + 0.08 * random()), mix(base, accent, 0.54 + 0.42 * rng()), {
          axis: d,
          rows: close ? 9 : 6,
          cols: close ? 13 : 8,
          tile: 3,
        })
      }
    } else {
      // Overlapping whorls of thin plates, upright inside and shelving outward.
      ruffle(b, polar(a, k * 0.2, 0.02), a + 0.25 * random(), r * (0.98 + 0.34 * k), {
        spread: 1.05,
        rise: 1.42 - 0.95 * k,
        curl: 0.34 * k,
        fold: 0.085,
        waves: 2.4,
        seed: i * 1.9 + phase,
        tile: 3,
        rows: close ? 20 : 12,
        cols: close ? 48 : 32,
        paint: (t, x, wave) =>
          shade(mix(base, accent, clamp(0.08 + 0.1 * t + 0.9 * t ** 14)), 0.5 + 0.5 * t + 0.07 * wave),
      })
    }
  }
}
