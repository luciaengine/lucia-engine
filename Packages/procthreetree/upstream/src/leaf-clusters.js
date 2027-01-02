import * as T from 'three'
import { foliageMips, linear, srgb } from './foliage-mips.js'
import { isOrgan, isPlacedCard } from './leaf-transforms.js'

// Lower levels keep a share of the leaves and enlarge them, which turns small leaves
// into paddles. Clusters keep the size instead: groups of leaves from this very tree
// are drawn into the right half of the leaf texture, and one card shows a whole group.
const row = 11
const hash = (i, k) =>
  (Math.imul(Math.imul(i + 1, 0x9e3779b1) ^ Math.imul(k + 7, 0x85ebca6b), 0xc2b2ae35) >>> 8) / 2 ** 24
// Leaves on one card of each picture, by area.
const loads = [3, 7, 15, 34]
const rim = 2
const samples = 4

// Palms, tufts, petals and whole plants keep their own reduction. Needle sprays and
// branch cards already show many leaves each. Narrow leaves, as on willows, would be
// thinner than a pixel in a picture of a whole group.
export function canCluster(tree) {
  const g = tree.children[1]?.geometry,
    d = g?.userData
  const p = tree.recipe
  return Boolean(
    g?.leafFrames &&
    tree.stats.leaves >= 60 &&
    !p.asset &&
    !p.planes &&
    !d.coniferShoots &&
    !d.branchCards &&
    !d.pairedLeaflets &&
    !d.rosettes &&
    !d.frondStrip &&
    !d.keepBlades &&
    (d.bladeCols ?? 2) === 2 &&
    g.leafFrames.length / row >= tree.stats.leaves &&
    slender(g) < 4.5,
  )
}

const shapes = new WeakMap()
function slender({ leafFrames: f }) {
  if (shapes.has(f)) return shapes.get(f)
  let w = 1e-9,
    l = 0
  for (let i = 0; i < f.length; i += row) {
    w += f[i + 8]
    l += f[i + 9]
  }
  shapes.set(f, l / w)
  return l / w
}

// A few flowers among the leaves stay flowers. A tree in full bloom groups them as well.
const apart = new WeakMap()
export function flowersApart(g) {
  if (apart.has(g)) return apart.get(g)
  const total = g.leafFrames.length / row
  let flowers = 0
  for (let i = 0; i < total; i++) if (isOrgan(g.leafFrames, i)) flowers++
  const result = flowers > 0 && flowers < total * 0.45
  apart.set(g, result)
  return result
}

function measure(g, albedo) {
  const total = g.leafFrames.length / row
  const stride = g.userData.bladeStride ?? g.attributes.position.count / total
  const faces = (stride / 3 - 1) * 4 * 3
  const { data, width: n, height: m } = albedo.image
  const cover = [0, 0, 0, 0]
  for (let y = 0, i = 3; y < m; y++)
    for (let x = 0; x < n; x++, i += 4)
      if (data[i] > 109) cover[+(x >= n / 2) + 2 * +(y >= m / 2)] += 4 / (n * m)
  const { position: p, uv, color, normal } = g.attributes,
    index = g.index.array
  const leaves = new Float32Array(total * 10)
  const a = new T.Vector3(),
    b = new T.Vector3(),
    c = new T.Vector3()
  for (let i = 0; i < total; i++) {
    const first = i * stride
    let u = 0,
      v = 0,
      area = 0
    const o = i * 10
    for (let k = first; k < first + stride; k++) {
      u += uv.getX(k) / stride
      v += uv.getY(k) / stride
      for (let q = 0; q < 3; q++) {
        leaves[o + q] += p.array[k * 3 + q] / stride
        leaves[o + 3 + q] += color.array[k * 3 + q] / stride
        leaves[o + 6 + q] += normal.array[k * 3 + q] / stride
      }
    }
    for (let j = i * faces; j < (i + 1) * faces; j += 3) {
      a.fromBufferAttribute(p, index[j])
      b.fromBufferAttribute(p, index[j + 1]).sub(a)
      c.fromBufferAttribute(p, index[j + 2]).sub(a)
      area += b.cross(c).length() / 2
    }
    // A leaf fills part of its card, and its tile tells how much.
    leaves[o + 9] = area * Math.max(0.02, cover[+(u >= 0.5) + 2 * +(v >= 0.5)])
  }
  return { leaves, total, stride, faces }
}

