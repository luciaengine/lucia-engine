import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, origin, clamp } from './brush.js'
import { cactusCoat, skinTint, skinUV } from './cactus-skin.js'
import { pleated, areoles, spines, needle, strand, corolla, trumpet, pulp } from './organs.js'
const { sin, cos, sqrt, abs, max, min, round } = Math
export function cactus(b) {
  const {
    patch,
    sweep,
    stem,
    bead,
    bloom,
    base,
    accent,
    close,
    rng,
    random,
    varied,
    phase,
    m: { form: f, width: w, count },
  } = b
  const straw = colour('#eed499')
  if (['pear', 'ears', 'beavertail', 'galapageia'].includes(f)) {
    const woody = f === 'galapageia'
    const flowers = f === 'beavertail',
      ears = f === 'ears'
    const coat = cactusCoat(b.m),
      tinted = skinTint(b.p, coat),
      foot = coat.foot * (0.4 + 1.5 * b.p.weathering)
    function pad(pt, a, tilt, size, depth) {
      const axis = polar(a, sin(tilt), cos(tilt)),
        side = polar(a, cos(tilt), -sin(tilt)),
        face = polar(a + pi / 2)
      const radius = w * size,
        h = (flowers ? 0.29 : 0.245) * size,
        c = varied(base)
      const center = shift(pt, axis, h * 0.82)
      // Rows of areoles lie 0.318 apart, or 0.2 on the dense coat. Two rows make
      // one gap of the skin. Each pad shows another part of it.
      const pitch = ears ? 0.4 : 0.636,
        first = 40 + Math.floor(abs(sin(a * 57 + size * 91)) * coat.period)
      const lump = a * 9 + size * 37
      function surface(t, u) {
        const z = sin(t),
          r = radius * cos(t) * (1 + 0.17 * z) * (1 + 0.025 * sin(2 * u + 2.6 * z + lump) + 0.02 * sin(3 * u - 4 * z + lump))
        return shift(center, axis, h * z)
          .addScaledVector(side, r * cos(u))
          .addScaledVector(face, r * 0.235 * sin(u))
      }
      patch(
        close ? 20 : 12,
        close ? 28 : 16,
        3,
        (u, t) => {
          const pt = surface((t - 0.5) * 3.135, u * tau)
          const cork = clamp(1.1 - pt.y / foot + 0.25 * sin(5 * tau * u + 11 * pt.y)) * min(1, 2.5 * b.p.weathering)
          return [pt, tinted(c, 0.82 + 0.18 * t, 0.8 * cork)]
        },
        {
          wrap: true,
          minRows: 5,
          minCols: 6,
          uv: (u, t) => skinUV(coat, first + ((t - 0.5) * 3.135) / pitch, u),
        },
      )
      b.thorns(() => {
        if (ears) {
          // Tight diagonal rows of soft golden glochid tufts.
          const gold = colour('#f0cf62')
          for (let j = -6; j <= 6; j++)
            for (let k = 0; k < 18; k++) {
              const theta = ((k + 0.5 * (j & 1)) * tau) / 18
              const at = surface(j * 0.2, theta),
                out = shift(face.clone().multiplyScalar(Math.sign(sin(theta)) || 1), side, 0.5 * cos(theta)).normalize()
              for (let i = 0; i < (close ? 5 : 3); i++) {
                const q = i * 2.1 + k + j,
                  dir = shift(shift(out, side, 0.75 * cos(q)), axis, 0.75 * sin(q)).normalize()
                needle(b, shift(at, dir, -radius * 0.012), dir, radius * 0.12, radius * 0.085, varied(gold), { fine: i > 0 })
              }
            }
        } else
        for (let j = -3; j <= 3; j++)
          for (let k = 0; k < 10; k++) {
            const theta = ((k + 0.5 * (j & 1)) * tau) / 10,
              at = surface(j * 0.318, theta)
            bead(at, radius * 0.028, radius * 0.038, straw, {
              cols: 4,
              rows: 3,
              fine: true,
            })
          }
      })
      if (depth) {
        for (const sign of [-1, 1]) {
          if (depth === 1 && rng() < 0.3) continue
          pad(
            surface(0.91 + rng() * 0.2, sign === 1 ? 0 : pi),
            a + random() * 0.58,
            tilt * 0.49 + sign * (0.36 + 0.34 * rng()),
            size * 0.79,
            depth - 1,
          )
        }
      } else if (woody) {
        if (rng() < 0.38)
          bloom(surface(1.49, 0), radius * 0.384, accent, 9, 1, 0.617, { axis, small: true })
      } else if (flowers || (!ears && rng() > 0.33)) {
        const head = surface(1.48, 0)
        if (flowers) bloom(head, radius * 0.7, accent, 10, 2, 0.53, { axis })
        else bead(head, radius * 0.26, radius * 0.43, accent, { axis })
      }
    }
    if (woody) {
      const bark = colour('#76513b')
      const trunk = (t) => polar(phase, 0.051 * sin(4 * t), 1.26 * t)
      sweep(trunk, (t) => 0.162 - 0.067 * t, bark, {
        rows: 17,
        cols: 23,
        minRows: 7,
        minCols: 9,
        paint: (t, a, c) =>
          shade(c, 0.764 + 0.216 * sin(19 * a + 1.75 * sin(t * 9)) + 0.183 * cos(31 * t + 3 * a)),
      })
      for (let i = 0; i < count; i++) {
        const a = phase + i * turn,
          t = (i + 0.5) / count
        const at = trunk(0.631 + 0.369 * t),
          tip = at.clone().add(polar(a, 0.353 * (1 - t), 0.194))
        stem(at, tip, 0.081, 0.059, bark)
        pad(tip, a, 0.946 - 0.874 * t, 0.963, 2)
      }
      return
    }
    for (let i = 0; i < (ears ? 1 : 3); i++)
      pad(origin, phase + i * turn, i ? 0.76 : 0.05, 1 - i * 0.11, ears ? 2 : flowers ? 1 : 2)
    return
  }
  if (['barrel', 'fishhook', 'globose', 'melocactus'].includes(f)) return globe(b)
  if (f === 'finger') return cushion(b)
  columnar(b)
}

