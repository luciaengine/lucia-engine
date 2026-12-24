import { origin, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { epiphytes } from './epiphytes.js'
import { wingedStems } from './bower.js'
import { heliconia, arrowhead, gloxinia, wingBegonia, panicleBromeliad, dryBromeliad } from './jungle.js'

function spiralGinger({ stem, blade, phase, base, accent, rng, random, m: { count, width } }) {
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      foot = polar(a, 0.211 * Math.sqrt(i / count))
    const l = 0.61 + 0.32 * rng()
    const node = (t) => shift(foot, polar(a, 0.19 * t, l * t), 1).add(polar(a + 7 * t, 0.033))
    for (let j = 0; j < 14; j++) {
      const at = node(j / 14)
      stem(at, node((j + 1) / 14), 0.011, 0.011, base)
      if (j > 2)
        blade(at, a + j * 0.99, 0.245, 0.072 - j * 0.009, width, base, {
          power: 0.67,
          arch: 0.054,
          twist: 0.26 * random(),
          flutter: true,
        })
    }
    if (i % 3 === 2) continue
    for (let j = 0; j < 20; j++) {
      const at = shift(node(1), up, 0.005 * j)
      const d = a + j * turn,
        r = 0.029 - 0.018 * (j / 20) ** 3
      blade(at, d, r, 0.038, 0.78 * r, accent, { fold: 0.52, arch: 0, curve: 0.005 })
    }
  }
}

function bromeliad({ stem, blade, phase, base, accent, random, m: { form, count, width } }) {
  const blush = form === 'carolinae'
  const golden = colour('#f9c642')
  const scale = blush ? 1.5 : 1
  for (let i = 0; i < count; i++) {
    const t = i / count,
      angle = i * turn + phase
    const at = polar(angle, 0.056 * (1 - t), 0.102 * t)
    const rise = scale * (0.05 + 0.41 * t + 0.051 * random())
    const length = scale * (0.642 - 0.528 * t + 0.043 * random())
    const col = mix(base, accent, blush ? clamp(4.6 * (t - 0.56)) : 0.117 * t)
    blade(at, angle, length, rise, width, col, {
      power: 0.39,
      rows: 24,
      cols: 10,
      flare: -0.25,
      ripple: 0.034,
      arch: 0.32 * length,
      fold: 0.391,
      twist: 0.273 * random(),
      flutter: true,
      paint: (s, x, c) => shade(c, 0.97 + 0.062 * Math.cos(13 * x) + 0.17 * (1 - s)),
    })
  }
  if (blush) return
  const end = shift(origin, up, 0.76)
  stem(origin, end, 0.014, 0.006, accent)
  for (let i = 0; i < 11; i++) {
    const at = shift(end, up, -0.036 * i)
    blade(at, phase + i * pi, 0.047 + 0.009 * i, 0.132 - 0.004 * i, 0.051, accent, {
      power: 0.68,
      rows: 14,
      cols: 8,
      fold: 0.652,
      arch: -0.028,
      paint: (t, x, c) => mix(c, golden, clamp(2.4 * t - 1.54)),
    })
  }
}

function campo({
  stem,
  blade,
  bead,
  base,
  accent,
  phase,
  rng,
  random,
  m: { count, width, form },
}) {
  const golden = form === 'syngonanthus'
  const straw = colour(golden ? '#d39b3e' : '#b6a462')
  for (let j = 0; j < 35; j++) {
    const t = rng(),
      l = golden ? 0.246 : 0.337
    blade(origin, phase + j * turn, l * (1 - t * 0.67), l * (t + 0.12), width, base, {
      fold: 0.43,
      arch: l * 0.19,
      flutter: true,
      power: 0.53,
    })
  }
  // A spherical spray on a single stalk, or a basal tuft of golden scapes.
  const from = golden ? origin : shift(origin, up, 0.524)
  if (!golden) stem(origin, from, 0.019, 0.014, base)
  for (let i = 0; i < count; i++) {
    const d = phase + i * turn,
      cos = 1 - ((golden ? 0.169 : 1.47) * (i + 0.23)) / count
    const dir = polar(d, Math.sqrt(1 - cos * cos), cos)
    const tip = shift(from, dir, golden ? 0.839 + 0.148 * random() : 0.472 + 0.039 * random())
    stem(from, tip, golden ? 0.0041 : 0.0028, 0.002, straw, { cols: 4 })
    bead(tip, 0.016, golden ? 0.021 : 0.014, accent, { rows: 5, cols: 7, axis: dir })
  }
}

function wetland({
  phase,
  blade,
  bloom,
  stem,
  base,
  accent,
  rng,
  random,
  m: { count, width },
}) {
  for (let i = 0; i < count; i++) {
    const d = phase + i * turn
    const start = polar(d, 0.107 * Math.sqrt(i / count))
    const node = shift(start, polar(d, 0.196 * rng(), 0.247 + 0.251 * rng()), 1)
    stem(start, node, 0.011, 0.005, base)
    const size = 0.291
    const lift = 0.149 + 0.135 * random()
    blade(node, d, size, lift, width, base, {
      power: 0.78,
      flare: -0.56,
      arch: 0.066,
      twist: 0.29 * random(),
      flutter: true,
    })
    for (let side of [-1, 1])
      blade(node, d + side * 2.03, 0.069, -0.011, width * 0.56, base, { power: 0.52, flutter: true })
    if (i % 4) continue
    const tip = shift(node, up, 0.924 + 0.156 * random() - node.y)
    stem(node, tip, 0.006, 0.004, base)
    for (let j = 0; j < 49; j++) {
      const a = d + j * turn,
        at = shift(tip, up, -0.0049 * j)
      const taper = 0.51 + 0.489 * Math.sin((Math.PI * (j + 0.19)) / 54)
      const end = shift(at, polar(a, 0.023 * taper, 0.014), 1)
      stem(at, end, 0.006, 0.004, accent, { cols: 4 })
      bloom(end, 0.019 * taper, accent, 5, 1, 0.32, { axis: polar(a, 0.8, 0.6), small: true })
    }
  }
}
function sedge({ stem, blade, base, accent, phase, random, rng, m: { count, width } }) {
  for (let i = 0; i < count; i++) {
    const d = phase + i * turn,
      foot = polar(d, 0.168 * Math.sqrt(i / count)),
      top = polar(d, 0.319, 0.88 + 0.19 * random())
    stem(foot, top, 0.009, 0.006, base)
    for (let j = 0; j < 28; j++) {
      const broad = j < 9
      const len = width * (0.587 + 0.468 * rng())
      blade(
        top,
        d + j * turn,
        len,
        len * (broad ? -0.572 : 0.372) + 0.124 * random(),
        broad ? 0.013 : 0.003,
        broad ? base : accent,
        { fold: 0.43, arch: 0.121, curve: 0.068 * random(), flutter: true },
      )
    }
  }
}

export const brazilForms = {
  trimera: wingedStems,
  pontederia: wetland,
  giganteus: sedge,
  laciniosa: dryBromeliad,
  variegata: dryBromeliad,
  paepalanthus: campo,
  syngonanthus: campo,
  carolinae: bromeliad,
  imperialis: panicleBromeliad,
  carinata: bromeliad,
  blanchetiana: panicleBromeliad,
  coccinea: epiphytes,
  purpurata: epiphytes,
  sinningia: gloxinia,
  maculata: wingBegonia,
  montrichardia: arrowhead,
  costus: spiralGinger,
  stricta: heliconia,
}
