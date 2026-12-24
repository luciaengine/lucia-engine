import { countryGrasses } from './countries/index.js'
import { Color, Vector3 } from 'three'
import { surfaces, frame } from './surfaces.js'
import { leafyShoots, seedHead, seedHeads, tussocks } from './seed-heads.js'

const turn = Math.PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const radial = (a, length = 1) => new Vector3(length * Math.cos(a), 0, length * Math.sin(a))
const offset = (p, d, k) => p.clone().addScaledVector(d, k)
const tint = (c, k) => c.clone().multiplyScalar(k)

// The growth and projection passes share one unit-height surface stream.
// Blade length and outer arch are independent of the flowering stem height.
function tuft(height, spread, leaf, tips, form, count, size, rise, arch, heads, panicle) {
  return { height, spread, leaf, tips, form, count, size, rise, arch, heads, panicle }
}
export const meadowGrasses = {
  ...countryGrasses,
  'Blue Fescue': tuft(0.36, 0.74, '#769ba3', '#d8c898', 'fine', 740, 0.0054, 0.68, 0.067, 14, 0.193),
  'Mexican Feather Grass': tuft(
    0.78,
    0.64,
    '#899449',
    '#efdfb2',
    'silk',
    685,
    0.0033,
    0.62,
    0.16,
    48,
    0.31,
  ),
  'Kangaroo Grass': tuft(1.14, 0.55, '#758040', '#ac5732', 'forked', 276, 0.0084, 0.49, 0.16, 23, 0.25),
  'Fountain Grass': tuft(0.95, 0.73, '#6f903c', '#dab98a', 'brush', 510, 0.0062, 0.74, 0.28, 26, 0.184),
  'Chinese Silver Grass': tuft(
    1.85,
    0.61,
    '#55773b',
    '#f0dcc5',
    'fan',
    272,
    0.0109,
    0.76,
    0.27,
    19,
    0.205,
  ),
  'Pink Muhly': tuft(0.92, 0.675, '#527140', '#d87eac', 'cloud', 534, 0.0042, 0.51, 0.14, 81, 0.395),
  'Marram Grass': tuft(0.84, 0.49, '#8b975f', '#e7d59a', 'spike', 470, 0.0057, 0.84, 0.083, 19, 0.174),
  Cheatgrass: tuft(0.52, 0.54, '#978345', '#bd8154', 'drooping', 202, 0.0081, 0.56, 0.187, 18, 0.276),
}

// Convert legacy painted forms from stroke counts and widths to folded leaves.
// Each profile describes the flowering habit, leaf rise, arch, culms and head length.
const habits = {
  reed: ['fan', 0.47, 0.1, 12, 0.24],
  mist: ['cloud', 0.51, 0.19, 38, 0.33],
  plume: ['fan', 0.58, 0.29, 24, 0.34],
  hummock: ['spike', 0.78, 0.08, 7, 0.15],
  cascade: ['silk', 0.62, 0.35, 10, 0.22],
  natal: ['cloud', 0.52, 0.13, 25, 0.22],
  basket: ['drooping', 0.8, 0.16, 6, 0.15],
  millet: ['cloud', 0.62, 0.14, 11, 0.28],
  awn: ['forked', 0.69, 0.09, 15, 0.19],
  rice: ['cloud', 0.54, 0.18, 20, 0.21],
  hakone: ['silk', 0.66, 0.31, 8, 0.18],
  weeping: ['drooping', 0.63, 0.33, 17, 0.26],
  turkeyFoot: ['digits', 0.54, 0.13, 14, 0.16],
  moor: ['fine', 0.43, 0.18, 22, 0.22],
  tumble: ['digits', 0.64, 0.1, 7, 0.13],
  paired: ['bluestem', 0.66, 0.14, 15, 0.14],
  sasa: ['fine', 0.86, 0.09, 0, 0.1],
  floating: ['carpet', 0.5, 0.21, 9, 0.19],
  brush: ['brush', 0.58, 0.18, 12, 0.23],
  spike: ['spike', 0.61, 0.12, 16, 0.21],
  fine: ['fine', 0.75, 0.06, 12, 0.16],
  fan: ['fan', 0.72, 0.25, 15, 0.23],
  silk: ['silk', 0.67, 0.15, 28, 0.23],
  oats: ['pendant', 0.63, 0.21, 13, 0.26],
  trident: ['digits', 0.71, 0.14, 17, 0.16],
  spray: ['cloud', 0.67, 0.12, 24, 0.26],
  rye: ['drooping', 0.68, 0.16, 14, 0.2],
  comb: ['comb', 0.42, 0.11, 22, 0.15],
  pennant: ['comb', 0.58, 0.16, 19, 0.29],
  pendant: ['pendant', 0.45, 0.17, 18, 0.28],
  crest: ['spike', 0.52, 0.1, 19, 0.14],
  bunny: ['brush', 0.57, 0.12, 18, 0.086],
  feather: ['featherAwn', 0.45, 0.12, 15, 0.24],
  flameBlade: ['spike', 0.91, 0.055, 0, 0.16],
  tier: ['fan', 0.69, 0.18, 8, 0.19],
  brome: ['drooping', 0.62, 0.19, 11, 0.27],
  waterfall: ['silk', 0.66, 0.32, 23, 0.25],
  flocks: ['brush', 0.53, 0.19, 18, 0.21],
  whip: ['drooping', 0.64, 0.22, 14, 0.21],
  twin: ['bluestem', 0.71, 0.085, 13, 0.16],
  spokes: ['digits', 0.48, 0.2, 10, 0.28],
  needleFan: ['silk', 0.68, 0.13, 22, 0.19],
  tassel: ['fine', 0.73, 0.073, 17, 0.14],
  buffel: ['brush', 0.6, 0.12, 21, 0.18],
  sevan: ['spike', 0.69, 0.11, 15, 0.21],
}