// The plane that a group of leaves mostly lies in, and the way they grow.
const q = new T.Quaternion(),
  axis = new T.Vector3()
function facing(frames, leaves, ids) {
  const up = new T.Vector3(),
    out = new T.Vector3(),
    flat = new T.Vector3()
  let sum = 0
  for (const i of ids) {
    const o = i * 10
    out.x += leaves[o + 6]
    out.y += leaves[o + 7]
    out.z += leaves[o + 8]
  }
  if (out.lengthSq() < 1e-6) out.set(0, 1, 0)
  out.normalize()
  for (const i of ids) {
    q.fromArray(frames, i * row + 4)
    const w = leaves[i * 10 + 9]
    sum += w
    up.addScaledVector(axis.set(0, 1, 0).applyQuaternion(q), w)
    axis.set(0, 0, 1).applyQuaternion(q)
    flat.addScaledVector(axis, axis.dot(out) < 0 ? -w : w)
  }
  if (flat.lengthSq() < 1e-12) flat.copy(out)
  flat.normalize()
  // 1 when all leaves grow the same way, as on a hanging strand.
  const order = up.length() / (sum || 1)
  up.addScaledVector(flat, -up.dot(flat))
  if (up.lengthSq() < 1e-10) up.set(0, 1, 0).addScaledVector(flat, -flat.y)
  if (up.lengthSq() < 1e-10) up.set(1, 0, 0)
  up.normalize()
  return { flat, up, side: new T.Vector3().crossVectors(up, flat), out, order }
}

function sampler(maps) {
  return Object.fromEntries(
    Object.entries(maps).map(([name, map]) => [
      name,
      { ...map.image, levels: map.mipmaps?.length ? map.mipmaps : [map.image] },
    ]),
  )
}

const e1 = new T.Vector3(),
  e2 = new T.Vector3()
function tilt(p, [a, b, c], view) {
  e1.fromBufferAttribute(p, b).sub(e2.fromBufferAttribute(p, a))
  e2.fromBufferAttribute(p, c).addScaledVector(e2.clone().fromBufferAttribute(p, a), -1)
  e1.cross(e2).normalize()
  const s = e1.dot(view.flat) < 0 ? -0.6 : 0.6
  return [e1.dot(view.side) * s, e1.dot(view.up) * s]
}

// Darken a leaf where others lie just above it.
function shade({ n, depth, albedo }, length) {
  const reach = Math.max(2, Math.round(n / 40))
  const high = depth.slice(),
    next = new Float32Array(n * n)
  // The highest surface within reach, in two passes.
  for (const step of [1, n]) {
    for (let y = 0; y < n; y++)
      for (let x = 0; x < n; x++) {
        const i = y * n + x,
          t = step === 1 ? x : y
        let top = -Infinity
        for (let k = -Math.min(reach, t); k <= Math.min(reach, n - 1 - t); k++)
          top = Math.max(top, high[i + k * step])
        next[i] = top
      }
    high.set(next)
  }
  let before = 0,
    after = 0
  for (let i = 0; i < n * n; i++) {
    if (depth[i] === -Infinity) continue
    const dark = 1 - 0.62 * Math.min(1, Math.max(0, (high[i] - depth[i]) / (length * 0.5) - 0.06))
    for (let k = 0; k < 3; k++) {
      before += albedo[i * 3 + k]
      after += albedo[i * 3 + k] *= dark
    }
  }
  // The card as a whole stays as bright as its leaves.
  const gain = before / (after || 1)
  for (let i = 0; i < albedo.length; i++) albedo[i] *= gain
}

