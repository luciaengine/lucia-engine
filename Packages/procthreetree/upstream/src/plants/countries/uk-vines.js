import { Color, Vector3 } from 'three'
import { random } from '../../random.js'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// Heights are trained specimens. The stems also travel laterally and around their support.
// prettier-ignore
export const plants = [
  plant(1570, 'Tufted Vetch', 'Vicia cracca', 'Wildlife farm',
    'meadow hedge verge grassland', 'climber perennial violet purple pinnate tendrils',
    'Follow the many pairs of narrow leaflets to a forked tendril. The violet pea flowers hang to one side of a dense raceme.',
    flower(1.72,.217,'#567f45','#9949e5','vetch',16,.0068,'#53218f',6,.055,.0023,.944)),
  plant(1593, 'Wild Honeysuckle', 'Lonicera periclymenum', 'Wildlife farm',
    'woodland edge hedge scrub', 'climber woody twining fragrant pink cream yellow berries',
    'Compare the opposite oval leaves with the terminal whorls of pink buds and long ivory tubes splitting into two lips.',
    flower(2.84,.226,'#487935','#fff3be','woodbine',10,.019,'#d45662',5,.034,.012,.962)),
  plant(1616, "Hardy Kiwi 'Issai'", 'Actinidia arguta', 'Wildlife farm',
    'orchard sunny sheltered garden', 'climber woody twining white toothed fruit',
    'Look below the toothed blades on red petioles for nodding white flowers with dark anthers, followed by smooth oval green fruits.',
    flower(3,.248,'#48812f','#fffdf0','kiwi',4,.0085,'#493530',5,.052,.0235,.979)),
  plant(1647, 'Caucasian Spinach', 'Hablitzia tamnoides', 'Wildlife farm',
    'woodland shade moist garden', 'climber perennial heart shaped green yellow panicles',
    'Compare the long points and smooth margins of the heart-shaped leaves with the fine branching sprays of tiny greenish flowers.',
    flower(3,.196,'#649637','#d6ed76','hablitzia',9,.0014,'#94ae39',5,.04,.018,.89)),
  plant(1649, "Hop 'Fuggle'", 'Humulus lupulus', 'Wildlife farm',
    'hedge riverside garden sunny', 'climber perennial twining lobed green yellow cones',
    'Look for paired, sharply toothed leaves on winding bines and the overlapping pale bracts of the hanging female cones.',
    flower(3,.185,'#547f2b','#d8e979','hop',6,.0115,'#9db637',4,.045,.021,.973)),
  plant(1689, "Old Man's Beard", 'Clematis vitalba', 'Wildlife farm',
    'chalk hedge scrub woodland edge', 'climber woody white pinnate plumes',
    'Trace opposite leaves divided into pointed leaflets to four greenish-white sepals around a tuft of stamens and later silky seed plumes.',
    flower(2.96,.26,'#49782d','#fbffdc','clematis',11,.0095,'#e3dba0',5,.049,.0076,.96)),
  plant(1695, 'White Bryony', 'Bryonia dioica', 'Wildlife farm',
    'hedge scrub chalk woodland edge', 'climber perennial tendrils white green lobed berries',
    'Look for tightly coiled tendrils opposite five-lobed leaves, with small green-veined stars and later red berries on female plants.',
    flower(2.74,.204,'#5a8c38','#f6ffd3','bryony',5,.0085,'#ddc53d',5,.035,.017,.968)),
  plant(1723, "Sweet Pea 'Cathy'", 'Lathyrus odoratus', 'Wildlife farm',
    'sunny garden border cultivated', 'climber annual fragrant tendrils cream white',
    'Compare the broad paired leaflets with the ruffled cream standards rising above the folded wings of each flower.',
    flower(1.91,.197,'#638d52','#fffde8','sweetPea',4,.019,'#f2d58b',6,.035,.009,.912)),
  plant(1731, 'Narrow-Leaved Everlasting-Pea', 'Lathyrus sylvestris', 'Wildlife farm',
    'bank hedge grassland woodland edge', 'climber perennial rose pink tendrils winged',
    'Compare the narrow paired leaflets and flat winged stems with the loose groups of rose-pink flowers on long stalks.',
    flower(1.49,.27,'#597e47','#f16b9b','everlasting',7,.009,'#a52b69',5,.057,.0052,.918)),
].map((record) => ({ ...record, draw }))

