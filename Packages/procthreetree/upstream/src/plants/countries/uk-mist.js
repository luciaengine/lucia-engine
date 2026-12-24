import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1573, 'Sweet Violet', 'Viola odorata', 'Wildlife farm',
    'woodland hedge bank shade', 'flower perennial spring violet scented stolons',
    'Trace the runners between rosettes of rounded leaves and look for a dark spur behind each solitary violet flower.',
    flower(.128,.898,'#477735','#6526ae','sweet',5,.087,'#ffbf35',9,.337,.217,.886)),
  plant(1584, 'Borage', 'Borago officinalis', 'Wildlife farm',
    'garden field margin sunny', 'herb annual summer blue bristly star',
    'Compare the rough oval leaves and bristly stalks with the smooth blue stars and their projecting cones of dark anthers.',
    flower(.59,.47,'#557f43','#568dff','borage',5,.024,'#2c183d',4,.257,.074,.815)),
  plant(1586, 'Common Dog-Violet', 'Viola riviniana', 'Wildlife farm',
    'woodland hedge grassland shade', 'flower perennial spring violet spur',
    'Look for heart-shaped leaves on the flowering stems and a thick pale spur behind the violet petals.',
    flower(.153,.705,'#497836','#8c69e3','dog',5,.082,'#f5bd58',8,.264,.144,.896)),
  plant(1587, 'Germander Speedwell', 'Veronica chamaedrys', 'Wildlife farm',
    'grassland meadow hedge bank', 'flower perennial spring blue creeping opposite',
    'Follow the pairs of toothed leaves to lateral racemes of blue flowers with a small lower lobe and two projecting stamens.',
    flower(.23,.663,'#548439','#4770f5','speedwell',4,.026,'#fffbea',7,.143,.062,.596)),
  plant(1591, 'Chinese Forget-Me-Not', 'Cynoglossum amabile', 'Wildlife farm',
    'garden border sunny', 'flower summer blue hairy lanceolate',
    'Compare the narrow velvety leaves with curling sprays of sky-blue flowers ringed with small raised scales at the throat.',
    flower(.49,.418,'#698d65','#6caeff','hound',5,.012,'#adcbff',5,.215,.029,.843)),
  plant(1664, "Honeywort 'Purpurascens'", 'Cerinthe major', 'Wildlife farm',
    'sunny garden border', 'flower annual purple blue bracts tubular',
    'Follow the clasping blue-green leaves to overlapping blue bracts sheltering hanging tubes of deep purple.',
    flower(.565,.467,'#699d8c','#772b92','honey',5,.044,'#4d63a8',5,.188,.061,.892)),
  plant(1672, "Barrenwort 'Fröhnleiten'", 'Epimedium × perralchicum', 'Wildlife farm',
    'woodland garden shade groundcover', 'flower perennial evergreen spring yellow compound',
    'Compare the bronze edges of young pointed leaflets with the bright yellow four-part flowers on fine branching sprays.',
    flower(.352,.69,'#67863c','#ffeb2a','barren',4,.031,'#e59920',6,.205,.086,.896)),
  plant(1675, 'Fringe Cups', 'Tellima grandiflora', 'Wildlife farm',
    'woodland garden damp shade', 'flower perennial spring green white purple fringed',
    'Look above the lobed basal leaves for tall wands of green cups with five finely divided petals that blush purple with age.',
    flower(.594,.41,'#567d3f','#f3f6dd','fringe',5,.014,'#af588a',6,.176,.116,.979)),
  plant(1678, 'Siberian Bugloss', 'Brunnera macrophylla', 'Wildlife farm',
    'woodland moist garden shade', 'flower perennial spring blue cordate groundcover',
    'Compare the broad heart-shaped basal leaves with the much smaller stem leaves and airy sprays of white-eyed blue flowers.',
    flower(.408,.685,'#477734','#549fff','bugloss',5,.011,'#fffef6',6,.316,.205,.818)),
].map((entry) => ({ ...entry, draw }))

