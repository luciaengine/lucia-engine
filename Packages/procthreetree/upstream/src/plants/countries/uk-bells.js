import { Color, Vector3 } from 'three'
import { flower, plant } from './recipe.js'
import { frame, surfaces } from '../surfaces.js'
import { fieldLeaves } from '../field-flowers.js'

// prettier-ignore
export const plants = [
  plant(1538, 'Early Crocus', 'Crocus tommasinianus', 'Woodland floor',
    'woodland grassland garden', 'perennial winter spring lilac corm',
    'Look for six silvery lilac tepals opening around orange styles above narrow, white-striped leaves.',
    flower(.098,.85,'#43723a','#ba83eb','goblet',6,.245,'#ff8514',6,.67,.015,.618)),
  plant(1540, 'Russian Comfrey (Bocking 14)', 'Symphytum × uplandicum', 'Heath and meadow',
    'farm garden field margin damp', 'herb perennial summer purple blue pink',
    'Trace the pointed, rippled leaves up stout stems to curling sprays of pendant purple-blue tubes.',
    flower(.977,.451,'#538138','#a269db','comfrey',5,.024,'#e6bee7',5,.351,.071,.88)),
  plant(1545, 'Wood Forget-Me-Not', 'Myosotis sylvatica', 'Woodland floor',
    'woodland shade hedge garden', 'biennial spring summer sky blue yellow',
    'Compare the pink buds at each curling tip with the five sky-blue lobes and yellow eye of each open flower.',
    flower(.224,.586,'#507841','#84b4ff','forget',5,.024,'#ffca19',8,.196,.038,.794)),
  plant(1555, "Snake's-Head Fritillary", 'Fritillaria meleagris', 'Heath and meadow',
    'meadow floodplain damp grassland', 'perennial spring purple chequered bulb',
    'Follow the narrow grey-green leaves to the hooked stem and nodding bell with pale checks on purple tepals.',
    flower(.288,.532,'#6b8a70','#8a3864','fritillary',6,.156,'#efca66',5,.301,.01,.936)),
  plant(1564, 'Harebell', 'Campanula rotundifolia', 'Heath and meadow',
    'grassland heath dry rocky', 'perennial summer blue bells',
    'Compare the rounded basal leaves with fine stem leaves and loosely branched, five-lobed blue bells.',
    flower(.312,.456,'#628342','#978efa','harebell',5,.068,'#ede6ff',6,.19,.008,.924)),
].map((record) => ({ ...record, draw }))

const { PI, sin, cos } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = (a) => new Vector3(cos(a), 0, sin(a))
const offset = (p, d, length) => p.clone().addScaledVector(d, length)

