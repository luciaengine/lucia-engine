import { up, polar, shift, mix, shade, colour, turn, pi, tau } from './brush.js'
import { sheet, hair, mound, cover } from './parts.js'
const { sin, sqrt, max, min, abs } = Math

// Axis of a shoot on the carpet: upright in the middle, splayed at the rim.
const splay = (b, a, q, k) => polar(a + 0.6 * b.random(), k * q ** 3 + 0.14 * b.random(), 1).normalize()
function around(axis, angle) {
  const d = polar(angle)
  return d.addScaledVector(axis, -d.dot(axis)).normalize()
}

// Starry heads crowd into a level carpet. Threadlike branches radiate from
// every head, paler and more upright at its centre.
function sphagnum(b) {
  const { base, accent, phase, rng, m } = b
  const surface = mound(b, 1.3, 0.4, mix(base, accent, 0.18), { rows: 9, cols: 30, bumps: 0.05 })
  const heads = m.count * 15,
    young = mix(accent, colour('#e7c85c'), 0.45)
  for (let i = 0; i < heads; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.4) / heads) * 0.99,
      at = surface(a, q)
    const axis = splay(b, a, q, 1.3),
      size = 0.112 * (0.8 + 0.4 * rng())
    const ripe = rng() ** 2,
      tint = b.varied(mix(base, accent, 0.25 + 0.4 * ripe), 0.4)
    for (let k = 0; k < 17; k++) {
      const inner = k > 10,
        lift = inner ? 1.15 : 0.28 + 0.2 * rng()
      const dir = around(axis, i + k * turn)
        .addScaledVector(axis, lift)
        .normalize()
      const root = shift(at, axis, inner ? 0.05 : 0.036),
        len = size * (inner ? 0.62 : 1.05)
      hair(
        b,
        (t) => shift(root, dir, len * t).addScaledVector(axis, inner ? 0 : -0.35 * len * t * t),
        inner ? 0.031 : 0.036,
        inner ? mix(tint, young, 0.35 + 0.4 * ripe) : tint,
        { rows: 2, taper: 0.72, tile: 2, tilt: 0.4 * b.random() },
      )
    }
  }
}

// Smooth catkin-like shoots pack into a silver cushion.
function bryum(b) {
  const { bead, base, accent, phase, rng, random, m } = b
  const surface = mound(b, 1.5, 0.5, mix(base, accent, 0.22), { rows: 9, cols: 28, bumps: 0.07 })
  const shoots = Math.round(m.count * 12.5),
    spread = cover(shoots, 1.5, 0.5)
  for (let i = 0; i < shoots; i++) {
    const a = phase + i * turn,
      q = spread(i) * 0.995,
      at = surface(a, q)
    const axis = splay(b, a, q, 1.2),
      h = 0.085 + 0.035 * rng()
    bead(shift(at, axis, h * 0.75), 0.05, h, mix(base, accent, 0.35 + 0.4 * rng()), {
      axis,
      rows: 4,
      cols: 6,
      tile: 1,
      shape: (z) => 1 - 0.28 * z,
      // Overlapping leaf tips lose their green, so shoots pale upwards.
      paint: (t, x, c) => mix(shade(c, 0.72 + 0.35 * t), accent, 0.75 * t * t),
    })
  }
  for (let i = 0; i < 9; i++) {
    const a = phase + 1.3 + i * turn,
      at = surface(a, 0.75 * sqrt(i / 9)),
      h = 0.36 + 0.14 * rng()
    // The red stalk hooks over and the capsule nods.
    const path = (t) =>
      shift(at, up, h * sin(min(1.18, t * 1.2) * 1.62)).addScaledVector(
        polar(a),
        0.09 * max(0, t - 0.55) ** 1.2 * 4,
      )
    b.sweep(path, 0.0095, colour('#a4502f'), { rows: 8, cols: 4 })
    bead(
      shift(path(1), polar(a, 0.25, -1), 0.05),
      0.03,
      0.06,
      mix(accent, colour('#8d8a3e'), 0.5 + 0.2 * random()),
      {
        axis: polar(a, 0.25, -1).normalize(),
        rows: 4,
        cols: 6,
        shape: (z) => 1 + 0.15 * z,
      },
    )
  }
}

