import { counts, measures } from '../limits.js'
import { Frame } from './mesh.js'
import { openingOutline } from './ornament.js'
import { glazedFace } from '../rooms/pane.js'

const DEG = Math.PI / 180
/** Plane of a leaf that hangs at s and has turned `angle` degrees out of the wall. Its tip lies `width` from the hinge. */
export function hingedFrame(frame, s, y, { width, side = 1, angle = 0, d = 0 } = {}) {
  measures({ width, side, angle, d })
  if (!(width > 0)) throw new RangeError('A leaf needs a width.')
  const e = frame.matrix(s, y, d).elements, a = angle * DEG, c = Math.cos(a) * side * width, n = Math.sin(a) * width
  const hinge = [e[12], e[14]], tip = [e[12] + e[0] * c + e[8] * n, e[14] + e[2] * c + e[10] * n]
  return side > 0 ? new Frame(hinge, tip, e[13]) : new Frame(tip, hinge, e[13])
}

/** The part of a polygon inside a rectangle. */
function clip(line, x0, y0, x1, y1) {
  for (const [k, v, sign] of [[0, x0, 1], [0, x1, -1], [1, y0, 1], [1, y1, -1]]) {
    const out = [], inside = p => (p[k] - v) * sign >= 0
    line.forEach((a, i) => {
      const b = line[(i + 1) % line.length]
      if (inside(a)) out.push(a)
      if (inside(a) !== inside(b)) { const t = (v - a[k]) / (b[k] - a[k]); out.push([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t]) }
    })
    line = out
  }
  return line
}
const PATTERNS = {
  cross: (w, h) => [1, -1].map(k => { const a = w * .085, r = (w / 2 - .045) * k, m = w / 2; return [[m - r - a, .045], [m - r + a, .045], [m + r + a, h - .045], [m + r - a, h - .045]] }),
  chevron: (w, h, side) => {
    const rise = w * .8 * side, pitch = Math.max(.2, h / 5), out = []
    for (let y = -w; y < h + w; y += pitch) { const l = rise > 0 ? y : y - rise; out.push([[0, l], [w, l + rise], [w, l + rise + pitch / 2], [0, l + pitch / 2]]) }
    return out
  },
  bands: (w, h) => [0, .42, .84].map(t => [[0, h * t + .01], [w, h * t + .01], [w, h * (t + .16) - .01], [0, h * (t + .16) - .01]])
}

/**
 * One leaf of boards in its own frame, from its left edge at 0 to `width`. `side` is 1 when the hinge is on the left.
 * `pattern` paints a cross, a chevron or bands over both faces.
 */
export function boardLeaf(mesh, frame, width, height, { style = 'boards', side = 1, thickness = .032, board = .14, pattern = null, zone = 'shutter', stripe = 'stripe', iron = 'iron' } = {}) {
  measures({ width, height, thickness, side })
  measures({ board }, .001, 100000)
  if (!['boards', 'panel', 'louvre'].includes(style)) throw new RangeError('Unknown leaf ' + style + '.')
  if (pattern && !PATTERNS[pattern]) throw new RangeError('Unknown pattern ' + pattern + '.')
  const t = thickness / 2, g = .003, box = (...a) => mesh.box(frame, ...a)
  if (style === 'boards') {
    const n = Math.max(1, Math.round(width / board)), w = width / n
    for (let i = 0; i < n; i++) box(i * w + g / 2, (i + 1) * w - g / 2, 0, height, -t, t, zone)
    for (const y of [.16, .84]) {
      box(.025, width - .025, height * y - .045, height * y + .045, t, t + .02, zone)
      const a = side > 0 ? 0 : width * .3
      box(a, a + width * .7, height * y - .014, height * y + .014, t + .02, t + .025, iron)
    }
  } else {
    const b = Math.min(.085, width * .22), rails = [0, height * .45, height - b * 1.2]
    for (const s of [g / 2, width - b]) box(s, s + b - g / 2, 0, height, -t, t, zone)
    for (const y of rails) box(b, width - b, y, y + b * 1.2, -t, t, zone)
    for (let i = 0; i < 2; i++) {
      const y0 = rails[i] + b * 1.2, y1 = rails[i + 1]
      if (style === 'panel') box(b, width - b, y0, y1, -t * .4, t * .4, zone)
      // Slats shed the rain to the outside.
      else for (let y = y0; y < y1 - .012; y += .045) mesh.loft([[[-t * .8, .05], [t * .8, 0], [t * .8, .008], [-t * .8, .058], [-t * .8, .05]]].flatMap(p => [b, width - b].map(s => p.map(([d, h]) => frame.at(s, Math.min(y + h, y1), d)))), zone, { crease: 10 })
    }
  }
  if (pattern) for (const line of PATTERNS[pattern](width, height, side)) {
    const o = clip(line, .02, .02, width - .02, height - .02), f = style === 'boards' ? t + .0005 : t
    if (o.length < 3) continue
    mesh.face(frame, o, stripe, { d: f + .001 })
    mesh.polygon([...(o.reduce((s, p, i) => { const q = o[(i + 1) % o.length]; return s + p[0] * q[1] - q[0] * p[1] }, 0) > 0 ? [...o].reverse() : o)].map(([s, y]) => frame.at(s, y, -t - .001)), stripe)
  }
}

