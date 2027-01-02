import { Matrix4, Vector3 } from 'three'
import { xyz } from '../crossings/geometry.js'

const v = p => new Vector3().copy(p)
const rad = Math.PI / 180
const section = (id, partIds) => ({ id, partIds, driven: true, min: 0, max: 0, initial: 0 })

// Driven sections participate in the ordinary material partition but
// have no independent control. This keeps both journals coaxial at all tides.
export function shipChannels({ shipMill: s, parts }) {
  const drives = [section('lantern', s.wheel.gear.partIds), section('runner', s.wheel.gear.spur.partIds),
    section('gangway', s.gangway.partIds),
    ...s.chains.map(c => section(c.hull, c.partIds))]
  const separate = new Set([...s.wheel.partIds, ...drives.flatMap(c => c.partIds)])
  const moving = parts.filter(p => !separate.has(p.id) && !/^(anchor-|bank-pin|hinge-post)/.test(p.role))
  return [
    { id: 'wheel', min: -360, max: 360, initial: s.wheel.angle, unit: 'deg', partIds: s.wheel.partIds },
    { id: 'waterLevel', min: s.minWaterY, max: s.maxWaterY, initial: s.waterY, unit: 'm', partIds: moving.map(p => p.id) },
    ...drives
  ]
}

export function matrixSections(byId) {
  for (const c of byId.values()) {
    c.node.matrixAutoUpdate = false
    c.node.matrix = c.transform
  }
  return (id, p, a) => {
    const { transform } = byId.get(id), axis = v(a), center = v(p)
    const undo = new Matrix4().makeTranslation(-p.x, -p.y, -p.z)
    return (angle, lift = 0) => {
      transform.makeRotationAxis(axis, angle).setPosition(center.x, center.y + lift, center.z).multiply(undo)
    }
  }
}

export function craneChannels({ ruinBridge: r, parts }) {
  const h = r.hoist, ids = test => parts.filter(test).map(p => p.id)
  return [
    { id: 'basket', min: h.minHeight, max: h.maxHeight, initial: h.basket.y - r.waterY, unit: 'm',
      partIds: ids(p => p.role.startsWith('basket') || p.role === 'hoist-eye') },
    section('fall', ids(p => p.role === 'hoist-fall')),
    section('windlass', ids(p => p.pulley === 'windlass' || /^winch-(crank|grip|lay)$/.test(p.role))),
    section('heel-sheave', ids(p => p.pulley === 'heel-sheave')),
    section('sheave', ids(p => p.pulley === 'sheave'))
  ]
}

export function linkCrane(plan, byId) {
  const { ruinBridge: r } = plan, h = r.hoist, pivot = matrixSections(byId)
  const basket = byId.get('basket'), fall = byId.get('fall').transform
  const turns = [['windlass', h.drum, h.drumRadius], ['heel-sheave', h.heel, h.sheaveRadius],
    ['sheave', h.sheave, h.sheaveRadius]].map(([id, p, radius]) => ({ spin: pivot(id, p, h.axis), radius }))
  const rope = plan.parts.find(p => p.role === 'hoist-fall')
  let dy = 0
  function update() {
    const next = basket.value - basket.initial
    if (next === dy) return
    dy = next
    basket.transform.makeTranslation(0, dy, 0)
    // Keep the tangent fixed. Only the free fall pays out. The drum
    // and both sheaves turn by the same length of line at their rims.
    const k = dy / rope.length
    fall.makeScale(1, 1 - k, 1).setPosition(0, h.fall.y * k, 0)
    for (const { spin, radius } of turns) spin(-dy / radius)
    for (const c of byId.values()) c.node.matrixWorldNeedsUpdate = true
  }
  function pose() {
    const lift = p => ({ ...p, y: p.y + dy })
    return { ...plan, ruinBridge: { ...r, hoist: { ...h, hook: lift(h.hook), basket: lift(h.basket) } } }
  }
  return { update, pose }
}

