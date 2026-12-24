import { random } from '../random.js'
import { hangingPlant } from './plants.js'

// One atlas for every plant in a planting: a row each, holding two leaves, a
// flower and a pale stem. Sharing it keeps the whole planting in one draw.
export const tileSize = 256
const pad = 5
const { min, max, abs, sin, cos, hypot, floor, PI } = Math
const clamp = (x, a = 0, b = 1) => max(a, min(b, x))
const mix = (a, b, t) => a + (b - a) * t
const smooth = (a, b, x) => {
  const t = clamp((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}
export const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16))
const blend = (a, b, t) => [mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t)]

function noise(seed) {
  const rng = random(seed),
    table = Float32Array.from({ length: 1024 }, rng)
  const at = (x, y) => table[(x * 37 + y * 113 + ((x * y) & 7) * 19) & 1023]
  return (x, y) => {
    const i = floor(x),
      j = floor(y)
    const u = smooth(0, 1, x - i),
      v = smooth(0, 1, y - j)
    return mix(mix(at(i, j), at(i + 1, j), u), mix(at(i, j + 1), at(i + 1, j + 1), u), v)
  }
}

// Rounds the margin between sharp corners with a Catmull-Rom spline.
function margin(points, side, { teeth = 0, widen = 1 }, rng) {
  const out = []
  const warp = Array.from({ length: 4 }, () => rng() * 2 * PI)
  for (let i = 0; i < points.length - 1; i++) {
    const [b, c] = [points[i], points[i + 1]]
    const a = b[2] || !i ? b : points[i - 1],
      d = c[2] || i + 2 >= points.length ? c : points[i + 2]
    const steps = teeth ? 8 : 6
    for (let k = 0; k < steps; k++) {
      const t = k / steps,
        q = t * t,
        w = q * t
      const at = (n) =>
        0.5 * (2 * b[n] + (c[n] - a[n]) * t + (2 * a[n] - 5 * b[n] + 4 * c[n] - d[n]) * q + (3 * b[n] - a[n] - 3 * c[n] + d[n]) * w)
      const x = at(0) * widen,
        y = at(1)
      const bite = teeth && y > 0.12 && y < 0.95 ? teeth * (k % 2 ? 1 : -0.6) : 0
      const uneven = 0.012 * sin(9 * y + warp[0]) * smooth(0, 0.1, x)
      out.push([side * max(0, x + bite + uneven), y + 0.008 * sin(11 * x + warp[1])])
    }
  }
  return out
}

function distanceTo(segments, x, y) {
  let best = 9,
    along = 0
  for (const s of segments) {
    const t = clamp(((x - s[0]) * s[2] + (y - s[1]) * s[3]) / s[4])
    const d = hypot(x - s[0] - s[2] * t, y - s[1] - s[3] * t) - (s[5] ?? 0) * (1 - 0.75 * mix(s[6] ?? 0, s[7] ?? 0, t))
    if (d < best) {
      best = d
      along = mix(s[6] ?? 0, s[7] ?? 0, t)
    }
  }
  return [best, along]
}
const segment = (a, b, ...rest) => {
  const dx = b[0] - a[0],
    dy = b[1] - a[1]
  return [a[0], a[1], dx, dy, dx * dx + dy * dy || 1e-9, ...rest]
}
function inside(loop, x, y) {
  let on = false
  for (let i = 0, j = loop.length - 1; i < loop.length; j = i++) {
    const a = loop[i],
      b = loop[j]
    if (a[1] > y !== b[1] > y && x < ((b[0] - a[0]) * (y - a[1])) / (b[1] - a[1]) + a[0]) on = !on
  }
  return on
}

