import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1572, 'Sweet Rocket', 'Hesperis matronalis', 'Wildlife farm',
    'woodland edge hedgerow garden', 'flower biennial scented lavender purple raceme',
    'Compare the four broad lavender petals with the toothed, pointed leaves and long slender pods below the flowers.',
    flower(.94,.32,'#57853d','#bd87e4','raceme',21,.014,'#d7ca5a',5,.19,.033,.895)),
  plant(1583, 'Turkish Rocket', 'Bunias orientalis', 'Wildlife farm',
    'grassland roadside field margin', 'herb perennial yellow lobed branched',
    'Trace the deeply lobed lower leaves up to much smaller stem leaves and dense yellow clusters above knobbly pear-shaped fruits.',
    flower(.9,.43,'#527a2e','#ffdd19','raceme',27,.0072,'#e59812',4,.32,.061,.925)),
  plant(1618, 'Weld', 'Reseda luteola', 'Wildlife farm',
    'chalk bank roadside disturbed ground', 'flower biennial yellow green spike wavy',
    'Look for narrow leaves with wavy edges and a long tapering spike of greenish yellow flowers above upright capsules.',
    flower(1.5,.22,'#66893a','#e6e785','spire',106,.0042,'#ffda44',3,.116,.012,.685)),
  plant(1619, 'Woad', 'Isatis tinctoria', 'Wildlife farm',
    'dry bank roadside garden chalk', 'flower biennial yellow glaucous branched',
    'Follow the blue-green clasping leaves to a cloud of tiny yellow flowers and hanging paddle-shaped fruits that darken as they ripen.',
    flower(1.16,.39,'#59877b','#ffe12a','raceme',26,.0053,'#efaf0c',3,.205,.028,.951)),
  plant(1627, 'Cuckooflower', 'Cardamine pratensis', 'Wildlife farm',
    'damp meadow pasture stream bank', 'flower perennial pink violet pinnate',
    'Compare the rounded basal leaflets with the narrow ones on the slender stem below each cluster of pale pink crosses.',
    flower(.54,.35,'#498048','#efd0f9','raceme',11,.018,'#ebc62b',7,.214,.025,.902)),
  plant(1671, 'Night-Scented Stock', 'Matthiola longipetala', 'Wildlife farm',
    'sunny garden border well drained', 'flower annual scented evening lilac purple',
    'Look for branching grey-green shoots bearing long narrow lilac petals with rippled edges and a pale throat.',
    flower(.45,.59,'#829580','#b681d7','raceme',9,.031,'#e4c778',7,.218,.038,.835)),
  plant(1708, "Dragon Cress 'Green Dragon'", 'Lepidium virginicum', 'Wildlife farm',
    'sunny garden field margin disturbed ground', 'flower annual white branched green pods',
    'Trace the sprays of small rounded green pods to the minute white flowers clustered at each tip.',
    flower(.46,.42,'#649336','#fffdf1','raceme',30,.0043,'#d5da7a',4,.195,.037,.818)),
  plant(1711, "Honesty 'Chedglow'", 'Lunaria annua', 'Wildlife farm',
    'garden woodland edge partial shade', 'flower biennial purple heart shaped silver pods',
    'Compare the toothed heart-shaped purple leaves with the pinkish-purple flowers and flat round pods that dry to silvery discs.',
    flower(.9,.36,'#65365b','#d857c2','raceme',15,.017,'#f1cb63',3,.173,.068,.87)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, a, reach, rise) =>
  base.clone().addScaledVector(radial(a), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { tube, bead, blade, compassLeaf } = surfaces(batch, p)
  const turkish = p.species === 'Turkish Rocket'
  const weld = p.species === 'Weld'
  const woad = p.species === 'Woad'
  const cuckoo = p.species === 'Cuckooflower'
  const stock = p.species === 'Night-Scented Stock'
  const dragon = p.species === "Dragon Cress 'Green Dragon'"
  const honesty = p.species === "Honesty 'Chedglow'"
  const small = turkish || woad || dragon
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const dry = stage === 'dry'
  const seed = dry || stage === 'ripe'
  const fade = dry ? .94 : stage === 'faded' ? .44 : seed ? .24 : 0
  const straw = new Color('#c09d64')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stalk = leaf.clone().lerp(new Color(honesty ? '#8d3f61' : '#cadd78'), .29)
  const tips = new Color(p.tips).lerp(straw, fade)
  const core = new Color(s.core)
  const pod = honesty ? new Color(dry ? '#f3ecd7' : '#87a25c') :
    woad && seed ? new Color('#432d43') : stalk.clone().lerp(straw, fade)
  const vary = (range = .45) => 1 + (rng() - .5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // A card uses half the atlas width. Keep each main stem at least one texel wide.
  const line = batch.geometry ? 0 : 2.4 * s.spread / p.resolution

  function foliage(base, a, t, scale = 1) {
    const length = s.bladeLength * (1 - .81 * t) * scale * vary(.28)
    const width = s.bladeWidth * length / s.bladeLength
    const rise = length * (.04 + .54 * t + .41 * rng())
    const colour = leaf.clone().multiplyScalar(vary())
    if (honesty && !dry) colour.lerp(new Color('#425533'), .46 * (.5 + .5 * Math.sin(a)))
    const dir = radial(a)
    if (cuckoo) {
      const basal = t < .1
      const end = at(base, a, length * .8, rise)
      tube(base, end, Math.max(.0019, line * .6), Math.max(.0008, line * .35), stalk, 4)
      for (let j = 0; j <= 4; j++) {
        const joint = end.clone().lerp(base, j * .2)
        for (const side of j ? [-1, 1] : [0])
          blade(joint, up, radial(a + side * (1 + .11 * j)), length * (basal ? .21 : .36),
            width * (basal ? 1 : .32), rise * .32, length * .048, colour,
            { flare: .72, shape: .46, rows: 5, cols: 3, torsion: .61 * Math.sin(j + a) })
      }
      return
    }
    if ((stock || dragon) && t < .23) {
      compassLeaf(base, dir, length, width, Math.atan2(length, rise), colour)
      return
    }
    if (turkish && t < .45) {
      // The arrow-like terminal lobe is much larger than the backward pointing pairs.
      const mid = at(base, a, length * .41, rise * .55)
      tube(base, mid, .0028, .002, stalk, 4)
      for (let j = 1; j <= 3; j++)
        for (const side of [-1, 1])
          blade(base.clone().lerp(mid, j / 3), up, radial(a + side * 1.87), width * (.51 + j * .22),
            width * .28, rise * .09, width * .12, colour, { serration: .19, rows: 8 })
      blade(mid, up, dir, length * .59, width, rise * .45, length * .06, colour,
        { flare: -1.3, serration: .13, rows: 16, ripple: .15 })
      return
    }
    const petiole = honesty || (woad && t < .16) ? length * .26 : 0
    const start = at(base, a, petiole, petiole * .56)
    if (petiole) tube(base, start, Math.max(.0026, line * .74), Math.max(.0017, line * .58), stalk, 4)
    if (honesty)
      for (const side of [-1, 1])
        blade(start, up, radial(a + side * 1.27), width, width * .55, .22 * width, 0, colour,
          { shape: .48, serration: .14, rows: 10, fold: .21 })
    if (woad && !petiole)
      for (const side of [-1, 1])
        blade(start, up, radial(a + 2.4 * side), width, width * .45, -.75 * width, 0, colour,
          { rows: 4, cols: 2 })
    blade(start, up, dir, length - petiole, dragon ? width * .5 : width, rise - petiole * .56, length * .13, colour, {
      flare: honesty ? -1.64 : woad && petiole ? .9 : -.25,
      serration: weld || woad || stock ? 0 : honesty ? .15 : .12,
      shape: honesty ? .39 : weld ? .43 : .78, rows: 18, fold: .26,
      ripple: weld ? .35 : .12, torsion: .55 * Math.sin(a), phase: a,
    })
  }

  function fruit(base, a, r) {
    if (honesty || dragon) {
      const radius = r * (honesty ? (seed ? 1.28 : .8) : 1.07)
      const centre = at(base, a, radius * .32, radius * .91)
      const normal = radial(a + Math.PI / 2)
      bead(centre, normal, radius, radius * .12, pod, honesty ? 16 : 7, 4)
      if (honesty && !dry)
        for (let i = -1; i <= 1; i++)
          bead(at(centre, a, radius * .48 * i, radius * Math.sin(i * 2 + a) * .38),
            normal, radius * .15, radius * .17, pod.clone().multiplyScalar(.63), 6, 3)
    } else if (woad) {
      blade(base, radial(a + Math.PI / 2), up, -r * 4.5, r * .86, 0, .24 * r, pod,
        { flare: 1.18, fold: .35, shape: .51, rows: 6 })
    } else if (turkish || weld) {
      bead(at(base, a, 0, r * .55), up, r * .65, r * .85, pod, 8, 4, turkish ? 'lemon' : 'ribbed')
    } else {
      const length = r * (cuckoo ? 3.4 : stock ? 4.4 : 5.3)
      const end = at(base, a, length * (cuckoo ? .22 : .64), length * .78)
      tube(base, end, r * .1, r * .054, pod, 5)
      if (stock)
        for (const side of [-1, 1])
          tube(end, at(end, a + side * 1.1, .22 * r, .29 * r), .054 * r, .012 * r, pod, 3)
    }
  }

  function floret(base, a, r, tilt, colour) {
    const axis = up.clone().applyAxisAngle(radial(a + Math.PI / 2), tilt)
    const around = frame(axis)
    const throat = base.clone().addScaledVector(axis, r * (stock ? .8 : .26))
    tube(base, throat, r * .13, r * .24, stalk, 5)
    bead(throat, axis, r * .24, r * .19, core, 6, 3)
    for (let j = 0; j < 4; j++) {
      const dir = around(a + j * Math.PI / 2)
      blade(throat, axis, dir, r, r * (stock ? .203 : cuckoo ? .49 : .406),
        r * (.17 + .1 * Math.sin(a + j)), -.09 * r, colour, {
          panel: 1, flare: stock ? .68 : 1.08, shape: stock ? .75 : .51,
          ripple: stock ? .32 : .094, phase: a + j, torsion: stock ? .55 : .12,
          rows: small ? 4 : 7, cols: small ? 2 : 4, tipColour: tips,
        })
    }
    if (!small)
      for (let j = 0; j < 6; j++) {
        const tip = throat.clone().addScaledVector(around(j * Math.PI / 3), r * .16)
          .addScaledVector(axis, r * (j % 3 ? .28 : .19))
        tube(throat, tip, r * .025, r * .017, colour, 3)
        bead(tip, axis, r * .052, r * .092, core, 4, 3)
      }
  }

  // Weld carries a fan of divided petals above a cushion of yellow anthers.
  function weldFlower(base, a, r) {
    bead(base, radial(a), r * .83, r * .66, core, 7, 4, 'ribbed')
    for (let j = -2; j <= 2; j++)
      blade(base, up, radial(a + .6 * j), r, r * .19, r * (1.3 - j * j * .18), 0, tips,
        { panel: 1, rows: 3, cols: 2 })
  }

  function raceme(base, a, scale) {
    const length = (1 - s.stature) * scale
    // Reserve space above the rachis for the long upright siliques.
    const upright = seed && !honesty && !weld && !small
    const tip = at(base, a, length * (dragon ? .35 : .17), length * (upright ? .49 : .94))
    const girth = Math.max(line, weld ? .0026 : .0019)
    if (!weld) tube(base, tip, girth, girth * .69, stalk, 5)
    const n = Math.round(s.count * scale * vary(.24))
    const fruitZone = dragon ? .69 : weld ? .34 : honesty ? .06 : 0
    const throat = tips.clone().lerp(new Color('#fffadc'), small ? .12 : stock ? .76 : .38)
    let previous = base
    for (let j = 0; j < n; j++) {
      const t = j / n
      const b = a + turn * j
      const joint = base.clone().lerp(tip, t)
      if (weld) {
        joint.addScaledVector(radial(a), length * (.16 * t ** 9 - .14 * t))
        const width = girth * (1 - .5 * t)
        if (j) tube(previous, joint, width, width, stalk, 5)
        previous = joint
      }
      const r = s.size * vary(.3) * (.87 + .13 * scale)
      const podHere = seed || (!buds && t < fruitZone)
      const bud = buds || t > (weld || small ? .89 : .78)
      const reach = weld ? .006 : dragon ? .016 : woad ? .019 : turkish ? .022 : stock ? .046 : .038
      const spread = reach * (bud && !seed ? .47 : 1) * (1 - .65 * t * t) * vary()
      // Leave room for the broad mature pods on the extended flowering shoot.
      if (seed && honesty && j % 2) continue
      const rise = weld ? .004 : podHere ? spread * .36 : spread * (.58 + .49 * t)
      const end = at(joint, b, spread, rise)
      tube(joint, end, Math.max(.001, .47 * line), Math.max(.00065, .26 * line), stalk, 4)
      if (podHere) fruit(end, b, r)
      else if (bud) {
        bead(end, up, r * .34, r * .61, stalk, 6, 3)
        bead(at(end, b, 0, r * .4), up, r * .27, r * .36, tips, 5, 3)
      } else if (weld) weldFlower(end, b, Math.max(r, line * 1.65))
      else floret(end, b, Math.max(r, line * 2.05), 1.36 - 1.17 * t, throat)
    }
    const centre = base.clone().lerp(tip, weld || dragon ? .78 : .61)
    if (weld) centre.addScaledVector(radial(a), -.092 * length)
    return centre
  }

  const phase = rng() * 2 * Math.PI
  const branches = weld || cuckoo ? 0 : woad || dragon ? 5 : turkish || honesty ? 3 : stock ? 2 : 1
  let bloomFocus
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + .26 * rng()
    const height = s.stature * (i ? .68 + .29 * rng() : 1)
    const spread = p.spread * Math.sqrt((i + .12) / count) * (stock || cuckoo ? .72 : .44)
    const bend = p.spread * .19 * (rng() - .5)
    function stem(t) {
      const point = radial(a).multiplyScalar(spread * (.13 + .87 * t))
      point.addScaledVector(radial(a + Math.PI / 2), bend * Math.sin(t * Math.PI))
      point.y = height * t
      if (p.variant === 'windswept') point.x = point.x * (1 - .27 * t) + .21 * t * t * p.spread
      point.x += p.lean * point.y
      return point
    }
    const nodes = weld ? 24 : cuckoo ? 7 : 12
    if (woad || cuckoo || turkish || weld)
      for (let j = 1; j <= (cuckoo ? 3 : 2); j++)
        foliage(stem(.021), a - j * turn, .03, vary(.25))
    const girth = (t) => Math.max(line, (cuckoo ? .0032 : .0058) * (1 - .57 * t))
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes
      tube(stem(t), stem((j + 1) / nodes), girth(t), girth((j + 1) / nodes), stalk, 6)
      if (j < nodes * (woad || dragon || cuckoo ? .61 : .9))
        foliage(stem(t + .016 + .04 * rng()), a + turn * j + .44 * rng(), t)
    }
    const centre = raceme(stem(1), a, 1)
    if (!i)
      bloomFocus = [...centre.multiplyScalar(p.height), p.height * (stock ? .09 : .065),
        ...radial(a).add(up).normalize()]
    for (let j = 0; j < branches; j++) {
      const b = a + turn * (j + 1)
      const t = (stock ? .22 : .46) + .39 * j / branches
      const start = stem(t)
      const end = at(start, b, p.spread * ((dragon ? .51 : .41) - .21 * j / branches) * vary(.3),
        height * (1 - t) * (woad ? .78 + .19 * rng() : .56 + .37 * rng()))
      const elbow = start.clone().lerp(end, .55).addScaledVector(radial(b), .06 * p.spread)
      tube(start, elbow, Math.max(line, .003), Math.max(line, .0021), stalk, 5)
      tube(elbow, end, Math.max(line, .0021), Math.max(line, .0016), stalk, 5)
      foliage(elbow, b, t, .48)
      raceme(end, b, .81)
      if (woad || dragon || turkish) {
        const fork = at(elbow, b + 1.62, .18 * p.spread, (end.y - elbow.y) * .9)
        tube(elbow, fork, Math.max(line, .0017), Math.max(line, .0011), stalk, 4)
        raceme(fork, b + 1.62, .69)
      }
    }
  }
  return { count, bloomFocus }
}
