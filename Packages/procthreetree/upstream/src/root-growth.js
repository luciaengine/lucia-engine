import { Color, MathUtils, Quaternion, Vector3 } from 'three'
import { assetCatalog } from './catalog.js'
import { woodlandCrowns } from './plants/woodlands.js'
import { random } from './rules.js'
import { surface } from './junction.js'
import { finAngle } from './trunk-base.js'

const { clamp, smoothstep } = MathUtils
const { sin, cos, PI, abs, min, max } = Math
const up = new Vector3(0, 1, 0)
const radial = (a) => new Vector3(cos(a), 0, sin(a))

// Structural root traits are independent of the leaf/bark donor. Numbers are
// modelling ratios relative to the current stem radius, not measured biology.
//             first-order axes, reach, basal half-width, crest, fork rate
const traits = {
  lateral: [9, 6.2, 0.34, 1.15, 0.67],
  heart: [8, 5.6, 0.44, 1.33, 0.72],
  plate: [12, 8.6, 0.26, 0.92, 0.85],
  spreading: [10, 8.2, 0.35, 1.08, 0.8],
  sinker: [7, 5.7, 0.33, 1.03, 0.54],
  buttress: [7, 7.5, 0.25, 2.65, 0.63],
  fibrous: [26, 4.1, 0.085, 0.81, 0.24],
  stilt: [12, 3.7, 0.13, 0.82, 0.26],
  breathing: [13, 7.8, 0.15, 0.54, 0.86],
  knees: [10, 6.5, 0.3, 1.54, 0.72],
  aerial: [10, 8.8, 0.39, 1.6, 0.88],
  shrub: [7, 5.6, 0.24, 0.81, 0.69],
}
export const rootTypes = {
  lateral: 'Branching laterals',
  heart: 'Heart roots',
  plate: 'Shallow plate',
  spreading: 'Spreading laterals',
  sinker: 'Lateral and sinker roots',
  buttress: 'Buttress roots',
  fibrous: 'Fibrous fan',
  stilt: 'Stilt roots',
  breathing: 'Breathing roots',
  knees: 'Cypress knees',
  aerial: 'Aerial props',
  shrub: 'Shrub crown',
}
export function rootType(species) {
  const ref = assetCatalog.find((a) => a.name === species)
  if (!ref || (!ref.isTree && ref.kind !== 'shrub')) return null
  if (ref.kind === 'shrub') return 'shrub'
  const genus = ref.botanicalName.split(' ')[0]
  if (['Rhizophora', 'Socratea', 'Iriartea'].includes(genus)) return 'stilt'
  if (genus === 'Avicennia') return 'breathing'
  if (species === 'Bald Cypress') return 'knees'
  if (species === 'Indian Banyan') return 'aerial'
  if (
    ['frond', 'pleated', 'paddle', 'sword', 'fern'].includes(ref.shape) ||
    /Palm|Tree Fern/.test(ref.type)
  )
    return 'fibrous'
  if (
    woodlandCrowns[species]?.buttress ||
    ref.traits.some((t) => t === 'buttress' || t === 'buttressed') ||
    species === 'Ceiba insignis'
  )
    return 'buttress'
  if (
    ['Picea', 'Tsuga', 'Betula', 'Populus', 'Larix', 'Sequoia', 'Sequoiadendron', 'Abies'].includes(
      genus,
    )
  )
    return 'plate'
  if (
    ['Salix', 'Acer', 'Ulmus', 'Eucalyptus', 'Melaleuca', 'Ficus', 'Corymbia', 'Laguncularia'].includes(
      genus,
    )
  )
    return 'spreading'
  if (['Pinus', 'Acacia', 'Prosopis', 'Vachellia', 'Adansonia', 'Cedrus'].includes(genus))
    return 'sinker'
  if (['Quercus', 'Fagus', 'Castanea', 'Tilia', 'Juglans', 'Fraxinus'].includes(genus)) return 'heart'
  return 'lateral'
}

