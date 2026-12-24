import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// Count gives the number of flowering tiers. Stature marks the lowest tier.
// prettier-ignore
export const plants = [
  plant(1568, 'Wild Basil', 'Clinopodium vulgare', 'Wildlife farm',
    'dry grassland chalk bank woodland edge', 'herb perennial pink violet whorls',
    'Compare the rounded pink flower clusters at the tip and upper leaf pairs with the narrow bristles projecting between the flowers.',
    flower(.46,.388,'#60873b','#eb7cbe','basil',3,.038,'#824459',6,.105,.038,.697)),
  plant(1577, 'Selfheal', 'Prunella vulgaris', 'Wildlife farm',
    'grassland lawn meadow woodland clearing', 'flower perennial creeping purple hooded',
    'Look for two oval leaves clasping the base of a short head with overlapping dark bracts and purple hoods above pale lower lips.',
    flower(.182,.712,'#508338','#8852cf','selfheal',5,.082,'#643650',6,.222,.072,.781)),
  plant(1578, 'Anise Hyssop', 'Agastache foeniculum', 'Wildlife farm',
    'sunny border garden meadow well drained', 'herb perennial aromatic lavender spike toothed',
    'Follow the pointed, coarsely toothed leaf pairs to cylindrical lavender spikes with fine stamens extending beyond the flowers.',
    flower(.97,.37,'#488035','#b198fa','hyssop',14,.015,'#705597',6,.107,.038,.851)),
  plant(1589, 'Bugle', 'Ajuga reptans', 'Wildlife farm',
    'woodland damp meadow shade grassland', 'flower perennial stolons rosette blue purple',
    'Trace the runners between spoon-leaved rosettes and compare the broad lower lips of the blue flowers with the small bronze bracts.',
    flower(.148,.978,'#477846','#596ded','bugle',6,.087,'#724560',5,.398,.122,.408)),
  plant(1595, 'Betony', 'Betonica officinalis', 'Wildlife farm',
    'meadow hedge woodland ride grassland', 'flower perennial purple red rosette spike',
    'Compare the long-stalked scalloped basal leaves with the sparse stem leaves and the separated bottom whorl of the purple-red spike.',
    flower(.47,.398,'#547f32','#cf428d','betony',7,.034,'#854255',5,.176,.047,.803)),
  plant(1614, 'Wood Sage', 'Teucrium scorodonia', 'Wildlife farm',
    'woodland heath hedge dry acidic bank', 'flower perennial pale green yellow wrinkled',
    'Look above the wrinkled grey-green leaf pairs for one-sided sprays of pale yellow-green flowers with long dark stamens.',
    flower(.3,.568,'#779152','#f0f3ac','woodSage',10,.044,'#839148',4,.18,.065,.674)),
  plant(1624, 'Common Skullcap', 'Scutellaria galericulata', 'Wildlife farm',
    'wetland marsh ditch pond margin', 'flower perennial blue hooded toothed',
    'Look for a single blue tube rising from each opposite leaf axil, with a rounded hood, pale spotted lip and a raised shield on the calyx.',
    flower(.488,.384,'#518535','#5960db','skullcap',5,.043,'#769447',6,.113,.021,.632)),
  plant(1665, 'Lemon Balm', 'Melissa officinalis', 'Wildlife farm',
    'garden hedge moist border disturbed ground', 'herb perennial aromatic white pink scalloped',
    'Compare the broad, puckered leaves with their scalloped margins and the small clusters of creamy flowers tucked into the upper leaf axils.',
    flower(.786,.43,'#609432','#fff1ea','balm',5,.016,'#99b858',6,.109,.042,.65)),
].map((entry) => ({ ...entry, draw }))

const { PI, sin } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const at = (point, a, reach, rise) =>
  point.clone().addScaledVector(ray(a), reach).addScaledVector(up, rise)
const tint = (colour, light) => colour.clone().multiplyScalar(light)

