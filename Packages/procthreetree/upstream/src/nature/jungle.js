import { v, origin, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { lamina, heart, heartAxis, petiole, pulp, corolla, trumpet, needle } from './organs.js'
const { sin, cos, abs, sqrt, max, min, round } = Math

const oval = (width, waist = 0.8, blunt = 0.62) => (y) => [y + 0.06 * (1 - y) * min(1, 5 * y), width * sin(pi * y ** waist) ** blunt]
// A blade given by its pitch and length instead of its reach and rise.
const ray = (b, at, a, long, pitch, width, c, opts) => {
  const d = 1 / sqrt(1 + pitch * pitch)
  return b.blade(at, a, long * d, long * d * pitch, width, c, opts)
}

// Bracts of a heliconia head, their length, depth and thickness, the spike
// length and whether it hangs. Every spike grows out of the top of a shoot.
const spikes = {
  rostrata: { hang: true, bracts: 14, long: 0.185, deep: 0.05, span: 0.52, heads: 3, tip: '#ffd21f', edge: 0.5 },
  chartacea: { hang: true, bracts: 9, long: 0.2, deep: 0.034, span: 0.56, heads: 3, tip: '#b9c79a', edge: 0.6 },
  hirsuta: { bracts: 6, long: 0.13, deep: 0.013, span: 0.2, heads: 3, tip: '#ffc52c', edge: 0.4 },
  stricta: { bracts: 7, long: 0.215, deep: 0.034, span: 0.27, heads: 4, tip: '#7d9a35', edge: 0.4 },
}
export function heliconia(b) {
  const { base, accent, phase, rng, random, varied, sweep, m } = b
  const s = spikes[m.form],
    edge = colour(s.tip)
  const canes = s.hang ? 8 : Math.max(9, m.count)
  for (let i = 0; i < canes; i++) {
    const a = phase + i * turn,
      bears = i < s.heads,
      r = sqrt((i + 0.3) / canes)
    const foot = polar(a, 0.13 * r),
      high = (bears ? (s.hang ? 0.8 : 0.62) : 0.6 + 0.14 * rng()) - (bears ? 0.05 * i : 0)
    const lean = 0.05 + 0.14 * r
    const cane = (t) => shift(foot, polar(a, lean * t ** 1.6, high * t), 1)
    sweep(cane, (t) => 0.0125 * (1 - 0.45 * t), varied(mix(base, colour('#7f9a4c'), 0.35)), { rows: 7, cols: 6, tile: 3, minRows: 3 })
    // Paddle leaves alternate in two ranks and clear the flowering side.
    const rank = a + pi / 2 + 0.3 * random(),
      leaves = s.hang ? (bears ? 2 : 3) : bears ? 3 : 4
    for (let k = 0; k < leaves; k++) {
      const t = 0.52 + (0.48 * k) / (leaves - 1),
        q = rank + k * pi + 0.2 * random()
      // The hanging species hold a few large upright blades on long stalks.
      const pitch = s.hang ? 1.15 + 2.1 * (k / leaves) + 0.25 * random() : 0.75 + 1.1 * t * (k / leaves),
        from = cane(t),
        at = shift(from, polar(q, 1, pitch + 0.8).normalize(), s.hang ? 0.15 : 0.085)
      petiole(b, from, at, 0.007, base, { bow: 0.04, rows: 3, cols: 5 })
      lamina(b, at, polar(q, 1, pitch).normalize(), (m.form === 'stricta' ? 0.36 : s.hang ? 0.52 : 0.4) * (0.88 + 0.22 * rng()), varied(base, 0.4), {
        outline: oval(m.form === 'hirsuta' ? 0.13 : s.hang ? 0.195 : 0.2, 0.86, 0.5),
        rows: m.form === 'stricta' ? 11 : 9,
        cols: m.form === 'stricta' || s.hang ? 6 : 4,
        droop: s.hang ? 0.42 : 0.5,
        fold: s.hang ? 0.22 : 0.4,
        wave: 0.05,
        quilt: 0.004,
        vein: mix(base, colour('#b4c97a'), s.hang ? 0.32 : 0.6),
      })
    }
    if (!bears) continue
    // The spike continues the shoot, over an arching stalk when it hangs.
    const top = cane(1),
      out = polar(a),
      flat = polar(a + pi / 2)
    const n = s.bracts,
      zig = (t) => 0.007 * (abs(((t * n) % 2) - 1) * 2 - 1)
    const path = s.hang
      ? (t) => {
          const w = clamp(t / 0.24)
          const y = t < 0.24 ? 0.13 * sin(w * 2.35) : 0.0925 - s.span * ((t - 0.24) / 0.76)
          return shift(top, out, 0.17 * (1 - cos(min(1, w) * pi * 0.5)) + 0.02 * t).addScaledVector(up, y).addScaledVector(flat, t > 0.24 ? zig((t - 0.24) / 0.76) : 0)
        }
      : (t) => shift(top, up, (0.1 + s.span) * t).addScaledVector(out, 0.03 * t).addScaledVector(flat, t > 0.25 ? zig((t - 0.25) / 0.75) : 0)
    const from = s.hang ? 0.24 : 0.25
    sweep(path, (t) => 0.0085 * (1 - 0.45 * t), accent, { rows: 14 + n, cols: 6, tile: 3, minRows: 8, paint: (t, x, c) => mix(base, c, clamp(t * 6 - 0.6)) })
    for (let k = 0; k < n; k++) {
      const t = k / (n - 1),
        at = path(from + (1 - from) * t),
        sign = k % 2 ? 1 : -1
      const twist = m.form === 'chartacea' ? k * 0.2 : s.hang ? k * 0.11 : 0
      const across = flat.clone().multiplyScalar(sign * cos(twist)).addScaledVector(out, sign * sin(twist))
      const lift = s.hang ? (t > 0.9 ? -1.4 : m.form === 'chartacea' ? 0.12 - 0.35 * t : -0.12 - 0.4 * t) : 0.55 + 0.9 * t
      const dir = across.clone().addScaledVector(up, lift).normalize(),
        size = s.long * (1 - 0.45 * t)
      // Boat-shaped: thin across, deep at the base, hooked at the point.
      pulp(b, shift(at, dir, -0.012), dir, size, s.deep * (1 - 0.3 * t), s.deep * 0.62, accent, {
        face: out,
        tile: 3,
        rows: s.hang ? 5 : 7,
        cols: s.hang ? 6 : 8,
        keel: 0,
        neck: 0.5,
        // Claws curve up to a point.
        bend: 0,
        arc: s.hang && t < 0.9 ? 0.2 * Math.sign(dir.clone().cross(out).dot(up)) : 0,
        shape: (y) => (0.62 + 0.5 * sin(pi * min(1, y * 1.5))) * (1 - y) ** 0.75,
        paint: (y, x, c) => {
          const upper = x * Math.sign(dir.clone().cross(out).dot(up))
          return mix(shade(accent, 0.95 + 0.12 * y), edge, clamp((upper - 0.55) * 2.4) * s.edge * 1.6 + (m.form === 'rostrata' ? clamp((y - 0.62) * 4) : clamp((y - 0.88) * 7) * 0.7))
        },
      })
      if (k % 2 === 0 && t < 0.8) needle(b, shift(at, dir, size * 0.35).addScaledVector(up, s.deep * 0.5), shift(dir, up, 0.5).normalize(), size * 0.26, 0.007, colour('#e9e08a'), { across: out })
    }
  }
}

// Tall bare canes carry one tuft of arrow-shaped leaves each.
export function arrowhead(b) {
  const { base, accent, phase, rng, random, varied, sweep, m } = b
  const cane = mix(base, colour('#8d8a63'), 0.55)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      foot = polar(a, 0.2 * sqrt(i / m.count)),
      high = i ? 0.62 + 0.24 * rng() : 0.84
    const path = (t) => shift(foot, polar(a, 0.09 * t * t * (i ? 1 : 0.2), high * t), 1)
    sweep(path, (t) => 0.0125 * (1.25 - 0.55 * t), cane, { rows: 16, cols: 8, tile: 3, minRows: 4, paint: (t, x, c) => shade(c, 0.93 + 0.1 * cos(95 * t)) })
    for (let j = 0; j < 7; j++) {
      const t = (j + 0.4) / 7,
        q = a + j * turn + 0.2 * random(),
        from = path(0.86 + 0.14 * t)
      const at = shift(from, polar(q, 1, 0.45 + 1.7 * t).normalize(), 0.17 * (0.85 + 0.25 * rng()))
      petiole(b, from, at, 0.0072, mix(base, accent, 0.25), { bow: 0.08, rows: 5, cols: 5, sheath: 0.6 })
      lamina(b, at, polar(q, 1, -0.75 + 1.1 * t).normalize(), 0.225 * (0.88 + 0.24 * rng()), varied(base, 0.4), {
        // Two long pointed lobes reach back on both sides of the stalk.
        outline: heart({ lobe: 0.72, width: 0.5, sharp: 0.95, gap: 0.1, shoulder: 0.06 }),
        axisRow: heartAxis,
        rows: 18,
        cols: 6,
        droop: 0.22,
        fold: 0.28,
        wave: 0.03,
        quilt: 0.01,
        vein: mix(base, accent, 0.6),
      })
    }
  }
}

