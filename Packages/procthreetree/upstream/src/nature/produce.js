import { Vector3, Quaternion } from 'three'
import { colour, mix, shade, v, up } from './brush.js'
import { core, figure, kernelPlace, kernelRows, read, skinPoint, stretch } from './produce-shape.js'
import { produceLimits, produceSettings } from './produce-catalog.js'
import { flesh, pierced, spine } from './produce-flesh.js'
import { makeBrush } from './brush.js'
import { nature } from './catalog.js'
import { random as randomSource } from '../rules.js'
const { sin, cos, abs, max, min, PI, hypot, exp, sqrt, floor } = Math
const tau = PI * 2,
  turn = PI * (3 - sqrt(5))

// The skin has the full width of the texture. Two cells above it hold the grain of
// stalks and the veins of leaves. A margin round each part repeats its edge for the mips.
const margin = 1 / 128
export const layout = (form, cut) => (cut || ['cabbage', 'broccoli'].includes(form) ? 0.5 : 0.75)
export function cells(form, cut = false) {
  const split = layout(form, cut),
    // A cut piece shows its flesh in a square of its own.
    wide = cut ? 0.25 : 0.5
  const cell = (x, w) => [x + margin, split + margin, w - 2 * margin, 1 - split - 2 * margin]
  return {
    skin: [margin, margin, 1 - 2 * margin, split - 2 * margin],
    stalk: cell(0, wide),
    leaf: cell(wide, wide),
    ...(cut ? { flesh: cell(0.5, 0.5) } : {}),
  }
}

const white = colour('#ffffff')
const tones = Object.fromEntries(
  Object.entries({
    wood: '#6b4f33',
    pale: '#c9b98a',
    dry: '#8a6f4b',
    dark: '#33261a',
    green: '#5f7f35',
    fresh: '#86a354',
    cream: '#e6dcb4',
  }).map(([k, c]) => [k, colour(c)]),
)

// Settings that change the size of a piece. Without them it is as high as its recipe says.
const sizing = Object.entries(produceLimits).filter(([k]) => !['ageing', 'dirt', 'hairs', 'cutAt', 'cutSize'].includes(k))
const whole = new Map()
// Centimetres of the drawing to metres of the model, for the piece as it grew.
function wholeScale(b, batch) {
  const { p } = b,
    usual = produceSettings(nature[p.species].form)
  if (p.produceCut === usual.produceCut && !p.ageing && sizing.every(([k]) => p[k] === usual[k])) return undefined
  const key = [p.species, p.seed, p.variant, p.variation].join()
  if (!whole.has(key)) {
    const plain = { ...p, ...usual, detail: 'balanced' },
      draft = new batch.constructor(4096)
    produce(makeBrush(draft, plain, b.m, randomSource(p.seed)), draft)
    let low = Infinity,
      high = -Infinity
    for (let i = 1; i < draft.count * 3; i += 3) {
      low = min(low, draft.pos[i])
      high = max(high, draft.pos[i])
    }
    if (whole.size > 63) whole.clear()
    whole.set(key, 1 / (high - low))
  }
  return p.height * whole.get(key)
}

