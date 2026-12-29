import { Vector2, Vector3 } from 'three'
import { TAU, makeFrame, mod, offset, orient, smooth } from './frame.js'
import { mothAim } from './insect-flight-tracks.js'

// Each sampler owns its scratch space. A provider can be driven by a game
// clock, a wind simulation, or a deterministic capture frame.
function makePercher({ model, perch, phase = 0, period = 7.6 }, roof) {
  if (!model || !perch || !(period > 0)) throw new TypeError('Expected model, perch and positive period')
  const pose = { ...makeFrame(), phase, contact: new Vector3(roof ? -0.0007 : 0.0134, model.foot, 0) }
  const heading = new Vector3()
  return function excursion(frame) {
    const { seconds: t, wind } = frame
    const base = perch(frame)
    if (!base) return null
    const u = mod(t / period + phase / TAU, 1)
    const leave = smooth(0.055, 0.17, u), returnToReed = smooth(0.40, 0.56, u)
    const loose = leave * (1 - returnToReed)
    const angle = TAU * smooth(0.06, 0.56, u)
    // Closed longitudinal wings and a pitched roof require different rests.
    pose.flight = smooth(0.02, 0.075, u) * (1 - smooth(0.55, 0.614, u))
    const reach = roof ? 0.085 : 0.135
    const lateral = roof ? 0.054 : 0.106
    offset(pose.position, base, loose * reach * Math.sin(angle),
      loose * ((roof ? 0.083 : 0.048) + 0.012 * Math.sin(2 * angle)), loose * lateral * (Math.cos(angle) - 1))
    if (wind) pose.position.addScaledVector(wind, 0.004 * loose * Math.sin(3 * t + phase))
    heading.copy(base.forward).multiplyScalar(Math.cos(angle)).addScaledVector(base.across, -Math.sin(angle))
    orient(pose, base.up, heading)
    pose.seconds = t
    pose.bank = -0.25 * loose
    pose.pitch = 0.17 * loose * Math.cos(2 * angle)
    pose.landed = loose === 0
    pose.state = pose.landed ? (roof ? 'roof' : 'folded') : 'excursion'
    return pose
  }
}
export const makeDamselfly = options => makePercher(options, false)
export const makeCaddisfly = options => makePercher(options, true)

function makeNectarVisitor({ model, flower, home, phase = 0, period = 6.8 }, proboscis) {
  if (!model || !flower || !home || !(period > 0)) throw new TypeError('Expected model, flower and refuge')
  if (proboscis && model.anchors?.proboscis?.length !== 3) throw new Error('Missing proboscis anchor')
  const pose = { ...makeFrame(), phase, flight: 1,
    contact: proboscis ? new Vector3().fromArray(model.anchors.proboscis) : null }
  const escape = new Vector3(), heading = new Vector3(), previous = makeFrame()
  let present = null, changed = -Infinity, last = -Infinity, lastPitch = 0, lastBank = 0
  function visit(frame) {
    const { seconds: t, wind } = frame
    if (t < last) visit.reset()
    last = t
    const target = flower(frame)
    if (present !== null && present !== !!target) {
      previous.position.copy(pose.position)
      previous.forward.copy(pose.forward)
      previous.up.copy(pose.up)
      lastPitch = pose.pitch
      lastBank = pose.bank
      changed = t
    }
    present = !!target
    const site = target || home
    const u = mod(t / period + phase / TAU, 1)
    const ease = smooth(0.05, 0.32, u) * (1 - smooth(0.71, 0.96, u))
    const free = target ? 1 - ease : 1
    const side = Math.sin(TAU * u)
    const dart = smooth(0.36, 0.4, u) - smooth(0.52, 0.555, u) -
      0.75 * (smooth(0.58, 0.608, u) - smooth(0.686, 0.721, u))
    if (proboscis) {
      // The corrected tip docks exactly. The thorax is free to pitch around it.
      offset(pose.position, site, -0.099 * free, (0.046 + 0.008 * Math.cos(5 * t)) * free, 0.05 * side * free)
      pose.pitch = -0.276 + 0.039 * Math.sin(4.5 * t) + 0.17 * free
      pose.bank = 0.055 * Math.sin(6 * t)
    } else {
      offset(pose.position, site, -0.009 - 0.082 * free, 0.023 + 0.026 * free + 0.0008 * Math.sin(7 * t),
        0.038 * side * free + 0.011 * dart)
      pose.pitch = 0.03 + 0.07 * Math.cos(3.2 * t)
      pose.bank = -0.14 * dart
    }
    if (wind) pose.position.addScaledVector(wind, 0.0028 * free * Math.sin(4.3 * t))
    const correction=proboscis?mothAim(t/1.28+phase/TAU)*ease:dart*.27
    heading.copy(site.forward).addScaledVector(site.across,-side*free*.32-correction)
    const blend = smooth(0, 0.78, t - changed)
    pose.up.copy(site.up)
    if (blend !== 1) {
      pose.pitch = lastPitch + (pose.pitch - lastPitch) * blend
      pose.bank = lastBank + (pose.bank - lastBank) * blend
      escape.copy(previous.up).multiplyScalar(0.032 * Math.sin(blend * Math.PI))
      pose.position.lerpVectors(previous.position, pose.position, blend).add(escape)
      pose.up.lerpVectors(previous.up, pose.up, blend)
      if (pose.up.lengthSq() < 1e-10) pose.up.copy(site.up)
      heading.lerpVectors(previous.forward, heading, blend)
    }
    orient(pose, pose.up, heading)
    pose.seconds = t
    pose.state = !present ? 'escape' : free > 0 || blend < 1 ? 'approach' : proboscis ? 'feeding' : 'hover'
    return pose
  }
  visit.reset = () => { changed = last = -Infinity; present = null }
  return visit
}
export const makeHoverfly = options => makeNectarVisitor(options, false)
export const makeHawkMoth = options => makeNectarVisitor(options, true)

export function makeWhirligig({ model, water, phase = 0, period = 3.25, radius = 0.049 } = {}) {
  const { lowerEye, upperEye } = model?.anchors ?? {}
  if (!lowerEye || !upperEye || !water || !(radius > 0 && period > 0)) throw new TypeError('Missing eye pair or water')
  const contact = new Vector3().fromArray(upperEye).lerp(new Vector3().fromArray(lowerEye), 0.5)
  contact.z = 0
  const pose = { ...makeFrame(), phase, contact, uv: new Vector2(), flight: 0, state: 'skimming', stride: 0.00043 }
  const sample = makeFrame(), heading = new Vector3()
  return function skim({ seconds: t }) {
    const a = TAU * t / period + phase, turn = a + 0.12 * Math.sin(3 * a)
    const sx = Math.sin(turn), cz = Math.cos(turn)
    pose.uv.set(radius * sx, 0.72 * radius * Math.sin(2 * turn))
    water.sample(pose.uv.x, pose.uv.y, t, sample)
    heading.copy(sample.forward).multiplyScalar(cz).addScaledVector(sample.across, 1.44 * Math.cos(2 * turn))
    orient(pose, sample.up, heading)
    pose.position.copy(sample.position)
    pose.seconds = t
    return pose
  }
}
