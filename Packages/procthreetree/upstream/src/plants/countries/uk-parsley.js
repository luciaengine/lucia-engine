import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1576, 'Orlaya grandiflora', 'Orlaya grandiflora', 'Wildlife farm',
    'sunny garden border chalk grassland', 'flower annual white lace fernlike umbel',
    'Compare the large cleft petals along the lace-like white rim with the tiny flowers in the middle.',
    flower(.84,.39,'#649247','#fffefd','umbel',9,.052,'#bcc976',4,.222,.005,.943)),
  plant(1582, 'Lovage', 'Levisticum officinale', 'Wildlife farm',
    'moist garden border cultivated beds', 'herb perennial yellow green pinnate umbel',
    'Look for broad celery-like leaflets with a few coarse teeth below the rounded yellow-green umbels.',
    flower(2.12,.36,'#568532','#e5e34a','umbel',13,.034,'#e3ad25',3,.292,.038,.959)),
  plant(1599, 'Pignut', 'Conopodium majus', 'Wildlife farm',
    'meadow grassland woodland edge verge', 'flower perennial white feathery umbel',
    'Follow the slender stems from finely divided basal leaves past threadlike upper leaves to small white umbels.',
    flower(.37,.38,'#628b37','#fffef9','umbel',10,.056,'#c2be6d',4,.211,.004,.938)),
  plant(1639, 'Wild Angelica', 'Angelica sylvestris', 'Wildlife farm',
    'damp meadow riverside ditch woodland edge', 'flower white pink domed umbel purple stems',
    'Look for inflated leaf sheaths on purple stems and pale pink domes made of many smaller rounded clusters.',
    flower(1.93,.398,'#547f3b','#fff1f2','umbel',21,.061,'#bc797f',2,.312,.031,.924)),
  plant(1657, 'Cow Parsley', 'Anthriscus sylvestris', 'Wildlife farm',
    'hedgerow roadside verge meadow woodland edge', 'flower white fernlike pinnate umbel',
    'Compare the triangular fernlike leaves with the airy tiers of white umbels and long narrow fruits.',
    flower(1.12,.419,'#558931','#fffefa','umbel',9,.037,'#d5ca80',4,.314,.009,.965)),
  plant(1660, 'Sanicle', 'Sanicula europaea', 'Wildlife farm',
    'shady woodland hedge bank moist', 'flower perennial pink palmate umbel burrs',
    'Look for a low rosette of dark toothed lobes below small, tight balls of pinkish flowers and bristly fruits.',
    flower(.47,.41,'#42723b','#ffdee4','umbel',4,.061,'#b77b7f',4,.249,.056,.933)),
  plant(1683, 'Common Hogweed', 'Heracleum sphondylium', 'Wildlife farm',
    'meadow grassland hedgerow roadside ditch', 'flower perennial white lobed umbel',
    'Compare the stout stems and deeply lobed leaves with the broad white umbels edged by enlarged outer petals.',
    flower(1.72,.407,'#63863b','#fffdf1','umbel',17,.064,'#bcb56c',2,.314,.053,.927)),
  plant(1696, "Astrantia 'Buckland'", 'Astrantia major', 'Wildlife farm',
    'moist garden border partial shade', 'flower perennial pink white bracts palmate umbel',
    'Look for a pincushion of pale pink florets framed by a star of pointed white bracts tipped with green.',
    flower(.72,.389,'#537e40','#ffccd7','bract',16,.032,'#a34e6b',6,.245,.05,.971)),
  plant(1724, "Thorow-Wax 'Griffithii'", 'Bupleurum rotundifolium', 'Wildlife farm',
    'sunny garden border arable field margin', 'flower annual chartreuse lime green perfoliate umbel',
    'Trace the stem through rounded blue-green leaves to tiny yellow flowers in cups of lime-green bracts.',
    flower(.54,.339,'#699777','#c6e659','umbel',6,.048,'#ffd522',5,.119,.046,.948)),
  plant(1732, 'Pepper-Saxifrage', 'Silaum silaus', 'Wildlife farm',
    'damp meadow neutral grassland verge', 'flower perennial yellow pinnate umbel',
    'Compare the many narrow pointed leaf divisions near the base with the reduced upper leaves and pale yellow umbels.',
    flower(.86,.359,'#557638','#f0df82','umbel',10,.035,'#d7af4c',4,.244,.006,.959)),
  plant(1733, 'Rough Chervil', 'Chaerophyllum temulum', 'Wildlife farm',
    'hedge bank woodland edge verge shade', 'flower biennial white pinnate purple spotted umbel',
    'Check for purple flecks and swollen stem joints between dark, deeply toothed leaves and loose white umbels.',
    flower(.91,.374,'#50713a','#fffaf3','umbel',8,.041,'#c9bc81',3,.252,.013,.931)),
  plant(1736, 'Upright Hedge-Parsley', 'Torilis japonica', 'Wildlife farm',
    'hedgerow woodland edge verge field margin', 'flower white pinnate bristly fruit umbel',
    'Look for long terminal leaflets, slender bracts below the small white umbels and burr-like fruits.',
    flower(.875,.332,'#5e823c','#fff7f6','umbel',6,.032,'#cd9586',4,.226,.014,.962)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const circle = 2 * Math.PI
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, angle, reach, rise) =>
  base.clone().addScaledVector(radial(angle), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { blade, tube, bead } = surfaces(batch, p)
  const lace = p.species === 'Orlaya grandiflora'
  const lovage = p.species === 'Lovage'
  const pignut = p.species === 'Pignut'
  const angelica = p.species === 'Wild Angelica'
  const cow = p.species === 'Cow Parsley'
  const sanicle = p.species === 'Sanicle'
  const hogweed = p.species === 'Common Hogweed'
  const astrantia = s.form === 'bract'
  const wax = p.species === "Thorow-Wax 'Griffithii'"
  const pepper = p.species === 'Pepper-Saxifrage'
  const chervil = p.species === 'Rough Chervil'
  const hedge = p.species === 'Upright Hedge-Parsley'
  const palmate = sanicle || astrantia
  const stout = lovage || angelica || hogweed
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const fruit = stage === 'dry' || stage === 'ripe'
  const fade = stage === 'dry' ? 0.94 : stage === 'faded' ? 0.48 : fruit ? 0.25 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#ad9050'), fade)
  const tips = new Color(p.tips).lerp(new Color('#e7cd9e'), fade)
  const core = new Color(s.core).lerp(new Color('#885832'), fade)
  const stalk = leaf.clone().lerp(new Color('#c6da86'), 0.29)
  const purple = new Color('#80394e').lerp(stalk, fade)
  const stemColour = angelica ? purple : chervil ? stalk.clone().lerp(purple, 0.41) : stalk
  const vary = (range = 0.55) => 1 + (rng() - 0.5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // Both balanced cards and the distant LOD of a closeup use projected rays.
  const line = batch.geometry ? 0 : (2.32 * s.spread) / (p.resolution ?? 512)
  const girth = stout ? 0.0072 : pignut || hedge ? 0.0029 : 0.0042
  const branches = pignut ? 1 : palmate || hedge ? 2 : lace || cow ? 4 : 3
  const leafRows = (stout && !lovage) || palmate ? 14 : 8
  const serration = lace || pignut ? 0 : cow || chervil ? 0.46 : lovage ? 0.33 : pepper ? 0.04 : 0.17

  function leaflet(base, angle, length, rise, width, colour) {
    blade(base, up, radial(angle), length, Math.max(width, 0.38 * line), rise, length * 0.153, colour, {
      rows: leafRows,
      cols: stout || palmate ? 4 : 2,
      shape: palmate ? 0.49 : lovage ? 1.04 : 0.71,
      flare: palmate || lovage ? 0.13 : -0.46,
      serration,
      torsion: (rng() - 0.5) * 1.52,
      ripple: stout ? 0.067 : 0.03,
    })
  }

  // The pinnae on the triangular lower leaves divide again. Upper leaves
  // lose a rank and narrow to a few linear segments in pignut and Silaum.
  function pinnate(base, a, length, rise, rank) {
    const end = at(base, a, length * 0.61, rise)
    tube(base, end, Math.max(0.37 * line, length * 0.012), length * 0.004, stalk, 4)
    const pairs = angelica && rank === 1 ? 1 : stout || hedge ? 2 : 3
    for (let j = 0; j <= pairs; j++) {
      const t = j / pairs
      const joint = end.clone().lerp(base, 0.56 * t)
      for (const side of j ? [-1, 1] : [0]) {
        const angle = a + side * (0.68 + t * 0.59) * vary()
        const size = length * (hedge ? 0.52 - 0.15 * t : 0.43 + 0.095 * t)
        const lift = size * (0.64 * rng() - 0.53 + (0.28 * rise) / length)
        if (rank > 1) {
          pinnate(joint, angle, size, lift, rank - 1)
          continue
        }
        const width = Math.min(
          s.bladeWidth,
          size * (pignut || pepper || lace ? 0.123 : stout ? 0.44 : 0.29),
        )
        const shade = leaf.clone().multiplyScalar(vary())
        leaflet(joint, angle, size, lift, width, shade)
        if (hogweed || (lovage && !side)) {
          // Start the lobes on an actual row of the arched midrib.
          const u = Math.round(leafRows * 0.21) / leafRows
          const fork = at(joint, angle, size * u, lift * u + 0.153 * size * 4 * u * (1 - u))
          for (const sign of [-1, 1])
            leaflet(fork, angle + sign * 0.83, size * 0.61, lift * 0.54, width * 0.61, shade)
        }
      }
    }
  }

  function foliage(base, a, length, high) {
    const lift = length * (0.35 + rng() * 0.43 + (high ? 0.18 : 0))
    if (wax) {
      // One continuous perfoliate blade extends behind the stem.
      const start = at(base, a, -0.25 * length, -0.185 * lift + 0.0525 * length)
      blade(
        start,
        up,
        radial(a),
        length,
        (length * s.bladeWidth) / s.bladeLength,
        0.74 * lift,
        -0.07 * length,
        leaf.clone().multiplyScalar(vary()),
        { shape: 0.53, flare: -0.58, fold: 0.32, rows: 12, cols: 6, torsion: rng() - 0.5 },
      )
    } else if (palmate) {
      const joint = at(base, a, length * 0.51, lift)
      tube(base, joint, Math.max(0.0025, line * 0.66), Math.max(0.0015, line * 0.48), stalk, 4)
      const lobes = high ? 1 : 2
      for (let i = -lobes; i <= lobes; i++) {
        const size = length * (0.52 - 0.065 * Math.abs(i))
        leaflet(
          joint,
          a + i * 0.86,
          size,
          size * (0.36 * rng() - 0.57),
          Math.min(s.bladeWidth, size * 0.61),
          leaf.clone().multiplyScalar(vary()),
        )
      }
    } else {
      pinnate(base, a, length, lift, high || hogweed || lovage || (angelica && base.y > 0.22) ? 1 : 2)
    }
  }

  // The outermost flower of a peripheral umbellet can carry enlarged,
  // deeply notched petals. Its outward axis is the direction of the ray.
  function floret(point, axis, outward, r, rim, closed) {
    if (fruit || closed) {
      const narrow = cow || chervil
      const size = r * (narrow ? 0.41 : 0.73)
      const colour = closed ? stalk : core
      bead(point, axis, size, narrow && fruit ? r * 1.64 : r * 0.83, colour, 7, 4, 'ribbed')
      if (fruit && hogweed)
        blade(point.clone().addScaledVector(axis, -r), outward, axis, 2 * r, r, 0, 0, colour, {
          rows: 7,
          cols: 4,
          shape: 0.56,
          fold: 0.08,
        })
      if (fruit && (sanicle || hedge || lace)) {
        const around = frame(axis)
        for (let j = 0; j < 8; j++) {
          const barb = point
            .clone()
            .addScaledVector(around(j * turn), r * 1.13)
            .addScaledVector(axis, r * (j / 5 - 0.52))
          tube(point, barb, r * 0.19, r * 0.017, colour, 3)
        }
      }
      return
    }
    bead(point, axis, 0.34 * r, 0.32 * r, core, 5, 2)
    for (let i = -2; i <= 2; i++) {
      const dir = outward.clone().applyAxisAngle(axis, (circle * i) / 5)
      if (rim && i === 0) {
        // Separate, slightly cupped lobes leave a real cleft in the rim.
        const size = r * (lace ? 3.88 : 1.94)
        for (const sign of [-1, 1]) {
          const lobe = dir.clone().applyAxisAngle(axis, sign * 0.235)
          blade(point, axis, lobe, size, 0.262 * size, 0.26 * size, -0.07 * size, tips, {
            panel: 1,
            shape: 0.43,
            flare: 1.24,
            rows: 7,
            cols: 4,
            ripple: 0.088,
          })
        }
        continue
      }
      blade(point, axis, dir, r, 0.432 * r, r * (lovage ? 0.58 : 0.23), -0.09 * r, wax ? core : tips, {
        panel: 1,
        shape: 0.48,
        flare: 1.04,
        rows: 4,
        cols: 2,
      })
    }
    if (astrantia || angelica) {
      const anther = point
        .clone()
        .addScaledVector(axis, r * (astrantia ? 1.86 : 0.85))
        .addScaledVector(outward, 0.43 * r)
      tube(point, anther, 0.095 * r, 0.068 * r, tips, 3)
      bead(anther, axis, r * 0.21, r * 0.155, core, 4, 2)
    }
  }

  function bracts(base, axis, r, phase) {
    const around = frame(axis)
    const n = wax ? 5 : s.count
    const paper = wax ? tips : tips.clone().lerp(new Color('#fffef5'), 0.77)
    const ivory = paper.clone().lerp(stalk, 0.7)
    for (let j = 0; j < n; j++) {
      const angle = phase + (circle * j) / n
      const size = r * (1 + 0.084 * Math.sin(j * turn + phase))
      blade(
        base,
        axis,
        around(angle),
        size * (buds ? 0.33 : 1),
        size * (wax ? 0.43 : 0.17),
        size * (buds ? 0.83 : 0.23 + 0.19 * (j % 2)),
        -0.12 * size,
        buds ? stalk : paper,
        { rows: 9, cols: 4, fold: 0.36, shape: 0.81, tipColour: wax ? null : ivory, ripple: 0.058 },
      )
    }
  }

  function head(base, a, r) {
    const axis = radial(a)
      .multiplyScalar(0.21 * vary())
      .add(up)
      .normalize()
    const around = frame(axis)
    const rays = astrantia ? 1 : Math.round(s.count * Math.sqrt(r / s.size))
    const outer = Math.ceil(rays * 0.64)
    const dome = angelica || lovage ? 0.55 : hogweed || lace ? 0.11 : 0.27
    for (let j = 0; j < rays; j++) {
      const angle = a + (j < outer ? (circle * j) / outer : turn * j)
      const t = j < outer ? 1 : 0.54 * Math.sqrt((j - outer + 0.3) / (rays - outer))
      const reach = r * t * (buds ? 0.39 : wax || lace ? 0.67 : 0.82) * vary(0.31)
      const joint = astrantia
        ? base
        : base
            .clone()
            .addScaledVector(around(angle), reach)
            .addScaledVector(axis, r * (0.81 - dome * t * t) * vary(0.28))
      if (!astrantia) {
        tube(base, joint, Math.max(line * 0.46, r * 0.021), Math.max(line * 0.31, r * 0.011), stalk, 4)
        if (hedge || lace || lovage)
          blade(base, axis, around(angle), r * 0.52, r * 0.043, -r * 0.21, 0.002, leaf, {
            rows: 4,
            cols: 2,
          })
      }
      const normal = axis
        .clone()
        .addScaledVector(around(angle), astrantia ? 0 : dome * t)
        .normalize()
      if (wax || astrantia) bracts(joint, normal, wax ? 0.46 * r : r, angle)
      const outward = around(angle).projectOnPlane(normal).normalize()
      const flowers = astrantia ? 36 : sanicle || angelica ? 12 : 8
      const radius = r * (astrantia ? 0.54 : wax || sanicle ? 0.18 : angelica ? 0.193 : 0.23)
      for (let k = 0; k < flowers; k++) {
        const rim = (lace || hogweed) && j < outer && k > 0
        const b = rim ? (circle * (k - 1)) / (flowers - 1) : k * turn + angle
        const f = rim ? 0.89 : Math.sqrt((k + 0.26) / flowers)
        const dir = outward.clone().applyAxisAngle(normal, b)
        const point = joint
          .clone()
          .addScaledVector(dir, radius * f * (buds ? 0.55 : 1))
          .addScaledVector(normal, radius * (1.24 - (sanicle ? 1.58 : 0.59) * f * f))
        const size = Math.max(0.65 * line, radius * (astrantia ? 0.172 : 0.401) * vary())
        tube(joint, point, size * 0.17, size * 0.11, astrantia ? tips : stalk, 3)
        const tilt = normal
          .clone()
          .addScaledVector(dir, f * (sanicle ? 2 : rim ? 0.26 : 0.53))
          .normalize()
        const facing = dir.clone().projectOnPlane(tilt).normalize()
        floret(point, tilt, facing, size, rim && Math.cos(b) > 0.5, buds || (!fruit && k === 0))
      }
    }
  }

  const phase = rng() * circle
  const drift = p.variant === 'windswept' ? 0.19 * p.spread : 0
  let bloomFocus
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + rng() * 0.31
    const h = s.stature * (i ? 0.67 + rng() * 0.29 : 1)
    const reach = p.spread * Math.sqrt((i + 0.18) / count) * (stout ? 0.37 : 0.52)
    const bow = (rng() - 0.5) * 0.12
    const stem = (t) => {
      const joint = at(
        radial(a + Math.PI / 2).multiplyScalar(bow * Math.sin(t * Math.PI)),
        a,
        reach * (0.18 + 0.82 * t),
        h * t,
      )
      joint.x += p.lean * h * t + drift * t * t
      return joint
    }
    const radius = (t) => Math.max(line, girth * (1 - 0.67 * t))
    const first = stem(0.04)
    tube(stem(0), first, radius(0), radius(0.04), stemColour, 6)
    if (palmate || stout || chervil) foliage(first, a - turn, s.bladeLength * 0.86, false)
    for (let j = 0; j < 10; j++) {
      const t = j === 0 ? 0.04 : j / 10
      const next = (j + 1) / 10
      const joint = stem(t)
      const angle = a + turn * j
      tube(joint, stem(next), radius(t), radius(next), stemColour, stout ? 8 : 5)
      if (chervil && j) {
        bead(joint, up, radius(t) * 1.48, 0.012, purple, 6, 4)
        for (let m = 1; m <= 5; m++)
          bead(at(stem(t - m * 0.016), angle + m * turn, radius(t), 0), up, 0.0012, 0.0026, purple, 4, 2)
      }
      if (j < 8 && (!palmate || j < 2 || j === 6)) {
        const length = s.bladeLength * (1 - t * (wax ? 0.59 : 0.92)) * vary(0.35)
        if ((angelica || hogweed) && j >= 2) {
          const sheath = at(joint, angle, 0.008, 0.016)
          bead(sheath, up, 0.012, 0.029, stalk, 8, 5, 'cone')
        }
        foliage(joint, angle, length, j >= (pignut || pepper ? 3 : 5))
      }
      if (j < 8 - branches || j >= 8) continue
      const height = h * (1 - t) * (chervil ? 0.92 + rng() * 0.14 : 0.54 + rng() * 0.36)
      const elbow = at(joint, angle, p.spread * 0.21 * vary(), height * 0.39)
      const tip = at(elbow, angle + 0.17, p.spread * 0.104 * vary(), height * 0.61)
      tip.x += drift * (1 - t) * 0.6
      tube(joint, elbow, radius(t) * 0.88, radius(0.8) * 0.81, stemColour, 5)
      tube(elbow, tip, radius(0.8) * 0.81, radius(1) * 0.74, stalk, 5)
      if (!palmate) foliage(elbow, angle, s.bladeLength * 0.38, true)
      head(tip, angle, s.size * 0.754 * vary(0.29))
    }
    const top = stem(1)
    head(top, a, s.size)
    if (!i) {
      const centre = at(top, a, 0.13 * s.size, (astrantia ? 0.35 : 0.81) * s.size).multiplyScalar(
        p.height,
      )
      bloomFocus = [...centre, 1.45 * s.size * p.height, ...radial(a).add(up).normalize()]
    }
  }
  return { count, bloomFocus }
}
