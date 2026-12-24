import * as T from 'three'
import { createImpostor } from '../impostor.js'

// Only the near draws change with the camera. All original transforms stay
// available to meshlet consumers and the shadow pass uses the full stand.
export const defaultNearBudget = 80

function buildSpatialIndex(spheres, count, box) {
  if (count <= 64) return null
  const spanX = box.max.x - box.min.x
  const spanZ = box.max.z - box.min.z
  if (spanX <= 0 || spanZ <= 0) return null
  const divisions = Math.min(32, Math.max(2, Math.ceil(Math.sqrt(count / 40))))
  const buckets = Array.from({ length: divisions * divisions }, () => [])
  const invX = divisions / spanX
  const invZ = divisions / spanZ
  for (let id = 0; id < count; id++) {
    const cx = Math.min(divisions - 1, Math.max(0, Math.floor((spheres[4 * id] - box.min.x) * invX)))
    const cz = Math.min(divisions - 1, Math.max(0, Math.floor((spheres[4 * id + 2] - box.min.z) * invZ)))
    buckets[cz * divisions + cx].push(id)
  }
  const ids = new Uint32Array(count)
  const cells = []
  const chunkDiv = divisions > 4 ? Math.ceil(divisions / 4) : 1
  const chunkBuckets = chunkDiv > 1 ? Array.from({ length: chunkDiv * chunkDiv }, () => []) : null
  let cursor = 0
  for (let cz = 0; cz < divisions; cz++) {
    for (let cx = 0; cx < divisions; cx++) {
      const list = buckets[cz * divisions + cx]
      if (!list.length) continue
      const start = cursor
      const cellBox = new T.Box3()
      let maxRadius = 0
      const p = new T.Vector3()
      for (const id of list) {
        ids[cursor++] = id
        const i = id * 4
        p.set(spheres[i], spheres[i + 1], spheres[i + 2])
        const r = spheres[i + 3]
        if (r > maxRadius) maxRadius = r
        cellBox.expandByPoint(p)
      }
      cellBox.expandByScalar(maxRadius)
      const cellIndex = cells.length
      cells.push({ box: cellBox, maxRadius, start, end: cursor })
      if (chunkBuckets) {
        const kx = cx >> 2
        const kz = cz >> 2
        chunkBuckets[kz * chunkDiv + kx].push(cellIndex)
      }
    }
  }
  let chunks = null
  if (chunkBuckets) {
    chunks = []
    for (const list of chunkBuckets) {
      if (!list.length) continue
      const chunkBox = new T.Box3()
      let maxRadius = 0
      for (const ci of list) {
        chunkBox.union(cells[ci].box)
        if (cells[ci].maxRadius > maxRadius) maxRadius = cells[ci].maxRadius
      }
      chunks.push({ box: chunkBox, maxRadius, cells: list })
    }
  }
  return { ids, cells, chunks }
}

export function distanceBatch(tree, atlas, matrices, colours, options = {}) {
  const budget = options.nearBudget ?? defaultNearBudget
  if (!Number.isInteger(budget) || budget < 0)
    throw RangeError('Expected a non-negative integer nearBudget')
  const far = createImpostor(atlas, {
    matrices,
    castShadow: true,
    receiveShadow: Boolean(options.impostorReceiveShadow),
    adaptive: true,
  })
  tree.bindImpostorWind?.(far)
  const tint = new T.Color()
  for (let i = 0; i < far.count; i++) far.setColorAt(i, tint.fromArray(colours, 4 * i))
  far.instanceColor.setUsage(T.DynamicDrawUsage)
  // The display quad is centred on the model's bounding sphere, not its origin.
  // Cache the transformed centre and radius for camera and frustum tests.
  const spheres = new Float32Array(far.count * 4)
  const matrix = new T.Matrix4(),
    sphere = new T.Sphere()
  far.boundingBox = new T.Box3()
  let maxRadius = 0
  for (let id = 0; id < far.count; id++) {
    far.getMatrixAt(id, matrix)
    sphere.copy(far.geometry.boundingSphere).applyMatrix4(matrix)
    sphere.center.toArray(spheres, 4 * id)
    spheres[4 * id + 3] = sphere.radius
    maxRadius = Math.max(maxRadius, sphere.radius)
    far.boundingBox.expandByPoint(sphere.center)
  }
  far.boundingBox.expandByScalar(maxRadius)
  far.boundingSphere = far.boundingBox.getBoundingSphere(new T.Sphere())
  const spatial = buildSpatialIndex(spheres, far.count, far.boundingBox)
  const nearCap = Math.min(far.count, budget)
  // Share one instance-matrix attribute across every part of a tree so a
  // camera sweep copies and uploads each near transform once, not per part.
  const nearMatrix =
    nearCap > 0 ? new T.InstancedBufferAttribute(new Float32Array(nearCap * 16), 16) : null
  nearMatrix?.setUsage(T.DynamicDrawUsage)
  const near = []
  for (const {
    geometry,
    material,
    name,
    customDepthMaterial,
    customDistanceMaterial,
  } of tree.children) {
    if (!geometry.index.count || !nearCap) continue
    const mesh = new T.InstancedMesh(geometry, material, nearCap)
    mesh.instanceMatrix = nearMatrix
    mesh.customDepthMaterial = customDepthMaterial
    mesh.customDistanceMaterial = customDistanceMaterial
    mesh.receiveShadow = true
    if (name === 'leaf' || tree.recipe.asset === 'rock') {
      mesh.setColorAt(0, tint)
      mesh.instanceColor.setUsage(T.DynamicDrawUsage)
    }
    mesh.count = 0
    mesh.visible = false
    mesh.frustumCulled = false
    near.push(mesh)
  }
  return { far, near, nearMatrix, spheres, spatial, maxRadius, active: [], draws: [far, ...near] }
}