const { PI, sin, cos } = Math
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const silk = new Color('#f3eddb')
const pollen = new Color('#d7a341')
const turn = PI * (3 - Math.sqrt(5))
const offset = (base, dir, reach, rise = 0) =>
  base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)

function draw(p, s, batch, stemRand) {
  const { tube, blade, bead } = surfaces(batch, p)
  const vetch = s.form === 'vetch', sweet = s.form === 'sweetPea'
  const pea = sweet || s.form === 'everlasting', legume = pea || vetch
  const honey = s.form === 'woodbine', kiwi = s.form === 'kiwi', hop = s.form === 'hop'
  const spinach = s.form === 'hablitzia', clematis = s.form === 'clematis'
  const bryony = s.form === 'bryony'
  const opposite = hop || honey || clematis
  const woody = honey || kiwi || clematis
  const dormant = woody && p.season?.resting
  // Seasonal organs must not advance the random stream of the permanent stems.
  const rng = woody ? random(p.seed ^ 0x7519) : stemRand
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young', dry = stage === 'dry'
  const fade = dry ? .87 : stage === 'faded' ? .37 : stage === 'ripe' ? .18 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#ac854b'), fade)
  const tips = new Color(p.tips).lerp(new Color('#efd4a0'), fade)
  const core = new Color(s.core).lerp(new Color('#976333'), fade)
  const stalk = leaf.clone().lerp(new Color(kiwi ? '#bc4244' : '#c3db83'), kiwi ? .82 : .26)
  const bark = woody ? new Color('#755036') : stalk
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (amount = .56, sample = rng) => 1 + (sample() - .5) * amount * p.variation
  // Thicken the winding scaffold to one texel for projected cards, including close-up LODs.
  const line = batch.geometry ? 0 : 2.55 * s.spread / p.resolution
  const twig = stalk.clone().lerp(bark, woody ? .64 : 0)
  const branch = (base, end, width = .0007) =>
    tube(base, end, Math.max(width, line), Math.max(.72 * width, line), twig, 5)

  // Radiate a continuous sheet from the petiole. The back pair of lobes
  // folds behind the attachment, forming the sinus of a heart-shaped blade.
  function broadLeaf(base, dir, length, width, drop, colour) {
    const side = dir.clone().cross(up)
    const lobed = hop || bryony
    const steps = lobed ? 40 : 28
    const roll = 1.3 * (rng() - .5)
    for (let j = 0; j <= 3; j++) {
      const t = (j + .01) / 3.01
      for (let i = 0; i <= steps; i++) {
        const u = 2 * i / steps - 1, a = u * PI
        const vein = cos(5 * a)
        const cut = lobed ? 1 - (hop ? .44 : .34) * ((1 - vein) / 2) ** 2 : 1
        const edge = hop && i % 2 ? .9 : 1
        const r = t * cut * edge
        const x = sin(a) * r
        const y = (.5 + .5 * cos(a) - .51 * sin(a / 2) ** 4 * sin(a * 2) ** 2
          - (spinach ? .16 * sin(a) ** 2 : 0)) * r
        const pos = offset(base, dir, length * y, length * (drop * y + .12 * sin(PI * t)))
          .addScaledVector(side, x * width)
        pos.y += width * (roll * x + .15 * x * x + .06 * r * vein)
        const shade = colour.clone().multiplyScalar(.88 + .26 * y + .12 * vein)
        batch.vertex(pos.multiplyScalar(p.height), up, .625 + .104 * x, .57 + .15 * y, shade)
        if (i && j) {
          const k = batch.count - 1
          batch.quad(k - steps - 2, k - steps - 1, k, k - 1)
        }
      }
    }
  }

  function tendril(base, angle, length) {
    const dir = radial(angle), side = radial(angle + PI / 2)
    let last = base
    const coils = bryony ? 3 : 2
    for (let j = 1; j <= 6 * coils; j++) {
      const t = j / (6 * coils), a = j * PI / 3
      const point = offset(base, dir, length * (.35 + .65 * t), .12 * length * (1 - cos(a)))
        .addScaledVector(side, .12 * length * sin(a))
      tube(last, point, .0006, .0005, stalk, 3)
      last = point
    }
  }

  function foliage(base, angle, scale) {
    const length = s.bladeLength * scale, width = s.bladeWidth * scale
    const colour = leaf.clone().multiplyScalar(vary(1.18))
    const dir = radial(angle)
    const rise = rng() * .79 - .55 - fade * .32
    const end = offset(base, dir, length * (legume || clematis ? 1 : honey ? .12 : .44), length * .19)
    tube(base, end, Math.max(.00078, .64 * line), Math.max(.00048, .55 * line), stalk, 4)
    if (hop || spinach || bryony) broadLeaf(end, dir, length, width, rise - .36, colour)
    if (bryony && rng() > .5) tendril(base, angle + PI, 1.24 * length)
    if (legume || clematis) {
      const pairs = vetch ? 8 : pea ? 1 : 2
      for (let j = 0; j < pairs; j++) {
        const t = pea ? .39 : .17 + .78 * j / pairs
        const joint = base.clone().lerp(end, t)
        const size = length * (vetch ? .27 : pea ? 1 : .49) * (1.13 - .33 * t)
        for (const sign of [-1, 1])
          blade(joint, up, radial(angle + sign * (pea ? .85 : 1.43 - .71 * t)), size, width,
            (rise - .22 + sign * .13) * size, .18 * size, colour, {
              rows: vetch ? 4 : 8, cols: pea ? 4 : 2, torsion: 1.52 * (rng() - .5),
              serration: clematis ? .14 : 0, shape: sweet ? .46 : .74 })
      }
      if (legume) {
        tendril(end, angle, length * .55)
        tendril(end, angle + 1.26, length * .36)
      }
    }
    if (honey || kiwi || clematis) {
      const size = length * (clematis ? .54 : 1)
      blade(end, up, dir, size, width, size * (rise - .36), .19 * size, colour, {
        shape: honey ? .51 : .67, flare: honey ? .14 : -.59, serration: kiwi ? .085 : clematis ? .12 : 0,
        rows: kiwi ? 16 : 8, cols: clematis ? 2 : 4, torsion: 1.52 * (rng() - .5),
      })
    }
  }

  // A reflexed standard above two cupped wings and a narrow projecting keel.
  function peaFlower(base, dir, r) {
    const throat = offset(base, dir, r * .37, vetch ? -.44 * r : 0)
    tube(base, throat, .13 * r, .24 * r, core, 5)
    const petal = { panel: 1, rows: vetch ? 5 : 9, cols: vetch ? 3 : 6, shape: .48, flare: .83 }
    blade(throat, dir, up, r * (vetch ? .5 : 1.14), r * (vetch ? .44 : .84),
      r * (vetch ? .71 : -.26), .31 * r, core, {
        ...petal, tipColour: tips, notch: .13, ripple: sweet ? .16 : .06, fold: .32,
      })
    for (const sign of [-1, 1]) {
      const side = dir.clone().cross(up).multiplyScalar(sign)
      blade(throat, side, offset(dir, up, vetch ? -.78 : -.27).normalize(),
        r, r * .42, .17 * r, .18 * r, tips, { ...petal, fold: -.49, ripple: sweet ? .1 : .03 })
    }
    blade(throat, up, dir, .94 * r, .18 * r, -.4 * r, -.19 * r, core, { ...petal, fold: .8 })
  }

  function trumpet(base, dir, r, closed) {
    const axis = offset(dir, up, closed ? 2.65 : .37).normalize()
    const throat = offset(base, axis, .69 * r)
    tube(base, throat, .043 * r, .083 * r, closed ? core : tips, 7)
    if (closed) return bead(throat, axis, .09 * r, .21 * r, core, 8, 5)
    const normal = up.clone().projectOnPlane(axis).normalize()
    for (let j = -2; j <= 2; j++) {
      const lower = j === 2
      const side = normal.clone().applyAxisAngle(axis, lower ? PI : (j + .5) * .45)
      blade(throat, side, axis, .31 * r, (lower ? .087 : .083) * r, .35 * r, -.08 * r, tips,
        { panel: 1, rows: 7, cols: 3, flare: -.16 })
      const anther = offset(throat, axis, .58 * r).addScaledVector(side, r * .14)
      tube(throat, anther, .009 * r, .006 * r, tips, 3)
      bead(anther, axis, .02 * r, .043 * r, pollen, 4, 2)
    }
  }

  function star(base, dir, r) {
    const axis = offset(dir, up, kiwi ? -.85 : .34).normalize()
    const around = frame(axis)
    if (clematis) {
      // Four reflexed sepals almost hidden by a burst of long, fine stamens.
      for (let j = 0; j < 4; j++)
        blade(base, axis, around(PI * j / 2), .8 * r, .19 * r, -.34 * r, .16 * r, tips,
          { panel: 1, shape: .5, flare: .3, rows: 4, cols: 2 })
      for (let j = 0; j < 22; j++) {
        const spread = .25 + .8 * Math.sqrt((j + .5) / 22)
        const ray = offset(axis, around(turn * j), spread * 1.3).normalize()
        blade(base, around(turn * j + PI / 2), ray, r * (1 - .12 * spread) * vary(.3), .055 * r, 0, .05 * r, tips,
          { panel: 1, shape: .7, rows: 2, cols: 1, tipColour: j % 3 ? tips : core })
      }
      return bead(base, axis, .13 * r, .3 * r, core, 5, 3)
    }
    for (let j = 0; j < 5; j++)
      blade(base, axis, around(2 * PI * j / 5), r, r * (kiwi ? .49 : .39),
        (kiwi ? .33 : .18) * r, -.12 * r, bryony ? stalk.clone().lerp(tips, .55) : tips, {
          panel: 1, shape: bryony ? .85 : .46, flare: bryony ? -.58 : .52,
          tipColour: tips, rows: bryony ? 4 : 6, cols: bryony ? 2 : 4, ripple: .065,
        })
    bead(base, axis, .26 * r, .28 * r, kiwi ? leaf : core)
    if (bryony) return
    for (let j = 0; j < 16; j++) {
      const tip = offset(base, axis, r * (.64 - .015 * j)).addScaledVector(around(turn * j), .03 * r * j)
      tube(base, tip, .031 * r, .018 * r, tips, 3)
      bead(tip, axis, .048 * r, .084 * r, core, 4, 2)
    }
  }

  function cone(base, r) {
    const axis = up.clone().negate()
    bead(offset(base, axis, r), axis, .45 * r, r, core, 7, 5, 'cone')
    for (let j = 0; j < 17; j++) {
      const t = j / 17, dir = radial(j * turn)
      const scale = r * (1 - .54 * t * t)
      const bract = offset(base, axis, 1.62 * r * t)
      blade(bract, axis, dir, .52 * scale, .38 * scale, .93 * scale, -.24 * scale, core,
        { tipColour: tips, shape: .54, flare: .58, fold: -.39, rows: 5, cols: 3 })
      if (!fade) tube(bract, offset(bract, dir, scale * .67, -.7 * scale), r * .018, r * .007, tips, 3)
    }
  }

  function fruit(base, dir, r) {
    if (clematis) {
      // Each achene trails one long, curling, feathery style.
      bead(base, up, .2 * r, .2 * r, core, 5, 3)
      for (let j = 0; j < 26; j++) {
        const y = 1 - 1.85 * (j + .5) / 26
        const ray = offset(new Vector3(), radial(j * turn), Math.sqrt(1 - y * y), y)
        const side = radial(j * turn + PI / 2)
        blade(offset(base, ray, .12 * r), side, ray, 1.75 * r * vary(.4), .075 * r, (rng() - .5) * 1.9 * r, .5 * r, silk,
          { panel: 1, shape: .6, rows: 6, cols: 1, torsion: 2 * rng() })
      }
      return
    }
    if (legume) {
      const axis = offset(dir, up, -1.38).normalize()
      blade(base, up, axis, 3.14 * r, .24 * r, .35 * r, -.24 * r, leaf,
        { shape: .48, fold: .46, rows: 7, cols: 4, ripple: .06 })
      return
    }
    const size = r * (honey ? .14 : kiwi ? .69 : .54)
    const length = kiwi ? size * 1.45 : size
    const axis = offset(dir, up, -3).normalize()
    const colour = kiwi ? leaf : new Color('#de3221').lerp(new Color('#842e21'), fade)
    bead(offset(base, axis, length), axis, size, length, colour, 9, 6)
  }

  let bloomFocus, best = -Infinity
  function cluster(base, angle, mature) {
    const dir = radial(angle)
    const r = s.size * vary()
    const reach = vetch ? .041 : pea ? .051 : spinach ? .071 : 0
    const end = offset(base, dir, .26 * reach, reach)
    if (reach) tube(base, end, Math.max(.00078, .64 * line), Math.max(.00048, .55 * line), stalk, 4)
    const centre = base.clone().lerp(end, .5)
    const score = centre.y + 1.6 * centre.dot(dir) + centre.z * .45
    // The outward-facing flower is well away from the centre of a cyme.
    function focus(point, radius) {
      if (score <= best) return
      best = score
      const front = legume ? radial(angle + (vetch ? .8 : .42)) : dir
      const view = offset(front, up, kiwi ? -.64 : honey ? .58 : .24).normalize()
      bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view]
    }
    if (reach) focus(centre, reach * .63 + 1.29 * r)
    if (honey) focus(offset(base, up, .47 * r), 1.72 * r)
    for (let j = 0; j < s.count; j++) {
      const t = j / (s.count - 1)
      const a = angle + (vetch ? .64 * sin(j * 2.74) : j * turn)
      const ray = radial(a)
      const joint = base.clone().lerp(end, t)
      if (spinach) {
        const spray = offset(joint, ray, .034 * (1 - .8 * t) * vary(), .02 * vary())
        tube(joint, spray, .00042, .00022, stalk, 3)
        for (let k = 0; k < 11; k++) {
          const point = joint.clone().lerp(spray, k / 10)
          const tip = offset(point, radial(k * turn), .003, .003)
          tube(point, tip, .00023, .00015, stalk, 3)
          const shade = buds ? leaf : mature || k % 3 === 0 ? core : tips
          bead(tip, up, r * (buds ? .56 : 1), r, shade, 5, 3)
          if (!buds && !mature && k % 3 === 1) {
            for (let l = 0; l < 5; l++)
              blade(tip, up, radial(l * 2 * PI / 5), 1.45 * r, .5 * r, .64 * r, -.16 * r, tips,
                { panel: 1, rows: 2, cols: 2 })
          }
        }
        continue
      }
      const pedicel = honey ? .0028 : legume ? r * (vetch ? .72 : 1.1) * vary() : clematis ? .006 + .024 * rng() : .009 + .01 * rng()
      const rise = kiwi || hop ? -.012 * vary(1.8) : legume ? .19 * r : clematis ? .026 * t : .014 * t
      const point = offset(joint, ray, pedicel, rise)
      const size = r * (.89 + .15 * cos(j * turn) - (vetch ? .14 * t : 0))
      if (!j && !reach && !honey)
        focus(hop && !buds ? offset(point, up, -r) : point, (hop || mature ? 3.15 : 2.2) * r)
      tube(joint, point, .00047, .00031, stalk, 4)
      const closed = buds || (legume && t >= .8) || (honey && j > 6) || (clematis && j % 5 === 4)
      // Seed heads are twice as wide as the flowers, so fewer fill the spray.
      if (clematis && mature && j > 5) continue
      if (hop && !buds) cone(point, size)
      else if (mature) fruit(point, ray, size)
      else if (honey) trumpet(point, ray, r, closed)
      else if (closed) bead(point, up, .35 * r, .57 * r, stalk, 6, 3)
      else if (legume) peaFlower(point, ray, size)
      else star(point, ray, size)
    }
  }

  const phase = stemRand() * 2 * PI
  const drift = p.variant === 'windswept' ? .22 * p.spread : 0
  const nodes = legume ? 18 : woody ? 26 : 23
  const girth = woody ? .0038 : hop ? .0023 : .0015
  for (let i = 0; i < count; i++) {
    const angle = phase + i * turn + .4 * stemRand()
    const height = s.stature * (i ? .64 + .35 * stemRand() : 1)
    const spread = (p.spread - drift) * (.23 + .32 * stemRand())
    const twist = (hop ? 29 : honey ? 22 : kiwi ? 16 : 11) * vary(.56, stemRand)
    const sweep = (stemRand() - .5) * (hop ? .56 : 1.7)
    const stem = (t) => {
      const arch = (pea ? .38 : hop ? .065 : .16) * sin(PI * t)
      const point = offset(new Vector3(), radial(angle + sweep * t), spread * (.08 + .78 * t + arch), height * t)
      point.addScaledVector(radial(angle + twist * t), p.spread * (.05 + .075 * sin(PI * t)))
      point.x += p.lean * point.y + drift * t * t
      return point
    }
    let last = stem(0)
    for (let j = 1; j <= nodes; j++) {
      const t = j === nodes ? 1 : (j + .42 * (stemRand() - .5)) / nodes
      const node = stem(t)
      const radius = Math.max(line, girth * (1 - .78 * t))
      tube(last, node, Math.max(line, girth * (1 - .78 * (j - 1) / nodes)), radius,
        bark.clone().lerp(stalk, t * t), 6)
      const a = angle + j * (opposite ? PI / 2 : turn) + .61 * stemRand()
      if (pea) {
        const axis = node.clone().sub(last)
        for (const sign of [-1, 1])
          blade(last, radial(a), axis.clone().normalize(), axis.length(), .002, .0013 * sign,
            .0006 * sign, leaf, { shape: .2, rows: 3, cols: 2 })
      }
      last = node
      if (woody && t < .16) continue
      if (!dormant) {
        const scale = (1 - .31 * t ** 5) * vary()
        foliage(node, a, scale)
        if (opposite) foliage(node, a + PI, scale)
      }
      const spent = dry || stage === 'ripe' || (stage === 'faded' && t < .8) ||
        // Lower sprays set seed while the tips still flower.
        (!p.farmStage && !buds && ((clematis && t < .4) || (kiwi && t < .6)))
      if (t < .3 || (j !== nodes && j % (woody ? 4 : 3))) {
        // Panicles also stand out from the axils between the side shoots.
        if (t > .3 && !dormant && (bryony || clematis) && j % 2) {
          const spray = offset(node, radial(a + .4), p.spread * (bryony ? .16 : .3) * vary(), .02)
          branch(node, spray)
          cluster(spray, a + .4, spent)
        }
        continue
      }
      const direction = j === nodes ? angle + sweep : a
      let base = node
      if (j !== nodes) {
        const length = p.spread * (legume ? .23 : .34) * vary(.56, stemRand)
        const elbow = offset(node, radial(direction), .52 * length, .034 * vary(1.6, stemRand))
        base = offset(elbow, radial(direction + .53), .48 * length, woody || hop ? .04 * (stemRand() - .58) : .027)
        branch(node, elbow, .0011)
        branch(elbow, base)
        if (dormant) continue
        foliage(elbow, direction - 1.34, .84)
        if (opposite) foliage(elbow, direction + 1.8, .84)
        if (woody) {
          foliage(base, direction - 1.47, .71)
          if (opposite) foliage(base, direction + 1.62, .71)
        }
      }
      if (!dormant) cluster(base, direction, spent)
    }
  }
  return { count, bloomFocus }
}
