import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { lamina, heart, heartAxis, petiole, corolla, trumpet, needle, strand } from './organs.js'
const { sin, cos, abs, sqrt, max, min, floor, round } = Math

const ray = (b, at, a, long, pitch, width, c, opts) => {
  const d = 1 / sqrt(1 + pitch * pitch)
  return b.blade(at, a, long * d, long * d * pitch, width, c, opts)
}
// A pinnate leaf with paired leaflets and one at the tip.
function pinnate(b, at, a, long, pitch, pairs, size, width, c, options = {}) {
  const d = 1 / sqrt(1 + pitch * pitch),
    sag = options.sag ?? 0.12
  const path = (t) => shift(at, polar(a, d, d * pitch), long * t).addScaledVector(up, -sag * long * t * t)
  b.sweep(path, (t) => size * 0.04 * (1 - 0.6 * t), options.stalk ?? c, { rows: 3, cols: 3, tile: 3, minCols: 3 })
  const leaf = { rows: options.rows ?? 4, cols: 2, fold: 0.3, minRows: 2, flutter: true, power: options.power ?? 0.75 }
  for (let i = 0; i < pairs; i++) {
    const t = 0.32 + (0.6 * i) / max(1, pairs - 0.5)
    for (const s of [-1, 1]) ray(b, path(t), a + s * (options.splay ?? 1.05), size * (0.85 + 0.2 * b.rng()), pitch * 0.4 + 0.15 * b.random(), width, b.varied(c, 0.3), { ...leaf, fine: options.fine && i % 2 === 1 })
  }
  ray(b, path(0.97), a, size, pitch * 0.4 - 0.1, width, b.varied(c, 0.3), leaf)
}

// Palmate blade with five toothed lobes and an open sinus at the stalk.
const palmate = (deep, teeth) => (t) => {
  const q = 2.72 * (1 - t) ** 0.95
  const size = 0.62 + 0.38 * cos(q * 0.62) ** 2
  const r = size * (1 - deep + deep * cos(q * 5.7)) * (1 + teeth * (round(t * 14) % 2 ? 1 : -1))
  return [r * cos(q), max(0, r * sin(q) * 0.92)]
}

