import { ShapeUtils, Vector2 } from 'three'
import { random, tau } from '../crossings/geometry.js'
import { noise3 } from '../ruin/index.js'

// A flake is a shallow shell intersecting the dressed stone. Its axes
// lie in the plane of the cut. Where two shells meet, keep the deeper
// one, leaving a sharp ridge. Nothing outside a flake moves on a bed.
export function fracture(seed, flakes, grain = 0) {
  const shells = flakes.map(([x, y, a, b, depth, angle = 0], i) => {
    const cos = Math.cos(angle), sin = Math.sin(angle), key = seed + 421 * i
    const radius = (u, v) => 1 + .198 * (noise3(1.87 * u, 1.87 * v, key) - .5)
      + .052 * (noise3(5.2 * u, 5.2 * v, key + 91) - .5)
    return { x, y, a, b, cos, sin, depth, radius }
  })
  function depth(s, x, y) {
    const dx = x - s.x, dy = y - s.y
    const u = (dx * s.cos + dy * s.sin) / s.a, v = (dy * s.cos - dx * s.sin) / s.b
    const r2 = u * u + v * v
    if (r2 > 1.33) return 0
    const r = Math.sqrt(r2), k = 1 / Math.max(.71, r)
    const q = r / s.radius(u * k, v * k)
    return q >= 1 ? 0 : s.depth * (Math.sqrt(9 - 5 * q * q) - 2)
  }
  function shellAt(x, y) {
    let deepest = 0, shell
    for (const s of shells) {
      const d = depth(s, x, y)
      if (d > deepest) { deepest = d; shell = s }
    }
    return shell
  }
  function loss(x, y) {
    const s = shellAt(x, y), d = s ? depth(s, x, y) : 0
    if (!d && !grain) return 0
    const grit = noise3(x * 31, y * 31, seed + 54) - .5
    return d + Math.min(.009, d * .18) * grit + grain *
      (noise3(x * 6, y * 6, seed) - .5 + .43 * (noise3(x * 13, y * 13, seed + 8) - .5) + .21 * grit)
  }
  // Sample the lip explicitly. A regular lattice alone rounds every
  // intersection into a ramp and shifts the chip at a change of detail.
  function lips(step) {
    const marks = []
    for (const shell of shells) {
      const {x, y, a, b, cos, sin, radius} = shell
      const n = Math.ceil(tau * Math.max(a, b) / (.57 * step))
      marks.push([x, y])
      if (n < 10) continue
      for (let i = 0; i < n; i++) {
        const u = Math.cos(tau * i / n), v = Math.sin(tau * i / n), r = radius(u, v)
        const dx = r * (a * u * cos - b * v * sin), dy = r * (a * u * sin + b * v * cos)
        // Where another chip has taken the lip, track the surviving
        // ridge between the two bowls instead of the hidden ellipse.
        const exposed = t => shellAt(x + t*dx, y + t*dy) === shell
        let t = 1
        if (!exposed(.99999)) {
          let k = 11
          while (k >= 0 && !exposed(k/12)) k--
          if (k < 0) continue
          let lo = k/12, hi = (k+1)/12
          for (let j = 0; j < 9; j++) {
            t = (lo + hi) / 2
            if (exposed(t)) lo = t
            else hi = t
          }
        }
        marks.push([x + t*dx, y + t*dy, .56 * step])
      }
    }
    return marks
  }
  return { loss, lips, shellAt, seed }
}

const turn = (a, b, c) => (b[0]-a[0]) * (c[1]-a[1]) - (b[1]-a[1]) * (c[0]-a[0])
const dot = (a, b, c) => (a[0]-c[0]) * (b[0]-c[0]) + (a[1]-c[1]) * (b[1]-c[1])

