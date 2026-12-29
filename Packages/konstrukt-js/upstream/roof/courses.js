import { measures } from '../limits.js'
import { BufferAttribute, BufferGeometry, Vector3 } from 'three'

/**
 * Turns smooth roof faces into overlapping courses. Every triangle is cut where its texture coordinate v passes a multiple of `course`
 * (metres up the slope); each strip is lifted by `lift` at its lower edge and gets a small upright face there. That face keeps the normal of the roof, otherwise far roofs shimmer. Works on flat and curved roofs.
 */
export function courses(geometry, course, lift = .011) {
  measures({ course }, .0001, 100000)
  measures({ lift })
  if (!(course > 0)) throw new RangeError('courses needs a height above 0')
  if (!geometry.getAttribute('uv')) throw new TypeError('courses needs texture coordinates, V in metres up the slope')
  const g = geometry.index ? geometry.toNonIndexed() : geometry, P = g.getAttribute('position'), N = g.getAttribute('normal'), T = g.getAttribute('uv'), pos = [], nor = [], tex = []
  const read = i => ({ p: new Vector3().fromBufferAttribute(P, i), n: new Vector3().fromBufferAttribute(N, i), u: T.getX(i), v: T.getY(i) })
  const mid = (a, b, v) => { const t = (v - a.v) / (b.v - a.v); return { p: a.p.clone().lerp(b.p, t), n: a.n.clone().lerp(b.n, t).normalize(), u: a.u + (b.u - a.u) * t, v } }
  const cut = (poly, v, up) => { // keeps the part above (up = 1) or below (up = -1) a level
    const out = []
    poly.forEach((a, i) => { const b = poly[(i + 1) % poly.length], x = (a.v - v) * up, y = (b.v - v) * up; if (x >= 0) out.push(a); if (x > 1e-9 && y < -1e-9 || x < -1e-9 && y > 1e-9) out.push(mid(a, b, v)) })
    return out
  }
  const tri = (...c) => { for (const a of c) { pos.push(a.p.x, a.p.y, a.p.z); nor.push(a.n.x, a.n.y, a.n.z); tex.push(a.u, a.v) } }
  for (let i = 0; i < P.count; i += 3) {
    const t = [read(i), read(i + 1), read(i + 2)], lo = Math.min(...t.map(a => a.v)), hi = Math.max(...t.map(a => a.v))
    for (let r = Math.floor(lo / course + 1e-6); r * course < hi - 1e-6; r++) {
      const v0 = r * course, v1 = v0 + course, s = cut(cut(t, v0, 1), v1, -1)
      if (s.length < 3) continue
      const raised = s.map(a => ({ ...a, p: a.p.clone().addScaledVector(a.n, lift * (v1 - a.v) / course) }))
      for (let k = 1; k + 1 < s.length; k++) tri(raised[0], raised[k], raised[k + 1])
      s.forEach((a, k) => { const j = (k + 1) % s.length, b = s[j]; if (Math.abs(a.v - v0) > 1e-7 || Math.abs(b.v - v0) > 1e-7 || a.p.distanceToSquared(b.p) < 1e-10) return
        tri(a, b, raised[j]); tri(a, raised[j], raised[k]) })
    }
  }
  const out = new BufferGeometry(); for (const [k, d, size] of [['position', pos, 3], ['normal', nor, 3], ['uv', tex, 2]]) out.setAttribute(k, new BufferAttribute(new Float32Array(d), size))
  out.computeBoundingSphere(); return out
}
