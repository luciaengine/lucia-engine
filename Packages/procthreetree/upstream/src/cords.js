// Old wood often grows in thick cords with deep hollows between them, and the
// cords wind around the trunk. Olives, junipers and bristlecone pines do it.
export const cordLimits = { depth: [0, 1], twist: [-3, 3], count: [3, 9] }

export function cordSettings(input) {
  if (!input || typeof input !== 'object' || Array.isArray(input)) throw TypeError('Invalid wood cords')
  const settings = { depth: 0.6, twist: 1, count: 5 }
  for (const [key, v] of Object.entries(input)) {
    if (v === undefined) continue
    if (!Object.hasOwn(cordLimits, key) || !Number.isFinite(v))
      throw RangeError('Invalid wood cords ' + key)
    const [lo, hi] = cordLimits[key]
    settings[key] = Math.min(hi, Math.max(lo, key === 'count' ? Math.round(v) : v))
  }
  return settings
}

// Round on top, with a sharp valley on each side.
const ridge = (x) => 1 - (1 - Math.abs(Math.cos(x / 2))) ** 2
// Thin twigs stay round. `size` is the radius as a share of the tree height.
export const cordShare = (size) => {
  const t = Math.min(1, Math.max(0, (size - 0.003) / 0.011))
  return t * t * (3 - 2 * t)
}
// The shape around one limb. `angle` runs around it and `along` is the
// distance from its base as a share of the tree height.
export function cordShape({ depth, twist, count }, phase) {
  const push = (angle, along) => {
    const bent =
      angle + 0.32 * Math.sin(angle + phase + 7 * along) + 0.16 * Math.sin(2 * angle - 11 * along)
    const first = ridge(count * (bent + 2 * Math.PI * twist * along) + phase),
      second = ridge((count + 2) * (bent + Math.PI * twist * along) - 2 * phase)
    return [0.34 * (first - 0.74) + 0.17 * (second - 0.74), first]
  }
  return (angle, along, share) => {
    const [out, top] = push(angle, along),
      step = 0.04,
      weight = depth * share
    return {
      out: out * weight,
      slope: (-weight * (push(angle + step, along)[0] - push(angle - step, along)[0])) / (2 * step),
      // Light hardly reaches the hollows.
      light: 1 - 0.62 * weight * (1 - top) ** 1.5,
    }
  }
}
