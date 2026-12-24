// Flowers, fruit, leaf markings and two crown skeletons that the shared
// recipes cannot describe. Plain data and pure functions without imports, so
// the shared tables can spread them without a circular import.
const { sin, cos, exp, abs, min, max, floor, hypot, PI } = Math
const sat = (x) => min(1, max(0, x))

// Repeatable value noise for blotches, on the unit leaf.
function cell(i, j, k) {
  const s = sin(i * 127.1 + j * 311.7 + k * 74.7) * 43758.5453
  return s - floor(s)
}
function blotches(x, y, k) {
  const i = floor(x), j = floor(y)
  const a = x - i, b = y - j
  const u = a * a * (3 - 2 * a), v = b * b * (3 - 2 * b)
  const low = cell(i, j, k) + (cell(i + 1, j, k) - cell(i, j, k)) * u
  const high = cell(i, j + 1, k) + (cell(i + 1, j + 1, k) - cell(i, j + 1, k)) * u
  return low + (high - low) * v
}

// Irregular bites between the ribs: position across, along and radius.
const bites = [
  [[-0.5, 0.34, 0.085], [0.42, 0.27, 0.06], [0.58, 0.47, 0.1], [-0.3, 0.6, 0.07], [0.27, 0.68, 0.055], [-0.62, 0.5, 0.05], [0.2, 0.4, 0.04], [-0.24, 0.24, 0.04], [0.46, 0.62, 0.045]],
  [[0.52, 0.31, 0.09], [-0.38, 0.42, 0.075], [-0.6, 0.29, 0.055], [0.3, 0.56, 0.08], [-0.21, 0.71, 0.05], [0.6, 0.5, 0.05], [-0.5, 0.56, 0.085], [0.2, 0.28, 0.035], [-0.2, 0.52, 0.035]],
]
const mark = { alpha: 1, amount: 0, tint: [0, 0, 0], light: 1 }
const tinted = (amount, r, g, b) => {
  mark.amount = amount
  mark.tint[0] = r
  mark.tint[1] = g
  mark.tint[2] = b
}
// `x` runs from the midrib to the edge of the card, `f` from the base of the
// blade to its tip and `variant` picks the atlas tile.
const leafMarks = {
  // Crimson blotches spread inwards from the margin on yellow-green blades.
  horopito(x, side, f, outline, variant) {
    const s = x * side
    const wave = 0.62 * blotches(s * 3.1 + 7, f * 5.2 + 3 * variant, 1) + 0.38 * blotches(s * 8, f * 13, 5 + variant)
    const rim = sat((x / max(0.05, outline) - 0.62) * 2.4)
    const share = variant % 2 ? 0.11 : -0.12
    tinted(0.92 * sat((wave + 0.36 * rim + share - 0.68) * 7), 0.72, 0.13, 0.17)
  },
  // The looper caterpillar leaves almost no blade whole.
  kawakawa(x, side, f, outline, variant, noise) {
    const s = x * side
    for (const [a, b, r] of bites[variant % 2]) {
      const dx = (s - a) * 0.92, dy = f - b
      const turn = Math.atan2(dy, dx)
      if (hypot(dx, dy) < 0.68 * r * (1 + 0.3 * sin(2 * turn + 9 * a) + 0.17 * sin(5 * turn + 21 * b))) mark.alpha = 0
    }
    // Palmate ribs, paler than the blade.
    const angle = Math.atan2(x, f - 0.14)
    const reach = hypot(x, f - 0.14)
    const rib = min(abs(angle), abs(angle - 0.42 - 0.12 * reach), abs(angle - 0.92 - 0.2 * reach), abs(angle - 1.55))
    tinted(0.55 * exp(-rib * reach * 46) * sat(1.3 - reach), 0.76, 0.82, 0.44)
  },
  // A slim blade drawn on a wider card keeps a clean edge in the distance.
  // Young tips of toro flush red.
  slim(x, side, f, outline, variant) {
    const edge = 0.5 * sin(PI * min(1, 0.04 + 0.96 * f)) ** 0.62 * (0.8 + 0.36 * f)
    mark.alpha = f > 0 && f < 1 && x < max(edge, 0.03) ? 1 : 0
    tinted(max(0.5 * exp(-x * 60), variant === 3 ? 0.4 * sat(1.6 * f - 0.7) : 0), 0.78, 0.68, 0.34)
  },
  // Shallow angular lobes make a wavy polygon of the big soft blade.
  rangiora(x, side, f, outline, variant) {
    const q = f * 3.3 + 0.24 * side + 0.31 * variant - 0.35 * x
    const tooth = q - floor(q)
    const lobe = tooth < 0.62 ? tooth / 0.62 : (1 - tooth) / 0.38
    const edge = 0.95 * sin(PI * min(1, 0.05 + 0.95 * f)) ** 0.52 * (1.2 - 0.46 * f) * (0.84 + 0.16 * sin(1.57 * lobe))
    mark.alpha = (f > 0.02 + 0.06 * exp(-x * 5) && f < 1 && x < edge) || (x < 0.026 && f < 0.4) ? 1 : 0
    tinted(0.5 * exp(-x * 34), 0.78, 0.82, 0.62)
  },
  // A stiff, dark ruler with a few coarse hooks that point back to the stem.
  ferox(x, side, f, outline, variant) {
    const count = 9
    const along = f * count + (side > 0 ? 0.42 : 0) + 0.13 * variant
    const step = along - floor(along)
    // Each hook rises slowly towards the tip side and is cut off square below.
    const hook = f > 0.07 && f < 0.95 ? max(0, 1 - step * 2.5) * (0.55 + 0.45 * f) : 0
    const club = 0.2 * exp(-(((f - 0.9) / 0.09) ** 2))
    const body = (0.32 + 0.1 * f + club) * sat(f * 14) ** 0.5 * sat((1 - f) * 16) ** 0.6
    mark.alpha = x < body + min(0.36, 0.52 * hook) ? 1 : 0
    const rib = sat((0.135 - x) * 14)
    const spot = sat((0.36 - abs(step - 0.72) * 6) * 4) * sat((x - body * 0.45) * 9)
    if (rib > 0) tinted(0.9 * rib, 0.72, 0.42, 0.13)
    else tinted(0.75 * spot, 0.63, 0.6, 0.42)
  },
  // Oblong blade with a level margin. The crisp wave is only light and shade.
  akiraho(x, side, f, outline, variant) {
    const wave = sin(22 * f + 1.6 * variant + (side > 0 ? 0 : 1.9))
    mark.alpha = x < 0.95 * sin(PI * min(1, 0.03 + 0.97 * f)) ** 0.42 * (1 + 0.02 * wave) ? 1 : 0
    mark.light = 1 + 0.2 * wave * x ** 1.6
    tinted(0.5 * exp(-x * 26), 0.8, 0.82, 0.5)
  },
  // Sharp spines stand between shallow scoops of a long grey-green blade.
  holly(x, side, f, outline, variant) {
    const q = 9 * f + 0.45 * (side > 0 ? 1 : 0) + 0.2 * variant
    const cusp = abs(2 * (q - floor(q)) - 1)
    const body = sin(PI * min(1, 0.05 + 0.95 * f)) ** 0.55 * (1.1 - 0.42 * f)
    mark.alpha = x < 0.9 * body * (0.72 + 0.34 * cusp ** 2.6) ? 1 : 0
    mark.light = 1 + 0.26 * (cusp - 0.45) * x
    const rib = q - x * 1.4
    tinted(max(0.6 * exp(-x * 30), 0.2 * exp(-abs(rib - Math.round(rib)) * 16)), 0.82, 0.86, 0.68)
  },
  // Broadest above the middle, with a few blunt teeth near the tip.
  kaikomako(x, side, f, outline, variant) {
    const q = (f - 0.5) / 0.145 + (side > 0 ? 0.35 : 0)
    const notch = f > 0.52 && f < 0.95 ? abs(cos(PI * q)) ** 7 : 0
    mark.alpha = x < 0.95 * sin(PI * min(1, 0.03 + 0.95 * f ** 1.35)) ** 0.62 * (1 - 0.2 * notch) ? 1 : 0
    tinted(0.6 * exp(-x * 30), 0.78, 0.84, 0.42)
  },
  // Many separate oblong leaflets on a long rachis.
  kowhai(x, side, f, outline, variant) {
    const pairs = 14, pitch = 0.062
    const q = (f - 0.07 - 0.03 * x) / pitch - (side > 0 ? 0.3 : 0)
    const row = min(pairs - 1, max(0, Math.round(q)))
    const reach = 0.96 - 0.34 * abs(row / (pairs - 1) - 0.42) ** 1.5 * 2 + 0.04 * sin(row * 5 + variant)
    const t = (x - 0.05) / (reach - 0.05)
    const d = abs(q - row)
    const blade = t > 0 && t < 1 && d < 0.33 * sin(PI * min(1, 0.04 + 0.96 * t)) ** 0.42
    const apex = (f - 0.9) / 0.09
    const tip = apex > 0 && apex < 1 && x < 0.17 * sin(PI * apex) ** 0.6
    const axis = x < 0.028 && f < 0.91
    mark.alpha = blade || tip || axis || (t > -1 && t <= 0 && d < 0.07) ? 1 : 0
    mark.light = 1.04 - 0.16 * t
    tinted(axis ? 0.6 : 0.4 * exp(-d * 26), 0.8, 0.78, 0.4)
  },
  // A whole feathery shoot: curved side twigs of needle-fine leaves, with
  // small five-petalled flowers along them.
  kanuka(x, side, f, outline, variant) {
    const u = x * side * 0.34
    let alpha = 0, wood = 0, white = 0, eye = 0, tone = 1
    for (let i = 0; i < 13; i++) {
      let along, across, length
      const sign = i % 2 ? 1 : -1
      if (!i) {
        along = f; across = u; length = 0.985
      } else {
        const y0 = 0.02 + 0.066 * i + 0.02 * cell(i, variant, 3)
        length = (0.4 - 0.021 * i) * (0.86 + 0.24 * cell(i, variant, 5))
        const s = u * sign, v = f - y0
        if (s < -0.04 || v < -0.05 || v > length + 0.03) continue
        // Twigs leave the axis at an angle and sweep up towards the light.
        const bow = 0.74 * v - 0.62 * v * v / length
        along = v * 1.18; across = (s - bow) * 0.85
        length *= 1.1
      }
      if (along < 0 || along > length) continue
      const near = abs(across)
      if (near < 0.0026) { wood = 1; alpha = 1 }
      if (near < 0.03) {
        const hand = across > 0 ? 1 : 0
        const c = along / 0.0135 - near * 74 + 0.5 * hand
        const k = Math.round(c), h = cell(k, i + 20 * hand, variant)
        const reach = min(0.029 * (0.7 + 0.4 * h), 0.006 + 0.6 * (length - along) + 0.012)
        if (near < reach && abs(c - k) < 0.3 * sin(PI * min(1, 0.12 + 0.88 * near / reach)) ** 0.7) {
          if (!wood) tone = 0.82 + 0.4 * h
          alpha = 1
        }
      }
      // Flowers sit in rows on the older part of each twig.
      if (near < 0.04 && along > 0.05) {
        const step = 0.03
        for (let j = floor(along / step); j <= floor(along / step) + 1; j++) {
          const k = cell(j, i, 11 + variant)
          if (k > (variant % 2 ? 0.8 : 0.3)) continue
          const dx = across - 0.03 * (cell(j, i, 7) - 0.5), dy = along - (j + 0.4 * k) * step
          const a = Math.atan2(dy, dx) + 9 * k, r = hypot(dx, dy) / 0.0148
          if (r < 0.66 + 0.34 * abs(cos(2.5 * a)) ** 0.7) { white = 1; eye = r < 0.25 ? 1 : 0; tone = 1.14 - 0.2 * exp(-abs(r - 0.42) * 9); alpha = 1 }
        }
      }
    }
    mark.alpha = alpha
    mark.light = tone
    if (eye) tinted(0.9, 0.5, 0.14, 0.16)
    else if (white) tinted(0.97, 1, 0.99, 0.95)
    else if (wood) tinted(0.8, 0.5, 0.42, 0.28)
    else tinted(0, 0, 0, 0)
  },
  // Broad clasping base, then one long taper to a thread.
  neinei(x, side, f, outline, variant) {
    const edge = 0.94 * (1 - f) ** 0.86 * (0.86 + 0.42 * f)
    mark.alpha = x < max(edge, 0.035) && f > 0 ? 1 : 0
    mark.light = 1.12 - 0.2 * abs(sin(x * 17)) * (1 - f)
    tinted(0.6 * sat((f - 0.62) * 2.2) + (variant === 1 ? 0.24 : 0), 0.52, 0.2, 0.13)
  },
}
export function markLeaf(kind, x, side, f, outline, variant, alpha) {
  mark.alpha = 1
  mark.amount = 0
  mark.light = 1
  leafMarks[kind](x, side, f, outline, variant)
  if (f <= 0.01 && kind !== 'kanuka' && kind !== 'ferox' && kind !== 'neinei' && kind !== 'slim') mark.alpha = alpha
  // The others draw their own outline in place of the leaf form's.
  if (kind === 'horopito' || kind === 'kawakawa') mark.alpha *= alpha
  return mark
}

