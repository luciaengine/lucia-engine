import { Color, Vector3 } from 'three'

// Sprigs: one canopy card carries a whole compound leaf, a tuft or a leafy
// twig. The same layout paints the card and builds the curved blades of the
// close view, so both show leaves of the true size with a clean outline.
// Lengths are fractions of the card. Angles are measured from its long axis.
const { sin, cos, PI, abs, min, max, exp, floor, hypot } = Math
const sat = (x) => min(1, max(0, x))
const hash = (i) => {
  const x = sin(i * 127.1 + 11.7) * 43758.5453
  return x - floor(x)
}

// Leaves in painting order: { x, y, angle, length, half, roll }.
const layouts = {
  single: ({ length = 0.98, half }) => [{ x: 0, y: 0, angle: 0, length, half, roll: 0 }],
  pinnate({ pairs, first, last, length, half, angle }, tile) {
    const leaves = []
    for (let i = 0; i < pairs; i++)
      for (const sign of [-1, 1]) {
        const t = pairs > 1 ? i / (pairs - 1) : 0
        const size = (0.86 + 0.14 * sin(PI * (0.25 + 0.6 * t))) * (0.95 + 0.1 * hash(i * 2 + sign + 9 * tile))
        leaves.push({ x: 0, y: first + (last - first) * t + 0.012 * sign, angle: sign * (angle - 0.2 * t), length: length * size, half: half * size, roll: 0.16 * (hash(i + sign * 3 + tile) - 0.5) })
      }
    leaves.push({ x: 0, y: last + 0.02, angle: 0.05 * (tile ? 1 : -1), length: min(0.965 - last, length * 1.12), half: half * 1.1, roll: 0 })
    return leaves
  },
  // Crowded nodes at the shoot tip: the lowest leaves spread the furthest.
  tuft({ count, first, last, length, half, angle }, tile) {
    return Array.from({ length: count }, (_, i) => {
      const t = i / (count - 1), sign = (i + tile) % 2 ? 1 : -1
      const size = (1 - 0.3 * t) * (0.92 + 0.16 * hash(i + 17 * tile))
      return { x: 0, y: first + (last - first) * t, angle: sign * angle * (1 - 0.93 * t) + 0.12 * (hash(i * 3 + tile) - 0.5), length: length * size, half: half * (0.5 + 0.5 * size), roll: 2.2 * (hash(i * 5 + tile) - 0.5) }
    })
  },
  twig({ count, first, last, length, half, angle }, tile) {
    return Array.from({ length: count }, (_, i) => {
      const t = i / (count - 1), sign = (i + tile) % 2 ? 1 : -1
      const size = (1 - 0.16 * t) * (0.86 + 0.24 * hash(i * 7 + tile))
      return { x: 0, y: first + (last - first) * t, angle: i === count - 1 ? 0.12 * sign : sign * (angle - 0.32 * t) * (0.86 + 0.3 * hash(i + 5 * tile)), length: length * size, half: half * size, roll: 1.1 * (hash(i * 5 + 3 * tile) - 0.5) }
    })
  },
  palmate({ count, hub, length, half, angle }, tile) {
    return Array.from({ length: count }, (_, i) => {
      const f = (2 * i) / (count - 1) - 1 + (0.05 * (tile ? 1 : -1))
      const size = (1 - 0.36 * f * f) * (0.95 + 0.1 * hash(i + 3 * tile))
      return { x: 0, y: hub, angle: f * angle, length: length * size, half: half * (0.45 + 0.55 * size), roll: 0 }
    })
  },
}
const plans = new WeakMap()
export function sprigLeaves(sprig, tile) {
  if (!plans.has(sprig)) plans.set(sprig, [0, 1].map((k) => layouts[sprig.form](sprig, k)))
  return plans.get(sprig)[tile % 2]
}
const width = ({ belly = 1, round = 0.75, stalk = 0.08 }, t) => {
  const s = (t - stalk) / (1 - stalk)
  return s <= 0 || s >= 1 ? 0 : sin(PI * s ** belly) ** round
}
const bend = (leaf, i, t) => leaf.length * 0.035 * (hash(i * 11 + 2) - 0.5) * 2 * sin(PI * t)

