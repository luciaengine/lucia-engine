import { Color, Vector3 } from 'three'
import { frame, surfaces } from '../surfaces.js'
import { flower, plant } from './recipe.js'

// Heights and habits follow the Czech flora (Pladias and BOTANY.cz).
const region = 'Bulbs and rhizomes'

// prettier-ignore
export const plants = [
  plant(1797, 'Martagon Lily', 'Lilium martagon', region,
    'woodland meadow limestone', 'perennial bulb summer pink spotted whorled',
    'Whorls of broad leaves give way to nodding pink flowers with spotted, tightly recurved tepals and long rusty anthers.',
    flower(.98,.32,'#567c32','#e48ba8','lily',6,.041,'#9d3d1d',2,.136,.025,.925)),
  plant(1798, 'Spring Snowflake', 'Leucojum vernum', region,
    'woodland floodplain damp meadow', 'perennial bulb winter spring white green nodding',
    'A hooked stalk carries one white bell with a yellow-green spot near the tip of each of six equal tepals.',
    flower(.235,.63,'#387a41','#fffefa','vernum',6,.107,'#8cba25',5,.77,.028,.913)),
  plant(1799, 'Yellow Star-of-Bethlehem', 'Gagea lutea', region,
    'woodland floodplain damp meadow', 'perennial bulb spring yellow star umbel',
    'Two unequal leafy bracts cradle a small umbel of narrow yellow stars above a single hood-tipped basal leaf.',
    flower(.166,.61,'#63943a','#ffe332','gagea',6,.079,'#d79813',4,.86,.035,.68)),
  plant(1800, 'Meadow Saffron', 'Colchicum autumnale', region,
    'meadow damp floodplain woodland', 'perennial corm autumn lilac purple',
    'Six golden anthers rise inside each lilac funnel on a pale, leafless tube.',
    flower(.181,.72,'#99825b','#c77ce4','colchicum',6,.335,'#ffb710',5,0,0,.605)),
  plant(1801, 'Lily of the Valley', 'Convallaria majalis', region,
    'woodland shade scrub meadow', 'perennial rhizome spring white bells',
    'Paired broad leaves frame a one-sided spray of round white bells with six flared teeth.',
    flower(.229,.72,'#488338','#fffef6','convallaria',8,.042,'#edb431',3,.702,.12,.904)),
  plant(1802, 'May Lily', 'Maianthemum bifolium', region,
    'woodland shade damp forest', 'perennial rhizome spring white heart',
    'Two staggered heart-shaped leaves sit just below short tiers of tiny four-part white stars.',
    flower(.151,.7,'#508439','#fffcee','mayLily',4,.024,'#f5d674',3,.354,.148,.949)),
  plant(1803, "Many-Flowered Solomon's Seal", 'Polygonatum multiflorum', region,
    'woodland shade scrub', 'perennial rhizome spring white green arching',
    'Clusters of green-tipped white tubes hang below two ranks of oval leaves on an arching stem.',
    flower(.48,.78,'#548043','#ffffe8','seal',10,.046,'#82b741',2,.255,.064,.845)),
  plant(1804, 'Siberian Iris', 'Iris sibirica', region,
    'damp meadow fen wetland', 'perennial rhizome spring summer blue violet sword',
    'Three upright violet standards alternate with pale, dark-veined falls above narrow fans of sword leaves.',
    flower(.826,.385,'#507d4a','#6848cd','iris',3,.062,'#fff4c5',4,.781,.007,.89)),
  plant(1805, 'Drumstick Allium', 'Allium sphaerocephalon', region,
    'dry rocky grassland meadow', 'perennial bulb summer purple umbel',
    'Dense egg-shaped heads turn wine purple from the top down above curling, straw-tipped leaves.',
    flower(.627,.324,'#648144','#962151','drumstick',56,.026,'#ea8dae',5,.337,.005,.922)),
  plant(1806, "Branched St Bernard's Lily", 'Anthericum ramosum', region,
    'dry meadow woodland limestone', 'perennial rhizome summer white branching star',
    'Slender side branches bear white stars with alternating broad and narrow tepals and a projecting style.',
    flower(.604,.428,'#678949','#fffefe','anthericum',6,.022,'#f1b51c',3,.513,.006,.953)),
].map((record) => ({ ...record, draw }))