// Skeletons for crowns that are neither a bough scaffold nor a plain rosette.
// `bend` turns the straight grid of the blade just drawn into an arc.
export const coastCrowns = {
  // Young toothed lancewood: a bare pole hung with rulers, like the ribs of a
  // half-closed umbrella.
  ferox({ h, p, trunk, at, blade, radial, rand, up, bend }) {
    const count = Math.round(92 * p.density)
    for (let i = 0; i < count; i++) {
      const u = (i + 0.4 * rand()) / count
      const t = p.start + (0.995 - p.start) * u ** 0.86
      const a = i * 2.39996 + 0.35 * rand()
      // Old leaves hang nearly closed. The newest stand straight out or up.
      const fresh = sat((u - 0.84) / 0.16)
      const fall = -1.16 + 0.42 * u + 1.7 * fresh ** 1.5 + 0.2 * (rand() - 0.5)
      const dir = radial(a).multiplyScalar(cos(fall)).addScaledVector(up, sin(fall))
      const size = h * p.leafSize * (0.86 + 0.3 * rand()) * (1 - 0.5 * fresh ** 1.4) * (0.82 + 0.18 * min(1, u * 4))
      const base = at(trunk, t)
      const side = radial(a + PI / 2)
      blade(base, dir, side, size, base, 0.86 + 0.24 * rand())
      bend(size, dir, side, 0.1 + 0.16 * rand(), 0.3)
    }
  },
  // Kānuka: steep boughs from several stems, each ending in separate, upswept
  // plumes with sky between them.
  kanuka({ h, p, leaders, at, limb, blade, radial, rand, bones, up, flower }) {
    const boughs = Math.round(1.45 * p.branches)
    for (let i = 0; i < boughs; i++) {
      const u = (i + 0.5) / boughs
      const stem = leaders[i % leaders.length]
      const a = i * 2.39996 + 0.5 * bones()
      // Bough ends follow a tall dome, widest just below the middle.
      const top = h * (0.4 + 0.52 * u)
      const wide = h * p.spread * 1.12 * Math.sqrt(max(0.02, 1 - ((u - 0.36) / 0.68) ** 2)) * (0.5 + 0.5 * Math.sqrt(bones()))
      const goal = radial(a).multiplyScalar(wide)
      goal.y = top
      const from = at(stem, min(0.97, max(0.2, (top - wide * (0.7 + 0.5 * p.lift) - 0.03 * h) / stem.at(-1).y)))
      const delta = goal.sub(from)
      const bough = limb(from, delta, p.radius * (0.34 - 0.16 * u), 9, 8, 1, -0.1, 0.1)
      const forks = Math.round(p.forks)
      for (let f = 0; f <= forks; f++) {
        const v = f / forks
        const root = at(bough, 0.34 + 0.66 * v)
        const b = a + (f === forks ? 0 : (f % 2 ? 1 : -1) * (0.55 + 0.6 * bones()))
        const reach = h * (0.05 + 0.034 * bones()) * (1.1 - 0.3 * v)
        const step = radial(b).multiplyScalar(reach * (0.95 - 0.35 * v))
        step.y = reach * (0.7 + 0.5 * bones())
        const fork = limb(root, step, p.radius * 0.05, 4, 4, 2, -0.12, 0.2)
        // Twigs gather towards the end of the fork, in one plume.
        for (let m = 0; m < 4; m++) {
          const node = at(fork, 0.4 + 0.2 * m)
          const c = b + (m === 3 ? 0 : m * 2.1 + bones())
          const lean = m === 3 ? 0.35 : 0.8
          const grow = h * 0.026 * (0.8 + 0.5 * bones())
          const twig = limb(node, radial(c).multiplyScalar(grow * lean).addScaledVector(up, grow), p.radius * 0.016, 2, 3, 3, -0.05, 0.3)
          const count = p.density ? Math.round(6.4 * p.density + rand()) : 0
          const light = 0.8 + 0.2 * v + 0.22 * u
          for (let k = 0; k < count; k++) {
            const g = c + k * 2.39996 + rand()
            const dir = radial(g).multiplyScalar(0.34 + 0.32 * rand()).addScaledVector(radial(b), 0.24).addScaledVector(up, 0.95).normalize()
            const side = radial(g + PI / 2 + 0.9 * (rand() - 0.5))
            side.addScaledVector(dir, -side.dot(dir)).normalize()
            blade(at(twig, 0.2 + (0.8 * k) / count), dir, side, h * p.leafSize * (0.75 + 0.4 * rand()), root, light)
          }
          if (m > 1) flower(twig)
        }
      }
    }
  },
  // Mountain neinei: bare candelabra arms, each ending in one pineapple top.
  neinei({ h, p, trunk, at, limb, blade, radial, rand, up, bend, flower }) {
    const heads = []
    const arm = (from, a, reach, top, radius, depth) => {
      const delta = radial(a).multiplyScalar(reach)
      delta.y = max(0.05 * h, top - from.y)
      // A negative arch bows the arm down first, then up to its rosette.
      const line = limb(from, delta, radius, 10, 14, depth ? 2 : 1, -0.17, 0.74)
      const tip = line.at(-1)
      if (depth === 2 || (depth === 1 && rand() < 0.34)) return heads.push([line, a, radius])
      const turn = 0.55 + 0.3 * rand()
      for (const sign of [-1, 1])
        arm(tip, a + sign * turn, h * (0.075 + 0.055 * rand()) * (depth ? 0.8 : 1.15), tip.y + h * (0.085 + 0.075 * rand()), radius * 0.72, depth + 1)
    }
    const boughs = Math.round(p.branches)
    for (let i = 0; i < boughs; i++) {
      const u = (i + 0.5) / boughs
      const from = at(trunk, p.start + (0.99 - p.start) * u)
      const a = i * 2.39996 + 0.5 * rand()
      arm(from, a, h * p.spread * (0.78 - 0.5 * u + 0.12 * rand()), h * (0.5 + 0.17 * u + 0.05 * rand()), p.radius * (0.4 - 0.08 * u), 0)
    }
    for (const [n, [line, a, radius]] of heads.entries()) {
      const tip = line.at(-1)
      const count = Math.round(52 * p.density)
      const lean = radial(a).multiplyScalar(0.2)
      const vigour = 0.86 + 0.28 * rand()
      for (let k = 0; k < count; k++) {
        const age = (k + 0.5) / count
        const b = k * 2.39996 + a
        const polar = 0.14 + 1.75 * age ** 0.85 + 0.16 * (rand() - 0.5)
        const dir = radial(b).multiplyScalar(sin(polar)).addScaledVector(up, cos(polar)).add(lean).normalize()
        const side = radial(b + PI / 2)
        const base = at(line, 1 - 0.13 * age)
        const size = h * p.leafSize * vigour * (0.62 + 0.5 * min(1, age * 2.6)) * (0.9 + 0.2 * rand())
        blade(base, dir, side, size, tip, 1.22 - 0.42 * age)
        bend(size, dir, side, 0.8 + 0.95 * age + 0.4 * rand(), 0.55)
      }
      if (n % 5 === 1) flower(line)
    }
  },
}

