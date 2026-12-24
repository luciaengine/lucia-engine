import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { grass, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1600, 'Floating Sweet-Grass', 'Glyceria fluitans', 'Wildlife farm',
    'wetland stream pond ditch shallows', 'grass perennial aquatic floating ribbon',
    'Follow the reclining stems and floating ribbons to a narrow panicle with a few long, overlapping rows of florets.',
    grass(1,.56,'#63953d','#9ea963','floating',108,.005,.325,.064,9,.332)),
  plant(1650, 'Reed Sweet-Grass', 'Glyceria maxima', 'Wildlife farm',
    'wetland riverbank marsh ditch reedbed', 'grass perennial upright broad purple',
    'Compare the broad, abruptly pointed blades and spreading tiers of short purple-green spikelets with the narrow heads of Floating Sweet-Grass.',
    grass(1,.46,'#608c34','#907680','reed',105,.0094,.541,.149,8,.321)),
  plant(1662, 'Creeping Bent', 'Agrostis stolonifera', 'Wildlife farm',
    'damp grassland pasture marsh turf', 'grass perennial creeping stolons red',
    'Trace the leafy surface runners to upright shoots with red-flushed panicles that draw together after flowering.',
    grass(.376,.72,'#628e49','#ab665a','creeping',218,.006,.36,.082,14,.287)),
  plant(1707, "Cock's-Foot", 'Dactylis glomerata', 'Wildlife farm',
    'grassland meadow pasture roadside', 'grass perennial tufted folded clustered',
    'Look for folded grey-green leaves and triangular clusters of spikelets crowded on one side of each stiff branch.',
    grass(.94,.414,'#68905e','#a49179','cocksfoot',197,.0064,.49,.133,10,.174)),
  plant(1714, 'Meadow Foxtail', 'Alopecurus pratensis', 'Wildlife farm',
    'damp meadow pasture floodplain', 'grass perennial tufted cylindrical purple',
    'Look for a soft, blunt cylinder on each long bare stalk, with purple anthers projecting between fine awns.',
    grass(.873,.397,'#749643','#804266','foxtail',217,.0039,.434,.112,14,.105)),
  plant(1726, 'Yorkshire Fog', 'Holcus lanatus', 'Wildlife farm',
    'grassland meadow pasture woodland verge', 'grass perennial tufted hairy pink purple',
    'Compare the soft grey-green foliage and purple-striped stem bases with the pink-purple spikelets opening into airy plumes.',
    grass(.896,.427,'#88a374','#b16a88','fog',184,.0056,.447,.123,13,.211)),
  plant(1728, 'Common Bent', 'Agrostis capillaris', 'Wildlife farm',
    'acid grassland heath meadow turf', 'grass perennial fine airy purple',
    'Look above the fine, short leaves for widely spreading hairlike branches with tiny purplish spikelets at their tips.',
    grass(.514,.502,'#788e38','#976078','bent',269,.0034,.337,.091,16,.262)),
  plant(1730, 'Meadow Fescue', 'Schedonorus pratensis', 'Wildlife farm',
    'damp meadow grassland pasture', 'grass perennial tufted glossy paired',
    'Compare the unequal paired lower branches of the panicle. The shorter one carries just one or two long spikelets.',
    grass(.856,.383,'#568137','#989956','fescue',193,.0042,.529,.145,14,.214)),
  plant(1735, 'Upright Brome', 'Bromopsis erecta', 'Wildlife farm',
    'dry chalk limestone grassland slopes', 'grass perennial tufted erect awned',
    'Follow the stiff upright stems to ascending, flattened spikelets with short straight awns projecting beyond each floret.',
    grass(.968,.316,'#85914c','#a98167','brome',223,.0029,.391,.083,13,.171)),
].map((entry) => ({ ...entry, recipe: { ...entry.recipe, tuft: true }, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const offset = (origin, direction, distance) => origin.clone().addScaledVector(direction, distance)

// Branch tiers, rays per tier, lateral and axial reach as fractions of
// panicle length, spikelets per ray, spikelet length in metres.
const branches = {
  floating: [8, 1, 0.088, 0.29, 2, 0.028],
  reed: [8, 3, 0.39, 0.27, 6, 0.01],
  creeping: [6, 3, 0.205, 0.31, 4, 0.0029],
  cocksfoot: [6, 1, 0.39, 0.255, 21, 0.009],
  fog: [8, 3, 0.217, 0.38, 5, 0.006],
  bent: [5, 3, 0.365, 0.23, 4, 0.0027],
  fescue: [6, 2, 0.17, 0.28, 3, 0.016],
  brome: [5, 2, 0.153, 0.34, 2, 0.024],
}

function draw(p, s, batch, rng) {
  if (!p.density) return { count: 0, bloomFocus: null }
  const { form } = s
  const floating = form === 'floating',
    creeping = form === 'creeping'
  const reed = form === 'reed',
    fog = form === 'fog'
  const cocksfoot = form === 'cocksfoot',
    brome = form === 'brome'
  const stage = p.farmStage ?? p.variant
  const closed = stage === 'buds' || stage === 'young'
  const fade = stage === 'dry' ? 0.91 : stage === 'faded' ? 0.45 : 0
  const lush = p.variant === 'lush'
  const density = p.density * (p.variant === 'sparse' ? 0.45 : 1)
  const count = Math.ceil(s.count * density * (lush ? 1.27 : 1))
  const heads = Math.ceil(s.heads * density * (lush ? 0.38 : p.variant === 'seeded' ? 1.5 : 1))
  const straw = new Color('#bc9755')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stalk = leaf.clone().lerp(new Color('#c3bc71'), 0.32)
  const tips = closed ? stalk : new Color(p.tips).lerp(new Color('#e2c18b'), fade)
  const vary = () => 1 + (rng() - 0.5) * p.variation
  const phase = rng() * 2 * Math.PI
  const windswept = p.variant === 'windswept'
  const wind = p.lean + (windswept ? 0.39 * p.spread : 0)
  // Cards already apply short stature. Give projected culms a texel of width
  // even when their actual diameter would disappear between sample centres.
  const mesh = !!batch.geometry
  const height = p.height * (mesh && p.variant === 'short' ? 0.58 : 1)
  const line = mesh ? 0 : (2.22 * s.spread) / p.resolution
  const { blade, tube, strip } = surfaces(batch, { ...p, height })
  const stem = (a, b, r, end, colour = stalk) =>
    tube(a, b, Math.max(line, r), Math.max(line, end), colour, 5)
  function leafBlade(base, a, length, rise, arch, colour) {
    const dir = radial(a).multiplyScalar(length)
    dir.x += wind * rise
    const reach = dir.length()
    blade(base, up, dir.normalize(), reach, Math.max(0.84 * line, s.size * vary()), rise, arch, colour, {
      rows: 10,
      cols: 2,
      fold: cocksfoot ? 0.82 : 0.31,
      shape: reed ? 0.23 : 0.42,
      flare: -0.6,
      ripple: fog ? 0.13 : 0.071,
      phase: a,
      torsion: (rng() - 0.5) * 1.35,
    })
  }

  // Slender spikelets have two ranks of overlapping lemmas. Only the
  // brome extends each one into a stiff straight awn.
  function spikelet(base, axis, dir, size, colour) {
    const scales = floating ? 10 : brome ? 7 : 5
    const length = size * 0.41
    for (let j = 0; j < scales; j++) {
      const node = offset(base, axis, ((size - length) * j) / (scales - 1))
      const sign = j % 2 ? 1 : -1
      const end = offset(node, axis, length).addScaledVector(dir, sign * 0.0019)
      const tint = colour.clone().multiplyScalar(0.83 + (0.35 * j) / scales)
      tube(node, end, Math.max(line * 0.58, 0.0019), 0.00027, tint, 4)
      if (brome)
        tube(end, offset(end, axis, 0.007).addScaledVector(dir, sign * 0.002), 0.00042, 0.00008, tint, 3)
    }
  }

  function panicle(base, axis, length, a) {
    const around = frame(axis)
    const at = (t) => offset(base, axis, t * length)
    const colour = tips.clone().multiplyScalar(vary())
    if (form === 'foxtail') {
      // Silky glumes lie along a soft, blunt cylinder. A few anthers hang out.
      const glume = stalk.clone().lerp(new Color('#b9bfa6'), closed ? 0.2 : 0.5).lerp(colour, closed ? 0 : 0.14)
      const silk = glume.clone().lerp(new Color('#fffdf2'), 0.5)
      const radius = Math.max(0.0052, 1.54 * line)
      const girth = (t) => radius * Math.min(1, 0.62 + 5 * t, 0.42 + 4 * (1 - t))
      for (let j = 0; j < 6; j++)
        tube(at(j / 6), at((j + 1) / 6), girth(j / 6), girth((j + 1) / 6), glume.clone().multiplyScalar(0.72), 7, true)
      for (let i = 0; i < 170; i++) {
        const t = i / 170
        const ray = around(turn * i)
        const across = around(turn * i + Math.PI / 2)
        const node = offset(at(t * 0.97), ray, girth(t) * 0.82)
        const dir = offset(axis, ray, 0.42)
        const tint = glume.clone().multiplyScalar(vary())
        strip([node, offset(node, dir, 0.0034), offset(node, dir, 0.0078)], [0.0007, 0.0018, 0.0003], across, tint)
        strip([offset(node, dir, 0.004), offset(node, offset(axis, ray, 0.55), 0.0145)], [0.00042, 0.0001], across, silk)
        if (!closed && !fade && i % 9 === 0)
          strip([offset(node, ray, 0.002), offset(node, ray, 0.0052).addScaledVector(axis, -0.002)], [0.0003, 0.001], axis, colour)
      }
      return
    }
    if (cocksfoot) {
      // Dense, one-sided knots of flat spikelets. The lowest stands apart on
      // its own long branch; the rest crowd together towards the tip.
      const glume = stalk.clone().lerp(new Color('#cfd3a0'), 0.35).lerp(colour, closed ? 0 : 0.3)
      const side = around(a)
      stem(base, at(0.96), 0.0014, 0.0007, stalk)
      const knots = [
        [0, 0.36, 0.95, 0.25],
        [0.3, 0.17, 0.8, 0.24],
        [0.5, 0.07, 0.6, 0.23],
        [0.62, 0.05, -0.5, 0.2],
        [0.74, 0.04, 0.45, 0.2],
        [0.86, 0.02, 0.1, 0.17],
      ]
      for (const [t, reach, slope, size] of knots) {
        const open = closed ? 0.4 : fade ? 0.7 : 1
        const way = offset(axis, side, slope * open).normalize()
        const root = at(t)
        const hub = offset(root, way, length * reach * vary())
        if (reach > 0.05) stem(root, hub, 0.0011, 0.0008, stalk)
        const fan = frame(way)
        for (let m = 0; m < 26; m++) {
          const u = m / 26
          const ray = fan(m * turn).addScaledVector(side, 0.45)
          const start = offset(hub, way, length * size * 0.62 * u).addScaledVector(ray, length * size * 0.16 * Math.sin(Math.PI * (0.2 + 0.7 * u)))
          const dir = offset(way, ray, 0.55 * open * (1 - 0.6 * u)).normalize()
          const l = length * size * 0.46 * vary()
          const w = Math.max(line * 0.84, l * 0.16)
          const tint = glume.clone().multiplyScalar(0.74 + 0.5 * rng())
          tube(start, offset(start, dir, l), w, w * 0.12, tint, 3)
        }
      }
      return
    }
    const [tiers, rays, width, lift, grains, size] = branches[form]
    const spread = fog ? 0.42 + 0.65 * rng() : 1
    const open = closed ? 0.18 : creeping && fade ? 0.3 : spread
    const glume = stalk.clone().lerp(colour, fog ? 0.58 : 0.33)
    if (fog) glume.lerp(new Color('#f4dec6'), open * 0.39)
    stem(base, at(0.93), 0.0014, 0.00044, glume)
    for (let j = 0; j < tiers; j++) {
      const t = j / tiers
      const node = at(0.93 * t)
      for (let k = 0; k < rays; k++) {
        const short = form === 'fescue' && k === 1
        const angle = a + j * turn + (k * 2 * Math.PI) / rays + 0.6 * rng()
        const ray = around(angle)
        const reach = length * (short ? 0.46 : 1) * vary()
        const tip = offset(node, ray, width * open * (1 - 0.84 * t) * reach).addScaledVector(
          axis,
          lift * (1 - 0.64 * t) * reach,
        )
        tube(
          node,
          tip,
          Math.max(line * 0.68, cocksfoot ? 0.0012 : 0.00077),
          Math.max(0.00033, line * 0.42),
          glume,
          3,
        )
        const n = short ? 1 + (j % 2) : grains
        for (let m = 1; m <= n; m++) {
          const side = around(angle + m * turn)
          // Dactylis concentrates its spikelets in one-sided terminal knots.
          const from = node.clone().lerp(tip, 1 - (cocksfoot ? 0.45 : 0.75) * (1 - m / n))
          const branch = (1 - m / n) * reach * open * (cocksfoot ? 0.062 : 0.119)
          const start = offset(from, side, branch).addScaledVector(axis, branch * 0.92)
          if (m < n) tube(from, start, 0.00053, 0.00022, glume, 3)
          const dir = axis
            .clone()
            .addScaledVector(ray, cocksfoot ? 0.75 : 0.21 * open)
            .addScaledVector(side, cocksfoot ? 0.61 : 0.24 * open)
            .normalize()
          const tint = glume.clone().lerp(colour, rng()).multiplyScalar(vary())
          const l = (size * vary()) / s.height
          if (brome || floating || form === 'fescue') spikelet(start, dir, side, l, tint)
          else {
            const mid = offset(start, dir, l * 0.43)
            const w = Math.max(line * 0.84, (cocksfoot ? 0.0024 : 0.00185) / s.height)
            tube(start, mid, 0.00048, w, tint, 3)
            tube(mid, offset(start, dir, l), w, 0.00019, tint, 3)
          }
        }
      }
    }
  }

  // Creeping bent and floating sweet-grass produce new shoots along runners.
  const nodes = []
  if (creeping || floating) {
    for (let i = 0; i < Math.ceil(heads / 2); i++) {
      let node = new Vector3()
      for (let j = 1; j <= 5; j++) {
        const step = p.spread * (windswept ? 0.069 : 0.092) * vary()
        const end = offset(node, radial(phase + i * turn + 0.7 * rng()), step)
        end.y = 0.007 + 0.014 * rng()
        stem(node, end, 0.0035, 0.0024)
        nodes.push(end)
        node = end
      }
    }
  }
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn
    const outer = Math.sqrt((i + rng()) / count)
    const foot = nodes.length
      ? nodes[i % nodes.length]
      : radial(a).multiplyScalar(p.spread * outer * 0.19 * rng())
    const flat = floating && i % 3 === 0
    const reach =
      p.spread * (flat ? 0.36 : 0.067 + outer ** 1.37 * (nodes.length ? 0.35 : 0.62)) * vary()
    const rise = flat ? 0.006 : s.rise * (1 - outer ** 2.6) * vary()
    const colour = leaf.clone().multiplyScalar(vary() * (0.75 + rng() * 0.49))
    if (outer > 0.9 && !lush) colour.lerp(straw, rng() * 0.48)
    leafBlade(foot, a + rng() - 0.5, reach, rise, flat ? 0.012 : s.arch * outer * vary(), colour)
  }
  let bloomFocus
  for (let i = 0; i < heads; i++) {
    const a = phase + i * turn
    const foot = nodes.length
      ? nodes[(i * 3) % nodes.length]
      : radial(a).multiplyScalar(p.spread * rng() * (reed ? 0.35 : 0.13))
    const length = s.panicle * (0.82 + 0.22 * rng()) * (closed ? 0.54 : 1)
    const top = (i ? 0.72 + 0.24 * rng() : 0.98) * (closed ? 0.74 : 1)
    const splay = brome || reed ? 0.27 : nodes.length ? 0.31 : 0.5
    const lean = p.spread * splay * Math.sqrt(i / heads) * vary() * (windswept ? 0.72 : 1)
    const neck = offset(foot, radial(a), lean)
    neck.y = top - length
    neck.x += wind * neck.y
    const girth = reed ? 0.0048 : 0.0023
    // A low, bent internode brings the reclining shoots up off their runners.
    const joint = foot.clone().lerp(neck, 0.23)
    joint.addScaledVector(radial(a + 0.77), p.spread * (nodes.length ? 0.13 : 0.045) * vary())
    if (floating) joint.y *= 0.54
    stem(foot, joint, girth * 1.4, girth * 1.16)
    stem(joint, neck, girth * 1.16, girth * 0.71)
    const leaves = reed ? 5 : 3
    for (let j = 0; j < leaves; j++) {
      const t = 0.08 + (0.77 * (j + 0.49 * rng())) / leaves
      const node = joint.clone().lerp(neck, t)
      const scale = (1 - 0.61 * t) * vary()
      const start = joint.clone().lerp(neck, t - 0.08)
      stem(start, node, girth * 1.6, girth * 1.45)
      if (fog && !j) {
        const stripe = new Color('#884665').lerp(stalk, fade)
        const around = frame(neck.clone().sub(joint).normalize())
        for (let k = 0; k < 5; k++) {
          const d = around((2 * Math.PI * k) / 5)
          tube(offset(start, d, girth * 1.55), offset(node, d, girth * 1.41), 0.00071, 0.0004, stripe, 3)
        }
      }
      leafBlade(
        node,
        a + Math.PI * j + 0.78 * rng(),
        p.spread * scale * (nodes.length ? 0.4 : 0.59),
        (reed ? 0.24 : 0.15) * scale * vary(),
        s.arch * scale * vary(),
        leaf.clone().multiplyScalar(vary()),
      )
    }
    const axis = radial(a)
      .multiplyScalar(lean * (floating ? 2.3 : 1.25))
      .add(up)
    axis.x += wind
    axis.normalize()
    panicle(neck, axis, length, a)
    if (!i) {
      const centre = offset(neck, axis, 0.54 * length).multiplyScalar(height)
      bloomFocus = [
        ...centre,
        0.64 * length * height,
        ...radial(a).addScaledVector(up, 0.18).normalize(),
      ]
    }
  }
  return { count: count + heads, bloomFocus }
}
