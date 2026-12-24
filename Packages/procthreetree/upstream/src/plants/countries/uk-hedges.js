import { Color, Vector3 } from 'three'
import { bush, flower, plant } from './recipe.js'
import { simple } from '../profiles.js'
import { frame, surfaces } from '../surfaces.js'

// prettier-ignore
export const plants = [
  plant(1543, 'Haskap', 'Lonicera caerulea', 'Woodland floor',
    'garden orchard hedge moist', 'deciduous crop honeyberry cream white flowering spring',
    'Look for pale tubular flowers hanging below oval grey-green leaves on a rounded, many-stemmed bush.',
    bush([1.84,.45,15,.214,'#66894e','#fff5c1','bloom','pendant',.69],simple(.281,'oblong',6),
      {forks:6,start:.085,twist:.41,bark:'#84604b',barkType:'scroll',tubeLength:.64,funnel:.29,flowerFrequency:.86})),
  plant(1558, 'Spindle', 'Euonymus europaeus', 'Woodland floor',
    'hedgerow woodland scrub chalk', 'deciduous upright yellow green flowering',
    'Trace the slender upright branches and look for small four-petalled yellow-green flowers among finely toothed leaves.',
    bush([3.58,.392,10,.165,'#517b32','#dfeb88','bloom','cluster',.78],{...simple(.236,'pointed',8,18),bracts:4},
      {architecture:'vase',forks:6,start:.17,twist:.39,bark:'#6d7054',barkType:'smooth',flowerScale:.31,flowerFrequency:1.8})),
  plant(1559, 'Alder Buckthorn', 'Frangula alnus', 'Woodland floor',
    'damp woodland bog heath hedgerow', 'deciduous green white flowering glossy',
    'Check the arching side veins on broad oval leaves with smooth margins and the small clusters of greenish-white flowers.',
    bush([3.94,.43,12,.14,'#42792d','#e3efce','bloom','cluster',.73],{...simple(.315,'obovate',8),arcuate:true},
      {forks:7,start:.14,twist:.58,bark:'#665044',barkType:'lenticel',flowerScale:.24,flowerFrequency:1.58})),
  plant(1560, 'Sea Buckthorn', 'Hippophae rhamnoides', 'Heath and meadow',
    'coastal dunes scrub hedge', 'deciduous silver narrow orange berries petalless',
    'Look for narrow silvery leaves and dense orange fruit close to the shoots of a female shrub. The spring flowers lack petals.',
    bush([2.91,.48,15,.18,'#8b9f7c','#ff9014','bloom','berries',.68],simple(.11,'lance',5,0,.048),
      {forks:6,start:.075,twist:.62,bark:'#79736b',barkType:'scaly',nodes:4,berries:4,fruitScale:.55})),
  { ...plant(1562, 'Agrimony', 'Agrimonia eupatoria', 'Heath and meadow',
    'meadow hedgerow verge grassland', 'perennial herb yellow flowering pinnate summer',
    'Follow the alternating large and small pairs of toothed leaflets up to slender spikes of five-petalled yellow flowers.',
    flower(.82,.35,'#638c34','#ffdc14','raceme',5,.01,'#df9414',5,.157,.024,.99)), draw: agrimony },
]

