import { counts, measures } from '../limits.js'
import { Vector3 } from 'three'
import { Frame } from './mesh.js'
import { sphere } from './ornament.js'
import { hingedFrame } from './joinery.js'

/** Curve of a profile between two points `[d, y]`; `belly` above zero swells, below zero hollows. */
function sweep([d0, y0], [d1, y1], belly, n = 7) {
  return Array.from({ length: n + 1 }, (_, i) => { const t = i / n, k = Math.sin(t * Math.PI) * .4 * belly; return [d0 + (d1 - d0) * t + k * Math.abs(y1 - y0) * Math.sign(d1 - d0 || 1), y0 + (y1 - y0) * t - k * Math.abs(d1 - d0)] })
}
/** Four corners of a square body on a front, in the order `FacadeMesh.run` needs. */
const ring = (frame, s, w, d) => [[-1, 1], [1, 1], [1, -1], [-1, -1]].map(([i, j]) => { const p = frame.at(s + i * w / 2, 0, d + j * w / 2); return [p.x, p.z] })

/**
 * Free-standing gate pier with base, shaft, neck, frieze, spreading cap, pedestal and ball. `height` is the top of the cap;
 * `ball` its radius, 0 leaves pedestal and ball out. `panel` sinks a field into every side of the shaft.
 */
export function gatePier(mesh, frame, s, y, { width = .8, height = 3.6, d = 0, base = .5, cap = width * .4, ball = width * .3, panel = true, zone = 'stone', trim = zone } = {}) {
  measures({ width, height, d, base, cap, ball })
  if (!(width > .2 && height > base + width && cap >= 0 && ball >= 0)) throw new RangeError('Check the size of the pier.')
  const at = frame.at(s, y, d).y, line = ring(frame, s, width, d), run = (p, z, o = line) => mesh.run(o, p, z, { closed: true, y: at })
  const neck = height - width * 1.05, frieze = height - width * .62, b = width * .1
  run([[b, 0], [b, base * .78], [0, base * .78]], zone)
  run([[b, base * .76], [b + .02, base * .8], [b + .025, base * .88], ...sweep([b + .01, base * .9], [0, base + .07], -.7)], trim)
  const w = width * .3, y0 = base + .22, y1 = neck - .14, sunk = panel && y1 > y0 + .3
  for (let i = 0; i < 4; i++) {
    const a = line[i], c = line[(i + 1) % 4], side = new Frame(a, c, at), m = width / 2, o = [[m - w, y0], [m + w, y0], [m + w, y1], [m - w, y1]], e = .035
    mesh.face(side, [[0, base], [width, base], [width, height - .1], [0, height - .1]], zone, { holes: sunk ? [o] : [], reveal: .03 })
    if (sunk) { mesh.face(side, o, zone, { d: -.03 }); mesh.strip(side, [...o].reverse(), [[-e, .002], [-e, .016], [-e * .4, .02], [0, .004]], trim, { closed: true }) }
  }
  run([[0, neck], [.03, neck + .02], [.035, neck + .05], [.008, neck + .075], [0, neck + .075]], trim)
  run([[0, frieze - .02], [.025, frieze], [.03, frieze + .03], ...sweep([.03, frieze + .035], [cap * .8, height - .13], -.8, 9), [cap * .84, height - .1], [cap, height - .08], [cap, height], [cap - .04, height + .035]], trim)
  // Weathered top, then the foot of the ball.
  const p = width * .3; run([[cap - .04, height + .035], [p - width / 2, height + .09]], trim)
  if (!ball) { mesh.polygon(line.map(([x, z], i) => new Vector3(x + (line[(i + 2) % 4][0] - x) * .2, at + height + .09, z + (line[(i + 2) % 4][1] - z) * .2)), trim); return }
  const foot = ring(frame, s, 2 * p, d), h = ball * 1.1, t = height + .07
  mesh.run(foot, [[0, 0], [.03, .02], [.03, h * .22], [0, h * .3], ...sweep([-.01, h * .34], [-p * .62, h * .9], -.9), [-p * .55, h * .94], [-p * .55, h], [-p, h + .01]], trim, { closed: true, y: at + t })
  const c = frame.at(s, y, d); sphere(mesh, new Vector3(c.x, at + t + h + ball * .93, c.z), ball, trim, 28)
}