// Leucobryum: low domes covered in fine pale needles.
function cushion(b) {
  const { base, accent, phase, rng, random, m } = b
  const pale = mix(accent, colour('#dfe8cf'), 0.5),
    deep = mix(base, accent, 0.35)
  const spots = [[0, 0, 1, 1]]
  for (let i = 0; i < 6; i++) {
    const a = phase + (i * tau) / 6 + 0.35 * random()
    spots.push([
      Math.cos(a) * (1.05 + 0.2 * rng()),
      Math.sin(a) * (1.05 + 0.2 * rng()),
      0.58 + 0.24 * rng(),
      0.6 + 0.22 * rng(),
    ])
  }
  for (const [x, z, r, h] of spots) {
    const surface = (a, q) =>
      polar(a, r * q * (1 + 0.05 * sin(3 * a + x * 5)), h * 0.86 * sqrt(max(0, 1 - q ** 2.3))).add({
        x,
        y: 0,
        z,
      })
    // The first row closes the underside, which shows when the moss grows on a branch.
    b.patch(
      10,
      20,
      3,
      (u, t, j) => [
        j ? surface(u * tau, 1 - (j - 1) / 9) : polar(0, 0).add({ x, y: 0, z }),
        shade(mix(deep, pale, 0.3), 0.55 + 0.45 * t),
      ],
      { wrap: true, minRows: 10, minCols: 10 },
    )
    const n = Math.round(m.count * 105 * r * r)
    for (let i = 0; i < n; i++) {
      const a = i * turn,
        q = sqrt((i + 0.4) / n) * 0.985,
        at = surface(a, q)
      const axis = polar(a, 1.25 * q ** 2.2, 1.02 - 0.75 * q ** 4).normalize()
      const dir = axis.addScaledVector(polar(rng() * tau), 0.42).normalize(),
        len = 0.1 + 0.055 * rng()
      const tint = mix(deep, pale, 0.3 + 0.7 * rng())
      hair(b, (t) => shift(at, dir, len * (t - 0.12)), 0.03, tint, {
        rows: 1,
        taper: 0.88,
        tile: 2,
        tilt: rng() * pi,
      })
      if (i % 2)
        hair(
          b,
          (t) => shift(at, dir, len * 0.8 * t).addScaledVector(polar(i), 0.05 * t),
          0.028,
          shade(tint, 0.88),
          { rows: 1, taper: 0.88, tile: 2, tilt: rng() * pi },
        )
    }
  }
}

// Polytrichum stands as separate wiry stems. Narrow leaves spread from each
// like the needles of a pine seedling, tightest at the starry top.
function haircap(b) {
  const { bead, base, accent, phase, rng, random, m } = b
  const stems = m.count * 13
  for (let i = 0; i < stems; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.4) / stems),
      h = (0.42 + 0.22 * rng()) * (1 - 0.3 * q ** 3)
    const foot = polar(a, 0.94 * q),
      lean = polar(a, 0.12 * q ** 2 + 0.05 * random())
    const path = (t) => shift(foot, up, h * t).addScaledVector(lean, t * t)
    hair(b, path, 0.014, mix(base, colour('#7a4b2c'), 0.6), { rows: 2, taper: 0.4, tilt: i })
    const tint = b.varied(mix(base, accent, 0.15 + 0.35 * rng()), 0.5)
    for (let k = 0; k < 22; k++) {
      const t = 0.2 + 0.8 * (k / 21) ** 0.72,
        at = path(t),
        d = i + k * turn
      const len = 0.125 * (1 - 0.35 * t ** 8),
        rise = 0.25 + 0.75 * t ** 5
      hair(
        b,
        (s) =>
          shift(at, polar(d), len * s).addScaledVector(
            up,
            len * (rise * s - 0.42 * s * s * (1 - t ** 6)),
          ),
        0.0165,
        mix(tint, accent, 0.45 * t ** 3),
        { rows: 2, taper: 0.9, tile: 1, tilt: 0 },
      )
    }
    if (i % 6) continue
    const top = path(1),
      tip = shift(top, polar(rng() * tau, 0.05, 0.34 + 0.16 * rng()), 1)
    hair(b, (t) => mix(top, tip, t), 0.0095, colour('#a4502c'), { rows: 1, taper: 0.2, tilt: 1 })
    bead(shift(tip, up, 0.02), 0.019, 0.042, colour('#c79245'), {
      axis: polar(a, 0.4, 1).normalize(),
      cols: 5,
      rows: 4,
      shape: (z) => 1 - 0.25 * z,
    })
  }
}

