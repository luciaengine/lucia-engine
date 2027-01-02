import { beam, strand, up, vec, xyz, tau } from '../crossings/geometry.js'
import { frame, piece, place, strut } from '../workshop/mill-parts.js'

export const oak = 0x755039, heart = 0x573e2f, plank = 0x997555, wear = 0xb5916a
export const iron = 0x413b35, rope = 0xaf8a5e, tar = 0x443832

// Colour the contact faces in the same vertex stream as the saw cuts.
// These are persistent stains and polished edges on the construction.
export function finish(m, waterY) {
  const built = m.compile()
  const batches = new Map(built.group.children.map(o => [o.name, o]))
  const p = vec(), seen = new Map()
  for (const part of built.plan.parts) {
    const { role, material, bounds } = part
    const handle = /rail$|grip|latch|pull|cleat|hand-line|sill|threshold|bitt|step|gunwale/.test(role)
    const upright = /post$|pile$|mast$|brace$|hull-rib|fender|stake$/.test(role)
    const wetted = material === 'stone' || /pile$|stage-brace|brushwood|fender|stake$|weir-|hull-rib/.test(role)
    const rub = /ring$|sheave|hoop|bearing|strap|shackle/.test(role)
    if (!handle && !upright && !wetted && !rub) continue
    const { geometry: g, position } = batches.get(material)
    const { position: vertices, color: c, normal } = g.attributes
    let used = seen.get(g)
    if (!used) seen.set(g, used = new Uint8Array(vertices.count))
    const end = (part.triangleStart + part.triangleCount) * 3
    for (let i = part.triangleStart * 3; i < end; i++) {
      const k = g.index.array[i]
      if (used[k]) continue
      used[k] = 1
      p.fromBufferAttribute(vertices, k).add(position)
      const ny = normal.getY(k), grain = Math.sin(p.x * 17 + p.z * 11 + p.y * 8)
      const wet = wetted ? Math.max(0, Math.min(1, (waterY + .31 + .033 * grain - p.y) * 3)) : 0
      const dirt = upright && p.y - bounds.min.y < .058 ? .31 + grain * .057 : 0
      const buff = (handle ? .19 : rub ? .1 : 0) * Math.max(0, ny + .07)
      const scuff = role === 'quay-fender' ? .74 + Math.max(0, 1 - Math.abs(p.y - waterY - .58)) * (.34 + grain * .093) : 1
      const value = (1 - dirt) * (1 - wet * .45) * (1 + buff) * scuff
      c.setXYZ(k, c.getX(k) * value * (1 - wet * .18) + buff * .092,
        c.getY(k) * value + buff * .078, c.getZ(k) * value + buff * .053)
    }
  }
  return built
}

export function measure(value, name, min, max, fallback) {
  if (value === undefined) return fallback
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite ' + name + '.')
  if (value < min || value > max) throw new RangeError('Choose ' + name + ' between ' + min + ' and ' + max + '.')
  return value
}

// A supplied gauge can explicitly mark a dry point. An assumed depth
// is only useful for a height-only survey or a stand-alone construction.
export function gauge(o, site, p, fallback) {
  if (o.waterLevel !== undefined) return measure(o.waterLevel, 'waterLevel', -1e5, 1e5)
  const reading = site?.water ? site.water(p.x, p.z) : fallback
  if (reading === null) throw new RangeError('The gauge is dry. Supply waterLevel or move the survey into the river.')
  return measure(reading, 'waterLevel', -1e5, 1e5)
}

// Longitudinal stations run from the middle of the axis. The positive
// transverse axis points to the right, looking along the survey.
export function axes(points, [min, max]) {
  if (points.length !== 2) throw new RangeError('Use two points along the axis.')
  const [a, b] = points, dx = b.x - a.x, dz = b.z - a.z, length = Math.hypot(dx, dz)
  if (length < min - 1e-6 || length > max + 1e-6)
    throw new RangeError('Choose an axis between ' + min + ' and ' + max + ' m long.')
  const u = vec(dx / length, 0, dz / length), v = vec(-u.z, 0, u.x)
  const at = (x, z, y = 0) => vec((a.x + b.x) / 2 + x * u.x + z * v.x, y, (a.z + b.z) / 2 + x * u.z + z * v.z)
  return { length, u, v, at }
}

