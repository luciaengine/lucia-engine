import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1571, "Lady's Bedstraw", 'Galium verum', 'Wildlife farm',
    'sunny dry grassland dunes chalk bank', 'flower perennial yellow whorled linear panicle',
    'Compare the crowded golden sprays and rings of needle-like leaves with the broader foliage of Hedge Bedstraw.',
    flower(.54,.37,'#649333','#ffdf13','panicle',4,.0048,'#edaa0d',8,.047,.0031,.968)),
  plant(1622, 'Meadowsweet', 'Filipendula ulmaria', 'Wildlife farm',
    'wet meadow riverbank ditch marsh', 'flower perennial cream white pinnate toothed',
    'Look for tiny leaflets between the larger toothed pairs and a lobed end leaflet below frothy cream flower clusters.',
    flower(1.46,.343,'#60883b','#fff6d9','plume',5,.0044,'#efc765',4,.211,.026,.957)),
  plant(1626, 'Common Valerian', 'Valeriana officinalis', 'Wildlife farm',
    'damp meadow woodland stream bank', 'flower perennial pink white pinnate opposite',
    'Follow the opposite leaves with many narrow toothed leaflets up to broad, pale pink clusters on tall stems.',
    flower(1.34,.314,'#60893c','#ffe6ee','corymb',5,.0038,'#c56985',4,.181,.0108,.965)),
  plant(1629, 'Hedge Bedstraw', 'Galium album', 'Wildlife farm',
    'hedgerow roadside meadow sunny bank', 'flower perennial white whorled branching',
    'Trace the ascending branches to sprays of tiny white stars above whorls of pointed, lance-shaped leaves.',
    flower(1.12,.365,'#659339','#fffef1','panicle',4,.0032,'#e3c259',6,.034,.0039,.971)),
  plant(1631, 'Marsh Bedstraw', 'Galium palustre', 'Wildlife farm',
    'bog marsh wet ditch pond margin', 'flower perennial white whorled sprawling',
    'Look for slender sprawling stems with leaves mostly in fours and widely spaced white stars on fine stalks.',
    flower(.47,.57,'#589242','#fbfff4','cyme',4,.0056,'#ae5654',7,.046,.0058,.956)),
  plant(1633, 'Marsh Valerian', 'Valeriana dioica', 'Wildlife farm',
    'fen bog marsh wet meadow', 'flower perennial pink basal opposite',
    'Compare the undivided oval basal leaves with the divided stem leaves below the compact pink flower heads.',
    flower(.28,.485,'#6e983d','#ffd5e5','corymb',5,.009,'#c15578',6,.148,.032,.93)),
  plant(1637, 'Sweet Woodruff', 'Galium odoratum', 'Wildlife farm',
    'woodland shade moist groundcover', 'flower perennial white whorled spreading',
    'Count six to eight broad pointed leaves per whorl below a loose terminal cluster of white, four-lobed trumpets.',
    flower(.27,.63,'#58972e','#fffefd','cyme',4,.016,'#c2cf67',9,.128,.026,.924)),
  plant(1729, 'Crosswort', 'Cruciata laevipes', 'Wildlife farm',
    'hedgerow verge grassy bank woodland edge', 'flower perennial yellow whorled axillary',
    'Find the small yellow clusters tucked into the leaf axils, with four oval leaves forming a cross at each node.',
    flower(.39,.425,'#90ae39','#fae63f','axillary',4,.0059,'#c9a118',7,.063,.018,.976)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, angle, reach, rise) =>
  base.clone().addScaledVector(radial(angle), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const lady = p.species === "Lady's Bedstraw"
  const hedge = p.species === 'Hedge Bedstraw'
  const marsh = p.species === 'Marsh Bedstraw'
  const woodruff = p.species === 'Sweet Woodruff'
  const cross = s.form === 'axillary'
  const sweet = s.form === 'plume'
  const valerian = s.form === 'corymb'
  const dwarf = p.species === 'Marsh Valerian'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const dry = stage === 'dry' || stage === 'ripe'
  const fade = dry ? .91 : stage === 'faded' ? .52 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b58a4b'), fade)
  const tips = new Color(p.tips).lerp(new Color('#e2bd94'), fade)
  const core = new Color(s.core).lerp(new Color('#855634'), fade)
  const stem = leaf.clone().lerp(new Color(sweet || dwarf ? '#ac4544' : '#c3ce70'), .37)
  const bud = tips.clone().lerp(valerian ? core : stem, .56)
  const vary = (range = .55) => 1 + (rng() - .5) * range * p.variation
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Both balanced cards and the reduced closeup mesh use projected cutouts.
  const card = !batch.geometry && p.resolution <= 512
  const line = card ? 2.55 * s.spread / p.resolution : 0
  const girth = sweet || valerian || woodruff ? .0039 : .0026
  function stalk(from, to, start, end) {
    tube(from, to, Math.max(start, line), Math.max(end, line), stem, sweet || valerian ? 6 : 4)
  }

  function leaflet(base, a, length, width, rise, shape, flare, serration = 0) {
    blade(base, up, radial(a), length, Math.max(line, width), rise, length * .14,
      leaf.clone().multiplyScalar(vary(.84)), {
        shape, flare, serration, fold: lady ? -.55 : .24, ripple: .09,
        torsion: (rng() - .5) * 1.57, phase: a,
        rows: serration ? 12 : lady || hedge ? 5 : 8, cols: width > .008 ? 4 : 2,
      })
  }

  function whorl(base, a, scale, lift) {
    const leaves = lady ? 10 : hedge ? 8 : woodruff ? (scale < .94 ? 6 : 8) : 4
    for (let j = 0; j < leaves; j++) {
      const length = s.bladeLength * scale * vary()
      const angle = a + (2 * Math.PI * j + .28 * rng()) / leaves
      leaflet(base, angle, length, s.bladeWidth * scale, length * (lift + .5 * rng() - .3),
        lady ? .3 : cross ? .56 : .81, cross ? -.63 : marsh ? 1.18 : .46)
    }
  }

  // Opposite pinnate valerian leaves. Meadowsweet alternates large and tiny
  // leaflet pairs along a single rachis ending in a broad three-lobed leaflet.
  function pinnate(base, a, scale, lift) {
    const length = s.bladeLength * scale * vary()
    const tip = at(base, a, length * .68, length * lift)
    tube(base, tip, Math.max(.0019, line * .66), Math.max(.0007, line * .43), stem, 4)
    const pairs = dwarf ? 2 : sweet ? 5 : 6
    const width = s.bladeWidth * scale
    for (let j = 0; j < pairs; j++) {
      const t = .24 + .66 * j / pairs
      const small = sweet && j % 2
      const size = small ? .38 : .7 + .45 * t
      const joint = base.clone().lerp(tip, t)
      for (const sign of [-1, 1]) {
        const angle = a + sign * (1.42 - .54 * t) * vary()
        leaflet(joint, angle, length * size * .31, width * size * (dwarf ? .4 : 1),
          length * size * (.31 * rng() - .21), .68, sweet ? -.86 : -.18, dwarf ? 0 : .16)
      }
    }
    for (const j of sweet ? [-1, 0, 1] : [0])
      leaflet(tip, a + j * .8, length * (j ? .24 : .35), width * (j ? .81 : 1),
        length * (.31 * rng() - .23), .64, -.44, dwarf ? 0 : .17)
  }

  function floret(base, a, tilt, r) {
    const axis = radial(a).multiplyScalar(tilt).add(up).normalize()
    const dir = frame(axis)
    const closed = rng() < .18
    if (dry || (stage === 'faded' && closed)) {
      if (valerian) {
        bead(base, axis, .29 * r, .77 * r, core, 5, 3)
        const start = base.clone().addScaledVector(axis, .63 * r)
        for (let j = 0; j < 5; j++) {
          blade(start, axis, dir(j * turn), .8 * r, .09 * r, r, -.21 * r, tips, { rows: 3, cols: 1 })
        }
      } else {
        // Coiled carpels in meadowsweet, paired rounded fruits in bedstraws.
        const lobes = sweet ? 5 : 2
        if (sweet) bead(base, axis, .22 * r, .27 * r, core, 5, 2)
        for (let j = 0; j < lobes; j++) {
          const side = dir(2 * Math.PI * j / lobes)
          const point = base.clone().addScaledVector(side, .28 * r)
          const slant = sweet ? axis.clone().addScaledVector(side.cross(axis), .68).normalize() : axis
          bead(point, slant, (sweet ? .16 : .32) * r, (sweet ? .54 : .35) * r, core, 5, 3)
        }
      }
      return
    }
    if (buds || closed) {
      bead(base, axis, .47 * r, .66 * r, bud, 6, 3)
      return
    }
    const face = base.clone().addScaledVector(axis, r * (valerian ? 1.23 : woodruff ? .65 : .09))
    if (valerian || woodruff) tube(base, face, .17 * r, .32 * r, valerian ? bud : tips, 5)
    bead(face, axis, r * .26, r * .24, core, 5, 2)
    for (let j = 0; j < s.count; j++) {
      const petal = dir(a + 2 * Math.PI * j / s.count)
      blade(face, axis, petal, r, r * (valerian ? .43 : .38), r * (sweet ? .4 : .22),
        -.09 * r, tips, { panel: 1, rows: card ? 2 : cross || woodruff ? 7 : lady ? 3 : 4, cols: 2,
          shape: valerian || sweet ? .44 : .76, flare: sweet ? .98 : .48 })
    }
    if (!card && (sweet || valerian || woodruff || cross)) {
      const stamens = sweet ? 7 : valerian ? 3 : 4
      for (let j = 0; j < stamens; j++) {
        const end = face.clone().addScaledVector(dir(a + (j + .5) * 2 * Math.PI / stamens), r * (sweet ? .89 : .44))
          .addScaledVector(axis, r * (sweet || valerian ? .94 + .36 * Math.sin(a + j * turn) : .35))
        tube(face, end, .045 * r, .031 * r, tips, 3)
        bead(end, axis, .095 * r, .086 * r, valerian ? tips : core, 3, 2)
      }
    }
  }

  let bloomFocus, best = -Infinity
  function cluster(base, a, radius, forks, flowers) {
    const spread = radius * (buds ? .66 : 1)
    for (let j = 0; j < forks; j++) {
      const angle = a + turn * j
      const t = Math.sqrt(j / forks)
      const lift = sweet ? 1.14 - .87 * t * t : .84 - .44 * t * t
      const fork = at(base, angle, spread * t, spread * lift * vary(sweet ? 1.24 : .68))
      tube(base, fork, Math.max(.0012, line * .54), Math.max(.00062, line * .38), stem, 4)
      for (let k = 0; k < flowers; k++) {
        const b = angle + turn * k
        const d = Math.sqrt(k / flowers)
        const reach = spread / Math.sqrt(forks)
        const point = at(fork, b, reach * d, reach * (1.1 - .39 * d * d) * vary())
        tube(fork, point, .00071, .0004, stem, 3)
        const size = s.size * vary()
        floret(point, b, .13 + .95 * d, Math.max(line * (marsh || hedge ? 1.93 : 1.54), size))
      }
      if (fork.y > best) {
        best = fork.y
        const center = at(fork, angle, 0, spread / Math.sqrt(forks)).multiplyScalar(p.height)
        bloomFocus = [...center, (cross ? 3 : 1.72) * radius * p.height, ...radial(angle).add(up).normalize()]
      }
    }
  }

  const phase = rng() * 2 * Math.PI
  const drift = p.variant === 'windswept' ? .2 * p.spread : 0
  const nodes = dwarf ? 5 : woodruff ? 6 : sweet || cross ? 11 : valerian ? 9 : 14
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + .36 * rng()
    const h = s.stature * (i ? .61 + .36 * rng() : 1)
    const radius = p.spread * Math.sqrt((i + .22) / count) * vary(.32)
    const bend = (rng() - .5) * (marsh ? .47 : .21)
    const sweep = (rng() - .5) * (marsh || hedge ? .14 : .066)
    const stemPoint = (t) => {
      const reach = woodruff ? .56 + .08 * t : dwarf ? .39 + .19 * t : .15 + (marsh ? .53 : .39) * t
      const point = at(radial(a).multiplyScalar(radius * reach + sweep * Math.sin(2 * Math.PI * t)),
        a + Math.PI / 2, bend * Math.sin(Math.PI * t), h * t)
      point.x += h * t * p.lean + drift * t * t
      return point
    }
    let base = stemPoint(0)
    if (dwarf)
      for (let j = 0; j < 5; j++)
        leaflet(base, a + j * turn, .163 * vary(), .043, .017 + .076 * rng(), .52, 1.35)
    for (let j = 1; j <= nodes; j++) {
      // Short internodes at the foot of the stem, then again below the flowers.
      const u = j === nodes ? 1 : (j + .45 * (rng() - .5)) / nodes
      const t = u - (marsh || hedge || lady ? .026 : .065) * Math.sin(2 * Math.PI * u)
      const node = stemPoint(t)
      const angle = a + j * (sweet ? turn : Math.PI / 2) + .35 * rng()
      stalk(base, node, girth * (1.04 - .38 * t), girth * (1 - .38 * t))
      base = node
      if (sweet || valerian) {
        if (t < .85) {
          const lift = .36 * t + .29 * rng()
          pinnate(node, angle, 1.11 - .95 * t * t, lift)
          if (valerian) pinnate(node, angle + Math.PI, 1.11 - .95 * t * t, lift)
        }
      } else if (cross || j < nodes)
        whorl(node, angle, 1.14 - (woodruff ? .34 : .65) * t ** 3, t * .43)
      if (cross) {
        if (t > .42 && j < nodes)
          for (const side of [0, Math.PI]) {
            const axil = at(node, angle + side, .023, dry ? -.015 : .015)
            tube(node, axil, .0013, .001, stem, 4)
            cluster(axil, angle + side, .013, 2, 4)
          }
        continue
      }
      if (j === nodes || woodruff || t < (marsh ? .49 : lady || hedge ? .63 : .73)) continue
      for (const side of sweet ? [0] : [0, Math.PI]) {
        const b = angle + side + .56 * (rng() - .5)
        const reach = (1 - t) * (lady ? .15 : hedge || marsh ? .37 : .29) * vary(1.12)
        const rise = (h - node.y) * (valerian ? .88 : sweet ? .77 : .62) * vary(.74)
        const elbow = at(node, b, reach * .65, rise * .42)
        const tip = at(node, b + .35 * (rng() - .5), reach, rise)
        stalk(node, elbow, girth * .69, girth * .54)
        stalk(elbow, tip, girth * .54, .0011)
        if (lady || marsh || hedge) {
          whorl(elbow, b, .63, .48)
          if (reach > .061) {
            const fork = at(elbow, b + 1.2, .041, rise * .32)
            stalk(elbow, fork, .0013, .0008)
            cluster(fork, b, .014, 2, 3)
          }
        }
        cluster(tip, b, valerian ? .022 : hedge ? .018 : lady ? .021 : .026,
          sweet ? 7 : valerian ? 5 : 3, marsh ? 3 : lady || sweet ? 8 : 6)
      }
    }
    if (woodruff) cluster(base, a, .056, 5, 3)
    else if (sweet || valerian) cluster(base, a, dwarf ? .046 : .032, 10, 10)
    else if (!cross) cluster(base, a, marsh ? .036 : .025, 5, marsh ? 3 : 7)
  }
  return { count, bloomFocus }
}
