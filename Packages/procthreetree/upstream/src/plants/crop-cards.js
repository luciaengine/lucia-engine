import { Vector3 } from 'three'
import { projectedAtlas } from './crop-atlas.js'
import { recorder } from './patch-cards.js'

// A light crop keeps its stems and fruit as solid meshes. Only the leaves become
// cards. Their picture takes the third panel of the surface quadrant, which the
// solid mesh does not use, so both share one material.
const up = new Vector3(0, 1, 0)
export const forward = new Vector3(0, 0, 1)
const across = forward.clone().cross(up).normalize()
const { max, min, abs, cos, PI } = Math
// Paint a little brighter than the plant, then darken each card to its own tone.
const boost = 1.3
const leafStyles = {
  canola: 'rape', strawberry: 'berry', pumpkin: 'squash', courgette: 'squash', watermelon: 'melon',
}
const plain = ['wheat', 'barley', 'oats', 'rice', 'rye', 'millet', 'sorghum', 'maize', 'onion', 'leek']
export const leafPicture = (form) => (plain.includes(form) ? null : form === 'carrot' ? 'pinna' : (leafStyles[form] ?? form))

const boxes = new Map()
// Lay the leaf out flat once, to learn how far it reaches from its stalk.
function leafBox(style, drawFlat) {
  if (boxes.has(style)) return boxes.get(style)
  const batch = recorder()
  drawFlat(batch)
  const box = { left: 0, right: 0, back: 0, front: 0 }
  for (const [x, , z] of batch.vertices) {
    const side = x * across.x + z * across.z
    box.left = min(box.left, side)
    box.right = max(box.right, side)
    box.back = min(box.back, z)
    box.front = max(box.front, z)
  }
  boxes.set(style, box)
  return box
}

export function paintLeafCard(out, p, style, drawFlat) {
  const { left, right, back, front } = leafBox(style, drawFlat)
  const { n } = out, size = n / 4, x = n / 2, y = (3 * n) / 4
  for (let j = y; j < n; j++) {
    out.albedo.fill(0, 4 * (j * n + x), 4 * (j * n + x + size))
    out.height.fill(0, j * n + x, j * n + x + size)
  }
  const surface = { origin: n / 2, scale: n, stride: n, albedo: out.albedo, orm: out.orm, height: out.height }
  // Surface coordinates keep clear of the panel's rim.
  const inset = Math.round(0.055 * size), width = size - 2 * inset
  const target = projectedAtlas(out, p, 1, [{ x: x + inset, y: y + inset, width, height: width }], surface)
  const flat = recorder()
  drawFlat(flat)
  flat.replay(target, (pos) => {
    const side = pos.x * across.x + pos.z * across.z
    pos.set((2 * (side - left)) / (right - left) - 1, (pos.z - back) / (front - back), pos.y)
  })
  // Spread the edge colour into the clear part, or distant leaves get a dark rim.
  const { albedo, orm } = out
  for (let pass = 0, near = []; pass < Math.max(4, size / 32); pass++) {
    near = []
    for (let j = 0; j < size; j++)
      for (let i = 0; i < size; i++) {
        const k = 4 * ((y + j) * n + x + i)
        if (albedo[k + 3] || albedo[k] + albedo[k + 1]) continue
        for (const [a, b] of [[-1, 0], [1, 0], [0, -1], [0, 1]]) {
          if (i + a < 0 || j + b < 0 || i + a >= size || j + b >= size) continue
          const s = k + 4 * (b * n + a)
          if (!albedo[s] && !albedo[s + 1]) continue
          near.push(k, s)
          break
        }
      }
    for (let m = 0; m < near.length; m += 2)
      for (let c = 0; c < 3; c++) {
        albedo[near[m] + c] = albedo[near[m + 1] + c]
        orm[near[m] + c] = orm[near[m + 1] + c]
      }
  }
}
export const cardPaint = (green) => green.clone().multiplyScalar(boost)

// Replace the leaf brushes. One leaf is a bent sheet of two by three cells.
export function cardBrush(brush, { style, green, drawFlat, grids, vertex }) {
  const box = leafBox(style, drawFlat)
  const fan = ['squash', 'melon', 'cucumber'].includes(style)
  function card(base, d, length, width, rise, arch, colour, fold = 0.17) {
    const side = d.clone().cross(up).normalize()
    const small = length * width < 0.0016
    const rows = small ? 1 : 3, cols = 2
    grids?.push(rows, cols, (rows << 6) | cols)
    const tone = colour.clone()
    for (const c of ['r', 'g', 'b']) tone[c] = min(1, colour[c] / max(0.004, green[c] * boost))
    for (let j = 0; j <= rows; j++)
      for (let i = 0; i <= cols; i++) {
        const u = i / cols, v = j / rows
        const a = box.left + (box.right - box.left) * u, b = box.back + (box.front - box.back) * v
        const pos = base.clone().addScaledVector(d, b * length).addScaledVector(side, a * width)
        if (fan) {
          const r = min(1, Math.hypot(a / box.right, b))
          pos.y += rise * r * (style === 'melon' ? 0.2 : 0.6) + arch * (style === 'melon' ? 0.9 : 1.4) * r * (1 - r) - 0.055 * width * r
        } else {
          pos.y += rise * b + arch * 4 * b * (1 - b)
          pos.y += fold * width * (abs(a) / max(0.2, box.right)) * cos((b - 0.5) * PI * 0.8) * box.right
        }
        vertex(pos, tone.clone(), 2, u, v, i, j, cols)
      }
  }
  return {
    ...brush,
    lamina: (base, d, length, width, rise, arch, colour, style) =>
      card(base, d, length, width, rise, arch, colour, style === 'cabbage' ? 0.34 : style === 'lettuce' ? 0.3 : 0.17),
    pinna: (base, d, length, rise, colour) => card(base, d, length, length, rise, 0, colour, 0.05),
  }
}