// Climbers. Each one has its own stem, leaf and flower or fruit.
export function vines(b) {
  const { sweep, bead, stem, phase, base, accent, rng, random, varied, patch, m } = b
  const { form: f, width: w, count } = m
  const pothos = f === 'pothos',
    liana = f === 'liana',
    rose = f === 'climbingRose',
    grape = f === 'grape',
    wisteria = f === 'wisteria'
  const wood = colour(pothos ? '#6f9a45' : grape ? '#7a5c42' : liana ? '#6e5540' : rose ? '#6d6a45' : '#7a6350')
  const white = colour('#ffffff')
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      h = i ? 0.68 + 0.32 * rng() : 1
    const path = (t) =>
      v(
        (i - (count - 1) * 0.5) * 0.068 + 0.077 * sin((liana ? 6 : 9) * t + a) + 0.035 * cos((liana ? 11 : 16) * t + 3 * a),
        t * h,
        0.077 * cos(7 * t + a) + 0.021 * sin((liana ? 12 : 23) * t - a),
      )
    sweep(path, (t) => (liana ? 0.0155 : pothos ? 0.0062 : 0.0065) * (1 - (liana ? 0.6 : 0.73) * t), wood, {
      rows: 38,
      cols: liana ? 8 : 6,
      minRows: 12,
      // Old lianas are flattened and twisted like a rope.
      sculpt: liana ? (pt, o, t, q) => mix(o, pt, 1 + 0.3 * cos(2 * q + 34 * t) + 0.08 * cos(5 * q)) : undefined,
      paint: liana ? (t, q, c) => shade(c, 0.95 + 0.2 * cos(2 * q + 34 * t)) : undefined,
    })
    const nodes = liana ? 15 : rose ? 25 : 24
    for (let j = 1; j < nodes; j++) {
      const t = liana ? 0.56 + (0.44 * j) / nodes : j / nodes,
        at = path(t),
        dir = a + j * 2.93,
        len = w * (1.27 + rng())
      const tip = shift(at, polar(dir), len * 0.5).addScaledVector(up, len * 0.24)
      if (wisteria) pinnate(b, at, dir, 0.14 * (0.8 + 0.4 * rng()), 0.25, 5, 0.05, 0.0105, mix(base, colour('#7fae4e'), 0.35), { rows: 3, sag: 0.4, fine: true })
      else if (liana) {
        // Bipinnate leaves: two forked stalks with a few broad leaflets each.
        stem(at, tip, 0.0022, 0.0018, base, { cols: 3 })
        for (const s of [-1, 1]) pinnate(b, tip, dir + s * 0.7, 0.1, 0.05, 4, 0.047, 0.0135, base, { rows: 3, sag: 0.3 })
      } else if (rose) pinnate(b, at, dir, 0.075 * (0.8 + 0.5 * rng()), 0.35, 1 + (j % 2), 0.055, 0.0115, base, { rows: 3, splay: 0.85, power: 0.9 })
      else {
        const out = polar(dir, 1, 0.55).normalize(),
          hand = shift(at, out, len * (pothos ? 0.55 : 0.6))
        stem(at, hand, 0.0021, 0.0016, pothos ? wood : mix(base, colour('#a0604a'), 0.35), { cols: 3 })
        // Leaves turn their faces outwards and hang from the stalk.
        const down = polar(dir + 0.3 * random(), 0.75, -0.95).normalize()
        const size = (pothos ? 2.35 : grape ? 2.1 : 1.75) * w * (0.8 + 0.4 * rng())
        // Yellow marbling streaks break up into uneven patches, stronger on some leaves.
        const gold = pothos ? 0.2 + 0.8 * rng() : 0,
          streaks = pothos ? Array.from({ length: 84 }, () => rng()) : null,
          tint = varied(pothos ? mix(base, colour('#4f9c35'), 0.6) : base, 0.4)
        lamina(b, hand, down, size, tint, {
          outline: pothos ? heart({ lobe: 0.2, width: 0.4, sharp: 0.85, gap: 0.03 }) : grape ? palmate(0.12, 0.05) : palmate(0.24, 0),
          axisRow: pothos ? heartAxis : (y) => max(0, (y - 0.3) / 0.7) ** 1.1,
          rows: pothos ? 11 : 14,
          cols: 6,
          droop: 0.12,
          fold: pothos ? 0.24 : 0.12,
          wave: grape ? 0.06 : 0.03,
          quilt: 0.008,
          vein: pothos ? undefined : mix(base, colour('#cfdc9a'), f === 'ivy' ? 0.28 : 0.35),
          paint: pothos
            ? (y, x, c, k) => mix(c, accent, 0.85 * clamp(((0.65 * streaks[k * 7 + round(3 * x + 3)] + 0.35 * streaks[(k >> 1) * 7 + (x > 0 ? 6 : 0)]) * gold * 1.7 - 0.62) * 2.6))
            : undefined,
        })
      }
      if (rose && t > 0.24) {
        // Dense trusses of small, soft, many-petalled rosettes.
        for (let k = 0; k < (j % 3 === 0 ? 3 : j % 3 === 1 ? 2 : 0); k++) {
          const q = dir + 0.9 + k * turn,
            pt = shift(at, polar(q, 0.022 + 0.017 * sqrt(k), 0.035 + 0.012 * random()), 1)
          stem(at, pt, 0.0012, 0.0012, base, { cols: 3 })
          corolla(b, pt, 0.027 * (0.85 + 0.3 * rng()), mix(mix(accent, colour('#ffd93f'), 0.45), colour('#fff3b8'), 0.35 * rng()), {
            axis: polar(q, 0.75, 0.7).normalize(),
            petals: 6,
            layers: 2,
            cup: 0.25,
            width: 0.36,
            round: 6,
            square: 0.7,
            dome: 0.12,
            inner: 0.55,
            rows: 3,
            cols: 2,
            throat: shade(accent, 0.88),
            spin: k,
          })
        }
      }
      if (t < 0.42 || (!grape && !wisteria) || j % 6) continue
      const long = grape ? 0.135 : 0.3 + 0.1 * rng(),
        // Fruit and flowers hang clear of the leaves on the open side.
        top = shift(at, polar(dir), 0.03).addScaledVector(v(0, 0, 1), grape ? 0.075 : 0.05)
      stem(at, top, 0.0022, 0.002, base, { cols: 4 })
      stem(top, shift(top, up, -long), 0.0021, 0.001, mix(base, colour('#a9b36a'), 0.4), { cols: 4 })
      if (grape)
        // Separate round berries with a pale bloom taper towards the tip.
        for (let k = 0; k < 38; k++) {
          const s = (k + 0.5) / 38,
            r = 0.0098 * (0.9 + 0.2 * rng())
          const pt = shift(top, up, -long * (0.12 + 0.88 * s)).addScaledVector(polar(k * turn), 0.031 * (1 - 0.82 * s) + 0.004)
          bead(pt, r, r, varied(mix(accent, colour('#7f7fae'), 0.12 + 0.2 * rng()), 0.5), { rows: 5, cols: 6, minRows: 3, paint: (u, x, c) => shade(mix(c, colour('#9a9bc4'), 0.28 * u), 0.9 + 0.2 * u) })
        }
      else {
        const pale = mix(accent, white, 0.3),
          deep = mix(accent, colour('#5b3fa6'), 0.55)
        for (let k = 0; k < 52; k++) {
          const s = (k + 0.5) / 52,
            q = k * turn,
            reach = 0.03 * (1 - 0.78 * s) + 0.005,
            size = 0.0215 * (1 - 0.6 * s)
          const node = shift(top, up, -long * (0.04 + 0.96 * s)),
            pt = shift(node, polar(q, 1, 0.25), reach)
          needle(b, node, polar(q, 1, 0.25).normalize(), reach, 0.0016, base, { fine: k % 2 === 0 })
          const out = polar(q),
            side = polar(q + pi / 2)
          // A pale upright standard stands behind a violet keel.
          patch(2, 2, 2, (u, y) => {
            const x = 2 * u - 1
            return [shift(pt, up, size * (1.1 * y - 0.1)).addScaledVector(side, size * x * [0.25, 0.85, 0.5][round(y * 2)]).addScaledVector(out, size * (0.25 * y - 0.25 * x * x)), mix(pale, white, 0.3 * y)]
          }, { minRows: 1, minCols: 1 })
          patch(2, 2, 2, (u, y) => {
            const x = 2 * u - 1
            return [shift(pt, out, size * y * 0.95).addScaledVector(side, size * x * [0.15, 0.42, 0.08][round(y * 2)]).addScaledVector(up, size * (-0.35 * y - 0.35 * x * x + 0.1)), shade(deep, 0.95 + 0.25 * y)]
          }, { minRows: 1, minCols: 1, fine: k % 3 === 0 })
        }
      }
    }
    if (!liana || i > 2) continue
    // Giant woody pods twist as they hang, pinched between their seeds.
    const top = path(0.74 - 0.08 * i),
      a2 = a + 1.2,
      pod = colour('#6b4528')
    const hub = shift(top, polar(a2), 0.05)
    stem(top, hub, 0.004, 0.004, wood)
    patch(27, 6, 3, (u, t) => {
      const x = 2 * u - 1,
        q = a2 + 2.6 * t,
        seed = abs(sin(9 * pi * t))
      const pt = shift(hub, up, -0.25 * t).addScaledVector(polar(q), x * 0.0215 * (0.62 + 0.38 * seed) * min(1, 9 * t + 0.2) * min(1, 9 * (1 - t) + 0.15)).addScaledVector(polar(q + pi / 2), 0.0065 * seed * (1 - x * x) + 0.012 * sin(5 * t))
      return [pt, shade(pod, 0.72 + 0.45 * seed * (1 - 0.4 * x * x))]
    }, { minRows: 12, minCols: 3 })
  }
}