// Flat ribbons fork again and again. Each piece overlaps the last, so the
// thallus stays one continuous sheet with blunt notched ends.
function thallus(b, at, a, len, w, depth, tint, style) {
  const { rng, random } = b
  const last = !depth,
    lift = style.lift + 0.1 * random()
  const bend = 0.25 * random()
  const end = sheet(b, at, a, len, w, tint, {
    from: pi / 2 - lift,
    to: pi / 2 - lift + style.droop,
    narrow: 0.82,
    widest: last ? 0.5 : 0.85,
    tip: last ? 0.48 : 0.2,
    curve: bend,
    cup: style.cup,
    wave: style.wave,
    waves: 1.5,
    tile: 3,
    rib: 0,
    rows: style.rows,
    cols: style.cols,
    light: [0.94, 1.06],
    lobes: style.lobes,
    paint: style.paint,
  })(0, last ? 1 : 0.8)
  if (last) return
  for (const s of [-1, 1])
    thallus(
      b,
      shift(end, polar(a, -0.1 * len), 1),
      a + bend + s * (0.42 + 0.22 * rng()),
      len * (0.78 + 0.2 * rng()),
      w * 0.88,
      depth - 1,
      tint,
      style,
    )
}

function marchantia(b) {
  const { patch, sweep, base, accent, phase, rng, random, close, m } = b
  const style = {
    lift: 0.07,
    droop: 0.1,
    cup: 0.14,
    wave: 0.12,
    rows: 6,
    cols: 6,
    paint: (t, x, c) => mix(shade(c, 1.02 - 0.24 * max(0, 1 - 5 * abs(x))), accent, 0.4 * abs(x) ** 3),
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      foot = polar(a, 0.55 * sqrt((i + 0.05) / m.count), 0.015 + 0.03 * rng())
    thallus(b, foot, a + 0.5 * random(), 0.33, 0.125, 2, b.varied(base, 0.4), style)
    if (i % 2 === 0) {
      // Round splash cups hold the gemmae on the upper surface.
      const at = shift(foot, polar(a + 0.2, 0.2, 0.045), 1)
      patch(
        3,
        10,
        3,
        (u, t) => [
          shift(at, polar(u * tau, 0.045 * (0.25 + 0.75 * t), 0.045 * t * t), 1),
          shade(mix(base, accent, 0.6), 0.6 + 0.5 * t),
        ],
        { wrap: true, minCols: 6 },
      )
    }
    if (i % 3 !== 1) continue
    const h = 0.62 + 0.35 * rng(),
      top = shift(foot, polar(a + 0.6, 0.12, h), 1)
    sweep(
      (t) => mix(foot, top, t).addScaledVector(polar(a), 0.05 * sin(pi * t)),
      0.016,
      mix(accent, base, 0.35),
      { rows: 5, cols: 5 },
    )
    for (let k = 0; k < 9; k++) {
      // Nine drooping fingers form the little palm of the female stalk.
      const d = a + (k * tau) / 9
      sheet(b, top, d, 0.17, 0.028, mix(accent, base, 0.25), {
        from: 1.1,
        to: 2.25,
        narrow: 0.7,
        widest: 0.5,
        tip: 0.5,
        cup: -0.7,
        rows: close ? 6 : 4,
        cols: 2,
      })
    }
  }
}

function lungwort(b) {
  const { base, accent, phase, rng, random, m } = b
  // Single samples sink between the ridges, staggered on every second row.
  const pit = (t, x) => {
    const row = Math.round(t * 9),
      col = Math.round((x + 1) * 3)
    return row % 2 === 1 && (row % 4 === 1 ? col % 2 === 1 : col === 2 || col === 4)
  }
  const style = {
    lift: 0.27,
    droop: 0.2,
    cup: 0.1,
    wave: 0.16,
    rows: 9,
    cols: 6,
    lobes: (s) => 1 + 0.12 * sin(9 * s),
    // Raised pale ridges net the surface around dark pits, as in lung tissue.
    relief: (t, x) => (pit(t, x) ? -0.16 : 0.07),
    paint: (t, x, c) => mix(shade(c, pit(t, x) ? 0.66 : 1.12), accent, pit(t, x) ? 0.1 : 0.45),
  }
  for (let i = 0; i < m.count + 3; i++) {
    const q = i / (m.count + 3),
      a = phase + i * turn
    thallus(
      b,
      polar(a, 0.34 * sqrt(q), 0.12 + 0.2 * (1 - q)),
      a + 0.3 * random(),
      0.42,
      0.115,
      i % 3 ? 2 : 1,
      b.varied(mix(base, accent, 0.15 + 0.2 * rng()), 0.4),
      style,
    )
  }
}

