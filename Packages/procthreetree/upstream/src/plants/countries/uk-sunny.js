import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1602, 'Globeflower', 'Trollius europaeus', 'Wildlife farm',
    'damp meadow stream bank woodland', 'flower perennial yellow palmate globe',
    'Look for overlapping yellow sepals that close into a globe above deeply cut, toothed palmate leaves.',
    flower(.56,.38,'#487a39','#ffe122','globe',11,.031,'#f4a00d',6,.143,.031,.928)),
  plant(1603, 'Opposite-Leaved Golden Saxifrage', 'Chrysosplenium oppositifolium', 'Wildlife farm',
    'shaded stream bank damp woodland spring', 'flower perennial creeping opposite yellow green bracts',
    'Compare the paired scalloped leaves with the much brighter bracts around tiny four-lobed flowers.',
    flower(.117,1.03,'#609333','#d7e439','saxifrage',4,.017,'#ffb91c',12,.157,.079,.906)),
  plant(1636, "Square-Stalked St John's Wort", 'Hypericum tetrapterum', 'Wildlife farm',
    'marsh ditch wet meadow pond margin', 'flower perennial pale yellow opposite winged',
    'Follow the four wings along the square stem to paired oval leaves and sprays of small pale yellow stars.',
    flower(.734,.334,'#609441','#ffe969','winged',5,.009,'#f2ac12',4,.055,.016,.934)),
  plant(1644, 'Marsh Cinquefoil', 'Comarum palustre', 'Wildlife farm',
    'marsh bog pond margin wetland', 'flower perennial red purple pinnate toothed',
    'Compare the five pointed wine-red sepals with the much smaller petals inside them and the coarsely toothed leaflets below.',
    flower(.416,.65,'#577d4b','#b22944','cinquefoil',5,.036,'#68142f',6,.14,.031,.927)),
  // Flower recipes round-trip down to 8 cm. Keep the runners and cups within the lower 5 cm.
  plant(1658, 'Creeping Jenny', 'Lysimachia nummularia', 'Wildlife farm',
    'damp bank pond margin wet grassland', 'flower perennial yellow creeping opposite groundcover',
    'Trace the trailing stems between pairs of coin-shaped leaves to the yellow cups in their axils.',
    flower(.08,1.48,'#7ba631','#ffdf16','runner',5,.151,'#f5a118',6,.232,.108,.462)),
  plant(1666, "Perforate St John's Wort", 'Hypericum perforatum', 'Wildlife farm',
    'dry grassland sunny bank meadow verge', 'herb perennial yellow glandular opposite',
    'Look for pale pinpricks in the paired leaves, dark dots on the golden petals and fans of long stamens.',
    flower(.694,.37,'#577d38','#ffce04','perforate',5,.016,'#ef920c',4,.051,.0095,.925)),
  plant(1677, 'Lesser Celandine', 'Ficaria verna', 'Wildlife farm',
    'damp woodland hedge bank shade', 'flower perennial yellow spring heart shaped rosette',
    'Compare the long, glossy yellow petals with the dark heart-shaped leaves on individual stalks below.',
    flower(.21,.71,'#346932','#ffeb13','celandine',9,.083,'#f7b009',10,.19,.108,.886)),
  plant(1725, 'Yellow Loosestrife', 'Lysimachia vulgaris', 'Wildlife farm',
    'fen ditch wet woodland waterside', 'flower perennial yellow whorled panicle',
    'Follow the tiers of pointed leaves to a tapering branched spray of yellow flowers with orange centres.',
    flower(1.02,.303,'#598036','#ffda1e','loosestrife',5,.013,'#dc7514',4,.117,.021,.95)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const { PI, sin, cos } = Math
const turn = PI * (3 - Math.sqrt(5))
const off = (point, dir, length) => point.clone().addScaledVector(dir, length)
const at = (point, a, reach, rise) => off(point, radial(a), reach).addScaledVector(up, rise)

function draw(p, s, batch, rng) {
  const { tube, blade, bead } = surfaces(batch, p)
  const globe = s.form === 'globe', marsh = s.form === 'cinquefoil'
  const sax = s.form === 'saxifrage', heart = s.form === 'celandine'
  const runner = s.form === 'runner', tall = s.form === 'loosestrife'
  const winged = s.form === 'winged', wort = winged || s.form === 'perforate'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .94 : stage === 'faded' ? .49 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b5924d'), fade)
  const tips = new Color(p.tips).lerp(new Color('#e4c596'), fade)
  const core = new Color(s.core).lerp(new Color('#77432a'), fade)
  const stalk = leaf.clone().lerp(new Color(marsh ? '#9b4442' : '#bfd96f'), marsh ? .58 : .25)
  const gland = new Color('#532511')
  const pollen = new Color(marsh ? '#d48372' : '#ffce29')
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.45 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (range = .5) => 1 + (rng() - .5) * range * p.variation
  // Both balanced cards and reduced closeups sample the projected atlas.
  const texel = 'geometry' in batch ? 0 : 1 / (p.resolution - 8)
  const line = 2.25 * s.spread * texel
  const girth = runner ? .014 : sax || heart ? .009 : marsh ? .006 : globe ? .004 : .003
  const width = (factor) => Math.max(girth * factor, line)
  let bloomFocus, best = -Infinity

  // Radiate veins from the petiole sinus. Short, rounded scallops on saxifrage
  // give way to a pointed tip and two backward lobes on celandine.
  function fan(base, a, len, half, rise, colour) {
    const steps = heart ? 48 : 32
    const across = radial(a + PI / 2)
    for (let row = 0; row <= 4; row++) {
      const t = .006 + .994 * row / 4
      for (let i = 0; i <= steps; i++) {
        const u = 2 * i / steps - 1
        const angle = u * (heart ? 2.78 : 1.91)
        const wave = cos(PI * u * (heart ? 7 : 8))
        const radius = t * (1 + (heart ? .035 : .068) * wave) * (1 - .68 * u * u)
        const x = radius * sin(angle) * (heart ? 1.23 : 1.46)
        const y = radius * cos(angle)
        const point = at(base, a, len * y, rise * y + len * (.33 * t * (1 - t) + .14 * x * x + .021 * t * wave))
        point.addScaledVector(across, x * half)
        const shade = colour.clone().multiplyScalar(.84 + .17 * t + .12 * wave)
        if (heart && row === 3) shade.lerp(stalk, .33 + .26 * sin(5 * angle + a))
        batch.vertex(point.multiplyScalar(p.height), up, .625 + .092 * x, .59 + .142 * y, shade)
        if (i && row) {
          const k = batch.count - 1
          batch.quad(k - steps - 2, k - steps - 1, k, k - 1)
        }
      }
    }
  }

  function foliage(base, a, scale, lift, colour = leaf) {
    const len = s.bladeLength * scale * vary()
    const half = s.bladeWidth * scale
    const shade = colour.clone().multiplyScalar(vary(.82))
    const rise = len * lift
    const dir = radial(a)
    if (heart || sax || globe || marsh) {
      const petiole = heart ? 1.2 : sax ? .22 : marsh ? .87 : .63
      const end = at(base, a, len * petiole, rise)
      tube(base, end, width(.53), width(.36), stalk, 4)
      if (heart || sax) return fan(end, a, len, half, len * (.77 * rng() - .25), shade)
      // Separate pairs down a rachis on Comarum, deeply split palmate lobes on Trollius.
      const pairs = scale < .64 ? 1 : 2
      for (let j = -pairs; j <= pairs; j++) {
        const k = Math.abs(j)
        const joint = marsh ? end.clone().lerp(base, k * .31) : end
        const axis = radial(a + (marsh ? Math.sign(j) * (.71 + .28 * k) : j * .81))
        const length = len * (1 - .14 * k)
        blade(joint, up, axis, length, half * (1 - .1 * k),
          length * (.59 * rng() - .21), length * .17, shade,
          { serration: marsh ? .24 : .49, rows: marsh ? 16 : 10, cols: 4, flare: .46, torsion: .58 * sin(j + a) })
      }
      return
    }
    blade(base, up, dir, len, half, rise, len * .124, shade, {
      rows: wort ? 8 : 10, cols: wort && scale < .6 ? 2 : 4, shape: tall ? .8 : runner ? .42 : .5,
      torsion: wort ? 0 : .6 * sin(a), flare: runner || tall ? -.43 : -.18, ripple: tall ? .06 : 0,
    })
    if (wort && !texel && !dry && scale > .6) {
      const dot = shade.clone().lerp(stalk, .95)
      for (let j = 1; j <= 6; j++) {
        const t = j / 8
        const spot = at(base, a, len * t, rise * t + len * .496 * t * (1 - t) + .03 * half)
        spot.addScaledVector(radial(a + PI / 2), half * .42 * sin(j * turn + a))
        bead(spot, up, .038 * half, .022 * half, dot, 4, 2)
      }
    }
  }

  function bloom(base, a, scale = 1, late = false) {
    const r = Math.max(s.size, line * (wort ? 2.9 : 2.45)) * scale * vary(.32)
    const tilt = globe || sax ? .25 : runner || heart || marsh ? .56 : .84
    const axis = off(up, radial(a), tilt * vary(1.5)).normalize()
    const ray = frame(axis)
    const phase = rng() * PI * 2
    const closed = buds || late
    const centre = off(base, axis, (globe ? .94 : .17) * r)
    const score = centre.y + (runner ? .25 : .065) * centre.z - (late ? 2 : 0)
    if (score > best) {
      best = score
      const view = globe ? off(axis, radial(a), 1.6).normalize() : axis
      bloomFocus = [...centre.clone().multiplyScalar(p.height), r * p.height * 1.31, ...view]
    }
    bead(base, axis, .23 * r, .21 * r, stalk, 6, 3)
    if (!globe && !sax) {
      const sepals = heart ? 3 : 5
      for (let j = 0; j < sepals; j++) {
        const dir = ray(phase + (j + .5) * 2 * PI / sepals)
        blade(off(base, axis, -.14 * r), axis, dir, r * (closed ? .27 : .58), .126 * r,
          r * (closed ? .7 : .14), -.049 * r, stalk, { rows: 4, cols: 2, flare: -.42 })
      }
    }
    if (dry || closed) {
      const coat = dry ? core : stalk.clone().lerp(tips, globe || marsh ? .64 : .24)
      const lobes = dry && (globe || heart || marsh) ? 11 : 1
      for (let j = 0; j < lobes; j++) {
        const dir = off(axis, ray(j * turn), lobes > 1 ? .56 : 0).normalize()
        const size = globe ? .64 : .34
        bead(off(base, dir, r * size), dir, (lobes > 1 ? .132 : size) * r, size * r,
          coat, 7, 4, dry && !runner ? 'cone' : 'ribbed')
      }
      return
    }
    const petal = {
      panel: 1, rows: wort || tall || sax ? 7 : 11, cols: wort || tall ? 4 : 6, ripple: .043,
    }
    const colour = tips.clone().multiplyScalar(1 + .12 * sin(phase))
    if (globe) {
      // Loft along the axis, bowing outwards and then curling back over the nectaries.
      bead(centre, axis, .54 * r, .6 * r, core)
      for (let j = 0; j < s.count; j++) {
        const inner = j >= 6
        blade(base, ray(phase + j * turn), axis, (1.76 + .18 * sin(j)) * r, .63 * r,
          (inner ? .19 : .54) * r, (inner ? .58 : .71) * r, core,
          { ...petal, shape: .56, fold: -.43, torsion: .15, rows: 14, cols: 8,
            tipColour: colour.clone().multiplyScalar(1 + .14 * cos(j)) })
      }
      return
    }
    const n = heart ? s.count + Math.round(1.25 * sin(phase)) : s.count
    for (let j = 0; j < n; j++) {
      const angle = phase + (j + .034 * sin(phase + j * turn)) * 2 * PI / n
      const dir = ray(angle)
      const length = r * (1 + .06 * cos(angle * 4))
      if (marsh) {
        blade(base, axis, dir, length, .35 * r, .39 * r, -.076 * r, core,
          { ...petal, tipColour: colour, flare: -.6, shape: .93 })
        blade(base, axis, ray(angle + PI / 5), .51 * r, .112 * r, .29 * r, -.09 * r, core, petal)
      } else {
        const wide = heart ? .19 : wort ? .28 : tall ? .357 : sax ? .438 : .456
        const rise = r * ((runner ? .56 : sax ? .48 : wort ? .19 : .32) + .055 * cos(angle * 3))
        blade(base, axis, dir, length, wide * r, rise, -.075 * r, core,
          { ...petal, tipColour: colour, shape: sax || heart || runner ? .47 : .69,
            flare: tall ? .34 : .68, torsion: wort ? .24 : .15, ripple: wort ? 0 : .062 })
        if (wort && !winged && !texel) {
          // Follow the folded, twisted ribbon across the penultimate row.
          const t = 6 / 7
          const half = wide * r * (.022 + sin(PI * t) ** .69 * (1 + .68 * (t - .5)))
          const mid = off(base, dir, length * t).addScaledVector(axis, rise * t - .3 * r * t * (1 - t))
          for (const x of [-.86, -.44, .07]) {
            const dot = off(mid, ray(angle - PI / 2), half * x * cos(.24 * t * t))
            dot.addScaledVector(axis, half * (.18 * x * x + x * sin(.24 * t * t)))
            bead(dot, axis, .019 * r, .022 * r, gland, 4, 2)
          }
        }
      }
    }
    bead(centre, axis, (marsh ? .28 : .19) * r, (marsh ? .24 : .145) * r, core, 8, 4)
    if (marsh || heart) {
      for (let j = 0; j < 22; j++) {
        const t = Math.sqrt(j / 22)
        const seed = off(centre, ray(turn * j), (marsh ? .25 : .17) * r * t)
        seed.addScaledVector(axis, (marsh ? .24 : .15) * r * Math.sqrt(1 - t * t))
        bead(seed, axis, .047 * r, .062 * r, core.clone().multiplyScalar(1.32), 5, 3)
      }
    }
    const stamens = wort || heart || marsh ? 18 : sax ? 8 : 5
    for (let j = 0; j < stamens; j++) {
      const angle = phase + (wort ? (j % 3) * 2 * PI / 3 + .46 * sin(j) : j * 2 * PI / stamens)
      const reach = r * (wort ? .4 + .19 * cos(j * turn) : marsh || sax ? .36 : .248)
      const height = r * ((wort ? .8 : .44) + .104 * sin(phase + j * turn))
      const tip = off(base, ray(angle), reach).addScaledVector(axis, height)
      tube(base, tip, .019 * r, .011 * r, marsh ? tips : colour, 3)
      bead(tip, axis, .039 * r, .052 * r, pollen, wort || sax ? 4 : 5, wort || sax ? 2 : 3)
    }
  }

  // Opposite forks form a broad, nearly level cyme in Hypericum. Each tier
  // of the loosestrife panicle is shorter than the one underneath.
  function spray(node, a, t, height) {
    const reach = (tall ? .29 * (1 - t) : .081) * vary()
    const end = at(node, a, reach, height * (1 - t) * (tall ? .48 : .89) * vary(.28))
    const elbow = node.clone().lerp(end, .49).addScaledVector(radial(a), reach * .21)
    tube(node, elbow, width(.69), width(.48), stalk, 5)
    tube(elbow, end, width(.48), width(.32), stalk, 4)
    foliage(elbow, a, .49, .47)
    if (wort) foliage(elbow, a + PI, .47, .59)
    bloom(end, a, .9, tall && t > .85)
    for (let k = 0; k < 3; k++) {
      const joint = elbow.clone().lerp(end, k * .21)
      const angle = a + (k % 2 ? 1 : -1) * (1.1 + k * .22)
      const tip = at(joint, angle, s.size * (2.28 - k * .22), (end.y - joint.y) * .79)
      tube(joint, tip, width(.38), width(.24), stalk, 4)
      bloom(tip, angle, .85, k === 2 && rng() < .75)
    }
  }

  const phase = 2 * PI * rng()
  const drift = p.variant === 'windswept' ? .14 * p.spread : 0
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + .29 * rng()
    const spread = p.spread * (runner ? .72 * vary() : Math.sqrt((i + .24) / count))
    const height = s.stature * (i ? .64 + (marsh ? .26 : .35) * rng() : 1)
    const bend = p.spread * .27 * (rng() - .5)
    const nodes = wort || tall ? 16 : runner ? 6 : 8
    const root = runner ? 0 : sax || heart ? .24 : .1
    let prev = radial(a).multiplyScalar(spread * root)
    for (let j = 1; j <= nodes; j++) {
      const t = j / nodes
      const extent = runner ? t : marsh || sax ? .56 * sin(t * PI / 2) : (heart ? .36 : .51) * t
      const node = radial(a).multiplyScalar(spread * (root + extent))
      node.y = runner
        ? .046 + .027 * sin(a + j * 2) + .09 * t ** 4
        : height * t ** (marsh || sax ? 1.53 : 1)
      node.addScaledVector(radial(a + PI / 2), bend * sin(t * PI))
      node.x += node.y * p.lean + drift * t * t
      const radius = width(1 - .53 * t)
      tube(prev, node, width(1 - .53 * (j - 1) / nodes), radius, stalk, winged || sax ? 4 : 6)
      if (winged && !texel) {
        const corner = frame(node.clone().sub(prev).normalize())
        for (let k = 0; k < 4; k++) {
          const dir = corner(k * PI / 2)
          tube(off(prev, dir, radius), off(node, dir, radius), radius * .39, radius * .35, leaf, 3)
        }
      }
      prev = node
      const angle = a + j * (wort || sax ? PI / 2 : turn)
      if (runner) {
        for (const side of [-1, 1]) foliage(node, a + side * 1.43 + .22 * sin(j), 1 - .24 * t, .37 + .57 * rng())
        if (j === 2 || j === 4 || (j === 5 && i % 2)) {
          const dir = a + (j === 2 ? -1 : 1) * 1.23
          const tip = at(node, dir, .123, height * vary(.41) - node.y)
          tube(node, tip, width(.68), width(.49), stalk, 5)
          bloom(tip, dir, 1, j === 5)
        }
      } else if (heart || globe || marsh) {
        if (j <= (heart ? 3 : 6)) foliage(node, angle, 1.29 - .93 * t, .14 + .97 * rng())
        if (j === 1 && (globe || heart)) foliage(node, angle + PI, 1.16, .22 + .33 * rng())
        if (marsh && j >= 5 && j <= 7) {
          const tip = at(node, angle, .13 * vary(), (height - node.y) * .54)
          tube(node, tip, width(.68), width(.44), stalk, 5)
          bloom(tip, angle, .83, j === 7)
        }
      } else if (j < nodes) {
        const whorl = tall ? 3 : 2
        for (let k = 0; k < whorl; k++) {
          const dir = angle + k * 2 * PI / whorl
          foliage(node, dir, 1.09 - .52 * t, .1 + .34 * t + .27 * rng())
          if (wort && j >= 4 && j < 11) {
            const shoot = at(node, dir, .036 * vary(), .088 * vary())
            tube(node, shoot, width(.47), width(.31), stalk, 4)
            for (let m = 1; m <= 2; m++) {
              const joint = node.clone().lerp(shoot, m / 2)
              for (const sign of [-1, 1]) foliage(joint, dir + sign * 1.26, .59 - .06 * m, .7)
            }
          }
          if ((wort && j >= 11 && j <= 13) || (tall && j >= 12 && j <= 14)) spray(node, dir, t, height)
        }
      }
    }
    if (!runner) bloom(prev, a)
    if (sax) {
      for (let k = 0; k < 5; k++) {
        const dir = a + k * turn
        const tip = at(prev, dir, .065 * vary(), -.041 * vary())
        tube(prev, tip, width(.44), width(.31), stalk, 4)
        foliage(tip, dir, .58, -.33, buds || dry ? leaf : leaf.clone().lerp(tips, .68))
        bloom(tip, dir, .89, k === 4)
      }
    }
  }
  return { count, bloomFocus }
}
