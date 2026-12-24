import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

const region = 'Flower spikes and bells'

// prettier-ignore
export const plants = [
  plant(1817, 'Spreading Bellflower', 'Campanula patula', region,
    'meadow grassland pasture verge', 'biennial summer violet branched',
    'Long forks carry violet bells split deeply into five spreading points around a pale style.',
    flower(.51,.415,'#628337','#b47bef','patula',5,.049,'#fff1ff',3,.131,.02,.924)),
  plant(1818, 'Peach-Leaved Bellflower', 'Campanula persicifolia', region,
    'woodland edge clearing grassland', 'perennial summer blue bells lanceolate',
    'Narrow leaves climb straight stems below a loose row of broad blue bells with shallow lobes.',
    flower(.735,.31,'#45763a','#8884fa','peach',5,.053,'#fff3dc',4,.173,.013,.938)),
  plant(1819, 'Large Yellow Foxglove', 'Digitalis grandiflora', region,
    'woodland clearing bank mountain', 'perennial summer yellow tubular toothed',
    'Pale yellow bells hang to one side, with brown veins inside the swollen throats.',
    flower(.848,.319,'#638e43','#ffe387','digitalis',5,.055,'#975026',3,.207,.035,.955)),
  plant(1820, 'Meadow Clary', 'Salvia pratensis', region,
    'dry meadow grassland bank', 'perennial spring summer violet whorls opposite',
    'Spaced whorls of violet flowers arch their upper lips like sickles above the lower lips.',
    flower(.62,.347,'#568339','#7644dc','clary',6,.044,'#d6baff',3,.239,.061,.94)),
  plant(1821, "Viper's Bugloss", 'Echium vulgare', region,
    'dry rocky grassland roadside', 'biennial summer blue pink bristly',
    'Pink buds curl beside blue funnels with long red stamens on the leafy spike.',
    flower(.787,.315,'#638254','#4465f7','echium',5,.031,'#dc346c',3,.173,.016,.948)),
  plant(1822, 'Dark Mullein', 'Verbascum nigrum', region,
    'grassland bank roadside margin', 'perennial summer yellow purple spike',
    'A dark stem rises from long-stalked heart-shaped leaves to yellow flowers with violet stamens.',
    flower(1.07,.369,'#537c3b','#ffdf28','nigrum',5,.0135,'#a32b81',2,.279,.065,.979)),
  plant(1823, 'Common Comfrey', 'Symphytum officinale', region,
    'wet meadow ditch riverbank', 'perennial spring summer purple winged',
    'Pointed leaves run down the stem in green wings below coiled sprays of hanging plum tubes.',
    flower(.746,.51,'#4f8038','#b05b9d','officinale',5,.026,'#f5bfe2',3,.359,.078,.85)),
  plant(1824, 'Pannonian Gentian', 'Gentiana pannonica', region,
    'mountain meadow heath alpine', 'perennial summer purple spotted opposite',
    'Paired ribbed leaves cup tiers of upright wine-purple bells flecked with dark spots.',
    flower(.564,.413,'#538130','#a63c75','pannonica',6,.093,'#451633',3,.258,.061,.875)),
  plant(1825, 'Cowslip', 'Primula veris', region,
    'grassland meadow woodland edge', 'perennial spring yellow orange rosette',
    'Nodding clusters show inflated pale calyces and orange marks inside cupped golden flowers.',
    flower(.199,.674,'#779736','#ffcf17','veris',5,.092,'#ed6904',3,.541,.122,.763)),
  plant(1826, 'Oxlip', 'Primula elatior', region,
    'damp woodland shade meadow', 'perennial spring yellow rosette',
    'Slim green calyces open into broad flat pale yellow flowers with darker yellow eyes.',
    flower(.259,.593,'#598535','#fff4a1','elatior',5,.079,'#ffb51b',3,.475,.111,.75)),
].map(record => ({ ...record, draw }))

const { PI, sin, cos } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const move = (base, dir, length, rise = 0) => base.clone().addScaledVector(dir, length).addScaledVector(up, rise)
const tint = (colour, strength) => colour.clone().multiplyScalar(strength)