// Dieffenbachia. Broad leaves on clasping stalks crown a thick, ringed cane.
export function dumbcane(b) {
  const { base, accent, phase, rng, random, varied, sweep, m } = b
  const path = (t) => polar(phase, 0.08 * t * t, 0.5 * t)
  sweep(path, (t) => 0.028 * (1 - 0.22 * t), mix(base, colour('#7f9b57'), 0.55), { rows: 18, cols: 10, tile: 3, minRows: 5, paint: (t, a, c) => shade(c, 0.92 + 0.14 * cos(56 * t)) })
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.3) / m.count,
      a = phase + i * turn + 0.15 * random(),
      from = path(0.62 + 0.38 * t)
    const at = shift(from, polar(a, 1, 0.55 + 2.3 * t * t).normalize(), 0.2 * (1 - 0.15 * t))
    petiole(b, from, at, 0.012, mix(base, colour('#86a95c'), 0.45), { bow: 0.08, rows: 5, cols: 6, sheath: 0.9 })
    lamina(b, at, polar(a, 1, -0.2 + 1.7 * t).normalize(), 0.42 * (1 - 0.18 * t) * (0.9 + 0.18 * rng()), varied(base, 0.3), {
      outline: oval(0.25, 0.86, 0.6),
      rows: 24,
      cols: 10,
      droop: 0.34,
      fold: 0.22,
      wave: 0.05,
      quilt: 0.006,
      paint: (y, x, c, j) => {
        // Cream flecks run out from the midrib between the side veins.
        const q = abs(x),
          fleck = sin(j * 2.6 + 3 * x) * cos(j * 1.3 + 9 * q) + 0.35
        if (q < 0.03) return mix(c, accent, 0.75)
        return q < 0.75 ? mix(c, accent, clamp(fleck * 1.3) * 0.8 * (1 - 0.85 * q)) : c
      },
    })
  }
}