// Barrel cacti. Sharp ribs carry overlapping spines on their crests.
function globe(b) {
  const coat = cactusCoat(b.m)
  const { base, accent, close, rng, random, varied, phase, m } = b
  const { form: f, width: w } = m
  const golden = f === 'barrel',
    hooked = f === 'fishhook',
    lily = f === 'globose',
    melo = f === 'melocactus'
  const body = lily ? 0.72 : 1
  const path = (t) => v(0, body * (0.5 - 0.5 * cos(t * pi)), 0)
  const spine = colour(golden ? '#f6cd4b' : hooked ? '#b5533a' : lily ? '#a5825a' : '#c9a273')
  const pale = colour(golden ? '#ffe9a0' : hooked ? '#d9b08c' : '#e8dcc0')
  const lines = pleated(b, path, (t) => w * max(0.02, sin(pi * t)) ** 0.66, varied(base), coat, {
    depth: golden ? 0.17 : lily ? 0.13 : 0.2,
    rows: golden ? 22 : 24,
    warp: 0.018,
  })
  const width = w * (golden ? 0.022 : 0.017)
  b.thorns(() =>
    areoles(
      lines,
      golden ? 16 : hooked ? 13 : 11,
      (a) => {
        if (golden) {
          const long = w * (0.2 + 0.06 * a.t)
          spines(b, a, close ? 11 : 8, long, width, spine, { lean: 0.55, spin: a.j })
          needle(b, a.pt, shift(a.out, a.along, -0.45).normalize(), long * 1.15, width * 1.4, pale, { fine: false, across: a.side })
        } else if (hooked) {
          spines(b, a, close ? 10 : 6, w * 0.17, width * 0.8, pale, { lean: 0.35, spin: a.j })
          // The heavy central spine turns back on itself at the tip.
          const reach = w * (0.24 + 0.05 * random())
          strand(
            b,
            (t) => shift(a.pt, a.out, reach * sin(t * 2.3)).addScaledVector(a.along, reach * (0.38 * t - 0.62 * t ** 4)),
            w * 0.034,
            varied(spine),
            { rows: 4, side: a.side, fine: false },
          )
        } else spines(b, a, close ? 9 : lily ? 5 : 6, w * (lily ? 0.09 : 0.2), width * (lily ? 0.8 : 1.25), spine, { lean: 0.6, spin: a.j })
      },
      0.1,
      lily ? 0.92 : 0.955,
    ),
  )
  if (melo) {
    // A felted white cylinder, crossed by dense red-brown bristles.
    const wool = colour('#efe3d2'),
      top = 0.95,
      h = 0.3
    b.sweep(
      (t) => v(0, top + h * (t < 0.7 ? t / 0.7 : 1), 0),
      (t) => w * 0.42 * (t < 0.7 ? 1 : sqrt(max(0.0004, 1 - ((t - 0.7) / 0.3) ** 2))),
      wool,
      { rows: 10, cols: 20, minRows: 6, minCols: 10, tile: 3, paint: (t, a, c) => shade(mix(c, accent, 0.18 + 0.2 * (0.5 + 0.5 * sin(9 * a + 23 * t))), 0.74 + 0.3 * t) },
    )
    for (let i = 0; i < 420; i++) {
      const t = i / 420,
        a = i * turn,
        side = t < 0.62
      const pt = side ? polar(a, w * 0.415, top + h * (t / 0.62)) : polar(a, w * 0.41 * sqrt((t - 0.62) / 0.38), top + h)
      const dir = side ? polar(a, 0.9, 0.55).normalize() : polar(a, 0.5 * sqrt((t - 0.62) / 0.38), 1).normalize()
      const bristle = () => needle(b, pt, dir, w * (0.075 + 0.04 * rng()), w * 0.02, varied(mix(accent, colour('#8e3a26'), rng() * 0.6)), { fine: i % 3 !== 0 })
      if ((i * 0.7548776662) % 1 < 0.35) bristle()
      else b.thorns(bristle)
    }
    for (let i = 0; i < 9; i++) {
      const a = phase + i * turn,
        at = polar(a, w * 0.3 * sqrt((i + 0.5) / 9), top + h * 0.98)
      trumpet(b, at, polar(a, 0.25, 1).normalize(), w * 0.17, w * 0.035, colour('#e85a94'), { rows: 4, cols: 6 })
    }
    return
  }
  if (golden || hooked) {
    // Young areoles form a felted crown.
    const felt = golden ? pale : colour('#e3c79f')
    for (let i = 0; i < 90; i++) {
      const r = sqrt(i / 90),
        a = i * turn
      needle(b, polar(a, w * 0.24 * r, 1 - 0.012 * r), polar(a, 0.75 * r, 1).normalize(), w * 0.1, w * 0.045, varied(felt), { fine: i % 2 === 1 })
    }
  }
  if (golden) return
  for (let i = 0; i < (lily ? 3 : 7); i++) {
    const a = i * (lily ? 2.2 : turn) + phase
    if (lily) {
      // A long, hairy tube rises from the side of the ball and flares at the end.
      const from = polar(a, 0.66 * w, 0.52),
        lean = polar(a)
      const tube = (t) => shift(from, lean, w * (0.62 * t + 0.1 * sin(t * pi))).addScaledVector(up, (0.44 - i * 0.05) * t ** 1.25)
      const end = tube(1),
        axis = end.clone().sub(tube(0.9)).normalize()
      const skin = mix(colour('#7d8257'), accent, 0.12)
      b.sweep(tube, (t) => w * (0.062 + 0.07 * t ** 2.2), skin, { rows: 8, cols: 8, tile: 3, minRows: 4, paint: (t, x, c) => shade(mix(c, accent, 0.6 * t ** 3), 0.86 + 0.2 * t) })
      for (let k = 0; k < 26; k++) {
        const t = 0.08 + (0.84 * k) / 26,
          q = k * turn
        const out = polar(q, 1, 0.35).normalize()
        needle(b, shift(tube(t), out, w * (0.055 + 0.07 * t ** 2.2)), shift(out, axis, 0.8).normalize(), w * 0.09, w * 0.03, varied(colour('#a89a7c')))
      }
      corolla(b, shift(end, axis, -0.03 * w), w * 0.5, accent, { axis, petals: 12, layers: 2, cup: 0.42, inner: 0.78, width: 0.2, round: 2.2, throat: colour('#fff1ee'), curl: 0.3 })
      for (let k = 0; k < 12; k++) needle(b, end, shift(axis, polar(k * turn), 0.24).normalize(), w * 0.2, w * 0.022, colour('#f4e07a'))
    } else {
      const at = polar(a, w * 0.3, 0.965)
      corolla(b, at, w * 0.2, accent, { axis: polar(a, 0.35, 1).normalize(), petals: 11, layers: 2, cup: 0.9, inner: 0.75, width: 0.24, round: 2.4, throat: colour('#a3301c') })
    }
  }
}

