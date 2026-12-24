import { Vector3 } from 'three'
import { random } from '../rules.js'
import { shrubStyles } from './shrub-styles.js'

const { sin, cos, PI, abs, min, max, sqrt, floor, hypot, pow, exp } = Math
const turn = PI * (3 - sqrt(5))
const clamp = (x) => min(1, max(0, x))
const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255)
const mix = (a, b, t) => a.map((v, k) => v + (b[k] - v) * t)
const lit = (a, t) => a.map((v) => v * t)

// Which organs a shrub shows, and the atlas tile of each. Fruit and late
// flowers share the two organ tiles while both are on the plant.
export function shrubOrgans(p, profile) {
  const style = shrubStyles[p.species]
  if (!style || p.shape !== 'bloom' || (p.organ ?? 'native') !== 'native') return null
  const { fruit, ...flower } = style
  const calendar = p.farmFruit !== undefined
  if (calendar && p.farmFruit && !fruit) return null
  const ripe = !!fruit && (calendar ? !!p.farmFruit : !!fruit.show || !!profile?.berries)
  const open = !!flower.form && (calendar ? !!p.season?.flowerOpen : !ripe || !!fruit.both)
  if (!ripe && !open) return { none: true }
  return { fruit: ripe ? fruit : null, flower: open ? flower : null, both: ripe && open }
}

// Draw in the proportions of the finished card: x spans twice the half-width,
// y runs from the attachment (-1) to the tip (1).
function canvas({ albedo, orm, height, n }, tile, aspect, ground) {
  const cell = n / 2, x0 = (tile % 2) * cell, y0 = (tile >> 1) * cell
  const sx = cell * 0.495 / aspect, sy = cell * 0.495
  const at = (x, y) => (y0 + y) * n + x0 + x
  for (let y = 0; y < cell; y++)
    for (let x = 0; x < cell; x++) {
      const i = at(x, y)
      for (let c = 0; c < 3; c++) albedo[4 * i + c] = ground[c] * 255
      albedo[4 * i + 3] = 0
      orm[4 * i] = 235
      orm[4 * i + 1] = 168
      height[i] = 0
    }
  // fn(x, y) in unrotated local units returns the inside distance and sets ink.
  const ink = { c: [0, 0, 0], h: 0 }
  function draw(cx, cy, radius, angle, fn, shadow = 0.035) {
    const X = cell / 2 + cx * sx, Y = cell / 2 + cy * sy
    const reach = radius + shadow
    const xa = max(2, floor(X - reach * sx)), xb = min(cell - 3, Math.ceil(X + reach * sx))
    const ya = max(2, floor(Y - reach * sy)), yb = min(cell - 3, Math.ceil(Y + reach * sy))
    const ca = cos(angle), sa = sin(angle), pixel = 1 / min(sx, sy)
    for (let y = ya; y <= yb; y++)
      for (let x = xa; x <= xb; x++) {
        const u = (x + 0.5 - X) / sx, v = (y + 0.5 - Y) / sy
        const d = fn(u * ca + v * sa, v * ca - u * sa, ink)
        const i = at(x, y), k = 4 * i
        const cover = clamp(d / pixel + 0.5)
        if (cover <= 0) {
          // A soft contact shadow separates overlapping petals of one colour.
          if (shadow && d > -shadow && albedo[k + 3]) {
            const s = 1 - 0.34 * (1 + d / shadow)
            for (let c = 0; c < 3; c++) albedo[k + c] *= s
          }
          continue
        }
        const old = albedo[k + 3] / 255
        const keep = old ? cover : 1
        for (let c = 0; c < 3; c++) albedo[k + c] += (255 * ink.c[c] - albedo[k + c]) * keep
        albedo[k + 3] = 255 * max(old, cover)
        height[i] += (ink.h - height[i]) * keep
      }
  }
  return { draw, aspect }
}

// One petal, from its base. Tip forms change only the outer edge.
function petal(art, x, y, angle, length, width, colour, base = colour, tip = 'round', shade = 1) {
  const point = tip === 'point', strap = tip === 'strap'
  const mid = length / 2
  art.draw(x + cos(angle) * mid, y + sin(angle) * mid, hypot(mid, width), angle, (u, v, ink) => {
    const s = u / length + 0.5, q = abs(v)
    if (s < 0) return -1
    if (s > 1.02) return (1 - s) * length - max(0, q - width)
    let w = point ? pow(sin(PI * pow(clamp(s), 0.72)), 0.8) * (1.06 - 0.3 * s)
      : strap ? pow(sin(PI * clamp(0.08 + 0.89 * s)), 0.32)
        : pow(sin(PI * pow(clamp(s), 1.55) * 0.94 + 0.12), 0.55) * (0.62 + 0.42 * s)
    w *= width
    if (tip === 'crumple') w *= 1 + 0.07 * sin(31 * s + 5 * angle)
    let d = min(w - q, (1 - s) * length * (point ? 0.6 : 1.4))
    if (tip === 'notch' || tip === 'heart') {
      const cut = (tip === 'heart' ? 0.13 : 0.075) * length
      d = min(d, (1 - s) * length - cut + q * cut / (0.4 * width))
    }
    const across = q / max(w, 1e-4)
    const vein = 0.05 * sin(v / width * 19) * s
    const crease = tip === 'crumple' ? 0.05 * sin(v / width * 11 + s * 9) + 0.04 * sin(s * 23) : 0
    const value = shade * (0.9 + 0.12 * s - 0.1 * exp(-across * 9) - 0.07 * across ** 4 + vein + crease)
    const t = clamp(s * 1.9)
    for (let c = 0; c < 3; c++) ink.c[c] = (base[c] + (colour[c] - base[c]) * t) * value
    ink.h = 0.05 + 0.09 * (1 - across * across) + 0.1 * s
    return d
  }, 0.022 + length * 0.05)
}
function disc(art, x, y, r, colour, dome = 0.45, squash = 1, shadow = 0.02, gloss = 0) {
  art.draw(x, y, r, 0, (u, v, ink) => {
    const d = hypot(u, v / squash) / r, bulge = sqrt(max(0, 1 - d * d))
    const spot = gloss * exp(-(((u / r + 0.3) ** 2 + (v / r / squash - 0.36) ** 2) * 16))
    for (let c = 0; c < 3; c++) ink.c[c] = colour[c] * (1 - dome + dome * bulge) + spot
    ink.h = 0.1 + 0.25 * bulge
    return (1 - d) * r
  }, shadow)
}
function line(art, x, y, u, v, r, colour, end = colour, taper = 0.6, shadow = 0) {
  const dx = u - x, dy = v - y, len = hypot(dx, dy)
  if (!len) return
  art.draw((x + u) / 2, (y + v) / 2, len / 2 + r, Math.atan2(dy, dx), (a, b, ink) => {
    const s = clamp(a / len + 0.5), w = r * (1 + (taper - 1) * s)
    const d = w - hypot(max(0, abs(a) - len / 2), b)
    const round = 1 - 0.35 * (b / w) ** 2
    for (let c = 0; c < 3; c++) ink.c[c] = (colour[c] + (end[c] - colour[c]) * s) * round
    ink.h = 0.14 * round
    return d
  }, shadow)
}
// Urn, bell or tube seen from the side, opening along the angle.
function bell(art, x, y, angle, length, width, colour, mouth, urn, lobes, shade = 1) {
  art.draw(x + cos(angle) * length / 2, y + sin(angle) * length / 2, hypot(length, width * 2) / 1.7, angle, (u, v, ink) => {
    const s = u / length + 0.5, q = v / width
    if (s < 0) return min(s * length, (0.3 - abs(q)) * width)
    if (s > 1.25) return -length
    const w = urn ? pow(sin(PI * min(0.9, 0.07 + s * 0.88)), 0.55) * (1.02 - 0.16 * s) + 0.32 * exp(-((s - 1) ** 2) * 90)
      : 0.42 + 0.2 * s + 0.6 * pow(s, 5)
    const edge = 1 - 0.1 * (0.5 - 0.5 * cos(q * PI * lobes))
    const across = abs(q) / w
    const value = shade * (1.04 - 0.36 * across * across) * (0.93 + 0.05 * cos(q * 13))
    const t = clamp((s - (urn ? 0.86 : 0.66)) * 6)
    for (let c = 0; c < 3; c++) ink.c[c] = (colour[c] + (mouth[c] - colour[c]) * t) * value
    ink.h = 0.1 + 0.24 * (1 - across * across)
    return min((w - abs(q)) * width, (edge - s) * length)
  }, 0.03)
}

