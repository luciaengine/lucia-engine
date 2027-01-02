// Random stream, branch growth and round wood shared by trees and shrubs. CPU only.
import * as THREE from 'three'
import {stream, tau} from './random.js'

export {stream, tau}

export const clamp01 = x => Math.max(0, Math.min(1, x))
export const ease = x => THREE.MathUtils.smoothstep(x, 0, 1)

export function skeleton(f, r, footY) {
  const nodes = [], add = (p, parent, dir) => nodes.push({ p, parent, dir, n: 0, pull: new THREE.Vector3() }) - 1
  const stems = f.stems ?? 1
  for (let s = 0; s < stems; s++) {
    const a = r() * 6.28, d = new THREE.Vector3(stems > 1 ? Math.cos(a) * 0.5 : r.range(-0.12, 0.12), 1, stems > 1 ? Math.sin(a) * 0.5 : r.range(-0.12, 0.12)).normalize()
    let last = add(new THREE.Vector3(stems > 1 ? Math.cos(a) * 0.12 : 0, -0.1, stems > 1 ? Math.sin(a) * 0.12 : 0), -1, d)
    for (let y = 0; y < (f.leader ?? f.trunk); y += f.step) {
      d.x += r.range(-1, 1) * f.crook * 0.25; d.z += r.range(-1, 1) * f.crook * 0.25; d.y = 1; d.normalize()
      last = add(nodes[last].p.clone().addScaledVector(d, f.step), last, d.clone())
    }
    // Raise only inverted leaders, before distributing the scaffolds.
    if (footY !== undefined && nodes[2].p.y <= footY) {
      const rise = footY + 0.5 * f.step - nodes[2].p.y
      for (const n of nodes) n.p.y += rise
    }
    // Scaffold limbs, so that the crown opens instead of following one leader.
    const limbsHere = stems > 1 ? 1 : f.up ? 9 : 5, turn = r() * 6.28
    for (let b = 0; b < limbsHere; b++) {
      const az = turn + b * 2.4 + r.range(-0.3, 0.3), rise = f.scaffoldRise ?? (f.up ? 1.6 : r.range(0.45, 1.0)), dir = new THREE.Vector3(Math.cos(az), rise, Math.sin(az)).normalize()
      let at = stems > 1 ? last : f.up ? last - (last < 24 ? Math.round(b * last / 9) : b * 3) : last - b % 3
      if (f.firstFork) at = Math.round(f.firstFork + (last - f.firstFork) * b / limbsHere)
      const plan = f.scaffold?.(dir, b)
      if (plan) at = plan.at
      const count = plan?.steps ?? Math.round(f.crown[0] * r.range(0.45, 0.65) / f.step)
      for (let i = 0; i < count; i++) {
        dir.x += r.range(-1, 1) * f.crook * 0.7; dir.y += r.range(-1, 1) * f.crook * 0.7; dir.z += r.range(-1, 1) * f.crook * 0.7; dir.normalize()
        f.guide?.(dir, nodes[at], plan, (i + 1) / count)
        at = add(nodes[at].p.clone().addScaledVector(dir, f.step), at, dir.clone())
        if (plan) nodes[at].bough = b
      }
    }
  }
  // Attraction points, denser towards the outside so that the crown reads as a shell with light inside.
  let targets = []
  while (targets.length < f.points) {
    const u = new THREE.Vector3(r.range(-1, 1), r.range(-1, 1), r.range(-1, 1)), l = u.length()
    if (l > 1 || r() > 0.25 + l * l) continue
    const lump = 1 + 0.16 * Math.sin(u.x * 5 + f.points) * Math.cos(u.z * 4.2) + 0.1 * Math.sin(u.y * 6)
    if (f.target) targets.push(f.target(u, lump))
    else targets.push(new THREE.Vector3(u.x * f.crown[0] * lump, f.centre + u.y * f.crown[1] * (u.y < 0 ? 0.85 : 1), u.z * f.crown[2] * lump))
  }
  for (let round = 0; round < 90 && targets.length; round++) {
    const live = new Set()
    for (const t of targets) {
      let best = -1, d = (round < 3 ? f.crown[0] : f.reach) ** 2
      for (let i = f.firstFork ?? 0; i < nodes.length; i++) { const e = nodes[i].p.distanceToSquared(t); if (e < d) { d = e; best = i } }
      if (best >= 0) { const n = nodes[best]; n.pull.add(t.clone().sub(n.p).normalize()); n.n++; live.add(best) }
    }
    const fresh = []
    for (const i of live) {
      const n = nodes[i], d = n.pull.clone().normalize().multiplyScalar(0.62).addScaledVector(n.dir, 0.38)
      d.x += r.range(-1, 1) * f.crook; d.y += r.range(-1, 1) * f.crook + (f.up ?? 0); d.z += r.range(-1, 1) * f.crook
      d.normalize(); f.guide?.(d, n); n.pull.set(0, 0, 0); n.n = 0
      // Balanced pulls would sprout the same twig for ever.
      if (n.grown?.some(g => g.dot(d) > 0.82) || n.grown?.length > 2) continue
      ;(n.grown ??= []).push(d)
      fresh.push(add(n.p.clone().addScaledVector(d, f.step), i, d))
    }
    if (!fresh.length) break
    targets = targets.filter(t => !fresh.some(i => nodes[i].p.distanceToSquared(t) < f.kill ** 2))
    if (nodes.length > 5000) break
  }
  return pipeRadii(nodes, f.tip)
}

