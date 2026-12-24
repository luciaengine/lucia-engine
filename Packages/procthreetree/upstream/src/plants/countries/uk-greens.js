import { Color, Vector3 } from 'three'
import { surfaces } from '../surfaces.js'
import { flower, plant, vegetable } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1542, "Wild Lady's Mantle", 'Alchemilla vulgaris', 'Heath and meadow',
    'damp meadow grassland pasture', 'perennial yellow-green lobed rosette',
    'Look for pleated fans of toothed lobes below branching sprays of tiny yellow-green flowers.',
    flower(.29,.67,'#739f41','#d5e454','mantle',4,.011,'#aac640',6,.205,.069,.916)),
  plant(1544, 'Good King Henry', 'Blitum bonus-henricus', 'Heath and meadow',
    'farmyard verge disturbed ground', 'herb perennial green triangular spike',
    'Trace the two backward lobes on each triangular lower leaf and the dense green clusters along the terminal spike.',
    flower(.58,.52,'#477736','#8ba74c','blitum',22,.012,'#c4c96d',4,.185,.083,.978)),
  plant(1549, 'Tree Spinach', 'Chenopodium giganteum', 'Heath and meadow',
    'garden cultivated field allotment', 'crop annual magenta serrated yellow-green',
    'Compare magenta young leaves with larger toothed green leaves and the tiny yellow-green flowers on branched panicles.',
    vegetable(2.5,.24,'#508340','#abb954','goosefoot',16,.005,'#d9d67c',1,.083,.034,.988)),
  plant(1554, 'Chinese Artichoke', 'Stachys affinis', 'Heath and meadow',
    'garden cultivated field allotment', 'crop perennial tuberous red-purple whorled',
    'Follow opposite pairs of wrinkled leaves up the square stem to whorls of purple-pink two-lipped flowers.',
    vegetable(.6,.41,'#52833c','#a84e93','stachys',6,.016,'#ebb4df',5,.137,.047,.976)),
  plant(1561, 'Garlic Mustard', 'Alliaria petiolata', 'Woodland floor',
    'woodland hedgerow shade verge', 'biennial white spring toothed',
    'Look for toothed heart-shaped leaves, small white flowers with four petals in a cross and narrow upright pods.',
    flower(.78,.37,'#558a30','#fffef9','mustard',4,.013,'#d7cf5d',5,.126,.067,.921)),
].map(record => ({ ...record, draw: drawGreen }))

const up = new Vector3(0, 1, 0)
const turn = Math.PI * (3 - Math.sqrt(5))
const ray = a => new Vector3(Math.cos(a), 0, Math.sin(a))
const offset = (base, dir, reach, rise = 0) => base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)