// Velvet heart leaves with bright veins on bristly, reddish stalks.
export function velvetLeaf(b) {
  const { base, accent, phase, rng, random, varied, sweep, m } = b
  const path = (t) => polar(phase + 2 * t, 0.05 * t, 0.5 * t)
  sweep(path, 0.012, mix(base, colour('#7d6a4a'), 0.5), { rows: 10, cols: 7, tile: 3 })
  const hair = colour('#b0573f'),
    vein = mix(accent, colour('#cfe58a'), 0.4)
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.4) / m.count,
      a = phase + i * turn,
      from = path(0.15 + 0.85 * t)
    const at = shift(from, polar(a, 1, 0.55 + 1.5 * t).normalize(), 0.31 * (1 - 0.3 * t))
    const stalk = petiole(b, from, at, 0.0075, mix(hair, base, 0.3), { bow: 0.12, rows: 5, cols: 5 })
    for (let k = 0; k < 26; k++) {
      const q = polar(k * turn, 1, 0.5 * random()).normalize()
      needle(b, stalk((k + 1) / 27), q, 0.019, 0.0035, varied(hair))
    }
    lamina(b, at, polar(a + 0.2 * random(), 1, -1.15 + 1.2 * t).normalize(), 0.42 * (0.85 + 0.25 * rng()), varied(base, 0.3), {
      outline: heart({ lobe: 0.34, width: 0.46, sharp: 0.62, gap: 0.01 }),
      axisRow: heartAxis,
      rows: 24,
      cols: 10,
      droop: 0.14,
      fold: 0.16,
      wave: 0.12,
      waves: 3,
      quilt: 0.012,
      paint: (y, x, c, j) => {
        const q = abs(x)
        if (q < 0.03) return mix(c, vein, 0.92)
        const body = mix(c, colour('#3f8a48'), 0.35)
        return j % 4 === 0 ? mix(body, vein, 0.85 * (1 - 0.45 * q)) : body
      },
    })
  }
}

