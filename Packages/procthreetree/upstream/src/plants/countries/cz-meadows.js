import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1807, 'Brown Knapweed', 'Centaurea jacea', 'Meadow flowers',
    'meadow pasture verge grassland', 'flower perennial pink purple lanceolate',
    'Fringed pink florets spread above overlapping brown scales on solitary heads.',
    flower(.65,.35,'#648341','#e35bb7','jacea',14,.034,'#87452c',4,.155,.018,.947)),
  plant(1808, 'Yellow Scabious', 'Scabiosa ochroleuca', 'Meadow flowers',
    'dry grassland slope chalk sunny', 'flower perennial yellow cream opposite pinnate',
    'Large lobed cream florets ring a pale yellow cushion above opposite, finely divided leaves.',
    flower(.52,.41,'#78954b','#fff6bb','ochroleuca',10,.038,'#ebcf69',4,.20,.038,.961)),
  plant(1809, 'Marsh Thistle', 'Cirsium palustre', 'Meadow flowers',
    'wet meadow marsh ditch woodland', 'flower perennial purple spiny winged',
    'Spiny wings run down the tall stem below tight clusters of small purple heads.',
    flower(1.28,.24,'#527b42','#ce45a7','palustre',31,.0105,'#682b50',2,.182,.031,.956)),
  plant(1810, 'European Goldenrod', 'Solidago virgaurea', 'Meadow flowers',
    'woodland edge heath grassland', 'flower perennial yellow panicle toothed',
    'Short ascending sprays of golden heads form a narrow plume above toothed lower leaves.',
    flower(.58,.265,'#599136','#ffda17','virgaurea',8,.016,'#f89e06',3,.163,.027,.944)),
  plant(1811, 'Field Eryngo', 'Eryngium campestre', 'Meadow flowers',
    'dry grassland pasture roadside sunny', 'flower perennial spiny white green',
    'Pale forked stems carry globes of greenish white flowers in stars of rigid pointed bracts.',
    flower(.43,.68,'#748950','#f4f4d9','campestre',6,.024,'#a6b87c',2,.30,.052,.822)),
  plant(1812, 'Red Clover', 'Trifolium pratense', 'Meadow flowers',
    'meadow pasture grassland verge', 'flower perennial pink red trifoliate legume',
    'Rounded rose heads nestle against three oval leaflets marked with pale chevrons.',
    flower(.29,.54,'#488942','#d83275','pratense',66,.054,'#f3b7be',6,.123,.041,.872)),
  plant(1813, "Hare's-Foot Clover", 'Trifolium arvense', 'Meadow flowers',
    'dry sandy grassland field margin', 'flower annual pink white hairy trifoliate legume',
    'Slender branches bear narrow leaflets in threes and elongated pink heads with silky calyx teeth.',
    flower(.256,.49,'#7b945c','#d38795','arvense',88,.026,'#fff2e2',4,.081,.014,.862)),
  plant(1814, 'Ribwort Plantain', 'Plantago lanceolata', 'Meadow flowers',
    'grassland meadow lawn roadside', 'flower perennial brown white rosette spike',
    'A halo of pale anthers circles each dark spike above a rosette of strongly ribbed leaves.',
    flower(.296,.57,'#608333','#fff7d0','lanceolata',21,.015,'#563d28',7,.52,.044,.883)),
  plant(1815, 'Common Sorrel', 'Rumex acetosa', 'Meadow flowers',
    'meadow pasture grassland verge', 'flower perennial green red panicle',
    'Backward-pointing lobes give the lower leaves an arrow shape beneath airy reddish flower whorls.',
    flower(.72,.335,'#689737','#bd364d','acetosa',4,.0044,'#dfc679',3,.18,.039,.983)),
  plant(1816, 'Burnet-Saxifrage', 'Pimpinella saxifraga', 'Meadow flowers',
    'dry grassland pasture chalk verge', 'flower perennial white umbel pinnate',
    'Toothed oval lower leaflets give way to slender divisions below loose double umbels of white flowers.',
    flower(.59,.385,'#567f36','#fffef7','saxifraga',10,.061,'#c9c776',3,.235,.029,.913)),
].map((entry) => ({ ...entry, draw }))