export function timber(m, role, a, b, w, h, across, color = oak, info, bevel = .005) {
  return beam(m, role, 'wood', color, a, b, w, h, { across, info, bevel })
}

export function bar(m, role, a, b, dia, material = 'metal', color = iron, info, sides = 8) {
  return strand(m, role, color, [a, b], dia, { material, stripe: material === 'rope', info, sides: m.full ? sides : 5 })
}

// Outward faces on closed polyhedra. Each course owns its end grain.
export function face(batch, points, normal, tone = 1, grain) {
  const [p, q, r] = points
  const n = q.clone().sub(p).cross(r.clone().sub(p)).normalize()
  const back = n.dot(normal) < 0
  if (back) n.negate()
  const u = grain ? grain.clone().projectOnPlane(n).normalize() : q.clone().sub(p).normalize()
  const v = n.clone().cross(u)
  const ids = points.map(t => {
    const d = t.clone().sub(p)
    return batch.vertex(t, n, d.dot(u), d.dot(v), tone)
  })
  for (let i = 2; i < ids.length; i++) batch.indices.push(ids[0], ids[back ? i : i - 1], ids[back ? i - 1 : i])
}

// A bored section, with a matching number of vertices on the outside
// and in the eye. Both outlines are counterclockwise in the cutting plane.
export function collar(m, role, material, color, plane, outer, inner, from, to) {
  const section = (p, t) => place(plane, ...p, t)
  const { n } = plane
  const p = t => xyz(section([0, 0], t))
  return m.add(role, material, color, { from: p(from), to: p(to) }, batch => {
    const rim = (q, t) => q.map(a => section(a, t))
    const a = rim(outer, from), b = rim(outer, to), c = rim(inner, from), d = rim(inner, to)
    for (let i = 0; i < outer.length; i++) {
      const j = (i + 1) % outer.length
      const out = a[j].clone().sub(a[i]).cross(n)
      face(batch, [a[i], a[j], b[j], b[i]], out)
      face(batch, [c[i], c[j], d[j], d[i]], out.negate(), .62)
      face(batch, [b[i], b[j], d[j], d[i]], n)
      face(batch, [a[i], a[j], c[j], c[i]], n.clone().negate(), .76)
    }
  })
}

export function knee(m, role, plane, a, b, size, depth, bounds, color = oak, info) {
  const outline = strut(a, b, size, bounds)
  return piece(m, role, 'wood', color, plane, outline, depth / 2, -depth / 2, {
    grain: Math.atan2(b[1] - a[1], b[0] - a[0]), info
  })
}

// A forged eye, with a round or oblong clear opening. Parallel transport
// closes the last link at the first one without an end cap.
export function eye(m, role, center, a, b, r, dia, length = r, info) {
  const n = m.full ? (role === 'mooring-ring' ? 24 : 12) : 7
  const path = Array.from({ length: n + 1 }, (_, i) => center.clone()
    .addScaledVector(a, length * Math.cos(tau * (i % n) / n)).addScaledVector(b, r * Math.sin(tau * (i % n) / n)))
  return strand(m, role, iron, path, dia, { material: 'metal', sides: m.full ? 6 : 4, stripe: false,
    closed: true, radial: a.clone().cross(b).normalize(), startSocket: b, endSocket: b, info: { center: xyz(center), ...info } })
}