// A corolla seen from above or foreshortened on the flank of a flower head.
function corolla(art, x, y, r, spin, s, colour, shade = 1, squash = 1, lean = 0) {
  const petals = s.petals ?? 5
  const base = s.throat ? rgb(s.throat) : s.pale ? mix(colour, [1, 1, 1], s.pale) : lit(colour, 0.9)
  const layers = s.layers ?? 1
  for (let l = 0; l < layers; l++) {
    const reach = r * (1 - 0.24 * l)
    const m = l ? max(4, petals - 2 * l) : petals
    for (let i = 0; i < m; i++) {
      const j = i % 2 ? m - (i >> 1) - 1 : i >> 1
      const a = spin + l * 0.55 + (j * 2 * PI) / m
      // Squash rotated petals about the direction in which the flower leans.
      const c = cos(a - lean) * squash, q = sin(a - lean)
      const angle = Math.atan2(q, c) + lean, k = hypot(c, q)
      petal(art, x, y, angle, reach * k * (1 + 0.05 * sin(i * 7 + spin)),
        reach * (s.width ?? 0.46) * (0.55 + 0.45 * squash), colour, base, s.tip,
        shade * (1 - 0.07 * l) * (0.95 + 0.06 * sin(i * 5.3 + spin * 3)))
      if (s.blotch) petal(art, x, y, angle, reach * k * 0.46, reach * 0.17, rgb(s.blotch), rgb(s.blotch), 'round', shade)
    }
  }
}
function centre(art, x, y, r, spin, s, colour, rng) {
  const eye = s.eye && rgb(s.eye)
  if (s.stamens) {
    const long = r * (s.stamenLength ?? 0.4), thread = rgb(s.thread ?? '#f2efc8'), dot = rgb(s.anther ?? '#e8b93a')
    for (let i = 0; i < s.stamens; i++) {
      const a = spin + i * turn, reach = long * (0.45 + 0.6 * sqrt((i + 1) / s.stamens)) * (0.88 + 0.2 * rng())
      const u = x + cos(a) * reach, v = y + sin(a) * reach
      line(art, x, y, u, v, r * 0.014 + 0.003, thread, thread, 0.8)
      disc(art, u, v, r * (s.antherSize ?? 0.045), dot, 0.35, 1, 0.01)
    }
  }
  if (!eye) return
  const size = r * (s.eyeSize ?? 0.13)
  disc(art, x, y, size, eye, 0.42, 1, 0.03)
  if (size > 0.05) for (let i = 0; i < (s.florets ?? 26); i++) {
    const a = i * turn, d = size * 0.92 * sqrt(i / 26)
    disc(art, x + cos(a) * d, y + sin(a) * d, size * 0.14, lit(eye, 0.78 + 0.45 * rng()), 0.3, 1, 0)
  }
}

