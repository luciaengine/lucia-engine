import { containing } from './soil.js'

// Continuous contacts retain the last *rasterized* point. Distance is
// accumulated in metres, independent of the frame rate. A skipped sample
// therefore never leaves a hole in a later sweep. One-shots bypass this path.
export function continuous(bed, capacity, stamp) {
  const values = new Float64Array(capacity * 12)
  const live = new Uint8Array(capacity)
  const event = {
    x: 0, z: 0, dx: 0, dz: -1, fromX: 0, fromZ: 0, kind: '', profile: '', side: 1,
    width: 0, length: 0, pressure: 0, phase: 0, impact: 0, gait: '', favour: 1,
    speed: 0, slope: 0, slide: 0, drag: false, travel: 0, slip: 0, steer: 0,
    transfer: 0, fromTravel: 0, tread: '', pitch: 0, fromPressure: 0, fromTransfer: 0,
  }
  function track(slot, mark, end = false) {
    if (!Number.isInteger(slot) || slot < 0 || slot >= capacity) throw RangeError('Invalid contact slot')
    const { x, z, pressure = 1, phase = 1, slip = 0, steer = 0, dx = 0, dz = -1, transfer = 0 } = mark
    if (!Number.isFinite(x + z + pressure + phase + slip + steer + dx + dz + transfer))
      throw RangeError('Expected finite contact data')
    if (pressure < 0 || !Number.isFinite((mark.width ?? 0) + (mark.length ?? 0) + (mark.travel ?? 0) +
      (mark.impact ?? 0) + (mark.speed ?? 0) + (mark.pitch ?? 0) + (mark.slope ?? 0) + (mark.slide ?? 0)) ||
      (mark.width ?? 1) <= 0 || (mark.length ?? 1) <= 0) return false
    const k = slot * 12, g = containing(bed, x, z)
    const vx = x - values[k], vz = z - values[k + 1]
    const path = Math.sqrt(vx * vx + vz * vz)
    const tyre = mark.kind === 'tyre', rolling = tyre || mark.kind === 'sledge'
    const stepping = bed.pack && mark.gait !== 'run' && (mark.kind === 'boot' ||
      (!mark.kind || mark.kind === 'foot') && (!mark.profile || mark.profile === 'boot'))
    const connected = live[slot] && path < Math.max(.85, 2 * (mark.length ?? .28))
    // A caller can release a slot one or more samples after toe-off.
    // Keep the roll latched until release even if phase stays at one.
    const phased = stepping && (phase < 1 || connected && values[k + 9] === 1)
    const direction = vx * dx + vz * dz < 0 ? -1 : 1
    const travel = mark.travel ?? (connected ? values[k + 10] + direction * path * (1 + slip) : 0)
    if (connected && g && !end && pressure > 0) {
      // Stagger the first update for groups of wheels starting together.
      const stride = bed.pack && mark.kind === 'sledge' ? Math.min(.045, g.step * 2.45) :
        Math.min(rolling ? .196 : .135, .017 + 1.84 * g.step)
      const rate = values[k + 11] ? 1 : .15 + (slot * .618033989 % 1) * .85
      const threshold = g.step < .015 ? .055 : .165
      if (path < stride * rate && Math.abs(phase - values[k + 3]) < (phased ? .023 : threshold) &&
        Math.abs(pressure - values[k + 2]) < threshold &&
        Math.abs(slip - values[k + 4]) < .145 && Math.abs(steer - values[k + 5]) < .077 &&
        Math.abs(dx - values[k + 6]) + Math.abs(dz - values[k + 7]) < .105 &&
        Math.abs(transfer - values[k + 8]) < .099 &&
        (!tyre || Math.abs(travel - values[k + 10]) < stride * rate)) return false
    }
    const previousX = connected ? values[k] : x, previousZ = connected ? values[k + 1] : z
    if (!g || pressure === 0 && !(connected && rolling && path > 1e-5)) {
      live[slot] = 0
      return false
    }
    event.fromPressure = connected ? values[k + 2] : pressure
    event.fromTransfer = connected ? values[k + 8] : transfer
    event.fromTravel = connected ? values[k + 10] : travel
    // Do not write to the caller's borrowed record or retain it between ticks.
    event.x = x
    event.z = z
    event.dx = dx
    event.dz = dz
    event.fromX = rolling || mark.drag ? previousX : x
    event.fromZ = rolling || mark.drag ? previousZ : z
    event.kind = mark.kind
    event.profile = mark.profile
    event.side = mark.side
    event.width = mark.width
    event.length = mark.length
    event.pressure = pressure
    event.phase = phase
    event.impact = mark.impact
    event.gait = mark.gait
    event.favour = mark.favour
    event.speed = mark.speed
    event.slope = mark.slope
    event.slide = mark.slide
    event.drag = mark.drag
    event.travel = travel
    event.slip = slip
    event.steer = steer
    event.transfer = transfer
    event.tread = mark.tread
    event.pitch = mark.pitch
    // Prepare and rasterize first. Invalid samples cannot advance the
    // starting point of the next sweep or corrupt its accumulated travel.
    // A final phase of one still belongs to this roll. A complete
    // one-shot or an unstaged contact keeps its original impression.
    if (!stamp(event, slot, phased)) return false
    live[slot] = pressure > 0 && !end ? 1 : 0
    values[k] = x
    values[k + 1] = z
    values[k + 2] = pressure
    values[k + 3] = phase
    values[k + 4] = slip
    values[k + 5] = steer
    values[k + 6] = dx
    values[k + 7] = dz
    values[k + 8] = transfer
    values[k + 9] = phased ? 1 : 0
    values[k + 10] = travel
    values[k + 11] = connected ? 1 : 0
    return true
  }
  return { track, reset() { live.fill(0) }, bytes: values.byteLength + live.byteLength }
}
