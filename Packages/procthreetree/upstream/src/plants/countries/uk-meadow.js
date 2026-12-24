import { Color, Vector3 } from 'three'
import { plant, flower } from './recipe.js'
import { frame, surfaces } from '../surfaces.js'

// prettier-ignore
export const plants = [
  plant(1547, 'Ragged-Robin', 'Silene flos-cuculi', 'Heath and meadow',
    'damp meadow wetland pond margin', 'perennial pink divided petals',
    'Trace four narrow, uneven lobes on each pink petal above the loose forks and paired narrow leaves.',
    flower(.63,.39,'#557654','#f18ace','ragged',5,.03,'#fff0fa',6,.13,.012,.94)),
  plant(1548, 'Poached Egg Plant', 'Limnanthes douglasii', 'Heath and meadow',
    'garden field margin moist groundcover', 'annual white yellow pinnate meadowfoam',
    'Look for white rims around the yellow cups on short spreading plants with bright green divided leaves.',
    flower(.175,.91,'#72a233','#fffef6','meadowfoam',5,.087,'#ffdf05',15,.37,.038,.83)),
  plant(1550, 'Chicory', 'Cichorium intybus', 'Heath and meadow',
    'grassland roadside field margin', 'herb blue rosette branched',
    'Follow the angular branches from a lobed basal rosette to blue heads with toothed, strap-shaped rays.',
    flower(1.04,.36,'#56723b','#88acff','chicory',13,.021,'#404294',3,.212,.031,.96)),
  plant(1553, 'Red Campion', 'Silene dioica', 'Woodland floor',
    'woodland hedge verge damp shade', 'perennial rose pink opposite',
    'Compare the paired oval leaves, reddish calyces and five rose-pink petals, each split into two lobes.',
    flower(.59,.406,'#477337','#eb469a','campion',5,.024,'#fff1fa',6,.145,.033,.923)),
  plant(1565, 'Musk Mallow', 'Malva moschata', 'Heath and meadow',
    'dry meadow hedgerow field margin', 'perennial rose pink palmate fragrant',
    'Look for deeply divided upper leaves and broad notched petals around a pale column of stamens.',
    flower(.742,.465,'#587e32','#f190ca','mallow',5,.035,'#fff3fc',6,.138,.031,.947)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const turn = Math.PI * (3 - Math.sqrt(5))
const radial = (a) => new Vector3(Math.cos(a), 0, Math.sin(a))
const off = (base, dir, d) => base.clone().addScaledVector(dir, d)

function draw(p, s, batch, rng) {
  const { blade, tube, bead, compassLeaf } = surfaces(batch, p)
  const ragged = s.form === 'ragged', silene = ragged || s.form === 'campion'
  const chicory = s.form === 'chicory', foam = s.form === 'meadowfoam'
  const mallow = s.form === 'mallow'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry'
  const fade = dry ? .93 : stage === 'faded' ? .53 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b59455'), fade)
  const tips = new Color(p.tips).lerp(new Color('#e7bc91'), fade)
  const core = new Color(s.core)
  const filament = chicory ? new Color('#e1dfff') : core
  const pollen = foam ? new Color('#cb881a') : core
  const calyx = silene ? leaf.clone().lerp(new Color('#88394d'), .48) : leaf
  const seedCoat = new Color('#906c41')
  const budColour = calyx.clone().lerp(tips, mallow ? .73 : .46)
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.5 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Keep stems at least a pixel wide on small projected cards.
  const minimum = p.detail === 'closeup' ? 0 : 2.45 * s.spread / (p.resolution ?? 512)
  const girth = foam ? .009 : silene ? .0037 : .0047
  let bloomFocus, score = -Infinity

  function bloom(base, dir, bud = false) {
    // Use the same random draws in every stage so stems stay put as buds open.
    const r = s.size * (.88 + .22 * rng())
    const axis = off(up, dir, (foam ? .43 : .7) + rng()).normalize()
    const phase = rng() * 2 * Math.PI
    const around = frame(axis)
    const closed = !dry && (bud || stage === 'buds')
    const neck = silene ? .76 : chicory ? .52 : .25
    const centre = off(base, axis, r * neck)
    bead(base.clone().lerp(centre, .5), axis, r * (silene ? .24 : .2), r * neck * .58,
      calyx, 8, 4, 'ribbed')
    // Narrow overlapping bracts enclose chicory heads. The other flowers have five sepals.
    const sepals = chicory ? 8 : 5
    const reach = silene || chicory || closed ? .24 : .47
    for (let k = 0; k < sepals; k++) {
      const ray = around(phase + (k + .5) * 2 * Math.PI / sepals)
      blade(base, axis, ray, r * reach, r * (chicory ? .09 : .135),
        r * (neck + (closed ? .31 : .05)), -.065 * r, calyx,
        { rows: 5, cols: 2, fold: .32, flare: -.38 })
    }
    if (dry && (mallow || foam)) {
      const seeds = mallow ? 12 : 5
      for (let k = 0; k < seeds; k++)
        bead(off(centre, around(k * 2 * Math.PI / seeds), .14 * r), axis,
          (mallow ? .05 : .092) * r, .09 * r, seedCoat, 5, 3)
      return
    }
    if (dry || closed) {
      bead(off(centre, axis, r * (dry ? .03 : .18)), axis, r * (dry ? .225 : .18),
        r * (dry ? .21 : .38), dry ? seedCoat : budColour, 8, 5, 'ribbed')
      return
    }
    if (centre.y + centre.z * .7 > score) {
      score = centre.y + centre.z * .7
      bloomFocus = [...centre.clone().multiplyScalar(p.height), 1.26 * r * p.height, ...axis]
    }
    const colour = tips.clone().multiplyScalar(1 + Math.cos(phase) * p.variation * .29)
    for (let j = 0; j < s.count; j++) {
      const a = phase + (j + .032 * Math.sin(phase + 16 * j)) * 2 * Math.PI / s.count
      const ray = around(a)
      const length = r * (.99 + .06 * Math.cos(phase + j * turn))
      const petal = { panel: 1, phase: a, ripple: .05 }
      if (silene) {
        // A short common claw splits into four unequal strips or two rounded lobes.
        const fork = off(centre, ray, length * .2)
        blade(centre, axis, ray, length * .47, r * .128, 0, 0, colour, petal)
        for (const lobe of ragged ? [-3, -1, 1, 3] : [-1, 1]) {
          const outer = Math.abs(lobe) === 3
          blade(fork, axis, around(a + lobe * (ragged ? .18 : .248)), length * (outer ? .49 : .81),
            r * (ragged ? .049 : .181), r * (.115 + .145 * Math.sin(a + lobe)), r * .012, colour,
            { ...petal, flare: .57, shape: ragged ? .63 : .44, torsion: .26 * Math.sin(j + lobe) })
        }
      } else if (chicory) {
        const rise = r * (.24 + .14 * Math.sin(a * 6))
        const tip = off(centre, ray, length * .92).addScaledVector(axis, rise)
        blade(centre, axis, ray, length * .92, r * .116, rise, .02 * r, colour,
          { panel: 1, shape: 0, flare: 1.02, fold: 0, cols: 5 })
        for (let k = -2; k <= 2; k++)
          blade(off(tip, around(a + Math.PI / 2), k * r * .071), axis, ray, r * .08, r * .019,
            .013 * r, 0, colour, { panel: 1, cols: 1, rows: 2, flare: -1.92, shape: 0, fold: 0 })
      } else {
        const baseColour = mallow ? colour.clone().lerp(core, .56) : colour
        blade(centre, axis, ray, length, r * (foam ? .446 : .546), .4 * r, -.092 * r, baseColour,
          { ...petal, flare: .84, shape: .38, notch: .083, cols: 8, rows: 12, fold: .088,
            ripple: foam ? 0 : .05, tipColour: mallow ? colour : null })
        if (foam) blade(centre, axis, ray, length * .53, r * .205, r * .178, -r * .019, core,
          { panel: 2, flare: 1.97, shape: 0, fold: .131, cols: 8, notch: -.198 })
      }
    }
    const column = mallow ? .32 : .1
    bead(off(centre, axis, r * column * .5), axis, .124 * r, r * column * .68, core)
    for (let j = 0; j < (chicory ? s.count : 10); j++) {
      const ray = around(j * turn)
      const tip = off(centre, ray, r * (foam ? .32 : chicory ? .23 : .15))
        .addScaledVector(axis, r * (column + .1 + .09 * Math.sin(phase + j * turn)))
      tube(centre, tip, .019 * r, .013 * r, filament, 4)
      bead(tip, axis, .033 * r, .046 * r, pollen, 4, 3)
    }
  }

  function foliage(node, angle, t) {
    const dir = radial(angle)
    const scale = 1 - (mallow || foam ? .32 : .65) * t
    const len = s.bladeLength * scale * (.88 + .23 * rng())
    const width = s.bladeWidth * scale
    if (foam || mallow) {
      const end = off(node, dir, len * (mallow ? .42 : .62)).addScaledVector(up, len * .22)
      tube(node, end, len * .025, len * .014, leaf, 4)
      for (let k = -3; k <= 3; k++) {
        const start = foam ? end.clone().lerp(node, Math.abs(k) * .22) : end
        const lobe = radial(angle + (foam ? Math.sign(k) * 1.11 : k * .64))
        blade(start, up, lobe, len * (foam ? .38 : .63 - .07 * Math.abs(k)), width * .78,
          len * (.09 + .24 * Math.cos(angle + k)), len * .075, leaf,
          { serration: foam ? .12 : .21 + t * .49, torsion: .66 * Math.cos(k), rows: 8, cols: 2 })
      }
    } else {
      blade(node, up, dir, len, width, len * (.12 + t * .67), len * .23, leaf,
        { flare: chicory ? -.57 : .36, ripple: .06, torsion: .42 * Math.sin(angle) })
    }
  }

  const phase = rng() * Math.PI * 2
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + .26 * rng()
    const dir = radial(a)
    const spread = p.spread * Math.sqrt((i + .3) / count)
    const height = s.stature * (.81 + .19 * rng()) - .14 * spread
    const curve = (rng() - .5) * p.variation * .23
    const root = foam ? .28 : .14
    let prev = dir.clone().multiplyScalar(root * spread)
    if (chicory || ragged) {
      for (let j = 0; j < 5; j++) {
        const angle = a + j * turn
        if (ragged) foliage(prev, angle, 0)
        else compassLeaf(prev, radial(angle), s.bladeLength * (.79 + .26 * rng()), s.bladeWidth,
          1.35 - .4 * rng(), leaf)
      }
    }
    for (let j = 1; j <= 10; j++) {
      const t = j / 10
      const extent = foam ? .51 * Math.sin(t * Math.PI / 2) : .43 * t
      const node = dir.clone().multiplyScalar(spread * (root + extent))
      node.addScaledVector(radial(a + Math.PI / 2), curve * Math.sin(t * Math.PI))
      node.y = height * t * (1 + .31 * curve * Math.sin(j))
      node.x += p.lean * node.y + (p.variant === 'windswept' ? .095 * p.spread * t * t : 0)
      tube(prev, node, Math.max(minimum, girth * (1.06 - .6 * t)), Math.max(minimum, girth * (1 - .6 * t)), leaf)
      prev = node
      const angle = a + j * (silene ? Math.PI / 2 : turn)
      if (j <= (foam || silene ? 6 : 9)) {
        foliage(node, angle, t)
        if (silene) foliage(node, angle + Math.PI, t)
      }
      if (!foam && j >= (chicory ? 4 : 7) && j <= 9) {
        const side = radial(angle)
        const reach = chicory ? .116 : silene ? .087 : .065
        const end = off(node, side, reach * (.63 + .37 * rng())).addScaledVector(up, height * (1 - t) * .66)
        tube(node, end, Math.max(minimum, girth * .68), Math.max(minimum, girth * .39), leaf, 5)
        if (chicory) bloom(node, side, j % 2 === 0)
        bloom(end, side, rng() < .26)
      }
    }
    bloom(prev, dir)
  }
  return { count, bloomFocus }
}
