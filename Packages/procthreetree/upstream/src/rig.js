import * as T from 'three'
import { createMeshLOD, lodSource, planTreeLODs } from './lod.js'
import { isRigid } from './nature/catalog.js'
import { proceduralModel } from './leaf-transforms.js'
import { woodParts } from './wood-parts.js'

// A path uses the original growth grid, after leaning, snowfall or toppling.
// Skip the repeated seam vertex and the extra rings that blend a collar.
function branches(wood) {
  const { lodGrids: grids, rigLinks: links } = wood
  if (!links) throw Error('Build the skeleton from the original model before reducing detail.')
  const position = wood.attributes.position
  const paths = [],
    candidates = []
  let start = 0
  for (let i = 0; i < grids.length; i += 3) {
    const id = i / 3,
      rows = grids[i],
      sides = grids[i + 1],
      extra = links[i + 2]
    const path = {
      start,
      rows,
      sides,
      extra,
      count: 0,
      parent: id ? paths[links[i]] : null,
      t: links[i + 1],
      pinned: links[i] < 0,
    }
    paths.push(path)
    start += (rows + 1) * (sides + 1)
    // Open bark strips inherit the weights of their attachment ring.
    if (path.pinned || grids[i + 2] === 4) continue
    const ring = (row) => {
      const first = path.start + (extra + row) * (sides + 1)
      const point = new T.Vector3(),
        v = new T.Vector3()
      for (let s = 0; s < sides; s++) point.add(v.fromBufferAttribute(position, first + s))
      return point.divideScalar(sides)
    }
    path.sample = (t) => {
      const f = t * (rows - extra)
      const i = Math.floor(f)
      return f === i ? ring(i) : ring(i).lerp(ring(i + 1), f - i)
    }
    if (!id) continue
    const length = path.sample(0).distanceTo(path.sample(1))
    // Give the largest scaffolds priority. A child can never outrank its parent.
    path.score = Math.min(path.parent?.score ?? Infinity, length / (1 + 0.32 * (grids[i + 2] - 1)))
    if (path.score < 1e-6) continue
    for (const ratio of [1, 0.46, 0.22]) candidates.push({ path, score: path.score * ratio })
  }
  candidates.sort((a, b) => b.score - a.score)
  return { paths, candidates }
}

const fixed = [[0, 1]]
// Influence transitions happen along the parent path, not by distance to
// unrelated joints. At a fork the collar starts with its parent's weights.
function influences(path, t) {
  if (!path.count) return path.inherited
  const start = path.parent ? 0 : 0.06
  const x = ((t - start) * path.count) / (1 - start)
  if (x <= 0) return path.inherited
  if (x < 0.42) {
    const w = x / 0.42
    const blend = [...path.inherited.map(([id, f]) => [id, f * (1 - w)]), [path.first, w]]
    if (blend.length <= 4) return blend
    // Nested collars can cross several short limbs. Retain four influences.
    const top = blend.sort((a, b) => b[1] - a[1]).slice(0, 4)
    const total = top.reduce((sum, [, value]) => sum + value, 0)
    return top.map(([id, value]) => [id, value / total])
  }
  const s = Math.min(path.count - 1, x - 0.42),
    i = Math.floor(s),
    a = path.first + i
  return s === i
    ? [[a, 1]]
    : [
        [a, 1 - (s - i)],
        [a + 1, s - i],
      ]
}

function layout(tree, maxBones) {
  const woody = !tree.recipe.asset && !tree.recipe.planes
  const box = tree.bounds,
    center = box.getCenter(new T.Vector3())
  const { paths, candidates } = woody
    ? branches(tree.children[0].geometry)
    : {
        paths: [
          {
            sample: (t) => new T.Vector3(center.x, T.MathUtils.lerp(box.min.y, box.max.y, t), center.z),
          },
        ],
        candidates: [],
      }
  const stem = paths[0]
  const bush = woody && stem.sample(0).distanceTo(stem.sample(1)) < (box.max.y - box.min.y) * 0.07
  stem.count = bush ? 1 : Math.min(woody ? 6 : 5, maxBones - 1)
  const spare = maxBones - 1 - stem.count
  for (const { path } of candidates.slice(0, spare)) path.count++
  const joints = [{ name: 'Root', parent: -1, pivot: new T.Vector3(), tip: stem.sample(0), flex: 0 }]
  for (const path of paths) {
    const { parent, count } = path
    path.inherited = parent ? influences(parent, path.t) : fixed
    if (!count) continue
    path.first = joints.length
    let anchor = path.inherited.reduce((a, b) => (a[1] > b[1] ? a : b))[0]
    const base = path === stem ? 0.06 : 0
    for (let i = 0; i < count; i++) {
      const pivot = path.sample(base + ((1 - base) * i) / count)
      const tip = path.sample(base + ((1 - base) * (i + 1)) / count)
      const kind = path === stem ? (woody ? 'Trunk' : 'Stem') : 'Branch'
      const flex =
        path === stem
          ? bush
            ? 0
            : woody
              ? 0.15 + (0.2 * i) / count
              : 0.48 + (0.38 * i) / count
          : 0.75 + (0.3 * i) / count
      joints.push({
        name: kind + '_' + String(joints.length).padStart(3, '0'),
        parent: anchor,
        pivot,
        tip,
        flex,
      })
      anchor = joints.length - 1
    }
  }
  return { woody, paths, joints }
}

