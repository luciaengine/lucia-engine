import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { plant, vegetable } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1605, "Asparagus 'Connover's Colossal'", 'Asparagus officinalis', 'Wildlife farm',
    'sunny well-drained allotment garden', 'crop perennial spear feathery yellow-green berry',
    'Compare the purple-tipped spring spears with the airy mature sprays of needle-like cladodes and hanging pale bells.',
    vegetable(1.32,.43,'#6a983a','#f2edb0','asparagus',6,.005,'#d13624',4,.021,.0009,.96)),
  plant(1630, 'Horseradish', 'Armoracia rusticana', 'Wildlife farm',
    'garden allotment verge damp disturbed ground', 'crop perennial rosette toothed white raceme',
    'Compare the long, wavy, toothed rosette leaves with the small stem leaves beneath sprays of four-petalled white flowers.',
    vegetable(1.06,.59,'#4b842c','#fffef7','horseradish',4,.006,'#daca49',2,.454,.067,.96)),
  plant(1635, 'Rhubarb', 'Rheum rhabarbarum', 'Wildlife farm',
    'moist fertile garden allotment', 'crop perennial red stalk broad cream panicle',
    'Trace the thick red petioles into the radiating veins of the crinkled blades below the tall, branched cream panicle.',
    vegetable(1.34,.64,'#51843e','#f4f2cf','rhubarb',6,.0036,'#cbce76',1,.306,.169,.979)),
  plant(1673, 'Cardoon', 'Cynara cardunculus', 'Wildlife farm',
    'sunny well-drained garden field', 'crop perennial silver pinnate spiny violet-purple thistle',
    'Look for the silver, deeply cut leaves and pointed spreading bracts around the violet brushes, smaller than those of globe artichoke.',
    vegetable(1.58,.57,'#88a895','#9357d9','cardoon',139,.026,'#dcacff',1,.478,.115,.924)),
  plant(1676, "Globe Artichoke 'Gros Vert de Laon'", 'Cynara scolymus', 'Wildlife farm',
    'sunny sheltered garden allotment', 'crop perennial grey-green lobed purple thistle',
    'Compare the large round heads in overlapping fleshy green scales with the smaller, spikier heads of cardoon.',
    vegetable(1.76,.51,'#719783','#a349d6','artichoke',192,.043,'#eda8ff',1,.418,.099,.886)),
  plant(1686, 'Fibre Flax', 'Linum usitatissimum', 'Wildlife farm',
    'sunny field arable well-drained', 'crop annual fibre blue narrow capsule',
    'Follow the slender stems with close-set narrow leaves to the high forks bearing five sky-blue petals or round capsules.',
    vegetable(.97,.265,'#589663','#578aff','flax',5,.016,'#f5ebaf',10,.036,.0027,.969)),
  plant(1690, 'Scorzonera', 'Scorzonera hispanica', 'Wildlife farm',
    'sunny garden allotment cultivated field', 'crop perennial lanceolate yellow ligulate rosette',
    'Compare the long, tapering leaves at the base with the short overlapping green bracts cupping each head of yellow strap florets.',
    vegetable(.84,.42,'#508648','#ffdc16','scorzonera',34,.024,'#ed9714',3,.362,.025,.952)),
].map(record => ({ ...record, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, a, reach, rise = 0) =>
  base.clone().addScaledVector(radial(a), reach).addScaledVector(up, rise)

// One puckered sheet per rhubarb leaf. Seven ridges radiate from the
// petiole, with the two rear lobes turning back around the basal sinus.
function rhubarbBlade(batch, height, foot, a, length, width, rise, colour) {
  const forward = radial(a), side = radial(a + Math.PI / 2)
  const steps = 72
  for (let j = 0; j <= 10; j++) {
    const t = (j + .01) / 10.01
    for (let i = 0; i <= steps; i++) {
      const u = 2 * i / steps - 1, angle = u * 2.76
      const vein = Math.cos(3 * Math.PI * u)
      const scallop = .044 * Math.cos(14 * Math.PI * u) + .026 * Math.sin(33 * Math.PI * u)
      const r = t * (1 - .78 * u ** 8) * (.96 + .04 * vein + scallop)
      const x = r * Math.sin(angle), y = r * Math.cos(angle)
      const point = foot.clone().addScaledVector(forward, length * (y + .32 * x * x))
        .addScaledVector(side, width * x)
      point.y += rise * y + length * (.16 * x * x + .46 * t * (1 - t)
        + .046 * t * vein + t * t * (.056 * Math.sin(34 * u + a) + scallop))
      const tint = colour.clone().multiplyScalar(.83 + .14 * vein + .15 * t)
      if (i % 12 === 0) tint.lerp(new Color('#c2cd80'), .51 * (1 - t))
      batch.vertex(point.multiplyScalar(height), up, .625 + .105 * x, .625 + .105 * y, tint)
      const k = batch.count - 1
      if (i && j) batch.quad(k - steps - 2, k - steps - 1, k, k - 1)
    }
  }
}

function draw(p, s, batch, rng) {
  const { tube, bead, blade } = surfaces(batch, p)
  const asparagus = s.form === 'asparagus', flax = s.form === 'flax'
  const rhubarb = s.form === 'rhubarb', radish = s.form === 'horseradish'
  const cardoon = s.form === 'cardoon', cynara = cardoon || s.form === 'artichoke'
  const stage = p.farmStage ?? p.variant
  const young = stage === 'young', closed = young || stage === 'buds'
  const ripe = stage === 'ripe', dry = stage === 'dry', spent = ripe || dry
  const fade = dry ? .96 : stage === 'faded' ? .48 : ripe ? .16 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b18a4a'), fade)
  const stalk = leaf.clone().lerp(new Color('#d6db97'), .26)
  const tips = new Color(p.tips).lerp(new Color('#d9b77c'), fade)
  const core = new Color(s.core).lerp(new Color('#a37d4a'), fade)
  const straw = new Color('#ecdcac')
  const density = p.density * (p.variant === 'sparse' ? .5 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const phase = rng() * 2 * Math.PI
  const vary = (range = .48) => 1 + (rng() - .5) * p.variation * range
  // Preserve a connected silhouette on low-resolution projected cards.
  const line = batch.geometry ? 0 : 2.25 * s.spread / ((p.resolution ?? 512) - 8)
  const stem = (from, to, base, tip) =>
    tube(from, to, Math.max(line, base), Math.max(line, tip), stalk, 5)
  let bloomFocus
  function focus(point, radius, axis) {
    bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...axis]
  }

  function asparagusShoot(point, a, first) {
    if (young) {
      const purple = new Color('#73455c')
      bead(point(.928), up, .009, .03, purple, 9, 6, 'cone')
      for (let j = 0; j < 21; j++) {
        const t = .95 - .88 * (j / 21) ** 2
        const dir = radial(a + turn * j)
        blade(point(t), dir, up, .023, .009, .009, .004, leaf,
          { tipColour: purple, shape: .88, rows: 6 })
      }
      if (first) focus(point(.94), .057, radial(a))
      return
    }
    // Arching secondary sprays bear fascicles of short, fine cladodes.
    for (let j = 0; j < 16; j++) {
      const t = .24 + .049 * j, angle = a + turn * j
      const base = point(t), length = p.spread * (.65 - .36 * t) * (1 - t ** 6) * vary()
      const elbow = at(base, angle, length * .51, .16 * (1 - t))
      const end = at(elbow, angle + .16, length * .49, .012 - length * .34)
      stem(base, elbow, .0019, .0012)
      stem(elbow, end, .0012, .00045)
      for (let k = 0; k < 9; k++) {
        const node = k < 4 ? base.clone().lerp(elbow, (k + 1) / 4) : elbow.clone().lerp(end, (k - 3) / 5)
        const b = angle + (k % 2 ? 1 : -1) * (.53 + .7 * rng())
        const tip = at(node, b, (.027 + length * .26) * vary(), (rng() - .62) * .089)
        tube(node, tip, .00093, .0004, stalk, 3)
        const green = leaf.clone().multiplyScalar(vary(1.2))
        for (let m = 1; m <= 5; m++) {
          const joint = node.clone().lerp(tip, m / 5)
          for (let n = -1; n <= 1; n++)
            blade(joint, up, radial(b + n * .61), s.bladeLength * vary(), s.bladeWidth,
              .014 * (rng() - .86), .002, green, { rows: 2, cols: 2 })
        }
        if (k !== 7) continue
        if (first && j === 12) focus(at(node, b, .004, -.012), .016, radial(angle + .49))
        if (dry) continue
        const flower = at(node, b, .004, -.012)
        tube(node, flower, .0006, .0004, stalk, 4)
        if (ripe || closed)
          bead(flower, up, ripe ? Math.max(.005, line) : .002, .005, ripe ? core : stalk, 10, 6)
        else {
          for (let m = 0; m < s.count; m++)
            blade(flower, up, radial(b + m * Math.PI / 3), .003, .0015, -s.size, -.001,
              tips, { panel: 1, rows: 4, cols: 2, flare: .7 })
        }
      }
    }
  }

  function foliage(node, a, scale, upright, basal) {
    const length = s.bladeLength * scale, width = s.bladeWidth * scale
    const colour = leaf.clone().multiplyScalar(vary(1.1) * (.77 + .47 * upright))
    if (rhubarb) {
      const foot = at(node, a, length * (.86 - upright * .59), length * (.56 + upright * .78))
      const pink = new Color('#b22f43').lerp(stalk, fade)
      const mid = node.clone().lerp(foot, .6).addScaledVector(up, length * .064)
      tube(node, mid, .014 * scale, .012 * scale, pink, 10)
      tube(mid, foot, .012 * scale, .009 * scale, pink.lerp(stalk, .31), 10)
      rhubarbBlade(batch, p.height, foot, a, length, width, length * (upright * .91 - .5), colour)
      return
    }
    const reach = length * Math.sqrt(1 - upright * upright), rise = length * upright
    if (cynara) {
      // Pale curved rib with forward-swept, toothed lobes on both sides.
      const rib = t => at(node, a, reach * t, rise * t + length * .72 * t * (1 - t))
      const pairs = basal ? 8 : 5
      for (let j = 0; j <= pairs; j++) {
        const t = j / (pairs + 1)
        const next = rib((j + 1) / (pairs + 1))
        tube(rib(t), next, .009 * scale * (1 - t), .009 * scale * (1 - t - .8 / (pairs + 1)), stalk)
        if (!j) continue
        const span = width * Math.sin(Math.PI * t) ** .68
        for (const side of [-1, 1]) {
          const dir = radial(a + side * (1.15 - .53 * t))
          blade(rib(t), up, dir, span * 1.13, span * (cardoon ? .39 : .52),
            span * (.13 + upright * .37 - .5 * t), span * .24, colour,
            { shape: .62, ripple: .23, phase: a + j, serration: cardoon ? .42 : .23, rows: 10 })
        }
      }
      blade(rib(.81), up, radial(a), reach * .26, width * .43, rise * .23 - length * .13,
        length * .026, colour, { serration: .24, rows: 12 })
      return
    }
    const foot = radish && basal ? at(node, a, reach * .17, length * .26) : node
    if (foot !== node) tube(node, foot, .005, .003, stalk)
    blade(foot, up, radial(a), reach, width, rise, length * (flax ? .04 : .14), colour, {
      shape: radish ? .46 : .76, flare: radish ? .28 : -.74, fold: .28,
      torsion: rng() - .5, ripple: radish ? .25 : .07, phase: a,
      serration: radish ? .065 : 0, rows: radish ? 28 : flax ? 5 : 12, cols: flax ? 2 : 6,
    })
  }

  // Rhubarb has a compound panicle of tiny six-tepalled flowers.
  // Horseradish racemes continue past open crosses into a tip of buds.
  function spray(base, end, a) {
    stem(base, end, rhubarb ? .003 : .0016, .0009)
    const r = Math.max(s.size, .68 * line)
    for (let j = 0; j < 14; j++) {
      const t = j / 13, b = a + j * turn
      const node = base.clone().lerp(end, t)
      const joint = at(node, b, (rhubarb ? .034 : .018) * (1 - .81 * t), spent && radish ? .024 : .014)
      tube(node, joint, .001, .0006, stalk, 4)
      for (let k = 0; k < (rhubarb ? 5 : 1); k++) {
        const angle = b + k * turn
        const flower = rhubarb ? at(joint, angle, .004, (k - 2) * .003) : joint
        if (rhubarb) tube(joint, flower, .0005, .0003, stalk, 3)
        if (closed || j > 10 || spent) {
          const pod = spent && rhubarb
          bead(flower, radial(angle), r * (pod ? 1.08 : .61), r * (spent ? .38 : .54),
            pod ? new Color('#b37d47') : spent || !closed ? stalk : leaf, pod ? 3 : 6, 3)
          continue
        }
        const axis = radial(angle).addScaledVector(up, .45 + t).normalize()
        const around = frame(axis)
        bead(flower, axis, r * .28, r * .26, core, 5, 2)
        for (let m = 0; m < s.count; m++)
          blade(flower, axis, around(angle + m * 2 * Math.PI / s.count), r, r * .46,
            r * (rhubarb ? .63 : .27), -.1 * r, tips,
            { panel: 1, rows: rhubarb ? 2 : 5, cols: 2, flare: .84, shape: .48 })
      }
    }
  }

  function globe(base, a, r, bud) {
    const centre = at(base, a, 0, .78 * r)
    const green = leaf.clone().lerp(new Color(cardoon ? '#783d5a' : '#81a037'), .62 * (1 - fade))
    bead(centre, up, .85 * r, .94 * r, green, 14, 9)
    // Overlapping ranks cup the receptacle. Cardoon phyllaries end in
    // narrow divergent points, the cultivar's scales curl back over the bud.
    for (let j = 0; j < 48; j++) {
      const t = j / 47, angle = a + j * turn
      const radius = .84 * Math.sin(.42 + t * 1.78)
      const foot = at(base, angle, radius * r, r * t * 1.28)
      const reach = cardoon ? 1.13 - .88 * t : .52 - t * (bud ? 1.16 : .56)
      blade(foot, radial(angle), up, r * (.82 - .15 * t), r * (cardoon ? .26 : .38),
        reach * r, r * (cardoon ? .045 : .22), green.clone().multiplyScalar(vary(1.36)), {
          shape: cardoon ? .93 : .56, fold: -.41, flare: cardoon ? -1.18 : -.32,
          tipColour: cardoon ? straw : stalk, rows: 8,
        })
    }
    if (bud) return
    const brush = at(centre, a, 0, .72 * r)
    const colour = spent ? new Color('#c2a06c') : tips
    bead(brush, up, r * .77, r * .51, colour, 14, 6)
    for (let j = 0; j < s.count; j++) {
      const t = Math.sqrt(j / s.count), angle = a + turn * j
      const foot = at(brush, angle, r * t * .71)
      blade(foot, up, radial(angle + .35 * Math.sin(j)), r * (.09 + t * .43), r * .046,
        r * (1.12 - .27 * t * t) * vary(), .08 * r, colour.clone().multiplyScalar(vary(1.4)),
        { panel: 1, rows: 4, cols: 2, tipColour: spent ? straw : core })
    }
  }

  function smallHead(base, a, r, bud, primary) {
    const axis = radial(a).addScaledVector(up, (flax ? .81 : 1.94) + rng()).normalize()
    const around = frame(axis)
    const depth = flax ? .36 : 1.03
    const face = base.clone().addScaledVector(axis, depth * r)
    bead(base.clone().lerp(face, .54), axis, r * .31, r * depth * .59,
      spent && flax ? core : leaf, 8, 5)
    for (let j = 0; j < (flax ? 5 : 13); j++)
      blade(base, around(a + j * turn), axis, r * depth * vary(), r * .16, r * .27, r * .17,
        stalk, { rows: 5, cols: 2 })
    if (bud || (spent && flax)) {
      const capsule = flax && spent
      bead(face, axis, r * (capsule ? .31 : .22), r * (capsule ? .33 : .53),
        capsule ? new Color('#c39b59') : stalk, 15, 7, capsule ? 'ribbed' : 'cone')
    } else {
      bead(face, axis, r * .22, r * .19, core, 12, 5)
      const silk = spent ? straw : tips
      const rays = spent ? s.count * 3 : s.count
      for (let j = 0; j < rays; j++) {
        const dir = around(a + j * (flax ? 2 * Math.PI / 5 : turn))
        const tier = flax ? 0 : j / rays
        if (flax) {
          const stamen = face.clone().addScaledVector(dir, r * .16).addScaledVector(axis, r * .27)
          tube(face, stamen, .00038, .00022, core, 4)
          bead(stamen, axis, .00064, .0009, tips, 5, 3)
        }
        const rise = spent ? .26 + tier : .24 + tier * .47
        blade(face, axis, dir, r * (1 - .79 * tier ** 2) * vary(.29),
          r * (flax ? .445 : spent ? .012 : .076), r * rise, -.1 * r,
          flax ? new Color('#ceddff') : core, {
            panel: 1, tipColour: silk, shape: flax ? .51 : .12, flare: flax ? .96 : .56,
            notch: flax ? 0 : .048, rows: flax ? 12 : spent ? 4 : 8,
            cols: flax ? 8 : spent ? 2 : 4, torsion: .21,
          })
      }
    }
    if (primary) focus(face, r * 1.35, axis)
  }

  if (count && !asparagus && !flax) {
    const leaves = Math.max(5, Math.round((rhubarb ? 10 : cynara ? 13 : 21) * Math.min(1.3, density)))
    for (let i = 0; i < leaves; i++) {
      const t = i / leaves, a = phase + i * turn
      const foot = at(new Vector3(), a, .027 * (1 - t))
      foliage(foot, a, (1 - t * .19) * vary(.32), .16 + .76 * t + .06 * Math.sin(a * 3), true)
    }
  }
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i, spread = p.spread * Math.sqrt(i / count)
    const height = s.stature * (i ? .74 + rng() * .24 : 1) * (young ? asparagus ? .32 : .68 : 1)
    const bend = (asparagus && !young ? .29 : .11) * (rng() - .5) * p.variation
    const stemNode = t => {
      const base = flax ? .41 : asparagus ? .14 : .05
      const node = at(new Vector3(), a, spread * (base + t * (asparagus ? .095 : .22)), height * t)
      node.addScaledVector(radial(a + Math.PI / 2), bend * Math.sin(Math.PI * t))
      node.x += node.y * p.lean + (p.variant === 'windswept' ? .21 * p.spread * t * t : 0)
      return node
    }
    // Attach fine side shoots to the actual segmented stem, even on bends.
    const path = Array.from({ length: 13 }, (_, j) => stemNode(j / 12))
    const point = t => {
      const j = Math.min(11, Math.floor(t * 12))
      return path[j].clone().lerp(path[j + 1], t * 12 - j)
    }
    const radius = rhubarb ? .016 : cynara ? .012 : asparagus && young ? .009 : flax ? .0017 : .0046
    const girth = t => radius * (1 - t * (asparagus && young ? .12 : rhubarb ? .91 : .63))
    for (let j = 0; j < 12; j++)
      stem(path[j], path[j + 1], girth(j / 12), girth((j + 1) / 12))
    if (asparagus) {
      asparagusShoot(point, a, i === 0)
      continue
    }
    const nodes = flax ? 33 : rhubarb ? 4 : 8
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes
      const scale = flax ? 1 - .43 * t : (cynara ? .97 : .63) * (1 - .77 * t)
      foliage(point(.09 + t * (flax ? .82 : .71)), a + j * turn, scale * vary(), .24 + rng() * .66)
    }

    const forks = Math.max(1, Math.round((rhubarb ? 10 : radish ? 8 : cardoon ? 5 : flax ? 4 : 2)
      * Math.min(1, density)))
    const top = point(1)
    for (let j = 0; j <= forks; j++) {
      const t = j / (forks + 1), angle = a + j * turn
      const level = flax ? .77 : rhubarb ? .56 : radish ? .47 : .42
      const node = point(level + (.95 - level) * t)
      const width = p.spread * (flax ? .31 : rhubarb ? .21 : .5) * (1 - .72 * t) * vary()
      const end = j ? at(node, angle, width, (top.y - node.y) * (.27 + .59 * rng())) : top
      const joint = j ? node.clone().lerp(end, rhubarb ? .26 : .54)
        .addScaledVector(radial(angle), .26 * width) : point(.89)
      if (j) {
        const branch = rhubarb ? radius * .45 : radius
        stem(node, joint, branch * .61, branch * .44)
        if (!radish && !rhubarb) {
          stem(joint, end, radius * .44, radius * .34)
          foliage(joint, angle, flax ? .48 : cynara ? .33 : .22, .42)
        }
      }
      const bud = closed || (!spent && j === forks)
      const r = s.size * (j ? .8 : 1)
      if (rhubarb || radish) {
        spray(joint, end, angle)
        if (!i && !j) focus(joint.clone().lerp(end, .7), .059, radial(a).addScaledVector(up, .33).normalize())
      } else if (cynara) {
        globe(end, angle, r, bud)
        if (!i && !j) focus(at(end, a, 0, r * 1.31), r * 1.71, radial(a).addScaledVector(up, .55).normalize())
      } else smallHead(end, angle, r, bud, !i && !j)
    }
  }
  return { count, bloomFocus }
}
