import { random, up } from '../crossings/geometry.js'
import { box, clip, frame, glaze, piece, place, strut, tones } from '../workshop/mill-parts.js'
import { bar, eye, heart, iron, oak, plank, timber, wear } from './parts.js'

const lime = 0xd6c6a4, red = 0x84442f, slate = 0x68594d
const post = .14

// The jambs, the opening in the boarding and the glazing share the
// clear bay. The drive bay stays open down to its low wooden sill.
function wall(m, plane, length, bays, h, closeEnds, openings, rendered, loft) {
  const part = (role, outline, front, back, color, grain, material = 'wood', tone) =>
    piece(m, role, material, color, plane, outline, front, back, { grain, tone })
  const beam = (role, a, b, y, top, grain = 'x', color = heart) =>
    part(role, box(a, b, y, top), 0, -post, color, grain)
  const span = (length - post) / bays
  const stop = i => (i - bays / 2) * span
  const plate = h - post
  const a = -length / 2 + (closeEnds ? 0 : post), b = -a
  beam('wall-plate', a, b, plate, h)
  for (let i = 0; i <= bays; i++) {
    if (!closeEnds && (!i || i === bays)) continue
    const x = stop(i)
    beam('wall-post', x - post / 2, x + post / 2, 0, plate, 'y')
    if (m.full) for (const y of [.08, plate - .09]) bar(m, 'frame-peg',
      place(plane, x, y, 0), place(plane, x, y, .012), .029, 'wood', wear)
  }

  for (let i = 0; i < bays; i++) {
    const l = stop(i) + post / 2, r = stop(i + 1) - post / 2, mid = (l + r) / 2
    const kind = openings[i], w = Math.min(.644, r - l - .09), bottom = 1.04, top = 1.78
    function fill(a, b, y, z) {
      if (b < a + .001 || z < y + .001) return
      if (rendered) {
        part('lime-panel', box(a, b, y, z), -.043, -.125, lime, 'y', 'stone', tones(m.plan.seed, i, .055))
        return
      }
      const n = m.full ? Math.max(1, Math.round((b - a) / .205)) : 1
      for (let j = 0; j < n; j++) {
        const x = k => a + (b - a) * k / n
        part('wall-board', box(x(j), x(j + 1), y, z), -.043 - (j % 2) * .008, -.089,
          plank, 'y', 'wood', tones(m.plan.seed ^ (i + 1) * 157, j, .17))
      }
    }
    if (kind === 'door') {
      const lintel = 1.98
      beam('lintel', l, r, lintel, lintel + .12)
      fill(l, r, lintel + .12, plate)
      const n = m.full ? 5 : 1
      for (let j = 0; j < n; j++) {
        const x = k => l + k * (r - l) / n
        part('door-board', box(x(j), x(j + 1), .008, lintel), -.026, -.071, red, 'y', 'wood', tones(m.plan.seed, j, .13))
      }
      if (m.full) {
        for (const y of [.25, lintel - .28]) {
          part('door-strap', box(l - .045, r - .19, y, y + .05), -.014, -.026, iron, 'x', 'metal')
          bar(m, 'pintle', place(plane, l, y - .025, -.006), place(plane, l, y + .075, -.006), .043)
          for (const x of [l + .085, r - .24]) bar(m, 'strap-nail', place(plane, x, y + .025, -.014),
            place(plane, x, y + .025, -.003), .019)
        }
        part('lock-plate', box(r - .193, r - .077, .89, 1.088), -.015, -.026, iron, 'y', 'metal')
        const stud = place(plane, r - .135, 1.02, .014)
        bar(m, 'latch-pin', place(plane, r - .135, 1.02, -.015), stud, .035)
        eye(m, 'door-pull', stud.clone().addScaledVector(up, -.053), plane.e, up, .054, .012)
      }
      continue
    }
    if (kind === 'loading') continue
    beam('wall-sill', l, r, 0, post)
    if (kind === 'shaft' || kind === 'open') {
      const height = kind === 'open' ? .74 : post
      if (height > post) fill(l, r, post, height)
      beam('hatch-sill', l, r, height, height + .075, 'x', wear)
      beam('lintel', l, r, 1.91, 2.04)
      fill(l, r, 2.04, plate)
      continue
    }
    if (kind === 'window') {
      fill(l, r, post, bottom - .095)
      beam('window-rail', l, r, bottom - .095, bottom, 'x', oak)
      fill(l, mid - w / 2, bottom, top)
      fill(mid + w / 2, r, bottom, top)
      glaze(m, plane, [mid - w / 2, mid + w / 2, bottom, top], {})
      fill(l, r, top, plate)
      if ((m.full || loft) && w + .315 < r - l) {
        for (const sign of [-1, 1]) {
          const x = mid + sign * (w * .5 + .137)
          part('shutter', box(x - .113, x + .113, bottom + .025, top - .015), .029, loft ? -.043 : -.005, red, 'y')
          for (const y of [bottom + .145, top - .16])
            part('shutter-cleat', box(x - .116, x + .116, y, y + .044), .044, .029, heart)
        }
      }
    } else {
      fill(l, r, post, plate)
      if (m.full || rendered) {
        const x = i < bays / 2 ? l : r, X = x === l ? r : l
        const shape = strut([x, post], [X, plate], .125, [l, r, post, plate])
        part('wall-brace', shape, -.004, -.043, oak, Math.atan2(plate - post, X - x))
      }
    }
  }
}

