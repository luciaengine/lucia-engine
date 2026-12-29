import { Color, Vector3 } from 'three'
import { clamp, mix, point, random, support, tau } from './track.js'

const greens = [0x789036, 0x9cad44, 0x5c802e, 0x658442, 0x99a641]
const bark = [0x8c7041, 0x80643b, 0x72653b, 0xa2783d, 0x917949]

// A wall plant takes a local XY path and an outward normal. Keep the actual
// three-dimensional stem as well as the projection and its signed relief.
function guide(id, line, radius, direction) {
  const root = line[0], tip = line.at(-1)
  const tangent = tip.clone().sub(root).setY(0).normalize().multiplyScalar(direction)
  const normal = new Vector3(-tangent.z, 0, tangent.x)
  const path = [], depth = []
  for (const p of line) {
    const d = p.clone().sub(root)
    path.push([d.dot(tangent), d.y])
    depth.push(d.dot(normal))
  }
  return { id, points: line.map(point), radius, origin: root.toArray(), normal: normal.toArray(), path, depth }
}

function shoot(model, id, parent, root, rng, vigorous) {
  const length = vigorous ? rng(.24, .45) : rng(.12, .29)
  const yaw = rng(0, tau), lean = rng(.19, .65)
  const dx = Math.cos(yaw), dz = Math.sin(yaw)
  const line = [root]
  for (let k = 1; k <= 5; k++) {
    const t = k / 5
    const d = length * lean * (t + .17 * Math.sin(Math.PI * t))
    const across = t * rng(-.017, .017)
    line.push(new Vector3(root.x + dx * d - dz * across, root.y + t * length, root.z + dz * d + dx * across))
  }
  model.rod(id, 'shoot', line, t => mix(.0045, .0014, t),
    { sides: 4, color: 0x869442, data: { parent } })
  model.contacts.push({ member: id, support: parent, type: 'bud', at: point(root) })
  const leaves = []
  const count = vigorous ? 11 : 7
  for (let i = 0; i < count; i++) {
    const t = (i + .6) / count
    const segment = Math.floor(t * 5)
    const p = line[segment].clone().lerp(line[segment + 1], t * 5 - segment)
    const angle = yaw + i * 2.4 + rng(-.23, .23)
    const dir = new Vector3(Math.cos(angle), rng(.05, .75), Math.sin(angle)).normalize()
    const side = new Vector3(-dir.z, rng(-.44, .44), dir.x).normalize()
    const size = rng(.068, .14) * (1.13 - .43 * t)
    const mid = p.clone().addScaledVector(dir, size * .44)
    mid.y += size * .105
    const ridge = mid.clone()
    ridge.y += size * .036
    const left = mid.clone().addScaledVector(side, size * .108)
    const right = mid.clone().addScaledVector(side, -size * .108)
    const tip = p.clone().addScaledVector(dir, size)
    tip.y -= (1 - t) * size * .27
    const color = new Color(greens[Math.floor(rng() * greens.length)])
    if (!model.low || i % 2 === 0) leaves.push({ points: [p, right, ridge, left, tip], color })
  }
  model.leaves(id + '-leaves', leaves, id)
}

function wrap(model, id, f, y, radius, first, second) {
  const turns = model.low ? 8 : 12
  const line = Array.from({ length: turns + 1 }, (_, i) => {
    const a = i / turns * tau
    const along = Math.cos(a) * radius * 1.48
    const across = Math.sin(a) * radius * 2.09
    return new Vector3(f.x + along * f.tx + across * f.nx, y + Math.sin(a * 2) * .003,
      f.z + along * f.tz + across * f.nz)
  })
  model.rod(id, 'tie', line, clamp(radius * .3, .0025, .0045), {
    closed: true, material: 'binding', color: 0xc3a36a, sides: 5, data: { first, second }
  })
  model.contacts.push({ member: id, support: first, type: 'wrap', other: second })
}