// Main veins run from the stalk to each lobe. Side veins leave them at an angle and curve
// towards the tip.
function veins({ veins: tips, ribs, outline }, loop, rng) {
  const base = [0, outline.at(-1)[1]],
    main = [],
    side = []
  for (const [x, y] of tips)
    for (const s of x ? [-1, 1] : [1]) {
      const to = [s * x * 0.97, y * 0.985],
        long = hypot(to[0] - base[0], to[1] - base[1]),
        way = [(to[0] - base[0]) / long, (to[1] - base[1]) / long]
      const bow = x ? 0.05 * s : 0.012 * (rng() - 0.5)
      const path = (t) => [
        mix(base[0], to[0], t) + bow * sin(PI * t) * way[1],
        mix(base[1], to[1], t) - bow * sin(PI * t) * way[0],
      ]
      for (let i = 0; i < 8; i++) main.push(segment(path(i / 8), path((i + 1) / 8), 0.009, i / 8, (i + 1) / 8))
      for (let i = 0; i < ribs; i++)
        for (const turn of [-1, 1]) {
          const t = 0.12 + (0.72 * (i + 0.25 * turn * 0.5 + 0.35)) / ribs
          let p = path(t),
            a = Math.atan2(way[0], way[1]) + turn * (0.95 - 0.15 * t)
          const step = 0.05
          for (let k = 0; k < 9; k++) {
            const next = [p[0] + step * sin(a), p[1] + step * cos(a)]
            if (!inside(loop, next[0], next[1])) break
            side.push(segment(p, next, 0.0035, k / 9, (k + 1) / 9))
            p = next
            a -= turn * 0.055
          }
        }
    }
  return { main, side }
}

// Coverage falls off over a few texels around the 0.43 cutoff, so smaller mips keep the outline.
const cutoff = 0.43,
  soft = 7
const edge = (depth) => clamp(cutoff + (depth * (tileSize - 2 * pad)) / soft)

// Every painter returns [red, green, blue, coverage, height] for a point of its tile.
function leafPainter(p, seed) {
  const rng = random(seed),
    grain = noise(seed + 7)
  const right = margin(p.shape.outline, 1, p.shape, rng),
    left = margin(p.shape.outline, -1, p.shape, rng)
  const loop = [...right, [0, p.shape.outline.at(-1)[1]], ...left.slice(1).reverse()]
  const edges = loop.map((a, i) => segment(a, loop[(i + 1) % loop.length]))
  const { main, side } = veins(p.shape, loop, rng)
  const base = rgb(p.leaf),
    vein = rgb(p.vein)
  const cream = p.margin && rgb(p.margin),
    pale = p.patch && rgb(p.patch),
    gold = p.splash && rgb(p.splash)
  const streaks = seed * 13.7
  return (x, y) => {
    const [rim] = distanceTo(edges, x, y)
    const within = inside(loop, x, y)
    const depth = within ? rim : -rim
    if (depth < -0.03) return [...base, 0, 0]
    const [m] = distanceTo(main, x, y),
      [s] = distanceTo(side, x, y)
    const soft = grain(x * 7 + 20, y * 7 + 20),
      fine = grain(x * 46 + 9, y * 46 + 3)
    let c = base.map((v) => v * (0.86 + 0.24 * soft + 0.1 * (fine - 0.5)))
    if (pale) c = blend(c, pale, 0.75 * smooth(0.45, 0.62, grain(x * 5 + 3, y * 5 + 41)))
    if (cream) {
      const ragged = 0.055 + 0.075 * grain(x * 9 + 60, y * 9 + 11)
      c = blend(c, cream, 1 - smooth(ragged - 0.012, ragged + 0.012, depth))
    }
    if (gold) {
      // Streaks follow the side veins, from the midrib up and outwards.
      const u = abs(x),
        run = y - 0.75 * u,
        cut = grain(run * 21 + streaks, 3 + u * 4 + (x < 0 ? 30 : 0)) * 0.7 + 0.3 * grain(run * 60, u * 12)
      c = blend(c, gold, 0.92 * smooth(0.52, 0.62, cut))
    }
    // Colour is a little deeper right beside each vein.
    c = c.map((v) => v * (1 - 0.13 * smooth(0.05, 0.012, m)))
    c = blend(c, vein, p.rib * smooth(0.0065, 0.0005, m))
    c = blend(c, vein, p.rib * 0.55 * smooth(0.0065, 0.0015, s))
    c = blend(c, vein, 0.25 * smooth(0.012, 0.002, depth))
    const height =
      0.55 * smooth(0, 0.045, m) + 0.35 * smooth(0, 0.028, s) + 0.1 * smooth(0, 0.03, depth) + 0.05 * fine
    return [...c, edge(depth), height]
  }
}