// Ground philodendrons. Broad heart leaves nod on long stalks from the soil.
export function heartLeaf(b) {
  const { base, accent, phase, rng, random, varied, m } = b
  const silver = m.form === 'mamei'
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.4) / m.count,
      a = phase + i * turn
    const at = polar(a, 0.5 * (1 - 0.68 * t) * (0.88 + 0.2 * rng()), 0.36 + 0.5 * t + 0.06 * random())
    petiole(b, polar(a, 0.06 * (1 - t)), at, 0.0125, mix(base, accent, 0.25), { bow: 0.1, rows: 7, cols: 6, sheath: 0.5 })
    lamina(b, at, polar(a + 0.2 * random(), 1, -0.95 + 1.1 * t).normalize(), 0.58 * (0.86 + 0.24 * rng()), varied(base, 0.3), {
      outline: heart({ lobe: 0.36, width: 0.42, sharp: 0.72, gap: 0.02 }),
      axisRow: heartAxis,
      rows: 24,
      cols: 10,
      droop: 0.16,
      fold: 0.18,
      wave: 0.06,
      quilt: 0.013,
      vein: mix(base, accent, 0.7),
      paint: (y, x, c, j) => {
        const q = abs(x)
        // Silver patches fill the spaces between the green side veins.
        if (silver) return j % 4 && q > 0.12 && q < 0.88 ? mix(c, accent, 0.62 * (0.6 + 0.4 * sin(j * 2.3 + 6 * x))) : c
        return j % 4 === 0 ? mix(c, accent, 0.42 * (1 - q)) : c
      },
    })
  }
}

// Fittonia. Short rooting stems with small paired leaves form a low mat.
export function nerve(b) {
  const { base, accent, phase, rng, random, varied, sweep } = b
  const leaf = mix(base, colour('#3f7a3f'), 0.4)
  for (let i = 0; i < 16; i++) {
    const a = phase + i * turn,
      u = sqrt((i + 0.2) / 16)
    const path = (t) => polar(a + 0.4 * t, u * 1.05 * (0.35 + 0.65 * t), 0.05 + (0.42 - 0.2 * u) * t * t + 0.08 * sin(pi * t))
    sweep(path, 0.014, mix(leaf, colour('#9a8a6a'), 0.3), { rows: 5, cols: 5, tile: 3 })
    for (let j = 0; j < 3; j++)
      for (const s of [0, pi]) {
        const t = 0.4 + 0.3 * j,
          q = a + s + (j * pi) / 2 + 0.25 * random()
        lamina(b, shift(path(t), polar(q, 0.03), 1), polar(q, 1, 0.12 + 0.22 * j).normalize(), 0.4 * (1 - 0.16 * j) * (0.88 + 0.24 * rng()), varied(leaf, 0.4), {
          outline: oval(0.32, 0.88, 0.52),
          // Side veins sweep forward, and rows close up to keep them thin.
          axisRow: (y) => y - 0.16 * sin(pi * y) ** 0.8,
          row: (k) => (k % 3 === 1 ? k - 0.74 : k % 3 === 2 ? k + 0.74 : k) / 15,
          rows: 15,
          cols: 8,
          droop: 0.25,
          fold: 0.14,
          quilt: 0,
          tile: 3,
          minRows: 6,
          paint: (y, x, c, k) => {
            if (abs(x) < 0.03) return mix(c, accent, 0.6)
            return k % 3 === 0 && abs(x) < 0.95 ? accent : c
          },
        })
      }
  }
}

// Costus. Leaves spiral up leaning canes that end in a smooth red cone.
export function spiralFlag(b) {
  const { base, accent, phase, random, varied, sweep, m } = b
  for (let j = 0; j < m.count; j++) {
    const a = j * turn + phase,
      h = 0.8 + 0.08 * random()
    const path = (t) => polar(a + 2.2 * t, 0.06 + t * 0.2, t * h)
    sweep(path, (t) => 0.0135 * (1 - 0.25 * t), mix(base, colour('#94a052'), 0.35), { rows: 14, cols: 7, tile: 3 })
    for (let i = 0; i < 15; i++) {
      const t = 0.22 + 0.052 * i
      ray(b, path(t), a + i * 1.136, 0.25 * (0.85 + 0.3 * sin(t * 3)), 0.2 + 0.35 * t, 0.044, varied(base), { flutter: true, arch: 0.045, curve: 0.025, fold: 0.3, power: 0.6, rows: 9, cols: 6, paint: (u, x, c) => (abs(x) < 0.04 ? shade(c, 1.35) : c) })
    }
    const top = path(1),
      axis = polar(a + 2.2, 0.12, 1).normalize()
    const radius = (t) => 0.031 * min(1, 0.72 + 1.6 * t) * sqrt(max(0.0004, 1 - t ** 3.4)),
      long = 0.17
    // Spiral rows of pressed scales, drawn as raised diamonds on one cone.
    sweep((t) => shift(top, axis, -0.012 + long * t), radius, accent, {
      rows: 20,
      cols: 16,
      tile: 3,
      minRows: 8,
      minCols: 8,
      sculpt: (pt, o, t, q) => {
        const n = (cos(4 * q + 22 * t) + 1) * 0.5,
          k = (cos(4 * q - 22 * t) + 1) * 0.5
        return mix(o, pt, 1 + 0.14 * sqrt(n * k))
      },
      paint: (t, q, c) => {
        const n = (cos(4 * q + 22 * t) + 1) * (cos(4 * q - 22 * t) + 1) * 0.25
        return mix(shade(c, 0.58 + 0.55 * n), colour('#ffb43a'), n > 0.85 ? 0.3 : 0)
      },
    })
    for (let i = 0; i < 2; i++) {
      const q = a + 1 + i * 2.4,
        t = 0.6 + 0.16 * i
      trumpet(b, shift(top, axis, long * t).add(polar(q, radius(t) * 0.9)), polar(q, 0.75, 1).normalize(), 0.062, 0.0085, colour('#ff7a2e'), { lobes: 3, flare: 1.1, rows: 4, cols: 6, tip: colour('#ffc04a') })
    }
  }
}

