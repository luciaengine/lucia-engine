import { Vector3 } from 'three'
import { random } from './rules.js'
import { shootLength } from './shoot-layout.js'

// Nominal needle reach (mm) for drawing the fascicles. These are modelling
// values, not measured distributions. Keep the genus explicit. A common name
// like "Wollemi Pine" or the generic pine shape isn't enough to opt in.
const reach = {
  'Scots Pine': 52,
  'Italian Stone Pine': 125,
  'Eastern White Pine': 90,
  'Japanese Black Pine': 103,
  'Jack Pine': 34,
  'Great Basin Bristlecone Pine': 24,
  'Swiss Stone Pine': 72,
  'Mexican Blue Pine': 83,
  'Mexican Weeping Pine': 190,
  'Maritime Pine': 165,
  'Aleppo Pine': 87,
  'Gray Pine': 240,
  'Longleaf Pine': 310,
  'Ponderosa Pine': 180,
  'Himalayan Blue Pine': 140,
  'Lacebark Pine': 76,
  'Radiata Pine': 121,
  'Lodgepole Pine': 53,
  'Sugar Pine': 82,
  'Jeffrey Pine': 178,
  'Coulter Pine': 210,
  'Torrey Pine': 242,
  'Knobcone Pine': 116,
  'Bishop Pine': 110,
  'Western White Pine': 82,
  'Whitebark Pine': 58,
  'Limber Pine': 57,
  'Rocky Mountain Bristlecone Pine': 28,
  'Two-needle Pinyon': 39,
  'Loblolly Pine': 174,
  'Slash Pine': 228,
  'Shortleaf Pine': 94,
  'Pitch Pine': 98,
  'Red Pine': 135,
  'Virginia Pine': 53,
  'Austrian Pine': 130,
  'Mountain Pine': 54,
  'Canary Island Pine': 253,
  'Turkish Pine': 125,
  'Japanese Red Pine': 93,
  'Japanese White Pine': 48,
  'Chinese Pine': 126,
  'Korean Pine': 94,
  'Chir Pine': 255,
  'Dwarf Stone Pine': 55,
}

export function pineProfile(name, preset, width = 0.4) {
  if (!Object.hasOwn(reach, name)) return
  const needle = reach[name] / 1000
  // Match the preset's crown scale. Editing height alone keeps needle size stable.
  // Keep the stem longer than the longest terminal fascicle on dwarf forms.
  const foxtail = needle <= 0.03
  const length = foxtail
    ? 0.3
    : Math.max(0.24, needle * 1.95, Math.min(1.13, preset.height * preset.leafSize * 0.151))
  // The donor supplies needle flexibility. The editable droop control
  // changes branch direction without invalidating the leaf atlas.
  // Longleaf pine holds even its longest needles out in a round pom-pom.
  const weep =
    needle > 0.3
      ? 0
      : min(1, max(needle > 0.25 ? 0.4 : 0, ((preset.droop ?? 0) - 0.27) * 2.4))
  // One card stands for several real shoots on a tall tree. Draw its needles
  // longer in proportion, so that the tuft still shows across the whole crown.
  const drawn = foxtail ? needle : max(needle, min(needle * 2.5, length * 0.34))
  return {
    needle: drawn,
    length,
    weep,
    scale: length / preset.leafSize,
    // The two bristlecones carry several slim brushes along a twig. The others
    // need a wide card for a round tuft. Hanging needles fold into tassels.
    aspect: foxtail ? 1.15 : (0.5 / width) * (1 - 0.4 * weep),
    burst: !foxtail,
    foxtail,
  }
}

const { cos, sin, min, max, PI } = Math
const forward = new Vector3(0, 0, 1)

