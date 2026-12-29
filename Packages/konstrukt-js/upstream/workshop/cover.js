import { xyz } from './frame.js'

// Slats are straight across the clear width. The centre line of the strip
// winds inwards by one layer per revolution, with room for the rigid edges.
const pitch = .066, halfThickness = .006, layer = .0167
const coreRadius = .102, guideRadius = .094
const inner = coreRadius + halfThickness - .002
const lead = layer / (2 * Math.PI)

export function checkProgress(progress) {
  if (!Number.isFinite(progress)) throw new TypeError('Expected finite cover progress.')
  if (progress < 0 || progress > 1) throw new RangeError('Choose cover progress between 0 and 1.')
}

// Arc length of the spiral r = lead * angle. Each slat has a fixed distance
// from the spindle, so its wound radius can be solved once, before animation.
function arc(r) {
  return (r * Math.hypot(r, lead) / lead + lead * Math.asinh(r / lead)) / 2
}

function layerRadius(distance) {
  let r = Math.sqrt(inner * inner + 2 * lead * distance)
  for (let i = 0; i < 2; i++) r += (distance + arc(inner) - arc(r)) * lead / Math.hypot(r, lead)
  return r
}

export function coverLayout({ length, rimY, waterY }) {
  // The guide rests against the inside of the strip. Its bottom tangent
  // floats just above the water and its axle runs into the two side walls.
  const water = waterY + .005
  const guideX = length / 2 - .15, guideY = water + guideRadius
  const travel = guideX - pitch + length / 2 - .014
  const drumX = length / 2 + .122
  const reserve = inner + 1.25 * layer
  const drumY = rimY + Math.sqrt(reserve ** 2 + 2 * lead * (length + .4)) + .036
  const dx = drumX - guideX, dy = drumY - guideY
  const distance = Math.hypot(dx, dy), bearing = Math.atan2(dy, dx)

  // At the entry tangent the spiral leans inwards by atan(lead / r).
  // Project that radius onto the tangent and its normal. Treating the pack
  // as a circle instead causes a step in the slat orientation at handover.
  function route(r) {
    const lean = Math.atan(lead / r)
    const across = guideRadius + r * Math.cos(lean)
    const angle = bearing + Math.asin(across / distance)
    const run = Math.sqrt(distance * distance - across * across) - r * Math.sin(lean)
    return { angle, lean, free: guideRadius * angle + run, wound: arc(r) - arc(inner) }
  }
  const end = route(reserve)
  const count = Math.ceil((pitch + travel + end.free + end.wound) / pitch)
  const radii = Array.from({ length: count }, (_, i) => layerRadius((count - i - .5) * pitch))

  function pose(progress) {
    const flat = pitch + travel * progress
    const tipX = guideX - flat
    const remaining = count * pitch - flat
    // The free span changes with the tangent. Solve for a fixed total length.
    let radius = layerRadius(remaining - end.free)
    for (let i = 0; i < 5; i++) {
      const { free, wound } = route(radius)
      radius += (remaining - free - wound) * lead / radius
    }
    const { angle, lean, free } = route(radius)
    const exitX = guideX + guideRadius * Math.sin(angle)
    const exitY = guideY - guideRadius * Math.cos(angle)
    const turn = guideRadius * angle

    // Reuse a single transform for all slats during an animation update.
    function each(visit) {
      for (let i = 0; i < count; i++) {
        const s = (i + .5) * pitch - flat
        if (s <= 0) visit(i, guideX + s, water, 0)
        else if (s < turn) {
          const a = s / guideRadius
          visit(i, guideX + guideRadius * Math.sin(a), guideY - guideRadius * Math.cos(a), a)
        } else if (s < free) {
          visit(i, exitX + (s - turn) * Math.cos(angle), exitY + (s - turn) * Math.sin(angle), angle)
        } else {
          const r = radii[i]
          const a = angle + lean - (radius - r) / lead
          visit(i, drumX - r * Math.sin(a), drumY + r * Math.cos(a), a - Math.atan(lead / r))
        }
      }
    }
    return { tipX, radius, each }
  }
  return { drumX, drumY, guideX, guideY, count, water, pose }
}

