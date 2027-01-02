// Breaks finished groups of any origin: cuts them along a ragged surface, closes the walls with a rough core and scatters debris.
import { BoxGeometry, BufferAttribute, BufferGeometry, Color, DoubleSide, Group, InstancedMesh, Matrix4, Mesh, MeshStandardMaterial, Object3D, Vector3 } from 'three'

const hash = (a, b, c = 0) => { let h = Math.imul(a + 374761393, 668265263) ^ Math.imul(b + 982451653, 2147483647) ^ Math.imul(c + 40503, 1274126177); h = Math.imul(h ^ h >>> 13, 1274126177); return ((h ^ h >>> 16) >>> 0) / 4294967296 }
const smooth = t => t * t * (3 - 2 * t)
/** Value noise in three dimensions, 0 to 1. */
export function noise3(x, y, z) {
  const i = Math.floor(x), j = Math.floor(y), k = Math.floor(z), u = smooth(x - i), v = smooth(y - j), w = smooth(z - k), h = (a, b, c) => hash(i + a, j + b, k + c), m = (a, b, t) => a + (b - a) * t
  return m(m(m(h(0, 0, 0), h(1, 0, 0), u), m(h(0, 1, 0), h(1, 1, 0), u), v), m(m(h(0, 0, 1), h(1, 0, 1), u), m(h(0, 1, 1), h(1, 1, 1), u), v), w)
}

/**
 * Copy of `source` with everything removed where `keep(x, y, z)` is negative; the value is a distance in metres.
 * Walls (materials named in `walls`) get the thickness `thick`: a rough edge along the break and a rough back.
 */
export function breakGroup(source, keep, options) { const steps = breakSteps(source, keep, options); let r; do r = steps.next(); while (!r.done); return r.value }

