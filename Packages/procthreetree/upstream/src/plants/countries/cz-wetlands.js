import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { grass, plant } from './recipe.js'

const region = 'Sedges and rushes'

// prettier-ignore
export const plants = [
  plant(1777, 'Bohemian Sedge', 'Carex bohemica', region,
    'wetland pond mud shore ditch', 'grass sedge annual tufted yellow green',
    'Several long leaflike bracts radiate from beneath each prickly yellow-green ball of spikelets.',
    grass(.267,.72,'#8aaa39','#c0bf3f','digits',86,.0051,.52,.143,8,.084)),
  plant(1778, 'Slender Tufted-Sedge', 'Carex acuta', region,
    'wetland marsh fen riverbank meadow', 'grass sedge perennial upright dark spikes',
    'Slender dark male spikes stand above longer, thicker female spikes with a long green bract at the lowest one.',
    grass(1.09,.386,'#55873d','#503327','spike',133,.004,.76,.102,8,.24)),
  plant(1779, 'Greater Tussock-Sedge', 'Carex paniculata', region,
    'wetland marsh fen swamp woodland', 'grass sedge perennial arching brown tufted',
    'A skirt of old leaves surrounds the high tussock, with short branches of bronze spikelets among the arching blades.',
    grass(1.17,.68,'#57782e','#996233','brush',295,.0039,.855,.326,13,.097)),
  plant(1780, "Hare's-Tail Cottongrass", 'Eriophorum vaginatum', region,
    'wetland bog peat acid moorland', 'grass sedge perennial tufted white fine',
    'Each stem has a swollen upper sheath and ends in a single upright tuft of white seed hairs.',
    grass(.524,.491,'#728434','#fffcf4','silk',244,.0027,.562,.136,13,.081)),
  plant(1781, 'Wood Club-Rush', 'Scirpus sylvaticus', region,
    'wetland woodland marsh streambank meadow', 'grass sedge perennial broad green branching',
    'Broad folded leaves climb the stem to a spreading spray of repeatedly forked rays tipped with grey-green spikelets.',
    grass(.878,.548,'#569231','#647555','forked',46,.0101,.601,.109,5,.173)),
  plant(1782, 'White Wood-Rush', 'Luzula luzuloides', region,
    'woodland forest acid shade', 'grass rush perennial white hairy clusters',
    'Fine hairs fringe the flat leaves below small ivory flower clusters on ascending branches.',
    grass(.553,.515,'#6d943c','#fff1c9','fine',89,.0061,.424,.107,7,.159)),
  plant(1783, 'Compact Rush', 'Juncus conglomeratus', region,
    'wetland damp meadow pasture bog ditch', 'grass rush perennial tufted upright brown',
    'A tight chestnut cluster sits to one side of each flowering stem where a pointed green bract continues upwards.',
    grass(.816,.47,'#86a14b','#864221','matRush',107,.0021,.805,.087,21,.193)),
  plant(1784, 'Reed Canary-Grass', 'Phalaris arundinacea', region,
    'wetland riverbank marsh floodplain ditch', 'grass perennial tall broad upright purple',
    'Broad ribbons alternate up stiff canes beneath a narrow panicle of crowded pinkish green branches.',
    grass(1.748,.346,'#639551','#ad7279','fan',39,.0062,.397,.098,7,.117)),
  plant(1785, 'Velvet Bent', 'Agrostis canina', region,
    'wetland acid bog meadow pasture', 'grass perennial creeping fine airy purple',
    'Low runners carry bristle-like leaves beneath a haze of tiny purple spikelets on fine spreading branches.',
    grass(.421,.633,'#7e9d39','#903761','cloud',237,.0025,.245,.055,11,.284)),
  plant(1786, 'Marsh Meadow-Grass', 'Poa palustris', region,
    'wetland marsh riverbank meadow ditch', 'grass perennial spreading loose golden',
    'Loose tiers of wavy branches end in small flattened spikelets with golden tips above dark flat leaves.',
    grass(.846,.459,'#497a40','#997540','drooping',114,.0035,.37,.096,8,.307)),
].map((record) => ({ ...record, recipe: { ...record.recipe, tuft: true }, draw }))