// Each diagonal advances by one half-pitch per crossing. Two switches meeting
// at the same lattice node see the same elevation and opposite depth offsets.
// On an open fence, the missing short diagonals grow from the end stools.
export function livingWillow(model, track, settings) {
  const { length, closed } = track
  const { height, spacing, diameter, seed, sprouts } = settings
  const n = Math.max(closed ? 6 : 2, Math.round(length / spacing))
  const pitch = length / n
  const advance = clamp(Math.round(.68 * height / pitch), 1, closed ? Math.floor(n / 2) : n)
  const ticks = advance * 2
  const guides = [], crossings = new Map()
  const atRadius = t => diameter * .5 * (1 - .34 * t)
  const endId = i => i === 0 ? 'stool-left' : 'stool-right'
  if (!closed) for (const i of [0, n]) {
    const radius = diameter * 1.1
    const seat = support(track, pitch * i, 0, radius, .34)
    const id = endId(i)
    model.rod(id, 'stool', [
      new Vector3(seat.x, seat.footY, seat.z),
      new Vector3(seat.x, seat.groundY + height + .075, seat.z)
    ], radius, { color: 0x806335, sides: 8, data: { seat } })
    model.contacts.push({ member: id, support: 'ground', type: 'embedded', depth: seat.embedM })
  }

  for (const dir of [-1, 1]) for (let index = closed ? 0 : 1 - advance; index < n; index++) {
    const start = dir > 0 ? index : n - index
    const prefix = dir > 0 ? 'right' : 'left'
    const id = prefix + '-willow-' + (index + advance)
    const first = closed ? 0 : Math.max(0, -index * 2)
    const last = closed ? ticks : Math.min(ticks, (n - index) * 2)
    const grounded = closed || index > 0
    const line = [], radii = [], nodes = []
    const rng = random(seed + index * 137 + (dir > 0 ? 9817 : 1567))
    const color = bark[Math.floor(rng() * bark.length)]
    const rootStation = (start + first * .5 * dir) * pitch
    const seat = grounded ? support(track, rootStation, dir * diameter * .48, diameter * .5, .27) : null
    if (seat) {
      line.push(new Vector3(seat.x, seat.footY, seat.z))
      radii.push(atRadius(0))
    }
    const half = model.low ? 1 : 2
    for (let i = first * half; i <= last * half; i++) {
      const tick = i / half
      const position = start * 2 + tick * dir
      const s = position / 2 * pitch
      const radius = atRadius(tick / ticks)
      const depth = dir * Math.cos(Math.PI * tick) * radius * .96
      const f = track.frame(s)
      const y = track.height(f.x, f.z) + tick / ticks * height
      const p = new Vector3(f.x + f.nx * depth, y, f.z + f.nz * depth)
      if (seat && i === 0) p.y = seat.groundY
      line.push(p)
      radii.push(radius)
      if (i % half) continue
      nodes.push(p)
      if (tick === 0) continue
      const column = closed ? (position % (n * 2) + n * 2) % (n * 2) : position
      if (!closed && (column === 0 || column === n * 2)) {
        model.contacts.push({ member: id, support: endId(column), type: 'graft', at: point(p) })
        continue
      }
      const key = column + '-' + tick
      if (crossings.has(key)) {
        const partner = crossings.get(key)
        const gap = p.distanceTo(partner.p) - radius * 2
        model.contacts.push({ member: id, support: partner.id, type: 'crossing', gap, at: point(p) })
        if (((column + tick) / 2 + tick) % 2 === 0) {
          wrap(model, 'tie-' + key, f, y, radius, id, partner.id)
        }
        crossings.delete(key)
      } else crossings.set(key, { id, p })
    }
    model.rod(id, grounded ? 'willow' : 'side-shoot', line, (t, i) => radii[i],
      { sides: 7, color, roughness: .026, data: { direction: dir, ...(seat ? { seat } : { parent: endId(rootStation) }) } })
    if (seat) {
      model.contacts.push({ member: id, support: 'ground', type: 'embedded', depth: seat.embedM })
      guides.push(guide(id, nodes, radii[0], dir))
    } else if (first === 0) {
      model.contacts.push({ member: id, support: endId(rootStation), type: 'graft', at: point(nodes[0]) })
    }
    if (sprouts) {
      if (last === ticks && rng() < .9) shoot(model, id + '-leader', id, nodes.at(-1), rng, true)
      if (nodes.length > 3 && rng() < .8) {
        const k = Math.floor(rng(1, nodes.length - 1))
        shoot(model, id + '-bud', id, nodes[k], rng, false)
      }
    }
  }
  return { guides, pitch, crossingRise: height / ticks }
}