// Mammillaria. Radiating combs of pale spines on a cushion of fingers.
function cushion(b) {
  const { base, accent, close, rng, random, varied, phase, patch, m: { width: w, count } } = b
  const coat = cactusCoat(b.m),
    ribs = coat.ribs
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      reach = sqrt(i / count),
      h = i ? 0.99 - reach * 0.53 + random() * 0.188 : 1,
      r = w * (1 + 0.17 * random())
    const c = varied(base)
    const path = (t) => polar(a, reach * (w * sqrt(count) * 0.91 + t * 0.32) + 0.026 * t * t, h * t)
    const rad = (t) => r * (0.91 + 0.09 * sin(pi * t)) * sqrt(max(0.0003, 1 - clamp((t - 0.903) / 0.097) ** 2))
    const parameter = (t) => (t < 0.8 ? (t * 0.903) / 0.8 : 0.903 + 0.097 * sin((t - 0.8) * pi * 2.5))
    const lines = pleated(b, (t) => path(parameter(t)), (t) => rad(parameter(t)), c, coat, {
      cols: ribs * (close ? 4 : 3),
      rows: 29,
      minRows: 15,
      section: (a) => 0.938 + 0.073 * cos(ribs * a),
    })
    b.thorns(() =>
      areoles(
        lines,
        15,
        ({ pt: pos, out, side, along, j }) => {
          const radius = r * (0.35 + 0.11 * rng())
          for (let z = 0; z < (close ? 12 : 7); z++) {
            const q = z * turn + j
            const dir = shift(shift(side.clone().multiplyScalar(cos(q)), along, sin(q)), out, 0.36)
            const normal = shift(side.clone().multiplyScalar(-sin(q)), along, cos(q))
            patch(1, 1, 0, (x, y) => [
              shift(pos, dir, y * radius).addScaledVector(normal, (x - 0.5) * radius * (0.21 - 0.2 * y)),
              shade(accent, 0.78 + y * 0.86),
            ], { fine: true })
          }
        },
        0.05,
        0.95,
      ),
    )
  }
}