// Sinningia. Quilted velvet leaves lie flat under nodding, closed bells.
export function gloxinia(b) {
  const { base, accent, phase, rng, random, varied, patch, m } = b
  for (let i = 0; i < m.count + 2; i++) {
    const t = i / (m.count + 2),
      a = phase + i * turn
    lamina(b, polar(a, 0.05 * (1 - t), 0.06 + 0.1 * t), polar(a, 1, 0.1 + 0.5 * t).normalize(), 0.5 * (1 - 0.35 * t) * (0.92 + 0.14 * rng()), varied(mix(base, colour('#5d8a4e'), 0.35), 0.3), {
      outline: (y) => {
        const [f, w] = oval(0.34, 0.9, 0.5)(y)
        return [f, w * (1 + 0.035 * cos(44 * y))]
      },
      rows: 15,
      cols: 8,
      droop: 0.2,
      fold: 0.18,
      quilt: 0.016,
      vein: mix(base, colour('#b9cf95'), 0.5),
      paint: (y, x, c, j) => (j % 2 ? c : shade(c, 1.16)),
    })
  }
  const heads = 7
  for (let j = 0; j < heads; j++) {
    const a = phase + 0.6 + j * turn
    const at = polar(a, 0.07 + 0.045 * sqrt(j), 0.52 - 0.022 * j + 0.03 * random())
    petiole(b, polar(a, 0.02, 0.05), at, 0.008, mix(base, colour('#9c6a5a'), 0.35), { bow: 0.06, cols: 6 })
    const dir = polar(a, 1, 0.26 + 0.3 * random()).normalize(),
      side = polar(a + pi / 2),
      other = side.clone().cross(dir).normalize()
    const throat = colour('#6d1247'),
      pale = mix(accent, colour('#ffe3f2'), 0.55)
    const bell = (inner) =>
      patch(
        inner ? 5 : 9,
        20,
        2,
        (u, t) => {
          const q = u * tau,
            lobe = (0.5 + 0.5 * cos(5 * q)) ** 0.45
          // The bell starts closed, swells, then rolls back into five lobes.
          const s = inner ? 0.05 + 0.62 * t : t
          const open = clamp((s - 0.62) / 0.38)
          const r = 0.046 * sin(min(1, s * 1.8) * pi * 0.5) ** 0.7 + 0.075 * open ** 1.5 * (0.6 + 0.4 * lobe)
          const y = 0.16 * min(1, s / 0.72) + 0.03 * open * (1 - open) * 2 - 0.02 * open * open * lobe
          const pt = shift(at, dir, y).addScaledVector(side, cos(q) * r * (inner ? 0.94 : 1)).addScaledVector(other, sin(q) * r * (inner ? 0.94 : 1))
          return [pt, inner ? mix(throat, pale, clamp(t * 1.5 - 0.5)) : shade(mix(pale, accent, clamp(open * 2.6 + 0.15)), 0.95 + 0.12 * open)]
        },
        { wrap: true, minRows: inner ? 3 : 5, minCols: 10 },
      )
    bell(false)
    bell(true)
    for (let k = 0; k < 5; k++) {
      const q = (k * tau) / 5
      const out = shift(side.clone().multiplyScalar(cos(q)), other, sin(q))
      b.blade(shift(at, dir, -0.004), shift(out, dir, 0.7).normalize(), 0.052, 0, 0.014, mix(base, colour('#8bab5c'), 0.5), { axis: dir, rows: 4, cols: 2, arch: -0.01 })
    }
  }
}