// A hand winch between cheeks. The standing line leaves the drum on
// its upper tangent and wraps over the sheave to the plumb fall.
export function derrick(m, origin, out, height, reach, drop, moving = false) {
  const side = up.clone().cross(out), at = (x, y, d = 0) =>
    origin.clone().addScaledVector(out, x).addScaledVector(up, y).addScaledVector(side, d)
  const timberAt = (role, x, y, X, Y, w, h, color = oak) =>
    timber(m, role, at(x, y), at(X, Y), w, h, side, color)
  const y = height - .16, drum = .94
  timberAt('hoist-sole', -.44, .09, .43, .09, .44, .18, heart)
  timberAt('hoist-mast', 0, .18, 0, y - .1, .24, .24)
  timberAt('hoist-jib', -.18, y, reach - .16, y, .21, .2, plank)
  const plane = frame(origin, out, up, side.clone().negate())
  knee(m, 'hoist-brace', plane, [.12, 1.18], [reach - .36, y - .1], .15, .16,
    [.12, reach - .17, .18, y - .1], heart)
  for (const sign of [-1, 1]) {
    const d = sign * .143
    timber(m, 'sheave-cheek', at(reach - .46, y, d), at(reach + .09, y, d), .076, .17, side, heart)
    timber(m, 'winch-cheek', at(-.5, drum, d), at(.12, drum, d), .046, .17, side, plank)
  }
  const pulley = (name, x, h, r) => {
    const info = moving ? { pulley: name } : {}
    bar(m, name, at(x, h, -.102), at(x, h, .102), r * 2, 'wood', heart, info, 16)
    bar(m, 'hoist-pin', at(x, h, -.202), at(x, h, .202), .058)
    if (m.full) for (const sign of [-1, 1])
      bar(m, 'pulley-flange', at(x, h, sign * .034), at(x, h, sign * .054), r * 2 + .05, 'wood', plank, info, 16)
  }
  pulley('sheave', reach, y, .13)
  pulley('windlass', -.34, drum, .125)
  // Run over a second cheeked sheave at the heel of the jib.
  pulley('heel-sheave', -.34, y, .13)
  for (const s of [-1, 1])
    timber(m, 'sheave-cheek', at(-.59, y, s * .143), at(.12, y, s * .143), .076, .17, side, heart)
  const arc = (x, a) => Array.from({ length: m.full ? 7 : 3 }, (_, i) => {
    const t = a - Math.PI / 2 * i / (m.full ? 6 : 2)
    return at(x + .146 * Math.cos(t), y + .146 * Math.sin(t))
  })
  const hook = at(reach + .146, y - drop)
  const line = [at(-.481, drum), ...arc(-.34, Math.PI), ...arc(reach, Math.PI / 2)]
  if (moving) {
    // At the tangent both sections share the same ring and no cap.
    // Only the vertical length changes as the basket travels.
    const tangent = up.clone().negate()
    const ropeFrame = { radial: side, closed: true, stripe: false }
    strand(m, 'hoist-line', rope, line, .032, { ...ropeFrame, endSocket: tangent })
    strand(m, 'hoist-fall', rope, [line.at(-1), hook], .032, { ...ropeFrame, startSocket: tangent })
  } else strand(m, 'hoist-line', rope, [...line, hook], .032)
  eye(m, 'hoist-eye', hook.clone().addScaledVector(up, -.069), out, up, .068, .025)
  bar(m, 'winch-crank', at(-.34, drum, .202), at(-.49, drum - .23, .202), .04)
  bar(m, 'winch-grip', at(-.49, drum - .23, .202), at(-.49, drum - .23, .418), .054, 'wood', wear)
  if (m.full) {
    for (const x of [-.09, reach - .28]) {
      for (const d of [-.181, .181]) bar(m, 'hoist-peg', at(x, y, d - .01), at(x, y, d + .01), .039)
    }
    for (let i = 0; i < 2; i++) {
      const along = i * .034 - .034
      const turns = Array.from({length: 17}, (_, j) => at(-.34 + .141 * Math.cos(tau * j / 16),
        drum + .141 * Math.sin(tau * j / 16), along + .034 * j / 16))
      strand(m, 'winch-lay', rope, turns, .032, { sides: 5 })
    }
  }
  const jib = { base: xyz(origin), sheave: xyz(at(reach, y)), hook: xyz(hook.clone().addScaledVector(up, -.137)) }
  if (moving) Object.assign(jib, { axis: xyz(side), drum: xyz(at(-.34, drum)), heel: xyz(at(-.34, y)),
    fall: xyz(line.at(-1)), drumRadius: .141, sheaveRadius: .146 })
  return jib
}