// Rib depth, clusters of 3D spines on each rib, spines in each cluster, their
// length relative to the stem radius and their colour. The table in
// cactus-skin.js holds what the mesh and the texture have in common.
const coats = {
  saguaro: [0.2, 17, 4, 0.34, '#b9a07c'],
  pipe: [0.2, 13, 2, 0.42, '#4a3a2c'],
  cereus: [0.32, 13, 3, 0.5, '#6e5a48'],
  wool: [0.12, 15, 0, 0, '#ece8df'],
  torch: [0.1, 17, 4, 0.8, '#fbfaf2'],
  mandacaru: [0.42, 16, 5, 0.75, '#a3854f'],
  pachycladus: [0.28, 16, 5, 0.55, '#e2b04a'],
  thouarsii: [0.2, 13, 3, 0.4, '#5d4a34'],
  nesioticus: [0.16, 16, 5, 0.62, '#e6c574'],
}
function columnar(b) {
  const { base, accent, close, rng, random, varied, phase, stem, bead, m: { form: f, width: w, count } } = b
  const lava = f === 'nesioticus',
    jointed = f === 'thouarsii',
    hairy = f === 'wool',
    torch = f === 'torch',
    apple = f === 'cereus',
    mandacaru = f === 'mandacaru',
    blue = f === 'pachycladus',
    saguaro = f === 'saguaro'
  const [depth, tiers, stars, reach, hex] = coats[f]
  const coat = cactusCoat(b.m),
    spine = colour(hex)
  function column(path, r, main, size = 1) {
    let c = varied(base, 0.2)
    if (lava) c = mix(c, colour('#8a6b3f'), main ? 0.25 : 0.6)
    if (coat.pale) c = mix(c, colour('#c4c8bb'), coat.pale)
    const rad = (t) =>
      r *
      (jointed ? 0.907 - 0.172 * cos(8 * pi * t) : 0.9 + 0.1 * sin(pi * t)) *
      sqrt(max(0.0009, 1 - clamp((t - 0.93) / 0.07) ** 2))
    // Pack several rings onto the rounded crown rather than forming a cone.
    const parameter = (t) => (t < 0.8 ? (t * 0.93) / 0.8 : 0.93 + 0.07 * sin((t - 0.8) * pi * 2.5))
    const lines = pleated(b, (t) => path(parameter(t)), (t) => rad(parameter(t)), c, coat, {
      depth,
      rows: round((saguaro ? (main ? 24 : 17) : lava ? 14 : apple || mandacaru ? 15 : 20) * (size < 0.7 ? 0.7 : 1)),
      tone: (t, col) =>
        blue ? mix(col, colour('#79b7c4'), 0.3 * t) : mandacaru ? mix(colour('#7b7358'), col, clamp(t * 4 + (main ? 0 : 0.6))) : col,
    })
    b.thorns(() =>
      areoles(
        lines,
        close ? round(tiers * 1.5) : round(tiers * size),
        (a) => {
          if (hairy) {
            // Long hair hangs down the stem and thickens towards the crown.
            const n = a.t > 0.45 ? 7 : 5
            for (let i = 0; i < n; i++) {
              const long = r * (0.85 + 0.85 * a.t) * (0.7 + 0.6 * rng()),
                lean = 0.9 * random(),
                curl = random()
              strand(
                b,
                (t) =>
                  shift(a.pt, a.out, r * (0.16 + 0.2 * i * 0.3) * sin(min(1, t * 1.6) * pi * 0.6))
                    .addScaledVector(a.side, long * (lean * t * 0.45 + 0.1 * curl * sin(5 * t)))
                    .addScaledVector(up, long * ((a.t > 0.9 ? 0.36 : 0.18) * sin(min(1, 2.2 * t) * pi * 0.5) - t * 0.98)),
                r * 0.06,
                varied(mix(spine, colour('#b9b2a2'), 0.35 * rng() * (1.1 - a.t)), 0.15),
                { rows: 3, side: a.side, fine: i > 0 },
              )
            }
            return
          }
          const long = r * reach * (torch ? 0.75 + 0.5 * a.t : 1)
          spines(b, a, close ? stars + 3 : stars, long, r * (torch ? 0.05 : 0.055), spine, {
            lean: torch ? 0.75 : 0.7,
            spin: a.j * 1.3,
            fine: !(torch && a.j % 2),
          })
          // White wool sits below the golden spines near the crown.
          if (blue && a.t > 0.6) needle(b, a.pt, a.out, r * 0.2, r * 0.2, colour('#f4efe0'), { across: a.side })
        },
        0.02,
        hairy || torch || lava ? 0.99 : 0.94,
      ),
    )
    if (torch)
      for (let i = 0; i < 4; i++) {
        const a = phase + i * turn + r * 700,
          t = 0.7 + rng() * 0.22,
          dir = polar(a, 1, 0.12 + 0.2 * random()).normalize()
        const pt = path(t).addScaledVector(polar(a), r * 0.6)
        trumpet(b, pt, dir, r * 1.9, r * 0.24, mix(accent, colour('#8d1f3f'), 0.45), { flare: 1.15, cut: 0.15, rows: 5, cols: 6 })
      }
    if (apple && main !== 0)
      for (let i = 0; i < 2; i++) {
        const a = phase + i * turn + r * 900,
          pt = path(0.62 + rng() * 0.26).addScaledVector(polar(a), r * 1.35)
        bead(pt, 0.6 * r, 0.72 * r, varied(accent), { axis: polar(a, 0.9, 0.3).normalize(), rows: 6, cols: 9 })
      }
    if (saguaro && main) {
      // Buds and open flowers crowd the crown of the main stem.
      for (let i = 0; i < 9; i++) {
        const a = i * turn,
          at = polar(a, w * (0.42 + 0.3 * (i % 2)), 0.985 - 0.01 * (i % 2)),
          axis = polar(a, 0.7, 1).normalize(),
          tip = shift(at, axis, w * 0.42)
        stem(at, tip, w * 0.1, w * 0.14, mix(base, accent, 0.25), { cols: 6 })
        if (i % 3) bead(tip, w * 0.15, w * 0.2, mix(base, accent, 0.35), { axis, rows: 4, cols: 6 })
        else corolla(b, tip, w * 0.46, accent, { axis, petals: 9, cup: 0.35, width: 0.36, round: 4, throat: colour('#f0d37a'), eye: colour('#efc75c'), rows: 4 })
      }
    }
  }
  if (lava) {
    for (let i = 0; i < count; i++) {
      const a = phase + i * turn,
        u = i / count,
        r = 0.089 + 0.608 * u,
        rise = (1 - 0.778 * u) * (0.83 + 0.144 * random())
      column((t) => polar(a, r * (0.27 + 0.73 * t), rise * t ** 1.36), w * (1 + 0.169 * random()), u < 0.418, 1 - 0.45 * u)
    }
    return
  }
  if (jointed) {
    const main = (t) => polar(phase, 0.024 * sin(4 * t), t)
    column(main, w, true)
    for (let i = 0; i < count; i++) {
      const a = phase + turn * i,
        t = 0.183 + (0.444 * i) / count,
        h = (0.98 - t) * (0.651 + 0.214 * rng())
      const arm = (s) => main(t).add(polar(a, 0.194 * (1 - (1 - s) ** 2.74), h * s))
      column(arm, w * 0.712, false, 0.8)
      if (i % 2 === 0) {
        const joint = arm(0.484)
        column((s) => joint.clone().add(polar(a + 1.19, 0.099 * (1 - (1 - s) ** 3), h * s * 0.446)), w * 0.544, false, 0.5)
        bead(arm(0.814).add(polar(a, w * 0.701)), w * 0.272, w * 0.48, accent)
      }
    }
    return
  }
  if (mandacaru || blue || apple) {
    const main = (t) => v(0.018 * sin(4 * t), t, 0)
    column(main, w * (mandacaru ? 1.15 : 1), true)
    for (let i = 0; i < count; i++) {
      const a = i * turn + phase
      const start = (apple ? 0.1 : 0.13) + (apple ? 0.36 : 0.49) * (i / count)
      const r = (blue ? 0.25 : apple ? 0.27 : 0.21) * (0.72 + 0.42 * rng())
      const rise = (0.98 - start) * (0.58 + 0.4 * rng())
      // Arms leave the trunk at a joint, then turn up parallel to it.
      const arm = (t) => shift(main(start), polar(a, r * (1 - (1 - t) ** 3.4) + 0.03 * t, rise * t ** 1.3), 1)
      column(arm, w * 0.78, false, 0.85)
      if (i % 2 === 0) {
        const joint = arm(0.44)
        column((t) => shift(joint, polar(a + 0.96, 0.13 * (1 - (1 - t) ** 3), rise * t * 0.45), 1), w * 0.6, 0, 0.5)
      }
      if (i % 3 === 0 && !apple) {
        const axis = polar(a, 0.85, 0.52)
        if (blue) bead(arm(0.894).add(polar(a, w * 0.71)), w * 0.421, w * 0.61, accent)
        else {
          const at = arm(0.9).add(polar(a, w * 0.5))
          trumpet(b, at, axis, w * 2, w * 0.24, mix(base, accent, 0.25), { flare: 1.3, cut: 0 })
          corolla(b, shift(at, axis, w * 1.85), w * 1.25, accent, { axis, petals: 12, layers: 2, cup: 0.4, width: 0.22, round: 2.4, inner: 0.8, throat: colour('#f4efc4') })
        }
      }
    }
    return
  }
  if (saguaro) {
    column((t) => v(0.013 * sin(5 * t), t, 0), w * 1.12, true)
    for (let i = 0; i < count; i++) {
      const a = i * turn + phase,
        height = 0.26 + i * 0.105 + 0.04 * random(),
        span = 0.176 + 0.069 * rng()
      const length = (0.87 - height) * (0.69 + 0.35 * rng())
      column(
        (t) => polar(a, span * (1 - (1 - t) ** 5) + 0.013 * sin(5 * t) + 0.034 * t, height + length * t ** 1.7),
        w * (0.62 + 0.2 * rng()),
        false,
        0.75,
      )
    }
    return
  }
  const pipe = f === 'pipe'
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      r = sqrt(i / count),
      h = i ? 0.99 - r * (pipe ? 0.3 : 0.24) + random() * 0.188 : 1
    column(
      (t) =>
        pipe
          ? polar(a, r * (w * sqrt(count) * 0.62 + 0.27 * (1 - (1 - t) ** 3.2)) + 0.02 * t, h * t ** 1.18)
          : polar(a, r * (w * sqrt(count) * 0.91 + t * 0.1) + 0.02 * t * t, h * t),
      w * (1 + 0.17 * random()),
      !i,
    )
  }
}