// Grass tree. A charred trunk of packed leaf bases, a round crown of wiry
// leaves over a dead skirt, and a tall, furry flower spike.
export function grassTree(b) {
  const { sweep, base, accent, rng, random, varied, phase } = b
  const h = 0.4,
    char = colour('#3a3029')
  sweep((t) => polar(phase, 0.02 * sin(3 * t), h * t), (t) => 0.082 * (1 + 0.14 * (1 - t) ** 4 + 0.05 * sin(5 * t)), char, {
    rows: 26,
    cols: 20,
    minRows: 8,
    minCols: 8,
    sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.075 * cos(10 * a + round(t * 26) * pi)),
    paint: (t, a, c) => mix(shade(c, 0.75 + 0.5 * (0.5 + 0.5 * cos(10 * a + round(t * 26) * pi))), colour('#7d6448'), 0.3 * max(0, cos(3 * a + 5 * t))),
  })
  const at = polar(phase, 0.003, h),
    n = 640
  for (let i = 0; i < n; i++) {
    const t = i / n,
      y = -0.86 + 1.84 * t,
      a = i * turn,
      ring = sqrt(max(0, 1 - y * y))
    const dir = polar(a, ring, y).normalize(),
      dead = y < -0.32,
      long = (dead ? 0.36 : 0.43) * (0.85 + 0.25 * rng()),
      sag = dead ? 0.1 : 0.16 * ring
    strand(b, (s) => shift(at, dir, long * s + 0.02).addScaledVector(up, 0.03 - sag * long * 2.2 * s * s), 0.0068, varied(dead ? mix(colour('#a58a5c'), colour('#6f5b44'), rng() * 0.7) : mix(base, colour('#6c8a56'), 0.5 * rng()), 0.4), { rows: 4, side: polar(a + pi / 2, 1, 0.4 * random()), flutter: true, fine: i % 3 !== 0 })
  }
  const lean = polar(phase + 1, 0.03)
  sweep((t) => shift(at, up, 0.56 * t).addScaledVector(lean, t), (t) => 0.0125, mix(base, colour('#8a7a50'), 0.6), { rows: 4, cols: 7, tile: 3 })
  const brown = mix(accent, colour('#7a5a36'), 0.55)
  sweep(
    (t) => shift(at, up, 0.54 + 0.56 * t).addScaledVector(lean, 1 + t),
    (t) => 0.0235 * min(1, 0.5 + 8 * t) * sqrt(max(0.001, 1 - max(0, (t - 0.86) / 0.14) ** 2)),
    brown,
    {
      rows: 60,
      cols: 10,
      tile: 3,
      minRows: 8,
      minCols: 5,
      sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.13 * cos(5 * a + round(t * 60) * pi)),
      paint: (t, a, c) => mix(shade(c, 0.78 + 0.4 * (0.5 + 0.5 * cos(5 * a + round(t * 60) * pi))), colour('#f2ead0'), cos(5 * a + round(t * 60) * pi) > 0.5 && t > 0.3 && t < 0.8 ? 0.5 : 0),
    },
  )
}