// Xanthoria hugs the bark: small round lobes at the edge, crowded fruiting
// discs with raised rims towards the middle.
function shield(b) {
  const { patch, base, accent, phase, rng, random, m } = b
  const yellow = mix(base, accent, 0.45)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      r = m.width * (i ? 0.62 + 0.4 * rng() : 1.25),
      centre = polar(a, i ? 1.12 + 0.35 * rng() : 0)
    const dome = (q) => 0.085 * sqrt(max(0, 1 - q * q))
    patch(
      6,
      26,
      3,
      (u, t) => {
        const d = u * tau,
          rough = 0.018 * sin(9 * d + 7 * t + i) * sin(5 * t + 4 * d)
        const pt = shift(centre, polar(d), r * 0.8 * t)
        pt.y += dome(t * 0.9) + rough * (1 - t * 0.5)
        return [pt, shade(mix(base, accent, 0.25 + 0.35 * t), 0.92 + 5 * rough)]
      },
      { wrap: true, minRows: 3, minCols: 13 },
    )
    const lobes = i ? 46 : 84
    for (let k = 0; k < lobes; k++) {
      // Lobes shingle outwards at uneven distances and headings.
      const q = 0.2 + 0.62 * sqrt((k + 0.5) / lobes) + 0.05 * random(),
        d = a + k * turn
      const at = shift(centre, polar(d, r * q, dome(q) + 0.008), 1)
      sheet(
        b,
        at,
        d + 0.7 * random(),
        r * (0.24 + 0.1 * rng()),
        r * (0.085 + 0.05 * rng()),
        b.varied(yellow, 0.35),
        {
          from: 1.3,
          to: 1.75,
          narrow: 0.5,
          widest: 0.66,
          tip: 0.42,
          cup: 0.3,
          wave: 0.13,
          tile: 3,
          rib: 0,
          rows: 6,
          cols: 4,
          light: [0.8, 1.08],
          paint: (t, x, c) => mix(c, accent, 0.5 * max(t ** 3, x ** 4)),
        },
      )
    }
    const discs = i ? 16 : 30
    for (let k = 0; k < discs; k++) {
      const q = 0.62 * sqrt((k + 0.3) / discs),
        size = r * (0.045 + 0.06 * rng() * (1.1 - q))
      const at = shift(centre, polar(k * turn, r * q, dome(q) + 0.03), 1)
      patch(
        3,
        10,
        3,
        (u, t) => [
          shift(
            at,
            polar(
              u * tau,
              size * (t < 1 ? t * 1.4 : 0.72),
              size * [0.12, 0.2, 0.5, -0.3][Math.round(t * 3)],
            ),
            1,
          ),
          t > 0.5 && t < 0.9 ? accent : shade(mix(base, colour('#d2691a'), 0.4), 0.95),
        ],
        { wrap: true, minCols: 6, fine: k % 2 === 1 },
      )
    }
  }
}

// Reindeer lichen divides in fours all the way to short blunt grey-white tips
// that lean over to one side, which closes each clump into a soft puff.
function reindeer(b) {
  const { base, accent, phase, rng, random, m } = b
  const grey = mix(base, accent, 0.6),
    frost = mix(accent, colour('#e6eef0'), 0.8)
  function branch(root, dir, len, r, depth, comb) {
    const sag = depth < 2 ? 0.34 : 0.06
    const path = (t) =>
      shift(root, dir, len * t)
        .addScaledVector(comb, sag * len * t * t)
        .addScaledVector(up, -sag * 0.8 * len * t * t)
    const tint = mix(grey, frost, 0.95 - 0.22 * depth)
    if (depth > 1)
      b.sweep(path, (t) => r * (1 - 0.4 * t), tint, { rows: 2, cols: 4, minRows: 1, tile: 3 })
    else
      hair(b, path, r * 3, tint, {
        rows: depth ? 2 : 1,
        taper: depth ? 0.3 : 0.55,
        tile: 3,
        tilt: rng() * pi,
      })
    if (!depth) return
    const n = 4
    for (let i = 0; i < n; i++) {
      const from = path(i === 0 ? 1 : (depth > 3 ? 0.26 : 0.45) + 0.18 * i),
        spin = polar(rng() * tau + i * turn)
      const out = dir
        .clone()
        .multiplyScalar(0.62)
        .addScaledVector(spin, 0.72 + 0.2 * random())
        .addScaledVector(up, 0.12)
        .normalize()
      branch(from, out, len * (0.63 + 0.16 * rng()), r * 0.7, depth - 1, comb)
    }
  }
  const clumps = m.count + 18
  for (let i = 0; i < clumps; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.3) / clumps)
    branch(
      polar(a, 0.72 * q),
      polar(a, 0.75 * q ** 1.6, 1).normalize(),
      0.27 * (1 - 0.24 * q * q) * (0.85 + 0.25 * rng()),
      0.017,
      4,
      polar(a + 0.5 * random()),
    )
  }
}