export function linkShip(plan, byId) {
  const { shipMill: s } = plan, { wheel, gangway } = s
  const level = byId.get('waterLevel'), rotor = byId.get('wheel'), boat = level.transform
  const u = v(s.downstream), shifts = s.chains.map(c => {
    const run = v(c.fairlead).sub(c.anchor).dot(u)
    return { matrix: byId.get(c.hull).transform, start: v(c.anchor).dot(u), run }
  })
  const pivot = matrixSections(byId)
  const spin = pivot('wheel', wheel.pivot, wheel.axis)
  const pinion = pivot('lantern', wheel.gear.pivot, wheel.gear.axis)
  const runner = pivot('runner', wheel.gear.spur.pivot, wheel.gear.spur.axis)
  const swing = pivot('gangway', gangway.hinge, gangway.axis)
  const initial = Math.asin(gangway.rise / gangway.length)
  const ramp = byId.get('gangway').transform
  let angle = rotor.value, water = level.value
  function update() {
    if (angle === rotor.value && water === level.value) return
    const dy = level.value - s.waterY, a = (rotor.value - wheel.angle) * rad
    spin(a, dy)
    pinion(-a * wheel.gear.ratio, dy)
    runner(a * wheel.gear.runnerRatio, dy)
    if (water !== level.value) {
      boat.makeTranslation(0, dy, 0)
      swing(initial - Math.asin((gangway.rise + dy) / gangway.length), 0)
      // Distribute the change of height down each paid-out chain, from
      // zero at the anchor shackle to the full change at the stem.
      for (const { matrix, start, run } of shifts) {
        const k = dy / run
        matrix.set(1, 0, 0, 0, k * u.x, 1, k * u.z, -k * start, 0, 0, 1, 0, 0, 0, 0, 1)
      }
    }
    for (const c of byId.values()) c.node.matrixWorldNeedsUpdate = true
    angle = rotor.value
    water = level.value
  }
  function pose() {
    const at = p => xyz(v(p).applyMatrix4(boat)), toBank = p => xyz(v(p).applyMatrix4(ramp))
    const result = placeShip(s, at, xyz)
    result.gangway.hinge = { ...gangway.hinge }
    result.gangway.tip = toBank(gangway.tip)
    result.gangway.rise = gangway.rise + (water - s.waterY)
    result.chains.forEach((c, i) => { c.anchor = { ...s.chains[i].anchor } })
    result.minWaterY = s.minWaterY
    result.maxWaterY = s.maxWaterY
    result.bedClearance = s.bedClearance + (water - s.waterY)
    result.wheel.angle = angle
    return { ...plan, shipMill: result, waterline: result.hulls[0].waterline,
      connectors: plan.connectors.map(c => ({ ...c, position: (c.id === 'bank' ? toBank : at)(c.position) })),
      surfaces: plan.surfaces.map(surface => ({ ...surface, points: surface.points.map(surface.id === 'gangway' ? toBank : at) })) }
  }
  function advance(seconds, flowSpeed, waterLevel = level.value) {
    if (!Number.isFinite(seconds) || seconds < 0 || !Number.isFinite(flowSpeed))
      throw new RangeError('Use non-negative seconds and a finite signed flow speed in m/s.')
    // Approximate a sparse undershot wheel with a paddle speed of
    // one third the current. A still frame preserves an exact 360° pose.
    const delta = seconds * (flowSpeed / 3) / (wheel.radius * rad)
    return { wheel: delta === 0 ? rotor.value : (rotor.value + delta) % 360, waterLevel }
  }
  return { update, pose, advance }
}

export function placeShip(s, at, direction) {
  const { wheel: w, gangway: g, hoist } = s
  const y = (value, p = w.pivot) => at({ ...p, y: value }).y
  const moving = p => ({ ...p, partIds: [...p.partIds] })
  const pinion = g => ({ ...moving(g), pivot: at(g.pivot), axis: direction(g.axis) })
  return { ...s, downstream: direction(s.downstream), waterY: y(s.waterY), minWaterY: y(s.minWaterY), maxWaterY: y(s.maxWaterY),
    hulls: s.hulls.map(h => ({ ...h, deckY: y(h.deckY, h.outline[0]), keelY: y(h.keelY, h.bottom[0]),
      waterline: h.waterline.map(at), outline: h.outline.map(at), bottom: h.bottom.map(at) })),
    chains: s.chains.map(c => ({ ...moving(c), anchor: at(c.anchor), fairlead: at(c.fairlead) })),
    hoist: { base: at(hoist.base), sheave: at(hoist.sheave), hook: at(hoist.hook) },
    gangway: { ...moving(g), hinge: at(g.hinge), tip: at(g.tip), axis: direction(g.axis) },
    wheel: { ...moving(w), pivot: at(w.pivot), axis: direction(w.axis),
      shaft: { ...w.shaft, from: at(w.shaft.from), to: at(w.shaft.to) },
      bearings: w.bearings.map(b => ({ ...b, center: at(b.center) })),
      gear: { ...pinion(w.gear), spur: pinion(w.gear.spur) } }
  }
}
