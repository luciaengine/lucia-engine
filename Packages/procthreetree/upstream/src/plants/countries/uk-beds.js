import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1659, 'Orpine', 'Hylotelephium telephium', 'Wildlife farm',
    'dry rocky banks hedgerows woodland edge', 'flower perennial succulent pink stonecrop',
    'Compare the pale upright stems and fleshy grey-green leaves with the rounded clusters of dark pink stars.',
    flower(.56,.45,'#709266','#e44a89','orpine',10,.013,'#922145',8,.153,.048,.878)),
  plant(1670, 'Common Centaury', 'Centaurium erythraea', 'Wildlife farm',
    'short grassland heath tracks chalk banks', 'flower biennial pink lavender rosette opposite',
    'Trace the paired oval leaves up to the forks bearing five-lobed pink flowers with bright yellow anthers.',
    flower(.34,.404,'#75a143','#ec8ddd','centaury',5,.023,'#f4b320',4,.124,.035,.86)),
  plant(1685, 'Evening Primrose', 'Oenothera biennis', 'Wildlife farm',
    'disturbed ground sandy banks roadside', 'flower biennial yellow rosette spike',
    'Follow the pale midribs up to the yellow cups, each with four broad petals and a cross-shaped stigma.',
    flower(1.43,.275,'#608339','#ffeb24','primrose',12,.019,'#ecaa0a',3,.151,.022,.877)),
  plant(1698, "Gaura 'Whirling Butterflies'", 'Oenothera lindheimeri', 'Wildlife farm',
    'sunny gravel garden border well-drained', 'flower perennial white pink airy spikes',
    'Compare the pink buds with the open fans of white petals and long sweeping stamens on arching stems.',
    flower(.82,.432,'#628737','#fffaf8','gaura',11,.021,'#d66a81',15,.127,.015,.773)),
  plant(1699, 'Great Willowherb', 'Epilobium hirsutum', 'Wildlife farm',
    'wetland ditch riverbank pond margin', 'flower perennial magenta pink opposite toothed',
    'Look for paired, sharply toothed leaves and notched rose-purple petals around a projecting white cross.',
    flower(1.54,.275,'#628d46','#de3697','willowherb',9,.012,'#fff8ed',4,.083,.014,.855)),
  plant(1713, "Love-in-a-Mist 'Mulberry Rose'", 'Nigella damascena', 'Wildlife farm',
    'sunny garden border well-drained beds', 'flower annual pink feathery seedpods',
    'Look for a ruff of threadlike bracts around the rose-pink flowers and inflated, horned capsules.',
    flower(.47,.426,'#71a33b','#e46b98','nigella',5,.047,'#722344',6,.173,.0022,.938)),
  plant(1718, "Sedum 'Herbstfreude' (Autumn Joy)", 'Hylotelephium × mottramianum', 'Wildlife farm',
    'sunny garden border dry beds', 'flower perennial succulent pink bronze stonecrop',
    'Compare the broad flat heads, ageing from pink to rusty brown, with the oblong blue-green leaves.',
    flower(.56,.49,'#79a083','#ff9fa9','herbstfreude',14,.014,'#b53543',7,.161,.054,.86)),
  plant(1719, "Sedum 'Matrona'", "Hylotelephium 'Matrona'", 'Wildlife farm',
    'sunny garden border dry gravel', 'flower perennial succulent pale pink purple stonecrop',
    'Look for wine-red stems, purple-tinged oval leaves and clusters of pale pink star-shaped flowers.',
    flower(.59,.474,'#728071','#ffc9d3','matrona',12,.0135,'#b65169',6,.171,.066,.864)),
].map((entry) => ({ ...entry, draw }))