// Euphorbia caducifolia. Stems fork outwards at a joint and turn back
// towards the vertical. Keep the elbows and five angled ribs at low LOD.
function thor({ m, phase, base, accent, varied, rng, random, sweep, stem, bead, close }) {
  function arm(at, a, height, reach, width, forks) {
    const side = polar(a + pi / 2)
    const bend = random() * 0.039
    const path = (t) =>
      at
        .clone()
        .add(polar(a, reach * (1 - (1 - t) ** 3), height * t))
        .addScaledVector(side, bend * sin(5 * t) * t)
    const length = 4 + round(13 * height)
    const tone = varied(mix(base, accent, 0.08 + 0.25 * rng()))
    // A separate cap keeps the tips blunt when LOD removes stem rings.
    const rows = close ? length * 3 : length
    sweep(path, (t) => width * (1 - 0.19 * t) * (1 - 0.11 * cos(t * pi * length)), tone, {
      rows,
      cols: close ? 20 : 10,
      minRows: 4,
      minCols: 5,
      sculpt: (pt, centre, t, angle) => pt.lerp(centre, -0.16 * cos(5 * angle)),
      paint: (t, angle, c) =>
        shade(mix(c, accent, t ** 5 * 0.47), 0.79 + 0.22 * t + 0.19 * cos(5 * angle)),
    })
    bead(path(1), width * 0.84, width * 0.81, mix(tone, accent, 0.47), { rows: 4, cols: 10, tile: 0 })
    if (close) {
      // Paired short stipular spines, omitted by the distant mesh.
      for (let k = 1; k < length; k++) {
        const t = k / length
        const ray = polar(a + (k * tau) / 5)
        const joint = shift(path(t), ray, width * 0.73)
        for (const sign of [-1, 1]) {
          const tip = shift(joint, ray, width * 0.62).addScaledVector(up, sign * width * 0.28)
          stem(joint, tip, width * 0.068, width * 0.004, accent, { cols: 3, fine: true })
        }
      }
    }
    for (let j = 0; j < forks; j++) {
      const t = 0.26 + (0.41 * (j + rng())) / forks
      arm(
        path(t),
        a + (j % 2 ? -1 : 1) * (0.87 + rng()),
        height * (1 - t) * (0.62 + rng() * 0.43),
        0.074 + rng() * 0.095,
        width * 0.79,
        0,
      )
    }
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i + random() * 0.18
    const u = sqrt(i / m.count)
    arm(
      polar(a, u * 0.24),
      a,
      0.99 - 0.35 * u * u + random() * 0.13,
      u * (0.21 + 0.18 * rng()),
      m.width * (0.94 + 0.17 * random()),
      2 + (i % 2),
    )
  }
}

