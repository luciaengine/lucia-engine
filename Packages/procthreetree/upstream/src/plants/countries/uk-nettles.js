import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1610, 'Hedge Woundwort', 'Stachys sylvatica', 'Wildlife farm',
    'woodland hedge shady grassland', 'flower perennial purple white cordate toothed spike',
    'Compare the broad heart-shaped leaves on long stalks with the tiny bracts beneath the white-marked purple flowers.',
    flower(.86,.325,'#547e30','#93285f','lip',6,.023,'#692744',4,.116,.044,.975)),
  plant(1612, 'Marsh Woundwort', 'Stachys palustris', 'Wildlife farm',
    'wetland marsh ditch riverbank', 'flower perennial pink purple lanceolate spike',
    'Look for narrow, almost stalkless leaf pairs and the gaps between the lowest whorls of reddish purple flowers.',
    flower(.94,.285,'#658e40','#cf519c','lip',8,.022,'#943969',5,.123,.018,.975)),
  plant(1613, 'Motherwort', 'Leonurus cardiaca', 'Wildlife farm',
    'roadside hedge disturbed ground', 'herb perennial pink lilac palmate lobed whorls',
    'Follow the deeply divided leaves up the purple-tinged stem to prickly rings of small pink flowers.',
    flower(.89,.39,'#487749','#efb4d9','lip',14,.016,'#a34062',4,.115,.027,.96)),
  plant(1628, 'Gipsywort', 'Lycopus europaeus', 'Wildlife farm',
    'wetland pond edge marsh stream bank', 'flower perennial white toothed lobed whorls',
    'Look for tiny white flowers packed tightly around the leaf joints above coarsely toothed, deeply cut lower leaves.',
    flower(.67,.385,'#5b9137','#fffcf5','lip',16,.009,'#af2852',4,.139,.036,.95)),
  plant(1640, 'Yellow Archangel (Native Form)', 'Lamium galeobdolon', 'Wildlife farm',
    'woodland hedge shade damp ground', 'flower perennial yellow creeping toothed hooded',
    'Look above the paired green leaves for a vaulted yellow hood and orange streaks on the three-lobed lower lip.',
    flower(.39,.62,'#538228','#ffdc24','lip',8,.065,'#df6313',5,.169,.058,.895)),
  plant(1655, 'Black Horehound', 'Ballota nigra', 'Wildlife farm',
    'hedge roadside waste ground', 'herb perennial pink purple wrinkled whorls',
    'Compare the wrinkled dark leaves with the crowded pink flowers and pointed calyx teeth at the branching nodes.',
    flower(.94,.388,'#496c37','#d58bc1','lip',16,.017,'#87355c',3,.091,.039,.95)),
  plant(1679, 'Spotted Dead-Nettle', 'Lamium maculatum', 'Wildlife farm',
    'woodland edge hedge damp shade garden', 'flower perennial creeping pink purple spotted hooded',
    'Trace the creeping stems to the silvery leaf centres and look for purple spots on the pale lower lips beneath pink hoods.',
    flower(.33,.81,'#467435','#ce56ac','lip',6,.089,'#8e237b',6,.186,.079,.86)),
].map((entry) => ({ ...entry, draw }))

