import { Vector2, Vector3 } from 'three'
import { TAU, clamp, followPath, makeFrame, mod, offset, orient, smooth } from './frame.js'
import { beePitch } from './insect-flight-tracks.js'

const still = new Vector3()
const lerp = (a, b, t) => a + (b - a) * t
const makePose = phase => ({
  ...makeFrame(), seconds: 0, phase, pitch: 0, bank: 0, flight: 1, state: 'flight',
})

// Evaluate the actual curved path on the water chart. The derivative drives
// heading and pitch, the lateral acceleration drives the roll into the turn.
export function makeDragonfly({ water, length = 0.94, width = 0.32, clearance = 0.16,
  period = 5.6, phase = 0, path } = {}) {
  if (!water || !(period > 0) || !(length > 0 && width > 0 && clearance > 0)) throw new RangeError('Invalid patrol')
  const pose = makePose(phase), site = makeFrame(), uv = new Vector2()
  const before = new Vector3(), after = new Vector3(), velocity = new Vector3(), accel = new Vector3()
  const dt = 0.008
  function at(t, wind, out) {
    const u = t * TAU / period + phase
    const a = u + 0.22 * Math.sin(2 * u - 0.6)
    if (path) followPath(path, t, uv)
    else uv.set(length * 0.5 * Math.sin(a), width * 0.5 * Math.cos(a) * (1 + 0.16 * Math.sin(a)))
    water.sample(uv.x, uv.y, t, site)
    const h = clearance * (1 + 0.17 * Math.sin(2 * u + 0.3) + 0.042 * Math.sin(5 * u))
    out.copy(site.position).addScaledVector(site.up, h)
    const drift = 0.009 * Math.sin(1.7 * t + phase)
    out.addScaledVector(wind, drift).addScaledVector(site.up, -wind.dot(site.up) * drift)
  }
  return function patrol({ seconds: t, wind = still }) {
    at(t - dt, wind, before)
    at(t + dt, wind, after)
    at(t, wind, pose.position)
    velocity.subVectors(after, before).multiplyScalar(0.5 / dt)
    accel.addVectors(after, before).addScaledVector(pose.position, -2).multiplyScalar(1 / (dt * dt))
    orient(pose, site.up, velocity)
    pose.seconds = t
    pose.speed = velocity.length()
    pose.pitch = clamp(Math.atan2(velocity.dot(pose.up), velocity.dot(pose.forward)) * 0.52, -0.32, 0.32)
    pose.bank = 0.63 * Math.tanh(accel.dot(pose.across) / 1.35)
    const glide = smooth(0.43, 0.91, Math.cos(2 * t * TAU / period + 2 * phase - 0.92))
    pose.flight = 1 - 0.96 * glide
    pose.state = glide > 0.8 ? 'glide' : Math.abs(pose.bank) > 0.25 ? 'turn' : 'patrol'
    return pose
  }
}

// A flower frame is the contact plane, not the centre of its bounding box.
// The callback can disappear on harvest. Keep the last actual world pose for
// a smooth escape; reseat only after the next approach, never snap to a bud.
export function makeBumblebee({ model, flower, home, phase = 0, period = 8 } = {}) {
  if (!model || !flower || !home || !(period > 0)) throw new TypeError('Expected model, flower and home')
  const pose = makePose(phase), previous = makeFrame(), lift = new Vector3()
  const origin = new Vector3(), aim = new Vector3(), axis = new Vector3()
  // The six terminal tarsi are centred 1.924 mm ahead of the source origin.
  const contact = model.anchors?.landing ? new Vector3().fromArray(model.anchors.landing)
    : new Vector3(0.001924 * model.span / 0.025, model.foot, 0)
  let present = null, changed = -Infinity, last = -Infinity, startBeat = 1, startPitch = 0, startBank = 0
  function visit(frame) {
    const { seconds: t, wind = still } = frame
    if (t < last) visit.reset()
    const target = flower(frame), available = !!target
    const site = target || home
    if (present !== null && present !== available) {
      changed = t
      previous.position.copy(pose.position)
      previous.forward.copy(pose.forward)
      previous.up.copy(pose.up)
      startBeat = pose.flight
      startPitch = pose.pitch
      startBank = pose.bank
    }
    if (present === null) changed = -Infinity
    present = available
    last = t
    const since = t - changed
    const u = mod(t / period + phase / TAU, 1)
    const perched = available ? smooth(0.01, 0.285, u) * (1 - smooth(0.705, 0.955, u)) : 0
    const airborne = 1 - perched
    const flap = available ? 1 - smooth(0.285, 0.345, u) * (1 - smooth(0.645, 0.705, u)) : 1
    const side = Math.sin(TAU * u)
    const lateral = 0.047 * side + 0.004 * Math.sin(5 * TAU * u)
    offset(origin, site, (-0.127 + 0.011 * Math.cos(3 * TAU * u)) * airborne,
      (0.052 + 0.011 * Math.cos(4 * TAU * u)) * airborne + 0.019 * Math.sin(airborne * Math.PI),
      lateral * airborne)
    origin.addScaledVector(wind, 0.004 * airborne * Math.sin(3.1 * t + phase))
    axis.copy(site.up)
    aim.copy(site.forward).addScaledVector(site.across, -side * airborne * 0.54)
    if (!available) {
      // Rise first, then drift to the local refuge. No stale socket survives.
      offset(origin, home, -0.058 + 0.025 * Math.sin(2.4 * t), 0.082 + 0.013 * Math.cos(3.2 * t), 0.048 * Math.sin(t))
      aim.copy(home.forward).addScaledVector(home.across, 0.6 * Math.sin(t))
    }
    const blend = smooth(0, available ? 1.15 : 0.84, since)
    if (blend < 1) {
      origin.lerpVectors(previous.position, origin, blend)
      lift.copy(previous.up).multiplyScalar((available ? 0.043 : 0.033) * Math.sin(Math.PI * blend))
      origin.add(lift)
      aim.lerpVectors(previous.forward, aim, blend)
      axis.lerpVectors(previous.up, axis, blend)
      if (axis.lengthSq() < 1e-10) axis.copy(site.up)
    }
    orient(pose, axis, aim)
    pose.position.copy(origin)
    pose.contact = contact
    pose.seconds = t
    // Keep beating throughout the return arc. Brake after actual touchdown.
    const beating = lerp(startBeat, 1, smooth(0, 0.09, since))
    pose.flight = lerp(beating, flap, smooth(1.15, 1.43, since))
    const launch = model.key === 'bumblebee' && available ? beePitch((u-.705)*period/.437) : 0
    pose.pitch = lerp(startPitch, (0.11 + 0.035 * Math.sin(4.1 * t)) * airborne + 0.42 * launch, blend)
    pose.bank = lerp(startBank, 0.12 * side * airborne, blend)
    pose.landed = available && perched === 1 && blend === 1
    pose.state = !available ? 'escape' : pose.landed ? 'landed' : u < 0.5 ? 'approach' : 'takeoff'
    return pose
  }
  visit.reset = () => { present = null; changed = last = -Infinity; startBeat = 1; startPitch = startBank = 0 }
  return visit
}