export function succulent(b) {
  if (b.m.form === 'thor') return thor(b)
  const {
    patch,
    bead,
    stem,
    phase,
    base,
    accent,
    rng,
    random,
    close,
    varied,
    m: { form: f, count, width: w },
  } = b
  if (f === 'pearls') return pearls(b)
  if (f === 'sedum') {
    for (let i = 0; i < count; i++) {
      const a = phase + i * turn,
        l = i ? 0.54 + 0.46 * rng() : 1
      const path = (t) =>
        polar(a, 0.045 + 0.22 * sqrt(t) + 0.06 * sin(t * 6 + i) * t, 1 - l * t + 0.066 * sin(2 * pi * t))
      b.sweep(path, 0.006, base, { rows: 14, cols: 5 })
      for (let k = 0; k < l * (f === 'pearls' ? 18 : 61); k++) {
        const pt = path(k / (l * (f === 'pearls' ? 18 : 61))),
          dir = polar(k * turn, 0.8, -0.6)
        bead(
          shift(pt, dir, w * 0.79),
          w * 0.83,
          w * (f === 'pearls' ? 0.92 : 1.68),
          varied(mix(base, accent, rng() * 0.44)),
          { axis: dir, cols: close ? 9 : 5, rows: close ? 6 : 4 },
        )
      }
    }
    return
  }
  if (f === 'lithops') return stones(b)
  if (f === 'jade') return jade(b)
  if (f === 'aeonium') return aeonium(b)
  const victoria = f === 'victoriaAgave'
  const long = ['agave', 'aloe', 'blueAgave'].includes(f)
  const stems = f === 'chicks' ? 6 : 1
  const century = f === 'agave',
    vera = f === 'aloe',
    zebra = f === 'zebra',
    snowball = f === 'echeveria'
  for (let j = 0; j < stems; j++) {
    const at = polar(j * turn, j ? 0.72 + 0.08 * rng() : 0)
    const s = j && f === 'chicks' ? 0.45 : 1
    for (let i = 0; i < count; i++) {
      const t = i / count,
        a = phase + i * turn + j,
        l = s * (1 - 0.48 * t ** 3) * (0.94 + rng() * 0.12),
        h = victoria
          ? (0.23 + 0.87 * sin(t * 1.55)) * (1 - 0.16 * t ** 5) + 0.025 * random()
          : l * (zebra ? 0.42 + 0.95 * t : vera ? 0.34 + 1.1 * t : (century ? 0.16 : 0.09) + 1.23 * t + 0.055 * random()),
        r = victoria ? (0.96 - 0.9 * t ** 1.45) * (0.98 + random() * 0.04) : l * (1 - t * 0.87) * (vera ? 0.72 : zebra ? 0.62 : 1)
      const c = varied(century ? mix(base, colour('#a9bdb4'), 0.5) : base)
      const wide = ['chicks', 'echeveria'].includes(f)
      const mid = (u) =>
        shift(at, polar(a), r * (u + 0.06 * sin(u * pi))).addScaledVector(
          up,
          h * u + (century ? 0.035 : vera ? -0.05 : zebra ? -0.16 : long ? 0.147 : -0.066) * l * sin(pi * u),
        )
      const width = (u) =>
        s *
        w *
        (0.012 +
          (victoria
            ? 2.28 * (0.57 + 0.51 * sin(u * pi)) * (1 - u ** 8) ** 0.5
            : snowball
              ? 0.95 * (0.3 + 0.7 * sin(pi * min(1, u * 0.78)) ** 0.8) * (1 - u ** 7) ** 0.5
            : wide
              ? sin(pi * u) ** 0.54 * (0.65 + u)
            : century
              ? (0.86 + 0.72 * sin(pi * min(1, u * 1.05)) ** 1.3) * (1 - u) ** 0.62
              : (0.7 + 0.48 * sin(u * pi)) * (1 - u) ** 0.52))
      const side = polar(a + pi / 2)
      const columns = victoria ? (close ? 32 : 24) : close ? 18 : 12
      patch(
        zebra ? 24 : vera ? (close ? 20 : 12) : close ? 24 : snowball ? 12 : 16,
        zebra || vera ? (close ? 12 : 8) : snowball ? (close ? 16 : 10) : columns,
        3,
        (x, u) => {
          let theta = x * tau
          let stripe = 0
          if (victoria) {
            // Steer a column of vertices along each white bud imprint.
            // Sampling the stripe on a fixed grid breaks it into isolated dots.
            const section = Math.floor(x * 4)
            const offset = x * 4 - section
            const rank = section % 2 ? 1 - offset : offset
            const line = 1.31 - 1.04 * clamp((u - 0.41) * 1.97)
            const spread = max(0, (abs(rank - 0.5) - 4 / columns) / (0.5 - 4 / columns))
            const angle =
              line +
              Math.sign(rank - 0.5) *
                ((rank < 0.5 ? line : pi / 2 - line) * spread + 0.049 * (1 - spread))
            theta = ((section + (section % 2)) * pi) / 2 + (section % 2 ? -angle : angle)
            if (abs(rank - 0.5) < 0.001) stripe = 0.88 * clamp((u - 0.37) * 10)
          }
          const q = cos(theta),
            y = sin(theta)
          const point = shift(mid(u), side, width(u) * q)
            .addScaledVector(up, width(u) * ((century || vera ? 0.42 : 0.27) * q * q + (vera || zebra ? 0.42 : snowball ? 0.34 : 0.27) * y))
            .addScaledVector(polar(a), -width(u) * 0.27 * y * t)
          let amount =
            zebra
              ? // White tubercle bands, on the rounded back of each leaf.
                y < 0.3 && u > 0.06 && round(u * 24) % 3 === 1 ? 0.95 : 0
              : snowball
                ? 0.5 * u ** 10
              : century || vera
                ? 0.1 * u + (abs(q) > 0.9 ? 0.25 : 0)
              : victoria
                ? max(abs(q) ** 56, stripe)
                : wide
                  ? clamp(u ** 5 + 0.39 * abs(q) ** 8)
                  : 0.25 * u
          if (century && u > 0.95) return [point, colour('#3a2a20')]
          if (victoria && u > 0.98) return [point, colour('#402f26')]
          return [point, shade(mix(c, accent, amount), 0.62 + 0.49 * u + 0.12 * y)]
        },
        { wrap: true, minRows: 4, minCols: 5 },
      )
      if (long && (close || (!vera && i % 2 === 0) || (vera && i < 16)))
        for (let k = 1; k < 11; k++)
          for (const sign of [-1, 1]) {
            const u = k / 12,
              pt = shift(mid(u), side, width(u) * sign)
            pt.addScaledVector(up, width(u) * (century || vera ? 0.42 : 0.27))
            needle(b, shift(pt, side, -sign * w * 0.03), side.clone().multiplyScalar(sign).addScaledVector(polar(a), 0.5).normalize(), w * (century ? 0.24 : 0.2), w * (century ? 0.15 : 0.12), colour(century ? '#5d3c26' : '#ece2b4'), { across: polar(a) })
          }
    }
  }
  if (vera) {
    // A slender stalk with loose, nodding tubes that open from the base up.
    const top = v(0.03, 1.72, 0)
    stem(origin, top, 0.015, 0.007, mix(base, colour('#8f8a63'), 0.4))
    const yellow = mix(accent, colour('#f4cf45'), 0.72)
    for (let k = 0; k < 44; k++) {
      const t = k / 44,
        a = k * turn
      const at = mix(origin, top, 0.64 + 0.355 * t)
      const dir = polar(a, 1, -1.5 + 2.6 * t ** 1.4).normalize()
      trumpet(b, at, dir, 0.088 * (1 - 0.55 * t), 0.0125, varied(mix(yellow, accent, 0.45 * t)), { flare: 1.05, cut: 0.2, rows: 3, cols: 5, sag: 0.2 })
    }
  }
}

