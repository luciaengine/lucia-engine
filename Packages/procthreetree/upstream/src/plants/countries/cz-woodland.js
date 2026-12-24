import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1787, 'European Hepatica', 'Hepatica nobilis', 'Woodland floor',
    'woodland forest rocky shade', 'perennial spring blue lobed rosette',
    'Three round lobes mark each basal leaf beneath the blue flowers with rings of white stamens.',
    flower(.114,.83,'#46683b','#846bee','hepatica',8,.129,'#fffbee',6,.32,.284,.851)),
  plant(1788, 'Yellow Wood Anemone', 'Anemone ranunculoides', 'Woodland floor',
    'woodland stream damp shade', 'perennial spring yellow whorled toothed',
    'Three deeply divided bracts form a collar just below one or two golden flowers.',
    flower(.174,.595,'#4f8138','#ffda12','yellowAnemone',5,.077,'#ffac0c',4,.208,.046,.913)),
  plant(1789, 'Wood Sorrel', 'Oxalis acetosella', 'Woodland floor',
    'woodland forest stream damp shade', 'perennial spring white trifoliate',
    'Violet lines run down five white petals above folded sets of three heart-shaped leaflets.',
    flower(.096,.81,'#76a63c','#fffbff','woodSorrel',5,.111,'#ffca24',5,.199,.119,.853)),
  plant(1790, 'European Wild Ginger', 'Asarum europaeum', 'Woodland floor',
    'woodland forest shade', 'perennial evergreen spring brown creeping',
    'Look below the paired kidney-shaped leaves for low maroon cups with three spreading points.',
    flower(.091,1.29,'#336236','#863437','asarum',3,.131,'#eab973',3,.457,.43,.734)),
  plant(1791, 'Early Dog-Violet', 'Viola reichenbachiana', 'Woodland floor',
    'woodland forest shade', 'perennial spring violet spur toothed',
    'A slender dark violet spur projects behind each flower above pointed, scalloped leaves.',
    flower(.143,.642,'#568337','#a276ea','earlyViolet',5,.075,'#ffb443',6,.218,.123,.879)),
  plant(1792, 'Herb Paris', 'Paris quadrifolia', 'Woodland floor',
    'woodland forest floodplain damp shade', 'perennial spring green whorled berry',
    'A single star of green sepals and threadlike petals rises above a whorl of four broad leaves.',
    flower(.262,.625,'#54803b','#c8d34d','paris',4,.085,'#44334b',2,.321,.119,.903)),
  plant(1793, 'Lesser Periwinkle', 'Vinca minor', 'Woodland floor',
    'woodland hedge shade garden', 'perennial evergreen spring blue creeping opposite',
    'Five slanting lobes form a blue pinwheel above opposite pairs of smooth oval leaves.',
    flower(.158,.854,'#397744','#817ded','periwinkle',5,.091,'#f6f1ff',6,.238,.066,.819)),
  plant(1794, 'Unspotted Lungwort', 'Pulmonaria obscura', 'Woodland floor',
    'woodland damp shade', 'perennial spring pink blue tubular',
    'Curled clusters of pink buds and blue funnels sit above plain green clasping leaves.',
    flower(.217,.584,'#52813f','#7a66ce','obscura',5,.069,'#d93768',4,.273,.077,.813)),
  plant(1795, 'Hollowroot', 'Corydalis cava', 'Woodland floor',
    'woodland floodplain shade', 'perennial spring purple spur compound tuber',
    'Each flower has a hooked spur and an undivided bract above the twice-divided blue-green leaves.',
    flower(.236,.539,'#6f9d62','#ba398d','hollowroot',10,.113,'#ffdef3',3,.139,.041,.918)),
  plant(1796, 'Spring Pea', 'Lathyrus vernus', 'Woodland floor',
    'woodland forest clearing damp', 'perennial spring purple blue legume compound',
    'Pointed leaflets grow in pairs below drooping pea flowers that turn from magenta to blue.',
    flower(.268,.606,'#558534','#ca297b','springPea',6,.078,'#5546cb',4,.155,.038,.93)),
].map((record) => ({ ...record, draw }))

