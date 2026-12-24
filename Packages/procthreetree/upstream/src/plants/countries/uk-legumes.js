import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1580, 'Black Medick', 'Medicago lupulina', 'Wildlife farm',
    'dry grassland chalk pasture roadside', 'flower legume yellow trailing trifoliate black pods',
    'Compare the longer stalk on the middle leaflet with the two side leaflets. Tiny yellow heads ripen into clusters of curled black pods.',
    flower(.21,1.09,'#689338','#ffdd18','medick',18,.016,'#efa012',7,.086,.032,.8)),
  plant(1596, 'Meadow Vetchling', 'Lathyrus pratensis', 'Wildlife farm',
    'damp meadow hedgerow grassland verge', 'flower perennial legume yellow scrambling tendril',
    'Follow a single pair of lance-shaped leaflets to the curling tendril and look for yellow pea flowers in a long-stalked raceme.',
    flower(.63,.51,'#659342','#ffe442','vetchling',7,.026,'#edac27',5,.094,.014,.79)),
  plant(1597, 'Yellow Rattle', 'Rhinanthus minor', 'Wildlife farm',
    'grassland meadow pasture hayfield', 'flower annual yellow opposite toothed hemiparasite',
    'Compare the opposite saw-toothed leaves with the broader bracts and look for tiny purple teeth on the yellow hood above an inflated calyx.',
    flower(.34,.38,'#557e30','#ffdb18','rattle',6,.049,'#5c3156',5,.112,.017,.95)),
  plant(1607, "Greater Bird's-Foot Trefoil", 'Lotus pedunculatus', 'Wildlife farm',
    'wet meadow marsh ditch damp grassland', 'flower perennial legume golden yellow upright',
    'Look for tall ascending stems, broad leaflets and many golden pea flowers together. The sepal tips spread out like a star around each bud.',
    flower(.46,.59,'#568738','#ffcf11','greaterTrefoil',8,.036,'#ed9811',6,.061,.022,.78)),
  plant(1654, "Bird's-Foot Trefoil", 'Lotus corniculatus', 'Wildlife farm',
    'dry grassland meadow bank roadside', 'flower perennial legume yellow orange creeping',
    'Trace the low stems to three leaflets above a smaller basal pair. Small groups of yellow pea flowers give way to pods splayed like toes.',
    flower(.18,1.16,'#628e3d','#ffdb17','trefoil',4,.08,'#d65a16',7,.092,.031,.68)),
  plant(1721, "Snapdragon 'Potomac Lavender'", 'Antirrhinum majus', 'Wildlife farm',
    'sunny garden border cultivated beds', 'flower lavender purple pink upright spike cultivar',
    'Compare the soft pink lower flowers with fresher lavender ones higher up the tall spike. Each has two broad upper lobes and a swollen lower lip.',
    flower(1.5,.156,'#44783c','#b57ad3','snapdragon',25,.029,'#ffdfa6',3,.057,.009,.987)),
  plant(1625, 'Common Toadflax', 'Linaria vulgaris', 'Wildlife farm',
    'roadside bank dunes disturbed grassland', 'flower perennial pale yellow orange spur linear',
    'Look above the narrow blue-green leaves for an orange bulge on each pale yellow lower lip and a long spur pointing down behind it.',
    flower(.49,.34,'#638f71','#fff19d','toadflax',14,.045,'#ff940c',5,.103,.0045,.972)),
].map(entry => ({ ...entry, draw }))