// A small round leaf on eight outline points, tilted about its own axis.
function disc(b, at, dir, size, c, fine) {
  const side = dir.clone().cross(up).normalize(),
    n = side.clone().cross(dir).normalize()
  side.addScaledVector(n, 0.5 * b.random()).normalize()
  const wide = [0.12, 0.46, 0.44, 0.2]
  b.patch(3, 1, 3, (u, t, j) => [
    shift(at, dir, size * [0, 0.34, 0.76, 1][j]).addScaledVector(side, (2 * u - 1) * wide[j] * size).addScaledVector(n, 0.3 * size * t * (1 - t)),
    shade(c, 0.88 + 0.16 * t),
  ], { minRows: 2, fine, flutter: true })
}

// Old man saltbush. Small mealy leaves cover a dense, rounded crown.
export function saltbush(b) {
  const { sweep, base, accent, rng, random, varied, phase, m } = b
  const wood = colour('#8b7a66'),
    silver = mix(base, colour('#c3ccb8'), 0.5)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      u = sqrt((i + 0.5) / m.count)
    const top = polar(a, 0.62 * u, 0.92 * sqrt(1 - 0.62 * u * u) * (0.9 + 0.14 * rng()))
    const path = (t) => polar(a + 0.25 * sin(3 * t + i), 0.05 * u + (0.62 * u - 0.05 * u) * t ** 0.9, top.y * t ** 1.15)
    sweep(path, (t) => 0.0085 * (1 - 0.75 * t), wood, { rows: 6, cols: 4, tile: 3 })
    for (let k = 0; k < 10; k++) {
      const t = 0.24 + (0.76 * k) / 9,
        from = path(t),
        q = a + k * turn
      const long = (0.2 - 0.07 * t) * (0.8 + 0.4 * rng()),
        dir = polar(q, 1, 0.35 + 0.9 * rng()).normalize()
      needle(b, from, dir, long, 0.006, wood, { fine: false })
      for (let j = 0; j < 7; j++) {
        const at = shift(from, dir, long * (0.12 + 0.13 * j)),
          size = 0.056 * (0.72 + 0.5 * rng())
        disc(b, at, polar(q + j * turn, 1, 0.2 + 0.9 * random()).normalize(), size, varied(mix(silver, accent, 0.4 * rng()), 0.6), j % 2 === 1)
      }
      if (t > 0.8 && k % 2) for (let j = 0; j < 5; j++) b.bead(shift(from, dir, long * (0.8 + 0.09 * j)), 0.011, 0.011, varied(mix(accent, colour('#c9b48a'), 0.5)), { rows: 2, cols: 4, fine: j % 2 === 0 })
    }
  }
}

