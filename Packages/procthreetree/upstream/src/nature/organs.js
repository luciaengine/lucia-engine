import { up, shift, shade, mix, pi, tau, clamp } from './brush.js'
import { frame } from '../plants/surfaces.js'
import { skinTint, skinUV } from './cactus-skin.js'
const { sin, cos, abs, min, max, round, sqrt } = Math

// Parts shared by the cacti, succulents, orchids and other tropical plants.
// A spine is a single tapered ribbon, so a dense coat stays inexpensive.
export function needle(b, at, dir, length, width, c, { fine = true, across } = {}) {
  const side = (across ?? dir.clone().cross(up)).clone()
  if (side.lengthSq() < 1e-6) side.set(1, 0, 0)
  side.normalize()
  b.patch(
    1,
    1,
    0,
    (u, t) => [
      shift(at, dir, length * t).addScaledVector(side, (u - 0.5) * width * (1 - 0.92 * t)),
      shade(c, 0.86 + 0.3 * t),
    ],
    { fine },
  )
}

// A soft hair or thin curling thread.
export function strand(b, path, width, c, { rows = 3, fine = true, side = up, flutter = false } = {}) {
  const across = side.clone().normalize()
  b.patch(
    rows,
    1,
    3,
    (u, t) => [
      path(t).addScaledVector(across, (u - 0.5) * width * (1 - 0.75 * t)),
      shade(c, 0.86 + 0.22 * t),
    ],
    { fine, flutter, minRows: min(2, rows) },
  )
}

// A pleated stem with one vertex column on every crest and in every furrow.
// The coat gives its ribs and the spacing of its areoles, which the texture
// shares. It returns the crest lines, so the spines grow exactly on the bumps.
export function pleated(b, path, radius, c, coat, options) {
  const { depth = 0.2, rows = 24, minRows = 10, minCols = 9, cols, tone, warp = 0.038, section } = options
  const { ribs, gap, period } = coat,
    n = b.close ? round(rows * 1.5) : rows
  // Measure the surface from ring to ring, over the rounded crown as well.
  const run = [0]
  let wide = radius(0)
  for (let j = 1, at = path(0), r = wide; j <= n; j++) {
    const next = path(j / n),
      s = radius(j / n)
    run.push(run[j - 1] + Math.hypot(next.distanceTo(at), s - r))
    wide = max(wide, s)
    at = next
    r = s
  }
  // Slow swellings and lopsided bulges. Their phase comes from the size of the
  // stem, so they do not disturb the random numbers of the rest of the plant.
  const seed = b.phase + wide * 941 + run[n] * 577
  const sway = (j) => run[j] / wide
  const girth = (s) => 1 + warp * (1.3 * sin(0.83 * s + seed) + 0.9 * sin(1.9 * s + 2.3 * seed))
  const bulge = (s, a) => 1 + warp * (0.8 * sin(a + 1.1 * s + seed) + 0.6 * sin(2 * a - 1.6 * s + 1.7 * seed) + 0.5 * sin(3 * a + 2.3 * s))
  // Start at a different areole on every stem, so scars do not line up.
  const first = Math.floor(abs(sin(seed) * 7919)) % period
  const tier = run.map((s) => first + s / (gap * wide))
  const lines = Array.from({ length: ribs }, () => [])
  const tinted = skinTint(b.p, coat)
  const foot = coat.foot * (0.4 + 1.5 * b.p.weathering)
  b.sweep(path, radius, c, {
    rows: n,
    cols: cols ?? ribs * (b.close ? 4 : 2),
    uv: (u, t, j) => skinUV(coat, tier[j], u),
    minRows,
    minCols,
    sculpt: (pt, o, t, a) => {
      const phase = (a * ribs) / tau,
        valley = 1 - abs(2 * (phase - Math.floor(phase)) - 1),
        j = round(t * n),
        s = sway(j)
      const point = mix(o, pt, (section ? section(a) : 1 - depth * valley ** 0.8) * girth(s) * bulge(s, a))
      const k = round(phase)
      if (k < ribs && abs(phase - k) < 0.001) lines[k][j] = { pt: point, o: o.clone(), tier: tier[j] }
      return point
    },
    paint: (t, a, _, point) => {
      const phase = (a * ribs) / tau,
        valley = 1 - abs(2 * (phase - Math.floor(phase)) - 1)
      // The foot turns to brown cork, higher up on some sides than on others.
      const ragged = 0.2 * sin(3 * a + seed) + 0.16 * sin(5 * a + 9 * point.y + seed) + 0.12 * sin(31 * point.y + 2 * a)
      const cork = clamp(1.15 - point.y / foot + ragged) ** 1.3 * min(1, 2.5 * b.p.weathering)
      return tinted(tone ? tone(t, c) : c, (0.86 + 0.14 * t) * (1 - 0.12 * valley) * (1 - 0.12 * cork), 0.9 * cork)
    },
  })
  return lines
}

