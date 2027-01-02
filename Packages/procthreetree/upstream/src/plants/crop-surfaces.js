import { Vector3, Color } from 'three'
import { frame, surfaces } from './surfaces.js'

const { sin, cos, PI, abs, pow, exp, max, min, sqrt } = Math
const up = new Vector3(0, 1, 0)
const pale = new Color('#dbed92')
const red = new Color('#ae1934')
const seedColour = new Color('#f2d890')
const earth = new Color('#6d5135')
const straw = new Color('#e6cf82')
const clamp = (x) => max(0, min(x, 1))
// Leaf outlines: where the blade is widest (a against b), its half width, and the
// depth and number of teeth or lobes. Rows always resolve every tooth.
const outlines = {
  soy: { a: 0.5, b: 0.95, half: 0.76, rows: 10, cols: 6 },
  bean: { a: 0.42, b: 0.95, half: 0.84, rows: 10, cols: 6 },
  pea: { a: 0.5, b: 0.56, half: 0.68, rows: 8, cols: 4 },
  peanut: { a: 0.7, b: 0.45, half: 0.58, rows: 8, cols: 4 },
  lentil: { a: 0.5, b: 0.55, half: 0.26, rows: 4, cols: 2 },
  chickpea: { a: 0.45, b: 0.6, half: 0.5, rows: 8, cols: 2, lobes: 3.5, cut: 0.3 },
  potato: { a: 0.45, b: 0.8, half: 0.74, rows: 9, cols: 4 },
  tomato: { a: 0.42, b: 0.8, half: 0.76, rows: 14, cols: 6, lobes: 3, cut: 0.52 },
  eggplant: { a: 0.45, b: 0.7, half: 0.9, rows: 16, cols: 6, lobes: 2.6, cut: 0.2 },
  pepper: { a: 0.6, b: 1.05, half: 0.95, rows: 11, cols: 6 },
  sunflower: { a: 0.36, b: 0.92, half: 0.95, rows: 18, cols: 6, lobes: 6, cut: 0.09 },
  rape: { a: 0.85, b: 0.5, half: 1, rows: 18, cols: 6, lobes: 3.4, cut: 0.42 },
  beet: { a: 0.45, b: 0.62, half: 0.95, rows: 14, cols: 8 },
  radish: { a: 0.8, b: 0.45, half: 0.95, rows: 16, cols: 6, lobes: 2.6, cut: 0.32 },
}
const widthAt = (style, z) => {
  const r = Math.sqrt(max(0, 1 - z * z))
  switch (style) {
    case 'berry':
      return pow(r, 1.18) * (1 + 0.39 * z)
    case 'eggplant':
      return r * (0.91 - 0.34 * z + 0.13 * cos(PI * (z + 0.45)))
    case 'pepper':
      return pow(r, 0.55) * (1 + 0.13 * z)
    case 'cucumber':
      return pow(r, 0.57)
    case 'tomato':
      return pow(r, 0.85)
    case 'squash':
      return pow(r, 0.76) * (1 - 0.25 * z)
    case 'onion':
      return r * (1 - 0.21 * z) + 0.13 * pow(max(z, 0), 5)
    default:
      return r
  }
}