// Angel-wing begonia. Crisp silver dots sit on lopsided leaves with red backs.
export function wingBegonia(b) {
  const { base, accent, phase, rng, random, varied, stem, sweep, bead, patch, m } = b
  const silver = colour('#eef2ec'),
    petal = mix(accent, colour('#fff6f4'), 0.7)
  for (let i = 0; i < m.count + 1; i++) {
    const a = phase + i * turn,
      foot = polar(a, 0.05 + 0.03 * i),
      h = i ? 0.55 + 0.35 * rng() : 0.95
    const path = (t) => shift(foot, polar(a, 0.05 * t + 0.13 * t * t, h * t), 1)
    sweep(path, (t) => 0.0105 * (1 - 0.45 * t), mix(shade(base, 0.8), colour('#7c6a4c'), 0.4), { rows: 14, cols: 7, tile: 3, paint: (t, x, c) => shade(c, 0.93 + 0.12 * cos(50 * t)) })
    for (let j = 0; j < 8; j++) {
      const t = 0.24 + j * 0.108,
        node = path(t),
        d = a + (j % 2 ? 1 : -1) * 1.15 + 0.3 * random(),
        hand = j % 2 ? 1 : -1
      const at = shift(node, polar(d, 1, 0.45).normalize(), 0.075)
      stem(node, at, 0.0045, 0.0035, colour('#a5574f'))
      const size = 0.29 * (0.85 + 0.25 * rng()) * (1 - 0.25 * t * t)
      const surface = lamina(b, at, polar(d, 1, -0.62 + 0.25 * random()).normalize(), size, varied(base, 0.3), {
        // One half is far wider and forms a rounded basal ear.
        outline: (y, s) => {
          const big = s === hand
          const w = big ? 0.42 : 0.2,
            ear = big ? 0.3 : 0.05
          return [(1 + ear) * y ** 0.92 - ear * (1 - y) * min(1, 6 * y), w * sin(pi * y ** 0.62) ** 0.66]
        },
        axisRow: (y) => y ** 1.15,
        rows: 13,
        cols: 8,
        droop: 0.26,
        fold: 0.2,
        wave: 0.05,
        quilt: 0.004,
        paint: (y, x, c) => (abs(x) > 0.95 ? mix(c, colour('#a8434b'), 0.5) : c),
      })
      for (let k = 0; k < 20; k++) {
        const y = 0.14 + 0.74 * ((k * 0.7549) % 1),
          x = (((k * 0.5698 + 0.3) % 1) * 2 - 1) * 0.84,
          r = size * (0.011 + 0.012 * rng())
        const p = surface(x, y),
          px = surface(x + 0.03, y).sub(p).normalize().multiplyScalar(r),
          py = surface(x, y + 0.02).sub(p).normalize().multiplyScalar(r * 1.5)
        const n = px.clone().cross(py).normalize().multiplyScalar(size * 0.006)
        if (n.y < 0) n.negate()
        patch(2, 2, 3, (u, t) => {
          const e = 2 * u - 1,
            f = 2 * t - 1,
            round = e && f ? 0.72 : 1
          return [p.clone().add(n).addScaledVector(px, e * round).addScaledVector(py, f * round), silver]
        }, { fine: k % 3 === 2 })
      }
      if (j !== 4 && j !== 7) continue
      // Loose clusters hang from a slender forked stalk.
      const hub = shift(node, polar(d - 1.2, 0.09, -0.015), 1)
      stem(node, hub, 0.003, 0.0025, accent)
      for (let k = 0; k < 9; k++) {
        const q = turn * k,
          pt = shift(hub, polar(q, 0.05 * sqrt((k + 1) / 9), -0.045 - 0.05 * rng()), 1)
        stem(hub, pt, 0.0016, 0.0014, accent, { cols: 3 })
        if (k % 3 === 2) bead(pt, 0.009, 0.014, petal, { rows: 4, cols: 6, depth: 0.6 })
        else corolla(b, pt, 0.029, petal, { axis: polar(q, 0.7, -0.7).normalize(), petals: 4, cup: 0.35, width: 0.4, round: 4, rows: 4, cols: 2, throat: accent, eye: colour('#f2c445') })
      }
    }
  }
}

