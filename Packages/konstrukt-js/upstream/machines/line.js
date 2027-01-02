import { Color, Vector3 } from 'three'
import { layStrand, strand, tau, up, xyz } from '../crossings/geometry.js'
import { rope } from '../river/parts.js'

const v = p => new Vector3().copy(p)
const rad = Math.PI / 180, deadTurns = 2
const lay = diameter => diameter * 1.16
export const halfBarrel = .307

// Centre the working coils about the lead sheave, allowing for the
// fixed turns, the rope radius and a little clearance at the cheek.
export function liftLimit(radius, diameter, purchase) {
  const pitch = lay(diameter)
  const reach = halfBarrel - deadTurns * pitch - diameter / 2 - .003
  return 2 * reach * Math.hypot(radius * tau, pitch) / (pitch * purchase)
}

// Each pair of chords has exactly the length of the circular arc. The
// even samples remain on the pitch circle, including at both tangents.
function midRadius(r, step) {
  return r * (Math.cos(step) + Math.sqrt(Math.max(0, step * step - Math.sin(step) ** 2)))
}

// The free span leaves along the lay of the last turn and arrives in
// the sheave plane. Short bends at the two ends share the change in
// slope with a straight middle span. Integrate the same chords we draw.
function freeSpan(height, z, slope, bend, emit) {
  const across = (-z - .5*bend*slope) / (height-bend)
  let length=0, h=0, offset=0
  function run(d, gradient, last=false) {
    length += d * Math.hypot(1, gradient)
    h += d
    offset += d * gradient
    if (!last) emit?.(h, offset)
  }
  for (let i=0;i<4;i++) run(bend/4, slope+(across-slope)*i/3)
  run(height-2*bend, across)
  for (let i=3;i>=0;i--) run(bend/4, across*i/3, !i)
  return length
}

export function runningLine(gear, lift) {
  const { drum, heel, head, lowerRadius: lower, tie, maxLift, line } = gear
  const { diameter, pitch, coilSteps, quarterSteps } = line
  const axis = v(drum.axis), out = up.clone().cross(axis), r = drum.radius, pulley = head.radius
  const rise = heel.pivot.y - drum.pivot.y, lead = pitch / tau, rate = Math.hypot(r, lead)
  const purchase = lower ? 2 : 1
  const zero = -maxLift * purchase * lead / (2 * rate)
  const span = (z, emit) => freeSpan(rise, z, lead/r, 4*diameter, emit)
  const first = span(zero)
  // The moving tangent on a single layer changes the fleet angle. Solve
  // both the helix and the length to the fixed heel sheave, in metres.
  let turn = lift * purchase / rate
  for (let i = 0; i < 5; i++)
    turn = (lift * purchase + first - span(zero + lead*turn)) / rate
  const theta = deadTurns * tau + turn, start = zero - deadTurns * pitch
  const points = []
  function arc(center, radius, from, angle, segments, advance = 0, skip = false) {
    // Smaller chords at each tangent prevent a hard corner where the
    // line reaches a pulley, even on the coarsest wheel.
    const step = angle / (segments - 8 + 4*(.12+.55))
    function point(s, r) {
      const t = from - s
      points.push(v(center).addScaledVector(out, r * Math.cos(t)).addScaledVector(up, r * Math.sin(t))
        .addScaledVector(axis, advance * s / angle))
    }
    if (!skip) point(0, radius)
    let s = 0
    for (let i=0; i<segments; i+=2) {
      const index = Math.min(i,segments-2-i)
      const half = step * (index===0 ? .12 : index===2 ? .55 : 1)
      point(s+half, midRadius(radius,half))
      s += 2*half
      point(i+2===segments ? angle : s, radius)
    }
  }
  arc(v(drum.pivot).addScaledVector(axis, start), r, Math.PI + theta, theta, coilSteps, theta * lead)
  const wound = theta * rate, leader = points.at(-1), tangent = xyz(leader)
  const fleet = span(zero + lead * turn, (y,z) => points.push(leader.clone().addScaledVector(up,y).addScaledVector(axis,z)))
  arc(heel.pivot, pulley, Math.PI, Math.PI / 2, quarterSteps)
  arc(head.pivot, pulley, Math.PI / 2, Math.PI / 2, quarterSteps)
  const fall = head.pivot.y - gear.lowY - lift, foot = points.at(-1).clone().addScaledVector(up, -fall)
  points.push(foot)
  const block = foot.clone().addScaledVector(out, -lower)
  if (lower) {
    arc(block, lower, 0, Math.PI, quarterSteps * 2, 0, true)
    points.push(v(tie))
  }
  const standing = lower ? tie.y - block.y : 0
  const run = v(heel.pivot).distanceTo(head.pivot)
  const wrap = Math.PI * (pulley + lower)
  const length = wound + fleet + run + wrap + fall + standing
  return { turn, spin: purchase * lift / pulley, block, points,
    rope: { diameter, pitch, purchase, length, wound, fleet, run, wrap, fall, standing, tangent, path:points.map(xyz),
      ends: [xyz(points[0]), xyz(points.at(-1))] } }
}

function options(gear, path) {
  return { radial: v(gear.drum.axis), closed: true, sides: gear.line.sides,
    startSocket: path[1].clone().sub(path[0]).normalize(),
    endSocket: path.at(-1).clone().sub(path.at(-2)).normalize() }
}

export function rigLine(f, gear, diameter) {
  const pitch = lay(diameter), turns = Math.ceil(gear.maxLift * (gear.lowerRadius ? 2 : 1) /
    (gear.drum.radius * tau) + deadTurns)
  gear.line = { diameter, pitch, coilSteps: turns * f.density(32,20,12) + 8,
    sides: f.density(8,6,5), quarterSteps: f.density(18,14,12) }
  const motion = runningLine(gear, gear.lift)
  const part = strand(f.m, 'hoisting-line', rope, motion.points, diameter, options(gear, motion.points))
  gear.line.id = part.id
  gear.rope = motion.rope
  gear.drum.angle = motion.turn / rad
  gear.head.angle = gear.heel.angle = motion.spin / rad
  gear.block = xyz(motion.block)
  if (gear.lowerRadius) gear.lower = { pivot: gear.block, radius: gear.lowerRadius, angle: gear.lift / gear.lowerRadius / rad }
  return motion
}

// Only the running rope deforms. Update the rig's own compact buffer in
// place with the original strand compiler. No changes to the source mesh.
export function wind(gear, motion, mesh, full) {
  const g = mesh.geometry, { position, normal, color, uv } = g.attributes
  const tint = new Color(rope), offset = mesh.position
  let i = 0
  layStrand({
    vertex(p, n, u, v, t) {
      position.setXYZ(i, p.x - offset.x, p.y - offset.y, p.z - offset.z)
      normal.setXYZ(i, n.x, n.y, n.z)
      color.setXYZ(i, t * tint.r, t * tint.g, t * tint.b)
      uv.setXY(i, u, v)
      return i++
    },
    quad() {}
  }, motion.points, gear.line.diameter, options(gear, motion.points), full)
  if (i !== position.count) throw new RangeError('Unexpected running line section.')
  for (const attr of [position, normal, color, uv]) attr.needsUpdate = true
  g.computeBoundingBox()
  g.computeBoundingSphere()
  return { min: xyz(g.boundingBox.min.clone().add(offset)), max: xyz(g.boundingBox.max.clone().add(offset)) }
}