function weighted(source) {
  // Share read-only surface data. The caller's geometry and materials remain static.
  const g = new T.BufferGeometry().setIndex(source.index)
  g.lodGrids = source.lodGrids
  if (source.tipCaps) g.tipCaps = source.tipCaps
  if (source.tipSources) g.tipSources = source.tipSources
  if (source.rootBuds) g.rootBuds = source.rootBuds
  g.rigLinks = source.rigLinks
  g.branchLayout = source.branchLayout
  g.leafFrames = source.leafFrames
  g.userData = source.userData
  for (const [key, attr] of Object.entries(source.attributes)) g.setAttribute(key, attr)
  const size = source.attributes.position.count * 4
  g.setAttribute('skinIndex', new T.BufferAttribute(new Uint16Array(size), 4))
  g.setAttribute('skinWeight', new T.BufferAttribute(new Float32Array(size), 4))
  return g
}

function write(g, first, end, weights) {
  const index = g.attributes.skinIndex.array,
    values = g.attributes.skinWeight.array
  for (let i = first * 4; i < end * 4; i += 4)
    for (let j = 0; j < weights.length; j++) {
      index[i + j] = weights[j][0]
      values[i + j] = weights[j][1]
    }
}

function bindCrown(tree, paths, wood, crown) {
  for (const path of paths) {
    const { rows, extra, sides, start } = path
    for (let row = 0; row <= rows; row++) {
      const offset = start + row * (sides + 1)
      const weights = influences(path, Math.max(0, (row - extra) / (rows - extra)))
      write(wood, offset, offset + sides + 1, weights)
    }
  }
  // Broken-wood tip verts sit after every growth grid; inherit the rim weights.
  const tipSources = tree.children[0].geometry.tipSources
  if (tipSources?.length) {
    const index = wood.attributes.skinIndex.array,
      values = wood.attributes.skinWeight.array
    const tipStart = wood.attributes.position.count - tipSources.length
    for (let i = 0; i < tipSources.length; i++) {
      const from = tipSources[i] * 4,
        to = (tipStart + i) * 4
      for (let j = 0; j < 4; j++) {
        index[to + j] = index[from + j]
        values[to + j] = values[from + j]
      }
    }
  }
  const src = tree.children[1].geometry
  const { rigLinks: links, rigDetails: details } = src
  const vertices = src.attributes.position.count
  const stride = src.userData.bladeStride ?? vertices / tree.stats.leaves
  const weights = (i) => influences(paths[links[i * 2]], links[i * 2 + 1])
  for (let i = 0; i < tree.stats.leaves; i++) write(crown, i * stride, (i + 1) * stride, weights(i))
  for (let i = 0; i < (details?.length ?? 0); i += 2)
    write(
      crown,
      details[i],
      details[i + 2] ?? src.userData.hostVertices ?? vertices,
      weights(details[i + 1]),
    )
  for (const mount of src.userData.epiphytes ?? [])
    write(crown, mount.first, mount.end, influences(paths[mount.branch], mount.t))
  const clusters = src.userData.seasonalClusters?.mounts ?? []
  for (const [i, { start, branch, t = 1 }] of clusters.entries())
    write(crown, start, clusters[i + 1]?.start ?? vertices, influences(paths[branch], t))
}

