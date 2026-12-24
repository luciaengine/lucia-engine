import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1601, 'Flowering Rush', 'Butomus umbellatus', 'Wildlife farm',
    'pond canal shallow water margin', 'aquatic perennial pink umbel sword leaves',
    'Compare the twisting sword leaves with the bare stem carrying a rounded umbel of pink flowers, each with three broad petals and three smaller pink sepals.',
    flower(.97,.365,'#62843b','#ffaec5','umbel',19,.016,'#972047',3,.81,.006,.846)),
  plant(1604, 'Water Forget-Me-Not', 'Myosotis scorpioides', 'Wildlife farm',
    'stream bank wet meadow pond', 'aquatic perennial blue pink buds curled cyme',
    'Follow the yellow-eyed blue flowers to the curl of pink buds at the tip, above narrow alternate leaves.',
    flower(.45,.45,'#52863e','#8cbfff','scorpioid',11,.011,'#ffcc24',7,.148,.024,.894)),
  plant(1623, 'Brooklime', 'Veronica beccabunga', 'Wildlife farm',
    'brook ditch stream edge shallow water', 'aquatic perennial succulent opposite blue speedwell',
    'Look for paired sprays of four-lobed blue flowers emerging from the axils of blunt, fleshy leaves on creeping stems.',
    flower(.34,.63,'#478444','#598bff','axillary',10,.013,'#fffbf0',6,.171,.055,.819)),
  plant(1648, 'Common Spike-Rush', 'Eleocharis palustris', 'Wildlife farm',
    'marsh pond edge shallow water', 'aquatic perennial sedge brown spikelet cylindrical',
    'Compare the reddish basal sheaths with the round green stems, each fertile stem ending in a single pointed brown spikelet.',
    flower(.72,.305,'#597e39','#814124','spikelet',30,.004,'#deb36f',47,.135,.003,.968)),
  plant(1651, 'Water Plantain', 'Alisma plantago-aquatica', 'Wildlife farm',
    'pond ditch wet mud shallow water', 'aquatic perennial rosette white whorled panicle',
    'Trace the broad oval leaves back to their long basal stalks and compare the tiers of fine branches bearing three-petalled white flowers.',
    flower(.86,.395,'#578936','#fff8ff','panicle',5,.008,'#eacd42',2,.233,.071,.87)),
  plant(1652, 'Bogbean', 'Menyanthes trifoliata', 'Wildlife farm',
    'bog fen pool margin peat', 'aquatic perennial trifoliate white fringed pink buds',
    'Look for clusters of three oval leaflets below the upright raceme, with pink buds above white stars fringed with fine hairs.',
    flower(.37,.7,'#5b913f','#fffdfb','fringe',16,.031,'#e7b643',3,.211,.071,.655)),
  plant(1653, 'Amphibious Bistort', 'Persicaria amphibia', 'Wildlife farm',
    'pond lake margin wet mud', 'aquatic perennial floating pink spike knotweed',
    'Compare the dense upright pink spikes with the long, nearly horizontal leaves and papery sheaths around the stem joints.',
    flower(.279,.976,'#476f3c','#f485ae','spike',72,.012,'#a42c63',5,.427,.09,.737)),
  plant(1681, 'Watercress', 'Nasturtium officinale', 'Wildlife farm',
    'chalk stream spring shallow running water', 'aquatic perennial pinnate white creeping',
    'Compare the large rounded end leaflet with the smaller lateral pairs and look for slender pods below the white four-petalled flowers.',
    flower(.41,.589,'#407d39','#fffef8','raceme',17,.011,'#dbcd58',5,.245,.043,.855)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const turn = Math.PI * (3 - Math.sqrt(5))
const at = (base, angle, reach, rise) =>
  base.clone().addScaledVector(radial(angle), reach).addScaledVector(up, rise)

// Height above the last stem node and framing radius, in units of plant height.
const focus = {
  umbel: [0.095, 0.14],
  scorpioid: [0.057, 0.083],
  axillary: [0.115, 0.123],
  spikelet: [0.012, 0.022],
  panicle: [0.057, 0.134],
  fringe: [0.143, 0.209],
  spike: [0.104, 0.152],
  raceme: [0.117, 0.079],
}

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const rush = s.form === 'umbel',
    sedge = s.form === 'spikelet'
  const plantain = s.form === 'panicle',
    bean = s.form === 'fringe'
  const brook = s.form === 'axillary',
    cress = s.form === 'raceme'
  const curled = s.form === 'scorpioid',
    bistort = s.form === 'spike'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young'
  const spent = stage === 'dry' || stage === 'ripe'
  const fade = stage === 'dry' ? 0.92 : stage === 'faded' ? 0.43 : stage === 'ripe' ? 0.22 : 0
  const aged = (colour, straw) => new Color(colour).lerp(new Color(straw), fade)
  const leaf = aged(p.leaf, '#af8b48'),
    tips = aged(p.tips, '#deb285')
  const core = aged(s.core, '#936934')
  const stem = leaf
    .clone()
    .lerp(new Color(brook || bistort || bean ? '#a24243' : '#b1c965'), sedge ? 0.07 : 0.32)
  const sheath = aged('#934b39', '#926533')
  const bud = rush || bean || curled ? aged(rush ? '#ae426b' : '#ef96ae', '#cf9c74') : stem
  const petalBase = rush || brook ? tips.clone().lerp(core, rush ? 0.52 : 0.68) : tips
  const vary = (range = 0.55) => 1 + (rng() - 0.5) * p.variation * range
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // A card view is only half the atlas width. Keep the fine pedicels visible
  // there without thickening the close-up model.
  const line = batch.geometry ? 0 : (2.55 * s.spread) / p.resolution
  function stalk(from, to, radius, colour = stem, taper = 0.78) {
    const sides = !line && radius < 0.003 ? 4 : 6
    tube(from, to, Math.max(radius, line), Math.max(radius * taper, line), colour, sides)
    return to
  }

  function leaflet(base, angle, length, width, rise) {
    blade(
      base,
      up,
      radial(angle),
      length,
      width,
      rise,
      length * (bistort ? 0.055 : 0.16),
      leaf.clone().multiplyScalar(vary()),
      {
        shape: brook || cress ? 0.39 : 0.68,
        flare: plantain || bistort ? -0.7 : 0.24,
        serration: brook ? 0.078 : 0,
        torsion: (rng() - 0.5) * (bistort ? 0.65 : 1.08),
        ripple: 0.083,
        phase: angle,
        rows: brook ? 16 : 10,
        cols: 4,
      },
    )
  }

  function foliage(base, angle, scale) {
    const length = s.bladeLength * scale,
      width = s.bladeWidth * scale
    if (cress) {
      const end = stalk(base, at(base, angle, 0.62 * length, (0.11 + rng() * 0.49) * length), 0.0034)
      for (const t of [0.32, 0.76]) {
        const node = base.clone().lerp(end, t)
        for (const side of [-1, 1])
          leaflet(
            node,
            angle + side * (1.53 - 0.35 * t),
            0.29 * length,
            0.64 * width,
            length * 0.08 * vary(),
          )
      }
      leaflet(end, angle, length * 0.43, width, 0.09 * length)
    } else {
      const petiole = bistort ? 0.21 : brook ? 0.08 : 0.035
      const node = stalk(base, at(base, angle, petiole * length, 0.04 * length), brook ? 0.008 : 0.004)
      leaflet(node, angle, length, width, length * (bistort ? 0.13 * rng() : 0.68 * rng() - 0.08))
    }
  }

  function basal(base, angle) {
    const blades = rush ? 12 : plantain ? 7 : 4
    for (let j = 0; j < blades; j++) {
      const a = angle + j * (rush ? Math.PI : turn) + 0.78 * rng()
      const size = s.bladeLength * (0.63 + 0.37 * rng())
      if (rush) {
        const reach = Math.min((0.14 + 0.73 * rng()) * p.spread, size * 0.91)
        blade(
          base,
          up,
          radial(a),
          reach,
          Math.max(s.bladeWidth, line),
          size - 0.5 * reach,
          0.45 * reach,
          leaf.clone().multiplyScalar(vary()),
          {
            shape: 0.29,
            flare: -0.88,
            fold: 0.7,
            torsion: 2.6 * rng(),
            rows: 16,
            cols: 2,
          },
        )
      } else {
        const petiole = stalk(
          base,
          at(base, a, 0.32 * p.spread * vary(0.94), 0.12 + rng() * 0.23),
          0.007,
        )
        for (const side of bean ? [-1, 0, 1] : [0])
          leaflet(
            petiole,
            a + side * 1.02,
            size * (side ? 0.84 : 1),
            s.bladeWidth * vary(),
            size * (0.19 + rng() * 0.72),
          )
      }
    }
  }

  function floret(base, a, radius, tilt, closed) {
    const axis = radial(a).multiplyScalar(tilt).add(up).normalize()
    const r = Math.max(radius, line * (bistort ? 1.27 : 2.03))
    const point = (h) => base.clone().addScaledVector(axis, r * h)
    if (spent && (rush || plantain)) {
      // A ring of flat achenes in Alisma, six larger upright follicles in Butomus.
      const around = frame(axis)
      const fruits = rush ? 6 : 12
      bead(base, axis, 0.34 * r, 0.12 * r, stem)
      for (let j = 0; j < fruits; j++) {
        const dir = around((j * 2 * Math.PI) / fruits)
        const fruit = point(0.16).addScaledVector(dir, 0.29 * r)
        bead(fruit, axis, (rush ? 0.145 : 0.091) * r, (rush ? 0.31 : 0.126) * r, sheath, 5, 3, 'cone')
      }
      return
    }
    if (spent || closed || buds) {
      if (spent && cress) stalk(base, point(3.8), 0.0026)
      else bead(point(0.36), axis, 0.39 * r, 0.6 * r, spent ? stem : bistort ? core : bud, 6, 4, 'cone')
      return
    }
    const petals = rush ? 6 : plantain ? 3 : cress || brook ? 4 : 5
    const outward = radial(a).projectOnPlane(axis).normalize()
    const opening = bean ? stalk(base, point(0.46), r * 0.16, tips, 1.51) : base
    const eye = bean ? opening : point(0.1)
    bead(eye, axis, r * (curled ? 0.29 : 0.21), r * 0.18, core, 7, 3)
    if (curled) bead(point(0.246), axis, r * 0.09, r * 0.04, sheath, 6, 3)
    for (let j = 0; j < petals; j++) {
      const dir = outward.clone().applyAxisAngle(axis, (j * 2 * Math.PI) / petals)
      const small = (rush && j % 2) || (brook && !j)
      const width = bean ? 0.218 : plantain ? 0.51 : small ? 0.28 : 0.394
      blade(
        opening,
        axis,
        dir,
        r * (small ? 0.76 : 1),
        r * width,
        r * (rush ? 0.48 : 0.21),
        r * -0.072,
        petalBase,
        {
          panel: 1,
          shape: bean ? 0.83 : 0.46,
          flare: bean ? -0.42 : 0.93,
          ripple: 0.046,
          tipColour: rush || brook ? tips : null,
          rows: bistort ? 4 : 7,
          cols: bistort ? 2 : 4,
        },
      )
      if (bean) {
        // White whiskers on the inner face of each recurved corolla lobe.
        for (let k = 1; k < 15; k++) {
          const t = 0.12 + k * 0.051
          const hair = opening
            .clone()
            .addScaledVector(dir, r * t)
            .addScaledVector(axis, r * (0.21 * t - 0.288 * t * (1 - t)))
          const side = dir
            .clone()
            .cross(axis)
            .multiplyScalar(k % 2 ? 1 : -1)
          const curl = 0.21 + 0.064 * Math.sin(7 * k + a)
          blade(hair, axis, side, curl * r, 0.017 * r, (0.44 - curl) * r, 0.072 * r, tips, {
            rows: 3,
            cols: 1,
          })
        }
      }
      if (plantain) {
        for (const side of [-1, 1]) {
          const anther = point(0.22)
            .addScaledVector(dir, r * 0.21)
            .addScaledVector(dir.clone().cross(axis), side * r * 0.128)
          tube(opening, anther, r * 0.029, r * 0.017, core, 3)
          bead(anther, axis, r * 0.072, r * 0.13, core, 5, 3)
        }
      }
      if (rush || bean || (brook && j % 2)) {
        const tip = opening
          .clone()
          .addScaledVector(dir, r * 0.27)
          .addScaledVector(axis, r * 0.46)
        tube(opening, tip, r * 0.024, r * 0.014, rush ? core : tips, 3)
        bead(tip, axis, r * 0.052, r * 0.092, brook ? tips : core, 4, 3)
      }
    }
  }

  function umbel(top, angle) {
    for (let k = 0; k < 3; k++)
      blade(top, up, radial(angle + (k * 2 * Math.PI) / 3), 0.026, 0.005, 0.009, 0.007, sheath)
    for (let j = 0; j < s.count; j++) {
      const a = angle + turn * j,
        t = Math.sqrt(j / s.count)
      const ray = stalk(
        top,
        at(top, a, t * (buds ? 0.043 : 0.112), (0.139 - 0.108 * t * t) * vary(0.25)),
        0.0014,
        sheath,
      )
      floret(ray, a, s.size * vary(), 0.13 + 2 * t, j % 4 === 3)
    }
  }

  function whorl(base, angle, span) {
    for (let j = 0; j < 3; j++) {
      const a = angle + (j * 2 * Math.PI) / 3
      const branch = stalk(base, at(base, a, span * vary(), span * 0.48 * vary()), 0.0025)
      for (let k = 0; k < 6; k++) {
        const b = a + k * turn
        const end = stalk(branch, at(branch, b, 0.042 * vary(), 0.068 * vary(0.85)), 0.0011)
        floret(end, b, s.size * vary(), 0.77, k > 3)
      }
    }
  }

  function spikelet(base, a) {
    const r = Math.max(s.size, line * 1.52) * vary()
    const scales = buds ? stem : tips
    const rim = buds ? leaf : core.clone().multiplyScalar(0.64)
    bead(at(base, a, 0, 0.011), up, 0.84 * r, 0.014, scales, 7, 5, 'cone')
    for (let j = 0; j < s.count; j++) {
      const t = j / s.count,
        angle = a + turn * j
      const glume = at(base, angle, r * (0.39 + 0.34 * Math.sin(Math.PI * t)), t * 0.021)
      blade(glume, up, radial(angle), r * 0.37, r * 0.54, 0.006, -0.001, scales, {
        rows: 4,
        cols: 2,
        tipColour: rim,
        fold: 0.46,
      })
    }
  }

  function raceme(base, angle) {
    const length = bean ? 0.303 : bistort ? 0.218 : brook ? 0.196 : cress ? 0.121 : 0.092
    let node = base
    for (let j = 0; j < s.count; j++) {
      const t = (j + 1) / s.count,
        a = angle + j * turn
      // The youngest Myosotis buds turn back under the advancing cyme.
      const hook = curled ? Math.max(0, t - 0.57) * 6 : 0
      const reach = curled ? 0.032 * (1 - Math.cos(hook)) : brook ? 0.111 * t : 0.011 * t
      const height = curled ? Math.min(0.57, t) * length + 0.026 * Math.sin(hook) : length * t
      node = stalk(node, at(base, angle, reach, height), bean || bistort ? 0.006 : 0.0028)
      const width = bistort ? 0.017 : bean ? 0.042 : curled ? 0.023 : 0.041
      const pod = cress && j < 3
      const rise = pod ? 0.018 : cress ? 0.109 * (1 - t) + 0.009 : bistort ? 0.004 : 0.026
      const depth = width * (1 - 0.56 * t ** 3) * vary()
      const end = stalk(node, at(node, a, depth, rise * vary(0.33) * Math.cos(hook)), 0.0018)
      const radius = s.size * vary()
      if (pod && !buds) stalk(end, at(end, a, 0.031, 0.037), 0.0025)
      else
        floret(end, a, radius, 0.34 + (bean || bistort ? 2 : 1) * (1 - t), t > (bistort ? 0.91 : 0.78))
    }
  }

  function frameHead(base, angle) {
    const [offset, radius] = focus[s.form]
    const center = at(base, angle, brook ? 0.054 : curled ? 0.024 : 0, offset).multiplyScalar(p.height)
    const view = radial(curled ? angle + 1.36 : angle)
      .addScaledVector(up, 0.52)
      .normalize()
    return [...center, radius * p.height, ...view]
  }

  const phase = rng() * 2 * Math.PI
  const drift = p.variant === 'windswept' ? 0.19 * p.spread : 0
  const creeping = brook || cress || bistort
  const radius = sedge ? 0.0022 : rush || plantain ? 0.005 : curled ? 0.004 : 0.009
  let bloomFocus
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + 0.33 * rng()
    const spread = p.spread * Math.sqrt((i + 0.06) / count)
    const height = s.stature * (i ? 0.55 + 0.442 * rng() : 1)
    const bend = (sedge ? 0.096 : 0.137) * (rng() - 0.5)
    function point(t) {
      const reach = sedge
        ? 0.55 + 0.19 * t
        : creeping
          ? 0.09 + 0.48 * (1 - (1 - t) ** 2)
          : 0.14 + 0.32 * t
      const v = at(new Vector3(), a, spread * reach, height * (creeping ? t * t : t))
      v.addScaledVector(radial(a + Math.PI / 2), bend * (Math.sin(Math.PI * t) + t))
      v.x += p.lean * v.y + drift * t * t
      return v
    }
    const base = point(0),
      top = point(1)
    if (rush || plantain || bean) basal(base, a)
    if (sedge) stalk(base, point(s.bladeLength * vary(1.42)), s.bladeWidth, sheath, 0.89)
    for (let j = 1; j <= 10; j++) {
      const t = j / 10,
        node = point(t),
        angle = a + j * (brook ? Math.PI / 2 : turn)
      stalk(point(t - 0.1), node, radius * (1.04 - 0.39 * t), stem, 0.95)
      if (plantain && j > 10 - s.count) whorl(node, angle, 0.046 + 0.041 * (10 - j))
      if (sedge || rush || plantain || bean || (bistort && j > 5) || (!brook && j > 8)) continue
      if (bistort) stalk(node, point(t + 0.054), 0.012, sheath)
      const size = (1 - (brook ? 0.33 : 0.53) * t * t) * vary(0.74)
      foliage(node, angle, size)
      if (brook) foliage(node, angle + Math.PI, size)
      if ((brook && j === 8) || ((cress || curled) && (j === 5 || j === 7))) {
        for (const side of brook ? [0, Math.PI] : [0]) {
          const b = angle + side
          const branch = at(node, b, 0.124 * vary(), (top.y - node.y) * 0.75)
          const elbow = stalk(
            node,
            node.clone().lerp(branch, 0.42).addScaledVector(radial(b), 0.031),
            0.0047,
          )
          stalk(elbow, branch, 0.0037)
          if (!brook) {
            foliage(elbow, b + 0.82, 0.62)
            foliage(elbow.clone().lerp(branch, 0.51), b - 0.92, 0.51)
          }
          if (brook && !i && !side) bloomFocus = frameHead(branch, b)
          raceme(branch, b)
        }
      }
    }
    if (rush) umbel(top, a)
    else if (sedge) spikelet(top, a)
    else if (!brook && !plantain) raceme(top, a)
    if (!i && !brook) bloomFocus = frameHead(top, a)
  }
  return { count, bloomFocus }
}