const painters = {
  // An open flower, seen face on.
  face(art, s, colour, green, rng) {
    if (s.sepals) for (let i = 0; i < s.sepals; i++)
      petal(art, 0, 0, 0.6 + (i * 2 * PI) / s.sepals, 0.95, 0.13, green, green, 'point')
    corolla(art, 0, 0, 0.95, 0.3, s, colour)
    centre(art, 0, 0, 0.95, 0.3, s, colour, rng)
  },
  // Part of a dense head. Ragged outer florets hide the edge of the card.
  patch(art, s, colour, green, rng) {
    const n = s.n ?? 14, r = (s.floret ?? 1) * 0.92 / sqrt(n) * 1.15
    // Loose heads show their pedicels, with the plant visible between florets.
    if (s.loose) for (let i = 0; i < n; i++) {
      const a = i * turn, d = (0.98 - r) * sqrt((i + 0.3) / n)
      line(art, 0, 0, cos(a) * d, sin(a) * d, 0.022, green, green, 0.8)
    }
    else disc(art, 0, 0, 0.6, lit(s.gap ? rgb(s.gap) : colour, s.gap ? 0.8 : 0.62), 0.1, 1, 0)
    const order = Array.from({ length: n }, (_, i) => n - 1 - i)
    for (const i of order) {
      const a = i * turn, d = (0.98 - r) * sqrt((i + 0.3) / n)
      const x = cos(a) * d, y = sin(a) * d, spin = rng() * 6
      const tone = 0.88 + 0.17 * rng()
      if (s.bud) disc(art, x, y, r * 0.8, lit(colour, tone), 0.4, 1, 0.04)
      else corolla(art, x, y, r, spin, s, colour, tone)
      centre(art, x, y, r, spin, s, colour, rng)
    }
  },
  // Fine stamens leave a common point on a ball, or a stem on a bottlebrush.
  puff(art, s, colour, green, rng) {
    const inner = s.inner ? rgb(s.inner) : lit(colour, 0.82), dot = rgb(s.anther ?? '#f3d36a')
    const count = s.hairs ?? 90, core = s.core ? rgb(s.core) : inner
    disc(art, 0, 0, s.coreSize ?? 0.42, core, 0.35, 1, 0)
    // Small flowers crowd the core; `ring` spaces the styles as an even halo.
    if (s.beaded) for (let i = 0; i < 60; i++) {
      const a = i * turn, d = s.coreSize * sqrt((i + 0.3) / 60)
      disc(art, cos(a) * d, sin(a) * d, 0.055, lit(core, 0.86 + 0.16 * rng()), 0.3, 1, 0.02)
    }
    for (let i = 0; i < count; i++) {
      const a = s.ring ? (i + 0.4 * rng()) * 2 * PI / count : i * turn + 0.1 * rng(), reach = s.ring ? 0.86 + 0.08 * rng() : 0.72 + 0.25 * rng()
      const bend = (rng() - 0.5) * (s.ring ? 0.08 : 0.25)
      const x = cos(a) * reach * 0.55, y = sin(a) * reach * 0.55
      const u = cos(a + bend) * reach, v = sin(a + bend) * reach
      if (!s.ring) line(art, 0, 0, x, y, s.hair ?? 0.02, inner, colour, 0.9)
      line(art, x, y, u, v, s.hair ?? 0.02, colour, lit(colour, 1.04), 0.75)
      if (s.pin) disc(art, u, v, s.pin, dot, 0.3, 1, 0)
    }
  },
  // A shaving brush: stamens spread from one point at the foot of the card.
  brush(art, s, colour, green, rng) {
    const n = s.hairs ?? 30, inner = s.inner ? rgb(s.inner) : lit(colour, 0.82), dot = rgb(s.anther ?? '#f3d36a')
    const R = art.aspect * 0.95, w = s.hair ?? 0.03
    disc(art, 0, -0.95, 0.17, green, 0.4, 1, 0)
    for (let i = 0; i < n; i++) {
      // Every third stamen is short, which keeps the inside of the puff airy.
      const a = ((i + 0.2 + 0.6 * rng()) / n * 2 - 1) * (s.fan ?? 1.45), long = (i % 3 ? 0.86 : 0.62) + 0.14 * rng()
      const x = sin(a) * long * R, y = -0.95 + cos(a) * long * 1.9, bow = (rng() - 0.5) * 0.24
      const u = x * 0.5 + bow * cos(a), v = -0.95 + (y + 0.95) * 0.5 - bow * sin(a)
      line(art, 0, -0.95, u, v, w, inner, mix(inner, colour, 0.75), 1)
      line(art, u, v, x, y, w, mix(inner, colour, 0.75), colour, s.feather ? 0.45 : 0.85)
      if (s.pin) disc(art, x, y, s.pin, dot, 0.3, 1, 0)
    }
  },
  // Forking stalks with a separate floret at each end and daylight between.
  panicle(art, s, colour, green, rng) {
    const n = s.branches ?? 9, R = art.aspect * 0.95, size = s.floret ?? 0.1, stem = s.stem ? rgb(s.stem) : green
    const wood = s.stalk ?? 0.02, flowers = []
    line(art, 0, -1, 0, 0.8, wood * 1.4, stem, stem, 0.6)
    for (let i = 0; i < n; i++) {
      const t = (i + 0.5) / n, side = i % 2 ? 1 : -1
      const y = -1 + 2 * ((s.foot ?? 0.2) + (0.9 - (s.foot ?? 0.2)) * t)
      const wide = s.taper === 'round' ? sqrt(max(0.12, 1 - (1.9 * t - 0.85) ** 2)) : 1 - 0.82 * pow(t, 0.85)
      const reach = (R - size) * wide * (0.8 + 0.2 * rng()), rise = reach * (s.climb ?? 0.55) * (0.75 + 0.5 * rng())
      const x = side * reach, top = min(0.97 - size, y + rise)
      line(art, 0, y, x, top, wood, stem, stem, 0.7)
      flowers.push([x, top])
      const forks = max(1, Math.round((s.forks ?? 3) * wide))
      for (let k = 0; k < forks; k++) {
        const q = (k + 0.55) / (forks + 0.25), up = k % 2 ? 1 : -1
        const px = x * q, py = y + (top - y) * q, d = size * (1.25 + 0.5 * rng())
        const u = px + side * d * 0.45, v = min(0.97 - size, py + up * d)
        line(art, px, py, u, v, wood * 0.8, stem, stem, 0.8)
        flowers.push([u, v])
      }
    }
    flowers.push([0, 0.95 - size])
    for (const [x, y] of flowers) {
      const tone = 0.88 + 0.16 * rng(), spin = 6 * rng()
      corolla(art, x, y, size, spin, s, colour, tone)
      centre(art, x, y, size, spin, s, colour, rng)
    }
  },
  // One smooth berry, wrapped over a bead.
  bead(art, s, colour) {
    disc(art, 0, 0, 0.97, colour, s.dome ?? 0.4, 1, 0, s.gloss ?? 0.4)
  },
  // Upright, arching or hanging axis covered in florets, back rows first.
  spike(art, s, colour, green, rng) {
    const n = s.n ?? 60, R = art.aspect * 0.97, foot = s.foot ?? 0.12
    const stem = s.stem ? rgb(s.stem) : green
    line(art, 0, -1, 0, 0.86, s.axis ?? 0.022, stem, stem, 0.4)
    const outline = (t) => s.taper === 'cone' ? 0.32 + 0.68 * sqrt(clamp((1 - t) * 1.12)) * min(1, 0.72 + 3 * t)
      : s.taper === 'blunt' ? sqrt(max(0.015, 1 - max(0, (t - 0.97) / 0.05, (0.08 - t) / 0.12) ** 2))
      : s.taper === 'round' ? sqrt(max(0.1, 1 - (2 * t - 1) ** 2)) : min(1, (1 - t) * 3.2 + 0.32)
    if (s.taper === 'blunt') art.draw(0, 0, 1.1, 0, (u, v, ink) => {
      const w = R * 0.62 * outline((v + 1) / 2)
      for (let c = 0; c < 3; c++) ink.c[c] = colour[c] * (0.46 - 0.08 * (u / w) ** 2)
      ink.h = 0.1
      return min(w - abs(u), 0.94 - abs(v))
    }, 0)
    const all = Array.from({ length: n }, (_, i) => {
      const t = (i + 0.5) / n, phi = i * turn + 0.3 * rng()
      return { t, x: sin(phi), z: cos(phi), k: rng() }
    }).sort((a, b) => a.z - b.z)
    const r = (s.floret ?? 0.2) * (s.size ?? 1), mouth = s.mouth ? rgb(s.mouth) : colour
    for (const { t, x, z, k } of all) {
      if (s.gapEvery && (t * s.gapEvery) % 1 > 0.62) continue
      const y = -1 + 2 * (foot + (0.97 - foot) * t), young = 1 - (s.young ?? 0.45) * t * t
      const size = r * young, edge = max(0, R * outline(t) - size * (s.kind === 'hair' ? 0 : 0.8))
      const X = x * edge, tone = (s.shade ?? 0.78) + 0.18 * (z + 1) / 2 + 0.1 * k
      const tint = s.top ? mix(colour, rgb(s.top), clamp((t - 0.55) * 3)) : colour
      if (s.kind === 'hair') {
        // Styles stand square to the axis, with a hooked or pollen tip.
        const long = R * outline(t) * (0.8 + 0.2 * k)
        if (s.taper === 'blunt') {
          // Rows of looped styles hide the axis; only the flanks show a fringe.
          const Y = y + 0.05 * (k - 0.5)
          if (abs(x) < 0.8) {
            line(art, x * long * 0.86, Y - 0.012, x * long * 0.95, Y + 0.022, s.hair * 2.4, lit(tint, 0.62 * tone), lit(tint, tone * 1.12), 0.8, 0.01)
          } else line(art, x * long * 0.5, Y, x * long * (0.8 + 0.24 * k), Y + s.hook, s.hair * 1.5, lit(tint, 0.8 * tone), lit(tint, tone * 1.08), 0.7)
          continue
        }
        if (z > 0.75) {
          disc(art, x * long, y, (s.hair ?? 0.011) * 1.5, lit(tint, tone * 1.1), 0.4, 1, 0.012)
          continue
        }
        line(art, z > 0 ? 0 : x * R * 0.18, y, x * long, y + (s.hook ?? 0.03), s.hair ?? 0.011, lit(tint, 0.72 * tone), lit(tint, tone * 1.08), 0.8)
        if (s.pin) disc(art, x * long, y + (s.hook ?? 0.03), s.pin, s.anther ? rgb(s.anther) : lit(tint, 1.1), 0.3, 1, 0)
        continue
      }
      if (s.kind === 'bell' || s.kind === 'tube') {
        const angle = PI / 2 * (s.nod ?? 1) + (s.nod === 0 ? (x < 0 ? PI : 0) : -x * (s.splay ?? 0.7))
        const len = size * 1.7
        const X0 = (s.sided ? 1.1 * abs(x) - 0.35 : x) * edge * 0.55
        line(art, 0, y - 0.07, X0, y, 0.011, stem, stem, 0.8)
        bell(art, X0, y, angle, len, size * (s.kind === 'tube' ? 0.42 : 0.66), lit(tint, 1), mouth, s.kind === 'bell', 5, tone + 0.06)
        continue
      }
      if (s.kind === 'berry') {
        line(art, 0, y - 0.05, X, y, 0.012, stem, stem, 0.8)
        disc(art, X, y, size, lit(tint, tone + 0.08), 0.5, 1, 0.03, s.gloss ?? 0.35)
        continue
      }
      if (s.kind === 'pea') {
        // Each flower stands on its own stalk: a raised standard behind a keel.
        const side = x < 0 ? -1 : 1, X0 = side * edge * 0.3
        line(art, 0, y - size * 0.35, X0, y, 0.016, stem, stem, 0.8)
        petal(art, X0, y, side < 0 ? PI - 1.15 : 1.15, size * 1.15, size * 0.56, lit(tint, tone + 0.08), lit(tint, 0.9), 'notch')
        petal(art, X0, y, side < 0 ? PI + 0.1 : -0.1, size * 1.25, size * 0.3, lit(tint, tone * 0.9), lit(tint, 0.8))
        continue
      }
      if (s.kind === 'bract') {
        // Overlapping scales, from the foot upward, hide the axis completely.
        petal(art, X * 0.7, y - size * 0.4, PI / 2 - x * 0.75, size * 1.5, size * 0.62, lit(tint, tone), lit(tint, 0.7), s.tip ?? 'round')
        continue
      }
      if (s.kind === 'fluff') {
        disc(art, X, y, size, lit(tint, tone + 0.05), 0.35, 1, 0.03)
        for (let q = 0; q < 9; q++) {
          const a = q * turn + k * 6
          line(art, X, y, X + cos(a) * size * 1.35, y + sin(a) * size * 1.35, 0.008, lit(tint, tone), lit(tint, 1.05), 0.7)
        }
        continue
      }
      const Y = min(y, 0.96 - size)
      corolla(art, X, Y, size, k * 6, s, tint, tone + 0.06, 0.5 + 0.5 * abs(z), 0)
      centre(art, X, Y, size, k * 6, s, colour, rng)
    }
  },
  // A fan of overlapping bracts or petals for goblet-shaped heads.
  bracts(art, s, colour, green) {
    const n = s.n ?? 5, base = s.pale ? mix(colour, [1, 1, 1], s.pale) : lit(colour, 0.72)
    for (let i = 0; i < n; i++) {
      const j = i % 2 ? n - 1 - (i >> 1) : i >> 1
      const x = n > 1 ? (2 * j) / (n - 1) - 1 : 0
      petal(art, x * art.aspect * 0.42, -0.98, PI / 2 - x * 0.3, 1.94 - 0.16 * abs(x), s.width ?? 0.2, colour, base, s.tip ?? 'point', 0.94 + 0.08 * (i % 3) / 2)
    }
  },
  // One pendent or upright tubular flower with exserted stamens.
  tube(art, s, colour, green, rng) {
    const R = art.aspect, neck = s.neck ?? 0.42, mouth = s.mouth ? rgb(s.mouth) : colour
    const stem = s.stem ? rgb(s.stem) : green
    line(art, 0, -1, 0, -0.62, 0.03, stem, stem, 1)
    if (s.stamens) for (let i = 0; i < s.stamens; i++) {
      const x = ((i + 0.5) / s.stamens - 0.5) * R * 0.5
      line(art, x * 0.3, 0.3, x, 0.95, 0.018, rgb(s.thread ?? '#f4e6b0'), rgb(s.thread ?? '#f4e6b0'), 0.8)
      disc(art, x, 0.93, 0.035, rgb(s.anther ?? '#dcae3c'), 0.3, 1.5, 0)
    }
    art.draw(0, 0, 1.4, PI / 2, (u, v, ink) => {
      const t = (u + 0.76) / 1.5, q = abs(v)
      if (t < 0 || t > 1.15) return -0.02
      const w = R * 0.94 * (s.urn ? 0.62 * pow(sin(PI * min(0.93, 0.08 + 0.85 * t)), 0.5)
        : neck * (0.6 + 0.4 * min(1, t * 3)) + (1 - neck) * pow(t, s.flare ?? 4))
      const across = q / w
      const lip = 1 - (s.lip ?? 0.09) * (0.5 - 0.5 * cos((v / (R * 0.94)) * PI * 2.5))
      const value = (1.05 - 0.34 * across * across) * (0.93 + 0.07 * cos(v * 24 / R))
      const m = clamp((t - (s.band ?? 0.74)) * 7)
      for (let c = 0; c < 3; c++) ink.c[c] = (colour[c] + (mouth[c] - colour[c]) * m) * value
      ink.h = 0.1 + 0.3 * (1 - across * across)
      return min(w - q, (lip - t) * 1.5)
    })
    if (s.calyx) for (const x of [-0.4, 0.4, 0])
      petal(art, 0, -0.74, PI / 2 - x, s.calyxLength ?? 0.5, 0.11, rgb(s.calyx), rgb(s.calyx), 'point')
  },
  berry(art, s, colour, green, rng) {
    const n = s.n ?? 1
    if (n === 1) {
      line(art, 0, -1, 0, -0.5, 0.05, green, green, 0.8)
      disc(art, 0, 0.05, 0.78, colour, 0.5, 1.08, 0, s.gloss ?? 0.4)
      if (s.speckle) for (let i = 0; i < 40; i++) {
        const a = i * turn, d = 0.66 * sqrt(i / 40)
        disc(art, cos(a) * d, 0.05 + sin(a) * d, 0.026, mix(colour, [1, 0.95, 0.8], 0.6), 0.1, 1, 0)
      }
      disc(art, 0, 0.84, 0.1, lit(colour, 0.35), 0.2, 0.5, 0)
      return
    }
    const r = (s.floret ?? 1) * 0.95 / sqrt(n)
    for (let i = n - 1; i >= 0; i--) {
      const a = i * turn, d = (0.97 - r) * sqrt((i + 0.25) / n)
      const x = cos(a) * d, y = sin(a) * d
      line(art, 0, -0.6, x, y, 0.02, s.stem ? rgb(s.stem) : green, s.stem ? rgb(s.stem) : green, 0.8)
      disc(art, x, y, r, lit(colour, 0.9 + 0.18 * rng()), 0.5, 1, 0.04, s.gloss ?? 0.35)
    }
  },
  // Silky styles converging on the point of a dome.
  silk(art, s, colour, green, rng) {
    for (let i = 0; i < 46; i++) {
      const x = ((i * 0.618) % 1) * 2 - 1, k = rng(), end = 0.8 + 0.16 * k - 0.35 * x * x
      line(art, x * 0.92, -0.96, x * 0.16, end, 0.05, lit(rgb(s.base), 0.8 + 0.2 * k), lit(colour, 0.9 + 0.12 * k), 0.55, 0.02)
    }
  },
  // Four pink lobes of a spindle capsule, parting around orange seeds.
  capsule(art, s, colour, green) {
    line(art, 0, -1, 0, -0.4, 0.05, green, green, 0.8)
    for (const [x, y] of [[-0.3, 0.02], [0.3, 0.02], [-0.22, 0.42], [0.22, 0.42]]) disc(art, x, y, 0.42, colour, 0.45, 1, 0.05)
    for (const [x, y] of [[-0.24, 0.8], [0.22, 0.82], [0, 0.72]]) disc(art, x, y, 0.15, rgb('#ff7a12'), 0.4, 1, 0.03, 0.3)
  },
}

