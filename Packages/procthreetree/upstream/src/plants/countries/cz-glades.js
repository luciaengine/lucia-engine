import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1827, 'Carthusian Pink', 'Dianthus carthusianorum', 'Glades and banks',
    'dry grassland bank sunny', 'flower perennial pink clustered narrow',
    'Tight heads of toothed pink flowers sit in dark papery bracts above grasslike tufts.',
    flower(.47,.36,'#668340','#ed45ae','carthusian',5,.021,'#8c2753',7,.205,.004,.929)),
  plant(1828, 'Maiden Pink', 'Dianthus deltoides', 'Glades and banks',
    'dry grassland meadow bank', 'flower perennial pink spotted spreading',
    'A crimson ring and pale flecks mark the five fringed petals on each slender fork.',
    flower(.235,.61,'#527538','#f43b88','maiden',5,.039,'#870c3c',7,.131,.007,.904)),
  plant(1829, 'Meadow Cranesbill', 'Geranium pratense', 'Glades and banks',
    'meadow verge stream bank', 'flower perennial blue violet palmate',
    'Paired blue-violet flowers with pale centres rise above deeply cut seven-lobed leaves.',
    flower(.56,.54,'#467237','#8276e8','cranesbill',5,.037,'#322050',4,.128,.052,.929)),
  plant(1830, 'Herb Robert', 'Geranium robertianum', 'Glades and banks',
    'woodland shade hedge rocky', 'flower annual pink lobed spreading',
    'Red forked stems carry divided leaves and small pink flowers streaked with white.',
    flower(.305,.74,'#578537','#f66fac','robert',5,.026,'#8d3551',4,.132,.048,.936)),
  plant(1831, 'Creeping Buttercup', 'Ranunculus repens', 'Glades and banks',
    'damp meadow ditch pasture', 'flower perennial yellow creeping trifoliate',
    'Golden cups branch above runners with three lobed leaflets, the middle one stalked.',
    flower(.254,.91,'#4b7d31','#ffd313','repens',5,.05,'#db8f08',5,.147,.075,.935)),
  plant(1832, 'Creeping Cinquefoil', 'Potentilla reptans', 'Glades and banks',
    'grassland verge bank roadside', 'flower perennial yellow creeping palmate',
    'Five toothed leaflets fan out at runner nodes below solitary notched yellow blooms.',
    flower(.147,1.09,'#477334','#ffdf1c','cinquefoil',5,.082,'#e88d0d',6,.235,.064,.894)),
  plant(1833, 'Common Columbine', 'Aquilegia vulgaris', 'Glades and banks',
    'woodland edge glade meadow', 'flower perennial violet nodding spurred',
    'Five hooked spurs curl back from nodding violet flowers above tiers of rounded leaflets.',
    flower(.623,.473,'#488168','#6950bb','columbine',5,.035,'#ffce50',3,.073,.055,.894)),
  plant(1834, 'Small Pasque Flower', 'Pulsatilla pratensis', 'Glades and banks',
    'dry grassland sandy sunny', 'flower perennial purple hairy nodding',
    'Dark drooping bells turn out at the rim above a ruff of finely divided bracts.',
    flower(.191,.586,'#708944','#563556','pratensis',6,.079,'#ffbd2c',4,.309,.076,.819)),
  plant(1835, 'Meadow Saxifrage', 'Saxifraga granulata', 'Glades and banks',
    'meadow grassland bank verge', 'flower perennial white spring rosette',
    'Scalloped kidney-shaped leaves form a low rosette beneath loose sprays of white cups.',
    flower(.288,.401,'#578136','#fffefa','granulata',5,.034,'#efb635',4,.053,.063,.946)),
  plant(1836, 'Cypress Spurge', 'Euphorbia cyparissias', 'Glades and banks',
    'dry grassland verge rocky', 'flower perennial yellow green narrow',
    'Paired chartreuse bracts cap the forked rays above dense sprays of narrow leaves.',
    flower(.27,.54,'#609267','#d5eb49','cyparissias',10,.022,'#ffc524',5,.099,.006,.817)),
].map((record) => ({ ...record, draw }))

