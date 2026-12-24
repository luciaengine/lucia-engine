import { Color } from 'three'

// Tussocks, sedges and rushes of New Zealand. Every measurement is in metres
// on a plant of the native height, and one stream feeds both the close mesh
// and the projected cutouts. Points and colours are written through shared
// scratch objects, because a tussock has over a thousand blades.
const { PI, sin, cos, max, min, sqrt, abs } = Math
const turn = PI * (3 - sqrt(5))
const tone = (hex) => new Color(hex)
const up = { x: 0, y: 1, z: 0 }

function pen(p, s, batch) {
  const mesh = !!batch.geometry
  const tall = p.height * (mesh && p.variant === 'short' ? 0.58 : 1)
  const k = tall / s.height,
    side = (k * p.spread) / s.spread
  const wind = p.lean + (p.variant === 'windswept' ? 0.24 : 0)
  // Fine strokes must stay about a texel wide in the half-size cutouts.
  const line = mesh ? 0 : (2.3 * s.spread * s.height) / p.resolution
  const at = { x: 0, y: 0, z: 0 }
  const ink = new Color()
  function put(x, y, z, panel, u, v, a, b, mix, light) {
    y = max(0.002, y)
    at.x = x * side + wind * y * k
    at.y = y * k
    at.z = z * side
    ink.copy(a)
    if (mix) ink.lerp(b, mix)
    ink.multiplyScalar(light)
    batch.vertex(at, up, 0.5 + 0.25 * ((panel % 2) + 0.055 + 0.89 * u), 0.5 + 0.25 * ((panel >> 1) + 0.055 + 0.89 * v), ink)
  }

  // Join the newest vertex to the row before, for a grid of `w` segments.
  function quad(w) {
    const i = batch.count - 1
    batch.quad(i - w - 2, i - w - 1, i, i - 1)
  }

  // A blade leaves its root at `tilt` from the vertical and bends by `bend`
  // more towards the tip. Its end point is left in `end` for later parts.
  const end = { x: 0, y: 0, z: 0, tilt: 0 }
  function ribbon(x, y, z, az, tilt, bend, length, half, from, to, o) {
    const { rows = 7, cols = 1, pow = 1.7, panel = 0, fold = 0, twist = 0, sway = 0, light = 1, taper = 0.62, blend = 1, low = 0.72 } = o
    const step = length / rows
    half = max(half, line)
    let a = az
    for (let j = 0; j <= rows; j++) {
      const t = j / rows
      const th = tilt + bend * t ** pow
      if (j) {
        const mid = tilt + bend * (t - 0.5 / rows) ** pow
        a = az + sway * t
        x += step * sin(mid) * cos(a)
        z += step * sin(mid) * sin(a)
        y += step * cos(mid)
        if (y < 0.004) y = 0.004
      }
      const w = half * (t < taper ? 0.72 + 0.28 * sin((PI / 2) * min(1, t * 4)) : max(0.06, 1 - ((t - taper) / (1 - taper)) ** 1.6))
      const roll = twist * (0.4 + t)
      const cr = cos(roll),
        sr = sin(roll)
      // Across the blade, then the direction its upper face looks in.
      const nx = -cos(th) * cos(a),
        ny = sin(th),
        nz = -cos(th) * sin(a)
      const ax = -sin(a) * cr + nx * sr,
        ay = ny * sr,
        az2 = cos(a) * cr + nz * sr
      const mix = blend * t ** 1.3,
        shade = light * (low + (1.08 - low) * sqrt(t))
      for (let i = 0; i <= cols; i++) {
        const q = (2 * i) / cols - 1,
          lift = fold * w * abs(q)
        put(x + ax * q * w + nx * lift, y + ay * q * w + ny * lift, z + az2 * q * w + nz * lift,
          panel, i / cols, t, from, to, mix, shade * (cols > 1 && !q ? 1.14 : 1))
        if (i && j) quad(cols)
      }
    }
    end.x = x
    end.y = y
    end.z = z
    end.tilt = tilt + bend
  }

  // A round stalk through a list of rings [distance, radius, colour, light].
  function stalk(x, y, z, az, tilt, bend, length, rings, o = {}) {
    const { sides = 3, pow = 1.7, panel = 0, sway = 0 } = o
    let last = 0
    rings.forEach(([t, r, colour, light = 1], j) => {
      const mid = tilt + bend * ((t + last) / 2) ** pow,
        a = az + sway * t,
        step = length * (t - last)
      x += step * sin(mid) * cos(a)
      z += step * sin(mid) * sin(a)
      y += step * cos(mid)
      last = t
      const th = tilt + bend * t ** pow
      r = max(r, line * 0.8)
      for (let i = 0; i <= sides; i++) {
        const q = (i * 2 * PI) / sides,
          u = cos(q) * r,
          v = sin(q) * r
        put(x - sin(a) * u - cos(th) * cos(a) * v, y + sin(th) * v, z + cos(a) * u - cos(th) * sin(a) * v,
          panel, i / sides, t, colour, colour, 0, light)
        if (i && j) quad(sides)
      }
    })
    end.x = x
    end.y = y
    end.z = z
    end.tilt = tilt + bend
  }

  // Spikelets, seeds and flower clusters: a short spindle along any direction.
  function seed(x, y, z, dx, dy, dz, length, r, colour, tip = colour, sides = 3, fat = 0.4) {
    r = max(r, line)
    const n = Math.hypot(dx, dy, dz) || 1
    dx /= n
    dy /= n
    dz /= n
    let ux = -dz,
      uz = dx
    const m = Math.hypot(ux, uz)
    if (m < 0.01) {
      ux = 1
      uz = 0
    } else {
      ux /= m
      uz /= m
    }
    const vx = dy * uz,
      vy = dz * ux - dx * uz,
      vz = -dy * ux
    for (let j = 0; j < 3; j++) {
      const t = j === 1 ? fat : j / 2,
        w = j === 1 ? r : r * (j ? 0.08 : 0.3)
      for (let i = 0; i <= sides; i++) {
        const q = (i * 2 * PI) / sides,
          c = cos(q) * w,
          e = sin(q) * w
        put(x + dx * length * t + ux * c + vx * e, y + dy * length * t + vy * e, z + dz * length * t + uz * c + vz * e,
          3, i / sides, t, colour, tip, t, 0.8 + 0.26 * t)
        if (i && j) quad(sides)
      }
    }
  }
  return { put, quad, ribbon, stalk, seed, end, line, k, side }
}

