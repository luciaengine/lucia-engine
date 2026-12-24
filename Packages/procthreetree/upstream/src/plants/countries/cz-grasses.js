import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { grass, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1767, 'Wood Meadow-Grass', 'Poa nemoralis', 'Meadow grasses',
    'woodland shade forest edge', 'grass perennial fine airy green',
    'Short flag leaves stick out almost horizontally below the open tiers of tiny green spikelets.',
    grass(.59,.49,'#659343','#b0bd74','cloud',95,.0031,.378,.09,9,.218)),
  plant(1768, 'Timothy', 'Phleum pratense', 'Meadow grasses',
    'meadow pasture grassland verge', 'grass perennial upright cylindrical green',
    'Paired short points give the long, tightly packed green cylinders a bristly outline.',
    grass(.92,.366,'#609249','#a3b65b','brush',135,.0046,.435,.12,11,.126)),
  plant(1769, 'Mountain Melick', 'Melica nutans', 'Meadow grasses',
    'woodland shade rocky slopes', 'grass perennial nodding purple arching',
    'A row of nodding, chestnut and cream spikelets hangs beneath each slender arch.',
    grass(.47,.513,'#558039','#834853','pendant',73,.0062,.45,.105,7,.193)),
  plant(1770, 'European Feather Grass', 'Stipa pennata', 'Meadow grasses',
    'dry steppe rocky grassland slopes', 'grass perennial tufted fine silver feathery',
    'Long silver awns bend at the knee and sweep together above a tuft of rolled leaves.',
    grass(.67,.56,'#8c9953','#f2e7c7','featherAwn',208,.0016,.398,.081,8,.165)),
  plant(1771, 'Tor-Grass', 'Brachypodium pinnatum', 'Meadow grasses',
    'dry grassland chalk limestone slopes', 'grass perennial broad yellow green awned',
    'Long spikelets stand apart like the teeth of a double comb above yellow-green blades.',
    grass(.79,.458,'#92ac41','#a7a451','spike',112,.0061,.49,.142,8,.166)),
  plant(1772, 'Mat-Grass', 'Nardus stricta', 'Meadow grasses',
    'acid heath grassland mountain pasture', 'grass perennial tufted stiff purple',
    'Dark pointed spikelets line one side of the spike above a dense mat of bristle-like leaves.',
    grass(.268,.641,'#788743','#755869','comb',242,.0027,.573,.085,12,.238)),
  plant(1773, 'Valais Fescue', 'Festuca valesiaca', 'Meadow grasses',
    'dry steppe rocky slopes grassland', 'grass perennial tufted fine blue green',
    'Fine blue-green needles form a low cushion beneath narrow panicles of short-awned spikelets.',
    grass(.418,.455,'#6c9483','#b18d78','fine',294,.0017,.426,.048,15,.186)),
  plant(1774, 'Perennial Ryegrass', 'Lolium perenne', 'Meadow grasses',
    'grassland pasture meadow turf roadside', 'grass perennial tufted folded glossy',
    'Flat awnless spikelets sit edge-on in alternating notches of a zigzag stem.',
    grass(.493,.522,'#418239','#93a24e','spike',177,.0046,.388,.131,12,.249)),
  plant(1775, 'Yellow Oat-Grass', 'Trisetum flavescens', 'Meadow grasses',
    'meadow pasture grassland slopes', 'grass perennial golden airy awned',
    'Fine bent awns project from golden spikelets on the spreading lower branches of a triangular panicle.',
    grass(.661,.409,'#7e9f3e','#edc65c','fan',143,.0038,.382,.102,10,.179)),
  plant(1776, 'Forest Reedgrass', 'Calamagrostis arundinacea', 'Meadow grasses',
    'woodland clearing forest edge mountain', 'grass perennial tall arching purple',
    'Broad arching leaves climb tall stems bearing narrow, purple-flushed plumes with fine projecting awns.',
    grass(1.24,.405,'#50833f','#a5818a','silk',104,.0053,.596,.157,8,.202)),
].map((entry) => ({ ...entry, recipe: { ...entry.recipe, tuft: true }, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const offset = (point, dir, length) => point.clone().addScaledVector(dir, length)
const tint = (colour, light) => colour.clone().multiplyScalar(light)

// Tiers, branches per tier, lateral and axial reach relative to the head,
// spikelets per branch, spikelet length in metres.
const panicles = {
  cloud: [5, 3, 0.316, 0.32, 3, 0.0045],
  fine: [6, 1, 0.133, 0.24, 2, 0.0075],
  fan: [6, 3, 0.295, 0.252, 4, 0.0058],
  silk: [8, 3, 0.14, 0.365, 4, 0.006],
}

function draw(p, s, batch, rng) {
  if (!p.density) return { count: 0, bloomFocus: null }
  const { form } = s
  const wood = form === 'cloud',
    melick = form === 'pendant',
    reed = form === 'silk'
  const mat = form === 'comb',
    fescue = form === 'fine',
    feather = form === 'featherAwn'
  const tor = p.species === 'Tor-Grass',
    rye = form === 'spike' && !tor
  const rolled = mat || fescue || feather
  const stage = p.farmStage ?? p.variant
  const closed = stage === 'buds' || stage === 'young'
  const fade = stage === 'dry' ? 0.94 : stage === 'faded' ? 0.47 : 0
  const lush = p.variant === 'lush'
  const density = p.density * (p.variant === 'sparse' ? 0.43 : 1)
  const count = Math.ceil(s.count * density * (lush ? 1.27 : 1))
  const heads = Math.ceil(s.heads * density * (lush ? 0.4 : p.variant === 'seeded' ? 1.5 : 1))
  const straw = new Color('#c39e60')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stem = leaf.clone().lerp(new Color('#c3c976'), 0.36)
  const tip = closed ? stem : new Color(p.tips).lerp(new Color('#dec08c'), fade)
  const ivory = new Color('#fff0c4').lerp(straw, fade)
  const phase = rng() * Math.PI * 2
  const vary = (scale = 0.75) => 1 + (rng() - 0.5) * p.variation * scale
  const windswept = p.variant === 'windswept'
  const wind = p.lean + (windswept ? p.spread * 0.31 : 0)
  // A cutout already scales with the card. Thicken its fine strokes to
  // survive projection into half-resolution tiles, leaving the mesh at scale.
  const height = p.height * (batch.geometry && p.variant === 'short' ? 0.58 : 1)
  const line = batch.geometry ? 0 : (2.46 * s.spread) / p.resolution
  const { blade, tube, bead } = surfaces(batch, { ...p, height })
  function stalk(a, b, width, colour = stem, sides = 4) {
    tube(a, b, Math.max(width, line), Math.max(width * 0.69, line), colour, sides)
  }

  function ribbon(base, angle, reach, rise, arch, colour, stemLeaf = false) {
    const dir = radial(angle).multiplyScalar(reach)
    dir.x += wind * rise
    const length = dir.length()
    const half = s.size * vary()
    blade(base, up, dir.normalize(), length, Math.max(line, half), rise, arch, colour, {
      rows: rolled ? 6 : 9,
      cols: 2,
      fold: rolled ? 0.99 : rye ? 0.72 : 0.29,
      shape: wood || rye ? 0.23 : rolled ? 0.29 : 0.43,
      flare: wood ? -0.18 : -0.65,
      phase: angle,
      ripple: rolled ? 0.022 : 0.095,
      torsion: (rng() - 0.5) * (rolled ? 0.48 : 1.74),
    })
    // Follow the midrib of the less numerous stem leaves when an edge-on
    // blade would disappear between adjacent samples on a small card.
    if (stemLeaf && line > 0.002) {
      let prev = base
      for (let j = 1; j <= 7; j++) {
        const t = j / 7
        const mid = offset(base, dir, length * t).addScaledVector(up, rise * t + arch * 4 * t * (1 - t))
        tube(prev, mid, line, line * (j === 7 ? 0.21 : 1), colour, 4)
        prev = mid
      }
    }
  }

  // Two ranks of overlapping florets along a shared short axis.
  function scales(root, axis, side, length, n, colour) {
    const width = Math.max((tor ? 0.0021 : fescue ? 0.00112 : 0.00165) / s.height, 0.73 * line)
    const step = length / (n + 2)
    stalk(root, offset(root, axis, (n - 1) * step), width * 0.49, colour, 3)
    for (let j = 0; j < n; j++) {
      const start = offset(root, axis, j * step)
      const sign = j % 2 ? 1 : -1
      const end = offset(start, axis, step * 3).addScaledVector(
        side,
        sign * width * (closed ? 0.63 : 1.24),
      )
      const shade = tint(colour, 0.74 + (0.46 * j) / n + 0.14 * sign)
      tube(start, end, width, width * 0.19, shade, 4)
      if (!rye) {
        const point = offset(end, axis, step).addScaledVector(side, sign * width * 0.41)
        tube(end, point, width * 0.19, 0.00008, shade, 3)
      }
      if ((rye || tor) && !closed && !fade && j % 4 === 1) {
        const anther = offset(end, side, width * 0.76).addScaledVector(up, -0.0026 / s.height)
        tube(end, anther, 0.00032, 0.00085, ivory, 3)
      }
    }
  }

  function spike(base, axis, side, length, colour) {
    const n = tor ? 9 : mat ? 16 : 17
    const size = ((tor ? 0.035 : mat ? 0.009 : 0.014) / s.height) * (closed ? 0.54 : 1)
    let prev = base
    for (let i = 0; i < n; i++) {
      const t = i / (n - 1)
      const sign = mat || i % 2 ? 1 : -1
      const node = offset(base, axis, t * (length - size))
      if (rye) node.addScaledVector(side, sign * 0.0019)
      if (i) stalk(prev, node, mat ? 0.003 : 0.0018)
      const angle = (closed ? 0.09 : mat ? 0.64 : tor ? 1.39 : 0.39) * (1 - 0.86 * t ** 3) * vary()
      const dir = offset(axis, side, sign * angle).normalize()
      const shade = tint(colour, vary())
      if (mat) {
        const end = offset(node, dir, size * vary())
        tube(node, end, Math.max(0.0051, line), 0.0008, shade, 4)
        tube(end, offset(end, dir, 0.009), 0.0008, 0.0001, shade.clone().lerp(ivory, 0.4), 3)
      } else scales(node, dir, rye ? side.clone().cross(axis) : side, size * vary(), tor ? 10 : 6, shade)
      prev = node
    }
  }

  function cylinder(base, axis, length, colour) {
    const around = frame(axis)
    const radius = Math.max(line * 1.54, closed ? 0.0032 : 0.0046)
    const end = offset(base, axis, length)
    tube(base, end, radius, radius * 0.92, tint(colour, 0.78), 7)
    tube(end, offset(end, axis, 0.004), radius * 0.92, 0.0003, colour, 7)
    const pale = colour.clone().lerp(ivory, 0.45)
    for (let i = 0; i < 82; i++) {
      const side = around(i * turn)
      const node = base.clone().lerp(end, i / 82)
      const edge = offset(node, side, radius * 1.19).addScaledVector(axis, 0.005)
      tube(node, edge, 0.0027, 0.00186, tint(colour, vary(1.11)), 4)
      for (const sign of [-1, 1]) {
        const point = offset(edge, axis, 0.0027).addScaledVector(around(i * turn + sign * 0.62), 0.0022)
        tube(edge, point, 0.00085, 0.00009, pale, 3)
      }
      if (!closed && !fade && i % 4 === 1) {
        const anther = offset(edge, side, 0.0036).addScaledVector(axis, -0.002)
        tube(edge, anther, 0.00043, 0.00096, ivory, 3)
      }
    }
  }

  function nodding(base, axis, side, length, colour) {
    let prev = base
    const open = (closed ? 0.21 : 1) * vary(1.24)
    const n = 7 + Math.floor(4 * rng())
    const pale = closed ? stem : ivory.clone().lerp(stem, 0.36)
    for (let j = 1; j <= n; j++) {
      const t = j / n
      const node = offset(base, axis, length * t * (1 - 0.62 * t * open)).addScaledVector(
        side,
        length * t * (0.16 + 0.58 * t * open),
      )
      stalk(prev, node, 0.0016)
      const hook = offset(node, side, 0.014 * vary()).addScaledVector(axis, -0.009 * open)
      stalk(node, hook, 0.00095, stem, 3)
      const dir = offset(side, axis, closed ? 2 : -0.72 - 0.59 * t)
        .addScaledVector(side.clone().cross(axis), j % 2 ? 0.36 : -0.36)
        .normalize()
      const radius = Math.max(line, 0.0054 * vary())
      const mid = offset(hook, dir, 0.011)
      bead(mid, dir, radius, 0.012, tint(colour, vary()), 6, 4)
      for (const sign of [-1, 1]) {
        const edge = offset(mid, side.clone().cross(axis), sign * radius * 0.61)
        bead(offset(edge, dir, 0.0029), dir, radius * 0.53, 0.01, pale, 5, 3)
      }
      prev = node
    }
  }

  function awns(base, axis, side, length, colour) {
    const around = frame(axis)
    stalk(base, offset(base, axis, 0.8 * length), 0.0021)
    for (let i = 0; i < 5; i++) {
      const ray = around(i * turn)
      const node = offset(base, axis, (length * i) / 5)
      const knee = offset(node, axis, 0.091).addScaledVector(ray, 0.018)
      tube(node, knee, Math.max(0.0032, line), 0.0007, stem, 4)
      const reach = (closed ? 0.044 : 0.252) * vary()
      const lift = (closed ? 0.063 : 0.193) * vary(1.12)
      let prev = knee
      for (let j = 1; j <= 14; j++) {
        const t = j / 14
        const end = offset(knee, axis, lift * t * (2.32 - 1.39 * t))
          .addScaledVector(side, reach * t)
          .addScaledVector(ray, 0.041 * t * t + 0.009 * Math.sin(6 * t))
        const width = Math.max(line * 0.83, 0.00174 * (1 - 0.72 * t))
        tube(prev, end, width, width * 0.87, colour, 3)
        if (!closed) {
          for (const sign of [-1, 1]) {
            const hair = offset(end, ray, sign * 0.008 * Math.sin(t * Math.PI))
            tube(prev, hair, 0.00091, 0.00006, ivory, 3)
          }
        }
        prev = end
      }
    }
  }

  function panicle(base, axis, length, colour) {
    const [tiers, branches, width, lift, grains, size] = panicles[form]
    const around = frame(axis)
    const open = closed ? 0.13 : reed && fade ? 0.41 : 1
    stalk(base, offset(base, axis, (length * 0.93 * (tiers - 1)) / tiers), 0.00119)
    for (let j = 0; j < tiers; j++) {
      const t = j / tiers
      const node = offset(base, axis, length * 0.93 * t)
      for (let k = 0; k < branches; k++) {
        const angle = phase + j * turn + (k * Math.PI * 2) / branches + 1.31 * rng()
        const ray = around(angle)
        const end = offset(node, axis, lift * length * (1 - 0.59 * t) * vary(1.19)).addScaledVector(
          ray,
          width * length * open * (1 - 0.85 * t) * vary(1.36),
        )
        tube(node, end, Math.max(line * 0.72, 0.00091), Math.max(line * 0.55, 0.00041), stem, 3)
        for (let m = 1; m <= grains; m++) {
          const side = around(angle + m * turn)
          const from = node.clone().lerp(end, 0.37 + (0.63 * m) / grains)
          const reach = (1 - m / grains) * length * 0.128
          const root = offset(from, axis, reach * 0.64).addScaledVector(side, open * reach)
          if (m < grains) tube(from, root, Math.max(line * 0.52, 0.00051), 0.00028, stem, 3)
          const dir = offset(axis, ray, open * (form === 'fan' ? 0.81 : 0.32))
            .addScaledVector(side, 0.31 * open)
            .normalize()
          const scale = (size * vary()) / s.height
          const shade = tint(colour, vary(1))
          if (fescue) scales(root, dir, side, scale, 4, shade)
          else {
            const mid = offset(root, dir, scale * 0.37)
            const w = Math.max(0.00165 / s.height, line * 0.85)
            tube(root, mid, 0.00048, w, shade, 3)
            tube(mid, offset(root, dir, scale), w, 0.00019, shade, 3)
            if (!wood) {
              const bend = offset(mid, side, scale * 0.42).addScaledVector(axis, 0.25 * scale)
              tube(mid, bend, 0.00051, 0.00031, shade, 3)
              tube(bend, offset(bend, axis, scale), 0.00031, 0.00008, ivory, 3)
            }
          }
        }
      }
    }
  }

  const spread = p.spread
  const rootWidth = wood || melick || tor ? 0.294 : rye ? 0.24 : 0.135
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn
    const outer = Math.sqrt((i + rng()) / count)
    const foot = radial(a).multiplyScalar(rootWidth * spread * outer * rng())
    const reach = spread * (0.054 + outer ** (mat ? 1.37 : 1.69) * 0.54) * vary(1.13)
    const rise = s.rise * (1 - outer ** (rolled ? 3.6 : 2.35)) * vary(1.23)
    const arch = s.arch * (0.32 + 0.82 * outer) * vary(1.44)
    const colour = tint(leaf, vary(1.21))
    if (outer > 0.93 && !lush) colour.lerp(straw, mat ? 0.76 : 0.4)
    ribbon(foot, a + rng() - 0.5, reach, rise, arch, colour)
  }
  let bloomFocus
  const extent = spread * (windswept ? 0.68 : 1)
  for (let i = 0; i < heads; i++) {
    const a = phase + i * turn + 0.59 * (rng() - 0.5)
    const side = radial(a)
    const foot = side.clone().multiplyScalar(rootWidth * extent * rng())
    const length = s.panicle * (0.83 + 0.21 * rng()) * (closed ? 0.58 : 1)
    const top = (i ? 0.71 + 0.26 * rng() : 0.986) * (feather ? 0.69 : 1) * (closed ? 0.81 : 1)
    const splay = feather ? 0.19 : rolled || rye ? 0.51 : 0.36
    const lean = extent * splay * Math.sqrt(i / heads) * vary()
    const neck = offset(foot, side, lean)
    neck.y = top - length
    neck.x += wind * neck.y
    const joint = foot
      .clone()
      .lerp(neck, 0.22)
      .addScaledVector(radial(a + 1), 0.052 * spread)
    const girth = mat ? 0.0034 : wood || fescue ? 0.00161 : 0.00236
    stalk(foot, joint, girth * 1.44, rye ? new Color('#904444').lerp(stem, fade) : stem, 5)
    stalk(joint, neck, girth, stem, 5)
    const leaves = mat ? 0 : rolled ? 1 : reed ? 5 : 3
    for (let j = 0; j < leaves; j++) {
      const t = 0.12 + (0.73 * (j + rng() * 0.43)) / leaves
      const node = joint.clone().lerp(neck, t)
      stalk(joint.clone().lerp(neck, t - 0.1), node, girth * 1.56, tint(stem, 0.84), 5)
      const scale = (1 - 0.62 * t) * vary(1.28)
      const flag = wood && j === leaves - 1
      const reach = extent * scale * (rolled ? 0.25 : melick ? 0.38 : 0.54)
      const rise = scale * (reed ? 0.26 : 0.171) * vary(1.42)
      const arch = s.arch * scale * vary(1.4) * (melick || tor ? 0.52 : 1)
      ribbon(
        node,
        a + Math.PI * j + 0.53 * rng(),
        reach,
        flag ? 0.006 : rise,
        flag ? 0.009 : arch,
        tint(leaf, vary()),
        true,
      )
    }
    const axis = offset(up, side, lean * 1.27)
    axis.x += wind
    axis.normalize()
    const colour = tint(tip, vary())
    if (mat || tor || rye) spike(neck, axis, side, length, colour)
    else if (form === 'brush') cylinder(neck, axis, length, colour)
    else if (melick) nodding(neck, axis, side, length, colour)
    else if (feather) awns(neck, axis, radial(phase + 0.65 * Math.sin(i)), length, colour)
    else panicle(neck, axis, length, colour)
    if (!i) {
      const centre = offset(neck, axis, length * (melick ? 0.27 : 0.51))
      if (melick) centre.addScaledVector(side, length * 0.4)
      const radius = feather ? (closed ? 0.139 : 0.256) : length * 0.66
      if (feather) centre.addScaledVector(axis, radius * 0.66).addScaledVector(side, radius * 0.48)
      bloomFocus = [...centre.multiplyScalar(height), radius * height, ...radial(a + Math.PI / 2)]
    }
  }
  return { count: count + heads, bloomFocus }
}
