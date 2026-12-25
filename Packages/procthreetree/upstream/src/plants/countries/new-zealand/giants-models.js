import { Vector3 } from 'three'
import { random } from '../../../random.js'

// Parts of the New Zealand forest giants: scale and needle shoots, blade
// outlines, flat leafy sprays and inflorescences. The shared generators look
// these up by species name or by a profile option that only these trees set.
const { sin, cos, abs, min, max, PI, round, exp, hypot, atan2 } = Math

// layout, shoot length, blade length, half width, aspect, lateral shoots, options
export const giantBranchlets = {
  Miro: ['yew', 0.46, 21, 1.35, 1.12, 11],
  'Hall’s Tōtara': ['yew', 0.36, 29, 2.05, 1.16, 8, { burst: true }],
  'Silver Pine': ['cypress', 0.62, 4.2, 1.7, 1.1, 5, { plan: 'cord', burst: true, weep: 0.62 }],
  'Pink Pine': ['cypress', 0.24, 3.4, 1.8, 1.1, 7, { burst: true }],
  Kawaka: ['fan', 0.44, 5.6, 1.3, 1, 11, { plan: 'fern', angle: 0.93, fingers: 9, tilt: 0.5, gap: 3.1 }],
  Pāhautea: ['fan', 0.32, 3.4, 1.15, 1, 9, { plan: 'fern', angle: 0.72, fingers: 7, tilt: 1.12, gap: 2.4, square: true }],
}

// Long, thin whipcords that fork a few times at a narrow angle. Tiny scales
// are pressed to the cord, and most of the card stays empty.
export function cordShoot(p, profile, tile) {
  const { length, size, width, aspect, forks } = profile.branchlet
  const rand = random(p.seed + 9901 + 7297 * tile)
  const jitter = () => 2 * rand() - 1
  const span = profile.width * aspect * length
  const stems = [], needles = []
  const inside = (v) => v.set(max(-0.95 * span, min(0.95 * span, v.x)), max(0, min(0.98 * length, v.y)), v.z)
  function cord(from, angle, reach, order, side) {
    const parts = order === 0 ? forks + 1 : order === 1 ? 3 : 1
    let a = from, heading = angle
    for (let k = 0; k < parts; k++) {
      const run = (reach / parts) * (0.9 + 0.2 * rand())
      const b = inside(a.clone().add(new Vector3(run * sin(heading), run * cos(heading), run * (0.22 * jitter() - 0.06))))
      const axis = b.clone().sub(a), long = axis.length()
      if (long < 0.004) return
      axis.divideScalar(long)
      const radius = 0.0019 - 0.0003 * order
      stems.push({ a, b, radius, green: order > 0 || k > 0 })
      const flank = new Vector3(axis.y, -axis.x, 0).normalize(), face = flank.clone().cross(axis)
      const pairs = max(1, round(long / (size * 1.25)))
      if (order > 0 || k > 0) for (let i = 0; i < pairs; i++) {
        const root = a.clone().lerp(b, (i + 0.3) / pairs)
        const out = i % 2 ? face : flank
        for (const s of [-1, 1]) {
          const tip = root.clone().addScaledVector(axis, size * 0.95).addScaledVector(out, s * size * 0.42)
          const mid = root.clone().lerp(tip, 0.5).addScaledVector(out, s * size * 0.14)
          needles.push({ a: root, b: tip, mid, radius: width, flat: true, light: 0.32 + 0.16 * order + 0.22 * rand() })
        }
      }
      a = b
      if (order < 2 && k < parts - 1) {
        const s = (k + tile) % 2 ? -1 : 1
        cord(b, heading + s * (0.52 + 0.14 * jitter()), (reach - (reach / parts) * (k + 1)) * (order ? 0.8 : 0.88), order + 1)
        heading -= s * 0.1
      }
      heading += 0.07 * jitter() - 0.12 * heading
    }
  }
  cord(new Vector3(), 0.05 * jitter(), 0.97 * length, 0)
  return { stems, needles, buds: [], span, triangles: 8 * stems.length + 12 * needles.length }
}