// Axial distance and radius of successive rings, relative to corolla length.
// The final ring follows the individual lobes instead of a circular rim.
const profiles = {
  patula: [[0,.09],[.24,.19],[.44,.33],[.51,.39]],
  peach: [[0,.11],[.22,.36],[.5,.49],[.76,.54],[.81,.55]],
  digitalis: [[0,.09],[.21,.15],[.42,.295],[.63,.343],[.81,.317],[.86,.32]],
  echium: [[0,.09],[.39,.155],[.69,.287],[.8,.302]],
  officinale: [[0,.09],[.38,.161],[.71,.237],[.93,.202],[.96,.213]],
  pannonica: [[0,.11],[.26,.197],[.52,.236],[.78,.246],[.82,.238]],
}

function draw(p, s, batch, rng) {
  const { blade, tube, bead } = surfaces(batch, p)
  const { form } = s
  const spread = form === 'patula', peach = form === 'peach', fox = form === 'digitalis'
  const sage = form === 'clary', viper = form === 'echium', mullein = form === 'nigrum'
  const comfrey = form === 'officinale', gentian = form === 'pannonica'
  const cowslip = form === 'veris', primula = cowslip || form === 'elatior'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds', dry = stage === 'dry'
  const fade = dry ? .95 : stage === 'faded' ? .47 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b59453'), fade)
  const tips = new Color(p.tips).lerp(new Color('#c89562'), fade)
  const core = new Color(s.core).lerp(new Color('#925735'), fade)
  const stalk = leaf.clone().lerp(new Color(mullein ? '#572439' : '#d4d882'), mullein ? .67 : .21)
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const phase = rng() * 2 * PI
  const vary = (range = .48) => 1 + (rng() - .5) * range * p.variation
  // Keep fine pedicels continuous at one texel on the small cards.
  const stroke = batch.geometry ? 0 : 2.3 * s.spread / (p.resolution - 8)
  const fine = !stroke || p.resolution >= 1024
  const stem = (a, b, width, end = width) =>
    tube(a, b, Math.max(width, stroke), Math.max(end, stroke), stalk, sage ? 4 : 5)
  let bloomFocus, best = -Infinity

  // Crenate, puckered rosettes, cordate mullein bases and the gentian's
  // lengthwise pleats share a folded sheet with a continuous central rib.
  function broadLeaf(root, side, length, width, rise, arch, angle, colour) {
    const across = side.clone().cross(up)
    const rows = fine ? (gentian ? 10 : 18) : 8
    const cols = fine && gentian ? 8 : 4
    for (let j = 0; j <= rows; j++) {
      const t = j / rows, curve = sin(t * PI)
      const flare = primula ? .97 : gentian ? -.12 : -.86
      const w = width * (.014 + curve ** (gentian ? .83 : .49) * (1 + flare * (t - .5)))
      const mid = move(root, side, length * t, rise * t + 4 * arch * t * (1 - t))
      for (let i = 0; i <= cols; i++) {
        const x = i * 2 / cols - 1, edge = Math.abs(x)
        const rib = !x || (gentian && i % 2 === 0)
        const pleat = gentian ? .36 * x * x + (rib ? -.055 : .041) :
          .22 * edge + .091 * sin(17 * t + angle + 5 * x) * edge
        const tooth = gentian || j % 2 ? 1 : 1 - .09 * edge
        const point = move(mid, across, w * x * tooth, w * (pleat + .27 * t * x * sin(angle)))
        if (mullein || sage) point.addScaledVector(side, -w * edge * (1 - t) ** 4)
        const shade = tint(colour, .72 + .39 * t + (rib ? .47 : .084 * sin(j + i)))
        batch.vertex(point.multiplyScalar(p.height), up, .514 + .222 * i / cols, .514 + .222 * t, shade)
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }

  function foliage(base, angle, scale, slope) {
    const side = ray(angle), length = s.bladeLength * scale * vary()
    const width = s.bladeWidth * scale * vary()
    const rise = length * (slope + .36 * rng())
    const colour = tint(leaf, vary(1.25))
    const broad = primula || sage || mullein
    const petiole = broad ? (mullein ? .34 : .2) : 0
    const root = move(base, side, length * petiole, rise * petiole)
    if (petiole) stem(base, root, width * .093, width * .071)
    const reach = length * (1 - petiole), lift = rise * (1 - petiole)
    const arch = length * (gentian || comfrey ? .26 : .17)
    if (broad || gentian) return broadLeaf(root, side, reach, width, lift, arch, angle, colour)
    blade(root, up, side, reach, width, lift, arch, colour, {
      shape: .71, flare: peach ? .22 : -.36, fold: .23, ripple: comfrey ? .18 : .056,
      serration: fox ? .091 : 0, phase: angle, torsion: .43 * sin(angle),
      rows: fox && fine ? 14 : 8, cols: fine ? 4 : 2,
    })
  }

  function bell(base, axis, r, colour) {
    const rings = profiles[form]
    const across = axis.clone().cross(up).normalize()
    const down = axis.clone().cross(across)
    const around = a => across.clone().multiplyScalar(sin(a)).addScaledVector(down, cos(a))
    const sides = s.count * (fine && !viper && !comfrey ? 6 : 4)
    for (let j = 0; j < rings.length; j++) {
      const [z, width] = rings[j]
      for (let i = 0; i <= sides; i++) {
        const a = 2 * PI * i / sides, ridge = cos(s.count * a)
        const lobe = (.5 + .5 * ridge) ** (spread || gentian ? 1.51 : .68)
        let h = z, radius = width * (1 + .05 * ridge)
        if (j === rings.length - 1) {
          h += lobe * (1 - z)
          radius += lobe * (spread ? .38 : peach ? .083 : .042)
          if (fox) h += .146 * Math.max(0, cos(a)) ** 5
          if (viper) h -= .148 * cos(a)
        }
        const point = move(move(base, axis, h * r), around(a), r * radius)
        const shade = tint(colour, .65 + .46 * z + .11 * ridge)
        if (spread || peach) shade.lerp(core, .52 * (1 - z) ** 3)
        if (!j) shade.multiplyScalar(.44)
        if (comfrey && j === rings.length - 1) shade.lerp(core, .68)
        batch.vertex(point.multiplyScalar(p.height), up, .764 + .222 * i / sides, .514 + .222 * z, shade)
        const k = batch.count - 1
        if (i && j) batch.quad(k - sides - 2, k - sides - 1, k, k - 1)
      }
    }
    if (spread || peach) {
      const style = move(base, axis, r * (spread ? .58 : .77))
      tube(base, style, .035 * r, .021 * r, core, 5)
      for (let i = 0; i < 3; i++) {
        const fork = move(move(style, axis, r * .141), around(2 * PI * i / 3), r * .089)
        tube(style, fork, .025 * r, .018 * r, core, 4)
      }
    }
    if (viper) {
      for (let i = 0; i < 4; i++) {
        const side = around((i - 1.5) * .88)
        const tip = move(move(base, axis, r * (1.19 + .116 * (i % 2))), side, .32 * r)
        tube(move(base, axis, .12 * r), tip, .019 * r, .012 * r, core, 4)
        if (fine) bead(tip, axis, .032 * r, .053 * r, new Color('#ded4bf'), 4, 2)
      }
    }
    if (gentian) {
      const style = move(base, axis, .684 * r)
      tube(base, style, .03 * r, .014 * r, new Color('#e3bd8c'), 4)
      bead(style, axis, .044 * r, .071 * r, new Color('#f1dfaf'), 5, 3)
    }
    // Follow the corolla wall to keep the markings on its surface.
    if (fine && (fox || gentian)) {
      const wall = (index, a, t) => {
        const [z, w] = rings[index], [nextZ, nextW] = rings[index + 1]
        const width = (w + t * (nextW - w)) * ((fox ? .948 : 1) + .05 * cos(s.count * a))
        return move(move(base, axis, r * (z + t * (nextZ - z))), around(a), width * r)
      }
      if (fox) {
        for (let i = -4; i <= 4; i++) {
          const a = .361 * i
          let prev = wall(1, a, .33 + .21 * sin(i))
          for (let j = 1; j <= 6; j++) {
            const bend = .094 * sin(j * 1.94 + i * 5)
            const point = wall(Math.ceil(j / 2), a + bend, j % 2 ? .45 : 1)
            tube(prev, point, .008 * r, .005 * r, core, 3)
            prev = point
          }
        }
      } else {
        for (let i = 0; i < 18; i++)
          bead(wall(1 + Math.floor(i / 6), i * turn, .34 + .32 * sin(i * 8)),
            axis, .016 * r, .025 * r, core, 4, 2)
      }
    }
  }

  function lips(base, axis, r, colour) {
    const throat = move(base, axis, .41 * r)
    const vertical = up.clone().addScaledVector(axis, -axis.y).normalize()
    tube(base, throat, .08 * r, .137 * r, colour, 7)
    tube(throat, move(throat, axis, .054 * r), .137 * r, .019 * r, tint(colour, .55), 7)
    blade(move(throat, vertical, .111 * r), vertical, axis, .531 * r, .172 * r, .169 * r, .307 * r, colour,
      { panel: 1, shape: .39, fold: -.87, rows: 6 })
    for (const j of [-1, 0, 1]) {
      const dir = axis.clone().applyAxisAngle(vertical, j * .65)
      blade(move(throat, vertical, -.104 * r), vertical, dir, (j ? .236 : .421) * r, .134 * r, -.052 * r, -.083 * r, colour,
        { panel: 1, notch: .14, shape: .52, fold: .37, tipColour: core, rows: 4, cols: 2 })
    }
  }

  function openFace(base, axis, r, colour) {
    const around = frame(axis)
    const centre = move(base, axis, primula ? .76 * r : .19 * r)
    if (mullein) tube(base, centre, .17 * r, .136 * r, colour, 5)
    if (primula) {
      const shoulder = move(base, axis, .375 * r)
      const pale = leaf.clone().lerp(new Color('#fff5b7'), cowslip ? .54 : .13)
      const width = r * (cowslip ? .287 : .179)
      tube(base, shoulder, .086 * r, width, pale, 5)
      tube(shoulder, move(base, axis, .624 * r), width, .139 * r, pale, 5)
      tube(shoulder, centre, .098 * r, .144 * r, colour, 8)
      for (let i = 0; i < 5; i++)
        blade(base, around(i * .4 * PI), axis, .711 * r, .047 * r, .147 * r, width * .66,
          leaf, { rows: 5, cols: 2, shape: .54 })
    }
    bead(centre, axis, r * (mullein ? .213 : .118), .073 * r, core, 7, 3)
    if (primula) bead(move(centre, axis, .074 * r), axis, .045 * r, .027 * r, colour, 6, 3)
    for (let j = 0; j < 5; j++) {
      const dir = around(j * 2 * PI / 5)
      const length = mullein ? 1 - .16 * cos(j * 2 * PI / 5) : cowslip ? .376 : .59
      blade(centre, axis, dir, r * length, r * length * .472, (cowslip ? .279 : .114) * r,
        r * (mullein ? .08 : -.018), colour,
        { panel: 1, shape: .48, flare: .87, notch: primula ? .134 : 0, fold: .29,
          rows: fine && primula ? 8 : 4, cols: 4, ripple: mullein ? .17 : .04, phase: j })
      if (mullein) {
        const filament = move(move(centre, dir, .242 * r), axis, r * (.326 + .061 * (j % 2)))
        tube(centre, filament, .094 * r, .063 * r, core, 5)
        if (fine) bead(filament, dir, .062 * r, .084 * r, new Color('#ff8d19'), 5, 3)
      } else if (cowslip)
        blade(move(centre, axis, .024 * r), axis, dir, .206 * r, .054 * r, .155 * r, -.018 * r,
          core, { panel: 1, rows: 4, cols: 2 })
    }
  }

  function bloom(base, axis, closed = false, scale = 1) {
    const r = s.size * vary(.34) * scale
    const colour = tint(tips, vary(.81))
    const bud = closed || buds
    const centre = move(base, axis, r * (dry ? .19 : bud ? .29 : mullein ? .09 : .63))
    const score = centre.y + .5 * centre.z + .18 * axis.z - (closed ? 1 : 0)
    if (score > best) {
      best = score
      bloomFocus = [...centre.multiplyScalar(p.height), r * p.height * (mullein ? 1.4 : .99), ...axis]
    }
    const calyx = primula ? .156 : mullein ? .27 : .142
    bead(move(base, axis, -calyx * r * .31), axis, calyx * r, calyx * r, leaf, 5, 2)
    if (!bud && !dry && profiles[form])
      bead(move(base, axis, .151 * r), axis, .149 * r, .046 * r, tint(colour, .41), 8, 2)
    if (fine && profiles[form] && !viper) {
      const around = frame(axis)
      for (let j = 0; j < 5; j++)
        blade(base, around(j * .4 * PI), axis, (peach ? .162 : .28) * r, .072 * r,
          (gentian || peach ? .354 : .221) * r, .081 * r, leaf, { rows: 3, cols: 2, flare: -.68 })
    }
    if (dry || bud) {
      const budColour = dry ? core : viper ? core.clone().lerp(leaf, .19) : colour.lerp(leaf, .32)
      bead(move(base, axis, r * (dry ? .17 : .27)), axis, calyx * r, r * (dry ? .226 : .363),
        budColour, 5, 3, dry ? 'ribbed' : 'cone')
    } else if (primula || mullein) openFace(base, axis, r, colour)
    else if (sage) lips(base, axis, r, colour)
    else bell(base, axis, r, colour)
  }

  // A common point of origin on the bare scape. Cowslip pedicels bend
  // through a narrower fan than the more outward-facing oxlip flowers.
  function umbel(head, angle) {
    const flowers = cowslip ? 9 : 7
    for (let j = 0; j < flowers; j++) {
      const t = j / (flowers - 1)
      const dir = ray(angle + sin(j * turn) * (cowslip ? 1.36 : 2.24))
      const elbow = move(head, dir, .039, .064 + .07 * t)
      const base = move(elbow, dir, .069 - .042 * t, .089 * t - .054)
      stem(head, elbow, .0054, .004)
      stem(elbow, base, .004, .0034)
      const pitch = dry ? 1.7 : (cowslip ? -1.45 : -.89) + t * 1.69
      bloom(base, move(dir, up, pitch).normalize(), j === flowers - 1)
    }
  }

  function raceme(stemAt, angle) {
    const n = fox ? 13 : spread ? 6 : 5
    for (let j = 0; j < n; j++) {
      const t = j / (n - 1)
      const dir = ray(angle + (fox ? sin(j * turn) * 1.04 : j * turn) + .27 * sin(5 * j + angle))
      const root = stemAt(1 - (1 - t) * (spread ? .422 : .351) * (1 - .24 * t))
      const reach = spread ? (.174 - .132 * t) * vary() : (fox ? .039 : .061) * vary()
      const lift = spread ? .271 * (1 - t) + .018 : .021 - .007 * cos(j * 5)
      const joint = move(root, dir, reach * .49, lift * .55 + (spread ? -.009 : .018))
      const base = move(root, dir, reach, lift)
      stem(root, joint, .002, .0016)
      stem(joint, base, .0016, .0013)
      blade(root, up, dir, .046, .005, .029, .009, leaf, { rows: 4, cols: 2 })
      const pitch = spread ? .37 + rng() : fox ? -.98 + t * .61 : -.75 + .89 * t
      bloom(base, move(dir, up, pitch).normalize(), j === n - 1, 1 - .13 * t)
      if (spread && j % 2 === 0) {
        const fork = ray(angle + j * turn + 1.32)
        const tip = move(joint, fork, .074, .113 - .074 * t)
        stem(joint, tip, .0014)
        bloom(tip, move(fork, up, 1.24).normalize(), j === 4, .91)
      }
    }
  }

  function whorls(stemAt, angle) {
    const levels = gentian ? 3 : 7
    for (let j = 0; j < levels; j++) {
      const t = j / (levels - 1), a = angle + j * PI / 2
      const root = stemAt(1 - (1 - t) * (gentian ? .298 : .44) * (1 - t * .32))
      for (const sign of [0, PI])
        foliage(root, a + sign, gentian ? .53 - .25 * t : .18 - .09 * t, .42)
      const flowers = gentian && j < 2 ? 4 : s.count
      for (let i = 0; i < flowers; i++) {
        const dir = ray(a + 2 * PI * i / flowers + rng() * .15)
        const base = move(root, dir, gentian ? .028 : .008, .006)
        stem(root, base, .0026)
        const pitch = gentian ? 1.63 + rng() * 1.09 : .13 + rng() * .48
        const closed = !gentian && (j === levels - 1 || (i + j * 3) % 7 === 0)
        bloom(base, move(dir, up, pitch).normalize(), closed, 1 - .102 * t)
      }
      if (gentian && j === levels - 1) bloom(root, move(up, ray(a), .09).normalize(), true)
    }
  }

  // Successive cymes shorten towards the top of the bugloss spike.
  // Comfrey carries drooping coils on longer axillary branches.
  function coils(stemAt, angle) {
    const clusters = comfrey ? 4 : 13
    for (let i = 0; i < clusters; i++) {
      const t = i / (clusters - 1)
      const dir = ray(angle + i * turn), cross = dir.clone().cross(up)
      const root = stemAt(1 - (1 - t) * (comfrey ? .34 : .493))
      const length = (comfrey ? .122 : .067 - t * .042) * (1 + .13 * sin(angle + i * turn))
      let prev = move(root, dir, length * .47, comfrey ? .082 : .029)
      stem(root, prev, comfrey ? .004 : .0028)
      foliage(root, angle + i * turn, comfrey ? .358 : .35 - .21 * t, comfrey ? .22 : .74)
      const flowers = comfrey ? 8 : 5
      for (let j = 0; j < flowers; j++) {
        const u = (j + 1) / flowers
        const joint = move(root, dir, length * (.47 + .67 * sin(2.18 * u)),
          (comfrey ? .082 : .029) + length * (.44 * u - .56 * u * u))
        stem(prev, joint, .0023)
        prev = joint
        const axis = move(dir, cross, j % 2 ? .83 : -.83, comfrey ? -2.43 : .76 + .37 * cos(j + i)).normalize()
        const base = move(joint, axis, comfrey ? .014 : .008)
        stem(joint, base, .0016)
        bloom(base, axis, j >= flowers - (comfrey ? 3 : 2) || (viper && i === clusters - 1), 1.1 - .35 * u)
      }
    }
  }

  function spike(stemAt, angle) {
    for (let j = 0; j < 47; j++) {
      const t = j / 46, root = stemAt(.54 + .46 * t)
      const dir = ray(angle + j * turn)
      const base = move(root, dir, .014 - .009 * t, .014)
      stem(root, base, .0021)
      bloom(base, move(dir, up, .21 + .46 * t).normalize(), t > .82 || j % 4 === 0)
      bead(move(base, up, .003), dir, .0046, .0058, tint(leaf, 1.35), 5, 3)
    }
  }

  for (let i = 0; i < count; i++) {
    const angle = phase + i * turn + .26 * rng(), dir = ray(angle)
    const extent = p.spread * Math.sqrt((i + .37) / count)
    const height = s.stature * (i ? .747 + .25 * rng() : .958 + .042 * rng())
    const curve = .39 * extent * p.variation * (2 * rng() - 1)
    const stemAt = t => {
      const reach = (primula ? .052 : .159) + .391 * t + .087 * sin(t * PI)
      const point = move(new Vector3(), dir, extent * reach, height * t)
      point.addScaledVector(ray(angle + PI / 2), curve * sin(PI * t))
      if (p.variant === 'windswept') point.x = point.x * (1 - .26 * t) + .226 * p.spread * t * t
      point.x += p.lean * point.y
      return point
    }
    const radius = primula ? .011 : spread || peach ? .0029 : comfrey || gentian ? .0076 : .0051
    for (let j = 0; j < 8; j++)
      stem(stemAt(j / 8), stemAt((j + 1) / 8), radius * (1 - j / 16), radius * (1 - (j + 1) / 16))
    if (viper && fine) {
      const bristle = leaf.clone().lerp(new Color('#e5d7a2'), .67)
      for (let j = 0; j < 74; j++) {
        const t = (j + 1) / 75
        const side = ray(angle + j * turn)
        const start = move(stemAt(t), side, radius * (.84 - .42 * t))
        tube(start, move(start, side, .004, .005), .00093, .00014, bristle, 3)
      }
    }
    const basal = primula ? (i ? 0 : 13) : mullein ? 9 : 5
    for (let j = 0; j < basal; j++)
      foliage(stemAt(.016), angle + j * turn, 1 - .29 * j / basal, .012 + .67 * j / basal)
    if (primula) {
      umbel(stemAt(1), angle)
      continue
    }
    const pairs = sage || gentian
    const nodes = pairs ? (sage ? 2 : 4) : peach ? 13 : 9
    for (let j = 0; j < nodes; j++) {
      const t = (j + .92 + .08 * sin(j * turn + angle)) / nodes
      const level = t * (sage ? .386 : mullein ? .463 : .57)
      const root = stemAt(level)
      const a = angle + j * (pairs ? PI / 2 : turn) + .21 * cos(j + angle)
      const scale = (gentian ? .95 : .98) - (gentian ? .28 : mullein ? .69 : .49) * t
      foliage(root, a, scale, .06 + .52 * t)
      if (pairs) foliage(root, a + PI, scale, .06 + .52 * t)
      if (comfrey) {
        // A decurrent margin continues down the internode as a narrow wing.
        const internode = stemAt(Math.max(0, level - .09)).sub(root)
        blade(root, ray(a), internode, 1, .002, 0, .014 * scale, leaf, { rows: 5, cols: 2 })
      }
    }
    if (sage || gentian) whorls(stemAt, angle)
    else if (comfrey || viper) coils(stemAt, angle)
    else if (mullein) spike(stemAt, angle)
    else raceme(stemAt, angle)
  }
  return { count, bloomFocus }
}