// Visit areoles along the crest lines of a pleated stem. The wanted number is
// spread over the crest and every one moves to the nearest areole of the skin.
export function areoles(lines, tiers, visit, from = 0.03, to = 0.985) {
  lines.forEach((line, k) => {
    const odd = 0.5 * (k % 2),
      end = line.length - 1
    let last = -Infinity
    for (let j = 0; j < tiers; j++) {
      const t = from + ((to - from) * (j + odd)) / tiers,
        near = Math.floor(t * end)
      const wanted = line[near].tier + (line[near + 1].tier - line[near].tier) * (t * end - near)
      const site = max(last + 1, round(wanted - odd))
      last = site
      let i = 0
      while (i < end - 1 && line[i + 1].tier < site + odd) i++
      const x = (site + odd - line[i].tier) / (line[i + 1].tier - line[i].tier)
      if (x < 0 || i + x > end * 0.995) continue
      const pt = mix(line[i].pt, line[i + 1].pt, x),
        out = pt.clone().sub(mix(line[i].o, line[i + 1].o, x))
      if (out.lengthSq() < 1e-9) continue
      const along = line[i + 1].pt.clone().sub(line[i].pt).normalize()
      out.addScaledVector(along, -out.dot(along)).normalize()
      visit({ pt, out, along, side: along.clone().cross(out).normalize(), t: (i + x) / end, k, j })
    }
  })
}

// A star of radial spines around one areole, each leaning out of the stem.
export function spines(b, a, n, length, width, c, { lean = 0.5, spin = 0.4, fine = true } = {}) {
  for (let i = 0; i < n; i++) {
    const q = spin + (i * tau) / n + a.k * 0.7 + 0.5 * b.random()
    const dir = shift(a.along.clone().multiplyScalar(cos(q)), a.side, sin(q))
      .addScaledVector(a.out, lean * (0.7 + 0.6 * b.rng()))
      .normalize()
    needle(b, a.pt, dir, length * (0.72 + 0.5 * b.rng()), width, b.varied(c, 0.5), {
      fine,
      across: dir.clone().cross(a.out),
    })
  }
}

// A smooth open flower. Petals keep an even colour, meet in a tinted throat
// and have a rounded, notched or pointed end instead of one shared outline.
export function corolla(b, at, r, c, options = {}) {
  const {
    axis = up,
    petals = 5,
    layers = 1,
    cup = 0.3,
    width = 0.42,
    round: blunt = 5,
    waist = 0.62,
    throat = shade(c, 0.8),
    curl = 0.12,
    rows = 6,
    cols = 4,
    fold = 0.12,
    inner = 0.62,
    start = 0.02,
    ruffle = 0,
    // `square` keeps small petals blunt, `dome` lifts the inner whorls.
    square = 0,
    dome = 0,
    // `bowl` bends a petal out at its base and then upright.
    bowl = 0,
    spin = b.phase,
    eye,
    fine = false,
    flutter = false,
  } = options
  const dir = frame(axis)
  for (let l = 0; l < layers; l++) {
    const k = layers > 1 ? l / (layers - 1) : 0,
      n = max(3, round(petals * (1 - 0.35 * k)))
    const size = r * (1 - (1 - inner) * k)
    for (let i = 0; i < n; i++) {
      const a = spin + ((i + (l % 2) * 0.5 + 0.06 * b.random()) * tau) / n + l * 0.13
      const out = dir(a),
        side = dir(a + pi / 2)
      const lift = cup + k * (1.25 - 0.55 * cup),
        tint = b.varied(c, 0.14)
      const reach = size / sqrt(1 + 0.55 * lift * lift)
      b.patch(
        rows,
        cols,
        2,
        (u, t) => {
          const x = 2 * u - 1
          const w = size * width * (0.06 + t ** waist * max(square, sqrt(max(0, 1 - t ** blunt))) * 1.12)
          const z = size * (lift * (t ** (0.75 + bowl) - curl * 1.6 * t ** 3) + fold * x * x * (0.4 + w / size))
          const wave = ruffle * size * t * t * sin(9 * x + 7 * t + i * 2.1) * abs(x)
          return [
            shift(at, out, start * r + reach * (t + (sin(t * pi * 0.6) - t) * min(1, bowl)) * (1 - (0.1 + 0.12 * bowl) * x * x * t))
              .addScaledVector(side, x * w)
              .addScaledVector(axis, z + wave + (l * 0.015 + dome * k) * r),
            shade(mix(throat, tint, clamp(t * 3.2 - 0.12)), 0.94 + 0.12 * t - 0.05 * x * x),
          ]
        },
        { minRows: 2, minCols: 2, fine: fine || (l > 0 && l < layers - 1 && i % 2 === 1), flutter },
      )
    }
  }
  if (eye)
    b.bead(shift(at, axis, r * (0.05 + 0.1 * cup)), r * 0.13, r * 0.13, eye, { axis, rows: 4, cols: 6 })
}