const { PI, cos, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const at = (base, a, reach, rise) => base.clone().addScaledVector(ray(a), reach).addScaledVector(up, rise)
const tint = (c, factor) => c.clone().multiplyScalar(factor)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const fruit = stage === 'dry' || stage === 'ripe'
  const faded = stage === 'faded'
  const fade = stage === 'dry' ? .92 : faded ? .39 : fruit ? .26 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#ba995d'), fade)
  const tips = new Color(p.tips).lerp(new Color('#edc5a0'), fade)
  const core = new Color(s.core)
  const medick = s.form === 'medick', vetch = s.form === 'vetchling'
  const greater = s.form === 'greaterTrefoil', low = s.form === 'trefoil'
  const legume = medick || vetch || greater || low
  const rattle = s.form === 'rattle', flax = s.form === 'toadflax', snap = s.form === 'snapdragon'
  const stem = leaf.clone().lerp(new Color(rattle ? '#893f4a' : '#c6cf74'), rattle ? .58 : .23)
  const pod = new Color(medick ? '#302825' : vetch ? '#433424' : '#79542e')
  const vary = (range = .46) => 1 + range * (rng() - .5) * p.variation
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Support slender stalks on the projected cards, including the mesh's reduced views.
  const line = batch.geometry ? 0 : 2.25 * s.spread / p.resolution
  const girth = Math.max(line, low || medick ? .005 : snap ? .0027 : .0036)
  let bloomFocus
  function focus(point, a, radius, lift) {
    bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height,
      ...ray(a).addScaledVector(up, lift).normalize()]
  }

  function compound(node, a, scale, colour) {
    const len = s.bladeLength * scale
    const width = s.bladeWidth * scale
    const joint = at(node, a, len * (medick ? .97 : .56), len * .37)
    const stalk = Math.max(.024 * len, line * .68)
    tube(node, joint, stalk, stalk * .86, stem, 4)
    const shape = { shape: vetch ? .78 : .47, flare: vetch ? -.27 : .64,
      rows: medick ? 12 : 9, serration: medick ? .08 : 0, fold: .24, ripple: .05,
      tipColour: tint(colour, 1.18) }
    for (const side of [-1, 1]) {
      // Lotus has a displaced basal pair. Vetchling has leafy stipules here.
      if (!medick)
        blade(node, up, ray(a + side * 1.42), len * .62, width * .82, .24 * len, .08 * len,
          colour, { ...shape, flare: vetch ? -1.34 : .28, torsion: side * .5 })
      blade(joint, up, ray(a + side * (vetch ? .69 : 1.16)), len * .93, width,
        len * (.07 + .52 * rng()), .14 * len, colour, { ...shape, torsion: side * .57 })
    }
    if (vetch) {
      let last = joint
      for (let i = 1; i <= 16; i++) {
        const t = i / 16
        const end = at(joint, a, len * (.91 * t + .16 * sin(9 * t)), len * (.48 * t + .19 * (1 - cos(9 * t))))
        end.addScaledVector(ray(a + PI / 2), .22 * len * t)
        tube(last, end, .00084, .00071, stem, 3)
        last = end
      }
    } else {
      const foot = at(joint, a, len * (medick ? .22 : .07), len * .04)
      tube(joint, foot, stalk * .83, stalk * .68, stem, 4)
      blade(foot, up, ray(a), len, width, len * .34 * vary(), len * .12, colour, shape)
    }
  }

  function pea(base, a, r, closed, seeded, age) {
    const dir = ray(a)
    const reach = greater ? .71 : low ? .56 : .32
    const lift = vetch ? .18 : medick ? .31 : .28 + .39 * (1 - age)
    const cup = at(base, a, r * reach, r * lift)
    const axis = cup.clone().sub(base).normalize()
    tube(base, cup, r * .07, r * .17, stem, 5)
    if (seeded) {
      if (medick) {
        // Hook back towards the stalk to form a single kidney-shaped pod.
        let last = cup
        for (let j = 1; j <= 5; j++) {
          const end = at(cup, a, .28 * r * sin(.76 * j), .26 * r * (1 - cos(.76 * j)))
          tube(last, end, r * .18, r * (j === 5 ? .08 : .19), pod, 5)
          last = end
        }
      } else {
        const end = at(cup, a, r * (vetch ? 1.65 : 1.75), r * (vetch ? -1.4 : .57 + .74 * sin(3 * a)))
        bead(cup.clone().lerp(end, .48), end.clone().sub(cup).normalize(),
          r * (vetch ? .16 : .081), cup.distanceTo(end) * .51, pod, 7, 6)
      }
      return
    }
    if (greater || low) {
      const around = frame(axis)
      for (let i = 0; i < 5; i++)
        blade(cup, axis, around(i * 2 * PI / 5), (greater ? .33 : .17) * r, .079 * r,
          (greater ? .07 : .24) * r, .095 * r, leaf, { rows: 4, cols: 2, flare: -1 })
    }
    const warm = low ? tips.clone().lerp(core, .66 * age) : tips
    if (closed) {
      bead(cup.clone().addScaledVector(axis, .24 * r), axis, .21 * r, .39 * r,
        low ? core : stem.clone().lerp(tips, .36), 6, 4, 'lemon')
      return
    }
    // Erect standard, folded lateral wings and the boat-shaped keel between them.
    const petal = { panel: 1, rows: medick ? 5 : 9, cols: medick ? 2 : 4, shape: .36, flare: .72 }
    blade(cup, dir, up, r * .91, r * .48, -.18 * r, -.14 * r, warm.clone().lerp(core, .42),
      { ...petal, cols: medick ? 4 : 8, fold: .42, ripple: .06, notch: .062, tipColour: tips })
    for (const side of [-1, 1])
      blade(cup, up, ray(a + side * .24), .78 * r, .23 * r, .11 * r, .08 * r,
        warm, { ...petal, torsion: side * 1.36, tipColour: tips })
    bead(at(cup, a, .43 * r, .018 * r), dir, .163 * r, .465 * r, warm.clone().lerp(core, .43), 7, 5)
  }

  function cluster(node, a, top, selected, older) {
    const r = s.size
    const elbow = node.clone().lerp(top, .49).addScaledVector(ray(a), .027 * vary())
    const width = Math.max(line, girth * .59)
    tube(node, elbow, width, width, stem, 5)
    tube(elbow, top, width, width * .91, stem, 5)
    const rise = r * (medick ? 1.54 : vetch ? 3.24 : .16)
    tube(top, at(top, a, 0, rise), .16 * r, .07 * r, stem, 5)
    const total = s.count - Math.floor(rng() * (greater ? 3 : 2))
    for (let i = 0; i < total; i++) {
      const t = i / total
      // A tight spiral in Medicago, two loose ranks in Lathyrus, a ring in Lotus.
      const offset = medick ? i * turn : vetch ? (i % 2 ? .89 : -.89) + .41 * t : 2 * PI * t
      const angle = a + offset + .18 * rng()
      const base = at(top, angle, 0, rise * t)
      const seeded = fruit || (!buds && older && (faded || (medick && t < .25)))
      pea(base, angle, r * vary(), buds || (i === total - 1 && !low), seeded, 1 - t)
    }
    if (selected) focus(at(top, a, 0, .5 * rise + .48 * r), a, r * (vetch ? 2.68 : 1.85), .73)
  }

  function lip(node, a, t, selected) {
    const r = s.size * (1 - .35 * t ** 4) * vary(.28)
    const dir = ray(a)
    const closed = buds || t > .75
    const seeded = fruit || (faded && t < .53)
    const base = at(node, a, r * (flax ? .51 : .29), r * .29)
    tube(node, base, .075 * r, .105 * r, stem, 5)
    const calyx = rattle ? leaf.clone().lerp(new Color('#e1d38a'), seeded ? .68 : .3) : leaf
    blade(node, up, dir, r * (rattle ? .86 : .51), r * (rattle ? .41 : .13),
      r * (rattle ? .9 : .36), -.17 * r, calyx,
      { shape: .55, flare: -1.1, serration: rattle ? .29 : 0, rows: rattle ? 12 : 5, fold: .49 })
    bead(base, up, r * (rattle ? .32 : .17), r * (rattle ? .45 : .21), calyx, 10, 7, 'cone')
    if (rattle)
      for (let i = 0; i < 4; i++)
        blade(base, up, ray(a + i * PI / 2), .21 * r, .15 * r, .63 * r, -.22 * r, calyx,
          { rows: 6, cols: 2, flare: -1.1, tipColour: stem })
    const mouth = at(base, a, r * (rattle ? .35 : .57), r * (rattle ? .69 : .35))
    if (selected) focus(mouth, a + .45, 1.41 * r, .21)
    if (seeded || closed) {
      const axis = ray(a).multiplyScalar(.47).add(up).normalize()
      const colour = seeded ? new Color('#b39159') : leaf.clone().lerp(tips, .54 * (1 - t))
      bead(base.clone().addScaledVector(axis, .31 * r), axis, .218 * r, .36 * r, colour, 7, 5, 'lemon')
      return
    }
    const colour = snap ? tips.clone().lerp(new Color('#ffbfda'), .91 - t) : tips
    const axis = mouth.clone().sub(base).normalize()
    tube(base, mouth, r * .14, r * .24, colour, 8)
    if (flax) {
      const heel = at(base, a, -.08 * r, -.68 * r)
      tube(base, heel, .139 * r, .071 * r, colour, 6)
      tube(heel, at(heel, a, -.18 * r, -.57 * r), .071 * r, .014 * r, colour, 6)
    }
    const petal = { panel: 1, rows: 9, cols: 6, shape: .37, ripple: .088, flare: .64 }
    if (rattle) {
      blade(mouth, up, dir, .54 * r, .21 * r, .07 * r, .24 * r, colour, { ...petal, fold: -.69 })
      for (const side of [-1, 1])
        bead(at(mouth, a + side * .21, .47 * r, .128 * r), up, .047 * r, .068 * r, core, 5, 3)
    } else {
      bead(mouth.clone().lerp(base, .32), axis, .305 * r, .414 * r, colour, 12, 8, 'pear')
      // Paired ridges rise from the lower lip to close the throat.
      for (const side of [-1, 1]) {
        blade(mouth, up, ray(a + side * .48), .48 * r, .28 * r, .49 * r, .185 * r,
          colour, { ...petal, fold: -.53, torsion: side * .63, tipColour: tint(colour, 1.14) })
        const ridge = at(mouth, a + side * .42, .23 * r, -.019 * r)
        bead(ridge, dir, .132 * r, .2 * r, snap ? colour.clone().lerp(core, .5) : core, 9, 6)
      }
    }
    for (const side of [-1, 0, 1])
      blade(mouth, up, ray(a + side * .66), r * (rattle ? .39 : .56), r * (rattle ? .18 : .22),
        r * (side ? -.14 : -.33), -.038 * r, colour,
        { ...petal, fold: .27, torsion: side * .61, tipColour: tint(colour, 1.16) })
  }

  const phase = rng() * 2 * PI
  const wind = p.variant === 'windswept' ? .18 * p.spread : 0
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + .34 * rng()
    const spread = p.spread * Math.sqrt((i + .08) / count) * (wind ? .8 : 1)
    const height = s.stature * (i ? .61 + .37 * rng() : 1)
    const bend = p.spread * (rng() - .5) * (vetch ? .39 : .24)
    const trailing = low || medick
    const extension = vary(.61)
    const point = t => {
      const reach = trailing ? .04 + .53 * extension * sin(1.86 * t) + .05 * sin(8 * t + a) : .23 + .32 * t
      const pos = ray(a).multiplyScalar(spread * reach)
      pos.addScaledVector(ray(a + PI / 2), bend * sin(PI * t * (vetch ? 3 : 1)))
      pos.y = height * (trailing ? .17 * t + .83 * t ** (1.3 + .84 * extension) : t)
      pos.x += p.lean * pos.y + wind * t * t
      return pos
    }
    const nodes = legume ? 10 : flax ? 39 : snap ? 29 : 8
    const crown = legume ? 1 : rattle ? .69 : snap ? .68 : .73
    let last = point(0)
    for (let j = 1; j <= nodes; j++) {
      const t = j / nodes
      const node = point(t * crown)
      const paired = rattle || (snap && t < .54)
      const angle = a + j * (paired ? PI / 2 : turn) + .32 * rng()
      const scale = (1.07 - .38 * t ** 2) * vary()
      const colour = tint(leaf, vary(.75))
      tube(last, node, girth, girth, stem, rattle ? 4 : 6)
      last = node
      if (legume) {
        compound(node, angle, scale, colour)
        if (j === nodes || j === 7 || j === 4) {
          // Leafy side shoots lift the axillary flower stalks clear of the runners.
          const lateral = j !== nodes
          const fork = lateral ? at(node, angle, p.spread * .16 * vary(), .12 * vary()) : node
          if (lateral) {
            tube(node, fork, girth, girth * .71, stem, 5)
            compound(fork, angle + 1.14, scale * .82, colour)
          }
          const rise = 1 - s.stature - s.size * (vetch ? 4.1 : medick ? 2.41 : 1.12)
          const top = at(fork, angle, p.spread * .121 * vary(), rise * (lateral ? vary() : 1))
          cluster(fork, angle, top, i === 0 && !lateral, j === 4)
        }
      } else {
        const len = s.bladeLength * scale
        for (const b of paired ? [angle, angle + PI] : [angle])
          blade(node, up, ray(b), len * (1 - .36 * t), s.bladeWidth * scale,
            len * (.04 + t * .73 + .25 * (rng() - .5)), .14 * len, colour,
            { rows: rattle ? 18 : 8, cols: flax ? 2 : 4, serration: rattle ? .22 : 0,
              flare: rattle ? -.93 : 0, shape: flax ? .43 : .67, torsion: rng() - .5 })
      }
    }
    if (legume) continue
    for (let j = 0; j < s.count; j++) {
      const t = j / (s.count - 1)
      const node = point(crown + t * (1 - crown))
      if (j) tube(last, node, girth * (1 - .55 * t), girth * (1 - .55 * t), stem, 5)
      last = node
      const angle = a + j * (rattle ? .21 : turn) + .26 * rng()
      lip(node, angle, t, !i && j === Math.floor(.58 * s.count))
      if (rattle) lip(node, angle + PI, t, false)
    }
  }
  return { count, bloomFocus }
}