// A flat, twice-divided frond of scale leaves. Side shoots alternate at even
// intervals along one leader and carry a comb of short cords in one plane.
export function fernShoot(p, profile, tile) {
  const kind = profile.branchlet
  const { length, size, width, angle, fingers, tilt, gap, square, forks } = kind
  const rand = random(p.seed + 9901 + 7297 * tile)
  const jitter = () => 2 * rand() - 1
  const span = profile.width * kind.aspect * length
  const stems = [], needles = []
  const bow = 0.06 * jitter()
  const leader = (t) => new Vector3(span * bow * sin(PI * t), length * 0.975 * t, -0.2 * span * t * t)
  const step = gap / 1000
  function cord(a, b, radius, age) {
    const axis = b.clone().sub(a), run = axis.length()
    axis.divideScalar(run)
    const flank = new Vector3(axis.y, -axis.x, 0).normalize()
    const face = new Vector3().crossVectors(flank, axis)
    stems.push({ a, b, radius, green: true })
    const n = max(1, round(run / step))
    for (let i = 0; i < n; i++) {
      const t = (i + 0.4) / n
      const root = a.clone().lerp(b, t)
      const reach = size * (1 - 0.3 * t ** 4) * (0.95 + 0.1 * rand())
      for (const s of [-1, 1]) {
        // Squared cords turn every second pair on to the two faces.
        const out = square && i % 2 ? face : flank
        const dir = out.clone().multiplyScalar(s * cos(tilt)).addScaledVector(axis, sin(tilt))
        const tip = root.clone().addScaledVector(dir, reach)
        const mid = root.clone().lerp(tip, 0.5).addScaledVector(axis, -0.06 * reach)
        needles.push({ a: root, b: tip, mid, radius: width, flat: true, light: 0.3 + 0.4 * age * t + 0.2 * rand() + (out === face ? 0.12 * s : 0) })
      }
    }
  }
  let last = leader(0)
  const count = 2 * forks
  for (let i = 0; i < count; i++) {
    const t = 0.05 + (0.87 * (i + 0.5)) / count
    const node = leader(t)
    stems.push({ a: last, b: node, radius: 0.0021 * (1.15 - t), green: t > 0.45 })
    last = node
    const side = (i + tile) % 2 ? -1 : 1
    // The outline is a long triangle, narrow again at the very base.
    const reach = span * 0.98 * (1 - t) ** 0.72 * min(1, 0.62 + 2.6 * t) * (0.9 + 0.16 * rand())
    const lean = angle * (1.06 - 0.32 * t) + 0.08 * jitter()
    const tip = node.clone().add(new Vector3(side * reach * sin(lean) * 1.02, reach * cos(lean) * 1.15, (0.1 * jitter() - 0.12) * reach))
    tip.y = min(tip.y, length * 0.965)
    const axis = tip.clone().sub(node), run = axis.length()
    axis.divideScalar(run)
    const flank = new Vector3(axis.y, -axis.x, 0).normalize()
    const pairs = max(1, round(fingers * (run / (span * 1.1))))
    let from = node
    for (let k = 0; k < pairs; k++) {
      const u = 0.12 + (0.78 * (k + 0.5)) / pairs
      const joint = node.clone().lerp(tip, u)
      cord(from, joint, 0.0011, 0.5)
      from = joint
      const long = run * (square ? 0.36 : 0.27) * (1 - u) ** 0.55 * min(1, 0.7 + u)
      for (const s of [-1, 1]) {
        const end = joint.clone().addScaledVector(flank, s * long * sin(angle * 0.92)).addScaledVector(axis, long * cos(angle * 0.92))
        end.z += 0.05 * long * jitter()
        cord(joint, end, 0.00075, 0.9)
      }
    }
    cord(from, tip, 0.0008, 1)
  }
  cord(last, leader(1), 0.001, 1)
  const seen = new Set()
  for (const { a, b, mid } of [...stems, ...needles]) for (const v of [a, b, mid]) if (v) seen.add(v)
  for (const v of seen) {
    v.x = max(-0.985 * span, min(0.985 * span, v.x))
    v.y = max(0, min(0.99 * length, v.y))
  }
  const limit = 4000
  if (needles.length > limit) {
    // Thin whole pairs evenly, so both sides of a cord stay clothed.
    const pairs = needles.length / 2, keep = limit / 2
    for (let i = 0; i < keep; i++) {
      const j = 2 * Math.floor((i * pairs) / keep)
      needles[2 * i] = needles[j]
      needles[2 * i + 1] = needles[j + 1]
    }
    needles.length = limit
  }
  return { stems, needles, buds: [], span, triangles: 8 * stems.length + 12 * needles.length }
}

