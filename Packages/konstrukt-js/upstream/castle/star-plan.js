import { counts, measures } from '../limits.js'
import { clockwise, offset, planeMap } from './stonework.js'
import { ring } from './parts.js'

export const point = (map, u, d) => {
  const [x, , z] = map(u, 0, d)
  return [x, z]
}

function checkOutline(q) {
  const turn = ([x, z], [a, b], [c, d]) => (a - x) * (d - z) - (b - z) * (c - x)
  for (let i = 0; i < q.length; i++) {
    const a = q[i], b = q[(i + 1) % q.length]
    for (let j = i + 2; j < q.length; j++) {
      const c = q[j], d = q[(j + 1) % q.length]
      if (turn(a, b, c) * turn(a, b, d) < 0 && turn(c, d, a) * turn(c, d, b) < 0)
        throw new RangeError('The site is too tight or has crossing fronts.')
    }
  }
}

// Project each shoulder onto the opposite line of defence.
export function starFortPlan({ sides = 5, sideLength = 350, outline, defenceAngle, ravelins = false } = {}) {
  let tips
  if (outline) {
    tips = outline.map(([x, z]) => { measures({ x, z }); return [x, z] })
    if (tips.length && tips[0].every((v, i) => v === tips.at(-1)[i])) tips.pop()
    sides = tips.length
    tips = clockwise(tips)
  } else {
    counts({ sides }, 4, 24)
    measures({ sideLength }, 180, 800)
    tips = ring([0, 0], sideLength / (2 * Math.sin(Math.PI / sides)), sides, -Math.PI / 2 - Math.PI / sides)
  }
  counts({ sides }, 4, 24)
  if (Array.isArray(defenceAngle) && defenceAngle.length !== sides) throw new RangeError('Give one angle per front.')
  checkOutline(tips)
  const trace = [], counter = [], islands = [], outer = offset(tips, 23)
  const fronts = tips.map((a, i) => {
    const j = (i + 1) % sides, map = planeMap(a, tips[j]), L = map.length
    measures({ length: L }, 180 - 1e-8, 800 + 1e-8)
    const angle = (Array.isArray(defenceAngle) ? defenceAngle[i] : defenceAngle)
      ?? Math.atan(2 / (sides === 4 ? 8 : sides === 5 ? 7 : 6)) * 180 / Math.PI
    measures({ defenceAngle: angle }, 12, 21)
    const t = angle * Math.PI / 180, c = Math.cos(t), s = Math.sin(t)
    const x = .3 * L * c, y = .3 * L * s, f = (L - x) * c + y * s
    const u = L - f * c, d = f * s
    const p = (v, w) => point(map, v, w)
    const curtain = [p(u, d), p(L - u, d)]
    trace.push(a, p(x, y), ...curtain, p(L - x, y))
    // Keep the counterscarp outside the extended face even on long fronts.
    const island = i && ravelins, bank = .32 * L * s / c - 23
    counter.push(outer[i], p(.32 * L, bank))
    if (island) {
      islands.push([p(.38 * L, d - 16), p(.5 * L, d - .19 * L), p(.62 * L, d - 16)])
      counter.push(p(.5 * L, d - .19 * L - 24))
    }
    counter.push(p(.68 * L, bank))
    return { curtain, angle, length: L, ditch: d - bank }
  })
  // Keep the first curtain available for the bridge.
  const inner = offset(trace, -12)
  for (let i = 0; i < trace.length; i++) {
    const j = (i + 1) % trace.length
    const [x, , z] = planeMap(trace[i], trace[j]).tangent()
    if ((inner[j][0] - inner[i][0]) * x + (inner[j][1] - inner[i][1]) * z < 5)
      throw new RangeError('Leave room for the rampart behind each face.')
  }
  for (const q of [trace, inner, counter]) checkOutline(q)
  return { tips, fronts, trace, inner, counter, islands }
}
