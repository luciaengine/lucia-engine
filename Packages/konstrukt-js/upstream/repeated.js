import { Color, InstancedMesh, Matrix4 } from 'three'
import { sectionMesh } from './sections.js'
import { borrowMaterial } from './resources.js'

// Keep the authoritative, merged triangle ranges for resources() and the
// rigs. A prepared scene can upload a smaller repeated section instead.
// Only try members with a regular cutting pattern. Never instance a whole
// family on the strength of the part name or dimensions alone.
const roles = new Set([
  'plank', 'end-plank', 'deck-plank', 'deck-board', 'rail', 'bolt', 'dowel',
  'roof-course', 'roof-tile', 'roof-slate', 'guard-binding', 'hanger-shoe', 'net-knot',
  'knot', 'diamond', 'scroll', 'wire-eye', 'mosaic-sett', 'border-sett', 'line'
])

// Opposite sides of a frame can differ by half a turn about local Y. Match
// every corner, including normals, texture seams and variations in tint.
function match(g, base, part) {
  const { position, normal, color, uv } = g.attributes
  const indices = g.index?.array
  const a = base.triangleStart * 3, b = part.triangleStart * 3
  const first = indices?.[a] ?? a, next = indices?.[b] ?? b
  const ratio = (x, y) => x === 0 ? 1 : y / x
  const tint = new Color(ratio(color.getX(first), color.getX(next)),
    ratio(color.getY(first), color.getY(next)), ratio(color.getZ(first), color.getZ(next)))
  const epsilon = 0.000002
  for (const sign of [1, -1]) {
    const x = position.getX(next) - sign * position.getX(first)
    const y = position.getY(next) - position.getY(first)
    const z = position.getZ(next) - sign * position.getZ(first)
    let same = true
    for (let k = 0; k < part.triangleCount * 3; k++) {
      const i = indices?.[a + k] ?? a + k, j = indices?.[b + k] ?? b + k
      if (Math.abs(sign * position.getX(i) + x - position.getX(j)) > epsilon ||
          Math.abs(position.getY(i) + y - position.getY(j)) > epsilon ||
          Math.abs(sign * position.getZ(i) + z - position.getZ(j)) > epsilon ||
          Math.abs(sign * normal.getX(i) - normal.getX(j)) > epsilon ||
          Math.abs(normal.getY(i) - normal.getY(j)) > epsilon ||
          Math.abs(sign * normal.getZ(i) - normal.getZ(j)) > epsilon ||
          Math.abs(uv.getX(i) - uv.getX(j)) > epsilon ||
          Math.abs(uv.getY(i) - uv.getY(j)) > epsilon ||
          Math.abs(tint.r * color.getX(i) - color.getX(j)) > .00003 ||
          Math.abs(tint.g * color.getY(i) - color.getY(j)) > .00003 ||
          Math.abs(tint.b * color.getZ(i) - color.getZ(j)) > .00003) {
        same = false
        break
      }
    }
    if (same) return { part, tint, matrix: new Matrix4().makeScale(sign, 1, sign).setPosition(x, y, z) }
  }
}

function bytes(g) {
  let n = g.index?.array.byteLength ?? 0
  for (const attr of Object.values(g.attributes)) n += attr.array.byteLength
  return n
}

function repeatedSection(source, parts, minimum) {
  const g = source.geometry
  if (!source.material.vertexColors || !g.attributes.color ||
      parts.reduce((n, p) => n + p.triangleCount * 3, 0) !== (g.index?.count ?? g.attributes.position.count)) return
  const candidates = new Map()
  let best, score = 0
  for (const part of parts) {
    if (!roles.has(part.role) || !part.triangleCount || part.cutCount) continue
    const key = part.role + '/' + part.triangleCount
    if (!candidates.has(key)) candidates.set(key, [])
    const variants = candidates.get(key)
    let found = false
    for (const copies of variants) {
      const item = match(g, copies[0].part, part)
      if (!item) continue
      copies.push(item)
      const saving = (copies.length - 1) * part.triangleCount
      if (copies.length >= 4 && saving > score) { best = copies; score = saving }
      found = true
      break
    }
    // A bend can produce many different mitres. Bound work per member.
    if (!found && variants.length < 4) variants.push([{ part, tint: new Color(), matrix: new Matrix4() }])
  }
  if (!best) return
  const repeated = new Set(best.map(item => item.part))
  const rest = parts.filter(p => !repeated.has(p))
  const tinted = best.some(item => item.tint.r !== 1 || item.tint.g !== 1 || item.tint.b !== 1)
  // The merged batch already pays for one matrix per plot. When some of
  // it stays behind that matrix is still needed for the remainder.
  const perPlot = best.length * (tinted ? 76 : 64) - (rest.length ? 0 : 64)
  const budget = bytes(g) - (rest.length ? minimum : 0)
  if (budget >= perPlot) return { copies: best, rest, tinted, perPlot, budget }
}

