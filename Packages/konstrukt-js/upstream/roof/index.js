// Roofs laid tile by tile. Works on the CPU without a DOM or renderer. Metres, y up.
import { BufferAttribute, BufferGeometry, Color, Float32BufferAttribute, Group, InstancedMesh, Matrix4, Mesh, ShapeUtils, Vector2, Vector3 } from 'three'
export { courses } from './courses.js'
export { findValleys, valleyFaces, valleyGutters } from './valleys.js'

const V = (...a) => new Vector3(...a)
const X = a => new Matrix4().makeRotationX(a), Y = a => new Matrix4().makeRotationY(a), Z = a => new Matrix4().makeRotationZ(a)

function stream(seed) {
  let a = seed >>> 0
  const next = () => {
    a = a + 0x6d2b79f5 | 0
    let t = Math.imul(a ^ a >>> 15, 1 | a)
    t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t
    return ((t ^ t >>> 14) >>> 0) / 4294967296
  }
  next.range = (a, b) => a + (b - a) * next()
  next.pick = list => list[Math.floor(next() * list.length)]
  return next
}
function soup(points) {
  const g = new BufferGeometry()
  g.setAttribute('position', new Float32BufferAttribute(points.flat(), 3))
  g.computeVertexNormals()
  return g
}

/** Colours of a roof: most tiles from `base`, some weathered (`old`), a few replaced (`fresh`). */
export const roofPalettes = {
  clay: { base: [0x8a4d38, 0x95553d, 0x7f4735, 0x9b5b42, 0x7a4334, 0x8d5140], old: [0x5f3f34, 0x6b5142, 0x72604c], fresh: [0xad6343, 0xb27050], oldShare: 0.1, freshShare: 0.02 },
  roman: { base: [0xa8714f, 0xb58060, 0x9c6849, 0xbd8f6d, 0xad7d5f, 0xa1755a], old: [0x7d6551, 0x8c7a62, 0x6f6252, 0x97866c], fresh: [0xc07a52, 0xc78e66], oldShare: 0.28, freshShare: 0.04 },
  slate: { base: [0x676b6c, 0x6f7272, 0x5f6364, 0x767873], old: [0x53575a, 0x5f5e58], fresh: [0x8d918f, 0x9a9b96], oldShare: 0.2, freshShare: 0.05 }
}
function tint(set, r) {
  const k = r(), list = k < set.freshShare ? set.fresh : k < set.freshShare + set.oldShare ? set.old : set.base
  return new Color(r.pick(list)).multiplyScalar(r.range(0.88, 1.1))
}