// Half width of a blade at f, from petiole to apex.
const clamp = (x) => max(0, min(1, x))
const saw = (x) => x - Math.floor(x)
export const giantForms = {
  // Red beech: broad, with a few deep, sharp and unequal teeth that point forward.
  redBeech(f, x, side, variant) {
    const body = 0.93 * sin(PI * clamp(f)) ** 0.5 * (1.12 - 0.26 * f)
    const n = 6.6
    const tooth = saw((f - 0.09 * x) * n + 0.21 * side + 0.13 * variant)
    return body * (1 - (0.24 + 0.05 * sin(5 * f + variant)) * tooth * clamp(6 * f) * (1.05 - 0.3 * f))
  },
  // Hard beech: thicker and more even, a blunt tip and shallow rounded teeth.
  hardBeech(f, x, side, variant) {
    const body = 0.92 * sin(PI * clamp(0.02 + 0.93 * f)) ** 0.44 * (0.95 + 0.12 * f)
    const wave = sin(PI * saw(f * 9 + 0.18 * side + 0.1 * variant)) ** 0.7
    return body * (1 - 0.105 * (1 - wave) * clamp(5 * f))
  },
  // Mountain beech: a small entire heart-based triangle drawn out to a point.
  mountainBeech: (f) => 0.94 * min(1, f / 0.16) ** 0.5 * (1 - clamp((f - 0.12) / 0.88) ** 1.45) ** 0.92,
  // Black beech: an entire oblong with a round tip.
  blackBeech: (f) => 0.93 * sin(PI * clamp(f)) ** 0.37,
  // One wedge of a tānekaha phylloclade: narrow foot, lobed outer margin.
  celery(f, x, side, variant) {
    const wedge = 0.97 * min(1, f / (0.66 + 0.04 * side)) ** 1.12
    const top = clamp((1 - f) / 0.3) ** 0.55
    const lobe = saw(f * 4.4 + 0.24 * side + 0.17 * variant)
    return min(wedge, 0.97 * top) * (1 - 0.46 * lobe ** 1.3 * clamp((f - 0.24) * 4))
  },
  // Mountain toatoa keeps a single thick blade with blunt shallow lobes.
  toatoa(f, x, side, variant) {
    const body = 0.95 * min(1, f / 0.64) ** 0.95 * clamp((1 - f) / 0.36) ** 0.42
    const lobe = 0.5 - 0.5 * cos(2 * PI * (f * 4.2 + 0.2 * side + 0.21 * variant))
    return body * (1 - 0.24 * lobe ** 2 * clamp((f - 0.34) * 5))
  },
  // Rewarewa: a stiff parallel-sided strap with coarse, blunt saw teeth.
  rewarewa(f, x, side, variant) {
    const body = 0.94 * min(1, f / 0.2) ** 0.75 * clamp((1 - f) / 0.17) ** 0.52
    return body * (1 - 0.25 * saw(f * 12 + 0.31 * side + 0.13 * variant) * clamp((f - 0.08) * 7))
  },
}