// prettier-ignore
export const coastFlowers = {
  'Kānuka': {head: 'cone', kind: 'open', colour: '#fffdf8', petals: 5, style: 'round', wide: .5, cup: .16, n: [12, 30], f: .055, r: .3, from: .06, lean: .5, eye: '#a03a48', clawAt: .16, stamens: [0, 7], stamen: .42, stamenSpread: .5, anther: '#e9d9b0', far: {kind: 'floret', rays: .5, n: 11, f: .066}, size: .62, per: 1, outer: .85, along: [.3, 1], pose: 'sun', light: 1.4},
  Ngaio: {head: 'ball', kind: 'open', colour: '#fffdfa', petals: 5, style: 'round', wide: .46, cup: .25, n: [3, 5], f: .3, r: .26, stem: .12, cover: .6, eye: '#a884c4', clawAt: .4, stamens: [0, 4], stamen: .5, stamenSpread: .3, anther: '#6a4a7c', far: {n: 2}, size: .42, per: .8, along: [.3, 1], pose: 'out', light: 1.35},
  Karo: {head: 'ball', kind: 'bell', colour: '#6d1226', n: [4, 7], f: .17, r: .24, stem: .16, cover: .7, long: 1.3, throat: .8, lip: 1.25, waist: .8, lobe: .7, lobeCup: .5, boss: '#e8c04a', stalk: '#b9b89a', far: {n: 3}, size: .66, per: .48, along: [.7, 1], pose: 'down', outer: .5, light: 1.3},
  'Māpou': {head: 'spike', kind: 'fruit', colour: '#2b2238', n: [6, 16], f: .1, r: .06, from: .04, lean: .2, taper: 0, shrink: .1, sides: [5, 8], size: .9, per: .35, along: [.1, .8], pose: 'out', stalk: '#7c3a28'},
  'Kaikōmako': {head: 'cone', kind: 'open', colour: '#fffbf0', petals: 5, style: 'point', wide: .34, cup: .3, n: [26, 60], f: .055, r: .32, from: .1, lean: .5, stamens: [0, 5], stamen: .7, stamenSpread: .5, anther: '#f1e3b4', far: {kind: 'floret', rays: .46, n: 21, f: .084}, size: 2.4, per: 1.4, along: [.85, 1], pose: 'sun', outer: .95, light: 1.8},
  Houpara: {head: 'flat', kind: 'fruit', colour: '#2c1c33', shades: ['#2c1c33', '#4a2440', '#5f7a35'], n: [10, 34], f: .115, r: .42, rise: .34, stem: .3, sides: [5, 8], size: .85, per: .4, along: [.88, 1], pose: 'up', stalk: '#7d8a48'},
  'Large-leaved Kōwhai': {head: 'ball', kind: 'bell', colour: '#ffcb14', shades: ['#ffd01a', '#ffdc3c', '#ffc60e'], n: [5, 7], f: .085, r: .27, stem: .16, cover: .32, long: 3.9, far: {sides: 4, f: .092}, throat: .75, lip: .85, waist: .6, lobe: .7, lobeCup: 1.1, stalk: '#8b7a34', size: .84, per: 4.3, along: [.1, 1], pose: 'plumb', bare: .6, light: 1.75},
  Akiraho: {head: 'cone', kind: 'puff', colour: '#efe3c4', n: [7, 20], hairs: [5, 13], hair: .1, core: .4, anther: '#e2c98c', f: .13, r: .3, from: .2, lean: .5, far: {kind: 'open', petals: 5, notch: .5, cup: .5, n: 10, f: .1}, size: 1.4, per: .6, along: [.6, 1], pose: 'up', outer: .75, light: 1.15},
  'Mountain Holly': {head: 'flat', kind: 'open', colour: '#fffefa', petals: 11, style: 'strap', wide: .13, cup: .1, n: [8, 11], f: .165, r: .46, rise: .24, stem: .2, boss: '#b98a34', bossSize: .24, bossHeight: .12, far: {kind: 'floret', petals: 6, rays: .3, bossSize: .28}, size: 1.55, per: 2.1, along: [.7, 1], pose: 'sun', outer: .95, light: 1.6},
  'Mountain Neinei': {head: 'cone', kind: 'fruit', colour: '#5e211a', shades: ['#5e211a', '#7a3023', '#481713'], n: [90, 190], f: .06, r: .42, from: .16, lean: .7, taper: .9, sides: [4, 6], stalk: '#8a3a22', stemWidth: .02, size: 5.5, per: 0, pose: 'up'},
}
export const coastFlowerOrgans = {
  'Kānuka': [0.1, 0.4, '#fffdf8'],
  Ngaio: [0.08, 0.35, '#fffdfa'],
  Karo: [0.08, 0.35, '#6d1226'],
  'Māpou': [0.08, 0.35, '#2b2238'],
  'Kaikōmako': [0.1, 0.45, '#fffbf0'],
  Houpara: [0.08, 0.4, '#2c1c33'],
  'Large-leaved Kōwhai': [0.12, 0.45, '#ffcb14'],
  Akiraho: [0.08, 0.4, '#efe3c4'],
  'Mountain Holly': [0.12, 0.45, '#fffefa'],
  'Mountain Neinei': [0.08, 0.45, '#5e211a'],
}

