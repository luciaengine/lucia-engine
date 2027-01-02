import { Color } from 'three'
import { Assembly, lerp, random, strand, tau, up, xyz } from '../crossings/geometry.js'
import { plate } from '../crossings/timber-bridge.js'
import { clip, frame, piece, place, strut, tones } from '../workshop/mill-parts.js'
import { axes, bar, finish, gauge, heart, iron, measure, oak, plank, rope, timber, wear } from './parts.js'
import { drivePile, pileSite } from './piles.js'

export const stageLimits = [5.4, 24]
const signs = [-1, 1], size = .244, plankDepth = .074, joist = .224, cap = .221

// The two half-depth housings occupy complementary halves of the joint.
// The two full sections meet on each pile centre with plumb cuts.
function cross(m, f, plane, a, b, side, feet) {
  const { deckY, waterY, braces } = f, high = deckY - plankDepth - joist - cap - .163
  const low = Math.min(waterY - .164, high - .72), w = .136, d = .077
  const center = (a + b) / 2, h = (low + high) / 2
  const run = b - a, rise = high - low, length = Math.hypot(run, rise)
  const mid = side * (size + d) / 2
  const pair = { piles: feet.map(p => p.id), center: xyz(place(plane, center, h, mid)), struts: [] }
  for (const direction of signs) {
    const start = direction > 0 ? low : high, end = direction > 0 ? high : low
    const polygon = strut([a, start], [b, end], w, [a, b, low - w, high + w])
    const offset = (x, y) => ((x - center) * rise * direction + (y - h) * run) / length
    const grain = Math.atan2(direction * rise, run), color = direction > 0 ? oak : 0x806143
    const ids = [], board = (p, z, Z) => {
      const field = piece(m, 'stage-brace', 'wood', color, plane, p, mid + Z, mid + z, { grain })
      ids.push(field.id)
    }
    const cut = (p, s) => clip(p, (x, y) => w / 2 + offset(x, y) * s)
    for (const s of signs) {
      const outer = clip(polygon, (x, y) => offset(x, y) * s - w / 2)
      board(outer, -d / 2, d / 2)
    }
    board(cut(cut(polygon, -1), 1), direction < 0 ? -d / 2 : 0, direction < 0 ? 0 : d / 2)
    const p = (t, z) => place(plane, a + run * t, start + (end - start) * t, side * z)
    pair.struts.push({ partIds: ids, from: xyz(p(0, size / 2)), to: xyz(p(1, size / 2)) })
    if (m.full) for (const t of [.045 / run, 1 - .045 / run]) {
      bar(m, 'brace-peg', p(t, size / 2 - .068), p(t, size / 2 + d + .014), .042, 'wood', wear)
    }
  }
  if (m.full) bar(m, 'lap-pin', place(plane, center, h, mid - .051), place(plane, center, h, mid + .051), .052)
  braces.push(pair)
}

function trestles(m, f) {
  const { at, u, v, end, neck, head, half, deckY, piles } = f
  const top = deckY - plankDepth - joist - cap
  const n = Math.ceil((head + end - .23) / 2.56), inner = neck - .246, outer = half - .265
  const rows = []
  for (let i = 0; i <= n + 1; i++) {
    const wide = i >= n, x = i > n ? end - .212 : -end + .23 + (head + end - .23) * i / n
    const halfWidth = wide ? half : neck, row = { x, legs: new Map() }
    for (const z of wide ? [-outer, -inner, inner, outer] : [-inner, inner]) {
      const pile = drivePile(m, f, 'stage-pile', x, z, top, size, 1.28, .044)
      piles.push(pile)
      row.legs.set(z, pile)
    }
    const r = halfWidth - .051
    timber(m, 'stage-cap', at(x, -r, top + cap / 2), at(x, r, top + cap / 2), size, cap, u, oak)
    if (m.full) for (const z of row.legs.keys()) {
      // The square fishplate covers the shoulder between cap and pile.
      for (const side of signs) {
        const s = x + side * .134
        const fixed = at(s, z, top)
        const outside = i === n + 1 && side === 1
        if (outside) continue
        timber(m, 'cap-cheek', fixed.clone().setY(top - .068), fixed.clone().setY(top + .14), .116, .024, v, heart)
        for (const h of [-.04, .095])
          bar(m, 'cap-peg', at(x + side * .105, z, top + h), at(s + side * .037, z, top + h), .032)
      }
    }
    rows.push(row)
  }
  for (let j = 1; j < rows.length; j++) {
    const a = rows[j - 1], b = rows[j]
    const distance = j === rows.length - 1 ? outer : inner
    for (const sign of signs) {
      const z = sign * distance, p = frame(at(0, z), u, up, v)
      cross(m, f, p, a.x, b.x, sign, [a.legs.get(z), b.legs.get(z)])
    }
  }
  const last = rows.at(-1), p = frame(at(last.x, 0), v, up, u.clone().negate())
  cross(m, f, p, -inner, inner, -1, [last.legs.get(-inner), last.legs.get(inner)])
  const height = deckY - plankDepth - joist / 2
  const lanes = [0, -inner, inner]
  for (const z of lanes)
    for (let i = 0; i < rows.length - 1; i++) {
      const a = i ? rows[i].x : -end, b = i === rows.length - 2 ? end : rows[i + 1].x
      timber(m, 'stage-joist', at(a, z, height), at(b, z, height), .176, joist, v, heart)
    }
  for (const sign of signs) for (const z of [outer, (inner + outer) / 2]) {
    const t = z * sign
    timber(m, 'head-joist', at(head, t, height), at(end, t, height), .176, joist, v, heart)
  }
}