export function meadowProfile(s) {
  if (s.panicle) return s
  const [form, rise, arch, heads, panicle] = habits[s.form]
  return {
    ...s,
    habit: s.form,
    form,
    count: s.count * 3,
    size: s.size * 0.62,
    rise,
    arch,
    heads,
    panicle,
  }
}

export function drawMeadow(batch, p, s, rng) {
  if (!p.density) return 0
  const tools = surfaces(batch, { ...p, height: 1 })
  const { blade, tube, bead } = tools
  const { form, spread } = s
  const head = seedHeads[p.species]
  const shoots = leafyShoots[p.species]
  const tussock = tussocks[p.species] ?? {}
  // Card strokes keep enough width to survive the projection into a small tile.
  const line = batch.geometry ? 0 : (1.2 * spread) / p.resolution
  const leaf = new Color(p.leaf),
    seed = new Color(p.tips),
    straw = new Color('#bea061')
  const lush = p.variant === 'lush'
  if (p.variant === 'dry') {
    leaf.lerp(straw, 0.84)
    seed.lerp(straw, 0.62)
  }
  const carpet = form === 'carpet'
  const share = shoots ? (shoots.tufted ?? 0) : 1
  const blades = Math.ceil(s.count * (tussock.count ?? 1) * (carpet ? 1.65 : 1) * share * p.density * (lush ? 1.28 : 1))
  const phase = 2 * Math.PI * rng()
  const stiff = form === 'fine' || form === 'spike'
  const push = tussock.push ?? (head ? 0 : form === 'silk' ? 0.156 : form === 'spike' ? 0.05 : 0)
  const variation = () => 1 + (rng() - 0.5) * p.variation
  for (let i = 0; i < blades; i++) {
    const a = i * turn + phase
    const outer = Math.sqrt((i + rng()) / blades)
    const foot = radial(a, spread * outer * (0.05 + 0.15 * rng()) * (tussock.root ?? 1))
    if (carpet) {
      // Creeping stolons root at the nodes, half sunk in the soil. Leaves stand
      // on the nodes and on side shoots that close the mat between the runners.
      const bearing = (i % 9) * turn
      const node = (Math.floor(i / 27) % 10) + 1
      const at = (n) => radial(bearing + 0.16 * Math.sin(n * 1.7 + bearing), n * 0.073 * spread)
      if (i % 27 < 9) {
        foot.copy(at(node))
        if (i < 270) tube(at(node - 1), foot, 0.004, 0.0035, leaf, 4)
      } else foot.copy(radial(i * turn * 7, 0.76 * spread * Math.sqrt(rng())))
      foot.add(radial(a, 0.02 * spread * rng()))
      foot.y = -0.02
    }
    // Low leaves of every length hide the foot of the clump and trail on the soil.
    const low = i % (tussock.low ?? 5) === 2
    const age = low ? 0.93 + 0.07 * rng() : outer ** (stiff ? 3.1 : 2.36)
    const reach = spread * (0.04 + outer ** 1.7 * (0.37 + 0.42 * rng())) * (low ? 0.45 + 0.55 * rng() : 1)
    const direction = radial(a + 0.63 * (rng() - 0.5))
    direction.x += push / Math.max(0.21, reach)
    const rise = s.rise * (tussock.rise ?? 1) * (0.72 + 0.34 * rng()) * (1 - age * (low ? 0.96 : (tussock.upright ?? (stiff ? 0.69 : 0.96))))
    const arch =
      s.arch * (tussock.arch ?? 1) * outer * (0.54 + 0.74 * rng()) * (p.arching ? 1.6 : 1) * (low ? 0.35 + 0.5 * rng() : 1)
    const dry = age > (lush ? 0.92 : 0.68) + rng() * 0.32
    const colour = leaf
      .clone()
      .lerp(dry ? straw : seed, dry ? 0.24 + 0.5 * rng() : 0.057 * rng())
      .multiplyScalar(variation())
    blade(
      foot,
      up,
      direction,
      reach,
      // Dead leaves roll up as they dry.
      s.size * (tussock.size ?? 1) * (0.54 + 0.68 * rng()) * (dry ? 0.6 : 1),
      rise,
      arch,
      colour,
      {
        rows: stiff || carpet || (head && s.size * (tussock.size ?? 1) * s.height < 0.0075) ? 8 : 12,
        ripple: stiff ? 0.035 : 0.112,
        // Only the tall leaves reach the light that turns them red.
        tipColour: s.habit === 'flameBlade' && !low ? seed : null,
        cols: 2,
        fold: form === 'spike' ? 0.87 : 0.34,
        shape: 0.42,
        flare: -0.65,
        phase: a,
        torsion: (rng() - 0.5) * (stiff ? 0.67 : 1.71) * (dry ? 1.5 : 1),
      },
    )
  }
  const tops = shoots ? drawShoots(tools, shoots, { p, s, leaf, straw, phase, variation, lush, line, rng }) : []
  const flowering = p.season ? Math.max(p.season.flowerOpen, p.season.seedFrac) : 1
  const heads = Math.ceil(s.heads * (head?.heads ?? 1) * p.density * flowering * (p.variant === 'seeded' ? 1.65 : lush ? 0.34 : 1))
  for (let i = 0; i < heads; i++) {
    const a = phase + turn * i
    const side = radial(a)
    if (head) {
      placeHead(tools, head, { p, s, i, heads, side, top: tops[Math.floor(((i + 0.5) * tops.length) / heads)], leaf, seed, line, variation, rng })
      continue
    }
    const foot = radial(a, rng() * spread * 0.19)
    const length = s.panicle * (0.81 + 0.31 * rng())
    const lean = (stiff ? 0.34 : 0.58) * spread * (0.1 + 0.9 * Math.sqrt((i + 0.2) / heads))
    const tall =
      form === 'matRush'
        ? 0.48 + 0.345 * rng()
        : form === 'silk'
          ? 0.61 + 0.39 * rng() - lean * 0.37
          : 0.77 + 0.211 * rng()
    const c = seed.clone().multiplyScalar(variation())
    const stem = leaf.clone().lerp(c, 0.41)
    const neck = radial(a, lean * 0.74)
    neck.x += push
    neck.y = tall - length
    const base = foot.clone().add(neck)
    const axis = side.clone().multiplyScalar(lean * 1.6)
    axis.x += form === 'silk' ? push * 2.5 + lean * 0.61 : push
    axis.y = 1
    axis.normalize()
    const around = frame(axis)
    const at = (t) => offset(base, axis, length * t)
    const radius = form === 'silk' ? 0.0011 : 0.0023
    tube(foot, base, radius * 1.2, radius, stem, 4)
    if (form === 'matRush') {
      // Small clusters at spaced nodes, each subtended by a pointed bract.
      tube(base, at(1), 0.0034, 0.0012, stem, 5)
      for (let j = 0; j < 7; j++) {
        const node = at(j / 7)
        const bearing = j * turn + a
        const bract = offset(node, around(bearing), 0.023).addScaledVector(axis, 0.058)
        tube(node, bract, 0.0047, 0.00025, stem, 4)
        for (let k = 0; k < 8; k++) {
          const end = offset(node, around(bearing + k * turn), 0.009 + 0.009 * rng())
          end.addScaledVector(axis, 0.009 + 0.017 * rng())
          tube(node, end, 0.0042, 0.0029, c, 5)
        }
      }
      continue
    }
    if (form === 'bluestem') {
      // Short, separated racemes along a rust-coloured upright culm.
      const pale = c.clone().lerp(new Color('#ffefd8'), 0.62)
      tube(base, at(1), 0.0019, 0.00067, c, 4)
      for (let j = 0; j < 6; j++) {
        const node = at(0.156 * j),
          ray = around(turn * j)
        const tip = offset(node, ray, 0.023).addScaledVector(axis, 0.081)
        tube(node, tip, 0.0022, 0.00042, c, 4)
        for (let h = 0; h < 9; h++) {
          const root = node.clone().lerp(tip, h / 10)
          tube(
            root,
            offset(root, around(h * turn), 0.0073).addScaledVector(axis, 0.023),
            0.00116,
            0.00027,
            pale,
            3,
          )
        }
      }
      continue
    }
    tube(base, at(1), radius, radius * 0.36, c, 4)
    if (form === 'brush' || form === 'spike') {
      const plume = form === 'brush'
      const n = plume ? 112 : 39
      for (let j = 0; j < n; j++) {
        const t = j / n
        const start = at(t)
        const width =
          (plume ? 0.023 : 0.008) * (0.56 + 0.45 * Math.sin(Math.PI * t)) * (1 - 0.62 * t ** 5)
        const end = offset(start, around(j * turn), width * variation()).addScaledVector(
          axis,
          0.026 * variation(),
        )
        tube(start, end, plume ? 0.0036 : 0.003, 0.00049, c, 3)
        if (plume) tube(end, end.clone().lerp(start, -0.47), 0.00093, 0.00016, c, 3)
      }
    } else if (form === 'forked') {
      // Rust-coloured sheaths and bent dark awns at spaced nodes.
      for (let k = 0; k < 6; k++) {
        const node = at(k / 6)
        const dir = around(k * turn)
        const elbow = offset(node, dir, 0.044 * variation()).addScaledVector(axis, 0.035)
        tube(node, elbow, 0.003, 0.0015, stem, 3)
        for (let b = 0; b < 5; b++) {
          const tip = offset(elbow, around(b * turn), 0.022 * variation()).addScaledVector(
            axis,
            0.049 * variation(),
          )
          tube(elbow, tip, 0.0064, 0.0009, c, 4)
          const knee = offset(tip, dir, 0.016).addScaledVector(axis, 0.017)
          const black = c.clone().multiplyScalar(0.26)
          tube(tip, knee, 0.0012, 0.00061, black, 3)
          tube(knee, offset(knee, axis, 0.032), 0.00062, 0.00018, black, 3)
        }
      }
    } else {
      const silk = form === 'silk'
      const n = silk ? 14 : 9
      for (let j = 0; j < n; j++) {
        const t = j / n
        const start = at(t * 0.89)
        const dir = around(turn * j)
        const width = length * (silk ? 0.156 : 0.124) * (1 - 0.72 * t) * variation()
        const ray = dir.multiplyScalar(width).addScaledVector(axis, length * (1 - t) * (silk ? 0.91 : 0.41))
        const end = start.clone().add(ray)
        const colour = c.clone().multiplyScalar(variation())
        tube(start, end, 0.00119, 0.00054, colour, 3)
        for (let k = 0; k < 5; k++) {
          const node = offset(start, ray, 0.18 + 0.79 * rng())
          const hair = offset(node, around(turn * k), 0.011 * variation())
          hair.addScaledVector(axis, (silk ? 0.072 : 0.024) * variation())
          tube(node, hair, 0.00196, 0.00022, colour, 3)
        }
      }
    }
  }
  return blades + tops.length + heads
}

