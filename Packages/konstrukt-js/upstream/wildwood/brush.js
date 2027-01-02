import { Vector3 } from 'three'
import { clamp, mix, point, random, support, tau } from './track.js'

const aged = [0x5c4d42, 0x746657, 0x6e5e4d, 0x917c65, 0x786355, 0x806950, 0x675c51, 0x54483c]
const coppiced = [0x835d42, 0x76513a, 0x956f53, 0x704d3f, 0xa68261, 0x634537]
const peeled = [0xc19a60, 0xd3aa72, 0xc69d63, 0xc39b66, 0xd5b27a]
const pick = (rng, list) => list[Math.floor(rng() * list.length)]

// Rods bridge neighbouring bearing points, but a long unsupported end sags.
// A pair of slope-limited passes bounds the bend relative to the branch's
// original crook. Relax the kinks without ever lowering it through a seat.
function settle(nodes, span, flex) {
  const fall = span * flex
  for (const p of nodes) p.shift = p.floor - p.raw
  for (let j = 1; j < nodes.length; j++)
    nodes[j].shift = Math.max(nodes[j].shift, nodes[j - 1].shift - fall)
  for (let j = nodes.length - 2; j >= 0; j--)
    nodes[j].shift = Math.max(nodes[j].shift, nodes[j + 1].shift - fall)
  for (let pass = 0; pass < 4; pass++) {
    for (let j = 1; j < nodes.length - 1; j++) {
      const p = nodes[j]
      p.shift = Math.max(p.floor - p.raw, (nodes[j - 1].shift + nodes[j + 1].shift + p.shift * 2) / 4)
    }
  }
  for (const p of nodes) p.pos.y = p.raw + p.shift
}

function forks(model, track, spec, nodes, id, index, hue, loose) {
  const rng = random(spec.seed + 7919 * (index + 1))
  const count = loose ? (rng() < .74 ? 1 : 0) : Math.floor(rng(1.7, 4.1) * spec.density)
  const reach = spec.width * .5
  for (let i = 0; i < count; i++) {
    if (model.low && i > 0) break
    // Both detail levels retain these exact parent stations.
    const k = 2 * Math.floor(rng(.16, .86) * (nodes.length - 1) / 2)
    const p = nodes[k]
    const direction = Math.sign(nodes.at(-1).s - nodes[0].s)
    const length = rng(.16, loose ? .39 : .65)
    const yaw = rng(-.42, .42)
    const lift = rng(-.45, .55)
    const radius = p.r * rng(.27, .61)
    const line = [p.pos]
    const samples = 4
    for (let j = 1; j <= samples; j++) {
      const t = j / samples
      const s = p.s + direction * length * t
      const sway = rng(-.025, .025)
      const spread = reach + (loose ? .027 : .068) * t
      const lateral = clamp(p.offset + yaw * t * length + sway, -spread + radius, spread - radius)
      const next = track.at(s, lateral)
      const rise = p.pos.y - p.ground + t * lift * length + rng(-.021, .021)
      next.y += Math.max(radius, rise)
      line.push(next)
    }
    const child = id + '-fork-' + i
    model.rod(child, 'fork', model.low ? [line[0], line[2], line[4]] : line,
      t => mix(radius, Math.max(.0014, radius * .19), t),
      { sides: 4, color: hue, roughness: .063, data: { parent: id, root: point(p.pos) } })
    model.contacts.push({ member: child, support: id, type: 'fork', at: point(p.pos) })
    if (!loose && !model.low && rng() < .62) {
      const root = line[2], tip = line[4].clone()
      const f = track.frame(p.s)
      const spread = rng(-.105, .105)
      tip.x += f.nx * spread
      tip.z += f.nz * spread
      tip.y = Math.max(track.height(tip.x, tip.z) + .008, tip.y + rng(-.105, .105))
      const spur = child + '-twig'
      model.rod(spur, 'twig', [root, root.clone().lerp(tip, .48).add(new Vector3(0, .018, 0)), tip],
        t => mix(Math.max(.0016, radius * .48), .0011, t),
        { sides: 3, color: hue, data: { parent: child } })
      model.contacts.push({ member: spur, support: child, type: 'fork', at: point(root) })
    }
  }
}