function chooseSection(source, split, plots, extra) {
  // A large row can exceed the entire budget in matrices alone. Avoid
  // allocating a second copy of the merged geometry in that case.
  if (!split || (split.rest.length && extra < 1) || plots * split.perPlot > split.budget) return
  if (!split.template) {
    const template = sectionMesh(source, [split.copies[0].part]).geometry
    const remainder = split.rest.length ? sectionMesh(source, split.rest).geometry : null
    split.budget -= bytes(template) + (remainder ? bytes(remainder) : 0)
    if (split.budget < split.perPlot) {
      template.dispose()
      remainder?.dispose()
      return
    }
    split.template = template
    split.remainder = remainder
  }
  if (plots * split.perPlot <= split.budget) return split
}

function placementHits(mesh, copies, rest) {
  // Preserve the public picking convention: instanceId addresses the plot
  // and faceIndex addresses the original material batch.
  const raycast = mesh.raycast
  mesh.raycast = function (ray, hits) {
    const start = hits.length
    raycast.call(this, ray, hits)
    for (let i = start; i < hits.length; i++) {
      const hit = hits[i]
      if (copies) {
        hit.faceIndex += copies[hit.instanceId % copies.length].part.triangleStart
        hit.instanceId = Math.floor(hit.instanceId / copies.length)
      } else {
        let face = hit.faceIndex
        for (const p of rest) {
          if (face < p.triangleCount) { hit.faceIndex = p.triangleStart + face; break }
          face -= p.triangleCount
        }
      }
    }
  }
}

export function placeBatches(source, plan, rows, group, cache) {
  const world = new Matrix4(), pose = new Matrix4()
  const minimum = Math.max(8192, source.children.reduce((sum, obj) => sum + bytes(obj.geometry), 0) * .05)
  let extra = 5 - source.children.length
  for (const obj of source.children) {
    if (!cache.has(obj)) {
      const parts = plan.parts.filter(p => p.material === obj.name)
      cache.set(obj, !obj.material.transparent && repeatedSection(obj, parts, minimum))
    }
    const split = chooseSection(obj, cache.get(obj), rows.length, extra)
    function add(geometry, copies, rest) {
      const count = copies?.length ?? 1
      const mesh = new InstancedMesh(geometry, obj.material, rows.length * count)
      borrowMaterial(obj, mesh)
      mesh.name = obj.name
      mesh.castShadow = obj.castShadow
      mesh.receiveShadow = obj.receiveShadow
      rows.forEach(({ matrix }, i) => {
        world.multiplyMatrices(matrix, obj.matrixWorld)
        if (!copies) return mesh.setMatrixAt(i, world)
        for (let j = 0; j < count; j++) {
          const index = i * count + j
          mesh.setMatrixAt(index, pose.multiplyMatrices(world, copies[j].matrix))
          if (split.tinted) mesh.setColorAt(index, copies[j].tint)
        }
      })
      if (copies || rest) placementHits(mesh, copies, rest)
      mesh.instanceMatrix.needsUpdate = true
      mesh.computeBoundingSphere()
      group.add(mesh)
    }
    if (split) {
      if (split.remainder) { extra--; add(split.remainder, null, split.rest) }
      add(split.template, split.copies)
    } else add(obj.geometry)
  }
}

export function disposeBatches(cache) {
  for (const split of cache.values()) if (split) {
    split.template?.dispose()
    split.remainder?.dispose()
  }
  cache.clear()
}
