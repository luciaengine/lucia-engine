import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// prettier-ignore
export const plants = [
  plant(1574, 'Summer Snowflake', 'Leucojum aestivum', 'Wildlife farm',
    'damp meadow streambank woodland garden', 'flower perennial bulb white green nodding spring',
    'Compare the cluster of nodding bells with a snowdrop. All six white tepals are equally long with a green mark near each tip.',
    flower(.51,.46,'#43813d','#fffefa','snowflake',4,.047,'#69a32c',5,.74,.016,.927)),
  plant(1588, 'Common Spotted Orchid', 'Dactylorhiza fuchsii', 'Wildlife farm',
    'meadow grassland chalk woodland edge', 'flower perennial orchid spotted lilac purple spike',
    'Look for blotches across broad lower leaves and purple markings on a three-lobed lip with a long, pointed middle lobe.',
    flower(.46,.39,'#679642','#f1cbff','spottedOrchid',31,.017,'#912271',3,.27,.031,.974)),
  plant(1617, 'Southern Marsh Orchid', 'Dactylorhiza praetermissa', 'Wildlife farm',
    'marsh fen wet meadow riverside', 'flower perennial orchid pink purple spike',
    'Compare the usually plain, upright leaves and broad, shallowly lobed pink lips with the deeper divisions of the common spotted orchid.',
    flower(.55,.35,'#78a445','#e04aa3','marshOrchid',38,.016,'#91205e',3,.37,.025,.969)),
  plant(1706, 'Byzantine Gladiolus', 'Gladiolus communis subsp. byzantinus', 'Wildlife farm',
    'sunny garden border grassland', 'flower perennial corm magenta sword spike',
    'Follow the tall fan of sword-shaped leaves to a one-sided spike of magenta funnels with pale streaks on the lower tepals.',
    flower(.83,.352,'#528440','#e11677','gladiolus',11,.033,'#fff1e9',4,.78,.014,.946)),
  plant(1712, "Larkspur 'Frosted Sky'", "Consolida 'Frosted Sky'", 'Wildlife farm',
    'sunny cultivated garden border', 'flower annual white blue spurred divided branching',
    'Trace the finely divided foliage up the branching stems to white flowers edged in blue, each with a spur at the back.',
    flower(.92,.39,'#598537','#fffefa','larkspur',13,.019,'#4957cc',2,.109,.0031,.959)),
  plant(1715, 'Pale Yellow-Eyed Grass', 'Sisyrinchium striatum', 'Wildlife farm',
    'sunny garden border gravel', 'flower perennial pale yellow iris striped fan',
    'Look above the grey-green leaf fans for spaced clusters of six pale, finely striped tepals around a golden eye.',
    flower(.74,.397,'#638775','#fff3b3','sisyrinchium',7,.016,'#efa415',5,.526,.013,.946)),
].map((record) => ({ ...record, draw }))

const { PI, sin, cos, abs } = Math
const turn = PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const offset = (base, dir, reach, rise = 0) =>
  base.clone().addScaledVector(dir, reach).addScaledVector(up, rise)
const tint = (colour, value) => colour.clone().multiplyScalar(value)