// prettier-ignore
export const coastShrubStyles = {
  Horopito: { fruit: { form: 'bead', cm: 0.9, count: 150, n: 2.2, along: 2, hang: 0.2, gloss: 0.3 } },
  Rangiora: { form: 'panicle', cm: 27, count: 40, n1: 4, fan: 0.75, planes: 2, lean: 0.9, round: 0.35, petals: 5, w: 0.42, climb: 0.2, foot: 0.08, branches: 20, forks: 13, floret: 0.032, width: 0.56, stalk: 0.009, eye: '#f6ecb8', eyeSize: 0.2, stem: '#e4dcc0', tone: 2.3, rise: -0.75, apart: 0.6 },
  Kawakawa: { form: 'spike', kind: 'berry', cm: 9, count: 95, w: 0.11, n: 120, floret: 0.046, taper: 'round', lean: 0.12, planes: 3, foot: 0.12, stem: '#6d8a3a', rise: 2.2, tone: 1.5, along: 1 },
  'Karamū': { fruit: { form: 'berry', place: 'head', head: 'globe', cm: 4.2, count: 500, n: 14, cards: 3, along: 4, hug: true, tone: 1.9 } },
  Taupata: { fruit: { form: 'berry', place: 'head', head: 'globe', cm: 3, count: 170, n: 9, cards: 3, along: 3, hug: true, tone: 1.9 } },
  Inaka: { form: 'spike', kind: 'bell', cm: 4.5, count: 120, w: 0.3, n: 9, floret: 0.17, taper: 'loose', nod: 1, lean: 0.6, planes: 2, stem: '#a8793f', tone: 1.5 },
}
export const coastShrubLeaves = {}
export const coastShrubHabits = {
  Rangiora: { stout: 1.7, leggy: true },
  Kawakawa: { stout: 1.2, leggy: true, zigzag: true, joints: 1.35, twigs: 1.9 },
  Taupata: { stout: 1.3 },
  Inaka: { stout: 1.1, leggy: true },
}