// Draw triangles into a square, nearest first, at four times the final size.
function raster(out, mesh, maps, view, from, to, tint, light = 1) {
  const { position: p, uv, color } = mesh.attributes,
    index = mesh.index.array
  const n = out.n,
    point = new T.Vector3()
  const level = maps.albedo.levels[Math.min(maps.albedo.levels.length - 1, view.mip)]
  for (let j = from; j < to; j += 3) {
    const x = [],
      y = [],
      z = [],
      v = [index[j], index[j + 1], index[j + 2]]
    for (const i of v) {
      point.fromBufferAttribute(p, i).sub(view.centre)
      x.push(((point.dot(view.side) - view.box[0]) / (view.box[2] - view.box[0])) * n)
      y.push(((point.dot(view.up) - view.box[1]) / (view.box[3] - view.box[1])) * n)
      z.push(point.dot(view.flat))
    }
    const det = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0])
    if (Math.abs(det) < 1e-9) continue
    const us = v.map((i) => uv.getX(i)),
      vs = v.map((i) => uv.getY(i))
    // Where the texture's right and up point on the picture, to turn its normals along.
    const ux = us[1] - us[0],
      uy = us[2] - us[0],
      vx = vs[1] - vs[0],
      vy = vs[2] - vs[0]
    const d = ux * vy - uy * vx
    const turn = [1, 0, 0, 1]
    // Every leaf keeps some of its own slope, or the group would shade like one leaf.
    const lie = tilt(p, v, view)
    if (Math.abs(d) > 1e-12) {
      const ex = [x[1] - x[0], x[2] - x[0]],
        ey = [y[1] - y[0], y[2] - y[0]]
      const t = [(ex[0] * vy - ex[1] * vx) / d, (ey[0] * vy - ey[1] * vx) / d]
      const s = [(ex[1] * ux - ex[0] * uy) / d, (ey[1] * ux - ey[0] * uy) / d]
      const tl = Math.hypot(...t) || 1,
        sl = Math.hypot(...s) || 1
      turn[0] = t[0] / tl
      turn[1] = t[1] / tl
      turn[2] = s[0] / sl
      turn[3] = s[1] / sl
    }
    const y1 = Math.min(n, Math.ceil(Math.max(...y))),
      x1 = Math.min(n, Math.ceil(Math.max(...x)))
    for (let py = Math.max(0, Math.floor(Math.min(...y))); py < y1; py++)
      for (let px = Math.max(0, Math.floor(Math.min(...x))); px < x1; px++) {
        const dx = px + 0.5 - x[0],
          dy = py + 0.5 - y[0]
        const b = (dx * (y[2] - y[0]) - dy * (x[2] - x[0])) / det,
          c = (dy * (x[1] - x[0]) - dx * (y[1] - y[0])) / det,
          a = 1 - b - c
        if (a < -1e-6 || b < -1e-6 || c < -1e-6) continue
        const at = py * n + px,
          depth = a * z[0] + b * z[1] + c * z[2]
        if (depth <= out.depth[at]) continue
        const tu = a * us[0] + b * us[1] + c * us[2],
          tv = a * vs[0] + b * vs[1] + c * vs[2]
        const texel = (image) =>
          4 *
          (Math.min(image.height - 1, Math.floor((tv - Math.floor(tv)) * image.height)) * image.width +
            Math.min(image.width - 1, Math.floor((tu - Math.floor(tu)) * image.width)))
        const s = texel(level)
        if (tint && level.data[s + 3] < 110) continue
        out.depth[at] = depth
        for (let k = 0; k < 3; k++)
          out.albedo[at * 3 + k] =
            light *
            linear[level.data[s + k]] *
            (a * color.array[v[0] * 3 + k] +
              b * color.array[v[1] * 3 + k] +
              c * color.array[v[2] * 3 + k])
        const r = texel(maps.normal),
          nx = maps.normal.data[r] / 127.5 - 1,
          ny = maps.normal.data[r + 1] / 127.5 - 1
        out.normal[at * 3] = nx * turn[0] + ny * turn[2] + lie[0]
        out.normal[at * 3 + 1] = nx * turn[1] + ny * turn[3] + lie[1]
        out.normal[at * 3 + 2] = maps.normal.data[r + 2] / 127.5 - 1
        const e = texel(maps.orm)
        for (let k = 0; k < 3; k++) out.orm[at * 3 + k] = maps.orm.data[e + k]
      }
  }
}

