import { measures } from '../limits.js'
import { BufferGeometry, Float32BufferAttribute, Vector3 } from 'three'

function corners(source) {
  if (!source?.isBufferGeometry) return source
  const g = source.index ? source.toNonIndexed() : source, p = g.getAttribute('position')
  return Array.from({ length: p.count * 3 }, (_, i) => p.getComponent(i / 3 | 0, i % 3))
}

/**
 * Finds the valleys of a roof whose slopes run into or through each other: every sloping line where two of them meet hollow.
 * `source` is a geometry or a flat list of corners, nine numbers per triangle. Returns `{ a, b, n1, n2 }`: both ends and the upward normals of the two slopes.
 * Left out are faces whose normal points up by less than `upward`, triangles below `area` square metres, pieces below `shortest` metres and level creases.
 */
export function findValleys(source, { upward = .25, area = 1.5, touch = .04, shortest = .35 } = {}) {
  const triangles = corners(source)
  if (!triangles || triangles.length % 9) throw new TypeError('findValleys needs triangles, nine numbers each')
  const list = [], lines = new Map(), snap = d => Math.abs(d) < touch ? 0 : d
  for (let i = 0; i < triangles.length; i += 9) {
    const p = [0, 3, 6].map(k => new Vector3(triangles[i + k], triangles[i + k + 1], triangles[i + k + 2])), n = p[1].clone().sub(p[0]).cross(p[2].clone().sub(p[0]))
    if (n.length() / 2 < area) continue
    n.normalize(); if (n.y < 0) n.negate()
    if (n.y > upward && n.y < .995) list.push({ p, n, c: n.dot(p[0]) })
  }
  for (let i = 0; i < list.length; i++) for (let j = i + 1; j < list.length; j++) {
    const A = list[i], B = list[j]; if (A.n.dot(B.n) > .992) continue
    // Each slope has to rise above the other one, otherwise the line is a ridge or a hip
    const da = A.p.map(q => snap(B.n.dot(q) - B.c)), db = B.p.map(q => snap(A.n.dot(q) - A.c))
    if (Math.max(...da) <= 0 || Math.max(...db) <= 0 || Math.min(...da) > 0 || Math.min(...db) > 0) continue
    const t = A.n.clone().cross(B.n).normalize(); if (Math.abs(t.y) < .08) continue
    const span = (p, d) => {
      const s = []
      for (let k = 0; k < 3; k++) { const q = (k + 1) % 3; if (d[k] === 0) s.push(t.dot(p[k])); if (d[k] * d[q] < 0) s.push(t.dot(p[k].clone().lerp(p[q], d[k] / (d[k] - d[q])))) }
      return s.length > 1 ? [Math.min(...s), Math.max(...s)] : null
    }
    const a = span(A.p, da), b = span(B.p, db); if (!a || !b) continue
    const from = Math.max(a[0], b[0]), to = Math.min(a[1], b[1]); if (to - from < .02) continue
    // The triangles of one pair of slopes share a line
    const [ka, kb] = [A, B].map(({ n, c }) => [n.x, n.y, n.z].map(v => Math.round(v * 100)).join() + ',' + Math.round(c * 10)), key = ka + '|' + kb, turned = lines.get(kb + '|' + ka)
    if (turned) { turned.spans.push([-to, -from]); continue } // the same line met from the other slope, where t runs backwards
    if (!lines.has(key)) lines.set(key, { A, B, t, spans: [] })
    lines.get(key).spans.push([from, to])
  }
  return [...lines.values()].flatMap(({ A, B, t, spans }) => {
    const k = A.n.dot(B.n), q = 1 - k * k, o = A.n.clone().multiplyScalar((A.c - B.c * k) / q).addScaledVector(B.n, (B.c - A.c * k) / q), out = []
    for (const s of spans.sort((x, y) => x[0] - y[0])) { const l = out.at(-1); if (l && s[0] <= l[1] + .05) l[1] = Math.max(l[1], s[1]); else out.push([...s]) }
    return out.filter(s => s[1] - s[0] > shortest).map(([x, y]) => ({ a: o.clone().addScaledVector(t, x), b: o.clone().addScaledVector(t, y), n1: A.n, n2: B.n }))
  })
}

/** Faces of sheet-metal gutters in the valleys, four corners each, seen from above: a wing on each slope with a welt along its edge. Metres. */
export function valleyFaces(valleys, { width = .22, lift = .06, welt = .022 } = {}) {
  measures({ width, lift, welt })
  const faces = []
  for (const { a, b, n1, n2 } of valleys) for (const [n, other] of [[n1, n2], [n2, n1]]) {
    const t = b.clone().sub(a).normalize(), d = t.clone().cross(n); if (d.dot(other) < 0) d.negate()
    const at = (p, w, h) => p.clone().addScaledVector(d, w).addScaledVector(n, h)
    const quad = (w0, h0, w1, h1, out) => { const q = [at(a, w0, h0), at(b, w0, h0), at(b, w1, h1), at(a, w1, h1)]; faces.push(q[1].clone().sub(q[0]).cross(q[3].clone().sub(q[0])).dot(out) > 0 ? q : q.reverse()) }
    quad(-.02, lift, width, lift, n)
    if (welt > 0) { const inward = d.clone().negate(); quad(width - .025, lift + welt, width, lift + welt, n); quad(width - .025, lift + welt, width - .025, lift, inward); quad(width, lift + welt, width, lift, d) }
  }
  return faces
}

/** The same gutters as one geometry with U and V in metres. */
export function valleyGutters(valleys, options) {
  const position = [], normal = [], uv = []
  for (const q of valleyFaces(valleys, options)) {
    const u = q[1].clone().sub(q[0]), l = u.length(), v = q[3].clone().sub(q[0]), w = v.length(), n = u.cross(v).normalize(), t = [[0, 0], [l, 0], [l, w], [0, w]]
    for (const i of [0, 1, 2, 0, 2, 3]) { position.push(...q[i].toArray()); normal.push(n.x, n.y, n.z); uv.push(...t[i]) }
  }
  const g = new BufferGeometry()
  for (const [name, list, size] of [['position', position, 3], ['normal', normal, 3], ['uv', uv, 2]]) g.setAttribute(name, new Float32BufferAttribute(list, size))
  return g
}