// Flat slab with an outline [x, y], tip down, leaning on the rows below it. `lift` is the height of the tip, `gauge` the part
// that stays visible: above it the slab darkens, where dirt and shade gather under the next row.
function slab(full, thickness, lift, length, gauge, head = length) {
  const z = y => lift * (1 - y / length), out = [], shade = []
  const add = (p, y = 9, k = 1) => { out.push(p); shade.push(k * (y > gauge ? 0.42 : y > gauge * 0.72 ? 0.42 + 0.58 * (gauge - y) / (gauge * 0.28) : 1)) }
  const cut = (poly, y, s) => poly.flatMap((a, i) => { const b = poly[(i + 1) % poly.length], r = (a[1] - y) * s >= 0 ? [a] : []; if ((a[1] - y) * (b[1] - y) < 0) r.push([a[0] + (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]), y]); return r })
  const outline = head < length ? cut(full, head, -1) : full, n = outline.length
  for (const [y0, y1] of [[-1, gauge * 0.72], [gauge * 0.72, gauge], [gauge, 9]]) {
    const p = cut(cut(outline, y0, 1), y1, -1)
    for (let i = 1; i < p.length - 1; i++) for (const q of [p[0], p[i], p[i + 1]]) add([q[0], q[1], z(q[1]) + thickness], q[1])
  }
  const top = outline.map(([x, y]) => [x, y, z(y) + thickness]), low = outline.map(([x, y]) => [x, y, z(y)])
  for (let i = 0; i < n; i++) {
    const j = (i + 1) % n
    if (outline[i][1] > gauge * 1.3 && outline[j][1] > gauge * 1.3 && head === length) continue
    for (const [p, k] of [[low[i], 0.55], [low[j], 0.55], [top[j], 0.9], [low[i], 0.55], [top[j], 0.9], [top[i], 0.9]]) add(p, 0, k)
  }
  const g = soup(out)
  g.setAttribute('color', new Float32BufferAttribute(shade.flatMap(v => [v, v, v]), 3))
  return g
}
// Tip between a segment and a point, as on old hand-made tiles.
function beaverTail({ width = 0.18, length = 0.37, thickness = 0.018, tip = 0.075, point = 0.78, steps = 6, head } = {}) {
  const w = width / 2 - 0.0015, o = [[-w, length], [-w, tip]]
  for (let i = 1; i < steps; i++) {
    const x = -1 + 2 * i / steps, round = 1 - Math.sqrt(Math.max(0, 1 - x * x)), sharp = Math.abs(x)
    o.push([x * w, tip * (round * (1 - point) + sharp * point)])
  }
  o.push([w, tip], [w, length])
  return slab(o, thickness, thickness * 2, length, 0.205, head)
}
function diamond({ size = 0.4, thickness = 0.005, head } = {}) {
  const d = size * Math.SQRT1_2, c = 0.05
  return slab([[-d, d + c], [-d, d - c], [-c, 0], [c, 0], [d, d - c], [d, d + c], [c, 2 * d], [-c, 2 * d]], thickness, thickness * 2.2, 2 * d, d * 1.7, head)
}
const squareSlab = head => slab([[-0.198, 0.4], [-0.198, 0], [0.198, 0], [0.198, 0.4]], 0.005, 0.011, 0.4, 0.26, head)

// Tapered half pipe along +y, its wide mouth at y = 0, back towards +z.
function hollow({ length = 0.4, wide = 0.105, narrow = 0.085, thickness = 0.014, steps = 8 } = {}) {
  const out = [], ring = (r, y) => Array.from({ length: steps + 1 }, (_, i) => { const a = Math.PI * (1.04 - i / steps * 1.08); return [Math.cos(a) * r, y, Math.sin(a) * r * 0.86] })
  const a = ring(wide, 0), b = ring(narrow, length), c = ring(wide - thickness, 0)
  for (let i = 0; i < steps; i++) out.push(a[i], a[i + 1], b[i + 1], a[i], b[i + 1], b[i], c[i], c[i + 1], a[i + 1], c[i], a[i + 1], a[i])
  const g = soup(out)
  return g.setAttribute('color', new BufferAttribute(new Float32Array(g.attributes.position.count * 3).fill(1), 3))
}
const joined = (...parts) => {
  const g = new BufferGeometry()
  for (const k of ['position', 'normal', 'color']) g.setAttribute(k, new Float32BufferAttribute(parts.flatMap(p => [...p.attributes[k].array]), 3))
  return g
}
const DARK = 0.45
// Darkens a tile above its gauge, where the next course lies on it.
function shaded(g, gauge) {
  const p = g.attributes.position, c = g.attributes.color
  for (let i = 0; i < p.count; i++) if (p.getY(i) > gauge) c.setXYZ(i, DARK, DARK, DARK)
  return g
}
// One pan with the cover over its joint. Pans are flat with raised edges (`flat`) or hollow like the covers.
function panAndCover({ width, length, gauge, head = length, flat, low }) {
  const half = width / 2 - 0.004, lean = y => 0.03 * (1 - y / length), steps = low ? 4 : 8, w = y => half * (1 - 0.1 * y / length), out = []
  const section = flat
    ? low ? [[-1, 0.034], [-0.86, 0.014], [0.86, 0.014], [1, 0.034]] : [[-1, 0], [-1, 0.04], [-0.9, 0.04], [-0.86, 0.016], [0.86, 0.016], [0.9, 0.04], [1, 0.04], [1, 0]]
    : Array.from({ length: steps + 1 }, (_, i) => { const u = i / steps * 2 - 1; return [u, 0.062 * u * u + 0.008] })
  const P = ([u, z], y) => [u * w(y), y, z + lean(y)]
  for (let i = 0; i + 1 < section.length; i++) {
    const a = section[i], b = section[i + 1], [p, q, s, t] = [P(a, 0), P(b, 0), P(b, head), P(a, head)]
    out.push(p, q, s, p, s, t, [p[0], 0, p[2] - 0.018], [q[0], 0, q[2] - 0.018], q, [p[0], 0, p[2] - 0.018], q, p)
  }
  const pan = soup(out)
  pan.setAttribute('color', new Float32BufferAttribute(new Float32Array(pan.attributes.position.count * 3).fill(0.9), 3))
  const cover = hollow({ length: head, wide: width * 0.31, narrow: width * (0.31 - 0.07 * head / length), steps })
  cover.applyMatrix4(X(-0.03 / length * 1.1).setPosition(width / 2, 0.012, flat ? 0.034 : 0.044))
  return shaded(joined(pan, cover), gauge)
}