// A tubular flower that opens into short lobes and joins its stalk at a point.
export function trumpet(b, at, dir, length, r, c, options = {}) {
  const { flare = 1.6, lobes = 5, sag = 0, rows = 6, cols = 10, cut = 0.5, tip = c, waist = 0.62 } = options
  const mouth = 0.7
  b.sweep(
    (t) => shift(at, dir, length * t).addScaledVector(up, -sag * length * t * t),
    (t) => r * (0.3 + waist * sin(min(1, t * 1.7) * pi * 0.5) + (flare - 0.9) * clamp((t - mouth) / (1 - mouth)) ** 1.6),
    c,
    {
      rows,
      cols,
      tile: 2,
      minRows: 3,
      minCols: 5,
      sculpt: (pt, o, t, a) =>
        shift(pt, dir, cut * r * cos(lobes * a) * clamp((t - mouth) / (1 - mouth))),
      paint: (t, a, col) => shade(mix(col, tip, clamp(t * 3 - 1.6)), 0.86 + 0.2 * t),
    },
  )
}

// A solid fleshy leaf. The closed section has a flat face and a rounded back.
export function pulp(b, at, dir, length, width, thick, c, options = {}) {
  const { face = up, shape = (t) => t ** 0.62 * sqrt(max(0, 1 - t ** 4)) * 1.16, neck = 0.14, bend = 0, keel = 0.4, rows = b.close ? 12 : 7, cols = b.close ? 12 : 8, tile = 3, arc = 0, flutter = false, paint, wave, minRows = 3, minCols = 4 } = options
  const side = dir.clone().cross(face).normalize(),
    n = side.clone().cross(dir).normalize()
  const tint = b.varied(c, 0.3)
  const mid = (t) => shift(at, dir, length * t).addScaledVector(n, bend * length * t * t).addScaledVector(side, arc * length * t * t)
  b.patch(
    rows,
    cols,
    tile,
    (u, t) => {
      // Rows close up towards both ends, where the outline turns quickly.
      const y = 0.5 - 0.5 * cos(pi * (0.08 + 0.92 * t)) - (0.5 - 0.5 * cos(pi * 0.08)) * (1 - t)
      const a = u * tau,
        x = cos(a),
        s = sin(a)
      const w = max(neck * (1 - y) ** 2 * (y < 1 ? 1 : 0), shape(y)) + 0.004
      const depth = thick * (0.25 + 0.75 * sqrt(min(1, w))) * (s > 0 ? 0.55 : 1)
      const pt = mid(y)
        .addScaledVector(side, x * w * width)
        .addScaledVector(n, min(w * 3, 1) * depth * s + keel * width * w * x * x + (wave ? wave(y, x) * width : 0))
      const col = shade(tint, 0.86 + 0.16 * y + 0.12 * s)
      return [pt, paint ? paint(y, x, col, s) : col]
    },
    { wrap: true, minRows, minCols, flutter },
  )
  return mid(1)
}

// A broad blade whose rows follow the side veins from the midrib to the margin.
// `outline` gives the margin for each row as [forward, sideways], measured in
// leaf lengths from the petiole, so basal lobes can sweep back behind it.
// `cut` lists rows that stop part of the way, which opens a slit in the margin.
export function lamina(b, at, dir, length, c, options) {
  const {
    outline,
    rows,
    cols = b.close ? 12 : 8,
    face = up,
    droop = 0.25,
    fold = 0.16,
    quilt = 0.02,
    wave = 0,
    waves = 5,
    row = (j) => j / rows,
    axisRow = (t) => t,
    reach = () => 1,
    lift,
    paint,
    vein,
    minRows = 6,
    minCols = 4,
    flutter = true,
    tile = 1,
  } = options
  const side = dir.clone().cross(face).normalize(),
    n = side.clone().cross(dir).normalize()
  const tint = b.varied(c, 0.22),
    swing = b.rng() * tau
  const place = (x, t, j) => {
    const q = abs(x),
      s = Math.sign(x) || 1
    const m = axisRow(t),
      [ey, ex] = outline(t, s, j)
    const stop = min(q, reach(j, s, t))
    const y = m + (ey - m) * stop,
      w = ex * stop
    const z =
      -droop * (max(0, y) ** 2 + 0.55 * w * w) +
      fold * w * (1 - 0.9 * w) +
      (lift ? lift(j, s, stop, t) : 0) +
      wave * w * stop * sin(waves * tau * t + swing + (s > 0 ? 1.3 : 0)) +
      quilt * sin(pi * min(1, stop * 1.1)) * (j % 2 ? 1 : -1)
    return shift(at, dir, y * length).addScaledVector(side, s * w * length).addScaledVector(n, z * length)
  }
  b.patch(
    rows,
    cols,
    tile,
    (u, _, j) => {
      const t = row(j),
        x = 2 * u - 1
      let col = shade(tint, 0.93 + 0.1 * cos(t * 9 + x * 2) - 0.05 * abs(x))
      if (vein && abs(x) < 0.03) col = mix(col, vein, 0.8)
      return [place(x, t, j), paint ? paint(t, x, col, j) : col]
    },
    { minRows, minCols, flutter },
  )
  // Position on the finished surface, for hairs, dots and other details.
  return (x, t) => place(x, t, 0.5)
}