// Paint all four quadrants. Flowers overwrite the upper two afterwards.
export function paintSprigs(p, sprig, tint, { albedo, orm, height, n }) {
  const size = n / 2, pixel = 1 / size
  const { ribs = 9, teeth = 0, tooth = 0.1, wave = 0, waves = 4, veins = 1, midrib = 1, twig, twigEnd = 0.7, twigWidth = 0.008 } = sprig
  const wood = twig && new Color(twig).convertLinearToSRGB().toArray()
  const tip = new Color(p.tips).convertLinearToSRGB().toArray()
  const W = sprig.width
  for (let tile = 0; tile < 4; tile++) {
    const leaves = sprigLeaves(sprig, tile)
    const ox = (tile % 2) * size, oy = (tile >> 1) * size
    for (let j = 0; j < size; j++)
      for (let i = 0; i < size; i++) {
        const X = (((i + 0.5) / size - 0.5) / 0.495) * W, Y = ((j + 0.5) / size - 0.005) / 0.99
        let alpha = 0, light = 1, deep = 0, pale = 0, woody = 0
        const stem = twigWidth * (1 - 0.45 * sat(Y / twigEnd))
        if (Y < twigEnd && Y > 0) {
          alpha = sat(0.5 + (stem - abs(X)) / pixel)
          woody = alpha
          pale = wood ? 0 : 0.35
          light = 1 - 0.35 * (abs(X) / stem) ** 2
        }
        for (const [k, leaf] of leaves.entries()) {
          const dx = X - leaf.x, dy = Y - leaf.y
          const s = sin(leaf.angle), c = cos(leaf.angle)
          const t = (dx * s + dy * c) / leaf.length
          if (t < 0 || t > 1) continue
          const x = dx * c - dy * s - bend(leaf, k, t)
          const side = x < 0 ? -1 : 1, a = abs(x)
          let edge = leaf.half * width(sprig, t)
          if (teeth) edge *= 1 - tooth * (1 - ((teeth * t + 0.3 * side + 1) % 1))
          const petiole = t < (sprig.stalk ?? 0.08) + 0.03 ? 0.006 : 0
          const cover = sat(0.5 + (max(edge, petiole) - a) / pixel)
          if (!cover) continue
          const f = a / max(0.004, edge)
          const main = exp(-a / (0.0045 * midrib * (1.15 - 0.7 * t)))
          const q = (t - 0.24 * f * (leaf.half / leaf.length) * 2.4) * ribs
          const vein = exp(-abs(q - Math.round(q)) * 15) * (1 - 0.55 * f) * veins
          // A wavy margin turns towards and away from the light.
          const ripple = wave * f ** 3 * sin(2 * PI * waves * t + side * 1.3 + k)
          const own = 0.95 + 0.13 * hash(k + 31 * tile) + 0.05 * sin(7 * t + 5 * x / leaf.half)
          const l = own * (1 + 0.16 * ripple) * (1 + 0.12 * vein) * (0.8 + 0.2 * sat(cover * (edge - a) / pixel / 2.5))
          if (cover > alpha * 0.5) {
            light = l
            pale = min(1, 0.72 * main * midrib + 0.1 * vein)
            deep = 0.09 * vein + 0.16 * main + 0.03 * ripple
            woody *= 1 - cover
          }
          alpha = max(alpha, cover)
        }
        // Leave the outermost pixels clear, so neighbouring tiles never bleed.
        if (i < 1 || j < 1 || i > size - 2 || j > size - 2) alpha = 0
        const at = (oy + j) * n + ox + i, b = 4 * at
        const grain = 0.02 * (hash(i * 1.37 + j * 57.31) - 0.5)
        for (let q = 0; q < 3; q++) {
          const green = tint[q] + (tip[q] - tint[q]) * (0.16 + 0.75 * pale)
          albedo[b + q] = 255 * (light + grain) * (wood && woody > 0.5 ? wood[q] : green)
        }
        albedo[b + 3] = 255 * alpha
        orm[b] = orm[b + 3] = 255
        orm[b + 1] = 255 * sat((woody > 0.5 ? 0.7 : p.leafRoughness) + grain + 0.1 * pale)
        orm[b + 2] = 0
        height[at] = deep + 0.2 * grain
      }
  }
}

