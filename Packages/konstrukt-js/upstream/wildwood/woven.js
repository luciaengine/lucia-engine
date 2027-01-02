import { Vector3 } from 'three'
import { clamp, mix, point, random, support, tau } from './track.js'

const willowBark = [0x896142, 0x93643c, 0xa9774c, 0x77523c, 0x88563d, 0x936337]
const hazelBark = [0x876349, 0xb18961, 0x966b4a, 0xa17c58, 0x795940, 0x8e704d]

function upright(model, id, seat, topY, radius, color) {
  const { x, z, footY } = seat
  model.rod(id, 'post', [new Vector3(x, footY, z), new Vector3(x, topY, z)], radius,
    { sides: 10, color, roughness: .016, data: { seat } })
  model.contacts.push({ member: id, support: 'ground', type: 'embedded', depth: seat.embedM })
}

// At a stake the switch bears against its near or far face. The alternating
// offset follows a half cosine, reaching zero halfway between stakes.
export function weave(model, {
  name, stops, length, base, height, diameter, position, random, closed = false, panel = false,
  width = diameter, divisions
}) {
  const last = stops.length - 1
  const samples = divisions ? divisions.length - 1 : model.low ? 3 : 6
  const rows = Math.max(2, Math.floor(height / (diameter * 1.075)))
  const pitch = height / rows
  const palette = panel ? hazelBark : willowBark
  for (let row = 0; row < rows; row++) {
    const id = name + '-switch-' + row
    const radius = width * random(.452, .498)
    const phase = random(0, tau), turn = row % 2 ? -1 : 1
    const grain = palette[Math.floor(random() * palette.length)]
    const rise = (row + .5) * pitch
    const line = []
    const knots = []
    for (let i = 0; i <= last * samples; i++) {
      const index = Math.min(last - 1, Math.floor(i / samples))
      const a = stops[index], b = stops[index + 1]
      const step = i - index * samples
      const t = divisions ? divisions[step] : step / samples
      const station = mix(a.s, b.s, t)
      const w = .5 - .5 * Math.cos(Math.PI * t)
      const contact = pole => pole.socket ? 0 : pole.r + radius - .0015
      const side = turn * (index % 2 ? -1 : 1)
      const offset = side * mix(contact(a), -contact(b), w)
      const sway = Math.sin(phase + tau * station / length) * pitch * .024
      const p = position(station, offset, base(station) + rise + sway)
      line.push(p)
      if (i % samples || (i === last * samples && closed)) continue
      const pole = stops[i / samples]
      const gap = Math.hypot(p.x - pole.x, p.z - pole.z) - radius - pole.r
      knots.push({ member: id, support: pole.id, type: pole.socket ? 'socket' : 'weave',
        side: Math.sign(offset), gap, at: point(p) })
    }
    if (!closed && !panel) {
      // The short straight tips hold the weave against the terminal posts.
      const tip = (i, j, s) => {
        const d = line[i].clone().sub(line[j]).normalize()
        return line[i].clone().addScaledVector(d, s)
      }
      const a = tip(0, 1, random(.065, .104)), b = tip(line.length - 1, line.length - 2, random(.065, .104))
      line.unshift(a)
      line.push(b)
    }
    model.rod(id, 'weaver', line, radius, {
      color: grain, sides: 6, roughness: .024, closed, pitch, data: { course: row, weave: name }
    })
    model.contacts.push(...knots)
  }
  return rows
}

export function wattle(model, track, settings) {
  const rng = random(settings.seed)
  const { height, spacing, diameter } = settings
  const { length, closed } = track
  let bays = Math.max(1, Math.round(length / spacing))
  if (closed) bays = Math.max(6, Math.round(bays / 2) * 2)
  const stops = []
  for (let i = 0; i < bays + (closed ? 0 : 1); i++) {
    const s = i * length / bays
    const r = rng(.030, .037)
    const seat = support(track, s, 0, r, .28 + height * .09)
    const id = 'stake-' + i
    upright(model, id, seat, seat.maximumY + height + rng(.104, .18), r, 0x966946)
    stops.push({ id, s, r, x: seat.x, z: seat.z })
  }
  if (closed) stops.push({...stops[0], s: length})
  const rows = weave(model, {
    name: 'wattle', stops, length, height, diameter, random: rng, closed,
    // Keep samples near the turns, with one straight run through the middle.
    divisions: model.low ? [0, .25, .75, 1] : undefined,
    base: s => track.at(s).y + .043,
    position: (s, offset, y) => {
      const p = track.frame(s)
      return new Vector3(p.x + p.nx * offset, y, p.z + p.nz * offset)
    }
  })
  return { bays, rows, pitch: length / bays }
}