const { PI, cos, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const offset = (base, dir, r) => base.clone().addScaledVector(dir, r)
const at = (base, a, r, h) => offset(base, ray(a), r).addScaledVector(up, h)
const tint = (colour, scale) => colour.clone().multiplyScalar(scale)

function draw(p, s, batch, rng) {
  const { blade, tube, bead } = surfaces(batch, p)
  const hepatica = s.form === 'hepatica', anemone = s.form === 'yellowAnemone'
  const sorrel = s.form === 'woodSorrel', ginger = s.form === 'asarum'
  const violet = s.form === 'earlyViolet', paris = s.form === 'paris'
  const vinca = s.form === 'periwinkle', lungwort = s.form === 'obscura'
  const hollow = s.form === 'hollowroot', pea = s.form === 'springPea'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds', dry = stage === 'dry'
  const fade = dry ? .92 : stage === 'faded' ? .47 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#ba934e'), ginger || vinca || hepatica ? .24 * fade : fade)
  const stalk = leaf.clone().lerp(new Color(hepatica || ginger || hollow ? '#ad5252' : '#c6d665'), .31)
  const tips = new Color(p.tips).lerp(new Color('#e5ba95'), fade)
  const core = new Color(s.core).lerp(new Color('#a4754c'), fade)
  const cream = new Color('#fffbe7')
  const veinColour = new Color('#89185e')
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const phase = rng() * 2 * PI
  const vary = () => 1 + (rng() - .5) * p.variation * .56
  // Leave one full pixel across even the narrow side of a five-sided stem on mobile.
  const stroke = batch.geometry ? 0 : 1.49 * Math.max(1, 2 * s.spread) / p.resolution
  const wind = p.variant === 'windswept' ? p.spread * .202 : 0
  const stem = (a, b, r = .004) => tube(a, b, Math.max(stroke, r), Math.max(stroke, .87 * r), stalk, 5)
  let bloomFocus, best = -Infinity

  function focus(point, axis, r) {
    const score = point.y + .76 * point.z
    if (score <= best) return
    best = score
    const view = offset(axis, up, .31).normalize()
    bloomFocus = [...point.clone().multiplyScalar(p.height), r * p.height, ...view]
  }

  // Stitch adjacent rows only, so the same sheets also fit the rolling atlas buffer.
  function sheet(rows, cols, panel, sample) {
    for (let j = 0; j <= rows; j++) {
      for (let i = 0; i <= cols; i++) {
        const [pos, colour] = sample(j / rows, 2 * i / cols - 1, i)
        batch.vertex(pos.multiplyScalar(p.height), up, .518 + .25 * panel + .214 * i / cols, .518 + .214 * j / rows, colour)
        const k = batch.count - 1
        if (j && i) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }

  function basalLeaf(node, a, reach, h, scale) {
    const joint = at(node, a, reach, h)
    const mid = at(node, a, reach * .36, h * .56)
    joint.x += h * (p.lean + h * wind)
    mid.x += h * (.56 * p.lean + .31 * h * wind)
    stem(node, mid, ginger ? .012 : .006)
    stem(mid, joint, ginger ? .01 : .005)
    const length = scale * s.bladeLength, width = scale * s.bladeWidth
    const green = tint(leaf, vary())
    const tilt = (rng() - .5) * .71
    if (sorrel) {
      for (let k = 0; k < 3; k++) {
        const dir = ray(a + k * 2 * PI / 3), side = dir.clone().cross(up)
        // The distal cleft runs back down the midrib, with both halves folding away.
        sheet(4, 24, 0, (t, x) => {
          const b = x * PI
          const rim = (17 + 13 * cos(b) - 5 * cos(2 * b) - 2 * cos(3 * b) - cos(4 * b)) / 29
          const y = .49 + (.01 + .99 * t) * (rim - .49)
          const w = (.01 + .99 * t) * sin(b) ** 3
          const pos = offset(joint, dir, length * y).addScaledVector(side, width * w)
          pos.y += length * (y * (tilt + .32 - .36 * y) - (buds ? .58 : .217) * Math.abs(w))
          return [pos, tint(green, .8 + .28 * y + .18 * Math.max(0, 1 - 9 * Math.abs(w)))]
        })
      }
      return
    }
    // Radiate veins from the petiole into the two rear lobes and around the margin.
    sheet(5, 48, 0, (t, x, i) => {
      const b = x * (hepatica ? 2.43 : ginger ? 2.78 : 3.01)
      const vein = cos(8 * PI * x)
      const lobes = hepatica ? 1 - .51 * sin(1.5 * PI * x) ** 8 : 1
      const radius = (.004 + .996 * t) * lobes * (1 - .95 * x ** 12) * (violet && i % 2 ? .947 : 1)
      const z = length * radius * cos(b) * (1 - (ginger ? .39 : .76) * x * x)
      const w = width * radius * sin(b) * (violet ? .68 + .68 * x * x : 1)
      const slope = violet ? .43 : ginger ? -.42 + .32 * sin(a) : .33 * sin(a)
      const pos = at(joint, a, z, tilt * w + slope * z + length * t * (.47 - .53 * t + .018 * vein))
      pos.addScaledVector(ray(a + PI / 2), w)
      const colour = tint(green, .77 + .28 * t + .07 * vein + .048 * sin(23 * b + t))
      colour.lerp(cream, Math.max(0, vein) ** 8 * (.115 - .096 * t))
      return [pos, colour]
    })
  }

  // Anemone has a single whorl of cut bracts. Hollowroot divides again
  // at the end of each of three short branches of the compound blade.
  function divided(node, a, scale) {
    const joint = at(node, a, (hollow ? .122 : .022) * scale, hollow ? .089 : .012)
    stem(node, joint, .005)
    for (const k of [-1, 0, 1]) {
      const angle = a + k * (hollow ? .96 : .58)
      const base = hollow ? at(joint, angle, scale * .086, .035) : joint
      if (hollow) stem(joint, base)
      const length = scale * s.bladeLength * (k ? .81 : 1)
      const green = tint(leaf, vary())
      for (const j of [-1, 0, 1]) {
        const dir = ray(angle + j * (hollow ? .65 : .265))
        blade(base, up, dir, length * (j ? .77 : 1), scale * s.bladeWidth * (j ? .65 : .87),
          length * (.42 * sin(angle) + (j ? -.03 : .12)), length * .16, green,
          { rows: 10, cols: 2, shape: hollow ? .51 : .83, flare: .78, serration: hollow ? 0 : .2, fold: .32 })
      }
    }
  }

  function foliage(stemAt, a) {
    const root = stemAt(0)
    if (ginger || sorrel || hepatica || violet) {
      const n = ginger || sorrel ? 2 : violet ? 3 : 1
      for (let j = 0; j < n; j++) {
        const b = a + (ginger ? (j ? 1 : -1) : j * turn)
        const node = violet ? stemAt(j * .235) : root
        const reach = ginger ? .34 : violet ? .174 - j * .041 : .15 + rng() * .153
        const h = ginger ? .69 * vary() : violet ? .23 - .062 * j : .26 + rng() * .28
        basalLeaf(node, b, reach, h, vary() * (violet ? 1 - .16 * j : 1))
      }
    } else if (anemone) {
      for (let j = 0; j < 3; j++) divided(stemAt(.726), a + j * 2 * PI / 3, vary())
    } else if (hollow) {
      divided(stemAt(.29), a, vary())
      divided(stemAt(.426), a + PI, vary() * .89)
    } else if (paris) {
      for (let j = 0; j < 4; j++) {
        const b = a + j * PI / 2, length = s.bladeLength * vary()
        const slope = .23 * sin(b + phase)
        const node = stemAt(.802)
        sheet(12, 12, 0, (t, x) => {
          const w = s.bladeWidth * (.018 + sin(PI * t) ** .79) * x
          const rib = cos(6 * PI * x)
          const pos = at(node, b, length * t, length * t * (slope + .46 - .57 * t))
          pos.addScaledVector(ray(b + PI / 2), w)
          pos.y += .24 * Math.abs(w) - .002 * rib * sin(PI * t)
          return [pos, tint(leaf, .84 + .24 * t + .14 * rib + .071 * sin(51 * t + x * 7))]
        })
      }
    } else if (pea) {
      for (let j = 0; j < 4; j++) {
        const node = stemAt(.11 + .172 * j), b = a + j * 2.86
        const length = s.bladeLength * vary() * (1 - .08 * j)
        const end = at(node, b, length * 1.34, length * .82)
        stem(node, end)
        blade(node, up, ray(b + 1), .063, .017, .052, .014, leaf)
        for (let k = 0; k < 3; k++) {
          const pair = node.clone().lerp(end, .26 + .35 * k)
          for (const sign of [-1, 1])
            blade(pair, up, ray(b + sign * (1.24 - .34 * k)), length, s.bladeWidth * (1 - j * .087),
              length * (.11 + sin(b) * .27), length * .24, tint(leaf, vary()), { shape: .88, flare: -.35, fold: .3 })
        }
      }
    } else {
      for (let j = 0; j < 5; j++) {
        const node = stemAt(.138 + .166 * j)
        const b = a + j * (vinca ? PI / 2 : turn)
        const length = s.bladeLength * vary() * (1 - j * (vinca ? .068 : .14))
        for (let k = 0; k < (vinca ? 2 : 1); k++) {
          const dir = ray(b + k * PI)
          const start = vinca ? offset(node, dir, .024) : node
          if (vinca) stem(node, start)
          blade(start, up, dir, length, s.bladeWidth * length / s.bladeLength, length * (.21 + .34 * sin(b + k * PI)),
            length * .186, tint(leaf, vary()), { shape: .68, flare: vinca ? .04 : -.78,
              ripple: vinca ? .023 : .11, phase: b, torsion: .48 * cos(b), fold: .31 })
        }
      }
    }
  }

  function bud(base, axis, r, colour) {
    bead(offset(base, axis, .31 * r), axis, .246 * r, .35 * r, leaf, 7, 4)
    bead(offset(base, axis, .59 * r), axis, .223 * r, .39 * r, colour, 8, 5)
  }

  function star(base, axis, r, colour) {
    const around = frame(axis)
    if (hepatica || sorrel) {
      const n = hepatica ? 3 : 5
      for (let j = 0; j < n; j++)
        blade(base, axis, around(2 * PI * j / n), r * .49, r * .157, -.13 * r, 0, leaf, { rows: 5, cols: 2 })
    }
    if (buds) return bud(base, axis, r, colour)
    if (paris) {
      bead(offset(base, axis, .21 * r), axis, (dry ? .31 : .162) * r, .21 * r, dry ? new Color('#292442') : core, 12, 7)
      for (let j = 0; j < 8; j++) {
        const dir = around(j * PI / 4)
        blade(base, axis, dir, r, Math.max(r * (j % 2 ? .027 : .142), stroke * .51), r * (j % 2 ? .23 : -.28), .19 * r,
          j % 2 ? colour : leaf, { flare: -.55, cols: 2 })
        if (dry) continue
        const tip = offset(base, around((j + .33) * PI / 4), r * .48).addScaledVector(axis, .49 * r)
        const wire = Math.max(.023 * r, stroke * .43)
        tube(base, tip, wire, wire, colour, 4)
        bead(tip, axis, wire + .021 * r, .151 * r, new Color('#f6cd43'), 5, 3)
        tube(tip, offset(tip, axis, .38 * r), wire, .005 * r, colour, 3)
        if (j % 2) tube(offset(base, axis, .375 * r), offset(base, axis, .54 * r).addScaledVector(dir, .142 * r),
          .027 * r, .008 * r, core, 4)
      }
      return
    }
    if (dry) {
      if (!vinca) bead(offset(base, axis, .196 * r), axis, .17 * r, .22 * r, stalk, 9, 5, 'ribbed')
      return
    }
    const centre = offset(base, axis, vinca ? .7 * r : 0)
    if (vinca) tube(base, centre, .116 * r, .188 * r, colour, 10)
    for (let j = 0; j < s.count; j++) {
      const dir = around(j * 2 * PI / s.count)
      if (sorrel || vinca) {
        const side = dir.clone().cross(axis)
        // Skew the entire periwinkle lobe to one side of its radius.
        // Wood sorrel instead has fine branching pigment lines on a white cup.
        sheet(10, sorrel ? 12 : 8, 1, (t, x) => {
          const w = (.035 + sin(PI * t) ** .53 * (.62 + .68 * t)) * x
          const reach = vinca ? .09 + .86 * t - .31 * w * t : t * .853
          const lift = vinca ? .33 * t - .21 * t * t + .18 * w * t : .88 * t - .31 * t * t + .15 * w * w
          const skew = vinca ? .407 * w + .41 * t ** 2 - .087 * w * w : .389 * w
          const pos = offset(centre, dir, reach * r).addScaledVector(axis, lift * r)
            .addScaledVector(side, r * skew)
          const shade = tint(colour, .79 + .31 * t)
          if (sorrel) {
            const line = x === 0 || (t >= .3 && Math.round(Math.abs(x) * 6) === (t < .6 ? 2 : 3))
            if (line) shade.lerp(veinColour, .61 * sin(PI * t))
            shade.lerp(core, Math.max(0, 1 - 3.8 * t))
          } else shade.lerp(core, Math.max(0, 1 - 3 * t))
          return [pos, shade]
        })
      } else {
        blade(base, axis, dir, r * (.956 + .059 * sin(j)), r * (anemone ? .397 : .254),
          r * (.229 + .121 * (j % 2)), -.083 * r, tint(colour, .82),
          { panel: 1, shape: anemone ? .56 : .62, flare: .57, fold: .31, ripple: .079,
            phase: j, torsion: .23 * sin(j * turn), tipColour: tint(colour, 1.22) })
      }
    }
    if (vinca) {
      bead(centre, axis, .212 * r, .07 * r, core, 10)
      bead(offset(centre, axis, .064 * r), axis, .073 * r, .023 * r, new Color('#443378'))
      return
    }
    bead(offset(base, axis, .136 * r), axis, .137 * r, .153 * r, sorrel ? core : leaf.clone().lerp(cream, .18))
    const n = sorrel ? 10 : 20
    for (let j = 0; j < n; j++) {
      const tip = offset(base, around(j * turn), r * (sorrel ? .142 : .18 + .113 * j / n))
        .addScaledVector(axis, r * (.38 + .053 * sin(j * 5)))
      tube(base, tip, r * .017, r * .012, hepatica ? cream : core, 3)
      bead(tip, axis, .038 * r, .055 * r, core, 5, 3)
    }
  }

  function violetFlower(base, a, r, colour) {
    const dir = ray(a), axis = offset(dir, up, .24).normalize()
    const side = ray(a + PI / 2), vertical = offset(up, dir, -.24).normalize()
    focus(base, axis, 1.23 * r)
    if (dry) return bead(base, up, r * .19, r * .38, leaf, 8, 4, 'ribbed')
    if (buds) return bud(base, axis, r, colour)
    const spur = tint(colour, .36)
    const end = offset(base, dir, -.58 * r).addScaledVector(up, -.117 * r)
    tube(base, end, r * .126, r * .081, spur, 7)
    bead(end, dir, .083 * r, .098 * r, spur)
    for (const angle of [-1.91, 1.91, -.54, .54, PI]) {
      const petal = vertical.clone().multiplyScalar(cos(angle)).addScaledVector(side, sin(angle))
      const lower = angle === PI
      blade(base, axis, petal, r * (lower ? 1.07 : .954), r * (lower ? .399 : .319),
        .18 * r, -.105 * r, lower ? cream : colour,
        { panel: 1, shape: .56, flare: .43, torsion: .31 * sin(angle), fold: .306, tipColour: tint(colour, 1.28) })
      if (cos(angle) > 0) continue
      if (!lower) blade(base, axis, petal, .29 * r, .084 * r, .014 * r, -.018 * r, cream,
        { panel: 1, cols: 2, tipColour: colour })
      for (const sign of lower ? [-1, 0, 1] : [0]) {
        const guide = offset(petal, side, sign * .26)
        blade(base, axis, guide, (lower ? .52 : .32) * r, .013 * r, .029 * r, -.018 * r, spur,
          { panel: 1, cols: 2, rows: 5 })
      }
    }
    bead(offset(base, axis, .052 * r), axis, .091 * r, .133 * r, core)
  }

  function gingerFlower(base, a, r) {
    const axis = offset(ray(a), up, .39).normalize()
    const around = frame(axis)
    const centre = offset(base, axis, .66 * r)
    focus(centre, axis, 1.26 * r)
    if (buds) return bud(base, axis, r, tips)
    if (dry) return bead(base, axis, .42 * r, .54 * r, leaf, 10, 5, 'ribbed')
    tube(base, centre, r * .28, r * .51, tips, 15)
    bead(offset(base, axis, .24 * r), axis, r * .41, r * .211, tint(tips, .29), 12, 5)
    for (let j = 0; j < 3; j++) {
      const dir = around(j * 2 * PI / 3)
      blade(offset(centre, dir, .23 * r), axis, dir, .77 * r, .438 * r, -.057 * r, .342 * r,
        tips, { panel: 1, fold: -.61, flare: -.77, tipColour: tint(tips, 1.48) })
    }
    for (let j = 0; j < 12; j++)
      bead(offset(centre, around(j * PI / 6), .186 * r).addScaledVector(axis, -.161 * r), axis, .052 * r, .09 * r, core, 5, 3)
  }

  function cyme(node, a) {
    let prev = node
    for (let j = 0; j < 6; j++) {
      const t = j / 5, b = a + (j % 2 ? .71 : -.71)
      const joint = at(node, a, .129 * t, .157 * t - .145 * t * t)
      if (j) stem(prev, joint)
      prev = joint
      const axis = offset(ray(b), up, 1.23 - 1.96 * t).normalize()
      const base = offset(joint, axis, .042)
      stem(joint, base, .003)
      const r = s.size * (1 - .23 * t)
      const rim = offset(base, axis, .79 * r)
      const colour = tips.clone().lerp(core, t ** 1.5)
      if (j === 0) focus(rim, axis, 1.56 * r)
      tube(base, offset(base, axis, .56 * r), .142 * r, .208 * r, leaf, 6)
      if (dry) continue
      if (buds || j >= 4) {
        bud(base, axis, r, colour)
        continue
      }
      tube(offset(base, axis, .42 * r), rim, .15 * r, .27 * r, colour, 10)
      const around = frame(axis)
      for (let k = 0; k < 5; k++)
        blade(offset(rim, around(k * 2 * PI / 5), .13 * r), axis, around(k * 2 * PI / 5),
          .43 * r, .241 * r, .134 * r, .059 * r, colour, { panel: 1, shape: .52, rows: 5, cols: 3 })
      bead(offset(rim, axis, -.046 * r), axis, .176 * r, .06 * r, tint(colour, .28), 6, 3)
    }
  }

  function raceme(stemAt, a) {
    for (let j = 0; j < s.count; j++) {
      const t = j / (s.count - 1)
      const node = stemAt(pea ? .788 + .212 * t : .735 + .265 * t), b = a + j * turn
      const dir = ray(b), side = ray(b + PI / 2)
      const base = at(node, b, (hollow ? .074 : .062) - .028 * t, .029 + .012 * t)
      stem(node, base, .0026)
      const r = s.size * (1 - .22 * t)
      const axis = offset(dir, up, hollow ? .16 : -.56).normalize()
      const colour = pea ? tips.clone().lerp(core, (1 - t) ** 1.5) : tips
      if (hollow) blade(node, up, dir, .047, .018, .046, .008, leaf, { shape: .57, rows: 6, cols: 2 })
      if (j < s.count - 2) {
        const view = offset(dir, side, hollow ? 2.6 : .72).normalize()
        focus(offset(base, axis, (hollow ? .13 : .38) * r), view, (hollow ? .89 : 1.01) * r)
      }
      if (dry) {
        const end = at(base, b, .047, pea ? -.179 : -.073)
        const pod = new Color(pea ? '#463227' : '#988342')
        tube(base, end, .009, .005, pod, 5)
        continue
      }
      if (buds || j === s.count - 1) {
        bud(base, axis, .69 * r, colour)
        continue
      }
      if (hollow) {
        // The upper petal extends behind the pedicel and hooks sharply down.
        const heel = offset(base, dir, -.331 * r).addScaledVector(up, .087 * r)
        const hook = offset(heel, up, -.219 * r).addScaledVector(dir, -.084 * r)
        tube(base, heel, .121 * r, .109 * r, colour, 7)
        bead(heel, dir, .109 * r, .112 * r, colour, 7, 4)
        tube(heel, hook, .111 * r, .075 * r, colour, 7)
        bead(hook, up, .076 * r, .083 * r, colour, 6, 3)
        tube(base, offset(base, axis, .39 * r), .115 * r, .079 * r, colour, 7)
        for (const sign of [-1, 1]) {
          const lip = offset(base, axis, .244 * r).addScaledVector(up, sign * .052 * r)
          blade(lip, up, axis, .412 * r, .166 * r, sign * .212 * r, -sign * .043 * r,
            colour, { panel: 1, flare: .93, fold: -sign * .64, shape: .58, rows: 6 })
          bead(offset(lip, axis, .174 * r).addScaledVector(side, sign * .042 * r), axis, .054 * r, .137 * r, core, 6, 3)
        }
      } else {
        const keel = offset(base, axis, r * .55)
        bead(base, axis, .124 * r, .269 * r, leaf, 6, 3)
        blade(base, up, dir, .579 * r, .419 * r, .582 * r, -.206 * r, colour,
          { panel: 1, flare: 1.06, fold: -.31, shape: .47, notch: .09, tipColour: tint(colour, 1.22) })
        bead(keel, axis, .111 * r, .481 * r, tint(core, 1.34))
        for (const sign of [-1, 1])
          blade(base, side, axis, .917 * r, .223 * r, sign * .134 * r, sign * .158 * r,
            colour, { panel: 1, tipColour: core, fold: -.52 * sign, flare: .54, rows: 6 })
      }
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + .33 * rng()
    const spread = p.spread * Math.sqrt((i + .24) / count)
    const height = s.stature * (.773 + .227 * rng()) * (buds ? .79 : 1)
    const root = ray(a).multiplyScalar(spread * (ginger || paris ? .325 : .17))
    const stemAt = (t) => {
      const reach = spread * (paris ? .045 * t : vinca ? .49 * sin(1.86 * t) : lungwort ? .298 * t : .437 * t)
      const y = height * (vinca ? t ** 1.69 : t)
      const point = at(root, a, reach, y).addScaledVector(ray(a + PI / 2), spread * p.variation * .139 * sin(PI * t))
      if (wind) point.x *= 1 - .34 * t
      point.x += p.lean * y + wind * t * t
      return point
    }
    foliage(stemAt, a)
    if (ginger) {
      const base = at(root, a, .234, .142)
      stem(root, base, .014)
      gingerFlower(base, a, s.size)
      continue
    }
    const radius = hollow || lungwort || paris ? .008 : sorrel ? .004 : .0058
    for (let j = 0; j < 10; j++) stem(stemAt(j / 10), stemAt((j + 1) / 10), radius * (1 - j * .041))
    if (pea || hollow) raceme(stemAt, a)
    else if (lungwort) {
      cyme(stemAt(1), a)
      const branch = at(stemAt(.819), a + PI, .117, .104)
      stem(stemAt(.819), branch, .005)
      cyme(branch, a + PI)
    } else if (violet) violetFlower(stemAt(1), a, s.size * vary(), tint(tips, vary()))
    else {
      for (let j = 0; j < (anemone && i % 2 ? 2 : 1); j++) {
        const dir = ray(a + PI * j)
        const base = j ? at(stemAt(.726), a + PI, .159, .16) : stemAt(1)
        if (j) stem(stemAt(.726), base)
        const axis = offset(up, dir, paris ? .17 : .59 + .91 * rng()).normalize()
        const r = s.size * vary()
        focus(offset(base, axis, r * (vinca ? .78 : .23)), axis, 1.26 * r)
        star(base, axis, r, tint(tips, vary()))
      }
    }
  }
  return { count, bloomFocus }
}