export function produce(b, batch) {
  b.scale = wholeScale(b, batch)
  const f = figure(b.p),
    { form, shape, cut } = f,
    rng = randomSource(b.p.seed + 402),
    { stem = 1, hairs = 1 } = b.p
  const random = () => rng() * 2 - 1
  const area = cells(form, !!cut),
    // Vertex ranges of leaves and hairs that give way instead of carrying the fruit.
    loose = [],
    fine = b.close ? 1.4 : 1
  const pick = (n) => max(3, Math.round(n * fine))
  const V = ([x, y, z]) => v(x, y, z)
  // Curve the axis: a bend towards X and one towards Z.
  function curve(pt) {
    for (const [k, key] of [
      [f.bend, 'x'],
      [f.side, 'z'],
    ]) {
      if (abs(k) < 1e-5) continue
      const a = k * (pt.y - f.top / 2),
        r = 1 / k - pt[key]
      pt.y = f.top / 2 + r * sin(a)
      pt[key] = 1 / k - r * cos(a)
    }
    return pt
  }
  const on = (u, t) => curve(V(skinPoint(f, u, t)))

  // The knife: planes with the normal towards the side that is taken away.
  const [from, till] = stretch(f),
    knives = []
  if (cut?.around) {
    knives.push([v(0, 0, 1), 0])
    const a = cut.around * tau
    knives.push([v(-sin(a), 0, -cos(a)), 0])
  } else if (cut)
    for (const [t, way] of [
      [from, -1],
      [till, 1],
    ]) {
      if (t <= 0 || t >= 1) continue
      const y = read(f.Y, t),
        at = curve(v(0, y, 0)),
        n = curve(v(0, y + 0.01, 0)).sub(at).normalize().multiplyScalar(way)
      knives.push([n, n.dot(at)])
    }
  const beyond = (pt, room = 0) => knives.some(([n, d]) => n.dot(pt) - d > room)
  // Stalks and leaves in the way of the knife end just under the cut.
  let trimmed = 0
  function trim(first) {
    if (!knives.length) return
    const { pos } = batch,
      under = 0.012 + 0.004 * (trimmed++ % 9)
    const pt = v()
    for (let i = first; i < batch.count; i++) {
      pt.fromArray(pos, i * 3)
      for (let pass = 0; pass < 3; pass++)
        for (const [n, d] of knives) {
          const over = n.dot(pt) - d + under
          if (over > 0) pt.addScaledVector(n, -over)
        }
      pos[i * 3] = pt.x
      pos[i * 3 + 1] = pt.y
      pos[i * 3 + 2] = pt.z
    }
  }
  // A grid of its own beside the skin, such as a leaf or a calyx.
  function sheet(rows, cols, sample, options) {
    if (knives.length) {
      let left = false
      for (let j = 0; j <= 6 && !left; j++) for (let i = 0; i < 9 && !left; i++) left = !beyond(sample(i / 9, j / 6, j, i)[0], -0.05)
      if (!left) return
    }
    const first = batch.count
    b.patch(rows, cols, 0, sample, options)
    trim(first)
  }

  function body(place = (pt) => pt, { grid = shape.grid, turned = 0, tint = () => white } = {}) {
    const firm = ['pumpkin', 'pepper', 'lychee'].includes(form)
    const allCols = firm ? grid[1] : pick(grid[1]),
      allRows = pick(grid[0]),
      floors = shape.floor ?? grid
    const leastRows = Math.round(floors[0] * 0.36),
      leastCols = form === 'pumpkin' ? 27 : Math.round(floors[1] * 0.44)
    if (!cut) {
      b.patch(allRows, allCols, 0, (u, t) => [place(on(u + turned, t)), tint(u, t)], {
        wrap: true,
        capped: true,
        area: area.skin,
        minRows: leastRows,
        minCols: leastCols,
      })
      return
    }
    const [x, y, wide, tall] = area.skin
    const look = flesh(f)
    if (cut.around) {
      const part = cut.around,
        cols = max(5, Math.round(allCols * part))
      const shared = { minRows: leastRows, area: area.skin }
      b.patch(allRows, cols, 0, (u, t) => [place(on(u * part, t)), tint(u * part, t)], {
        ...shared,
        capped: true,
        area: [x, y, wide * part, tall],
        minCols: max(4, Math.round(leastCols * part)),
      })
      // Two faces run from the skin to the middle and out again.
      const [fx, fy, fw, fh] = area.flesh,
        across = 12
      // In a wedge the faces bend round the inner wall and meet in its middle.
      const middle = spine(f, look),
        bed = cut.kind === 'wedge' && (look.hole ?? look.bed)
      for (const side of [1, 0]) {
        const u0 = side ? part : 0,
          a = u0 * tau,
          out = v(-sin(a), 0, -cos(a)).multiplyScalar(side ? 1 : -1)
        b.patch(
          allRows,
          across,
          0,
          (u, t) => {
            const s = side ? 1 - u : u
            const edge = V(skinPoint(f, u0, t)),
              pt = v(0, middle(t), 0).lerp(edge, s)
            if (bed) {
              // Both faces measure the same wall, so that they meet.
              const other = V(skinPoint(f, side ? 0 : part, t)),
                wall = min(hypot(edge.x, edge.z), hypot(other.x, other.z)),
                r = min(0.94 * wall, max(0, bed(f, pt.y, wall, 0.6))),
                x = hypot(pt.x, pt.z),
                { y } = pt
              if (x < r) {
                const way = (u0 + (part / 2 - u0) * (1 - x / r)) * tau,
                  mid = V(skinPoint(f, way / tau, t))
                pt.set(mid.x, 0, mid.z).normalize().multiplyScalar(r).setY(y)
              }
            } else if (look.relief) pt.addScaledVector(out, look.relief(f, { s, t, x: hypot(pt.x, pt.z), y: pt.y, side }) * min(1, (1 - s) * 9))
            return [place(curve(pt)), white]
          },
          { ...shared, area: side ? [fx + fw / 2, fy, fw / 2, fh] : [fx, fy, fw / 2, fh], minCols: look.relief ? 6 : 3 },
        )
      }
      return
    }
    const rows = max(4, Math.round(allRows * (till - from)))
    const ring = pierced(f, look, [from, till])
    b.patch(rows, allCols, 0, (u, t) => [place(on(u, from + (till - from) * t)), tint(u, t)], {
      wrap: true,
      capped: from > 0 ? (till < 1 ? false : 'end') : till < 1 ? 'start' : true,
      area: [x, y + tall * from, wide, tall * (till - from)],
      minRows: max(2, Math.round(leastRows * (till - from))),
      minCols: leastCols,
    })
    for (const [t0, up] of [
      [till, 1],
      [from, 0],
    ]) {
      if (t0 <= 0 || t0 >= 1) continue
      const y0 = read(f.Y, t0),
        middle = (read(f.Y, from) + read(f.Y, till)) / 2,
        thick = read(f.Y, till) - read(f.Y, from)
      const at = v(0, y0, 0)
      b.patch(
        8,
        allCols,
        0,
        (u, r) => {
          const s = up ? 1 - r : r
          const edge = V(skinPoint(f, u, t0)),
            pt = at.clone().lerp(edge, s)
          if (ring) {
            // Both faces turn into the hole and meet half way through.
            const wall = hypot(edge.x, edge.z),
              x = s * wall,
              r = min(0.94 * wall, look.hole(f, y0, wall))
            if (x < r) {
              const mid = V(skinPoint(f, u, (from + till) / 2)),
                half = hypot(mid.x, mid.z)
              mid.multiplyScalar(min(0.94, look.hole(f, middle, half) / half)).setY(middle)
              pt.set(edge.x, 0, edge.z).multiplyScalar(r / wall).setY(y0).lerp(mid, 1 - x / r)
            }
          } else if (look.dish) {
            const deep = look.dish(f, { s, t: t0, u, x: hypot(pt.x, pt.z) }) * min(1, (1 - s) * 9)
            pt.y += (up ? 1 : -1) * (cut.kind === 'slice' ? max(-0.4 * thick, deep) : deep)
          }
          return [place(curve(pt)), white]
        },
        {
          wrap: true,
          capped: ring ? false : up ? 'end' : 'start',
          area: up ? area.flesh : [area.flesh[0], area.flesh[1] + area.flesh[3], area.flesh[2], -area.flesh[3]],
          minRows: look.dish ? 5 : 2,
          minCols: leastCols,
        },
      )
    }
  }
  // One closed solid serves stalks, sepals, husks and roots: a cross section carried along a
  // path, with both ends drawn together. A flat section makes a leaf with two faces.
  function solid(path, size, tint, options = {}) {
    const {
      rows = 7,
      cols = 9,
      cell = 'stalk',
      flat = 1,
      cup = 0,
      flute,
      facing,
      minRows = rows,
      minCols = min(cols, 6),
      ripple = 0,
      thick,
      limp = false,
    } = options
    if (knives.length && [0, 0.25, 0.5, 0.75, 1].every((t) => beyond(path(t), -0.03))) return
    const n = pick(rows),
      first = batch.count
    let centre, axis, side, other, w, h
    b.patch(
      n + 2,
      pick(cols),
      0,
      (u, _, j, i) => {
        const t = min(1, max(0, (j - 1) / n))
        if (!i) {
          centre = path(t)
          axis = path(min(1, t + 0.01)).sub(path(max(0, t - 0.01))).normalize()
          if (facing) other = facing(t).clone()
          else if (!other) other = abs(axis.y) > 0.9 ? v(1, 0, 0) : up.clone()
          other.addScaledVector(axis, -axis.dot(other)).normalize()
          side = other.clone().cross(axis)
          w = j && j < n + 2 ? size(t) : 0
          h = thick ? min(thick, w) * (j && j < n + 2 ? 1 : 0) : w * flat
        }
        const a = u * tau,
          x = cos(a),
          k = flute ? flute(a, t) : 1
        const pt = centre
          .clone()
          .addScaledVector(side, x * w * k)
          .addScaledVector(other, sin(a) * h * k + w * (cup * x * x + ripple * abs(x) * sin(13 * t + 4 * x)))
        return [pt, tint(t, u)]
      },
      { wrap: true, capped: true, area: area[cell], minRows, minCols },
    )
    trim(first)
    if (limp) loose.push([first, batch.count])
  }
  // A stalk of adjustable length.
  const stalk = (path, ...rest) => stem && solid((t) => path(t * stem), ...rest)
  const line = (from, to, sag = v()) => (t) =>
    from.clone().lerp(to, t).addScaledVector(sag, 4 * t * (1 - t))
  // A pointed blade that starts at a point and curls: sepals, bracts and crowns.
  function sepal(at, out, length, width, tint, o = {}) {
    const { rise = 0, curl = 0, sway = 0, power = 0.7, rows = 7, cols = 8, lean = up } = o
    const across = out.clone().cross(lean).normalize()
    solid(
      (t) =>
        at
          .clone()
          .addScaledVector(out, length * t)
          .addScaledVector(lean, length * (rise * t + curl * t * t))
          .addScaledVector(across, length * sway * t * t),
      (t) => width * max(0.04, sin(PI * min(1, 0.16 + 0.84 * t) ** (o.wide ?? 1)) ** power) * (t === 1 ? 0.2 : 1),
      tint,
      {
        cell: 'leaf',
        rows,
        cols,
        thick: o.thick ?? 0.07,
        cup: o.cup ?? 0.15,
        ripple: o.ripple ?? 0,
        facing: () => lean,
        minRows: o.minRows ?? 4,
        minCols: 5,
        limp: o.limp,
      },
    )
  }
  const ring = (a, r = 1, y = 0) => v(cos(a) * r, y, -sin(a) * r)
  const parts = { area, f, b, body, solid, stalk, sheet, sepal, line, on, ring, random, curve, rng, V, stem, hairs, beyond }
  ;(makers[form] ?? plain)(parts)
  settle(batch, f, loose)
}

const stalkTint = (from, to, cut) => (t) =>
  t > 0.985 && cut ? cut : shade(mix(from, to, t), 0.86 + 0.2 * sin(9 * t) ** 2 * 0.6)

