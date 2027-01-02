import { random } from '../../random.js'

// Large formations are solids: a base shape, cut by the beds and joints of its rock type.
// Everything is measured in heights of the formation, so blocks keep their proportions
// when it gets wider or deeper. Negative distances lie inside the stone.
const { abs, min, max, floor, sqrt, sin, cos, hypot, exp, PI } = Math
const clamp = (x, a = 0, b = 1) => (x < a ? a : x > b ? b : x)
const mix = (a, b, t) => a + (b - a) * t
const smooth = (t) => t * t * (3 - 2 * t)
const step = (a, b, x) => smooth(clamp((x - a) / (b - a)))
const join = (a, b, k) => {
  const h = max(k - abs(a - b), 0) / k
  return min(a, b) - (h * h * k) / 4
}
const carve = (a, b, k) => -join(-a, b, k)
const box = (x, y, z, a, b, c, r) => {
  const p = abs(x) - a + r,
    q = abs(y) - b + r,
    s = abs(z) - c + r
  return hypot(max(p, 0), max(q, 0), max(s, 0)) + min(max(p, q, s), 0) - r
}

export function stoneSolid(p) {
  const rng = random(p.seed + 5077)
  const table = Float32Array.from({ length: 4096 }, () => rng())
  const at = (i, j, k) => table[(i * 73 + j * 1031 + k * 2179) & 4095]
  function noise(x, y, z) {
    const i = floor(x),
      j = floor(y),
      k = floor(z)
    const u = smooth(x - i),
      v = smooth(y - j),
      w = smooth(z - k)
    const plane = (c) =>
      mix(mix(at(i, j, c), at(i + 1, j, c), u), mix(at(i, j + 1, c), at(i + 1, j + 1, c), u), v)
    return 2 * mix(plane(k), plane(k + 1), w) - 1
  }
  const W = p.width / 2,
    D = p.depth / 2
  const spin = rng() * 9,
    lean = (rng() - 0.5) * 0.2,
    side = rng() < 0.5 ? -1 : 1,
    bias = rng() - 0.5
  const size = p.blockSize * 0.19
  const edge = p.roundness
  // An uneven ground plan, so nothing is a plain circle or rectangle.
  const plan = (x, z) => {
    const a = Math.atan2(z / D, x / W)
    return 1 + 0.1 * sin(2 * a + spin) + 0.07 * sin(3 * a - 2 * spin) + 0.045 * sin(5 * a + 3 * spin)
  }
  const round = (x, y, z, r) => {
    const q = hypot(x / W, z / D) / plan(x, z)
    return (q - r) * min(W, D) * 0.86
  }
  const thin = mix(1, 0.28, p.taper)

  const fins =
    p.formation === 'fins'
      ? Array.from({ length: 7 }, (_, i) => {
          const t = (i - 3) / 3.5
          return {
            x: t * W * 0.86 + (rng() - 0.5) * 0.05 * W,
            top: 1 - 0.55 * abs(t) ** 1.4 - 0.16 * rng(),
            deep: D * (1 - 0.3 * abs(t)) * (0.75 + 0.25 * rng()),
            wide: W * (0.13 + 0.06 * rng()),
            tilt: 0.14 * side + 0.08 * (rng() - 0.5),
            turn: (rng() - 0.5) * 0.3,
            z: (rng() - 0.5) * 0.4 * D,
          }
        })
      : []
  const facets =
    p.formation === 'leaning'
      ? Array.from({ length: 11 }, (_, i) => {
          const a = i * 2.39996 + spin,
            y = 1 - (2 * i + 1) / 11,
            r = sqrt(1 - y * y)
          return [cos(a) * r, y, sin(a) * r, 0.78 + 0.26 * rng()]
        })
      : []

  function body(x, y, z) {
    switch (p.formation) {
      case 'arch': {
        const open = clamp(p.opening, 0.2, 1)
        const t = clamp(abs(x) / W)
        const crown = 1 - 0.1 * t * t + 0.04 * sin(5 * x + spin)
        const thick = D * mix(0.62, 1, t ** 1.6) * (1 + 0.35 * exp(-y * 7))
        const solid = box(
          x - lean * 0.3 * y,
          y - crown / 2,
          z,
          W * (1 - 0.13 * y * p.taper),
          crown / 2,
          thick,
          0.13,
        )
        const cx = x - bias * 0.25 * W,
          half = W * 0.66 * open,
          rise = 0.74 * open
        // The opening is a rounded vault that is a little skewed.
        const q = hypot((cx - 0.12 * bias * y) / half, max(0, y - 0.1) / rise)
        const hole = (q - 1) * min(half, rise) * 0.85
        return carve(solid, hole, 0.09)
      }
      case 'spire': {
        const drift = lean * y * y
        return max(
          round(
            x - drift * W,
            y,
            z - drift * 0.5 * D,
            mix(1, thin * 0.8, y ** 0.9) * (1 + 0.12 * sin(7 * y + spin)),
          ),
          y - 0.93 + 0.5 * hypot(x - drift * W, z) ** 2,
        )
      }
      case 'hoodoo': {
        const cap = step(0.66, 0.74, y) * (1 - step(0.93, 1.02, y))
        const r =
          mix(1, 0.58, step(0, 0.34, y)) * (1 - 0.16 * p.taper * y) +
          0.4 * cap +
          0.05 * sin(13 * y + spin) * (1 - cap)
        return max(round(x - lean * 0.5 * y, y, z, r), y - 0.99)
      }
      case 'butte': {
        const r = 1 - 0.24 * p.taper * y + 0.05 * exp(-y * 6)
        const k = plan(x, z)
        return box(x / k, y - 0.49, z / k, W * r, 0.49, D * r, 0.06 + 0.14 * edge)
      }
      case 'table': {
        // Undercut all round, with a broad flat top.
        const under = 1 - 0.28 * (1 - step(0.1, 0.72, y)) * (0.5 + p.taper)
        const k = plan(x, z)
        return box(
          x / k,
          y - 0.49 - 0.05 * lean * x,
          z / k,
          W * under,
          0.49,
          D * under,
          0.12 + 0.1 * edge,
        )
      }
      case 'leaning': {
        // A wedge that hangs over on one side.
        const u = x * side + 0.42 * (y - 0.4),
          v = y - 0.47 - 0.16 * x * side
        let d = -9
        for (const [a, b, c, r] of facets)
          d = max(d, ((u / W) * a + (v / 0.54) * b + (z / D) * c - r) * min(W, D, 0.54))
        return d
      }
      case 'cliff': {
        const top = 0.97 - 0.07 * noise(x * 2.3 + spin, 0.5, 1.5) - 0.05 * abs(x / W) ** 3
        const butt = 0.3 * D * noise(x * 1.9 + 3, y * 0.5, spin) + 0.13 * D * exp(-y * 5)
        return box(
          x,
          y - top / 2,
          z + D * 0.12 - butt * step(-0.4 * D, 0.5 * D, z),
          W,
          top / 2,
          D * (0.86 - 0.16 * p.taper * y),
          0.05 + 0.08 * edge,
        )
      }
      case 'alcove': {
        // A wall bent into an amphitheatre that is open to the front.
        const q = hypot(x / W, (z - D * 0.9) / (D * 1.9))
        const outer = (q - 1) * min(W, D) * 0.95
        const hollow =
          (0.5 - 0.1 * step(0.25, 0.75, y) + 0.1 * step(0.72, 0.95, y) - q) * min(W, D) * 0.95
        const top = y - 0.97 + 0.08 * noise(x * 2 + spin, 2.5, z * 2) + 0.1 * clamp(z / D)
        return max(carve(outer, -hollow, 0.06), top, z - D * 0.95)
      }
      case 'stack': {
        const notch = 0.2 * exp(-(((y - 0.1) / 0.055) ** 2))
        return max(
          round(x - lean * 0.4 * y, y, z, mix(1, thin, y * 0.8) - notch + 0.18 * exp(-y * 26)),
          y - 0.96 + 0.05 * noise(x * 5, 1.5, z * 5),
        )
      }
      case 'fins': {
        let d = 9
        for (const f of fins) {
          const c = cos(f.turn),
            s = sin(f.turn),
            a = x - f.x - f.tilt * y,
            b = z - f.z
          const u = a * c - b * s,
            v = a * s + b * c
          const narrow = 1 - 0.5 * p.taper * (y / f.top)
          d = join(
            d,
            box(
              u,
              y - f.top / 2,
              v,
              f.wide * (1.15 - 0.45 * (y / f.top)),
              f.top / 2,
              f.deep * max(0.2, narrow),
              0.02,
            ),
            0.035,
          )
        }
        return d
      }
      case 'outcrop': {
        let d = 9
        for (let i = 0; i < 4; i++) {
          const t = i / 3,
            h = (0.97 * (i + 1)) / 4
          const sx = W * (1 - 0.68 * t * (0.6 + 0.4 * p.taper)),
            sz = D * (1 - 0.6 * t * (0.6 + 0.4 * p.taper))
          const k = 1 + 0.08 * sin(3 * Math.atan2(z, x) + spin + 2 * i)
          d = min(
            d,
            box((x - side * 0.3 * W * t) / k, y - h / 2, (z + 0.32 * D * t) / k, sx, h / 2, sz, 0.05),
          )
        }
        return d
      }
      default: {
        // A crag that hangs free: a tall shard with a chisel top, drawn to a point below.
        const r =
          mix(0.3, 1, step(0, 0.42, y)) *
          mix(1, mix(0.75, 0.3, p.taper), step(0.5, 1.02, y)) *
          (1 + 0.06 * sin(11 * y + spin))
        return max(round(x - lean * 0.4 * (y - 0.5), y, z, r), y - 0.985, 0.012 - y)
      }
    }
  }

  // Cracks between cells of a plane. `near` and `next` are the distances to both closest seeds.
  const cell = { id: 0, seam: 0 }
  function cells(x, z, salt, jitter) {
    const i = floor(x),
      k = floor(z)
    let near = 9,
      next = 9,
      id = 0
    for (let a = -1; a <= 1; a++)
      for (let b = -1; b <= 1; b++) {
        const u = i + a,
          v = k + b
        const d = hypot(
          u + 0.5 + jitter * (at(u, salt, v) - 0.5) - x,
          v + 0.5 + jitter * (at(u + 91, salt, v) - 0.5) - z,
        )
        if (d < near) {
          next = near
          near = d
          id = at(u + 13, salt + 7, v)
        } else if (d < next) next = d
      }
    cell.id = id
    cell.seam = next - near
  }
  // Plates and columns are whole pieces. Each cell of the ground plan is there or missing
  // all along its length, decided at its centre, so its sides stay flat and its edges sharp.
  const prism = { d: 0, id: 0, edge: 0 }
  function prisms(x, y, z, wide, long, turn, jitter, tilt, push) {
    const c = cos(turn),
      q = sin(turn)
    const shift = tilt * (y - 0.5)
    const a = ((x + shift * c) * c + (z + shift * q) * q) / wide,
      b = ((z + shift * q) * c - (x + shift * c) * q) / long
    const i = floor(a),
      k = floor(b)
    let near = 99,
      next = 99,
      na = 0,
      nb = 0,
      ma = 0,
      mb = 0,
      id = 0,
      other = 0
    for (let u = i - 1; u <= i + 1; u++)
      for (let v = k - 1; v <= k + 1; v++) {
        const sa = u + 0.5 + jitter * (at(u, 1, v) - 0.5),
          // Every other row is moved along, which makes the columns six-sided.
          sb = v + 0.5 + 0.5 * (u & 1) - 0.25 + jitter * (at(u + 91, 1, v) - 0.5)
        const d = (sa - a) ** 2 + (sb - b) ** 2
        if (d < near) {
          next = near
          ma = na
          mb = nb
          other = id
          near = d
          na = sa
          nb = sb
          id = at(u + 13, 7, v)
        } else if (d < next) {
          next = d
          ma = sa
          mb = sb
          other = at(u + 13, 7, v)
        }
      }
    // Distance to the side that this piece shares with the next one, in heights.
    const ga = ma - na,
      gb = mb - nb
    const side = (next - near) / 2 / max(1e-6, hypot(ga / wide, gb / long))
    // A broken end is slanted.
    const piece = (sa, sb, n) => {
      const ca = sa * wide,
        cb = sb * long
      const slant =
        ((a - sa) * wide * (at(floor(n * 997), 2, 2) - 0.5) +
          (b - sb) * long * (at(floor(n * 757), 3, 3) - 0.5)) *
        0.9
      return (
        body(ca * c - cb * q - shift * c, max(0, y + slant), ca * q + cb * c - shift * q) +
        (n - 0.5) * push
      )
    }
    const own = piece(na, nb, id),
      beside = piece(ma, mb, other)
    prism.id = id
    prism.edge = side
    // Only a side between stone and air is a surface.
    prism.d = own < 0 === beside < 0 ? own : own < 0 ? -min(-own, side) : min(own, side)
  }
  // Uneven beds: a stack of layers, each with its own thickness.
  const layer = { id: 0, seam: 0, from: 0 }
  function beds(y, thick) {
    const q = y / thick,
      i = floor(q)
    const cut = (n) => n + 0.62 * (at(n, 3, 5) - 0.5)
    let n = i
    if (q < cut(i)) n = i - 1
    else if (q >= cut(i + 1)) n = i + 1
    const low = cut(n),
      high = cut(n + 1)
    layer.id = n
    layer.seam = min(q - low, high - q) * thick
  }

  // Broken stone shows flat faces. Every cell of space gets a plane of its own.
  function facets3(x, y, z, salt) {
    const i = floor(x),
      j = floor(y),
      k = floor(z)
    let near = 9,
      next = 9,
      value = 0,
      other = 0
    for (let a = -1; a <= 1; a++)
      for (let b = -1; b <= 1; b++)
        for (let c = -1; c <= 1; c++) {
          const h = (i + a) * 73 + (j + b) * 1031 + (k + c) * 2179 + salt * 389
          const u = i + a + table[h & 4095] - x,
            v = j + b + table[(h + 1237) & 4095] - y,
            w = k + c + table[(h + 2741) & 4095] - z
          const d = u * u + v * v + w * w
          if (d >= next) continue
          const plane =
            u * (table[(h + 511) & 4095] - 0.5) +
            v * (table[(h + 907) & 4095] - 0.5) +
            w * (table[(h + 1613) & 4095] - 0.5) +
            0.7 * (table[(h + 2203) & 4095] - 0.5)
          if (d < near) {
            next = near
            other = value
            near = d
            value = plane
          } else {
            next = d
            other = plane
          }
        }
    // Meet halfway at the border, or the mesh would tear there.
    return mix((value + other) / 2, value, clamp((sqrt(next) - sqrt(near)) * 7))
  }

  const out = { tone: 0, crack: 0, bed: 0 }
  const strike = spin * 0.7
  const cs = cos(strike),
    sn = sin(strike)
  const deep = p.fractures,
    ledge = p.ledges
  // Thin formations take shallower cuts, or they would fall apart.
  const amp =
    min(1, 0.3 + 2.2 * min(W, D)) * (p.formation === 'hoodoo' || p.formation === 'spire' ? 0.75 : 1)
  // Meet halfway between two blocks here as well.
  const ease = (seam, width) => clamp(seam / width)
  function sample(x, y, z) {
    let d = body(x, max(0, y), z)
    out.tone = out.crack = out.bed = 0
    if (d > 0.3 && p.structure !== 'slate' && p.structure !== 'columns') return d
    const warp = noise(x * 2.1, y * 2.1, z * 2.1),
      rough = noise(x * 6.3 + 7, y * 6.3, z * 6.3),
      fine = noise(x * 17, y * 17, z * 17 + 3)
    d += 0.045 * warp + 0.016 * rough
    const u = (x * cs + z * sn) / size,
      v = (z * cs - x * sn) / size
    let offset = 0,
      groove = 0
    switch (p.structure) {
      case 'columns': {
        // Six-sided columns with their own heights and a few cross joints.
        const w = size * 0.62
        prisms(
          x + 0.02 * warp,
          y,
          z + 0.02 * noise(y * 1.3, x, 4),
          w,
          w * 1.1,
          strike,
          0.42,
          0,
          0.05 + 0.1 * ledge,
        )
        const { id } = prism
        d = max(prism.d, y - 1 + 0.3 * ledge * id * id)
        const joint = (y + id * 0.7) / (0.13 + 0.14 * at(floor(id * 97), 2, 9))
        const ring = clamp(1 - (0.5 - abs(joint - floor(joint) - 0.5)) / 0.035)
        out.crack = max(0.5 * ring, clamp(1 - prism.edge / 0.006)) * deep
        d +=
          0.006 * ring * deep +
          0.012 * facets3(x * 9, y * 5, z * 9, 2) +
          0.003 * fine +
          0.01 * edge * clamp(1 - prism.edge / 0.02)
        out.tone = (id - 0.5) * 0.5
        return max(d, -y, y - 1.04)
      }
      case 'slate': {
        // Steep plates side by side, each broken off at heights of its own.
        const tilt = (p.formation === 'crag' ? 0.05 : 0.26) * side
        prisms(
          x + 0.012 * warp,
          y,
          z + 0.012 * rough,
          size * 0.36,
          size * 1.5,
          strike,
          0.7,
          tilt,
          0.05 + 0.13 * ledge,
        )
        const { id } = prism
        out.crack = clamp(1 - prism.edge / 0.005) * deep
        // Thin flakes have come off the flat sides.
        d =
          prism.d +
          0.02 * facets3(x * 9, y * 3.2, z * 9, 2) +
          0.01 * facets3(x * 24, y * 11, z * 24, 3) +
          0.002 * fine
        d += 0.008 * edge * clamp(1 - prism.edge / 0.02)
        out.tone = (id - 0.5) * 0.45
        return max(d, -y, y - 1.04)
      }
      case 'blocks': {
        // Three sets of joints cut granite into blocks with worn corners.
        const level = y + 0.13 * x * cs - 0.1 * z + 0.05 * warp
        beds(level, size * 1.9)
        const row = layer.id
        cells(u * 0.46 + 0.16 * rough, v * 0.46 + 3.7 * at(row, 9, 1), row, 0.85)
        const open = min(cell.seam * size * 1.1, layer.seam * 1.2)
        offset = (mix(cell.id, at(row, 1, 8), 0.3) - 0.5) * 0.13 * (0.25 + ledge) * ease(open, 0.02)
        offset += 0.09 * facets3(x * 3, y * 3, z * 3, 1) + 0.03 * facets3(x * 8, y * 8, z * 8, 2)
        groove = (1 - clamp(open / 0.018)) * 0.04 * (0.25 + deep)
        out.tone = (cell.id - 0.5) * 0.3
        break
      }
      case 'karst': {
        // Rain cuts flutes down the face and water eats hollows along the beds.
        beds(y + 0.03 * warp, size * 1.15)
        const flute = abs(noise((x + 0.06 * warp) * 7, y * 0.7, (z + 0.05 * rough) * 7))
        groove = (1 - clamp(flute / 0.22)) * 0.05 * deep + clamp(-rough - 0.28) * 0.11 * p.pores
        groove += (1 - clamp(layer.seam / 0.022)) * 0.02 * p.layers
        offset =
          (at(layer.id, 1, 1) - 0.5) * 0.07 * ledge * ease(layer.seam, 0.02) +
          0.06 * facets3(x * 4, y * 4, z * 4, 1) +
          0.03 * facets3(x * 10, y * 10, z * 10, 2)
        out.tone = (at(layer.id, 4, 1) - 0.5) * 0.3 * p.layers
        break
      }
      default: {
        // Flat beds of hard and soft sandstone, split by a few upright joints.
        const level = y + 0.2 * lean * x + 0.03 * warp + 0.007 * rough
        beds(level, size * 0.8)
        const row = layer.id,
          hard = at(row, 1, 1),
          soft = ease(layer.seam, 0.014)
        const group = floor((row + 2 * at(floor(row / 3), 6, 6)) / 3)
        cells(u * 0.4 + 0.2 * warp, v * 0.4 + 0.16 * rough, group, 0.9)
        const id = cell.id,
          seam = cell.seam * size * 2
        // Only some of the joints have opened.
        const wide = clamp(at(floor(id * 511), group, 2) * 1.9 - 0.75)
        offset = (hard - 0.5) * 0.07 * soft + (id - 0.5) * 0.15 * ease(seam, 0.03)
        offset *= 0.15 + ledge
        // Thin courses inside a bed stand out a little.
        const course = noise(3.3, level * 34, spin) + 0.6 * noise(x * 3, level * 71, z * 3)
        offset += 0.0085 * course * p.layers
        offset += 0.07 * facets3(x * 3.6, y * 5.2, z * 3.6, 1) + 0.03 * facets3(x * 9, y * 15, z * 9, 2)
        groove =
          (1 - clamp(seam / 0.02)) * 0.055 * wide * (0.2 + deep) +
          (1 - clamp(layer.seam / 0.008)) * 0.014 * p.layers * at(row, 8, 3)
        out.tone = (at(row, 4, 1) - 0.5) * 0.7 * p.layers + 0.22 * course * p.layers
        out.bed = hard
      }
    }
    // Weathering rounds the blocks off and keeps the small scars shallow.
    const wear = 1 - 0.55 * edge
    // Stone is lost more easily than it stands out, so no edge grows into a spike.
    offset = offset < 0 ? offset / (1 - 9 * offset) : offset
    d += (offset * wear + groove * (1 - 0.35 * edge)) * amp + 0.006 * fine * wear
    out.crack = clamp(groove * 22)
    return max(d, -y)
  }

  // Broken pieces around the foot.
  const stones = []
  const count = p.formation === 'crag' ? 0 : Math.round(p.rubble * 34)
  for (let i = 0; i < count; i++) {
    const a = rng() * 2 * PI,
      big = (0.018 + 0.07 * rng() ** 2.4) * (0.6 + 0.6 * p.rubble)
    // Walk outwards until the piece lies at the foot of the formation.
    let r = 0
    const far = 1.5 * max(W, D) + 0.2
    for (let t = far; t > 0; t -= 0.02)
      if (body(cos(a) * t, 0.04, sin(a) * t) < 0.01) {
        r = t
        break
      }
    if (!r || ((p.formation === 'cliff' || p.formation === 'alcove') && sin(a) < 0.1)) continue
    r += big * (0.1 + 1.5 * rng())
    const turn = rng() * PI,
      tip = (rng() - 0.5) * 0.7
    stones.push({
      x: cos(a) * r,
      y: big * 0.42,
      z: sin(a) * r,
      big,
      c: cos(turn),
      s: sin(turn),
      tc: cos(tip),
      ts: sin(tip),
      b: 0.5 + 0.35 * rng(),
      d: 0.65 + 0.35 * rng(),
      tone: rng() - 0.5,
      cut: [rng() - 0.5, rng() - 0.2, rng() - 0.5],
    })
  }
  const reach = Math.max(0, ...stones.map((s) => s.y + s.big * 1.6))
  function distance(x, y, z) {
    let d = sample(x, y, z)
    if (y > reach) return d
    for (const s of stones) {
      const dx = x - s.x,
        dy = y - s.y,
        dz = z - s.z
      if (dx * dx + dy * dy + dz * dz > (s.big * 1.9 + 0.05) ** 2) continue
      const a = dx * s.c - dz * s.s,
        c = dx * s.s + dz * s.c
      const u = a * s.tc - dy * s.ts,
        v = a * s.ts + dy * s.tc
      let e = box(u, v, c, s.big, s.big * s.b, s.big * s.d, s.big * (0.1 + 0.25 * edge))
      // Knock off a corner, so the pieces are not bricks.
      e = max(e, (u * s.cut[0] + v * s.cut[1] + c * s.cut[2]) * 1.2 - s.big * 0.34)
      e += 0.09 * s.big * noise(x * 24, y * 24, z * 24)
      if (e < d) {
        d = max(e, -y)
        out.tone = s.tone * 0.5
        out.crack = 0
      }
    }
    return d
  }
  const more = p.structure === 'slate' ? size * 1.1 : 0
  const wide = { x: W * 1.35 + 0.12 + more, z: D * 1.35 + 0.12 + more }
  for (const s of stones) {
    wide.x = max(wide.x, abs(s.x) + 1.8 * s.big)
    wide.z = max(wide.z, abs(s.z) + 1.8 * s.big)
  }
  if (p.formation === 'alcove') wide.z = D * 1.5 + 0.15
  // How far the finished surface can lie from the base shape. A plate is decided at its
  // centre, so its ends reach further out than the cuts of other rock types.
  const stray =
    p.structure === 'slate' ? 0.16 + size * 1.3 : p.structure === 'columns' ? 0.2 + size * 0.7 : 0.2
  return { distance, body, out, noise, wide, reach, stray }
}