const widths = { spike: 0.17, tube: 0.24, bracts: 0.4, brush: 1, panicle: 0.36 }
export const cardWidth = (s) => s.w ?? widths[s.form] ?? 0.5
export function paintShrubBlooms(p, profile, buffers) {
  const organs = shrubOrgans(p, profile)
  if (!organs || organs.none) return
  const green = lit(mix(rgb(p.leaf), rgb('#8d9a4e'), 0.35), 1.05)
  // Cream petals read as cardboard in warm light; blush ones keep their hue.
  const petal = (hex) => {
    const c = rgb(hex)
    return min(...c) > 0.78 && c[1] >= c[2] ? mix(c, [1, 1, 1], 0.7) : c
  }
  const paint = (tile, s, hex) => {
    const art = canvas(buffers, tile, 2 * cardWidth(s), petal(hex))
    painters[s.form](art, s, s.fresh ? mix(petal(hex), rgb(s.fresh), 0.75) : petal(hex), green, random(p.seed + 811 + tile))
  }
  const { fruit, flower, both } = organs
  if (fruit) paint(2, fruit, fruit.show && fruit.colour && p.farmFruit === undefined ? fruit.colour : p.tips)
  if (flower) paint(both ? 3 : 2, flower, both ? flower.colour ?? p.season?.flower ?? p.tips : p.tips)
  if (both) return
  // The other tile is free for stalks, or a contrasting centre.
  const second = (fruit ?? flower).second
  if (second) paint(3, second, second.colour ?? p.tips)
  else {
    const stalk = (fruit ?? flower).stem ? rgb((fruit ?? flower).stem) : green
    const art = canvas(buffers, 3, 1, stalk)
    art.draw(0, 0, 2, 0, (u, v, ink) => {
      for (let c = 0; c < 3; c++) ink.c[c] = stalk[c] * (1 - 0.3 * u * u)
      return 0.97 - max(abs(u), abs(v))
    }, 0)
  }
}