// Leaves in two ranks along each stem. Creeping plants send their stems up from
// the joints of runners, others from a loose crown. Returns the stem tips.
function drawShoots({ blade, tube }, o, { p, s, leaf, straw, phase, variation, lush, line, rng }) {
  const { spread } = s
  const shoots = Math.ceil(o.shoots * p.density * (lush ? 1.2 : 1))
  const runners = o.runner ? 7 : 0
  const margin = o.margin ? new Color(o.margin).multiplyScalar(1.25) : null
  const cane = leaf.clone().lerp(straw, 0.28)
  // Each runner sets out from its own point and wanders, instead of forming a wheel.
  const along = (k, t) => {
    const a = phase + ((k + 0.32 * Math.sin(k * 5.1)) * 2 * Math.PI) / runners
    const drift = 0.2 * Math.sin(2.6 * t + k * 2.1) + 0.05 * Math.sin(9 * t + k * 3.7)
    return radial(a + 1.3, 0.16 * spread * (0.4 + 0.6 * Math.sin(k * 3.3) ** 2))
      .add(radial(a, (0.1 + 0.9 * t) * spread * o.runner * (0.76 + 0.24 * Math.sin(k * 7.3))))
      .add(radial(a + Math.PI / 2, drift * spread * t))
  }
  for (let k = 0; k < runners; k++)
    for (let j = 0; j < 9; j++) {
      const width = Math.max(line, o.ropes ?? o.stem * 0.9)
      // Lie on the ground and dip under it here and there.
      const lift = (point, t) => offset(point, up, width * (0.35 + 0.6 * Math.sin(8 * t + k * 2)))
      tube(lift(along(k, j / 9), j / 9), lift(along(k, (j + 1) / 9), (j + 1) / 9), width * (1 - 0.05 * j), width * (0.95 - 0.05 * j), tint(cane, 0.9), 4)
    }
  const tops = []
  for (let i = 0; i < shoots; i++) {
    const row = Math.floor(i / Math.max(1, runners)) / Math.ceil(shoots / Math.max(1, runners))
    // Several shoots share a joint where a runner carries tufts.
    const node = o.tuft ? Math.floor(i / o.tuft) : i
    const place = o.tuft ? 0.12 + 0.88 * ((node * 0.618 + 0.13 * Math.sin(node * 4.3) ** 2) % 1) : 0.08 + 0.92 * (1 - row) * (0.8 + 0.2 * rng())
    const foot = runners
      ? along(node % runners, place).add(o.tuft ? radial(i * turn, 0.035 * spread * rng()) : radial(0, 0))
      : radial(phase + i * turn, spread * (o.root ?? 0.3) * Math.sqrt((i + 0.4) / shoots) * (0.7 + 0.3 * rng()))
    const heading = phase + i * turn + (runners ? 2.4 * rng() : 0.7 * (rng() - 0.5))
    const out = radial(heading)
    const length = o.tall[0] + (o.tall[1] - o.tall[0]) * rng()
    const tilt = o.tilt * (0.35 + 0.95 * rng())
    // Stems lean out at the base and turn up towards the light.
    // A shoot leaves its runner along the ground and bends smoothly upright.
    const bend = (t) => (runners && !o.tuft ? 1 - Math.exp(-7 * t) : 0)
    const run = runners ? along(node % runners, place + 0.02).sub(along(node % runners, place)).normalize() : out
    const at = (t) =>
      foot.clone()
        .addScaledVector(run, 0.13 * length * bend(t))
        .addScaledVector(up, -0.11 * length * bend(t))
        .addScaledVector(out, length * Math.sin(tilt) * t * (1.3 - 0.45 * t))
        .addScaledVector(up, length * t * (Math.cos(tilt) + (1 - Math.cos(tilt)) * 0.6 * t))
    const girth = Math.max(line, o.stem)
    const shade = tint(cane, variation())
    const joints = runners && !o.tuft ? [0, 0.08, 0.18, 0.34, 0.6, 1] : [0, 0.25, 0.5, 0.75, 1]
    for (let j = 1; j < joints.length; j++) tube(at(joints[j - 1]), at(joints[j]), girth * (1 - 0.52 * joints[j - 1]), girth * (1 - 0.52 * joints[j]), shade, runners ? 4 : 5)
    const plane = heading + (rng() - 0.5) * 2.2 + Math.PI / 2
    for (let j = 0; j < o.leaves; j++) {
      const t = o.from + ((1 - o.from) * (j + (o.fan ? 1 : 0.5 + 0.4 * rng()))) / o.leaves
      const bearing = plane + (j % 2) * Math.PI + (rng() - 0.5) * (o.fan ? 1.9 : 0.8)
      const [size, width, droop] = o.leaf
      const long = size * (0.72 + 0.4 * rng()) * (1 - 0.35 * Math.abs(2 * t - 1.1))
      const angle = o.angle * (1.2 - 0.45 * t) * (0.8 + 0.4 * rng())
      const old = t < 0.34 && rng() < (o.old ?? 0.3) && !lush
      const colour = leaf.clone().lerp(straw, old ? 0.6 : 0.06 * rng()).multiplyScalar(variation() * (o.light ?? 1))
      const sink = droop * (0.7 + 0.6 * rng())
      blade(at(t), up, radial(bearing), long * Math.sin(angle), Math.max(line, width * (0.8 + 0.3 * rng())), long * (Math.cos(angle) - 0.62 * sink), long * 0.27 * sink, colour, {
        rows: size > 0.3 ? 9 : 7,
        cols: margin ? 4 : 2,
        fold: 0.3,
        shape: o.shape ?? 0.42,
        flare: -0.7,
        margin,
        phase: bearing,
        ripple: o.wave ?? 0.06,
        torsion: (rng() - 0.5) * 1.1,
      })
    }
    tops.push({ point: at(1), way: at(1).sub(at(0.9)).normalize() })
  }
  return tops
}