const { sin, cos, PI, abs } = Math
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = PI * (3 - Math.sqrt(5))
const at = (base, dir, reach, lift = 0) => base.clone().addScaledVector(dir, reach).addScaledVector(up, lift)
const tint = (colour, light) => colour.clone().multiplyScalar(light)

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const cluster = s.form === 'carthusian'
  const pink = cluster || s.form === 'maiden'
  const robert = s.form === 'robert'
  const geranium = robert || s.form === 'cranesbill'
  const cinquefoil = s.form === 'cinquefoil'
  const runner = cinquefoil || s.form === 'repens'
  const columbine = s.form === 'columbine'
  const pasque = s.form === 'pratensis'
  const saxifrage = s.form === 'granulata'
  const spurge = s.form === 'cyparissias'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const dry = stage === 'dry' || stage === 'ripe'
  const faded = stage === 'faded'
  const straw = new Color('#c6a46c')
  const fade = dry ? .94 : faded ? .39 : 0
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stem = robert ? new Color('#983c34').lerp(straw, fade) : leaf.clone().lerp(new Color('#bcb876'), .32)
  const tips = new Color(p.tips).lerp(spurge && faded ? new Color('#df7054') : straw, fade)
  const core = new Color(s.core).lerp(straw, fade)
  const silk = new Color('#eee6d7')
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.3 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (amount = .52) => 1 + (rng() - .5) * amount * p.variation
  // A stalk should still span one texel in a half-resolution atlas view.
  const line = batch.geometry ? 0 : Math.max(.91, 2.48 * s.spread) / p.resolution
  const stalk = (from, to, r, end = .76 * r) => tube(from, to, Math.max(line, r), Math.max(line, end), stem, 5)
  const radius = Math.max(s.size, line * 1.88)
  let bloomFocus, best = -Infinity
  function focus(base, axis, r) {
    const score = base.y + .26 * (base.x * axis.x + base.z * axis.z)
    if (score > best) {
      best = score
      bloomFocus = [...base.clone().multiplyScalar(p.height), r * p.height, ...axis]
    }
  }

  // Row-local indexing also fits the rolling vertex buffer of projectedAtlas.
  function sheet(rows, cols, panel, sample) {
    for (let j = 0; j <= rows; j++) {
      for (let i = 0; i <= cols; i++) {
        const u = i / cols, t = j / rows
        const [point, shade] = sample(2 * u - 1, t, i, j)
        batch.vertex(point.multiplyScalar(p.height), up, .514 + .25 * panel + .222 * u, .514 + .222 * t, shade)
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }

  // A scalloped fan for kidney leaves, ternate leaflets and palmate blades.
  function fan(base, angle, scale, rise, lobes, arc, cut, colour) {
    const dir = radial(angle), side = radial(angle + PI / 2)
    const tilt = .45 * sin(7 * angle)
    const steps = geranium && !robert ? 12 : runner || (robert && scale > .55) ? 8 : 6
    sheet(scale > .65 ? 4 : 3, lobes * steps, 0, (x, t, i) => {
      const a = x * arc
      const wave = cos(x * PI * lobes)
      const sinus = ((1 - wave) * .5) ** 2
      const tooth = geranium || runner ? .085 * (i % 2) + .15 * (i % (steps / 2) === steps / 4) : 0
      const reach = scale * (.012 + t) * (1 - cut * sinus - tooth) * (1 - .26 * x ** 6)
      const y = s.bladeLength * reach * (cos(a) + .17 * sin(a) ** 2)
      const width = s.bladeWidth * (robert ? 1.26 : geranium ? 2.36 : 1)
      const z = width * reach * sin(a)
      const point = at(base, dir, y, rise * y + z * tilt).addScaledVector(side, z)
      point.y += s.bladeLength * scale * (.17 * sin(PI * t) + .067 * t * wave)
      return [point, tint(colour, .74 + .29 * t + .13 * wave + (i % steps === steps / 2 ? .24 : 0))]
    })
  }

  function foliage(base, angle, scale, rise) {
    const length = scale * s.bladeLength
    const colour = tint(leaf, vary(1.19))
    if (robert) colour.lerp(stem, .11 * (1 + sin(4 * angle)) ** 2)
    const dir = radial(angle)
    const petiole = length * (saxifrage ? 1.48 : columbine ? 1.65 : .86)
    const joint = at(base, dir, petiole, petiole * rise)
    stalk(base, joint, .0027 * scale)
    if (saxifrage) return fan(joint, angle, scale, .13, 9, 2.65, .18, colour)
    if (geranium && !robert) return fan(joint, angle, scale, .06, 7, 2.77, .8, colour)
    if (cinquefoil) {
      for (let j = -2; j <= 2; j++) {
        const size = scale * (1 - .062 * j * j)
        blade(joint, up, radial(angle + j * 1.03), size * s.bladeLength, size * s.bladeWidth,
          length * (.06 + .12 * j), length * .14, colour,
          { shape: .53, flare: .74, serration: .24, rows: 14, cols: 2, torsion: j * .34 })
      }
      return
    }
    // Buttercup has a long-stalked middle leaflet. Columbine branches
    // again, giving the lower leaves three groups of three leaflets.
    for (let k = -1; k <= 1; k++) {
      const a = angle + k * (robert ? 1.73 : 1.32)
      const reach = length * (columbine ? 1.13 : k ? .156 : .47)
      const fork = at(joint, radial(a), reach, reach * (.11 + .13 * k))
      stalk(joint, fork, scale * .0019)
      if (columbine) {
        for (let j = -1; j <= 1; j++) {
          const b = a + j * 1.17
          const end = at(fork, radial(b), length * .25)
          stalk(fork, end, scale * .0013)
          fan(end, b, scale * .69, .15 * j, 3, 2.03, .35, colour)
        }
      } else {
        fan(fork, a, scale * (k ? .83 : 1), .24 * k, robert ? 5 : 3, 1.59, robert ? .66 : .43, colour)
      }
    }
  }

  function anthers(base, axis, around, r, n, lift, spread) {
    for (let k = 0; k < n; k++) {
      const end = at(base, axis, r * (lift + .055 * (k % 3)))
        .addScaledVector(around(k * turn), spread * r * (1 - .26 * (k % 2)))
      tube(base, end, r * .018, r * .012, runner ? tips : silk, 3)
      bead(end, axis, .032 * r, .065 * r, core, 5, 3)
    }
  }

  // Clawed, serrate limbs on the pinks, radial veins on the geraniums,
  // and rounded, cupped or heart-shaped petals on the yellow runners.
  function bloom(base, angle, rise, closed = false) {
    const axis = radial(angle).addScaledVector(up, rise).normalize()
    const around = frame(axis)
    const r = radius * vary(.34)
    const colour = tint(tips, vary(.45))
    const mouth = at(base, axis, pink ? r * 1.21 : 0)
    if (!closed) focus(mouth, axis, (cluster ? 2.51 : 1.46) * r)
    if (pink) {
      const husk = cluster ? new Color('#703942').lerp(straw, fade) : stem
      tube(base, mouth, .186 * r, .139 * r, husk, 8)
      for (let j = 0; j < 5; j++) {
        blade(base, axis, around(j * 2 * PI / 5), .3 * r, .159 * r, r * (cluster ? 1.15 : .68), -.13 * r,
          husk, { rows: 5, cols: 2, tipColour: cluster ? tint(straw, .52) : leaf })
      }
    } else {
      const sepals = cinquefoil ? 10 : 5
      const cup = at(base, axis, -.23 * r)
      bead(cup, axis, .19 * r, .26 * r, stem, 6, 3)
      for (let j = 0; j < sepals; j++) {
        blade(cup, axis, around(j * 2 * PI / sepals + PI / 5), r * (closed || buds ? .23 : .62),
          .16 * r, r * (closed || buds ? .91 : .24), -.084 * r, leaf, { rows: 4, cols: 2, flare: -.55 })
      }
    }
    if (closed || buds || dry) {
      bead(at(mouth, axis, .27 * r), axis, .236 * r, .41 * r, dry ? straw : colour, 7, 4, 'ribbed')
      if (dry && geranium) tube(mouth, at(mouth, axis, r * 1.83), .11 * r, .017 * r, stem)
      return
    }
    const lift = saxifrage ? .71 : runner && !cinquefoil ? .48 : robert ? .35 : .17
    const width = robert ? .306 : pink ? .474 : saxifrage ? .453 : .523
    for (let j = 0; j < s.count; j++) {
      const a = j * 2 * PI / s.count + .025 * cos(angle + j * turn)
      const dir = around(a), side = around(a + PI / 2)
      const size = 1 + .05 * sin(3 * a + angle)
      sheet(pink ? 8 : 6, pink ? 14 : 10, 1, (x, t, i, row) => {
        const edge = pink ? .216 * x * x + (i % 2) * (.105 + .03 * cos(7 * x)) : .353 * x * x
        const notch = cinquefoil ? .224 * (1 - abs(x)) ** 2 : 0
        const reach = t * (size - (edge + notch) * t ** 3)
        const span = width * x * (.025 + t * (1.32 - .47 * t ** 3))
        const point = at(mouth, dir, r * reach).addScaledVector(side, r * span)
        point.addScaledVector(axis, r * t * (lift + .13 * x * x + .033 * cos(a + 9 * x)
          + .083 * sin(PI * t + a) + .056 * x - (faded ? .57 * t : 0)))
        const shade = tint(colour, .61 + .47 * t + .115 * cos(16 * x) - .16 * x ** 2)
        if (pink) {
          shade.lerp(silk, .62 * (1 - t) ** 4)
          if (!cluster && row === 3) shade.lerp(core, .96)
          if (!cluster && row === 4 + (i + j) % 2 && i % 3 === 1) shade.lerp(silk, .86)
        } else if (geranium || saxifrage) {
          const vein = i % 3 === 2
          shade.lerp(silk, robert && vein ? 1 - t ** 2 : (1 - t) ** 2)
          if (!robert && vein) shade.lerp(saxifrage ? leaf : core, .68 * (1 - t))
        } else {
          shade.lerp(core, .85 * (1 - t) ** 2)
          if (!cinquefoil && row === 4) shade.lerp(silk, .23 * (1 - x * x))
        }
        return [point, shade]
      })
    }
    bead(mouth, axis, .147 * r, .243 * r, runner || saxifrage ? stem : silk, 9, 5, 'ribbed')
    anthers(mouth, axis, around, r, runner ? 18 : 10, runner ? .22 : .33, runner ? .32 : .234)
  }

  // Continue each inner petal into a hollow, tapering spur. The tip
  // bends through half a circle behind the outer whorl of five sepals.
  function spur(base, axis, dir, side, r, colour) {
    sheet(12, 8, 1, (x, t) => {
      const bend = PI * Math.max(0, (t - .68) / .32)
      const reach = 1.13 - 3.04 * Math.min(t, .68) - .18 * sin(bend)
      const width = .031 + .286 * (1 - t) ** 1.28
      const a = x * PI
      const center = .305 + .094 * (1 - t) + .167 * (1 - cos(bend))
      const point = at(base, axis, r * (reach + width * cos(a) * sin(bend)))
        .addScaledVector(dir, r * (center + width * cos(a) * cos(bend)))
        .addScaledVector(side, r * width * sin(a))
      const shade = tint(colour, .72 + .18 * cos(4 * a) + .26 * t)
      return [point, shade.lerp(silk, .57 * (1 - t) ** 9)]
    })
  }

  function bell(base, angle, closed) {
    const axis = radial(angle).addScaledVector(up, -1.07 * vary(1.5)).normalize()
    const around = frame(axis)
    const r = radius * vary(.31)
    const colour = tint(tips, vary(.62))
    const direction = dry ? up : axis
    if (!closed) focus(at(base, direction, .36 * r), radial(angle).addScaledVector(up, -.12).normalize(), r * 1.59)
    if (dry || buds || closed) {
      const head = at(base, direction, .61 * r)
      bead(head, direction, r * .4, r * .68, dry ? straw : colour, 10, 6, 'ribbed')
      if (dry && pasque) {
        for (let j = 0; j < 38; j++) {
          const ray = radial(j * turn)
          blade(head, up, ray, r * 1.03 * sin(j * .041), .034 * r, r * (1.75 - j * .036),
            .37 * r, silk, { rows: 5, cols: 1, torsion: j })
        }
      }
      return
    }
    for (let j = 0; j < s.count; j++) {
      const a = 2 * PI * j / s.count
      const dir = around(a), side = around(a + PI / 2)
      if (columbine) {
        spur(base, axis, dir, side, r, colour)
        blade(base, axis, around(a + PI / 5), 1.12 * r, .42 * r, r * (.75 + .21 * sin(a)),
          -.27 * r, tint(colour, 1.19), { panel: 1, rows: 9, shape: .84, ripple: .051, torsion: .3 * sin(a) })
      } else {
        // The six overlapping tepals turn out only at the ends.
        sheet(9, 6, 1, (x, t, i) => {
          const width = .425 * x * (.05 + sin(PI * t) ** .57)
          const reach = .088 + .48 * sin(t * 2.12) + .39 * t ** 8 - .14 * x * x * sin(PI * t)
          const point = at(base, axis, r * (1.57 * t - .24 * t ** 9))
            .addScaledVector(dir, r * (reach + .038 * (j % 2))).addScaledVector(side, r * width)
          const shade = tint(colour, .62 + .52 * t + .19 * cos(8 * x))
          return [point, shade.lerp(silk, (i % 3 ? .019 : .19) * (1 - t))]
        })
        for (let k = 1; k <= 16; k++) {
          const t = k / 21
          const ray = around(a + .36 * sin(turn * k))
          const start = at(base, axis, r * 1.57 * t).addScaledVector(ray, r * (.086 + .48 * sin(t * 2.12)))
          blade(start, ray, axis, .149 * r, .008 * r, .079 * r, .03 * r, silk, { rows: 2, cols: 1 })
        }
      }
    }
    const centre = at(base, axis, r * (pasque ? .51 : .81))
    tube(base, centre, .11 * r, .14 * r, stem)
    anthers(centre, axis, around, r, 23, .46, .31)
  }

  function ruff(base, angle, length, width, rise) {
    const dir = radial(angle)
    const end = at(base, dir, length, rise)
    stalk(base, end, .0034)
    for (let j = 0; j < 5; j++) {
      const start = base.clone().lerp(end, .23 + .14 * j)
      for (const sign of [-1, 1]) {
        const side = radial(angle + sign * (.79 - .076 * j))
        const reach = width * (1.26 - .14 * j)
        for (let k = -1; k <= 1; k++) {
          const ray = side.clone().applyAxisAngle(up, .28 * k)
          blade(start, up, ray, reach, .0067, rise * .23, .013, leaf,
            { rows: 4, cols: 2, shape: .64, torsion: k * .56 })
        }
      }
    }
  }

  function nodding(top, angle, closed = false) {
    // Fruiting stalks straighten as the seed head matures.
    if (dry) return bell(top, angle, closed)
    const dir = radial(angle)
    const reach = radius * (pasque ? 1.67 : 2.43)
    let previous = top
    for (let j = 1; j <= 7; j++) {
      const t = j / 7
      const next = at(top, dir, reach * (.5 - .5 * cos(t * PI)), reach * (.76 * t + .383 * sin(PI * t)))
      stalk(previous, next, pasque ? .008 : .0028)
      if (pasque) {
        for (let k = 0; k < 10; k++) {
          const start = previous.clone().lerp(next, k / 10)
          const hair = radial(k * turn)
          blade(start, up, hair, .016, .0011, .014, .005, silk, { rows: 2, cols: 1 })
        }
      }
      previous = next
    }
    bell(previous, angle, closed)
  }

  function spurgeHead(top, angle) {
    focus(at(top, up, .115), radial(angle).add(up).normalize(), .165)
    const r = radius
    // A whorl of narrow rays, each forking between paired yellow bracts.
    for (let j = 0; j < s.count; j++) {
      const a = angle + 2 * PI * j / s.count
      const reach = .114 * vary(.88)
      const fork = at(top, radial(a), reach, .078 * vary(.92))
      stalk(top, fork, .0022)
      blade(top, up, radial(a), .123, .016, .026, .016, leaf, { rows: 5, cols: 2 })
      for (const sign of [-1, 1]) {
        const b = a + sign * 1.19
        blade(fork, up, radial(b), r * 1.42, r * .72, r * .57, -.24 * r, tips, { rows: 5, cols: 2 })
        const end = at(fork, radial(b), .022, .037)
        stalk(fork, end, .0015)
        for (const side of [-1, 1]) {
          blade(end, up, radial(b + side * PI / 2), r * (buds ? .56 : 1.13), r * .83,
            r * (buds ? 1.02 : .59), -.21 * r, tint(tips, 1.19),
            { rows: 5, cols: 4, shape: .42, flare: -.57, fold: .34 })
        }
        const cup = at(end, up, .24 * r)
        bead(cup, up, .412 * r, .47 * r, stem, 6, 3)
        if (!buds && !dry) {
          for (let k = 0; k < 4; k++) {
            const gland = at(cup, radial(b + k * PI / 2), .39 * r, .26 * r)
            bead(gland, up, .173 * r, .129 * r, core, 4, 2)
          }
        }
      }
    }
  }

  function spray(top, angle) {
    if (spurge) return spurgeHead(top, angle)
    if (pasque || columbine) return nodding(top, angle)
    if (runner || (pink && !cluster)) return bloom(top, angle, 1.54)
    if (cluster) {
      const bract = new Color('#532b35').lerp(straw, fade)
      for (let j = 0; j < 9; j++) {
        blade(top, up, radial(angle + j * turn), .026, .008, .037, -.009, bract,
          { rows: 5, cols: 2, flare: -.65, tipColour: tint(straw, .49) })
      }
    }
    const n = cluster ? 6 : saxifrage ? 4 : 2
    for (let j = 0; j < n; j++) {
      const a = angle + j * (geranium ? PI : turn)
      const reach = radius * (cluster ? .32 * Math.sqrt(j) : saxifrage ? .87 * j : 1.17)
      const lift = cluster ? .7 : saxifrage ? 1.26 - .29 * j : 1.25
      const end = at(top, radial(a), reach, radius * lift * vary())
      stalk(top, end, .0019)
      const closed = cluster ? j >= 3 : j && (saxifrage ? j === 3 : sin(angle * 3) < 0)
      bloom(end, a, (cluster ? 2.84 / (1 + j) : .94) * vary(1.84), closed)
    }
  }

  const phase = rng() * 2 * PI
  const drift = p.variant === 'windswept' ? p.spread * .17 : 0
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + rng() * .43
    const dir = radial(a)
    const spread = p.spread * Math.sqrt((i + .16) / count)
    const height = s.stature * (i ? .641 + .34 * rng() : 1)
    const root = dir.clone().multiplyScalar(spread * (runner ? .48 : .087))
    const bow = radial(a + PI / 2).multiplyScalar((rng() - .5) * .136)
    const reach = spread * (runner ? .091 : robert || pink ? .56 : .45)
    const point = (t) => {
      const node = at(root, dir, reach * (t + .21 * sin(t * PI)), height * t)
      node.addScaledVector(bow, sin(PI * t))
      node.x += p.lean * node.y + drift * t * t
      return node
    }
    if (runner) {
      const middle = root.clone().multiplyScalar(.51).addScaledVector(bow, 1)
      middle.y = .026
      stalk(new Vector3(), middle, .006)
      stalk(middle, root, .005)
      foliage(middle, a + PI / 2, .74, .91)
    }
    if (geranium) foliage(root, a, 1.05, .85)
    if (pink || runner || saxifrage || columbine || pasque) {
      const number = pink ? 7 : saxifrage ? 6 : 3
      for (let j = 0; j < number; j++) {
        const angle = a + j * turn
        const scale = vary(.85)
        if (pink) {
          blade(root, up, radial(angle), s.bladeLength * scale, s.bladeWidth, .044 + .18 * rng(),
            .062, leaf, { rows: 7, cols: 2, torsion: sin(angle) })
        } else if (pasque) ruff(root, angle, scale * s.bladeLength, s.bladeWidth, .114 + rng() * .24)
        else foliage(root, angle, scale, .44 + rng() * (runner ? 1.16 : .73))
      }
    }
    const nodes = spurge ? 14 : 6
    const girth = pasque ? .009 : pink ? .0031 : .0056
    let previous = root
    for (let j = 1; j <= nodes; j++) {
      const t = j === nodes ? 1 : (j + .43 * (rng() - .5)) / nodes
      const joint = point(t)
      const angle = a + j * (pink || geranium ? PI / 2 : turn)
      const scale = (1 - t * .72) * vary()
      const width = girth * (1 - .56 * t)
      stalk(previous, joint, width, width * .94)
      if (spurge) {
        for (let k = 0; k < 4; k++) {
          const base = previous.clone().lerp(joint, .25 * (1 + k))
          blade(base, up, radial(a + (j * 4 + k) * turn), s.bladeLength * vary(), s.bladeWidth * vary(),
            .083 * t, .017, tint(leaf, vary(.92)), { rows: 5, cols: 2, torsion: k * .37 })
        }
        if (j === 6 || j === 9) {
          const side = radial(angle)
          const tip = at(joint, side, .134, .17)
          stalk(joint, tip, .003)
          for (let k = 0; k < 18; k++) {
            const origin = joint.clone().lerp(tip, k / 18)
            blade(origin, up, radial(angle + k * turn), .059, .004, .071, .012, leaf, { rows: 4, cols: 2 })
          }
        }
      }
      previous = joint
      if (j === nodes) break
      if (pink || (geranium && j !== 4)) {
        for (const b of [angle, angle + PI]) {
          if (pink) {
            blade(joint, up, radial(b), s.bladeLength * scale * .65, s.bladeWidth * scale,
              .102 * scale, .022, leaf, { rows: 6, cols: 2, torsion: sin(b) })
          } else foliage(joint, b, scale, .26 + rng() * .48)
        }
      } else if (pasque && j === 5) {
        for (let k = 0; k < 4; k++) ruff(joint, a + k * PI / 2, .139, .054, .14)
      } else if ((saxifrage || columbine || s.form === 'repens') && j < 4) {
        foliage(joint, angle, scale * .77, .52)
      }
      if (cluster || cinquefoil || spurge || pasque || j < 3 || j > 4) continue
      const end = at(joint, radial(angle), p.spread * .225 * vary(), height * (.23 + .146 * rng()))
      const elbow = joint.clone().lerp(end, .54).addScaledVector(radial(angle), .024 * sin(angle + a))
      stalk(joint, elbow, .0031)
      stalk(elbow, end, .0023)
      if (geranium) foliage(elbow, angle + PI / 2, .45, .53)
      if (columbine) nodding(end, angle, j === 3 && i % 2 === 1)
      else if (geranium) spray(end, angle)
      else bloom(end, angle, .48 + rng() * 1.31, j === 3 && i % 2 === 1)
    }
    spray(previous, a)
  }
  return { count, bloomFocus }
}
