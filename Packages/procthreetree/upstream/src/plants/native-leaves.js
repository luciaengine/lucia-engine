// Close meshes share the existing flower atlas. Keep a narrow opaque strip
// of the first surface panel for tubes and sepals; leave LOD tiles alone.
const { sin, cos, abs, PI, max, min, hypot } = Math
const specs = {
  'Sassafras': { veins: 'trinerved', pairs: 6, petiole: 0.16, rough: 0.57, width: 0.42 },
  'Common Milkweed': {
    herb: true,
    veins: 'loop',
    pairs: 13,
    petiole: 0.09,
    rough: 0.93,
    base: 'rounded',
    apex: 'obtuse',
  },
  'Wild Geranium': { herb: true, veins: 'palmate', lobes: 5, sinus: 0.65, rough: 0.8 },
  'Staghorn Sumac': { pairs: 10, leaflets: 17, petiole: 0.14, rough: 0.74, width: 0.23, teeth: 21 },
  'American Beech': { pairs: 11, teeth: 11, petiole: 0.1, rough: 0.52, width: 0.29, base: 'rounded' },
}
export const nativeLeaf = (p) => {
  if (p.detail !== 'closeup' || p.asset) return
  return specs[p.species]
}
const sat = (x) => min(1, max(0, x))
// Coordinates are fractions of card length. Negative distance outside the
// lamina gives subtexel edge coverage before foliageMips downsamples it.
function sample(s, tile, x, y, pixel) {
  const a = abs(x),
    root = s.petiole || 0
  let v = (y - root) / (1 - root),
    u = a,
    edge = -1,
    rib = 0,
    vein = 0
  if (s.lobes) {
    const z = y - 0.37,
      r = hypot(x * 0.61, z),
      angle = Math.atan2(x * 0.61, z),
      step = 1.12,
      k = Math.round(angle / step),
      f = abs(angle / step - k) * 2
    const radius =
      (0.55 - 0.05 * abs(k)) *
      (1 - s.sinus * f ** 2.4 + 0.057 * cos(5 * PI * f) + 0.032 * cos(13 * PI * f))
    edge = abs(k) <= s.lobes / 2 ? radius - r : -1
    rib = abs(k) <= 2 ? sat(1 - (r * sin((f * step) / 2)) / 0.019) : 0
    vein = sat(1 - abs(sin(32 * r - 2 * f)) * 5) * 0.42
  } else {
    if (s.leaflets) {
      const n = (s.leaflets - 1) / 2,
        interval = 0.66 / (n - 1),
        k = Math.round((y - root - 0.27 * a) / interval)
      const z = y - root - min(n - 1, max(0, k)) * interval
      const len = 0.47 - 0.095 * (k / (n - 1)) ** 2
      v = (a - 0.021) / len
      u = abs(z - 0.27 * a) / 0.043
      if (y > 0.8 && a < 0.087) {
        v = (y - 0.8) / 0.18
        u = a / 0.09
      }
      edge = y <= 0.815 ? 0.012 - a : -1
      if (a < 0.035) edge = max(edge, 0.007 - abs(z - 0.27 * a))
      rib = sat(1 - a / 0.019)
    } else if (y <= root + 0.02) {
      edge = 0.012 - a
      rib = sat(1 - a / 0.018)
    }
    if (v >= 0 && v <= 1) {
      const broad = s.base === 'rounded',
        milk = s.veins === 'loop',
        tri = s.veins === 'trinerved'
      const wave = sin(PI * v),
        phase = v * s.teeth || 0
      const tooth = s.teeth ? ((phase % 1) - 0.5) * 0.16 : 0
      let width =
        (milk ? 0.94 : tri ? 0.65 : 0.88) *
          wave ** (milk ? 0.39 : broad ? 0.63 : 0.84) *
          (1 + (tri ? 0.52 : milk ? 0.03 : -0.25) * (v - 0.5)) +
        tooth * wave
      if (tri && (tile === 2 || (tile === 1 && x > 0))) {
        // Lateral lobes grow from two low forks, not from the central apex.
        width *= 0.69
        const h = v - 0.17 - 0.56 * a
        edge = max(edge, (0.159 * sin(PI * sat((a - 0.08) / 0.85)) ** 0.42 - abs(h)) * 0.86)
        vein = sat(1 - abs(h) / 0.016)
      }
      edge = max(edge, min(width - u, v * 4, (1 - v) * 4) * (s.leaflets ? 0.043 : 0.8))
      rib = max(rib, sat(1 - u / ((milk ? 0.036 : 0.022) * (1 - 0.7 * v) + pixel)))
      const f = u / max(0.01, width),
        dist = milk ? v - 0.045 * f - 0.06 * f ** 5 : v + 0.17 * (1 - (s.teeth === s.pairs ? f : u))
      const lines = abs(sin(PI * (dist * s.pairs - (s.teeth ? 0.98 : 0))))
      vein = max(vein, sat(1 - lines / 0.33) * (milk ? 0.75 : 0.62) * (1 - 0.35 * f))
      if (milk) vein = max(vein, 0.42 * sat(1 - abs(f - 0.936) / 0.028))
    }
  }
  return [sat(0.5 + edge / pixel), rib, vein]
}
export function leafPanels(s, { n, albedo, orm, height }, tint, cards = false) {
  const size = n / (s.herb ? 4 : 2)
  // Branch cards need only the source blade; keep both organ tiles intact for stamping.
  const panels = cards || s.herb ? 1 : s.veins === 'trinerved' ? 3 : 2
  for (let tile = 0; tile < panels; tile++) {
    const panel = s.leaflets && tile === 1 ? { ...s, leaflets: 0, petiole: 0.055 } : s
    const ox = s.herb ? n / 2 : (tile % 2) * size,
      oy = s.herb ? n / 2 : (tile >> 1) * size
    for (let j = 0; j < size; j++)
      for (let i = 0; i < size; i++) {
        const x = ((i + 0.5) / size - 0.5) * 2,
          y = (j + 0.5) / size
        if (s.herb && y < 0.1) continue
        const [alpha, rib, vein] = sample(panel, tile, x, s.herb ? (y - 0.12) / 0.86 : y, 2 / size)
        const k = (oy + j) * n + ox + i,
          b = 4 * k
        const grain = 0.035 * sin(i * 93 + j * 17) * cos(j * 33 + i * 11)
        const light =
          0.94 +
          0.075 * y +
          0.04 * cos(6 * x) +
          grain +
          (s.veins === 'loop' ? 0.28 : 0.49) * vein +
          0.64 * rib
        for (let c = 0; c < 3; c++)
          albedo[b + c] = (s.herb ? 202 : 255 * tint[c] * (c === 0 ? 1.16 : 1)) * light
        albedo[b + 3] = 255 * alpha
        orm[b] = orm[b + 3] = 255
        orm[b + 1] = 255 * (s.rough + grain)
        orm[b + 2] = 0
        height[k] = 0.08 * vein + 0.19 * rib + grain * 0.3
      }
  }
}