const { PI, cos, sin, abs, max, sqrt } = Math
const turn = PI * (3 - sqrt(5))
const up = new Vector3(0, 1, 0)
const ray = frame(up)
const offset = (base, axis, length) => base.clone().addScaledVector(axis, length)
const tint = (colour, value) => colour.clone().multiplyScalar(value)

function draw(p, s, batch, rng) {
  const { blade, tube, bead } = surfaces(batch, p)
  const stage = p.farmStage ?? p.variant
  const buds = stage === 'buds', dry = stage === 'dry'
  const fade = dry ? .9 : stage === 'faded' ? .47 : 0
  const straw = new Color('#bd9d62')
  const leaf = new Color(p.leaf).lerp(straw, fade)
  const stalk = leaf.clone().lerp(new Color('#c2cf76'), .18)
  const tips = new Color(p.tips).lerp(new Color('#d3ab86'), fade)
  const core = new Color(s.core).lerp(straw, fade)
  const ivory = new Color('#fff5d8')
  const scale = p.variant === 'sparse' ? .5 : p.variant === 'peak' ? 1.4 : 1
  const count = p.density ? max(1, Math.round(s.stems * p.density * scale)) : 0
  const phase = rng() * 2 * PI
  const r = s.size, length = s.bladeLength, width = s.bladeWidth
  const seal = s.form === 'seal', saffron = s.form === 'colchicum'
  // Keep the fine pedicels attached in half-resolution atlas cells.
  const line = batch.geometry ? 0 : 1.36 * max(1, 2 * s.spread) / p.resolution
  const twig = (a, b, w, colour = stalk) => tube(a, b, max(w, line), max(.87 * w, line), colour, 5)
  const vary = () => 1 + (rng() - .5) * p.variation * .45
  let bloomFocus, best = -Infinity
  function focus(point, radius, view, closed = false) {
    if (closed) return
    const score = point.y + .45 * point.dot(view)
    if (score <= best) return
    best = score
    bloomFocus = [...point.clone().multiplyScalar(p.height), radius * p.height, ...view]
  }

  // Parametric sheets share the flower atlas panels and stream just two rows per quad.
  function sheet(rows, cols, panel, sample) {
    for (let j = 0; j <= rows; j++)
      for (let i = 0; i <= cols; i++) {
        const t = j / rows, u = i / cols
        const [point, colour] = sample(t, 2 * u - 1)
        batch.vertex(point.multiplyScalar(p.height), up, .514 + .25 * (panel % 2) + .222 * u,
          .514 + .25 * (panel >> 1) + .222 * t, colour)
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
  }

  function hook(base, dir, reach, rise, arch, w) {
    let last = base
    for (let i = 1; i <= 5; i++) {
      const t = i / 5
      const next = offset(base, dir, reach * t).addScaledVector(up, rise * t + arch * sin(PI * t))
      twig(last, next, w)
      last = next
    }
    return last
  }

  function resting(base, axis, size, closed = false) {
    if (dry) {
      bead(offset(base, axis, .24 * size), axis, .18 * size, .29 * size, straw, 8, 4, 'ribbed')
    } else if (closed || buds) {
      bead(offset(base, axis, .42 * size), axis, .196 * size, .46 * size,
        leaf.clone().lerp(tips, buds ? .32 : .73), 8, 5, 'almond')
    }
    return dry || closed || buds
  }

  function stamen(base, axis, side, reach, rise, size, colour = core) {
    const tip = offset(base, axis, rise).addScaledVector(side, reach)
    tube(base, tip, size * .27, size * .2, ivory, 4)
    bead(tip, axis, size * .51, size, colour, 5, 3)
  }

  // Free tepals turn almost back onto the flower stalk. Panel two adds lily spotting.
  function martagon(stem, a) {
    for (let tier = 0; tier < 4; tier++) {
      const n = 7 - tier
      for (let i = 0; i < n; i++) {
        const dir = ray(a + tier * turn + i * 2 * PI / n)
        const l = length * (1 - .13 * tier) * vary()
        blade(stem(.185 + tier * .128 + .01 * rng()), up, dir, l, width * l / length,
          l * (-.12 + rng() * .77), l * .26, tint(leaf, vary()), { flare: .24, torsion: .72 * sin(i + a) })
      }
    }
    for (let i = 0; i < 7; i++) {
      const dir = ray(a + i * turn)
      const joint = stem(.65 + i * .058)
      blade(joint, up, dir, .034, .006, .039, .01, leaf, { rows: 5, cols: 2 })
      const base = hook(joint, dir, (.094 - i * .008) * vary(), .017, dry ? .002 : .027, .002)
      const axis = offset(dir, up, dry ? 4 : -2.4).normalize()
      focus(offset(base, axis, .31 * r), 1.29 * r, offset(dir, up, -.58).normalize(), i > 4)
      if (resting(base, axis, r, i > 4)) continue
      const around = frame(axis)
      for (let k = 0; k < s.count; k++) {
        const side = around(a + k * PI / 3), across = side.clone().cross(axis)
        sheet(12, 6, 2, (t, x) => {
          const w = .234 * (.02 + sin(PI * t) ** .68)
          const arc = t * 3.96
          const point = offset(base, axis, r * (.59 - .31 * w * x * x) * sin(arc))
            .addScaledVector(side, r * (.41 * (1 - cos(arc)) + .089 * t + .31 * w * x * x * cos(arc)))
            .addScaledVector(across, r * w * x)
          const colour = tint(tips, .84 + .29 * t)
          if (t > .15 && t < .77 && sin(35 * t + 17 * x + k) > .8) colour.multiplyScalar(.34)
          return [point, colour]
        })
        stamen(base, axis, side, .345 * r, (.95 + .065 * cos(k * 3)) * r, .149 * r)
      }
      tube(base, offset(base, axis, 1.16 * r), .055 * r, .03 * r, ivory)
    }
  }

  function snowflake(stem, a) {
    const dir = ray(a)
    blade(stem(.94), up, ray(a + PI), .028, .016, .109, .028, leaf, { tipColour: straw })
    const end = hook(stem(1), dir, .107, -.045, .048, .006)
    const axis = offset(dir, up, -3.2).normalize()
    const base = offset(end, axis, .37 * r)
    bead(offset(end, axis, .174 * r), axis, .217 * r, .272 * r, stalk, 10, 5)
    focus(offset(base, axis, .28 * r), 1.12 * r, offset(dir, up, -.23).normalize())
    if (dry || resting(base, axis, r)) return
    const around = frame(axis)
    for (let i = 0; i < s.count; i++) {
      const side = around(i * PI / 3), across = side.clone().cross(axis)
      sheet(12, 8, 1, (t, x) => {
        const w = .357 * (.02 + sin(PI * t) ** .49)
        const point = offset(base, axis, r * t).addScaledVector(across, w * x * r)
          .addScaledVector(side, r * (.54 * t + .258 * sin(PI * t) - .32 * w * x * x + .15 * t ** 9))
        const spot = Math.hypot((t - .84) * 7.6, x * 2.3)
        return [point, tint(tips, .84 + .17 * t).lerp(core, Math.min(1, max(0, 1.9 - 1.7 * spot)))]
      })
      stamen(base, axis, side, .135 * r, .612 * r, .111 * r, new Color('#edb41f'))
    }
  }

  function star(base, axis, a, closed) {
    const may = s.form === 'mayLily', yellow = s.form === 'gagea'
    focus(base, r * (may ? 2.9 : 1.44), offset(axis, ray(a), .25).normalize(), closed)
    if (resting(base, axis, r, closed)) return
    const around = frame(axis)
    for (let i = 0; i < s.count; i++) {
      const side = around(a + 2 * PI * i / s.count)
      const w = may ? .27 : yellow ? .183 : i % 2 ? .22 : .12
      blade(base, axis, side, r, w * r, (may ? -.19 : .222) * r, -.073 * r, tips,
        { panel: 1, rows: 5, cols: 2, fold: .42, shape: .57, flare: yellow ? .26 : 0 })
      stamen(base, axis, side, .293 * r, r * (may ? .56 : .39), .124 * r)
    }
    const end = offset(base, axis, (may || yellow ? .43 : 1.06) * r)
    tube(base, end, .061 * r, .027 * r, yellow ? stalk : ivory, 5)
  }

  function gagea(stem, a) {
    const dir = ray(a + 1.52)
    // The folded basal blade closes into a hood at the apex.
    blade(stem(0), dir, up, length * vary(), width, .332, -.095, leaf,
      { fold: .84, shape: .24, torsion: .4, rows: 12 })
    for (let k = 0; k < 2; k++)
      blade(stem(1), up, ray(a + k * PI), .21 - k * .09, .029, .208 - .08 * k, .06, leaf)
    for (let i = 0; i < 5; i++) {
      const side = ray(a + i * turn)
      const base = offset(stem(1), side, (.146 - i * .028) * vary()).addScaledVector(up, .12 + .032 * i)
      twig(stem(1), base, .0039)
      star(base, offset(side, up, .65 + i * .38).normalize(), a, i === 4)
    }
  }

  function colchicum(stem, a, i) {
    const axis = offset(up, ray(a), .13 + .24 * rng()).normalize()
    const base = stem(1)
    const closed = i % 5 === 4
    focus(offset(base, axis, .45 * r), .96 * r, offset(axis, ray(a), .89).normalize(), closed)
    const opening = .416 + .268 * rng()
    // The fruit remains underground until the next spring's leafy shoot.
    if (dry) {
      for (let k = 0; k < s.count; k++)
        blade(base, up, ray(a + k * PI / 3), .061, .018, -.043, .036, straw,
          { rows: 6, cols: 2, ripple: .32, torsion: k })
      return
    }
    if (resting(base, axis, r, closed)) return
    const around = frame(axis)
    for (let k = 0; k < s.count; k++) {
      const side = around(a + k * PI / 3)
      blade(base, side, axis, (k % 2 ? .948 : 1) * r, .35 * r, opening * r, .105 * r,
        ivory, { panel: 1, shape: .525, flare: .32, fold: -.51, rows: 14, cols: 6,
          tipColour: tint(tips, .98 + .13 * sin(a + k)) })
      stamen(base, axis, side, .222 * r, (.52 + .1 * (k % 2)) * r, .118 * r)
      if (k % 2) tube(base, offset(base, axis, .78 * r).addScaledVector(side, .147 * r),
        .016 * r, .013 * r, ivory, 5)
    }
  }

  // Fused bells share six teeth but have different profiles and proportions.
  function bell(base, axis, closed, dir) {
    const around = frame(axis)
    const mid = offset(base, axis, .47 * r)
    focus(mid, 1.42 * r, offset(dir, up, -.16).normalize(), closed)
    if (dry || closed || buds) {
      const size = (seal ? .24 : .41) * r
      const berry = new Color(seal ? '#252749' : '#d43a19')
      bead(offset(base, axis, size), axis, size, size * (dry ? 1 : 1.26),
        dry ? berry : tips.clone().lerp(stalk, .38), 8, 5)
      return
    }
    const profile = seal ? [.07,.17,.19,.147,.14,.15,.17,.23] : [.07,.32,.44,.48,.45,.38,.32,.46]
    sheet(7, 18, 1, (t, x) => {
      const tooth = .5 + .5 * cos(6 * PI * x)
      const point = offset(base, axis, r * (t - .205 * t ** 7 * (1 - tooth)))
        .addScaledVector(around(PI * x), r * profile[Math.round(7 * t)] * (1 - .29 * t ** 7 * (1 - tooth)))
      const colour = tint(tips, .79 + .23 * sin(t * 2.4))
      if (seal) colour.lerp(core, t ** 5)
      return [point, colour]
    })
    bead(mid, axis, r * (seal ? .09 : .24), .18 * r, seal ? ivory : core, 6, 3)
  }

  function valley(stem, a) {
    for (const side of [-1, 1]) {
      const dir = ray(a + side * 1.72)
      const base = offset(stem(.19), dir, .029)
      tube(stem(0), base, .017, .008, leaf)
      blade(base, up, dir, .392 * vary(), width, length * (.82 + side * .1), .148,
        tint(leaf, vary()), { shape: .94, fold: .31, torsion: side * .23, rows: 12, cols: 8 })
    }
    for (let i = 0; i < s.count; i++) {
      const joint = stem(.56 + .44 * i / (s.count - 1))
      const dir = ray(a + (i % 2 ? .42 : -.42))
      const base = hook(joint, dir, .101 * vary(), -.02, .026, .003)
      bell(base, offset(dir, up, -4).normalize(), i === s.count - 1, dir)
    }
  }

  function mayLily(stem, a) {
    for (let i = 0; i < 2; i++) {
      const joint = stem(.481 + .166 * i)
      const dir = ray(a + i * 2.92), across = dir.clone().cross(up)
      const base = offset(joint, dir, .04).addScaledVector(up, .045)
      twig(joint, base, .006)
      const size = (1 - i * .26) * vary()
      sheet(12, 10, 0, (t, x) => {
        // Two rounded lobes run back past the petiole insertion.
        const lobe = .286 * sin(2.45 * abs(x)) * (1 - t) ** 5
        const w = (.137 + .89 * sin(PI * (.13 + .87 * t)) ** .87 - .13 * t) * (1.21 - .59 * t)
        const point = offset(base, dir, length * size * (t - lobe))
          .addScaledVector(across, x * width * w * size)
          .addScaledVector(up, size * (.195 * t + .063 * sin(PI * t) + .04 * x * x + .072 * w * x - .095 * lobe))
        return [point, tint(leaf, .87 + .18 * t + .13 * cos(29 * x))]
      })
    }
    for (let j = 0; j < 6; j++) {
      const joint = stem(.817 + .0366 * j)
      for (let k = 0; k < 2 + j % 2; k++) {
        const dir = ray(a + j * turn + k * 2 * PI / (2 + j % 2))
        const axis = offset(dir, up, .42 + j * .17).normalize()
        const base = offset(joint, axis, .04 * vary())
        twig(joint, base, .0027)
        if (dry) bead(base, axis, .019, .021, new Color('#cf4325'))
        else star(base, axis, a, j > 4)
      }
    }
    if (dry) focus(stem(.91), .14, ray(a))
  }

  function solomon(stem, a) {
    for (let i = 0; i < s.count; i++) {
      const joint = stem(.305 + .695 * i / (s.count - 1))
      const sign = i % 2 ? 1 : -1
      const dir = ray(a + sign * (1.17 - .054 * i))
      const size = (1 - .035 * i) * vary()
      blade(joint, up, dir, length * size, width * size, .134 - .017 * i, .068,
        tint(leaf, vary()), { fold: .28, shape: .76, flare: -.31, torsion: .47 * sign })
      if (i === 0 || i > 7) continue
      const fork = offset(joint, dir, .021).addScaledVector(up, -.034)
      twig(joint, fork, .0032)
      const n = 2 + i % 3
      for (let k = 0; k < n; k++) {
        const side = ray(a + k * 2 * PI / n)
        const base = offset(fork, side, .018).addScaledVector(up, -.024 * vary())
        twig(fork, base, .0019)
        bell(base, offset(side, up, -5).normalize(), i > 6, dir)
      }
    }
  }

  function iris(stem, a) {
    for (let i = 0; i < 3; i++)
      blade(stem(.21 + i * .224), up, ray(a + i * PI), .08, width, .235 - .041 * i, .03, leaf)
    const joint = stem(7 / 9)
    for (let i = 0; i < 3; i++) {
      const dir = ray(a + i * 2 * PI / 3)
      const base = offset(stem(1), dir, i ? .063 : .016).addScaledVector(up, i ? -.082 : .026)
      const spathe = offset(base, up, -.037)
      twig(joint, spathe, .0029)
      twig(spathe, base, .003)
      for (const sign of [-1, 1])
        blade(spathe, dir, up, .066, .008, sign * .014, sign * .009, stalk, { tipColour: straw })
      focus(base, r * 1.39, offset(dir, up, .312).normalize(), i === 2)
      if (resting(base, up, r, i === 2)) continue
      for (let j = 0; j < s.count; j++) {
        const angle = a + i + j * 2 * PI / 3
        const side = ray(angle), across = side.clone().cross(up)
        blade(base, ray(angle + PI / 3), up, r, .205 * r, .383 * r, .17 * r,
          tips, { panel: 1, flare: .71, ripple: .107, torsion: .62, rows: 10 })
        blade(base, up, side, .58 * r, .145 * r, .377 * r, .11 * r, tint(tips, 1.39),
          { panel: 1, flare: .8, notch: .14, rows: 7 })
        sheet(11, 14, 2, (t, x) => {
          const w = .358 * (.025 + sin(PI * t) ** .57) * (.29 + 1.377 * t)
          const point = offset(base, side, r * (t + .11 * sin(PI * t))).addScaledVector(across, r * w * x)
          point.y += r * (.32 * sin(PI * t) - .33 * t ** 3 + w * (.215 * x * x + .06 * sin(17 * x + 9 * t)))
          const stripe = max(0, 1 - (t + .34 * abs(x)) ** 3)
          const vein = cos(11 * x + 1.34 * sin(4 * t + x)) ** 6
          const colour = tips.clone().lerp(core, stripe ** 1.45)
          return [point, colour.multiplyScalar(1 - vein * .71)]
        })
      }
    }
  }

  function drumstick(stem, a) {
    const mid = offset(stem(1), up, 1.06 * r)
    focus(mid, 1.69 * r, offset(ray(a), up, .26).normalize())
    for (const sign of [-1, 1])
      blade(stem(1), up, ray(a + sign * PI / 2), .86 * r, .32 * r, .14 * r, -.24 * r, straw)
    if (buds) return bead(mid, up, .76 * r, 1.15 * r, stalk, 12, 7, 'ribbed')
    bead(mid, up, .8 * r, 1.08 * r, tint(tips, .52), 12, 7)
    for (let i = 0; i < s.count; i++) {
      const t = (i + .5) / s.count, y = 2 * t - 1
      const axis = ray(a + turn * i).multiplyScalar(sqrt(1 - y * y)).addScaledVector(up, y)
      const point = offset(mid, axis, .923 * r * (.983 + .045 * sin(a + i)))
        .addScaledVector(up, r * (.34 * y - .083 * y * y))
      const colour = dry ? straw : stalk.clone().lerp(tips, Math.min(1, t * 4.9)).multiplyScalar(.93 + .23 * sin(i))
      bead(point, axis, .262 * r, .337 * r, colour, 5, 3)
      if (!dry && t > .29) {
        const tip = offset(point, axis, .46 * r)
        tube(point, tip, .042 * r, .025 * r, core, 3)
        bead(tip, axis, .054 * r, .07 * r, core, 3, 2)
      }
    }
  }

  function panicle(stem, a) {
    for (let i = 0; i < 5; i++) {
      const joint = stem(.54 + .081 * i), dir = ray(a + i * turn)
      const n = i === 4 ? 4 : 5 - i
      let last = joint
      for (let j = 1; j <= n; j++) {
        const t = j / n
        const next = i === 4 ? stem(.864 + .136 * t) :
          offset(joint, dir, (.196 - i * .031) * t).addScaledVector(up, (.26 - .041 * i) * t ** 1.42)
        if (i !== 4) twig(last, next, .0018)
        last = next
        const axis = offset(ray(a + i * turn + j * 2.28), up, t ** 3 + .26).normalize()
        const base = offset(next, axis, .035 * vary())
        twig(next, base, .0014)
        star(base, axis, a, j === n || j === 2)
      }
    }
  }

  function fan(stem, a, n, reach) {
    const onion = s.form === 'drumstick', sword = s.form === 'iris'
    for (let j = 0; j < n; j++) {
      const age = (j + .5) / n
      const dir = ray(a + j * (sword ? PI + .074 : turn))
      const rise = length * (1 - age * (sword ? .34 : .62)) * vary()
      const base = stem(onion ? .058 * j : .006)
      blade(base, dir, up, rise, max(width, line * .82), reach * age, -reach * age * .25,
        tint(leaf, vary()), { rows: 10, cols: 4, shape: sword ? .39 : .238, flare: -.33,
          fold: .39, torsion: .68 * sin(a + j), tipColour: onion ? straw : null })
    }
  }

  // Stem radius, inflorescence, and optional basal fan (blade count and reach).
  const [girth, shoot, blades, reach] = {
    lily: [.004, martagon],
    vernum: [.011, snowflake, 5, .39],
    gagea: [.006, gagea],
    colchicum: [.016, colchicum],
    convallaria: [.006, valley],
    mayLily: [.006, mayLily],
    seal: [.006, solomon],
    iris: [.004, iris, 10, .258],
    drumstick: [.0032, drumstick, 4, .195],
    anthericum: [.0028, panicle, 11, .264],
  }[s.form]
  const colour = saffron && !dry ? ivory : stalk
  const radius = (t) => max(line, girth * (saffron ? 1 + .36 * t ** 8 : 1 - .4 * t))
  const stature = dry && saffron ? .17 : s.stature
  const steps = seal ? 18 : 9
  for (let i = 0; i < count; i++) {
    const angle = phase + i * (seal ? .78 : turn) + rng() * .247
    const dir = ray(angle)
    const spread = p.spread * sqrt((i + .64) / count)
    const height = stature * (1 - .19 * rng()) * (buds ? .87 : 1)
    const side = ray(angle + PI / 2)
    const bend = .14 * p.variation * spread * sin(angle)
    const stem = (t) => {
      const distance = seal ? p.spread * (.95 * t ** 1.79 - .47) : spread * (.32 + .254 * t ** 2)
      const point = dir.clone().multiplyScalar(distance)
      point.addScaledVector(side, bend * sin(t * PI))
      if (seal) point.addScaledVector(side, .252 * ((i + .5) / count - .5))
      point.y = height * (seal ? sin(1.92 * t) : t)
      point.x += p.lean * point.y
      if (p.variant === 'windswept') point.x += (.158 * p.spread - .2 * point.x) * t * t
      return point
    }
    for (let j = 0; j < (s.form === 'iris' ? 7 : steps); j++) {
      const t = j / steps, next = (j + 1) / steps
      tube(stem(t), stem(next), radius(t), radius(next), colour)
    }
    if (blades) fan(stem, angle, blades, reach)
    shoot(stem, angle, i)
  }
  return { count, bloomFocus }
}