const up = new Vector3(0, 1, 0)
const radial = (a) => new Vector3(cos(a), 0, sin(a))
const across = (axis) => {
  const u = new Vector3().crossVectors(up, axis)
  if (u.lengthSq() < 1e-4) u.set(1, 0, 0)
  u.normalize()
  return [u, new Vector3().crossVectors(axis, u)]
}

// Place one flower, head or raceme at a node. All cards share the crown's
// draw call, and each keeps its attachment at the foot of the card.
function arrange(s, node, out, unit, tile, { card, rnd, clear, both }) {
  const size = s.cm * 0.0122 * unit * (0.88 + 0.24 * rnd())
  const w = cardWidth(s), tone = s.tone ?? 1.5
  const stalk = (from, to, width = 0.03) => {
    const axis = to.clone().sub(from), length = axis.length()
    if (length < 1e-5 || tile === 3 || both || s.second) return
    axis.divideScalar(length)
    const [side] = across(axis)
    card(from, axis, side, length * 1.04, (width * size) / length, 3, 0.95, out, 0, 0.5)
  }
  const facing = (axis, centre, width, tint, id, cup, spin = 0) => {
    const [u, v] = across(axis)
    const dir = v.multiplyScalar(cos(spin)).addScaledVector(u, sin(spin))
    const side = new Vector3().crossVectors(axis, dir)
    const normal = axis.clone().addScaledVector(up, 0.5).normalize()
    card(centre.clone().addScaledVector(dir, -width / 2), dir, side, width, 0.5, id, tint, normal, cup, -cup * 1.5)
  }
  const crossed = (base, dir, length, half, id, tint, planes, spin = 0) => {
    const [u, v] = across(dir)
    const normal = out.clone().addScaledVector(up, 0.7).normalize()
    for (let k = 0; k < planes; k++) {
      const a = spin + (k * PI) / planes
      const side = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
      card(base, dir, side, length, half, id, tint, normal, 0, s.round ?? 0.45)
    }
  }
  const lift = (s.lift ?? 0) * size + (s.along || s.hang ? 0 : clear)
  // A raceme hangs in front of the leaves, not among them.
  if (s.hang && !s.along) node = node.clone().addScaledVector(out, clear * (s.stand ?? 1.3))
  else if (s.along && !s.hug) node = node.clone().addScaledVector(out, clear * 0.8)
  switch (s.place ?? (['spike', 'tube', 'brush', 'panicle'].includes(s.form) ? 'axis' : s.form === 'bead' ? 'beads' : s.form === 'puff' ? 'ball' : s.form === 'patch' ? 'head' : s.form === 'berry' || s.form === 'capsule' ? 'fruit' : 'open')) {
    case 'open': {
      const n = s.n1 ?? 1
      for (let i = 0; i < n; i++) {
        const axis = out.clone().addScaledVector(up, s.rise ?? 0.35)
        if (n > 1) axis.addScaledVector(radial(i * turn + rnd()), 0.75).addScaledVector(up, i ? 0 : 0.4)
        axis.normalize()
        const centre = node.clone().addScaledVector(axis, lift + size * (n > 1 ? s.gather ?? 0.55 : 0.12))
        if (lift || n > 1) stalk(node, centre)
        facing(axis, centre, size, tone * (0.95 + 0.1 * rnd()), tile, (s.cup ?? 0.16) * 0.55, rnd() * 6)
        if (s.column) crossed(centre.clone().addScaledVector(axis, -size * 0.08), axis, size * s.column, 0.16, 3, tone, 2)
      }
      return
    }
    case 'ball': {
      const n = s.n1 ?? 1
      for (let i = 0; i < n; i++) {
        const axis = out.clone().addScaledVector(up, s.rise ?? 0.6).normalize()
        if (n > 1) axis.addScaledVector(radial(i * turn), 0.8).normalize()
        const centre = node.clone().addScaledVector(axis, lift + size * (n > 1 ? 0.3 + 0.5 * i / n : 0.4))
        if (lift) stalk(node, centre)
        // Three upright discs about one line keep a full round outline from every side.
        if (s.flat) facing(axis, centre, size, tone, tile, 0.12, i)
        else crossed(centre.clone().addScaledVector(up, -size / 2), up, size, 0.5, tile, tone, 3, i)
      }
      return
    }
    case 'axis': {
      const n = s.n1 ?? 1
      for (let i = 0; i < n; i++) {
        const spread = n > 1 && !(s.leader && !i) ? radial(i * turn + rnd()) : new Vector3()
        const dir = (s.hang ? up.clone().multiplyScalar(-s.hang) : up.clone().multiplyScalar(s.rise ?? 1))
          .addScaledVector(out, s.lean ?? 0.35)
          .addScaledVector(spread, n > 1 ? (s.fan ?? 0.6) : 0)
          .normalize()
        const base = s.form === 'tube' ? node.clone().addScaledVector(dir, lift) : node.clone()
        // `stand` lifts an upright cluster on its own stalk, clear of the leaves.
        if (s.stand && !s.hang) {
          base.addScaledVector(dir, clear * s.stand)
          stalk(node, base)
        }
        const length = size * (n > 1 ? 1 - (s.vary ?? 0.3) * (i / n) : 1)
        // Nodding bells hang side by side, each from its own arched pedicel.
        if (s.pedicel) {
          base.addScaledVector(spread, size * s.pedicel).addScaledVector(up, size * (0.45 + 0.3 * rnd()))
          stalk(node, base, 0.05)
        }
        crossed(base, dir, length, w, tile, tone * (0.94 + 0.1 * rnd()), s.planes ?? 2, rnd() * 3)
        // A tube aimed at the viewer still shows its open mouth.
        if (s.second) facing(dir, base.clone().addScaledVector(dir, length * 0.9), length * 2.3 * w, tone, 3, 0.05, i)
      }
      return
    }
    case 'column': {
      // A round spike: curved panels close a cylinder under a domed tip.
      const n = s.panels ?? 6, axis = up.clone().addScaledVector(out, s.lean ?? 0.12).normalize(), [u, v] = across(axis)
      const R = size * w * 0.95, body = size - R * 0.85, half = R * sin(PI / n) * 1.75, bulge = R * (1 - cos(PI / n)) * 2.8
      for (let i = 0; i < n; i++) {
        const a = (i * 2 * PI) / n
        const ring = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
        const side = new Vector3().crossVectors(axis, ring)
        const normal = ring.clone().addScaledVector(up, 0.35).normalize()
        card(node.clone().addScaledVector(ring, R), axis, side, body, half / body, tile, tone, normal, -bulge / body, 0.6)
        // Rounded scales lean together over the top and meet at the tip.
        const arc = axis.clone().multiplyScalar(0.5).sub(ring).normalize(), crown = ring.clone().addScaledVector(axis, 1.2).normalize()
        const mid = node.clone().addScaledVector(axis, body + R * 0.2).addScaledVector(ring, R * 0.46)
        card(mid.addScaledVector(arc, -R * 0.68), arc, side, R * 1.36, 0.5, 3, tone * 0.95, crown, -0.07, 0.6)
      }
      // Full-length cross sections carry the loose outer styles.
      for (let k = 0; k < 4; k++) {
        const side = u.clone().multiplyScalar(cos((k * PI) / 4)).addScaledVector(v, sin((k * PI) / 4))
        const front = new Vector3().crossVectors(side, axis)
        if (front.dot(out) < 0) front.negate()
        card(node, axis, side, body, (size / body) * w * 1.19, tile, tone, front.addScaledVector(out, 0.5).addScaledVector(up, 0.4).normalize(), 0, 0.3)
      }
      return
    }
    case 'beads': {
      // Separate round berries, each a front and a back shell, about a stalk.
      const n = max(1, Math.round((s.n ?? 3) * (0.75 + 0.5 * rnd()))), spin = 6 * rnd()
      const axis = up.clone().multiplyScalar(s.hang ? -s.hang : s.rise ?? 1).addScaledVector(out, 0.7).normalize(), [u, v] = across(axis)
      const R = n < 2 ? 0 : size * (s.gather ?? 0.56) * sqrt(n), centre = node.clone().addScaledVector(axis, lift + size * 0.45)
      if (lift) stalk(node, centre, 0.12)
      for (let i = 0; i < n; i++) {
        const a = spin + i * turn, q = n < 2 ? 0 : sqrt((i + 0.3) / n)
        const ring = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
        const point = centre.clone().addScaledVector(ring, R * q).addScaledVector(axis, R * (s.depth ?? 0.7) * sqrt(1 - q * q))
        const front = ring.multiplyScalar(q).addScaledVector(out, 0.8).normalize(), k = size * (0.88 + 0.2 * rnd())
        const tint = tone * (0.92 + 0.14 * rnd())
        for (const face of [front, front.clone().negate()]) {
          const [p, w] = across(face)
          card(point.clone().addScaledVector(face, 0.44 * k).addScaledVector(w, -k / 2), w, new Vector3().crossVectors(face, w), k, 0.5, tile, tint, face, -0.44, 1)
        }
      }
      return
    }
    case 'whorls': {
      // Ball-like whorls threaded on an extension of the shoot.
      const n = s.n1 ?? 3, axis = out.clone().multiplyScalar(0.18).add(up).normalize()
      const length = size * (s.pitch ?? 1.15) * n
      crossed(node, axis, length, 0.02, 3, 1, 2)
      for (let i = 0; i < n; i++) {
        const k = 1 - 0.2 * i, centre = node.clone().addScaledVector(axis, (length * (i + 0.55)) / n)
        facing(axis, centre, size * k, tone, tile, 0.2, i)
        crossed(centre.clone().addScaledVector(axis, -size * k / 2), axis, size * k, 0.5, tile, tone, 2, i)
      }
      return
    }
    case 'head': {
      const shape = s.head ?? 'dome', n = s.cards ?? 9
      const depth = s.depth ?? (shape === 'globe' ? 1 : shape === 'cone' ? 1.7 : shape === 'flat' ? 0.3 : 0.62)
      const R = size / 2
      const axis = s.hang ? up.clone().negate() : up.clone().multiplyScalar(s.rise ?? 1.1).addScaledVector(out, 0.55).normalize()
      const [u, v] = across(axis)
      const centre = node.clone().addScaledVector(axis, lift + (shape === 'globe' ? R * 0.8 : R * 0.25))
      stalk(node, centre, 0.04)
      const spin = rnd() * 6
      for (let i = 0; i < n; i++) {
        const t = (i + 0.5) / n, a = spin + i * turn
        const ring = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
        const point = centre.clone(), normal = ring.clone()
        let patch
        if (shape === 'cone') {
          // Rows get shorter towards the tip, so share the cards by area.
          const y = 1 - pow(1 - t, 0.68), r = R * (1 - 0.8 * y)
          point.addScaledVector(ring, r * 0.6).addScaledVector(axis, 2 * R * depth * y * 0.88)
          normal.addScaledVector(axis, 0.16 + 1.8 * y ** 6)
          patch = R * (1.62 - 0.78 * y) * sqrt(10 / n)
        } else if (shape === 'flat') {
          const r = sqrt(t)
          point.addScaledVector(ring, R * 0.76 * r).addScaledVector(axis, R * depth * (1 - r * r))
          normal.multiplyScalar(0.8 * r * r).add(axis)
          patch = R * 1.05 * sqrt(9 / n)
        } else {
          const y = 1 - t * (shape === 'globe' ? 1.72 : 1.02)
          const r = sqrt(max(0, 1 - y * y))
          normal.multiplyScalar(r).addScaledVector(axis, y)
          point.addScaledVector(ring, R * 0.78 * r).addScaledVector(axis, R * 0.78 * y * depth)
          patch = R * (shape === 'globe' ? 1.24 : 1.12) * sqrt(11 / n)
        }
        normal.normalize()
        facing(normal, point, patch, tone * (0.93 + 0.12 * rnd()), tile, -0.2, a)
      }
      if (s.rays) {
        // Separate sterile florets in one plane around a lacecap.
        for (let i = 0; i < s.rays; i++) {
          const a = spin + (i * 2 * PI) / s.rays
          const ring = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
          const normal = axis.clone().addScaledVector(ring, 0.35).normalize()
          facing(normal, centre.clone().addScaledVector(ring, R * 1.18).addScaledVector(axis, R * 0.16), R * 0.66, tone * 1.04, 3, 0.05, a)
        }
      }
      return
    }
    case 'goblet': {
      const axis = up.clone().multiplyScalar(1.1).addScaledVector(out, 0.5).normalize(), [u, v] = across(axis)
      const rows = s.rows ?? 2, n = s.cards ?? 7
      const base = node.clone().addScaledVector(axis, lift)
      for (let row = 0; row < rows; row++) for (let i = 0; i < n; i++) {
        const a = ((i + row * 0.5) * 2 * PI) / n
        const ring = u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
        const open = (s.open ?? 0.9) * (1 - 0.42 * row / rows)
        const dir = axis.clone().addScaledVector(ring, open).normalize()
        const side = new Vector3().crossVectors(axis, ring).normalize()
        const normal = ring.clone().multiplyScalar(0.5).addScaledVector(up, 0.8).normalize()
        card(base.clone().addScaledVector(ring, size * 0.06), dir, side, size * (0.62 - 0.05 * row), w, tile, tone * (1 - 0.08 * row), normal, 0.13, -0.2)
      }
      if (s.second && !s.dome) {
        const k = s.second.scale ?? 0.6
        crossed(base, axis, size * k, 0.5 * (s.second.stretch ?? 1), 3, tone, 2)
        facing(axis, base.clone().addScaledVector(axis, size * k * 0.62), size * k * 0.92, tone, 3, -0.3)
      }
      if (s.dome) {
        // A raised cone of silky florets fills the bowl of a large protea.
        const k = size * s.dome
        for (let i = 0; i < 6; i++) {
          const ring = u.clone().multiplyScalar(cos(i * PI / 3)).addScaledVector(v, sin(i * PI / 3))
          const normal = ring.clone().addScaledVector(axis, 1.35).normalize()
          const dir = axis.clone().addScaledVector(normal, -axis.dot(normal)).normalize()
          const side = new Vector3().crossVectors(normal, dir)
          card(base.clone().addScaledVector(ring, k * 0.6).addScaledVector(axis, k * 0.52), dir, side, k * 0.8, 0.52, 3, tone, normal.addScaledVector(up, 0.4).normalize(), -0.24, 0.5)
        }
      }
      return
    }
    case 'fruit': {
      const n = s.n1 ?? 1
      for (let i = 0; i < n; i++) {
        const dir = up.clone().multiplyScalar(s.hang === undefined ? -0.7 : -s.hang).addScaledVector(out, 0.5)
        if (n > 1) dir.addScaledVector(radial(i * turn + rnd()), 0.75)
        crossed(node, dir.normalize(), size, w, tile, tone * (0.92 + 0.14 * rnd()), s.planes ?? 2, rnd() * 3)
      }
    }
  }
}

