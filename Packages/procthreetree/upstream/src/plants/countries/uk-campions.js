import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1632, 'Marsh Mallow', 'Althaea officinalis', 'Wildlife farm',
    'coastal marsh ditch damp meadow', 'flower perennial lilac pink velvety lobed',
    'Look for pale pink cups with a darker column of stamens tucked among softly lobed grey-green leaves.',
    flower(1.52,.25,'#86a47e','#ffdfef','marsh',5,.012,'#ad5081',5,.084,.043,.964)),
  plant(1634, 'Nettle-Leaved Bellflower', 'Campanula trachelium', 'Wildlife farm',
    'woodland hedge bank shade', 'flower perennial violet toothed bells',
    'Compare the coarse double teeth on the heart-shaped lower leaves with the pointed lobes of the violet bells spaced up the stem.',
    flower(.69,.35,'#538440','#aa86f4','nettle',5,.056,'#f1dcff',5,.156,.063,.898)),
  plant(1642, 'Clustered Bellflower', 'Campanula glomerata', 'Wildlife farm',
    'chalk bank grassland meadow sunny', 'flower perennial violet blue clusters',
    'Look for a tight head of upward-facing violet bells and smaller clusters nestled against the upper leaves.',
    flower(.79,.286,'#4b7d39','#6439cf','cluster',5,.038,'#e4d9ff',6,.152,.041,.933)),
  plant(1645, 'White Campion', 'Silene latifolia', 'Wildlife farm',
    'hedgerow field margin grassland roadside', 'flower white opposite notched ribbed',
    'Follow the paired oval leaves to forked stems bearing white petals with a deep central cleft and a frilled inner crown above a ribbed calyx.',
    flower(.59,.42,'#618840','#fffef5','white',5,.026,'#ede2b9',5,.156,.034,.931)),
  plant(1656, 'Common Mallow', 'Malva sylvestris', 'Wildlife farm',
    'roadside field verge waste ground', 'flower mauve purple veined palmate',
    'Trace the dark purple veins across five notched mauve petals and compare the rounded, palmately lobed leaves below.',
    flower(1.12,.359,'#59853b','#ef97dc','mallow',5,.021,'#7d145c',4,.103,.063,.936)),
  plant(1668, 'Bladder Campion', 'Silene vulgaris', 'Wildlife farm',
    'chalk grassland verge bank meadow', 'flower perennial white inflated glaucous',
    'Look for fine veins on the inflated, papery calyx behind each nodding flower and narrow, deeply split white petals.',
    flower(.57,.418,'#81a392','#fffef9','bladder',5,.021,'#aa7961',6,.132,.022,.936)),
  plant(1700, 'Greater Stitchwort', 'Stellaria holostea', 'Wildlife farm',
    'woodland edge hedge bank verge', 'flower perennial spring white opposite lanceolate',
    'Count the five white petals split halfway to the yellow anthers, then look for pairs of long, narrow pointed leaves.',
    flower(.54,.46,'#6f9b45','#fffefa','stitchwort',5,.024,'#fbb829',7,.155,.009,.955)),
  plant(1716, "Rose Campion 'Alba'", 'Silene coronaria', 'Wildlife farm',
    'sunny dry gravel garden border', 'flower perennial white silver felted rosette',
    'Compare the broad overlapping white petals with the silver-grey basal rosette and small paired leaves on the forked stems.',
    flower(.85,.36,'#b6c4b9','#fffefa','alba',5,.022,'#dddcae',5,.204,.036,.941)),
].map((record) => ({ ...record, draw }))

