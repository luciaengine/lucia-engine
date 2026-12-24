import * as T from 'three'
import { createMaps } from '../maps.js'
import { ThreeJSTreeGen } from '../tree.js'
import { woodParts } from '../wood-parts.js'

// A worker-safe volume cutout. Rasterize each face on its strongest axis,
// distributing it over three depth slices. No camera-facing shader or WebGL
// context required; the result can use ordinary instancing and shadow passes.
const size = 512,
  tile = 170,
  span = tile - 6
const axes = [
  [1, 2, 0],
  [2, 0, 1],
  [0, 1, 2],
]

function project(mesh, min, extent, pixels, depth) {
  const { position, uv, color } = mesh.geometry.attributes
  const indices = mesh.geometry.index.array
  const { data, width } = mesh.material.map.image
  const leaf = mesh.name === 'leaf'
  const point = new Float32Array(position.array.length)
  for (let i = 0; i < point.length; i++) point[i] = (position.array[i] - min[i % 3]) / extent[i % 3]
  const a = new T.Vector3(),
    b = a.clone(),
    c = a.clone()
  for (let i = 0; i < indices.length; i += 3) {
    const j = indices[i],
      k = indices[i + 1],
      l = indices[i + 2]
    a.fromBufferAttribute(position, j)
    b.fromBufferAttribute(position, k).sub(a)
    c.fromBufferAttribute(position, l).sub(a)
    b.cross(c)
    const nx = Math.abs(b.x),
      ny = Math.abs(b.y),
      nz = Math.abs(b.z)
    const axis = nx > ny && nx > nz ? 0 : ny > nz ? 1 : 2
    const [u, v, w] = axes[axis]
    const x = point[3 * j + u] * span,
      y = point[3 * j + v] * span
    const x1 = point[3 * k + u] * span,
      y1 = point[3 * k + v] * span
    const x2 = point[3 * l + u] * span,
      y2 = point[3 * l + v] * span
    const det = (x1 - x) * (y2 - y) - (x2 - x) * (y1 - y)
    if (!det) continue
    const right = Math.max(x, x1, x2),
      top = Math.max(y, y1, y2)
    for (let py = Math.ceil(Math.min(y, y1, y2)); py <= top; py++) {
      for (let px = Math.ceil(Math.min(x, x1, x2)); px <= right; px++) {
        const s = ((px - x) * (y2 - y) - (py - y) * (x2 - x)) / det
        const t = ((py - y) * (x1 - x) - (px - x) * (y1 - y)) / det
        const r = 1 - s - t
        if (s < 0 || t < 0 || r < 0) continue
        const z = r * point[3 * j + w] + s * point[3 * k + w] + t * point[3 * l + w]
        const layer = Math.min(2, Math.floor(z * 3))
        const p = (axis * tile + 3 + py) * size + layer * tile + 3 + px
        if (z < depth[p]) continue
        const tx = r * uv.getX(j) + s * uv.getX(k) + t * uv.getX(l)
        const ty = r * uv.getY(j) + s * uv.getY(k) + t * uv.getY(l)
        const source =
          4 *
          (Math.floor((ty - Math.floor(ty)) * width) * width + Math.floor((tx - Math.floor(tx)) * width))
        if (leaf && data[source + 3] < 110) continue
        depth[p] = z
        for (let h = 0; h < 3; h++) {
          const tint =
            r * color.array[3 * j + h] + s * color.array[3 * k + h] + t * color.array[3 * l + h]
          pixels[4 * p + h] = Math.min(255, data[source + h] * Math.pow(Math.max(0, tint), 1 / 2.2))
        }
        pixels[4 * p + 3] = 255
      }
    }
  }
}

function planes(min, extent) {
  const positions = [],
    normals = [],
    uv = [],
    indices = []
  for (const [u, v, w] of axes)
    for (let layer = 0; layer < 3; layer++) {
      const base = positions.length / 3
      for (const [x, y] of [
        [0, 0],
        [1, 0],
        [1, 1],
        [0, 1],
      ]) {
        const p = [...min]
        p[u] += extent[u] * x
        p[v] += extent[v] * y
        p[w] += (extent[w] * (layer + 0.5)) / 3
        positions.push(...p)
        normals.push(0, 1, 0)
        uv.push((layer * tile + 3.5 + x * span) / size, (w * tile + 3.5 + y * span) / size)
      }
      indices.push(base, base + 1, base + 2, base, base + 2, base + 3)
    }
  const g = new T.BufferGeometry()
  g.setAttribute('position', new T.Float32BufferAttribute(positions, 3))
  g.setAttribute('normal', new T.Float32BufferAttribute(normals, 3))
  g.setAttribute('color', new T.Float32BufferAttribute(new Float32Array(positions.length).fill(1), 3))
  g.setAttribute('uv', new T.Float32BufferAttribute(uv, 2))
  g.setIndex(indices)
  return g
}

export function slicedModel(input) {
  // Painted from the whole plant. The atlas of branch cards is shaded for normals
  // of its own, which the slices do without.
  const recipe = { ...input, branchCards: 'off' }
  const source = new ThreeJSTreeGen({ ...recipe, detail: 'closeup' })
  try {
    const min = source.bounds.min.toArray()
    const extent = source.bounds
      .getSize(new T.Vector3())
      .toArray()
      .map((n) => n || 1e-6)
    const albedo = new Uint8Array(size * size * 4),
      depth = new Float32Array(size * size)
    for (const mesh of woodParts(source)) project(mesh, min, extent, albedo, depth)
    const normal = new Uint8Array(albedo.length),
      orm = new Uint8Array(albedo.length)
    for (let i = 0; i < normal.length; i += 4) {
      normal[i] = normal[i + 1] = 128
      normal[i + 2] = normal[i + 3] = orm[i] = orm[i + 3] = 255
      orm[i + 1] = 200
    }
    const wood = new T.BufferGeometry()
    for (const name of ['position', 'normal', 'color', 'joint', 'uv'])
      wood.setAttribute(name, new T.Float32BufferAttribute([], name === 'uv' ? 2 : 3))
    wood.setIndex([])
    return new ThreeJSTreeGen(recipe, {
      geometry: { wood, foliage: planes(min, extent), leaves: 9 },
      leaf: createMaps({ albedo, normal, orm }, size, 'leaf'),
      bark: createMaps(
        { albedo: new Uint8Array(4), normal: new Uint8Array(4), orm: new Uint8Array(4) },
        1,
        'bark',
      ),
    })
  } finally {
    source.dispose()
  }
}