// A closed extrusion with hard shoulders. Separate cap vertices preserve the
// profiles and metric UVs of the workshop compiler in both display modes.
export function slatProfile(width, low) {
  const a = pitch / 2 - (low ? .0011 : .00035), h = halfThickness, b = .0028
  const end = low ? [[-a, -h], [a, -h], [a, h], [-a, h]] : [
    [-a+b,-h], [a-b,-h], [a,-h+b], [a,h-b], [a-b,h], [-a+b,h], [-a,h-b], [-a,-h+b]
  ]
  const front = end.map(([x, y]) => [x, y, -width / 2])
  const back = end.map(([x, y]) => [x, y, width / 2])
  const faces = end.map((_, i) => {
    const j = (i + 1) % end.length
    return [front[i], front[j], back[j], back[i]]
  })
  return [...faces, front.reverse(), back]
}

function hardware(f, { width, rimY }, { drumX, drumY, guideX, guideY }) {
  const edge = width / 2, alloy = 0x9caeb2, steel = 0x42545b, seal = 0x243b42
  const roller = (role, x, y, z0, z1, r, color, sides) =>
    f.tube(role, [[x, y, z0], [x, y, z1]], r, color, 'metal', sides)
  roller('cover-drum', drumX, drumY, -edge, edge, coreRadius, steel, f.low ? 22 : 36)
  roller('cover-guide', guideX, guideY, -edge + .012, edge - .012,
    guideRadius - halfThickness, alloy, f.low ? 18 : 32)
  for (const sign of [-1, 1]) {
    const z = sign * (edge + .075)
    roller('guide-pin', guideX, guideY, sign * (edge - .017), sign * (edge + .012), .021, steel, 10)
    f.box('cover-foot', [drumX, rimY + .006, z], [.196, .016, .118], steel, 'metal')
    f.beam('cover-stand', [drumX, rimY + .011, z], [drumX, drumY, z],
      .087, .054, alloy, 'metal', [1, 0, 0])
    roller('cover-axle', drumX, drumY, sign * (edge - .006), z, .036, seal, 12)
    roller('cover-bearing', drumX, drumY, z - .039, z + .039, .069, alloy, f.low ? 12 : 24)
    if (!f.low) {
      roller('bearing-cap', drumX, drumY, z + sign * .037, z + sign * .046, .044, steel, 24)
      for (const x of [drumX - .073, drumX + .073]) {
        f.tube('mount-bolt', [[x, rimY + .012, z], [x, rimY + .022, z]], .012, alloy, 'metal', 6)
      }
    }
  }
}

export function poolCover(f, options, pool) {
  const { cover = 'none', progress = 0 } = options
  checkProgress(progress)
  if (cover === 'none') return
  const layout = coverLayout({ ...pool, length: f.L })
  const { count, drumX, drumY, water } = layout
  const { tipX, radius, each } = layout.pose(progress)
  const width = pool.width - .034
  f.plan.cover = {
    type: cover, progress, radius, coreRadius, pitch, count, width,
    tip: xyz(f.world([tipX, water, 0])), drum: xyz(f.world([drumX, drumY, 0])),
    direction: xyz(f.rotate([-1, 0, 0]))
  }
  hardware(f, pool, layout)
  const profile = slatProfile(width, f.low)
  each((i, x, y, angle) => {
    const c = Math.cos(angle), s = Math.sin(angle)
    const faces = profile.map(face => face.map(([u, v, z]) => [x + c*u - s*v, y + s*u + c*v, z]))
    // Alternate two close shades so that a narrow joint stays legible at
    // a distance without exaggerating the physical clearance.
    const color = i === 0 ? 0x28657b : i === 1 ? 0x7ca8b6 : i % 2 ? 0xb3d1d8 : 0xbfd9df
    const slat = f.sheet(i ? 'cover-slat' : 'cover-leader', faces, color, 'cover', false)
    slat.from = xyz(f.world([x, y, -width / 2]))
    slat.to = xyz(f.world([x, y, width / 2]))
  })
}