// Curved blades with a real outline. The texture is read just inside the
// painted margin, so no edge depends on its resolution.
export function growSprig(batch, brush, sprig, { base, dir, side, len, tint, tile }, fine) {
  const axis = side.clone().cross(dir).normalize()
  const { teeth = 0, wave = 0, waves = 4, whorl = 0, fold = 0.16, arch = 0.07, curl = 0.1, twig, twigEnd = 0.7, twigWidth = 0.008, width: W } = sprig
  const rows = fine ? (sprig.rows ?? 10) : (sprig.coarse ?? 5)
  const cols = fine ? 4 : 2
  const read = teeth ? 1 : 0.9
  const pos = new Vector3()
  const wood = twig ? new Color(twig).multiply(tint) : new Color('#a8b860').multiply(tint)
  if (sprig.form !== 'single')
    brush.tube(base, base.clone().addScaledVector(dir, len * twigEnd), len * twigWidth, len * twigWidth * 0.55, wood, fine ? 5 : 3)
  for (const [k, leaf] of sprigLeaves(sprig, tile).entries()) {
    const s = sin(leaf.angle), c = cos(leaf.angle)
    const outward = side.clone().multiplyScalar(cos(leaf.roll)).addScaledVector(axis, sin(leaf.roll))
    const ray = dir.clone().multiplyScalar(c).addScaledVector(outward, s).normalize()
    const normal = axis.clone().multiplyScalar(1 - whorl).addScaledVector(dir, whorl)
    normal.addScaledVector(ray, -normal.dot(ray)).normalize()
    const across = ray.clone().cross(normal)
    const foot = base.clone().addScaledVector(dir, leaf.y * len).addScaledVector(side, leaf.x * len)
    const size = leaf.length * len
    for (let j = 0; j <= rows; j++) {
      // Closer rows round off the tip.
      const t = 0.35 * (j / rows) + 0.65 * sin((PI / 2) * (j / rows))
      // Stay inside the texture at both ends of the blade.
      const v = min(0.985, max(0.004, t))
      const edge = max(leaf.half * width(sprig, t) * (teeth ? 1.03 : 1), t < 0.5 ? 0.0045 : 0.0008)
      const middle = bend(leaf, k, t)
      for (let i = 0; i <= cols; i++) {
        const x = (2 * i) / cols - 1
        const f = abs(x), hand = x < 0 ? -1 : 1
        const flat = x * edge
        const lift = size * (arch * sin(PI * t) - curl * t * t) +
          len * edge * (fold * f + (fine ? 0.5 * wave * f * f * sin(2 * PI * waves * t + hand * 1.3 + k) : 0))
        pos.copy(foot).addScaledVector(ray, size * t).addScaledVector(across, (flat + middle) * len).addScaledVector(normal, lift)
        const u = middle + flat * read, a = v * leaf.length
        const X = leaf.x + a * s + u * c, Y = leaf.y + a * c - u * s
        batch.vertex(pos, normal, ((tile % 2) + 0.5 + 0.495 * min(1, max(-1, X / W))) * 0.5, ((tile >> 1) + 0.005 + 0.99 * sat(Y)) * 0.5, tint)
        if (i && j) {
          const q = batch.count - 1
          batch.quad(q - cols - 2, q - cols - 1, q, q - 1)
        }
      }
    }
  }
}
