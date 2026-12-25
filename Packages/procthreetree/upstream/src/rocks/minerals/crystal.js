// Crystal habits as sets of face normals and distances. Angles follow the real
// face angles of each mineral, so every facet meets its neighbours correctly.
// The c axis is +y and the half-width is 1. `l` is length over half-width.
const { sin, cos, PI, hypot, abs } = Math
const RAD = PI / 180

// A ring of faces. `up` is the angle between the face normal and the c axis.
const ring = (count, up, distance, tag, turn = 0) =>
  Array.from({ length: count }, (_, i) => {
    const a = (turn + (360 / count) * i) * RAD,
      s = sin(up * RAD)
    return [cos(a) * s, cos(up * RAD), sin(a) * s, distance, tag]
  })
const cap = (y, tag = 'top') => [0, 1, 0, y, tag]
const foot = (y, tag = 'top') => [0, -1, 0, y, tag]
const flip = (faces) => faces.map(([x, y, z, d, tag]) => [-x, -y, -z, d, tag])
const unit = (x, y, z, d, tag = 'side') => {
  const k = 1 / hypot(x, y, z)
  return [x * k, y * k, z * k, d, tag]
}
const signs = (list, distance, tag) => {
  const seen = new Map()
  for (const [x, y, z] of list)
    for (const [a, b, c] of [
      [x, y, z],
      [y, z, x],
      [z, x, y],
    ])
      for (let k = 0; k < 8; k++) {
        const v = [k & 1 ? -a : a, k & 2 ? -b : b, k & 4 ? -c : c].map((n) => n + 0)
        seen.set(v.join(), unit(...v, distance, tag))
      }
  return [...seen.values()]
}
// A pyramid whose faces meet at height `y`, uneven as in natural growth.
const point = (rng, count, up, y, turn = 0, wobble = 0.07) =>
  ring(count, up, y * cos(up * RAD), 'tip', turn).map((f) => {
    f[3] *= 1 - wobble * rng()
    return f
  })
const uneven = (rng, faces, amount) =>
  faces.map((f) => {
    f[3] *= 1 - amount * rng()
    return f
  })