// Each year's terminal buds produce stems. Fascicles spiral around the new
// wood, with all the needles in one fascicle emerging from a single socket.
export function pineShoot(p, profile, tile) {
  const { length, needle, aspect, weep, foxtail } = profile.pine
  const span = length * profile.width * aspect
  const rand = random(p.seed + 5197 + 31583 * tile)
  const jitter = () => 2 * rand() - 1
  const stems = [],
    buds = [],
    needles = []
  const { tuft } = profile
  const fullness = 0.52 + 0.059 * profile.pairs
  const tip = length * 0.965 - needle * (foxtail ? 1.07 : 1)
  const lean = span * ((profile.bend ?? 0) + 0.19 * jitter())
  const phase = rand() * PI * 2
  const axisAt = (t) => new Vector3(lean * t + 0.085 * span * sin(PI * t), tip * t, span * 0.16 * t * t)
  function stem(a, b, radius, last) {
    stems.push({ a, b, radius })
    const dir = b.clone().sub(a).normalize()
    if (last) buds.push({ b, dir, radius: radius * 1.38 })
    const side = dir.clone().cross(forward).normalize()
    return { dir, side, front: side.clone().cross(dir) }
  }
  // Slope is the angle between the fascicle and the plane across the twig.
  function fascicle(base, { dir, side, front }, az, slope, splay, size, light) {
    const sag = foxtail ? 0 : weep
    for (let k = 0; k < tuft; k++) {
      const angle = ((k + 0.25 * jitter()) * 2 * PI) / tuft
      const theta = az + cos(angle) * splay
      const up = slope + sin(angle) * splay * 0.69
      const d = side
        .clone()
        .multiplyScalar(cos(theta))
        .addScaledVector(front, sin(theta))
        .multiplyScalar(cos(up))
        .addScaledVector(dir, sin(up))
      const b = base.clone().addScaledVector(d, size * (0.92 + 0.13 * rand()))
      let mid
      if (sag) {
        // A lax needle first points along the shoot, then bends out and down.
        // Keep a shared elbow in the atlas and solid mesh.
        mid = base.clone().lerp(b, 0.5).addScaledVector(dir, size * 0.1 * sag)
        mid.z += size * 0.12 * sag
        b.z -= size * 0.4 * sag
      }
      b.y = max(0.018 * length, b.y)
      needles.push({ a: base, mid, b, light: light + 0.24 * d.z + 0.29 * jitter() })
    }
  }
  if (foxtail) {
    // The short, persistent needles of the two bristlecones form a dense brush.
    // Side brushes leave the older wood and curve up beside the leading shoot.
    function brush(a, b, start, last) {
      const frame = stem(a, b, min(0.005, length * 0.011) * (start ? 0.8 : 1), last)
      const run = a.distanceTo(b)
      const sites = max(1, Math.round((run * fullness * 3400) / tuft))
      const turn = rand() * 2 * PI
      for (let i = 0; i < sites; i++) {
        const t = (i + 0.5 + 0.35 * jitter()) / sites
        const age = start + (1 - start) * t
        if (age < 0.05) continue
        const slope = profile.rise * 0.92 + 0.31 * age + 0.44 * (last ? t ** 4 : 0) + 0.2 * jitter()
        fascicle(
          a.clone().lerp(b, t),
          frame,
          turn + i * 2.39996 + 0.21 * jitter(),
          min(1.44, max(0.1, slope)),
          0.31 + 0.19 * rand(),
          needle * (0.72 + 0.36 * rand()) * (last ? 1 - 0.13 * t ** 7 : 1),
          0.08 + 0.52 * age,
        )
      }
    }
    const count = 4
    let origin = new Vector3()
    for (let i = 0; i <= count; i++) {
      const t = i === count ? 1 : 0.14 + (0.62 * (i + 0.3 * rand())) / count
      const node = axisAt(t)
      brush(origin, node, t * 0.7, i === count)
      if (i < count) {
        const sign = (i + tile) % 2 ? -1 : 1
        const run = tip * (0.34 + 0.16 * rand()) * (1.1 - 0.45 * t)
        const out = sign * min(run * 0.72, span * 0.96 - needle - sign * node.x)
        const joint = node.clone().add(new Vector3(out * 0.6, run * 0.34, span * 0.2 * jitter()))
        const end = node.clone().add(new Vector3(out, min(run * 0.92, tip - node.y), joint.z * 0.6))
        brush(node, joint, 0.25, false)
        brush(joint, end, 0.6, true)
      }
      origin = node
    }
  } else {
    // Needles last two or three years. The older wood is bare, so a branchlet
    // ends in one round tuft with straight needles all around the bud.
    const ratio = needle / length
    const laterals = profile.tipSpray && ratio > 0.3 ? 0 : ratio > 0.3 ? 2 : ratio > 0.2 ? 3 : 4
    const each = Math.round((68 * fullness) / (1 + 0.22 * laterals))
    function brush(a, b, frame, size) {
      const run = min(a.distanceTo(b) * 0.8, size * 0.5)
      const turn = rand() * 2 * PI
      for (let i = 0; i < each; i++) {
        const t = (i + 0.5 + 0.35 * jitter()) / each
        // The oldest needles bend back past the horizontal.
        const slope = -0.2 + (0.75 + 0.55 * profile.rise) * t ** 0.85 + 0.42 * t ** 5 + 0.7 * weep + 0.13 * jitter()
        fascicle(
          b.clone().addScaledVector(frame.dir, -run * (1 - t)),
          frame,
          turn + i * 2.39996 + 0.3 * jitter(),
          min(1.5, slope),
          0.035 + 0.05 * rand(),
          size * (0.8 + 0.2 * rand()),
          0.16 + 0.42 * t,
        )
      }
    }
    const radius = min(0.005, length * 0.011)
    let origin = new Vector3()
    for (let i = 0; i <= laterals; i++) {
      const last = i === laterals
      const t = last ? 1 : 0.16 + (0.5 * (i + 0.4 + 0.15 * jitter())) / laterals
      const node = axisAt(t)
      const frame = stem(origin, node, radius * (1 - 0.4 * t), last)
      if (last) brush(origin, node, frame, needle)
      else {
        const size = needle * (0.82 + 0.12 * rand())
        const sign = (i + tile) % 2 ? -1 : 1
        const across = max(span * 0.3, span * 0.97 - size)
        const b = new Vector3(
          node.x * 0.5 + sign * across * (0.86 + 0.14 * rand()),
          min(tip, node.y + across * (0.45 + 0.4 * rand())),
          node.z + span * 0.34 * sin(phase + 2.4 * i),
        )
        brush(node, b, stem(node, b, radius * 0.57, true), size)
      }
      origin = node
    }
  }
  // Fit even a very narrow custom atlas without cutting needles in half.
  let x = span * 0.96,
    y = length * 0.99
  for (const { mid, b } of needles) {
    x = max(x, Math.abs(b.x), Math.abs(mid?.x ?? 0))
    y = max(y, b.y, mid?.y ?? 0)
  }
  const sx = (span * 0.96) / x,
    sy = (length * 0.99) / y
  if (sx < 1 || sy < 1) {
    const seen = new Set()
    for (const { a, mid, b } of [...stems, ...needles]) {
      for (const v of [a, mid, b])
        if (v && !seen.has(v)) {
          seen.add(v)
          v.x *= sx
          v.y *= sy
        }
    }
  }
  // Limit unusually wide, densely edited sprays by retaining whole fascicles.
  const bent = !foxtail && weep > 0
  const limit = Math.floor((bent ? 4200 : 12000) / tuft)
  if (needles.length > limit * tuft) {
    const count = needles.length / tuft
    for (let i = 0; i < limit; i++) {
      const index = Math.floor((i * count) / limit) * tuft
      needles.copyWithin(i * tuft, index, index + tuft)
    }
    needles.length = limit * tuft
  }
  const triangles = 8 * stems.length + 24 * buds.length + (bent ? 12 : 4) * needles.length
  return {
    stems,
    needles,
    buds,
    length,
    span,
    triangles,
    needleScale: shootLength(p, profile.pine) / length,
  }
}