const plain = ({ body }) => body()
const makers = {
  apple(kit) {
    const { f, body, solid, stalk, random, line } = kit
    body()
    const foot = f.Y[f.Y.length - 1] - 0.25,
      long = 2.55 + 0.35 * random(),
      to = v(0.75 * random(), foot + long, 0.75 * random())
    stalk(
      line(v(0, foot, 0), to, v(0.2 * random(), 0, 0.2 * random())),
      (t) => 0.13 + 0.1 * exp(-14 * t) + 0.11 * t ** 7,
      stalkTint(tones.green, tones.wood, tones.dark),
      { rows: 8, cols: 8 },
    )
    remnants(kit, 5, 0.2, 0.42, tones.dark)
  },
  pear(kit) {
    const { f, body, solid, stalk, random, line } = kit
    body()
    const y = f.top - 0.3
    stalk(
      line(v(-0.2, y, 0), v(-0.9 - 0.5 * random(), y + 2.7 + 0.5 * random(), 0.6 * random()), v(0.3, 0.1, 0)),
      (t) => 0.15 + 0.22 * exp(-9 * t) + 0.13 * t ** 6,
      stalkTint(tones.dry, tones.wood, tones.dark),
      { rows: 9, cols: 8 },
    )
    remnants(kit, 5, 0.25, 0.55, tones.dark)
  },
  peach({ f, body, solid, stalk, random, line }) {
    body()
    const y = f.Y.at(-1)
    stalk(line(v(0, y - 0.2, 0), v(0.12 * random(), y + 0.5, 0.1)), () => 0.22, stalkTint(tones.dry, tones.wood, tones.dark), { rows: 3, cols: 8 })
  },
  orange({ f, body, solid, ring, random }) {
    body()
    button({ solid, ring, random }, f, 0.42)
  },
  lemon({ f, body, solid, ring, random }) {
    body()
    button({ solid, ring, random }, f, 0.36)
  },
  lime({ f, body, solid, ring, random }) {
    body()
    button({ solid, ring, random }, f, 0.27)
  },
  banana({ f, body, solid, random, rng }) {
    const n = 5 + floor(rng() * 1.6)
    // Fingers fan out from the cut crown and arch down to their tips.
    const spread = 0.215
    for (let i = 0; i < n; i++) {
      const x = i - (n - 1) / 2,
        fan = x * spread * (1 + 0.06 * random()),
        k = 0.084 + 0.007 * random() - 0.0016 * abs(x),
        length = 1 - 0.018 * x * x + 0.03 * random(),
        roll = 0.12 * random(),
        dip = 0.1 + 0.05 * random()
      const along = v(cos(fan), 0, sin(fan)),
        across = v(-sin(fan), 0, cos(fan)).applyAxisAngle(along, roll),
        raise = across.clone().cross(along)
      const start = v(-1.15, 0.1, x * 0.8)
      body(
        (pt) => {
          // Y counts back from the crown. The neck is straight and the finger bends evenly.
          const s = (f.top - pt.y) * length,
            a = dip + k * max(0, s - 2.4) ** 1.0,
            a0 = dip,
            r = 1 / k
          const out = s < 2.4 ? s * cos(a0) : 2.4 * cos(a0) + r * (sin(a) - sin(a0)),
            fall = s < 2.4 ? s * sin(a0) : 2.4 * sin(a0) + r * (cos(a0) - cos(a))
          return start
            .clone()
            .addScaledVector(along, out + pt.x * sin(a))
            .addScaledVector(raise, -fall + pt.x * cos(a))
            .addScaledVector(across, pt.z)
        },
        { turned: ((i * 2) % 5) / 5 },
      )
    }
    const wide = (n - 1) * 0.58 + 1.15
    solid(
      (t) => v(1.05 - 3.4 * t, 0.12 + 0.2 * t * t, 0),
      (t) => wide * (1 - 0.42 * t ** 0.8) * min(1, 0.8 + 2 * t),
      (t) => (t > 0.97 ? tones.dark : shade(mix(colour('#a8963c'), colour('#5d4a28'), t ** 1.2), 1)),
      { rows: 9, cols: 26, minCols: 12, minRows: 5, flat: 0.33, facing: () => up, flute: (a) => 1 + 0.05 * cos(2 * n * a) },
    )
  },
  pineapple({ f, body, solid, sepal, ring, random, rng, b }) {
    body()
    solid((t) => v(0, 0.75 - 0.75 * t, 0), () => 1.35, (t) => (t > 0.9 ? tones.pale : tones.dry), { rows: 3, cols: 14 })
    // The crown: long stiff leaves outside, short upright ones at the heart.
    const n = b.close ? 58 : 46,
      y = f.top - 0.7
    for (let i = 0; i < n; i++) {
      const k = 1 - i / n,
        a = i * turn + f.phase,
        out = ring(a),
        at = ring(a, 0.35 + 1.45 * k, y + 2.6 * (1 - k)),
        long = (7.5 + 5.5 * sin(PI * min(1, k * 1.05)) - 2.5 * k * k) * (1 + 0.14 * random()),
        flare = 0.12 + 0.72 * k ** 1.25
      const lift = sqrt(1 - min(0.95, flare) ** 2)
      const green = mix(colour('#7d9a72'), b.accent, 0.35 + 0.5 * rng())
      const lean = up.clone().addScaledVector(out, -0.25).normalize()
      const across = out.clone().cross(up)
      solid(
        (t) =>
          at
            .clone()
            .addScaledVector(out, long * (flare * t + 0.42 * k * t * t))
            .addScaledVector(up, long * (lift * t - 0.34 * k * k * t ** 2.4))
            .addScaledVector(across, long * 0.08 * sin(i * 5) * t * t),
        (t) => 0.86 * (0.7 + 0.45 * k) * (1 - t) ** 0.62 * (0.8 + 0.6 * t * (1 - t)) + 0.015,
        (t) => shade(mix(mix(tones.cream, green, min(1, t * 5 + 0.25)), colour('#9a6a45'), 0.75 * max(0, t - 0.86) * 7), 0.72 + 0.4 * t),
        { cell: 'leaf', rows: 7, cols: 6, thick: 0.09, cup: 0.42, facing: () => lean.clone().addScaledVector(out, -0.8 * k - 0.2), minRows: 4, minCols: 5 },
      )
    }
  },
  mango({ f, body, solid, stalk, line, random }) {
    body()
    const y = f.Y.at(-1)
    stalk(line(v(0, y - 0.2, 0), v(0.1 * random(), y + 0.45, 0.1 * random())), (t) => 0.27 - 0.05 * t, stalkTint(tones.dry, tones.wood, tones.dark), { rows: 3, cols: 9 })
  },
  avocado({ f, body, solid, stalk, line, random }) {
    body()
    const y = f.Y.at(-1)
    stalk(line(v(0, y - 0.2, 0), v(0.1 * random(), y + 0.4, 0)), (t) => 0.36 - 0.07 * t, stalkTint(tones.dry, tones.pale, tones.dry), { rows: 3, cols: 9 })
  },
  coconut({ f, b, body, solid, on, random, rng, hairs, beyond }) {
    body()
    // Loose fibres of the husk. They lie along the shell in tufts and lift at their ends.
    const tufts = Math.round((b.close ? 60 : 38) * hairs)
    for (let i = 0; i < tufts; i++) {
      const u = (i * 0.618034 + 0.12 * random() + 1) % 1,
        // Most of them are left around the three pores.
        t = i % 3 ? 0.62 + 0.34 * rng() : 0.08 + 0.7 * rng(),
        way = rng() < 0.7 ? 1 : -1,
        drift = 0.05 * random()
      for (let j = 0; j < 3; j++) {
        const long = 0.05 + 0.13 * rng(),
          lift = 0.12 + 0.75 * rng() ** 2,
          tone = 0.6 + 0.55 * rng(),
          side = u + 0.012 * random(),
          twist = 0.012 * random()
        const at = (x) => {
          const T = min(0.985, max(0.015, t + way * long * x)),
            pt = on(side + drift * x * x + twist * sin(5 * x + i), T),
            out = pt.clone().sub(v(0, core(f, T), 0)).normalize()
          return pt.addScaledVector(out, 0.02 + lift * x * x)
        }
        if (beyond(at(0.5))) continue
        const marks = [0, 1, 2, 3, 4].map((k) => at(k / 4))
        solid(
          (x) => {
            const k = min(3, floor(x * 4))
            return marks[k].clone().lerp(marks[k + 1], x * 4 - k)
          },
          (x) => 0.042 * (1 - 0.75 * x),
          () => shade(b.accent, tone),
          { rows: 4, cols: 3, minCols: 3, minRows: 2, limp: true },
        )
      }
    }
  },
  pomegranate({ f, body, solid, sepal, ring, random, b }) {
    body()
    // The dried calyx stands on the fruit as a tube with six pointed lobes.
    const y = f.top - 0.35,
      skin = mix(b.accent, b.base, 0.35)
    solid((t) => v(0, y + 1.1 * t, 0), (t) => 1.12 - 0.28 * sin(PI * t) + 0.12 * t, (t) => (t > 0.98 ? shade(tones.dry, 0.55) : shade(skin, 1 - 0.1 * t)), { rows: 5, cols: 18, minCols: 10 })
    for (let i = 0; i < 6; i++) {
      const a = f.phase + (i / 6) * tau + 0.1 * random()
      sepal(ring(a, 0.98, y + 0.7), ring(a), 1.2 + 0.2 * random(), 0.6, (t) => shade(mix(skin, tones.dry, 0.25 + 0.75 * t), 0.95), {
        rise: 1.15 + 0.2 * random(),
        curl: -0.35 * random(),
        thick: 0.14,
        cup: 0.35,
        wide: 0.5,
      })
    }
    for (let i = 0; i < 12; i++) {
      const a = i * turn,
        r = 0.6 * sqrt(i / 12)
      solid((t) => ring(a, r + 0.15 * t, y + 1 + 0.65 * t), (t) => 0.035 + 0.05 * t ** 4, () => tones.dry, { rows: 2, cols: 4, minRows: 2, minCols: 3 })
    }
  },
  strawberry({ f, body, solid, stalk, sepal, ring, random, line, rng }) {
    body()
    const y = f.Y.at(-1) - 0.02,
      n = 11
    for (let i = 0; i < n; i++) {
      const a = f.phase + (i / n) * tau + 0.16 * random(),
        inner = i % 2
      sepal(ring(a, 0.12, y + 0.05 * inner), ring(a), (inner ? 0.95 : 1.25) * (1 + 0.25 * random()), inner ? 0.17 : 0.23, (t) => shade(mix(colour('#5d8a2e'), colour('#83ab46'), t), 0.95), {
        rise: 0.22 + 0.3 * rng(),
        curl: -0.35 + 1.25 * rng(),
        sway: 0.4 * random(),
        wide: 0.75,
        thick: 0.028,
        limp: true,
      })
    }
    stalk(line(v(0, y - 0.1, 0), v(0.4 * random(), y + 1.25 + 0.3 * random(), 0.4 * random()), v(0.1, 0, 0.1)), (t) => 0.07 + 0.09 * exp(-12 * t), stalkTint(tones.fresh, tones.green, tones.fresh), { rows: 5, cols: 7 })
  },
  watermelon({ f, body, solid, stalk, random }) {
    body()
    const y = f.Y.at(-1)
    const wild = 0.5 * random()
    stalk(
      (t) => v(1.5 * t * t + 0.3 * sin(5 * t), y - 0.3 + 3.4 * t - 0.8 * t * t, 1.4 * wild * sin(4 * t)),
      (t) => 0.32 + 0.55 * exp(-9 * t) + 0.09 * t ** 5,
      stalkTint(colour('#7f8a4a'), colour('#8d7a4c'), tones.pale),
      { rows: 11, cols: 10, flute: (a, t) => 1 + 0.09 * cos(5 * a + 3 * t) },
    )
  },
  pumpkin({ f, body, solid, stalk, random }) {
    body()
    // A crooked, five-angled stalk whose foot spreads over the skin in short claws.
    const y = f.Y.at(-1),
      lean = v(2.6 * random(), 0, 2.6 * random()),
      twist = 1.6 * random()
    stalk(
      (t) =>
        v(0, y - 0.5 + 8.6 * t, 0)
          .addScaledVector(lean, t * t * 1.25)
          .add(v(0.35 * sin(5 * t + f.phase), 0, 0.35 * cos(4 * t))),
      (t) => 1.05 + 2.1 * exp(-7.5 * t) + 0.42 * t ** 3,
      (t, u) =>
        t > 0.985
          ? tones.pale
          : shade(mix(mix(colour('#a58a4c'), colour('#7c8a55'), min(1, 1.6 * t)), tones.dry, 0.5 * max(0, t - 0.55)), 0.92 + 0.14 * cos(5 * u * tau + twist * t)),
      {
        rows: 14,
        cols: 30,
        minRows: 7,
        minCols: 10,
        flute: (a, t) => 1 + (0.13 + 0.12 * exp(-6 * t)) * cos(5 * (a + twist * t)) + 0.05 * exp(-5 * t) * cos(10 * a + 1),
      },
    )
  },
  butternut({ f, body, solid, stalk, line, random, curve }) {
    body()
    const y = f.Y.at(-1)
    const path = line(v(0, y - 0.3, 0), v(0.6 * random(), y + 2.3 + 0.4 * random(), 0.6 * random()))
    stalk((t) => curve(path(t)), (t) => 0.72 + 0.55 * exp(-6 * t) + 0.16 * t ** 4, stalkTint(colour('#a08a58'), tones.dry, tones.pale), {
      rows: 7,
      cols: 20,
      minCols: 9,
      flute: (a, t) => 1 + 0.12 * cos(5 * a + t),
    })
  },
  tomato({ f, body, solid, stalk, sepal, ring, random, line, rng }) {
    body()
    const y = f.Y.at(-1) + 0.12,
      n = 5 + floor(rng() * 1.4)
    for (let i = 0; i < n; i++) {
      const a = f.phase + (i / n) * tau + 0.2 * random()
      sepal(ring(a, 0.1, y), ring(a), 2.5 * (1 + 0.16 * random()), 0.31, (t) => shade(mix(colour('#4f7429'), colour('#6f9440'), t), 0.95), {
        rise: 0.5 + 0.1 * random(),
        curl: -0.42 + 0.7 * rng(),
        sway: 0.35 * random(),
        wide: 0.62,
        thick: 0.045,
        cup: 0.3,
        rows: 9,
      })
    }
    stalk(line(v(0, y - 0.35, 0), v(0.45 * random(), y + 1.75, 0.45 * random()), v(0.15, 0, 0)), (t) => 0.17 + 0.2 * exp(-9 * t) + 0.08 * exp(-(((t - 0.72) / 0.1) ** 2)), stalkTint(colour('#5d8232'), colour('#6d8a3f'), tones.fresh), { rows: 10, cols: 9 })
  },
  aubergine({ area, f, body, solid, sheet, random, curve, on, b, stem }) {
    body()
    // A thick calyx hugs the shoulder and splits into five points.
    const y = f.Y.at(-1),
      green = b.accent
    const n = 5
    const cap = (u, t) => {
      // T from the stalk out to the points, U round the fruit.
      const x = (u * n) % 1,
        tooth = 1 - abs(2 * x - 1),
        reach = 0.085 + 0.2 * tooth ** 1.25 * (0.8 + 0.35 * sin(5.3 * floor(u * n) + f.phase))
      return 1 - reach * t
    }
    const cols = b.close ? 60 : 40,
      rows = b.close ? 14 : 9
    sheet(
      rows,
      cols,
      (u, t) => {
        // Out along the top face, under the rim and closed inside the fruit.
        if (t === 1) return [curve(v(0, f.top * 0.9, 0)), green]
        const k = min(1, t * 1.25),
          under = max(0, t * 1.25 - 1) * 4
        const at = on(u, cap(u, k)),
          axis = curve(v(0, read2(f, cap(u, k)), 0))
        const out = at.clone().sub(axis)
        if (out.lengthSq() < 1e-6) out.copy(up)
        out.normalize()
        const lift = k < 1 ? 0.2 * (1 - 0.35 * k) : 0.13 * (1 - under * 1.6)
        const pt = at.addScaledVector(out, lift).add(v(0, 0.16 * (1 - k), 0))
        return [pt, shade(mix(green, colour('#7b6a4a'), 0.35 * k ** 6), 0.95)]
      },
      { wrap: true, capped: true, area: area.leaf, minRows: 6, minCols: 20 },
    )
    const lean = 0.7 * random()
    if (stem) solid((t) => curve(v(lean * t * t, y - 0.4 + (0.6 + 4 * stem) * t, 0.9 * sin(1.7 * t) * (f.seed % 2 ? 1 : -1))), (t) => 0.55 + 0.75 * exp(-7 * t) + 0.2 * t ** 4, stalkTint(green, shade(green, 0.8), tones.pale), {
      rows: 9,
      cols: 12,
      flute: (a) => 1 + 0.07 * cos(5 * a),
    })
  },
  pepper({ f, body, solid, stalk, ring, rng, b }) {
    body()
    const y = f.Y.at(-1),
      green = b.accent
    // The calyx fills the hollow and the stalk hooks over.
    solid((t) => v(0, y - 0.25 + 0.75 * t, 0), (t) => 1.3 * sqrt(max(0.02, 1 - t * t * 0.86)), (t) => shade(green, 1.02 - 0.12 * t), { rows: 5, cols: 24, minCols: 12, flute: (a, t) => 1 + 0.1 * cos(5 * a) * (1 - t) })
    const lean = ring(f.phase, 0.7 + 1.1 * rng())
    stalk((t) => v(0, y + 0.3 + 3.2 * t, 0).addScaledVector(lean, t ** 1.8), (t) => 0.46 + 0.35 * exp(-7 * t) + 0.2 * t ** 5, stalkTint(green, shade(green, 1.12), colour('#a9b878')), {
      rows: 9,
      cols: 12,
      flute: (a) => 1 + 0.08 * cos(5 * a + 1),
    })
  },
  cucumber({ f, body, solid, curve, random, stem }) {
    body()
    const y = f.Y.at(-1),
      lean = 0.3 * random()
    if (stem) solid((t) => curve(v(lean * t, y - 0.25 + (0.35 + stem) * t, 0.2 * t)), (t) => 0.3 + 0.2 * exp(-7 * t) + 0.05 * t, stalkTint(colour('#5f7d38'), tones.green, tones.pale), { rows: 5, cols: 10, flute: (a) => 1 + 0.08 * cos(5 * a) })
  },
  courgette({ f, body, solid, curve, random, stem }) {
    body()
    const y = f.Y.at(-1),
      lean = 0.25 * random()
    if (stem) solid((t) => curve(v(lean * t, y - 0.3 + (0.4 + 2.1 * stem) * t, 0.2 * t)), (t) => 0.92 + 0.5 * exp(-6 * t) + 0.12 * t ** 3, stalkTint(colour('#6d8f42'), colour('#7f9c50'), colour('#b9c48a')), {
      rows: 7,
      cols: 25,
      minCols: 11,
      flute: (a) => 1 + 0.13 * cos(5 * a),
    })
    solid((t) => curve(v(0, 0.3 - 0.42 * t, 0)), (t) => 0.55 - 0.1 * t, () => colour('#8c7a4e'), { rows: 2, cols: 9 })
  },
  maize({ f, b, area, body, solid, ring, random, rng, stem, on, beyond }) {
    body()
    // Some kernels bulge out of their row. Each is a lid over its own picture in the skin.
    const count = b.close ? 46 : 30
    for (let i = 0; i < count; i++) {
      const row = (i * 7 + floor(rng() * 3)) % kernelRows,
        j = 5 + floor(rng() * 32)
      const [, middle] = kernelPlace(f, row, j)
      if (middle > 0.9 || middle < 0.1 || beyond(on(...kernelPlace(f, row, j)), -0.3)) continue
      const high = 0.1 + 0.09 * rng(),
        tilt = 0.4 * random()
      const spot = (u, t) => {
        const a = u * tau,
          c = cos(a),
          q = sin(a),
          r = 0.93 * sin(PI * min(1, t)) ** 0.55 * (abs(c) ** 3 + abs(q) ** 3) ** (-1 / 3)
        return kernelPlace(f, row, j, r * c, r * q)
      }
      b.patch(
        7,
        12,
        0,
        (u, t) => {
          const at = spot(u, t),
            pt = on(...at),
            out = pt.clone().sub(v(0, pt.y, 0)).normalize()
          const up = -cos(PI * t),
            lift = up > 0 ? high * up ** 0.6 * (1 + tilt * sin(u * tau) * sin(PI * t)) : 0.12 * up
          return [pt.addScaledVector(out, lift), white]
        },
        {
          wrap: true,
          capped: true,
          minRows: 4,
          minCols: 6,
          uv: (u, t) => {
            const [x, y] = spot(u, t)
            return [area.skin[0] + area.skin[2] * (x - floor(x)), area.skin[1] + area.skin[3] * y]
          },
        },
      )
    }
    if (!stem) return
    // The husk is stripped back from the ear and hangs behind it.
    const husk = colour('#b9c47c'),
      pale = colour('#dfe0ae')
    solid((t) => v(0.15 * sin(3 * t), f.top - 0.5 + 4.6 * t, 0), (t) => 1.25 - 0.4 * sqrt(t), stalkTint(colour('#a5b36a'), colour('#93a35c'), tones.cream), { rows: 5, cols: 12 })
    const n = 7
    for (let i = 0; i < n; i++) {
      const a = f.phase + (i / n) * tau + 0.25 * random(),
        out = ring(a),
        long = (9.5 + 3 * rng()) * (0.4 + 0.6 * stem),
        flare = 0.14 + 0.14 * rng()
      const at = ring(a, 1.25, f.top - 0.3 + 0.12 * i)
      const across = out.clone().cross(up),
        sway = 0.3 * random()
      solid(
        (t) =>
          at
            .clone()
            .addScaledVector(out, long * flare * sin(2.1 * t) * 1.1)
            .addScaledVector(up, long * (t - 0.12 * t * t))
            .addScaledVector(across, long * sway * t * t),
        (t) => (1.35 + 0.5 * sin(PI * t ** 0.7)) * (1 - t ** 3) ** 0.8 + 0.02,
        (t) => shade(mix(pale, husk, min(1, 0.25 + t)), 0.92 + 0.08 * random()),
        { cell: 'leaf', rows: 10, cols: 10, thick: 0.05, cup: -0.5 + 0.35 * rng(), ripple: 0.07, facing: () => out, minRows: 5, minCols: 6, limp: true },
      )
    }
    // Drying silk clings to the tip.
    for (let i = 0; i < 14; i++) {
      const a = i * turn,
        way = ring(a, 0.7 + 1.1 * rng(), -1.3 - 1.6 * rng())
      solid((t) => ring(a, 0.3, 0.4).addScaledVector(way, t).add(v(0.4 * sin(4 * t + i), 0, 0.35 * cos(5 * t + i))), (t) => 0.035 * (1 - 0.6 * t), (t) => mix(colour('#d8b76a'), colour('#7a4424'), t), { rows: 5, cols: 4, minRows: 2, minCols: 3, limp: true })
    }
  },
  carrot(kit) {
    const { f, body, solid, ring, random, rng, curve, b, stem, hairs } = kit
    body()
    // The leaves are cut off just above the crown. What is left is a tight stub.
    const y = f.Y.at(-1) - 0.2,
      n = 7
    if (stem)
      for (let i = 0; i < n; i++) {
        const a = f.phase + i * turn,
          r = 0.36 * sqrt(i / n),
          long = (0.55 + 0.2 * rng() - 0.35 * r) * stem ** 1.5
        const from = ring(a, r, y),
          to = ring(a + 0.3, r * (1 + 0.35 * stem) + 0.03, y + 0.15 + long)
        solid((t) => curve(from.clone().lerp(to, t)), (t) => 0.17 - 0.02 * t, stalkTint(mix(colour('#a9b05a'), b.accent, 0.35), mix(colour('#b9bf6a'), b.accent, 0.4), colour('#c3bf86')), { rows: 4, cols: 8, minCols: 5, minRows: 2 })
      }
    // Fine roots along the body, more of them towards the tip.
    for (let i = 0; i < Math.round(13 * hairs); i++) hair(kit, rng(), 0.06 + 0.8 * rng() ** 1.5, (0.5 + 1.1 * rng()) * (0.7 + 0.3 * hairs), 0.022, shade(colour('#c98f4c'), 0.8 + 0.3 * random()))
  },
  beetroot(kit) {
    const { f, body, solid, ring, random, rng, b, stem, hairs } = kit
    body()
    const y = f.Y.at(-1) - 0.35
    for (let i = 0; i < (stem ? 11 : 0); i++) {
      const a = f.phase + i * turn,
        r = 0.95 * sqrt((i + 0.3) / 11),
        long = (1.6 + 1.5 * rng()) * stem
      const from = ring(a, r, y),
        to = ring(a, r * 1.55 + 0.1, y + long)
      solid(
        (t) => from.clone().lerp(to, t),
        (t) => 0.3 - 0.06 * t,
        (t) => (t > 0.97 ? colour('#a04a58') : shade(mix(b.accent, i % 3 ? colour('#a5243f') : colour('#7a5a3a'), t), 0.95)),
        { rows: 4, cols: 8, minCols: 5, flat: 0.75 },
      )
    }
    for (let i = 0; i < Math.round(12 * hairs); i++) hair(kit, rng(), 0.12 + 0.2 * rng(), 0.8 + 1.6 * rng(), 0.025, colour('#5a3a33'))
  },
  onion({ f, body, solid, ring, rng, hairs }) {
    body()
    // A tuft of dry roots under the base plate, and frayed ends of the neck.
    for (let i = 0; i < Math.round(26 * hairs); i++) {
      const a = i * turn,
        r = 0.62 * sqrt(i / 26),
        way = ring(a, 0.45 + 0.75 * rng(), -0.12 - 0.12 * rng())
      solid((t) => ring(a, r, 0.38 - 0.06 * r).addScaledVector(way, t).add(v(0, -0.18 * sin(PI * t), 0)), (t) => 0.036 * (1 - 0.7 * t), () => shade(tones.pale, 0.7 + 0.4 * rng()), { rows: 4, cols: 4, minRows: 2, minCols: 3, limp: true })
    }
    for (let i = 0; i < 7; i++) {
      const a = i * turn + f.phase,
        long = 0.75 + 0.7 * rng()
      solid((t) => ring(a, 0.36 - 0.06 * t, f.top - 0.6 + long * t).add(v(0.1 * sin(6 * t + i), 0, 0.08 * cos(5 * t + i))), (t) => 0.24 * (1 - 0.8 * t), () => shade(colour('#b98a4e'), 0.8 + 0.3 * rng()), { rows: 5, cols: 6, cell: 'leaf', thick: 0.035, facing: () => ring(a), minCols: 4, minRows: 3 })
    }
  },
  garlic({ f, body, solid, ring, rng }) {
    body()
    for (let i = 0; i < 24; i++) {
      const a = i * turn,
        r = 0.75 * sqrt(i / 24)
      solid((t) => ring(a, r + 0.22 * t, 0.42 - 0.32 * t), (t) => 0.045 * (1 - 0.4 * t), () => shade(tones.dry, 0.8 + 0.5 * rng()), { rows: 2, cols: 4, minRows: 2, minCols: 3, limp: true })
    }
  },
  finger({ f, body, solid, curve }) {
    body()
    // The neck was broken from its crown.
    const y = f.Y.at(-1)
    solid((t) => curve(v(0, y - 0.25 + 0.42 * t, 0)), (t) => 0.62 + 0.1 * t, (t) => (t > 0.9 ? shade(tones.dark, 1.2) : mix(colour('#a8963c'), colour('#5d4a28'), t)), { rows: 3, cols: 12, minCols: 6, flute: (a) => 1 + 0.07 * cos(5 * a) + 0.05 * cos(3 * a + 1) })
  },
  kiwi({ f, body, solid, ring, rng, random }) {
    body()
    // A corky button at one end, the dried flower at the other.
    const top = f.Y.at(-1),
      foot = f.Y[0]
    solid((t) => v(0, top - 0.15 + 0.28 * t, 0), (t) => 0.42 - 0.1 * t, (t) => shade(tones.dry, 1.05 - 0.3 * t), { rows: 3, cols: 12, minCols: 6, flute: (a) => 1 + 0.12 * cos(5 * a) })
    for (let i = 0; i < 16; i++) {
      const a = i * turn,
        r = 0.34 * sqrt(i / 16),
        long = 0.22 + 0.2 * rng(),
        way = 0.22 * random()
      solid((t) => ring(a + way * t, r + 0.12 * t, foot + 0.12 - long * t), (t) => 0.045 * (1 - 0.5 * t), () => shade(tones.dark, 1.1 + 0.6 * rng()), { rows: 2, cols: 4, minRows: 2, minCols: 3, limp: true })
    }
  },
  dragon({ f, b, body, solid, sheet, area, on, random, rng, stem }) {
    body()
    // Fleshy bracts grow out of the skin on a spiral, longest near the crown.
    const n = 27,
      pink = b.base,
      green = b.accent
    for (let i = 0; i < n; i++) {
      const k = (i + 0.5) / n,
        u0 = (i * 0.618034 + f.phase) % 1,
        t0 = 0.12 + 0.82 * k,
        long = (2 + 2.4 * k ** 1.5) * (1 + 0.2 * random()) * (0.4 + 0.6 * stem),
        half = 0.15 + 0.05 * sin(PI * k),
        lift = 0.16 + 0.4 * k + 0.14 * rng(),
        curl = 0.5 * random()
      const root = on(u0, t0),
        axis = v(0, core(f, t0), 0)
      const out = root.clone().sub(axis).setY(0).normalize(),
        across = out.clone().cross(up)
      const along = on(u0, min(0.99, t0 + 0.05)).sub(root).normalize()
      sheet(
        8,
        14,
        (u, t) => {
          // There on the outer face and back on the inner one.
          // The first and the last ring close to a point.
          const face = t < 1e-6 || t > 1 - 1e-6 ? 0 : u < 0.5 ? 1 : -1,
            x = face > 0 ? 1 - 4 * u : face && 4 * u - 3,
            w = half * f.wide * 2.1 * (1 - t) ** 0.75 * (1 + 0.25 * t)
          const thick = 0.17 * (1 - t) ** 0.6 * (1 - x ** 4) + 0.012
          const pt = root
            .clone()
            .addScaledVector(across, x * w)
            .addScaledVector(along, long * (t - 0.12))
            .addScaledVector(out, lift * long * t * t * 0.9 - 0.4 * x * x * (1 - t) - 0.04 - 0.4 * (1 - t) ** 4 + 0.12 * curl * t + face * thick * 0.5)
          return [pt, shade(mix(pink, green, min(1, max(0, t * 1.5 - 0.3))), 0.95 + 0.1 * t)]
        },
        { wrap: true, capped: true, area: area.leaf, minRows: 3, minCols: 6 },
      )
    }
    const y = f.Y.at(-1)
    solid((t) => v(0, y - 0.3 + 0.7 * t, 0), (t) => 0.55 - 0.15 * t, stalkTint(green, shade(green, 0.8), tones.dry), { rows: 3, cols: 10, minCols: 6 })
  },
  lychee({ f, body, stalk, line, random }) {
    body()
    const y = f.Y.at(-1)
    stalk(line(v(0, y - 0.1, 0), v(0.15 * random(), y + 0.5, 0.15 * random())), (t) => 0.13 - 0.02 * t, stalkTint(tones.dry, tones.wood, tones.dark), { rows: 3, cols: 8 })
  },
  fig({ f, body, stalk, line, random }) {
    body()
    const y = f.Y.at(-1)
    stalk(line(v(0, y - 0.25, 0), v(0.3 * random(), y + 0.65, 0.3 * random())), (t) => 0.4 - 0.08 * t, stalkTint(colour('#6d6a45'), tones.green, tones.cream), { rows: 4, cols: 10, minCols: 5 })
  },
  grapes({ f, b, body, solid, random, rng, ring }) {
    // Berries press together round a forked stalk, in rings that narrow to the tip.
    const { p } = b,
      long = 15 * p.length,
      wide = 3.4 * p.girth,
      n = Math.round((b.close ? 84 : 74) * min(1.6, p.length * p.girth))
    const spots = []
    for (let i = 0; i < n; i++) {
      const k = (i + 0.5) / n,
        y = long * (1 - k) ** 0.9,
        full = wide * min(1, 0.3 + 1.15 * (y / long)) * (y / long > 0.88 ? 0.72 : 1) * (0.94 + 0.12 * rng() * p.bumps),
        a = f.phase + i * turn
      spots.push(ring(a, full * (i % 4 === 3 ? 0.45 : 1), y).add(v(0.25 * random(), 0.25 * random(), 0.25 * random())))
    }
    // Push berries apart until they only touch.
    const size = spots.map(() => 0.88 + 0.2 * rng())
    for (let pass = 0; pass < 24; pass++)
      for (let i = 0; i < n; i++)
        for (let j = i + 1; j < n; j++) {
          const gap = spots[i].distanceTo(spots[j]),
            want = 0.9 * (size[i] + size[j])
          if (gap >= want || gap < 1e-6) continue
          const way = spots[j].clone().sub(spots[i]).multiplyScalar((0.5 * (want - gap)) / gap)
          spots[i].sub(way)
          spots[j].add(way)
        }
    const wood = stalkTint(colour('#8a8a45'), tones.wood, tones.dark)
    solid((t) => v(0.3 * sin(4 * t), -0.5 + (long + 3.2) * t, 0.25 * sin(3 * t + 1)), (t) => 0.11 + 0.12 * t, wood, { rows: 12, cols: 7, minCols: 4, minRows: 5 })
    const q = new Quaternion()
    for (let i = 0; i < n; i++) {
      const at = spots[i],
        root = v(0, min(long + 0.6, at.y + 1.1), 0)
      const out = at.clone().sub(root).normalize()
      solid((t) => root.clone().lerp(at, 0.95 * t), (t) => 0.05 + 0.05 * t ** 6, wood, { rows: 2, cols: 4, minRows: 2, minCols: 3 })
      q.setFromUnitVectors(up, out.negate())
      const mine = q.clone(),
        middle = f.top / 2,
        tone = 0.86 + 0.24 * rng(),
        shift = i * 0.381966
      body((pt) => pt.setY(pt.y - middle).multiplyScalar(size[i]).applyQuaternion(mine).add(at), { turned: shift, tint: () => shade(white, tone) })
    }
  },
  chilli({ f, body, solid, stalk, curve, random, b }) {
    body()
    const y = f.Y.at(-1),
      green = b.accent,
      lean = 0.9 * random()
    solid((t) => curve(v(0, y - 0.28 + 0.5 * t, 0)), (t) => 0.86 * sqrt(max(0.03, 1 - 0.8 * t * t)) * min(1, 0.92 + t), (t) => shade(green, 1.05 - 0.15 * t), { rows: 5, cols: 16, minCols: 8, flute: (a) => 1 + 0.05 * cos(5 * a) })
    stalk((t) => curve(v(lean * t * t, y + 0.1 + 2.6 * t, 0.5 * t * t)), (t) => 0.17 + 0.16 * exp(-8 * t) + 0.07 * t ** 5, stalkTint(green, shade(green, 1.15), tones.fresh), { rows: 8, cols: 9, minCols: 5 })
  },
  beanpod({ f, b, body, solid, stalk, curve }) {
    body()
    const y = f.Y.at(-1),
      green = b.base
    solid((t) => curve(v(0, y - 0.12 + 0.3 * t, 0)), (t) => 0.24 - 0.09 * t, () => shade(green, 0.95), { rows: 3, cols: 9, minCols: 5 })
    stalk((t) => curve(v(0.12 * t * t, y + 0.1 + 0.75 * t, 0)), (t) => 0.09 + 0.02 * t, stalkTint(green, shade(green, 1.15), tones.fresh), { rows: 4, cols: 7 })
    // The withered style keeps a hook at the end.
    solid((t) => curve(v(0.2 * t * t, 0.1 - 0.55 * t, 0)), (t) => 0.05 * (1 - 0.7 * t), (t) => mix(green, tones.dry, t), { rows: 4, cols: 5, minCols: 3, minRows: 2 })
  },
  leek({ f, b, area, body, solid, sheet, ring, random, rng, hairs, curve }) {
    body()
    for (let i = 0; i < Math.round(40 * hairs); i++) {
      const a = i * turn,
        r = 1.1 * sqrt(((i * 7) % 40) / 40),
        long = 0.9 + 1.5 * rng(),
        way = ring(a + 0.5 * random(), 0.3 + 0.5 * rng(), -1).normalize(),
        sway = 0.35 * random()
      solid((t) => ring(a, r, 0.42).addScaledVector(way, long * t).add(v(sway * sin(4 * t), 0, sway * cos(3 * t) - sway)), (t) => 0.045 * (1 - 0.6 * t), () => shade(tones.pale, 0.85 + 0.3 * rng()), { rows: 5, cols: 4, minRows: 2, minCols: 3, limp: true })
    }
    // Flat leaves leave the shaft in turn on two sides. The knife took their ends.
    const leaves = 8,
      deep = b.accent,
      pale = colour('#c9d6a0'),
      y = f.top - 4.5
    for (let i = 0; i < leaves; i++) {
      const k = i / (leaves - 1),
        side = i % 2 ? 1 : -1,
        long = 12.5 - 3.5 * k + 1.5 * random(),
        flare = side * (0.5 - 0.36 * k),
        open = 1.98 * (1 - 0.72 * k),
        phase = rng() * 9,
        start = y + 3.4 * k
      sheet(
        16,
        18,
        (u, t) => {
          // The first and the last ring close to a point.
          const face = t < 1e-6 || t > 1 - 1e-6 ? 0 : u < 0.5 ? 1 : -1,
            x = face > 0 ? 1 - 4 * u : face && 4 * u - 3,
            // A folded sheath at the shaft that opens into a flat blade.
            flat = min(1, t * 2.1) ** 1.3,
            hug = 1.35 * (1 - 0.72 * flat)
          const lat = x * hug,
            wide = open * (1 + 0.5 * flat)
          const px = side * open * cos(lat) * (1 - 0.35 * flat) + long * flare * t * t + side * 0.3 * flat,
            pz = wide * (sin(lat) * (1 - flat) + flat * x * 1.25) + 0.12 * flat * sin(9 * t + 3 * x + phase)
          const pt = v(px + face * 0.045 * (1 - x ** 6), start + long * (t - 0.06 * t * t) + 0.5 * sin(3 * x + phase) * flat * t, pz)
          return [curve(pt), shade(mix(pale, deep, min(1, 0.1 + 1.7 * t)), (face * side > 0 ? 1 : 0.84) * (0.92 + 0.12 * sin(phase)))]
        },
        { wrap: true, capped: true, area: area.leaf, minRows: 6, minCols: 8 },
      )
    }
  },
  mushroom({ body }) {
    body()
  },
  cabbage(o) {
    cabbage(o)
  },
  broccoli(o) {
    broccoli(o)
  },
  potato({ body }) {
    body()
  },
}
const read2 = (f, t) => f.Y[Math.round(min(1, max(0, t)) * (f.Y.length - 1))]