export function hurdle(model, track, settings) {
  const { length, closed } = track
  const { height, diameter, bay } = settings
  const rng = random(settings.seed)
  const bays = Math.max(closed ? 4 : 1, Math.round(length / bay))
  const posts = Array.from({length: closed ? bays : bays + 1}, (_, i) => {
    const s = length * i / bays, radius = .055
    const seat = support(track, s, 0, radius, .42)
    return { id: 'post-' + i, seat, s, radius, top: -Infinity }
  })
  const panels = []
  for (let i = 0; i < bays; i++) {
    const a = posts[i], b = posts[(i + 1) % posts.length]
    const len = Math.hypot(b.seat.x - a.seat.x, b.seat.z - a.seat.z)
    if (len < .35) throw new RangeError('Leave at least 35 cm of clear run for a hurdle.')
    const tx = (b.seat.x - a.seat.x) / len, tz = (b.seat.z - a.seat.z) / len
    const position = (s, offset, y) => new Vector3(
      a.seat.x + s * tx - offset * tz, y, a.seat.z + s * tz + offset * tx)
    const name = 'panel-' + i
    const beam = .033, inset = .033
    // A rigid panel stays level. Sample the full chord including its front
    // and back edges. Each post carries the two independently stepped bays.
    const probes = Math.ceil(len / .12)
    let base = -Infinity
    for (let j = 0; j <= probes; j++) for (const offset of [-.04, 0, .04]) {
      const p = position(j / probes * len, offset, 0)
      base = Math.max(base, track.height(p.x, p.z))
    }
    base += .054
    const top = base + height
    a.top = Math.max(a.top, top + .09)
    b.top = Math.max(b.top, top + .09)
    const rails = []
    for (const [k, y] of [base + beam, top - beam].entries()) {
      const id = name + '-rail-' + k
      const line = [position(inset, 0, y), position(len - inset, 0, y)]
      model.rod(id, 'rail', line, beam, { sides: 8, color: 0x936a48, data: { panel: i } })
      rails.push(id)
      for (const post of [a, b]) model.contacts.push({
        member: id, support: post.id, type: 'socket', overlap: post.radius - inset
      })
    }
    const divisions = Math.max(2, Math.round(len / .285))
    const stops = []
    for (let j = 0; j <= divisions; j++) {
      if (j === 0 || j === divisions) {
        const post = j === 0 ? a : b
        stops.push({ s: j === 0 ? inset : len - inset, r: post.radius, id: post.id,
          x: post.seat.x, z: post.seat.z, socket: true })
        continue
      }
      const s = len * j / divisions, id = name + '-upright-' + j
      const r = clamp(diameter * .69, .018, .025)
      const foot = position(s, 0, base + beam), head = position(s, 0, top - beam)
      model.rod(id, 'upright', [foot, head], r, {
        sides: 7, color: 0xb48d5f, data: { panel: i }
      })
      for (const rail of rails) model.contacts.push({
        member: id, support: rail, type: 'socket', overlap: beam
      })
      stops.push({ id, s, r, x: foot.x, z: foot.z })
    }
    const rows = weave(model, {
      name, stops, length: len, height: height - 4 * beam, diameter, random: rng,
      base: () => base + 2 * beam, position, panel: true, divisions: model.low ? [0, .5, 1] : undefined
    })
    panels.push({ id: name, left: a.id, right: b.id, rails, rows, base, top, length: len })
  }
  for (const p of posts) upright(model, p.id, p.seat, p.top, p.radius, 0x815b3e)
  return { bays, panels }
}
