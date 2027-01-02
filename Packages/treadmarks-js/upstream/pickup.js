import { Euler, Matrix4, Quaternion, Vector3 } from 'three'
import { clamp, smooth } from './terrain/profiles.js'

// Flat, light pieces that stick to a rolling body: wet leaves on a ball,
// paper on a tyre. A caught piece belongs to the body. Its place and its
// heading are stored in the body's own frame and never change until it peels.
// This module holds no meshes and knows no ground. Lengths in metres.
export const pieceState = { free: 0, stuck: 1, falling: 2, lying: 3 }
const { free, stuck, falling, lying } = pieceState

export function createPickup({ capacity = 48, limit = 9, seed = 17, gravity = 9.81, fallSpeed = 1.15 } = {}) {
  if (!Number.isInteger(capacity) || capacity < 1 || !Number.isInteger(limit) || limit < 0) throw RangeError('Invalid capacity')
  const pieces = Array.from({ length: capacity }, () => ({
    state: free, ref: -1, length: 0, breadth: 0,
    // Body frame while stuck. Y of the quaternion points into the body, so a
    // piece taken from the ground keeps the side it was lying on.
    anchor: new Vector3(), heading: new Quaternion(),
    position: new Vector3(), quaternion: new Quaternion(), velocity: new Vector3(),
    // Distance still to close after the first touch. Zero once it is pressed on.
    gap: 0,
    // One over the radius along the roll and across it, and the angle from
    // the long axis of the piece to the axle.
    curve: 0, cross: 0, axle: 0,
    // Share of the piece that has let go, and the direction it starts from.
    peel: 0, edge: 0, hold: 0, wear: 0, turned: 0, clear: 1,
    // One while it lies against the body, falling to zero in the air.
    grip: 0, near: 0, age: 0, phase: 0, swing: 0, yaw: 0, drop: 0, released: 0,
    gripped: 0, peeled: 0, pressed: true, from: new Quaternion(),
  }))
  const stats = { stuck: 0, falling: 0, lying: 0, caught: 0, shed: 0 }
  const axes = new Matrix4(), up = new Vector3(), ahead = new Vector3(), side = new Vector3(), point = new Vector3()
  const inverse = new Quaternion(), turn = new Quaternion(), swung = new Quaternion(), euler = new Euler()
  const last = { position: new Vector3(), quaternion: new Quaternion(), known: false }
  const velocity = new Vector3(), spin = new Vector3()
  const pose = { y: 0, tilt: 0, roll: 0 }
  let sequence = seed >>> 0
  function random() {
    sequence = (Math.imul(sequence, 1664525) + 1013904223) >>> 0
    return sequence / 4294967296
  }

  // Skin of the body at a local point. A ball has no width. A wheel turns
  // about its local X axis and is slightly lower towards both shoulders.
  function skin(body, p, normal) {
    if (!body.width) {
      const d = Math.max(1e-6, p.length())
      normal.copy(p).divideScalar(d)
      return d - body.radius
    }
    const crown = body.crown ?? 0, x = clamp(p.x, -body.width / 2, body.width / 2)
    const d = Math.max(1e-6, Math.hypot(p.y, p.z))
    normal.set(crown * x, p.y / d, p.z / d).normalize()
    return d - body.radius + .5 * crown * x * x
  }

  function spare() {
    for (let i = 0; i < capacity; i++) if (pieces[i].state === free) return pieces[i]
    return null
  }

  // Press a piece at a world pose against the body. Returns null when there
  // is no room, or when another piece already covers this part of the skin.
  function grab(body, ref, position, quaternion, length, breadth, strength = 1, piece = null) {
    if (stats.stuck >= limit) return null
    inverse.copy(body.quaternion).invert()
    point.copy(position).sub(body.position).applyQuaternion(inverse)
    const gap = skin(body, point, up)
    if (body.width && Math.abs(point.x) + .25 * length > body.width / 2) return null
    point.addScaledVector(up, -gap)
    // The flank of a ball stands a little clear of the litter it drags along.
    if (gap > .016) return null
    for (let i = 0; i < capacity; i++) {
      const p = pieces[i]
      if (p.state === stuck && p.anchor.distanceToSquared(point) < (.34 * (p.length + length)) ** 2) return null
    }
    const p = piece ?? spare()
    if (!p) return null
    if (p.state === lying) stats.lying--
    p.state = stuck
    p.ref = ref
    p.length = length
    p.breadth = breadth
    p.anchor.copy(point)
    up.negate()
    ahead.set(0, 0, 1).applyQuaternion(quaternion).applyQuaternion(inverse)
    ahead.addScaledVector(up, -ahead.dot(up)).normalize()
    side.crossVectors(up, ahead)
    p.heading.setFromRotationMatrix(axes.makeBasis(side, up, ahead))
    p.axle = Math.atan2(ahead.x, side.x)
    p.curve = 1 / body.radius
    p.cross = body.width ? Math.max(.02, body.crown ?? 0) : p.curve
    // Measured in units of its own weight. The film of water holds a little
    // more than that, and gives way with every turn.
    p.hold = (1.22 + 1.15 * random()) * strength
    p.wear = .42 + .6 * random()
    const way = random()
    p.edge = way < .46 ? 0 : way < .74 ? Math.PI : way < .87 ? Math.PI / 2 : -Math.PI / 2
    p.edge += .7 * (random() - .5)
    p.phase = random()
    p.peel = p.turned = p.age = 0
    p.grip = p.clear = 1
    p.gap = Math.max(0, gap)
    p.pressed = true
    stats.stuck++
    stats.caught++
    place(p, body)
    return p
  }

  function place(p, body) {
    p.position.copy(p.anchor).applyQuaternion(body.quaternion).add(body.position)
    p.quaternion.copy(body.quaternion).multiply(p.heading)
    if (p.gap) p.position.addScaledVector(up.set(0, -1, 0).applyQuaternion(p.quaternion), p.gap)
  }

  function release(p) {
    if (p.state !== stuck) return
    p.state = falling
    stats.stuck--
    stats.falling++
    stats.shed++
    point.copy(p.position).sub(last.position)
    p.velocity.crossVectors(spin, point).add(velocity)
    p.from.copy(p.quaternion)
    p.gripped = p.grip
    p.peeled = p.peel
    p.yaw = euler.setFromQuaternion(p.quaternion, 'YXZ').y
    p.swing = (random() < .5 ? -1 : 1) * (.25 + .4 * random())
    p.age = p.near = 0
    p.drop = -1
    p.released = p.turned
  }

  function drop(p) {
    if (p.state === stuck) stats.stuck--
    if (p.state === falling) stats.falling--
    if (p.state === lying) stats.lying--
    p.state = free
  }

  function ride(p, body, angle, dt, height) {
    p.gap = p.gap < .0002 ? 0 : p.gap * Math.exp(-9 * angle)
    place(p, body)
    p.turned += angle / (Math.PI * 2)
    inverse.copy(body.quaternion)
    skin(body, p.anchor, up)
    up.applyQuaternion(inverse)
    // Clearance decides how far a loose edge can stand off before the
    // ground presses it on again.
    if (up.y < .25) {
      const ground = height(p.position.x, p.position.z)
      p.clear = Number.isFinite(ground) ? p.position.y - ground : 1
    } else p.clear = 1
    // Every turn presses it on afresh, or the ground keeps it.
    if (p.clear > .05) p.pressed = false
    else if (p.clear < 0 && !p.pressed && angle > 0) {
      p.pressed = true
      if (random() < .2) { release(p); return }
    }
    const rate = dt > 0 ? angle / dt : 0
    const arm = body.width ? Math.hypot(p.anchor.y, p.anchor.z) : body.radius
    const load = Math.max(0, -up.y) + .46 * Math.sqrt(Math.max(0, 1 - up.y * up.y)) + rate * rate * arm / gravity
    const hold = p.hold * Math.exp(-p.wear * p.turned) * (1 - .5 * p.peel)
    // The body has to turn. A resting body keeps even a half loose piece.
    if (load > hold) p.peel += angle * (.5 + 2.1 * Math.min(4, load - hold))
    p.peel = Math.min(p.peel, smooth(.004, .075, p.clear))
    if (p.peel > .86 && p.clear > .03) release(p)
  }

  function fall(p, body, dt, rest, land) {
    p.age += dt
    const v = p.velocity, q = p.position
    const h = p.drop < 0 ? 1 : q.y - pose.y
    // Quadratic drag. The cushion of air under a flat piece slows the last
    // few centimetres. It slips sideways towards its lower edge.
    const cushion = .5 + .5 * smooth(0, .09, h)
    const limitSpeed = fallSpeed * cushion, wave = p.age * (7.5 + 3 * p.phase) + 6.283 * p.phase
    const slip = p.swing * Math.cos(wave) * 4.2
    v.y -= gravity * dt
    v.x += Math.sin(p.yaw) * slip * dt
    v.z += Math.cos(p.yaw) * slip * dt
    v.multiplyScalar(1 / (1 + gravity * v.length() * dt / (limitSpeed * limitSpeed)))
    q.addScaledVector(v, dt)
    // The body pushes a piece in its way aside. Nothing passes through.
    if (body) {
      inverse.copy(body.quaternion).invert()
      point.copy(q).sub(body.position).applyQuaternion(inverse)
      if (!body.width || Math.abs(point.x) < body.width / 2) {
        const gap = skin(body, point, up) - .005
        if (gap < 0) {
          up.applyQuaternion(body.quaternion)
          q.addScaledVector(up, -gap)
          const into = v.dot(up) - velocity.dot(up)
          if (into < 0) v.addScaledVector(up, -into)
        }
      }
    }
    p.yaw += p.swing * 2.6 * dt
    turn.setFromEuler(euler.set(p.swing * Math.sin(wave), p.yaw, .6 * p.swing * Math.cos(wave * .8), 'YXZ'))
    swung.copy(p.from).slerp(turn, smooth(0, .24, p.age))
    rest(p, q.x, q.z, p.yaw, pose)
    const height = q.y - pose.y
    if (p.drop < 0) p.drop = clamp(height, .004, .07)
    // Near the ground it turns into the pose in which it will lie.
    const near = p.near = 1 - smooth(0, p.drop, height)
    turn.setFromEuler(euler.set(pose.tilt, p.yaw, pose.roll, 'YXZ'))
    p.quaternion.copy(swung).slerp(turn, near)
    const loose = (1 - smooth(0, .2, p.age)) * (1 - near)
    p.grip = p.gripped * loose
    p.peel = p.peeled * loose
    if (height > 0 && p.age < 6) return
    q.y = pose.y
    p.quaternion.copy(turn)
    p.grip = p.peel = 0
    stats.falling--
    if (land(p)) { p.state = free; return }
    p.state = lying
    stats.lying++
  }

  // One tick, after the body moved. `height(x, z)` is the ground below a
  // stuck piece. `rest(piece, x, z, yaw, out)` fills the lying pose and
  // `land(piece)` may take a piece over by returning true.
  function update(dt, body, { height, rest, land }) {
    let angle = 0
    velocity.set(0, 0, 0)
    spin.set(0, 0, 0)
    if (body && last.known && dt > 0) {
      velocity.copy(body.position).sub(last.position).divideScalar(dt)
      turn.copy(last.quaternion).invert().premultiply(body.quaternion)
      if (turn.w < 0) turn.set(-turn.x, -turn.y, -turn.z, -turn.w)
      const sine = Math.hypot(turn.x, turn.y, turn.z)
      if (sine > 1e-7) {
        angle = 2 * Math.atan2(sine, turn.w)
        spin.set(turn.x, turn.y, turn.z).multiplyScalar(angle / (sine * dt))
      }
    }
    if (body) {
      last.position.copy(body.position)
      last.quaternion.copy(body.quaternion)
    }
    last.known = !!body
    for (let i = 0; i < capacity; i++) {
      const p = pieces[i]
      if (p.state === stuck) {
        if (!body) release(p)
        else ride(p, body, angle, dt, height)
      } else if (p.state === falling) fall(p, body, dt, rest, land)
    }
  }

  return {
    pieces, stats, grab, release, drop, update, random,
    // Draw time. The body may have been seated once more after the tick.
    follow(body) { for (let i = 0; i < capacity; i++) if (pieces[i].state === stuck) place(pieces[i], body) },
    // The body is gone or taken out of play. What it carried falls.
    letGo() {
      velocity.set(0, 0, 0)
      spin.set(0, 0, 0)
      for (let i = 0; i < capacity; i++) if (pieces[i].state === stuck) release(pieces[i])
      last.known = false
    },
    // After a jump the next tick must not read as a fast throw.
    teleport() { last.known = false },
    get active() { return stats.falling > 0 },
    clear() {
      for (let i = 0; i < capacity; i++) pieces[i].state = free
      stats.stuck = stats.falling = stats.lying = 0
      last.known = false
    },
  }
}