const petalForms = {
  // Five broad petals joined into one ruffled face.
  trumpet: (a, r) => {
    const q = abs(((a * 5) / (2 * PI) + 40) % 1 - 0.5) * 2
    const edge = 0.485 * (0.985 - 0.075 * q ** 3) * (1 + 0.012 * sin(a * 23))
    return { d: edge - r, q, t: r / edge }
  },
  petals: (a, r) => {
    const q = abs(((a * 5) / (2 * PI) + 40) % 1 - 0.5) * 2
    const edge = 0.48 * (1 - 0.34 * q ** 2.4) - 0.02 * smooth(0.25, 0, q)
    const half = 0.76 * smooth(0, 0.3, r) + 0.16
    return { d: min(edge - r, (half - q) * max(0.02, r) * 0.62), q, t: r / edge }
  },
  cup: (a, r) => {
    const q = abs(((a * 5) / (2 * PI) + 40) % 1 - 0.5) * 2
    const edge = 0.48 * (1 - 0.36 * q ** 1.6)
    return { d: min(edge - r, (0.93 - q) * max(0.02, r) * 0.6), q, t: r / edge }
  },
  // Each petal twists clockwise and has a square, slanted end.
  pinwheel: (a, r) => {
    const w = ((a - 1.15 * r) * 5) / (2 * PI) + 40,
      f = w - floor(w)
    const q = abs(f - 0.5) * 2
    const edge = 0.48 * (0.8 + 0.22 * f)
    const half = 0.42 + 0.4 * smooth(0.08, 0.4, r)
    return { d: min(edge - r, (half - q) * max(0.02, r) * 0.6), q, t: r / edge }
  },
}
function flowerPainter(p, colour, seed) {
  const { form, eye } = p.flower,
    grain = noise(seed + 90)
  const base = rgb(colour),
    centre = eye ? rgb(eye) : base.map((v) => v * 0.72),
    light = base.map((v) => mix(v, 255, 0.24))
  if (form === 'bracts')
    return leafPainter(
      { ...p, leaf: colour, vein: '#' + base.map((v) => floor(v * 0.72).toString(16).padStart(2, '0')).join(''), rib: 0.55 },
      seed,
    )
  return (x, y) => {
    const r = hypot(x, y - 0.5),
      a = Math.atan2(x, y - 0.5)
    const { d, q, t } = petalForms[form](a, r)
    if (d < -0.03) return [...base, 0, 0]
    const fine = grain(a * 14 + 60, r * 9)
    let c = blend(base, light, 0.65 * smooth(0.45, 1, t) + 0.18 * (fine - 0.5))
    if (form === 'trumpet') {
      c = blend(c, centre, 0.55 * smooth(0.13, 0.02, q * t) * smooth(1, 0.2, t))
      c = blend(c, centre, smooth(0.3, 0.12, t))
      c = c.map((v) => v * (1 - 0.14 * smooth(0.75, 1, q)))
    } else if (form === 'petals') {
      // Two dark feathers guide bees along the upper petals.
      const feather = smooth(0.1, 0.02, abs(q - 0.25)) * smooth(0.75, 0.35, t) * smooth(0.12, 0.25, t)
      c = blend(c, centre, 0.8 * feather * (abs(a) < 1.3 ? 1 : 0))
      c = blend(c, light, smooth(0.16, 0.08, t))
    } else c = blend(c, centre, smooth(0.24, 0.13, t))
    c = c.map((v) => v * (1 - 0.13 * smooth(0.55, 1, q)))
    return [...c, edge(d), 0.6 * (1 - 0.8 * q * t) + 0.08 * fine]
  }
}
function stemPainter(seed) {
  const grain = noise(seed + 31)
  return (x, y) => {
    const v = 205 + 40 * grain(x * 30 + 40, y * 5) - 34 * smooth(0.6, 0.85, grain(x * 9 + 8, y * 34))
    return [v, v, v, 1, grain(x * 22 + 40, y * 6)]
  }
}

export const atlasSize = (plants) => ({ width: 4 * tileSize, height: plants * tileSize })

// Texture coordinates of a point in a tile, with v up from the stalk to the tip.
export function tileUV(row, tile, x, y, plants) {
  const { width, height } = atlasSize(plants),
    inner = tileSize - 2 * pad
  return [(tile * tileSize + pad + (x + 0.5) * inner) / width, (row * tileSize + pad + (1 - y) * inner) / height]
}

