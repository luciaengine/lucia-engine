import { mergeGeometries } from 'three/addons/utils/BufferGeometryUtils.js'
import { random } from '../rules.js'
import { formations } from './catalog.js'
import { BufferAttribute, BufferGeometry, Vector3 } from 'three'
import { inset, project, stoneField, clamp } from './field.js'
import { chart, wall, span, drip, ceiling, beds } from './formations.js'

export function rockGeometry(p) {
  if (formations.includes(p.species)) return formation(p)
  return fragment(p, p.detail === 'closeup' ? 96 : 44)
}
// A smaller collision surface evaluated from the same seeded stone field.
export function supportRock(p) {
  return fragment(p, 16)
}
function fragment(p, n, { place, crisp, crop } = {}) {
  const count = 6 * (n + 1) ** 2
  const pos = new Float32Array(count * 3),
    color = new Float32Array(count * 3),
    uv = new Float32Array(count * 2)
  const index = new Uint16Array(36 * n * n)
  const { sample } = place ? {} : stoneField(p)
  const direction = new Vector3(),
    s = {},
    edges = new Map()
  let vertex = 0,
    offset = 0
  for (let face = 0; face < 6; face++) {
    for (let row = 0; row <= n; row++)
      for (let col = 0; col <= n; col++) {
        const u = (2 * col - n) / n,
          v = (2 * row - n) / n
        project(face, u, v, direction)
        if (!place) sample(direction, s)
        const id = vertex++
        if (!col || !row || col === n || row === n) {
          const key = direction
            .toArray()
            .map((c) => Math.round(c * 1e6))
            .join()
          if (!edges.has(key)) edges.set(key, [])
          edges.get(key).push(id)
        }
        let shade
        if (place) {
          shade = place(chart(face, u, v, direction), s)
          direction.toArray(pos, id * 3)
        } else {
          direction.multiplyScalar(s.radius).toArray(pos, id * 3)
          shade =
            1 - 0.18 * s.cut - 0.08 * s.lip - 0.21 * s.pit - 0.28 * clamp(-direction.y * 1.42 - 0.43)
        }
        color.fill(shade, id * 3, id * 3 + 3)
        // A small part of a formation can borrow a window of a larger face, so the
        // painted stone keeps its scale instead of squeezing the whole pattern in.
        const [tile, x, y] = crop ? crop(face, u, v) : [face, u, v]
        uv[id * 2] = ((tile % 3) + 0.5 + x * (0.5 - inset)) / 3
        uv[id * 2 + 1] = (Math.floor(tile / 3) + 0.5 + y * (0.5 - inset)) / 2
        if (row && col) {
          const a = id - n - 2
          index[offset++] = a
          index[offset++] = a + 1
          index[offset++] = id
          index[offset++] = a
          index[offset++] = id
          index[offset++] = id - 1
        }
      }
  }
  const wood = new BufferGeometry()
  wood.setAttribute('position', new BufferAttribute(pos, 3))
  wood.setAttribute('color', new BufferAttribute(color, 3))
  wood.setAttribute('uv', new BufferAttribute(uv, 2))
  wood.setIndex(new BufferAttribute(index, 1))
  if (!place) {
    wood.computeBoundingBox()
    const size = wood.boundingBox.getSize(new Vector3()),
      center = wood.boundingBox.getCenter(new Vector3())
    wood.translate(-center.x, -wood.boundingBox.min.y, -center.z)
    wood.scale((p.height * p.width) / size.x, p.height / size.y, (p.height * p.depth) / size.z)
  }
  wood.computeVertexNormals()
  // Split UVs only. Average the normals of two or three incident faces.
  const normals = wood.attributes.normal,
    total = new Vector3()
  // Broken rubble keeps a hard edge between its faces.
  for (const ids of crisp ? [] : edges.values()) {
    total.set(0, 0, 0)
    for (const id of ids) total.add(direction.fromBufferAttribute(normals, id))
    total.normalize()
    for (const id of ids) normals.setXYZ(id, total.x, total.y, total.z)
  }
  wood.lodGrids = Uint16Array.from(Array(6).fill([n, n, 2]).flat())
  return wood
}

