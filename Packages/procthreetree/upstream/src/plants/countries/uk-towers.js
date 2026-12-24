import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1579, 'Bistort', 'Bistorta officinalis', 'Wildlife farm',
    'damp meadow pasture stream bank', 'flower perennial rose pink spike basal',
    'Look for a single blunt pink spike on each bare upper stem, above long-stalked leaves with wavy margins.',
    flower(.63,.49,'#608842','#f7abcd','bistort',82,.014,'#fff0e9',7,.222,.056,.89)),
  plant(1594, 'Great Burnet', 'Sanguisorba officinalis', 'Wildlife farm',
    'wet meadow floodplain grassland', 'flower perennial maroon pinnate toothed',
    'Follow the toothed oval leaflets up to the forks that carry small, elongated maroon heads.',
    flower(1.22,.367,'#588849','#98213e','burnet',36,.0082,'#d87585',5,.226,.017,.971)),
  plant(1608, 'Common Figwort', 'Scrophularia nodosa', 'Wildlife farm',
    'damp woodland hedge ditch shade', 'flower perennial green purple square opposite',
    'Compare the sharp teeth on opposite, pointed leaves with the rounded green flowers and dark purple upper lips.',
    flower(1.18,.274,'#558238','#783549','figwort',6,.008,'#92ab40',3,.127,.038,.954)),
  plant(1609, 'Foxglove', 'Digitalis purpurea', 'Wildlife farm',
    'woodland clearing heath bank garden', 'flower biennial purple pink white tubular rosette',
    'Look into the pale, dark-spotted throats of the hanging bells, crowded along one side of a tall leafy spike.',
    flower(1.54,.319,'#628451','#c04d9d','foxglove',26,.039,'#661a51',3,.189,.038,.988)),
  plant(1620, 'Purple Loosestrife', 'Lythrum salicaria', 'Wildlife farm',
    'wetland ditch pond riverbank marsh', 'flower perennial reddish purple whorls lanceolate',
    'Look for six crinkled petals on each flower and tiers of purple blooms above narrow, stalkless leaves.',
    flower(.97,.337,'#517d3c','#d136a1','loosestrife',11,.012,'#f6cc65',6,.101,.01,.983)),
  plant(1621, 'Mountain Sorrel', 'Oxyria digyna', 'Wildlife farm',
    'mountain scree damp alpine rocky', 'herb perennial green red kidney winged',
    'Look for round kidney-shaped leaves on red stalks below airy sprays of green flowers and red-winged fruits.',
    flower(.284,.478,'#698c46','#a7b656','sorrel',7,.011,'#ca4344',5,.185,.068,.959)),
  plant(1638, 'Water Figwort', 'Scrophularia auriculata', 'Wildlife farm',
    'wetland riverbank pond ditch', 'flower perennial maroon brown winged opposite',
    'Trace the wings on the square stem to paired oval leaves with small basal lobes and clusters of maroon-brown flowers.',
    flower(.682,.374,'#497846','#7b3032','figwort',5,.014,'#b36948',3,.153,.056,.938)),
  plant(1703, "Red Bistort 'Fat Domino'", 'Bistorta amplexicaulis', 'Wildlife farm',
    'damp garden border stream bank', 'flower perennial blood red spike clasping',
    'Compare the long, deep red flower spikes with the broad pointed leaves that clasp the stem below them.',
    flower(1.21,.443,'#598239','#c11536','bistort',116,.011,'#fd9082',8,.169,.051,.85)),
  plant(1705, "Amaranth 'Love Lies Bleeding'", 'Amaranthus caudatus', 'Wildlife farm',
    'sunny cultivated garden border', 'flower annual red tassels pendant panicle',
    'Follow the reddish branches past broad, long-stalked leaves to the dense crimson tassels that arch over and trail down.',
    flower(2.19,.33,'#66843e','#b71540','amaranth',6,.016,'#7e1332',1,.114,.042,.932)),
  plant(1734, 'Salad Burnet', 'Poterium sanguisorba', 'Wildlife farm',
    'dry grassland chalk bank garden', 'herb perennial crimson pinnate round',
    'Look for round, toothed leaflets and spherical green heads with crimson tufts above a fringe of dangling stamens.',
    flower(.442,.483,'#568757','#ce2350','burnet',32,.016,'#edd281',6,.312,.02,.963)),
].map(record => ({ ...record, draw }))