/** `width` is the spacing along a course, `gauge` the visible height of one, `length` the whole tile. `bond` is the shift of every other course. */
export const tileKinds = {
  beaver: { width: 0.18, gauge: 0.167, length: 0.37, zone: 'tile', palette: roofPalettes.clay, jitter: 0.012, make: (low, head) => beaverTail({ steps: low ? 2 : 6, head }) },
  diamond: { width: 0.53, gauge: 0.265, length: 0.8 * Math.SQRT1_2, zone: 'slate', palette: roofPalettes.slate, jitter: 0.004, make: (low, head) => diamond({ head }) },
  square: { width: 0.4, gauge: 0.25, length: 0.4, zone: 'slate', palette: roofPalettes.slate, jitter: 0.004, make: (low, head) => squareSlab(head) },
  // Mediterranean roofs in straight files: flat pans with raised edges, or hollow tiles above and below.
  roman: { width: 0.27, gauge: 0.34, length: 0.42, zone: 'tile', palette: roofPalettes.roman, jitter: 0.01, bond: 0, rise: 0.045, make: (low, head) => panAndCover({ width: 0.27, length: 0.42, gauge: 0.34, head, flat: true, low }) },
  hollow: { width: 0.22, gauge: 0.32, length: 0.42, zone: 'tile', palette: roofPalettes.roman, jitter: 0.014, bond: 0, rise: 0.045, make: (low, head) => panAndCover({ width: 0.22, length: 0.42, gauge: 0.32, head, flat: false, low }) }
}
// Heads are cut in steps, so that a roof needs few different tiles.
const STEP = 0.02
const inside = (poly, x, y) => poly.reduce((v, a, i) => { const b = poly[(i + 1) % poly.length]; return a[1] > y !== b[1] > y && x < a[0] + (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) ? !v : v }, false)
const kindOf = name => { if (!Object.hasOwn(tileKinds, name)) throw new RangeError('Unknown tile kind: ' + name); return tileKinds[name] }

/** Collects tiles as instances and the closed surface below them. */
export class TileRoof {
  constructor({ detail = 'full' } = {}) {
    this.low = detail === 'low'
    /** name -> { zone, geometry, matrices, colours } */
    this.instances = new Map()
    /** zone -> flat list of points, three per triangle */
    this.surfaces = new Map()
  }
  get tiles() { let n = 0; for (const p of this.instances.values()) n += p.matrices.length; return n }