// Flat sprays for leaf tile 1. Coordinates are fractions of the spray length,
// with 0.42 on either side of the leader. `sprig` in the leaf profile sets
// the arrangement; blades are stamped from tile 0.
const room = 0.415
function place(leaves, x, y, angle, size, width) {
  const dx = size * sin(angle), dy = size * cos(angle)
  const over = abs(x + dx) + 0.6 * width * size * abs(cos(angle)) - room
  const k = over > 0 ? max(0.35, 1 - over / max(0.001, abs(dx))) : 1
  if (y + dy * k > 0.985 || y + dy * k < 0.005) return
  leaves.push([x, y, dx * k, dy * k])
}
export function paintSprig(stamp, profile, length, rand, foot) {
  const { width, sprig } = profile
  // `span` is the drawn size of a spray, so that small blades need no tiny cards.
  const { style = 'ranks', forks = 7, angle = 0.95, gap = 0.62, turn = 0.95, opposite, rise = 0.12, thick = 1 } = sprig
  const leaves = [], stems = []
  const j = () => 2 * rand() - 1
  const lean = 0.05 * j()
  const tip = 1 - length * (style === 'whorl' ? 0.75 : 0.9)
  // Leave the first row of the tile empty as padding.
  stems.push([0, foot, lean, tip - foot, 1.5 * thick])
  // A leafy axis: two ranks of blades in the plane of the spray.
  function row(x, y, dx, dy, from = 0.12) {
    const long = hypot(dx, dy), heading = atan2(dx, dy)
    const sites = max(1, round((long * (1 - from)) / (length * gap * (opposite ? 1.7 : 1))))
    for (let k = 0; k < sites; k++) {
      const t = from + ((1 - from) * (k + 0.35)) / sites
      for (const s of opposite ? [-1, 1] : [k % 2 ? 1 : -1])
        place(leaves, x + dx * t, y + dy * t, heading + s * (turn + 0.2 * j()) * (1 - 0.25 * t), length * (0.78 + 0.22 * rand()) * (1 - 0.14 * t), width)
    }
    place(leaves, x + dx, y + dy, heading + 0.12 * j(), length * (0.82 + 0.16 * rand()), width)
  }
  if (style === 'whorl') {
    // Mountain toatoa crowds its blades round the end of each short shoot.
    const whorl = (x, y, heading, count, size) => {
      for (let k = 0; k < count; k++) {
        const t = count > 1 ? (2 * k) / (count - 1) - 1 : 0
        place(leaves, x, y, heading + 1.25 * t + 0.16 * j(), size * (1 - 0.2 * abs(t)) * (0.88 + 0.2 * rand()), width)
      }
    }
    for (let i = 0; i < forks; i++) {
      const t = 0.1 + (0.72 * (i + 0.4 * rand())) / forks
      const s = i % 2 ? 1 : -1
      const x = lean * t, y = tip * t
      const reach = (room - length * 0.72) * (1 - 0.45 * t) * (0.8 + 0.2 * rand())
      const dy = min(tip - y, reach * (0.75 + 0.35 * rand()))
      stems.push([x, y, s * reach, dy, thick])
      whorl(x + s * reach, y + dy, s * 0.62, 5, length)
      whorl(x + s * reach * 0.5, y + dy * 0.5, s * 0.5, 2, length * 0.82)
    }
    whorl(lean, tip, 0, 6, length)
  } else {
    for (let i = 0; i < forks; i++) {
      const t = 0.03 + (0.86 * (i + 0.3 * rand())) / forks
      const s = i % 2 ? 1 : -1
      const x = lean * t, y = tip * t
      const bend = angle * (1 - 0.28 * t) + 0.09 * j()
      const wide = (room - length * 0.5) * min(1, 0.72 + 1.6 * t) * (1 - t ** 1.7) ** 0.8
      const reach = max(length * 0.5, wide * (0.84 + 0.18 * rand()))
      const dx = s * reach * sin(bend) * 1.16
      const dy = min(max(0, tip - y), reach * cos(bend) + reach * rise)
      for (const f of opposite ? [1, -1] : [1]) {
        stems.push([x, y, f * dx, dy, thick])
        row(x, y, f * dx, dy)
      }
    }
    row(0, 0, lean, tip, 0.3)
  }
  for (const [x, y, dx, dy, w] of stems) stamp(x, y, dx, dy, w)
  // Draw from the back to the tip so that younger blades lie on top.
  leaves.sort((a, b) => a[1] + a[3] - b[1] - b[3])
  for (const [x, y, dx, dy] of leaves) {
    stamp(x, y, dx * 0.16, dy * 0.16, 0.7 * thick)
    stamp(x, y, dx, dy)
  }
}
export const sprigTwig = ({ sprig }) =>
  sprig?.twig && [1, 3, 5].map((i) => parseInt(sprig.twig.slice(i, i + 2), 16))

