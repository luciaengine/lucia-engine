import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant, vegetable } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1539, 'Wild Marjoram', 'Origanum vulgare', 'Heath and meadow',
    'dry grassland chalk bank garden', 'herb perennial pink purple opposite oregano',
    'Look for paired oval leaves on square stems and pink two-lipped flowers emerging from dark purple bracts.',
    flower(.54,.405,'#648c41','#ffa8df','lip',8,.032,'#85365d',9,.085,.028,.939)),
  plant(1541, 'Skirret', 'Sium sisarum', 'Heath and meadow',
    'damp garden cultivated beds', 'crop perennial white pinnate umbel',
    'Follow the pointed, toothed leaflets up to the forked stems bearing small white compound umbels.',
    vegetable(1.23,.345,'#588633','#fffef5','umbel',10,.049,'#c8ce78',5,.229,.019,.929)),
  plant(1546, 'Garlic Cress', 'Peltaria alliacea', 'Woodland floor',
    'woodland edge moist shade garden', 'herb perennial white clasping raceme',
    'Compare the clasping upper leaves and four white petals with the flat round pods below each flowering tip.',
    flower(.45,.395,'#629252','#fffefa','raceme',10,.012,'#d4c648',7,.157,.041,.856)),
  plant(1551, 'Fennel', 'Foeniculum vulgare', 'Heath and meadow',
    'sunny well-drained garden roadside', 'herb perennial yellow feathery umbel',
    'Trace the threadlike leaf divisions and open, rising branches to broad umbels of tiny yellow flowers.',
    flower(1.83,.387,'#699354','#ffda18','umbel',15,.059,'#edb318',4,.258,.0015,.918)),
  plant(1566, 'Sweet Cicely', 'Myrrhis odorata', 'Woodland floor',
    'woodland edge hedge damp shade', 'herb perennial creamy white fernlike umbel',
    'Look for triangular fernlike leaves below the creamy white umbels, followed by long upright fruits.',
    flower(1.16,.476,'#63953f','#fffbe1','umbel',12,.064,'#c2ca77',4,.336,.014,.911)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, angle, reach, rise) =>
  base.clone().addScaledVector(radial(angle), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const fennel = p.species === 'Fennel',
    cicely = p.species === 'Sweet Cicely'
  const marjoram = s.form === 'lip',
    cress = s.form === 'raceme'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry',
    buds = stage === 'buds' || stage === 'young'
  const ripe = stage === 'ripe'
  const fade = dry ? 0.9 : stage === 'faded' ? 0.48 : ripe ? 0.26 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b49351'), fade)
  const tips = new Color(p.tips).lerp(new Color('#e3bc8b'), fade)
  const core = new Color(s.core).lerp(new Color('#815632'), fade)
  const stalk = leaf.clone().lerp(new Color(marjoram ? '#7b3549' : '#bdd681'), marjoram ? 0.7 : 0.31)
  const vary = (range = 0.57) => 1 + (rng() - 0.5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.45 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const rank = marjoram || cress ? 0 : fennel || cicely ? 2 : 1
  // A stem narrower than one texel can disappear on the small phone cards.
  const line = p.detail === 'balanced' ? (2.15 * s.spread) / p.resolution : 0

  // Paired pinnae diminish towards a terminal leaflet. A second division
  // carries fine threads in fennel and deeply cut lobes in cicely.
  function foliage(base, angle, length, rise, divisions = rank) {
    if (divisions) {
      const end = at(base, angle, length * 0.76, rise)
      tube(base, end, divisions === rank ? 0.0026 : 0.0013, 0.0006, stalk, 4)
      const pairs = fennel || divisions === 2 ? 4 : 3
      for (let j = 0; j <= pairs; j++) {
        const t = 1 - (0.76 * j) / pairs
        const joint = base.clone().lerp(end, t)
        const size = length * (0.27 + (rank === 2 ? 0.34 : 0.16) * (1 - t))
        for (const sign of j ? [-1, 1] : [0])
          foliage(
            joint,
            angle + sign * (1.4 - 0.62 * t) * vary(),
            size,
            size * ((fennel ? 0.9 : 0.36) + rng() - 0.5),
            divisions - 1,
          )
      }
      return
    }
    const width = s.bladeWidth * Math.min(1, length / (rank ? 0.052 : s.bladeLength * 0.81))
    blade(
      base,
      up,
      radial(angle),
      length,
      fennel ? s.bladeWidth : width,
      rise,
      length * 0.15,
      leaf.clone().multiplyScalar(vary()),
      {
        shape: fennel ? 0.25 : cress ? 0.47 : 0.61,
        flare: cress ? (base.y < 0.18 ? 0.55 : -1.45) : -0.32,
        torsion: 1.4 * (rng() - 0.5),
        serration: cicely ? 0.48 : rank === 1 ? 0.13 : 0,
        rows: fennel ? 3 : cicely ? 8 : 10,
        cols: rank ? 2 : 4,
      },
    )
  }

  // Open out along the pedicel, with the lower lip facing away from the stalk.
  function floret(point, angle, r, tilt) {
    const axis = radial(angle).multiplyScalar(tilt).add(up).normalize()
    const outward = radial(angle).projectOnPlane(axis).normalize()
    bead(point, axis, 0.25 * r, 0.27 * r, core, 5, rank ? 2 : 3)
    const petals = cress ? 4 : 5
    const petal = { panel: 1, rows: rank ? 3 : 6, cols: 2, shape: 0.45, flare: 1.22 }
    for (let j = 0; j < petals; j++) {
      const dir = outward.clone().applyAxisAngle(axis, (2 * Math.PI * j) / petals)
      const upper = marjoram && (j === 2 || j === 3)
      blade(
        point,
        axis,
        dir,
        upper ? 0.54 * r : r,
        r * (marjoram ? 0.45 : 0.35),
        r * (upper ? 0.95 : fennel ? 0.54 : 0.2),
        -0.08 * r,
        tips,
        petal,
      )
      if (marjoram && upper) {
        const anther = point
          .clone()
          .addScaledVector(dir, r * 0.42)
          .addScaledVector(axis, r * 1.46)
        tube(point, anther, 0.00046, 0.00029, tips, 3)
        bead(anther, up, 0.00094, 0.00063, tips, 5, 3)
      }
    }
  }

  function spike(base, angle, r) {
    const tipColour = dry ? core : tips.clone().lerp(core, 0.79)
    const bractShape = { fold: 0.45, shape: 0.58, rows: 5, cols: 3, tipColour }
    bead(base, up, 0.52 * r, 0.68 * r, core, 9, 5, 'cone')
    for (let j = 0; j < 4; j++) {
      const bud = at(base, angle + turn * j, r * 0.21, r * (0.62 + j * 0.06))
      bead(bud, up, r * 0.19, r * 0.33, tipColour, 6, 4)
    }
    for (let j = 0; j < s.count; j++) {
      const a = angle + turn * j
      const bract = at(base, a, 0.42 * r, r * (j / s.count - 0.52))
      bead(bract, up, 0.29 * r, 0.39 * r, core, 6, 3)
      blade(
        at(bract, a, -0.15 * r, -0.32 * r),
        up,
        radial(a),
        0.54 * r,
        0.37 * r,
        0.77 * r,
        -0.14 * r,
        core,
        bractShape,
      )
      const lip = at(bract, a, 0.34 * r, r * 0.65 * vary())
      if (buds || dry) continue
      tube(bract, lip, r * 0.15, r * 0.19, tips, 6)
      floret(lip, a, r * 0.39, 0.82 - (0.59 * j) / s.count)
    }
  }

  function raceme(base, angle, r) {
    tube(base, at(base, angle, 0, 8 * r), 0.0021, 0.0007, stalk, 4)
    for (let j = 0; j < s.count; j++) {
      const a = angle + turn * j
      const pod = dry || (!buds && j < 3)
      const joint = at(base, a, 0, r * j * 0.8)
      const end = at(joint, a, r * (3 - 0.22 * j), pod ? -0.45 * r : r * (2 + 0.53 * (9 - j)))
      tube(joint, end, 0.0011, 0.0007, stalk, 3)
      if (pod) bead(end, radial(a), r * 0.87, 0.16 * r, stalk, 9, 3)
      else if (buds || j > 7) bead(end, up, r * 0.41, r * 0.55, stalk, 5, 3)
      else floret(end, a, r, 1.13 - 0.1 * j)
    }
  }

  function umbel(base, angle, r) {
    const rays = Math.round((s.count * r) / s.size)
    const centre = ripe ? new Color('#a18b45') : dry ? core : buds ? stalk : tips
    const length = r * (dry && cicely ? 0.18 : 0.08)
    for (let j = 0; j < rays; j++) {
      const a = angle + turn * j
      const t = Math.sqrt((j + 0.5) / rays)
      const ray = at(base, a, r * t * (buds ? 0.45 : 1), r * (1 - 0.34 * t * t) * vary())
      tube(base, ray, 0.0011, 0.0007, stalk, 3)
      if (rank === 1)
        blade(base, up, radial(a), r * 0.32, 0.0015, -0.004, 0.002, leaf, { rows: 4, cols: 2 })
      for (let k = 0; k < 7; k++) {
        const b = a + turn * k
        const end = at(ray, b, 0.08 * r * Math.sqrt(k), r * (0.24 - 0.018 * k))
        tube(ray, end, 0.00055, 0.00035, stalk, 3)
        if (ripe || dry || buds || k < 2) bead(end, up, r * 0.056, length, centre, 5, 3)
        else floret(end, b, r * (fennel ? 0.082 : 0.105), 0.1 * k)
      }
    }
  }

  const head = marjoram ? spike : cress ? raceme : umbel
  const phase = rng() * 2 * Math.PI
  const drift = p.variant === 'windswept' ? 0.21 * p.spread : 0
  let bloomFocus
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + 0.34 * rng()
    const spread = p.spread * Math.sqrt((i + 0.1) / count) * vary(0.28)
    const height = s.stature * (i ? 0.67 + 0.31 * rng() : 1)
    const bend = 0.085 * (rng() - 0.5)
    const stem = (t) => {
      const point = radial(a).multiplyScalar(spread * (0.12 + 0.43 * t + 0.09 * Math.sin(Math.PI * t)))
      point.addScaledVector(radial(a + Math.PI / 2), bend * Math.sin(Math.PI * t))
      point.y = height * t
      point.x += p.lean * height * t + drift * t * t
      return point
    }
    const nodes = marjoram ? 12 : 9
    const girth = (j) => Math.max(line, 0.0055 - (0.003 * j) / nodes)
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes
      tube(stem(t), stem((j + 1) / nodes), girth(j), girth(j + 1), stalk, marjoram ? 4 : 6)
      if (j >= nodes - 2) continue
      const length = s.bladeLength * (1 - (marjoram ? 0.53 : 0.87) * t) * vary(0.22)
      const angle = a + j * (marjoram ? Math.PI / 2 : turn)
      const node = stem(0.036 + t)
      const rise = length * (0.04 + 0.44 * t + 0.42 * rng())
      foliage(node, angle, length, rise, j > 4 ? Math.min(rank, 1) : rank)
      if (marjoram) foliage(node, angle + Math.PI, length, rise)
    }
    const top = stem(1)
    head(top, a, s.size)
    for (const side of [-1, 1]) {
      const joint = stem(marjoram ? 0.7 : 0.6 + side * 0.09)
      const direction = a + side * 1.36 * vary()
      const branch = at(
        joint,
        direction,
        p.spread * 0.27 * vary(0.32),
        (top.y - joint.y) * (0.64 + 0.3 * rng()),
      )
      const elbow = joint.clone().lerp(branch, 0.64).addScaledVector(radial(direction), 0.026)
      tube(joint, elbow, Math.max(line, 0.003), Math.max(line, 0.0024), stalk, 5)
      tube(elbow, branch, Math.max(line, 0.0024), Math.max(line, 0.0017), stalk, 5)
      foliage(elbow, direction, s.bladeLength * 0.36, 0.037, Math.min(1, rank))
      if (marjoram) foliage(elbow, direction + Math.PI, 0.034, 0.026)
      head(branch, a + side, s.size * 0.79)
    }
    // The first stem is always the tallest. Its terminal flowers clear the side shoots.
    if (i === 0) {
      const center = at(top, a, 0, (cress ? 8 : marjoram ? 0.45 : 0.85) * s.size).multiplyScalar(
        p.height,
      )
      bloomFocus = [...center, (cress ? 5 : 1.5) * s.size * p.height, ...radial(a).add(up).normalize()]
    }
  }
  return { count, bloomFocus }
}
