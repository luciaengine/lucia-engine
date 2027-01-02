import { core, read, skinPoint } from './produce-shape.js'
const { sin, cos, abs, exp, max, min, hypot, floor, round, sqrt, PI, atan2 } = Math
const tau = PI * 2
const ramp = (a, b, x) => {
  const t = min(1, max(0, (x - a) / (b - a)))
  return t * t * (3 - 2 * t)
}
const hex = (s) => {
  const k = parseInt(s, 16)
  return [k >> 16, (k >> 8) & 255, k & 255]
}

// The inside of a fruit, seen on a cut. Every kind gets the point in centimetres:
//   s   0 in the middle, 1 at the skin      e   distance to the skin
//   x,y place on the cut                    a   angle round the axis on a cut across
//   long is set on a cut from end to end, where Y runs along the axis.
// It answers in colour, relief in centimetres and roughness. Relief and dish shape the mesh.
// A wedge leaves the stone behind, and a slice of a hollow fruit is a ring. There `hole` gives
// the radius of the inner wall at a height, where the skin has the radius R.
const oval = (x, y, w, h) => 1 - hypot(x / w, y / h)
// END sharpens the two tips. A blunt one would tear a coarse mesh into corners.
const ellipse = (wide, tall, y, end = 0.5, power = 2) => wide * max(0, 1 - abs(y / tall) ** power) ** end
// A slice through a hollow is a ring.
export const pierced = (f, look, ends) =>
  f.cut?.kind === 'slice' && !!look.hole && ends.every((t) => t > 0 && t < 1 && look.hole(f, read(f.Y, t), read(f.R, t)) > 0.15 * f.wide)

const stone = ({ meat, rim, pit, high, wide, tall, at = 0.5, bulge, halo }) => ({
  paint(o, k) {
    const { x, y, e, f } = o
    const d = o.long ? oval(x, y - f.top * at, wide, tall) : oval(o.px, o.py, wide, high ?? wide)
    k.set(meat)
    k.light(0.96 + 0.14 * k.fbm(x * 0.7, y * 0.7, o.a) + 0.05 * (k.N(x * 9, y * 9, 1) - 0.5))
    // Fibres run out from the stone.
    const ray = k.N(atan2(y - f.top * at, x) * 14, hypot(x, y - f.top * at) * 0.8, 4)
    k.light(0.97 + 0.06 * (o.long ? ray : k.N(o.a * 14, o.r * 0.8, 4)))
    if (halo) k.to(halo, 0.8 * ramp(-0.55, -0.02, d))
    if (rim) k.to(rim, 0.9 * ramp(0.42, 0.02, e))
    if (d > 0 && f.cut.kind === 'wedge') {
      // The bed of the stone keeps its furrows.
      k.to(halo ?? rim, 0.75 * ramp(0, 0.12, d))
      const bed = k.N(x * 5, y * 3, 9) - 0.5
      k.light(0.86 + 0.3 * bed)
      o.h = 0.05 * bed
      o.q = 0.34
    } else if (d > 0) {
      const wrinkle = k.N(x * 5, y * 3, 9) - 0.5
      k.to(pit, 1)
      k.light(0.8 + 0.5 * wrinkle + 0.3 * sqrt(d))
      o.h = 0.05 * wrinkle
      o.q = 0.6
    } else {
      k.to([80, 45, 20], 0.35 * ramp(-0.09, 0, d))
      o.q = 0.3
    }
  },
  bed: (f, y, r, end) => ellipse(wide, tall, y - f.top * at, end),
  relief: (f, { x, y }) => {
    const d = 1 - hypot(x / wide, (y - f.top * at) / tall) ** 2
    return d > 0 ? bulge * sqrt(d) : 0
  },
  dish: (f, { x, t }) => {
    const lift = 1 - ((read(f.Y, t) - f.top * at) / tall) ** 2,
      d = lift - (x / wide) ** 2
    return d > 0 ? bulge * sqrt(d) : 0
  },
})

// Rings around the middle: onion, beetroot, leek and cabbage.
const rings = ({ light, dark, count, line, warp = 0.03, middle, rim }) => ({
  paint(o, k) {
    const { x, y, s, e } = o
    const wave = warp * 10 * k.fbm(x * 0.8, y * 0.5, o.a * 0.6),
      c = s * count + wave,
      d = abs(c - round(c))
    k.set(light)
    k.to(dark, 0.55 * ramp(0.15, 0.95, s) * (0.5 + 0.5 * sin(round(c) * 2.1) ** 2))
    k.light(0.98 + 0.08 * k.fbm(x * 2, y * 2, 3))
    k.to(line, 0.8 * ramp(0.16, 0.02, d) * ramp(0.02, 0.16, s))
    if (middle) k.to(middle, ramp(0.12, 0, s))
    if (rim) k.to(rim, ramp(0.09, 0.01, e))
    o.h = -0.035 * ramp(0.14, 0.02, d) * ramp(0.02, 0.16, s)
    o.q = 0.34
  },
})