// Thin crusty stalks fork near the top and end in small uneven scarlet caps.
// Overlapping grey-green scales cover the ground between them.
function soldiers(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const pale = mix(base, colour('#cfdcc4'), 0.62)
  const surface = mound(b, 0.98, 0.1, mix(base, pale, 0.35), { rows: 5, cols: 24, bumps: 0.2 })
  const scales = m.count * 9
  for (let i = 0; i < scales; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.5) / scales)
    sheet(b, shift(surface(a, q), up, 0.01), a + 1.2 * random(), 0.13 + 0.05 * rng(), 0.05, pale, {
      from: 0.5 + 0.9 * rng(),
      to: 1.9,
      narrow: 0.5,
      widest: 0.65,
      tip: 0.4,
      cup: 0.3,
      wave: 0.2,
      tile: 3,
      rib: 0,
      rows: 3,
      cols: 2,
      light: [0.62, 1.08],
      fine: i % 3 === 1,
    })
  }
  const cap = (at, axis, size) => {
    const k = rng() * tau
    bead(shift(at, axis, 0.35 * size), size, size * (0.62 + 0.3 * rng()), b.varied(accent, 0.5), {
      axis,
      rows: 4,
      cols: 7,
      angle: k,
      shape: (z, a) => 1 + 0.2 * sin(2 * a + k) + 0.13 * sin(3 * a - k) + 0.15 * z,
    })
  }
  const stalks = Math.round(m.count * 1.65)
  for (let i = 0; i < stalks; i++) {
    const a = phase + 0.8 + i * turn,
      q = sqrt((i + 0.3) / stalks),
      h = (1 - 0.35 * q * q) * (0.55 + 0.4 * rng()),
      k = rng() * tau
    const foot = surface(a, 0.88 * q)
    const lean = polar(a + 0.7 * random(), 0.05 + 0.16 * q),
      sway = polar(k, 0.035)
    const path = (t) => shift(foot, up, h * t).addScaledVector(lean, t * t).addScaledVector(sway, sin(5 * t + k))
    const tint = b.varied(pale, 0.45),
      r = 0.029 + 0.01 * rng()
    // Flakes roughen the skin and leave darker bare patches.
    sweep(path, (t) => r * (1.1 - 0.25 * t), tint, {
      rows: 7,
      cols: 6,
      tile: 3,
      minRows: 3,
      sculpt: (pt, centre, t, u) => pt.lerp(centre, 0.24 * sin(3 * u + 17 * t + k)),
      paint: (t, u, c) => shade(c, 0.84 + 0.2 * t + 0.16 * sin(3 * u + 17 * t + k)),
    })
    const forks = 2 + Math.floor(2.6 * rng())
    for (let j = 0; j < forks; j++) {
      const from = path(j ? 0.98 - 0.13 * j : 0.98),
        dir = polar(k + j * turn, j ? 0.75 : 0.25, 1).normalize(),
        len = 0.09 + 0.09 * rng()
      const end = shift(from, dir, len)
      b.stem(from, end, r * 0.74, r * 0.85, tint, { cols: 5, tile: 3 })
      cap(end, dir, 0.04 + 0.022 * rng())
      if (j < 2) cap(shift(end, polar(k + 2 * j, 0.05, -0.025), 1), dir, 0.028 + 0.012 * rng())
    }
  }
}

export const cushionForms = {
  soldiers,
  sphagnum,
  bryum,
  cushion,
  haircap,
  marchantia,
  lungwort,
  shield,
  reindeer,
}