// Surface grids use the opaque quarter of the same atlas as distant cards.
// Keep winding and coordinates identical for the mesh and software projection.
// `light` halves the tessellation of a model whose leaves are cards.
export function cropSurfaces(batch, p, { grids, light = false } = {}) {
  const brush = surfaces(batch, p, grids)
  const grid = (rows, cols, minRows, minCols, closed) =>
    grids?.push(rows, cols, (minRows << 6) | minCols | (closed ? 8192 : 0))
  function vertex(point, col, panel, u, v, i, j, cols) {
    batch.vertex(
      point.multiplyScalar(p.height),
      up,
      0.5 + 0.25 * ((panel % 2) + 0.055 + 0.89 * u),
      0.5 + 0.25 * ((panel >> 1) + 0.055 + 0.89 * v),
      col,
    )
    if (i && j) {
      const k = batch.count - 1
      batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
    }
  }
  // One closed skin along a path, so a stem has no joints where it bends.
  function sweep(points, radii, colour, sides = 6) {
    const rows = points.length - 1
    grid(rows, sides, 1, 3, true)
    let side
    points.forEach((point, j) => {
      const axis = points[min(rows, j + 1)].clone().sub(points[max(0, j - 1)]).normalize()
      side = side ? side.addScaledVector(axis, -side.dot(axis)).normalize() : frame(axis)(0)
      const other = axis.clone().cross(side)
      for (let i = 0; i <= sides; i++) {
        const a = (i * 2 * PI) / sides
        const pos = point.clone().addScaledVector(side, cos(a) * radii[j]).addScaledVector(other, sin(a) * radii[j])
        vertex(pos, colour.clone(), 0, i / sides, 0.004 + 0.022 * (j % 2), i, j, sides)
      }
    })
  }
  // Skins tile around the fruit. Ribs and berries repeat them in mirrored pairs,
  // which keeps them sharp and hides the join.
  const folds = (style) => ({ pumpkin: 6, berry: 4 })[style] ?? 0
  function fruit(center, axis, r, h, colour, style) {
    const dir = frame(axis)
    const [lobes, depth] = {
      pumpkin: [12, 0.085],
      tomato: [7, 0.043],
      pepper: [4, 0.13],
      squash: [9, 0.037],
      onion: [14, 0.012],
      berry: [6, 0.016],
    }[style] || [0, 0]
    // Position gives each fruit its own dents without disturbing the shared random sequence.
    const own = 47 * center.x + 31 * center.z + 19 * center.y
    const big = style === 'melon' || style === 'pumpkin'
    const full = { melon: 48, pumpkin: 72, berry: 32, pepper: 32, head: 32 }[style] ?? 24
    const cols = light ? { melon: 20, pumpkin: 36, pepper: 16, berry: 12 }[style] ?? 12 : full
    const rows = light ? (big ? 12 : 8) : big ? 26 : 18
    grid(rows, cols, 5, style === 'pumpkin' ? 12 : style === 'pepper' ? 8 : 6, true)
    const buried = style === 'root' || style === 'onion'
    const start = buried ? Math.asin((-center.y - 0.001) / h) : -PI * 0.5
    const inset = { pepper: 0.135, pumpkin: 0.19, tomato: 0.16 }[style] || 0
    const uneven = { pumpkin: 0.05, melon: 0.022, tomato: 0.03, pepper: 0.05, eggplant: 0.03, squash: 0.04, cucumber: 0.05, root: 0.04, onion: 0.02 }[style] ?? 0
    const lying = big || style === 'squash' || style === 'cucumber'
    const repeat = folds(style)
    for (let j = 0; j <= rows; j++) {
      const v = (j + 0.002) / (rows + 0.004),
        z = sin(start + (PI * 0.5 - start) * v)
      const radius = widthAt(style, z)
      for (let i = 0; i <= cols; i++) {
        const u = i / cols,
          a = u * 2 * PI
        let wave = cos(a * lobes + 0.13 * sin(4 * z))
        // Ribs meet in narrow grooves and differ a little in width and height.
        if (style === 'pumpkin') wave = 1.7 * sqrt(0.5 + 0.5 * wave) - 0.9 + 0.22 * sin(3 * a + own) + 0.16 * sin(5 * a - own)
        const dent = uneven * (sin(2 * a + own) * cos(2.1 * z + own) + 0.6 * sin(3 * a - 1.7 * own + 3 * z))
        const x = r * radius * (1 + depth * wave + dent)
        const y = h * z * (1 - inset * pow(z, 10) + inset * 0.42 * wave * pow(z, 4))
        const pos = center.clone().addScaledVector(axis, y).addScaledVector(dir(a), x)
        if (style === 'cucumber' || style === 'squash') pos.addScaledVector(dir(own), 0.12 * h * (1 - z * z))

        const c = colour.clone().multiplyScalar((0.86 + 0.16 * z) * (1 + wave * depth * 1.4 + dent))
        if (buried) {
          const top = clamp((pos.y / h) * 1.53)
          c.multiplyScalar(0.72 + 0.4 * top + 0.03 * sin(a * 28 + v))
          c.lerp(earth, 0.62 * pow(1 - top, 3))
        }
        // The side that rests on the soil never greens up.
        if (lying) {
          const under = clamp(((center.y - pos.y) / r - 0.6 - 0.09 * sin(3 * a + own)) * 4)
          c.lerp(straw, (style === 'melon' ? 0.8 : 0.4) * under)
        }
        if (style === 'tomato' || style === 'pepper') c.lerp(pale, 0.09 * pow(max(0, z), 6))
        if (style === 'eggplant') c.lerp(pale, 0.3 * pow(max(0, z), 14))
        if (style === 'onion') c.lerp(pale, pow(max(0, z), 3) * 0.7)
        if (style === 'berry') c.lerp(pale, 0.5 * pow(max(0, z), 9))
        const turn = u * repeat
        vertex(pos, c, 3, repeat ? 1 - abs(1 - (turn % 2)) : u, v, i, j, cols)
      }
    }
    // Pale achenes stand in the dimples of the skin. A light berry only has them painted on.
    if (style === 'berry' && !light)
      for (let j = 1; j < 8; j++)
        for (let i = 0; i < 12; i++) {
          const z = sin(start + ((PI * 0.5 - start) * (j + 0.5)) / 9)
          const side = dir(((i + (j % 2 ? 0 : 0.5)) * PI) / 6)
          const pos = center.clone().addScaledVector(axis, h * z).addScaledVector(side, widthAt(style, z) * r * (1 - 0.016 * cos(4 * z)))
          brush.bead(pos, axis, 0.03 * r, 0.052 * r, seedColour, 3, 2)
        }
  }
  // Cucurbit leaf veins radiate from the petiole. Shape each lobe around its
  // own vein so the silhouette and the fold line agree from either side.
  function palmate(base, d, length, width, rise, arch, colour, style, phase) {
    const side = d.clone().cross(up).normalize()
    const melon = style === 'melon',
      squash = style === 'squash'
    const lobes = 5,
      cols = lobes * (melon ? 14 : 10),
      rows = melon ? 6 : 9
    const depth = melon ? 0.62 : squash ? 0.36 : 0.19
    grid(rows, cols, 3, 20)
    for (let j = 0; j <= rows; j++) {
      const v = (j + 0.01) / (rows + 0.01)
      for (let i = 0; i <= cols; i++) {
        const t = (i / cols) * 2 - 1,
          a = t * (melon ? 2.32 : 2.65)
        const wave = 0.5 + 0.5 * cos(t * lobes * PI)
        // Melon lobes are cut again into blunt side lobes.
        const side2 = melon ? 1 - 0.36 * (0.5 - 0.5 * cos(t * lobes * 3 * PI)) * (0.35 + 0.65 * wave) : 1
        const edge =
          (1 - depth * pow(1 - wave, melon ? 1.9 : 2.26)) *
          side2 *
          (1 - (melon ? 0.42 : 0.52) * t * t) *
          (melon ? 1 : 0.982 + 0.018 * cos(a * 23 + phase))
        const reach = edge * v
        const pos = base
          .clone()
          .addScaledVector(d, cos(a) * length * reach)
          .addScaledVector(side, sin(a) * width * reach * 1.26)
        const roll = 0.113 * sin(phase + v * 2) * sin(a)
        pos.y +=
          rise * reach * (melon ? 0.2 : 0.6) +
          arch * (melon ? 0.9 : 1.4) * reach * (1 - reach) +
          width * reach * (roll + 0.11 * (0.5 - wave) * v + 0.05 * sin(5 * a + phase) * v)
        const col = colour.clone().multiplyScalar(0.67 + 0.39 * v + 0.046 * wave)
        col.lerp(pale, pow(wave, 14) * (0.24 - 0.13 * v))
        vertex(pos, col, 0, (t + 1) * 0.5, v, i, j, cols)
      }
    }
  }
  // A petiole, a midrib and branching lateral veins. The edge can fold back
  // towards the base as in a heart-shaped squash blade, or cup around a head.
  function lamina(base, d, length, width, rise, arch, colour, style, phase = 0) {
    const across = d.clone().cross(up).normalize()
    if (['squash', 'melon', 'cucumber'].includes(style))
      return palmate(base, d, length, width, rise, arch, colour, style, phase)
    const lettuce = style === 'lettuce'
    const cabbage = style === 'cabbage'
    const berry = style === 'berry'
    const beet = style === 'beet'
    const o = outlines[style] ?? {
      a: lettuce ? 0.62 : cabbage ? 0.5 : 0.48,
      b: lettuce ? 0.42 : cabbage ? 0.3 : 0.48,
      half: 1,
      rows: lettuce ? 20 : cabbage ? 18 : 24,
      cols: lettuce ? 14 : cabbage ? 12 : 8,
      lobes: berry ? 10 : 0,
      cut: berry ? 0.112 : 0,
    }
    const { rows, cols } = o,
      peak = pow(o.a / (o.a + o.b), o.a) * pow(o.b / (o.a + o.b), o.b)
    const veins = beet ? red : pale,
      soft = lettuce ? 1 : cabbage ? 0.45 : beet ? 0.6 : 0.32
    grid(rows, cols, 3, 2)
    for (let j = 0; j <= rows; j++) {
      // Blunt tips need closer rows near the end to stay round.
      const v = o.b < 0.47 ? 1 - (1 - j / rows) ** 1.6 : j / rows
      const edge = 0.012 + (pow(v, o.a) * pow(max(0, 1 - v), o.b)) / peak
      const mid = base.clone().addScaledVector(d, length * v)
      mid.y += rise * v + arch * 4 * v * (1 - v)
      for (let i = 0; i <= cols; i++) {
        const u = i / cols,
          x = 2 * u - 1,
          a = abs(x)
        const tooth = o.lobes ? pow(abs(cos(PI * o.lobes * v + 0.2 * x)), 1.4) : 0
        const span = edge * width * o.half * (1 - pow(a, 1.6) * tooth * (o.cut ?? 0))
        const pos = mid.clone().addScaledVector(across, x * span)
        const vein = cos(PI * 2 * (v * (berry ? 8 : 5) - a * 1.64 + x * 0.18))
        // Long, soft undulations. Their wavelength stays well above the grid spacing.
        const wave = sin(9 * v + phase + 1.5 * x) + 0.4 * sin(15 * v - 2 * x - phase)
        const roll = sin(phase + v * 2) * 0.16
        pos.y += span * ((cabbage ? 0.34 : lettuce ? 0.3 : 0.17) * x * x + roll * x)
        pos.y += width * soft * 0.17 * wave * a * a * edge
        if (lettuce) {
          // A loose frill that runs around the whole free margin.
          pos.y += width * 0.27 * pow(a, 2.4) * edge * sin(14 * v * Math.sign(x) + 3 * x + phase)
          pos.y += width * 0.17 * pow(v, 5) * sin(6.5 * x + phase * 2)
          pos.addScaledVector(d, width * 0.09 * pow(v, 5) * cos(6.5 * x + phase))
        }
        const c = colour
          .clone()
          .multiplyScalar((0.7 + 0.4 * v) * (0.97 + vein * 0.03 + soft * 0.05 * wave * a))
        const rib = exp(-a * (lettuce || cabbage ? 13 : 23)) * (1 - v * 0.8)
        c.lerp(
          veins,
          rib * (beet ? 0.94 : lettuce || cabbage ? 0.62 : 0.29) +
            pow(max(0, vein), 12) * a * (beet ? 0.33 : 0.065),
        )
        vertex(pos, c, 0, u, v, i, j, cols)
      }
    }
  }
  // Cupped inner leaves follow the head, with vein ridges converging at the crown.
  // Each leaf starts under the head, climbs one side and folds over the crown.
  function wrap(phase, r, reach, colour) {
    const dir = frame(up),
      out = dir(phase),
      side = dir(phase + PI / 2)
    const rows = light ? 7 : 16,
      cols = light ? 6 : 12
    grid(rows, cols, 5, 4)
    for (let j = 0; j <= rows; j++) {
      const t = 1 - (1 - j / rows) ** 1.5,
        lat = -1.15 + t * (1.95 + reach)
      const wide = 1.25 * pow(0.06 + 0.94 * t, 0.42) * pow(max(0, 1 - pow(t, 4)), 0.5)
      const spine = out.clone().multiplyScalar(cos(lat)).addScaledVector(up, sin(lat))
      for (let i = 0; i <= cols; i++) {
        const x = (i / cols) * 2 - 1,
          a = x * wide
        // The margin stands a little proud, so every leaf keeps a readable edge.
        const lift = r * (1 + 0.035 * x * x + 0.015 * pow(t, 6) + 0.012 * sin(5 * x + 7 * t + phase))
        const pos = spine.clone().multiplyScalar(cos(a) * lift).addScaledVector(side, sin(a) * lift)
        pos.y = 0.485 + pos.y
        const col = colour.clone().multiplyScalar(0.8 + 0.24 * t + 0.06 * x * x)
        const vein = pow(max(0, cos(PI * 2 * (t * 4.5 - abs(x) * 1.5))), 10)
        col.lerp(pale, 0.75 * exp(-abs(x) * 12) * (1 - 0.6 * t) + 0.16 * vein * (1 - abs(x) * 0.5))
        vertex(pos, col, 0, i / cols, t, i, j, cols)
      }
    }
  }
  // A smooth, flattened legume with gentle seed swellings and a beak.
  function pod(base, d, face, length, r, colour, { flat = 0.55, seeds = 3, bend = 0.1, beak = 0.12, full = 0.4 } = {}) {
    const across = d.clone().cross(face).normalize(),
      normal = across.clone().cross(d).normalize()
    const rows = light ? 5 : 12,
      cols = light ? 5 : 8
    grid(rows, cols, 3, 3, true)
    for (let j = 0; j <= rows; j++) {
      const v = j / rows,
        s = min(1, v / (1 - beak))
      const body = pow(max(0, sin(PI * pow(s, 0.9))), full) * (1 + 0.1 * cos(2 * PI * seeds * s - PI))
      const radius = r * max(v > 1 - beak ? 0.14 * (1 - v) * 9 + 0.03 : 0.2, body)
      const mid = base
        .clone()
        .addScaledVector(d, length * v)
        .addScaledVector(normal, length * bend * 4 * v * (1 - v))
      for (let i = 0; i <= cols; i++) {
        const a = (i / cols) * 2 * PI
        const pos = mid
          .clone()
          .addScaledVector(across, cos(a) * radius)
          .addScaledVector(normal, sin(a) * radius * flat)
        vertex(pos, colour.clone().multiplyScalar(0.84 + 0.14 * body + 0.1 * abs(cos(a))), 3, i / cols, v, i, j, cols)
      }
    }
  }
  const half = (n, least) => max(least, Math.round(n * 0.58))
  const lighter = light && {
    tube: (from, to, r, tip, colour, sides = 6) => brush.tube(from, to, r, tip, colour, half(sides, 3)),
    sweep: (points, radii, colour, sides = 6) => {
      // Keep every other bend, and both ends.
      const pick = (_, j) => j === points.length - 1 || !(j % 2)
      sweep(points.length > 3 ? points.filter(pick) : points, points.length > 3 ? radii.filter(pick) : radii, colour, half(sides, 3))
    },
    bead: (center, axis, r, h, colour, sides = 7, rows = 4) => brush.bead(center, axis, r, h, colour, half(sides, 3), half(rows, 2)),
    blade: (...args) => {
      const o = args[8] ?? {}
      brush.blade(...args.slice(0, 8), { ...o, rows: half(o.rows ?? 8, 2), cols: min(2, o.cols ?? 4) })
    },
  }
  return { ...brush, sweep, ...lighter, fruit, lamina, wrap, pod, vertex }
}