// Bend the straight grid of the last blade into an arc that tightens towards
// the tip, with both flanks raised into a channel. Works on the arrays.
export function bendBlade(batch, rows, width, size, dir, side, turn, fold) {
  const { pos, nor } = batch
  const first = batch.count - 3 * rows
  const o = 3 * (first + 1)
  let x = pos[o], y = pos[o + 1], z = pos[o + 2]
  const nx = side.y * dir.z - side.z * dir.y
  const ny = side.z * dir.x - side.x * dir.z
  const nz = side.x * dir.y - side.y * dir.x
  const step = size / (rows - 1)
  for (let row = 0; row < rows; row++) {
    const t = row / (rows - 1)
    if (row) {
      const mid = turn * (t - 0.5 / (rows - 1)) ** 1.35
      const c = cos(mid) * step, s = sin(mid) * step
      x += dir.x * c - nx * s
      y += dir.y * c - ny * s
      z += dir.z * c - nz * s
    }
    const angle = turn * t ** 1.35
    const c = cos(angle), s = sin(angle)
    const ax = nx * c + dir.x * s, ay = ny * c + dir.y * s, az = nz * c + dir.z * s
    for (let col = 0; col < 3; col++) {
      const e = (col - 1) * width * size
      const lift = abs(e) * fold * (1 - 0.5 * t)
      const i = 3 * (first + 3 * row + col)
      pos[i] = x + side.x * e + ax * lift
      pos[i + 1] = y + side.y * e + ay * lift
      pos[i + 2] = z + side.z * e + az * lift
      const k = (1 - col) * fold * 0.8
      const l = 1 / Math.sqrt(1 + k * k)
      nor[i] = (ax + side.x * k) * l
      nor[i + 1] = (ay + side.y * k) * l
      nor[i + 2] = (az + side.z * k) * l
    }
  }
}
