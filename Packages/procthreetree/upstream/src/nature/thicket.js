import { pi, turn, origin, polar, up, shift, mix, shade, colour } from './brush.js'
import { corolla, needle, pulp, trumpet } from './organs.js'

const { sin, cos, sqrt, max } = Math
const bone = colour('#c2ae93')

// A zigzag has an abrupt bend at every node. The short terminal forks
// of the silver thicket instead taper to a point and carry no leaves.
function thorns({ m, phase, base, accent, random, stem, blade, close }) {
  const silver = m.form === 'stenoclada'
  const comosa = m.form === 'comosa'
  const foot = shift(origin, up, silver ? 0.26 : comosa ? 0.34 : 0.087)
  stem(origin, foot, silver ? 0.084 : 0.044, 0.034, shade(base, 0.62), { cols: 10 })
  function split(start, a, span, r, depth) {
    const end = shift(
      start,
      polar(a, span * (0.53 + 0.4 * random()), span * ((comosa ? 0.41 : 0.72) + 0.31 * random())),
      1,
    )
    const joint = shift(mix(start, end, 0.52), polar(a + pi * 0.5), span * (silver ? 0.08 : 0.283))
    stem(start, joint, r, 0.76 * r, base, { cols: 5 })
    stem(joint, end, 0.76 * r, depth ? 0.58 * r : 0.0005, base, { cols: 5 })
    if (comosa) {
      stem(joint, shift(joint, polar(a - 1.3, 0.052, 0.025), 1), 0.005, 0.0001, bone, { cols: 4 })
      if (!depth) blade(end, a, 0.032, 0.01, 0.011, accent, { rows: 3, cols: 2 })
    } else if (!silver) {
      blade(joint, a + 1.5, 0.041, 0.014, 0.015, accent, { rows: 4, cols: 2, flare: 0.7 })
    } else if (depth <= 1) {
      stem(joint, shift(joint, polar(a + 1.9, 0.041, 0.032), 1), 0.007, 0.0002, accent, { cols: 4 })
    }
    if (depth) {
      split(end, a + 0.91 + 0.62 * random(), span * 0.77, 0.693 * r, depth - 1)
      split(joint, a - 1.54 + 0.38 * random(), span * 0.78, 0.652 * r, depth - 1)
    }
  }
  for (let i = 0; i < m.count; i++)
    split(
      mix(origin, foot, 1 - (0.49 * i) / m.count),
      phase + turn * i,
      m.width * (0.651 + 0.18 * random()),
      silver ? 0.035 : 0.018,
      close ? 5 : 4,
    )
}

// Alluaudia dumosa. A short trunk forks again and again into thick, almost
// leafless grey rods with blunt tips and scattered short spines.
function rods(b) {
  const { phase, base, accent, random, rng, sweep, close } = b
  const grey = mix(base, colour('#9a8f7c'), 0.45)
  function rod(at, dir, length, r, depth) {
    const side = polar(phase + r * 5000, 0.14 * random())
    const path = (t) => shift(at, dir, length * t).addScaledVector(side, length * sin(pi * t)).addScaledVector(up, 0.12 * length * t * t)
    const c = b.varied(depth ? grey : mix(grey, accent, 0.25), 0.3)
    sweep(path, (t) => r * (1 - 0.22 * t) * (depth ? 1 : 1 - 0.6 * max(0, (t - 0.86) / 0.14)), c, {
      rows: depth > 2 ? 7 : depth ? 5 : 8,
      cols: depth > 2 ? 9 : 6,
      minRows: 2,
      tile: depth > 1 ? 0 : 3,
      paint: (t, a, col) => shade(col, 0.95 + 0.09 * cos(3 * a + 24 * t)),
    })
    if (depth < 3)
      for (let i = 0; i < (close ? 22 : 11); i++) {
        const t = (i + rng()) / 11.5,
          q = i * turn
        const out = polar(q, 1, 0.25).normalize()
        if (t > 0.96) continue
        needle(b, shift(path(t), out, r * 0.75), out, 0.014, 0.0055, bone)
        if (!depth && i % 2) needle(b, shift(path(t), out, r * 0.8), shift(out, up, 0.8).normalize(), 0.017, 0.013, accent)
      }
    if (!depth) return
    const n = depth > 1 ? 3 : 2,
      spin = rng() * pi * 2
    for (let j = 0; j < n; j++) {
      const lean = depth > 3 ? 0.62 : 0.5
      const out = dir.clone().addScaledVector(polar(spin + (j * 2 * pi) / n + 0.5 * random(), lean), 1)
      out.y = max(out.y, 0.72)
      rod(path(j ? 0.98 - 0.2 * rng() : 1), out.normalize(), length * (depth === 4 ? 1.05 : 0.95) * (0.82 + 0.3 * rng()), r * (j ? 0.7 : 0.78), depth - 1)
    }
  }
  rod(origin, shift(up, polar(phase), 0.06).normalize(), 0.17, 0.034, 4)
}