const forms = {
  // Hexagonal prism under alternating large r and small z rhombohedra.
  quartz: (rng, l) => [
    ...uneven(rng, ring(6, 90, 1, 'side'), 0.22),
    ...ring(6, 51.8, l * cos(51.8 * RAD), 'tip').map((f, i) => {
      f[3] *= 1 - (i % 2 ? 0.02 : 0.13) - 0.07 * rng()
      return f
    }),
    foot(0, 'base'),
  ],
  herkimer: (rng, l) => [
    ...uneven(rng, ring(6, 90, 1, 'side'), 0.1),
    ...point(rng, 6, 51.8, l),
    ...flip(point(rng, 6, 51.8, l)),
  ],
  beryl: (rng, l) => [...uneven(rng, ring(6, 90, 1, 'side'), 0.12), cap(l), foot(0, 'base')],
  apatite: (rng, l) => [
    ...ring(6, 90, 1, 'side'),
    ...ring(6, 40, l * cos(40 * RAD) + 0.5 * sin(40 * RAD), 'tip'),
    cap(l),
    foot(0, 'base'),
  ],
  barrel: (rng, l) => [...ring(6, 90, 1, 'side'), ...ring(6, 60, 1.03 * sin(60 * RAD) + l * 0.44, 'tip'), cap(l), foot(0, 'base')],
  // Rounded triangular prism with a low three-sided pyramid.
  tourmaline: (rng, l) => [
    ...ring(3, 90, 0.86, 'side'),
    ...ring(3, 90, 1, 'side', 60),
    ...ring(6, 90, 0.96, 'side', 30),
    ...point(rng, 3, 27, l, 0, 0.02),
    foot(0, 'base'),
  ],
  // Steep double pyramid of corundum with small flat ends.
  sapphire: (rng, l) => [
    ...ring(6, 80, 1, 'side'),
    ...ring(6, 100, 1, 'side'),
    ...ring(6, 61, sin(61 * RAD) * 0.62 + l * 0.36, 'tip', 30),
    cap(l),
    foot(l),
  ],
  ruby: (rng, l) => [...uneven(rng, ring(6, 90, 1, 'side'), 0.1), ...ring(3, 57.6, 0.8 + l * 0.42, 'tip'), cap(l), foot(l), ...flip(ring(3, 57.6, 0.8 + l * 0.42, 'tip'))],
  cube: (rng) => uneven(rng, signs([[1, 0, 0]], 1, 'cube'), 0.16),
  octahedron: (rng) => uneven(rng, signs([[1, 1, 1]], 0.72, 'cube'), 0.09),
  cuboctahedron: (rng) => [...uneven(rng, signs([[1, 0, 0]], 1, 'cube'), 0.1), ...signs([[1, 1, 1]], 1.18, 'tip')],
  dodecahedron: (rng) => uneven(rng, signs([[1, 1, 0]], 0.92, 'cube'), 0.06),
  trapezohedron: (rng) => uneven(rng, signs([[2, 1, 1]], 0.94, 'cube'), 0.04),
  pyritohedron: (rng) => uneven(rng, signs([[2, 1, 0]], 0.92, 'cube').filter((_, i) => i < 12), 0.05),
  tetrahedron: (rng) => [
    ...uneven(rng, [[1, 1, 1], [-1, -1, 1], [-1, 1, -1], [1, -1, -1]].map((v) => unit(...v, 0.55, 'cube')), 0.14),
    ...[[-1, -1, -1], [1, 1, -1], [1, -1, 1], [-1, 1, 1]].map((v) => unit(...v, 1, 'tip')),
  ],
  // Cleavage rhombohedron of calcite, and the flatter and steeper relatives.
  rhomb: (rng) => {
    const top = uneven(rng, ring(3, 44.6, 0.8, 'cube'), 0.1)
    return [...top, ...flip(uneven(rng, ring(3, 44.6, 0.8, 'cube'), 0.1))]
  },
  // Twelve-sided dogtooth spar.
  scalenohedron: (rng, l) => {
    const up = 90 - Math.atan(1 / l) / RAD * 0.92
    const faces = []
    for (let i = 0; i < 3; i++)
      for (const s of [-22, 22]) {
        faces.push(...ring(1, up, 1 * sin(up * RAD), 'side', 120 * i + s))
        faces.push(...ring(1, 180 - up, 1 * sin(up * RAD), 'side', 120 * i + 60 + s))
      }
    return uneven(rng, faces, 0.06)
  },
  // Rhombic prisms and domes of the orthorhombic minerals.
  topaz: (rng, l) => [
    ...[62, 118, 242, 298].flatMap((a) => ring(1, 90, 0.86, 'side', a + 90)),
    ...[43, 137, 223, 317].flatMap((a) => ring(1, 90, 0.9, 'side', a + 90)),
    ...[62, 118, 242, 298].flatMap((a) => ring(1, 46, l * cos(46 * RAD) + 0.24, 'tip', a + 90)),
    unit(0, 1, 0.95, l * 0.72 + 0.12, 'tip'),
    unit(0, 1, -0.95, l * 0.72 + 0.12, 'tip'),
    cap(l),
    foot(0, 'base'),
  ],
  peridot: (rng, l) => [
    unit(0, 0, 1, 0.56), unit(0, 0, -1, 0.56), unit(1, 0, 0, 1), unit(-1, 0, 0, 1),
    ...[25, 155, 205, 335].flatMap((a) => ring(1, 90, 0.98, 'side', a)),
    unit(1, 0.86, 0, l * 0.65 + 0.24, 'tip'), unit(-1, 0.86, 0, l * 0.65 + 0.24, 'tip'),
    unit(0, 1, 0.6, l * 0.86 + 0.05, 'tip'), unit(0, 1, -0.6, l * 0.86 + 0.05, 'tip'),
    unit(1, -0.86, 0, l * 0.5 + 0.2, 'tip'), unit(-1, -0.86, 0, l * 0.5 + 0.2, 'tip'), foot(l * 0.8),
  ],
  // Thick plates: barite, celestine and the gypsum roses.
  tabular: (rng, l) => [
    unit(0, 0, 1, 0.2 * (0.8 + 0.4 * rng()), 'cube'), unit(0, 0, -1, 0.2, 'cube'),
    ...[39, 141, 219, 321].map((a) => [cos(a * RAD), sin(a * RAD), 0, 1 * (1 - 0.16 * rng()), 'tip']),
    [0, 1, 0, l * 0.9, 'tip'], [0, -1, 0, l * 0.9, 'tip'],
    unit(0, 1, 1.3, 0.86, 'tip'), unit(0, 1, -1.3, 0.86, 'tip'),
  ],
  celestine: (rng, l) => [
    unit(0, 0, 1, 0.66), unit(0, 0, -1, 0.66),
    unit(1, 0, 0.78, 0.94), unit(-1, 0, 0.78, 0.94), unit(1, 0, -0.78, 0.94), unit(-1, 0, -0.78, 0.94),
    unit(1, 0.78, 0, l * 0.62 + 0.18, 'tip'), unit(-1, 0.78, 0, l * 0.62 + 0.18, 'tip'),
    unit(0, 1, 0.8, l * 0.78 + 0.14, 'tip'), unit(0, 1, -0.8, l * 0.78 + 0.14, 'tip'), foot(0, 'base'),
  ],
  // Thin lenses of a desert rose.
  petal: (rng) => [
    unit(0, 0, 1, 0.1, 'cube'), unit(0, 0, -1, 0.1, 'cube'),
    ...Array.from({ length: 9 }, (_, i) => [cos(i * 40 * RAD), sin(i * 40 * RAD), 0, 0.9 + 0.1 * rng(), 'tip']),
    ...Array.from({ length: 9 }, (_, i) => unit(cos(i * 40 * RAD) * 0.34, sin(i * 40 * RAD) * 0.34, i % 2 ? 1 : -1, 0.3, 'cube')),
  ],
  squareplate: (rng, l) => [
    unit(0, 0, 1, l, 'cube'), unit(0, 0, -1, l, 'cube'),
    ...[0, 90, 180, 270].flatMap((a) => [
      [cos(a * RAD), sin(a * RAD), 0, 1 - 0.09 * rng(), 'tip'],
      unit(cos(a * RAD), sin(a * RAD), 1.1, 0.66 + l * 0.66, 'tip'),
      unit(cos(a * RAD), sin(a * RAD), -1.1, 0.66 + l * 0.66, 'tip'),
    ]),
    ...[45, 135, 225, 315].map((a) => [cos(a * RAD), sin(a * RAD), 0, 1.27, 'tip']),
  ],
  hexplate: (rng, l) => [
    unit(0, 0, 1, l, 'cube'), unit(0, 0, -1, l, 'cube'),
    ...Array.from({ length: 6 }, (_, i) => [cos((i * 60 + 30) * RAD), sin((i * 60 + 30) * RAD), 0, 1 - 0.14 * rng(), 'tip']),
  ],
  // Long flat laths: kyanite, stilbite and gypsum.
  blade: (rng, l) => [
    unit(0, 0, 1, 0.24), unit(0, 0, -1, 0.24), unit(1, 0, 0.3, 0.94), unit(-1, 0, 0.3, 0.94),
    unit(1, 0, -0.3, 0.94), unit(-1, 0, -0.3, 0.94), unit(0.3 * (rng() - 0.5), 1, 0.12, l, 'tip'), foot(0, 'base'),
  ],
  gypsum: (rng, l) => [
    unit(0, 0, 1, 0.42), unit(0, 0, -1, 0.42),
    unit(1, 0, 0.72, 0.84), unit(-1, 0, 0.72, 0.84), unit(1, 0, -0.72, 0.84), unit(-1, 0, -0.72, 0.84),
    unit(0.72, 1, 0.3, l * 0.8, 'tip'), unit(0.72, 1, -0.3, l * 0.8, 'tip'), unit(-1, 1, 0, l * 0.71 + 0.3, 'tip'), foot(0, 'base'),
  ],
  stibnite: (rng, l) => [
    ...[35, 145, 215, 325].flatMap((a) => ring(1, 90, 0.86, 'side', a)),
    unit(0, 0, 1, 0.72), unit(0, 0, -1, 0.72),
    ...[35, 145, 215, 325].flatMap((a) => ring(1, 62, l * cos(62 * RAD) + 0.12, 'tip', a)), foot(0, 'base'),
  ],
  epidote: (rng, l) => [
    unit(0, 0, 1, 0.5), unit(0, 0, -1, 0.5), unit(1, 0, 0.7, 0.8), unit(-1, 0, -0.7, 0.8), unit(1, 0, -1.6, 0.76), unit(-1, 0, 1.6, 0.76),
    unit(0.6, 1, 0.5, l * 0.78, 'tip'), unit(-0.5, 1, -0.6, l * 0.78, 'tip'), foot(0, 'base'),
  ],
  // Tetragonal prism under a pyramid: rutile, cassiterite and apophyllite.
  tetragonal: (rng, l) => [
    ...uneven(rng, ring(4, 90, 1, 'side'), 0.1), ...ring(4, 90, 1.24, 'side', 45),
    ...point(rng, 4, 43, l, 45), foot(0, 'base'),
  ],
  apophyllite: (rng, l) => [
    ...uneven(rng, ring(4, 90, 1, 'side'), 0.1), ...point(rng, 4, 60, l, 45, 0.05), cap(l * 0.93), foot(0, 'base'),
  ],
  dioptase: (rng, l) => [
    ...ring(6, 90, 1, 'side'), ...uneven(rng, ring(3, 50.6, l * cos(50.6 * RAD), 'tip', 30), 0.06), foot(0, 'base'),
  ],
  staurolite: (rng, l) => [
    ...[25, 155, 205, 335].flatMap((a) => ring(1, 90, 0.92, 'side', a + 90)), unit(1, 0, 0, 0.92), unit(-1, 0, 0, 0.92), cap(l), foot(l),
  ],
  feldspar: (rng, l) => [
    unit(0, 0, 1, 0.72), unit(0, 0, -1, 0.72),
    unit(1, 0, 0.6, 0.9), unit(-1, 0, 0.6, 0.9), unit(1, 0, -0.6, 0.9), unit(-1, 0, -0.6, 0.9),
    unit(0.44, 1, 0, l * 0.88, 'tip'), unit(-1, 0.98, 0, l * 0.66 + 0.24, 'tip'), unit(-0.44, -1, 0, l * 0.7, 'tip'),
  ],
  // Steep double pyramid of native sulphur, blunted at both ends.
  sulfur: (rng) => {
    const f = [], up = 71
    for (const a of [39, 141, 219, 321]) f.push(...ring(1, up, 0.86, 'cube', a), ...ring(1, 180 - up, 0.86, 'cube', a))
    for (const a of [39, 141, 219, 321]) f.push(...ring(1, 45, 1.05, 'tip', a))
    return [...uneven(rng, f, 0.1), cap(1.3), foot(1.4)]
  },
  azurite: (rng, l) => [
    unit(0, 0, 1, 0.45), unit(0, 0, -1, 0.45), unit(1, 0, 0.8, 0.84), unit(-1, 0, 0.8, 0.84), unit(1, 0, -0.8, 0.84), unit(-1, 0, -0.8, 0.84),
    unit(0.6, 1, 0.6, l * 0.72, 'tip'), unit(-0.7, 1, 0.5, l * 0.72, 'tip'), unit(0, 1, -0.8, l * 0.74, 'tip'), foot(l * 0.5),
  ],
  needle: (rng, l) => [...ring(3, 90, 0.8, 'side', 60 * rng()), ...point(rng, 3, 60, l), foot(0, 'base')],
  needle4: (rng, l) => [...ring(4, 90, 0.8, 'side', 90 * rng()), unit(0.3 * (rng() - 0.5), 0.96, 0.3 * (rng() - 0.5), l, 'tip'), foot(0, 'base')],
}
export const habits = Object.freeze(Object.keys(forms))