function queueColourRanges(colour, dirty) {
  // The renderer clears pending ranges after upload. A culled batch can
  // accumulate several camera updates before the next GPU submission.
  for (const id of dirty) colour.addUpdateRange(id * 3, 3)
  const ranges = colour.updateRanges
  ranges.sort((a, b) => a.start - b.start)
  let count = 0
  for (const range of ranges) {
    const last = ranges[count - 1]
    if (last && range.start <= last.start + last.count)
      last.count = Math.max(last.count, range.start + range.count - last.start)
    else ranges[count++] = range
  }
  ranges.length = count
  if (count > 16) {
    const end = ranges[count - 1]
    ranges[0].count = end.start + end.count - ranges[0].start
    ranges.length = 1
  }
}

function setNear(batch, indices) {
  const { near, nearMatrix, far, matrices, colours, active } = batch
  if (indices.length === active.length && indices.every((v, i) => v === active[i])) return false
  const colour = far.instanceColor
  const dirty = []
  for (const id of active) {
    colour.setXYZ(id, colours[id * 4], colours[id * 4 + 1], colours[id * 4 + 2])
    dirty.push(id)
  }
  const nearArr = nearMatrix?.array
  for (const [i, id] of indices.entries()) {
    // Negative red flags the impostor as hidden while keeping green at 0 and
    // leaving valid tints with r >= 0 (including pure red or black) visible.
    colour.setXYZ(id, -1, 0, 0)
    dirty.push(id)
    if (nearArr) nearArr.set(matrices.subarray(16 * id, 16 * id + 16), 16 * i)
    for (const mesh of near)
      mesh.instanceColor?.setXYZ(i, colours[id * 4], colours[id * 4 + 1], colours[id * 4 + 2])
  }
  queueColourRanges(colour, dirty)
  colour.needsUpdate = true
  if (nearMatrix && indices.length > 0) {
    nearMatrix.clearUpdateRanges()
    nearMatrix.addUpdateRange(0, indices.length * 16)
    nearMatrix.needsUpdate = true
  }
  for (const mesh of near) {
    mesh.visible = indices.length > 0
    mesh.count = indices.length
    if (mesh.instanceColor && indices.length > 0) {
      mesh.instanceColor.clearUpdateRanges()
      mesh.instanceColor.addUpdateRange(0, indices.length * 3)
      mesh.instanceColor.needsUpdate = true
    }
  }
  batch.active = indices
  return true
}