// Threads of round, closely set beads. Each bead keeps a small tip.
function pearls({ sweep, bead, base, accent, phase, rng, varied, close, m: { count, width: w } }) {
  for (let i = 0; i < count + 2; i++) {
    const a = phase + i * turn,
      l = i ? 0.5 + 0.5 * rng() : 1
    const path = (t) =>
      polar(a + 0.3 * sin(5 * t + i), 0.03 + 0.17 * sqrt(t) * sqrt((i + 1) / count), 1 - l * t + 0.05 * sin(2 * pi * t))
    sweep(path, 0.0028, base, { rows: 12, cols: 3 })
    const n = round(l * 17)
    for (let k = 0; k < n; k++) {
      const at = path((k + 0.3) / n),
        dir = polar(k * turn, 0.9, -0.45).normalize(),
        r = w * (0.72 + 0.2 * rng())
      bead(shift(at, dir, r * 0.95), r, r * 1.05, varied(mix(base, accent, rng() * 0.4)), {
        axis: dir,
        cols: close ? 11 : 8,
        rows: close ? 8 : 5,
        paint: (t, x, c) => shade(cos(x) > 0.9 ? mix(c, accent, 0.4) : c, 0.94 + 0.1 * t),
      })
    }
  }
}

// Paired fleshy leaves stand nearly level with the soil. A narrow fissure
// parts two flat, marbled faces above smooth sides.
function stones({ patch, phase, base, accent, rng, varied, close, m: { count, width: w }, ...b }) {
  for (let i = 0; i < count; i++) {
    const size = w * (0.82 + 0.3 * rng()),
      at = polar(phase + i * turn, sqrt(i) * 0.6, 0.02 * rng()),
      // Bodies in a clump split along roughly the same line.
      a = 0.75 * (2 * rng() - 1) + (i % 2) * pi
    const face = varied(mix(mix(base, colour('#bd6238'), 0.85), colour('#d59a72'), 0.4 * rng())),
      skin = mix(face, colour('#8f7a60'), 0.55)
    for (const s of [-1, 1]) {
      const forward = polar(a, s),
        across = polar(a + pi / 2, s)
      const d = s > 0 ? 1 : 0.88
      patch(
        close ? 20 : 13,
        close ? 40 : 26,
        2,
        (u, t) => {
          const x = cos(tau * u),
            z = sin(tau * u)
          // Sides fill the first part of the rows. The rest cross the flat top.
          const bend = t < 0.45 ? t * 1.55 : 0.6975 + (t - 0.45) * 1.588
          const top = clamp((t - 0.45) / 0.55),
            rim = max(0, cos(bend)) ** 0.62 * (0.88 + 0.1 * sin(min(1, t * 2.2) * pi * 0.5))
          const h = 0.4 * sin(bend) ** 0.62
          const y = 0.032 + d * (0.36 * (1 - rim) + 0.88 * max(0, x) ** 0.8 * rim)
          const pt = shift(at, up, h * w * 1.5)
            .addScaledVector(forward, y * size)
            .addScaledVector(across, z * rim * size * 0.95)
          const net = sin(9 * x * rim + 4 * sin(5 * z * rim + i)) * sin(11 * z * rim + 3 * sin(4 * x + i * 2))
          let c = mix(skin, face, clamp((t - 0.42) * 6))
          if (t > 0.5 && top < 0.95) c = mix(c, colour('#47190f'), 0.78 * clamp(net * 2.4 - 0.1))
          // The walls of the fissure are dark, so the two halves stay readable.
          if (x < -0.5 && t < 0.55) c = shade(c, 0.45)
          return [pt, shade(c, t < 0.45 ? 0.85 + 0.7 * t : 1.32)]
        },
        { wrap: true, minRows: 6, minCols: 12 },
      )
    }
    if (i !== 0 && i !== 3) continue
    b.stem(shift(at, up, 0.3 * w), shift(at, up, 0.71 * w), size * 0.13, size * 0.1, mix(accent, colour('#f3e6b0'), 0.7), { rows: 1, cols: 7 })
    corolla({ ...b, patch, phase, rng, varied, close }, shift(at, up, 0.71 * w), size * 0.95, accent, { petals: 26, layers: 2, cup: 0.3, width: 0.09, round: 3, inner: 0.72, rows: 4, cols: 2, throat: colour('#fff3b0'), eye: colour('#f3c22e') })
  }
}