const up = new Vector3(0, 1, 0)
const ray = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const offset = (base, dir, reach, rise = 0) =>
  base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)
const tint = (colour, factor) => colour.clone().multiplyScalar(factor)

function draw(p, s, batch, rng) {
  if (!p.density) return { count: 0, bloomFocus: null }
  const bohemian = s.form === 'digits', slender = s.form === 'spike'
  const tussock = s.form === 'brush', cotton = s.form === 'silk'
  const club = s.form === 'forked', wood = s.form === 'fine', rush = s.form === 'matRush'
  const reed = s.form === 'fan', bent = s.form === 'cloud', marsh = s.form === 'drooping'
  const stage = p.farmStage ?? p.variant
  const closed = stage === 'buds' || stage === 'young'
  const fade = stage === 'dry' ? .93 : stage === 'faded' ? .48 : 0
  const density = p.density * (p.variant === 'sparse' ? .45 : 1)
  const lush = p.variant === 'lush'
  const count = Math.ceil(s.count * density * (lush ? 1.29 : 1))
  const heads = Math.ceil(s.heads * density * (lush ? .37 : p.variant === 'seeded' ? 1.52 : 1))
  const straw = new Color('#be9759')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stalk = leaf.clone().lerp(new Color('#c6bb74'), rush ? .09 : .28)
  const tips = closed ? stalk : new Color(p.tips).lerp(new Color('#dcbc8a'), fade)
  const husk = new Color(rush ? '#75664a' : tussock ? '#66563f' : '#794629').lerp(straw, fade * .58)
  const pale = new Color('#ffe1a0').lerp(stalk, closed ? .83 : .18)
  const vary = (scale = 1) => 1 + (rng() - .5) * scale * p.variation
  const phase = rng() * Math.PI * 2
  const wind = p.lean + (p.variant === 'windswept' ? .32 * p.spread : 0)
  const height = p.height * (batch.geometry && p.variant === 'short' ? .58 : 1)
  // The four projected tiles each have half the atlas resolution. Keep a
  // continuous hairline on the card without inflating the close-up mesh.
  const line = batch.geometry ? 0 : 2.24 * s.spread / p.resolution
  const { blade, tube, bead, strip } = surfaces(batch, { ...p, height })
  const stem = (from, to, radius, tip, colour = stalk, sides = 4, even = false) =>
    tube(from, to, Math.max(line, radius), Math.max(line, tip), colour, sides, even)

  function ribbon(base, a, reach, rise, arch, width, colour) {
    const dir = ray(a).multiplyScalar(reach)
    dir.x += wind * rise
    const length = dir.length()
    dir.normalize()
    const half = Math.max(width, line * .9)
    const twist = (rng() - .5) * (wood ? .28 : 1.54)
    blade(base, up, dir, length, half, rise, arch, colour, {
      rows: bent ? 7 : 11, cols: reed || club ? 4 : 2, fold: club ? .76 : bent || cotton ? .57 : .29,
      shape: reed || marsh || club ? .21 : .39, flare: marsh ? -.13 : -.61,
      ripple: .079, phase: a, torsion: twist,
    })
    if (wood && batch.geometry) {
      const edge = dir.clone().cross(up)
      for (let j = 1; j <= 8; j++) {
        const t = j / 11
        const mid = offset(base, dir, length * t, rise * t + arch * 4 * t * (1 - t))
        const side = (j % 2 ? -1 : 1) * half * Math.sin(Math.PI * t) ** .39 * (1.21 - .61 * t)
        const start = offset(mid, edge, side * .86, .21 * half + side * Math.sin(twist * t * t))
        tube(start, offset(start, edge, side, .013), .00036, .00005, pale, 3)
      }
    }
  }

  // Rush shoots are round and bladeless. The brown basal sheaths persist
  // around both sterile shoots and flowering stems.
  function rushStem(root, end, colour, fertile) {
    const sheath = .13 + .21 * rng()
    const girth = s.size * vary(.75)
    const bend = new Vector3(root.x - end.x + wind * end.y, 0, root.z - end.z).multiplyScalar(.23)
    const at = t => offset(root.clone().lerp(end, t), bend, 4 * t * (1 - t))
    const radius = t => girth * (1 - (fertile ? .14 : .94) * (t / 5) ** 3)
    let prev = at(sheath)
    stem(root, prev, girth * 1.37, girth * 1.07, tint(husk, .53 + .79 * sheath), 5)
    for (let k = 1; k <= 5; k++) {
      const next = at(sheath + k / 5 * (1 - sheath))
      stem(prev, next, radius(k - 1), radius(k), colour, 6, true)
      prev = next
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + i * turn
    const outer = Math.sqrt((i + rng()) / count)
    const age = outer ** 2.6
    // Shorten the outer runners in projection: crossing two ground-level
    // strips at mobile resolution otherwise produces a solid horizontal bar.
    const mat = bent && !batch.geometry
    const root = ray(a).multiplyScalar(p.spread * outer * (mat ? .31 : reed || bent ? .439 : .18))
    const reach = p.spread * (.039 + outer ** 1.6 * (.29 + .46 * rng())) * (mat ? .39 : reed || bent ? .57 : 1)
    const rise = s.rise * (.65 + .41 * rng()) * (1 - age * (rush || slender || mat ? .43 : .96))
    const colour = tint(leaf, vary(1.23))
    if (rush) {
      const tip = offset(root, ray(a), reach, rise)
      tip.x += wind * rise
      rushStem(root, tip, colour, false)
      continue
    }
    if (tussock || cotton) {
      // Old folded blades form a straw skirt below the living fountain.
      if (age > .52 + .16 * rng()) colour.lerp(husk, .27 + age * .54)
      else if (tussock) {
        // Dead roots and leaf bases build a broad fibrous trunk under the crown.
        const foot = root.clone().multiplyScalar(1.15 + .75 * rng())
        root.multiplyScalar(1.45)
        root.y = .19 * (1 - .9 * age) * (.8 + .4 * rng())
        root.x += wind * root.y
        const fibre = husk.clone().lerp(straw, .35 * rng()).multiplyScalar(vary(2.2))
        tube(foot, root, .0085, .006, fibre, 3, true)
        if (i % 2) {
          const out = ray(a + rng() - .5)
          const from = offset(root, out, .012, -.02)
          strip([from, offset(from, out, .035, -.35 * from.y), offset(from, out, .045 + .03 * rng(), -from.y * (.75 + .23 * rng()))],
            [.002, .0045, .0008], out.clone().cross(up), tint(fibre, 1.2))
        }
      }
      if (tussock && age > .52) root.multiplyScalar(1.3).setY(.1 + .07 * rng())
    }
    if (bent && i % 12 === 0) {
      const end = ray(a).multiplyScalar((mat ? .39 : .83) * p.spread)
      stem(new Vector3(), end, .0024, .0013, stalk)
      for (let j = 1; j <= 4; j++)
        ribbon(end.clone().multiplyScalar(j / 4), a + j * turn, .071, .068, .024, s.size, colour)
    }
    // Spent leaves lie down over the trunk and trail to the mud.
    const spent = tussock && age > .46 && i % 6 > 0
    ribbon(root, a + .94 * (rng() - .5), spent ? reach * .5 : reach, spent ? .012 - root.y : tussock ? rise - root.y : rise, s.arch * outer * vary(1.39) * (spent ? .1 + .3 * rng() : 1),
      s.size * vary(.72), colour)
  }

  // A rounded group of outward-facing scales, from the long beaks of
  // C. bohemica to the tight rusty flower heads of J. conglomeratus.
  function globe(base, radius, colour) {
    const n = bohemian ? 94 : 60
    bead(base, up, radius * .63, radius * .69, tint(colour, .66), 7, 4)
    for (let j = 0; j < n; j++) {
      const y = 2 * (j + .5) / n - 1
      const dir = ray(j * turn).multiplyScalar(Math.sqrt(1 - y * y))
      dir.y = y
      const lobes = bohemian ? 1 : .96 + .1 * Math.cos(j * turn * 3) + .12 * y ** 2
      const tip = offset(base, dir, radius * lobes * vary(bohemian ? .61 : .35))
      tube(offset(base, dir, radius * .48), tip, radius * (bohemian ? .13 : .2),
        radius * (bohemian ? .023 : .08), tint(colour, vary()), 3)
    }
  }

  // A loose ball of long silky hairs around a small dark flower head.
  function cottonHead(base, length, axis) {
    const around = frame(axis)
    const center = offset(base, axis, length * .38)
    const white = tint(tips, closed || line ? 1 : 1.5)
    bead(center, axis, length * (closed ? .15 : .33), length * (closed ? .3 : .34), closed ? stalk : tint(white, .86), 8, 5)
    const strands = closed ? 40 : 270
    for (let j = 0; j < strands; j++) {
      const z = 1 - 1.72 * (j + .5) / strands
      const dir = around(j * turn).multiplyScalar(Math.sqrt(1 - z * z)).addScaledVector(axis, z)
      const reach = length * (closed ? .3 : .28 + .27 * rng())
      const root = offset(center, dir, length * .15)
      // Hairs droop a little and spread at the tips, like wet wool drying.
      const middle = offset(root, dir, reach * .55)
      const tip = offset(root, dir, reach, -.1 * reach)
      strip([root, middle, tip], [length * .016, length * .017, length * .002],
        frame(dir)(6.28 * rng()), closed ? stalk : tint(white, vary(.5)))
    }
    for (let j = 0; j < 7; j++) {
      const dir = around(j * turn)
      strip([base, offset(base, dir, length * .13), offset(offset(base, dir, length * .17), axis, length * .16)],
        [length * .02, length * .045, length * .004], around(j * turn + 1.57), husk)
    }
  }

  // Two levels of rays bear either tight grey-green ovoid spikelets or
  // small groups of six-pointed ivory flowers.
  function spray(base, length, a) {
    const n = club ? 10 : 6
    for (let j = 0; j < n; j++) {
      const f = (j + .5) / n
      const angle = a + turn * j
      const reach = length * (club ? .84 : .59) * f * (closed ? .37 : 1)
      const fork = offset(base, ray(angle), reach, length * (.78 - .42 * f) * vary(.66))
      stem(base, fork, .0017, .001, stalk, 3)
      for (let k = 0; k < (club ? 6 : 3); k++) {
        const dir = ray(angle + turn * k)
        const end = offset(fork, dir, length * (.08 + .19 * rng()), length * (.044 + .19 * rng()))
        stem(fork, end, .0009, .0005, stalk, 3)
        for (let m = 0; m < 4; m++) {
          const axis = offset(up, ray(m * turn + k), .36 + m * .53).normalize()
          const shade = tint(tips, vary())
          if (club) {
            const tip = offset(end, axis, .004)
            tube(end, tip, .0013, Math.max(.0025, line), shade, 4)
            tube(tip, offset(tip, axis, .003), Math.max(.0025, line), .0003, shade, 4)
          } else {
            const heart = offset(end, axis, .0051)
            tube(end, heart, .002, Math.max(.0027, line), fade ? husk : pale, 4)
            const around = frame(axis)
            for (let petal = 0; petal < 6; petal++) {
              const point = offset(heart, around(petal * Math.PI / 3), closed ? .001 : .0045)
              tube(heart, offset(point, axis, .003), .0021, .00012, shade, 3)
            }
          }
        }
      }
    }
  }

  function sedgeSpike(base, axis, length, radius, male) {
    const colour = male ? tips : tips.clone().lerp(stalk, slender ? .36 : .12)
    const around = frame(axis)
    stem(base, offset(base, axis, length), radius * .76, radius * .57, colour, 5)
    const n = slender ? 39 : 12
    for (let j = 0; j < n; j++) {
      const node = offset(base, axis, length * j / n)
      const edge = offset(node, around(turn * j), radius * vary(.54))
      const tip = offset(edge, axis, length * (slender ? .063 : .16))
      tube(node, tip, radius * .69, radius * .13, tint(j % 4 ? colour : tips, vary()), 3)
      if (!closed && j % 4 === 0 && (male || !slender))
        tube(tip, offset(tip, axis, .0037), .00056, .00019, pale, 3)
    }
  }

  function sedgeHead(base, axis, length, a) {
    const around = frame(axis)
    const n = slender ? 6 : 14
    stem(base, offset(base, axis, length * .92), .0022, .001)
    for (let j = 0; j < n; j++) {
      const male = slender && j >= 4
      const dir = around(a + j * turn)
      const node = offset(base, axis, length * (j / n) ** .87)
      const slope = slender ? .13 + rng() * .23 : .28 + rng() * .61
      const direction = offset(axis, dir, slope * (1 - j / n)).normalize()
      const size = length * (slender ? (male ? .163 : .27) : .24 - .12 * j / n) * vary(.52)
      sedgeSpike(node, direction, size, male ? .0034 : slender ? .0051 : .0055, male)
      if (tussock && j < 5)
        sedgeSpike(offset(node, direction, size * .46), axis, size * .72, .0041, false)
      if (slender && j < 3)
        ribbon(node, a + j * turn, .12 * vary(), .262 / (j + 1), .037, s.size * .73, leaf)
    }
  }

  function panicle(base, axis, length, a) {
    const around = frame(axis)
    const tiers = reed ? 9 : 6
    const spread = closed ? .07 : reed ? .157 : bent ? .316 : .393
    const rachis = bent ? stalk.clone().lerp(tips, .54) : stalk
    stem(base, offset(base, axis, length * .95), .0014, .00039, rachis)
    for (let j = 0; j < tiers; j++) {
      const t = j / tiers
      const node = offset(base, axis, t * length)
      const branches = marsh ? 4 : 3
      for (let k = 0; k < branches; k++) {
        const angle = a + turn * j + k * 2 * Math.PI / branches + .74 * rng()
        const dir = around(angle)
        const reach = length * spread * (1 - .88 * t) * vary()
        const rise = length * Math.min(1 - t, (reed ? .268 : .31) * vary(1.43))
        const end = offset(node, axis, rise).addScaledVector(dir, reach)
        const joint = node.clone().lerp(end, .49).addScaledVector(axis, reach * (marsh ? -.21 : -.076))
        stem(node, joint, .00079, .00051, rachis, 3)
        stem(joint, end, .00051, .00021, rachis, 3)
        const spikelets = reed ? 7 : 4
        for (let m = 0; m < spikelets; m++) {
          const site = end.clone().lerp(joint, m / (spikelets - 1))
          const side = around(angle + m * turn)
          const direction = offset(axis, side, reed ? .48 : 1.06).normalize()
          const tip = offset(site, direction, (reed ? .0047 : .013) * vary())
          const shade = tint(tips, vary())
          if (marsh) {
            stem(site, tip, .00041, .00024, rachis, 3)
            for (let r = 0; r < 3; r++) {
              const start = offset(tip, direction, r * .0018)
              const point = offset(start, direction, .0041).addScaledVector(side, r % 2 ? -.0019 : .0019)
              tube(start, point, Math.max(.0016, line * .65), .00026, r === 2 ? pale : shade, 3)
            }
          } else if (reed) {
            if (m % 3) shade.lerp(stalk, .58)
            tube(site, tip, Math.max(.0018, line * 1.1), .00031, shade, 4)
          } else {
            const neck = site.clone().lerp(tip, .48)
            stem(site, neck, .00039, .00021, rachis, 3)
            tube(neck, tip, Math.max(.0023, line * 1.2), .00027, shade, 4)
          }
        }
      }
    }
  }

  let bloomFocus
  for (let i = 0; i < heads; i++) {
    const a = phase + turn * i + .37 * rng()
    const dir = ray(a)
    const outer = Math.sqrt(i / heads)
    const root = dir.clone().multiplyScalar(p.spread * outer * (reed || bent ? .38 : slender ? .269 : .139))
    const tall = i ? .69 + rng() * .286 : .963
    const length = s.panicle * vary(.68)
    const rise = tall - length - (bohemian ? .19 : 0)
    const reach = p.spread * outer * (bohemian ? .39 : reed ? .118 : .254) * vary(.97)
    const bend = ray(a + Math.PI / 2).multiplyScalar((rng() - .5) * p.spread * .19)
    const culm = Array.from({ length: 6 }, (_, k) => {
      const t = k / 5
      const point = offset(root, dir, reach * t * (.65 + .35 * t), rise * t)
      point.x += point.y * wind
      return point.addScaledVector(bend, 4 * t * (1 - t))
    })
    // Attach blades and sheaths to the actual segments even on bent stems.
    const at = t => {
      const k = Math.floor(t * 5)
      return culm[k].clone().lerp(culm[k + 1], 5 * t - k)
    }
    const base = culm[5]
    const axis = base.clone().sub(culm[4]).normalize()
    if (!i) {
      const center = rush ? offset(base, dir, .009) : offset(base, axis, length * (bohemian ? .32 : .48))
      bloomFocus = [...center.multiplyScalar(height), (rush ? .034 : length * .71) * height, ...dir]
    }
    if (rush) {
      const colour = tint(leaf, vary())
      rushStem(root, base, colour, true)
      stem(base, offset(base, axis, length), .0026, .00019, colour, 6)
      globe(offset(base, dir, .009), .0125 * vary(), tips.clone().lerp(new Color('#85704a'), .72))
      continue
    }
    const width = bent || marsh ? .0016 : reed || club ? .0041 : .003
    const sides = bohemian || slender || tussock || club ? 3 : 5
    for (let k = 0; k < 5; k++)
      stem(culm[k], culm[k + 1], width * (1 - .09 * k), width * (.91 - .09 * k), stalk, sides)
    if (reed || club || wood || marsh || bent) {
      const nodes = reed ? 6 : club ? 4 : 3
      for (let j = 0; j < nodes; j++) {
        const f = j / nodes
        const node = at(.094 + f * .819 + .064 * rng())
        const size = (1 - f * .47) * vary(.92)
        const angle = a + j * (club ? 2 * Math.PI / 3 : Math.PI) + .41 * rng()
        const span = p.spread * (bent ? .23 : reed ? .54 : .469) * size
        const lift = (club ? .216 : .133) * size * vary(1.48)
        ribbon(node, angle, span, lift, s.arch * size * vary(), s.size, tint(leaf, vary()))
      }
    }
    if (bohemian || club || wood) {
      for (let j = 0; j < (wood ? 1 : 3); j++) {
        const scale = 1 / (1 + j * .72)
        const reach = (wood ? .077 : club ? .24 : .301) * scale * vary()
        ribbon(base, a + j * turn, reach, (wood ? .177 : club ? .083 : .201) * scale * vary(.72),
          .049 * vary(), s.size * .87, leaf)
      }
    }
    if (bohemian) globe(offset(base, axis, length * .32), length * .51, tips)
    else if (cotton) {
      tube(at(.53), at(.68), .0039, .0083, stalk, 6)
      tube(at(.68), at(.717), .0083, .0034, straw, 6)
      cottonHead(base, length, axis)
    } else if (slender || tussock) sedgeHead(base, axis, length, a)
    else if (club || wood) spray(base, length, a)
    else panicle(base, axis, length, a)
  }
  return { count: count + heads, bloomFocus }
}