const { PI, cos, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const offset = (o, d, r) => o.clone().addScaledVector(d, r)
const at = (o, a, r, h) => offset(o, ray(a), r).addScaledVector(up, h)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const sweet = s.form === 'sweet', violet = sweet || s.form === 'dog'
  const borage = s.form === 'borage', honey = s.form === 'honey', bugloss = s.form === 'bugloss'
  const speedwell = s.form === 'speedwell', barren = s.form === 'barren', fringe = s.form === 'fringe'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young', dry = stage === 'dry'
  const fade = dry ? .91 : stage === 'faded' ? .49 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#afa058'), fade)
  const stalk = leaf.clone().lerp(new Color(barren || fringe ? '#a54738' : '#bccb80'), .32)
  const tips = new Color(p.tips).lerp(new Color('#eac6a3'), fade)
  const core = new Color(s.core).lerp(new Color('#925b35'), fade)
  const cream = new Color('#fffbed')
  const guideColour = new Color('#391457')
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (range = .6) => 1 + (rng() - .5) * range * p.variation
  // Both card-only and close-up LOD atlases use a rolling projection buffer.
  // Keep the pedicels one texel across there, at true scale in the mesh.
  const stroke = batch.geometry ? 0 : 1.12 * Math.max(1, 2 * s.spread) / p.resolution
  const stem = (a, b, r, tip = .8 * r) =>
    tube(a, b, Math.max(r, stroke), Math.max(tip, stroke), stalk, 5)
  let bloomFocus, best = -Infinity

  function arch(start, control, end, radius) {
    let prev = start
    for (let j = 1; j <= 6; j++) {
      const t = j / 6
      const next = start.clone().lerp(control, t).lerp(control.clone().lerp(end, t), t)
      stem(prev, next, radius, radius)
      if (borage && !stroke) {
        const around = frame(next.clone().sub(prev).normalize())
        for (let k = 0; k < 4; k++) {
          const base = prev.clone().lerp(next, k / 4)
          const tip = offset(base, around(j + turn * k), .005)
          tube(base, tip, .00038, .00005, cream, 3)
        }
      }
      prev = next
    }
  }

  // Radiating veins meet at the petiole. Tuck the two basal lobes back
  // around it, shortening the midrib for kidney-shaped violet leaves.
  function heart(base, a, scale, slope) {
    const length = s.bladeLength * scale, width = s.bladeWidth * scale
    const forward = ray(a), side = ray(a + PI / 2)
    const tint = leaf.clone().multiplyScalar(vary(.94))
    const tilt = .52 * (rng() - .5)
    const steps = 70
    for (let j = 0; j <= 6; j++) {
      const t = (j + .01) / 6.01
      for (let i = 0; i <= steps; i++) {
        const u = 2 * i / steps - 1
        const angle = 3.06 * u, lobe = cos(7 * PI * u)
        const vein = Math.max(0, lobe) ** 16
        const edge = fringe ? .92 + .08 * lobe : 1
        const tooth = i % 2 ? (barren ? .083 : bugloss ? .017 : .049) : 0
        const r = t * (edge - tooth) * (1 - .93 * u ** 12)
        const x = width * r * sin(angle)
        const z = length * r * cos(angle) * (1 - (sweet || fringe ? .67 : .87) * u * u)
        const lift = slope * z + tilt * x + length * t * (.49 - .63 * t + .042 * lobe)
        const pos = offset(base, forward, z).addScaledVector(side, x).addScaledVector(up, lift)
        const colour = tint.clone().multiplyScalar(.72 + .32 * t + .09 * lobe + .065 * cos(i * 3 + j))
        colour.lerp(stalk, vein * (.56 - .42 * t))
        if (barren) colour.lerp(stalk, .85 * t ** 5)
        batch.vertex(pos.multiplyScalar(p.height), up, .625 + .109 * t * sin(angle),
          .625 + .109 * t * cos(angle), colour)
        const k = batch.count - 1
        if (i && j) batch.quad(k - steps - 2, k - steps - 1, k, k - 1)
      }
    }
  }

  function foliage(node, a, scale, height) {
    if (violet || barren || fringe || bugloss) {
      const joint = at(node, a, scale * s.bladeLength * (sweet ? .55 : .71), height)
      arch(node, at(node, a, scale * .038, .8 * height), joint, .0045 * scale)
      for (const sign of barren ? [-1, 0, 1] : [0]) {
        const b = a + sign * 1.22
        const base = barren ? at(joint, b, sign ? .047 : .098, .032) : joint
        if (barren) stem(joint, base, .003)
        heart(base, b, scale * (sign ? .84 : 1), -.17 + .87 * rng())
      }
      return
    }
    const length = s.bladeLength * scale
    const width = s.bladeWidth * scale
    const tint = leaf.clone().multiplyScalar(vary())
    const shape = speedwell ? .59 : honey ? .38 : .75
    const flare = speedwell ? -1 : honey ? -.38 : -.24
    const rise = length * height
    const twist = .94 * (rng() - .5)
    const ripple = borage ? .135 : .041
    blade(node, up, ray(a), length, width, rise, length * .27, tint,
      { shape, flare, rows: 16, cols: 6, serration: speedwell ? .174 : 0,
        ripple, phase: a, torsion: twist })
    blade(node, up, ray(a), length, width * .029, rise, length * .276, stalk, { rows: 16, cols: 2 })
    if (honey && !stroke) {
      // Match the blade's folded surface at the inner columns for the pale flecks.
      for (let j = 2; j <= 12; j++) {
        const t = j / 16, x = j % 2 ? 1 / 3 : -1 / 3
        const half = width * (.022 + sin(PI * t) ** shape * (1 + flare * (t - .5)))
        const lift = .18 * x * x + ripple * (sin(12 * t + a + 6 * x) + .41 * sin(27 * t + 13 * x)) * t
        const spot = at(node, a, length * t, rise * t + 1.08 * length * t * (1 - t))
        spot.addScaledVector(ray(a - PI / 2), half * x * cos(twist * t * t))
        spot.y += half * (lift + x * sin(twist * t * t))
        bead(spot, up, .0018 * scale, .0011 * scale, cream, 5, 2)
      }
    }
  }

  // The lower violet lip bears nectar guides and continues backwards into a spur.
  function viola(base, axis, r, colour) {
    const down = up.clone().negate().projectOnPlane(axis).normalize()
    const heel = offset(base, down, .13 * r)
    const spur = offset(heel, axis, sweet ? -.56 * r : -.71 * r)
    const tint = sweet ? colour : new Color('#ece4ff')
    tube(heel, spur, .18 * r, .139 * r, tint, 9)
    bead(spur, axis, .145 * r, .14 * r, tint)
    for (const k of [0, -1, 1, -2, 2]) {
      const lower = !k, top = Math.abs(k) === 2
      const dir = down.clone().applyAxisAngle(axis, k * (top ? 1.282 : 1.31))
      const length = r * (lower ? 1.1 : top ? 1 : .94)
      const width = lower ? .51 : sweet ? .404 : .367
      blade(base, axis, dir, length, width * r, .19 * r, -.097 * r,
        top ? colour : colour.clone().lerp(cream, lower ? .43 : .14),
        { panel: 1, shape: sweet ? .55 : .72, flare: .96, rows: 12, cols: 8, fold: .09,
          tipColour: colour, ripple: .059, phase: k, notch: lower ? .069 : 0 })
      if (top) continue
      for (let m = -2; m <= 2; m++) {
        const guide = dir.clone().applyAxisAngle(axis, m * .19)
        const t = (lower ? .62 : .41) - .052 * Math.abs(m)
        blade(offset(base, axis, .027 * r), axis, guide, length * t, .013 * r,
          r * t * (.19 - .388 * (1 - t)), -.097 * r * t * t, guideColour,
          { panel: 1, rows: 5, cols: 2 })
      }
    }
    bead(offset(base, axis, .063 * r), axis, .108 * r, .12 * r, core)
  }

  function pendant(base, axis, r, colour) {
    const around = frame(axis)
    const mouth = offset(base, axis, .84 * r)
    const wall = fringe ? leaf.clone().lerp(cream, .34) : colour
    const width = (fringe ? .37 : .24) * r
    const waist = offset(base, axis, .48 * r)
    tube(base, waist, .16 * r, 1.13 * width, wall, 12)
    tube(waist, mouth, 1.13 * width, width, wall, 12)
    bead(waist, axis, width, .27 * r, fringe ? stalk : colour.clone().multiplyScalar(.45))
    for (let k = 0; k < 5; k++) {
      const side = around(2 * PI * k / 5)
      const rim = offset(mouth, side, width)
      if (fringe) {
        for (const sign of [-1, 1]) {
          const dir = around(2 * PI * k / 5 + sign * .31)
          const tip = offset(mouth, dir, .29 * r).addScaledVector(axis, .162 * r)
          tube(offset(mouth, dir, width), tip, .019 * r, .012 * r, cream, 3)
          bead(tip, axis, .032 * r, .046 * r, cream, 4, 2)
        }
        const fan = offset(rim, axis, .18 * r).addScaledVector(side, .13 * r)
        blade(rim, side, axis, .23 * r, .143 * r, .16 * r, -.02 * r, colour, { panel: 1, rows: 4 })
        for (let j = -2; j <= 2; j++) {
          const tooth = side.clone().applyAxisAngle(axis, j * .31)
          blade(fan, axis, tooth, (.41 - .058 * Math.abs(j)) * r, .045 * r, .17 * r, .068 * r,
            colour, { panel: 1, rows: 4, cols: 2 })
        }
      } else {
        blade(rim, side, axis, .17 * r, .145 * r, -.018 * r, .02 * r, colour,
          { panel: 1, tipColour: colour.clone().multiplyScalar(1.7), rows: 5 })
      }
    }
    if (fringe) for (const sign of [-1, 1])
      tube(waist, offset(mouth, axis, .45 * r).addScaledVector(around(0), sign * .151 * r),
        .031 * r, .018 * r, cream, 4)
  }

  function openFlower(base, axis, r, colour) {
    const down = up.clone().negate().projectOnPlane(axis).normalize()
    const throat = colour.clone().lerp(cream, borage ? .12 : speedwell ? .09 : .022)
    const shape = borage ? 1.16 : barren ? .64 : .45
    const height = barren ? .31 : borage ? -.16 : .115
    for (let k = 0; k < s.count; k++) {
      const dir = down.clone().applyAxisAngle(axis, 2 * PI * k / s.count)
      const small = speedwell && !k
      const width = borage ? .32 : speedwell && !small ? .55 : .398
      blade(base, axis, dir, small ? .76 * r : r, width * r, height * r, -.049 * r, throat,
        { panel: 1, shape, flare: borage ? -.45 : .91, tipColour: colour, rows: 8, cols: 4,
          ripple: .048, phase: k })
      if (borage || speedwell)
        blade(base, axis, dir, .364 * r, .117 * r, height * .34 * r, -.012 * r, cream,
          { panel: 1, rows: 4, cols: 2, tipColour: colour })
      if (borage || barren) {
        const tip = offset(base, axis, r * (borage ? .65 : .44)).addScaledVector(dir, .036 * r)
        const root = offset(base, dir, .176 * r)
        tube(root, tip, .096 * r, .038 * r, core, 5)
        if (barren) {
          bead(tip, dir, .047 * r, .089 * r, core, 5, 3)
          const spur = offset(base, dir, .35 * r).addScaledVector(axis, -.29 * r)
          tube(root, spur, .143 * r, .049 * r, colour)
        }
      } else if (speedwell) {
        blade(offset(base, axis, .012 * r), axis, dir, (small ? .52 : .78) * r, .022 * r,
          .068 * r, -.029 * r, new Color('#333aaf'), { panel: 1, rows: 5, cols: 2 })
        if (k % 2) {
          const tip = offset(base, dir, .44 * r).addScaledVector(axis, .55 * r)
          tube(base, tip, .028 * r, .022 * r, cream, 4)
          bead(tip, dir, .059 * r, .093 * r, new Color('#684785'), 6, 3)
        }
      } else {
        const scale = offset(base, dir, .179 * r).addScaledVector(axis, .07 * r)
        bead(scale, axis, .113 * r, .096 * r, core, 5, 3)
      }
    }
    if (!borage && !barren)
      bead(base, axis, .132 * r, .127 * r, speedwell ? stalk : new Color('#333252'), 6, 3)
  }

  function bloom(base, axis, r, t = 0) {
    const closed = buds || t > .8
    const around = frame(axis)
    // Slightly enlarge subpixel flowers on small cards.
    if (stroke) r = Math.max(r, 2.05 * stroke)
    const colour = tips.clone().multiplyScalar(vary())
    if (fringe) colour.lerp(core, Math.max(0, .89 - 1.48 * t))
    const score = base.y + .46 * base.z + .14 * axis.z
    if (t <= .8 && score > best) {
      best = score
      const point = offset(base, axis, (honey || fringe ? .6 : .1) * r)
      const view = honey ? offset(around(0), axis, .32).normalize() : offset(axis, around(0), .28).normalize()
      bloomFocus = [...point.multiplyScalar(p.height), (violet ? 1.45 : 2.1) * r * p.height, ...view]
    }
    bead(offset(base, axis, -.137 * r), axis, r * .207, r * .141, leaf, 6, 3)
    if (borage || violet || dry) {
      const down = up.clone().negate().projectOnPlane(axis).normalize()
      for (let j = 0; j < 5; j++) {
        const dir = down.clone().applyAxisAngle(axis, (2 * j + 1) * PI / 5)
        const length = (borage ? .91 : .47) * r
        blade(offset(base, axis, -.086 * r), axis, dir, closed ? .24 * r : length, .107 * r,
          closed ? length : -.22 * r, -.085 * r, leaf, { rows: 5, cols: 2 })
      }
    }
    if (dry) {
      if (borage || bugloss || s.form === 'hound')
        for (let k = 0; k < 4; k++)
          bead(offset(base, axis, .19 * r).addScaledVector(around(k * PI / 2), .17 * r),
            axis, .122 * r, .21 * r, new Color('#72532e'), 5, 3)
      else bead(offset(base, axis, .23 * r), axis, .28 * r, (speedwell ? .16 : .42) * r, stalk, 7, 4, 'ribbed')
    } else if (closed) {
      const tint = leaf.clone().lerp(colour, buds ? .24 : .59)
      bead(offset(base, axis, .31 * r), axis, .257 * r, .42 * r, tint, 7, 4, 'cone')
    } else if (violet) viola(base, axis, r, colour)
    else if (fringe || honey) pendant(base, axis, r, colour)
    else openFlower(base, axis, r, colour)
  }

  // Alternate pedicels along the unfurling tip. Honeywort carries its
  // bells beneath overlapping bracts, borage on longer, hooked stalks.
  function cyme(root, a) {
    let last = root
    const flowers = honey ? 6 : borage ? 7 : 10
    for (let j = 0; j < flowers; j++) {
      const t = (j + 1) / flowers
      const reach = (honey ? .108 : borage ? .091 : .068) * sin(2.13 * t)
      const joint = at(root, a, reach, honey ? .137 * t - .19 * t * t : .319 * t - .222 * t * t)
      stem(last, joint, .0033 - .0016 * t)
      last = joint
      const dir = ray(a + (j % 2 ? 1 : -1) * (.63 + rng() * 1.45))
      const axis = offset(dir, up, honey ? -2.35 : borage ? -.38 - rng() : .37 + 1.4 * rng()).normalize()
      if (honey) {
        const tint = leaf.clone().lerp(core, .4 + .54 * t)
        const end = offset(ray(a), dir, .67).normalize()
        blade(joint, up, end, .062, .034, .064 - .117 * t, .021, tint,
          { shape: .49, fold: .38, flare: -.48, tipColour: core, torsion: j % 2 ? .6 : -.6 })
      }
      const length = honey ? .024 : borage ? .046 : .02
      const base = offset(joint, axis, length * vary())
      if (borage) arch(joint, offset(joint, dir, .031).addScaledVector(up, .038), base, .0022)
      else stem(joint, base, .0016)
      bloom(base, axis, s.size * (1.12 - .29 * t) * vary(.32), t)
    }
  }

  function raceme(root, a, rise) {
    const flowers = fringe ? 19 : barren ? 7 : 8
    let prev = root
    for (let j = 0; j < flowers; j++) {
      const t = j / (flowers - 1)
      const joint = at(root, a, (fringe ? .088 : .137) * t * (.56 + .44 * t), rise * t)
      if (j) stem(prev, joint, .0035 - .0018 * t)
      prev = joint
      const b = a + j * turn
      const reach = (fringe ? .021 : barren ? .09 : .069) * (1 - .55 * t) * vary()
      const axis = offset(ray(b), up, (barren ? -.86 : fringe ? .26 : .68) + .68 * (rng() - .5)).normalize()
      const base = at(joint, b, reach, reach * (barren ? -.26 : .57))
      if (barren) arch(joint, at(joint, b, reach * .92, .049), base, .00175)
      else stem(joint, base, .0017)
      bloom(base, axis, s.size * vary(.38) * (1 - .18 * t), t)
    }
  }

  const phase = rng() * 2 * PI
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + rng() * .31
    const spread = p.spread * Math.sqrt((i + .17) / count)
    const height = s.stature * (i ? .7 + .29 * rng() : 1) * (buds ? .79 : 1)
    const bend = (rng() - .5) * .24 * p.variation
    const point = (t) => {
      const sweep = speedwell ? .49 * (1 - (1 - t) ** 3) : .39 * t
      const pos = at(new Vector3(), a, spread * (.12 + sweep), height * (speedwell ? t ** 1.55 : t))
      pos.addScaledVector(ray(a + PI / 2), bend * sin(PI * t))
      pos.x += p.lean * pos.y
      if (p.variant === 'windswept') pos.x += (.21 * p.spread - .25 * pos.x) * t * t
      return pos
    }
    const girth = borage || honey ? .008 : violet ? .007 : .0049
    const radius = (j) => girth * (1 - .051 * j)
    for (let j = 0; j < (fringe ? 5 : 10); j++) {
      const node = point(j / 10)
      stem(node, point((j + 1) / 10), radius(j), radius(j + 1))
      const b = a + j * (speedwell ? PI / 2 : turn)
      if (violet || fringe || barren || bugloss) {
        if (j < 2) {
          const base = sweet && !j ? at(node, a, spread * .19, .014) : point(0)
          if (sweet && !j) arch(node, at(node, a, spread * .14, .035), base, .006)
          const rise = barren ? .26 + .24 * rng() : .17 + .24 * rng()
          foliage(base, b, vary(), rise * (fringe ? .61 : 1))
        } else if (((violet && !sweet) || bugloss) && (j === 3 || j === 6))
          foliage(node, b, .74 - .063 * j, .091)
      } else if (j > 0) {
        const scale = (1 - .046 * j) * vary(.47)
        foliage(node, b, scale, .036 + .48 * rng())
        if (speedwell) foliage(node, b + PI, scale, .26)
      }
    }
    if (violet) {
      const base = at(point(1), a, .081, -.028)
      const axis = offset(ray(a), up, .05 + .45 * rng()).normalize()
      arch(point(1), at(point(1), a, .044, .069), offset(base, axis, -.011), .005)
      bloom(base, axis, s.size * vary(.32))
    } else if (fringe) raceme(point(.5), a, .5 * height)
    else if (speedwell) {
      for (const sign of [-1, 1]) raceme(point(.9), a + sign * 1.37, height * .78)
    } else {
      for (const side of [0, -1, 1]) {
        const joint = point(side ? .7 + .1 * side : 1)
        const b = a + side * 1.49 * vary(.55)
        const root = side ? at(joint, b, p.spread * .28, (height - joint.y) * .78) : joint
        if (side) {
          arch(joint, at(joint, b, p.spread * .24, .051), root, .0032)
          if (!barren) foliage(root, b + turn, bugloss ? .24 : .39, bugloss ? .039 : .38)
        }
        if (barren) raceme(root, b, .072)
        else cyme(root, b)
      }
    }
  }
  return { count, bloomFocus }
}