// Large bromeliads. A wide rosette of waxy straps bears a branched panicle.
export function panicleBromeliad(b) {
  const { base, accent, phase, rng, random, varied, sweep, m } = b
  const giant = m.form === 'imperialis'
  const golden = colour('#f7c92f')
  for (let i = 0; i < m.count; i++) {
    const t = i / m.count,
      angle = i * turn + phase,
      at = polar(angle, 0.05 * (1 - t), 0.02 + 0.06 * t)
    const long = (giant ? 0.5 : 0.56) * (1 - 0.35 * t) * (0.94 + 0.12 * rng())
    const col = giant ? mix(mix(base, colour('#5f8b46'), 0.55), colour('#8e3446'), 0.18 + 0.4 * t) : mix(base, colour('#a8b23c'), 0.45 - 0.3 * t)
    ray(b, at, angle, long, giant ? 0.18 + 1.7 * t : 0.3 + 1.7 * t, giant ? 0.066 : 0.034, varied(col, 0.3), {
      flutter: true,
      power: 0.3,
      flare: giant ? 0.05 : -0.3,
      rows: 14,
      cols: 6,
      arch: long * (giant ? 0.1 : 0.16),
      fold: giant ? 0.35 : 0.55,
      twist: 0.12 * random(),
      paint: (s, x, c) => (giant ? mix(shade(c, 1.05), colour('#93354a'), 0.55 * clamp(s * 2.2 - 1.25) + (abs(x) > 0.9 ? 0.25 : 0)) : mix(shade(c, 1.08), colour('#d9632a'), 0.35 * s * t)),
    })
  }
  const end = v(0, 1, 0),
    skin = giant ? mix(accent, base, 0.25) : accent
  sweep((t) => v(0.012 * sin(4 * t), t, 0), (t) => (giant ? 0.017 : 0.0085) * (1 - 0.7 * t), skin, { rows: 14, cols: 7, tile: 3 })
  const arms = giant ? 26 : 13
  for (let i = 0; i < arms; i++) {
    const t = i / (arms - 1),
      d = phase + i * turn,
      foot = shift(origin, up, (giant ? 0.44 : 0.56) + (giant ? 0.54 : 0.42) * t)
    const reach = (giant ? 0.2 : 0.21) * (1 - 0.72 * t) + 0.035
    const rise = giant ? 0.32 : 0.85 + 0.5 * t
    const path = (s) => shift(foot, polar(d, reach * s, reach * rise * s ** 1.3), 1)
    sweep(path, (s) => (giant ? 0.006 : 0.0034) * (1 - 0.5 * s), skin, { rows: 4, cols: 5, tile: 3 })
    ray(b, foot, d, giant ? 0.085 * (1 - 0.6 * t) : 0.06, 0.7, giant ? 0.026 * (1 - 0.5 * t) : 0.011, giant ? mix(base, accent, 0.4 + 0.5 * t) : accent, { rows: 5, cols: 4, fold: 0.6, tile: 3 })
    const n = max(5, round((giant ? 9 : 14) * (1 - 0.45 * t)))
    for (let j = 0; j < n; j++) {
      const s = 0.14 + (0.86 * j) / (n - 1),
        node = path(s),
        q = d + (j % 2 ? 1 : -1) * (giant ? 0.95 : 0.62)
      if (giant) {
        ray(b, node, q, 0.042, 0.65, 0.0115, skin, { rows: 3, cols: 4, fold: 0.7, tile: 3, minRows: 2 })
        if (j % 2 === i % 2) for (let k = 0; k < 3; k++) ray(b, node, q + (k - 1) * 0.55, 0.075, 0.95 - 0.35 * abs(k - 1), 0.0055, mix(golden, colour('#fff4c0'), 0.45), { rows: 4, cols: 1, minCols: 1, fold: 0.2, arch: 0.012, tile: 2, fine: k === 1 })
      } else
        // Boat-shaped bracts overlap in two flat ranks on every branch.
        ray(b, node, q, 0.05 * (1 - 0.3 * s), 0.75, 0.0125, mix(accent, golden, clamp(0.12 + 0.95 * s + 0.35 * random())), {
          tile: 3,
          fold: 0.95,
          power: 0.6,
          flare: -0.5,
          arch: -0.004,
          rows: 5,
          cols: 4,
          paint: (u, x, c) => mix(c, golden, 0.75 * clamp(u * 1.8 - 0.8)),
        })
    }
  }
}