// Sink each column of the flare into its own sector. Falloff is proportional
// to the local rise so steep uphill sections do not invert the next ring.
export function seatCollar(site, point, t, r, height) {
  if (t > 0.4) return
  const y = site.height(point.x, point.z)
  const fade = 1 - smoothstep(t * height, 0, max(2.8 * r, abs(y) * 2.2))
  point.y = t === 0 ? y : point.y + y * fade * (1 - smoothstep(t, 0.26, 0.4))
}

// Preserve the authored arched, vertical and pendant root forms. Only the
// grounded ends are constrained. A knee or a breathing spike moves as a unit.
export function seatSpecialRoot(site, points, role, radius) {
  const foot = role === 'down' ? points.at(-1) : points[0]
  const delta = site.height(foot.x, foot.z) - foot.y - 0.16 * radius
  for (let i = 0; i < points.length; i++) {
    const t = i / (points.length - 1)
    const p = (points[i] = points[i].clone())
    p.y += delta * (role === 'up' ? 1 : role === 'down' ? t ** 2 : (1 - t) ** 2)
    if (role !== 'up' && i && i < points.length - 1)
      p.y = max(p.y, site.height(p.x, p.z) + radius * 0.24)
    site.extent = max(site.extent, p.length() + radius)
  }
}

// A short, deterministic search follows the downhill load and the contour
// of obstructions. Reversing into the stem and turning sharply have a cost.
// Vertical ledges get explicit top, face and foot stations in the sweep.
function route(site, start, angle, length, width, steps, phase) {
  const path = [start.clone()]
  let direction = angle
  const stride = length / steps
  const y = site.height
  let limit = steps
  for (let i = 1; i <= limit; i++) {
    const t = i / steps,
      prev = path.at(-1)
    const downslope = site.gx * sin(angle) - site.gz * cos(angle)
    const trend =
      angle +
      0.37 * sin(6 * t + phase) +
      0.21 * sin(13 * t - phase) +
      0.15 * sin(23 * t + phase) +
      0.31 * t * clamp(downslope, -1, 1)
    const inertia = direction * 0.57 + trend * 0.43
    let best = Infinity,
      next
    for (const a of [
      inertia,
      trend,
      inertia - 0.31,
      inertia + 0.31,
      inertia - 0.65,
      inertia + 0.65,
      inertia - 1,
      inertia + 1,
    ]) {
      if (abs(a - angle) > 1.25) continue
      const dx = cos(a) * stride,
        dz = sin(a) * stride
      const x = prev.x + dx,
        z = prev.z + dz,
        h = y(x, z)
      const extra = h - prev.y - site.gx * dx - site.gz * dz
      const probe = y(x + dx, z + dz) - h - site.gx * dx - site.gz * dz
      const resistance = (v) => min(2.4, abs(v) / (stride + 0.35 * width)) * (v > 0 ? 1.35 : 0.23)
      // Prefer a seam between rocks to an exposed crest. Never grant
      // unlimited attraction to a deep crack or vertical wall.
      const gap = width * 0.82
      const hollow = clamp(
        (y(x - gap * sin(a), z + gap * cos(a)) + y(x + gap * sin(a), z - gap * cos(a)) - 2 * h) /
          (2 * gap),
        -0.55,
        0.8,
      )
      const cost =
        resistance(extra) +
        resistance(probe) * 0.54 +
        0.48 * (a - trend) ** 2 +
        0.83 * (a - direction) ** 2 -
        0.38 * hollow
      if (cost < best) {
        best = cost
        next = { x, z, h, a }
      }
    }
    direction = next.a
    const p = new Vector3(next.x, next.h, next.z)
    // At an edge localise the discontinuity instead of bridging the drop
    // with a diagonal triangle. Stations stay on the exposed side of the wall.
    if (abs(p.y - prev.y) > 2 * stride) {
      let low = prev.y < p.y ? prev.clone() : p.clone(),
        high = prev.y < p.y ? p.clone() : prev.clone()
      for (let k = 0; k < 9; k++) {
        const mid = low.clone().lerp(high, 0.5)
        const level = y(mid.x, mid.z)
        if (level > mid.y) high = mid.setY(level)
        else low = mid.setY(level)
      }
      if (high.y - low.y > stride) {
        const edge = low.clone().sub(high).setY(0).normalize()
        const bevel = min((high.y - low.y) * 0.27, stride * 0.48, width * 0.58)
        const wall = [high.clone().addScaledVector(edge, -bevel * 0.65)]
        // Trace the contour of the wall at successive heights. Search
        // across the edge at each step, so a descending root can curve on
        // a vertical face without cutting through the corner.
        const drop = high.y - low.y
        const rows = clamp(Math.ceil((drop / stride) * 1.7), 3, 18)
        const side = edge.clone().cross(up)
        for (let j = 1; j < rows; j++) {
          const f = j / rows
          const h = high.y - drop * f
          const drift =
            sin(PI * f) *
            min(drop * 0.21, 1.4 * stride) *
            (0.84 * sin(3.6 * f + phase) + 0.19 * cos(6 * f - phase))
          const v = high.clone().addScaledVector(side, drift).setY(h)
          const back = min(drop * 0.63, 5 * stride + width)
          const surface = site.wall(v, edge, 1.5 * stride, back)
          if (surface && surface.y > site.floor(surface.x, surface.z)) {
            // Ease away from severe undercuts towards the soil. On
            // convex stone the centreline follows the side all the way.
            const offset = surface.clone().sub(v).dot(edge)
            v.addScaledVector(edge, offset * (1 - smoothstep(f, 0.73, 1)))
          }
          wall.push(v.addScaledVector(edge, 0.1 * bevel))
        }
        wall.push(low.clone().addScaledVector(edge, bevel * 1.2))
        if (p.y > prev.y) wall.reverse()
        // Eliminate backtracking when a sample is almost on the edge.
        for (const q of wall) {
          const u = ((q.x - prev.x) * cos(direction) + (q.z - prev.z) * sin(direction)) / stride
          if ((u > 0 && u < 1) || (q.y > low.y && q.y < high.y)) path.push(q)
        }
      }
    }
    path.push(p)
    // A root reaching an exposed edge needs a few extra stations to
    // anchor in soil. Bound the search on an arbitrarily wide platform.
    if (i === limit && i < steps * 1.45 && p.y > site.floor(p.x, p.z) + width * 0.08) limit += 3
  }
  // Round hard turns over a finite root radius. Preserve the first and
  // last stations and re-seat smooth spans on the measured terrain.
  const result = [path[0]]
  for (let i = 1; i < path.length - 1; i++) {
    const a = path[i - 1],
      b = path[i],
      c = path[i + 1]
    const before = b.clone().sub(a),
      after = c.clone().sub(b)
    const bend = before.clone().normalize().dot(after.clone().normalize())
    if (bend < 0.88) {
      for (const q of [b.clone().lerp(a, 0.27), b.clone().lerp(c, 0.27)]) {
        const h = y(q.x, q.z)
        if (abs(h - q.y) < width * 0.55) q.y = h
        result.push(q)
      }
    } else {
      const q = b.clone().multiplyScalar(0.6).addScaledVector(a, 0.2).addScaledVector(c, 0.2)
      const h = y(q.x, q.z)
      result.push(abs(h - q.y) < width * 0.55 ? q.setY(h) : b)
    }
  }
  result.push(path.at(-1))
  // Round across a few stations at each sharp change of grade. The
  // centreline may bridge a small hollow, but cannot sink through a lip.
  for (let pass = 0; pass < 4; pass++) {
    const prev = result.slice()
    for (let i = 1; i < prev.length - 1; i++) {
      const b = prev[i],
        q = b
          .clone()
          .multiplyScalar(0.5)
          .addScaledVector(prev[i - 1], 0.25)
          .addScaledVector(prev[i + 1], 0.25)
      const level = y(q.x, q.z)
      if (level > q.y + width * 0.32) {
        // Under the rim the vertical probe sees the top of the rock.
        // Stay on the measured side without snapping back onto its top.
        if (y(b.x, b.z) <= b.y + width * 0.32) continue
        q.y = max(site.floor(q.x, q.z), q.y)
      } else q.y = max(level, min(q.y, b.y + width * 0.48))
      result[i] = q
    }
  }
  // Averaging stations cuts into convex stone. A vertical height correction
  // would move a root from the underside of a lip all the way to its top.
  // Keep the rounded trajectory, correcting only the local surface contact.
  for (let i = 1; i < result.length - 1; i++) {
    const p = result[i]
    if (p.y <= site.floor(p.x, p.z) || p.y >= y(p.x, p.z) - 1e-6) continue
    const q = site.closest(p, stride + width)
    if (q && q.y > site.floor(q.x, q.z)) p.copy(q)
  }
  return result
}

