import { Color, MathUtils, Vector3 } from 'three'
import { random } from './rules.js'
import { surface } from './junction.js'
import { finAngle, fins } from './trunk-base.js'
import { plantKind, shrubs } from './plants/catalog.js'
import { countryTrees } from './plants/countries/index.js'
import { isNature } from './nature/catalog.js'
import { isRock } from './rocks/catalog.js'

// Leave specialised root systems and non-woody stems to their own generators.
const specialised = new Set([
  'Traveller’s Tree',
  'Cabbage Tree',
  'Mountain Cabbage Tree',
  'Joshua Tree',
  "Dragon's Blood Tree",
  'Quiver Tree',
  'Rhizophora racemosa',
  'Bald Cypress',
])

export function supportsSurfaceRoots(species, habit) {
  return (
    habit !== 'uprooted' &&
    !isNature(species) &&
    !isRock(species) &&
    !plantKind[species] &&
    !shrubs[species] &&
    !specialised.has(species) &&
    !['frond', 'pleated'].includes(countryTrees[species]?.shape) &&
    !/ (Palm|Tree Fern|Mangrove)$/.test(species)
  )
}

const { sin, cos, PI } = Math
const { smoothstep } = MathUtils
const up = new Vector3(0, 1, 0)
export function surfaceRoots(p, trunk, grids, links, joints) {
  if (!supportsSurfaceRoots(p.species, p.habit)) return
  const rng = random(p.seed ^ 0x4f1bbcdd)
  const relief = random(p.seed ^ 0x221b1097)
  const forks = random(p.seed ^ 0x2c359b1)
  const { radius: r, surfaceRoots: amount } = p
  const { wood, path } = trunk
  const paper = p.barkType === 'paper' || p.barkType === 'scroll'
  const bark = new Color()
  // Young, slender and smooth-barked stems barely show their roots.
  const sleek = paper || ['smooth', 'fine', 'lenticel', 'ringed', 'lace'].includes(p.barkType) || p.species === 'Queensland Kauri'
  const stout = (paper ? 0.05 : sleek ? 0.13 : 0.4) * (0.6 + 0.4 * smoothstep(r, 0.12, 0.45))
  const rim = Array.from({ length: trunk.sides }, (_, i) =>
    new Vector3().fromArray(wood.pos, i * 3).setY(0),
  )
  // Find the foot of the actual flare in this root's sector. On a tree
  // with buttresses this can be several times the nominal trunk radius.
  function collar(direction) {
    let best = -Infinity,
      foot
    for (const v of rim) {
      const radius = v.length()
      const alignment = direction.dot(v) / radius
      if (alignment < 0.97) continue
      const score = radius + r * 5 * (alignment - 1)
      if (score > best) {
        best = score
        foot = v
      }
    }
    if (!foot) return r
    direction.copy(foot).normalize()
    return foot.length()
  }

  // The height of the trunk wall over each distance out in one direction. A
  // root may lean on that wall, but never stands up beside a leaning stem.
  function wall(direction) {
    const stride = trunk.sides + 1
    const rows = Math.min(path.length - 1, Math.ceil((0.35 / trunk.reach) * (path.length - 1)))
    const v = new Vector3()
    const profile = []
    for (let row = 0; row <= rows; row++) {
      let out = 0,
        y = 0
      for (let s = 0; s < trunk.sides; s++) {
        v.fromArray(wood.pos, 3 * (row * stride + s))
        const d = direction.dot(v)
        if (d > out && d > 0.96 * Math.hypot(v.x, v.z)) {
          out = d
          y = v.y
        }
      }
      profile.push([out, y])
    }
    return (d) => {
      let i = 0
      while (i < rows && profile[i + 1][0] > d) i++
      if (i === rows) return profile[i][1]
      const [a, low] = profile[i],
        [b, high] = profile[i + 1]
      return a <= d ? 0 : low + ((high - low) * (a - d)) / (a - b)
    }
  }

  // Fade the trunk's own normals, colour and grain over the emerging ridge.
  function blend(pos, normal, colour, startAngle) {
    let i = 0
    while (i < path.length - 2 && path[i + 1].y < pos.y) i++
    const t = MathUtils.clamp(
      (pos.y - path[i].y) / Math.max(0.0001, path[i + 1].y - path[i].y),
      0,
      0.999,
    )
    const row = i + t
    const centre = path[i].clone().lerp(path[i + 1], t)
    const offset = Math.atan2(centre.z - pos.z, pos.x - centre.x) - startAngle
    let angle = startAngle + Math.atan2(sin(offset), cos(offset))
    if (trunk.plank) angle = finAngle(angle, (trunk.reach * row) / (path.length - 1))
    const col = (angle * trunk.sides) / (2 * PI)
    const base = surface(trunk, row, col)
    const mix = 1 - smoothstep(pos.distanceTo(base.pos) / r, 0.08, 0.94)
    if (!mix) return
    const uv = surface(trunk, row, col, true)
    // The root leaves the stem sideways. Keep the grain moving out along it
    // instead of holding one line of texels over the whole ridge.
    joints.push(wood.count, uv.u, uv.v - (0.4 * pos.distanceTo(base.pos)) / trunk.tileHeight, mix)
    colour.lerp(bark.setRGB(base.tint.x, base.tint.y, base.tint.z), mix)
    normal.lerp(base.normal, mix).normalize()
  }

  // The same root collar grows into a surface run as the slider increases.
  // A cross section has its seam on the ground and a rounded, raised crest.
  // Build the sections first so the normals follow the actual varying slope.
  function trace(base, direction, length, width, low, foot, fork = false, fin = false, over = null) {
    const random = fork ? forks : rng
    const side = direction.clone().cross(up)
    const phase = random() * 2 * PI
    const startAngle = Math.atan2(-direction.z, direction.x)
    const curve = (random() - 0.5) * 0.24
    const compact = amount === 0
    // Short toes run straight out. Bending one turns its tip into a hook.
    const long = fork ? 1 : smoothstep(amount, 0, 0.35)
    const curl = fork ? 1 : long * smoothstep((length - foot) / r, 0.3, 2.2)
    const drift = (random() - 0.5) * (0.06 + 0.37 * curl)
    const close = p.detail === 'closeup'
    const segments = fork ? 8 : compact ? (close ? 12 : 8) : close ? 24 : 16
    const sides = fork ? 8 : compact ? 10 : close ? 16 : 12
    grids.push(segments, sides, fork ? 2 : 1)
    links.push(-1, 0, 0)
    const colour = new Color()
    const sections = []
    for (let i = 0; i <= segments; i++) {
      const t = i / segments
      // Spend more of a short root's rings on the rounded end of the toe.
      const d = length * (compact ? sin((t * PI) / 2) : t)
      const bend = t * (curl * curve * sin(7 * t + phase) + drift * t + 0.018 * sin(14 * t - phase))
      const center = base
        .clone()
        .addScaledVector(direction, d)
        .addScaledVector(side, length * bend)
      // A root sinks through the soil line. The strip left above it narrows
      // with the square root of its height, which gives a blunt, round end.
      const out = d / length
      const sink = 1 - out ** 2
      const taper = MathUtils.lerp(
        0.004 + 0.996 * Math.sqrt(sink),
        0.008 + 0.992 * (1 - 0.49 * t) * Math.sqrt(1 - t ** 5),
        long,
      )
      const rough = 0.25 + 0.75 * long
      const swell = 1 + rough * (0.136 * sin(11 * t + phase) + 0.064 * sin(19 * t - phase))
      const shoulder = fork ? 0 : 1 - smoothstep(d, 0, foot + r * 1.2)
      // Leave the stem in a hollow curve, under the flare rather than above it.
      const lean = fork ? 0 : r * (low ? 0.2 : 1) * Math.max(0, 1 - d / (foot + r * 0.9)) ** 2
      const rise = over ? Math.min(lean, 0.8 * over(d)) : lean
      // Bury the open first ring inside its parent, including slender
      // forks whose first section turns sharply across a broader root.
      const inlet = i === 0 ? (fork ? 0.38 : fin ? 0.3 : 0.51) : 1
      // On a plank it widens towards the tip, so no edge breaks the thin fin.
      const spread = fin ? 0.25 + 0.75 * smoothstep(d, 0, foot) : 1
      const halfWidth = width * taper * swell * (1 + (fin ? 0 : 0.59) * shoulder) * inlet * spread
      const crest = low ? 0.25 + 0.065 * sin(13 * t + phase) : 0.94 + 0.16 * sin(8 * t + phase)
      const blunt = MathUtils.lerp(
        (sleek || fin ? 0.44 : 0.62) * Math.sqrt(sink),
        1 - 0.99 * smoothstep(t, 0.54, 1),
        long,
      )
      const height =
        halfWidth * crest * blunt +
        rise * (fin ? 0.38 : 1) * (1 - 0.99 * smoothstep(t, 0.54, 1)) +
        0.0004 * r
      sections.push({ center, halfWidth, height })
      trunk.extent = Math.max(trunk.extent ?? 0, center.length() + halfWidth)
    }
    let distance = 0
    for (let i = 0; i <= segments; i++) {
      const t = i / segments
      const { center, halfWidth, height } = sections[i]
      const prev = sections[Math.max(0, i - 1)]
      const next = sections[Math.min(segments, i + 1)]
      if (i) distance += center.distanceTo(prev.center)
      const tangent = next.center.clone().sub(prev.center)
      const slope = (prev.height - next.height) / tangent.length()
      const narrowing = (prev.halfWidth - next.halfWidth) / tangent.length()
      tangent.normalize()
      const across = tangent.clone().cross(up)
      const earth = (fork ? 1 : smoothstep((distance - foot) / r, -0.3, 1.9)) * (paper ? 0.82 : 0.23)
      for (let j = 0; j <= sides; j++) {
        const a = (2 * PI * j) / sides
        // Only the top of a partly buried root is visible. Flatten the
        // underside so the outer edges make contact along the ground.
        const rise = Math.max(0, -cos(a))
        const ridge = 1 + 0.046 * sin(5 * a + t * 5 + phase) + 0.034 * cos(3 * a - t * 8)
        const pos = center.clone().addScaledVector(across, -sin(a) * halfWidth * ridge)
        pos.y = height * rise * ridge
        const normal = across.clone().multiplyScalar(-sin(a) * height)
        normal.y = -cos(a) * halfWidth
        normal
          .addScaledVector(tangent, slope * rise * normal.y + narrowing * height * sin(a) ** 2)
          .normalize()
        const shade = (0.24 + 0.65 * rise) * (1 - 0.36 * t)
        colour.setRGB(1 - 0.88 * earth, 1 - earth, 1 - 1.065 * earth).multiplyScalar(shade)
        if (!fork && distance < foot + r) blend(pos, normal, colour, startAngle)
        const b = wood.count
        wood.vertex(pos, normal, j / sides + phase, distance / p.barkScale + phase, colour)
        if (i && j) wood.quad(b - sides - 2, b - sides - 1, b, b - 1)
      }
    }
    return sections
  }

  // Keep the seeded direction and the exposure bias of the original anchors.
  // Do not use their Y coordinates. A height-based attachment can otherwise
  // leave the entire root above ground on a tall tree with a slender stem.
  let index = 0,
    shallow = 0
  return (points) => {
    const delta = points.at(-1).clone().sub(points[0]).setY(0)
    const load = MathUtils.clamp(delta.length() / r, 1, 4.8)
    const direction = delta.normalize()
    // Give every plank its own root before doubling up on any of them.
    if (trunk.plank && index < fins)
      direction.set(cos((2 * PI * index) / fins), 0, sin((2 * PI * index) / fins))
    const radius = collar(direction)
    // A plank buttress already carries the root most of the way out.
    const fin = trunk.plank > 0 && radius > 2.4 * r
    const start = fin ? radius - 1.7 * r : Math.min(r * 0.38, radius * 0.35)
    const base = direction.clone().multiplyScalar(start)
    const foot = radius - start
    if (index % 3 === 0) shallow = index + Math.floor(relief() * 3)
    const low = index === shallow
    // Spare roots stay inside the planks unless they are exposed.
    const spare = trunk.plank > 0 && index >= fins
    const major = index++ % 2 === 0
    const reach = major ? 0.86 + rng() * 1.09 : 0.07 + rng() * 0.71
    const toe = (0.15 + rng() * 0.27) * Math.min(1, p.flare) * (fin ? 0.7 : stout)
    const length = foot + r * (load * (toe + amount * reach) - (spare ? 0.5 : sleek && !fin ? 0.09 : 0))
    const width =
      r * (major ? 0.51 : 0.37) * (fin ? 0.62 : 1) * (0.86 + rng() * 0.28) * (0.89 + 0.17 * p.flare)
    const sections = trace(base, direction, length, width, low, foot, false, fin, wall(direction))
    if (major && amount > 0) {
      // This exact centre ring is kept by every reduced mesh. Start the
      // fork inside it and let the fork emerge as more root is exposed.
      const mid = sections.length >> 1
      const { center, halfWidth } = sections[mid]
      const angle = (forks() < 0.5 ? 1 : -1) * (0.43 + forks() * 0.58)
      const branch = sections[mid + 1].center
        .clone()
        .sub(sections[mid - 1].center)
        .normalize()
        .applyAxisAngle(up, angle)
      const span = length * (0.23 + 0.245 * forks()) * (0.15 + 0.85 * amount)
      trace(center, branch, span, halfWidth * 0.73 * Math.sqrt(amount), low, 0, true)
    }
  }
}