// Decide per shoot, using the foliage stream alone. Flowers never move wood.
export function shrubBloom(p, profile, organs, { shoot, m, at, card, rnd, placed }) {
  if (!p.density || organs.none) return
  const tip = shoot.at(-1)
  const h = p.height, unit = (h / profile.height) * (p.leafSize / profile.leafSize) / (p.species === 'Bigleaf Hydrangea' ? 1.85 : p.species === 'King Protea' ? 1.42 : 1)
  const exposed = hypot(tip.x / (p.spread * 1.15), tip.y, tip.z / (p.spread * 1.15)) / h
  const reach = clamp((exposed - 0.4) * 3)
  // Hold terminal heads clear of the last leaves.
  const clear = h * p.leafSize * 0.156 * 0.42
  const shoots = profile.branches * (profile.forks ?? 6)
  const list = []
  if (organs.fruit) list.push([organs.fruit, 2])
  if (organs.flower) list.push([organs.flower, organs.both ? 3 : 2])
  for (const [s, tile] of list) {
    const from = s.along ? 0 : 2
    if (m < from) continue
    const sites = s.along ?? 1, show = s.even ? 1 : reach
    // Counts describe the whole native plant, before thinning inner shoots.
    const chance = ((s.count ?? 60) / (shoots * (5 - from) * sites * 0.42)) * show * (p.density / 1.15) *
      (p.variant === 'sparse' ? 0.46 : 1) * (organs.both ? 0.6 : 1)
    for (let k = 0; k < sites; k++) {
      if (rnd() >= chance) continue
      const node = s.along ? at(shoot, 0.12 + (0.86 * (k + 0.7 * rnd())) / sites) : at(shoot, s.seat ?? 1)
      // Fruit on a drooping shoot would otherwise lie on the ground.
      if (s.clear && node.y < s.clear * h) continue
      // Large heads on one cane keep their distance instead of stacking up.
      if (s.apart) {
        if (placed.some((other) => other.distanceTo(node) < s.apart * s.cm * 0.0122 * unit)) continue
        placed.push(node)
      }
      const out = new Vector3(tip.x, 0.55 * max(0, tip.y - 0.35 * h), tip.z)
      if (out.lengthSq() < 1e-8) out.set(0.3, 0, 1)
      out.normalize()
      if (s.around) {
        // Sessile flowers face away from their own twig, on every side of it.
        const [u, v] = across(shoot.at(-1).clone().sub(shoot[0]).normalize()), a = k * turn + 6 * rnd()
        out.copy(u).multiplyScalar(cos(a)).addScaledVector(v, sin(a))
      } else if (s.along) out.addScaledVector(radial(k * turn + 6 * rnd()), 0.6).normalize()
      arrange(s, node, out, unit, tile, { card, rnd, clear, both: organs.both })
    }
  }
}
