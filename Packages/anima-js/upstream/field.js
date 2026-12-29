import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { clamp, makeFrame, mod, offset, orient, smooth, TAU } from './frame.js'
import { makeBumblebee } from './motion.js'
import { insectSpecies } from './species.js'
import { localFlight } from './field-flight.js'
import { fieldWalk } from './field-walk.js'
import { insectLeap } from './insect-leap-tracks.js'
import { dive, diveFemur, diveFold, diveSurge } from './insect-swim-tracks.js'

const beats = {
  flutter: [3.65, 0.72, 0.16, 0], silk: [5.45, 0.51, 0.28, 0],
  forage: [9.44, 0.53, 0.23, 0.72], search: [8.14, 0.41, 0.28, 0.43],
  patrol: [8.24, 0.48, 0.31, 0.47], dart: [9.81, 0.44, 0, 0],
  lace: [5.31, 0.45, 0.44, 0], drift: [8.54, 0.46, 0, 0],
  sally: [10.1, 0.48, 0, 0],
}
const dwell = new Set(['sway', 'stalk', 'roost', 'leaf'])
const restingAngles = { 'monarch-butterfly': 0.77, swallowtail: 0.82, 'dead-leaf-butterfly': 1.43 }
const keySeed = key => [...key].reduce((n, c) => (n * 31 + c.charCodeAt(0)) >>> 0, 41) / 4294967296

function wings(pose, model, motion) {
  const f = pose.flight
  pose.stroke = beats[motion]
  pose.wingSweep = 0
  pose.wingAngle = f * 0.11
  pose.wingRoll = 0
  if (motion === 'flutter') {
    // The exported leaf butterfly is almost fully folded. Keep its narrow
    // rest and recover the wing spread on the upstroke.
    const spread = restingAngles[model.key] ?? 0
    const folded = model.key === 'dead-leaf-butterfly' ? 0 :
      model.key === 'brimstone' ? 1.21 : spread ? 0.31 : 0.22 + 0.15 * Math.sin(2.4 * pose.seconds)
    pose.wingAngle = (0.36 - spread) * f + (1 - f) * folded
    pose.wingSweep = f * 0.15
  } else if (motion === 'silk') {
    pose.wingAngle = 0.08 + 0.32 * f
  } else if (motion === 'lace') {
    pose.wingSweep = 1.12 * f
    pose.wingRoll = 1.1 * f
  } else if (motion === 'sally' || motion === 'dart' || motion === 'drift') {
    pose.wingSweep = f * (model.key === 'crane-fly' ? 0.23 : 0.68)
  }
  return pose
}

function airborne({ model, home, flower, perch, phase }, motion) {
  const seed = keySeed(model.key), period = 5.8 + 1.85 * seed
  const bloom = motion === 'flutter' || motion === 'forage'
  if (bloom || motion === 'sally' || motion === 'lace' || motion === 'silk') {
    const visit = makeBumblebee({ model, home, flower: bloom ? flower : perch, phase, period })
    const approach = frame => {
      const pose = visit(frame)
      if (!pose.landed && motion === 'flutter') {
        pose.position.addScaledVector(pose.up, 0.009 * pose.flight * Math.sin(9 * frame.seconds + phase))
      }
      return wings(pose, model, motion)
    }
    approach.reset = visit.reset
    return approach
  }
  const pose = { ...makeFrame(), phase, flight: 1 }, heading = new Vector3()
  return frame => {
    const t = frame.seconds, a = TAU * t / period + phase, target = perch?.(frame) || home
    const dart = motion === 'dart', searching = motion === 'search'
    const s = dart ? smooth(0, 0.32, Math.sin(1.7 * a)) : 0.5 + 0.5 * Math.sin(a)
    const length = motion === 'patrol' ? 0.24 : searching ? 0.046 : dart ? 0.105 : 0.062
    offset(pose.position, target, -0.5 * length + length * s,
      (searching ? 0.044 : 0.067) + 0.012 * Math.sin(a * 2.7 + seed) + 0.003 * Math.sin(6.7 * t),
      -0.028 + 0.056 * Math.sin(a * 1.5 + 1.4) + (dart ? 0 : 0.008 * Math.cos(5.2 * t)))
    if (frame.wind) pose.position.addScaledVector(frame.wind, 0.003 * Math.sin(2.4 * t + phase))
    heading.copy(target.forward).multiplyScalar(Math.cos(a) + 0.27)
      .addScaledVector(target.across, 0.53 * Math.sin(a) + 0.17 * Math.cos(1.7 * t))
    orient(pose, target.up, heading)
    pose.seconds = t
    pose.pitch = searching ? 0.28 : 0.1 * Math.sin(4.4 * t)
    pose.bank = 0.21 * Math.sin(a + 0.6)
    pose.state = searching ? 'search' : dart && s > 0 && s < 1 ? 'dart' : motion === 'patrol' ? 'patrol' : 'hover'
    return wings(pose, model, motion)
  }
}

