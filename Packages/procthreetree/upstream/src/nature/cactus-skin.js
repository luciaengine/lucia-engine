import { Color } from 'three'
import { random } from '../random.js'
const { sin, cos, abs, exp, max, min, PI, round, floor, hypot } = Math
const tau = PI * 2
const clamp = (x) => min(1, max(0, x))
const smooth = (x) => ((x = clamp(x)), x * x * (3 - 2 * x))

// One table for the mesh and the texture, so a spine cluster in either of them
// sits on the same areole. Lengths are in stem radii. `gap` is the distance
// between areoles along a rib. Neighbouring ribs are half a gap apart.
// Ribs, gap, colour and share of the crests, spines in a cluster, their length,
// width and colour, areole radius, height of the corky foot. Only one areole in
// `every` has long spines, as many as the mesh has clusters. `pale` mixes a
// chalky coat into the body.
const row = (ribs, gap, crest, tint, stars, reach, width, spine, areole, foot = 0.3, more) => ({
  ribs, gap, crest, tint, stars, reach, width, spine, areole, foot, every: 1, scab: 0.15, ...more,
})
// prettier-ignore
const coats = {
  saguaro: row(15, .35, '#b7ae83', .55, 6, .34, .036, '#d6cbb5', .085, .36, { every: 3 }),
  pipe: row(13, .5, '#8f8a62', .4, 6, .4, .034, '#5a4a3b', .09, .3, { every: 4 }),
  cereus: row(8, .7, '#a4ad8c', .4, 6, .45, .036, '#75604c', .11, .3, { every: 3 }),
  wool: row(16, .4, '#cfd0c2', .5, 13, 1.3, .04, '#ece8df', .08, .16, { pale: .6, hair: true }),
  torch: row(18, .42, '#e3e5da', .6, 10, .62, .026, '#fbfaf2', .07, .16, { pale: .6, every: 3 }),
  mandacaru: row(6, .75, '#9aa06c', .4, 7, .6, .036, '#b3955d', .13, .4, { every: 2 }),
  pachycladus: row(9, .65, '#d9d0a0', .4, 7, .48, .034, '#e2b04a', .11, .22, { every: 3 }),
  thouarsii: row(14, .55, '#a9a878', .4, 6, .38, .034, '#75604a', .09, .36, { every: 3 }),
  nesioticus: row(14, .4, '#c9a457', .4, 7, .52, .03, '#e6c574', .08, .16, { every: 2 }),
  barrel: row(0, .14, '#e8dc94', .4, 8, .2, .017, '#f6cd4b', .036, .1, { scab: .07 }),
  fishhook: row(0, .21, '#d9b08c', .34, 8, .17, .011, '#d9b08c', .05, .22, { hook: '#b5533a', scab: .09 }),
  globose: row(0, .2, '#e8dcc0', .34, 6, .1, .012, '#a5825a', .045, .12, { scab: .07 }),
  melocactus: row(0, .22, '#e8dcc0', .34, 6, .2, .016, '#c9a273', .05, .14, { scab: .08 }),
  finger: row(9, .36, '#d8d58a', .3, 11, .36, .026, '', .09, .1),
}
const pads = new Set(['pear', 'ears', 'beavertail', 'galapageia'])

// The skin fills the lower seven eighths of the atlas. U follows the stem and
// repeats, V goes round it once. The strip above holds the four plain tiles.
const share = 7 / 8,
  inset = 0.02
export function cactusCoat(m) {
  const pad = pads.has(m.form)
  const base = pad
    ? m.form === 'ears'
      ? row(36, 0.4 * (0.245 / m.width), '', 0, 9, 0.13, 0.034, '#f0cf62', 0.042, 0.12, { pad, scab: 0.11 })
      : row(20, 0.636 * ((m.form === 'beavertail' ? 0.29 : 0.245) / m.width), '', 0, 6, 0.085, 0.026, '#eed499', 0.05, 0.2, { pad, scab: 0.11 })
    : coats[m.form]
  const { gap } = base
  // Texels are square when one repeat is this many areoles long.
  const period = max(3, round(tau / (share * (1 - 2 * inset) * gap)))
  return { ...base, ribs: base.ribs || m.count, period }
}
export const skinUV = (coat, tier, turn) => [tier / coat.period, share * (inset + (1 - 2 * inset) * turn)]
export const plainUV = (tile, u, v) => [((tile % 4) + 0.06 + 0.88 * u) / 4, share + (1 - share) * (0.08 + 0.84 * v)]