// A deeply divided blade. Every lobe is a strip from the midrib to the margin,
// so its side vein, curved edges and rounded tip follow the lobe itself.
// `open` gives the part of its space a lobe fills at each distance from the
// midrib. Lobes that touch, part and touch again leave a hole between them.
export function clefts(b, at, dir, length, c, options) {
  const { outline, axisRow, lobes, open, rows = 10, cols = 2, bow = 0.1, droop = 0.2, fold = 0.2, sway = 0.02, vein, paint, minRows = 5 } = options
  const side = dir.clone().cross(up).normalize(),
    n = side.clone().cross(dir).normalize(),
    tint = b.varied(c, 0.22)
  const place = (t, q, s, z = 0) => {
    const m = axisRow(t),
      [ey, ex] = outline(t)
    const y = m + (ey - m) * q + bow * q * q * (1 - t) * min(1, 3 * t),
      w = ex * q
    return shift(at, dir, y * length)
      .addScaledVector(side, s * w * length)
      .addScaledVector(n, (z - droop * (max(0, y) ** 2 + 0.55 * w * w) + fold * w * (1 - 0.9 * w)) * length)
  }
  for (const s of [-1, 1])
    for (let k = 0; k < lobes; k++) {
      const hang = sway * b.random(),
        first = k === 0,
        last = k === lobes - 1
      b.patch(
        rows,
        cols,
        1,
        (u, v) => {
          const x = (1 - 2 * u) * s,
            q = 1 - (1 - v) ** 1.35
          // The leaf tip and the notch at the stalk keep their full outline.
          const part = (last && x > 0) || (first && x < 0) ? 1 : open(q, k, s)
          const t = clamp((k + 0.5 + 0.5 * x * part) / lobes)
          const reach = last || first ? q : q * (1 - 0.05 * x * x)
          const col = shade(tint, 0.97 + 0.07 * (1 - abs(x)) - 0.05 * q)
          return [place(t, reach, s, q * q * (hang - 0.012 * x * x)), paint ? paint(q, x, col) : col]
        },
        { minRows, minCols: 1, flutter: true },
      )
    }
  // The raised midrib covers the line where the lobes meet.
  b.sweep((t) => place(0.17 + 0.8 * t, 0, 1), (t) => length * 0.014 * (1 - 0.8 * t), vein, { rows: 7, cols: 4, tile: 3, minRows: 3, flutter: true })
}

// Margin of a heart or arrow blade. `lobe` is the length of the basal lobes,
// `width` the half width and `sharp` the pull towards a long point.
export function heart({ lobe = 0.3, width = 0.45, sharp = 1, gap = 0.06, shoulder = 0.12 } = {}) {
  return (t) => {
    if (t < 0.3) {
      // Round the lobe from the sinus beside the petiole to its outer edge.
      const a = (t / 0.3) * pi * 0.94
      const mid = (gap + width * 0.93) / 2,
        r = (width * 0.93 - gap) / 2
      return [-lobe * sin(a) ** 0.8 * (1 - 0.18 * cos(a)) + shoulder * (t / 0.3) ** 3, mid - r * cos(a)]
    }
    const s = (t - 0.3) / 0.7
    return [shoulder + (1 - shoulder) * s ** 0.92, width * (0.97 + 0.25 * s * (1 - s)) * max(0, 1 - s ** (1.5 / sharp + 0.35)) ** (0.62 + 0.36 * sharp)]
  }
}
export const heartAxis = (t) => max(0, (t - 0.16) / 0.84) ** 1.15

// A leaf stalk that curves out of the crown and holds its blade at the tip.
export function petiole(b, from, to, r, c, { bow = 0.12, taper = 0.62, rows = 6, cols = 6, sheath = 0 } = {}) {
  const span = to.clone().sub(from),
    lift = span.length() * bow
  const path = (t) => mix(from, to, t).addScaledVector(up, lift * sin(pi * t))
  b.sweep(path, (t) => r * (1 - (1 - taper) * t) * (1 + sheath * (1 - t) ** 5), c, { rows, cols, tile: 3, minRows: 3 })
  return path
}