function agrimony(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const up = new Vector3(0, 1, 0)
  const ray = frame(up)
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry'
  const fade = dry ? 1 : stage === 'faded' ? .53 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#a98a50'), fade)
  const yellow = new Color(p.tips).lerp(new Color('#e3bc75'), fade)
  const pollen = new Color(s.core)
  const burr = new Color(dry ? '#946633' : '#8d8543')
  const density = p.density * (p.variant === 'sparse' ? .5 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Closeups also project cards for reduced meshes. Only the 3D batch builds geometry.
  const texel = 'geometry' in batch ? 0 : 1 / p.resolution
  const stalkRadius = Math.max(.0016, 1.5 * texel)
  const tipRadius = Math.max(.001, 1.25 * texel)
  const phase = rng() * Math.PI * 2
  let bloomFocus, score = -Infinity
  for (let i = 0; i < count; i++) {
    const angle = phase + i * 2.4 + .3 * rng()
    const spread = p.spread * Math.sqrt((i + .3) / count)
    const height = s.stature - .21 * rng()
    const bend = (rng() - .5) * .23 * p.variation
    function stem(t) {
      const point = ray(angle).multiplyScalar(spread * (.15 + .54 * t))
      point.addScaledVector(ray(angle + Math.PI / 2), bend * Math.sin(Math.PI * t))
      point.y = height * t
      point.x += p.lean * point.y + (p.variant === 'windswept' ? .095 * t * t : 0)
      return point
    }
    const radius = (j) => Math.max(2.7 * s.spread * texel, .004 - j * .0002)
    for (let j = 0; j < 12; j++)
      tube(stem(j / 12), stem((j + 1) / 12), radius(j), radius(j + 1), leaf, 5)

    // Interrupted pinnate leaves taper up the stem, each ending in a larger leaflet.
    for (let j = 0; j < 8; j++) {
      const base = stem(.05 + j * j * .011 + .016 * rng())
      const bearing = angle + j * 2.4
      const length = s.bladeLength * (1 - .059 * j) * (.89 + .19 * rng())
      const tip = base.clone().addScaledVector(ray(bearing), length)
      tip.y += length * (.2 + .51 * rng())
      tube(base, tip, stalkRadius, tipRadius, leaf, 4)
      for (let k = -5; k <= 5; k++) {
        const joint = base.clone().lerp(tip, 1 - .15 * Math.abs(k))
        const dir = ray(bearing + Math.sign(k) * (1.1 + .04 * Math.abs(k)))
        const scale = !k ? 1 : k % 2 ? .83 : .34
        const size = length * .5 * scale
        const width = s.bladeWidth * scale * length / s.bladeLength
        blade(joint, up, dir, size, width, size * .27, size * .15, leaf,
          { serration: .24, rows: 12, cols: 2, ripple: .14, torsion: 1.2 * (rng() - .5) })
      }
    }

    // Flowers open from the bottom upwards, leaving ribbed burrs below a cap of buds.
    const first = (p.variant === 'peak' ? .02 : .22) + .2 * rng()
    for (let j = 0; j < 29; j++) {
      const t = j / 28
      const base = stem(.65 + .35 * t * (1.7 - .7 * t))
      const dir = ray(angle + j * 2.4)
      const spent = dry || (stage !== 'buds' && t < first)
      const bud = stage === 'buds' || t > .74
      const axis = dir.addScaledVector(up, spent ? -.54 : bud ? 1.4 : .46).normalize()
      const size = s.size * (1 - .39 * t * t)
      const head = base.clone().addScaledVector(axis, size)
      // Limit the projected stalk so it cannot hide the small yellow flowers.
      tube(base, head, Math.min(stalkRadius, .6 * s.size), Math.min(tipRadius, .5 * s.size), leaf, 4)
      const radial = frame(axis)
      if (spent) {
        bead(head, axis, size * .42, size * .62, burr, 16, 3, 'ribbed')
        for (let k = 0; k < 8; k++)
          blade(head, axis, radial(k * Math.PI / 4), .56 * size, .057 * size, .73 * size, 0, burr,
            { rows: 2, cols: 2 })
        continue
      }
      if (bud) {
        bead(head, axis, size * .42, size * .62, leaf, 8, 3)
        continue
      }
      for (let k = 0; k < s.count; k++) {
        const out = radial(k * 2 * Math.PI / s.count)
        blade(head, axis, out, size, .45 * size, .27 * size, -.09 * size,
          yellow, { panel: 1, shape: .54, flare: .63, rows: 5, cols: 2 })
        blade(head, axis, out, .27 * size, .05 * size, .38 * size, 0, pollen,
          { panel: 1, rows: 2, cols: 2, flare: 1 })
      }
      bead(head, axis, size * .28, size * .21, pollen, 7, 3)
    }
    const focus = stem(.91)
    if (focus.y + .5 * focus.z > score) {
      score = focus.y + .5 * focus.z
      bloomFocus = [...focus.multiplyScalar(p.height), .11 * p.height, 0, .28, .96]
    }
  }
  return { count, bloomFocus }
}