/** Hinged shutters beside an opening. `open` in degrees, 0 closed and 176 flat against the wall, one number or `[left, right]`. */
export function shutters(mesh, frame, o, { open = 174, leaves = 2, d = .045, ...leaf } = {}) {
  if (leaves !== 1 && leaves !== 2) throw new RangeError('Shutters have one or two leaves.')
  const [l, r] = Array.isArray(open) ? open : [open, open], w = o.w / leaves
  boardLeaf(mesh, hingedFrame(frame, o.s - o.w / 2, o.y, { width: w, angle: l, d }), w, o.h, { ...leaf, side: 1 })
  if (leaves === 2) boardLeaf(mesh, hingedFrame(frame, o.s + o.w / 2, o.y, { width: w, side: -1, angle: r, d }), w, o.h, { ...leaf, side: -1 })
}

/**
 * Timber window: a frame in the opening, `wings` side by side below a transom at the share `transom` of the height, glazing
 * bars and a curtain. `open` turns the wings into the room, in degrees.
 */
export function casement(mesh, frame, o, { d = -.14, wings = 2, transom = .68, rows = 2, cols = 1, open = 0, frameWidth = .055, bar = .022, sash = 'sash', glass = 'glass', room = 'room', curtain = 'curtain', drawn = .3, rooms = mesh.rooms } = {}) {
  counts({ wings, rows, cols }, 1, 256)
  measures({ d, transom, frameWidth, bar, drawn })
  if (!(wings >= 1 && Number.isInteger(wings) && rows >= 1 && cols >= 1 && transom >= 0 && transom < 1)) throw new RangeError('Check wings, rows, cols and transom.')
  const f = frameWidth, a = o.s - o.w / 2, line = openingOutline(o), flat = (o.head ?? 'flat') === 'flat'
  const inner = openingOutline({ ...o, y: o.y + f, w: o.w - 2 * f, h: o.h - 2 * f, ...(o.rise && { rise: o.rise * (1 - 2 * f / o.w) }) })
  mesh.slab(frame, line, d - .06, d, sash, { holes: [inner], back: true })
  const top = o.y + o.h, yT = flat && !transom ? top : o.y + o.h * (transom || .68), w = (o.w - 2 * f) / wings
  // A single stationary window behind all wings. An open leaf swings in
  // front of the virtual room, never taking the room along on its hinges.
  const back = rooms && open ? d - .07 - w * Math.max(0, Math.sin(open * DEG)) : d - .5
  if (!rooms || open) mesh.loft([...line, line[0]].map(([s, y]) => [frame.at(s, y, d - .06), frame.at(s, y, back)]), room)
  if (rooms) glazedFace(mesh, frame, o, line, glass, open ? back : d - .035, rooms, !!open)
  else mesh.face(frame, line, room, { d: back })
  if (!flat || transom) {
    mesh.box(frame, a + f, a + o.w - f, yT - .035, yT + .035, d - .055, d + .02, sash)
    if (!rooms) mesh.face(frame, clip(inner, a, yT + .035, a + o.w, top), glass, { d: d - .035 })
  }
  const y0 = o.y + f, h = (yT === top ? top - f : yT - .035) - y0, r = .04
  for (let i = 0; i < wings; i++) {
    // Pairs open from the middle, a last odd wing hangs on the right.
    const side = i % 2 || i + 1 === wings && wings > 1 ? -1 : 1, s = a + f + (side > 0 ? i : i + 1) * w, leaf = hingedFrame(frame, s, y0, { width: w, side, angle: -open, d: d - .03 })
    mesh.slab(leaf, [[0, 0], [w, 0], [w, h], [0, h]], -.02, .02, sash, { holes: [[[r, r], [w - r, r], [w - r, h - r], [r, h - r]]], back: true })
    if (!rooms) mesh.face(leaf, [[r, r], [w - r, r], [w - r, h - r], [r, h - r]], glass)
    for (let k = 1; k < cols; k++) mesh.box(leaf, w * k / cols - bar / 2, w * k / cols + bar / 2, r, h - r, -.012, .012, sash)
    for (let k = 1; k < rows; k++) mesh.box(leaf, r, w - r, h * k / rows - bar / 2, h * k / rows + bar / 2, -.012, .012, sash)
  }
  if (!rooms && curtain && drawn) for (const k of [0, 1]) {
    const c = Math.min(.5, drawn) * (o.w - 2 * f), rings = []
    for (let i = 0; i <= 12; i++) rings.push([o.y + f, flat ? top - f : yT].map(y => frame.at(k ? a + o.w - f - c * (1 - i / 12) : a + f + c * i / 12, y, d - .16 + .025 * Math.sin(i * 1.9))))
    mesh.loft(rings, curtain, { crease: 60 })
  }
}

