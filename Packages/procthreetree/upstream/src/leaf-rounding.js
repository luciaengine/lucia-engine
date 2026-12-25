// Leaves keep their own shape in the light. Where that makes a crown look busy,
// or shows the edges of its cards, bend their normals outwards, as if the light
// fell on one round mass.
export function roundNormals({ pos, nor, idx, count, triangles }, amount) {
  if (!amount || !count) return
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity]
  for (let i = 0; i < 3 * count; i++) {
    lo[i % 3] = Math.min(lo[i % 3], pos[i])
    hi[i % 3] = Math.max(hi[i % 3], pos[i])
  }
  // Low in the crown, so that its shoulders still look up at the sky.
  const middle = [0, 1, 2].map((k) => lo[k] + (k === 1 ? 0.35 : 0.5) * (hi[k] - lo[k]))
  const reach = [0, 1, 2].map((k) => Math.max(1e-4, k === 1 ? hi[k] - middle[k] : (hi[k] - lo[k]) / 2))
  const out = new Float32Array(3 * count)
  for (let i = 0; i < 3 * count; i += 3) {
    const way = [0, 1, 2].map((k) => (pos[i + k] - middle[k]) / reach[k] ** 2)
    // The underside of a crown still gets light from the sides.
    way[1] *= way[1] < 0 ? 0.35 : 1
    const size = Math.hypot(...way) || 1
    for (let k = 0; k < 3; k++) out[i + k] = way[k] / size
  }
  // Renderers turn the normal of a back face round. Find the side of each blade
  // that faces out, and let the other one carry the opposite normal.
  const blade = Uint32Array.from({ length: count }, (_, i) => i)
  const root = (i) => {
    while (blade[i] !== i) i = blade[i] = blade[blade[i]]
    return i
  }
  for (let t = 0; t < 3 * triangles; t += 3) {
    const a = root(idx[t])
    blade[root(idx[t + 1])] = a
    blade[root(idx[t + 2])] = a
  }
  const facing = new Float64Array(count)
  for (let t = 0; t < 3 * triangles; t += 3) {
    const [a, b, c] = [3 * idx[t], 3 * idx[t + 1], 3 * idx[t + 2]]
    const ux = pos[b] - pos[a], uy = pos[b + 1] - pos[a + 1], uz = pos[b + 2] - pos[a + 2]
    const vx = pos[c] - pos[a], vy = pos[c + 1] - pos[a + 1], vz = pos[c + 2] - pos[a + 2]
    facing[root(idx[t])] +=
      (uy * vz - uz * vy) * out[a] + (uz * vx - ux * vz) * out[a + 1] + (ux * vy - uy * vx) * out[a + 2]
  }
  for (let v = 0; v < count; v++) {
    const i = 3 * v, side = facing[root(v)] < 0 ? -amount : amount
    const x = nor[i] * (1 - amount) + out[i] * side
    const y = nor[i + 1] * (1 - amount) + out[i + 1] * side
    const z = nor[i + 2] * (1 - amount) + out[i + 2] * side
    const size = Math.hypot(x, y, z)
    // Opposite directions can cancel out. The outward one wins.
    const flat = size < 1e-3
    nor[i] = flat ? out[i] * Math.sign(side) : x / size
    nor[i + 1] = flat ? out[i + 1] * Math.sign(side) : y / size
    nor[i + 2] = flat ? out[i + 2] * Math.sign(side) : z / size
  }
}