// Keep each closed six-chart surface, including the UV twins around its
// edges, so all existing stone maps and LOD sampling remain usable.
function formation(p) {
  const rng = random(p.seed + 211)
  const [cliff, arch, stalagmites, stalactites, scree] = formations.map((name) => p.species === name)
  const fine = p.detail === 'closeup' ? 2 : 1
  const pieces = [],
    seed = (p.seed % 311) * 0.37
  const { sin, cos, sqrt, max, PI } = Math
  const at = new Vector3()
  if (cliff) {
    pieces.push(
      fragment(p, 34 * fine, {
        place(c) {
          const { gap } = wall(c, seed, at)
          c.copy(at)
          return (0.9 + 0.12 * (beds(at.y, seed) - 0.5)) * (1 - 0.5 * gap)
        },
      }),
    )
  } else if (arch) {
    pieces.push(
      fragment(p, 36 * fine, {
        place(c) {
          span(c, seed, at)
          c.copy(at)
          return 0.94 + 0.12 * (beds(at.y * 1.05, seed) - 0.5)
        },
      }),
    )
  }
  if (cliff || scree || arch) {
    // Angular blocks with skewed corners. Each one is sunk until it touches its bed.
    const count = cliff ? 14 : arch ? 22 : 150
    const mound = (d) => 0.24 * max(0, 1 - d) ** 1.25
    if (scree)
      pieces.push(
        fragment(p, 9 * fine, {
          place(c) {
            const r = Math.max(Math.abs(c.x), Math.abs(c.z)),
              a = Math.atan2(c.z, c.x)
            const d = r * (1 + 0.08 * sin(3 * a + seed) + 0.05 * sin(7 * a))
            c.set(cos(a) * d * 0.98, c.y > 0 ? mound(d) * 0.94 * (c.y > 0.999 ? 1 : (c.y + 1) / 2) : 0, sin(a) * d * 0.98)
            return 0.55
          },
        }),
      )
    for (let i = 0; i < count; i++) {
      const dist = scree ? sqrt((i + 0.5) / count) : 0,
        angle = i * 2.399963
      const grade = rng()
      const scale = cliff || arch ? 0.035 + (arch ? 0.075 : 0.06) * grade ** 2 : (0.05 + 0.115 * grade ** 2.2) * (0.75 + 0.5 * dist)
      let x = cliff ? (rng() * 2 - 1) * 1.05 : cos(angle) * dist * 0.98,
        z = cliff ? 0.42 + 0.16 * rng() : sin(angle) * dist * 0.98
      if (arch) {
        // Fallen blocks gather around both feet.
        x = (i % 2 ? 1 : -1) * (0.86 + 0.47 * cos(angle))
        z = 0.5 * sin(angle)
      }
      const spin = rng() * PI * 2,
        lean = (rng() - 0.5) * 0.9,
        roll = (rng() - 0.5) * 0.9,
        tall = 0.26 + 0.5 * rng(),
        deep = 0.6 + 0.4 * rng()
      const corners = Array.from({ length: 8 }, (_, k) => {
        const jag = () => 1 - 0.55 * rng() ** 1.5
        return new Vector3(
          (k & 1 ? 1 : -1) * scale * jag(),
          (k & 2 ? 1 : -1) * scale * tall * jag(),
          (k & 4 ? 1 : -1) * scale * deep * jag(),
        )
          .applyAxisAngle(axisX, lean)
          .applyAxisAngle(axisZ, roll)
          .applyAxisAngle(axisY, spin)
      })
      const lift = (scree ? mound(dist) : 0) - Math.min(...corners.map((c) => c.y)) - 0.18 * scale,
        tone = 0.78 + 0.36 * rng(),
        bump = rng() * 9
      pieces.push(
        fragment(p, 3 * fine, {
          crisp: true,
          crop: scree ? null : (face, u, v) => [face % 2 ? 5 : 4, 0.5 * sin(5 * i) + 0.16 * u, 0.2 * cos(3 * i) + 0.2 * v],
          place(c) {
            at.set(0, 0, 0)
            corners.forEach((corner, k) =>
              at.addScaledVector(
                corner,
                ((1 + (k & 1 ? c.x : -c.x)) * (1 + (k & 2 ? c.y : -c.y)) * (1 + (k & 4 ? c.z : -c.z))) / 8,
              ),
            )
            const swell = 1 + 0.07 * sin(4 * c.x + bump) + 0.06 * sin(5 * c.z + 3 * c.y - bump)
            c.set(x + at.x * swell, max(0, at.y * swell + lift), z + at.z * swell)
            return tone
          },
        }),
      )
    }
  }
  if (stalagmites || stalactites) {
    const count = stalactites ? 10 : 9
    for (let i = 0; i < count; i++) {
      const dist = sqrt(i / count) * (0.88 + 0.24 * rng()),
        angle = i * 2.399963 + 0.4 * rng(),
        tall = i ? 0.24 + 0.5 * rng() ** 1.4 : 1,
        girth = (0.17 + 0.06 * rng()) * (0.45 + 0.55 * tall),
        phase = rng() * 9
      pieces.push(
        fragment(p, (stalactites ? 11 : 13) * fine, {
          place(c) {
            drip(c, phase, at, stalactites)
            const tone = 0.8 + 0.22 * at.y
            c.set(
              cos(angle) * dist * 0.47 + at.x * girth + 0.02 * sin(5 * at.y + phase) * tall,
              at.y * tall * (stalactites ? -1 : 1),
              sin(angle) * dist * 0.4 + at.z * girth,
            )
            return tone
          },
        }),
      )
    }
    // One shared floor of flowstone, or the ceiling that carries every column.
    pieces.push(
      fragment(p, 12 * fine, {
        // The foot of every column is hidden, so its chart holds the stone of the slab.
        crop: (face, u, v) => [3, u, face === 2 || face === 3 ? v : 0.86 + 0.12 * v],
        place(c) {
          const top = c.y
          ceiling(c, seed, at)
          c.set(at.x * 0.6, stalactites ? (top > 0 ? 0.05 : 0.01) + at.y * 0.06 * (1.2 - 0.5 * Math.hypot(c.x, c.z)) : (top > 0 ? 0.02 : 0) + max(0, at.y) * 0.045, at.z * 0.55)
          return 0.86
        },
      }),
    )
  }
  const mesh = mergeGeometries(pieces)
  mesh.lodGrids = Uint16Array.from(pieces.flatMap((g) => [...g.lodGrids]))
  for (const g of pieces) g.dispose()
  mesh.computeBoundingBox()
  const size = mesh.boundingBox.getSize(new Vector3()),
    center = mesh.boundingBox.getCenter(new Vector3())
  mesh.translate(-center.x, -mesh.boundingBox.min.y, -center.z)
  mesh.scale((p.height * p.width) / size.x, p.height / size.y, (p.height * p.depth) / size.z)
  return mesh
}
const axisX = new Vector3(1, 0, 0),
  axisY = new Vector3(0, 1, 0),
  axisZ = new Vector3(0, 0, 1)