function pipeRadii(nodes, tip) {
  const area = new Float32Array(nodes.length)
  nodes.forEach(n => { n.kids = [] })
  nodes.forEach((n, i) => { if (n.parent >= 0) nodes[n.parent].kids.push(i) })
  for (let i = nodes.length - 1; i >= 0; i--) {
    if (!area[i]) area[i] = tip ** 2.3
    nodes[i].radius = area[i] ** (1 / 2.3)
    if (nodes[i].parent >= 0) area[nodes[i].parent] += area[i] * 1.02
  }
  return nodes
}

// Outline of an ovate blade as triangles of [across -1..1, along 0..1], for `detail: 'close'`.
const ROWS = [0, 0.07, 0.24, 0.46, 0.7, 0.9, 1], wide = t => t ** 0.62 * (1 - t) ** 0.72 / 0.3956
export const closeBlade = [-1, 1].flatMap(s => ROWS.slice(1).flatMap((t, i) => {
  const a = [0, ROWS[i]], b = [s * wide(ROWS[i]), ROWS[i]], c = [s * wide(t), t], d = [0, t], q = i === 0 ? [a, c, d] : t === 1 ? [a, b, d] : [a, b, c, a, c, d]
  return s > 0 ? q : q.reverse()
}))

/** The same limbs with bends in place of kinks: every piece follows the directions at its ends. */
function bent(nodes, parts) {
  const out = [{ ...nodes[0], along: 0 }], last = new Map([[0, 0]]), v = new THREE.Vector3()
  nodes.forEach((n, i) => {
    if (!i) return
    if (n.parent < 0) { last.set(i, out.push({ ...n, along: 0 }) - 1); return }
    const a = nodes[n.parent], l = a.p.distanceTo(n.p), k = n.radius > 0.012 ? parts : 2, from = a.radius > n.radius * 1.9 ? n.radius * 1.25 : a.radius, start = a.parent < 0 || a.radius > n.radius * 1.9 ? v.copy(n.p).sub(a.p).normalize().clone() : a.dir
    let parent = last.get(n.parent); const along = out[parent].along
    for (let j = 1; j <= k; j++) {
      const t = j / k, t2 = t * t, t3 = t2 * t, p = a.p.clone().multiplyScalar(2 * t3 - 3 * t2 + 1).addScaledVector(start, (t3 - 2 * t2 + t) * l).addScaledVector(n.p, 3 * t2 - 2 * t3).addScaledVector(n.dir, (t3 - t2) * l)
      const dir = a.p.clone().multiplyScalar(6 * t2 - 6 * t).addScaledVector(start, (3 * t2 - 4 * t + 1) * l).addScaledVector(n.p, 6 * t - 6 * t2).addScaledVector(n.dir, (3 * t2 - 2 * t) * l).normalize()
      parent = out.push({ p, dir, parent, radius: from + (n.radius - from) * t, along: along + l * t, kids: [] }) - 1
    }
    last.set(i, parent)
  })
  return out
}