// Tall trees of the spiny forest. Long unbranched arms carry rows of leaves.
function spinyTree(b) {
  const { m, phase, base, accent, random, rng, sweep, patch, close } = b
  const octopus = m.form === 'didierea',
    n = octopus ? m.count : m.count * 2
  const bark = mix(base, colour('#a39584'), 0.5),
    fork = octopus ? 0.17 : 0.33,
    thick = octopus ? 0.05 : 0.024
  const trunk = (t) => polar(phase, 0.012 * sin(4 * t), fork * t)
  sweep(trunk, (t) => thick * (1.05 - 0.2 * t + 0.35 * (1 - t) ** 6), bark, { rows: 9, cols: 12, tile: 0, minRows: 4 })
  for (let i = 0; i < n; i++) {
    const a = phase + turn * i,
      q = sqrt((i + 0.3) / n),
      start = trunk(1 - (octopus ? 0.4 : 0.55) * (i / n))
    const reach = m.width * (octopus ? 0.35 + 0.75 * q : 0.12 + 0.72 * q),
      top = octopus ? (0.98 - start.y) * (1 - 0.45 * q + 0.24 * random()) : (1 - start.y) * (1 - 0.24 * q + 0.07 * random())
    const sway = octopus ? 0.07 * random() : 0.02 * random(),
      side = polar(a + pi / 2)
    const path = (t) =>
      shift(start, polar(a, reach * (octopus ? 1.25 * sin(1.9 * t) - 0.18 * t * t : sin(1.35 * t)), top * (octopus ? t ** 1.25 : t)), 1).addScaledVector(side, sway * sin(4.4 * t))
    const r = (octopus ? 0.023 : 0.0125) * (1 + 0.15 * random())
    const rad = (t) => r * (1.15 - 0.5 * t) * sqrt(max(0.01, 1 - t ** 24))
    sweep(path, rad, bark, { rows: octopus ? 16 : 11, cols: octopus ? 7 : 6, tile: 0, minRows: 5, paint: (t, x, c) => shade(c, 0.92 + 0.1 * cos(5 * x)) })
    const leaves = (octopus ? 330 : 150) * (close ? 2 : 1)
    for (let j = 0; j < leaves; j++) {
      const t = (octopus ? 0.16 : 0.12) + ((octopus ? 0.84 : 0.88) * (j + rng())) / leaves,
        z = octopus ? j * turn : (j % 5) * 1.257 + 0.35 * t
      const out = polar(z),
        at = shift(path(Math.min(1, t)), out, rad(Math.min(0.97, t)) * 0.8)
      const dir = octopus ? shift(out, up, 0.15 + 0.9 * rng() + 2 * max(0, t - 0.9) * 10).normalize() : shift(out, up, 0.9).normalize()
      const long = octopus ? 0.044 + 0.022 * rng() : 0.017,
        wide = octopus ? 0.0062 : 0.0145
      if (j % (octopus ? 4 : 3) === 0) {
        needle(b, at, shift(out, up, 0.2 * random()).normalize(), octopus ? 0.03 : 0.012, 0.004, bone)
        if (t < 0.24) continue
      }
      const across = polar(z + pi / 2),
        c = b.varied(accent, 0.45)
      patch(
        2,
        1,
        1,
        (u, y) => [
          shift(at, dir, long * y)
            .addScaledVector(across, (u - 0.5) * wide * [0.35, 1, octopus ? 0.1 : 0.55][Math.round(y * 2)])
            .addScaledVector(up, octopus ? 0.006 * y * y : 0),
          shade(c, 0.85 + 0.3 * y),
        ],
        { fine: j % 3 === 0 },
      )
    }
  }
}

