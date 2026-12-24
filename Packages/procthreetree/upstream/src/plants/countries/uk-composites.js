import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1569, 'Calendula', 'Calendula officinalis', 'Wildlife farm',
    'sunny border garden field margin', 'flower annual yellow orange pot marigold',
    'Compare the broad spoon-shaped lower leaves with the clasping leaves below the layered orange heads.',
    flower(.65,.39,'#69943c','#ff8012','calendula',22,.046,'#9c430e',5,.202,.029,.94)),
  plant(1585, 'Chamomile', 'Chamaemelum nobile', 'Wildlife farm',
    'short turf grassland lawn sunny', 'herb perennial white yellow aromatic feathery',
    'Look for creeping shoots with finely divided leaves and white rays bending down around a raised yellow cone.',
    flower(.23,.66,'#739545','#fffef6','chamomile',16,.051,'#f9be12',11,.203,.0036,.94)),
  plant(1615, 'Common Fleabane', 'Pulicaria dysenterica', 'Wildlife farm',
    'damp meadow ditch pond margin', 'flower perennial yellow woolly clasping',
    'Follow the wavy grey-green leaves clasping the stem up to the dense fringe of fine yellow rays.',
    flower(.55,.36,'#81975e','#ffe32a','fleabane',36,.025,'#e9a108',5,.146,.024,.96)),
  plant(1682, 'Coltsfoot', 'Tussilago farfara', 'Wildlife farm',
    'disturbed ground bank clay roadside', 'flower perennial yellow scaly rhizomatous',
    'Look for reddish scales on each single-headed stalk. The broad hoof-shaped leaves unfold as the flowers fade.',
    flower(.16,.74,'#668946','#ffdf19','coltsfoot',40,.095,'#f7ad06',7,.48,.25,.9)),
  plant(1684, 'Daisy', 'Bellis perennis', 'Wildlife farm',
    'short grassland lawn pasture verge', 'flower perennial white pink yellow rosette',
    'Compare the flat rosette of spoon-shaped leaves with the bare stalks and pink-tipped white rays around a golden disc.',
    flower(.104,.86,'#58852e','#fffcf8','bellis',22,.128,'#fbbc14',6,.51,.099,.87)),
  plant(1687, 'Flat Top Aster', 'Doellingeria umbellata', 'Wildlife farm',
    'wet meadow marsh woodland edge', 'flower perennial white yellow corymb lanceolate',
    'Trace the tall leafy stems into level sprays of tiny heads, each with a few unevenly spaced white rays.',
    flower(1.68,.205,'#4d813e','#fffff8','doellingeria',8,.0057,'#ebc341',3,.086,.008,.978)),
  plant(1701, "Helenium 'Sahin's Early Flowerer'", "Helenium 'Sahin’s Early Flowerer'", 'Wildlife farm',
    'sunny border moist meadow garden', 'flower perennial orange red yellow streaked',
    'Compare the dark domed centres with the drooping, three-lobed rays streaked in yellow and flame red.',
    flower(.86,.34,'#548436','#ee4313','helenium',13,.036,'#632409',6,.157,.018,.95)),
  plant(1710, "Chrysanthemum 'Spartan Canary'", "Chrysanthemum 'Spartan Canary'", 'Wildlife farm',
    'garden border sunny sheltered', 'flower perennial double yellow bronze lobed',
    'Look for deeply lobed leaves below double yellow heads whose inner rays curl up around a bronze heart.',
    flower(.7,.42,'#52733a','#ffdc54','spartan',17,.044,'#cb6910',5,.137,.05,.94)),
  plant(1722, "Strawflower 'Lemon Yellow'", 'Xerochrysum bracteatum', 'Wildlife farm',
    'sunny dry border garden', 'flower annual lemon yellow papery everlasting',
    'Compare the narrow pointed leaves with overlapping tiers of stiff lemon bracts encircling a golden disc.',
    flower(.68,.345,'#638847','#ffef4c','strawflower',17,.039,'#efa314',5,.152,.014,.95)),
  plant(1727, "Zinnia 'Persian Carpet Mix'", 'Zinnia elegans', 'Wildlife farm',
    'sunny border garden cutting beds', 'flower annual mixed bicolour gold orange red opposite',
    'Follow pairs of narrow leaves to broad rays with contrasting tips and a ring of tiny gold disc florets.',
    flower(.5,.47,'#518537','#be3213','zinnia',10,.048,'#762a11',5,.153,.023,.94)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const offset = (base, direction, distance) => base.clone().addScaledVector(direction, distance)

// Ray whorls, disc radius and relief, ray half-width (fractions of head radius),
// nodes per main shoot and number of lateral flowering branches.
const forms = {
  calendula:    [2, .29, .13, .116, 12, 3],
  chamomile:    [1, .39, .38, .142, 10, 0],
  fleabane:     [2, .48, .19, .042, 13, 3],
  coltsfoot:    [2, .36, .16, .033, 13, 0],
  bellis:       [2, .37, .19, .079, 9, 0],
  doellingeria: [1, .32, .2,  .135, 24, 6],
  helenium:     [1, .35, .35, .188, 16, 3],
  spartan:      [5, .18, .21, .102, 12, 3],
  strawflower:  [4, .37, .14, .145, 15, 2],
  zinnia:       [2, .29, .18, .236, 9, 2],
}

// Loft a ligule across its full width at the rim so it can have a rounded,
// scalloped or three-lobed end. Use the same petal UV panel as surfaces.blade.
function paintedRay(batch, p, base, axis, dir, length, width, rise, colour, rim, phase, form) {
  const streaked = form === 'helenium', banded = form === 'zinnia'
  const curled = form === 'spartan'
  const across = dir.clone().cross(axis)
  const rows = streaked || banded ? 7 : 6
  const cols = streaked || banded ? 8 : 4
  for (let j = 0; j <= rows; j++) {
    const t = j / rows
    const span = width * (.18 + .86 * Math.sin(t * (banded ? 2.04 : 2.57)))
    for (let i = 0; i <= cols; i++) {
      const x = 2 * i / cols - 1
      const wave = Math.cos(3 * Math.PI * x)
      const edge = streaked ? .26 * wave - .36 * x * x : -.59 * x * x - .08 * wave
      const arch = curled ? -.29 : .18
      const fold = (curled ? .53 : .19) * x * x + .043 * wave + .18 * x * t * Math.sin(phase)
      const pos = offset(base, dir, length * t + width * edge * t ** 4)
        .addScaledVector(across, span * x)
        .addScaledVector(axis, rise * t + length * arch * t * (1 - t) + span * fold)
      let pigment = t ** 5
      if (streaked) pigment = (.5 + .5 * Math.cos(i * 4.3 + phase)) ** 3 * t + .26 * t ** 4
      if (banded) pigment = Math.max(0, (t - .73 + .055 * wave) * 6)
      const shade = colour.clone().lerp(rim, Math.min(1, pigment)).multiplyScalar(.63 + .49 * t - .05 * x * x)
      batch.vertex(pos.multiplyScalar(p.height), up, .764 + .222 * i / cols, .514 + .222 * t, shade)
      if (i && j) {
        const k = batch.count - 1
        batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }
}

function draw(p, s, batch, rng) {
  const { tube, blade, bead } = surfaces(batch, p)
  const [layers, disc, relief, width, nodes, branches] = forms[s.form]
  const daisy = s.form === 'bellis', colt = s.form === 'coltsfoot'
  const chamomile = s.form === 'chamomile', aster = s.form === 'doellingeria'
  const mum = s.form === 'spartan', straw = s.form === 'strawflower'
  const zinnia = s.form === 'zinnia', helenium = s.form === 'helenium'
  const fleabane = s.form === 'fleabane', calendula = s.form === 'calendula'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .89 : stage === 'faded' ? .49 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b49150'), fade)
  const stalk = leaf.clone().lerp(new Color(colt ? '#d7c7b2' : '#cdd783'), colt ? .72 : .24)
  const tips = new Color(p.tips).lerp(new Color('#edbf91'), fade)
  const core = new Color(s.core).lerp(new Color('#7e5026'), fade)
  const gold = new Color('#ffce27').lerp(new Color('#cc9053'), fade)
  const scale = new Color('#a33c39').lerp(leaf, .17)
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.45 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Both balanced cards and the LODs of a close-up use projectedAtlas.
  // Keep stems one pixel wide on those projections only.
  const stroke = batch.geometry ? 0 : 2.48 * s.spread / (p.resolution - 8)
  const vary = (range) => 1 + (rng() - .5) * range * p.variation
  let bloomFocus, best = -Infinity

  function head(base, angle, size, lateral = false) {
    const phase = rng() * 2 * Math.PI
    const axis = offset(up, radial(angle), (.32 + rng() * .76) * (chamomile || colt ? .61 : 1)).normalize()
    const around = frame(axis)
    const r = Math.max(size * vary(.24), stroke * (aster ? 4.1 : 3.25))
    const closed = buds || (!dry && lateral && phase < (aster ? .54 : .97))
    const centre = offset(base, axis, r * .23)
    const score = centre.y + .46 * centre.z + (closed ? 0 : 1) + 2 * r
    if (score > best) {
      best = score
      bloomFocus = [...centre.clone().multiplyScalar(p.height), 1.27 * r * p.height, ...axis]
    }
    const cup = colt ? scale : leaf
    bead(offset(base, axis, r * .1), axis, .32 * r, .19 * r, cup, 9, 4)
    const bracts = aster ? 6 : 10
    for (let j = 0; j < bracts; j++)
      blade(base, axis, around(phase + j * Math.PI * 2 / bracts), r * (closed ? .27 : disc + .14),
        r * .125, r * (closed ? .59 : .21), -.084 * r, cup,
        { rows: 4, cols: 2, shape: .56, fold: .46, tipColour: stalk })
    if (closed) {
      bead(centre, axis, .296 * r, .42 * r, cup.clone().lerp(tips, straw ? .66 : .23), 10, 6, 'ribbed')
      return
    }

    const tuft = dry && (colt || aster || fleabane)
    const centreColour = tuft ? new Color('#e6dbc3') : core
    const dome = tuft ? .44 : relief
    bead(centre, axis, disc * r, dome * r, centreColour, aster ? 8 : 14, 6, chamomile ? 'cone' : undefined)
    // Spiral of tubular florets, with a pollen ring advancing inwards from the rim.
    const florets = aster ? 13 : mum ? 26 : 68
    const unit = r * disc / Math.sqrt(florets)
    for (let j = 0; j < florets; j++) {
      const t = Math.sqrt((j + .5) / florets)
      const dir = around(phase + j * turn)
      const point = offset(centre, dir, disc * r * t).addScaledVector(axis, r * dome * Math.sqrt(1 - t * t))
      if (tuft) {
        blade(point, axis, dir, .23 * r, unit * .48, r * (.66 - .42 * t), .08 * r, centreColour,
          { rows: 3, cols: 1, shape: .28, fold: 0 })
      } else if (r > stroke * 6) {
        const ring = !dry && t > .71 && t < .91
        const colour = ring ? gold : core.clone().multiplyScalar(.75 + .46 * t)
        bead(point, axis, unit * .97, unit * (ring ? 1.44 : .89), colour, aster ? 4 : 5, aster ? 2 : 3)
      }
    }
    // The outer Calendula fruits curl in towards the spent disc.
    if (dry && calendula) {
      for (let j = 0; j < 12; j++) {
        const dir = around(phase + j * Math.PI / 6)
        let prev = offset(centre, dir, .24 * r)
        for (let k = 1; k <= 5; k++) {
          const arc = .72 * k
          const next = offset(centre, dir, r * (.24 + .111 * Math.sin(arc)))
            .addScaledVector(axis, r * .134 * (1 - Math.cos(arc)))
          tube(prev, next, .05 * r, (.055 - .008 * k) * r, stalk, 5)
          prev = next
        }
      }
    }
    if (dry && !straw) return

    const colour = tips.clone()
    const rim = zinnia && phase > 4.8 ? new Color('#ffefb3') : gold
    if (zinnia) colour.lerp(new Color(phase < 3 ? '#78132c' : '#ffa813'), .69)
    if (calendula || helenium) colour.lerp(gold, .82 * (phase / (2 * Math.PI)) ** 3)
    const pink = new Color('#dc6084').lerp(tips, .45 + .5 * Math.sin(phase) ** 2)
    for (let k = 0; k < layers; k++) {
      const tier = k / layers
      const rays = s.count - (mum ? 2 * k : 0)
      for (let j = 0; j < rays; j++) {
        const wave = Math.sin(phase + j * turn + k)
        const a = phase + (j + k * .48 + wave * (aster ? .24 : .04)) * 2 * Math.PI / rays
        const dir = around(a)
        const start = offset(centre, dir, r * disc * .68).addScaledVector(axis, r * tier * .126)
        const length = r * (1 - disc * .68 - tier * (mum ? .93 : straw ? .47 : .19)) * (1 + wave * .079)
        const rise = (mum ? -.11 + tier * .85 : straw ? -.18 + tier * .7 : chamomile ? -.26 : .02)
          + wave * .093 - fade * .32
        const tint = colour.clone().multiplyScalar(.95 + .1 * wave)
        if (straw || colt || fleabane) {
          blade(start, axis, dir, length, r * width * (1 - tier * .35), r * rise,
            r * (straw ? -.032 : .059), tint, {
              panel: 1, rows: 7, cols: straw ? 4 : 2, flare: straw ? -.21 : .58,
              shape: straw ? .84 : .17, fold: straw ? .55 : .21,
              phase: a, torsion: .31 * wave, ripple: .045,
            })
        } else {
          if (mum) tint.lerp(core, tier ** 2)
          const edge = helenium || zinnia ? rim : daisy && !k ? pink : tint
          const drop = helenium ? -.36 : zinnia ? tier * .29 : 0
          paintedRay(batch, p, start, axis, dir, length, width * r * (1 - .36 * tier),
            (rise + drop) * r, tint, edge, phase + j, s.form)
        }
      }
    }
  }

  function foliage(base, angle, factor, incline) {
    const dir = radial(angle)
    const len = s.bladeLength * factor * vary(.34)
    const half = Math.max(s.bladeWidth * factor, stroke * (chamomile ? .38 : 1.92))
    const shade = leaf.clone().multiplyScalar(vary(.54))
    if (chamomile) {
      const tip = offset(base, dir, len * .88).addScaledVector(up, len * incline)
      tube(base, tip, .0025, .0011, shade, 3)
      for (let i = 1; i <= 4; i++) {
        const joint = base.clone().lerp(tip, .19 * i)
        for (const side of [-1, 1]) {
          const a = angle + side * (1.29 - i * .14)
          const end = offset(joint, radial(a), len * (.43 - i * .056)).addScaledVector(up, .19 * len)
          tube(joint, end, .0019, .001, shade, 3)
          for (const fork of [-1, 0, 1])
            blade(joint.clone().lerp(end, fork ? .54 : 1), up, radial(a + fork * .83),
              len * .158, half, len * .11, len * .023, shade, { rows: 3, cols: 2, shape: .36 })
        }
      }
      return
    }
    if (mum) {
      // Rounded paired lobes overlap the midrib, leaving a short bare petiole.
      const joint = offset(base, dir, .21 * len).addScaledVector(up, incline * len * .35)
      tube(base, joint, .0028, .002, shade, 4)
      for (let i = -2; i <= 2; i++) {
        const t = Math.abs(i)
        blade(joint, up, radial(angle + i * .64), len * (.8 - .19 * t), half * (.48 - .062 * t),
          len * incline * (.67 - .16 * t), len * .11, shade,
          { rows: 12, cols: 4, flare: .57, serration: .22, ripple: .12, shape: .48 })
      }
      return
    }
    blade(base, up, dir, len, half, len * incline, len * (daisy ? .11 : .21), shade, {
      flare: daisy ? 1.56 : calendula ? .91 : fleabane ? -.98 : -.25,
      shape: daisy || calendula ? .52 : fleabane ? .38 : .82,
      torsion: .58 * Math.sin(angle), ripple: fleabane ? .24 : .067, phase: angle,
      serration: daisy || helenium ? .115 : 0, rows: 12, cols: 4,
    })
  }

  // Coltsfoot puts up leafless scapes first. The later blades radiate in a
  // toothed horseshoe around a notch where the long petiole meets the lamina.
  function hoof(base, angle) {
    const len = s.bladeLength * (dry ? .88 : .52) * (1 + .15 * Math.sin(angle * 3))
    const joint = offset(base, radial(angle), len * .26).addScaledVector(up, len * (.56 + .19 * Math.cos(angle)))
    const colour = leaf.clone().lerp(new Color(p.leaf), p.season?.leafFrac ?? 0)
    tube(base, joint, .015, .01, colour)
    for (let j = 0; j <= 6; j++) {
      const t = j / 6
      for (let i = 0; i <= 72; i++) {
        const u = i / 36 - 1
        const lobe = Math.cos(9 * Math.PI * u)
        const r = len * (.83 - .4 * u * u) * t * (.95 + .09 * lobe - (i % 2) * .054)
        const pos = offset(joint, radial(angle + u * 2.73), r)
          .addScaledVector(up, r * (.38 - .46 * t + .083 * lobe + .2 * Math.sin(angle + u * 3)))
        const shade = colour.clone().multiplyScalar(i % 8 ? .91 + .14 * t : 1.36)
        batch.vertex(pos.multiplyScalar(p.height), up, .514 + .222 * i / 72, .514 + .222 * t, shade)
        if (i && j) {
          const k = batch.count - 1
          batch.quad(k - 74, k - 73, k, k - 1)
        }
      }
    }
  }

  const phase = 2 * Math.PI * rng()
  const girth = daisy ? .01 : colt ? .023 : aster ? .0021 : chamomile ? .0057 : .0046
  for (let i = 0; i < count; i++) {
    const angle = phase + i * turn + .22 * rng()
    const dir = radial(angle)
    const spread = p.spread * Math.sqrt((i + .25) / count)
    const height = s.stature * (i ? (aster ? .925 + .07 * rng() : .67 + .32 * rng()) : 1)
    const root = colt || daisy ? .32 : chamomile ? .17 : .1
    const curve = (rng() - .5) * .21 * p.spread
    const stem = (t) => {
      const reach = chamomile ? .6 * Math.sin(t * Math.PI * .5) : .47 * t + .076 * Math.sin(t * Math.PI)
      const node = dir.clone().multiplyScalar(spread * (root + reach))
      node.addScaledVector(radial(angle + Math.PI / 2), curve * Math.sin(t * Math.PI))
      node.y = height * (chamomile ? t ** 1.7 : t)
      node.x += p.lean * node.y + (p.variant === 'windswept' ? .125 * p.spread * t * t : 0)
      return node
    }
    if (daisy)
      for (let k = 0; k < 5; k++) foliage(stem(.012), angle + turn * k, .67 + rng() * .33, rng() * .41)
    if (colt && (dry || (fade && i % 2 === 0))) hoof(stem(0), angle)
    const radius = (t) => Math.max(stroke, girth * (1 - .51 * t))
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes
      const base = stem(t)
      const next = stem((j + 1) / nodes)
      const a = angle + j * (zinnia ? Math.PI / 2 : turn)
      tube(base, next, radius(t), radius((j + 1) / nodes), stalk, 6)
      if (daisy) continue
      if (colt) {
        for (const side of [0, Math.PI])
          blade(base, up, radial(a + side), .036, .026, .107 * (1 - .29 * t), -.009, scale,
            { rows: 6, cols: 4, flare: -.57, fold: .57, tipColour: scale.clone().lerp(stalk, .47) })
        continue
      }
      if (j && t < (chamomile || zinnia ? .76 : .91)) {
        const factor = aster ? .53 + .55 * Math.sin(t * Math.PI) : 1.11 - .71 * t
        const incline = .04 + t * .57 + .26 * Math.sin(a) - .34 * fade
        foliage(base, a, factor, incline)
        if (zinnia) foliage(base, a + Math.PI, factor, incline)
      }
      // Space the lower flowering forks down the stem. Asters instead
      // branch at consecutive upper nodes and converge on a level canopy.
      const step = aster ? 1 : 2
      if (j < nodes - 2 - (branches - 1) * step || j > nodes - 2 || (nodes - 2 - j) % step) continue
      const reach = p.spread * (aster ? .35 : .38) * vary(.43)
      const end = offset(base, radial(a), reach)
      end.y = height * (aster ? .985 + .014 * rng() : t + (1 - t) * (.58 + .36 * rng()))
      const elbow = offset(base.clone().lerp(end, .59), radial(a), .21 * reach)
      tube(base, elbow, radius(t), radius(.9), stalk, 5)
      tube(elbow, end, radius(.9), radius(1), stalk, 5)
      foliage(elbow, a, aster ? .31 : .57, .52)
      if (zinnia) foliage(elbow, a + Math.PI, .57, .52)
      if (!aster && t < .74) foliage(base.clone().lerp(elbow, .53), a + 1.7, .66, .29)
      head(end, a, s.size * (aster ? 1 : .84), true)
      if (aster) {
        // A second order of short pedicels brings the heads to a common plane.
        for (let k = 0; k < 6; k++) {
          const tip = offset(end, radial(a + turn * k), .011 * Math.sqrt(k + 1))
          tip.y -= .007 * rng()
          tube(elbow, tip, Math.max(stroke, .0007), Math.max(stroke, .00042), stalk, 3)
          head(tip, a + turn * k, s.size, true)
        }
      }
    }
    head(stem(1), angle, s.size, i > 0 && !branches)
  }
  return { count, bloomFocus }
}
