// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { BufferAttribute, BufferGeometry } from 'three'

// Position.xz is an integer offset in fine cells. The middle component
// selects the sample spacing. The outer grid joins every vertex of the
// inner square, so the join has neither skirts nor T-junctions.
export function reactiveMesh(radius, stride, extent) {
  const fine = radius * 2 + 1, outer = extent * 2 + 1, hole = radius / stride
  const vertices = fine * fine + outer * outer - (2 * hole + 1) ** 2
  const triangles = 2 * ((fine - 1) ** 2 + (outer - 1) ** 2 - (hole * 2) ** 2) + 8 * hole * (stride - 1)
  const position = new Float32Array(3 * vertices)
  const index = new Uint32Array(3 * triangles), map = new Uint32Array(outer * outer)
  let v = 0, t = 0
  function add(x, layer, z) {
    position[v * 3] = x; position[v * 3 + 1] = layer; position[v * 3 + 2] = z
    return v++
  }
  function face(a, b, c) { index[t++] = a; index[t++] = b; index[t++] = c }
  function patch(a, b, c, d) { face(a, c, b); face(b, c, d) }
  function join(a, b, c, d) {
    const step = (b - a) / stride
    const vertical = Math.abs(step) === fine
    for (let i = 0; i < stride; i++) face(a + step * i, a + step * (i + 1), vertical ? d : c)
    if (vertical) face(b, c, d)
    else face(c, d, a)
  }
  for (let z = -radius; z <= radius; z++) for (let x = -radius; x <= radius; x++) {
    const a = add(x, 0, z)
    if (x < radius && z < radius) patch(a, a + 1, a + fine, a + fine + 1)
  }
  for (let j = -extent; j <= extent; j++) for (let i = -extent; i <= extent; i++) {
    const r = Math.max(Math.abs(j), Math.abs(i)), k = (j + extent) * outer + i + extent
    if (r > hole) map[k] = add(i * stride, 1, j * stride)
    if (r === hole) map[k] = (j * stride + radius) * fine + i * stride + radius
  }
  for (let j = -extent; j < extent; j++) for (let i = -extent; i < extent; i++) {
    const row = j >= -hole && j < hole, col = i >= -hole && i < hole
    if (row && col) continue
    const k = (j + extent) * outer + i + extent
    const a = map[k], b = map[k + 1], c = map[k + outer], d = map[k + outer + 1]
    if (row && i === hole) join(a, c, d, b)
    else if (row && i === -hole - 1) join(d, b, a, c)
    else if (col && j === hole) join(b, a, c, d)
    else if (col && j === -hole - 1) join(c, d, b, a)
    else patch(a, b, c, d)
  }
  const geometry = new BufferGeometry()
  geometry.setAttribute('position', new BufferAttribute(position, 3))
  geometry.setIndex(new BufferAttribute(index, 1))
  return geometry
}