// Paths of the roots that clasp the trunk of an old rātā. Each climbs the bole
// in a slow twist, now sinking into the wood and now standing clear of it.
export function ropeRoots(p, count, axis) {
  const rand = random(p.seed + 5531)
  const roots = []
  for (let k = 0; k < count; k++) {
    const phase = ((k + 0.7 * rand()) / count) * 2 * PI
    const twist = (0.5 + 0.9 * rand()) * (rand() < 0.5 ? 1 : -1)
    const top = p.start * (0.62 + 0.5 * rand())
    const radius = p.radius * (0.17 + 0.17 * rand())
    const wave = 2 * PI * rand()
    const points = []
    for (let i = 0; i <= 18; i++) {
      const u = i / 18, t = 0.002 + top * u ** 1.25
      const bole = p.radius * (1 - t) ** 0.76
      const flare = 1.75 * exp(-u * 9) + 0.5 * exp(-u * 3)
      const depth = bole * (0.96 + flare + 0.16 * sin(7 * u + wave)) - radius * (0.35 + 1.2 * u ** 6)
      const a = phase + twist * u + 0.13 * sin(9 * u + wave)
      const point = axis(t).clone()
      point.x += depth * cos(a)
      point.z += depth * sin(a)
      point.y = i ? point.y : -0.02 * p.height
      points.push(point)
    }
    roots.push({ t: 0.004, radius, points })
  }
  return roots
}