// Which triangles of the wood are twigs fine enough to lie between leaves.
function twigs(wood, thick) {
  const p = wood.attributes.position
  const wide = (a, b) => Math.hypot(p.getX(a) - p.getX(b), p.getY(a) - p.getY(b), p.getZ(a) - p.getZ(b))
  const found = []
  let start = 0
  for (let i = 0; i < (wood.lodGrids?.length ?? 0); i += 3) {
    const size = (wood.lodGrids[i] + 1) * (wood.lodGrids[i + 1] + 1)
    if (wood.lodGrids[i + 2] < 16 && wide(start, start + (wood.lodGrids[i + 1] >> 1)) < thick)
      found.push([start, start + size])
    start += size
  }
  const fine = new Uint8Array(wood.attributes.position.count)
  for (const [a, b] of found) fine.fill(1, a, b)
  return fine
}

function grouped(g, total) {
  const ids = [],
    flowers = flowersApart(g)
  for (let i = 0; i < total; i++)
    if (!isPlacedCard(g.leafFrames, i) && !(flowers && isOrgan(g.leafFrames, i))) ids.push(i)
  return ids
}

function picture(tree, info, fine, load, side) {
  const g = tree.children[1].geometry,
    wood = tree.children[0].geometry
  const { leaves, faces } = info
  const pool = grouped(g, info.total),
    total = pool.length
  // A card covers less than its leaves would, because they overlap and turn away.
  const wanted = Math.min(total, Math.max(4, Math.round(load * 1.9)))
  // Try a few places and take one where the leaves sit close, but not the densest knot.
  const places = []
  for (let k = 0; k < 8; k++) {
    const id = pool[Math.floor(hash(k, load) * total)],
      o = id * 10
    const near = []
    for (const i of pool)
      near.push([
        (leaves[i * 10] - leaves[o]) ** 2 +
          (leaves[i * 10 + 1] - leaves[o + 1]) ** 2 +
          (leaves[i * 10 + 2] - leaves[o + 2]) ** 2,
        i,
      ])
    near.sort((a, b) => a[0] - b[0])
    places.push({ reach: near[wanted - 1][0], ids: near.slice(0, wanted).map((x) => x[1]) })
  }
  places.sort((a, b) => a.reach - b.reach)
  const { ids, reach } = places[Math.floor(places.length * 0.3)]
  const view = facing(g.leafFrames, leaves, ids)
  view.centre = new T.Vector3()
  const mean = [0, 0, 0]
  let weight = 0
  for (const i of ids) {
    const o = i * 10
    weight += leaves[o + 9]
    view.centre.x += leaves[o] / ids.length
    view.centre.y += leaves[o + 1] / ids.length
    view.centre.z += leaves[o + 2] / ids.length
    for (let k = 0; k < 3; k++) mean[k] += leaves[o + 3 + k] * leaves[o + 9]
  }
  for (let k = 0; k < 3; k++) mean[k] = Math.max(0.004, mean[k] / weight)
  const box = [Infinity, Infinity, -Infinity, -Infinity],
    point = new T.Vector3()
  for (const i of ids)
    for (let j = i * faces; j < (i + 1) * faces; j++) {
      point.fromBufferAttribute(g.attributes.position, g.index.array[j]).sub(view.centre)
      const u = point.dot(view.side),
        v = point.dot(view.up)
      box[0] = Math.min(box[0], u)
      box[1] = Math.min(box[1], v)
      box[2] = Math.max(box[2], u)
      box[3] = Math.max(box[3], v)
    }
  const border = rim / (side - 2 * rim)
  const w = Math.max(1e-5, box[2] - box[0]),
    h = Math.max(1e-5, box[3] - box[1])
  view.box = [box[0] - border * w, box[1] - border * h, box[2] + border * w, box[3] + border * h]
  const n = side * samples
  const out = {
    n,
    depth: new Float32Array(n * n).fill(-Infinity),
    albedo: new Float32Array(n * n * 3),
    normal: new Float32Array(n * n * 3),
    orm: new Float32Array(n * n * 3),
  }
  const maps = sampler(tree.maps.leaf)
  // Texels of a leaf's tile for one pixel of the picture.
  const width = ids.reduce((sum, i) => sum + g.leafFrames[i * row + 9], 0) / ids.length
  view.mip = Math.max(0, Math.round(Math.log2(maps.albedo.width / 2 / Math.max(1, (width / h) * n))))
  for (const i of ids)
    raster(out, g, maps, view, i * faces, (i + 1) * faces, true, 0.72 + 0.56 * hash(i, 9))
  if (tree.maps.bark) {
    const bark = sampler(tree.maps.bark),
      { position: p } = wood.attributes,
      index = wood.index.array
    const far = reach * 0.8
    for (let j = 0; j < index.length; j += 3) {
      if (!fine[index[j]] || point.fromBufferAttribute(p, index[j]).sub(view.centre).lengthSq() > far)
        continue
      raster(out, wood, bark, { ...view, mip: 2 }, j, j + 3, false)
    }
  }
  shade(out, width)
  return { ...finish(out, side, mean), view, mean, size: [w * (1 + 2 * border), h * (1 + 2 * border)] }
}