function draw(p, s, batch, rng) {
  const brush = surfaces(batch, p)
  const { blade, tube, bead } = brush
  const crocus = s.form === 'goblet', fritillary = s.form === 'fritillary'
  const harebell = s.form === 'harebell', comfrey = s.form === 'comfrey'
  const forget = s.form === 'forget'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds'
  const stature = dry && crocus ? .14 : dry && fritillary ? .9 : s.stature
  const fade = dry ? .91 : stage === 'faded' ? .53 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b99b59'), fade)
  const tips = new Color(p.tips).lerp(new Color('#eac9a9'), fade)
  const core = new Color(s.core)
  const scale = p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1
  const count = p.density ? Math.max(1, Math.round(s.stems * p.density * scale)) : 0
  const phase = rng() * 2 * PI
  // Keep stems about one texel wide on small cards so the bells stay attached.
  const stroke = p.detail === 'closeup' || p.phenology
    ? 0 : 1.14 * Math.max(1, 2 * s.spread) / p.resolution
  const width = crocus ? .015 : comfrey ? .008 : harebell ? .0033 : .0046
  const stemRadius = (j) => Math.max(stroke, width * (1 - j / 15))
  const stalk = crocus && !dry ? leaf.clone().lerp(new Color('#fff7ea'), .75) : leaf
  let bloomFocus, best = -Infinity

  // The narrow calyx persists after the corolla falls. Bocking 14 is sterile.
  function calyx(base, axis, r) {
    const around = frame(axis)
    bead(base, axis, .15 * r, .132 * r, leaf, 6, 3)
    for (let j = 0; j < s.count; j++) {
      const side = around(j * 2 * PI / s.count)
      blade(base, side, axis, (harebell ? .24 : .43) * r, (harebell ? .046 : .13) * r,
        (harebell ? .44 : .21) * r, .079 * r, leaf, { rows: 4, cols: 2 })
    }
  }

  function bell(base, axis, r, colour) {
    const around = frame(axis)
    const radius = comfrey ? .26 : .476
    const shoulder = offset(base, axis, r * .26)
    const end = offset(base, axis, r * .74)
    tube(base, shoulder, .128 * r, .75 * radius * r, colour, 15)
    tube(shoulder, end, .75 * radius * r, radius * r, colour, 15)
    if (harebell) tube(base, offset(base, axis, .94 * r), .036 * r, .024 * r, core)
    for (let j = 0; j < s.count; j++) {
      const side = around(j * 2 * PI / s.count)
      const rim = offset(end, axis, -.145 * r).addScaledVector(side, radius * r * .86)
      blade(rim, side, axis, r * (comfrey ? .29 : .425), radius * r * .76, (comfrey ? .074 : .269) * r,
        -.018 * r, colour, { panel: 1, tipColour: comfrey ? core : null, shape: .72, fold: -.39, rows: 6 })
    }
  }

  function bloom(base, axis, r, closed = false) {
    const colour = tips.clone().multiplyScalar(1 + (rng() - .5) * p.variation)
    const opening = crocus ? .66 + rng() * .46 : 0
    const centre = offset(base, axis, r * (dry ? .18 : .47))
    const score = centre.y + centre.z * .7
    if (!closed && score > best) {
      best = score
      const point = forget ? base : centre
      const view = axis.y > 0 ? offset(axis, ray(phase), .64) : new Vector3(.46, .08, 1)
      const radius = r * (comfrey ? 2 : 1.23)
      bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view.normalize()]
    }
    if (comfrey || harebell || (forget && (buds || closed || dry))) calyx(base, axis, r)
    if (dry) {
      if (crocus || fritillary)
        bead(offset(base, axis, .28 * r), axis, .158 * r, .3 * r, leaf, 12, 6, 'ribbed')
      if (harebell) bead(centre, axis, .078 * r, .126 * r, leaf, 7, 4)
      if (forget) {
        const around = frame(axis)
        for (let j = 0; j < 4; j++)
          bead(offset(centre, around(j * PI / 2), .096 * r), axis, .072 * r, .134 * r, new Color('#49372b'), 5, 3)
      }
      return
    }
    if (buds || closed) {
      if (forget || closed) colour.lerp(new Color('#eb90b5'), .71)
      if (forget || comfrey) {
        const length = comfrey ? .33 : .207
        bead(offset(base, axis, length * r), axis, .185 * r, length * r, colour, 8, 5)
        return
      }
      const around = frame(axis)
      const width = crocus ? .113 : .197
      for (let j = 0; j < s.count; j++)
        blade(base, around(j * 2 * PI / s.count), axis, r * (.87 + .039 * (j % 2)),
          r * width, .018 * r, r * width, leaf.clone().lerp(colour, .37),
          { panel: 1, tipColour: colour, shape: .79, fold: -.38, rows: 9 })
      return
    }
    if (comfrey || harebell) return bell(base, axis, r, colour)
    const around = frame(axis)
    for (let j = 0; j < s.count; j++) {
      const side = around(j * 2 * PI / s.count)
      if (crocus) {
        blade(base, axis, side, opening * r, .367 * r, (j % 2 ? 1.02 : .86) * r, -.16 * r,
          new Color('#e8c7fa'), { panel: 1, tipColour: colour, shape: .86, flare: .24, fold: .48, rows: 12 })
        if (j % 2) {
          const tip = offset(centre, side, r * .19)
          tube(base, tip, r * .026, r * .022, core)
          bead(tip, axis, r * .047, r * .22, new Color('#ffbe17'))
          tube(centre, offset(centre, axis, .49 * r).addScaledVector(side, .081 * r), .018 * r, .044 * r, core)
        }
      } else if (fritillary) {
        tepal(blade, base, axis, side, r * (j % 2 ? 1 : .95), colour)
        const tip = offset(centre, side, r * .14)
        tube(base, tip, .012 * r, .009 * r, core, 4)
        bead(tip, axis, r * .033, r * .14, core)
      } else {
        blade(base, axis, side, r, .393 * r, .15 * r, .044 * r, colour,
          { panel: 1, shape: .48, flare: 1.22, rows: 8 })
        blade(base, axis, side, .422 * r, .095 * r, .16 * r, .053 * r, new Color('#fffbe9'),
          { panel: 1, rows: 4, cols: 2 })
      }
    }
    if (crocus) tube(base, centre, .035 * r, .033 * r, core)
    if (forget) {
      bead(offset(base, axis, r * .12), axis, .28 * r, .098 * r, core)
      bead(offset(base, axis, r * .19), axis, .093 * r, .054 * r, new Color('#775122'))
    }
  }

  function leaves(stem, i, angle) {
    if (forget) return fieldLeaves(brush, stem, { s, leaf, rng, form: s.form }, i)
    for (let j = 0; j < (comfrey ? 10 : 6); j++) {
      const side = ray(angle + j * turn)
      const t = crocus ? .018 : comfrey ? Math.max(.02, (j - 2) * .13) : .08 + j * .14
      const length = s.bladeLength * (.76 + .24 * rng()) * (1 - t * .58)
      const tint = leaf.clone().multiplyScalar(.79 + .47 * rng())
      if (crocus) {
        const reach = length * (.18 + .49 * rng())
        blade(stem(t), up, side, reach, s.bladeWidth, length, .07, tint, { shape: .23 })
        const stripe = new Color(dry ? '#cbbb93' : '#ddedc6')
        blade(stem(t), up, side, reach, .0022, length, .071, stripe, { rows: 8, cols: 2 })
      } else {
        if (harebell && j < 2) blade(stem(.016), up, side, .086, .035, .023, .018, tint, { shape: .45, teeth: 6 })
        blade(stem(t), up, side, length, s.bladeWidth * (1 - t * .67),
          length * (comfrey ? .17 : .71), length * .27, tint,
          { shape: comfrey ? .69 : .46, flare: -.36, ripple: comfrey ? .16 : .035, phase: angle + j })
      }
    }
  }

  for (let i = 0; i < count; i++) {
    const angle = phase + i * turn + rng() * .24
    const dir = ray(angle)
    const spread = p.spread * Math.sqrt((i + .24) / count)
    const height = stature * (.78 + .22 * rng()) * (buds ? .81 : 1)
    const bend = ray(angle + PI / 2)
    const stem = (t) => {
      const point = dir.clone().multiplyScalar(spread * (crocus ? .31 + (dry ? .04 : .25) * t : .15 + .41 * t))
      point.addScaledVector(bend, .12 * p.variation * spread * sin(t * PI))
      if (p.variant === 'windswept') point.x = point.x * (1 - .27 * t) + .19 * p.spread * t * t
      point.y = height * t
      point.x += p.lean * point.y
      return point
    }
    for (let j = 0; j < 7; j++)
      tube(stem(j / 7), stem((j + 1) / 7), stemRadius(j), stemRadius(j + 1), stalk)
    leaves(stem, i, angle)

    if (crocus) bloom(stem(1), offset(up, dir, .31 * rng()).normalize(), s.size)
    // Fruiting fritillaries straighten to hold the capsule upright.
    else if (dry && fritillary) bloom(stem(1), up, s.size * (.89 + .11 * rng()))
    else if (fritillary || harebell) {
      for (let k = 0; k < (harebell ? 2 + i % 2 : 1); k++) {
        const root = stem(1 - k * .134), side = ray(angle + k * turn)
        let last = root
        for (let j = 1; j <= 7; j++) {
          const t = j / 7
          const next = offset(root, side, .095 * t).addScaledVector(up, .21 * t * (1 - t) + (k ? .083 * t : 0))
          tube(last, next, stemRadius(7), stemRadius(7), leaf, 5)
          last = next
        }
        const axis = offset(side, up, harebell ? -.84 - rng() : -5).normalize()
        bloom(last, axis, s.size * (.89 + .11 * rng()))
      }
    } else {
      // Both borage relatives carry a sequence of flowers along a curling cyme.
      for (let k = 0; k < 2; k++) {
        const root = stem(1 - k * .126), side = ray(angle + k * turn)
        let last = root
        if (comfrey) blade(root, up, side, .085, .019, .028, .034, leaf, { ripple: .14 })
        const flowers = comfrey ? 9 : 8
        for (let j = 0; j < flowers; j++) {
          const t = (j + 1) / flowers
          const reach = (comfrey ? .082 : .11) * sin(1.91 * t)
          const joint = offset(root, side, reach).addScaledVector(up, .33 * t - .24 * t * t)
          tube(last, joint, stemRadius(7), stemRadius(7), leaf, 5)
          last = joint
          const axis = comfrey ? side.clone().cross(up).multiplyScalar(j % 2 ? 1 : -1) : ray(angle + j * turn)
          axis.addScaledVector(up, comfrey ? -1.79 : .59 + rng()).normalize()
          const base = offset(joint, axis, s.size * (comfrey ? .7 : dry ? 1.65 : 1.12))
          tube(joint, base, .0019, .0014, leaf, 4)
          bloom(base, axis, s.size * (1 - .24 * t), j >= flowers - 2)
        }
        bead(last, up, stemRadius(7), stemRadius(7), leaf, 5, 3)
      }
    }
  }
  return { count, bloomFocus }
}

