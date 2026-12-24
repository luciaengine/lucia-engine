import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1575, "Devil's-Bit Scabious", 'Succisa pratensis', 'Wildlife farm',
    'damp meadow grassland heath fen', 'flower perennial violet blue opposite rosette',
    'Compare the undivided paired leaves and rounded violet heads of equal florets with the flatter heads of Field Scabious.',
    flower(.67,.33,'#49763e','#8976e6','succisa',75,.018,'#dccdff',7,.195,.029,.96)),
  plant(1590, 'Mouse-Ear Hawkweed', 'Pilosella officinarum', 'Wildlife farm',
    'dry sunny grassland sand chalk bank', 'flower perennial lemon yellow hairy stolons rosette',
    'Follow the runners between small rosettes of hairy spoon-shaped leaves, each bearing a solitary lemon-yellow head.',
    flower(.17,.89,'#819959','#fff173','pilosella',21,.079,'#f8b31a',4,.346,.054,.89)),
  plant(1592, 'Rough Hawkbit', 'Leontodon hispidus', 'Wildlife farm',
    'meadow pasture verge chalk grassland', 'flower perennial yellow bristly lobed rosette',
    'Look for nodding buds on unbranched stalks above a rosette of coarsely toothed, bristly leaves.',
    flower(.34,.47,'#668737','#ffdb25','leontodon',27,.052,'#f5a40a',5,.377,.055,.94)),
  plant(1598, 'Field Scabious', 'Knautia arvensis', 'Wildlife farm',
    'dry meadow grassland verge chalk bank', 'flower perennial lilac blue divided opposite',
    'Look for divided upper leaves below broad lilac-blue heads with larger, uneven florets around the rim.',
    flower(.73,.41,'#648453','#bba5f3','knautia',46,.027,'#e3cbff',4,.268,.037,.955)),
  plant(1611, 'Lesser Burdock', 'Arctium minus', 'Wildlife farm',
    'hedge woodland edge waste ground roadside', 'flower biennial pink purple hooked burrs',
    'Trace the wavy heart-shaped lower leaves up to clusters of hooked green burrs crowned with purple florets.',
    flower(1.43,.46,'#467536','#d35099','arctium',73,.009,'#ffd0ea',1,.251,.104,.966)),
  plant(1641, 'Autumn Hawkbit', 'Scorzoneroides autumnalis', 'Wildlife farm',
    'meadow pasture grassland verge path', 'flower perennial yellow branched lobed rosette',
    'Compare the narrow, deeply cut leaves and branched stalks that swell just below each yellow head with Rough Hawkbit.',
    flower(.31,.48,'#71923f','#ffd820','scorzoneroides',20,.049,'#f7a20e',3,.393,.039,.94)),
  plant(1643, "Goat's-Beard", 'Tragopogon pratensis', 'Wildlife farm',
    'meadow grassy verge roadside pasture', 'flower biennial yellow linear clasping clock',
    'Look for clasping, grass-like leaves and a star of long pointed green bracts behind the golden rays.',
    flower(.66,.34,'#699365','#ffe448','tragopogon',13,.025,'#f6b31e',4,.302,.012,.93)),
  plant(1669, "Cat's-Ear", 'Hypochaeris radicata', 'Wildlife farm',
    'lawn dry grassland pasture verge', 'flower perennial yellow hairy forked rosette',
    'Follow the wiry forks bearing yellow heads down to a flat rosette of hairy leaves with broad rounded lobes.',
    flower(.36,.52,'#527c31','#ffdf24','hypochaeris',28,.052,'#ffb600',3,.435,.059,.934)),
  plant(1717, 'Scabiosa atropurpurea', 'Scabiosa atropurpurea', 'Wildlife farm',
    'sunny garden border well drained soil', 'flower annual burgundy purple pincushion divided',
    'Look for pale projecting anthers above a wine-red cushion of florets and finely divided grey-green stem leaves.',
    flower(.77,.398,'#648973','#902047','scabiosa',52,.034,'#fff2dd',4,.203,.031,.947)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const circle = Math.PI * 2
const turn = Math.PI * (3 - Math.sqrt(5))
const off = (base, dir, distance) => base.clone().addScaledVector(dir, distance)

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const devil = s.form === 'succisa', field = s.form === 'knautia', wine = s.form === 'scabiosa'
  const mouse = s.form === 'pilosella', rough = s.form === 'leontodon', cat = s.form === 'hypochaeris'
  const goat = s.form === 'tragopogon', autumn = s.form === 'scorzoneroides', burdock = s.form === 'arctium'
  const cushion = devil || field || wine
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .96 : stage === 'faded' ? .48 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#af8e51'), fade)
  const stalk = leaf.clone().lerp(new Color(burdock ? '#985852' : '#c7d780'), .32)
  const tips = new Color(p.tips).lerp(new Color('#e2b083'), fade)
  const core = new Color(s.core)
  const straw = new Color('#eee4c9')
  const vary = (range = .32) => 1 + (rng() - .5) * range * p.variation
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Both close-up LODs and mobile cards project this stream into half-width tiles.
  const mesh = 'geometry' in batch
  const line = mesh ? 0 : 2.7 * s.spread / p.resolution
  const phase = circle * rng()
  let bloomFocus

  // Keep the sinuses of the rosette leaves and the five teeth of a ligule
  // in the silhouette, with the same atlas panels as surfaces.blade.
  function point(pos, colour, i, j, cols, rows, petal = false) {
    batch.vertex(pos.multiplyScalar(p.height), up, (petal ? .76375 : .51375) + .2225 * i / cols,
      .51375 + .2225 * j / rows, colour)
    const k = batch.count - 1
    if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
  }

  function foliage(base, angle, length, rise, upper = false) {
    const dir = radial(angle)
    const width = s.bladeWidth * length / s.bladeLength
    const colour = leaf.clone().multiplyScalar(vary(.53))
    if (goat || devil || (cushion && !upper)) {
      blade(base, up, dir, length, width, rise, length * (goat ? .23 : .12), colour,
        { shape: goat ? .24 : .63, flare: goat ? -1.56 : upper ? -.53 : .52,
          fold: goat ? .72 : .24, torsion: .57 * Math.sin(angle), serration: wine ? .15 : 0, rows: 14 })
      return
    }
    if (burdock) {
      const joint = off(base, dir, length * .43).addScaledVector(up, length * .31)
      tube(base, joint, width * .062, width * .039, stalk)
      base = joint
      rise -= length * .31
    }
    const side = dir.clone().cross(up)
    const depth = mouse || burdock ? 0 : cat ? .47 : rough ? .59 : field ? .81 : .94
    const lobes = cat ? 4 : wine ? 7 : 5
    const rows = depth ? lobes * 8 : burdock ? 26 : 14
    const cols = burdock ? 10 : 6
    const hairs = []
    for (let j = 0; j <= rows; j++) {
      const t = j / rows
      const mid = off(base, dir, length * t).addScaledVector(up, t * (rise + length * .48 * (1 - t)))
      const span = width * (.012 + Math.sin(t * Math.PI) ** (burdock ? .47 : .64) *
        (1 + (burdock ? -1.12 : mouse ? 1.4 : .66) * (t - .5)))
      for (let i = 0; i <= cols; i++) {
        const x = 2 * i / cols - 1
        const cut = .5 + .5 * Math.cos(circle * lobes * t + Math.sign(x) * .45 + .53 * Math.sin(angle + 9 * t))
        const y = x * span * (1 - depth * cut ** (autumn || wine ? .55 : 1.5) * Math.min(1, 6 * (1 - t)))
        const sweep = burdock ? -1.42 * (1 - t) ** 4 : wine || field ? .53 : autumn ? -.68 : -.32
        const ripple = burdock ? .094 * Math.sin(t * 28 + x * 4) : .04 * Math.sin(angle + t * 9)
        const pos = off(mid, side, y).addScaledVector(dir, sweep * Math.abs(y))
        pos.y += y * (.19 * x + ripple + .24 * t * Math.sin(angle))
        if (mesh && (rough || mouse || cat) && j % 2 && i % 2) hairs.push(pos.clone())
        const vein = burdock ? .115 * Math.cos(34 * t - 5 * Math.abs(x)) : 0
        point(pos, colour.clone().multiplyScalar(i === cols / 2 ? 1.42 : .75 + .38 * t + vein),
          i, j, cols, rows)
      }
    }
    for (const start of hairs) {
      const hair = off(start, dir, .041 * width).addScaledVector(up, width * (mouse ? .21 : .105))
      tube(start, hair, width * .009, width * .001, straw, 3)
    }
  }

  function pincushion(base, axis, around, r, closed) {
    const spread = devil ? .76 : .65
    const depth = devil ? .86 : wine ? .48 : .24
    const colour = dry ? new Color('#92633e') : closed ? stalk : tips.clone().multiplyScalar(.46)
    const centre = off(base, axis, r * (devil ? .52 : .18))
    bead(centre, axis, r * spread, r * depth, colour, 12, 6)
    for (let j = 0; j < 9; j++)
      blade(base, axis, around(j * circle / 9), .71 * r, .118 * r, -.15 * r, .08 * r, leaf,
        { rows: 4, cols: 2, flare: -.7 })
    // Spiral over a shallow disk in Knautia and beyond the equator in Succisa.
    for (let j = 0; j < s.count; j++) {
      const dir = around(j * turn)
      const z = 1 - (j + .5) / s.count * (devil ? 1.51 : 1)
      const reach = Math.sqrt(1 - z * z)
      const start = off(centre, dir, spread * reach * r).addScaledVector(axis, depth * z * r)
      const normal = off(dir.clone().multiplyScalar(reach), axis, z * spread / depth).normalize()
      const rim = !devil && z < .25
      const mouth = off(start, normal, r * (rim ? .146 : .09))
      if (closed || dry) {
        const shell = colour.clone().multiplyScalar(.89 + .29 * Math.sin(17 * j))
        bead(mouth, normal, r * .128, r * (dry ? .21 : .135), shell, 7, 4, 'cone')
        if (dry) tube(mouth, off(mouth, normal, .33 * r), .023 * r, .004 * r, straw, 3)
        continue
      }
      const throat = tips.clone().multiplyScalar(.52 + .13 * z + .16 * Math.sin(j * turn))
      const edge = tips.clone().lerp(core, .09 + .07 * Math.cos(13 * j))
      tube(start, mouth, .085 * r, .115 * r, throat, 5)
      const lobes = wine ? 5 : 4
      for (let k = 0; k < lobes; k++) {
        const petal = dir.clone().projectOnPlane(normal).normalize().applyAxisAngle(normal, k * circle / lobes)
        const length = r * (rim && !k ? .34 : rim ? .22 : .163)
        blade(mouth, normal, petal, length, .097 * r, length * .62, -.019 * r, throat,
          { panel: 1, tipColour: edge, rows: 5, cols: 2, shape: .42, flare: .5, fold: .32 })
      }
      const anther = off(mouth, normal, r * (.255 + .08 * Math.sin(13 * j)))
      tube(mouth, anther, .014 * r, .007 * r, core, 3)
      bead(anther, normal, r * .027, r * .045, core, 4, 2)
    }
  }

  function burr(base, axis, around, r, closed) {
    const centre = off(base, axis, r * .73)
    const hook = new Color(dry ? '#805031' : '#958142')
    bead(centre, axis, .72 * r, .78 * r, leaf, 14, 8)
    for (let j = 0; j < s.count; j++) {
      const dir = around(turn * j)
      const z = j / s.count * 1.64 - .81
      const start = off(centre, dir, r * .65 * Math.sqrt(1 - z * z)).addScaledVector(axis, z * .74 * r)
      const outward = off(dir.clone().multiplyScalar(.44 - z * .24), axis, .24 + z * .49)
      const end = off(start, outward, r)
      const crook = off(end, dir, .084 * r).addScaledVector(axis, -.06 * r)
      tube(start, end, .117 * r, .024 * r, leaf.clone().lerp(straw, .06 + .05 * Math.sin(j)), 5)
      tube(end, crook, .024 * r, .02 * r, hook, 3)
      tube(crook, off(crook, outward, -.19 * r), .02 * r, .003 * r, hook, 3)
      if (closed || dry || j % 3) continue
      const bud = off(centre, dir, .38 * r * Math.sqrt(j / s.count)).addScaledVector(axis, r * .59)
      const lip = off(bud, axis, (.56 + .12 * Math.sin(j)) * r).addScaledVector(dir, .16 * r)
      tube(bud, lip, .085 * r, .073 * r, tips.clone().multiplyScalar(.89 + .22 * Math.sin(j)), 6)
      const style = off(lip, axis, .28 * r).addScaledVector(dir, .084 * r)
      tube(lip, style, .026 * r, .012 * r, core, 3)
      bead(style, axis, .031 * r, .057 * r, core, 4, 2)
    }
  }

  function clock(centre, axis, around, r) {
    const seeds = goat ? 86 : 44
    for (let j = 0; j < seeds; j++) {
      const z = 1 - 1.61 * (j + .5) / seeds
      const dir = around(turn * j).multiplyScalar(Math.sqrt(1 - z * z)).addScaledVector(axis, z)
      const seed = off(centre, dir, (.54 + .039 * Math.sin(j * 7)) * r)
      tube(centre, seed, .021 * r, .01 * r, stalk, 3)
      const fan = frame(dir)
      for (let k = 0; k < 7; k++)
        tube(seed, off(seed, dir, .39 * r).addScaledVector(fan(k * circle / 7), .23 * r),
          .012 * r, .006 * r, straw, 3)
    }
  }

  const stripe = new Color('#a14b32')
  function rays(base, axis, around, r, closed) {
    const centre = off(base, axis, .47 * r)
    bead(off(base, axis, .26 * r), axis, .27 * r, .33 * r, leaf, 9, 5, 'ribbed')
    const bracts = goat ? 8 : 13
    for (let j = 0; j < bracts; j++) {
      const dir = around(j * circle / bracts)
      const reach = closed ? .16 : goat ? 1.36 : .37
      const rise = closed ? (goat ? 1.79 : 1) : goat ? .33 : .62
      blade(base, axis, dir, r * reach, r * (goat ? .138 : .084), r * rise, -.13 * r, stalk,
        { rows: 7, cols: 4, flare: -.87, fold: .5, tipColour: leaf })
    }
    if (dry) return clock(centre, axis, around, r * (goat ? 2.04 : .81))
    if (closed) {
      bead(centre, axis, r * .19, r * (goat ? .61 : .39), stalk, 9, 6, 'cone')
      return
    }
    bead(centre, axis, .21 * r, .21 * r, core, 10, 4)
    for (let j = 0; j < 19; j++) {
      const floret = off(centre, around(j * turn), r * .041 * Math.sqrt(j))
      bead(off(floret, axis, (.29 - .004 * j) * r), axis, .043 * r, .161 * r, core, 5, 3, 'cone')
    }
    for (let ring = 0; ring < 3; ring++) {
      const n = Math.round(s.count * (1 - .23 * ring))
      for (let j = 0; j < n; j++) {
        const flutter = Math.sin(j * turn + 5 * ring + phase)
        const angle = (j + .39 * ring + .087 * flutter) * circle / n
        const dir = around(angle)
        const side = dir.clone().cross(axis)
        const length = r * (1 - .27 * ring + .079 * flutter)
        const rise = r * (.16 + .16 * ring + .126 * Math.sin(j * 13 + phase))
        const width = r * (goat ? .132 : cat ? .097 : .085) * (1 + .12 * flutter)
        const pigment = tips.clone().multiplyScalar(.96 + .096 * flutter)
        const band = mesh && ring === 0 && (mouse || rough || autumn) ? [] : null
        for (let row = 0; row <= 4; row++) {
          const t = row / 4
          const mid = off(centre, dir, t * length).addScaledVector(axis, t * (rise - .24 * r * (1 - t)))
          mid.addScaledVector(side, width * .52 * t * t * flutter)
          for (let i = 0; i <= 10; i++) {
            const x = i / 5 - 1
            const pos = off(mid, side, width * x * (.31 + .66 * t + .25 * Math.sin(t * Math.PI)))
            pos.addScaledVector(axis, width * x * (.33 * x + t * flutter * .5))
            if (row === 4 && !(i % 2)) pos.addScaledVector(dir, -.041 * r)
            if (band && i >= 4 && i <= 6) band.push(off(pos, axis, -.0015 * r))
            const light = .79 + .26 * t - .11 * x * x + .064 * (i % 2)
            const colour = core.clone().lerp(pigment, t).multiplyScalar(light)
            point(pos, colour, i, row, 10, 4, true)
          }
        }
        // Follow the curved underside of the outer ligules with a reddish band.
        band?.forEach((pos, k) => point(pos, stripe, k % 3, Math.floor(k / 3), 2, 4, true))
        if (ring === 2) {
          const style = off(centre, dir, r * .19).addScaledVector(axis, .39 * r)
          tube(centre, style, .021 * r, .014 * r, core, 4)
          for (const sign of [-1, 1])
            tube(style, off(style, side, sign * r * .042).addScaledVector(axis, .068 * r),
              .014 * r, .008 * r, tips, 3)
        }
      }
    }
  }

  const flowerHead = cushion ? pincushion : burdock ? burr : rays
  function head(base, a, size, lateral) {
    const closed = buds || (!dry && lateral && Math.sin(7 * a) > .54)
    const axis = off(up, radial(a), .21 + .54 * rng()).normalize()
    if (rough && closed) {
      let neck = base
      const width = Math.max(line, .0033)
      for (let k = 1; k <= 5; k++) {
        const t = k * .49
        const bend = off(base, radial(a), size * .42 * (1 - Math.cos(t)))
        bend.y += size * .42 * Math.sin(t)
        tube(neck, bend, width, width, stalk, 5)
        neck = bend
      }
      axis.y = -.74
      axis.normalize()
      base = neck
    }
    if (autumn) tube(off(base, up, -.005), off(base, axis, size * .37), size * .1, size * .29, stalk)
    flowerHead(base, axis, frame(axis), size, closed)
    if (!bloomFocus) {
      const centre = off(base, axis, size * (burdock ? .89 : .53)).multiplyScalar(p.height)
      bloomFocus = [...centre, size * p.height * (goat ? dry ? 2.32 : 1.62 : 1.36), ...axis]
    }
  }

  const origin = new Vector3()
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + .29 * rng()
    const reach = p.spread * Math.sqrt((i + .16) / count)
    const root = off(origin, radial(a), reach * (mouse ? .55 : .048))
    const height = s.stature * (i ? .61 + .29 * rng() : 1)
    const bow = (rng() - .5) * .22 * p.spread
    const stem = (t) => {
      const pos = off(root, radial(a), reach * t * (mouse || burdock ? .13 : .55))
      pos.addScaledVector(radial(a + 1.57), bow * Math.sin(Math.PI * t))
      pos.y = height * t
      pos.x += p.lean * pos.y + (p.variant === 'windswept' ? p.spread * .19 * t * t : 0)
      return pos
    }
    if (mouse) tube(origin, root, .005, .003, stalk, 4)
    if (!i || mouse) {
      const leaves = mouse ? 7 : burdock ? 6 : 13
      for (let j = 0; j < leaves; j++) {
        const length = s.bladeLength * vary(.51) * (1 - .26 * j / leaves)
        const lift = cat || mouse ? .24 : goat ? 1.18 : .59
        foliage(root, a + turn * j, length, length * (.066 + lift * j / leaves))
      }
    }
    const radius = (t) => Math.max(line, (burdock ? .009 : mouse ? .006 : .0045) * (1 - .58 * t))
    for (let j = 0; j < 12; j++) {
      const t = j / 12
      const joint = stem(t)
      tube(joint, stem((j + 1) / 12), radius(t), radius((j + 1) / 12), stalk, 6)
      if (j && j < 9 && (goat || burdock || (cushion && j % 2 === 1))) {
        const bearing = a + j * (cushion ? Math.PI / 4 : turn)
        const length = s.bladeLength * (1 - t) * vary()
        foliage(joint, bearing, length, length * (goat ? 1.26 : .38), true)
        if (cushion) foliage(joint, bearing + Math.PI, length, length * .53, true)
      }
    }
    head(stem(1), a, s.size, i > 0)
    if (burdock) cluster(stem(1), stem(.81), a, 4)
    const branches = burdock ? Math.min(8, Math.ceil(7 * density)) : autumn || cat || field || wine ? 2 : 0
    for (let j = 0; j < branches; j++) {
      const t = burdock ? .28 + .09 * j : (cat ? .54 : .39) + .17 * j + .06 * Math.sin(a)
      const from = stem(t)
      const angle = a + (burdock ? j * turn : (j ? -1 : 1) * 1.58)
      const dir = radial(angle)
      const span = p.spread * (burdock ? 1 - .72 * t : cat ? .37 : .28) * vary()
      const tip = off(stem(t + (1 - t) * (.54 + .36 * rng())), dir, span)
      const elbow = from.clone().lerp(tip, .48).addScaledVector(dir, span * (cat ? .11 : .21))
      const width = Math.max(line, burdock ? .0046 : .0024)
      const midWidth = Math.max(line, width * .89)
      tube(from, elbow, width, midWidth, stalk, 5)
      tube(elbow, tip, midWidth, Math.max(line, .0019), stalk, 5)
      if (burdock || cushion) foliage(elbow, angle, s.bladeLength * .41, .042, true)
      else blade(from, up, dir, .022, .006, .038, 0, leaf, { rows: 4, cols: 2 })
      head(tip, angle, s.size * .87, true)
      if (burdock) cluster(tip, elbow, angle, 2 + j % 3)
    }
  }

  function cluster(tip, elbow, angle, heads) {
    for (let k = 1; k <= heads; k++) {
      const start = tip.clone().lerp(elbow, k * .094)
      const bud = off(start, radial(angle + turn * k), .014)
      tube(start, bud, Math.max(line, .002), Math.max(line, .0015), stalk, 4)
      head(bud, angle + turn * k, s.size * .83, true)
    }
  }
  return { count, bloomFocus }
}