// Average the samples of each texel and carry the colour of the edge outwards.
function finish({ n, depth, albedo, normal, orm }, side, mean) {
  const colour = new Float32Array(side * side * 10)
  let covered = 0,
    cx = 0,
    cy = 0
  for (let y = 0; y < side; y++)
    for (let x = 0; x < side; x++) {
      const o = (y * side + x) * 10
      let hit = 0
      for (let s = 0; s < samples * samples; s++) {
        const i = (y * samples + Math.floor(s / samples)) * n + x * samples + (s % samples)
        if (depth[i] === -Infinity) continue
        hit++
        for (let k = 0; k < 3; k++) {
          colour[o + k] += albedo[i * 3 + k]
          colour[o + 3 + k] += normal[i * 3 + k]
          colour[o + 6 + k] += orm[i * 3 + k]
        }
      }
      if (hit) for (let k = 0; k < 9; k++) colour[o + k] /= hit
      hit /= samples * samples
      colour[o + 9] = hit
      covered += hit
      cx += hit * (x + 0.5)
      cy += hit * (y + 0.5)
    }
  const images = [0, 1, 2].map(() => new Uint8Array(side * side * 4))
  const average = new Float64Array(9)
  for (let i = 0; i < colour.length; i += 10)
    for (let k = 0; k < 9; k++) average[k] += (colour[i + k] * colour[i + 9]) / covered
  // Nearest covered texel, in two sweeps.
  const near = new Int32Array(side * side).fill(-1)
  const gap = (i, j) =>
    j < 0
      ? Infinity
      : ((i % side) - (j % side)) ** 2 + (Math.floor(i / side) - Math.floor(j / side)) ** 2
  const look = (i, j, ok) => {
    if (ok && gap(i, near[j]) < gap(i, near[i])) near[i] = near[j]
  }
  for (let i = 0; i < near.length; i++) {
    if (colour[i * 10 + 9]) near[i] = i
    look(i, i - 1, i % side)
    look(i, i - side, i >= side)
    look(i, i - side + 1, i >= side && (i + 1) % side)
  }
  for (let i = near.length - 1; i >= 0; i--) {
    look(i, i + 1, (i + 1) % side)
    look(i, i + side, i + side < near.length)
    look(i, i + side - 1, i + side < near.length && i % side)
  }
  for (let i = 0; i < near.length; i++) {
    const edge = gap(i, near[i]) < 64
    const from = (k) => (edge ? colour[near[i] * 10 + k] : average[k])
    const len = Math.hypot(from(3), from(4), from(5)) || 1
    for (let k = 0; k < 3; k++) {
      images[0][i * 4 + k] = srgb[Math.min(4096, Math.round((4096 * from(k)) / mean[k]))]
      images[1][i * 4 + k] = Math.round(127.5 * (from(3 + k) / len + 1))
      images[2][i * 4 + k] = Math.round(from(6 + k))
    }
    images[0][i * 4 + 3] = Math.round(255 * colour[i * 10 + 9])
    images[1][i * 4 + 3] = images[2][i * 4 + 3] = 255
  }
  const share = covered / (side * side)
  return { images, share, middle: [cx / covered / side, cy / covered / side] }
}