// The green or dried star on which a citrus fruit hung.
function button({ solid, ring, random }, f, size) {
  const y = f.Y.at(-1)
  solid(
    (t) => v(0, y - 0.12 + (0.28 * t * size) / 0.4, 0),
    (t) => size * (1.02 - 0.42 * t),
    (t) => (t > 0.97 ? colour('#a08a5a') : mix(colour('#8a9a4c'), colour('#75703c'), t)),
    { rows: 3, cols: 20, minCols: 10, flute: (a, t) => 1 + 0.2 * (1 - t) * cos(5 * a) },
  )
}
// Withered sepals and stamens in the eye of an apple or pear.
function remnants({ f, sepal, ring, random }, n, r, long, tint) {
  const y = f.Y[0]
  for (let i = 0; i < n; i++) {
    const a = f.phase + (i / n) * tau
    sepal(ring(a, r, y + 0.12), ring(a), long * (1 + 0.2 * random()), 0.17, () => tint, { rise: -1.1, curl: 0.5 * random(), lean: up, rows: 4, cols: 5, thick: 0.03, minRows: 2 })
  }
}
// A fine side root that lies along the skin.
function hair({ solid, on, curve, random }, u, t, long, r, tint) {
  const at = on(u, t),
    out = at.clone().sub(curve(v(0, at.y, 0)))
  out.normalize()
  const way = out.clone().add(v(0.7 * random(), -0.9 + 0.4 * random(), 0.7 * random())).normalize()
  solid((s) => at.clone().addScaledVector(way, long * (s - 0.08)).add(v(0.12 * sin(5 * s), 0, 0.12 * cos(4 * s) - 0.12)), (s) => r * (1.5 - 1.2 * s), () => tint, { rows: 4, cols: 4, minRows: 2, minCols: 3, limp: true })
}