const { PI, sin, cos } = Math
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = PI * (3 - Math.sqrt(5))
const offset = (p, dir, d) => p.clone().addScaledVector(dir, d)
const at = (p, a, reach, rise) => offset(p, radial(a), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const orpine = s.form === 'orpine', matrona = s.form === 'matrona'
  const autumn = s.form === 'herbstfreude', stone = autumn || orpine || matrona
  const centaury = s.form === 'centaury', nigella = s.form === 'nigella'
  const primrose = s.form === 'primrose', gaura = s.form === 'gaura', willow = s.form === 'willowherb'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', closed = stage === 'buds' || stage === 'young'
  const fade = dry ? .94 : stage === 'faded' ? .45 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b49451'), fade)
  const tips = new Color(p.tips).lerp(new Color(autumn ? '#934023' : '#e3bc93'), autumn && fade ? .83 : fade)
  const core = new Color(s.core)
  const stem = leaf.clone().lerp(new Color(matrona || gaura ? '#842d48' : '#c6d87e'),
    matrona ? .92 * (1 - fade) : gaura ? .53 * (1 - fade) : .27)
  const bud = gaura && !dry ? core : stem.clone().lerp(tips, .26)
  const seed = stem.clone().lerp(new Color('#79442b'), dry ? .77 : .17)
  const vary = (range = .44) => 1 + (rng() - .5) * range * p.variation
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const r = s.size
  // Small projected views need a continuous stem even between widely spaced nodes.
  const line = p.detail === 'balanced' ? 2.72 * s.spread / (p.resolution ?? 512) : 0
  const radius = stone ? .0078 : centaury ? .005 : gaura ? .0022 : .0037
  function stalk(from, to, w, end) {
    tube(from, to, Math.max(w, line), Math.max(end, line), stem, centaury ? 4 : 6)
  }
  let bloomFocus
  function focus(point, axis, size) {
    if (!bloomFocus) bloomFocus = [...point.clone().multiplyScalar(p.height), size * p.height, ...axis]
  }

  // Twice-divided leaves and the finer whorl enclosing each Nigella flower.
  function feather(base, a, length, rise, bract) {
    const tip = at(base, a, length, rise)
    const width = Math.max(line * .46, s.bladeWidth * (bract ? .54 : 1))
    tube(base, tip, width, width * .22, leaf, 3)
    for (let j = 1; j <= 3; j++) {
      const joint = base.clone().lerp(tip, .2 * j)
      const size = length * (.64 - .1 * j)
      for (const sign of [-1, 1]) {
        const b = a + sign * (1.39 - .19 * j)
        const end = at(joint, b, size, size * (.66 + .38 * sin(b * 3)))
        tube(joint, end, width * .77, width * .16, leaf, 3)
        if (bract) continue
        const fork = joint.clone().lerp(end, .41)
        for (const side of [-1, 1]) {
          const dir = b + side * .79
          blade(fork, up, radial(dir), size * .7, width * .69, size * .54, .005,
            leaf, { rows: 3, cols: 2, shape: .36 })
          tube(fork, at(fork, dir + side * .33, size * .43, size * .32), width * .64, width * .13, stem, 3)
        }
      }
    }
  }

  function foliage(node, a, scale, slope) {
    const len = s.bladeLength * scale * vary(.28)
    const rise = Math.max(-node.y * .8, len * (slope + .61 * (rng() - .5) - .1))
    if (nigella) return feather(node, a, len, rise, false)
    const colour = leaf.clone().multiplyScalar(vary(.68))
    const arch = len * (stone ? .115 : .22)
    blade(node, up, radial(a), len, s.bladeWidth * scale, rise, arch, colour, {
      shape: stone || centaury ? .47 : .78, flare: stone ? .45 : centaury ? .26 : -.45,
      serration: willow ? .18 : stone ? .1 : 0, ripple: primrose ? .13 : .033,
      fold: stone ? .23 : .31, torsion: 1.48 * (rng() - .5), rows: stone || willow ? 12 : 8,
      tipColour: matrona ? colour.clone().lerp(stem, .33) : null,
    })
    if (primrose) blade(node, up, radial(a), len, .0012 * scale, rise + .0003, arch + .0004,
      stem.clone().multiplyScalar(1.38), { rows: 8, cols: 2 })
  }

  // One fork of a cyme. Centaury carries long-tubed corollas with five
  // protruding anthers. Stonecrop packs minute stars into adjacent domes.
  function cyme(base, a) {
    const reach = centaury ? .047 : orpine ? .058 : autumn ? .079 : .072
    const height = centaury ? .067 : .086
    const branches = centaury ? 3 : orpine ? 6 : 8
    for (let j = 0; j < branches; j++) {
      const b = a + (j - 1) * 2 * PI / (branches - 1)
      const cap = at(base, b, j ? reach * vary(.27) : 0, height * (j ? (autumn ? .85 : .69) : 1) * vary(.34))
      stalk(base, cap, radius * .51, radius * .26)
      if (j) blade(base, up, radial(b), reach * .78, reach * .22, height * .43, .012,
        leaf, { rows: 6, cols: 2, serration: stone ? .12 : 0 })
      for (let k = 0; k < s.count; k++) {
        const angle = b + k * turn
        const t = Math.sqrt(k / s.count)
        const flower = at(cap, angle, (centaury ? .041 : .54 * reach) * t, .034 * (1 - .61 * t * t) * vary(.7))
        const axis = offset(up, radial(angle), (stone ? 1.71 : .84) * t).normalize()
        const wheel = frame(axis)
        const size = r * vary()
        const colour = tips.clone().lerp(core, rng() * (autumn ? .68 : .27))
        tube(cap, flower, .002, .0014, stem, 3)
        const mouth = offset(flower, axis, centaury ? .024 : .003)
        tube(flower, mouth, .002, .29 * size, dry ? seed : bud, 4)
        if (closed || dry || k === s.count - 1) {
          bead(mouth, axis, size * .49, size * .67, dry ? seed : bud, 5, 3)
          continue
        }
        bead(mouth, axis, .24 * size, .33 * size, core, 5, 2)
        for (let m = 0; m < 5; m++) {
          const dir = wheel(m * 2 * PI / 5 + angle)
          blade(mouth, axis, dir, size, size * (centaury ? .36 : .29), .46 * size, -.14 * size, colour,
            { panel: 1, flare: centaury ? 1 : -.15, shape: centaury ? .51 : .87,
              rows: centaury ? 6 : 3, cols: centaury ? 4 : 2 })
          if (centaury) {
            const end = offset(offset(mouth, axis, .011), dir, .0044)
            tube(mouth, end, .00076, .00055, tips, 3)
            bead(end, axis, .0017, .0034, core, 5, 3)
          } else {
            const end = offset(offset(mouth, axis, .76 * size), dir, .43 * size)
            tube(mouth, end, .0006, .00044, tips, 3)
          }
        }
      }
    }
    focus(at(base, a, 0, height + (centaury ? .049 : .026)), offset(up, radial(a), .72).normalize(), reach * 1.88)
  }

  function mist(base, a, side) {
    const axis = offset(up, radial(a), .85).normalize()
    const wheel = frame(axis)
    const pod = dry || (side && stage === 'faded')
    const colour = tips.clone().lerp(new Color('#ffe2ed'), .7 * rng())
    for (let j = 0; j < 8; j++) {
      const angle = j * PI / 4
      // Drop the near bracts below the tilted corolla.
      feather(base, a + angle, r * vary() * 1.33, r * (.25 + .48 * rng() - .91 * cos(angle)), true)
    }
    focus(base, axis, r * 1.45)
    if (closed) return bead(offset(base, axis, .33 * r), axis, .32 * r, .4 * r, bud, 9, 5)
    const length = r * (pod ? 1.03 : .31)
    bead(offset(base, axis, length * .49), axis, pod ? .48 * r : .19 * r, length * .54, stem, 16, 8, 'ribbed')
    for (let j = 0; j < s.count; j++) {
      const dir = wheel(j * 2 * PI / s.count)
      const horn = offset(offset(base, axis, length * .8), dir, .14 * r)
      tube(horn, offset(offset(horn, dir, .34 * r), axis, pod ? .6 * r : .25 * r), .0022, .00045, stem, 4)
    }
    if (pod) return
    for (let j = 0; j < 15; j++) {
      const dir = wheel(j * turn)
      const scale = r * (1 - .032 * j)
      blade(base, axis, dir, scale, .34 * scale, r * (.08 + .024 * j), -.08 * r, tips,
        { panel: 1, tipColour: colour, shape: .56, flare: .66, notch: .13, ripple: .16, phase: j, cols: 6 })
      const anther = offset(offset(base, axis, .46 * r), dir, .38 * r)
      tube(base, anther, .0011, .0007, colour, 3)
      bead(anther, dir, .0016, .003, core, 5, 3)
    }
  }

  // The four petals spread radially in willowherb and evening primrose,
  // but form an upper fan above the descending filaments in gaura.
  function cup(base, a) {
    const axis = offset(radial(a), up, gaura ? .26 : .73).normalize()
    const vertical = up.clone().projectOnPlane(axis).normalize()
    const wheel = (angle) => vertical.clone().applyAxisAngle(axis, angle)
    const style = offset(base, axis, r * (gaura ? 1.33 : .82))
    const ivory = willow ? core : new Color(primrose ? '#fff493' : '#fffaf4')
    if (gaura) style.y -= .56 * r
    const throat = willow ? tips.clone().lerp(ivory, .32) : gaura ? tips.clone().lerp(bud, .29) : tips
    focus(base, axis, 1.4 * r)
    tube(base, style, .079 * r, .056 * r, ivory, 5)
    for (let j = 0; j < 4; j++) {
      const angle = (j - 1.5) * (gaura ? .94 : PI / 2)
      // Two overlapping lobes leave a real cleft in the willowherb silhouette.
      for (const lobe of willow ? [-.22, .22] : [0])
        blade(base, axis, wheel(angle + lobe), r, r * (gaura ? .287 : willow ? .321 : .61),
          r * (gaura ? .14 : .39 + .07 * lobe), -.12 * r, throat,
          { panel: 1, shape: gaura ? .72 : .44, flare: 1, notch: primrose ? .064 : 0,
            ripple: .073, phase: j + lobe, rows: willow ? 6 : 8, cols: willow ? 4 : 6, tipColour: tips })
      blade(base, axis, wheel(j * PI / 2), .28 * r, .085 * r, -.75 * r, .09 * r,
        gaura ? core : stem, { rows: 4, cols: 2 })
      tube(style, offset(style, wheel(j * PI / 2), r * .23), .044 * r, .033 * r, ivory, 4)
    }
    for (let j = 0; j < 8; j++) {
      const dir = wheel(gaura ? PI + (j - 3.5) * .31 : j * PI / 4)
      const end = offset(offset(base, axis, r * ((gaura ? 1 : .5) + .14 * sin(j * 4))), dir, r * (gaura ? .61 : .28))
      tube(base, end, .032 * r, .019 * r, ivory, 3)
      bead(end, dir, .056 * r, .114 * r, willow ? ivory : core, 5, 3)
    }
  }

  function raceme(base, a, side) {
    let node = base
    const spacing = (gaura ? .017 : willow ? .012 : .0063) * (side ? .86 : 1)
    for (let j = 0; j < s.count; j++) {
      const b = a + j * turn
      const t = j / s.count
      const end = at(node, a, spacing * (gaura ? .39 + .45 * t : .15), spacing)
      stalk(node, end, radius * (.65 - .41 * t), radius * (.65 - .41 * (j + 1) / s.count))
      const axis = offset(up, radial(b), (1 - t) * vary() * (gaura ? 1 : 1.36)).normalize()
      const size = r * vary(.35)
      const pod = dry || (!closed && j < 3)
      const neck = (willow ? 3.96 : gaura ? 1.56 : 2.32) * size * (1 - .58 * t)
      if (pod) {
        const len = size * (gaura ? .45 : willow ? 4.33 : 1.29)
        bead(offset(node, axis, len * .49), axis, size * .14, len * .53, seed, 6, 4, 'ribbed')
      } else {
        const point = offset(node, axis, neck)
        tube(node, point, .136 * r, .075 * r, stem, 5)
        if (closed || j > (gaura ? 5 : 6))
          bead(offset(point, axis, .38 * size), axis, size * .199, size * .47, bud, 7, 5, 'cone')
        else {
          if (willow || primrose) bead(point, axis, size * .28, size * .21, stem, 6, 3)
          cup(point, b)
        }
      }
      if (!gaura && j % 2 === 0) foliage(node, b, .34 - .26 * t, .45)
      node = end
    }
  }

  const head = stone || centaury ? cyme : nigella ? mist : raceme
  const nodes = { orpine: 16, primrose: 29, willowherb: 24, gaura: 19, nigella: 13, centaury: 9 }[s.form] ?? 10
  const branches = stone || gaura ? 0 : willow || primrose ? 4 : 2
  const paired = centaury || willow || matrona || autumn
  const phase = rng() * PI * 2
  const wind = p.variant === 'windswept' ? .18 * p.spread : 0
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + rng() * .31
    const height = s.stature * (i ? .71 + .26 * rng() : 1)
    const spread = p.spread * Math.sqrt((i + .08) / count) * vary(.27)
    const bend = .092 * (rng() - .5)
    const point = t => {
      const reach = gaura ? .11 + .34 * t * t : .19 + (stone ? .4 : .22) * t + .086 * sin(PI * t)
      const pos = at(new Vector3(), a, reach * spread, height * t)
      pos.x += p.lean * height * t + wind * t * t
      return pos.addScaledVector(radial(a + PI / 2), bend * sin(PI * t))
    }
    if (centaury || primrose) {
      for (let j = 0; j < 10; j++) foliage(point(.022), a + turn * j, 1.21 - .047 * j, .13)
    }
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes
      const start = point(t), end = point((j + 1) / nodes)
      stalk(start, end, radius * (1 - .35 * t), radius * (1 - .35 * (j + 1) / nodes))
      if (gaura && j > 12) continue
      const b = a + j * (paired ? PI / 2 : turn) + .51 * rng()
      const size = (stone ? .72 + .35 * sin(PI * t) : 1) - (stone ? .11 : gaura ? .88 : .54) * t
      const node = start.lerp(end, .22 + .57 * rng())
      foliage(node, b, size, .17 + .39 * t)
      if (paired) foliage(node, b + PI, size, .17 + .39 * t)
    }
    const top = point(1)
    head(top, a, false)
    for (let j = 0; j < branches; j++) {
      const b = a + j * (centaury ? PI : turn)
      const origin = point(Math.round(nodes * (centaury ? .54 : .34 + .4 * j / branches)) / nodes)
      const end = at(origin, b, p.spread * .32 * vary(), (height - origin.y) * (.62 + .32 * rng()))
      const elbow = offset(origin.clone().lerp(end, .54), radial(b), .016)
      stalk(origin, elbow, radius * .8, radius * .68)
      stalk(elbow, end, radius * .68, radius * .54)
      const joints = willow || primrose ? 8 : 4
      for (let k = 1; k <= joints; k++) {
        const t = 2 * k / (joints + 1)
        const joint = t < 1 ? origin.clone().lerp(elbow, t) : elbow.clone().lerp(end, t - 1)
        const size = .8 - t * .22
        foliage(joint, b + k * turn, size, .59)
        if (paired) foliage(joint, b + k * turn + PI, size, .59)
      }
      head(end, b, true)
    }
    if (!bloomFocus) focus(at(top, a, gaura ? .046 : 0, .055), offset(up, radial(a), 1).normalize(), .091)
  }
  return { count, bloomFocus }
}
