// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { DynamicDrawUsage, IcosahedronGeometry, InstancedBufferAttribute, InstancedMesh, Matrix4, Quaternion, Vector3 } from 'three'
import { grain, smooth } from './terrain.js'

// Embedded fragments are part of the bank. Detached, airborne pieces are
// contact effects and belong to the caller. Reuse a single instanced draw.
export function makeCrust(field, material, seed) {
  const { near, api, active, fadeStart, fadeEnd } = field
  const { size, data, cell } = near, half = size / 2
  const snow = api.material === 'snow'
  const capacity = api.quality === 'low' ? 1400 : api.quality === 'medium' ? 2700 : 4600
  const geometry = new IcosahedronGeometry(1, 0), vertices = geometry.attributes.position
  for (let i = 0; i < vertices.count; i++) {
    const x = vertices.getX(i), y = vertices.getY(i), z = vertices.getZ(i)
    // Keep split vertices coincident and fracture the silhouette.
    const s = 0.71 + 0.39 * grain(Math.round(x * 13 + y * 7), Math.round(z * 13), seed)
    vertices.setXYZ(i, x * s, y * s, z * s)
  }
  geometry.computeVertexNormals()
  const normals = geometry.attributes.normal, smoothNormal = new Vector3(), face = new Vector3()
  for (let i = 0; i < vertices.count; i++) {
    smoothNormal.fromBufferAttribute(vertices, i).normalize()
    face.fromBufferAttribute(normals, i).lerp(smoothNormal, 0.53).normalize()
    normals.setXYZ(i, face.x, face.y, face.z)
  }
  const state = new InstancedBufferAttribute(new Float32Array(2 * capacity), 2)
  geometry.setAttribute('chipState', state.setUsage(DynamicDrawUsage))
  const mesh = new InstancedMesh(geometry, material, capacity)
  mesh.count = 0; mesh.name = 'grounds-crust'; mesh.frustumCulled = false; mesh.receiveShadow = true
  mesh.instanceMatrix.setUsage(DynamicDrawUsage)
  const matrix = new Matrix4(), q = new Quaternion(), axis = new Vector3(), scale = new Vector3(), pos = new Vector3()
  const variations = new Float64Array(3)
  function variation(i, j, face) {
    for (let k = 0; k < 3; k++) {
      variations[k] = grain(i, j, seed + (k === 0 ? 117 : k === 1 ? 21 : 32))
      if (k === 0 && variations[0] < (face ? 0.81 : snow ? 0.68 : 0.80)) return false
    }
    return true
  }
  function update() {
    const loX = near.x - half, loZ = near.z - half
    let used = 0
    for (let a = 0; a < api.stats.active && used < capacity; a++) {
      const k = active[a], rise = data[4 * k + 1]
      const face = snow && rise < -0.003 && rise > -0.16
      if (!face && rise < 0.001) continue
      const u = k % size - loX, v = Math.floor(k / size) - loZ
      const i = u - Math.floor(u / size) * size + loX, j = v - Math.floor(v / size) * size + loZ
      if (!variation(i, j, face)) continue
      const shape = variations[0]
      const fade = 1 - smooth(fadeStart, fadeEnd, Math.max(Math.abs(i - near.x), Math.abs(j - near.z)))
      const r = variations[1], t = variations[2]
      const amount = face ? 1 - smooth(0.064, 0.16, -rise) : smooth(0.001, 0.022, rise)
      const radius = (0.004 + (snow ? 0.031 : 0.015) * r * r) * amount * fade
      if (radius < 0.001) continue
      const x = (i + t - 0.5) * cell, z = (j + shape - 0.85) * cell
      pos.set(x, api.at(x, z) - radius * (face ? 0.39 : 0.21), z)
      q.setFromAxisAngle(axis.set(t - 0.5, 0.74, r - 0.5).normalize(), 25 * shape)
      scale.set(radius * (0.76 + t), radius * (0.49 + 0.36 * t), radius)
      state.setXY(used, face ? rise : 0.024, data[4 * k + 2])
      mesh.setMatrixAt(used++, matrix.compose(pos, q, scale))
    }
    mesh.count = used
    if (used) mesh.instanceMatrix.needsUpdate = state.needsUpdate = true
  }
  return { mesh, update, dispose() { mesh.dispose(); geometry.dispose() } }
}