function placeHead(tools, o, { p, s, i, heads, side, top, leaf, seed, line, variation, rng }) {
  const { spread } = s
  const length = (o.length ?? s.panicle) * (0.82 + 0.32 * rng())
  const [low, high] = o.tall ?? [0.77, 1]
  const lean = 0.5 * spread * (o.lean ?? 1) * (0.1 + 0.9 * Math.sqrt((i + 0.2) / heads)) * (0.8 + 0.4 * rng())
  const axis = offset(up, side, lean * 1.15)
  if (o.sweep) axis.x += o.sweep * 3
  axis.normalize()
  // Stand the highest point of the bent head at its height on the plant.
  const nod = o.nod ?? 0
  let rise = 0
  for (let j = 0; j <= 8; j++) {
    const t = j / 8
    const branch = t <= (o.last ?? 1) ? (o.reach ?? 0) * (1 - (o.taper ?? 0.5) * t) * Math.max(0, Math.cos(o.open ?? 0)) * 0.85 : 0
    rise = Math.max(rise, axis.y * t * (1 - 0.3 * nod * t) - 0.62 * nod * t ** 3 + branch)
  }
  const tall = low + (high - low) * (i ? rng() : 1)
  const foot = top?.point ?? side.clone().multiplyScalar(rng() * spread * 0.15)
  const crest = Math.min(tall, 1) - length * rise
  let base, bend
  if (top) {
    // The culm goes on in the direction of its leafy shoot and curves into the head.
    axis.lerp(top.way, 0.5).normalize()
    const half = Math.max(0.03, crest - foot.y) / (top.way.y + axis.y)
    bend = offset(foot, top.way, half)
    base = offset(bend, axis, half)
  } else {
    base = offset(foot, side, lean * 0.6)
    if (o.sweep) base.x += o.sweep
    base.y = Math.max(foot.y + 0.03, crest)
    bend = offset(base, axis, -foot.distanceTo(base) * 0.42)
  }
  const c = seed.clone().lerp(leaf, o.green ?? 0).multiplyScalar(variation())
  const stem = leaf.clone().lerp(c, 0.4)
  const girth = Math.max(line, Math.min(0.0024, 0.0016 / Math.sqrt(s.height)))
  const at = (t) =>
    foot.clone().multiplyScalar((1 - t) ** 2).addScaledVector(bend, 2 * t * (1 - t)).addScaledVector(base, t * t)
  for (let j = 0; j < 3; j++) tools.tube(at(j / 3), at((j + 1) / 3), girth * (1.25 - 0.1 * j), girth * (1.15 - 0.1 * j), stem, 3)
  for (let j = 0; j < (o.leaves ?? 0); j++) {
    const t = 0.3 + (0.4 * (j + 0.5 * rng())) / o.leaves
    const dir = radial(Math.atan2(side.z, side.x) + 1.4 + j * Math.PI + rng())
    const long = 0.13 + 0.1 * rng()
    tools.blade(at(t), up, dir, long * 0.75, Math.max(line, s.size * 0.62), long * 0.35, long * 0.3, tint(leaf, variation()), { rows: 7, cols: 2, fold: 0.34, shape: 0.42, flare: -0.65, torsion: rng() - 0.5 })
  }
  seedHead(tools, o, { base, axis, side, length, height: s.height ?? p.height, colour: c, stem, line, vary: (k = 1) => 1 + (rng() - 0.5) * p.variation * k, rng })
}