  #lay(name, zone, make, matrix, colour) {
    let p = this.instances.get(name)
    if (!p) this.instances.set(name, p = { zone, geometry: make(), matrices: [], colours: [] })
    p.matrices.push(matrix); p.colours.push(colour)
  }
  #tile(kind, head, matrix, colour) {
    const K = tileKinds[kind], whole = head >= K.length, h = whole ? undefined : Math.max(2, Math.floor(head / STEP)) * STEP
    this.#lay(whole ? kind : `${kind}-${Math.round(h * 1000)}`, K.zone, () => K.make(this.low, h), matrix, colour)
  }
  #fill(zone, points) {
    if (!this.surfaces.has(zone)) this.surfaces.set(zone, [])
    const list = this.surfaces.get(zone)
    for (const p of points) list.push(p)
  }

  /**
   * Tiles a flat polygon of [x, y, z] corners in any order. Courses run level from its lowest corner. `size` scales the tile,
   * `cut` narrows the last tile of a course to the edge, as on hips and party walls, instead of letting it stand over.
   */
  plane(polygon, { kind = 'beaver', palette, seed = 1, bed = 'bed', sag = 0, skip, size = 1, cut = false } = {}) {
    if (!(size > 0) || !Number.isFinite(size)) throw new RangeError('Tile size must be positive')
    const K = kindOf(kind), P = polygon.map(p => V(...p)), n = V()
    if (P.length < 3 || P.some(p => ![p.x, p.y, p.z].every(Number.isFinite))) throw new RangeError('A roof plane needs at least three finite corners')
    for (let i = 0; i < P.length; i++) n.add(V().crossVectors(P[i], P[(i + 1) % P.length]))
    if (n.length() < 1e-9) throw new RangeError('A roof plane needs an area')
    n.normalize()
    if (n.y < 0) n.negate()
    if (n.y > 0.9999) throw new RangeError('A roof plane needs a slope')
    if (P.some(p => Math.abs(p.clone().sub(P[0]).dot(n)) > 0.02)) throw new RangeError('The corners of a roof plane must lie in one plane')
    const h = V(0, 1, 0).cross(n).normalize(), s = V().crossVectors(n, h), low = P.reduce((a, b) => b.dot(s) < a.dot(s) ? b : a)
    const flat = P.map(p => { const d = p.clone().sub(low); return [d.dot(h), d.dot(s)] }), top = Math.max(...flat.map(p => p[1])), r = stream(seed)
    const turn = new Matrix4().makeBasis(h, s, n), W = K.width * size, G = K.gauge * size, L = K.length * size, lap = 0.035 * size, reach = cut ? 0.5 : 0.2
    for (let row = 0; row * G < top; row++) {
      const y = row * G, level = Math.min(top - 0.01, y + G * 0.6), cuts = []
      flat.forEach((a, i) => { const b = flat[(i + 1) % flat.length]; if (a[1] > level !== b[1] > level) cuts.push(a[0] + (b[0] - a[0]) * (level - a[1]) / (b[1] - a[1])) })
      cuts.sort((a, b) => a - b)
      for (let c = 0; c + 1 < cuts.length; c += 2) {
        const shift = row % 2 * (K.bond ?? 0.5), from = Math.ceil(cuts[c] / W - shift - reach), to = Math.floor(cuts[c + 1] / W - shift + reach)
        for (let i = from; i <= to; i++) {
          let x = (i + shift) * W, wide = 1
          if (cut) {
            const a = Math.max(cuts[c], x - W / 2), b = Math.min(cuts[c + 1], x + W / 2)
            if (b - a < W * 0.12) continue
            x = (a + b) / 2; wide = (b - a) / W
          }
          if (skip?.(x, y)) continue
          const dip = sag ? sag * (Math.sin(x * 1.3 + seed) * Math.sin(y * 1.1 + seed * 2)) : 0
          const p = low.clone().addScaledVector(h, x + r.range(-1, 1) * 0.002).addScaledVector(s, y - lap + r.range(-0.5, 0.5) * K.jitter).addScaledVector(n, 0.004 + dip)
          const m = turn.clone().multiply(Z(r.range(-1, 1) * K.jitter)).multiply(X(-r() * K.jitter * 0.7)).setPosition(p)
          if (size !== 1 || wide !== 1) m.scale(V(size * wide, size, size))
          // Short heads at ridges and hips, or they would come out on the other side.
          let head = top - y + lap - (K.rise ?? 0) * size
          if (kind !== 'diamond' && [-0.5, 0.5].some(k => !inside(flat, x + k * W * wide, y - lap + L))) head = Math.min(head, G + 0.04 * size)
          this.#tile(kind, size === 1 ? head : head / size, m, tint(palette ?? K.palette, r))
        }
      }
    }
    if (bed) {
      const p = P.map(q => q.clone().addScaledVector(n, -0.012).toArray())
      for (const [a, b, c] of ShapeUtils.triangulateShape(flat.map(q => new Vector2(...q)), [])) this.#fill(bed, [p[a], p[b], p[c], p[c], p[b], p[a]])
    }
    return { normal: n, along: h, up: s }
  }

  /** Hollow tiles along a ridge or, from the bottom upwards, a hip. `up` points away from the roof. */
  ridge(from, to, { up = [0, 1, 0], seed = 3, gauge = 0.33, lift = 0, scale = 1, palette = roofPalettes.clay, mortar = 'mortar', tone = 0xb39a80 } = {}) {
    const a = V(...from), b = V(...to), y = b.clone().sub(a), l = y.length()
    if (!(l > 1e-6)) throw new RangeError('A ridge needs a length')
    y.divideScalar(l)
    const z = V(...up).addScaledVector(y, -V(...up).dot(y))
    if (z.length() < 1e-6) throw new RangeError('`up` must not run along the ridge')
    z.normalize()
    const x = V().crossVectors(y, z), m = new Matrix4().makeBasis(x, y, z), r = stream(seed), n = Math.max(1, Math.round(l / gauge))
    for (let i = 0; i < n; i++) {
      const p = a.clone().addScaledVector(y, i * l / n - 0.02).addScaledVector(z, lift + r.range(-0.004, 0.008))
      const t = m.clone().multiply(Z(r.range(-0.02, 0.02))).multiply(X(-0.045)).scale(V(scale, 1, scale)).setPosition(p)
      this.#lay('ridge', 'tile', hollow, t, tint(palette, r).lerp(new Color(tone), 0.5))
    }
    if (mortar) {
      const w = 0.105 * scale, e = [[-w, -0.03], [w, -0.03], [w * 0.8, 0.035], [-w * 0.8, 0.035]].map(([u, h]) => x.clone().multiplyScalar(u).addScaledVector(z, h + lift)), out = []
      const P = (q, i) => (q ? b : a).clone().add(e[i]).toArray()
      for (let i = 0; i < 4; i++) { const j = (i + 1) % 4; out.push(P(0, i), P(1, i), P(1, j), P(0, i), P(1, j), P(0, j)) }
      out.push(P(0, 0), P(0, 1), P(0, 2), P(0, 0), P(0, 2), P(0, 3), P(1, 0), P(1, 2), P(1, 1), P(1, 0), P(1, 3), P(1, 2))
      this.#fill(mortar, out)
    }
    return this
  }

  /**
   * Tiles round a vertical axis at `centre`. `profile` lists [radius, height] from the eave upwards and may swing like a
   * bell. `sides` gives flat facets, `ribs` lays small hollow tiles on the edges, `from` and `to` limit the angle.
   */
  turned(profile, { centre = [0, 0, 0], sides = 0, from = 0, to = Math.PI * 2, ribs = false, ribScale = 0.62, seed = 1, kind = 'beaver', palette, bed = 'bed' } = {}) {
    const K = kindOf(kind), r = stream(seed), span = to - from, facet = sides ? span / sides : 0, move = new Matrix4().makeTranslation(...centre), C = centre
    if (profile.length < 2 || !(span > 0)) throw new RangeError('A turned roof needs two profile points and an angle')
    const flat = a => { if (!sides) return 1; const f = ((a - from) / facet % 1 + 1) % 1; return Math.cos(facet / 2) / Math.cos((f - 0.5) * facet) }
    const lengths = [0]
    for (let i = 1; i < profile.length; i++) lengths.push(lengths[i - 1] + Math.hypot(profile[i][0] - profile[i - 1][0], profile[i][1] - profile[i - 1][1]))
    const total = lengths.at(-1), point = d => {
      let i = 1
      while (i < profile.length - 1 && lengths[i] < d) i++
      const t = (d - lengths[i - 1]) / (lengths[i] - lengths[i - 1]), a = profile[i - 1], b = profile[i]
      return { R: a[0] + (b[0] - a[0]) * t, y: a[1] + (b[1] - a[1]) * t, slope: Math.atan2(b[1] - a[1], a[0] - b[0]) }
    }
    const full = span > 6.28
    for (let row = 0; row * K.gauge < total - 0.05; row++) {
      const { R, y, slope } = point(Math.max(0, row * K.gauge - 0.03)), n = Math.max(3, Math.round((K.bond === 0 ? profile[0][0] : R) * span / K.width)), squeeze = R * span / n / K.width
      for (let i = 0; i < n; i++) {
        const a = from + (i + 0.5 + row % 2 * (K.bond ?? 0.5)) / n * span
        if (!full && a > to) continue
        const turn = sides ? from + (Math.floor((a - from) / facet) + 0.5) * facet : a, rr = R * flat(a)
        const m = Y(turn + Math.PI / 2).multiply(X(slope - Math.PI / 2 + r.range(-0.012, 0.008))).multiply(Z(r.range(-0.012, 0.012)))
          .scale(V(Math.min(1, squeeze), 1, 1)).setPosition(Math.cos(a) * rr, y + 0.004, -Math.sin(a) * rr)
        this.#tile(kind, total - row * K.gauge + 0.03, m.premultiply(move), tint(palette ?? K.palette, r))
      }
    }
    const n = sides || 32
    if (bed) for (let i = 0; i < n; i++) for (let j = 1; j < profile.length; j++) {
      const P = (k, p) => { const a = from + k / n * span, q = Math.max(0, p[0] - 0.02); return [C[0] + Math.cos(a) * q, C[1] + p[1] - 0.02, C[2] - Math.sin(a) * q] }
      const [a, b, c, d] = [P(i, profile[j - 1]), P(i + 1, profile[j - 1]), P(i + 1, profile[j]), P(i, profile[j])]
      this.#fill(bed, [a, b, c, a, c, d, c, b, a, d, c, a])
    }
    if (ribs) for (let i = 0; i <= n - (full ? 1 : 0); i++) for (let j = 1; j < profile.length; j++) {
      const a = from + i / n * span, c = Math.cos(a), s = Math.sin(a), [p, q] = [profile[j - 1], profile[j]]
      if (Math.hypot(q[0] - p[0], q[1] - p[1]) < 0.05) continue
      const sl = Math.atan2(q[1] - p[1], p[0] - q[0])
      this.ridge([C[0] + c * p[0], C[1] + p[1], C[2] - s * p[0]], [C[0] + c * q[0], C[1] + q[1], C[2] - s * q[0]], { up: [c * Math.sin(sl), Math.cos(sl), -s * Math.sin(sl)], seed: seed + i * 7 + j, scale: ribScale, gauge: 0.34, mortar: null, lift: 0.015, palette: palette ?? K.palette })
    }
    return this
  }

  /** Geometry of a closed surface, for hosts that merge meshes themselves. */
  surface(zone) {
    const g = soup(this.surfaces.get(zone) ?? [])
    return g.setAttribute('color', new BufferAttribute(new Float32Array(g.attributes.position.count * 3).fill(1), 3))
  }

  /** `materials` needs one entry per zone in use: tile, slate, bed, mortar. Use materials with `vertexColors`. */
  toGroup(materials, { name = 'tile-roof' } = {}) {
    const group = new Group(), need = zone => { if (!materials[zone]) throw new Error('Missing roof material: ' + zone); return materials[zone] }
    group.name = name
    for (const zone of this.surfaces.keys()) group.add(Object.assign(new Mesh(this.surface(zone), need(zone)), { name: zone }))
    for (const [key, p] of this.instances) {
      const mesh = new InstancedMesh(p.geometry, need(p.zone), p.matrices.length)
      p.matrices.forEach((m, i) => { mesh.setMatrixAt(i, m); mesh.setColorAt(i, p.colours[i]) })
      mesh.name = key; mesh.computeBoundingBox(); mesh.computeBoundingSphere()
      group.add(mesh)
    }
    group.traverse(m => { m.castShadow = m.receiveShadow = true })
    return group
  }
}