// A subdivided, folded blade. Keep card UVs for the detailed woody shoots
// so inspected and unselected leaves read the exact same veins.
export function folded(batch, s, base, dir, side, len, width, color, tile = 0, scale = 1) {
  const normal = side.clone().cross(dir).normalize(),
    rows = 10,
    cols = 4
  for (let j = 0; j <= rows; j++)
    for (let i = 0; i <= cols; i++) {
      const v = j / rows,
        u = i / cols,
        x = 2 * u - 1
      const z = width * 0.19 * abs(x) + len * 0.068 * sin(PI * v)
      const pos = base
        .clone()
        .addScaledVector(dir, len * v)
        .addScaledVector(side, x * width)
        .addScaledVector(normal, z)
      const norm = normal
        .clone()
        .addScaledVector(side, -0.21 * Math.sign(x))
        .addScaledVector(dir, -0.21 * cos(PI * v))
        .normalize()
      batch.vertex(
        pos.multiplyScalar(scale),
        norm,
        s.herb ? 0.502 + 0.246 * u : ((tile % 2) + 0.005 + 0.99 * u) / 2,
        s.herb ? 0.53 + 0.215 * v : ((tile >> 1) + 0.005 + 0.99 * v) / 2,
        color,
      )
      const k = batch.count - 1
      if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
    }
}

// Selected shoots use separate laminae; the untouched grid carries the
// entire compound silhouette for rigging, impostors and distant leaves.
export function compound(batch, brush, s, { base, dir, side, len, green, tint }) {
  const axisEnd = base.clone().addScaledVector(dir, 0.8 * len)
  brush.tube(base, axisEnd, len * 0.006, len * 0.003, green.clone().multiplyScalar(1.32), 6)
  const pairs = (s.leaflets - 1) / 2
  for (let j = 0; j < pairs; j++) {
    const t = j / (pairs - 1),
      point = base.clone().addScaledVector(dir, len * (s.petiole + 0.66 * t))
    for (const sign of [-1, 1]) {
      const ray = side
        .clone()
        .multiplyScalar(sign)
        .addScaledVector(dir, 0.54 + 0.3 * t)
        .normalize()
      const across = dir
        .clone()
        .multiplyScalar(-sign)
        .addScaledVector(side, 0.54 + 0.3 * t)
        .normalize()
      const length = 0.255 - 0.048 * t * t
      folded(batch, s, point, ray, across, len * length, len * 0.043, tint, 1)
    }
  }
  folded(batch, s, axisEnd, dir, side, len * 0.2, len * 0.036, tint, 1)
}