/** Door of boards or panels in an opening, `open` in degrees into the room. A round or flat arch above gets a fixed light. */
export function boardDoor(mesh, frame, o, { d = -.18, leaves = 1, hinge = 'left', open = 0, zone = 'wood', style = 'boards', glass = 'glass', sash = 'sash', room = 'room', iron = 'iron', ...leaf } = {}) {
  if (leaves !== 1 && leaves !== 2) throw new RangeError('A door has one or two leaves.')
  const flat = (o.head ?? 'flat') === 'flat', line = openingOutline(o), a = o.s - o.w / 2, y1 = flat ? o.y + o.h : line[2][1], w = o.w / leaves, h = y1 - o.y - (flat ? 0 : .07)
  mesh.face(frame, line, room, { d: d - .5 }); mesh.loft([...line, line[0]].map(([s, y]) => [frame.at(s, y, d), frame.at(s, y, d - .5)]), room)
  if (!flat) { mesh.box(frame, a, a + o.w, y1 - .07, y1, d - .03, d + .05, sash); mesh.face(frame, clip(line, a, y1, a + o.w, o.y + o.h), glass, { d }) }
  const sides = leaves === 2 ? [1, -1] : [hinge === 'left' ? 1 : -1]
  for (const side of sides) {
    const f = hingedFrame(frame, side > 0 ? a : a + o.w, o.y, { width: w, side, angle: -open, d })
    boardLeaf(mesh, f, w, h, { thickness: .045, zone, style, iron, ...leaf, side })
    if (side < 0 && leaves === 2) continue
    const s = side > 0 ? w - .1 : .1, y = Math.min(1.02, h * .55), z = .0425
    mesh.box(f, s - .02, s + .02, y - .1, y + .1, z - .02, z + .006, iron); mesh.box(f, side > 0 ? s - .1 : s - .01, side > 0 ? s + .01 : s + .1, y, y + .018, z + .02, z + .038, iron); mesh.box(f, s - .009, s + .009, y, y + .018, z, z + .03, iron)
  }
}