function bodyColour(p, coat) {
  const c = new Color(p.leaf)
  return coat.pale ? c.lerp(new Color('#c4c8bb'), coat.pale) : c
}
// Vertex colours can only darken the texture. Healthy skin holds back some red,
// so that the corky foot can turn brown.
function redShare(body) {
  return min(1, max(0.62, body.r * 1.2))
}
// Turns the wanted colour of a stem into the vertex colour that yields it.
export function skinTint(p, coat) {
  const body = bodyColour(p, coat),
    red = redShare(body)
  // Brown as bright as the skin allows. Spines share the vertex colours of the
  // foot, so never let the red run far ahead of the green.
  const bark = new Color('#7d6d57')
  const lit = min(1, body.r / red / bark.r),
    foot = [(lit * bark.r * red) / body.r, (lit * bark.g) / body.g, (lit * bark.b) / body.b]
  foot[1] = min(1, max(foot[1], foot[0] * 0.6))
  foot[2] = min(1, max(foot[2], foot[0] * 0.62))
  return (c, dark = 1, cork = 0) => {
    const r = red * min(1.6, c.r / max(0.004, body.r)),
      g = min(1.6, c.g / max(0.004, body.g)),
      b = min(1.6, c.b / max(0.004, body.b))
    return new Color(
      min(1, dark * (r + (foot[0] - r) * cork)),
      min(1, dark * (g + (foot[1] - g) * cork)),
      min(1, dark * (b + (foot[2] - b) * cork)),
    )
  }
}