function draw(p, s, batch, rng) {
  const { blade, bead, tube } = surfaces(batch, p)
  const basil = s.form === 'basil', selfheal = s.form === 'selfheal'
  const hyssop = s.form === 'hyssop', bugle = s.form === 'bugle'
  const betony = s.form === 'betony', sage = s.form === 'woodSage'
  const skullcap = s.form === 'skullcap', balm = s.form === 'balm'
  const creeping = selfheal || bugle
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .94 : stage === 'faded' ? .48 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#bb9451'), fade)
  const tips = new Color(p.tips).lerp(new Color('#ddb683'), fade)
  const core = new Color(s.core).lerp(new Color('#835329'), fade)
  const stalk = leaf.clone().lerp(creeping || basil || dry ? core : new Color('#c6cb85'), .36)
  const throat = tips.clone().lerp(new Color('#fffbf1'), skullcap || selfheal || bugle ? .9 : .38)
  const filament = sage ? new Color('#744356') : bugle ? tips : throat
  const margin = skullcap || selfheal ? tips.clone().lerp(throat, .51) : tips
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (range = .5) => 1 + (rng() - .5) * range * p.variation
  const phase = rng() * 2 * PI
  const wind = p.variant === 'windswept' ? p.spread * .19 : 0
  // Sub-pixel square stems disappear between rows on a 64px atlas tile.
  const line = batch.geometry ? 0 : 2.8 * s.spread / p.resolution
  const girth = bugle ? .012 : selfheal ? .008 : sage ? .005 : .0039
  let bloomFocus

  function foliage(node, a, scale, rise, basal = false) {
    const dir = ray(a)
    const length = s.bladeLength * scale * vary()
    const width = s.bladeWidth * scale * vary(.32)
    const petiole = basal && betony ? .72 : skullcap || bugle || betony ? .07 : .23
    const foot = at(node, a, length * petiole, length * petiole * (basal ? .44 : .24))
    const radius = Math.max(line * .56, girth * .47 * scale)
    tube(node, foot, radius, radius * .77, stalk, 4)
    const shade = tint(leaf, vary(.93) * (basal ? .98 : 1))
    if (bugle) shade.lerp(core, basal ? .14 : .51)
    blade(foot, up, dir, length, width, Math.max(-.81 * foot.y, length * (rise - .31 * fade)),
      length * (basal ? .11 : .17), shade, {
        shape: bugle || betony ? .43 : .62,
        flare: bugle && basal ? 1.04 : balm || sage || hyssop ? -.95 : -.36,
        serration: selfheal || basil ? .045 : hyssop ? .2 : .126,
        ripple: balm || sage ? .19 : .072,
        phase: a, torsion: (rng() - .5) * 1.85,
        rows: 18, cols: balm || sage ? 6 : 4,
      })
  }

  // A persistent calyx surrounds the base of each tubular corolla. The
  // hood arches over a spreading three-lobed lip, reduced above in Ajuga
  // and split all the way back to the stamens in Teucrium.
  function floret(node, a, r, lift, closed) {
    const dir = ray(a)
    const cup = at(node, a, (balm || selfheal ? .56 : .39) * r, lift * r)
    const calyx = tint(core, vary(.82))
    tube(node, cup, .127 * r, .18 * r, calyx, 5)
    if (skullcap) bead(at(cup, a, -.12 * r, .14 * r), dir, .127 * r, .067 * r, calyx, 7, 4)
    if (basil || betony || hyssop)
      blade(node, up, dir, (basil ? .93 : .72) * r, (basil ? .048 : .16) * r, (lift + .09) * r, -.12 * r, calyx,
        { rows: 4, cols: 2, flare: -1.37, fold: .43 })
    if (dry || buds || closed) {
      const colour = dry ? tint(core, .63) : calyx.clone().lerp(buds ? leaf : tips, .44)
      bead(cup, dir.clone().add(up).normalize(), .151 * r, (dry ? .12 : .31) * r, colour, 6, 3)
      return
    }
    const mouth = at(cup, a, .44 * r, (skullcap ? .37 : .21) * r)
    tube(cup, mouth, .126 * r, .197 * r, tips, 6)
    bead(mouth, dir, .195 * r, .093 * r, tint(tips, .49), 6, 3)
    const petal = { panel: 1, shape: .41, flare: .69, rows: 4, cols: 2, tipColour: tips }
    if (!sage)
      blade(at(mouth, a, -.11 * r, .087 * r), up, dir, (bugle ? .2 : .53) * r, .238 * r, -.034 * r,
        (selfheal || skullcap ? .235 : .168) * r, tips, { ...petal, cols: 4, rows: 6, fold: -.91 })
    const broad = bugle || skullcap || sage
    const lip = at(mouth, a, -.056 * r, -.098 * r)
    blade(lip, up, dir, (broad ? .59 : .43) * r, (broad ? .285 : .192) * r,
      -.24 * r, -.035 * r, throat, { ...petal, rows: 6, cols: 4, notch: bugle ? .16 : 0,
        ripple: .08, tipColour: margin })
    for (const sign of [-1, 1]) {
      blade(mouth, up, ray(a + sign * .83), .31 * r, .114 * r, -.126 * r, 0, throat, petal)
      if (skullcap)
        for (const d of [.16, .26, .36]) {
          const spot = at(lip, a + sign * .36, d * r, (-.38 * d - .022) * r)
          bead(spot, up, .034 * r, .021 * r, tips, 6, 3)
        }
      if (sage || hyssop || bugle)
        for (const length of [.7, 1]) {
          const end = at(mouth, a + sign * (.69 - .49 * length),
            (bugle ? .31 : .56) * r * length, (sage ? .46 : .21) * r * length)
          tube(mouth, end, .02 * r, .014 * r, filament, 3)
          bead(end, dir, .036 * r, .053 * r, bugle ? throat : filament, 4, 2)
        }
    }
  }

  function tier(node, a, level, scale, focus) {
    const t = level / (s.count - 1)
    const r = (s.size + Math.min(.32 * s.size, .58 * line)) * scale * (1 - .31 * t ** 5)
    const perSide = basil ? 8 : 3
    // Overlapping calyces make the persistent dark axis of each head.
    if (basil || selfheal || hyssop || betony)
      bead(at(node, a, 0, .37 * r), up, .33 * r, .56 * r, core, 9, 5, 'cone')
    for (const side of [0, PI]) {
      if (selfheal || hyssop || sage || betony)
        blade(node, up, ray(a + side), r * .68, r * (selfheal ? .57 : .22),
          r * .71, -.14 * r, core, { rows: 6, shape: selfheal ? .33 : .67, fold: .43 })
      // The paired blooms turn together on short stalks. Skullcap retains
      // full-size leaves and turns across the leaf pair at each new node.
      if (sage || skullcap) {
        const joint = at(node, a + side, .23 * r, .17 * r)
        tube(node, joint, .077 * r, .068 * r, stalk, 4)
        const facing = sage ? phase : a + PI / 2
        const closed = rng() < (t === 1 ? .93 : .13)
        floret(joint, facing + (side ? .24 : -.24), r * vary(), .23 + .28 * rng(), closed && !focus)
        continue
      }
      for (let k = 0; k < perSide; k++) {
        const angle = a + side + (k - (perSide - 1) / 2) * PI / perSide
        const front = focus && !side && k === Math.floor(perSide / 2)
        const closed = rng() < (t === 1 && !basil ? .9 : hyssop ? .28 : .15)
        const lift = basil ? .19 + .92 * rng() : .21 + .37 * rng()
        floret(node, angle + .34 * (rng() - .5), r * vary(.76), lift, closed && !front)
      }
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + .31 * rng()
    const spread = p.spread * Math.sqrt(i / count) * (wind ? .86 : 1)
    const foot = at(new Vector3(), a, spread * (creeping ? .54 : betony ? .21 : .1), 0)
    if (creeping && i) {
      const runner = at(foot, a + PI, spread * .25, .029)
      tube(new Vector3(), runner, girth, girth, stalk, 4)
      tube(runner, foot, girth, girth, stalk, 4)
      foliage(runner, a + PI / 2, .47, .24)
    }
    if (bugle || betony || selfheal)
      for (let j = 0; j < 8; j++)
        foliage(foot, a + turn * j, 1 - .046 * j, .031 + .135 * j, true)

    function shoot(root, angle, reach, height, lateral) {
      const bend = (.5 - rng()) * .14
      const stem = t => {
        const q = at(root, angle, reach * (t + .22 * sin(PI * t)), t * height)
        q.addScaledVector(ray(angle + PI / 2), bend * sin(PI * t))
        q.x += p.lean * height * t + wind * height * t * t
        return q
      }
      const scale = lateral ? .74 : 1
      const levels = lateral ? 3 : betony || bugle ? 2 : creeping ? 4 : 7
      // Betony's lower whorl is separated from the main spike.
      const gap = betony ? 2 : 0
      let last = root
      for (let j = 0; j < levels + s.count; j++) {
        const tierIndex = j - levels
        const progress = (tierIndex + (tierIndex > 0 ? gap : 0)) / (s.count - 1 + gap)
        const t = tierIndex < 0 ? s.stature * (j + .42 + .37 * rng()) / (levels + .54)
          : s.stature + (1 - s.stature) * progress
        const node = stem(t)
        const width = Math.max(line, girth * scale * (1 - .55 * t))
        tube(last, node, width, width, tierIndex > 0 && (hyssop || selfheal) ? core : stalk, 4)
        last = node
        const b = angle + j * PI / 2 + .47 * rng()
        if (tierIndex < 0 || basil || skullcap || balm || bugle || (selfheal && !tierIndex)) {
          const taper = balm || skullcap || basil || selfheal ? .58 : .78
          const size = scale * (betony ? .58 : bugle ? .73 : 1.15) * (1 - taper * t ** 3)
          for (const d of [b, b + PI])
            foliage(node, d, size, .29 * t - .24 + .63 * (rng() - .5))
        }
        const focused = !i && !lateral && tierIndex === Math.floor(s.count / 2)
        if (tierIndex >= 0) tier(node, b, tierIndex, scale, focused)
        const branching = balm || (sage && i % 2 === 0) || ((hyssop || skullcap) && !i)
        if (!lateral && branching && j === levels - 3) {
          for (const d of [b, b + PI])
            shoot(node, d, p.spread * .254 * vary(), height * (1 - t) * .79 * vary(.28), true)
        }
        if (focused) {
          const facing = sage ? phase : skullcap ? b + PI / 2 : b + .33
          const view = ray(facing).addScaledVector(up, balm ? .69 : .24).normalize()
          const focus = at(node, b, 0, .58 * s.size).multiplyScalar(p.height)
          bloomFocus = [...focus, (balm ? 2.7 : 1.95) * s.size * p.height, ...view]
        }
      }
    }
    const reach = spread * (creeping ? .13 : betony ? .33 : .52)
    const top = 1 - s.size * (balm ? 2.35 : basil ? 1.7 : .95)
    shoot(foot, a, reach, top * (i ? .66 + .32 * rng() : 1), false)
  }
  return { count, bloomFocus }
}