const core5 = (meat, green, seed, low) => ({
  paint(o, k) {
    const { x, y, e, f } = o
    k.set(meat)
    k.light(0.98 + 0.07 * k.fbm(x * 0.8, y * 0.8, 2) + 0.04 * (k.N(x * 12, y * 12, 5) - 0.5))
    k.to(green, 0.35 * ramp(0.35, 0.02, e))
    const mid = f.top * low,
      size = f.wide / 4
    if (o.long) {
      const w = oval(x, y - mid, 1.45 * size, 1.6 * size)
      // The core line, the vessels to the stalk and two chambers with seeds.
      k.to(green, 0.6 * exp(-((w / 0.045) ** 2)) + 0.1 * ramp(0, 0.3, w))
      k.to([170, 150, 90], 0.5 * exp(-((x / 0.07) ** 2)) * ramp(-0.1, -0.3, w))
      const cell = oval(abs(x) - 0.5 * size, y - mid, 0.38 * size, 0.85 * size)
      k.to([205, 186, 128], 0.9 * ramp(0, 0.12, cell))
      o.h = -0.14 * ramp(0, 0.5, cell)
      const pip = oval(abs(x) - 0.5 * size, y - mid + 0.12 * size, 0.2 * size * (1 - 0.4 * (y - mid) / size), 0.48 * size)
      if (pip > 0) {
        k.set(seed)
        k.light(0.7 + 0.8 * sqrt(pip))
        o.h = 0.1 * sqrt(pip)
      }
      o.q = pip > 0 ? 0.3 : 0.36
    } else {
      const part = o.a * 5,
        way = ((part - round(part)) / 5) * tau
      const w = oval(o.r * cos(way) - 0.75 * size, o.r * sin(way), 0.62 * size, 0.24 * size)
      k.to(green, 0.45 * exp(-(((o.r - 1.6 * size) / 0.05) ** 2)) * (0.5 + 0.5 * cos(10 * tau * o.a)))
      k.to([205, 186, 128], 0.9 * ramp(0, 0.15, w))
      o.h = -0.14 * ramp(0, 0.5, w)
      const pip = oval(o.r * cos(way) - 0.8 * size, o.r * sin(way), 0.34 * size, 0.15 * size)
      if (pip > 0) {
        k.set(seed)
        k.light(0.7 + 0.8 * sqrt(pip))
        o.h = 0.05
      }
      o.q = 0.36
    }
  },
})

const citrus = (pulp, peel, parts, thick) => ({
  paint(o, k) {
    const { x, y, e, f } = o
    const pith = [250, 243, 222],
      heart = 0.055 * f.wide
    let wall, away
    if (o.long) {
      // The knife passes through one segment on each side and grazes its wall.
      const mid = f.top / 2
      away = abs(x) - heart * (1 + 1.6 * exp(-(((y - f.top) / 1.2) ** 2)) + 1.6 * exp(-((y / 1.2) ** 2)))
      wall = min(away, e - thick, 0.5)
      o.ray = atan2(y - mid, abs(x) + 0.6) * 9
    } else {
      const c = o.a * parts + 0.12 * sin(o.a * tau * 2 + f.phase),
        d = abs(c - round(c)) / parts
      away = o.r - heart * 1.5
      wall = min(d * tau * o.r - 0.03 - 0.012 * f.wide, away, e - thick)
      o.ray = o.a * parts * 9
    }
    // Rounded corners between the walls.
    k.set(pith)
    k.light(0.97 + 0.08 * k.fbm(x * 2, y * 2, 1))
    const juice = ramp(0, 0.07, wall)
    const sac = k.N(o.ray, o.r * 1.5 + 3 * k.N(o.ray * 0.5, 2, 1), 3),
      vein = abs(2 * k.N(o.ray * 1.2, o.r * 2.2, 11) - 1)
    k.to(pulp, juice)
    k.light(1 + juice * (0.4 * (sac - 0.5) - 0.16 * (1 - vein) ** 3))
    k.to([255, 246, 214], 0.28 * juice * ramp(0.72, 0.95, sac))
    k.to(peel, ramp(0.13, 0.06, e))
    o.h = juice * (0.05 * (sac - 0.5) - 0.03)
    o.q = 0.5 - 0.26 * juice
    // A few pips near the middle.
    const n = o.long ? 2 : 3
    for (let i = 0; i < n; i++) {
      const w = o.long ? oval(x - (i ? -1 : 1) * 0.42 * f.wide * 0.6, y - f.top * (0.45 + 0.12 * i), 0.13, 0.3) : oval(o.px - 0.36 * f.wide * cos(i * 2.2 + f.phase), o.py - 0.36 * f.wide * sin(i * 2.2 + f.phase), 0.24, 0.13)
      if (w > 0 && juice > 0.9) {
        k.set([236, 222, 176])
        k.light(0.8 + 0.3 * sqrt(w))
        o.h = 0.08 * sqrt(w)
      }
    }
  },
})

// Seeds strewn in a band between two shares of the way out.
function seeds(o, k, { from, to, gap, w, h, tint, chance = 0.7, rise = 0.05 }) {
  const { x, y, s } = o
  if (o.ring || s < from - 0.1 || s > to + 0.1) return 0
  const i = round(x / gap),
    j = round(y / gap)
  let best = 0
  for (let q = -1; q < 2; q++)
    for (let r = -1; r < 2; r++) {
      const a = i + q,
        b = j + r,
        own = k.N(a * 7.31 + 0.5, b * 5.77 + 0.5, 3.5)
      if (own > 0.25 + chance * 0.5) continue
      const cx = (a + 1.1 * (k.N(a * 3.1 + 0.5, b * 4.7, 8) - 0.5)) * gap,
        cy = (b + 1.1 * (k.N(a * 5.3, b * 2.9 + 0.5, 2) - 0.5)) * gap
      // Points turn towards the middle.
      const mid = o.long ? core(o.f, o.t) : 0,
        turn = atan2(cy - mid, cx)
      const dx = x - cx,
        dy = y - cy,
        p = dx * cos(turn) + dy * sin(turn),
        z = dy * cos(turn) - dx * sin(turn)
      const size = hypot(cx, cy - mid) / (hypot(x, y - mid) || 1)
      if (s * size < from || s * size > to) continue
      best = max(best, oval(p, z * (1 + 0.5 * (p / h)), h, w))
    }
  if (best > 0) {
    k.to(tint, ramp(0, 0.18, best))
    k.light(0.75 + 0.45 * sqrt(best))
    o.h = rise * sqrt(best)
    o.q = 0.28
  }
  return best
}