function stakePairs(model, track, spec) {
  const rng = random(spec.seed + 307)
  const { length, closed } = track
  const { spacing, height, width } = spec
  const steel = spec.stakes === 'metal'
  const inset = closed ? 0 : Math.min(.34, length * .19, spacing * .33)
  const pitchCount = Math.max(closed ? 4 : 1, Math.round((length - 2 * inset) / spacing))
  const frames = []
  for (let i = 0; i < pitchCount + (closed ? 0 : 1); i++) {
    const station = inset + i * (length - 2 * inset) / pitchCount
    const posts = []
    const r = steel ? .010 : rng(.035, .043)
    for (const sign of [-1, 1]) {
      const seat = support(track, station, sign * (width / 2 + r), r, height * .32 + .15)
      const id = 'stake-' + i + '-' + (sign < 0 ? 'left' : 'right')
      const head = seat.maximumY + height + (steel ? rng(.45, .74) : rng(.26, .47))
      const line = [new Vector3(seat.x, seat.footY, seat.z), new Vector3(seat.x, head, seat.z)]
      model.rod(id, 'stake', line, r, {
        sides: steel ? 7 : 10, roughness: steel ? .01 : .025, material: steel ? 'metal' : 'wood',
        color: steel ? 0x744736 : pick(rng, peeled), endColor: 0xe7ca95,
        data: { seat, frame: i }
      })
      model.contacts.push({ member: id, support: 'ground', type: 'embedded', depth: seat.embedM })
      posts.push(id)
    }
    frames.push({ station, posts })
  }
  return frames
}