// Follow the convex tepal with staggered pale checks so its markings survive projection.
function tepal(blade, base, axis, side, r, colour) {
  const across = axis.clone().cross(side)
  const pink = colour.clone().lerp(new Color('#ffd4ed'), .44)
  const half = (t) => .263 * (.022 + sin(PI * t) ** .43)
  blade(base, side, axis, r, .263 * r, .367 * r, .147 * r, colour,
    { panel: 1, shape: .43, fold: -.31, rows: 16, cols: 8, tipColour: colour.clone().multiplyScalar(1.6) })
  for (let j = 1; j < 15; j++) {
    const t = j / 16
    for (let i = -3 + j % 2; i <= 3; i += 2) {
      const x = i * .26
      const point = (u) => offset(base, axis, r * u).addScaledVector(across, x * half(u) * r)
        .addScaledVector(side, r * (.367 * u + .588 * u * (1 - u) - .31 * half(u) * x * x + .003))
      const start = point(t)
      const forward = point(t + 1 / 16).sub(start)
      const normal = offset(side, across, .62 * x).normalize()
      const tint = pink.clone().multiplyScalar(.73 + .37 * t + .21 * cos(3 * i + j))
      blade(start, normal, forward, 1, .136 * half(t) * r, 0, 0, tint,
        { panel: 1, shape: .28, rows: 3, cols: 2, fold: -.054 })
    }
  }
}