// Sturt's desert pea. Heads of long, pointed scarlet flowers droop around
// the top of a stalk, each with a glossy black boss.
export function desertPea(b) {
  const { sweep, bead, base, accent, rng, random, phase, m } = b
  const leaf = mix(base, colour('#9fb09a'), 0.55),
    ink = colour('#0d090c')
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      r = sqrt((i + 0.3) / m.count)
    const path = (t) => polar(a + 0.3 * sin(4 * t + i), r * (0.12 + 0.85 * t), 0.03 + 0.07 * sin(pi * t))
    sweep(path, (t) => 0.0085 * (1 - 0.5 * t), mix(leaf, colour('#a56a52'), 0.4), { rows: 8, cols: 5, tile: 3 })
    for (let k = 0; k < 8; k++) pinnate(b, path(0.12 + 0.125 * k), a + k * 2.5, 0.24, 1 + 0.5 * random(), 5, 0.085, 0.019, leaf, { rows: 2, sag: 0.35, power: 0.5, fine: true, splay: 1.15 })
    const foot = path(0.5 + 0.35 * rng()),
      top = shift(foot, polar(a + 1, 0.06), 1).setY(0.44 + 0.08 * rng())
    petiole(b, foot, top, 0.0085, mix(leaf, colour('#8a6a50'), 0.3), { bow: 0.02, cols: 5 })
    const n = 6
    for (let k = 0; k < n; k++) {
      const q = a + (k * tau) / n,
        at = shift(top, polar(q, 0.052, 0.005 - 0.02 * (k % 2)), 1),
        out = polar(q)
      b.stem(top, at, 0.0045, 0.005, leaf, { cols: 4 })
      // The standard sweeps up to a point; the keel is a long hanging beak.
      ray(b, at, q, 0.2, 2.6, 0.034, accent, { tile: 3, rows: 7, cols: 4, fold: 0.5, power: 0.7, flare: -0.6, arch: 0.03, paint: (u, x, c) => shade(accent, 0.95 + 0.2 * u) })
      ray(b, shift(at, out, 0.012), q, 0.235, -3.1, 0.026, accent, { tile: 3, rows: 7, cols: 4, fold: 1, power: 0.6, flare: -0.9, arch: -0.035, paint: (u, x, c) => shade(accent, 0.86 + 0.25 * u) })
      for (const s of [-1, 1]) ray(b, shift(at, out, 0.01), q + s * 0.55, 0.1, -1.6, 0.0125, accent, { tile: 3, rows: 4, cols: 2, fold: 0.5, arch: -0.01 })
      bead(shift(at, polar(q, 0.026, 0.012), 1), 0.0235, 0.031, ink, { axis: polar(q, 0.35, 1).normalize(), rows: 6, cols: 9, tile: 3, paint: (t, x, c) => mix(ink, colour('#5a4a66'), 0.35 * max(0, cos(x)) ** 6 * sin(pi * t)) })
    }
  }
}

