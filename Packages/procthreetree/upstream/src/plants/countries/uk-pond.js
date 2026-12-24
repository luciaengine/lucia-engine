import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// Height includes a representative submerged section. Stature sets the
// waterline for floating leaves and the last leafy node on submerged shoots.
// prettier-ignore
export const plants = [
  plant(1606, 'Marsh Pennywort', 'Hydrocotyle vulgaris', 'Wildlife farm',
    'marsh bog wet grassland pond margin', 'aquatic creeping round peltate white umbel',
    'Trace the veins from the central stalk to the scalloped rim. Small pale flower whorls sit well below the leaves.',
    flower(.1,1.04,'#53973d','#ffefe2','pennywort',5,.013,'#b8826d',23,.18,.18,.89)),
  plant(1646, 'Broad-Leaved Pondweed', 'Potamogeton natans', 'Wildlife farm',
    'pond lake canal slow river', 'aquatic floating oval leathery green spike',
    'Compare the narrow submerged leaf stalks with the broad floating blades, pale flexible joints and dense upright spikes.',
    flower(1.09,.39,'#517734','#acaa4d','natans',16,.067,'#80522e',6,.09,.024,.89)),
  plant(1661, 'Spiked Water-Milfoil', 'Myriophyllum spicatum', 'Wildlife farm',
    'pond lake canal slow river', 'aquatic submerged feathery whorled red spike',
    'Count four feather-like leaves at each whorl and look for spaced tiers of reddish flowers above the water.',
    flower(.64,.28,'#568035','#b35648','milfoil',9,.124,'#f4c57c',5,.057,.019,.81)),
  plant(1667, 'Water Starwort', 'Callitriche stagnalis', 'Wildlife farm',
    'pond ditch pool slow stream', 'aquatic mat floating paired rosette spatulate',
    'Follow the opposite leaf pairs up to starry rosettes of spoon-shaped leaves with tiny flowers tucked into their axils.',
    flower(.08,.98,'#69a54b','#eee8ab','starwort',5,.009,'#a58a39',17,.163,.04,.91)),
  plant(1674, 'Curled Pondweed', 'Potamogeton crispus', 'Wildlife farm',
    'pond lake river canal', 'aquatic submerged alternate wavy toothed reddish spike',
    'Look for alternating stalkless leaves with crimped, finely toothed edges below short reddish spikes.',
    flower(.61,.47,'#7b8138','#ae5c43','crispus',7,.04,'#733929',5,.139,.011,.885)),
  plant(1688, 'Fringed Water-Lily', 'Nymphoides peltata', 'Wildlife farm',
    'pond lake canal sheltered water', 'aquatic floating heart shaped fringed yellow',
    'Compare the wavy, slit leaves with loose clusters of yellow flowers, each divided into five fringed lobes.',
    flower(.142,1.36,'#517c38','#ffe328','fringeLily',5,.129,'#e59910',10,.285,.276,.57)),
  plant(1692, 'Yellow Water-Lily', 'Nuphar lutea', 'Wildlife farm',
    'pond lake canal slow river', 'aquatic floating oval yellow solitary cup',
    'Look between the deeply notched oval leaves for a solitary golden cup with five rounded sepals and a flat, rayed stigma.',
    flower(.32,1.48,'#447542','#ffd620','nuphar',5,.087,'#ec9512',10,.372,.284,.63)),
  plant(1709, 'Frogbit', 'Hydrocharis morsus-ranae', 'Wildlife farm',
    'pond ditch sheltered still water', 'aquatic floating rosette white yellow stolons',
    'Compare the small heart-shaped leaves and trailing roots with the three white petals surrounding a yellow centre.',
    flower(.087,1.38,'#779543','#fffffa','frogbit',3,.134,'#ffbf17',6,.197,.204,.58)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const { PI, cos, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const at = (base, a, r, y = 0) => base.clone().addScaledVector(radial(a), r).addScaledVector(up, y)

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const penny = s.form === 'pennywort',
    frog = s.form === 'frogbit',
    cup = s.form === 'nuphar'
  const broad = s.form === 'natans',
    milfoil = s.form === 'milfoil',
    crisp = s.form === 'crispus'
  const star = s.form === 'starwort',
    fringe = s.form === 'fringeLily'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const spent = stage === 'dry' || stage === 'ripe'
  const fade = stage === 'dry' ? 0.93 : stage === 'faded' ? 0.51 : stage === 'ripe' ? 0.25 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#a78945'), fade)
  const tips = new Color(p.tips).lerp(new Color('#d9b376'), fade)
  const core = new Color(s.core).lerp(new Color('#7a492a'), fade)
  const stalk = leaf.clone().lerp(new Color(milfoil || crisp ? '#b45947' : '#c3c970'), 0.47)
  const blotch = new Color('#662d41')
  const vary = (amount = 0.46) => 1 + (rng() - 0.5) * p.variation * amount
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.32 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const drift = p.lean + (p.variant === 'windswept' ? p.spread * 0.13 : 0)
  // Preserve the continuity of fine stalks when rasterising the 64px tiles.
  const pixel = batch.geometry ? 0 : 2 / (p.resolution - 8)
  const line = (star ? 0.98 : 1.22) * s.spread * pixel
  const stem = (base, end, r, colour = stalk) =>
    tube(base, end, Math.max(line, r), Math.max(line, 0.8 * r), colour, 5)
  let bloomFocus
  function focus(point, radius, a, elevation) {
    if (!bloomFocus || penny)
      bloomFocus = [
        ...point.clone().multiplyScalar(p.height),
        radius * p.height,
        ...radial(a).addScaledVector(up, elevation).normalize(),
      ]
  }

  // Sweep from one side of the sinus to the other. Only pennywort closes
  // the circle, with the petiole inserted in the centre of the shield.
  function pad(base, a, scale) {
    const length = s.bladeLength * scale,
      width = s.bladeWidth * scale
    const colour = leaf.clone().multiplyScalar(vary(0.86))
    const slope = (rng() - 0.5) * (penny ? 0.86 : 0.35)
    const extent = penny ? PI : PI - (cup ? 0.15 : 0.065)
    const offset = penny ? 0 : cup ? 0.46 : 0.28
    const forward = radial(a),
      side = radial(a + PI / 2)
    const steps = 80
    for (let j = 0; j <= 8; j++) {
      const t = 0.002 + (0.998 * j) / 8
      for (let i = 0; i <= steps; i++) {
        const angle = extent * (1 - (2 * i) / steps)
        const lobe = cos(10 * angle)
        const edge = penny ? 1 - 0.08 * ((1 - lobe) / 2) ** 3 : 1 + 0.02 * sin(9 * angle + a)
        const x = sin(angle) * edge * t,
          z = (cos(angle) + offset) * edge * t
        const ripple = penny ? 0.065 * lobe : (fringe ? 0.082 : 0.03) * sin(angle * 7 + a)
        const pos = base
          .clone()
          .addScaledVector(forward, z * length)
          .addScaledVector(side, x * width)
        pos.y += length * (slope * x + t * (0.26 - 0.23 * t + ripple * t)) + pixel * 0.82 * z
        const vein = (i % 8 === 0 ? 0.22 : 0) * (1 - 0.67 * t)
        const shade = colour
          .clone()
          .multiplyScalar(0.78 + 0.29 * t + 0.035 * lobe + vein + 0.07 * sin(6 * z + a))
        if (fringe && sin(18 * x + a) * cos(13 * z) > 0.74) shade.lerp(blotch, 0.45)
        batch.vertex(pos.multiplyScalar(p.height), up, 0.625 + 0.1 * x, 0.6 + 0.085 * z, shade)
        const k = batch.count - 1
        if (i && j) batch.quad(k - steps - 2, k - steps - 1, k, k - 1)
      }
    }
  }

  function waterFlower(base, a, r) {
    focus(at(base, a, 0, r * 0.32), 1.36 * r, a, 1.8)
    if (buds || spent) {
      bead(at(base, a, 0, r * 0.37), up, 0.48 * r, 0.68 * r, spent ? stalk : leaf, 12, 8, 'ribbed')
      if (cup && spent) bead(at(base, a, 0, r), up, 0.32 * r, 0.09 * r, core, 14)
      return
    }
    for (let j = 0; j < s.count; j++) {
      const angle = a + (j * 2 * PI) / s.count
      if (!cup)
        blade(base, up, radial(angle + PI / s.count), r * 0.56, r * 0.12, -0.18 * r, 0.08 * r, stalk)
      blade(
        base,
        up,
        radial(angle),
        r * (1 + 0.048 * sin(angle)),
        r * (frog ? 0.63 : cup ? 0.62 : 0.36),
        r * (cup ? 1.04 : 0.26) * (1 + 0.12 * cos(3 * angle)),
        -r * (cup ? 0.33 : 0.09),
        cup ? tips : core,
        {
          panel: 1,
          shape: 0.48,
          flare: 0.81,
          fold: cup ? 0.47 : 0.24,
          ripple: cup ? 0.03 : 0.095,
          rows: fringe ? 48 : 17,
          cols: 8,
          serration: fringe ? 0.105 : 0,
          tipColour: tips,
          phase: angle,
          torsion: 0.11 * sin(angle),
        },
      )
    }
    const centre = at(base, a, 0, r * (cup ? 0.58 : 0.08))
    if (cup) bead(at(base, a, 0, 0.28 * r), up, 0.32 * r, 0.32 * r, core, 16, 7)
    bead(centre, up, 0.255 * r, 0.18 * r, core, 16, 6)
    for (let j = 0; j < (cup ? 28 : 9); j++) {
      const b = a + turn * j
      const point = at(centre, b, r * (cup ? 0.39 : 0.18), r * (0.07 + 0.025 * cos(b)))
      const axis = radial(b).multiplyScalar(0.4).add(up).normalize()
      bead(point, axis, 0.057 * r, r * (cup ? 0.32 : 0.14), cup ? tips : core, 6, 4)
    }
    if (cup) {
      const disk = at(centre, a, 0, 0.17 * r)
      bead(disk, up, 0.31 * r, 0.081 * r, tips, 24)
      for (let j = 0; j < 12; j++)
        blade(
          at(disk, a, 0, 0.081 * r),
          up,
          radial(a + (j * PI) / 6),
          0.29 * r,
          0.019 * r,
          -0.045 * r,
          0.013 * r,
          core,
          { rows: 4, cols: 2 },
        )
    }
  }

  function floating(root, a, i) {
    const joint = frog ? root : at(root, a + sin(i * 4), 0.14 * vary(), 0.28)
    if (frog) {
      for (let j = 0; j < 7; j++)
        blade(
          joint,
          up,
          radial(a + j * turn),
          0.11 * vary(),
          Math.max(0.006, line * 0.61),
          -0.47 * (0.45 + 0.55 * rng()),
          -0.1,
          stalk,
          { cols: 2, shape: 0.29, torsion: 0.42 },
        )
    } else {
      joint.x += drift * joint.y
      stem(root, joint, cup ? 0.014 : 0.009)
    }
    if (penny) {
      const top = at(joint, a, 0.14, s.stature * (0.61 + 0.39 * rng()) - joint.y)
      top.x += drift * (top.y - joint.y)
      stem(joint, top, 0.006)
      pad(top, a, vary())
      if (i % 3) return
      const head = at(root, a + 0.92, 0.23, 0.42 * vary())
      stem(root, head, 0.004)
      focus(at(head, a, 0, 0.021), 0.063, a + 0.92, 0.63)
      for (let j = 0; j < 9; j++) {
        const b = a + turn * j
        const floret = at(head, b, 0.021, 0.004 * j)
        stem(head, floret, 0.002)
        bead(floret, up, 0.007, 0.007, buds ? stalk : core, 9, 6)
        if (!buds && !spent)
          for (let k = 0; k < s.count; k++)
            blade(
              at(floret, b, 0, 0.006),
              up,
              radial(b + (k * 2 * PI) / s.count),
              s.size,
              0.005,
              0.005,
              -0.001,
              tips,
              { panel: 1, cols: 4, rows: 6, shape: 0.51, flare: 0.8 },
            )
      }
      return
    }
    for (let j = 0; j < (frog ? 5 : 1); j++) {
      const b = a + j * turn + sin(7 * i) * 1.1
      const top = at(joint, b, frog ? 0.21 * vary() : 0.23, s.stature - joint.y + 0.05 * (rng() - 0.5))
      top.x += drift * (top.y - joint.y)
      stem(joint, top, cup ? 0.011 : 0.007)
      pad(top, b, vary())
    }
    if (i % (cup ? 5 : fringe ? 3 : 2)) return
    const node = cup ? root : joint
    for (let j = 0; j < (cup || frog ? 1 : 2); j++) {
      const b = a + (cup ? 0.91 : PI) + j * 1.65
      const point = at(node, b, frog ? 0.062 : 0.21, 0.89 - node.y - 0.08 * rng() - 0.073 * j)
      point.x += drift * (point.y - node.y)
      stem(node, point, cup ? 0.015 : 0.009)
      waterFlower(point, b, s.size * (1 - 0.18 * j))
    }
  }

  function spike(top, a) {
    const r = s.size
    const base = at(top, a, 0.012, crisp ? 0.061 : 0.021)
    const end = at(base, a, 0, r * (1 - 1 / s.count))
    stem(top, base, 0.002)
    stem(base, end, 0.0022, buds ? leaf : milfoil ? stalk : core)
    focus(base.clone().lerp(end, 0.5), 0.67 * r, a, 0.48)
    for (let j = 0; j < s.count; j++) {
      const width = (milfoil ? 0.0038 : 0.0028) * (buds ? 0.61 : 1) * (1 - 0.23 * (j / s.count) ** 3)
      for (let k = 0; k < 4; k++) {
        const b = a + j * 0.78 + (k * PI) / 2
        const point = at(base, b, width, (r * j) / s.count)
        bead(point, up, width, width * 1.15, buds ? stalk : spent ? core : tips, 8, 5)
        if (milfoil)
          blade(point, up, radial(b), 0.003, 0.0014, 0.008, -0.002, stalk, { rows: 4, cols: 2 })
        if (!buds && !spent && (!milfoil || j > 3))
          bead(at(point, b, width * 0.79, width * 0.45), up, 0.44 * width, 0.58 * width, core, 5, 3)
      }
    }
  }

  // Each of the four leaves at a milfoil node has a midrib bearing
  // paired, threadlike pinnae, progressively shorter near its tip.
  function feather(node, a, length, lift) {
    const tip = at(node, a, length * cos(lift), length * sin(lift))
    tube(node, tip, 0.00094, 0.00045, stalk, 4)
    for (let j = 0; j < 13; j++) {
      const t = (j + 1) / 14
      const point = node.clone().lerp(tip, t)
      const size = s.bladeWidth * (1.1 - 0.68 * t * t) * vary()
      for (const side of [-1, 1])
        blade(
          point,
          up,
          radial(a + side * (1.01 - 0.38 * t)),
          size,
          Math.max(0.00072, line * 0.37),
          size * (0.54 + lift),
          -0.09 * size,
          leaf,
          { rows: 3, cols: 1, shape: 0.27, torsion: side * 0.7 },
        )
    }
  }

  function shoot(root, a, i, branch = false) {
    const nodes = branch ? 7 : star ? 6 : milfoil ? 15 : crisp ? 19 : 12
    const height = branch ? 0.33 : s.stature - rng() * (broad ? 0.01 : star ? 0.034 : i ? 0.12 : 0)
    const sway = p.spread * (star ? 0.102 : 0.14) * vary()
    const bend = rng() * PI
    let prev = root,
      last
    for (let j = 1; j <= nodes; j++) {
      const t = j / nodes
      const node = at(root, a, p.spread * (branch ? 0.36 : 0.061) * t, height * t)
      node.addScaledVector(radial(a + bend), sway * sin(5 * t) * (1 - 0.76 * t))
      node.x += drift * height * t
      stem(prev, node, star ? 0.006 : 0.0023)
      last = prev
      prev = node
      if (milfoil) {
        for (let k = 0; k < 4; k++)
          feather(
            node,
            a + 0.51 * j + (k * PI) / 2,
            s.bladeLength * vary(),
            0.1 + 0.82 * t ** 4 + 0.21 * rng(),
          )
      } else if (star && j < nodes) {
        for (const side of [0, PI])
          blade(
            node,
            up,
            radial(a + (j * PI) / 2 + side),
            0.123,
            0.013,
            0.045 + 0.027 * sin(j),
            0.025,
            leaf,
            { shape: 0.42, cols: 2 },
          )
      } else if (crisp || (broad && j < nodes - 2)) {
        if (crisp && !branch && j === 9) shoot(node, a + PI, i, true)
        const b = a + PI * j + 0.15 * j + rng() * 0.32
        const length = s.bladeLength * vary() * (crisp ? 1 - 0.49 * t ** 4 : 1.63)
        blade(
          node,
          up,
          radial(b),
          length,
          crisp ? s.bladeWidth : Math.max(0.0022, line * 0.9),
          length * (0.1 + (crisp ? 0.34 : 0.61) * t),
          length * 0.14,
          leaf.clone().multiplyScalar(vary()),
          {
            shape: crisp ? 0.24 : 0.4,
            rows: crisp ? 38 : 9,
            cols: crisp ? 6 : 2,
            torsion: vary() * sin(j),
            phase: j,
            ripple: crisp ? 0.81 : 0,
            serration: crisp ? 0.1 : 0,
          },
        )
      }
    }
    if (branch) {
      // Short overlapping leaves enclose the axillary overwintering bud.
      if (spent || stage === 'faded')
        for (let j = 0; j < 7; j++)
          blade(prev, up, radial(a + j * turn), 0.012, 0.006, 0.034, -0.009, core, { serration: 0.22 })
    } else if (star) {
      focus(prev, 0.18, a, 2.3)
      for (let j = 0; j < s.count; j++)
        for (const side of [0, PI]) {
          const b = a + j * 1.36 + side
          const length = s.bladeLength * (1 - j * 0.13) * vary() * (buds ? 0.73 : 1)
          blade(
            prev,
            up,
            radial(b),
            length,
            (s.bladeWidth * length) / s.bladeLength,
            0.016 * j + 0.023 * sin(b),
            0.007 + pixel * 0.73,
            leaf.clone().multiplyScalar(vary()),
            { shape: 0.61, flare: 1.55, rows: 9, cols: 4 },
          )
          if (j === 2) {
            const flower = at(prev, b, 0.016, 0.027)
            tube(prev, flower, 0.002, 0.001, stalk, 4)
            bead(flower, up, s.size, 0.008, buds ? leaf : spent ? core : tips, 9, 5)
          }
        }
    } else {
      if (broad)
        for (let j = 0; j < 6; j++) {
          const b = a + turn * j + 0.36 * rng()
          const node = prev.clone().lerp(last, j / 6)
          const joint = at(node, b, 0.033 + 0.029 * rng(), prev.y - node.y - 0.005)
          stem(node, joint, 0.0016)
          const base = at(joint, b, 0.008, 0.005 + 0.008 * (rng() - 0.5))
          tube(joint, base, 0.002, 0.002, stalk.clone().multiplyScalar(1.47))
          blade(
            base,
            up,
            radial(b),
            s.bladeLength * vary(),
            s.bladeWidth * vary(),
            (0.012 + 1.47 * pixel) * sin(b),
            0.004 + 0.52 * pixel,
            leaf.clone().multiplyScalar(vary()),
            { shape: 0.55, flare: -0.61, fold: 0.14, rows: 14, cols: 8, torsion: 0.19 * cos(b) },
          )
        }
      spike(prev, a)
    }
  }

  const phase = rng() * 2 * PI
  const upright = broad || milfoil || crisp || star
  const extent = star ? 0.68 : penny ? 0.58 : upright || frog ? 0.51 : 0.36
  const runners = []
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + 0.24 * rng()
    const reach = p.spread * Math.sqrt((i + 0.14) / count) * extent
    const root = radial(a).multiplyScalar(reach)
    if (upright) shoot(root, a, i)
    else {
      // Frogbit stolons link floating rosettes just under the surface.
      // Pennywort and the rooted lilies spread along the bottom instead.
      if (frog) {
        root.y = 0.49
        root.x += drift * root.y
      }
      if (i) {
        const near = runners.reduce((x, y) =>
          root.distanceToSquared(x) < root.distanceToSquared(y) ? x : y,
        )
        const mid = near
          .clone()
          .lerp(root, 0.5)
          .addScaledVector(radial(a + 1.1), 0.072)
        mid.y += 0.037 * sin(a)
        const radius = cup ? 0.036 : 0.009
        stem(near, mid, radius)
        stem(mid, root, radius)
        bead(root, up, radius * 1.36, radius, stalk, 8)
      }
      runners.push(root)
      floating(root, a, i)
    }
  }
  return { count, bloomFocus }
}