const kinds = {
  apple: () => core5(hex('f4e9c0'), hex('b9b55e'), hex('4a2413'), 0.46),
  pear: () => core5(hex('f3e8c4'), hex('c2b66e'), hex('3d2314'), 0.38),
  peach: () => stone({ meat: hex('f0b04e'), rim: hex('d8743a'), halo: hex('c23a2e'), pit: hex('7a4a2c'), wide: 1.15, tall: 1.6, bulge: 0.55, at: 0.5 }),
  mango: () => stone({ meat: hex('f4a326'), rim: hex('e0a63a'), pit: hex('dfc48c'), wide: 1.75, high: 0.8, tall: 4, bulge: 0.35 }),
  avocado: () => ({
    ...stone({ meat: hex('eadf8c'), rim: hex('8ba83f'), pit: hex('6e4426'), wide: 1.65, tall: 1.85, bulge: 1.5, at: 0.37 }),
  }),
  lychee: () => stone({ meat: hex('f0ebe2'), rim: hex('d98f8a'), pit: hex('4a2212'), wide: 0.72, tall: 1.05, bulge: 0.5 }),
  orange: () => citrus(hex('f0921e'), hex('e8841a'), 10, 0.42),
  lemon: () => citrus(hex('f0dc6a'), hex('e6c534'), 9, 0.4),
  lime: () => citrus(hex('b9cf62'), hex('5c8a30'), 10, 0.2),
  finger: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('f4e7bd'))
      k.light(0.98 + 0.08 * k.fbm(x * 1.5, y * 0.7, 1))
      k.to(hex('e0c67e'), 0.6 * ramp(0.62, 0.3, o.s))
      const star = o.long ? abs(abs(x) - 0.13) : abs(o.r - 0.32 * (1 + 0.35 * cos(3 * tau * o.a)))
      k.to(hex('6b4a2a'), 0.75 * ramp(0.05, 0.01, star) * ramp(0.62, 0.75, k.N(x * 9, y * 5, 7)))
      k.to(hex('fbf4da'), ramp(0.36, 0.31, e))
      k.to(hex('b79a55'), 0.8 * exp(-(((e - 0.35) / 0.03) ** 2)))
      k.to(hex('dfb435'), ramp(0.08, 0.02, e))
      k.to(hex('9a7a3a'), 0.7 * ramp(0.86, 0.93, o.t) * (o.long ? 1 : 0))
      o.h = -0.05 * exp(-(((e - 0.35) / 0.04) ** 2))
      o.q = 0.45
    },
  }),
  pineapple: () => ({
    paint(o, k) {
      const { x, y, e } = o
      const ray = o.long ? k.N(y * 2.4 - abs(x) * 0.9, x * 0.35, 3) : k.N(o.a * 90, o.r * 0.5, 3)
      k.set(hex('f3c63f'))
      k.light(0.93 + 0.2 * (ray - 0.5) + 0.1 * k.fbm(x, y, 5))
      k.to(hex('fbe79a'), 0.5 * ramp(0.6, 0.9, ray))
      const heart = 1.15 + 0.1 * sin(o.a * 30)
      k.to(hex('f6dd8e'), 0.85 * ramp(heart + 0.12, heart - 0.1, o.r))
      k.to(hex('d99a25'), 0.45 * exp(-(((o.r - heart) / 0.09) ** 2)))
      // The eyes reach a little way in.
      const eye = o.long ? abs(((y / 1.9) % 1) - 0.5) : abs(((o.a * 13) % 1) - 0.5)
      k.to(hex('8a5a24'), 0.85 * ramp(0.95, 0.25, e + 2.4 * eye * 0.5))
      k.to(hex('7c7a3c'), ramp(0.22, 0.08, e))
      o.h = 0.05 * (ray - 0.5)
      o.q = 0.33
    },
  }),
  coconut: () => {
    const shell = 0.42,
      meat = 1.45
    return {
      paint(o, k) {
        const { x, y, e } = o
        k.set(hex('f5f1e6'))
        k.light(0.97 + 0.06 * k.fbm(x, y, 1))
        // Milk wets the hollow.
        k.light(1 - 0.12 * ramp(meat, meat + 1.2, e))
        k.to(hex('7a4a2a'), ramp(shell + 0.1, shell + 0.03, e))
        k.to(hex('3e2617'), ramp(shell, shell - 0.05, e))
        const fibre = k.N(x * 9, y * 9, 4)
        k.to(hex('8a6238'), ramp(0.2, 0.12, e) * (0.4 + 0.8 * fibre))
        o.h = 0.05 * (fibre - 0.5) * ramp(0.25, 0.1, e)
        o.q = 0.32 + 0.5 * ramp(shell + 0.1, shell, e)
      },
      hole: (f, y, r, end) => ellipse(f.wide - meat, f.top / 2 - meat, y - f.top / 2, end),
      relief: (f, { s, x, y }) => {
        const mid = f.top / 2,
          d = 1 - hypot(x / (f.wide - meat), (y - mid) / (mid - meat)) ** 2
        return d > 0 ? -(f.wide - meat) * sqrt(d) * 0.92 * min(1, (1 - s) * 5) : 0
      },
      dish: (f, { x, t }) => {
        const mid = f.top / 2,
          up = (read(f.Y, t) - mid) / (mid - meat),
          d = 1 - up * up - (x / (f.wide - meat)) ** 2
        return d > 0 ? -(mid - meat) * (sqrt(d) * 0.92 + max(0, up) * 0.9) : 0
      },
    }
  },
  pomegranate: () => ({
    paint(o, k) {
      const { x, y, e } = o
      const gap = 0.62,
        warp = 0.35 * (k.N(x * 0.8, y * 0.8, 2) - 0.5)
      let first = 9,
        second = 9,
        own = 0
      const X = o.long ? x : o.px,
        Y = o.long ? y : o.py,
        i = floor(X / gap),
        j = floor(Y / gap)
      for (let q = -1; q < 2; q++)
        for (let r = -1; r < 2; r++) {
          const a = i + q,
            b = j + r,
            c = k.N(a * 5.7 + 0.5, b * 3.3 + 0.5, 6)
          const d = hypot(X - (a + 0.2 + 0.6 * c) * gap, Y - (b + 0.2 + 0.6 * k.N(a * 2.9, b * 7.7 + 0.5, 1)) * gap)
          if (d < first) {
            second = first
            first = d
            own = c
          } else if (d < second) second = d
        }
      k.set(hex('f1e2b4'))
      // Pale walls part the seeds into chambers.
      const wall = o.long ? min(abs(X - 0.4 * sin(Y)), abs(Y - 0.42 * o.f.top - 0.5 * warp * X)) : min(o.r * abs(sin(3 * PI * (o.a + 0.02 * warp))), 9)
      const full = ramp(0.1, 0.22, wall) * ramp(0.42, 0.55, e)
      const seed = full * ramp(0.02, 0.1, second - first)
      k.to(hex('a3142a'), seed)
      k.light(1 - seed * (0.35 - 0.55 * own))
      k.to(hex('f2a0a0'), 0.5 * seed * ramp(0.12, 0.02, first))
      k.to(hex('a8332c'), ramp(0.1, 0.03, e))
      o.h = seed * 0.16 * sqrt(max(0, 1 - (first / 0.42) ** 2)) - 0.04
      o.q = 0.5 - 0.28 * seed
    },
  }),
  strawberry: () => ({
    paint(o, k) {
      const { x, y, e, s } = o
      k.set(hex('e0403a'))
      k.to(hex('f9d9cf'), 0.9 * ramp(0.62, 0.1, s + 0.2 * (k.N(x * 4, y * 4, 1) - 0.5)))
      const ray = o.long ? abs(sin((y + abs(x) * 0.7) * 7)) : abs(sin(o.a * tau * 9))
      k.to(hex('fbd5cc'), 0.55 * ramp(0.3, 0.02, ray) * ramp(0.35, 0.6, s) * ramp(0.95, 0.8, s))
      k.to(hex('b3161a'), 0.85 * ramp(0.2, 0.03, e))
      const hollow = o.long ? oval(x, y - o.f.top * 0.62, 0.16, 0.75) : 1 - o.r / 0.18
      k.to(hex('c9534a'), 0.6 * ramp(0, 0.4, hollow))
      o.h = -0.05 * ramp(0, 0.6, hollow)
      o.q = 0.28
    },
  }),
  watermelon: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('e0393f'))
      k.light(0.95 + 0.2 * k.fbm(x * 0.4, y * 0.4, 2) + 0.12 * (k.N(x * 5, y * 5, 7) - 0.5))
      k.to(hex('f07a72'), 0.4 * ramp(0.62, 0.85, k.N(x * 1.6, y * 1.6, 9)))
      o.q = 0.33
      o.h = 0.03 * (k.N(x * 5, y * 5, 7) - 0.5)
      seeds(o, k, { from: 0.42, to: 0.78, gap: 1.55, w: 0.25, h: 0.44, tint: hex('23150f'), chance: 0.75 })
      k.to(hex('f6dcc2'), ramp(1.55, 1.05, e))
      k.to(hex('d9e2b4'), ramp(1.0, 0.45, e))
      k.to(hex('3f6a33'), ramp(0.3, 0.14, e))
    },
  }),
  pumpkin: () => hollow({ meat: hex('eba03a'), rim: hex('d8791f'), wall: 3.1, pulp: hex('e08a22'), seed: hex('f1dfb0'), size: [0.55, 1.05], gap: 1.9, deep: 2.6 }),
  butternut: () => hollow({ meat: hex('ee9c36'), rim: hex('d9a35a'), wall: 1.9, pulp: hex('dd8526'), seed: hex('efdcab'), size: [0.36, 0.7], gap: 1.1, deep: 1, low: 0.23, tall: 3.4 }),
  tomato: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      const lobes = 5
      let gel
      if (o.long) {
        const mid = f.top * 0.5
        gel = min(abs(x) - 0.85 - 0.35 * k.N(y * 1.4, 2, 1), e - 0.55, 1.5 - abs(y - mid) * 0.62)
      } else {
        const c = o.a * lobes + 0.1 * sin(o.a * tau * 3 + f.phase)
        gel = min((abs(c - round(c)) / lobes) * tau * o.r - 0.17, e - 0.55, o.r - 0.75)
      }
      k.set(hex('dc4a35'))
      k.light(0.97 + 0.14 * k.fbm(x * 1.5, y * 1.5, 1))
      k.to(hex('ee9a80'), 0.55 * ramp(0.9, 0.2, o.r))
      const wet = ramp(0, 0.12, gel)
      k.to(hex('c9601f'), 0.9 * wet)
      k.to(hex('8a8a28'), 0.35 * wet * k.N(x * 2, y * 2, 3))
      o.h = -0.07 * wet
      o.q = 0.34 - 0.12 * wet
      if (wet > 0.6) seeds(Object.assign(o, { s: 0.5 }), k, { from: 0, to: 99, gap: 0.5, w: 0.11, h: 0.17, tint: hex('ecd898'), chance: 0.95, rise: 0.06 })
      k.to(hex('b91f16'), ramp(0.09, 0.02, e))
    },
  }),
  aubergine: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('f0e8c6'))
      k.light(0.97 + 0.1 * k.fbm(x * 1.2, y * 0.8, 1) + 0.04 * (k.N(x * 9, y * 9, 2) - 0.5))
      o.q = 0.55
      // Strings of small seeds follow the outline.
      const band = exp(-(((o.s - 0.56 - 0.1 * (k.N(y * 0.5, 3, 1) - 0.5)) / 0.16) ** 2)) * (o.long ? ramp(0.75, 0.6, o.t) : 1)
      k.to(hex('d9c98a'), 0.5 * band)
      if (band > 0.3) seeds(o, k, { from: 0.3, to: 0.8, gap: 0.36, w: 0.07, h: 0.12, tint: hex('b89a55'), chance: 0.8, rise: 0.02 })
      k.to(hex('b9b56e'), 0.6 * ramp(0.24, 0.08, e))
      k.to(hex('32143a'), ramp(0.08, 0.03, e))
    },
  }),
  pepper: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      const wall = 0.62
      k.set(k.base)
      k.light(0.72)
      k.to(hex('e8826a'), 0.3)
      const cave = ramp(wall, wall + 0.1, e)
      k.light(1 + 0.25 * cave * k.fbm(x, y, 2))
      // White ribs inside, and the seeds crowded below the stalk.
      const rib = o.long ? abs(abs(x) - 0.42 * f.wide * (0.5 + 0.5 * (y / f.top))) : o.r * abs(sin(2 * tau * o.a))
      k.to(hex('f3d9c0'), 0.8 * cave * ramp(0.32, 0.1, rib))
      const heart = o.long ? oval(x, y - f.top * 0.82, 1.45, 2) : 1 - o.r / 1.3
      k.to(hex('f1e4c4'), ramp(0, 0.2, heart))
      o.q = 0.35
      if (heart > -0.25) seeds(Object.assign(o, { s: 0.5 }), k, { from: 0, to: 99, gap: 0.46, w: 0.17, h: 0.2, tint: hex('ecd9a0'), chance: 0.98, rise: 0.1 })
      if (e < wall) k.to(hex('d8402c'), 0.75 * ramp(wall, wall - 0.12, e))
      k.to(k.base, ramp(0.1, 0.03, e))
    },
    hole: (f, y, r, end = 0.25) => min(r - 0.72, ellipse(f.wide, f.top * 0.42, y - f.top * 0.48, end, 4)),
    relief: (f, { s, x, y }) => {
      const room = 1 - hypot(x / (f.wide - 0.7), (y - f.top * 0.48) / (f.top * 0.42)) ** 4,
        heart = max(0, 1 - hypot(x / 1.5, (y - f.top * 0.82) / 2.1) ** 2)
      return room > 0 ? -(2.3 * sqrt(room) * (1 - heart) + 0.1) * min(1, (1 - s) * 5) : 0
    },
    // The wall follows the furrows, and the hollow narrows with the fruit below.
    dish: (f, { x, s }) => {
      const room = 1 - (s / (1 - 0.72 / (x / max(s, 1e-3) || 1))) ** 4
      return room > 0 ? -2.7 * sqrt(room) * (1 - 0.5 * max(0, 1 - (x / 1.2) ** 2)) : 0
    },
  }),
  cucumber: () => gourd(hex('dfe9b4'), hex('8fb35a'), hex('2f5a22'), hex('e9e6bd')),
  courgette: () => gourd(hex('eef0cc'), hex('b9cd7c'), hex('2c5120'), hex('e6dfae')),
  maize: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      const long = 0.75
      k.set(hex('f2e8c8'))
      k.light(0.97 + 0.1 * k.fbm(x * 3, y * 3, 1))
      k.to(hex('c9a878'), 0.8 * exp(-(((e - long - 0.12) / 0.09) ** 2)))
      const c = o.long ? y / 0.47 + (x > 0 ? 0.5 : 0) : o.a * 16,
        d = 1 - (abs(c - floor(c) - 0.5) * 2) ** 4,
        grain = min(d, 1) * ramp(long, long - 0.08, e) * ramp(-0.02, 0.06, e)
      k.to(hex('b98a30'), ramp(long + 0.03, long - 0.03, e))
      k.to(hex('f0c23c'), grain)
      k.to(hex('fbf0c4'), 0.75 * grain * ramp(0.42, 0.6, e))
      o.h = 0.08 * grain
      o.q = 0.45
    },
  }),
  potato: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('f0dfa0'))
      k.light(0.98 + 0.08 * k.fbm(x, y, 1) + 0.05 * (k.N(x * 10, y * 10, 3) - 0.5))
      k.to(hex('d9c27c'), 0.55 * exp(-(((e - 0.55 - 0.15 * k.N(x, y, 5)) / 0.05) ** 2)))
      k.to(hex('8a6a40'), ramp(0.07, 0.02, e))
      o.q = 0.36
    },
  }),
  carrot: () => ({
    paint(o, k) {
      const { x, y, s, e } = o
      const heart = 0.46 + 0.05 * k.fbm(x * 2, y, 1)
      const ray = o.long ? k.N(x * 9, y * 0.9, 2) : k.N(o.a * 70, o.r * 0.8, 2)
      k.set(hex('ec7a1e'))
      k.light(0.96 + 0.16 * (ray - 0.5))
      k.to(hex('f5a03c'), 0.8 * ramp(heart + 0.03, heart - 0.05, s))
      k.to(hex('f8c05a'), 0.7 * exp(-(((s - heart) / 0.035) ** 2)))
      k.to(hex('c95a14'), 0.5 * ramp(0.12, 0.02, e))
      o.h = 0.02 * (ray - 0.5)
      o.q = 0.38
    },
  }),
  beetroot: () => rings({ light: hex('8f1238'), dark: hex('6a0c2c'), count: 6, line: hex('d08a9c'), rim: hex('4a1a26'), warp: 0.05 }),
  onion: () => rings({ light: hex('f6f3e2'), dark: hex('e6ecc4'), count: 8, line: hex('a9b57c'), rim: hex('b07a3a'), middle: hex('c9d68a') }),
  leek: () => rings({ light: hex('f4f6e2'), dark: hex('d9e6a8'), count: 9, line: hex('9ab26a'), middle: hex('dfe89a') }),
  cabbage: () => ({
    paint(o, k) {
      const { x, y, s, f } = o
      // Packed leaves, crumpled where they had no room.
      const wave = 1.3 * k.fbm(x * 0.55, y * 0.55, 3) + 0.5 * k.fbm(x * 1.6, y * 1.6, 8),
        c = s * 12 + wave * 1.9,
        d = abs(c - round(c))
      k.set(hex('f2f2cf'))
      k.to(hex('b9d07e'), 0.75 * ramp(0.35, 1, s))
      k.to(hex('7fa04c'), 0.85 * ramp(0.2, 0.05, d) * ramp(0.12, 0.4, s))
      k.light(1 - 0.25 * ramp(0.1, 0.02, d))
      const stalk = o.long ? oval(x, y - 0.6, 1.5 - 0.09 * y, f.top * 0.56) : 1 - o.r / 1.4
      k.to(hex('f7f4dc'), ramp(-0.05, 0.1, stalk))
      o.h = -0.12 * ramp(0.16, 0.02, d) * ramp(0.05, -0.05, stalk)
      o.q = 0.48
    },
  }),
  garlic: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      let clove
      if (o.long) clove = min(oval(abs(x) - 1.25, y - f.top * 0.29, 1.02, 1.75), 1)
      else {
        const c = o.a * 10
        clove = min(1 - (abs(c - round(c)) * 2) ** 3, (o.r - 0.35) * 1.4, (e - 0.12) * 4)
      }
      k.set(hex('d9c8a4'))
      k.light(0.9 + 0.3 * k.fbm(x * 3, y * 2, 1))
      const flesh = ramp(0, 0.12, clove)
      k.to(hex('f7f1d8'), flesh)
      k.to(hex('b08fa6'), 0.5 * exp(-(((clove - 0.03) / 0.04) ** 2)))
      k.to(hex('dfe3a4'), 0.7 * ramp(0.62, 0.85, clove))
      o.h = 0.06 * flesh - 0.05
      o.q = 0.6 - 0.2 * flesh
    },
  }),
  kiwi: () => ({
    paint(o, k) {
      const { x, y, e, s } = o
      const ray = o.long ? k.N(x * 0.7, y * 4.5, 2) : k.N(o.a * 60, o.r * 0.5, 2)
      k.set(hex('7fae2c'))
      k.to(hex('b3cf55'), 0.65 * ramp(0.45, 0.8, ray) * ramp(0.2, 0.4, s))
      k.light(0.94 + 0.12 * k.fbm(x * 2, y * 2, 1))
      const heart = o.long ? oval(x, y - o.f.top / 2, 0.5, o.f.top * 0.36) : 1 - o.r / (0.55 + 0.06 * sin(o.a * 40))
      o.q = 0.26
      o.h = 0.02 * (ray - 0.5)
      seeds(o, k, { from: 0.3, to: 0.56, gap: 0.27, w: 0.055, h: 0.1, tint: hex('1d1712'), chance: 0.98 })
      k.to(hex('f1efc9'), ramp(-0.08, 0.12, heart))
      k.to(hex('5c8a22'), 0.6 * ramp(0.35, 0.1, e))
      k.to(hex('6d5230'), ramp(0.07, 0.02, e))
    },
  }),
  dragon: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('f4f1ee'))
      k.light(0.97 + 0.07 * k.fbm(x, y, 1))
      o.q = 0.28
      seeds(o, k, { from: 0, to: 0.9, gap: 0.25, w: 0.05, h: 0.075, tint: hex('1b1716'), chance: 0.82, rise: 0.02 })
      k.to(hex('f3a6c4'), ramp(0.5, 0.36, e))
      k.to(hex('d02a6c'), ramp(0.34, 0.12, e))
    },
  }),
  fig: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      const pulp = ramp(0.5, 0.72, e + 0.25 * (k.N(x * 3, y * 3, 1) - 0.5)) * (o.long ? ramp(0.72, 0.6, o.t) : 1)
      k.set(hex('f3e6cd'))
      const thread = o.long ? k.N(atan2(y - f.top * 0.36, x) * 11, o.r * 1.6, 3) : k.N(o.a * 66, o.r * 1.6, 3)
      k.to(hex('b5383a'), pulp * (0.6 + 0.6 * thread))
      k.to(hex('e8a48c'), 0.55 * pulp * ramp(0.6, 0.85, thread))
      o.q = 0.33
      o.h = pulp * 0.07 * (thread - 0.5)
      if (pulp > 0.5) seeds(o, k, { from: 0.15, to: 0.85, gap: 0.24, w: 0.055, h: 0.08, tint: hex('e3c184'), chance: 0.95 })
      const gap = o.long ? oval(x, y - f.top * 0.36, 0.3, 0.75) : 1 - o.r / 0.35
      k.to(hex('5a1a22'), 0.85 * ramp(0, 0.4, gap))
      o.h -= 0.12 * ramp(0, 0.6, gap)
      k.to(hex('9aa35a'), 0.6 * ramp(0.14, 0.07, e))
      k.to(hex('3a2038'), ramp(0.06, 0.02, e))
    },
  }),
  chilli: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      const wall = 0.16 + 0.03 * f.wide
      k.set(k.base)
      k.light(0.68)
      k.to(hex('e0603a'), 0.35)
      const strip = o.long ? abs(x - 0.05 * sin(2 * y)) : abs(o.py)
      const white = ramp(0.2, 0.1, strip) * (o.long ? ramp(0.2, 0.4, o.t) : 1)
      k.to(hex('f2dcb4'), 0.9 * white)
      o.q = 0.35
      o.h = 0.04 * white
      if (e > wall && (!o.long || o.t > 0.3)) seeds(Object.assign(o, { s: 0.5 }), k, { from: 0, to: 99, gap: 0.34, w: 0.12, h: 0.14, tint: hex('ecd79a'), chance: 0.92, rise: 0.08 })
      k.to(hex('d8301e'), ramp(wall, wall - 0.05, e))
      k.to(k.base, ramp(0.05, 0.02, e))
    },
    hole: (f, y, r, end) => min(0.76 * r, ellipse(f.wide, f.top * 0.36, y - f.top * 0.58, end)),
    relief: (f, { s, x, y }) => {
      const room = 1 - hypot(x / (f.wide * 0.78), (y - f.top * 0.58) / (f.top * 0.36)) ** 2
      return room > 0 ? -0.42 * f.wide * sqrt(room) * min(1, (1 - s) * 4) * (1 - 0.7 * exp(-((x / 0.15) ** 2))) : 0
    },
    dish: (f, { x }) => {
      const room = 1 - (x / (f.wide * 0.78)) ** 4
      return room > 0 ? -0.5 * f.wide * sqrt(room) : 0
    },
  }),
  beanpod: () => ({
    paint(o, k) {
      const { x, y, e, f } = o
      k.set(hex('a9c46c'))
      k.light(0.95 + 0.1 * k.fbm(x * 4, y * 2, 1))
      const n = 7,
        step = (f.top * 0.66) / n,
        c = (y - f.top * 0.17) / step
      const bean = o.long ? (c > 0 && c < n ? oval(x, (c - floor(c) - 0.5) * step, 0.3, step * 0.4) : -1) : oval(o.px, o.py, 0.32, 0.24)
      k.to(hex('dbe6b0'), 0.7 * ramp(0.12, 0.2, e))
      if (bean > 0) {
        k.to(hex('c9dc96'), ramp(0, 0.1, bean))
        k.light(0.85 + 0.25 * sqrt(bean))
        o.h = 0.1 * sqrt(bean)
      }
      k.to(hex('55842f'), ramp(0.05, 0.02, e))
      o.q = 0.42
    },
  }),
  mushroom: () => ({
    paint(o, k) {
      const { x, y, e } = o
      k.set(hex('f5efe2'))
      k.light(0.98 + 0.07 * k.fbm(x * 1.5, y * 1.5, 1) + 0.03 * (k.N(x * 12, y * 12, 4) - 0.5))
      const r = abs(o.long ? x : o.r)
      if (o.long) {
        // Gills hang under the cap on both sides of the stem.
        const top = 3.35 - 0.12 * r,
          gill = ramp(top + 0.05, top - 0.05, y) * ramp(2.35, 2.5, y) * ramp(0.95, 1.1, r)
        k.to(hex('8a5f4c'), gill * (0.88 + 0.12 * sin(x * 110)))
        k.to(hex('ddd0bc'), 0.4 * exp(-(((y - top) / 0.06) ** 2)) * ramp(0.95, 1.1, r))
      } else if (o.f.cut && read(o.f.Y, o.t) > 2.4 && read(o.f.Y, o.t) < 3.2) k.to(hex('8a5f4c'), ramp(1, 1.15, r) * (0.7 + 0.3 * sin(o.a * tau * 90)))
      k.to(hex('d9c9b0'), 0.6 * ramp(0.07, 0.02, e))
      o.q = 0.7
    },
  }),
}
// Squash with a hollow full of strings and seeds.
function hollow({ meat, rim, wall, pulp, seed, size, gap, deep, low = 0.5, tall }) {
  const room = (f, x, y) => 1 - hypot(x / (f.wide - wall), (y - f.top * low) / (tall ?? f.top * 0.34)) ** 2
  return {
    paint(o, k) {
      const { x, y, e, f } = o
      k.set(meat)
      k.light(0.97 + 0.12 * k.fbm(x * 0.5, y * 0.5, 1) + 0.05 * (k.N(x * 6, y * 6, 2) - 0.5))
      const inside = o.long ? room(f, x, y) : room(f, o.r, read(f.Y, o.t)),
        cave = ramp(-0.06, 0.08, inside)
      const string = abs(2 * k.N(x * 0.9 + 0.5 * y, y * 1.6, 4) - 1)
      k.to(pulp, cave)
      k.light(1 - cave * 0.35 * (string - 0.4))
      o.q = 0.42 - 0.08 * cave
      o.h = -cave * 0.22 * string
      if (inside > 0.05) seeds(Object.assign(o, { s: 0.5 }), k, { from: 0, to: 99, gap, w: size[0], h: size[1], tint: seed, chance: 0.9, rise: 0.22 })
      k.to(rim, ramp(0.3, 0.06, e))
    },
    hole: (f, y, r, end) => min(r * (1 - (0.7 * wall) / f.wide), ellipse(f.wide - wall, tall ?? f.top * 0.34, y - f.top * low, end)),
    relief: (f, { s, x, y }) => {
      const d = room(f, x, y)
      return d > 0 ? -deep * sqrt(d) * min(1, (1 - s) * 5) : 0
    },
    dish: (f, { x, t }) => {
      const d = room(f, x, read(f.Y, t))
      return d > 0 ? -deep * 1.3 * sqrt(d) : 0
    },
  }
}
// Cucumber and courgette: watery flesh with three seed chambers.
function gourd(meat, edge, rim, seed) {
  return {
    paint(o, k) {
      const { x, y, e, s, f } = o
      k.set(meat)
      k.light(0.97 + 0.08 * k.fbm(x * 1.5, y, 1))
      k.to(edge, 0.7 * ramp(0.45, 0.1, e))
      const lobe = o.long ? 0.56 : 0.5 + 0.09 * cos(3 * tau * o.a + f.phase)
      const wet = ramp(lobe + 0.06, lobe - 0.04, s) * (o.long ? ramp(0.03, 0.1, o.t) * ramp(0.97, 0.9, o.t) : 1)
      k.to(edge, 0.28 * wet)
      k.light(1 - 0.05 * wet)
      o.q = 0.36 - 0.1 * wet
      if (wet > 0.4) seeds(o, k, { from: 0.16, to: 0.52, gap: 0.42, w: 0.12, h: 0.27, tint: seed, chance: 0.95, rise: 0.04 })
      if (!o.long) k.to(meat, 0.7 * ramp(0.05, 0.02, abs(sin(1.5 * tau * o.a + f.phase / 2)) * o.r) * wet)
      k.to(rim, ramp(0.08, 0.03, e))
    },
  }
}