function cabbage({ area, f, b, body, solid, sheet, random, rng }) {
  // Leaves wrap a core that is never seen. Each covers a good third of the head,
  // and the last ones out are larger, darker and open at the rim.
  const core = colour('#dbe3b4')
  body((pt) => pt.multiplyScalar(f.cut ? 0.985 : 0.9).add(v(0, f.cut ? 0.2 : 0.8, 0)), { tint: () => core })
  const R = f.wide,
    centre = v(0, f.top / 2 + 0.2, 0)
  const layers = b.close ? 15 : 13
  for (let i = 0; i < layers; i++) {
    const k = i / (layers - 1),
      a = f.phase + i * turn,
      open = (max(0, k - 0.6) / 0.4) * (0.7 + 0.4 * rng())
    const tip = 2.62 - 0.95 * k + 0.12 * random(),
      half = 1.02 + 0.06 * k + 0.1 * rng(),
      r = R * (0.93 + 0.16 * k),
      phase = rng() * 9
    const tint = mix(colour('#eef0cf'), b.base, min(1, 0.15 + 1.1 * k))
    const deep = mix(tint, b.accent, 0.75 * open)
    const cols = b.close ? 34 : 24,
      rows = b.close ? 22 : 15
    const at = (x, s) => {
      // S climbs from the stalk over the head, X crosses the leaf.
      const wide = half * max(0, 1 - abs(2 * s - 1) ** 2.5) ** 0.5 * (1.04 - 0.12 * s + 0.05 * sin(7 * s + 3 * Math.sign(x) + phase))
      const lat = -1.42 + tip * s,
        lon = x * wide
      // Points on the ball at the head's own latitude, turned from the midrib.
      const p = v(cos(lon) * cos(lat), sin(lat), sin(lon))
      const q = v(p.x, p.y, p.z).normalize()
      const edge = min(1, hypot(x * x * abs(x) * sin(PI * s) ** 0.5, s ** 5))
      const lift =
        r *
        (1 +
          edge * min(1, 3 * s) * (0.008 * sin(9 * s + 7 * x + phase) + open * (0.04 * sin(15 * s + 3 * x + phase) + 0.018 * sin(31 * s - 9 * x + 2 * phase))) +
          open ** 1.3 * 0.32 * edge * (0.85 + 0.1 * sin(6 * s + 5 * x + phase)) +
          0.012 * exp(-((x / 0.05) ** 2)) * (1 - s) +
          0.05 * k * max(0, 1 - 2.5 * s))
      return q.multiplyScalar(lift).applyAxisAngle(up, a).add(centre)
    }
    const h = 0.14
    sheet(
      rows,
      cols,
      (u, t) => {
        // One face from edge to edge, then back along the other.
        const face = u < 0.5 ? 1 : -1,
          x = face > 0 ? u * 4 - 1 : 3 - u * 4,
          // Rows gather at both ends, where the outline turns.
          s = 0.5 - 0.5 * cos(PI * t)
        const X = t === 0 || t === 1 ? 0 : x
        const p = at(X, s),
          n = p.clone().sub(centre).normalize()
        const rim = 1 - max(abs(x), 0) ** 8
        if (t > 0 && t < 1) p.addScaledVector(n, face * h * 0.5 * rim + (face > 0 ? 0.3 * exp(-((x / 0.09) ** 2)) * (1 - s) ** 1.5 : 0))
        return [p, shade(mix(deep, tones.cream, 0.45 * exp(-((x / 0.12) ** 2)) * (1 - s)), (0.8 + 0.24 * min(1, s * 2)) * (face > 0 ? 1 : 0.86))]
      },
      { wrap: true, capped: true, area: area.skin, minRows: 8, minCols: 14 },
    )
  }
  solid((t) => v(0, 1.5 - 1.7 * t, 0), () => 1.55, (t) => (t > 0.95 ? tones.cream : colour('#cdd6a4')), { rows: 3, cols: 14 })
}