// Emu bush. Narrow leaves and small, curved, two-lipped flowers whose lower
// lip rolls back below the stamens.
export function emuBush(b) {
  const { sweep, base, accent, rng, random, varied, phase, m } = b
  const wood = colour('#83705a')
  const yellow = colour('#f0cf62')
  for (let i = 0; i < m.count + 1; i++) {
    const a = phase + i * turn,
      u = sqrt((i + 0.4) / (m.count + 1)),
      h = 0.96 * sqrt(1 - 0.55 * u * u) * (0.86 + 0.18 * rng())
    const path = (t) => polar(a + 0.2 * sin(4 * t + i), 0.05 * u + 0.6 * u * t, h * t ** 1.1)
    sweep(path, (t) => 0.0092 * (1 - 0.75 * t), wood, { rows: 7, cols: 5, tile: 3 })
    for (let k = 0; k < 11; k++) {
      const t = 0.2 + 0.078 * k,
        from = path(t),
        q = a + k * turn,
        long = 0.17 * (0.7 + 0.5 * rng()),
        dir = polar(q, 1, 0.6 + 0.7 * rng()).normalize()
      needle(b, from, dir, long, 0.0055, wood, { fine: false })
      for (let j = 0; j < 7; j++) ray(b, shift(from, dir, long * (0.14 + 0.165 * j)), q + j * turn, 0.08 * (0.8 + 0.35 * rng()), 0.45 + 0.6 * random(), 0.0092, varied(mix(base, colour('#7d9a55'), 0.35 * rng())), { rows: 3, cols: 2, minRows: 2, arch: 0.006, fold: 0.3, flutter: true, fine: j % 3 === 1 })
      if (k % 2 === i % 2) continue
      const s = q + 1.3,
        at = shift(from, dir, long * 0.55),
        out = polar(s, 1, 0.12).normalize(),
        root = shift(at, polar(s, 1, -0.5), 0.032)
      b.stem(at, root, 0.0016, 0.0016, base, { cols: 3 })
      const pink = varied(accent, 0.35),
        size = 0.062
      trumpet(b, root, out, size, 0.0105, mix(pink, yellow, 0.12), { flare: 1.15, cut: 0.1, rows: 4, cols: 6, sag: 0.12, tip: pink, lobes: 2 })
      const mouth = shift(root, out, size * 0.93).addScaledVector(up, -0.006)
      for (const e of [-0.4, 0.4]) ray(b, mouth, s + e, 0.026, 0.75, 0.0065, pink, { rows: 3, cols: 2, tile: 2, arch: 0.004 })
      // Lower lip, reflexed under the tube, with its paler spotted face.
      b.patch(4, 2, 2, (w, t) => {
        const x = 2 * w - 1
        return [shift(mouth, out, 0.014 * sin(2.9 * t)).addScaledVector(up, -0.016 * (1 - cos(2.6 * t))).addScaledVector(polar(s + pi / 2), x * 0.007 * (1 - 0.5 * t)), t === 0.5 && x ? shade(pink, 0.4) : mix(pink, yellow, 0.35)]
      })
      for (let z = 0; z < 3; z++) needle(b, mouth, shift(out, polar(s + z - 1, 0.25, 0.25 * random()), 1).normalize(), 0.034, 0.0022, colour('#f1ddb0'), { fine: z > 0 })
    }
  }
}

// Double garden flowers. Radius, petals in the outer whorl, whorls, cup,
// petal width, end shape, inner size, ruffle and rows by columns of a petal.
const doubles = {
  rose: { r: 0.112, petals: 6, layers: 6, cup: 0.8, width: 0.58, round: 8, inner: 0.4, dome: 0.1, bowl: 0.9, curl: 0.1, ruffle: 0.02, grid: [5, 4] },
  peony: { r: 0.165, petals: 8, layers: 6, cup: 0.95, width: 0.46, round: 8, inner: 0.55, dome: 0.14, bowl: 1, curl: 0.06, ruffle: 0.06, grid: [4, 4] },
  dahlia: { r: 0.145, petals: 15, layers: 7, cup: 0.06, width: 0.185, round: 3, inner: 0.3, dome: 0.26, curl: 0.12, ruffle: 0, grid: [4, 2] },
}
export function doubleFlowers(b) {
  const { sweep, bead, base, accent, rng, random, varied, phase, m } = b
  const f = m.form,
    d = doubles[f]
  const rose = f === 'rose',
    peony = f === 'peony'
  const count = peony ? m.count + 1 : m.count
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      r = sqrt((i + 0.2) / count),
      h = (i ? 0.66 + 0.3 * rng() : 1) * 0.92
    const path = (t) => polar(a + 0.12 * sin(5 * t + i), r * (0.12 + 0.3 * t), h * t)
    const cane = rose ? mix(base, colour('#7a5a3a'), 0.35) : base
    sweep(path, (t) => (rose ? 0.0085 : 0.0075) * (1.1 - 0.4 * t), cane, { rows: 8, cols: 6, tile: 3 })
    if (rose) for (let k = 0; k < 9; k++) needle(b, path(0.1 + 0.09 * k), polar(k * turn, 1, -0.3).normalize(), 0.018, 0.009, colour('#8c4a36'))
    const n = rose ? 8 : peony ? 7 : 8
    for (let k = 0; k < n; k++) {
      const t = 0.14 + (0.72 * k) / n,
        q = a + (f === 'dahlia' ? k * pi * 0.5 + floor(k / 2) : k * turn),
        at = path(t)
      if (rose) pinnate(b, at, q, 0.15 * (1 - 0.3 * t), 0.55, 2, 0.092, 0.029, varied(base, 0.3), { rows: 6, power: 0.55, splay: 1.15, sag: 0.35 })
      else if (peony) {
        // Leaves divide into three stalked parts, each cut into lance lobes.
        const tip = shift(at, polar(q, 1, 0.6).normalize(), 0.09)
        b.stem(at, tip, 0.0045, 0.0035, mix(base, colour('#9a4a44'), 0.3), { cols: 4 })
        for (const s of [-0.85, 0, 0.85]) for (const e of [-0.42, 0, 0.42]) if (s === 0 || e) ray(b, shift(tip, polar(q + s), 0.02), q + s + e, 0.145 * (e ? 0.85 : 1), 0.05 + 0.15 * random(), 0.021, varied(base, 0.3), { rows: 5, cols: 2, fold: 0.3, arch: 0.02, flutter: true })
      } else pinnate(b, at, q, 0.13, 0.5, 1, 0.105, 0.03, base, { rows: 7, power: 0.7, sag: 0.3 })
    }
    const lean = polar(a, 0.16 + 0.3 * r, 1).normalize(),
      size = d.r * (i ? 0.82 + 0.2 * rng() : 1),
      top = path(1),
      green = mix(base, colour('#8aa556'), 0.35)
    // A green calyx joins the stem to the bloom.
    bead(shift(top, lean, 0.004), size * 0.15, size * 0.17, green, { axis: lean, rows: 5, cols: 8, tile: 3 })
    corolla(b, shift(top, lean, size * 0.03), size * (rose ? 0.62 : 0.5), green, { axis: lean, petals: 5, cup: rose ? -0.35 : 0.1, width: 0.24, round: 2, rows: 3, cols: 2, throat: green })
    corolla(b, shift(top, lean, size * 0.1), size, varied(accent, 0.3), {
      axis: lean,
      petals: d.petals,
      layers: d.layers,
      cup: d.cup,
      width: d.width,
      round: d.round,
      inner: d.inner,
      curl: d.curl,
      ruffle: d.ruffle,
      dome: d.dome,
      bowl: d.bowl,
      waist: 0.55,
      rows: d.grid[0],
      cols: d.grid[1],
      throat: shade(accent, rose ? 0.55 : 0.7),
      flutter: true,
      spin: a,
    })
  }
}