/** The same as a generator that pauses every few hundred triangles, so that a page can draw in between. Its return value is the group. */
export function* breakSteps(source, keep, { thick = .7, walls = /^(stone|brick|render|rubbed|plinth)/, core, ragged = 1 } = {}) {
  const out = new Group(), rough = [], normal = [], tex = [], d = p => keep(p[0], p[1], p[2]) + ragged * ((noise3(p[0] * .55, p[1] * .55, p[2] * .55) - .5) * 2.6 + (noise3(p[0] * 2.3, p[1] * 2.3, p[2] * 2.3) - .5) * .8)
  const push = (a, b, c, n) => { rough.push(...a, ...b, ...c); for (const p of [a, b, c]) { normal.push(...n); tex.push(...(Math.abs(n[1]) > .7 ? [p[0], p[2]] : Math.abs(n[0]) > .7 ? [p[2], p[1]] : [p[0], p[1]])) } }
  source.updateMatrixWorld(true); const base = source.matrixWorld.clone().invert()
  const meshes = []; source.traverse(o => { if (o.isMesh) meshes.push(o) })
  for (const o of meshes) {
    yield
    const m = new Matrix4().multiplyMatrices(base, o.matrixWorld)
    if (o.isInstancedMesh) {
      const list = [], kept = [], q = new Matrix4(), v = new Vector3(), colour = new Color(); if (!o.geometry.boundingSphere) o.geometry.computeBoundingSphere()
      for (let i = 0; i < o.count; i++) { o.getMatrixAt(i, q); q.premultiply(m); v.copy(o.geometry.boundingSphere.center).applyMatrix4(q); if (d(v.toArray()) > .1) { list.push(q.clone()); kept.push(i) } }
      if (!list.length) continue; const c = new InstancedMesh(o.geometry, o.material, list.length); list.forEach((k, i) => c.setMatrixAt(i, k)); if (o.instanceColor) kept.forEach((from, i) => { o.getColorAt(from, colour); c.setColorAt(i, colour) }); c.name = o.name; c.castShadow = o.castShadow; c.receiveShadow = true; out.add(c); continue
    }
    const g = (o.geometry.index ? o.geometry.toNonIndexed() : o.geometry).clone().applyMatrix4(m), names = Object.keys(g.attributes), at = names.map(n => g.attributes[n]), size = at.map(a => a.itemSize), P = names.indexOf('position'), N = names.indexOf('normal'), key = p => p.map(v => Math.round(v * 500)).join()
    // Every group of a mesh with several materials breaks on its own and becomes its own mesh.
    const parts = Array.isArray(o.material) ? o.geometry.groups.map(q => [o.material[q.materialIndex], q.start, Math.min(q.start + q.count, g.attributes.position.count)]) : [[o.material, 0, g.attributes.position.count]]
    for (const [material, start, end] of parts) {
    if (!material) continue
    const res = names.map(() => []), wall = walls.test(o.name || material.name), broken = new Set()
    const lerp = (a, b, t) => a.map((l, i) => l.map((v, j) => v + (b[i][j] - v) * t)), emit = (a, b, c) => { for (const q of [a, b, c]) q.forEach((l, i) => { for (const v of l) res[i].push(v) }) }
    const back = (p, n) => [p[0] - n[0] * thick, p[1], p[2] - n[2] * thick]
    const tri = (a, b, c, depth) => {
      const da = d(a[P]), db = d(b[P]), dc = d(c[P]), len = (p, q) => Math.hypot(p[P][0] - q[P][0], p[P][1] - q[P][1], p[P][2] - q[P][2]), ab = len(a, b), bc = len(b, c), ca = len(c, a), long = Math.max(ab, bc, ca)
      if (long > .7 && depth < 14 && Math.min(da, db, dc) < long + 2.2 && Math.max(da, db, dc) > -long - 2.2) {
        if (long === ab) { const q = lerp(a, b, .5); tri(a, q, c, depth + 1); tri(q, b, c, depth + 1) } else if (long === bc) { const q = lerp(b, c, .5); tri(a, b, q, depth + 1); tri(a, q, c, depth + 1) } else { const q = lerp(c, a, .5); tri(a, b, q, depth + 1); tri(q, b, c, depth + 1) } return
      }
      if (da <= 0 && db <= 0 && dc <= 0) return
      const poly = [], cut = [], v = [a, b, c], e = [da, db, dc]
      for (let i = 0; i < 3; i++) { const j = (i + 1) % 3; if (e[i] > 0) poly.push(v[i]); if (e[i] > 0 !== e[j] > 0) { const q = lerp(v[i], v[j], e[i] / (e[i] - e[j])); poly.push(q); cut.push(q) } }
      for (let i = 2; i < poly.length; i++) emit(poly[0], poly[i - 1], poly[i])
      if (!wall) for (const q of cut) broken.add(key(q[P]))
      const n = a[N]; if (!wall || Math.abs(n[1]) > .3) return
      for (let i = 2; i < poly.length; i++) push(back(poly[0][P], n), back(poly[i][P], n), back(poly[i - 1][P], n), [-n[0], 0, -n[2]])
      if (cut.length === 2) {
        let [p, q] = cut.map(k => k[P]); const x = [q[0] - p[0], q[1] - p[1], q[2] - p[2]], f = [x[1] * n[2] - x[2] * n[1], x[2] * n[0] - x[0] * n[2], x[0] * n[1] - x[1] * n[0]], l = Math.hypot(...f) || 1, w = f.map(k => k / l)
        // the core faces away from the masonry that is left
        const mid = poly.reduce((s, k) => s.map((r, i) => r + k[P][i] / poly.length), [0, 0, 0]), away = (p[0] - mid[0]) * w[0] + (p[1] - mid[1]) * w[1] + (p[2] - mid[2]) * w[2] > 0
        const s = away ? w : w.map(k => -k), A = p, B = q, C = back(q, n), D = back(p, n); if (away) { push(A, D, C, s); push(A, C, B, s) } else { push(A, C, D, s); push(A, B, C, s) }
      }
    }
    const read = i => at.map((a, k) => Array.from({ length: size[k] }, (_, j) => a.getComponent(i, j))) // denormalized, any stride
    for (let i = start; i + 2 < end; i += 3) { if (i % 600 === 0) yield; tri(read(i), read(i + 1), read(i + 2), 0) }
    if (!wall && broken.size) dropSlivers(res, size, P, broken, key)
    if (!res[P].length) continue
    const r = new BufferGeometry(); names.forEach((n, i) => r.setAttribute(n, new BufferAttribute(new Float32Array(res[i]), size[i]))); const c = new Mesh(r, material); c.name = o.name; c.castShadow = o.castShadow; c.receiveShadow = true; out.add(c)
    }
  }
  if (rough.length) { const r = new BufferGeometry(); r.setAttribute('position', new BufferAttribute(new Float32Array(rough), 3)); r.setAttribute('normal', new BufferAttribute(new Float32Array(normal), 3)); r.setAttribute('uv', new BufferAttribute(new Float32Array(tex), 2)); const c = new Mesh(r, core ?? new MeshStandardMaterial({ color: 0x9b8a70, roughness: 1, side: DoubleSide })); c.name = 'core'; c.castShadow = c.receiveShadow = true; out.add(c) }
  return out
}

