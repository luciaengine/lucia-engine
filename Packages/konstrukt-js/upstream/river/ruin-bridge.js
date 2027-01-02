import { Assembly, xyz } from '../crossings/geometry.js'
import { axes, finish, gauge } from './parts.js'
import { buildStone, oldCrossing } from './bridge-stone.js'
import { buildTimber } from './bridge-timber.js'
import { fittings } from './toll-house.js'

export const ruinLimits = [48, 62]

// Conservative headroom between the shoes, below the straining beams.
// The complete barrel contributes its own measured intrados.
function soffit(f) {
  const quads = f.soffit ?? []
  for (const [a, b] of f.spans) {
    const s = f.sound ? 1.18 : f.r * .36
    const points = [[a + s, f.shoulder - .12], [a + .355 * (b - a), f.level - 1.23],
      [b - .355 * (b - a), f.level - 1.23], [b - s, f.shoulder - .12]]
    for (let i = 1; i < points.length; i++) {
      const p = (n, z) => xyz(f.at(points[n][0], z, points[n][1]))
      quads.push([p(i - 1, -2.04), p(i, -2.04), p(i, 2.85), p(i - 1, 2.85)])
    }
  }
  return quads
}

export function buildRuinBridge(kind, points, o, heightAt, site) {
  const frame = axes(points, ruinLimits), { at } = frame
  const foundation = o.foundation ?? 'ruins'
  if (foundation !== 'ruins' && foundation !== 'sound') throw new RangeError('Choose ruins or sound for foundation.')
  const middle = at(0, 0)
  const waterY = gauge(o, site, middle, heightAt ? heightAt(middle.x, middle.z) + 1.25 : 0)
  const bed = (x, z) => {
    const p = at(x, z)
    return heightAt ? heightAt(p.x, p.z) : waterY - (z > 1 ? .57 : 1.7)
  }
  const f = oldCrossing(frame, foundation === 'sound', waterY, bed)
  const m = new Assembly({ kind, anchors: points, closed: false, axisLength: f.length, width: 3.786, clearWidth: 3.4,
    detail: o.detail ?? 'full', seed: o.seed ?? 47, parts: [], footings: [], connectors: [], surfaces: [] })
  buildStone(m, f)
  buildTimber(m, f)
  const service = fittings(m, f)
  m.plan.waterline = f.waterline
  m.plan.ruinBridge = { foundation, waterY, clearWidth: m.plan.clearWidth, deckPath: f.deckPath, pier: f.pier,
    lanterns: f.lanterns, seams: f.seams, arches: f.arches, fallen: f.fallen, shoulders: f.seats, bearings: f.bearings,
    soffit: soffit(f), ...service }
  return finish(m, waterY)
}