// Tulip. Six smooth petals form a closed cup directly on the thick stem.
export function tulip(b) {
  const { sweep, patch, base, accent, rng, random, varied, phase, m } = b
  const green = mix(base, colour('#9db58d'), 0.3)
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i,
      r = 0.27 * sqrt((i + 0.2) / m.count),
      foot = polar(a, r),
      h = i ? 0.66 + 0.2 * rng() : 0.86
    const path = (t) => shift(foot, polar(a, 0.09 * t * t, h * t), 1)
    sweep(path, 0.0088, mix(green, colour('#a9bf7a'), 0.3), { rows: 6, cols: 7, tile: 3 })
    for (let k = 0; k < 3; k++) {
      const q = a + k * 2.2 + 0.3 * random(),
        long = (0.56 - 0.09 * k) * (0.9 + 0.2 * rng())
      ray(b, shift(foot, up, 0.03 * k), q, long, 2.1 - 0.4 * k, 0.045 - 0.006 * k, varied(green, 0.4), { rows: 9, cols: 6, fold: 0.7, arch: -0.05, power: 0.5, flare: -0.5, ripple: 0.05, twist: 0.3 * random(), flutter: true })
    }
    const at = path(1),
      axis = polar(a, 0.12, 1).normalize(),
      side = polar(a + pi / 2),
      front = side.clone().cross(axis).normalize(),
      size = 0.15 * (0.88 + 0.2 * rng()),
      tint = varied(accent, 0.35)
    for (let k = 0; k < 6; k++) {
      const inner = k % 2,
        q = (k * tau) / 6
      patch(8, 6, 2, (u, t) => {
        const x = 2 * u - 1,
          // Round shoulders that narrow to a soft point.
          w = 0.78 * sqrt(max(0, 1 - max(0, (t - 0.52) / 0.48) ** 2.2)) * min(1, 0.35 + 2.4 * t),
          s = q + x * w
        const radius = size * (inner ? 0.37 : 0.4) * sin(pi * min(1, 0.06 + 0.7 * t)) ** 0.62 * (1 + 0.05 * (1 - x * x))
        const pt = shift(at, axis, size * (0.98 * t - 0.02 - 0.02 * x * x)).addScaledVector(side, cos(s) * radius).addScaledVector(front, sin(s) * radius)
        return [pt, shade(mix(tint, colour('#f6d36a'), 0.55 * clamp(1 - 7 * t)), 0.92 + 0.18 * t - 0.08 * (abs(x) < 0.05 ? 1 : 0))]
      }, { minRows: 4, minCols: 3 })
    }
  }
}