const up = new Vector3(0, 1, 0)
const radial = frame(up)
const circle = 2 * Math.PI
const turn = Math.PI * (3 - Math.sqrt(5))
const offset = (base, dir, length) => base.clone().addScaledVector(dir, length)
const at = (base, angle, reach, rise) => offset(base, radial(angle), reach).addScaledVector(up, rise)
const shade = (colour, light) => colour.clone().multiplyScalar(light)

function draw(p, s, batch, rng) {
  const { tube, blade, bead } = surfaces(batch, p)
  const knapweed = s.form === 'jacea', scabious = s.form === 'ochroleuca'
  const thistle = s.form === 'palustre', goldenrod = s.form === 'virgaurea'
  const eryngo = s.form === 'campestre', burnet = s.form === 'saxifraga'
  const clover = s.form === 'pratense', hare = s.form === 'arvense'
  const plantain = s.form === 'lanceolata', sorrel = s.form === 'acetosa'
  const stage = p.farmStage ?? p.variant
  const dry = stage === 'dry', buds = stage === 'buds' || stage === 'young'
  const fade = dry ? .92 : stage === 'faded' ? .5 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b89a59'), fade)
  const stem = leaf.clone().lerp(new Color(eryngo ? '#e3e2b8' : '#c7d281'), eryngo ? .62 : .22)
  if (sorrel || hare || thistle) stem.lerp(new Color('#8e3a38'), .46)
  const tips = new Color(p.tips).lerp(new Color('#cdad7c'), fade)
  const core = new Color(s.core).lerp(new Color('#906538'), fade)
  const pollen = new Color('#fff2cf').lerp(new Color('#d9bd90'), fade)
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (range = .44) => 1 + (rng() - .5) * range * p.variation
  // Set a texel floor only in projected views, including the close-up's LOD cards.
  const line = batch.geometry ? 0 : 2.48 * s.spread / (p.resolution - 8)
  const stalk = (a, b, r, tip = r * .72, sides = 5) =>
    tube(a, b, Math.max(line, r), Math.max(line, tip), stem, sides)
  const fine = { rows: 3, cols: 1, panel: 1 }
  const petal = { rows: 5, cols: 2, shape: .42, flare: .92, panel: 1 }
  let bloomFocus, best = -Infinity
  function focus(point, axis, size) {
    const score = point.y + .36 * point.z
    if (score <= best) return
    best = score
    bloomFocus = [...point.clone().multiplyScalar(p.height), size * p.height, ...axis]
  }

  // Shape the leaf grid itself around five parallel ribs, the clover's V
  // or the two swept-back lobes bordering the sorrel petiole.
  function markedLeaf(base, a, len, width, rise, arch) {
    const across = radial(a + Math.PI / 2)
    const cols = plantain ? 12 : 6
    for (let j = 0; j <= 10; j++) {
      const t = j / 10
      const half = width * (.014 + Math.sin(Math.PI * t) ** (clover ? .52 : .78)) *
        (1 + (sorrel ? -1.5 : .59) * (t - .5))
      for (let i = 0; i <= cols; i++) {
        const x = i * 2 / cols - 1, edge = Math.abs(x)
        const rib = i === cols / 2 || (plantain && i % 2 === 0 && edge < 1)
        const back = sorrel ? .43 * edge ** 2 * Math.exp(-140 * (t - .2) ** 2) : 0
        const u = t - back + (clover ? .48 * (.5 - edge) * t * (1 - t) : 0)
        const point = at(base, a, len * u, rise * u + arch * 4 * t * (1 - t))
          .addScaledVector(across, half * x)
        point.y += half * (.32 * edge + (rib ? .06 : 0) + .22 * x * Math.sin(7 * t + a))
        const colour = shade(leaf, (rib ? 1.36 : .81) + .22 * t)
        if (clover && j === 6) colour.lerp(pollen, .4 * (1 - edge ** 3))
        batch.vertex(point.multiplyScalar(p.height), up, .514 + .222 * i / cols, .514 + .222 * t, colour)
        if (j && i) {
          const k = batch.count - 1
          batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
        }
      }
    }
  }

  function foliage(base, a, scale, pitch, terminal = false) {
    const len = s.bladeLength * scale * vary(), width = s.bladeWidth * scale
    // Let upper leaves droop while the basal blades rest above the soil.
    const rise = Math.max(len * (pitch - .25 * fade), -.52 * base.y)
    if (clover || hare) {
      const petiole = terminal ? .16 : clover ? 1.25 : .48
      const joint = at(base, a, len * petiole, len * (terminal ? -.06 : .21 + pitch))
      stalk(base, joint, .0032)
      for (const side of [-1, 0, 1]) {
        const angle = a + 1.16 * side
        if (clover) markedLeaf(joint, angle, len, width, rise * .71, len * .13)
        else blade(joint, up, radial(angle), len, width, rise, len * .14, leaf,
          { rows: 6, cols: 2, shape: .55, flare: .42, fold: .48 })
      }
    } else if (sorrel) {
      const petiole = base.y < .21 ? .4 : .055
      const joint = at(base, a, len * petiole, len * petiole * .58)
      stalk(base, joint, .0037)
      markedLeaf(joint, a, len, width, rise, len * .16)
    } else if (burnet || (scabious && base.y > .07)) {
      const broad = burnet && base.y < .26
      const end = at(base, a, .72 * len, rise)
      stalk(base, end, .0024, .0012, 4)
      for (let k = 0; k <= 3; k++) {
        const joint = end.clone().lerp(base, k * .23)
        for (const sign of k ? [-1, 1] : [0])
          blade(joint, up, radial(a + sign * (broad ? 1.23 : .82)), len * (.28 + .03 * k),
            width * (broad ? 1 : .24), .29 * rise, .046 * len, leaf,
            { rows: broad ? 12 : 5, cols: 2, shape: .64, serration: broad ? .24 : .09,
              torsion: .82 * Math.cos(k + a), flare: .37 })
      }
    } else {
      const spiny = thistle || eryngo
      blade(base, up, radial(a), len, width, rise, .16 * len + (thistle ? line : 0), leaf,
        { rows: thistle ? 26 : 12, cols: eryngo ? 2 : 4, shape: spiny ? .94 : .72, ripple: .18,
          serration: spiny ? .75 : goldenrod ? .14 : .038, torsion: .89 * Math.sin(a),
          flare: goldenrod ? .83 : -.21, fold: spiny ? .39 : .21 })
      if (eryngo)
        for (const side of [-1, 1])
          blade(base, up, radial(a + side * .87), len * .67, width * .74, rise * .7, .05 * len, leaf,
            { rows: 12, cols: 2, serration: .79, shape: 1, tipColour: stem })
    }
  }

  // The two purple composites have imbricate scales. Only the knapweed
  // has enlarged, deeply split peripheral florets.
  function tuft(base, axis, around, r, closed) {
    const cup = offset(base, axis, r * .49)
    const width = r * (thistle ? .58 : .42)
    bead(cup, axis, width * .92, .55 * r, shade(core, .57), 10, 5)
    for (let k = 0; k < 21; k++) {
      const t = k / 21, dir = around(k * turn)
      const start = offset(base, axis, t * .63 * r)
        .addScaledVector(dir, width * Math.sqrt(1 - (.96 - 1.24 * t) ** 2) * .87)
      blade(start, axis, dir, width * (.86 - .98 * t), width * .44, .38 * r, -.16 * r,
        stem, { rows: thistle ? 3 : 4, cols: 2, shape: thistle ? .87 : .38, fold: .46,
          tipColour: shade(core, 1.39 + .54 * Math.sin(k * 8)) })
    }
    if (closed) return
    const rim = offset(base, axis, .91 * r)
    const ink = dry ? pollen : tips
    bead(rim, axis, width * .96, .34 * r, ink, 8, 4)
    const threads = thistle ? s.count : 39
    for (let k = 0; k < threads; k++) {
      const d = Math.sqrt((k + .5) / threads), dir = around(k * turn)
      const start = offset(rim, dir, width * d * .84)
      const h = r * (.78 - .22 * d * d + .09 * Math.sin(k * 17))
      blade(start, axis, dir, r * d * .36, .061 * r, h, .08 * r, ink,
        { ...fine, tipColour: k % 3 ? shade(ink, 1.48) : core })
      if (k % 2) {
        const tip = offset(start, axis, h * 1.23).addScaledVector(dir, d * .41 * r)
        tube(start, tip, .019 * r, .011 * r, dry ? pollen : shade(tips, 1.62), 3)
      }
    }
    if (!knapweed || dry) return
    for (let j = 0; j < s.count; j++) {
      const a = j * circle / s.count, dir = around(a)
      const start = offset(rim, dir, width * .86)
      const fork = offset(start, dir, .35 * r).addScaledVector(axis, r * (.31 + .1 * Math.sin(j * 5)))
      tube(start, fork, .032 * r, .06 * r, tips, 4)
      for (const side of [-1, 0, 1])
        blade(fork, axis, around(a + side * .66), r * .42, r * .043,
          r * (.31 - .14 * Math.abs(side)), -.054 * r, tips, { ...fine, tipColour: shade(tips, 1.5) })
    }
  }

  // A single fan with a three-lobed lip on each enlarged marginal floret.
  function lip(base, axis, dir, r, lift) {
    const across = dir.clone().cross(axis)
    for (let j = 0; j <= 3; j++) {
      const t = j / 3
      for (let i = 0; i <= 8; i++) {
        const x = (i - 4) / 4
        const edge = .095 * Math.cos(3 * Math.PI * x) - .16 * x * x
        const point = offset(base, dir, r * (.63 * t + edge * t ** 3))
          .addScaledVector(across, x * r * (.048 + .26 * Math.sin(t * 1.92)))
          .addScaledVector(axis, r * (lift * t + .085 * x * x - .27 * t * (1 - t)))
        batch.vertex(point.multiplyScalar(p.height), up, .764 + .222 * i / 8, .514 + .222 * t,
          shade(tips, .71 + .31 * t + .48 * edge))
        if (j && i) {
          const k = batch.count - 1
          batch.quad(k - 10, k - 9, k, k - 1)
        }
      }
    }
  }

  function radiate(base, axis, around, r, closed) {
    const disc = offset(base, axis, .38 * r)
    const width = scabious ? .51 : .42
    bead(offset(base, axis, .2 * r), axis, width * r, .26 * r, leaf, 7, 3)
    if (closed) return
    bead(disc, axis, width * r, width * r * .78, dry ? pollen : core, 8, 4)
    if (scabious)
      for (let k = 0; k < 42; k++) {
        const d = Math.sqrt(k / 42)
        const centre = offset(disc, around(k * turn), d * width * r)
          .addScaledVector(axis, r * (.4 - .22 * d ** 2))
        bead(centre, axis, .082 * r, .119 * r, k % 3 ? tips : core, 5, 2)
        blade(centre, axis, around(k * turn), .035 * r, .024 * r, .22 * r, 0, pollen, fine)
      }
    if (dry) return
    for (let k = 0; k < s.count; k++) {
      const a = k * circle / s.count
      const start = offset(disc, around(a), .74 * width * r)
      const lift = .14 + .15 * Math.sin(k * 11) - fade * .58
      if (scabious) lip(start, axis, around(a), r, lift)
      else {
        blade(start, axis, around(a), .74 * r, .144 * r, lift * r, .09 * r, tips,
          { ...petal, rows: 4 })
        blade(start, axis, around(a + .1), .047 * r, .087 * r, r * .4, 0, core, fine)
      }
    }
  }

  function spike(base, axis, around, r, phase) {
    const height = r * (plantain ? 3.33 : hare ? 1.98 : .91) * (buds ? .68 : 1)
    const centre = offset(base, axis, height)
    const colour = buds ? leaf : core
    const width = r * (plantain ? .91 : .59)
    focus(centre, axis, Math.max(1.4 * r, height * 1.18))
    if (buds && !plantain) {
      bead(centre, axis, r * .78, height * 1.16, stem, 10, 6, 'ribbed')
      return
    }
    const heart = plantain ? colour : colour.clone().lerp(tips, .76)
    bead(centre, axis, width, height, heart, 12, 8)
    if (plantain) {
      // Stamens emerge in a belt that moves up the spike.
      for (let k = 0; k < 56; k++) {
        const y = 2 * (k + .5) / 56 - 1
        const dir = around(k * turn)
        const point = offset(centre, axis, y * height)
          .addScaledVector(dir, width * .86 * Math.sqrt(1 - y * y))
        blade(point, axis, dir, .24 * r, .37 * r, r * .71, -.21 * r, colour,
          { ...fine, panel: 0, tipColour: shade(colour, 1.86) })
      }
      if (buds || dry) return
      for (let k = 0; k < s.count; k++) {
        const dir = around(k * turn)
        const y = (.43 * Math.sin(phase) + .13 * Math.cos(19 * k)) * height
        const root = offset(centre, axis, y).addScaledVector(dir, .61 * r)
        const anther = offset(root, dir, r * (1.4 + .17 * Math.sin(k)))
          .addScaledVector(axis, r * (.25 + .22 * Math.cos(k)))
        tube(root, anther, r * .054, r * .038, tips, 3)
        bead(anther, axis, r * .136, r * .24, tips, 5, 3)
      }
      return
    }
    // Spiralling ranks of pea flowers on red clover, fine pale hairs on
    // the longer calyces of hare's-foot clover.
    for (let k = 0; k < s.count; k++) {
      const y = 2 * (k + .5) / s.count - 1
      const a = k * turn, dir = around(a)
      const girth = Math.sqrt(1 - y * y)
      const root = offset(centre, axis, y * height * .84).addScaledVector(dir, width * .59 * girth)
      const len = r * (.67 * girth + .06 * Math.sin(k * 13))
      const lift = r * (.2 + .38 * y)
      if (hare) {
        for (const sign of [-1, 1])
          blade(root, axis, around(a + sign * .21), len * (1.12 + .17 * sign), .05 * r,
            lift + r * (.31 + .18 * sign), -.13 * r, tips, { ...fine, tipColour: core })
      } else {
        blade(root, axis, dir, len, .171 * r, lift, -.122 * r, colour,
          { ...petal, fold: .69, tipColour: shade(tips, 1.1 + .36 * Math.sin(k)) })
        blade(root, axis, around(a + .13), .92 * len, .111 * r, lift - .143 * r, -.04 * r,
          colour, { ...fine, tipColour: shade(tips, .77) })
      }
    }
  }

  function globe(base, axis, around, r) {
    const centre = offset(base, axis, r)
    focus(centre, axis, r * 2.8)
    for (let k = 0; k < s.count; k++) {
      const dir = around(k * circle / s.count)
      blade(base, axis, dir, r * (2.54 + .39 * Math.sin(k * 4)), .31 * r, -.54 * r, .19 * r,
        leaf, { rows: 8, cols: 2, flare: -1.35, fold: .59, serration: .23, tipColour: stem })
    }
    bead(centre, axis, .82 * r, r, buds ? leaf : core, 9, 6)
    for (let k = 0; k < 39; k++) {
      const dir = around(k * turn), t = (k - 16) / 23
      const point = offset(centre, dir, .82 * r * Math.sqrt(1 - t * t)).addScaledVector(axis, r * t)
      blade(point, axis, dir, .26 * r, .11 * r, .29 * r, 0, leaf, fine)
      if (!buds) bead(point, axis, .151 * r, .166 * r, tips, 4, 2)
    }
  }

  function umbel(base, axis, around, r) {
    focus(offset(base, axis, .86 * r), axis, 1.24 * r)
    for (let k = 0; k < s.count; k++) {
      const d = Math.sqrt((k + .6) / s.count)
      const joint = offset(base, around(k * turn), d * r * (buds ? .55 : .92))
        .addScaledVector(axis, r * (1 - .33 * d * d))
      stalk(base, joint, .00115, .00076, 3)
      for (let j = 0; j < 7; j++) {
        const dir = around(j * circle / 6)
        const point = offset(joint, dir, j ? r * .165 : 0).addScaledVector(axis, r * (j ? .14 : .21))
        tube(joint, point, .011 * r, .009 * r, stem, 3)
        const size = Math.max(.054 * r, line * .92)
        const colour = buds ? stem : !dry && size > .054 * r ? tips : core
        bead(point, axis, size, dry ? .105 * r : size, colour, 4, 2)
        if (buds || dry) continue
        for (let h = 0; h < 5; h++)
          blade(point, axis, around(h * circle / 5 + j), .089 * r, .04 * r, .054 * r,
            -.015 * r, tips, { ...fine, rows: 2, flare: .9 })
      }
    }
  }

  function head(base, a, scale = 1, lateral = false) {
    const phase = rng() * circle
    const axis = offset(up, radial(a), (.19 + .12 * Math.cos(phase)) * (plantain ? .6 : 1.6)).normalize()
    const around = frame(axis)
    const floor = thistle || goldenrod ? 3.65 : plantain ? 1.15 : 2.14
    const r = Math.max(line * floor, s.size * scale * vary(.28))
    if (plantain || clover || hare) return spike(base, axis, around, r, phase)
    if (eryngo) return globe(base, axis, around, r)
    if (burnet) return umbel(base, axis, around, r)
    const closed = buds || (lateral && !dry && phase < 1)
    if (!closed || buds) focus(offset(base, axis, r * .64), axis, 1.34 * r)
    if (knapweed || thistle) tuft(base, axis, around, r, closed)
    else radiate(base, axis, around, r, closed)
  }

  function sorrelSpike(base, end, a) {
    const r = Math.max(line * 1.37, s.size * vary())
    focus(end.clone().lerp(base, .34), up, .043)
    for (let k = 1; k <= 7; k++) {
      const joint = base.clone().lerp(end, k / 7)
      for (let j = 0; j < s.count; j++) {
        const angle = a + k * turn + j * circle / s.count
        const dir = radial(angle)
        const centre = at(joint, angle, r * (2.41 - k * .15), r * Math.cos(7 * j + k))
        tube(joint, centre, .16 * r, .11 * r, stem, 3)
        const colour = buds ? leaf : tips.clone().lerp(leaf, k * .048)
        bead(centre, dir, .64 * r, .76 * r, colour, 4, 2)
        if (buds) continue
        const around = frame(dir)
        for (let h = 0; h < 3; h++)
          blade(centre, dir, around(h * circle / 3), r, .62 * r, .44 * r, .24 * r,
            colour, { ...fine, shape: .45, tipColour: h ? colour : core })
      }
    }
  }

  // Small groups of heads share a branch tip in thistle and goldenrod.
  // Eryngo branches again, with a leaf at each wide fork.
  function cluster(base, a, scale) {
    const n = thistle ? 4 : 2
    const reach = eryngo ? .16 * p.spread : s.size * (goldenrod ? 1.74 : 1.25)
    for (let k = 0; k < n; k++) {
      const angle = a + k * circle / n
      const end = at(base, angle, reach * scale * vary(), reach * vary() * (eryngo ? .81 : 1.18))
      stalk(base, end, eryngo ? .0052 : .00126)
      if (eryngo) foliage(base, angle, .41, -.23)
      head(end, angle, scale * .91, true)
    }
    const end = at(base, a, reach * .19, reach * (eryngo ? 1.12 : 1.78))
    stalk(base, end, eryngo ? .0052 : .00135)
    head(end, a, scale)
  }

  // Node count, first branching node, branch spacing and basal radius.
  const [nodes, first, step, girth] = {
    jacea: [12, 6, 2, .0035],
    ochroleuca: [8, 3, 2, .0028],
    palustre: [17, 13, 2, .0033],
    virgaurea: [23, 15, 1, .0034],
    campestre: [9, 2, 2, .009],
    pratense: [6, 6, 1, .0058],
    arvense: [8, 3, 2, .0042],
    lanceolata: [8, 8, 1, .0033],
    acetosa: [16, 9, 1, .0037],
    saxifraga: [9, 4, 2, .0033],
  }[s.form]
  const phase = rng() * circle
  const clustered = eryngo || thistle || goldenrod
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + .31 * rng()
    const h = s.stature * (i ? .68 + .31 * rng() : 1)
    const reach = p.spread * Math.sqrt((i + .32) / count) * (eryngo ? .21 : clover ? .53 : .48)
    const bend = p.spread * (rng() - .5) * .21
    const node = (t) => {
      const bow = Math.sin(t * Math.PI)
      const pos = radial(a).multiplyScalar(reach * (.055 + t + .15 * bow))
      pos.y = h * t
      pos.addScaledVector(radial(a + Math.PI / 2), bend * bow)
      pos.x += p.lean * pos.y + (p.variant === 'windswept' ? .14 * p.spread * t * t : 0)
      return pos
    }
    if (plantain) {
      for (let k = 0; k < 3; k++) {
        const angle = a + k * turn
        const tilt = .24 + .85 * rng()
        const len = s.bladeLength * (.67 + .35 * rng())
        markedLeaf(node(.008), angle, len * Math.cos(tilt), s.bladeWidth * vary(),
          len * Math.sin(tilt) * (1 - .53 * fade), len * .14)
      }
    } else if (sorrel || burnet || thistle || scabious || eryngo) {
      for (let k = 0; k < 4; k++) foliage(node(.026), a + k * turn, vary(), .21 + .57 * rng())
    }
    for (let j = 0; j < nodes; j++) {
      const t = j / nodes, base = node(t), next = node((j + 1) / nodes)
      const angle = a + j * (scabious ? Math.PI / 2 : turn)
      const radius = girth * (1 - .53 * t)
      stalk(base, next, radius, radius - girth * .53 / nodes, 6)
      if (plantain) continue
      if (thistle) {
        const axis = next.clone().sub(base).normalize()
        const around = frame(axis)
        for (let k = 0; k < 4; k++)
          blade(base, axis, around(a + k * Math.PI / 2), .002, .008 * (1 - .5 * t),
            base.distanceTo(next), -.004, leaf, { rows: 10, cols: 2, serration: .76, fold: .81 })
      }
      if (!j) continue
      if (t < (sorrel ? .55 : burnet || scabious ? .69 : .95)) {
        const scale = 1.12 - t * (hare || clover ? .47 : .84)
        const pitch = .56 * t + .26 * Math.sin(angle)
        foliage(base, angle, scale, pitch)
        if (scabious) foliage(base, angle + Math.PI, scale, pitch)
      }
      if (j < first || j > nodes - 2 || (j - first) % step) continue
      const spread = p.spread * (eryngo ? .52 : .4) * (1.3 - .88 * t) * vary()
      const rise = h * (1 - t) * (goldenrod ? .32 + .23 * rng() : .61 + .33 * rng())
      const end = at(base, angle, spread, rise)
      const elbow = at(base, angle, spread * .69, rise * .44)
      if (sorrel) {
        stalk(base, end, .00164)
        sorrelSpike(base, end, angle)
        continue
      }
      stalk(base, elbow, radius)
      stalk(elbow, end, .77 * radius)
      if (!thistle && !scabious) foliage(elbow, angle + 1.34, hare ? .79 : .36, .52)
      if (clustered) cluster(end, angle, .89)
      else head(end, angle, .87, true)
    }
    const tip = node(1)
    if (clover) {
      foliage(tip, a, .81, .46, true)
      foliage(tip, a + Math.PI, .78, .36, true)
    }
    if (clustered) cluster(tip, a, 1)
    else if (sorrel) sorrelSpike(node(.88), tip, a)
    else head(tip, a)
  }
  return { count, bloomFocus }
}