// Painting takes a moment, so keep the rows of recent plants.
const painted = new Map()
function paintRow(name, colour) {
  const key = name + (colour ?? '')
  if (painted.has(key)) return painted.get(key)
  const p = hangingPlant.get(name),
    width = 4 * tileSize,
    inner = tileSize - 2 * pad
  const albedo = new Uint8Array(width * tileSize * 4),
    normal = new Uint8Array(width * tileSize * 4)
  for (let i = 0; i < normal.length; i += 4) normal.set([128, 128, 255, 255], i)
  const painters = [
    leafPainter(p, 11),
    leafPainter(p, 29),
    p.flower && flowerPainter(p, colour ?? p.flower.colour, 17),
    stemPainter(5),
  ]
  painters.forEach((paint, tile) => {
    if (!paint) return
    const relief = new Float32Array(tileSize * tileSize)
    let covered = 0
    for (let j = 0; j < tileSize; j++)
      for (let i = 0; i < tileSize; i++) {
        const [r, g, b, a, h] = paint((i + 0.5 - pad) / inner - 0.5, 1 - (j + 0.5 - pad) / inner)
        const at = 4 * (j * width + tile * tileSize + i)
        albedo[at] = clamp(r, 0, 255)
        albedo[at + 1] = clamp(g, 0, 255)
        albedo[at + 2] = clamp(b, 0, 255)
        albedo[at + 3] = 255 * a
        if (a >= cutoff) covered++
        relief[j * tileSize + i] = h * a
      }
    for (let j = 1; j < tileSize - 1; j++)
      for (let i = 1; i < tileSize - 1; i++) {
        const k = j * tileSize + i,
          at = 4 * (j * width + tile * tileSize + i)
        // Near the outline the height falls away, which would light the rim.
        if (albedo[at + 3] < 200) continue
        const x = (relief[k - 1] - relief[k + 1]) * 1.5,
          y = (relief[k + tileSize] - relief[k - tileSize]) * 1.5,
          l = 1 / hypot(x, y, 1)
        normal[at] = 127.5 + 127.5 * x * l
        normal[at + 1] = 127.5 + 127.5 * y * l
        normal[at + 2] = 127.5 + 127.5 * l
      }
    // A distant leaf shrinks to the average of its tile. Raise the clear part until that average
    // passes the cutoff, or whole plants would vanish. This also keeps its colour in images.
    covered /= tileSize * tileSize
    const floor = 255 * clamp((0.5 - covered) / (1 - covered), 0.1, 0.36)
    for (let j = 0; j < tileSize; j++)
      for (let i = 0; i < tileSize; i++) {
        const at = 4 * (j * width + tile * tileSize + i) + 3
        albedo[at] = max(floor, albedo[at])
      }
  })
  const row = { albedo, normal }
  if (painted.size > 23) painted.delete(painted.keys().next().value)
  painted.set(key, row)
  return row
}

export function hangingMaps(plants) {
  const { width, height } = atlasSize(plants.length)
  const albedo = new Uint8Array(width * height * 4),
    normal = new Uint8Array(width * height * 4)
  plants.forEach(({ name, colour }, i) => {
    const row = paintRow(name, colour),
      at = i * row.albedo.length
    albedo.set(row.albedo, at)
    normal.set(row.normal, at)
  })
  return { width, height, albedo, normal }
}

// A small picture of one leaf (0) or flower (2) for menus.
export function hangingPicture(name, tile, size, colour) {
  const p = hangingPlant.get(name)
  const paint = tile === 2 ? p.flower && flowerPainter(p, colour ?? p.flower.colour, 17) : leafPainter(p, 11)
  if (!paint) return null
  const data = new Uint8ClampedArray(size * size * 4)
  for (let j = 0; j < size; j++)
    for (let i = 0; i < size; i++) {
      const [r, g, b, a] = paint((i + 0.5) / size - 0.5, 1 - (j + 0.5) / size)
      const alpha = clamp(0.5 + ((a - cutoff) * soft * size) / (tileSize - 2 * pad))
      data.set([r, g, b, 255 * alpha], 4 * (j * size + i))
    }
  return { data, width: size, height: size }
}