function beside(left, right, n, m = n) {
  const out = new Uint8Array(n * m * 8)
  for (let y = 0; y < m; y++) {
    out.set(left.subarray(y * n * 4, (y + 1) * n * 4), y * n * 8)
    out.set(right.subarray(y * n * 4, (y + 1) * n * 4), y * n * 8 + n * 4)
  }
  return out
}

function atlas(maps, pictures, n) {
  const side = n / 2
  const result = {}
  for (const [channel, name] of ['albedo', 'normal', 'orm'].entries()) {
    const source = maps[name]
    const right = new Uint8Array(n * n * 4)
    for (const [i, { images }] of pictures.entries())
      for (let y = 0; y < side; y++)
        right.set(
          images[channel].subarray(y * side * 4, (y + 1) * side * 4),
          (((i >> 1) * side + y) * n + (i & 1) * side) * 4,
        )
    const map = new T.DataTexture(beside(source.image.data, right, n), 2 * n, n)
    for (const key of ['name', 'colorSpace', 'magFilter', 'minFilter', 'generateMipmaps', 'anisotropy'])
      map[key] = source[key]
    if (name === 'albedo') {
      const own =
        source.mipmaps?.length > 1
          ? source.mipmaps.slice(1).map((m) => m.data)
          : foliageMips(source.image.data, n)
      const extra = foliageMips(right, n)
      map.generateMipmaps = false
      map.mipmaps = [map.image]
      for (const [i, data] of own.entries())
        map.mipmaps.push({
          data: beside(data, extra[i], n >> (i + 1)),
          width: (2 * n) >> (i + 1),
          height: n >> (i + 1),
        })
      const last = map.mipmaps.at(-1).data
      map.mipmaps.push({ data: last.slice(0, 4), width: 1, height: 1 })
    }
    map.needsUpdate = true
    result[name] = map
  }
  // A glow or any other extra map has its average behind the pictures.
  for (const [name, source] of Object.entries(maps)) {
    if (result[name] || !source?.image?.data || source.image.width !== n) continue
    const { data } = source.image,
      sum = [0, 0, 0, 0]
    for (let i = 0; i < data.length; i++) sum[i & 3] += data[i] / (n * n)
    const right = new Uint8Array(n * n * 4)
    for (let i = 0; i < right.length; i++) right[i] = sum[i & 3]
    const map = (result[name] = new T.DataTexture(beside(data, right, n), 2 * n, n))
    map.name = source.name
    map.colorSpace = source.colorSpace
    map.needsUpdate = true
  }
  return { ...maps, ...result }
}

// The leaf shader tells tiles apart by their UV. Show it those of the source texture.
// Pictures count as ordinary leaves.
function widened(material, maps) {
  const copy = material.clone()
  copy.map = maps.albedo
  if (material.normalMap) copy.normalMap = maps.normal
  for (const key of ['roughnessMap', 'metalnessMap', 'aoMap']) if (material[key]) copy[key] = maps.orm
  copy.onBeforeCompile = (shader, renderer) => {
    material.onBeforeCompile(shader, renderer)
    const fixed = shader.fragmentShader.replace(/\bvMapUv\.([xy])\b/g, 'leafTile().$1')
    if (fixed !== shader.fragmentShader)
      shader.fragmentShader = fixed.replace(
        'void main() {',
        'vec2 leafTile() { return vMapUv.x > .5 ? vec2(.25) : vec2(vMapUv.x * 2., vMapUv.y); }\nvoid main() {',
      )
  }
  copy.customProgramCacheKey = () => material.customProgramCacheKey() + 'clusters'
  return copy
}