const rata = {
  // Cymes of many small cups whose long red stamens merge into one brush.
  head: 'ball', kind: 'puff', colour: '#b3141a', airy: true, n: [5, 11], hairs: [9, 24], hair: 0.085, core: 0.13,
  hairCover: 0.68, boss: '#8f8f3c', anther: '#f23a22', f: 0.27, r: 0.17, stem: 0.16, cover: 0.62, pose: 'up', outer: 0.75,
}
export const giantFlowers = {
  // Dense raceme of dark red flowers with stiff, yellow-tipped styles.
  Rewarewa: {
    head: 'spike', kind: 'puff', colour: '#8f1526', filament: '#a01a2c', anther: '#98242c', n: 30, hairs: 6, hair: 0.1, core: 0.36, boss: '#6d1220', airy: true,
    far: { n: 14, hairs: 6, hair: 0.11, stemWidth: 0.05, stalk: '#9c1c2c' }, hairCover: 0.5, f: 0.25, r: 0.1, from: 0.16, lean: 0.12, leanTip: 0.7, taper: 0.1, shrink: 0.15, stemWidth: 0.025, stalk: '#6d2a24',
    size: 1.7, per: 0.36, pose: 'out', outer: 0.9, along: [0.3, 0.95], light: 1.25,
  },
  'Northern Rātā': { ...rata, n: [4, 11], hairs: [8, 26], hair: 0.07, anther: '#f02a22', size: 5, per: 4.3, along: [0.1, 1], outer: 0.5, crest: 0.08 },
  'Southern Rātā': { ...rata, n: [3, 6], hairs: [11, 38], f: 0.34, r: 0.15, colour: '#c40f22', anther: '#ff2b2b', boss: '#e8b23a', core: 0.16, size: 3.3, per: 2.75, along: [0.75, 1], outer: 0.7 },
  // Upright bottlebrush racemes, cream with a pink flush.
  Kāmahi: {
    head: 'spike', kind: 'puff', colour: '#fff4ea', boss: '#e7bdb4', core: 0.22, airy: true, n: 40, hairs: 11, hair: 0.15, hairCover: 0.55,
    far: { n: 9, hairs: 6, hair: 0.22, stemWidth: 0.06, stalk: '#f2dcd2' },
    anther: '#fff1ea', f: 0.13, r: 0.02, from: 0.12, lean: 0.2, leanTip: 0.9, taper: 0, shrink: 0.3, stemWidth: 0.014, stalk: '#9a5a48',
    size: 3.3, per: 1.65, pose: 'up', along: [0.6, 1], outer: 0.9, light: 1.5,
  },
  // Lily-of-the-valley bells hanging along slender racemes.
  Hīnau: {
    head: 'spike', kind: 'bell', colour: '#fffdf0', n: [5, 11], f: 0.085, r: 0.12, from: 0.18, lean: 0.35, leanTip: 0.8, taper: 0.1, shrink: 0.15,
    long: 1.35, throat: 0.8, lip: 0.95, waist: 0.7, lobe: 0.5, lobeCup: 0.9, stalk: '#a58a5c', stemWidth: 0.011,
    size: 1.8, per: 1.05, pose: 'hang', along: [0.2, 0.95], outer: 0.85, light: 1.4,
  },
  // Plum-like drupes with a grey bloom.
  Taraire: {
    head: 'ball', kind: 'fruit', profile: 'nut', colour: '#443a66', shades: ['#443a66', '#342c52', '#5c5480'], n: [2, 3], f: 0.15, girth: 0.68, r: 0.2, stem: 0.24,
    cover: 0.62, light: 1.7, sides: [6, 12], stalk: '#8a5a3a', stemWidth: 0.02, size: 0.9, per: 2.5, along: [0.9, 1.04], outer: 0.95, pose: 'out',
  },
  // Small red seed cones packed in the middle of a whorl of blades.
  'Mountain Toatoa': {
    head: 'ball', kind: 'fruit', profile: 'nut', colour: '#b8485c', shades: ['#b8485c', '#a03a50', '#cf7a80'], n: [3, 6], f: 0.16, girth: 0.95, r: 0.12, stem: 0.1,
    cover: 0.7, light: 1.3, sides: [5, 8], stalk: '#7d6a4c', stemWidth: 0.03, size: 0.75, per: 1.6, along: [0.86, 1], outer: 0.7, pose: 'up',
  },
  Miro: {
    kind: 'fruit', profile: 'nut', colour: '#c6283a', f: 0.4, girth: 0.78, stem: 0.24, stalk: '#5c6a35', sides: [7, 12],
    size: 0.19, per: 0.5, along: [0.3, 0.95], pose: 'plumb', tilt: 0.1, light: 1.2,
  },
}

// The share shed, the tint beneath and the lip colour of each torn layer.
const layers = (across, along, shed, under, lip, contrast) => ({ style: 'layers', across, along, shed, under, lip, contrast })
export const giantSkins = {
  Kawaka: layers(9, 2, 0.36, [1.2, 0.78, 0.52], [1.1, 1.12, 1.12], 1.1),
  Pāhautea: layers(11, 2, 0.4, [1.02, 0.74, 0.6], [1.16, 1.2, 1.2], 1.15),
  'Hall’s Tōtara': layers(13, 5, 0.36, [0.94, 0.68, 0.56], [1.1, 1.12, 1.1], 0.9),
}

// Density, size and colour of fruit and flowers on plain leaf profiles.
export const giantFlowerOrgans = {
  Rewarewa: [0.2, 0.8, '#8f1526'],
  Kāmahi: [0.2, 0.8, '#fff4ea'],
  Hīnau: [0.2, 0.8, '#fffdf0'],
  'Northern Rātā': [0.2, 0.8, '#ee2417'],
  'Southern Rātā': [0.2, 0.8, '#ec1c22'],
  Taraire: [0.074, 0.43, '#443a66'],
  Miro: [0.074, 0.43, '#c6283a'],
  'Mountain Toatoa': [0.074, 0.43, '#b8485c'],
}