const straw = tone('#cbb07a')

function setup(p, s, batch, rng) {
  const dry = p.variant === 'dry' ? 0.8 : p.variant === 'faded' ? 0.45 : 0
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'lush' ? 1.25 : 1)
  const heads = p.density * (p.variant === 'seeded' ? 1.6 : p.variant === 'lush' ? 0.6 : p.variant === 'sparse' ? 0.5 : 1)
  const leaf = tone(p.leaf).lerp(straw, dry),
    tips = tone(p.tips).lerp(straw, dry)
  const kit = pen(p, s, batch)
  return {
    ...kit, p, s, rng, leaf, tips, dry,
    phase: rng() * 2 * PI,
    many: (n) => Math.round(n * density),
    some: (n) => Math.round(n * heads),
    vary: (x = 0.5) => 1 + (rng() - 0.5) * p.variation * x,
    focus: (x, y, z, r, a) => [x * kit.side, y * kit.k, z * kit.side, r * kit.k, cos(a), 0.25, sin(a)],
  }
}

// An airy grass panicle on its culm. `open` is the reach of the side branches.
function panicle(g, x, z, az, tilt, bend, height, o) {
  const { length, open, tiers, each, grain, stem, colour, r = 0.0009, droop = 0.6 } = o
  const { rng, end, stalk, ribbon, seed, vary } = g
  stalk(x, 0, z, az, tilt, bend, height, [[0, r * 1.5, stem, 0.8], [0.35, r * 1.3, stem], [0.7, r, stem], [1, r * 0.5, colour]], { pow: 2 })
  // Follow the same curve again to seat each branch on the culm.
  const n = 48
  let px = x, py = 0, pz = z, j = 0
  const first = 1 - length / height
  for (let i = 0; i < n; i++) {
    const t = (i + 0.5) / n,
      th = tilt + bend * t * t
    px += (height / n) * sin(th) * cos(az)
    pz += (height / n) * sin(th) * sin(az)
    py += (height / n) * cos(th)
    const at = (i + 1) / n
    while (j < tiers && first + (1 - first) * (j / tiers) <= at) {
      const u = j / tiers
      for (let m = 0; m < each; m++) {
        const a = az + j * turn + (m * 2 * PI) / each + rng(),
          reach = open * (1 - 0.72 * u) * vary(0.8)
        ribbon(px, py, pz, a, 0.45 + 0.35 * rng(), droop, reach, r * 0.45, stem, colour, { rows: 2, panel: 3, taper: 0.9 })
        const ex = end.x, ey = end.y, ez = end.z
        for (let q = 0; q < grain[0]; q++) {
          const f = 1 - q * 0.27,
            sx = px + (ex - px) * f, sy = py + (ey - py) * f, sz = pz + (ez - pz) * f
          seed(sx, sy, sz, cos(a) + 0.8 * (rng() - 0.5), 1.1 - droop, sin(a) + 0.8 * (rng() - 0.5), grain[1] * vary(), grain[2], colour, colour, 3)
        }
      }
      j++
    }
  }
  return [px, py, pz]
}