export function deadHedge(model, track, spec) {
  const rng = random(spec.seed)
  const { height, width, density } = spec
  const { length, closed } = track
  const loose = spec.style === 'prunings'
  const frames = stakePairs(model, track, spec)
  const steps = Math.max(5, Math.ceil(length / .14)), ds = length / steps
  const bins = Array.from({ length: steps + (closed ? 0 : 1) }, () => [])
  const target = loose ? height * .93 : height
  const lanes = Math.max(3, Math.round(width / (loose ? .092 : .054) * density))
  const drift = Math.min(width * .32, loose ? .145 : .089)
  let pieces = 0, highest = 0

  function deposit(start, end, lane, layer) {
    const count = end - start
    // Keep the local bend radius larger than the branch section even in
    // a short, freshly drawn run with only three or four sample intervals.
    const bendScale = Math.min(1, count * ds / .95)
    const course = (lane + rng(.18, .82)) / lanes - .5
    const offset0 = course * width
    const offset1 = offset0 + rng(-drift, drift) * bendScale
    const phase = rng(0, tau), lift = rng(0, tau)
    const radius = loose ? rng(.016, .034) : rng(.010, .025) * (layer < 3 ? 1.17 : .88)
    const taper = loose ? rng(.48, .85) : rng(.22, .61)
    const sense = rng() < .5 ? 1 : -1
    const bend = loose ? rng(.04, .1) : rng(.022, .055)
    const nodes = []
    for (let j = 0; j <= count; j++) {
      const t = j / count, k = sense > 0 ? start + j : end - j
      const bin = bins[closed ? (k % steps + steps) % steps : k]
      const r = radius * mix(1, taper, t) * rng(.94, 1.06)
      const lateral = mix(offset0, offset1, t) + bendScale * (drift * .55 * Math.cos(phase + tau * t) + rng(-.014, .014))
      const offset = clamp(lateral, -width / 2 + r, width / 2 - r)
      const pos = track.at(k * ds, offset)
      const ground = pos.y
      let floor = ground + .87 * r, supportId = 'ground'
      for (const old of bin) {
        const d = offset - old.offset
        const reach = r + old.r
        if (Math.abs(d) > reach) continue
        const seat = old.y + Math.sqrt(reach * reach - d * d) * .96
        if (seat > floor) { floor = seat; supportId = old.id }
      }
      const jitter = loose ? .023 : .014
      const raw = ground + bendScale * (bend * Math.sin(lift + tau * t) + rng(-jitter, jitter))
      nodes.push({ s: k * ds, t, offset, r, pos, ground, floor, raw, supportId, bin })
    }
    settle(nodes, ds, (loose ? .125 : .16) * density ** 1.2)
    let top = -Infinity, mean = 0
    for (const node of nodes) {
      const h = node.pos.y + node.r - node.ground
      top = Math.max(top, h)
      mean += h / nodes.length
    }
    if (top > target + .11 || mean > target) return false
    if (!closed) {
      // The ground layer reaches the path ends. Higher bundles terminate
      // progressively nearer the end stakes, exposing individual cut faces.
      const shoulder = Math.min(length * .28, loose ? .49 : .73)
      for (const node of [nodes[0], nodes.at(-1)]) {
        const d = Math.min(node.s, length - node.s)
        const limit = target * mix(.2, 1, clamp(d / shoulder, 0, 1)) + .07
        if (node.pos.y + node.r - node.ground > limit) return false
      }
    }
    const id = 'branch-' + pieces
    highest = Math.max(highest, top)
    const line = [], radii = []
    for (const [j, node] of nodes.entries()) {
      node.bin.push({ offset: node.offset, r: node.r, y: node.pos.y, id })
      const bearing = node.pos.y - node.floor < 1e-6
      if (bearing) model.contacts.push({ member: id, support: node.supportId,
        type: 'bearing', at: point(node.pos), gap: node.pos.y - node.floor })
      if (!model.low || j % 2 === 0 || j === count || bearing) {
        line.push(node.pos)
        radii.push(node.r)
      }
    }
    const hue = pick(rng, loose ? coppiced : aged)
    // At distance three sides suffice for the piled brush. Match the mean
    // projected width of a full hexagonal rod (perimeter ratio).
    const scale = model.low ? 2 / Math.sqrt(3) : 1
    model.rod(id, 'branch', line, (t, i) => radii[i] * scale, {
      color: hue, endColor: loose ? 0xd6ac78 : 0xc59e79, sides: model.low ? 4 : loose ? 7 : 6,
      roughness: .068, data: { layer, station: nodes[0].s }
    })
    forks(model, track, spec, nodes, id, pieces, hue, loose)
    pieces++
    return true
  }

  // Stagger the overlapping lengths in every pass. A full pass without a
  // feasible seat means the pile has reached the intended crown.
  let misses = 0
  for (let layer = 0; layer < Math.ceil(26 * height) + 4 && misses < 2; layer++) {
    const before = pieces
    for (let lane = 0; lane < lanes; lane++) {
      const shift = closed ? Math.floor(rng(0, steps)) : 0
      const trim = Math.min(6, Math.floor(steps / 5))
      let start = closed ? 0 : Math.floor(rng(0, (layer < 3 ? 1 : trim) + 1))
      const limit = closed ? steps : steps - Math.floor(rng(0, (layer < 3 ? 1 : trim) + 1))
      while (start < limit) {
        let span = Math.round(rng(loose ? 1.7 : 1.3, loose ? 3.65 : 3.2) / ds)
        if (start + span >= limit - 4) span = limit - start
        const last = Math.min(start + span, limit)
        deposit(start + shift, last + shift, lane, layer)
        if (last === limit) break
        start = Math.max(start + 2, last - Math.round(rng(1, 3)))
      }
    }
    misses = before === pieces ? misses + 1 : 0
  }
  if (!pieces) throw new RangeError('No stable brushwood seat could be found on this grade.')
  return { frames, branchCount: pieces, maximumFillHeight: highest }
}