function crawler({ model, ground, perch, phase }, motion) {
  const leaf = dwell.has(motion)
  const seed = keySeed(model.key), span = model.span
  const pose = { ...makeFrame(), phase, flight: 0, pitch: 0, bank: 0 }
  const base = makeFrame(), frame = makeFrame(), origin = new Vector2(), local = new Vector2()
  const heading = new Vector3()
  const rapid = motion === 'trail' || motion === 'scurry'
  const cycles = (rapid ? 5.7 : 2.82) + 1.6 * seed
  const loop = (rapid ? 5.3 : 10.1) + seed * 3.6
  const radius = clamp(span * (rapid ? 2.7 : 1.27), 0.012, 0.065)
  const parts = model.parts.filter(p => p.limb != null).sort((a,b) => a.limb - b.limb)
  if (parts.length) {
    const byX = [...parts].sort((a, b) => b.pivot.x - a.pivot.x)
    pose.feet = parts.map(p => {
      const [x, y, z] = model.feet[p.limb]
      return { x, y, z, position: new Vector3(), up: new Vector3(), lift: 0, planted: false,
        tripod: (Math.floor(byX.indexOf(p) / 2) + Number(z > 0)) % 2, uv: new Vector2() }
    })
  }
  function chart(t, out, foot) {
    const a = TAU * t / loop + phase
    let x, z, yaw
    if (leaf) {
      const travel = motion === 'leaf' ? 0.013 : motion === 'stalk' ? 0.004 : 0
      x = travel * Math.sin(a)
      z = 0
      yaw = (motion === 'sway' ? 0.095 : 0.046) * Math.sin(2 * a + seed)
    } else {
      const speed = motion === 'tucked' ? 0.03 : 1
      const angle = speed * (a + (rapid ? 0.21 : 0.08) * Math.sin(3 * a + 0.2))
      const stretch = motion === 'trail' ? 0.48 : 0.81
      x = radius * Math.sin(angle)
      z = -stretch * radius * Math.cos(angle)
      yaw = Math.atan2(stretch * Math.sin(angle), Math.cos(angle))
    }
    if (foot) {
      x += Math.cos(yaw) * foot.x - Math.sin(yaw) * foot.z
      z += Math.sin(yaw) * foot.x + Math.cos(yaw) * foot.z
    }
    out.set(x, z)
    return yaw
  }
  return input => {
    const t = input.seconds
    const socket = leaf ? perch(input) : null
    if (leaf && !socket) return null
    const yaw = chart(t, origin)
    if (leaf) {
      orient(base, socket.up, socket.forward)
      offset(base.position, socket, origin.x, 0, origin.y)
    } else ground.sample(origin.x, origin.y, t, base)
    heading.copy(base.forward).multiplyScalar(Math.cos(yaw)).addScaledVector(base.across, Math.sin(yaw))
    orient(pose, base.up, heading)
    const sway = motion === 'sway' || motion === 'roost' || motion === 'stalk'
    pose.position.copy(base.position).addScaledVector(base.up, -model.foot)
    pose.bank = sway ? 0.043 * Math.sin(3 * t + phase) : 0
    pose.seconds = t
    pose.glow = motion === 'glow' ? (0.5 + 0.5 * Math.sin(5.6 * t + phase)) ** 4 : 0
    pose.state = motion === 'glow' ? 'glow' : sway || motion === 'tucked' ? 'landed' : rapid ? 'scurry' : 'walk'
    for (const f of pose.feet || []) {
      const beat = mod(cycles * t + 0.5 * f.tripod + phase / TAU, 1)
      const locked = t + (0.31 - beat) / cycles
      f.planted = sway || beat < 0.62
      f.lift = 0
      if (sway) chart(t, f.uv, f)
      else {
        chart(locked, f.uv, f)
        if (!f.planted) {
          chart(locked + 1 / cycles, local, f)
          const swing = (beat - 0.62) / 0.38
          f.uv.lerp(local, smooth(0, 1, swing))
          f.lift = span * 0.043 * Math.sin(Math.PI * swing) ** 2
        }
      }
      if (leaf) {
        offset(frame.position, socket, f.uv.x, 0, f.uv.y)
        frame.up.copy(socket.up)
      } else ground.sample(f.uv.x, f.uv.y, t, frame)
      f.position.copy(frame.position).addScaledVector(frame.up, f.lift)
      f.up.copy(frame.up)
    }
    return pose
  }
}