// Keep the boundary of the profile and every hole. Inside, split a
// containing triangle and legalise its edges (Lawson flips). Only an
// edge with two neighbours can flip. This lets a millimetre fillet meet
// the face without drawing a row of needles across the entire section.
export function triangulate(rings, relief, marks = []) {
  const points = rings.flat()
  const loops = rings.map(r => r.map(([x, y]) => new Vector2(x, y)))
  const faces = ShapeUtils.triangulateShape(loops[0], loops.slice(1))
    .filter(([a,b,c]) => turn(points[a],points[b],points[c]) > 1e-12)
  // Earcut may bridge two aligned mortises with one long edge, or
  // discard a collinear station. Restore the exact mouths before any
  // edge flips. A complete polygon with h holes has n + 2h - 2 faces.
  const expected = points.length + 2 * rings.length - 4
  if (faces.length < expected) {
    for (let i = 0; i < faces.length && faces.length < expected; i++) {
      const t = faces[i]
      for (let j=0; j<3; j++) {
        const a = t[j], b = t[(j+1)%3], c = t[(j+2)%3], A = points[a], B = points[b]
        const k = points.findIndex((p,q) => q !== c && Math.abs(turn(A,B,p)) < 1e-12 && dot(A,B,p) < -1e-12)
        if (k < 0) continue
        faces[i--] = [a,k,c]
        faces.push([k,b,c])
        break
      }
    }
  }
  if (!relief) return { points, faces }

  const { field, step, fine, lichen = [] } = relief, sites = [...field.lips(step), ...marks]
  // Keep the small areas of crust on the surface itself. Only these
  // patches need enough samples to resolve the scalloped outline.
  for (const [x, y, r] of lichen) {
    const pitch = Math.max(.116 * r, Math.min(.59 * r, .255 * step))
    const n = Math.ceil(1.27 * r / pitch)
    for (let j = -n; j <= n; j++) for (let i = -n; i <= n; i++) {
      const k = field.seed + i * 337 + j * 141
      if (i * i + j * j <= n * n) sites.push([x + pitch * (i + .43 * (random(k) - .5)),
        y + pitch * (j + .43 * (random(k + 17) - .5)), pitch])
    }
  }
  const xs = rings[0].map(p => p[0]), ys = rings[0].map(p => p[1])
  const x0 = Math.min(...xs), x1 = Math.max(...xs), y0 = Math.min(...ys), y1 = Math.max(...ys)
  for (let j = 0; y0 + j * step * .866 < y1; j++) for (let i = 0; x0 + i * step < x1; i++) {
    const k = field.seed + i * 139 + j * 3491
    const x = x0 + step * (i + (j % 2) * .5 + .53 * (random(k) - .5))
    const y = y0 + step * (j * .866 + .53 * (random(k + 29) - .5))
    if (!fine || fine(x,y) || !(i%3 || j%3)) sites.push([x, y])
  }
  const stride = points.length + sites.length, edge = new Map()
  function set(i, a, b, c) {
    faces[i] = [a, b, c]
    edge.set(a * stride + b, i)
    edge.set(b * stride + c, i)
    edge.set(c * stride + a, i)
  }
  function flip(a, b) {
    const i = edge.get(a * stride + b), j = edge.get(b * stride + a)
    if (i === undefined || j === undefined) return
    const c = faces[i][(faces[i].indexOf(a) + 2) % 3], d = faces[j][(faces[j].indexOf(b) + 2) % 3]
    const A = points[a], B = points[b], C = points[c], D = points[d]
    if (turn(C, D, B) <= 1e-10 || turn(D, C, A) <= 1e-10) return
    // Sum of the two opposite angles exceeds pi.
    if (dot(A, B, C) * turn(B, A, D) + dot(B, A, D) * turn(A, B, C) >= -1e-14) return
    edge.delete(a * stride + b)
    edge.delete(b * stride + a)
    set(i, c, d, b)
    set(j, d, c, a)
    flip(c, a); flip(a, d); flip(d, b); flip(b, c)
  }
  faces.forEach(([a, b, c], i) => set(i, a, b, c))
  for (const [a, b, c] of faces) { flip(a, b); flip(b, c); flip(c, a) }

  let start = 0
  function locate(p) {
    let i = start
    for (let walk = 0; i !== undefined && walk < faces.length; walk++) {
      const [a, b, c] = faces[i]
      if (turn(points[a], points[b], p) < 0) i = edge.get(b * stride + a)
      else if (turn(points[b], points[c], p) < 0) i = edge.get(c * stride + b)
      else if (turn(points[c], points[a], p) < 0) i = edge.get(a * stride + c)
      else return i
    }
    // Most interrupted walks end outside. Only search the other
    // triangles if a flute or an aperture actually blocked the path.
    let inside = false
    for (const ring of rings) {
      let a = ring.at(-1)
      for (const b of ring) {
        if ((a[1] > p[1]) !== (b[1] > p[1]) &&
          p[0] < a[0] + (b[0]-a[0]) * (p[1]-a[1]) / (b[1]-a[1])) inside = !inside
        a = b
      }
    }
    if (!inside) return -1
    return faces.findIndex(([a,b,c]) => turn(points[a],points[b],p) >= 0 &&
      turn(points[b],points[c],p) >= 0 && turn(points[c],points[a],p) >= 0)
  }
  for (const [x, y, pitch = step] of sites) {
    const p = [x, y], i = locate(p)
    if (i === -1) continue
    start = i
    const [a, b, c] = faces[i], A = points[a], B = points[b], C = points[c]
    const u = turn(A, B, p), v = turn(B, C, p), w = turn(C, A, p)
    if (Math.min(u, v, w) < 1e-9 ||
      Math.min(dot(A, A, p), dot(B, B, p), dot(C, C, p)) < .116 * pitch * pitch) continue
    const near = (a, b, area) => !edge.has(b * stride + a) &&
      area * area < .074 * pitch * pitch * dot(points[a], points[a], points[b])
    if (near(a, b, u) || near(b, c, v) || near(c, a, w)) continue
    const k = points.push(p) - 1
    set(i, a, b, k)
    set(faces.length, b, c, k)
    set(faces.length, c, a, k)
    flip(a, b); flip(b, c); flip(c, a)
  }
  return { points, faces }
}
