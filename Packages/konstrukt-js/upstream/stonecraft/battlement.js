import { endCopingInset } from './joints.js'
import { coping, field } from './vineyard.js'

const roles = { 'wall-stone': 'merlon-stone', packing: 'merlon-stone', coping: 'merlon-cap' }

// Merlons continue the stations, beds and stones of the wall below, so they
// follow its curve. Each level run begins and ends with a merlon. That closes
// the steps of a wall on a slope. A level enclosure has as many gaps as merlons.
export function battlement(site, { height, bay, gap, width, cap = 'coping' }) {
  if (!['coping', 'none'].includes(cap)) throw new RangeError('Choose coping or none for the merlon caps.')
  if (bay - gap < .5) throw new RangeError('Leave at least 0.5 m of merlon between two gaps.')
  const { plan } = site
  const runs = []
  for (const { fromStation, toStation, topY } of plan.sections) {
    if (runs.length && Math.abs(runs.at(-1).y - topY) < 1e-9) runs.at(-1).to = toStation
    else runs.push({ from: fromStation, to: toStation, y: topY })
  }
  const ring = plan.closed && runs.length === 1
  if (!plan.closed) {
    runs[0].from += endCopingInset(plan, 'start')
    runs.at(-1).to -= endCopingInset(plan, 'end')
  }
  // Keep the coping of the merlons out of the bearing crowns of the wall.
  const crest = { ...plan, width, crowns: [] }
  const capHeight = cap === 'none' ? 0 : Math.min(plan.capHeight, height * .2)
  plan.merlons = []
  for (const { from, to, y } of runs) {
    const length = to - from + (ring ? 0 : gap)
    const n = length < 2 * gap + 1 ? 1 : Math.max(2, Math.round(length / bay))
    const merlon = length / n - gap, topY = y + height
    for (let i = 0; i < n; i++) {
      const index = plan.merlons.length
      const a = from + (ring ? gap / 2 : 0) + i * (merlon + gap)
      const b = !ring && i === n - 1 ? to : a + merlon
      const section = { index: plan.sections.length + index, fromStation: a, toStation: b,
        baseY: y, low: y - 1, topY, fieldTopY: topY - capHeight }
      const host = { ...site, plan: crest,
        member: (role, { section: _, ...fields }, ...rest) => site.member(roles[role], { ...fields, merlon: index }, ...rest) }
      field(host, section, a, b, y, section.fieldTopY)
      if (capHeight) coping(host, section)
      const p = site.at(a), q = site.at(b)
      plan.merlons.push({ from: { x: p.x, y, z: p.z }, to: { x: q.x, y, z: q.z }, width, topY })
    }
  }
}
