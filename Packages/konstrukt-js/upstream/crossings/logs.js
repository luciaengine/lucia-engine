import { random, tau, up, vec, xyz } from './geometry.js'

// A trunk and its sawn end use the same irregular perimeter. The shoulder
// protects the cut edge and the foot follows the local soil at each sector.
export function log(model, role, center, topY, radius, ground, seed, info = {}) {
  const stump = role === 'stump'
  const sides = model.full ? (stump ? 20 : 14) : 8
  const bottomY = ground(center) - (stump ? .12 : .21)
  const from = vec(center.x, bottomY, center.z), to = vec(center.x, topY, center.z)
  const bevel = Math.min(stump ? .018 : .009, radius * .12)
  const rings = [[], [], [], []]
  const phase = random(seed + 481) * tau
  for (let k = 0; k < sides; k++) {
    const angle = k * tau / sides + phase
    const radiusAt = radius * (1 + (random(seed + k * 17) - .5) * (stump ? .105 : .026))
    const at = (r, y) => vec(center.x + Math.cos(angle) * r, y, center.z - Math.sin(angle) * r)
    const foot = at(radiusAt * (stump ? 1.08 : 1.02), bottomY)
    foot.y = Math.min(bottomY, ground(foot) - .08)
    rings[0].push(foot)
    rings[1].push(at(radiusAt, bottomY + (topY - bottomY) * .53))
    rings[2].push(at(radiusAt * .99, topY - bevel))
    rings[3].push(at(radiusAt * .99 - bevel, topY))
  }
  const tone = .80 + random(seed + 5) * .32
  const data = { from: xyz(from), to: xyz(to), diameter: radius * 2, groundY: ground(center), ...info }
  const trunk = model.add(role, 'wood', stump ? 0x855536 : 0x98633e, data, batch => {
    batch.cap(rings[0], from, up, true, .64)
    const levels = model.full ? [0, 1, 2, 3] : [0, 3]
    for (let k = 0; k < sides; k++) {
      const j = (k + 1) % sides
      const shade = tone * (.82 + .28 * random(seed + k * 379))
      const uv = k * tau * radius / sides
      for (let n = 1; n < levels.length; n++) {
        const a = rings[levels[n - 1]][k], b = rings[levels[n - 1]][j]
        const c = rings[levels[n]][j], d = rings[levels[n]][k]
        const normal = b.clone().sub(a).cross(d.clone().sub(a)).normalize()
        const depth = uv + tau * radius / sides
        const color = levels[n] === 3 && model.full ? tone * 1.2 : shade
        batch.quad(batch.vertex(a, normal, a.y - bottomY, uv, color),
          batch.vertex(b, normal, b.y - bottomY, depth, color),
          batch.vertex(c, normal, c.y - bottomY, depth, color),
          batch.vertex(d, normal, d.y - bottomY, uv, color))
      }
    }
  })
  if (stump) {
    model.plan.surfaces.push({ id: trunk.id, role: 'stump', points: rings[3].map(xyz) })
    model.plan.footings.push({ id: trunk.id, position: { x: center.x, y: data.groundY, z: center.z }, embed: .12 })
  }
  // Each sawn face has its own UV island. Its slightly off-centre pith and
  // annual rings are stable even if the whole path is translated.
  model.add('cut-end', 'endgrain', 0xd9a96f, { parent: trunk.id, center: xyz(to), diameter: radius * 2 }, batch => {
    const edge = rings[3]
    const pith = to.clone().add(vec(random(seed) - .5, 0, random(seed + 37) - .5).multiplyScalar(radius * .18))
    const scale = .15 / radius
    const point = (p, value) => batch.vertex(p, up, 1 / 6 + (p.x - pith.x) * scale,
      1 / 6 + (p.z - pith.z) * scale, tone * value)
    const centerIndex = point(pith, .84)
    const bands = model.full && stump ? [[.27, .99], [.32, .82], [.60, 1], [.64, .81], [.93, 1.03], [1, .73]] : [[1, .98]]
    let previous
    for (const [fraction, shade] of bands) {
      const surface = edge.map(p => point(pith.clone().lerp(p, fraction), shade))
      for (let i = 0; i < sides; i++) {
        const j = (i + 1) % sides
        if (previous) batch.quad(previous[i], surface[i], surface[j], previous[j])
        else batch.indices.push(centerIndex, surface[i], surface[j])
      }
      previous = surface
    }
  })
  return trunk
}

export function steppingLogs(model, site, options) {
  const { plan } = model
  const { at, ground, length, closed } = site
  const { diameter, spacing, height, heightVariation, sizeVariation, scatter } = options
  const stride = Math.max(spacing, diameter * 1.12)
  const count = Math.max(closed ? 3 : 1, Math.round(length / stride))
  const centers = Array.from({ length: count }, (_, i) => {
    const key = plan.seed * 97 + i * 31
    const station = length * (i + .5 + (random(key + 3) - .5) * .12 * scatter) / count
    const offset = (i % 2 ? -1 : 1) * Math.min(.38, diameter * .82) * scatter * (.58 + .42 * random(key + 9))
    return { point: at(station, offset), station, key }
  })
  plan.steps = centers.map(({ point, station, key }, i) => {
    // Limit each root flare to its own half of the neighbour distance. This
    // also checks the seam of a ring and nonlocal neighbours around a bend.
    let radius = diameter * .5 * (1 + (random(key + 12) - .5) * .65 * sizeVariation)
    for (const { point: other } of centers) {
      if (point === other) continue
      radius = Math.min(radius, .425 * Math.hypot(other.x - point.x, other.z - point.z))
    }
    if (radius < .05) throw new RangeError('Two logs coincide. Reduce the stagger or widen the turn.')
    const level = ground(point)
    let highest = level
    for (let j = 0; j < 12; j++) {
      const a = j * tau / 12
      highest = Math.max(highest, ground({ x: point.x + radius * Math.cos(a), z: point.z + radius * Math.sin(a) }))
    }
    const variation = .65 * Math.sin(i * 1.7 + .13 * plan.seed) + .35 * (random(key + 17) * 2 - 1)
    const top = Math.max(level + height + heightVariation * variation, highest + .05)
    const trunk = log(model, 'stump', point, top, radius, ground, key, { station })
    return { id: trunk.id, station, position: xyz(trunk.to), diameter: radius * 2 }
  })
}
