import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { plant, flower } from './recipe.js'

const { PI, cos, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = a => new Vector3(cos(a), 0, sin(a))
const shift = (p, dir, d, rise = 0) => p.clone().addScaledVector(dir, d).addScaledVector(up, rise)
const tint = (c, light) => c.clone().multiplyScalar(light)
const herb = (...args) => ({ ...flower(...args), draw })

// prettier-ignore
export const plants = [
  plant(1552, 'Common Vetch', 'Vicia sativa', 'Heath and meadow',
    'meadow farmland grassland field margins', 'annual herb climbing pink purple legume tendrils',
    'Follow the paired leaflets to a curling tendril and look for one or two pink-purple pea flowers at the leaf base.',
    herb(.58,.55,'#629336','#e381d3','vetch',2,.041,'#9c288e',5,.16,.012,.87)),
  plant(1556, 'Ground Ivy', 'Glechoma hederacea', 'Woodland floor',
    'woodland hedge grassland damp shade', 'perennial herb creeping groundcover violet blue spring',
    'Trace the low runners to round scalloped leaves and violet-blue flowers with a broad lower lip.',
    herb(.155,1.18,'#537d2d','#a18af6','groundIvy',3,.134,'#532585',7,.202,.132,.73)),
  plant(1557, 'White Dead-nettle', 'Lamium album', 'Woodland floor',
    'hedge woodland roadside disturbed ground', 'perennial herb white toothed whorls',
    'Look for tiers of white hooded flowers just above opposite pairs of sharply toothed leaves on square stems.',
    herb(.432,.57,'#548327','#fffef0','deadNettle',7,.067,'#737037',5,.182,.064,.92)),
  plant(1563, 'Great Mullein', 'Verbascum thapsus', 'Heath and meadow',
    'dry grassland roadside disturbed ground', 'biennial herb yellow woolly rosette spike',
    'Compare the broad grey-green rosette with the smaller clasping leaves and scattered yellow flowers on a dense spike.',
    herb(1.54,.29,'#91a762','#ffdf22','mullein',5,.012,'#cd7610',1,.228,.055,.64)),
  plant(1567, 'Teasel', 'Dipsacus fullonum', 'Heath and meadow',
    'grassland hedge riverbank roadside', 'biennial herb lilac purple spiny seedheads',
    'Look for opposite clasping leaves, arching pointed bracts and lilac bands around the bristly egg-shaped heads.',
    herb(1.47,.33,'#638537','#c39af8','teasel',10,.017,'#918157',1,.217,.033,.91)),
]

// Alternate compound leaves end in a curling tendril beyond the last leaflet pair.
function vetchLeaf({ tube, blade }, s, node, a, size, colour, minimum) {
  const len = s.bladeLength * size
  const end = shift(node, ray(a), len, .54 * len)
  tube(node, end, Math.max(.002, minimum), Math.max(.001, minimum * .76), colour, 4)
  for (let i = 1; i <= 5; i++) {
    const base = node.clone().lerp(end, i / 5.6)
    for (const sign of [-1, 1])
      blade(base, up, ray(a + sign * (1.19 - .085 * i)), .29 * len, s.bladeWidth * size,
        .16 * len, .005, colour, { rows: 5, cols: 2, shape: .51, flare: .33 })
  }
  let last = end
  for (let i = 1; i <= 14; i++) {
    const t = i / 14
    const tip = shift(end, ray(a), len * (.28 * t + .1 * sin(8 * t)), len * (.31 * t + .1 * (1 - cos(8 * t))))
    tube(last, tip, .001, .0008, colour, 3)
    last = tip
  }
}

function axil({ tube, blade, bead }, s, node, a, { leaf, tips, core, dry, buds }, r) {
  const pea = s.form === 'vetch', ivy = s.form === 'groundIvy'
  const dir = ray(a)
  const mouth = shift(node, dir, (ivy ? .91 : .58) * r, (pea ? .61 : .73) * r)
  tube(node, mouth, .084 * r, .177 * r, dry || buds || pea ? leaf : tips)
  if (dry && pea) {
    const pod = shift(mouth, dir, r, -.33 * r)
    bead(pod, pod.clone().sub(mouth).normalize(), .19 * r, 1.11 * r, tint(leaf, .26))
  } else if (dry || buds) {
    bead(mouth, dir, .19 * r, .31 * r, buds ? leaf.clone().lerp(tips, .24) : leaf)
  } else if (pea) {
    blade(mouth, dir, up, .81 * r, .45 * r, .13 * r, -.12 * r, tips,
      { panel: 1, flare: .6, fold: .31, shape: .51, notch: .09, ripple: .11, tipColour: core })
    bead(shift(mouth, dir, .28 * r), dir, .13 * r, .31 * r, core)
    for (const sign of [-1, 1])
      blade(mouth, up, ray(a + sign * .24), .68 * r, .19 * r, .18 * r, .11 * r, core,
        { panel: 1, torsion: sign * 1.23, tipColour: tint(core, 1.35) })
  } else {
    // The arched hood dominates in Lamium, the broad lobed lower lip in Glechoma.
    blade(mouth, up, dir, .54 * r, .23 * r, .08 * r, (ivy ? .11 : .28) * r, tips,
      { panel: 1, fold: -.67, shape: .44, ripple: .08, flare: .53, cols: 6 })
    for (const j of [-1, 0, 1])
      blade(mouth, up, ray(a + j * .76), (j ? .41 : .59) * r, (ivy && !j ? .27 : .13) * r,
        -.22 * r, -.043 * r, ivy ? core : tips, { panel: 1, shape: .45, flare: .4, tipColour: tips, rows: 6 })
    bead(mouth, dir, .143 * r, .17 * r, ivy ? core : tint(tips, .69), 6, 4)
    for (const sign of [-1, 1]) {
      if (ivy)
        blade(mouth, up, ray(a + sign * .18), .38 * r, .037 * r, -.16 * r, 0, core, { panel: 1, rows: 3, cols: 2 })
      else {
        const anther = shift(mouth, ray(a + sign * .23), .33 * r, .19 * r)
        tube(mouth, anther, .028 * r, .019 * r, tips, 4)
        bead(anther, dir, .046 * r, .085 * r, core, 5, 3)
      }
    }
  }
  return mouth
}

function mullein({ tube, blade, bead }, s, base, a, { leaf, tips, core, buds, dry }, rng) {
  tube(base, shift(base, up, .31), .014, .007, leaf, 9)
  for (let i = 0; i < 160; i++) {
    const t = i / 160, dir = ray(a + i * turn)
    const r = s.size * (1 - .48 * t ** 5)
    const bud = shift(base, dir, 1.18 * r, .31 * t)
    // Consume the same random sequence at each stage so later stems stay rooted in place.
    const opening = t > .23 && t < .69 && (i % 7 === 0 || rng() < .24)
    bead(bud, up, .51 * r, .78 * r, tint(leaf, .74 + rng() * .58), 6, 4)
    if (!opening || buds || dry) {
      blade(bud, up, dir, .54 * r, .38 * r, r, -.18 * r, leaf, { rows: 4, cols: 2 })
      continue
    }
    const axis = dir.clone().addScaledVector(up, .37).normalize()
    const around = frame(axis)
    const centre = shift(bud, axis, .48 * r)
    for (let j = 0; j < s.count; j++) {
      const petal = around(j * 2 * PI / s.count)
      blade(centre, axis, petal, r, .53 * r, .33 * r, -.08 * r, tips, { panel: 1, shape: .46, rows: 6 })
      bead(shift(centre, petal, .21 * r).addScaledVector(axis, .24 * r), axis, .068 * r, .17 * r, core, 4, 3)
    }
    bead(centre, axis, .24 * r, .31 * r, core, 5, 3)
  }
  return shift(base, up, .15)
}

function teasel({ bead, blade }, s, base, a, r, { leaf, tips, core, buds, dry }) {
  const centre = shift(base, up, 1.93 * r)
  const husk = dry ? leaf : leaf.clone().lerp(core, buds ? .23 : .67)
  bead(centre, up, r, 2 * r, husk, 13, 10)
  for (let j = 0; j < s.count; j++)
    blade(base, up, ray(a + j * turn), (2.46 + .62 * sin(j)) * r, .151 * r, (3.2 + 1.55 * cos(j)) * r,
      -1.09 * r, tint(leaf, 1.27), { cols: 2, flare: -.81 })
  for (let i = 0; i < 480; i++) {
    const t = i / 240 - 1, dir = ray(a + i * turn)
    const point = shift(centre, dir, .91 * r * Math.sqrt(1 - t * t), 1.92 * r * t)
    const open = !dry && !buds && Math.abs(t + .043 * sin(i)) < .28
    blade(point, up, dir, (.46 - .21 * t * t + .08 * sin(19 * i)) * r, .059 * r, (.22 + .45 * t) * r, 0,
      tint(husk, 1.54 + .46 * sin(i)), { rows: 3, cols: 1, flare: -1.5 })
    if (open) bead(shift(point, dir, .31 * r), dir, .132 * r, .31 * r, tint(tips, 1 + .32 * sin(i)), 4, 3)
  }
  return centre
}

function draw(p, s, batch, rng) {
  const brush = surfaces(batch, p)
  const { tube, blade } = brush
  const ivy = s.form === 'groundIvy', pea = s.form === 'vetch'
  const spike = s.form === 'mullein', burr = s.form === 'teasel'
  const mint = ivy || s.form === 'deadNettle'
  const stage = p.farmStage ?? p.variant
  const sparse = p.variant === 'sparse', dry = stage === 'dry'
  const wind = p.variant === 'windswept'
  const density = p.density * (sparse ? .5 : p.variant === 'peak' ? 1.55 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  // A projected stem should cover at least one texel on the small phone cards.
  const minimum = p.detail === 'closeup' ? 0 : 2.4 * p.spread / p.resolution
  const girth = Math.max(minimum, ivy ? .011 : spike ? .009 : pea ? .004 : .006)
  const fade = dry ? .92 : stage === 'faded' ? .49 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#af894d'), fade)
  const tips = new Color(p.tips).lerp(new Color('#d0a56d'), fade)
  const colours = { leaf, tips, core: new Color(s.core), dry, buds: stage === 'buds' }
  const phase = rng() * 2 * PI
  let bloomFocus, best = -Infinity
  function focus(point, radius, angle) {
    const score = point.y + .65 * point.z + (angle === undefined ? 0 : .09 * sin(angle))
    if (score > best) {
      best = score
      const view = angle === undefined ? [.35, .5, .79] : ray(angle + .2).addScaledVector(up, .21).normalize()
      bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view]
    }
  }
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + rng() * .26
    const spread = Math.sqrt(i / count) * p.spread * (wind ? .87 : 1)
    const height = s.stature * (1 - rng() * p.variation * (i ? .56 : .07))
    const nodes = spike ? 24 : burr ? 9 : 8
    const stem = t => {
      const reach = spike || burr ? .19 : ivy ? .09 + .57 * Math.min(1, 2 * t) : .24 + .39 * t
      const q = shift(ray(a).multiplyScalar(spread * reach), ray(a + PI / 2),
        (pea ? .064 : .018) * sin(PI * t * 2), height * (ivy ? Math.max(.1 * t, t ** 2) : t))
      q.x += p.lean * q.y + (wind ? .1 * t * t : 0)
      return q
    }
    let last = stem(0)
    for (let j = 1; j <= nodes; j++) {
      const t = j / nodes
      const level = spike ? Math.max(.007 * j, (j - 8) / 16) : burr ? t ** 1.43 : t
      const node = stem(level)
      tube(last, node, girth, girth, leaf, mint ? 4 : 6)
      const angle = a + j * (burr || mint ? PI / 2 : turn) + .36 * rng() + (ivy ? PI / 5 : 0)
      const colour = tint(leaf, .83 + .39 * rng())
      if (burr)
        for (let k = 1; k < 13; k++)
          blade(last.clone().lerp(node, k / 13), up, ray(angle + k * turn), .01, .0019, -.005,
            0, colour, { rows: 2, cols: 2, flare: -1.5 })
      last = node
      if (spike) {
        const len = s.bladeLength * (1 - .72 * t) * (.91 + .21 * rng())
        if (!sparse || j % 3)
          blade(node, up, ray(angle), len * (1 - .55 * t), s.bladeWidth * (1 - .75 * t),
            len * (.09 + .89 * t), .17 * len, colour, { rows: 14, cols: 6, fold: .34, ripple: .16, shape: .56 })
        continue
      }
      if (burr && j === nodes) continue
      const size = (1.11 - .59 * t * t) * (.89 + rng() * .21)
      if (pea) vetchLeaf(brush, s, node, angle, size, colour, minimum)
      else for (const b of [angle, angle + PI]) {
        const dir = ray(b), len = s.bladeLength * size
        const foot = burr ? node : shift(node, dir, len * .32, len * (ivy ? .22 : .09))
        if (!burr) tube(node, foot, girth * .62, girth * .45, leaf, 4)
        const rise = Math.max(-foot.y * .86, len * (.29 * t - .21 + .24 * (rng() - .5)))
        // Loft back to the petiole to put the ivy's notch between its basal lobes.
        if (ivy)
          blade(shift(foot, dir, len, rise), up, dir.negate(), 1.25 * len, s.bladeWidth * size,
            -rise, .12 * len, colour, { rows: 16, cols: 6, serration: .12, shape: .41, flare: .67, notch: .2, ripple: .09 })
        else
          blade(foot, up, dir, len, s.bladeWidth * size, rise, .17 * len, colour,
            { rows: 18, serration: .17, flare: burr ? -.26 : -.77, fold: burr ? .4 : .18, ripple: .11, torsion: .78 * (rng() - .5) })
        if (burr && (j === 6 || (j === 5 && !sparse))) {
          const bend = shift(node, dir, p.spread * .36, .108)
          const end = shift(bend, dir, p.spread * (.13 + rng() * .13), .145 + rng() * .1)
          const width = Math.max(minimum, .0034)
          tube(node, bend, width * 1.24, width, leaf)
          tube(bend, end, width, width, leaf)
          for (const sign of [-1, 1])
            blade(bend, up, ray(b + sign * 1.44), len * .53, .013, .043, .02, colour, { serration: .15 })
          focus(teasel(brush, s, end, b, s.size * .79, colours), .048)
        }
      }
      if (!burr && j >= 5 && j < nodes)
        for (let k = 0; k < s.count; k++) {
          const b = ivy ? a + .71 * (k - 1) + .39 * cos(angle)
            : pea ? angle + (k ? .84 : -.84) : angle + (k + .25) * 2 * PI / s.count
          focus(axil(brush, s, node, b, colours, s.size * (.87 + rng() * .23)), s.size * 1.46, b)
        }
    }
    if (spike) focus(mullein(brush, s, last, a, colours, rng), .064)
    if (burr) focus(teasel(brush, s, last, a, s.size, colours), .06)
  }
  return { count, bloomFocus }
}