// A card has only two rows. Add a cross-section at each stem interval so
// that the middle joints can bend the blade, keeping the same atlas UVs.
function stemCards(source, rows) {
  const cards = source.attributes.position.count / 4
  const g = new T.BufferGeometry()
  for (const [name, attr] of Object.entries(source.attributes)) {
    const out = new T.Float32BufferAttribute(
      new Float32Array(cards * (rows + 1) * 2 * attr.itemSize),
      attr.itemSize,
    )
    let dst = 0
    for (let card = 0; card < cards; card++)
      for (let row = 0; row <= rows; row++)
        for (let x = 0; x < 2; x++) {
          const i = card * 4 + x
          for (let k = 0; k < attr.itemSize; k++)
            out.setComponent(
              dst,
              k,
              T.MathUtils.lerp(attr.getComponent(i, k), attr.getComponent(i + 2, k), row / rows),
            )
          dst++
        }
    g.setAttribute(name, out)
  }
  const index = []
  for (let card = 0; card < cards; card++)
    for (let row = 0; row < rows; row++) {
      const i = (card * (rows + 1) + row) * 2
      index.push(i, i + 1, i + 3, i, i + 3, i + 2)
    }
  return g.setIndex(index)
}

function bindStem(tree, stem, geometry) {
  const p = geometry.attributes.position
  const { min, max } = tree.bounds
  for (let i = 0; i < p.count; i++) {
    const t = (p.getY(i) - min.y) / Math.max(1e-6, max.y - min.y)
    write(geometry, i, i + 1, influences(stem, t))
  }
}

// Build the rig before sampling woody LODs. The grid reducer carries the
// four weights with the sampled vertices, so every level shares the bind pose.
export function createTreeRig(tree, { maxBones = 64, profile = 'full', foliage = 'leaves' } = {}) {
  tree = proceduralModel(tree)
  if (isRigid(tree.recipe)) throw RangeError('Choose a tree or flexible plant to create a skeleton.')
  if (!Number.isInteger(maxBones) || maxBones < 8 || maxBones > 256)
    throw RangeError('Choose 8–256 bones.')
  if (!tree.stats.triangles) throw Error('Increase density before building a skeleton.')
  const plan = planTreeLODs(tree, { profile, count: 1, system: 'none', foliage })
  const { factor } = plan.levels[0]
  tree = lodSource(tree, plan)
  const { woody, paths, joints } = layout(tree, maxBones)
  let source = tree
  if (woody) {
    const children = tree.children.map((m) => {
      const copy = new T.Mesh(weighted(m.geometry), m.material)
      copy.name = m.name
      return copy
    })
    bindCrown(tree, paths, children[0].geometry, children[1].geometry)
    source = {
      name: tree.name,
      recipe: tree.recipe,
      stats: tree.stats,
      parameters: tree.parameters,
      maps: tree.maps,
      leafClusters: tree.leafClusters,
      children,
    }
  }
  if (factor < 1) source = createMeshLOD(source, factor)
  const result = new T.Group()
  result.name = tree.name
  result.recipe = tree.recipe
  result.stats = { ...source.stats, triangles: 0 }
  const bones = []
  for (const joint of joints) {
    const bone = new T.Bone()
    bone.name = joint.name
    bone.position.copy(joint.pivot)
    bone.userData.treegen = { tip: joint.tip.toArray(), flex: joint.flex }
    if (joint.parent >= 0) {
      bone.position.sub(joints[joint.parent].pivot)
      bones[joint.parent].add(bone)
    }
    bones.push(bone)
  }
  result.add(bones[0])
  result.updateMatrixWorld(true)
  result.skeleton = new T.Skeleton(bones)
  result.bounds = new T.Box3()
  // Skinned materials carry no bark shader, so cut wood has a mesh of its own.
  for (const mesh of woodParts(source)) {
    if (!mesh.geometry.index.count) continue
    let geometry = mesh.geometry
    if (!woody) {
      if (tree.recipe.planes && geometry.attributes.position.count === 4 * source.stats.leaves)
        geometry = stemCards(geometry, paths[0].count)
      geometry = weighted(geometry)
      bindStem(tree, paths[0], geometry)
    }
    result.stats.triangles += geometry.index.count / 3
    const material = mesh.material.clone()
    material.wireframe = false
    const skin = new T.SkinnedMesh(geometry, material)
    skin.name = mesh.name
    skin.bind(result.skeleton, new T.Matrix4())
    skin.castShadow = skin.receiveShadow = true
    geometry.computeBoundingBox()
    result.bounds.union(geometry.boundingBox)
    result.add(skin)
  }
  result.dispose = () => {
    for (const mesh of result.children)
      if (mesh.isSkinnedMesh) {
        mesh.geometry.dispose()
        mesh.material.dispose()
      }
    result.skeleton.dispose()
  }
  return result
}