// Lavender. Grey needle leaves form a mound below thin bare stalks, each
// with a short spike of packed whorls.
export function lavender(b) {
  const { base, accent, rng, random, varied, phase, m } = b
  const grey = mix(base, colour('#a5b39c'), 0.4),
    n = m.count + 10
  for (let i = 0; i < n * 9; i++) {
    const t = (i + 0.5) / (n * 9),
      a = i * turn,
      r = sqrt(t),
      at = polar(a, 0.2 * r, 0.02 + 0.28 * (1 - r * r) * rng())
    ray(b, at, a + 0.6 * random(), 0.19 * (0.75 + 0.5 * rng()), 0.35 + 2.2 * (1 - r) + 0.4 * random(), 0.0068, varied(grey, 0.6), { rows: 3, cols: 1, minCols: 1, minRows: 2, arch: 0.012, fold: 0, flutter: true, fine: i % 2 === 1 })
  }
  for (let i = 0; i < n; i++) {
    const a = phase + i * turn,
      r = sqrt((i + 0.4) / n),
      dir = polar(a, 0.62 * r, 1).normalize(),
      foot = polar(a, 0.12 * r, 0.14),
      long = (0.86 - 0.2 * r) * (0.86 + 0.2 * rng())
    const tip = shift(foot, dir, long)
    b.stem(foot, tip, 0.0036, 0.0028, mix(grey, base, 0.4), { cols: 3 })
    const whorls = 6
    for (let k = 0; k < whorls; k++) {
      const t = k / (whorls - 1),
        at = shift(tip, dir, k ? -0.045 + 0.135 * t : -0.085),
        w = 0.0165 * (1 - 0.35 * t)
      for (let j = 0; j < 5; j++) {
        const q = (j * tau) / 5 + k * 0.6,
          out = polar(q, 1, 0.75).normalize()
        b.bead(shift(at, polar(q), w * 0.62), w * 0.5, w * 0.95, varied(mix(accent, colour(j % 2 ? '#5d4a9c' : '#a48be0'), 0.35), 0.4), { axis: out, rows: 3, cols: 4, fine: j % 2 === 1 })
      }
    }
  }
}

// Baccharis trimera. Slender stems with three thin, flat, interrupted wings
// and small whitish heads along their upper part.
export function wingedStems(b) {
  const { stem, bead, base, accent, phase, rng, varied, m } = b
  for (let i = 0; i < m.count + 8; i++) {
    const d = phase + turn * i,
      u = sqrt((i + 0.4) / (m.count + 8)),
      foot = polar(d, 0.12 * u),
      tip = polar(d, 0.12 * u + 0.34 * u * (0.7 + 0.5 * rng()), (0.97 - 0.3 * u) * (0.84 + 0.18 * rng()))
    const tint = varied(mix(base, colour('#7fa050'), 0.3), 0.4)
    stem(foot, tip, 0.0042, 0.0026, tint, { cols: 4 })
    const parts = 8,
      axis = tip.clone().sub(foot)
    for (let j = 0; j < parts; j++) {
      const start = mix(foot, tip, 0.05 + (0.93 * j) / parts)
      for (let k = 0; k < 3; k++) {
        const out = polar(d + (k * tau) / 3 + 0.25 * j),
          w = m.width * 0.78 * (1 - 0.35 * (j / parts))
        // Each wing is one thin strip with a squared shoulder.
        b.patch(3, 1, 1, (x, t) => [shift(start, axis, (0.92 / parts) * [0, 0.12, 0.86, 1][round(t * 3)]).addScaledVector(out, 0.0025 + x * w * [0.1, 0.8, 1, 0.12][round(t * 3)]), shade(tint, 0.85 + 0.35 * x)], { minRows: 2, flutter: true })
      }
    }
    for (let j = 0; j < 15; j++) {
      const t = 0.56 + 0.44 * (j / 15),
        q = polar(j * turn, 1, 0.5).normalize(),
        at = shift(mix(foot, tip, t), q, 0.0065)
      bead(at, 0.0068, 0.0095, varied(mix(accent, colour('#ffffff'), 0.25)), { axis: q, rows: 3, cols: 5, fine: j % 3 === 1 })
    }
  }
}