// Diver: the hind pair rows together while the other legs stay tucked.
// Scavenger: opposite middle and hind legs pull as alternating diagonals.
// The trunk frame carries every leg, including through pitch and turns.
function swimmer({ model, water, phase }) {
  const paddles = model.parts.filter(p => p.paddle), rowing = paddles.length > 0
  const seed = keySeed(model.key), span = model.span
  const cycle = rowing ? dive.cycle : TAU / 15, lap = rowing ? 0.474 / dive.speed : (10.1 + 3.6 * seed) / 2.35
  const pose = { ...makeFrame(), phase, flight: 0, bank: 0, state: 'dive', action: 'Swimming' }
  const base = makeFrame(), body = makeFrame(), heading = new Vector3()
  const pull = new Quaternion(), twist = new Quaternion(), hip = new Vector3(), shaft = new Vector3()
  const vertical = new Vector3(0, 1, 0), fronts = model.feet.map(f => f[0]).sort((a, b) => b - a)
  if (rowing) pose.transforms = Object.fromEntries(paddles.map(p => [p.part, new Matrix4()]))
  pose.feet = model.feet.map(([x, y, z], i) => {
    const row = fronts.indexOf(x) >> 1, pivot = model.parts.find(p => p.limb === i).pivot
    return { x, y, z, row, pivot, tripod: (row + Number(z > 0)) % 2, angle: Math.atan2(Math.abs(z - pivot.z), x - pivot.x),
      length: Math.hypot(x - pivot.x, y - pivot.y, z - pivot.z),
      position: new Vector3(), up: new Vector3(), uv: new Vector2(), lift: 0, planted: false }
  })
  return ({ seconds: t }) => {
    const beat = t / cycle + phase / TAU, bob = 1.75 * t + phase
    const a = TAU * (t + (rowing ? diveSurge(beat) - diveSurge(phase / TAU) : 0)) / lap + 2.35 * phase
    const turn = a + 0.21 * Math.sin(2 * a), s = Math.sin(turn), c = Math.cos(turn)
    water.sample(0.092 * s, 0.055 * c, t, base)
    heading.copy(base.forward).multiplyScalar(0.092 * c).addScaledVector(base.across, -0.055 * s)
    orient(pose, base.up, heading)
    pose.position.copy(base.position).addScaledVector(base.up, -span * (0.34 + 0.28 * Math.sin(bob)))
    // Nose follows the slope of the dive.
    pose.pitch = -0.21 * Math.cos(bob)
    pose.seconds = t
    orient(body, pose.up, pose.forward, 0, pose.pitch)
    body.position.copy(pose.position)
    if (rowing) {
      const back = diveFemur(beat) - 1.998, fold = 0.95 * diveFold(beat)
      for (const p of paddles) {
        const side = p.paddle
        hip.set(0.0009, -0.001, 0.0048 * side)
        shaft.set(-0.41, -0.13, 0.9 * side).normalize()
        pull.setFromAxisAngle(vertical, -side * back).multiply(twist.setFromAxisAngle(shaft, side * fold))
        const m = pose.transforms[p.part].makeRotationFromQuaternion(pull)
        shaft.copy(p.pivot).sub(hip).applyQuaternion(pull).add(hip)
        m.setPosition(shaft)
      }
    }
    for (const f of pose.feet) {
      let { x, y, z } = f
      if (!rowing && f.row) {
        // Back in a flat stroke, forward along a higher arc. The fringe
        // belongs to the body mesh, so the sweep stays close to it.
        const u = TAU * (beat + 0.5 * f.tripod), angle = f.angle - 0.2 * Math.cos(u)
        const drop = f.y - f.pivot.y + 0.14 * f.length * (Math.sin(u) < 0 ? Math.sin(u) ** 2 : 0)
        const reach = Math.sqrt(f.length ** 2 - drop ** 2)
        x = f.pivot.x + reach * Math.cos(angle)
        y = f.pivot.y + drop
        z = f.pivot.z + Math.sign(f.z) * reach * Math.sin(angle)
      }
      offset(f.position, body, x, y, z)
      f.up.copy(body.up)
      f.uv.set(0.092 * s, 0.055 * c)
    }
    return pose
  }
}

// The original eight retain their individual factories. These field profiles
// use the measured dimensions and leg anchors embedded in each extra pack.
export function makeFieldInsect({ model, phase = 0, ...providers } = {}) {
  const entry = insectSpecies[model?.key]
  if (!entry || entry.pack === 'core' || !model?.parts || model.motion !== entry.motion) {
    throw new TypeError('Expected an extended catalogue model')
  }
  if (!Number.isFinite(phase)) throw new TypeError('Expected a finite phase')
  const { motion } = entry
  const flight = !!beats[motion]
  if (flight && !providers.home?.position) throw new TypeError('Expected a home frame')
  if ((motion === 'flutter' || motion === 'forage') && typeof providers.flower !== 'function') {
    throw new TypeError('Expected a flower provider')
  }
  if ((dwell.has(motion) || ['silk', 'lace', 'sally'].includes(motion)) && typeof providers.perch !== 'function') {
    throw new TypeError('Expected a perch provider')
  }
  if (!flight && !dwell.has(motion)) {
    const surface = motion === 'dive' || motion === 'skate' ? 'water' : 'ground'
    if (typeof providers[surface]?.sample !== 'function') throw new TypeError('Expected a ' + surface + ' surface')
  }
  const options = { model, phase, ...providers }
  if (model.joints || motion === 'skate' || insectLeap(model.key)) return fieldWalk(options)
  if (motion === 'dive') return swimmer(options)
  return flight ? localFlight(options) ?? airborne(options, motion) : crawler(options, motion)
}