// Irregular cells between the smallest veins: the distance to the nearest border.
function cells(size, across, along, seed) {
  const net = new Float32Array(size * size)
  const jitter = (i, j, k) => {
    const x = sin((((i % across) + across) % across) * 127.1 + j * 311.7 + k * 74.7 + seed) * 43758.5453
    return x - Math.floor(x)
  }
  const sites = new Float32Array((across + 2) * (along + 2) * 2)
  for (let j = -1; j <= along; j++)
    for (let i = -1; i <= across; i++) {
      const k = 2 * ((j + 1) * (across + 2) + i + 1)
      sites[k] = i + 0.12 + 0.76 * jitter(i, j, 0)
      sites[k + 1] = j + 0.12 + 0.76 * jitter(i, j, 1)
    }
  for (let y = 0; y < size; y++)
    for (let x = 0; x < size; x++) {
      const u = ((x + 0.5) / size) * across, v = ((y + 0.5) / size) * along
      const a = Math.floor(u), b = Math.floor(v)
      let near = 9, next = 9
      for (let j = b - 1; j <= b + 1; j++)
        for (let i = a - 1; i <= a + 1; i++) {
          const k = 2 * ((j + 1) * (across + 2) + i + 1)
          const d = (sites[k] - u) ** 2 + (sites[k + 1] - v) ** 2
          if (d < near) (next = near), (near = d)
          else if (d < next) next = d
        }
      net[y * size + x] = sqrt(next) - sqrt(near)
    }
  return net
}
const smooth = (x) => ((x = clamp(x)), x * x * (3 - 2 * x))
const grasses = ['leek', 'onion', 'wheat', 'rice', 'maize', 'barley', 'millet', 'oats', 'rye', 'sorghum']
// Pairs of side veins, and how far they sweep towards the tip.
const venation = {
  sunflower: [7, 0.3], cabbage: [6, 0.32], lettuce: [7, 0.3], beet: [8, 0.2], strawberry: [9, 0.16], canola: [6, 0.2],
  radish: [6, 0.2], soy: [7, 0.2], bean: [6, 0.26], pea: [7, 0.2], peanut: [8, 0.16], potato: [6, 0.24], tomato: [6, 0.22],
  eggplant: [6, 0.24], pepper: [6, 0.26],
}