function boarding(m, f, a, b, half) {
  const { at, deckY } = f, n = Math.ceil((b - a) / .243), pitch = (b - a) / n
  const corners = (a, b) => [at(a, -half, deckY), at(b, -half, deckY), at(b, half, deckY), at(a, half, deckY)]
  if (!m.full) plate(m, 'stage-deck', plank, corners(a, b), plankDepth)
  for (let j = 0; j < n; j++) {
    const x = a + j * pitch, X = x + pitch
    const id = 'landing-plank-' + m.plan.surfaces.length
    m.plan.surfaces.push({ id, role: 'deck', points: corners(x, X).map(xyz), below: plankDepth + joist })
    if (!m.full) continue
    const wearTop = (batch, a, b, c, d) => {
      const phase = random(j + m.plan.seed)
      let last
      for (const [t, shade] of [[0, .54], [.093, .78], [.35, 1.05], [.53, 1.23], [.715, 1.02], [.96, .72], [1, .59]]) {
        const u = t * half * 2 + phase
        const l = batch.vertex(lerp(a, b, t), up, u, phase, shade)
        const r = batch.vertex(lerp(d, c, t), up, u, phase + pitch, shade)
        if (last) batch.quad(last[0], l, r, last[1])
        last = [l, r]
      }
    }
    plate(m, 'landing-plank', new Color(plank).multiplyScalar(tones(m.plan.seed, m.plan.surfaces.length, .237)),
      corners(x, X - .007), plankDepth, {}, wearTop)
    for (const sign of signs) {
      const z = sign * (half - (half === f.neck ? .246 : .265)), s = x + .479 * pitch
      bar(m, 'plank-nail', at(s, z, deckY - .004), at(s, z, deckY + .003), .029, 'metal', iron, {}, 5)
    }
  }
}

// A spar driven beside the working edge. The through-pin offers a horn
// on each side. Rope turns protect the post beneath the pin.
function bitt(m, f, sign) {
  const { at, end, half, deckY, waterY, bed } = f
  const x = end + .142, z = sign * (half - .41), ground = bed(x, z)
  const bottom = Math.min(waterY - .3, ground) - 1.24, top = deckY + .62
  const shaft = at(x, z, top), p = at(x, z, deckY + .37)
  const post = strand(m, 'mooring-pile', oak, [bottom, waterY, waterY + .32, top].map(y => at(x, z, y)),
    .284, { material: 'wood', stripe: false, sides: m.full ? 14 : 8 })
  m.plan.footings.push({ id: post.id, position: xyz(at(x, z, ground)), embed: ground - bottom, waterY })
  bar(m, 'bitt-pin', at(x, z - .319, p.y), at(x, z + .319, p.y), .091, 'wood', wear)
  bar(m, 'bitt-hoop', at(x, z, top - .123), at(x, z, top - .053), .297, 'metal', iron, {}, 14)
  if (m.full) {
    const turns = []
    for (let i = 0; i <= 80; i++) {
      const angle = 4 * tau * i / 80
      const r = i === 0 || i === 80 ? .123 : .161
      turns.push(at(x - r * Math.cos(angle), z + r * Math.sin(angle), deckY + .124 + .0021 * i))
    }
    strand(m, 'bitt-serving', rope, turns, .039, { sides: 7 })
    for (const y of [deckY + .124, deckY + .292])
      bar(m, 'serving-pin', at(x - .141, z, y), at(x - .167, z, y), .025, 'wood', heart)
  }
  f.moorings.push({ id: post.id, position: xyz(p), top: xyz(shaft), waterline: xyz(at(x, z, waterY)) })
}

export function buildLandingStage(kind, points, o, heightAt, site) {
  const frame = axes(points, stageLimits), { at, u, length } = frame, end = length / 2
  const waterY = gauge(o, site, at(end, 0), 0)
  const deckY = waterY + measure(o.freeboard, 'freeboard', .86, 2.1, 1.35)
  const width = measure(o.width, 'width', 3.6, 5.4, 4.4)
  const f = { ...pileSite(frame, waterY, heightAt, 1.55), deckY, end, neck: width * .26, half: width / 2,
    head: end - 2.48, piles: [], braces: [], moorings: [] }
  const m = new Assembly({ kind, anchors: points, closed: false, detail: o.detail ?? 'full', seed: o.seed ?? 29,
    axisLength: length, width, parts: [], footings: [], connectors: [], surfaces: [] })
  trestles(m, f)
  boarding(m, f, -end, f.head, f.neck)
  boarding(m, f, f.head, end, f.half)
  for (const sign of signs) {
    bitt(m, f, sign)
    m.plan.connectors.push({ id: sign < 0 ? 'start' : 'end', position: xyz(at(sign * end, 0, deckY)),
      direction: xyz(u.clone().multiplyScalar(sign)), width: sign < 0 ? 2 * f.neck : width - 1.48 })
  }
  const berth = signs.map(sign => xyz(at(end, sign * f.half, deckY)))
  m.plan.landingStage = { waterY, deckY, width, approachWidth: 2 * f.neck, berth,
    piles: f.piles, braces: f.braces, moorings: f.moorings }
  return finish(m, waterY)
}