// A clump of blades. `old` blades lie lowest and are bleached.
function clump(g, n, o) {
  const { rng, phase, ribbon, vary } = g
  const { root, tilt, bend, length, half, palette, dead, deadShare = 0.1, rows = 7, twist = 1.4, spread = 1.4, x = 0, y = 0, z = 0, lean = 0, leanTo = 0 } = o
  for (let i = 0; i < n; i++) {
    const q = (i + rng()) / n,
      a = phase + i * turn + 0.5 * (rng() - 0.5)
    const r = root * sqrt(q) * (0.7 + 0.5 * rng())
    const l = length[0] + (length[1] - length[0]) * rng()
    const worn = dead && rng() < deadShare * (0.3 + 1.6 * q)
    const c = palette[Math.floor(rng() * palette.length)]
    const from = worn ? dead : c[0],
      to = worn ? dead : c[1]
    let th = tilt[0] + (tilt[1] - tilt[0]) * q ** spread + 0.12 * (rng() - 0.5)
    if (worn) th += 0.3
    const lee = lean * cos(a - leanTo)
    ribbon(x + r * cos(a), y, z + r * sin(a), a, th + lee, (bend[0] + (bend[1] - bend[0]) * rng()) * (0.55 + 0.6 * q),
      l * (worn ? 0.8 : 1), half * (0.75 + 0.5 * rng()), from, to,
      { ...o, rows, twist: twist * (2 * rng() - 1), sway: 0.5 * (rng() - 0.5), light: vary(0.75) })
  }
}

const pair = (a, b) => [tone(a), tone(b)]