export function paintCactus(p, m, { noise, cells }, { n, albedo, orm, height }) {
  const coat = cactusCoat(m),
    { ribs, gap, period, pad, areole } = coat
  const painted = p.spines === 'texture',
    age = p.weathering,
    relief = p.veins / 0.74
  const rng = random(p.seed + 7741)
  const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16))
  const body = bodyColour(p, coat),
    skin = rgb('#' + body.getHexString()),
    crest = pad ? skin : rgb(coat.crest),
    spine = rgb(coat.spine || p.tips)
  const rows = round(n * share)
  // Texels in one stem radius, along and around the stem.
  const along = n / (period * gap),
    turnwise = (rows * (1 - 2 * inset)) / tau
  const stretch = (period * gap) / tau
  // Noise lattice with cells of the given size in stem radii.
  const lattice = (size) => [min(255, max(2, round((tau * stretch) / size))), min(255, max(2, round(tau / size)))]
  const [bs, bq] = lattice(1.3),
    [ls, lq] = lattice(0.3),
    [ms, mq] = lattice(0.11),
    [fs, fq] = lattice(0.042),
    [ws] = lattice(0.075),
    [, wq] = lattice(0.42),
    [cs, cq] = lattice(0.16)
  const straw = [158, 143, 116],
    felted = pad ? spine : [150, 134, 108]
  for (let y = 0, k = 0; y < rows; y++) {
    const q = ((y + 0.5) / rows - inset) / (1 - 2 * inset)
    const phase = q * ribs,
      rib = round(phase),
      off = phase - rib,
      odd = (((rib + ribs) % ribs) % 2) / 2
    const valley = pad ? 0 : 2 * abs(off),
      X = (off * tau) / ribs
    for (let x = 0; x < n; x++, k++) {
      const s = (x + 0.5) / n
      const blotch = noise(s, q, bs, bq) - 0.5,
        lump = noise(s, q, ls, lq) - 0.5,
        mid = noise(s + 0.004 * lump, q, ms, mq) - 0.5,
        fine = noise(s, q, fs, fq) - 0.5
      // Shallow creases run across the ribs and wander with the lumps.
      const crease = max(0, 0.36 - noise(s + 0.03 * lump, q + 0.02 * mid, ws, wq)) * (pad ? 0.6 : 1.4 - 0.7 * valley)
      const facet = min(1, 1.6 * cells(s, q, cs, cq))
      const pore = max(0, 0.27 - (fine + 0.5)) * 2.4
      let top = 0.5 + 0.17 * lump + 0.15 * mid + 0.09 * fine - 0.34 * crease + 0.05 * facet - 0.12 * pore
      // Mottled skin: paler and yellower lumps, darker creases and pores.
      let light = 1.13 + 0.15 * blotch + 0.19 * lump + 0.14 * mid + 0.11 * fine - 0.42 * crease - 0.32 * pore + 0.07 * (facet - 0.6)
      const warm = 0.03 + 0.16 * blotch + 0.1 * lump
      const edge = pad ? 0 : coat.tint * smooth(1.1 - 2.1 * valley + 0.7 * lump + 0.4 * mid)
      let r = skin[0] + (crest[0] - skin[0]) * edge,
        g = skin[1] + (crest[1] - skin[1]) * edge,
        b = skin[2] + (crest[2] - skin[2]) * edge
      r *= 1 + warm
      b *= 1 - warm
      if (!pad) {
        // The groove is dark, and dust and dead fluff collect in it.
        const deep = smooth((valley - 0.5) * 2.2)
        light *= 1 - 0.36 * deep
        top -= 0.16 * smooth((valley - 0.72) * 3.6)
        const dust = age * 1.5 * smooth((valley - 0.6 + 0.5 * mid + 0.35 * blotch) * 2.8) * (0.45 + 0.9 * (fine + 0.5))
        const w = min(0.8, dust)
        r += (straw[0] - r) * w
        g += (straw[1] - g) * w
        b += (straw[2] - b) * w
        top += 0.09 * w
      }
      // Corky flecks grow with age.
      const fleck = age * smooth((mid + 0.6 * blotch + 0.5 * fine - 0.36) * 6)
      r += (150 - r) * 0.55 * fleck
      g += (128 - g) * 0.55 * fleck
      b += (98 - b) * 0.55 * fleck
      const tier = s * period - odd
      const Y = (tier - round(tier)) * gap
      const d = hypot(X, Y * 0.85) / areole
      if (d < 2.6) {
        // A rounded bump that carries a small felt cushion.
        top += 0.34 * exp(-d * d * 0.8)
        const felt = smooth((0.86 - d + 0.5 * fine) * 4)
        const ring = exp(-((d - 1.15) ** 2) * 6)
        light *= 1 - 0.2 * ring * (1 - felt)
        const tone = (!pad ? 0.62 : painted ? 1 : 0.8) + 0.5 * (fine + 0.5)
        r += (felted[0] * tone - r) * 0.85 * felt
        g += (felted[1] * tone - g) * 0.85 * felt
        b += (felted[2] * tone - b) * 0.85 * felt
        light += (1 - light) * felt * 0.6
      }
      height[k] = top
      albedo[k * 4] = r * light
      albedo[k * 4 + 1] = g * light
      albedo[k * 4 + 2] = b * light
      orm[k * 4 + 1] = 255 * min(1, max(0.2, p.roughness + 0.16 - 0.2 * edge - 0.1 * lump + 0.12 * valley * valley))
    }
  }

  // Everything below is drawn as separate marks. S repeats, and a mark near
  // either border of V is drawn on both sides of it.
  function mark(s, q, long, high, draw) {
    const cx = s * n
    for (const shift of [-1, 0, 1]) {
      const cy = (inset + (1 - 2 * inset) * (q + shift)) * rows
      const h = high * turnwise + 1
      if (cy + h < 0 || cy - h > rows) continue
      const w = min(n / 2, long * along + 1)
      for (let y = max(0, floor(cy - h)); y < min(rows, cy + h); y++)
        for (let x = floor(cx - w); x < cx + w; x++) draw(y * n + (((x % n) + n) % n), (x + 0.5 - cx) / along, (y + 0.5 - cy) / turnwise)
    }
  }
  function blend(i, c, k, shade = 1) {
    for (let j = 0; j < 3; j++) albedo[4 * i + j] += (c[j] * shade - albedo[4 * i + j]) * k
  }
  // A tapered line from a point, in stem radii.
  function stroke(s, q, dx, dy, width, c, { lift = 0.14, alpha = 1, bend = 0 } = {}) {
    const length = hypot(dx, dy),
      ux = dx / length,
      uy = dy / length,
      soft = 1 / along
    const half = length / 2,
      sag = width + soft + abs(bend) * length
    mark(s + (dx / 2) * along / n, q + dy / 2 / tau, abs(dx) / 2 + sag, abs(dy) / 2 + sag, (i, x, y) => {
      const t = ((x * ux + y * uy) + half) / length
      if (t < -0.02 || t > 1.02) return
      const a = abs(-x * uy + y * ux + bend * length * sin(PI * clamp(t)))
      const w = 0.5 * width * (1 - 0.8 * t)
      const k = alpha * clamp((w - a) / soft + 0.5)
      if (!k) return
      blend(i, c, k, 0.86 + 0.24 * t)
      height[i] += lift * k * (1 - 0.6 * t)
    })
  }
  function shadow(s, q, dx, dy, width, k) {
    const length = hypot(dx, dy),
      ux = dx / length,
      uy = dy / length,
      half = length / 2
    mark(s + (dx / 2) * along / n, q + dy / 2 / tau, abs(dx) / 2 + width, abs(dy) / 2 + width, (i, x, y) => {
      const t = clamp((x * ux + y * uy + half) / length),
        px = x - (t * length - half) * ux,
        py = y - (t * length - half) * uy
      const dark = 1 - k * clamp(1 - hypot(px, py) / width)
      for (let j = 0; j < 3; j++) albedo[4 * i + j] *= dark
    })
  }

  // Old wounds: a few pale, sunken scabs with a raised dark rim.
  for (let i = 0, count = round(age * 7); i < count; i++) {
    const size = coat.scab * (0.55 + 1.1 * rng() ** 2),
      long = 1 + 1.3 * rng(),
      lean = 0.7 * (rng() - 0.5),
      a = rng() * tau,
      b = rng() * tau,
      tone = 0.86 + 0.2 * rng(),
      s0 = rng(),
      q0 = rng()
    mark(s0, q0, size * long * 1.7, size * long * 1.7, (k, x, y) => {
      const u = (x * cos(lean) + y * sin(lean)) / long,
        w = y * cos(lean) - x * sin(lean),
        angle = Math.atan2(w, u)
      const s = (k % n) / n,
        q = floor(k / n) / rows
      const rough = 0.5 * (noise(s, q, ms, mq) - 0.5) + 0.35 * (noise(s, q, fs, fq) - 0.5)
      const d = hypot(u, w) / (size * (1 + 0.24 * sin(2 * angle + a) + 0.16 * sin(5 * angle + b))) + rough
      if (d > 1.5) return
      const rim = exp(-((d - 1) ** 2) * 42),
        inside = smooth((1 - d) * 7),
        crack = exp(-cells(s, q, cs * 2 > 255 ? cs : cs * 2, cq * 2 > 255 ? cq : cq * 2) * 9)
      blend(k, [200, 172, 146], 0.94 * inside, tone * (1 + 0.3 * rough - 0.34 * crack + 0.1 * (1 - d)))
      blend(k, [66, 50, 36], 0.8 * rim)
      height[k] += 0.13 * rim - 0.1 * inside - 0.07 * crack * inside
      orm[4 * k + 1] = max(orm[4 * k + 1], 235 * inside)
    })
  }
  // Loose threads of dead fluff caught between the ribs.
  if (!pad)
    for (let i = 0, count = round(age * ribs * period * 0.8); i < count; i++) {
      const s = rng(),
        q = (floor(rng() * ribs) + 0.5 + 0.26 * (rng() - 0.5)) / ribs,
        a = (rng() - 0.5) * 2.2 + (rng() < 0.5 ? PI : 0),
        l = (0.12 + 0.2 * rng()) * min(1, 6 / ribs + 0.45) * min(1, gap * 3)
      stroke(s, q, l * cos(a), l * sin(a) * 0.6, 0.02, [214, 205, 184], { alpha: 0.55, lift: 0.05, bend: rng() - 0.5 })
    }
  // Spines. Every areole has short ones, in place of the clusters that the mesh
  // leaves out. With the spines in the texture some have their full length.
  const stars = coat.stars,
    width = max(coat.width, 1.2 / along)
  for (let k = 0; k < ribs; k++)
    for (let j = 0; j < period; j++) {
      const s = (j + (k % 2 ? 0.5 : 0)) / period,
        q = k / ribs
      const full = painted && (coat.hair || (j + 2 * k) % coat.every === 0),
        size = full ? 1 : min(0.45, (0.55 * gap) / coat.reach)
      const spin = rng() * tau
      const lines = Array.from({ length: full ? stars : max(4, stars - 2) }, (_, i) => {
        const l = coat.reach * size * (0.62 + 0.5 * rng())
        if (coat.hair && full) return [-l * (0.75 + 0.3 * rng()), l * 0.34 * (rng() - 0.5), 0.8 + 0.3 * rng()]
        const a = spin + ((i + 0.5 * (rng() - 0.5)) * tau) / stars
        return [l * cos(a), l * sin(a), 0.82 + 0.3 * rng()]
      })
      if (full) for (const [x, y] of lines) shadow(s - 0.035 * coat.reach * along / n, q + 0.01 * coat.reach, x, y, width * 1.7, coat.hair ? 0.12 : 0.3)
      for (const [x, y, tone] of lines)
        stroke(s, q, x, y, width, spine.map((c) => c * tone), {
          alpha: full ? 1 : 0.8,
          lift: full ? 0.2 : 0.1,
          bend: coat.hair && full ? 0.3 * (rng() - 0.5) : 0,
        })
      if (full && coat.hook) stroke(s, q, -coat.reach * 0.9, coat.reach * 0.2, width * 1.8, rgb(coat.hook), { lift: 0.3, bend: 0.12 })
    }

  // Four plain tiles for flowers, fruit, bark and the spines of the mesh.
  for (let y = rows, k = rows * n; y < n; y++)
    for (let x = 0; x < n; x++, k++) {
      const u = (((x + 0.5) * 4) / n) % 1,
        v = (y + 0.5 - rows) / (n - rows),
        tile = floor((x * 4) / n)
      const grain = noise(u, v, 40, 30) - 0.5,
        cloud = noise(u, v, 7, 9) - 0.5
      const fibre = tile === 2 ? 0.16 * sin(u * 60 + 4 * v) : tile === 0 ? noise(u + 0.02 * cloud, v, 24, 4) - 0.5 : 0
      height[k] = 0.5 + 0.08 * grain + 0.06 * cloud + 0.12 * fibre
      const tone = 255 * min(1, 0.96 + 0.05 * grain + 0.05 * cloud + 0.09 * fibre)
      albedo[4 * k] = albedo[4 * k + 1] = albedo[4 * k + 2] = tone
      orm[4 * k + 1] = 255 * max(0.16, p.roughness + 0.08 * grain)
    }
  const red = redShare(body) ** (-1 / 2.25)
  for (let k = 0; k < n * n; k++) {
    const i = 4 * k
    if (k < rows * n) {
      // Keep the hue of pale marks when their red would run out of range.
      const r = albedo[i] * red,
        scale = min(1, 255 / r)
      albedo[i] = r * scale
      albedo[i + 1] *= scale
      albedo[i + 2] *= scale
    }
    height[k] = clamp(0.5 + (height[k] - 0.5) * relief)
    albedo[i + 3] = 255
    orm[i] = 180 + height[k] * 75
    orm[i + 2] = 0
    orm[i + 3] = 255 * height[k]
  }
}