const made = new WeakMap()
/** The same tree with pictures of its own leaves beside them in the leaf texture.
 * Levels made from it show groups of leaves at their real size. Trees whose foliage
 * is not made of separate leaves come back unchanged. */
export function withLeafClusters(tree) {
  if (tree.leafClusters || !canCluster(tree)) return tree
  const mesh = tree.children[1],
    g = mesh.geometry
  const key = tree.maps.leaf.albedo,
    old = made.get(key)
  if (old?.geometry === g) return old.tree
  old?.tree.disposeClusters()
  const n = tree.maps.leaf.albedo.image.width
  const info = measure(g, tree.maps.leaf.albedo)
  let length = 0
  for (let i = 0; i < info.total; i++) length += g.leafFrames[i * row + 9] / info.total
  const fine = twigs(tree.children[0].geometry, length * 0.16)
  const pictures = loads.map((load) => picture(tree, info, fine, load, n / 2))
  const maps = { ...tree.maps, leaf: atlas(tree.maps.leaf, pictures, n) }
  const fresh = new T.BufferGeometry()
  const plain = new Set([...Object.keys(fresh), '_listeners'])
  for (const name of Object.keys(g)) if (!plain.has(name)) fresh[name] = g[name]
  for (const [name, a] of Object.entries(g.attributes)) fresh.setAttribute(name, a)
  const uv = g.attributes.uv.clone()
  for (let i = 0; i < uv.count; i++) uv.setX(i, uv.getX(i) / 2)
  fresh.setAttribute('uv', uv)
  fresh.setIndex(g.index)
  fresh.userData = g.userData
  const leaf = mesh.clone(false)
  leaf.geometry = fresh
  leaf.material = widened(mesh.material, maps.leaf)
  for (const pass of ['customDepthMaterial', 'customDistanceMaterial'])
    if (mesh[pass]) leaf[pass] = widened(mesh[pass], maps.leaf)
  leaf.onBeforeRender = mesh.onBeforeRender
  leaf.onAfterRender = mesh.onAfterRender
  const clusters = {
    info,
    pictures: pictures.map(({ size, share, middle }) => ({ size, share, middle })),
  }
  const disposeClusters = () => {
    g.removeEventListener('dispose', disposeClusters)
    key.removeEventListener('dispose', disposeClusters)
    for (const [name, map] of Object.entries(maps.leaf)) if (map !== tree.maps.leaf[name]) map.dispose()
    leaf.material.dispose()
    leaf.customDepthMaterial?.dispose()
    leaf.customDistanceMaterial?.dispose()
    fresh.dispose()
    made.delete(key)
  }
  const result = Object.create(tree, {
    children: { value: [tree.children[0], leaf] },
    maps: { value: maps },
    leafClusters: { value: clusters },
    disposeClusters: { value: disposeClusters },
  })
  g.addEventListener('dispose', disposeClusters)
  key.addEventListener('dispose', disposeClusters)
  made.set(key, { tree: result, geometry: g })
  return result
}

// Split the leaves into groups of neighbours with about the same leaf area.
function split(leaves, ids, parts, out) {
  if (parts <= 1 || ids.length <= 1) {
    if (ids.length) out.push(ids)
    return
  }
  const low = [Infinity, Infinity, Infinity],
    high = [-Infinity, -Infinity, -Infinity]
  for (const i of ids)
    for (let k = 0; k < 3; k++) {
      low[k] = Math.min(low[k], leaves[i * 10 + k])
      high[k] = Math.max(high[k], leaves[i * 10 + k])
    }
  let axis = 0
  for (let k = 1; k < 3; k++) if (high[k] - low[k] > high[axis] - low[axis]) axis = k
  ids.sort((a, b) => leaves[a * 10 + axis] - leaves[b * 10 + axis] || a - b)
  const left = parts >> 1
  const cut = Math.min(ids.length - 1, Math.max(1, Math.round((ids.length * left) / parts)))
  split(leaves, ids.slice(0, cut), left, out)
  split(leaves, ids.slice(cut), parts - left, out)
}