function draw(p, s, batch, rng) {
  const { tube, blade, bead } = surfaces(batch, p)
  const snow = s.form === 'snowflake', sword = s.form === 'gladiolus'
  const lark = s.form === 'larkspur', eye = s.form === 'sisyrinchium'
  const marsh = s.form === 'marshOrchid', orchid = marsh || s.form === 'spottedOrchid'
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds' || stage === 'young', dry = stage === 'dry'
  const fade = dry ? .94 : stage === 'faded' ? .53 : 0
  const leaf = new Color(p.leaf).lerp(new Color('#b59954'), fade)
  const stalk = leaf.clone().lerp(new Color('#bdd272'), .27)
  const tips = new Color(p.tips).lerp(new Color('#dcb88a'), fade)
  const core = new Color(s.core).lerp(new Color('#95612e'), fade)
  const ivory = new Color('#fff7ec')
  const pollen = new Color(lark ? '#9f9928' : '#f4be22')
  const phase = rng() * PI * 2
  const density = p.density * (p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1)
  const count = density ? Math.max(1, Math.round(s.stems * density)) : 0
  const vary = (scale = .5) => 1 + (rng() - .5) * p.variation * scale
  const drift = p.variant === 'windswept' ? .22 * p.spread : 0
  // Both card-only and closeup atlases project into half-resolution tiles.
  const line = batch.geometry ? 0 : 1.18 * Math.max(1, 2 * s.spread) / p.resolution
  let bloomFocus, best = -Infinity
  function focus(point, radius, view) {
    const score = point.y + .42 * (point.x * view.x + point.z * view.z)
    if (score > best) {
      best = score
      bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view]
    }
  }

  // Pigment follows each curved surface, including the turned-back lip and the ruffled margins.
  function sheet(base, axis, dir, length, width, rise, arch, colour, pattern, phase) {
    const side = dir.clone().cross(axis).normalize()
    const spotted = pattern === 'spots'
    const lip = pattern === 'lip'
    const rows = spotted ? 28 : snow || lip ? 12 : 9
    const cols = lip ? 16 : spotted ? 12 : 8
    const shape = snow ? .46 : .64
    const flare = spotted || snow ? .19 : .5
    for (let j = 0; j <= rows; j++) {
      const t = j / rows
      // Keep the lip broad to its scalloped lower edge, where the lobes separate.
      const half = width * (.025 + sin(PI * t * (lip ? .5 : 1)) ** shape) * (1 + (t - .5) * flare)
      for (let i = 0; i <= cols; i++) {
        const x = 2 * i / cols - 1
        const edge = abs(x)
        const shade = tint(colour, (.76 + .34 * t) * (1 - .11 * edge))
        let reach = length * t, lift = rise * t + arch * 4 * t * (1 - t)
        if (spotted) {
          lift += half * .29 * x * x
          if (i === cols / 2) shade.multiplyScalar(1.32)
          if (sin(36 * t + phase + 2 * x) + cos(10 * x + 9 * t + phase) > 1.36)
            shade.multiplyScalar(.16)
        } else if (lip) {
          const cleft = Math.exp(-116 * (edge - .37) ** 2)
          reach *= 1 - t * (.31 * edge ** 4 + (marsh ? .065 : .29) * (cleft + .41 * edge))
          reach += length * .032 * t * cos(17 * edge)
          lift -= half * .38 * x * x
          const mark = sin(25 * t + 5 * edge + phase) + cos(17 * edge + 2 * sin(8 * t))
          shade.lerp(ivory, (marsh ? .61 : .42) * (1 - t) ** 2)
          if (t < .84 && mark > (marsh ? 1.08 : .81)) shade.copy(core)
        } else if (snow) {
          lift -= half * .36 * x * x
          if ((t - .82) ** 2 + .07 * x * x < .012) shade.copy(core)
          else shade.multiplyScalar(.89 + .13 * cos(10 * x) ** 2)
        } else {
          lift += half * (.22 * x * x + .1 * t * sin(11 * x + 5 * t + phase))
          reach += length * .031 * t * sin(8 * x + phase)
          shade.multiplyScalar(.93 + .09 * cos(13 * x + t))
          if (lark) {
            const margin = Math.max(edge ** 3, t ** 4)
            shade.lerp(core, Math.min(1, margin * (1.45 + .53 * sin(6 * x + phase))))
          }
          if (sword) {
            shade.multiplyScalar(.52 + .73 * Math.sqrt(t))
            if (pattern === 'flash' && t > .08 && t < .76 && edge < .49 - .39 * t)
              shade.copy(core)
          }
          if (eye) {
            shade.lerp(core, (1 - t) ** 4)
            if (i % 2 && t < .78) shade.multiplyScalar(.55)
          }
        }
        const pos = offset(base, dir, reach).addScaledVector(side, half * x).addScaledVector(axis, lift)
        batch.vertex(pos.multiplyScalar(p.height), up,
          (spotted ? .514 : .764) + .222 * i / cols, .514 + .222 * t, shade)
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
    }
  }

  function foliage(stem, a, height) {
    const leaves = lark ? 9 : eye ? 8 : sword ? 5 : 6
    for (let j = 0; j < leaves; j++) {
      const f = j / leaves
      const node = stem(orchid ? .029 + .72 * f ** 1.58 : lark ? .038 + .65 * f : .012 + .065 * f)
      const angle = a + j * (orchid || lark ? turn : PI) + rng() * (snow ? 1.3 : .32)
      const dir = ray(angle)
      const len = s.bladeLength * height * vary() * (1 - f * (lark || orchid ? .74 : .15))
      const width = s.bladeWidth * (1 - .6 * f)
      const colour = tint(leaf, vary(.84))
      if (lark) {
        // A palmate leaf split first into rays and then into fine linear segments.
        const hub = offset(node, dir, len * .37, .22 * len)
        tube(node, hub, Math.max(.002, line * .67), Math.max(.0011, line * .56), stalk, 4)
        for (let k = -2; k <= 2; k++) {
          const fork = offset(hub, ray(angle + k * .51), .29 * len, .14 * len)
          tube(hub, fork, Math.max(.0014, line * .56), Math.max(.001, line * .43), colour, 3)
          for (const sign of [-1, 0, 1])
            blade(fork, up, ray(angle + .51 * k + sign * .34), len * .46, width,
              len * (.24 + .39 * sin(j + k + sign)), .014, colour, { rows: 4, cols: 2 })
        }
      } else if (orchid) {
        const reach = len * (marsh ? .48 : .84) * (1 - .62 * f)
        const rise = len * ((marsh ? .77 : .34) + .59 * f)
        if (!marsh && j < 5) sheet(node, up, dir, reach, width, rise, len * .21, colour, 'spots', angle)
        else blade(node, up, dir, reach, width, rise, len * .14, colour,
          { shape: .63, flare: -.47, torsion: .42, fold: .38, rows: 12 })
      } else {
        const reach = len * (.13 + (eye ? .51 : .32) * f) * vary()
        const rise = len * (1 - f * .24)
        blade(node, dir, up, rise, s.bladeWidth, reach, -.26 * reach, colour,
          { rows: 16, shape: snow ? .21 : .48, flare: snow ? 0 : -.97,
            torsion: (rng() - .5) * (snow ? 2.1 : .83), fold: .36 })
        // An edge-on fan can be thinner than a phone texel. Trace its curved midrib.
        if (line > .003) {
          let previous = node
          for (let k = 1; k <= 6; k++) {
            const t = k / 6
            const next = offset(node, dir, reach * t * (1 - 1.04 * (1 - t)), rise * t)
            tube(previous, next, .83 * line, (k === 6 ? .26 : .83) * line, colour, 5)
            previous = next
          }
        }
      }
    }
  }

  function snowflake(top, a) {
    blade(top, up, ray(a), .063, .009, .033, .015, stalk, { torsion: 1.2 })
    for (let j = 0; j < s.count; j++) {
      const angle = a + j * 2 * PI / s.count + rng() * .48
      const dir = ray(angle), r = s.size * vary()
      const reach = (.067 + .018 * (j % 2)) * vary()
      let end = top
      for (let k = 1; k <= 10; k++) {
        const t = k / 10
        const next = offset(top, dir, reach * sin(t * 1.47), .057 * sin(PI * t) - t * .021 * j)
        tube(end, next, Math.max(.0017, line), Math.max(.0017, line), stalk, 5)
        end = next
      }
      const axis = offset(dir, up, -4).normalize()
      bead(offset(end, axis, .16 * r), axis, (dry ? .32 : .17) * r, .25 * r, stalk, 9, 5, 'ribbed')
      const base = offset(end, axis, .36 * r)
      focus(offset(base, axis, .45 * r), 1.28 * r, offset(dir, up, -.22).normalize())
      if (dry) continue
      const around = frame(axis)
      for (let k = 0; k < 6; k++) {
        const side = around(k * PI / 3 + angle)
        sheet(base, side, axis, r, r * (buds ? .13 : .269), r * (buds ? .05 : .44),
          r * (buds ? .15 : .16 + .045 * (k % 2)), tips, 'bell', k)
        if (!buds) {
          const anther = offset(base, axis, .48 * r).addScaledVector(side, .08 * r)
          tube(base, anther, .016 * r, .012 * r, tips, 4)
          bead(anther, axis, .034 * r, .24 * r, pollen, 5, 3)
        }
      }
    }
  }

  function orchidFlower(base, dir, r, colour, angle) {
    const wing = dir.clone().cross(up)
    const hood = tint(colour, .82)
    for (const sign of [-1, 1]) {
      const side = wing.clone().multiplyScalar(sign)
      blade(base, dir, side, .96 * r, .24 * r, -.14 * r, .09 * r, colour,
        { panel: 1, torsion: .69 * sign, rows: 5, cols: 2 })
      blade(base, dir, offset(up, side, .37).normalize(), .66 * r, .24 * r,
        .41 * r, -.07 * r, hood, { panel: 1, rows: 4, cols: 2 })
    }
    blade(base, up, dir, .52 * r, .27 * r, .51 * r, .27 * r, hood,
      { panel: 1, fold: -.55, rows: 5, cols: 2 })
    sheet(base, dir, up.clone().negate(), r, r * (marsh ? .64 : .61), .24 * r, .17 * r,
      colour, 'lip', angle)
    tube(base, offset(base, dir, -.81 * r, -.43 * r), .16 * r, .067 * r, hood, 5)
    bead(offset(base, dir, .15 * r), dir, .135 * r, .19 * r, ivory, 7, 4)
  }

  function flowerFace(base, axis, r, colour, angle) {
    const top = up.clone().projectOnPlane(axis).normalize()
    if (lark) {
      const spur = offset(base, axis, -.86 * r, .27 * r)
      tube(base, spur, .19 * r, .05 * r, tint(core, 1.29))
    }
    for (let k = 0; k < (lark ? 10 : 6); k++) {
      const lower = sword && k >= 2 && k <= 4
      const inner = lark && k >= 5
      const rotation = lark ? k * 2 * PI / 5 + (inner ? .63 : 0) : k * PI / 3
      const side = top.clone().applyAxisAngle(axis, rotation + .045 * sin(k + angle))
      const length = r * (inner ? .68 : lower ? .78 : k === 0 && sword ? 1.21 : 1)
      const width = length * (lark ? .51 : eye ? .41 : lower ? .36 : .45)
      sheet(base, axis, side, length, width, r * ((inner ? .49 : sword ? .51 : .26) + .067 * cos(angle + 3 * k)),
        -.14 * r, colour, lower ? 'flash' : 'petal', angle + k)
    }
    bead(base, axis, .21 * r, .2 * r, eye ? core : tint(colour, .49), 7, 4)
    for (let k = -1; k <= 1; k++) {
      const tip = offset(base, axis, r * (sword ? .77 : .37))
        .addScaledVector(top, sword ? .24 * r : 0).addScaledVector(axis.clone().cross(top), k * r * .11)
      tube(base, tip, .034 * r, .024 * r, tips, 4)
      bead(tip, axis, .047 * r, .092 * r, lark ? pollen : core, 6, 4)
    }
  }

  function spike(stem, a, n, start) {
    for (let j = 0; j < n; j++) {
      const t = j / (n - 1)
      const node = stem(start + (1 - start) * t)
      const angle = a + (sword ? (j % 2 ? .68 : -.68) : j * (eye ? PI : turn)) + rng() * .34
      const r = s.size * vary(.29) * (1 - (orchid ? .4 : .23) * t ** 4)
      const colour = tint(tips, vary(.57))
      const length = (eye ? .087 : lark ? .031 : sword ? .06 : marsh ? .052 : .034) * (1 - .51 * t)
      if (eye) blade(node, up, ray(angle + .86), length * .41, length * .15, .81 * length,
        -.14 * length, stalk, { rows: 5, cols: 2, flare: -.81, fold: .49 })
      blade(node, up, ray(angle), length * .31, length * .153, length, -.11 * length, leaf,
        { rows: 5, cols: 2, flare: -.91, fold: .47, tipColour: orchid && !dry ? tint(core, .64) : null })
      for (let k = 0; k < (eye ? 4 : 1); k++) {
        const dir = ray(angle + k * 1.37)
        const closed = buds || t > (orchid ? .8 : .83) || k >= 2
        const reach = r * (closed || dry ? .54 : orchid ? 1.16 : lark ? 1.63 : 1.36)
        const rise = r * (closed || dry ? 1.32 : orchid ? .65 : .89 + k * .43)
        const base = offset(node, dir, reach, rise)
        const axis = offset(dir, up, closed || dry ? 2 : eye ? .84 : .25).normalize()
        const radius = Math.max(line, orchid ? .15 * r : .0016)
        if (sword && !closed && !dry) {
          const throat = node.clone().lerp(base, .67)
          tube(node, throat, radius, .14 * r, tint(colour, .73))
          tube(throat, base, .14 * r, .29 * r, colour, 8)
        } else tube(node, base, radius, radius, stalk, 5)
        if (t <= .7 && !k) focus(base, (orchid ? 1.79 : 1.48) * r, orchid ? dir : axis)
        if (dry || closed) {
          bead(offset(base, axis, .37 * r), axis, r * .3, r * (sword ? .87 : .55),
            dry ? tint(leaf, .73) : stalk.clone().lerp(colour, buds ? .32 : .66), 7, 4, dry ? 'ribbed' : 'cone')
        } else if (orchid) orchidFlower(base, dir, r, colour, angle)
        else flowerFace(base, axis, r, colour, angle)
      }
    }
  }

  for (let i = 0; i < count; i++) {
    const a = phase + turn * i + rng() * .42
    const spread = p.spread * Math.sqrt(i / count)
    const height = s.stature * (i ? .72 + .24 * rng() : 1)
    const bend = (rng() - .5) * .075
    const stem = t => {
      const point = offset(ray(a).multiplyScalar(spread * (.28 + .28 * t)),
        ray(a + PI / 2), bend * sin(PI * t), height * t)
      point.x += p.lean * point.y + drift * t * t
      return point
    }
    const radius = t => Math.max(line, (orchid || snow ? .007 : .0047) * (1 - .49 * t))
    for (let j = 0; j < 12; j++)
      tube(stem(j / 12), stem((j + 1) / 12), radius(j / 12), radius((j + 1) / 12), stalk)
    foliage(stem, a, height)
    if (snow) snowflake(stem(1), a)
    else spike(stem, a, s.count, orchid ? .78 : eye ? .53 : .64)
    if (lark) for (const sign of [-1, 1]) {
      const root = stem(.39 + .08 * sign)
      const dir = ray(a + sign * 1.54)
      const branch = t => offset(root, dir, .119 * t * (2 - t), t * .391 * height)
      for (let j = 0; j < 6; j++)
        tube(branch(j / 6), branch((j + 1) / 6), Math.max(line, .0029), Math.max(line, .0026), stalk, 5)
      spike(branch, a + sign, 7, .46)
    }
  }
  return { count, bloomFocus }
}