function drawGreen(p, s, batch, rng) {
  const { tube, blade, bead } = surfaces(batch, p)
  const mantle = s.form === 'mantle', mustard = s.form === 'mustard'
  const spinach = s.form === 'goosefoot', mint = s.form === 'stachys'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .94 : stage === 'faded' ? .5 : stage === 'ripe' ? .26 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#a67d46'), fade)
  const tips = new Color(p.tips).lerp(new Color('#d6af74'), fade)
  const core = new Color(s.core).lerp(tips, fade)
  const scale = p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.5 : 1
  const count = p.density ? Math.max(1, Math.round(s.stems * p.density * scale)) : 0
  const phase = rng() * 2 * Math.PI, r = s.size
  let bloomFocus, score = -Infinity

  // Give supporting stems a pixel of coverage on the two-by-two cutout atlas.
  const minRadius = p.detail === 'closeup' || p.phenology ? 0 : 2.3 * s.spread / ((p.resolution ?? 512) - 8)
  function stem(from, to, base, tip, sides = 5) {
    tube(from, to, Math.max(base, minRadius), Math.max(tip, minRadius), leaf, sides)
  }

  function foliage(node, a, size, flush = 0) {
    const dir = ray(a), length = s.bladeLength * size, width = s.bladeWidth * size
    const reach = mantle ? .84 : mint ? .19 : .46
    const foot = offset(node, dir, length * reach, length * (mantle ? .64 + .64 * rng() : .25))
    stem(node, foot, length * .032, length * .021)
    const colour = leaf.clone().multiplyScalar(.72 + .78 * rng())
    if (flush && !dry) colour.lerp(new Color('#d62980'), .95 - fade)
    const rise = Math.max(-.87 * foot.y, length * ((flush ? .8 : rng() * .73 - .46) - fade * .25))
    if (mantle) {
      // Overlap the flanks of nine folded lobes, leaving a notch at the petiole.
      for (let j = -4; j <= 4; j++) {
        const taper = 1 - j * j * .017
        blade(foot, up, ray(a + j * .61), length * taper, width * taper,
          rise * Math.cos(j * .61), -.06 * length, colour,
          { flare: 1.34, shape: .38, fold: .41, serration: .1, rows: 12 })
      }
      return
    }
    const arrow = s.form === 'blitum'
    blade(foot, up, dir, length, width, rise, length * .15, colour, {
      flare: mint ? -.63 : -1.48, shape: mint ? .67 : mustard ? .45 : .55, ripple: mint ? .14 : .072,
      tipColour: flush ? colour.clone().lerp(leaf, 1 - flush) : null,
      serration: arrow ? 0 : mint ? .092 : .16, rows: mint ? 22 : 14, phase: a, torsion: rng() - .5,
    })
    if (arrow || mustard)
      for (const side of [-1, 1])
        blade(foot, up, ray(a + side * (arrow ? 2.04 : 1.72)), width * 1.06, width * .58,
          -.12 * width, .09 * width, colour, { shape: arrow ? .72 : .44, serration: mustard ? .12 : 0 })
  }

  function flowerSpray(point, a) {
    for (let j = 0; j < (mantle ? 6 : 1); j++) {
      const node = point(1 - j * .042)
      const head = offset(node, ray(a + j * turn), .019 * j, .021 + .033 * rng() + j * .014)
      stem(node, head, mantle ? .004 : .0028, .002)
      for (let k = 0; k < 10; k++) {
        const dir = ray(a + k * turn), width = r * Math.sqrt(k)
        const jitter = rng()
        const q = offset(head, dir, width, .023 - width * .4 + .008 * jitter)
        tube(head, q, .0014, .0009, leaf, 4)
        if (mustard && (dry || (!buds && k === 9))) {
          tube(q, offset(q, dir, .018, .025 + .012 * jitter), .0023, .0012, dry ? tips : leaf, 5)
          continue
        }
        const closed = buds || dry || k < 3
        const radius = r * (closed ? .41 : .23)
        bead(q, up, radius, radius * 1.1, closed ? leaf : core, mustard ? 7 : 5, mustard ? 4 : 2)
        if (closed) continue
        for (let m = 0; m < s.count; m++)
          blade(q, up, ray(a + k + m * Math.PI / 2), r, r * .43, r * (mantle ? .65 : .31),
            -.08 * r, tips, { panel: 1, shape: mustard ? .47 : .72, flare: mantle ? -.5 : 1, rows: mantle ? 3 : 5, cols: 2 })
      }
    }
  }

  function spike(base, end, a) {
    stem(base, end, .0036, .0016)
    for (let j = 0; j < s.count; j++) {
      const t = j / (s.count - 1), node = base.clone().lerp(end, mint ? 1 - (1 - t) ** 1.5 : t)
      const size = r * (.87 + .29 * rng()) * (1 - t * .44)
      // Short lateral branches on Blitum, spreading panicle on tree spinach.
      if (!mint && t < .67) {
        const branch = offset(node, ray(a + j * turn), size * (spinach ? 6 : .97), size * (spinach ? 6 : 1.28))
        tube(node, branch, size * .25, size * .14, leaf, 4)
        node.copy(branch)
      }
      for (let k = 0; k < (mint ? 6 : 4); k++) {
        const angle = a + j * turn + k * Math.PI / (mint ? 3 : 2), dir = ray(angle)
        const q = offset(node, dir, size * .83, size * .46)
        const closed = buds || dry || (mint && j === s.count - 1)
        if (mint) blade(node, up, dir, size * 1.2, size * .32, size * .19, 0, leaf, { rows: 3, cols: 2 })
        bead(q, dir, size * .59, size, closed ? leaf : tips, 6, 3)
        if (closed) continue
        if (mint) {
          blade(q, up, dir, size * 1.24, size * .51, -size * .48, size * .25, core,
            { panel: 1, flare: 1, notch: .15, rows: 5 })
          blade(q, up, dir, size * .82, size * .39, size * .74, size * .28, tips, { panel: 1, rows: 4 })
        } else bead(offset(q, dir, size * .68), up, size * .43, size * .52, core, 5, 2)
      }
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + turn * i, dir = ray(a), spread = p.spread * Math.sqrt(i / count)
    const base = dir.clone().multiplyScalar(spread * .21)
    const height = s.stature * (1 - (i ? rng() * .25 : 0))
    const end = offset(base, dir, spread * .32, height)
    end.x += height * (p.lean + (p.variant === 'windswept' ? Math.min(.18, p.spread * .28) : 0))
    const bend = ray(a + Math.PI / 2).multiplyScalar((rng() - .5) * p.variation * .128)
    const point = t => offset(base.clone().lerp(end, t), bend, Math.sin(Math.PI * t))
    const top = mantle || mustard ? 1 : spinach ? .86 : mint ? .81 : .76
    const radius = mantle ? .009 : .006
    for (let j = 0; j < 6; j++)
      stem(point(top * j / 6), point(top * (j + 1) / 6), radius * (1 - j * .07),
        radius * (1 - (j + 1) * .07), mint ? 4 : 6)
    // A single tree spinach stem thins by dropping side shoots.
    const nodes = spinach ? Math.max(4, Math.round(15 * Math.min(1, scale * p.density))) : mantle ? 5 : 8
    for (let j = 0; j < nodes; j++) {
      const t = (j + rng() * .5) / nodes, node = point(.064 + (mantle ? .91 * t ** 2 : top * .91 * t))
      const azimuth = a + j * (mint ? Math.PI / 2 : turn) + rng() * .17
      const size = (1.16 - (mantle || mint ? .95 : .62) * t) * (.92 + .15 * rng())
      foliage(node, azimuth, size)
      if (mint) foliage(node, azimuth + Math.PI, size)
      if (spinach) {
        const tip = offset(node, ray(azimuth), p.spread * (.55 - .375 * t), .24 - .13 * t)
        stem(node, tip, .0026, .0016)
        for (let k = 1; k <= 8; k++)
          foliage(node.clone().lerp(tip, Math.min(1, k / 6)), azimuth + turn * k, size * (.95 - .073 * k),
            // The innermost leaves of every shoot are magenta. The next one keeps only a magenta
            // base below a green tip, so no whole leaf takes the brown between both colours.
            k > 7 ? 1 : k > 6 ? .9 : k > 5 ? .2 : 0)
        if (t > .57) spike(tip, offset(tip, ray(azimuth), .014, .064), azimuth)
      }
    }
    if (mantle || mustard) flowerSpray(point, a)
    else spike(point(top), end, a)
    const focus = mantle || mustard ? offset(end, up, mustard ? .058 : -.03) : point(top).lerp(end, .5)
    if (focus.y + focus.z * .7 > score) {
      score = focus.y + focus.z * .7
      const view = dir.addScaledVector(up, mustard ? 1.8 : .48).normalize()
      bloomFocus = [...focus.multiplyScalar(p.height), (mustard ? .064 : .15) * p.height, ...view]
    }
  }
  return { count, bloomFocus }
}
