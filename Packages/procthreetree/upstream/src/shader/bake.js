import { Matrix4, Quaternion, Vector3 } from 'three'
import { shaderAttributes } from './canopy.js'
import { stageNodes } from './schema.js'
import { compileStage } from './compiler.js'
const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x))

// Operate on the unpremultiplied artwork before coverage mips are generated.
// Do not alter the packed height channels or manufacture opaque card corners.
export function shadeMaps(graph, stage, { albedo, orm, normal, n }) {
  const env = { pixels: albedo, normal, orm, n }
  const { enabled, run, r, port } = compileStage(stage, stageNodes(graph, stage), env)
  if (!enabled) return
  const base = port('albedo'),
    ao = port('ao'),
    rough = port('roughness'),
    alpha = port('opacity'),
    relief = port('relief')
  const metal = port('metallic'),
    height = port('height'),
    normalRGB = port('normal')
  if (alpha && graph[stage].some((node) => node.type === 'edge')) env.pixels = albedo.slice()
  for (let y = 0, j = 0; y < n; y++) {
    env.v = (y + 0.5) / n
    for (let x = 0; x < n; x++, j += 4) {
      env.j = j
      env.u = (x + 0.5) / n
      run()
      if (base) {
        albedo[j] = r[base] * 255
        albedo[j + 1] = r[base + 1] * 255
        albedo[j + 2] = r[base + 2] * 255
      }
      if (alpha) albedo[j + 3] *= clamp(r[alpha])
      if (ao) orm[j] = clamp(r[ao]) * 255
      if (rough) orm[j + 1] = clamp(r[rough]) * 255
      if (metal) orm[j + 2] = clamp(r[metal]) * 255
      if (height) orm[j + 3] = clamp(r[height]) * 255
      if (normalRGB) {
        normal[j] = r[normalRGB] * 255
        normal[j + 1] = r[normalRGB + 1] * 255
        normal[j + 2] = r[normalRGB + 2] * 255
      }
      if (relief || normalRGB) {
        const k = relief ? clamp(r[relief], 0, 4) : 1,
          a = (normal[j] - 128) * k,
          b = (normal[j + 1] - 128) * k,
          c = Math.max(1, normal[j + 2] - 128),
          scale = 127 / Math.hypot(a, b, c)
        normal[j] = 128 + a * scale
        normal[j + 1] = 128 + b * scale
        normal[j + 2] = 128 + c * scale
      }
    }
  }
}
export function shaderSpan(geometries) {
  let span = 0.001
  for (const g of geometries) {
    if (!g.boundingBox) g.computeBoundingBox()
    span = Math.max(span, g.boundingBox.max.y)
  }
  return span
}
// A section is a similarity transform of the XZ plane. Its Jacobian transports
// smoothed normals and leaf frames without welding UV seams or splitting shoots.
function warp(prog, env, span) {
  const { r, run, port } = prog
  const bend = port('bend'),
    sweep = port('sweep'),
    twist = port('twist'),
    spread = port('spread')
  const e = 0.0002 * span
  let a, b, dx, dz
  function section(y) {
    const h = (env.h = clamp(y / span))
    run()
    const theta = 2 * Math.PI * h * clamp(r[twist], -1, 1),
      scale = 1 + h * clamp(r[spread], -0.85, 2)
    a = Math.cos(theta) * scale
    b = Math.sin(theta) * scale
    dx = h * span * clamp(r[bend], -0.6, 0.6)
    dz = h * span * clamp(r[sweep], -0.6, 0.6)
  }
  let ux, uz
  function transform(arr, i) {
    const x = arr[i],
      y = arr[i + 1],
      z = arr[i + 2]
    section(y + e)
    const X = a * x - b * z + dx,
      Z = b * x + a * z + dz
    section(y)
    arr[i] = a * x - b * z + dx
    arr[i + 2] = b * x + a * z + dz
    ux = (X - (a * x - b * z + dx)) / e
    uz = (Z - (b * x + a * z + dz)) / e
  }
  function normal(n, i) {
    const x = n[i],
      y = n[i + 1],
      z = n[i + 2],
      det = a * a + b * b
    const X = (a * x - b * z) / det,
      Z = (b * x + a * z) / det,
      Y = y - X * ux - Z * uz
    const f = 1 / (Math.hypot(X, Y, Z) || 1)
    n[i] = X * f
    n[i + 1] = Y * f
    n[i + 2] = Z * f
  }
  function tangent(v) {
    return v.set(a * v.x - b * v.z + ux * v.y, v.y, b * v.x + a * v.z + uz * v.y)
  }
  function frames(rows) {
    const x = new Vector3(),
      y = new Vector3(),
      z = new Vector3(),
      q = new Quaternion(),
      mat = new Matrix4()
    for (let i = 0; i < rows.length; i += 11) {
      transform(rows, i + 1)
      q.fromArray(rows, i + 4)
      tangent(x.set(1, 0, 0).applyQuaternion(q))
      tangent(y.set(0, 1, 0).applyQuaternion(q))
      rows[i + 8] *= x.length()
      rows[i + 9] *= y.length()
      y.normalize()
      z.crossVectors(x, y).normalize()
      x.crossVectors(y, z)
      q.setFromRotationMatrix(mat.makeBasis(x, y, z))
        .normalize()
        .toArray(rows, i + 4)
    }
  }
  return { transform, normal, frames }
}
// Reframe the editor camera from a bounded sample of the deformed positions.
// This uses the same height span as the complete model.
export function previewPositions(graph, positions, span) {
  const env = {}
  const { profile } = compileStage('vertex', stageNodes(graph, 'vertex'), env)
  if (!profile.enabled) return positions
  const shape = warp(profile, env, span),
    p = positions.slice()
  for (let i = 0; i < p.length; i += 3) shape.transform(p, i)
  return p
}
export function shadeGeometry(graph, result) {
  const { wood, foliage } = result,
    env = {}
  const { tone, profile } = compileStage('vertex', stageNodes(graph, 'vertex'), env)
  if (!tone.enabled && !profile.enabled) return result
  const span = shaderSpan([wood, foliage]),
    shape = profile.enabled ? warp(profile, env, span) : null
  const t = tone.port('tint')
  const inputs = shaderAttributes(graph, wood, foliage, span, foliage.leafFrames)
  for (const [index, g] of [wood, foliage].entries()) {
    const { position, field } = inputs[index]
    if (g.attributes.position.array !== position.array) g.setAttribute('position', position)
    env.field = field?.array
    const p = g.attributes.position.array,
      n = g.attributes.normal.array,
      c = g.attributes.color.array
    env.colors = c
    env.leaf = +(g === foliage)
    for (let i = 0; i < p.length; i += 3) {
      if (t) {
        env.j = i
        env.h = clamp(p[i + 1] / span)
        env.nx = n[i]
        env.ny = n[i + 1]
        env.nz = n[i + 2]
        env.radius = Math.hypot(p[i], p[i + 2]) / span
        tone.run()
        c[i] = tone.r[t]
        c[i + 1] = tone.r[t + 1]
        c[i + 2] = tone.r[t + 2]
      }
      const pin = g.attributes.rootPin?.getX(i / 3) ?? 0
      if (shape && pin < 1) {
        const before = pin ? p.slice(i, i + 3) : null
        const normal = pin ? n.slice(i, i + 3) : null
        shape.transform(p, i)
        shape.normal(n, i)
        if (pin) {
          for (let j = 0; j < 3; j++) {
            p[i + j] += (before[j] - p[i + j]) * pin
            n[i + j] += (normal[j] - n[i + j]) * pin
          }
          const len = Math.hypot(n[i], n[i + 1], n[i + 2]) || 1
          for (let j = 0; j < 3; j++) n[i + j] /= len
        }
      }
    }
    if (shape) {
      if (g.leafFrames) shape.frames(g.leafFrames)
      for (const [key, v] of Object.entries(g.userData))
        if (
          key.endsWith('Focus') &&
          !(key === 'rootFocus' && g.userData.rootSite) &&
          Array.isArray(v) &&
          v.length >= 3
        )
          shape.transform(v, 0)
      for (const site of g.userData.epiphytes ?? []) if (site.root) shape.transform(site.root, 0)
      g.computeBoundingBox()
      g.computeBoundingSphere()
    }
  }
  return result
}