function broccoli({ f, b, body, solid, random, rng, ring }) {
  const stem = colour('#a3bb78'),
    pale = colour('#c3cf9c')
  const high = 7.4
  solid(
    (t) => v(0.35 * sin(2 * t), high * t, 0.2 * t),
    (t) => 1.5 + 0.12 * cos(5 * t) + 0.9 * max(0, t - 0.4) ** 1.3,
    (t) => (t < 0.02 ? tones.cream : shade(mix(pale, stem, t), 0.98)),
    { rows: 9, cols: 20, minCols: 10, minRows: 5, flute: (a, t) => 1 + 0.06 * cos(4 * a + 1) + 0.13 * t * cos(6 * a + 2) },
  )
  // Clusters of all sizes on forked branches. The crown is flat and wide, with gaps between them.
  const n = 21,
    { bumps } = b.p
  for (let i = 0; i < n; i++) {
    const k = sqrt((i + 0.3) / n),
      a = f.phase + i * turn + 0.22 * random() * bumps
    const lat = 1.62 * k,
      out = ring(a, sin(lat), cos(lat))
    const at = v(0, 6.3, 0)
      .add(ring(a, 6 * sin(lat) * (1 + 0.07 * random() * bumps)))
      .add(v(0, 5 * cos(lat) + 0.4 * random() * bumps, 0))
    const size = (i % 3 === 2 ? 0.58 : 0.82) + 0.22 * rng()
    const from = v(0, 3.4 + 2.6 * (1 - k), 0).addScaledVector(ring(a), 0.8)
    solid(
      (t) => from.clone().lerp(at, t).add(v(0, -1.1 * k * sin(PI * t), 0)),
      (t) => 0.5 + 0.25 * exp(-5 * t) + 0.55 * t ** 3,
      (t) => shade(mix(stem, colour('#86a45c'), t), 0.86 + 0.14 * (1 - t)),
      { rows: 5, cols: 9, minRows: 3, minCols: 5 },
    )
    const q = new Quaternion().setFromUnitVectors(up, out.clone().addScaledVector(up, 0.55).normalize())
    const roll = new Quaternion().setFromAxisAngle(up, rng() * tau)
    // Each cluster is a cushion of small round heads.
    const heads = Array.from({ length: 34 }, (_, j) => {
      const y = 1 - (j + 0.5) / 26,
        r = sqrt(max(0, 1 - y * y)),
        h = j * turn + i
      return [cos(h) * r, y, sin(h) * r, 0.33 + 0.12 * rng(), 0.9 + 0.2 * rng()]
    })
    const tone = 0.9 + 0.2 * rng()
    let depth = 0
    body(
      (pt) => {
        const x = pt.x / 3,
          y = (pt.y - 1.7) / 1.7,
          z = pt.z / 3,
          l = hypot(x, y, z) || 1
        let lift = 0
        for (const [hx, hy, hz, w, tall] of heads) {
          const d = hypot(x / l - hx, y / l - hy, z / l - hz) / w
          if (d < 1) lift = max(lift, tall * sqrt(1 - d * d))
        }
        depth = lift
        const under = y < 0 ? 0.5 : 1
        const grow = size * (0.8 + 0.24 * lift * under)
        return v((x / l) * 2.35, (y / l) * (y < 0 ? 0.9 : 1.75), (z / l) * 2.35).multiplyScalar(grow).applyQuaternion(roll).applyQuaternion(q).add(at)
      },
      { tint: (u, t) => shade(white, tone * (0.46 + 0.56 * min(1, t * 1.7)) * (0.62 + 0.42 * depth)) },
    )
  }
}