function columns({ m, phase, base, accent, random, stem, blade, sweep, close }) {
  const curved = m.form === 'procera',
    small = m.form === 'montagnacii',
    trailing = m.form === 'trollii'
  const top = shift(origin, up, curved ? 0.173 : 0.056)
  stem(origin, top, 0.044, 0.032, base, { cols: 12 })
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i,
      q = (i + 0.18) / m.count
    const start = mix(origin, top, 1 - q * 0.42)
    const height = (1 - start.y) * (1 - q * (trailing ? 0.98 : 0.306) + random() * 0.11)
    const path = (t) =>
      shift(
        start,
        polar(a, m.width * (0.086 + q ** 0.54) * (curved ? sin(1.64 * t) : t), height * t),
        1,
      )
        .addScaledVector(
          polar(a + pi / 2),
          sin(t * pi * (curved ? 2 : 1)) * q * (curved ? 0.048 : 0.087),
        )
        .addScaledVector(up, trailing ? 0.148 * sin(t * pi) * q : 0)
    const radius = small ? 0.025 : 0.02
    const thickness = (t) => radius * (1.14 - 0.43 * t - 0.67 * t ** 16)
    sweep(path, thickness, base, {
      rows: 18,
      minRows: 6,
      cols: 9,
      minCols: 5,
      paint: (t, a, c) => shade(c, 0.81 + 0.17 * cos(5 * a + t * 12) + 0.23 * t),
    })
    // Tiny paired blades alternate with ranks of spines. Keep their
    // spacing along the curved axis when the mesh is reduced.
    const n = close ? 64 : 45
    for (let j = 0; j < n; j++) {
      const t = 0.114 + (0.867 * j) / n,
        angle = a + j * (small ? 2.76 : turn)
      const root = shift(path(t), polar(angle), 0.85 * thickness(t))
      const point = shift(
        root,
        polar(angle, 1, 0.274 + random() * 0.33),
        small ? 0.048 : 0.034,
      )
      stem(root, point, 0.0039, 0.00023, bone, { cols: 3, fine: true })
      if (t < (curved ? 0.153 : 0.09)) continue
      for (const sign of [-1, 1]) {
        const size =
          (trailing ? 0.065 : small ? 0.031 : 0.04) *
          (1 + 0.186 * random())
        blade(
          root,
          angle + sign * 0.48,
          size * 0.721,
          size * 0.87,
          size * (trailing ? 0.114 : 0.386),
          accent,
          {
            rows: 4,
            cols: 2,
            minRows: 2,
            arch: size * 0.135,
            flare: 0.39,
            power: 0.594,
            twist: sign * 0.6,
          },
        )
      }
    }
  }
}