/** Vertices of `count` cards, four each, that stand for every leaf of the source. */
export function clusterCards(source, { info, pictures }, count) {
  const { leaves, total, stride } = info
  const groups = []
  split(leaves, grouped(source, total), count, groups)
  const arrays = {}
  for (const [key, a] of Object.entries(source.attributes))
    arrays[key] = new a.array.constructor(count * 4 * a.itemSize)
  const at = new T.Vector3(),
    corner = new T.Vector3(),
    n = new T.Vector3()
  for (let c = 0; c < count; c++) {
    // Rounding can leave a card without leaves of its own. It doubles another one.
    const members = groups[c % groups.length],
      twin = c >= groups.length
    let area = 0
    const middle = new T.Vector3(),
      tint = [0, 0, 0]
    for (const i of members) {
      const o = i * 10,
        w = leaves[o + 9]
      area += w
      middle.x += leaves[o] * w
      middle.y += leaves[o + 1] * w
      middle.z += leaves[o + 2] * w
      for (let k = 0; k < 3; k++) tint[k] += leaves[o + 3 + k] * w
    }
    middle.divideScalar(area)
    let choice = 0,
      size = 1,
      miss = Infinity
    for (const [i, { size: s, share }] of pictures.entries()) {
      const scale = Math.sqrt(area / (s[0] * s[1] * share))
      if (Math.abs(Math.log(scale)) < miss) {
        miss = Math.abs(Math.log(scale))
        choice = i
        size = Math.min(1.9, scale)
      }
    }
    const { flat, up, side, out, order } = facing(source.leafFrames, leaves, members)
    // Turn every card a little, so one picture does not show up in rows.
    // Leaves that all grow one way keep it.
    const free = Math.min(1, Math.max(0.12, (0.93 - order) * 3)),
      roll = ((hash(c, 1) - 0.5) * 1.7 + (twin ? 1.5 : 0)) * free,
      lean = (hash(c, 2) - 0.5) * 2.2 * free,
      bank = (hash(c, 5) - 0.5) * 2
    up.applyAxisAngle(flat, roll)
    side.applyAxisAngle(flat, roll)
    flat.applyAxisAngle(side, lean)
    up.applyAxisAngle(side, lean)
    flat.applyAxisAngle(up, bank)
    side.applyAxisAngle(up, bank)
    const mirror = hash(c, 3) < 0.5
    const { size: s, middle: m } = pictures[choice]
    let closest = members[0],
      least = Infinity
    for (const i of members) {
      const o = i * 10
      const d =
        (leaves[o] - middle.x) ** 2 + (leaves[o + 1] - middle.y) ** 2 + (leaves[o + 2] - middle.z) ** 2
      if (d < least) [least, closest] = [d, i]
    }
    const anchor = closest * stride + 1
    for (let v = 0; v < 4; v++) {
      const x = v & 1,
        y = v >> 1,
        id = c * 4 + v
      for (const [key, a] of Object.entries(source.attributes))
        for (let k = 0; k < a.itemSize; k++)
          arrays[key][id * a.itemSize + k] = a.array[anchor * a.itemSize + k]
      corner
        .set(0, 0, 0)
        .addScaledVector(side, (x - (mirror ? 1 - m[0] : m[0])) * s[0] * size)
        .addScaledVector(up, (y - m[1]) * s[1] * size)
      at.copy(middle)
        .add(corner)
        .toArray(arrays.position, id * 3)
      n.copy(out)
        .addScaledVector(corner.normalize(), 0.3)
        .normalize()
        .toArray(arrays.normal, id * 3)
      const px = mirror ? 1 - x : x
      arrays.uv[id * 2] = 0.5 + ((choice & 1) + px) / 4
      arrays.uv[id * 2 + 1] = ((choice >> 1) + y) / 2
      for (let k = 0; k < 3; k++) arrays.color[id * 3 + k] = tint[k] / area
      if (arrays.wind) {
        // The whole card follows its twig, and its far end a little more.
        arrays.wind[id * 4] = y ? 120 : 50
        arrays.wind[id * 4 + 1] = Math.floor(hash(c, 4) * 256)
      }
    }
  }
  return arrays
}