// Turn the finished piece until its weight rests over the points that carry it, then
// press the underside a little flat. A round fruit comes to lie on its heavier side.
function settle(batch, f, loose) {
  const { pos, idx, count, triangles } = batch,
    { shape } = f
  const centre = new Vector3(),
    [a, b, c, n] = [v(), v(), v(), v()]
  let volume = 0
  for (let i = 0; i < triangles * 3; i += 3) {
    a.fromArray(pos, idx[i] * 3)
    b.fromArray(pos, idx[i + 1] * 3)
    c.fromArray(pos, idx[i + 2] * 3)
    const part = a.dot(n.copy(b).cross(c))
    volume += part
    centre.addScaledVector(a.add(b).add(c), part / 4)
  }
  centre.divideScalar(volume)
  const limp = new Uint8Array(count)
  for (const [from, to] of loose) limp.fill(1, from, to)
  const pose = new Quaternion(),
    step = new Quaternion(),
    axis = new Vector3()
  // Laid down, the side at U = 0.5 faces the ground.
  const { cut } = f
  if (cut?.kind === 'half') pose.set(-Math.SQRT1_2, 0, 0, Math.SQRT1_2)
  else if (cut?.kind === 'wedge') pose.setFromAxisAngle(axis.set(0, 1, 0), PI / 2 - cut.around * PI).premultiply(step.set(-Math.SQRT1_2, 0, 0, Math.SQRT1_2))
  else if (cut?.kind === 'slice') pose.identity()
  // On its side, with the bend level.
  else if (shape.lie === 2) pose.set(-0.5, -0.5, -0.5, 0.5)
  else if (shape.lie) pose.set(Math.SQRT1_2, Math.SQRT1_2, 0, 0)
  else if (shape.tip && !cut) pose.setFromAxisAngle(axis.set(1, 0, 0.7 * sin(f.phase)).normalize(), shape.tip * (0.35 + 0.65 * abs(sin(7 * f.phase))))
  const point = v()
  const lowest = () => {
    // The world's down seen from the fruit.
    const d = v(0, -1, 0).applyQuaternion(pose.clone().invert())
    let best = -Infinity,
      at = 0
    for (let i = 0; i < count * 3; i += 3) {
      if (limp[i / 3]) continue
      const k = d.x * pos[i] + d.y * pos[i + 1] + d.z * pos[i + 2]
      if (k > best) {
        best = k
        at = i
      }
    }
    return point.fromArray(pos, at).sub(centre).applyQuaternion(pose)
  }
  if (!shape.upright)
    for (let i = 0; i < 90; i++) {
      const p = lowest(),
        off = hypot(p.x, p.z)
      if (off < 1e-4) break
      axis.set(-p.z / off, 0, p.x / off)
      pose.premultiply(step.setFromAxisAngle(axis, min((0.6 * off) / f.wide, 0.16 * 0.95 ** i)))
    }
  const ground = lowest().y,
    soft = (0.014 * f.wide) / (shape.firm ?? 1)
  for (let i = 0; i < count * 3; i += 3) {
    point.fromArray(pos, i).sub(centre).applyQuaternion(pose)
    const h = point.y - ground - soft
    pos[i] = point.x
    pos[i + 1] = (h + sqrt(h * h + (soft * 0.35) ** 2)) / 2
    pos[i + 2] = point.z
  }
}