// Dry-country bromeliads. One has hooked straps, the other banded whips.
export function dryBromeliad(b) {
  const { base, accent, phase, rng, varied, sweep, stem, bead, blade, m } = b
  if (m.form === 'variegata') {
    const white = colour('#e9ece2')
    for (let i = 0; i < 13; i++) {
      const a = phase + i * turn,
        u = sqrt((i + 0.2) / 13),
        long = 0.95 * (0.78 + 0.26 * rng())
      const path = (t) => polar(a, 0.03 + u * (0.34 * t + 0.2 * t * t), long * (t - 0.2 * u * t * t))
      sweep(path, (t) => 0.0115 * (1 - 0.93 * t ** 2.2), varied(base), {
        rows: 26,
        cols: 5,
        tile: 3,
        minRows: 12,
        flutter: true,
        paint: (t, x, c) => (round(t * 26) % 4 < 2 ? shade(c, 0.85) : mix(c, white, 0.85)),
      })
    }
    const top = (t) => v(0.05 * t * t, 0.98 * t, 0.02 * t)
    sweep(top, (t) => 0.0075 * (1 - 0.45 * t), accent, { rows: 9, cols: 6, tile: 3 })
    for (let i = 0; i < 30; i++) {
      const t = i / 30,
        a = i * turn,
        at = top(0.52 + 0.46 * t),
        dir = polar(a, 1, 0.35 + 0.7 * t).normalize(),
        tip = shift(at, dir, 0.032)
      stem(at, tip, 0.0035, 0.0045, accent, { cols: 4 })
      pulp(b, tip, dir, 0.034, 0.0085, 0.0085, accent, { rows: 4, cols: 5, keel: 0, neck: 0.6 })
      if (t > 0.25) trumpet(b, shift(tip, dir, 0.028), dir, 0.035 * (1 - 0.4 * t), 0.006, colour('#8c1f6e'), { lobes: 3, flare: 1.1, rows: 3, cols: 5, cut: 0.2 })
    }
    return
  }
  const red = colour('#c23a36')
  for (let i = 0; i < m.count; i++) {
    const t = i / m.count,
      a = phase + i * turn,
      long = 0.92 * (1 - 0.35 * t) * (0.9 + 0.18 * rng()),
      pitch = 0.18 + 1.5 * t
    const c = mix(mix(base, colour('#7f9445'), 0.4), red, clamp((t - 0.35) * 1.7)),
      w = 0.0175,
      d = 1 / sqrt(1 + pitch * pitch),
      arch = 0.09 * long
    blade(origin, a, long * d, long * d * pitch, w, varied(c, 0.3), { fold: 0.6, arch, power: 0.28, flare: -0.9, flutter: true, rows: 9, cols: 2, minRows: 5, paint: (u, x, col) => mix(shade(col, 1.08), red, abs(x) > 0.9 ? 0.4 : 0.15 * u) })
    // Hooked brown spines line both margins.
    const side = polar(a).cross(up)
    for (let k = 1; k < 9; k++)
      for (const s of [-1, 1]) {
        const u = k / 9.5,
          half = w * (0.012 + sin(pi * u) ** 0.28 * (1 - 0.9 * (u - 0.5)))
        const at = polar(a, long * d * u, long * d * pitch * u + arch * 4 * u * (1 - u) + 0.6 * half).addScaledVector(side, s * half * 0.94)
        needle(b, at, side.clone().multiplyScalar(s).addScaledVector(polar(a), (k + (s > 0 ? 1 : 0)) % 2 ? 0.8 : -0.5).normalize(), 0.017, 0.01, colour('#6d3524'), { across: polar(a) })
      }
  }
  // The spike is mealy white, with bracts and small violet flowers.
  const meal = colour('#e2dccb'),
    top = (t) => v(0, 0.92 * t, 0)
  sweep(top, (t) => 0.023 * (1 - 0.35 * t), mix(meal, red, 0.2), { rows: 8, cols: 8, tile: 3 })
  for (let i = 0; i < 56; i++) {
    const t = i / 56,
      a = i * turn,
      at = top(0.46 + 0.54 * t),
      dir = polar(a, 1, 0.45 + 1.4 * t * t).normalize(),
      size = 0.05 * (1 - 0.45 * t)
    if (i % 9 === 0 && t < 0.7) ray(b, at, a, 0.13 * (1 - 0.6 * t), 0.35, 0.013, mix(red, meal, 0.35), { rows: 5, cols: 3, fold: 0.5 })
    pulp(b, shift(at, dir, 0.006), dir, size, 0.012, 0.011, varied(meal, 0.2), { rows: 4, cols: 5, keel: 0, neck: 0.7, minRows: 2 })
    if (i % 2) bead(shift(at, dir, size * 1.02), 0.0052, 0.009, colour('#7a53a8'), { axis: dir, rows: 3, cols: 5 })
  }
}