function clip(poly, [x, y, z, d]) {
  const out = []
  for (let i = 0; i < poly.length; i++) {
    const a = poly[i],
      b = poly[(i + 1) % poly.length]
    const p = a[0] * x + a[1] * y + a[2] * z - d,
      q = b[0] * x + b[1] * y + b[2] * z - d
    if (p <= 0) out.push(a)
    if ((p < 0 && q > 0) || (p > 0 && q < 0)) {
      const t = p / (p - q)
      out.push([a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), a[2] + t * (b[2] - a[2])])
    }
  }
  return out
}
// Intersect the half-spaces. Returns closed, outward-facing convex polygons.
export function polyhedron(planes) {
  const faces = []
  for (const plane of planes) {
    const [x, y, z, d, tag] = plane
    const flat = abs(y) > 0.9
    // Two tangents, the second as close to the c axis as the face allows.
    let ax = flat ? 0 : -x * y,
      ay = flat ? -y * z : 1 - y * y,
      az = flat ? 1 - z * z : -z * y
    if (flat) ax = -x * z
    const k = 1 / hypot(ax, ay, az)
    ax *= k
    ay *= k
    az *= k
    const bx = ay * z - az * y,
      by = az * x - ax * z,
      bz = ax * y - ay * x
    const R = 60
    let poly = [
      [-R, -R],
      [R, -R],
      [R, R],
      [-R, R],
    ].map(([u, v]) => [d * x + u * bx + v * ax, d * y + u * by + v * ay, d * z + u * bz + v * az])
    for (const other of planes) {
      if (other === plane) continue
      poly = clip(poly, other)
      if (poly.length < 3) break
    }
    if (poly.length < 3) continue
    // Drop the slivers left where many faces share a corner.
    const points = poly.filter((p, i) => {
      const q = poly[(i + 1) % poly.length]
      return hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) > 1e-4
    })
    if (points.length < 3) continue
    faces.push({ normal: [x, y, z], u: [bx, by, bz], v: [ax, ay, az], points, tag })
  }
  return faces
}

export function crystal(form, rng, length = 1, broken = false) {
  const planes = forms[form](rng, length)
  if (broken) {
    const a = rng() * 2 * PI
    planes.push(unit(cos(a) * 0.4, 1, sin(a) * 0.4, length * (0.5 + 0.3 * rng()), 'break'))
  }
  return polyhedron(planes)
}