// Front, middle, rear; left then right. Dimensions are in metres for the
// 39 mm reference mesh. The tripod includes the opposite middle leg.
export const footprints = [
  [0.01682, -0.01281], [0.01682, 0.01281],
  [0.00092, -0.01866], [0.00092, 0.01866],
  [-0.01477, -0.01366], [-0.01477, 0.01366],
]

export function makeGroundBeetle({ ground, phase = 0, frequency = 3.45,
  duty = 0.61, lift = 0.00225, height = 0.0105, path = defaultTrack } = {}) {
  if (!ground || !(frequency > 0 && duty >= 0.5 && duty < 1 && lift >= 0 && height > 0)) {
    throw new RangeError('Invalid stance')
  }
  const pose = makePose(phase), body = makeFrame(), site = makeFrame()
  const uv = new Vector2(), lead = new Vector2(), trail = new Vector2(), heading = new Vector2()
  const from = new Vector2(), to = new Vector2(), direction = new Vector3()
  pose.flight = 0
  pose.state = 'walk'
  pose.feet = footprints.map(([x, z], i) => ({
    x, z, tripod: ((i >> 1) + (i & 1)) % 2, position: new Vector3(), up: new Vector3(),
    planted: true, uv: new Vector2(), lift: 0,
  }))
  function track(t) {
    followPath(path, t, uv)
    followPath(path, t - 0.0005, trail)
    followPath(path, t + 0.0005, lead)
    heading.subVectors(lead, trail)
    if (heading.lengthSq() < 1e-18) heading.set(1, 0)
    heading.normalize()
  }
  // Query each anchor at *mid stance time*, then resample the current
  // surface at those coordinates. Never slide stance feet with the body.
  function anchor(foot, t, out) {
    track(t)
    out.set(uv.x + heading.x * foot.x - heading.y * foot.z,
      uv.y + heading.y * foot.x + heading.x * foot.z)
  }
  return function walk({ seconds: t }) {
    track(t)
    ground.sample(uv.x, uv.y, t, body)
    direction.copy(body.forward).multiplyScalar(heading.x).addScaledVector(body.across, heading.y)
    orient(pose, body.up, direction)
    pose.seconds = t
    const beat = t * frequency + phase / TAU
    let support = 0, count = 0
    for (const foot of pose.feet) {
      const progress = mod(beat + 0.5 * foot.tripod, 1)
      const lock = t + (0.5 * duty - progress) / frequency
      anchor(foot, lock, from)
      foot.planted = progress < duty
      foot.lift = 0
      foot.uv.copy(from)
      if (!foot.planted) {
        anchor(foot, lock + 1 / frequency, to)
        const swing = (progress - duty) / (1 - duty)
        foot.uv.lerp(to, smooth(0, 1, swing))
        foot.lift = lift * Math.sin(Math.PI * swing) ** 2
      }
      ground.sample(foot.uv.x, foot.uv.y, t, site)
      foot.position.copy(site.position).addScaledVector(site.up, foot.lift)
      foot.up.copy(site.up)
      support += direction.subVectors(site.position, body.position).dot(body.up)
      count++
    }
    const rise = clamp(support / count, -0.00065, 0.00135) + 0.000135 * Math.sin(2 * TAU * beat)
    pose.position.copy(body.position).addScaledVector(body.up, height + rise)
    return pose
  }
}

function defaultTrack(t, out) {
  const a = t * TAU / 14
  out.set(0.067 * Math.sin(a), -0.05 * Math.cos(a))
}