// A stubby, soft-wooded trunk forks low. Opposite pairs of glossy leaves
// crowd the last part of every shoot, each pair at right angles to the next.
function jade(b) {
  const { base, accent, close, rng, random, varied, phase, sweep, m: { width: w } } = b
  const bark = colour('#8d8168'),
    green = colour('#6f8a4e')
  function branch(pt, dir, length, r, depth) {
    const bend = polar(phase + r * 900, 0.12 * length)
    const path = (t) => shift(pt, dir, length * t).addScaledVector(bend, sin(pi * t))
    const tip = path(1),
      woody = mix(bark, green, depth === 0 ? 0.6 : depth === 1 ? 0.25 : 0)
    sweep(path, (t) => r * (1 - 0.3 * t) * (1 + 0.45 * (depth === 3 ? (1 - t) ** 4 : 0)) * (1 + 0.05 * cos(t * 16)), woody, {
      rows: depth > 1 ? 8 : 4,
      cols: depth > 1 ? 10 : 6,
      tile: 3,
      paint: (t, a, c) => shade(c, 0.92 + 0.08 * cos(30 * t + a) + 0.06 * sin(3 * a)),
    })
    if (depth) {
      const n = depth === 3 ? 4 : 3
      const spin = rng() * tau
      for (let j = 0; j < n; j++) {
        const spread = depth === 3 ? 0.85 : 0.75
        const out = dir.clone().addScaledVector(polar(spin + (j * tau) / n + 0.3 * random(), spread), 1)
        if (depth === 3) out.y *= 0.9
        out.y = max(out.y, 0.28)
        branch(path(j ? 0.94 - 0.14 * (j % 3) : 1), out.normalize(), length * (0.7 + 0.22 * rng()), r * (depth === 3 ? 0.62 : 0.6), depth - 1)
      }
      return
    }
    const side = dir.clone().cross(polar(1.1, 1, 0.2)).normalize(),
      other = dir.clone().cross(side)
    const pairs = close ? 5 : 4
    for (let k = 0; k < pairs; k++)
      for (const s of [-1, 1]) {
        const t = (k + 1) / pairs,
          across = k % 2 ? side : other
        const out = across.clone().multiplyScalar(s).addScaledVector(dir, 0.28 + 0.75 * t).normalize()
        const red = varied(mix(base, accent, 0.03 + 0.05 * rng()))
        pulp(b, path(0.45 + 0.58 * t), out, w * 1.95 * (1.05 - 0.4 * t ** 3), w * 0.72 * (1.05 - 0.3 * t), w * 0.3, red, {
          face: dir,
          rows: close ? 10 : 6,
          cols: close ? 10 : 7,
          keel: 0.1,
          bend: 0.12,
          paint: (y, x, c) => (abs(x) > 0.9 && y > 0.3 ? mix(c, accent, 0.22) : c),
        })
      }
  }
  branch(origin, v(0.05, 1, 0).normalize(), 0.22, 0.062, 3)
}

// Bare, leaf-scarred stems fork from a short trunk. Each ends in a flat
// rosette of many tightly overlapping spoon-shaped leaves.
function aeonium(b) {
  const { base, accent, close, rng, random, phase, sweep, m: { count, width: w } } = b
  const skin = colour('#8b7a66')
  const trunk = (t) => polar(phase, 0.05 * sin(3 * t), 0.3 * t)
  const scars = (t, a, c) => shade(c, 0.93 + 0.12 * cos(64 * t) + 0.1 * cos(5 * a + 32 * t))
  sweep(trunk, (t) => 0.036 * (1 - 0.15 * t) * (1 + 0.5 * (1 - t) ** 5), skin, { rows: 10, cols: 10, tile: 3, paint: scars })
  for (let j = 0; j < 6; j++) {
    const a = phase + j * turn,
      from = trunk(j ? 0.5 + 0.09 * j : 1),
      size = (j ? 0.27 : 0.33) * (0.9 + 0.16 * rng())
    const reach = j ? 0.27 + 0.05 * j * 0.9 : 0.03,
      top = polar(a, reach, 0.9 - 0.075 * j)
    const path = (t) => polar(a, from.x * cos(a) * (1 - t) + reach * (1 - (1 - t) ** 2.2), from.y + (top.y - from.y) * t ** 1.25)
    sweep(path, (t) => 0.024 - 0.006 * t, skin, { rows: 10, cols: 8, tile: 3, paint: scars })
    const at = path(1),
      axis = polar(a, 0.28 * (j ? 1 : 0.2), 1).normalize(),
      side = polar(a + pi / 2),
      front = side.clone().cross(axis).normalize()
    const n = round(count * 1.2)
    for (let i = 0; i < n; i++) {
      const t = i / n,
        q = i * turn + j,
        flat = shift(front.clone().multiplyScalar(cos(q)), side, sin(q))
      const lift = -0.12 + 1.15 * t ** 2.2
      const dir = shift(flat.clone().multiplyScalar(1 - 0.55 * t * t), axis, lift).normalize()
      pulp(b, shift(at, axis, 0.03 * t), dir, size * (1 - 0.78 * t ** 1.25) * (1 + 0.05 * random()), size * w * 2.3 * (1 - 0.45 * t), size * 0.03, mix(base, accent, 0.72 * clamp((t - 0.66) * 3) ** 1.4), {
        face: axis,
        shape: (y) => (0.24 + 0.78 * y ** 1.4) * sqrt(max(0, 1 - y ** 9)),
        neck: 0.2,
        rows: close ? 9 : 5,
        cols: close ? 10 : 6,
        bend: 0.12,
        keel: 0.25,
        paint: (y, x, c) => shade(c, 0.86 + 0.3 * y),
      })
    }
  }
}