const draws = {
  // Tall, flowing and copper red, with bleached thread-like tips.
  redTussock(g) {
    const { leaf, tips, dry } = g
    const palette = dry ? [[leaf, tips]] : [[leaf, tips], [leaf, tone('#d39a55')], pair('#b5662f', '#e0b070'), pair('#9a5a2c', '#cc8544'), pair('#9a7f3f', '#d8b06c')]
    clump(g, g.many(1500), { root: 0.16, tilt: [0.02, 0.74], bend: [0.6, 1.7], length: [0.85, 1.4], half: 0.0027, rows: 8, pow: 2.1, palette, dead: tone('#d3b483'), deadShare: 0.16, low: 0.5, taper: 0.5, lean: 0.16, leanTo: g.phase })
    let f
    for (let i = 0; i < g.some(7); i++) {
      const a = g.phase + 1 + i * turn
      const e = panicle(g, 0.06 * cos(a), 0.06 * sin(a), a, 0.1 + 0.3 * g.rng(), 0.55, 1.28 + 0.2 * g.rng(), { length: 0.28, open: 0.09, tiers: 9, each: 2, grain: [2, 0.012, 0.0016], stem: tone('#b98d50'), colour: tone('#dcc190'), r: 0.0014 })
      f ??= g.focus(e[0], e[1] - 0.12, e[2], 0.22, a + 1.5)
    }
    return f
  },
  // Knee high, wiry and stiff: straight brown needles in a narrow brush.
  hardTussock(g) {
    const { leaf, tips, dry } = g
    const palette = dry ? [[leaf, tips]] : [[leaf, tips], pair('#7f7236', '#b5974f'), pair('#6c6f35', '#a48f4a'), pair('#94733a', '#c9a565')]
    clump(g, g.many(950), { root: 0.075, tilt: [0, 0.86], bend: [0.02, 0.34], length: [0.3, 0.52], half: 0.0012, rows: 4, pow: 1.4, palette, dead: tone('#a98f61'), deadShare: 0.2, low: 0.45, taper: 0.55, spread: 0.9 })
    let f
    for (let i = 0; i < g.some(24); i++) {
      const a = g.phase + 1 + i * turn,
        tilt = 0.05 + 0.5 * sqrt(i / 24)
      const e = panicle(g, 0.04 * cos(a), 0.04 * sin(a), a, tilt, 0.2, 0.62 + 0.2 * g.rng(), { length: 0.15, open: 0.02, tiers: 22, each: 1, grain: [2, 0.0115, 0.0012], stem: tone('#ad8f50'), colour: tone('#cfb278'), r: 0.0008, droop: -0.3 })
      f ??= g.focus(e[0], e[1] - 0.06, e[2], 0.12, a + 1.5)
    }
    return f
  },
  // Waist high, soft and shining: fine pale blades that arch over at the tip.
  silverTussock(g) {
    const { leaf, tips, dry } = g
    const palette = dry ? [[leaf, tips]] : [[leaf, tips], [leaf, tone('#dcdab0')], pair('#8a9b5c', '#dfe0bc'), pair('#b7ab6c', '#f1e8c6'), pair('#6f8a49', '#bcc792')]
    clump(g, g.many(1500), { root: 0.12, tilt: [0.02, 0.66], bend: [0.75, 1.75], length: [0.58, 0.98], half: 0.0018, rows: 8, pow: 2.3, palette, dead: tone('#e3d8b2'), deadShare: 0.2, low: 0.55, taper: 0.45, lean: -0.1, leanTo: g.phase })
    let f
    for (let i = 0; i < g.some(20); i++) {
      const a = g.phase + 1 + i * turn
      const e = panicle(g, 0.06 * cos(a), 0.06 * sin(a), a, 0.04 + 0.34 * sqrt(i / 20), 0.45, 0.86 + 0.2 * g.rng(), { length: 0.22, open: 0.085, tiers: 8, each: 2, grain: [3, 0.009, 0.0016], stem: tone('#c6bd83'), colour: tone('#eadfbd'), r: 0.0009, droop: 0.5 })
      f ??= g.focus(e[0], e[1] - 0.09, e[2], 0.17, a + 1.5)
    }
    return f
  },
  // Orange tufts on creeping stems. The leaf ends curl over like wire.
  pingao(g) {
    const { rng, leaf, tips, dry, seed, stalk, ribbon, end } = g
    const palette = dry ? [[leaf, tips]] : [[leaf, tips], [leaf, tips], pair('#8f8a22', '#dd8d1f'), pair('#6f8427', '#c9a02c'), pair('#c8741a', '#e9a63c')]
    const n = max(1, g.many(15))
    let f
    for (let i = 0; i < n; i++) {
      const a = g.phase + i * turn,
        r = 0.4 * sqrt((i + 0.1) / n),
        x = r * cos(a),
        z = r * sin(a)
      clump(g, 58, { x, z, root: 0.045, tilt: [0.05, 1.12], bend: [0.9, 3.3], length: [0.42, 0.84], half: 0.003, rows: 10, cols: 2, fold: 0.7, pow: 3, twist: 0.8, palette, dead: tone('#b98a4a'), deadShare: 0.12, low: 0.55, taper: 0.3, lean: 0.34 * (r / 0.4), leanTo: a })
      if (i >= g.some(9)) continue
      // The dark head winds up the stalk between long leafy bracts.
      const h = 0.52 + 0.16 * rng(),
        tilt = 0.06 + 0.3 * (r / 0.4),
        head = 0.17 + 0.05 * rng(),
        stem = tone('#a68a35')
      stalk(x, 0, z, a, tilt, 0, h + head, [[0, 0.003, stem, 0.7], [0.6, 0.0028, stem], [1, 0.0016, stem]], { sides: 4 })
      const dx = sin(tilt) * cos(a), dy = cos(tilt), dz = sin(tilt) * sin(a)
      const brown = tone('#5a3423'), rust = tone('#a87148'), chaff = tone('#d0a873')
      // Small round clusters wind up the stalk. Each is a tuft of tiny florets
      // that point every way, and a slim curling bract stands under most.
      const knots = 17
      for (let j = 0; j < knots; j++) {
        const t = (j + 0.3 * rng()) / knots, q = a + j * 1.15 + 0.35 * rng(), d = h + head * t,
          reach = 0.0068 * (1 - 0.35 * t), size = 1 - 0.35 * t
        const cx = x + dx * d + cos(q) * reach, cy = dy * d, cz = z + dz * d + sin(q) * reach
        for (let l = 0; l < 10; l++) {
          const e = q + (l % 5 - 2) * 0.62, lift = -0.35 + 0.28 * l + 0.3 * rng()
          seed(cx, cy + 0.0012 * (l - 4), cz, cos(e), lift, sin(e), 0.0125 * size * (0.75 + 0.5 * rng()), 0.0027, brown, l % 3 ? rust : chaff, 3, 0.55)
        }
        if (j % 2) continue
        const c = palette[(i + j) % palette.length]
        ribbon(cx, cy, cz, q, 0.4 + 0.3 * rng(), 0.7 + 0.9 * rng(), (0.24 - 0.13 * t) * (0.7 + 0.6 * rng()), 0.0021, c[0], c[1], { rows: 6, cols: 1, taper: 0.2 })
      }
      f ??= g.focus(x + dx * (h + head / 2), dy * (h + head / 2), z + dz * (h + head / 2), 0.17, a + 1.5)
    }
    return f
  },
  // Leafless wands. A dark sheath wraps every joint.
  oioi(g) {
    const { rng, leaf, tips, stalk, seed, ribbon } = g
    const n = g.many(340)
    const band = tone('#4b2b1c'), green = [leaf, tone('#87a659'), tone('#a3a551'), tone('#9cb581')], rust = tone('#a5673a')
    let f
    for (let i = 0; i < n; i++) {
      const q = (i + rng()) / n, a = g.phase + i * turn, r = 0.29 * sqrt(q) * (0.75 + 0.4 * rng())
      const h = (1.02 - 0.2 * q) * (0.82 + 0.3 * rng()), tilt = 0.03 + 0.26 * q * (0.5 + rng()), bend = 0.15 + 0.75 * rng() * rng() + 0.3 * q
      const c = green[i % 4].clone().lerp(rust, 0.35 * rng() ** 2), joints = 6, rings = []
      const w = 0.002 * (0.85 + 0.4 * rng()), off = 0.6 * rng()
      rings.push([0, w * 1.2, c, 0.55])
      for (let j = 1; j < joints; j++) {
        const t = (j + off - 0.4) / joints, thin = 1 - 0.62 * t, d = 0.021 / h, light = 0.72 + 0.4 * t
        rings.push([t, w * thin, c, light], [t + 0.001, w * thin * 1.55, band, 0.8], [t + d, w * thin * 1.25, band, 1.3], [t + d + 0.001, w * thin * 0.95, c, light])
      }
      rings.push([1, w * 0.25, c, 1.05])
      const sway = 0.4 * (rng() - 0.5)
      stalk(r * cos(a), 0, r * sin(a), a, tilt, bend, h, rings, { pow: 1.8, sway })
      // Small brown spikelets sit against the last joints of most wands.
      if (i % 5 > g.some(3)) continue
      let x = r * cos(a), y = 0, z = r * sin(a)
      const m = 14
      for (let j = 0; j < m; j++) {
        const t = (j + 0.5) / m, th = tilt + bend * t ** 1.8, b = a + sway * t
        x += (h / m) * sin(th) * cos(b)
        z += (h / m) * sin(th) * sin(b)
        y += (h / m) * cos(th)
        if (j < 9 || rng() < 0.2) continue
        const e = i * 2 + j * turn
        for (let l = 0; l < 2; l++)
          seed(x, y + 0.012 * l, z, cos(e + l) * 0.9, 1, sin(e + l) * 0.9, 0.013, 0.0026, tips, tone('#a56a3e'), 3)
      }
      if (!f && i > 12) f = g.focus(x, y - 0.12, z, 0.17, a)
    }
    return f
  },
  // A fountain of narrow leaves on a trunk of matted dead roots.
  pukio(g) {
    const { rng, leaf, tips, dry, put, quad, ribbon } = g
    const h = 0.62, rows = 14, cols = 40
    const dark = tone('#33241a'), fibre = tone('#6b5038')
    for (let j = 0; j <= rows; j++) {
      const t = j / rows
      for (let i = 0; i <= cols; i++) {
        const a = (i % cols) * ((2 * PI) / cols)
        const cord = 0.5 + 0.5 * sin(a * 11 + 2.2 * sin(3 * t + a) + 1.3 * sin(9 * t + 4 * a))
        const cap = t > 0.86 ? sqrt(max(0.0004, 1 - ((t - 0.86) / 0.14) ** 2)) : 1
        const r = (0.2 + 0.05 * (1 - t) ** 3 + 0.035 * t + 0.022 * cord + 0.018 * sin(2 * a + 3 * t)) * cap
        put(r * cos(a), h * t, r * sin(a), 0, ((i * 4) % cols) / cols, (t * 3) % 1, dark, fibre, 0.15 + 0.8 * cord, 0.55 + 0.35 * t)
        if (i && j) quad(cols)
      }
    }
    // Loose roots and old leaf bases hang down the sides.
    for (let i = 0; i < 190; i++) {
      const a = i * turn, y = h * (0.35 + 0.6 * rng())
      ribbon(0.235 * cos(a), y, 0.235 * sin(a), a, 2.4 + 0.3 * rng(), 0.62, y * (0.5 + 0.6 * rng()), 0.0035, i % 3 ? fibre : dark, i % 4 ? fibre : tone('#94754f'), { rows: 4, light: g.vary(0.8), twist: rng() - 0.5 })
    }
    const old = tone('#a5713f'),
      palette = dry ? [[leaf, tips]] : [[leaf, tips], [leaf, tips], pair('#4f7a2c', '#8fa448'), pair('#6d8a34', '#b0a852'), pair('#5b7d31', '#a88a45')]
    // Bleached skirt first, then the living crown above it.
    clump(g, g.many(620), { y: h * 0.9, root: 0.21, tilt: [0.85, 1.5], bend: [1.45, 1.75], length: [0.42, 0.88], half: 0.0026, rows: 7, pow: 0.55, palette: [[old, tone('#c79c66')], pair('#8c6238', '#b98d58'), pair('#80713a', '#b5985a')], low: 0.55, taper: 0.4, twist: 0.8, spread: 0.7 })
    clump(g, g.many(1250), { y: h * 0.92, root: 0.17, tilt: [0.03, 1.05], bend: [1.7, 2.6], length: [0.68, 1.15], half: 0.0026, rows: 9, pow: 1.15, palette, dead: old, deadShare: 0.05, low: 0.5, taper: 0.4, twist: 0.9, spread: 0.85 })
    let f
    // Long brown flower stems droop out between the leaves.
    for (let i = 0; i < g.some(18); i++) {
      const a = g.phase + i * turn, tilt = 0.15 + 0.5 * rng(), stem = tone('#8f8a45')
      const length = 0.85 + 0.25 * rng(), bend = 1.7
      g.stalk(0.1 * cos(a), h * 0.92, 0.1 * sin(a), a, tilt, bend, length, [[0, 0.0016, stem], [0.4, 0.0014, stem], [0.7, 0.0011, stem], [1, 0.0005, stem]], { pow: 1.35 })
      let x = 0.1 * cos(a), y = h * 0.92, z = 0.1 * sin(a)
      const m = 24
      for (let j = 0; j < m; j++) {
        const th = tilt + bend * ((j + 0.5) / m) ** 1.35
        x += (length / m) * sin(th) * cos(a)
        z += (length / m) * sin(th) * sin(a)
        y += (length / m) * cos(th)
        if (j < 12) continue
        for (let l = 0; l < 2; l++) {
          const e = j * turn + l * PI
          g.seed(x, y, z, sin(th) * cos(a) + 0.6 * cos(e), cos(th) + 0.3, sin(th) * sin(a) + 0.6 * sin(e), 0.017, 0.0032, tone('#7c5230'), tone('#c39a63'), 3)
        }
      }
      f ??= g.focus(x, y + 0.08, z, 0.2, a)
    }
    return f
  },
  // Tall culms bow at the top, and all of the plume hangs from one side.
  toetoe(g) {
    const { rng, leaf, tips, dry, ribbon, stalk } = g
    const palette = dry ? [[leaf, tone('#c7a86a')]] : [[leaf, tone('#7f9450')], pair('#4d7034', '#8a9a55'), pair('#668244', '#a39c5c'), pair('#577a45', '#93a46a')]
    clump(g, g.many(330), { root: 0.24, tilt: [0.04, 0.95], bend: [0.9, 2.3], length: [1.0, 1.85], half: 0.0105, rows: 11, cols: 2, fold: 0.34, pow: 2, palette, dead: tone('#b79a63'), deadShare: 0.14, low: 0.5, taper: 0.3, twist: 0.7 })
    clump(g, g.many(70), { root: 0.26, tilt: [0.9, 1.35], bend: [0.5, 1], length: [0.5, 0.95], half: 0.009, rows: 6, palette: [pair('#a68a56', '#cdb485'), pair('#8f754a', '#bfa273')], low: 0.55, taper: 0.2, twist: 1.2 })
    const n = g.some(14), stem = tone('#c2ad68'), node = tone('#a59352')
    const silk = [tips, tone('#fbf1d3'), tone('#ecd79c'), tone('#f6e7bd')], buff = tone('#dcbd7c')
    const lee = g.phase + 0.6
    let f
    for (let i = 0; i < n; i++) {
      const a = g.phase + 0.4 + i * turn, q = sqrt((i + 0.5) / n)
      const h = 2.25 * (0.86 + 0.2 * rng()) - 0.18 * q, tilt = 0.03 + 0.24 * q, bend = 0.1 + 0.08 * rng()
      const x0 = 0.16 * q * cos(a), z0 = 0.16 * q * sin(a)
      stalk(x0, 0, z0, a, tilt, bend, h, [[0, 0.0048, node, 0.7], [0.3, 0.0044, stem], [0.6, 0.0038, stem], [1, 0.0026, stem]], { sides: 5, pow: 1.7 })
      let x = g.end.x, y = g.end.y, z = g.end.z
      // The head turns away from the clump and a little down the wind.
      const b = a + 0.5 * sin(lee - a) + 0.3 * (rng() - 0.5)
      const span = 0.6 + 0.16 * rng(), rows = 26, th0 = tilt + bend, over = 1.35 + 0.35 * rng()
      stalk(x, y, z, b, th0, over, span, [[0, 0.0026, stem], [0.35, 0.002, stem], [0.7, 0.0014, stem], [1, 0.0007, stem]], { sides: 4, pow: 1.3 })
      for (let j = 0; j < rows; j++) {
        const t = (j + 0.5) / rows, th = th0 + over * t ** 1.3
        x += (span / rows) * sin(th) * cos(b)
        z += (span / rows) * sin(th) * sin(b)
        y += (span / rows) * cos(th)
        // Branches rise with the stalk, fall over its outer side and hang.
        const reach = (0.13 + 0.2 * sin(PI * min(1, 0.18 + 0.9 * t))) * (1 - 0.35 * t)
        for (let l = 0; l < 12; l++) {
          const c = b + 1.5 * (rng() - 0.5) * (1 - 0.3 * t), v = g.vary(0.35)
          const start = min(1.9, th * 0.75 + 0.35 * rng() + 0.1)
          ribbon(x, y, z, c, start, 2.95 - start - 0.3 * rng(), reach * (0.55 + 0.7 * rng()), 0.0028 * (0.7 + 0.6 * rng()), l % 4 ? silk[(l + j) % 4] : buff, silk[l % 4], { rows: 5, panel: 1, pow: 0.75, taper: 0.45, twist: 2.4 * (rng() - 0.5), sway: 0.8 * (rng() - 0.5), light: v, low: 0.8 })
        }
      }
      if (!i) f = g.focus(x, y + 0.02, z, 0.36, b + 1.4)
    }
    return f
  },
}

export function drawTussock(p, s, batch, rng) {
  if (!p.density) return { count: 0 }
  const start = batch.count
  const g = setup(p, s, batch, rng)
  const bloomFocus = draws[s.form](g)
  return { count: max(1, Math.round((batch.count - start) / 16)), bloomFocus }
}