// Broken ornaments that hang in the air without their wall: small connected pieces touched by the cut.
function dropSlivers(res, size, P, broken, key, limit = 3) {
  const id = new Map(), up = [], find = i => { while (up[i] !== i) i = up[i] = up[up[i]]; return i }, at = [], n = res[P].length / 3
  for (let i = 0; i < n; i++) { const k = key(res[P].slice(i * 3, i * 3 + 3)); if (!id.has(k)) { id.set(k, up.length); up.push(up.length) } at.push(id.get(k)) }
  for (let i = 0; i < n; i += 3) { up[find(at[i + 1])] = find(at[i]); up[find(at[i + 2])] = find(at[i]) }
  const box = new Map(), hit = new Set(); for (const k of broken) if (id.has(k)) hit.add(find(id.get(k)))
  for (let i = 0; i < n; i++) { const r = find(at[i]); if (!hit.has(r)) continue; const b = box.get(r) ?? [1e9, 1e9, 1e9, -1e9, -1e9, -1e9]; for (let j = 0; j < 3; j++) { const v = res[P][i * 3 + j]; b[j] = Math.min(b[j], v); b[j + 3] = Math.max(b[j + 3], v) } box.set(r, b) }
  const bad = new Set([...box].filter(([, b]) => Math.hypot(b[3] - b[0], b[4] - b[1], b[5] - b[2]) < limit).map(([r]) => r)); if (!bad.size) return
  res.forEach((list, a) => { const s = size[a], keep = []; for (let i = 0; i < n; i++) if (!bad.has(find(at[i]))) for (let j = 0; j < s; j++) keep.push(list[i * s + j]); res[a] = keep })
}

/**
 * Height function of a heap made of `cones`, each `[x, z, height, radius, power]`; `power` under 1 gives a round top, over 1 a steep one.
 * Pass it to `debris` and draw your ground with it.
 */
export function heap(cones, { rough = 1 } = {}) {
  return (x, z) => {
    let h = 0; for (const [a, b, top, r, k = 1] of cones) h = Math.max(h, top * Math.max(0, 1 - Math.hypot(x - a, z - b) / r) ** k)
    return h > 0 ? Math.max(0, h + rough * ((noise3(x * .5, 0, z * .5) - .5) * Math.min(1.6, h * .8) + (noise3(x * 1.7, 4, z * 1.7) - .5) * Math.min(.7, h * .5))) : 0
  }
}

/** Broken pieces scattered over a heap. `height(x, z)` is its surface above `ground(x, z)`; `kinds` hold size, count, colours and how flat they lie. */
export function debris(height, [x0, z0, x1, z1], kinds, { seed = 1, ground = () => 0, material, gain = 1 } = {}) {
  const group = new Group(); let a = seed * 7919 | 0; const r = () => { a = a + 0x6d2b79f5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 }
  kinds.forEach(({ size, count, colours, tilt = 1, rough = .32, roughness = .95 }) => {
    const g = new BoxGeometry(1, 1, 1, 2, 1, 1).toNonIndexed(), p = g.attributes.position; for (let i = 0; i < p.count; i++) p.setXYZ(i, ...['x', 'y', 'z'].map((_, a) => { const v = [p.getX(i), p.getY(i), p.getZ(i)]; return v[a] * (1 + (hash(Math.round(v[0] * 9), Math.round(v[1] * 9) + a * 31, Math.round(v[2] * 9)) - .5) * rough * 2) })); g.computeVertexNormals(); for (let i = 0, t = g.attributes.uv; i < t.count; i++) t.setXY(i, t.getX(i) * .8, t.getY(i) * .8)
    const mesh = new InstancedMesh(g, material ?? new MeshStandardMaterial({ roughness }), count), o = new Object3D(), c = new Color(); let n = 0
    for (let t = 0; t < count * 60 && n < count; t++) {
      const x = x0 + (x1 - x0) * r(), z = z0 + (z1 - z0) * r(), h = height(x, z); if (h < .02 || r() > .1 + h * .35) continue
      const s = .5 + r() ** 3 * 1.9; o.position.set(x, ground(x, z) + h + (r() - .3) * size[1] * s, z); o.rotation.set((r() - .5) * 1.9 * tilt, r() * 6.283, (r() - .5) * 1.9 * tilt); o.scale.set(size[0] * s, size[1] * s, size[2] * (.6 + r() * .8)); o.updateMatrix()
      mesh.setMatrixAt(n, o.matrix); mesh.setColorAt(n++, c.set(colours[Math.floor(r() * colours.length)]).multiplyScalar((.7 + r() * .5) * gain))
    }
    mesh.count = n; mesh.castShadow = mesh.receiveShadow = true; group.add(mesh)
  }); return group
}