const { PI, sin, cos } = Math
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = PI * (3 - Math.sqrt(5))
const shift = (base, dir, reach, rise) =>
  base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const hedge = p.species === 'Hedge Woundwort', marsh = p.species === 'Marsh Woundwort'
  const mother = p.species === 'Motherwort', gipsy = p.species === 'Gipsywort'
  const black = p.species === 'Black Horehound', spotted = p.species === 'Spotted Dead-Nettle'
  const spike = hedge || marsh, creeping = spotted || p.species === 'Yellow Archangel (Native Form)'
  const clustered = mother || black || gipsy
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .94 : stage === 'faded' ? .42 : 0
  const straw = new Color('#b39254')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const tips = new Color(p.tips).lerp(new Color('#e4c5af'), fade)
  const mark = new Color(s.core).lerp(straw, fade)
  const pale = new Color('#fff5ee').lerp(straw, fade)
  const stalk = leaf.clone().lerp(new Color(mother || hedge ? '#83394b' : '#a4b85b'), dry ? 0 : .37)
  const calyx = stalk.clone().lerp(mark, black || spike || spotted ? .57 : .14)
  const silver = leaf.clone().lerp(new Color('#ccd7bf'), .71 * (1 - fade))
  const pollen = new Color(spotted ? '#ffa92b' : '#f7d480')
  const vary = (range = .6) => 1 + (rng() - .5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Keep the square stem continuous at one texel on the distant cards.
  const line = batch.geometry ? 0 : 2.9 * s.spread / p.resolution

  // Map the custom sheets to the inset leaf and petal panels used by surfaces().
  function sheet(pos, colour, i, j, cols, rows, petal = false) {
    batch.vertex(pos.multiplyScalar(p.height), up, (petal ? .764 : .514) + .222 * i / cols,
      .514 + .222 * j / rows, colour)
    const k = batch.count - 1
    if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
  }

  function foliage(node, angle, scale, t) {
    const dir = radial(angle), across = dir.clone().cross(up)
    const length = s.bladeLength * scale, width = s.bladeWidth * scale
    const petiole = length * (marsh || gipsy ? .06 : mother ? .65 : black ? .27 : .41) * (1 - .62 * t)
    const base = shift(node, dir, petiole, petiole * (.19 + .36 * t))
    const slope = .68 * t - .42 + .66 * (rng() - .5) - (dry ? .57 : 0)
    const rise = Math.max(-.89 * base.y, length * slope)
    const colour = leaf.clone().multiplyScalar((.72 + .45 * t) * vary(.74))
    tube(node, base, Math.max(.0018, line * .75), Math.max(.001, line * .54), stalk, 4)
    if (mother) {
      const lobes = t < .46 ? 2 : t < .93 ? 1 : 0
      for (let j = -lobes; j <= lobes; j++) {
        const f = 1 - .2 * Math.abs(j)
        blade(base, up, radial(angle + j * .47), length * f, width * f, rise * f, length * .15,
          colour, { rows: 12, cols: 4, shape: .68, flare: -.18, serration: .3, torsion: .24 * j })
      }
      return
    }
    const narrow = marsh || gipsy
    const twist = (rng() - .5) * 1.38
    const rows = gipsy ? 16 : marsh ? 26 : 20
    const teeth = gipsy ? .64 - .36 * t : marsh || black ? .11 : .18
    for (let j = 0; j <= rows; j++) {
      const v = j / rows
      const edge = 1 - teeth * (j % 2)
      const half = width * (.018 + sin(PI * v) ** (narrow ? .71 : .48) *
        (1 + (narrow ? .27 : 1.17) * (.5 - v))) * edge
      for (let i = 0; i <= 6; i++) {
        const x = i / 3 - 1
        const back = narrow || !j ? 0 : .23 * x * x * (1 - v) ** 4
        const curl = (.23 * x + twist * v + (black ? .17 : .07) * sin(34 * v + 4 * x)) * x
        const pos = shift(base, dir, length * (v - back),
          rise * v + length * .19 * sin(PI * v) + half * curl).addScaledVector(across, half * x)
        const shade = colour.clone().multiplyScalar(.75 + .32 * v + (i === 3 ? .17 : .05 * cos(j * 3)))
        if (spotted && v > .09 && v < .88 && Math.abs(x) < .31 + .12 * sin(27 * v))
          shade.lerp(silver, .84)
        sheet(pos, shade, i, j, 6, rows)
      }
    }
  }

  function flowerLip(mouth, angle, r, pattern) {
    const dir = radial(angle), across = dir.clone().cross(up)
    const hood = creeping ? .48 : gipsy ? .13 : .26
    blade(mouth, up, dir, .54 * r, .27 * r, hood * r * .41, hood * r * .83, tips,
      { panel: 1, rows: clustered ? 6 : 8, cols: clustered ? 4 : 6,
        shape: .37, fold: -.86, flare: .49, ripple: .05 })
    for (const sign of [-1, 1]) {
      blade(mouth, up, radial(angle + sign * .83), .34 * r, .119 * r, -.08 * r, .02 * r,
        tips, { panel: 1, rows: 3, cols: 2, shape: .43 })
      for (let k = 0; k < (gipsy ? 1 : 2); k++) {
        const anther = shift(mouth, dir, (gipsy ? .62 : .43 - .13 * k) * r, hood * r * .61)
          .addScaledVector(across, sign * (.058 + .056 * k) * r)
        tube(mouth, anther, .021 * r, .012 * r, pale, 3)
        bead(anther, dir, .037 * r, .056 * r, pollen, clustered ? 3 : 4, 2)
      }
    }
    // A flared landing lip, notched at the end in Ballota and L. maculatum.
    const rows = clustered ? 5 : 8, cols = clustered ? 4 : 8
    for (let j = 0; j <= rows; j++) {
      const v = j / rows
      for (let i = 0; i <= cols; i++) {
        const x = 2 * i / cols - 1
        const notch = (spotted || black) && x === 0 ? .14 * v ** 5 : 0
        const pos = shift(mouth, dir, r * (.59 * v - notch),
          r * (gipsy ? -.29 * v : -.53 * v + .11 * v ** 3 + .04 * x * x))
          .addScaledVector(across, x * r * (.12 + .21 * v) * (.52 + .57 * sin(PI * v) ** .38))
        const streak = creeping && !spotted && i % 2 && v < .77
        const dot = gipsy ? x === 0 && j === 3 :
          v > .09 && v < .81 && sin(13 * i + j * 3 + pattern) * cos(i * 4 + j) > .35
        const shade = spotted ? pale : tips
        const ink = spike ? pale : mark
        const pigment = streak || dot ? 1 : spotted && j < 6 ? .26 : 0
        sheet(pos, shade.clone().lerp(ink, pigment), i, j, cols, rows, true)
      }
    }
  }

  let bloomFocus, best = -Infinity
  function whorl(node, angle, scale, level) {
    const size = Math.max(s.size, 1.48 * line) * scale
    const number = Math.round(s.count * (1 - .36 * level ** 3))
    for (let j = 0; j < number; j++) {
      const a = angle + PI / 2 + 2 * PI * (j + .36 * rng()) / number
      const dir = radial(a), r = size * vary()
      const reach = black || gipsy ? .83 : mother ? .59 : .36
      const base = shift(node, dir, r * reach, r * ((clustered ? .59 : .2) + .37 * (j % 2)))
      const axis = dir.clone().addScaledVector(up, .38 + .69 * rng() + .61 * level).normalize()
      const throat = base.clone().addScaledVector(axis, .43 * r)
      const closed = rng() < (clustered ? .36 : .09) + .43 * level ** 3 || buds || level === 1
      tube(node, base, .105 * r, .13 * r, stalk, 4)
      // A fluted cup with five sharp teeth remains after the corolla falls.
      const ring = frame(axis)
      for (let row = 0; row <= 2; row++)
        for (let k = 0; k <= 10; k++) {
          const tooth = row === 2 && k % 2
          const length = tooth ? (mother ? .34 : .17) : row === 2 ? .018 : 0
          const width = row ? .15 + .016 * (k % 2) + length * .46 : .09
          const pos = (row ? throat : base).clone().addScaledVector(axis, length * r)
            .addScaledVector(ring(PI * k / 5), width * r)
          sheet(pos, calyx.clone().multiplyScalar(.74 + .22 * row), k, row, 10, 2)
        }
      if (dry || closed) {
        bead(throat, axis, .135 * r, (dry ? .09 : .28) * r, dry ? mark : calyx.clone().lerp(tips, .36), 5, 3)
      } else {
        const mouth = throat.clone().addScaledVector(axis, .38 * r)
        tube(throat, mouth, .127 * r, .172 * r, tips, 6)
        flowerLip(mouth, a, r, j)
      }
      const score = node.y - .23 * level ** 3 - (closed && !buds && !dry ? 1 : 0)
      if (score > best) {
        best = score
        const centre = node.clone().addScaledVector(up, (clustered ? 1.13 : .7) * size).multiplyScalar(p.height)
        const view = radial(angle + PI / 2).addScaledVector(up, clustered ? .47 : .18).normalize()
        bloomFocus = [...centre, size * 1.94 * p.height, ...view]
      }
    }
  }

  const phase = 2 * PI * rng()
  const drift = p.variant === 'windswept' ? .22 * p.spread : 0
  function shoot(start, angle, reach, height, side) {
    const dir = radial(angle), across = dir.clone().cross(up)
    const bend = (rng() - .5) * height * .16 * p.variation
    const pairs = side ? 5 : creeping ? 7 : spike ? (marsh ? 8 : 6) : 11
    const tiers = side || creeping ? 3 : marsh ? 8 : mother ? 7 : 6
    const nodes = spike ? pairs + tiers : pairs
    const scale = side ? .74 : 1
    let last = start
    const girth = t => Math.max(line, (creeping ? .007 : .0045) * scale * (1 - t * .54))
    for (let j = 1; j <= nodes; j++) {
      const level = (j - nodes + tiers - 1) / (tiers - 1)
      // Stachys carries a separate spike with progressively shorter internodes.
      const index = j === nodes ? j : j + (rng() - .5) * (side ? .31 : .61) * p.variation
      let t = 1 - (1 - index / nodes) ** 1.35
      if (spike) t = j <= pairs ? .72 * index / pairs : 1 - .214 * ((nodes - index) / (tiers - 1)) ** 1.52
      const travel = reach * (t + (creeping ? .31 : .106) * sin(PI * t))
      const node = shift(start, dir, travel, height * (creeping ? t ** 1.52 : t))
        .addScaledVector(across, bend * sin(PI * t))
      node.x += p.lean * height * t + drift * t * t * scale
      tube(last, node, girth((j - 1) / nodes), girth(j / nodes), stalk, 4)
      const a = angle + j * PI / 2 + .29 * (rng() - .5)
      const size = scale * (1 - (spike ? 1.52 : .59) * t ** 4) * vary(.45)
      for (const sign of [0, PI]) {
        if (spike && level >= 0)
          blade(node, up, radial(a + sign), .017 * scale, .004, .009, .003, leaf,
            { rows: 4, cols: 2 })
        else foliage(node, a + sign, Math.max(.19, size), t)
      }
      if (level >= 0) whorl(node, a, scale * (1 - .3 * level ** 3), level)
      if (!side && (j === 3 || (black && j === 4)) && (clustered || (hedge && rng() < .36)))
        shoot(node, a + (j === 3 ? 0 : PI), p.spread * .37, (height - node.y) * (.56 + .36 * rng()), true)
      last = node
    }
  }
  for (let i = 0; i < count; i++) {
    const angle = phase + turn * i + .35 * rng()
    const radius = p.spread * Math.sqrt((i + .13) / count)
    const start = radial(angle).multiplyScalar(radius * (creeping ? .32 : .16))
    if (creeping && i) {
      // Lamium runners root again where the flowering shoots turn upright.
      const joint = radial(angle + .18).multiplyScalar(.19 * radius)
      joint.y = .023
      tube(new Vector3(), joint, .007, .006, stalk, 4)
      tube(joint, start, .006, .007, stalk, 4)
      foliage(joint, angle + PI / 2, .66, .08)
      foliage(joint, angle - PI / 2, .66, .08)
    }
    const height = s.stature * (i ? .63 + .33 * rng() : 1)
    shoot(start, angle, radius * (creeping ? .25 : .32) * vary(.38), height, false)
  }
  return { count, bloomFocus }
}