// Pachypodium brevicaule. Rounded knobs crowd into one silver-grey mass.
function cobble(b) {
  const { phase, base, accent, bead, rng, stem, close } = b
  const grey = colour('#c2bfb4')
  const dome = (a, t) => {
    const q = t * pi * 0.5
    return polar(a, sin(q) * (1 + 0.07 * cos(3 * a + 1) + 0.04 * cos(5 * a)), 0.5 * cos(q))
  }
  // Coils of old growth circle every knob, darker towards the seams.
  const skin = (t, a, c) => shade(c, 0.58 + 0.46 * t ** 0.6 + 0.045 * cos(34 * t + a))
  b.patch(9, 22, 3, (u, t) => [dome(u * pi * 2, max(0.01, t)), shade(grey, 0.5)], { wrap: true, minRows: 4, minCols: 9 })
  const n = 40
  for (let i = 0; i < n; i++) {
    const t = i ? ((i + 0.3) / n) ** 0.62 : 0.02,
      a = phase + i * turn
    const at = dome(a, t),
      out = shift(at, up, 0.12 + 0.34 * (1 - t)).setY(max(0.1, at.y * 1.7)).normalize()
    const r = (0.25 - 0.045 * t) * (0.86 + 0.3 * rng())
    bead(shift(at, out, -r * 0.18), r, r * 0.86, b.varied(grey, 0.25), {
      axis: out,
      rows: close ? 11 : 6,
      cols: close ? 16 : 10,
      tile: 3,
      minRows: 4,
      minCols: 6,
      paint: skin,
      shape: (z, q) => 1 + 0.07 * cos(2 * q + i) + 0.05 * cos(3 * q - i),
    })
    const top = shift(at, out, r * 0.66)
    if (t < 0.93)
      for (let j = 0; j < 3; j++) {
        const dir = shift(polar(j * 2.1 + i, 0.9), out, 0.8).normalize()
        pulp(b, top, dir, 0.1 + 0.03 * rng(), 0.034, 0.007, base, { face: out, rows: 4, cols: 6, bend: -0.2, minRows: 2 })
      }
    if (i % 6 !== 1 || t > 0.8) continue
    const lean = shift(out, up, 0.7).normalize(),
      tip = shift(top, lean, 0.16)
    stem(top, tip, 0.008, 0.011, mix(base, accent, 0.4), { cols: 6 })
    corolla(b, tip, 0.12, accent, { axis: shift(lean, polar(i), 0.35).normalize(), petals: 5, cup: 0.18, width: 0.44, round: 6, rows: 5, cols: 4, throat: shade(accent, 0.72) })
  }
}