/** Points of a scroll that unwinds from r0 to r1 round `[cx, cy]`. */
export function scrollLine(cx, cy, r0, r1, start, turns, n = Math.ceil(Math.abs(turns) * 18)) {
  counts({ n }, 1, 4096)
  measures({ r0, r1, start, turns })
  return Array.from({ length: n + 1 }, (_, i) => { const t = i / n, a = start + turns * 2 * Math.PI * t, r = r0 + (r1 - r0) * t ** .8; return [cx + Math.cos(a) * r, cy + Math.sin(a) * r] })
}
/** Flat bar bent along a line on a front. */
export function ironStrap(mesh, frame, line, { width = .014, depth = .02, d = 0, zone = 'iron', closed = false } = {}) {
  const w = width / 2, t = depth / 2
  mesh.strip(frame, line, [[-w, d - t], [-w, d + t], [w, d + t], [w, d - t], [-w, d - t]], zone, { closed, crease: 30 })
}

const CROWNS = { flat: () => 0, swept: t => -(Math.sin(t * Math.PI / 2) ** 2), arched: t => Math.sin(t * Math.PI / 2) }
/**
 * Wrought-iron gate between s0 and s1: bars, rails, a band of C-scrolls and large volutes. `crown` runs `flat`, `swept` down
 * or `arched` up from the hinges to the middle by `rise`. `open` in degrees, one number or `[left, right]`, turns the leaves outwards.
 */
export function ironGate(mesh, frame, s0, s1, y, { height = 2, rise = .3, crown = 'swept', leaves = 2, open = 0, d = 0, pitch = .1, bar = .016, band = .36, rows = 2, volutes = true, zone = 'iron' } = {}) {
  counts({ rows }, 0, 256)
  measures({ height, rise, d, pitch, bar, band })
  const W = s1 - s0, [l, r] = Array.isArray(open) ? open : [open, open], form = CROWNS[crown]
  if (!form) throw new RangeError('Unknown crown ' + crown + '.')
  if (!(W > .3 && height > .8 && pitch > .03 && Number.isInteger(rows) && rows >= 0) || leaves !== 1 && leaves !== 2) throw new RangeError('Check the size of the gate.')
  const w = W / leaves - .006
  for (const side of leaves === 2 ? [1, -1] : [1]) {
    const f = hingedFrame(frame, side > 0 ? s0 : s1, y, { width: w, side, angle: side > 0 ? l : r, d }), X = t => side > 0 ? t * w : w - t * w
    const top = t => height + rise * form(leaves === 1 ? Math.min(t, 1 - t) * 2 : t), box = (a, b, y0, y1, z) => mesh.box(f, Math.min(a, b), Math.max(a, b), y0, y1, -z, z, zone)
    const n = Math.max(2, Math.round(w / pitch)), step = w / n, b = bar / 2, y0 = .07, y1 = rows ? y0 + band : y0, mid = Math.max(1.05, y1 + .2)
    box(X(0), X(.045 / w), 0, top(0) + .06, .022); box(X(1), X(1 - .035 / w), 0, top(1) + .04, .018)
    for (let i = 1; i < n; i++) { const x = i * step, t = side > 0 ? i / n : 1 - i / n; box(x - b, x + b, .05, top(t), b) }
    box(0, w, .035, .07, .014); box(0, w, mid, mid + .024, .012); if (rows) box(0, w, y1, y1 + .02, .012)
    ironStrap(mesh, f, Array.from({ length: 25 }, (_, i) => [w * i / 24, top(side > 0 ? i / 24 : 1 - i / 24)]), { width: .03, depth: .034, zone })
    const h = (y1 - y0) / rows - .008
    // Pairs of C-scrolls stand back to back at every second bar.
    if (rows) for (let i = 0; i < n; i++) for (let k = 0; k < rows; k++) for (const m of [1, -1]) {
      const R = Math.min(h * .27, step * .3), up = scrollLine(R * .7 * m, h - R, R * .15, R, m > 0 ? -Math.PI * .9 : -Math.PI * .1, 1.35 * m, 14)
      mesh.repeat(['c-scroll', h.toFixed(3), step.toFixed(3), m, zone].join(), p => ironStrap(p, IDENTITY, [...up, ...[...up].reverse().map(([x, q]) => [x, h - q])], { width: .009, depth: .012, zone }), f.matrix((i + .5) * step, y0 + .004 + k * (h + .008), 0))
    }
    if (volutes) for (const [cx, cy, q, a, turns] of [[.3, .72, .24, .4, 1.7], [.72, .62, .2, 2.6, -1.6], [.5, .24, .14, 1.2, 1.5]]) {
      const low = mid + .05, room = height + Math.min(0, rise * form(.72)) - low, R = Math.min(q * w, q * room)
      ironStrap(mesh, f, scrollLine(X(cx), low + room * cy, R * .1, R, a, turns * side), { width: .016, depth: .018, d: b + .007, zone })
    }
  }
}
const IDENTITY = { at: (s, y, d = 0) => new Vector3(s, y, d) }