const { sin, cos, PI, abs } = Math
const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = PI * (3 - Math.sqrt(5))
const offset = (base, dir, length) => base.clone().addScaledVector(dir, length)

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const marsh = s.form === 'marsh',
    mallow = marsh || s.form === 'mallow'
  const nettle = s.form === 'nettle',
    cluster = s.form === 'cluster'
  const bell = nettle || cluster
  const alba = s.form === 'alba',
    bladder = s.form === 'bladder'
  const stitchwort = s.form === 'stitchwort'
  const opposite = !mallow && !bell
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const dry = stage === 'dry' || stage === 'ripe'
  const fade = dry ? 0.92 : stage === 'faded' ? 0.48 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b99b5c'), fade)
  const tips = new Color(p.tips).lerp(new Color('#ebc59e'), fade)
  const core = new Color(s.core).lerp(new Color('#845b31'), fade)
  const stem = leaf.clone().lerp(new Color('#c6c88c'), 0.28)
  const vary = (range = 0.5) => 1 + (rng() - 0.5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(density * s.stems)) : 0
  // Keep narrow pedicels connected on the 64-pixel panels of a phone atlas.
  const line = batch.geometry ? 0 : 1.52 / p.resolution
  const stalk = (a, b, r, end = r * 0.72) => tube(a, b, Math.max(r, line), Math.max(end, line), stem, 5)
  let bloomFocus,
    best = -Infinity

  // Use the same opaque leaf and petal panels as surfaces.blade for custom
  // contours. Each quad spans adjacent rows in the rolling atlas buffer.
  function sheet(rows, cols, panel, sample) {
    for (let j = 0; j <= rows; j++) {
      for (let i = 0; i <= cols; i++) {
        const u = i / cols,
          t = j / rows
        const [pos, colour] = sample(u, t, i, j)
        batch.vertex(
          pos.multiplyScalar(p.height),
          up,
          0.514 + 0.25 * panel + 0.222 * u,
          0.514 + 0.222 * t,
          colour,
        )
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }

  function foliage(base, angle, scale, rise) {
    const dir = radial(angle)
    const length = s.bladeLength * scale
    const width = s.bladeWidth * scale
    const colour = leaf.clone().multiplyScalar(vary(0.86))
    const petiole = length * (mallow ? 0.72 : bell ? 0.39 * scale : 0)
    const root = offset(base, dir, petiole).addScaledVector(up, petiole * 0.52)
    if (petiole) stalk(base, root, 0.0017)
    if (mallow || (nettle && scale > 0.55)) {
      const side = dir.clone().cross(up)
      const tilt = rng() - 0.5
      // Radiating nerves, a basal sinus and a toothed margin. The marsh
      // species has shallower lobes and a more pronounced central point.
      sheet(5, 56, 0, (u, t, i) => {
        const a = (u - 0.5) * (nettle ? 4.9 : 5.52)
        const vein = cos(a * (marsh ? 6 : 8))
        const scallop = nettle ? 0.07 * cos(14 * a) : (marsh ? 0.14 : 0.28) * ((1 - vein) * 0.5) ** 2
        const radius = (0.004 + t) * (1 - scallop - (i % 2) * (nettle ? 0.145 : 0.054))
        const x = sin(a) * radius
        const y =
          radius * (cos(a) + (nettle ? 0.59 : 0.27) * x * x) * (1 - 0.66 * u ** 8 - 0.66 * (1 - u) ** 8)
        const pos = offset(root, dir, length * y).addScaledVector(side, width * x)
        pos.y += length * (rise * y + 0.19 * sin(PI * t) + 0.045 * t * vein + 1.04 * x * tilt)
        return [pos, colour.clone().multiplyScalar(0.78 + 0.3 * t + 0.15 * vein)]
      })
    } else {
      blade(root, up, dir, length, width, length * rise, length * 0.17, colour, {
        shape: stitchwort ? 0.84 : 0.64,
        flare: alba ? 0.65 : -0.59,
        fold: stitchwort ? 0.55 : 0.21,
        serration: nettle ? 0.16 : cluster ? 0.073 : 0,
        rows: bell ? 16 : 9,
        ripple: stitchwort ? 0 : 0.073,
        torsion: (rng() - 0.5) * 1.38,
      })
    }
  }

  function corolla(base, axis, around, r, colour) {
    // Five fused lobes with a pale rib and a projecting trifid stigma.
    sheet(7, 40, 1, (u, t) => {
      const a = u * 2 * PI
      const lobe = 0.5 + 0.5 * cos(s.count * a)
      const height = t * (1 - 0.38 * (1 - lobe) * t ** 3 + 0.04 * sin(3 * a) * t)
      const width =
        0.081 + (nettle ? 0.31 : 0.25) * Math.sqrt(t) + (nettle ? 0.265 : 0.17) * lobe * t ** 4
      const pos = offset(base, axis, r * height).addScaledVector(
        around(a),
        r * width * (1 - 0.06 * cos(10 * a)),
      )
      return [pos, colour.clone().multiplyScalar(0.53 + 0.5 * t + 0.28 * lobe ** 8)]
    })
    const end = offset(base, axis, r * 0.85)
    tube(base, end, r * 0.042, r * 0.023, core, 5)
    for (let i = 0; i < 3; i++) {
      const tip = offset(end, axis, 0.11 * r).addScaledVector(around((i * 2 * PI) / 3), 0.074 * r)
      tube(end, tip, 0.022 * r, 0.014 * r, core, 4)
    }
  }

  function calyx(base, axis, around, r) {
    const length = r * (bladder ? 1.55 : alba ? 0.81 : 1.03)
    const colour = bladder ? stem.clone().lerp(new Color('#eee6c4'), 0.53) : stem
    const rib = bladder ? new Color('#8b6652') : leaf.clone().multiplyScalar(0.46)
    sheet(8, bladder ? 60 : 30, 0, (u, t, i, j) => {
      const a = u * 2 * PI
      const nerve = i % 3 === 0
      const belly = sin(PI * t) ** 0.72
      const width = 0.093 + 0.132 * t + belly * (bladder ? 0.413 : alba ? 0.12 : 0.182)
      const crossVein = bladder && j % 2 ? 0.035 * sin(10 * a) : 0
      const pos = offset(base, axis, length * (t + crossVein + (j === 8 ? 0.09 * cos(5 * a) : 0)))
      pos.addScaledVector(around(a), r * width * (nerve ? 1.046 : 1))
      return [pos, colour.clone().lerp(rib, nerve ? 0.72 : crossVein ? 0.23 : 0)]
    })
    return offset(base, axis, length)
  }

  function petals(base, axis, around, r, colour, phase) {
    const depth = alba ? 0 : mallow ? (marsh ? 0.046 : 0.158) : bladder ? 0.69 : stitchwort ? 0.51 : 0.42
    const half = alba ? 0.55 : mallow ? 0.5 : bladder ? 0.247 : stitchwort ? 0.314 : 0.36
    const lift = mallow ? 0.6 : bladder ? -0.22 : 0.19
    for (let i = 0; i < s.count; i++) {
      const a = phase + (i * 2 * PI) / s.count
      const dir = around(a),
        side = around(a + PI / 2)
      const size = r * (1 + 0.053 * sin(3 * a))
      sheet(6, mallow ? 16 : 12, 1, (u, t, k) => {
        const x = 2 * u - 1
        const edge = 1 - 0.28 * x ** 4 - depth * (1 - abs(x)) ** 4
        const span = half * (0.043 + t ** 0.84 * (1.48 - 0.48 * t ** 4))
        const pos = offset(base, dir, size * (0.07 + t * edge)).addScaledVector(side, size * x * span)
        pos.addScaledVector(
          axis,
          size * t * (lift + 0.135 * x * x + 0.052 * sin(x * 11 + a) - 0.16 * t ** 3),
        )
        const shade = colour.clone().multiplyScalar(0.61 + 0.41 * t + 0.073 * cos(x * 13))
        if (mallow) shade.lerp(core, (1 - t * 0.43) * (k % 4 ? 0.064 : marsh ? 0.25 : 0.98))
        return [pos, shade]
      })
      if (alba || s.form === 'white')
        blade(base, axis, dir, 0.23 * r, 0.079 * r, 0.26 * r, 0.046 * r, tips, {
          panel: 1,
          rows: 4,
          cols: 2,
        })
    }
    const center = offset(base, axis, r * (mallow ? 0.5 : 0.07))
    if (mallow) tube(base, center, 0.116 * r, 0.087 * r, colour)
    bead(center, axis, r * 0.126, r * (mallow ? 0.16 : 0.09), stitchwort || bladder ? stem : core, 9, 4)
    if (mallow || stitchwort || bladder) {
      for (let j = 0; j < (mallow ? 15 : 10); j++) {
        const end = offset(center, around(j * turn), r * (mallow ? 0.14 : 0.23)).addScaledVector(
          axis,
          r * ((j % 3) * 0.068 + (bladder ? 0.61 : 0.063)),
        )
        tube(center, end, 0.016 * r, 0.011 * r, tips, 3)
        bead(end, axis, 0.043 * r, 0.032 * r, core, 5, 3)
      }
    }
  }

  function bloom(base, angle, rise, closed = false) {
    const axis = radial(angle).addScaledVector(up, rise).normalize()
    const around = frame(axis)
    const r = Math.max(s.size, 1.62 * line) * vary(0.31)
    const colour = tips.clone().multiplyScalar(vary(opposite ? 0.21 : 0.5))
    let mouth = base
    if (opposite && !stitchwort) mouth = calyx(base, axis, around, r)
    else {
      bead(offset(base, axis, -0.075 * r), axis, 0.149 * r, 0.119 * r, leaf, 8, 4)
      for (let i = 0; i < s.count; i++)
        blade(
          base,
          axis,
          around((i * 2 * PI) / s.count),
          r * (bell ? 0.32 : 0.49),
          r * (bell ? 0.078 : 0.145),
          r * (bell ? 0.31 : mallow ? -0.058 : 0.052),
          -0.077 * r,
          leaf,
          { rows: 4, cols: 2 },
        )
    }
    const focus = offset(mouth, axis, r * (bell ? 0.54 : 0.13))
    const score = focus.y + 0.54 * focus.z + 0.16 * axis.z - (closed ? 1 : 0)
    if (score > best) {
      best = score
      const view = offset(axis, radial(angle + PI / 2), bladder ? 1.25 : 0.48).normalize()
      bloomFocus = [...focus.multiplyScalar(p.height), r * p.height * (bell ? 0.96 : 1.44), ...view]
    }
    if (dry || buds || closed) {
      const width = r * (mallow ? 0.46 : 0.214)
      const height = r * (dry ? 0.19 : bell ? 0.43 : 0.32)
      const bud = dry || buds ? stem : colour.clone().lerp(stem, 0.49)
      bead(
        offset(mouth, axis, height * 0.63),
        axis,
        width,
        height,
        bud,
        dry && mallow ? 24 : 10,
        5,
        'ribbed',
      )
    } else if (bell) corolla(base, axis, around, r, colour)
    else petals(mouth, axis, around, r, colour, angle)
  }

  // Lateral flowers sit in the leaf axils. C. glomerata packs the highest
  // bells into one terminal head, with shorter groups a few nodes below.
  function spray(base, angle, number, terminal) {
    for (let k = 0; k < number; k++) {
      const a = angle + (terminal ? k * turn : (k % 2 ? 1 : -1) * 0.49 * k)
      const reach = cluster ? 0.009 * Math.sqrt(k + 0.2) : s.size * (nettle ? 0.89 : marsh ? 1.68 : 2.02)
      const end = offset(base, radial(a), reach * vary()).addScaledVector(
        up,
        reach * (0.46 + rng() * 0.52),
      )
      if (cluster) end.y = base.y + 0.021 * vary() - k * 0.0019
      stalk(base, end, 0.0017)
      const rise = cluster ? (4.7 * vary()) / (1 + k * 0.48) : (nettle ? -0.34 : 0.06) + rng() * 1.49
      bloom(end, a, rise, k > 0 && (cluster ? k % 5 === 0 : k === number - 1))
    }
  }

  function cyme(base, angle, top) {
    for (const side of [-1, 1]) {
      const a = angle + side * 1.52 * vary()
      const fork = offset(base, radial(a), p.spread * 0.173 * vary()).lerp(
        offset(top, radial(a), p.spread * 0.19),
        0.36 + rng() * 0.26,
      )
      stalk(base, fork, 0.0024)
      for (const sign of [-1, 1]) {
        const b = a + sign * 1.03
        foliage(fork, b, 0.26, 0.54)
        const end = offset(fork, radial(b), p.spread * 0.147 * vary())
        end.y += (top.y - fork.y) * (0.44 + rng() * 0.65)
        stalk(fork, end, 0.0015)
        bloom(end, b, bladder ? -0.67 * rng() : 0.05 + rng() * 1.26, sign === 1 && side === 1)
      }
    }
  }

  const phase = 2 * PI * rng()
  const drift = p.variant === 'windswept' ? 0.19 * p.spread : 0
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + rng() * 0.38
    const height = s.stature * (i ? 0.66 + 0.32 * rng() : 1)
    const spread = p.spread * Math.sqrt((i + 0.13) / count)
    const bend = (rng() - 0.5) * (stitchwort ? 0.166 : 0.073)
    const stemAt = (t) => {
      const point = radial(a).multiplyScalar(
        spread * (0.08 + (opposite ? 0.43 : 0.55) * t + 0.11 * sin(PI * t)),
      )
      point.addScaledVector(radial(a + PI / 2), bend * sin(PI * t))
      point.y = t * height
      point.x += p.lean * point.y + drift * t * t
      return point
    }
    const nodes = mallow ? 13 : bell ? 10 : 8
    const girth = (t) => (stitchwort ? 0.0024 : 0.0043) * (1 - 0.59 * t)
    const top = stemAt(1)
    if (alba)
      for (let j = 0; j < 5; j++) foliage(stemAt(0.031), a + j * turn, vary(), 0.23 + rng() * 0.57)
    let t = 0
    for (let j = 0; j < nodes; j++) {
      const next = j === nodes - 1 ? 1 : (j + 0.73 + rng() * 0.54) / nodes
      stalk(stemAt(t), stemAt(next), girth(t), girth(next))
      t = next
      const joint = stemAt(next)
      const angle = a + j * (opposite ? PI / 2 : turn) + rng() * 0.46
      if (opposite && j === nodes - 1) break
      const scale = (1 - next * (bell ? 0.83 : 0.71)) * vary(0.34)
      const rise = -0.14 + next * 0.49 + rng() * 0.75
      foliage(joint, angle, scale, rise)
      if (opposite) {
        foliage(joint, angle + PI, scale, rise)
        if (j === nodes - 3) cyme(joint, angle + PI / 2, top)
      } else if (cluster) {
        if (j === nodes - 1) {
          for (let k = 1; k < 5; k++) foliage(joint, angle + k * turn, 0.235, 1.08)
          spray(joint, angle, 9, true)
        } else if (j === nodes - 3 || j === nodes - 4) spray(joint, angle, 3, false)
      } else if (next > 0.53) {
        const number = nettle ? (j === nodes - 1 || j === nodes - 3 ? 2 : 1) : 2 + Math.round(rng())
        spray(joint, angle, number, j === nodes - 1)
      } else if (s.form === 'mallow' && j === 4) {
        const shoot = offset(joint, radial(angle), 0.094 * vary()).addScaledVector(up, 0.23 * vary())
        const fork = joint.clone().lerp(shoot, 0.48).addScaledVector(radial(angle), 0.027)
        stalk(joint, fork, 0.0028)
        stalk(fork, shoot, 0.0021)
        foliage(fork, angle + turn, 0.58, 0.45)
        foliage(shoot, angle, 0.43, 0.35)
        spray(shoot, angle, 3, true)
      }
    }
    if (opposite) bloom(top, a, bladder ? 0.12 : 1.56)
  }
  return { count, bloomFocus }
}