export function limbs(nodes, f, close = false) {
  if (close) nodes = bent(nodes, 4)
  const pos = [], nor = [], uv = [], col = [], c = new THREE.Color(f.bark), flakes = f.flakes?.map(k => new THREE.Color(k)), bark = c.clone(), x = new THREE.Vector3(), z = new THREE.Vector3()
  const ringAt = (n, d, sides) => {
    x.set(1, 0, 0).addScaledVector(d, -d.x); if (x.lengthSq() < 0.05) x.set(0, 0, 1).addScaledVector(d, -d.z)
    x.normalize(); z.crossVectors(x, d)
    return Array.from({ length: sides + 1 }, (_, i) => {
      const a = i / sides * Math.PI * 2, o = x.clone().multiplyScalar(Math.cos(a)).addScaledVector(z, Math.sin(a)), flare = n.p.y < 0.35 ? 1 + (0.35 - n.p.y) * 1.1 : 1
      if (f.ridge) return f.ridge(n, o, i / sides, flare)
      return { p: n.p.clone().addScaledVector(o, n.radius * flare), o, u: i / sides }
    })
  }
  nodes.forEach(n => {
    if (n.parent < 0) return
    const a = nodes[n.parent], sides = f.sides ? f.sides(n) : close ? n.radius > 0.05 ? 18 : n.radius > 0.015 ? 10 : 6 : n.radius > 0.05 ? 10 : n.radius > 0.02 ? 6 : 4, thin = a.radius > n.radius * (f.branchRatio ?? 1.9) ? { ...a, radius: n.radius * 1.25 } : a
    if(!sides)return
    const A = ringAt(thin, a.parent < 0 ? n.dir : a.dir, sides), B = ringAt(n, n.dir, sides)
    // Bark that peels in plates shows several colours side by side.
    const tone = i => { const h = Math.abs(Math.sin(Math.floor(i / 2 + n.p.y * 1.7) * 12.9898 + Math.floor(n.p.y * 2.3 + i * 0.37) * 78.233)) * 43758.5453 % 1; return h < 0.3 ? bark : flakes[Math.floor((h - 0.3) / 0.7001 * flakes.length)] }
    for (let i = 0; i < sides; i++) for (const [q, v] of [[A[i], 0], [A[i + 1], 0], [B[i + 1], 1], [A[i], 0], [B[i + 1], 1], [B[i], 1]]) {
      if (f.ridge) { pos.push(...q.p.toArray()); nor.push(...q.o.toArray()); uv.push(q.u, q.p.y); col.push(...q.color); continue }
      if (close) { pos.push(...q.p.toArray()); nor.push(...q.o.toArray()); uv.push(q.u * Math.max(0.03, n.radius * 6.28), v ? n.along : a.along); if (flakes) c.copy(tone(i)); col.push(c.r, c.g, c.b); continue }
      if (flakes) c.copy(tone(i)); pos.push(...q.p.toArray()); nor.push(...q.o.toArray()); uv.push(q.u * Math.max(0.15, n.radius * 6), q.p.y * 1.0); const k = 0.85 + 0.15 * v; col.push(c.r * k, c.g * k, c.b * k)
    }
  })
  return build(pos, nor, uv, col)
}
export function build(pos, nor, uv, col) {
  const g = new THREE.BufferGeometry()
  g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(nor, 3))
  g.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2)); g.setAttribute('color', new THREE.Float32BufferAttribute(col, 3))
  return g
}