const { PI, sin, cos } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const move = (base, dir, reach, rise = 0) => base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)
const tint = (c, value) => c.clone().multiplyScalar(value)

function draw(p, s, batch, rng) {
  const { blade, bead, tube, fanLeaf } = surfaces(batch, p)
  const burnet = s.form === 'burnet', salad = p.species === 'Salad Burnet'
  const bistort = s.form === 'bistort', pink = p.species === 'Bistort'
  const figwort = s.form === 'figwort', water = p.species === 'Water Figwort'
  const fox = s.form === 'foxglove', loose = s.form === 'loosestrife'
  const tassels = s.form === 'amaranth', sorrel = s.form === 'sorrel'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young', dry = stage === 'dry'
  const fade = dry ? .93 : stage === 'faded' ? .48 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b49758'), fade)
  const tips = new Color(p.tips).lerp(new Color('#d4a270'), fade)
  const core = new Color(s.core).lerp(new Color('#865431'), fade)
  const ruddy = tassels || sorrel || loose || water || burnet
  const stalk = leaf.clone().lerp(new Color(ruddy ? '#9c394a' : '#c1cf7c'), sorrel || tassels ? .62 : .29)
  const vary = (amount = .52) => 1 + (rng() - .5) * amount * p.variation
  const abundance = p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.45 : 1
  const density = p.density * abundance
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const phase = rng() * PI * 2
  // Only projected cards need a one-texel minimum for the supporting stems.
  const minimum = batch.geometry ? 0 : 2.35 * s.spread / ((p.resolution ?? 512) - 8)
  const stem = (a, b, width, end = width, sides = 5) =>
    tube(a, b, Math.max(minimum, width), Math.max(minimum, end), stalk, sides)
  let bloomFocus, best = -Infinity
  function focus(point, radius, view) {
    const score = point.y + .39 * point.z
    if (score <= best) return
    best = score
    bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view.normalize()]
  }

  function foliage(base, a, scale, slope) {
    const l = s.bladeLength * scale, w = s.bladeWidth * scale
    const dir = radial(a), colour = tint(leaf, vary(1.15))
    const rise = l * (slope + .54 * rng() - fade * .17)
    if (sorrel) {
      const petiole = move(base, dir, l, rise)
      stem(base, petiole, .004, .0025)
      fanLeaf(petiole, dir, colour, false)
    } else if (burnet) {
      const end = move(base, dir, l * .8, rise)
      tube(base, end, Math.max(.002, minimum * .54), Math.max(.0007, minimum * .36), leaf, 4)
      const pairs = salad ? 6 : 4
      for (let j = 0; j <= pairs; j++) {
        const t = 1 - .82 * j / pairs
        const point = base.clone().lerp(end, t)
        for (const sign of j ? [-1, 1] : [0]) {
          const length = (salad ? .169 : .262) * l * (.7 + t * .36) * vary()
          blade(point, up, radial(a + sign * (1.42 - .44 * t)), length, w * (.82 + .21 * t),
            length * (.13 + .58 * rng()), length * .15, colour,
            { shape: salad ? .39 : .55, serration: .19, torsion: 2 * rng() - 1, phase: a, rows: 12, cols: 3 })
        }
      }
    } else {
      const petiole = tassels || (pink && base.y < .23) ? .47 : figwort ? .19 : 0
      const root = move(base, dir, l * petiole, rise * petiole)
      if (petiole) stem(base, root, .003, .0016)
      if (water || (bistort && !pink))
        for (const side of [-1, 1])
          blade(root, up, radial(a + side * 2.22), w * .67, w * .42, w * .21, .003, colour,
            { shape: .42, serration: water ? .12 : 0, rows: 6, cols: 2 })
      const arch = l * (loose ? .1 : .21)
      blade(root, up, dir, l, w, rise, arch, colour, {
        flare: fox ? .36 : -.64, shape: water ? .46 : .7,
        serration: figwort ? (water ? .084 : .16) : fox ? .067 : 0,
        torsion: 1.65 * (rng() - .5), ripple: loose ? .04 : .16, phase: a,
        rows: figwort || fox ? 18 : 10, cols: loose ? 2 : 4,
      })
      if (scale > .62 && !loose)
        blade(root, up, dir, l, w * .037, rise, arch + .013 * w, tint(colour, 1.58),
          { rows: 10, cols: 2, shape: .31, flare: -1.2 })
    }
  }

  // A spiral of florets around a continuous receptacle. Great burnet has
  // four petal-like sepals, bistort five tepals and a brush of pale stamens.
  function head(base, a, scale) {
    const r = Math.max(minimum * 1.75, s.size * scale * (buds ? .72 : 1))
    const length = (1 - s.stature) * scale * (buds ? .64 : 1)
    const axis = move(up, radial(a + sin(a * 4)), .19 * vary(1.89)).normalize()
    const around = frame(axis)
    const centre = move(base, axis, length * .5)
    const colour = buds || salad ? leaf.clone().lerp(stalk, .27) : tips
    bead(centre, axis, .82 * r, length * .51, tint(colour, .68), 9, 7)
    const n = Math.round(s.count * scale)
    for (let j = 0; j < n; j++) {
      const t = (j + .5) / n, side = around(a + j * turn + .28 * sin(j + a))
      const radius = r * (1 - (2 * t - 1) ** (salad ? 2 : 6)) ** .5
      const point = move(base, axis, length * t).addScaledVector(side, radius * .7)
      const face = move(side, axis, (t - .44) * 1.35).normalize()
      const size = r * .35 * vary()
      const c = tint(colour, vary(1.34))
      bead(point, face, size, size * 1.24, c, 5, 3)
      if (buds || dry) continue
      const end = move(point, face, size)
      const aroundFace = frame(face)
      if (salad) {
        for (let k = 0; k < 4; k++) {
          const dir = aroundFace(k * PI / 2)
          if (t > .64)
            blade(end, face, dir, size, size * .39, 1.37 * size, -.28 * size, tips, { panel: 1, rows: 3, cols: 2 })
          else if (t < .38) {
            const anther = move(end, dir, size, -size * (1.7 + .45 * sin(j + k)))
            tube(end, anther, .00051, .00037, core, 3)
            bead(anther, up, .0009, .0014, core, 4, 2)
          }
        }
      } else if (!bistort || t < .83) {
        const lobes = bistort ? 5 : 4
        for (let k = 0; k < lobes; k++) {
          const dir = aroundFace(k * 2 * PI / lobes)
          blade(end, face, dir, size * .85, size * .44, .59 * size, -.12 * size, c,
            { panel: 1, shape: .47, rows: 3, cols: 2 })
          if (k % 2) {
            const tip = move(end, face, size * (pink ? 1.7 : .92)).addScaledVector(dir, .41 * size)
            tube(end, tip, .096 * size, .067 * size, core, 3)
            bead(tip, face, .147 * size, .184 * size, core, 4, 2)
          }
        }
      }
    }
    focus(centre, length * .55 + 1.4 * r, move(radial(a), up, .24))
  }

  function sorrelFlower(base, face, side, r, fruit, colour) {
    if (fruit) {
      bead(base, side, r, .16 * r, core, 10, 4)
      bead(base, side, r * .52, .33 * r, stalk, 7, 4)
      return
    }
    const around = frame(face)
    for (let k = 0; k < 4; k++) {
      const dir = around(k * PI / 2)
      blade(base, face, dir, .57 * r, .31 * r, .44 * r, -.17 * r, colour,
        { panel: 1, shape: .46, rows: 3, cols: 2 })
      const tip = move(base, face, .64 * r).addScaledVector(dir, .23 * r)
      tube(base, tip, .035 * r, .026 * r, colour, 3)
      bead(tip, face, .095 * r, .12 * r, core, 4, 2)
    }
  }

  function figwortFlower(base, face, direction, r, colour) {
    const around = frame(face)
    for (let m = 0; m < 5; m++)
      blade(base, around(m * 2 * PI / 5), face, .58 * r, r * (water ? .31 : .22),
        .54 * r, .14 * r, leaf, { rows: 4, cols: 2, fold: -.27, tipColour: tint(leaf, 1.62) })
    const lip = move(base, face, .97 * r)
    bead(move(base, face, .54 * r), face, .51 * r, .57 * r, core, 10, 6)
    bead(lip, face, .32 * r, .21 * r, tint(colour, .22), 7, 4)
    for (const sign of [-1, 1]) {
      const hood = radial(direction + sign * .43)
      blade(lip, up, hood, .53 * r, .28 * r, .45 * r, .19 * r, colour,
        { panel: 1, shape: .41, fold: -.41, rows: 5 })
      const pollen = move(lip, hood, .46 * r, -.045 * r)
      tube(lip, pollen, .046 * r, .031 * r, core, 3)
      bead(pollen, up, .077 * r, .053 * r, new Color('#edc770'), 5, 2)
    }
    blade(lip, up, radial(direction), r * .44, r * .23, -.23 * r, -.06 * r, colour, { panel: 1, rows: 4 })
  }

  function loosestrifeFlower(base, face, angle, r, colour) {
    const around = frame(face)
    for (let m = 0; m < 6; m++) {
      const petal = around(m * PI / 3)
      blade(base, face, petal, r, .33 * r, .28 * r, -.048 * r, colour,
        { panel: 1, shape: .48, flare: 1.24, ripple: .24, phase: m + angle, rows: 5, cols: 3 })
      const anther = move(base, face, r * (m % 2 ? .63 : .41)).addScaledVector(petal, r * .23)
      tube(base, anther, .00044, .00031, tips, 3)
      bead(anther, face, .056 * r, .084 * r, core, 4, 2)
    }
  }

  // Figwort cymes, sorrel sprays and loosestrife whorls all shorten
  // towards the tip. Keep the unopened flowers at the last nodes.
  function tiers(path, a) {
    for (let j = 0; j < s.count; j++) {
      const t = (j + .26 * sin(a + 4 * j)) / s.count
      const r = Math.max(s.size * (1 - .32 * t) * vary(), 1.88 * minimum)
      const origin = path(1 - (loose ? .29 : .37) * (1 - t))
      const arms = loose ? 4 + j % 2 : sorrel ? 1 : 2
      for (let k = 0; k < arms; k++) {
        const angle = a + j * (figwort ? PI / 2 : turn) + k * 2 * PI / arms + .31 * (rng() - .5)
        const dir = radial(angle)
        const reach = (loose ? .007 : sorrel ? .072 : .094) * (1 - .82 * t) * vary(1.03)
        const tip = move(origin, dir, reach, loose ? .014 * rng() : .062 * vary(1.25))
        stem(origin, tip, .002, .0012)
        if (!sorrel && k < 2) foliage(origin, angle, .41 - .32 * t, .73)
        const flowers = loose ? 1 : sorrel ? 9 : 3
        for (let i = 0; i < flowers; i++) {
          const u = i / flowers
          const direction = angle + i * (figwort ? 2.05 : turn)
          const side = radial(direction)
          const joint = origin.clone().lerp(tip, sorrel ? 1 - .86 * u : 1 - .54 * u)
          const face = move(side, up, .21 + .84 * rng()).normalize()
          const base = move(joint, face, r * (figwort ? 2.14 : .85))
          const closed = buds || j === s.count - 1 || (i > 0 && t + .51 * u > .96)
          const colour = tint(tips, vary(.8))
          if (loose) tube(joint, base, .002, .003, stalk, 5)
          else tube(joint, base, .0014, .0011, stalk, 4)
          if ((buds || !closed) && (t < .72 || dry)) focus(base, (sorrel ? 5 : 3.5) * r, face)
          if (sorrel) {
            const fruit = dry || (!closed && t - .28 * u < .48 + fade)
            if (closed && !dry) bead(base, face, r * .52, r * .72, leaf, 6, 4)
            else sorrelFlower(base, face, side, r, fruit, colour)
          } else if (dry || closed) {
            bead(base, face, r * .43, r * .78, dry ? stalk : leaf.clone().lerp(tips, loose ? .68 : .3), 7, 4, 'cone')
          } else if (figwort) figwortFlower(base, face, direction, r, colour)
          else loosestrifeFlower(base, face, angle, r, colour)
        }
      }
    }
  }

  // Alternate bells face a common side of the spike. Older capsules sit
  // upright below them and the youngest buds point up at the apex.
  function bells(path, a) {
    for (let j = 0; j < s.count; j++) {
      const t = (j + .22 * sin(j + a)) / s.count, angle = a + 1.31 * sin(j * turn) + .29 * cos(a + j)
      const dir = radial(angle), base = path(.562 + .438 * t)
      const r = s.size * (1 - .41 * t ** 3) * vary(.36)
      const pod = dry || (!buds && t < .076 + fade * .68)
      const closed = buds || t > .81
      const axis = move(dir, up, pod || closed ? 1.25 : -.86 + .43 * t + .17 * sin(j)).normalize()
      const joint = move(base, dir, r * (.41 - .25 * t), r * .29)
      stem(base, joint, .0017)
      blade(base, up, dir, .48 * r, .093 * r, .35 * r, -.12 * r, leaf, { rows: 5, cols: 2 })
      const around = frame(axis)
      for (let k = 0; k < 5; k++)
        blade(joint, around(k * 2 * PI / 5), axis, .31 * r, .077 * r, .16 * r, .043 * r,
          leaf, { rows: 4, cols: 2 })
      if (closed || pod) {
        const colour = pod ? stalk : leaf.clone().lerp(tips, .75 * (1 - t ** 6))
        bead(move(joint, axis, .22 * r), axis, .137 * r, .235 * r, colour, 8, 5, 'cone')
        if (buds || dry) focus(joint, .89 * r, dir)
        continue
      }
      const colour = tint(tips, 1.1 + .19 * sin(j))
      const down = up.clone().negate().projectOnPlane(axis).normalize()
      const across = down.clone().cross(axis)
      const rim = colour.clone().lerp(new Color('#fff4f3'), .79)
      bead(move(joint, axis, .157 * r), axis, .149 * r, .16 * r, tint(core, .63), 10, 5)
      for (const sign of [-1, 1]) {
        const tip = move(joint, axis, r * .61).addScaledVector(down, -.14 * r).addScaledVector(across, sign * r * .069)
        tube(joint, tip, .016 * r, .011 * r, rim, 4)
        bead(tip, axis, .029 * r, .059 * r, core, 6, 3)
      }
      // Loft a hollow corolla with a projecting lower lip. Reuse its
      // curved inner wall for the pale throat and plum-coloured freckles.
      function wall(t, theta, inset = 0) {
        const lip = Math.max(0, cos(theta))
        const reach = t * (.89 + t ** 4 * (.16 * lip ** 4 + .026 * cos(5 * theta)))
        const radius = .078 + .184 * sin(t * 1.84) + .035 * t ** 6 - inset
        return move(joint, axis, reach * r)
          .addScaledVector(down, r * (radius * cos(theta) + .085 * t * t))
          .addScaledVector(across, r * radius * sin(theta))
      }
      for (let row = 0; row <= 10; row++) {
        const v = row / 10
        for (let k = 0; k <= 22; k++) {
          const u = k / 22, theta = u * 2 * PI
          const light = Math.max(0, cos(theta)) * sin(PI * v ** 1.6)
          const c = colour.clone().lerp(rim, .91 * light + .075 * v)
          batch.vertex(wall(v, theta).multiplyScalar(p.height), up, .764 + .22 * u, .514 + .22 * v, c)
          const n = batch.count - 1
          if (k && row) batch.quad(n - 24, n - 23, n, n - 1)
        }
      }
      for (let m = 0; m < 17; m++) {
        const theta = 1.17 * sin(m * turn + j * 1.82)
        const point = wall(.37 + (m + .58 * sin(4 * m)) * .036, theta, .014)
        const normal = move(down.clone().multiplyScalar(cos(theta)), across, sin(theta))
        const spot = .026 * r * (1 + .38 * sin(m + j))
        bead(point, normal, spot, .011 * r, core, 7, 3)
      }
      focus(move(joint, axis, .67 * r), .72 * r, move(axis, up, .29))
    }
  }

  // Tassels turn over a rounded shoulder before the weight of the
  // glomerules draws them down. Shorter lateral ropes share that shoulder.
  function tassel(base, a, scale) {
    const dir = radial(a), side = radial(a + PI / 2)
    const length = scale * (buds ? .114 : .362) * vary()
    const arch = scale * .055 * vary(1.37)
    const reach = scale * .087 * vary(.95)
    const radius = s.size * scale * (buds ? .58 : 1)
    const colour = buds ? stalk : tips
    let last = base
    for (let j = 1; j <= 38; j++) {
      const t = j / 38, r = radius * (1 - .59 * t ** 4) * vary(.78)
      const point = move(base, dir, reach * (1 - (1 - t) ** 9),
        arch * (1 - (1 - t) ** 14) - length * t ** 1.63)
        .addScaledVector(side, .022 * t * sin(7 * t + a))
      tube(last, point, .93 * r, .9 * r, buds ? leaf : core, 6)
      const segment = point.clone().sub(last)
      const depth = .68 * r + .51 * segment.length()
      const axis = segment.normalize(), around = frame(axis)
      for (let k = 0; k < 5; k++) {
        const tuft = move(point, around(k * 2 * PI / 5 + j * turn), .74 * r)
        tuft.lerp(last, .77 * rng())
        bead(tuft, axis, r * .64, depth, tint(colour, vary(1.52)), 5, 3, 'cone')
      }
      if (j === 5) focus(point, .081 * scale, move(dir, up, .28))
      last = point
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + rng() * .29, dir = radial(a)
    const spread = p.spread * Math.sqrt((i + .16) / count)
    const height = s.stature * (i ? .66 + .31 * rng() : 1) * (buds ? .85 : 1)
    const bend = (rng() - .5) * .29 * p.spread
    const path = t => {
      const reach = spread * (.14 + (tassels ? .19 : .43) * t + .086 * sin(t * PI))
      const point = dir.clone().multiplyScalar(reach)
      point.y = height * t
      point.addScaledVector(radial(a + PI / 2), bend * (sin(t * PI) + .44 * sin(t * 6.5)))
      point.x += p.lean * point.y
      if (p.variant === 'windswept') point.x += (.22 * p.spread - .28 * point.x) * t * t
      return point
    }
    const width = tassels || water ? .0085 : burnet ? .0034 : .005
    const girth = t => width * (1 - .66 * t)
    for (let j = 0; j < 12; j++) {
      const t = j / 12, u = (j + 1) / 12
      const base = path(t), end = path(u)
      stem(base, end, girth(t), girth(u), figwort || loose ? 4 : 7)
      if (water) {
        const around = frame(end.clone().sub(base).normalize())
        for (let k = 0; k < 4; k++) {
          const edge = around(k * PI / 2)
          tube(move(base, edge, girth(t)), move(end, edge, girth(u)), .0023, .002, leaf, 3)
        }
      }
    }
    const basal = sorrel || pink || burnet || fox
    const rosette = fox ? 11 : sorrel ? 7 : 4
    if (basal)
      for (let j = 0; j < rosette; j++)
        foliage(path(.024 + j * .009), a + turn * j, vary(.67), .047 + .74 * j / rosette)
    const nodes = sorrel ? 0 : pink ? 3 : burnet ? 4 : loose || tassels ? 14 : 8
    for (let j = 0; j < nodes; j++) {
      const t = (j + .32 * sin(a + j * turn)) / nodes, base = path(.094 + t * (fox || figwort ? .54 : .69))
      const leaves = loose ? 3 : figwort ? 2 : 1
      for (let k = 0; k < leaves; k++) {
        const angle = a + (figwort ? PI / 2 : turn) * j + k * 2 * PI / leaves + .28 * sin(j)
        const scale = (basal ? .76 : 1) * (1 - (tassels ? .18 : .56) * t) * vary(.71)
        foliage(base, angle, scale, .08 + .29 * t)
      }
    }

    const top = path(1)
    if (fox || figwort || sorrel || loose) {
      bead(top, up, .29 * s.size, .45 * s.size, dry ? stalk : leaf, 7, 4)
      if (fox) bells(path, a)
      else tiers(path, a)
    } else if (burnet || bistort) head(top, a, i ? .9 * vary(.72) : 1)
    else {
      for (let j = 0; j < 3; j++) tassel(top, a + j * turn, 1 - .14 * j)
    }
    if (tassels || burnet) {
      const branches = tassels ? Math.round(s.count * abundance) : salad ? 1 : 2
      for (let k = 0; k < branches; k++) {
        const angle = a + k * turn, side = radial(angle)
        const base = path(.23 + .55 * k / branches)
        const reach = p.spread * (tassels ? .46 : .29) * vary()
        const end = move(base, side, reach, (top.y - base.y) * (.54 + .38 * rng()))
        const elbow = base.clone().lerp(end, .46).addScaledVector(side, reach * .22)
        stem(base, elbow, .71 * width, .48 * width)
        stem(elbow, end, .48 * width, .32 * width)
        foliage(elbow, angle + 1.1, tassels ? .97 : .49, .16)
        if (tassels) {
          foliage(elbow, angle - 1.1, .82, .24)
          foliage(base.clone().lerp(elbow, .4), angle - .32, 1, .11)
          foliage(end, angle + PI, .77, .26)
          tassel(end, angle, .74 * vary())
          tassel(end, angle + 1.31, .47 * vary())
        } else head(end, angle, .85)
      }
    }
  }
  return { count, bloomFocus }
}