function pachypodium(b) {
  const { m, phase, base, accent, stem, sweep, blade, random } = b
  const column = m.form === 'geayi',
    tall = column || m.form === 'lamerei' || m.form === 'rutenbergianum'
  const dense = m.form === 'densiflorum',
    red = m.form === 'baronii'
  const grey = colour(column ? '#a09186' : red ? '#918168' : '#978d7a')
  const height = column ? 0.91 : tall ? 0.57 : red ? 0.327 : 0.241
  const radius = column ? 0.057 : tall ? 0.076 : red ? 0.096 : 0.241
  const axis = (t) => polar(phase, tall ? 0.025 * sin(pi * t) ** 2 : 0, height * t)
  const swollen = !tall && !red
  if (swollen)
    // A smooth flask that is widest near the soil and runs into the branches.
    sweep((t) => axis(1.06 * t), (t) => radius * (0.52 + 0.56 * sin(pi * (0.12 + 0.72 * t)) - 0.12 * t) * sqrt(max(0.001, 1 - t ** 6)), grey, {
      rows: 18,
      cols: 22,
      tile: 3,
      minRows: 8,
      minCols: 11,
      sculpt: (pt, o, t, a) => mix(o, pt, 1 + (0.09 * cos(3 * a + 1.5 * t + phase) + 0.05 * cos(5 * a - 3 * t)) * (0.4 + 0.6 * sin(pi * t))),
      paint: (t, a, c) => shade(mix(c, colour('#c5beb0'), 0.45 * t), 0.86 + 0.16 * t + 0.03 * cos(4 * a)),
    })
  else
    sweep(axis, (t) => radius * (1.1 - 0.51 * t + 0.157 * sin(t * pi) - 0.58 * t ** 12), grey, {
      rows: 22,
      cols: 17,
      minRows: 9,
      minCols: 11,
      sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.05 * cos(6 * a + 2 * t) + 0.012 * sin(5 * a + 39 * t)),
    })
  function prickles(path, size, n) {
    for (let i = 0; i < n; i++) {
      const t = 0.068 + (0.91 * i) / n,
        angle = phase + i * turn
      const pt = shift(path(t), polar(angle), size * (1 - 0.38 * t))
      for (const sign of [-1, 1])
        stem(pt, shift(pt, polar(angle + sign * 0.41, 0.024, 0.015), 1), 0.0048, 0.00018, bone, {
          cols: 4,
          fine: true,
        })
    }
  }
  if (!swollen) prickles(axis, radius, tall ? 123 : 57)
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i,
      q = (i + 0.15) / m.count
    const s = axis(0.975 - q * 0.41)
    const w = column ? 0 : m.width * (0.17 + 0.841 * q ** 0.59)
    const h = column ? 0.031 : (dense ? 0.534 : 0.382) * (1 - 0.67 * q + 0.22 * random())
    const path = (t) => shift(s, polar(a, w * (0.72 * t + 0.28 * sin(t * pi * 0.72)), h * t), 1)
    const r = tall ? 0.033 : red ? 0.027 : 0.053
    const end = path(1)
    {
      sweep(path, (t) => r * (1.3 - 0.72 * t + (swollen ? 1.1 * (1 - t) ** 5 : 0) + 0.02 * sin(44 * t)), swollen ? mix(grey, colour('#c5beb0'), 0.3) : grey, {
        rows: 14,
        cols: 8,
        tile: 3,
        minRows: 4,
      })
      prickles(path, r, tall ? 37 : 19)
    }
    const count = column ? 48 : tall ? 26 : dense ? 7 : 11
    for (let j = 0; j < count; j++) {
      const u = j / count,
        angle = a + j * turn,
        span = (tall ? 0.17 : 0.117) * (1 + 0.24 * random())
      const tilt = -0.51 + u * 1.85
      blade(
        end,
        angle,
        span * cos(tilt),
        span * sin(tilt),
        span * (column ? 0.052 : tall ? 0.096 : red ? 0.24 : 0.179),
        base,
        {
          arch: 0.19 * span,
          power: 0.594,
          twist: 0.331 * random(),
          flare: column ? 0 : 0.59,
          paint: (t, x, c) =>
            Math.abs(x) < 0.061 ? c.lerp(column ? colour('#c9967d') : bone, 0.455) : c,
        },
      )
    }
    if (column || (!red && i % 3 === 1)) continue
    const spike = shift(
      end,
      polar(a + 0.512, 0.069, tall ? 0.076 : red ? 0.252 : 0.293 + 0.11 * random()),
      1,
    )
    stem(end, spike, 0.007, 0.004, base)
    for (let j = 0; j < (swollen || red ? 4 : 3); j++) {
      const dir = polar(a + j * turn, 0.83, 0.66).normalize()
      const hub = shift(spike, dir, swollen ? 0.07 : 0.052)
      // A narrow tube opens into five separate, slightly twisted lobes.
      trumpet(b, spike, dir, swollen ? 0.076 : 0.06, 0.0125, mix(accent, base, 0.15), { flare: 1.1, cut: 0, rows: 4, cols: 6 })
      corolla(b, hub, tall ? 0.044 : 0.047, accent, { axis: dir, petals: 5, cup: 0.22, width: 0.42, round: 4.5, waist: 0.8, curl: 0.25, rows: 5, cols: 3, spin: j, throat: red ? colour('#fff4d4') : shade(accent, 0.7) })
    }
  }
}
export const thicketForms = {
  stenoclada: thorns,
  decarya: thorns,
  comosa: thorns,
  procera: columns,
  ascendens: spinyTree,
  montagnacii: columns,
  dumosa: rods,
  didierea: spinyTree,
  trollii: columns,
  lamerei: pachypodium,
  geayi: pachypodium,
  rutenbergianum: pachypodium,
  rosulatum: pachypodium,
  brevicaule: cobble,
  densiflorum: pachypodium,
  horombense: pachypodium,
  baronii: pachypodium,
}