export const flesh = (f) => (kinds[f.form] ?? kinds.potato)()

// The middle line of a cut from end to end. In a wedge with a bed it runs from tip to tip of the
// hollow, so that every row of the two faces meets on its wall.
export function spine(f, look) {
  const bed = f.cut.kind === 'wedge' && (look.hole ?? look.bed)
  if (!bed) return (t) => core(f, t)
  let low = f.top,
    high = 0
  for (let i = 0; i <= 200; i++) {
    const y = (f.top * i) / 200
    if (bed(f, y, f.wide) <= 0) continue
    low = min(low, y)
    high = max(high, y)
  }
  return (t) => low + (high - low) * (0.5 - 0.5 * cos(PI * t))
}

// Fill the square beside the skin. On a cut from end to end the two faces meet in its middle.
export function paintFlesh(p, f, tools, { n, albedo, orm, height }, area) {
  const look = flesh(f),
    long = !!f.cut.around,
    { N, fbm } = tools,
    [left, low, wide, tall] = area.map((x) => x * n)
  const relief = p.veins / 0.74
  const o = { f, long },
    middle = long && spine(f, look)
  const c = [0, 0, 0]
  const k = {
    N,
    fbm,
    base: tools.base,
    set: (v) => {
      c[0] = v[0]
      c[1] = v[1]
      c[2] = v[2]
    },
    to(v, a) {
      if (a <= 0) return
      a = min(1, a)
      for (let i = 0; i < 3; i++) c[i] += (v[i] - c[i]) * a
    },
    light(a) {
      for (let i = 0; i < 3; i++) c[i] *= a
    },
  }
  const end = f.shape.keep === 'top' && f.cut.kind === 'across' ? 'low' : 'high'
  const face = long ? 0 : tools.stretch[end === 'low' ? 0 : 1]
  const ring = pierced(f, look, tools.stretch),
    thick = read(f.Y, tools.stretch[1]) - read(f.Y, tools.stretch[0])
  const flank = Array.from({ length: 65 }, (_, i) => {
    const [x, y, z] = skinPoint(f, i / 64, face)
    return [hypot(x, z), y]
  })
  for (let py = floor(n / 2); py < n; py++)
    for (let px = floor(n / 2); px < n; px++) {
      const u = min(1, max(0, (px + 0.5 - left) / wide)),
        v = min(1, max(0, (py + 0.5 - low) / tall)),
        i = py * n + px
      let span
      if (long) {
        const side = u > 0.5,
          t = v,
          y0 = middle(t),
          r = read(f.R, t),
          y1 = read(f.Y, t)
        o.s = 1 - abs(2 * u - 1)
        o.t = t
        span = hypot(r, y1 - y0)
        o.x = (side ? -1 : 1) * r * o.s
        o.y = y0 + (y1 - y0) * o.s
        o.a = 0
        o.r = abs(o.x)
        o.px = o.x
        o.py = o.y
      } else {
        const at = min(63.999, u * 64),
          j = floor(at)
        span = flank[j][0] + (flank[j + 1][0] - flank[j][0]) * (at - j)
        o.s = 1 - v
        o.t = face
        o.a = u
        o.r = span * o.s
        o.px = o.r * cos(u * tau)
        o.py = o.r * sin(u * tau)
        o.x = o.px
        o.y = o.py
        o.ring = false
        if (ring) {
          // The middle of the disc lines the hole, so depth takes the place of the radius.
          const r = look.hole(f, read(f.Y, face), span)
          if (o.r < r) {
            const deep = (1 - o.r / r) * thick * 0.5
            o.ring = true
            o.s = (0.98 * r) / span
            o.r = 0.98 * r
            o.x = o.px = o.r * cos(u * tau) + deep
            o.y = o.py = o.r * sin(u * tau) + 0.6 * deep
          }
        }
      }
      o.e = span * (1 - o.s)
      o.h = 0
      o.q = 0.4
      look.paint(o, k)
      // Air turns a cut brown, and old flesh sooner.
      if (f.old) {
        const stain = f.old * (0.3 + 0.7 * ramp(0.35, 0.65, N(o.x * 0.9, o.y * 0.9, 21)))
        k.to([138, 92, 48], 0.42 * stain)
        o.q += 0.12 * stain
      }
      for (let q = 0; q < 3; q++) albedo[i * 4 + q] = min(255, max(0, c[q]))
      albedo[i * 4 + 3] = 255
      // The normal is scaled for the skin. Half a turn of it covers this cell.
      height[i] = 0.5 + o.h * tools.unit * relief * 0.6
      orm[i * 4] = 255 * min(1, max(0.6, 1 + 1.6 * min(0, o.h)))
      orm[i * 4 + 1] = 255 * min(1, max(0.16, o.q))
    }
}