// Boards run down the fall. The ridge and eave planes also cut the
// rafters, gable boarding and bargeboards, including the overhang.
export function cabin(m, f, { length, width, floor, height, pitch, mill = false, loft = false }) {
  const { at, u, v } = f, a = length / 2, b = width / 2
  const eave = floor + height, ridge = eave + b * pitch
  const eaves = b + .29, end = a + .295, top = z => ridge - Math.abs(z) * pitch
  const along = (o, e) => frame(o, e, up, e.clone().cross(up))
  const bays = mill ? 5 : 3
  const back = mill ? [null, 'window', 'shaft', 'window', null] : [null, 'window', null]
  const front = mill ? ['window', 'open', 'open', 'door', null] : loft ? back : ['window', 'door', 'window']
  wall(m, along(at(0, b, floor), u), length, bays, height, true, back, !mill, loft)
  wall(m, along(at(0, -b, floor), u.clone().negate()), length, bays, height, true, front, !mill, loft)
  const seed = m.plan.seed, cap = .072
  for (const sign of [-1, 1]) {
    const e = v.clone().multiplyScalar(-sign)
    const plane = along(at(a * sign, 0, floor), e)
    wall(m, plane, width, 3, height, false, [null, loft && sign > 0 ? 'loading' : 'window', null], true, loft)
    const gable = along(at(a * sign, 0, eave), e)
    const count = m.full ? 2 * Math.round(b / .205) : 2
    for (let i = 0; i < count; i++) {
      const x = k => -b + width * k / count
      const shape = clip(clip(box(x(i), x(i + 1), 0, b * pitch + .15), (t, y) => (b - t) * pitch - y),
        (t, y) => (b + t) * pitch - y)
      piece(m, 'gable-board', 'wood', plank, gable, shape, -.009 * (i % 2), -.042,
        { grain: 'y', tone: tones(seed ^ 544, i, .18) })
    }
    if (m.full && !(loft && sign > 0)) {
      // The louvred loft shutter is hung on the gable face.
      const y = b * pitch * .31
      piece(m, 'loft-shutter', 'wood', heart, gable, box(-.28, .28, y, y + .5), .034, 0)
      for (let j = 0; j < 5; j++) piece(m, 'louvre', 'wood', oak, gable,
        box(-.231, .231, y + .05 + j * .083, y + .099 + j * .083), .064, .034)
    }
    const slope = along(at(0, 0, 0), v)
    const beam = (role, l, r, d, h, x, thick, color, tone) => {
      const lo = Math.min(l, r), hi = Math.max(l, r)
      const y = z => top(z) + d
      return piece(m, role, 'wood', color, slope, [[lo, y(lo)], [hi, y(hi)], [hi, y(hi) + h], [lo, y(lo) + h]],
        -x + thick / 2, -x - thick / 2, { grain: Math.atan(-sign * pitch), tone })
    }
    const rafters = m.full || loft ? Math.ceil(length / .81) : 2
    const outer = a - .117
    for (let j = 0; j <= rafters; j++) beam('rafter', 0, sign * eaves, 0, .132, outer * (j * 2 / rafters - 1), .096, heart)
    // The hoist roof has two courses of laths between the rafters,
    // supporting the narrow boards along both slopes.
    if (loft) for (const z of [.53, b - .24]) {
      let a = -end
      for (let j = 0; j <= rafters + 1; j++) {
        const x = j > rafters ? end : outer * (j * 2 / rafters - 1) - .048
        beam('roof-lath', sign * z, sign * (z + .104), .058, .074, (a + x) / 2, x - a, oak)
        a = x + .096
      }
    }
    const countBoards = m.full || loft ? Math.ceil(end * 2 / .237) : 1, step = end * 2 / countBoards
    for (let j = 0; j < countBoards; j++) {
      const x = -end + step * (j + .5), d = m.full || loft ? random(seed ^ (j + sign * 67)) * .042 : 0
      beam('roof-board', 0, sign * (eaves + d), .132, .039, x, step, slate, tones(seed + sign * 328, j, .22))
      if ((m.full || loft) && j) beam('cover-batten', sign * cap, sign * eaves, .171, .029, x - step / 2, .042, 0x806950, tones(seed, j))
    }
    for (const side of [-1, 1])
      beam('bargeboard', 0, sign * (eaves + .09), -.04, .211, (end + .023) * side, .046, red)
    timber(m, 'eaves-plate', at(-end, sign * b, eave - .038), at(-a, sign * b, eave - .038), .09, .076, v, heart)
    timber(m, 'eaves-plate', at(a, sign * b, eave - .038), at(end, sign * b, eave - .038), .09, .076, v, heart)
    // Both halves of the ridge have a raking seat on the boards.
    // The cover battens end at the cheeks of this cap.
    const lo = Math.min(0, sign * cap), hi = Math.max(0, sign * cap)
    const crest = z => ridge + .2875 - Math.abs(z) * .35
    piece(m, 'ridge', 'wood', heart, slope, [[lo, top(lo) + .171], [hi, top(hi) + .171],
      [hi, crest(hi)], [lo, crest(lo)]], end + .09, -end - .09, { grain: 'n' })
  }
  return { eave, ridge: ridge + .2875, doorWidth: (length - post) / bays - post }
}