export function distanceUpdates(forest, options = {}, gardenBudget = 0) {
  const budget = options.nearBudget ?? defaultNearBudget
  if (!Number.isInteger(budget) || budget < 0)
    throw RangeError('Expected a non-negative integer nearBudget')
  // Crossed ground cards already have their final geometry. Only woody
  // models participate in the depth atlas switch and near-mesh budget.
  const adaptive = forest.batches.filter((batch) => batch.far)
  const baseTriangles = forest.stats.triangles
  const baseDraws = forest.stats.drawCalls
  const eye = new T.Vector3(),
    sphere = new T.Sphere()
  const clip = new T.Matrix4(),
    previous = new T.Matrix4(),
    frustum = new T.Frustum()
  // Restore the planned focus before a caller supplies its first camera.
  let nextSelection = 0
  for (const batch of adaptive) if (batch.focus) {
    setNear(batch, Array.from({ length: batch.far.count }, (_, i) => i))
    for (const mesh of batch.near) {
      forest.stats.triangles += mesh.count * mesh.geometry.index.count / 3
      forest.stats.drawCalls++
    }
  }
  return (camera, now = performance.now()) => {
    forest.worldToLocal(camera.getWorldPosition(eye))
    clip
      .multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse)
      .multiply(forest.matrixWorld)
    if (gardenBudget) forest.pendingLOD = false
    if (clip.equals(previous)) return false
    // Coalesce movement without consuming the last pending camera matrix.
    if (gardenBudget && now < nextSelection) {
      forest.pendingLOD = true
      return false
    }
    nextSelection = now + 100
    previous.copy(clip)
    frustum.setFromProjectionMatrix(clip, camera.coordinateSystem, camera.reversedDepth)
    // Prefer large visible crowns. The wider exit band keeps meshes stable
    // at the threshold and when the camera pans across a dense grove.
    const ortho = camera.isOrthographicCamera
    const projection = camera.projectionMatrix.elements[5]
    const range = Math.max(3, projection / 0.38)
    const orthoScale = ortho ? forest.matrixWorld.getMaxScaleOnAxis() * projection : 0
    const candidates = [], garden = []
    const chosen = adaptive.map(() => [])
    function testInstance(batchIndex, batch, id) {
      const i = id * 4
      const { spheres, far } = batch
      sphere.center.set(spheres[i], spheres[i + 1], spheres[i + 2])
      const r = (sphere.radius = spheres[i + 3])
      const d2 = sphere.center.distanceToSquared(eye)
      const keep = far.instanceColor.getX(id) < 0 ? 1.15 : 1
      if (batch.garden) {
        if (forest.plan.config.bed && !ortho && d2 > (3.25 * keep) ** 2) return
        if (frustum.intersectsSphere(sphere)) garden.push({ batchIndex, id, distance: d2 / (keep * keep) })
        return
      }
      if (ortho ? r * orthoScale * keep < 0.38 : d2 > (r * range * keep) ** 2) return
      if (!frustum.intersectsSphere(sphere)) return
      candidates.push({ batchIndex, id, distance: d2 / (r * keep) ** 2 })
    }
    function testCell(batchIndex, batch, cell) {
      if (!frustum.intersectsBox(cell.box)) return
      if (!ortho && cell.box.distanceToPoint(eye) > range * cell.maxRadius * 1.15) return
      const { ids } = batch.spatial
      for (let k = cell.start; k < cell.end; k++) testInstance(batchIndex, batch, ids[k])
    }
    for (const [batchIndex, batch] of adaptive.entries()) {
      const { spheres, spatial, maxRadius, far } = batch
      if (batch.garden) {
        if (gardenBudget && frustum.intersectsBox(far.boundingBox)) {
          for (let id = 0; id < spheres.length / 4; id++) testInstance(batchIndex, batch, id)
        }
        continue
      }
      if (!budget) continue
      if (!frustum.intersectsBox(far.boundingBox)) continue
      if (!ortho && far.boundingBox.distanceToPoint(eye) > range * maxRadius * 1.15) continue
      if (spatial) {
        if (spatial.chunks) {
          for (const chunk of spatial.chunks) {
            if (!frustum.intersectsBox(chunk.box)) continue
            if (!ortho && chunk.box.distanceToPoint(eye) > range * chunk.maxRadius * 1.15) continue
            for (const ci of chunk.cells) testCell(batchIndex, batch, spatial.cells[ci])
          }
        } else {
          for (const cell of spatial.cells) testCell(batchIndex, batch, cell)
        }
      } else {
        for (let id = 0; id < spheres.length / 4; id++) testInstance(batchIndex, batch, id)
      }
    }
    garden.sort((a, b) => a.distance - b.distance)
    for (const { batchIndex, id } of garden.slice(0, gardenBudget)) chosen[batchIndex].push(id)
    candidates.sort((a, b) => a.distance - b.distance)
    for (const { batchIndex, id } of candidates.slice(0, budget)) chosen[batchIndex].push(id)
    let changed = forest.stats.nearTrees === undefined
    let triangles = baseTriangles,
      drawCalls = baseDraws
    for (const [i, batch] of adaptive.entries()) {
      if (
        setNear(
          batch,
          chosen[i].sort((a, b) => a - b),
        )
      )
        changed = true
      for (const mesh of batch.near)
        if (mesh.visible) {
          triangles += (mesh.count * mesh.geometry.index.count) / 3
          drawCalls++
        }
    }
    Object.assign(forest.stats, {
      triangles,
      drawCalls,
      nearTrees: Math.min(candidates.length, budget) + Math.min(garden.length, gardenBudget),
    })
    return changed
  }
}