export function growSiteRoots(p, site, trunk, grids, links, joints, caps, bearings) {
  const type = rootType(p.species) ?? 'lateral'
  const [count, span, thickness, crest, forkRate] = traits[type]
  const { reach, exposure, branching } = site.settings
  const { wood, sides: columns } = trunk
  const species = assetCatalog.find((a) => a.name === p.species)
  const rng = random(p.seed ^ 0x53bf5131 ^ Math.imul(species?.id ?? 0, 0x45d9f3b))
  const r = p.radius,
    close = p.detail === 'closeup'
  const rim = Array.from({ length: columns }, (_, j) => new Vector3().fromArray(wood.pos, 3 * j).setY(0))
  // Continue the actual radial ridges of a fluted tree at ground level.
  // A regular fan offset from the trunk fins would make two sets of roots.
  const fins =
    type === 'buttress'
      ? rim
          .filter((v, j) => {
            const length = v.length()
            return (
              length > r * 1.75 &&
              length > rim[(j + columns - 1) % columns].length() &&
              length >= rim[(j + 1) % columns].length()
            )
          })
          .sort((a, b) => b.lengthSq() - a.lengthSq())
          .slice(0, count)
      : []
  // Buttressed trunks crowd their columns onto the fins.
  const azimuth = (a) => (trunk.plank ? finAngle(a, 0) : a)
  const phase = bearings[0].angle
  // Apportion the circumference unequally. Larger sectors support thicker
  // roots, alongside small roots that emerge in clusters.
  const gaps = Array.from({ length: count }, () => 0.46 + 1.14 * rng())
  const turn = (2 * PI) / gaps.reduce((s, v) => s + v, 0)
  let angleAt = phase
  const colour = new Color()
  let forks = 0,
    anchors = 0
  function trace(path, width, order, grain, angle, foot) {
    const segments = path.length - 1
    const sides = order ? 8 : close ? 16 : 12
    const first = wood.count
    const grid = grids.length / 3
    grids.push(segments, sides, order ? 2 : 1)
    links.push(-1, 0, 0)
    const distances = [0]
    for (let i = 1; i <= segments; i++)
      distances.push(distances[i - 1] + path[i].distanceTo(path[i - 1]))
    const total = max(1e-6, distances.at(-1))
    const sections = [],
      blends = []
    let lastAcross, lastTangent
    const transport = new Quaternion()
    const buriedAt = (order ? 0.46 : 0.45) + 0.13 * sin(grain) + 0.18 * exposure
    let descent = 0
    for (let i = 0; i <= segments; i++) {
      const point = path[i],
        d = distances[i],
        t = d / total
      const tangent = path[min(i + 1, segments)]
        .clone()
        .sub(path[max(0, i - 1)])
        .normalize()
      if (!tangent.lengthSq()) tangent.copy(lastTangent ?? radial(angle))
      let across = tangent.clone().cross(up)
      if (across.lengthSq() < 1e-9) across = lastAcross?.clone() ?? radial(angle).cross(up)
      across.normalize()
      const flare = order ? 0 : 1 - smoothstep(d, 0.12 * r, foot + 1.3 * r)
      const w =
        width *
        (1 + 0.65 * flare) *
        (1 - 0.67 * t) *
        (0.045 + 0.955 * (1 - t ** 5)) *
        (1 + 0.111 * sin(t * 14 + grain) + 0.055 * cos(t * 28 + grain))
      // Tilt the whole section on cross-slopes. Limit the derivative on
      // ledges so the inside and outside of a root cannot exchange places.
      const crossSlope =
        (site.height(point.x + w * across.x, point.z + w * across.z) -
          site.height(point.x - w * across.x, point.z - w * across.z)) /
        (2 * w)
      across.y = clamp(crossSlope, -1.8, 1.8) * (1 - smoothstep(abs(tangent.y), 0.68, 0.96))
      // Parallel transport around sharp bends. A world-up frame flips
      // by half a turn when a root travels straight down a wall.
      if (lastAcross) {
        const carried = lastAcross
          .clone()
          .applyQuaternion(transport.setFromUnitVectors(lastTangent, tangent))
        if (across.dot(carried) < 0) across.negate()
        across.normalize().lerp(carried, 0.36 + 0.64 * smoothstep(abs(tangent.y), 0.52, 0.91))
      }
      across.addScaledVector(tangent, -across.dot(tangent)).normalize()
      lastAcross = across
      lastTangent = tangent
      const normal = across.clone().cross(tangent).normalize()
      const ridge = order ? 1 : crest + (type === 'buttress' ? 5 : 1.28) * flare
      const rock = smoothstep(point.y - site.floor(point.x, point.z), 0, width * 0.76)
      if (rock > 0.4) descent = d
      // Round exposed runs over rock. In soil the lower half sinks first,
      // then the crest rolls below grade at a different point per root.
      const above = (0.28 + exposure * 0.69 + 0.17 * rock) * (1 - 0.58 * smoothstep(t, 0.7, 1))
      const depth = type === 'sinker' ? 1.36 : type === 'heart' ? 0.93 : 0.58
      const landed =
        descent > 0 ? smoothstep(d - descent, width * 0.65, width * (3 + 6 * exposure + sin(grain))) : 0
      const sink =
        (1 - rock) *
        width *
        (depth * (descent > 0 ? landed : smoothstep(t, buriedAt, 1)) +
          (0.38 - 0.32 * exposure + 0.092 * sin(t * 14 + grain)) * smoothstep(d, 0, foot + r))
      const inlet = i === 0 ? 0.47 : 1
      const center = point.clone().addScaledVector(normal, 0.38 * w * inlet * rock - sink)
      const top = point.clone().addScaledVector(normal, w * inlet * (ridge * above + 0.38 * rock) - sink)
      sections.push({ center, w, exposed: top.y > site.floor(top.x, top.z) + 0.15 * w })
      const pos = new Vector3(),
        n = new Vector3()
      for (let j = 0; j <= sides; j++) {
        const u = j / sides,
          a = u * PI * 2
        const bump = 1 + 0.047 * sin(3 * a + 6 * t + grain) + 0.026 * cos(5 * a - 11 * t)
        const side = -sin(a) * w * inlet * bump
        const rise = -cos(a)
        const lift = w * inlet * bump * (rise > 0 ? rise * ridge * above : rise * 0.62)
        pos.copy(center).addScaledVector(across, side).addScaledVector(normal, lift)
        n.copy(across).multiplyScalar(-sin(a)).addScaledVector(normal, rise).normalize()
        const shade = (0.63 + 0.31 * rise) * (1 - 0.23 * t)
        colour.setRGB(shade, shade * 0.94, shade * 0.85)
        if (!order && d < foot + r) {
          // Interpolate the UV seam into the trunk grain at the actual azimuth.
          const col =
            (columns *
              azimuth(
                -angle +
                  Math.atan2(
                    sin(angle - Math.atan2(pos.z, pos.x)),
                    cos(angle - Math.atan2(pos.z, pos.x)),
                  ),
              )) /
            (2 * PI)
          let row = 0
          const heightAt = (k) => surface(trunk, k, col).pos.y
          const last = trunk.path.length - 2
          while (row < last - 1 && heightAt(row + 1) < pos.y) row++
          const low = heightAt(row)
          row += clamp((pos.y - low) / max(1e-5, heightAt(row + 1) - low), 0, 0.999)
          const base = surface(trunk, row, col)
          const mix = 1 - smoothstep(pos.distanceTo(base.pos) / r, 0.07, 0.77)
          const uv = surface(trunk, row, col, true)
          joints.push(wood.count, uv.u, uv.v, mix)
          colour.lerp(new Color().setRGB(base.tint.x, base.tint.y, base.tint.z), mix)
          blends.push([wood.count, base.normal, mix])
        }
        const b = wood.count
        wood.vertex(pos, n, u + grain, d / p.barkScale + grain, colour)
        if (i && j) wood.quad(b - sides - 2, b - sides - 1, b, b - 1)
        site.extent = max(site.extent, pos.length())
      }
    }
    // Derivatives include the taper and terrain, and share the wrap normal.
    const at = (i, j, v) => v.fromArray(wood.pos, 3 * (first + i * (sides + 1) + j))
    const a = new Vector3(),
      b = new Vector3(),
      c = new Vector3(),
      n = new Vector3()
    for (let i = 0; i <= segments; i++)
      for (let j = 0; j <= sides; j++) {
        const k = first + i * (sides + 1) + j
        const around = at(i, (j + 1) % sides, a).sub(at(i, (j + sides - 1) % sides, b))
        const along = at(min(i + 1, segments), j, c).sub(at(max(0, i - 1), j, b))
        const face = around.cross(along)
        if (face.lengthSq() > 1e-18) {
          if (face.dot(n.fromArray(wood.nor, k * 3)) < 0) face.negate()
          face.normalize().toArray(wood.nor, k * 3)
        }
      }
    for (const [k, normal, mix] of blends)
      n.fromArray(wood.nor, k * 3)
        .lerp(normal, mix)
        .normalize()
        .toArray(wood.nor, k * 3)
    caps[grid] = 1
    const end = first + segments * (sides + 1)
    for (let i = 1; i < sides - 1; i++) wood.tri(end, end + i, end + i + 1)
    if (site.rootBuds) site.rootBuds[grid] = sections.buds = [0, segments]
    return sections
  }

  for (let i = 0; i < count; i++) {
    // Sample the stem's anchor field at this species' natural spacing.
    // Preserve the load and flare asymmetry from the native growth pass.
    const fin = fins[i]
    const aim = fin ? Math.atan2(fin.z, fin.x) : angleAt
    angleAt += gaps[i] * turn
    let nearest = PI,
      load = 1
    for (const b of bearings) {
      const turn = Math.atan2(sin(b.angle - aim), cos(b.angle - aim))
      if (abs(turn) < abs(nearest)) {
        nearest = turn
        load = clamp(b.span / (r * (1.72 + p.flare)), 0.7, 1.6)
      }
    }
    const azimuth = fin ? aim : aim + clamp(nearest, -PI / count, PI / count) * 0.3
    const dir = radial(azimuth)
    let foot = r,
      score = -Infinity
    for (const v of rim) {
      const size = v.length(),
        align = dir.dot(v) / max(0.0001, size)
      const value = size + 8 * r * (align - 1)
      if (align > 0.94 && value > score) {
        score = value
        foot = size
      }
    }
    const start = dir.clone().multiplyScalar(min(foot * 0.38, r * 0.48))
    start.y = site.height(start.x, start.z)
    const space = ((gaps[i] + gaps[(i + count - 1) % count]) * turn * count) / (4 * PI)
    const rank = clamp(0.5 * space + 0.75 * rng() - 0.3, 0.17, 1.04)
    const length =
      foot +
      r *
        span *
        reach *
        (0.32 + 0.58 * rank + 0.36 * rng()) *
        (0.39 + 0.61 * load) *
        (1 + 0.3 * (p.surfaceRoots ?? 0))
    const width = r * thickness * (0.29 + 0.64 * rank) * (0.88 + p.flare * 0.13) * Math.sqrt(load)
    const grain = rng() * 2 * PI
    const path = route(site, start, azimuth, length, width, close ? 42 : 30, grain)
    const sections = trace(path, width, 0, grain, azimuth, foot)
    // Independent lateral buds use a specific parent station that also
    // survives the mesh reducer. A fork never seeds the next primary axis.
    const buds = random(p.seed + 7919 * (i + 23))
    if ((type === 'heart' || type === 'sinker') && i % 2 === 0) {
      // A descending structural root can only enter soil. Start inside the
      // first exposed parent ring beyond the stone, never inside the prop.
      const k = path.findIndex(
        (v, j) => j > path.length * 0.36 && abs(v.y - site.floor(v.x, v.z)) < 1e-5,
      )
      if (k >= 0 && k < path.length * 0.77) {
        const length = r * reach * (type === 'heart' ? 1.85 : 3.25) * (1 + 0.14 * sin(grain))
        const down = Array.from({ length: 11 }, (_, j) => {
          const t = j / 10
          const q = path[k].clone().addScaledVector(dir, length * t * (type === 'heart' ? 0.53 : 0.19))
          q.y = site.floor(q.x, q.z) - t * length
          return q
        })
        sections.buds?.push(k)
        down[0].copy(sections[k].center)
        trace(down, sections[k].w * 0.68, 1, grain + 0.71, azimuth, 0)
        anchors++
      }
    }
    for (let j = 0; j < 3; j++) {
      if (buds() > forkRate * branching * (1.42 - 0.25 * j)) continue
      let mid = Math.floor((0.12 + 0.19 * j + 0.17 * buds()) * (path.length - 1))
      while (
        mid > 2 &&
        abs(site.height(path[mid].x, path[mid].z) - path[mid].y) > sections[mid].w * 0.44
      )
        mid--
      while (mid > 2 && !sections[mid].exposed) mid--
      const base = path[mid],
        step = path[mid + 1].clone().sub(path[mid - 1])
      if (
        !sections[mid].exposed ||
        step.clone().setY(0).length() < width * 0.04 ||
        abs(site.height(base.x, base.z) - base.y) > sections[mid].w * 0.54
      )
        continue
      const angle = Math.atan2(step.z, step.x) + ((i + j) % 2 ? 1 : -1) * (0.46 + 0.62 * buds())
      const w = sections[mid].w * (0.32 + 0.33 * buds())
      const run = length * (0.23 + 0.34 * buds()) * (1 - 0.13 * j)
      const seed = buds() * PI * 2
      const fork = route(site, base, angle, run, w, close ? 22 : 15, seed)
      sections.buds?.push(mid)
      fork[0].copy(sections[mid].center)
      const lateral = trace(fork, w, 1, seed, angle, 0)
      forks++
      const k = Math.floor((0.28 + 0.32 * buds()) * (fork.length - 1))
      if (
        buds() < branching &&
        w > r * 0.041 &&
        lateral[k].exposed &&
        abs(fork[k].y - site.height(fork[k].x, fork[k].z)) < lateral[k].w * 0.45
      ) {
        const a = angle + (buds() - 0.5) * 2.27,
          radius = lateral[k].w * 0.51
        const feeder = route(site, fork[k], a, run * (0.4 + 0.32 * buds()), radius, 10, seed + 2)
        lateral.buds?.push(k)
        feeder[0].copy(lateral[k].center)
        trace(feeder, radius, 2, seed + 2, a, 0)
        forks++
      }
    }
  }
  return { type, primary: count, forks, anchors, seat: site.seat }
}