// Replace the generic leaf, petal and pollen panels with crop-specific venation
// and skin. Height and roughness follow the same features as the colour.
export function cropFinish(p, form, { noise }, { albedo, orm, height, n }) {
  const size = n / 4
  const straight = grasses.includes(form)
  // These blades use U for the angle around the petiole and V for the radius.
  const palmate = ['pumpkin', 'watermelon', 'cucumber', 'courgette'].includes(form)
  const waxy = ['cabbage', 'canola', 'leek', 'onion', 'pea'].includes(form)
  const [pairs, sweep] = venation[form] ?? [7, 0.23]
  const net = straight ? null : palmate ? cells(size, 54, 15, p.seed) : cells(size, 26, 34, p.seed)
  const seeds = form === 'strawberry'
  const tender = form === 'lettuce' || form === 'cabbage'
  function write(panel, x, y, shade, warm, relief, roughness, tint) {
    const pixel = (n / 2 + (panel >> 1) * size + y) * n + n / 2 + (panel % 2) * size + x,
      k = pixel * 4
    albedo[k] = 255 * (shade + warm) * (tint?.[0] ?? 1)
    albedo[k + 1] = 255 * shade * (tint?.[1] ?? 1)
    albedo[k + 2] = 255 * (shade - warm) * (tint?.[2] ?? 1)
    height[pixel] = relief
    orm[k + 1] = 255 * clamp(roughness)
  }
  for (let y = 0; y < size; y++)
    for (let x = 0; x < size; x++) {
      const u = (x + 0.5) / size,
        v = (y + 0.5) / size
      // Leaves
      {
        // Read fan-shaped blades in their flat layout, so nothing bends into rings.
        const angle = (u * 2 - 1) * 2.5
        const nu = palmate ? 0.5 + 0.49 * v * cos(angle) : u,
          nv = palmate ? 0.5 + 0.49 * v * sin(angle) : v
        const grain = noise(nu, nv, 161, 132) - 0.5
        const mottle = noise(nu, nv, 9, 12) - 0.5
        const detail = noise(nu, nv, 39, 44) - 0.5
        // The lowest strip clothes the stems: fine ribs with a scatter of hairs.
        const stalk = (v - 0.055) / 0.89
        if (stalk < 0.03) {
          const rib = noise(u, v, 34, 5) - 0.5, hair = pow(noise(u, v, 128, 128), 6)
          write(0, x, y, 0.9 + 0.2 * rib + 0.22 * hair, 0.03 * rib, 0.02 * rib + 0.012 * hair, 0.4 + 0.45 * p.roughness)
          continue
        }
        let shade, relief, roughness, warm = 0.03 * detail + 0.05 * mottle
        if (straight) {
          // Parallel nerves with a strong keel.
          const x2 = abs(u - 0.5) * 2
          const nerve = pow(abs(cos(PI * (u * 17 + 0.05 * mottle))), 9), fine = abs(cos(PI * (u * 71 + 0.2 * detail)))
          const keel = exp(-x2 * 26)
          const streak = noise(u, v, 90, 3) - 0.5
          shade = 0.87 + 0.1 * mottle + 0.07 * nerve + 0.045 * fine + 0.1 * streak + 0.18 * keel + 0.04 * grain
          relief = 0.022 * nerve + 0.007 * fine - 0.05 * keel + 0.006 * grain
          roughness = 0.34 + 0.46 * p.roughness + 0.08 * detail
        } else {
          const lobe = (u - 0.5) * 5,
            half = palmate ? abs(lobe - Math.round(lobe)) * 2 : abs(u - 0.5) * 2
          const thick = palmate ? 1.4 + 0.9 * (1 - v) : 1 - 0.62 * v
          // A main vein in blade widths, thinner towards the tip.
          const main = palmate ? half * v * 1.7 : half * 0.8
          const rib = exp(-pow(main / (0.03 * thick), 1.5))
          // Side veins leave each main vein at an angle and run out to the margin.
          const left = !palmate && u < 0.5 ? 0.37 : 0
          const branch = palmate
            ? 6.2 * v * (cos(half * 0.52) - 1.1 * sin(half * 0.52)) + 0.1 * mottle
            : pairs * (v - sweep * half * (0.8 + 0.42 * half)) + left + 0.16 * mottle
          const off = abs(branch - Math.round(branch))
          const vein = exp(-pow(off / (0.046 * (1.25 - 0.75 * half)), 1.4)) * (1 - 0.35 * half)
          const twig = exp(-pow(abs(cos(PI * (branch * 2.5 + half * (palmate ? 5 : 9) + 0.3 * detail))) / 0.12, 2)) * 0.5
          const d = net[y * size + x]
          const mesh = 1 - smooth(d * 4.2)
          const web = max(vein, 0.4 * mesh, 0.62 * twig)
          // The blade bulges between veins that sit in shallow furrows.
          const bulge = (1 - pow(1 - off * 2, 2)) * (0.35 + 0.65 * smooth(d * 2.2))
          const silver =
            form === 'courgette' ? 0.3 * smooth(4.5 * (noise(nu, nv, 23, 25) - 0.5)) * clamp(1.3 - 1.7 * half)
              : form === 'watermelon' ? 0.16 * clamp(1 - 2.6 * half) : 0
          const spot = tender ? 0 : pow(noise(nu, nv, 47, 43), 9)
          shade = 0.78 + 0.15 * mottle + 0.05 * grain + 0.05 * detail + 0.09 * bulge + 0.08 * web + 0.2 * vein + 0.27 * rib + silver - 0.24 * spot
          if (tender) warm *= 0.4
          warm += 0.05 * max(web, rib) + 0.12 * spot
          relief = 0.052 * bulge - 0.022 * web - 0.035 * rib + 0.009 * grain + 0.01 * detail
          roughness = (waxy ? 0.2 : 0.3) + 0.48 * p.roughness + 0.07 * detail - 0.05 * bulge + 0.08 * web
        }
        write(0, x, y, shade, warm, relief, roughness)
      }
      // Petals: fine furrows that run out to the tip.
      {
        const furrow = noise(u, v, 26, 2) - 0.5, fine = noise(u, v, 92, 4) - 0.5
        const keel = exp(-abs(u - 0.36) * 34) + exp(-abs(u - 0.64) * 34)
        write(1, x, y, 0.9 + 0.13 * furrow + 0.09 * fine - 0.06 * keel, 0.03 * furrow, 0.034 * furrow + 0.012 * fine - 0.03 * keel, 0.5 + 0.35 * p.roughness)
      }
      skin(x, y, u, v)
    }

  function skin(x, y, u, v) {
    const grain = noise(u, v, 161, 132) - 0.5
    const mottle = noise(u, v, 7, 9) - 0.5
    const detail = noise(u, v, 39, 44) - 0.5
    const flecks = pow(noise(u, v, 73, 97), 7)
    let shade = 0.93 + 0.06 * mottle + 0.03 * grain + 0.03 * detail,
      warm = 0.03 * mottle, relief = 0.005 * grain + 0.004 * detail,
      roughness = 0.29 + 0.39 * p.roughness + 0.075 * detail,
      tint
    if (form === 'watermelon') {
      // Jagged dark bands with feathered edges over a finely netted pale ground.
      const jag = 0.62 * (noise(u, v, 18, 17) - 0.5) + 0.42 * (noise(u, v, 42, 41) - 0.5) + 0.22 * (noise(u, v, 104, 96) - 0.5)
      const wide = 0.47 + 0.24 * (noise(u, v, 12, 5) - 0.5)
      const band = abs(((u * 10 + jag * 0.62) % 1 + 1) % 1 - 0.5) * 2
      const dark = smooth((wide - band) * 5 + 0.5)
      const netting = pow(abs(cos(PI * (u * 66 + 1.6 * jag + 0.8 * detail))), 14) * (1 - dark)
      shade = 0.92 + 0.11 * mottle + 0.05 * grain - 0.17 * netting
      tint = [1 - 0.7 * dark, 1 - 0.52 * dark, 1 - 0.6 * dark]
      relief = 0.004 * detail
      roughness = 0.36 + 0.26 * p.roughness + 0.05 * detail + 0.08 * (1 - dark)
    } else if (form === 'pumpkin') {
      const streak = noise(u, v, 26, 3) - 0.5
      const net = pow(1 - abs(2 * noise(u, v, 31, 27) - 1), 12)
      shade = 0.9 + 0.12 * mottle + 0.13 * streak + 0.2 * flecks + 0.04 * grain
      warm = 0.05 * streak
      tint = [1, 1 + 0.1 * net, 1 + 0.32 * net + 0.5 * flecks]
      relief = 0.02 * streak + 0.014 * net + 0.012 * flecks + 0.005 * grain
      roughness = 0.34 + 0.26 * p.roughness + 0.12 * net
    } else if (form === 'cucumber' || form === 'courgette') {
      const lines = noise(u, v, 22, 2) - 0.5
      const wart = form === 'cucumber' ? pow(noise(u, v, 21, 25), 5) * 1.8 : 0
      shade = 0.84 + 0.2 * lines + 0.1 * mottle + 0.5 * flecks + 0.13 * wart + 0.05 * grain
      relief = 0.07 * wart + 0.008 * lines + 0.006 * flecks
      roughness = 0.3 + 0.3 * p.roughness
    } else if (seeds) {
      // Achenes sit in dimples, in rows shifted by half a step.
      const row = v * 9, j = Math.floor(row), t = (u * 3 + (j % 2) / 2) % 1
      const across = max(0.2, sin(PI * v)) * 1.25, d = Math.hypot((t - 0.5) * across, (row - j - 0.5) * 0.62)
      const seed = smooth((0.1 - Math.hypot((t - 0.5) * across * 1.25, (row - j - 0.5) * 0.52)) * 24)
      const pit = smooth((0.34 - d) * 4)
      shade = 0.92 - 0.2 * pit * (1 - seed) + 0.05 * mottle + 0.03 * grain
      relief = -0.055 * pit + 0.05 * seed
      // The colour below is a multiple of the red flesh.
      tint = [1, 1 + 3.4 * seed, 1 + 0.9 * seed]
      roughness = 0.2 + 0.2 * p.roughness + 0.2 * seed
    } else if (form === 'onion') {
      const vein = noise(u, v, 17, 1.0) - 0.5, line = pow(abs(cos(PI * (u * 13 + 0.3 * vein))), 22)
      const torn = smooth((noise(u, v, 6, 5) - 0.62) * 9)
      shade = 0.92 + 0.2 * vein - 0.2 * line + 0.1 * torn + 0.03 * grain
      relief = -0.02 * line + 0.02 * torn + 0.01 * vein
      roughness = 0.3 + 0.25 * p.roughness + 0.15 * torn
    } else if (['beet', 'carrot', 'radish'].includes(form)) {
      const ring = noise(u, v, 5, 46) - 0.5, crack = smooth((noise(u, v, 9, 70) - 0.7) * 8)
      const soft = form === 'radish' ? 0.35 : 1
      shade = 0.93 + soft * (0.15 * ring - 0.24 * crack) + 0.09 * mottle + 0.05 * grain
      relief = soft * (0.018 * ring - 0.024 * crack) + 0.005 * grain
      roughness = (form === 'radish' ? 0.24 : 0.42) + 0.35 * p.roughness
    } else if (['eggplant', 'pepper', 'tomato'].includes(form)) {
      shade = 0.95 + 0.07 * mottle + 0.02 * grain + 0.05 * flecks
      relief = 0.003 * detail
      roughness = 0.12 + 0.2 * p.roughness + 0.05 * mottle
    } else {
      // Husks and pods: lengthwise nerves with a little fuzz.
      const nerve = noise(u, v, 19, 3) - 0.5
      shade = 0.91 + 0.18 * nerve + 0.08 * mottle + 0.06 * grain
      relief = 0.022 * nerve + 0.008 * grain
      roughness = 0.4 + 0.42 * p.roughness
    }
    write(3, x, y, shade, warm, relief, roughness, tint)
  }
}
