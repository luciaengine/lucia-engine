import { Color } from 'three'
import { cells } from './produce.js'
import { paintFlesh } from './produce-flesh.js'
import { crease, eye, figure, kernel, kernels, read, rib, stretch, suture } from './produce-shape.js'
import { random } from '../rules.js'
const { sin, cos, abs, exp, max, min, hypot, floor, ceil, round, sqrt, PI } = Math
const tau = PI * 2
const ramp = (a, b, x) => {
  const t = min(1, max(0, (x - a) / (b - a)))
  return t * t * (3 - 2 * t)
}
const hex = (s) => {
  const k = parseInt(s.replace('#', ''), 16)
  return [k >> 16, (k >> 8) & 255, k & 255]
}
const blend = (a, b, t) => a.map((x, i) => x + (b[i] - x) * t)
const dim = (a, k) => a.map((x) => x * k)
const brown = hex('6b4a2b'),
  soot = hex('2c1f17'),
  cream = hex('efe3bd'),
  leafy = hex('6f8f3a')

// Unlike the other nature models, fruit carries its colours in the texture: streaks,
// lenticels and blemishes are finer than any mesh. The two small cells stay pale, as
// the mesh colours the stalks and leaves.
export function paintProduce(p, field, _, buffers) {
  const { n, albedo, orm, height } = buffers,
    f = figure(p),
    area = cells(f.form, !!f.cut)
  const base = hex(p.leaf),
    accent = hex(p.tips),
    relief = p.veins / 0.74,
    rng = random(p.seed + 911)
  const N = f.solid,
    { noise, cells: crack } = field,
    { vary, old, unripe } = f,
    ripe = min(1, old)
  const fbm = (x, y, z) => N(x, y, z) * 0.55 + N(x * 2.1 + 5, y * 2.1, z * 2.1) * 0.3 + N(x * 4.3, y * 4.3 + 9, z * 4.3) * 0.15 - 0.5
  const o = { r: 0, g: 0, b: 0, h: 0, q: 0, x: 0, y: 0, z: 0, u: 0, t: 0, a: 0 }
  const set = (c) => {
    o.r = c[0]
    o.g = c[1]
    o.b = c[2]
  }
  const to = (c, k) => {
    k = k < 0 ? 0 : k > 1 ? 1 : k
    o.r += (c[0] - o.r) * k
    o.g += (c[1] - o.g) * k
    o.b += (c[2] - o.b) * k
  }
  const light = (k) => {
    o.r *= k
    o.g *= k
    o.b *= k
  }
  // The colour of a skin between its unripe and its old one.
  const stage = (young, late) => blend(blend(base, young, unripe), late, ripe)
  const tools = { p, f, o, N, fbm, noise, crack, set, to, light, base, accent, vary, stage, old, ripe, unripe, rng }
  const { skin, marks } = (skins[f.form === 'finger' ? 'banana' : f.form] ?? skins.apple)(tools)

  const left = area.skin[0] * n,
    low = area.skin[1] * n,
    wide = area.skin[2] * n,
    tall = area.skin[3] * n,
    split = round((area.skin[1] * 2 + area.skin[3]) * n)
  // The renderer scales a normal by the denser of the two texture axes. Relief in
  // centimetres then keeps its true slope all over the fruit.
  const girth = tau * f.wide
  const across = wide / girth
  const down = (y) => {
    const t = (y + 0.5 - low) / tall
    return min(1, max(0, t))
  }
  const row = (y) => {
    const t = down(y),
      r = max(0.02 * f.wide, read(f.R, t)),
      dt = 0.5 / tall
    const pace = (read(f.S, min(1, t + dt)) - read(f.S, max(0, t - dt))) / (min(1, t + dt) - max(0, t - dt))
    return min(3, max(wide / (tau * r), tall / pace) / across)
  }
  const rotten = blend(brown, soot, 0.45),
    mould = 1.6 / f.wide
  const scale = new Float32Array(split)
  const unit = across / (n * 0.018)
  const cs = new Float32Array(n),
    sn = new Float32Array(n)
  for (let x = 0; x < n; x++) {
    const a = ((x + 0.5 - left) / wide) * tau
    cs[x] = cos(a)
    sn[x] = -sin(a)
  }
  const put = (k, y) => {
    albedo[k * 4] = o.r
    albedo[k * 4 + 1] = o.g
    albedo[k * 4 + 2] = o.b
    albedo[k * 4 + 3] = 255
    height[k] = 0.5 + o.h * scale[y]
    orm[k * 4] = 255
    orm[k * 4 + 1] = 255 * o.q
  }
  for (let y = 0, k = 0; y < split; y++) {
    const t = down(y),
      r = read(f.R, t),
      h = read(f.Y, t)
    scale[y] = row(y) * unit * relief
    for (let x = 0; x < n; x++, k++) {
      o.x = cs[x] * r
      o.y = h
      o.z = sn[x] * r
      o.u = (x + 0.5 - left) / wide
      o.u -= floor(o.u)
      o.t = t
      o.a = r
      o.h = 0
      o.q = p.roughness
      skin(o)
      // Past its best a skin only darkens.
      if (old > 1) to(rotten, 0.5 * (old - 1) * (0.35 + 0.9 * ramp(0.35, 0.7, N(o.x * mould + 31, o.y * mould, o.z * mould))))
      put(k, y)
    }
  }

  // Marks of a known size: pores, lenticels, eyes, scars. Each is drawn on the skin around
  // its own point, so it stays round near the ends and runs on across the closing line.
  const total = new Float32Array(257)
  for (let i = 1; i < 257; i++) total[i] = total[i - 1] + (f.R[i] + f.R[i - 1]) * (f.S[i] - f.S[i - 1])
  const spread = (i, count, jitter = 1) => {
    const want = total[256] * min(0.9999, max(0, (i + 0.5 + jitter * (rng() - 0.5) * 3) / count))
    let a = 0,
      b = 256
    while (b - a > 1) {
      const m = (a + b) >> 1
      if (total[m] <= want) a = m
      else b = m
    }
    return [(i * 0.61803398875 + jitter * 0.9 * (rng() - 0.5) / sqrt(count)) % 1, (a + (want - total[a]) / (total[b] - total[a] || 1)) / 256]
  }
  function stamp(u, t, size, draw) {
    const s0 = read(f.S, t),
      r0 = read(f.R, t),
      mid = low + t * tall - 0.5
    for (const dir of [1, -1])
      for (let y = dir > 0 ? floor(mid) + 1 : floor(mid); y >= 0 && y < split; y += dir) {
        const T = down(y),
          ds = read(f.S, T) - s0,
          r = max(0.004 * f.wide, (read(f.R, T) + r0) / 2)
        if (abs(ds) > size || y < low - 6 || y > low + tall + 6) break
        const half = min(0.5, sqrt(size * size - ds * ds) / (tau * r)) * wide
        const cx = left + u * wide - 0.5
        const from = ceil(cx - half),
          till = min(from + wide, cx + half)
        for (let x = from; x <= till; x++) {
          const dx = ((x - cx) / wide) * tau * r
          const e = hypot(dx, ds) / size
          if (e >= 1) continue
          // The margins at both sides hold the same texels again.
          for (const X of [x, x - round(wide), x + round(wide)])
            if (X >= 0 && X < n) draw(y * n + X, e, dx, ds, y)
        }
      }
  }
  const pen = {
    spread,
    stamp,
    ink(k, c, a) {
      if (a <= 0) return
      a = min(1, a)
      for (let i = 0; i < 3; i++) albedo[k * 4 + i] += (c[i] - albedo[k * 4 + i]) * a
    },
    lift(k, y, h) {
      height[k] += h * scale[y]
    },
    gloss(k, d) {
      orm[k * 4 + 1] += 255 * d
    },
    // A worn line over the skin: scratches, sap runs and cork.
    line(u, t, way, long, size, draw) {
      let a = way
      const step = size * 0.6
      for (let s = 0; s < long; s += step) {
        const fade = sin(PI * min(1, (s + step) / (long + step)))
        stamp(u, t, size, (k, e, dx, dy, y) => draw(k, (1 - e) * fade, dx, dy, y))
        a += (rng() - 0.5) * 0.16
        const r = max(0.1, read(f.R, t))
        u = (u + (cos(a) * step) / (tau * r) + 1) % 1
        // T runs slower where the outline turns, so measure the pace on the spot.
        const pace = max(0.2 * f.length, (read(f.S, min(1, t + 0.01)) - read(f.S, max(0, t - 0.01))) / 0.02)
        t = min(0.98, max(0.02, t + (sin(a) * step) / pace))
      }
    },
  }
  marks?.(pen)
  if (old) spoil(tools, pen)
  if (p.dirt) {
    // Soil stays in hollows and dries on one side in crusts with a ragged edge.
    const wet = hex('563c26'),
      dry = hex('957552'),
      q = 1.1 / sqrt(f.wide)
    for (let y = 0, k = 0; y < split; y++) {
      const t = down(y),
        r = read(f.R, t),
        h = read(f.Y, t)
      for (let x = 0; x < n; x++, k++) {
        const X = cs[x] * r,
          Z = sn[x] * r
        // Bent coordinates hide the lattice of the noise.
        const bend = 0.9 * (N(X * q * 2.3, h * q * 2.3, Z * q * 2.3 + 5) - 0.5),
          wide = 0.5 + fbm(X * q + 17 + bend, h * q * 0.8 - bend, Z * q + bend),
          fine = N(X * q * 6 + bend, h * q * 6, Z * q * 6),
          dust = N(X * 13, h * 13, Z * 13)
        const deep = min(0, (height[k] - 0.5) / (scale[y] || 1)) / sqrt(f.wide)
        const want = 1.12 * p.dirt - 0.14 - 0.95 * wide - 0.26 * fine - 2.2 * deep * p.dirt
        const crust = ramp(-0.16, 0.16, want + 0.12 * (dust - 0.5)),
          film = min(1, 0.3 * p.dirt + 0.55 * ramp(-0.6, 0, want)) * p.dirt
        if (crust + film <= 0) continue
        pen.ink(k, dry, 0.62 * film * (0.55 + 0.7 * dust))
        pen.ink(k, blend(wet, dry, 0.15 + 0.7 * dust), 0.92 * crust)
        pen.lift(k, y, crust * (0.012 + 0.02 * dust) * sqrt(f.wide))
        orm[k * 4 + 1] += (235 - orm[k * 4 + 1]) * min(1, crust + 0.6 * film)
      }
    }
  }

  // Cavities catch less light than the skin around them.
  for (let y = 0, k = 0; y < split; y++)
    for (let x = 0; x < n; x++, k++) {
      const h = (height[k] - 0.5) / (scale[y] || 1)
      orm[k * 4] = 255 * min(1, max(0.55, 1 + min(0, h) * (2.2 / sqrt(f.wide))))
      orm[k * 4 + 1] = max(41, orm[k * 4 + 1])
    }
  paintParts(p, field, f, buffers, split, f.cut ? 0.25 : 0.5)
  if (f.cut) paintFlesh(p, f, { ...tools, unit, stretch: stretch(f) }, buffers, area.flesh)
}

// Stalk grain on the left and leaf veins on the right.
function paintParts(p, { noise, cells: crack }, f, { n, albedo, orm, height }, split, wide) {
  const parallel = ['pineapple', 'maize', 'onion', 'leek'].includes(f.form),
    high = n - split
  for (let y = split; y < n; y++)
    for (let x = 0; x < n * 2 * wide; x++) {
      const k = y * n + x,
        v = (y + 0.5 - split) / high,
        u = ((x + 0.5) / (n * wide)) % 1
      const grain = noise(u, v, 97, 61) - 0.5,
        cloud = noise(u, v, 9, 7) - 0.5
      let l, h, q
      if (x < n * wide) {
        const fibre = noise(u + 0.02 * cloud, v, 46, 5) - 0.5,
          fine = noise(u + 0.02 * cloud, v, 107, 13) - 0.5,
          split = exp(-crack(u + 0.03 * cloud, v, 19, 4) * 9)
        l = 0.93 + 0.2 * fibre + 0.16 * fine + 0.1 * grain - 0.2 * split
        h = 0.5 + 0.05 * fibre + 0.04 * fine - 0.035 * split
        q = 0.76 + 0.15 * cloud
      } else {
        const w = (u * 2) % 1,
          d = abs(w - 0.5) * 2
        const rib = exp(-d * 24)
        const side = parallel
          ? 0.55 * max(0, cos(tau * w * 13)) ** 3
          : max(0, cos(tau * (v * 7 - d * 1.1))) ** 10 * (1 - 0.6 * d)
        const net = exp(-crack(u, v, 26, 16) * 11)
        l = 0.92 + 0.13 * rib + 0.11 * side + (parallel ? 0 : 0.07 * net) + 0.12 * cloud + 0.09 * grain
        h = 0.5 + 0.028 * rib + 0.02 * side + (parallel ? 0 : 0.012 * net) + 0.01 * grain
        q = 0.62 + 0.12 * cloud
      }
      height[k] = 0.5 + ((h - 0.5) * p.veins) / 0.74
      albedo[k * 4] = 255 * l
      albedo[k * 4 + 1] = 255 * l
      albedo[k * 4 + 2] = 255 * l * 0.985
      albedo[k * 4 + 3] = 255
      orm[k * 4] = 230
      orm[k * 4 + 1] = 255 * q
    }
}

// Old fruit loses its shine and goes brown in soft patches.
function spoil({ rng, vary, f, N, base, old }, { spread, stamp, ink, lift, gloss }) {
  const rot = blend(brown, dim(base, 0.5), 0.45)
  for (let i = 0; i < 26 + 22 * max(0, old - 1); i++) {
    const [u, t] = spread(floor(rng() * 200), 200),
      size = f.wide * (0.03 + 0.2 * rng() ** 3) * (0.6 + vary * 0.5) * (0.35 + 0.65 * old),
      dark = (0.35 + 0.4 * rng()) * min(1, 1.3 * old),
      way = rng() * 9
    stamp(u, t, size, (k, e, dx, dy, y) => {
      const sx = dx / size,
        sy = dy / size
      const edge = 0.95 - e + 0.75 * (N(sx * 1.3 + way, sy * 1.3, way) - 0.5) + 0.3 * (N(sx * 4, sy * 4 + way, way) - 0.5)
      const a = ramp(0, 0.6, edge) * ramp(1, 0.8, e)
      ink(k, rot, dark * a)
      lift(k, y, -0.012 * f.wide * a)
      gloss(k, 0.16 * a)
    })
  }
}

// Fine dots of one kind strewn over the whole skin.
function dots({ rng }, { spread, stamp, ink, lift, gloss }, count, size, { ink: c, a = 0.5, h = 0, q = 0, long = 1, where, bare } = {}) {
  for (let i = 0; i < count; i++) {
    const [u, t] = spread(i, count),
      keep = where ? where(u, t) : 1
    if (rng() > keep) continue
    const s = size[0] + (size[1] - size[0]) * rng() ** 1.7,
      amount = 0.55 + 0.45 * rng()
    stamp(u, t, s * long, (k, e, dx, dy, y) => {
      const d = long === 1 ? e : hypot(dx / s, dy / (s * long))
      if (d >= 1) return
      const m = (1 - d * d) ** 2 * amount
      if (c) ink(k, c, a * min(1, 1.7 * m))
      if (h) lift(k, y, h * m)
      if (q) gloss(k, q * m)
      if (bare) bare(k, d, m, y)
    })
  }
}

// Each kind returns a skin, which sets colour, relief in centimetres and roughness at a
// point, and the marks drawn over it.
const skins = {
  apple(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, old, ripe, unripe, f } = tl
    const ground = stage(hex('8fae3a'), hex('d3a544'))
    const sunny = f.phase,
      deep = dim(accent, 0.62),
      warm = blend(ground, accent, 0.55),
      russet = hex('a3824a')
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.42, y * 0.42, z * 0.42),
          fine = N(x * 9, y * 9, z * 9) - 0.5,
          speck = N(x * 21, y * 21, z * 21) - 0.5,
          side = 0.5 + 0.5 * cos(u * tau - sunny)
        set(ground)
        to(hex('a9b552'), (0.45 * ramp(0.05, -0.35, cloud) + 0.55 * ramp(0.84, 0.99, t)) * (1 - 0.6 * ripe))
        // The blush is a wash first. Short broken streaks only show where it thins out.
        const bent = u + 0.012 * cloud + 0.004 * fine
        const streak = 0.5 * noise(bent, t * 0.8, 151, 4) + 0.3 * noise(bent, t, 67, 7) + 0.2 * noise(bent, t, 256, 13)
        const blush = (0.56 + 0.62 * side + 1.15 * cloud * vary) * ramp(-0.03, 0.2, t) * ramp(1.05, 0.88, t) * (1 - 0.62 * unripe)
        const wash = ramp(0.12, 0.82, blush + 0.3 * (streak - 0.5) + 0.12 * fine)
        to(warm, 0.85 * wash)
        to(accent, 0.94 * ramp(0.4, 0.92, blush + 0.55 * (streak - 0.5) + 0.1 * speck))
        to(deep, 0.5 * ramp(0.95, 1.5, blush + 0.75 * (streak - 0.5) + 0.35 * cloud))
        light(0.985 + 0.09 * cloud + 0.05 * fine + 0.05 * speck)
        const rust = t > 0.5 ? ramp(1.55, 0.6, o.a + 0.9 * (noise(u, 0.3, 31, 3) - 0.5) + 0.8 * cloud) : 0
        to(russet, 0.62 * rust * (0.6 + 0.8 * N(x * 12, y * 12, z * 12)))
        const eyeEnd = ramp(0.06, 0.02, t)
        to(brown, 0.6 * eyeEnd)
        o.h = 0.014 * cloud + 0.0016 * fine + 0.004 * rust * speck - (old ? 0.03 * old * abs(fbm(x * 2, y * 0.7, z * 2)) : 0)
        // Wax is rubbed thin in places, which breaks up the shine.
        o.q += 0.05 + 0.16 * ramp(0.42, 0.7, N(x * 1.4 + 5, y * 1.4, z * 1.4)) + 0.06 * fine + 0.35 * rust + 0.2 * eyeEnd + 0.15 * ripe
      },
      marks(pen) {
        dots(tl, pen, 1150, [0.016, 0.048], { ink: hex('e2c596'), a: 0.52, h: 0.0018, q: 0.12, where: (u, t) => (t > 0.1 && t < 0.86 ? 0.9 : 0.4) })
        dots(tl, pen, 90, [0.012, 0.035], { ink: soot, a: 0.35 })
        dots(tl, pen, 7, [0.05, 0.13], { ink: hex('8a6a3a'), a: 0.4, q: 0.2 })
        scuffs(tl, pen, 4, 0.8, 0.045, hex('b08a4c'))
      },
    }
  },
  pear(tl) {
    const { o, N, fbm, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('7f9a35'), 0.85), blend(base, hex('c9a23a'), 0.7))
    const russet = hex('9a713a')
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.45, y * 0.45, z * 0.45),
          fine = N(x * 11, y * 11, z * 11) - 0.5
        set(ground)
        to(hex('8ea43a'), 0.6 * ramp(0.12, -0.3, cloud))
        to(accent, 0.5 * ramp(0.35, 1, 0.5 + 0.5 * cos(u * tau - f.phase) + cloud) * ramp(0.1, 0.35, t) * ramp(1, 0.7, t))
        light(0.98 + 0.16 * cloud + 0.05 * fine)
        const rust = max(ramp(0.13, 0.03, t + 0.12 * cloud), ramp(0.88, 0.97, t + 0.2 * cloud), 0.75 * ramp(0.16, 0.3, fbm(x * 0.9 + 7, y * 0.9, z * 0.9) * vary))
        to(russet, 0.62 * rust * (0.75 + 0.8 * fine))
        o.h = 0.016 * cloud + 0.006 * fine * (0.3 + rust)
        o.q += 0.1 * cloud + 0.28 * rust
      },
      marks(pen) {
        dots(tl, pen, 1500, [0.018, 0.045], { ink: hex('7a5a2c'), a: 0.6, h: 0.002, q: 0.15 })
        dots(tl, pen, 16 + 30 * min(1.6, old), [0.04, 0.13], { ink: brown, a: 0.45, q: 0.1 })
        scuffs(tl, pen, 5, 0.9, 0.05, brown)
      },
    }
  },
  peach(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('a9b558'), 0.75), base),
      deep = dim(accent, 0.58)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.55, y * 0.55, z * 0.55),
          down = N(x * 17, y * 17, z * 17) - 0.5,
          stipple = N(x * 7, y * 7, z * 7) - 0.5
        set(ground)
        to(hex2.butter, 0.45 * ramp(-0.05, -0.35, cloud))
        const side = 0.5 + 0.5 * cos(u * tau - f.phase)
        const blush = ramp(0.2, 1.0, 0.36 + 0.6 * side + 1.05 * cloud * vary + 0.34 * stipple + 0.24 * (noise(u, t, 61, 5) - 0.5)) * (1 - 0.55 * unripe)
        to(accent, blush * 0.9)
        to(deep, 0.62 * ramp(0.72, 1.25, blush + 0.8 * cloud + 0.4 * stipple))
        to(hex('c9ad4e'), 0.7 * ramp(0.9, 0.985, t))
        to(deep, 0.3 * suture(u) ** 2 * ramp(0.02, 0.2, t))
        // Down on the skin scatters light and greys the colour a little.
        to(hex2.rose, 0.13 + 0.08 * down)
        light(0.98 + 0.07 * down)
        o.h = 0.002 * down + 0.008 * cloud
        o.q += 0.06 * down
      },
      marks(pen) {
        dots(tl, pen, 260, [0.02, 0.05], { ink: hex('e9c27a'), a: 0.35 })
        dots(tl, pen, 18, [0.03, 0.08], { ink: brown, a: 0.4 })
      },
    }
  },
  orange(tl) {
    return citrus(tl, { pores: 4200, size: [0.034, 0.075], deep: 0.03, rise: 0.05, grain: 1, green: 0.2, unripe: '6f9a2e', old: 'c9701a', shade: 'd8660a' })
  },
  lemon(tl) {
    return citrus(tl, { pores: 2500, size: [0.034, 0.08], deep: 0.032, rise: 0.062, grain: 0.9, green: 0.3, unripe: '7fa032', old: 'd8a526', shade: 'e0ac12', rough: 0.05 })
  },
  lime(tl) {
    return citrus(tl, { pores: 2300, size: [0.024, 0.052], deep: 0.016, rise: 0.03, grain: 1.25, green: 0.2, unripe: '3f6b1f', old: 'c2b340', shade: '426f1c', pale: 0.5 })
  },
  banana(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, rng } = tl
    const ground = stage(blend(base, hex('86a82e'), 0.9), blend(base, hex('d59a22'), 0.55))
    const freckle = hex('6a4420')
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.6, y * 0.3, z * 0.6),
          fibre = noise(u, t, 83, 9) - 0.5
        set(ground)
        light(0.985 + 0.12 * cloud + 0.045 * fibre)
        to(hex2.lime, (0.55 - 0.45 * ripe) * (ramp(0.76, 0.93, t + 0.1 * cloud) + 0.7 * ramp(0.24, 0.15, t)))
        // The five edges dry out first.
        const ridge = abs(sin(2.5 * tau * u)),
          edge = ramp(0.16, 0.02, ridge)
        to(freckle, edge * (0.32 + 0.43 * ripe) * ramp(0.42, 0.72, noise(u, t, 40, 27) + 0.2 * cloud) * ramp(0.1, 0.2, t))
        if (old) to(freckle, 0.8 * ripe * ramp(0.07, 0.26, fbm(x * 0.8 + 3, y * 0.5, z * 0.8)))
        to(accent, 0.95 * ramp(0.15, 0.1, t + 0.05 * fibre))
        to(soot, 0.8 * ramp(0.1, 0.06, t))
        o.h = 0.006 * fibre + 0.02 * cloud
        o.q += 0.09 * cloud + 0.25 * ramp(0.14, 0.1, t)
      },
      marks(pen) {
        const n = round(300 - 270 * unripe + 600 * old)
        dots(tl, pen, n, [0.018, 0.085 + 0.085 * old], { ink: freckle, a: 0.75, long: 1.5, where: (u, t) => (t > 0.12 && t < 0.86 ? 0.4 + 0.6 * N(u * 9, t * 9, 3) : 0.1) })
        for (let i = 0; i < 9; i++) pen.line(rng(), 0.15 + 0.6 * rng(), 1.57 + 0.5 * (rng() - 0.5), 0.6 + 2 * rng(), 0.035, (k, e) => pen.ink(k, freckle, 0.75 * e))
        scuffs(tl, pen, 5, 0.9, 0.09, freckle)
      },
    }
  },
  pineapple(tl) {
    const { o, N, fbm, set, to, light, base, accent, stage, unripe, ripe, old, f } = tl
    const green = blend(hex('6d7433'), hex('4f6b33'), unripe),
      gold = stage(base, blend(base, hex('a8621f'), 0.5)),
      dry = hex('8f7a5c')
    const tone = Float32Array.from({ length: 160 }, tl.rng)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const e = eye(f, u, t),
          cloud = fbm(x * 0.3, y * 0.3, z * 0.3),
          fine = N(x * 6, y * 6, z * 6) - 0.5
        const own = tone[e.id] - 0.5,
          ray = Math.atan2(e.dy, e.dx)
        const d = hypot(e.dx, e.dy * 1.15)
        set(gold)
        to(green, ramp(0.35, 0.95, 0.24 + 0.42 * t + 0.45 * own + 0.9 * cloud + (0 + 0.5 * unripe) + 0.25 * e.dome))
        light(0.88 + 0.3 * own + 0.3 * fine + 0.12 * e.dome)
        // Dark seams, a puckered field and a dry bract that ends in a small thorn.
        const seam = ramp(0.3, 0, e.edge)
        to(hex2.umber, 0.82 * seam)
        const pucker = sin(ray * 14 + own * 20) * ramp(0.25, 0.7, d)
        light(1 + 0.07 * pucker)
        const bract = ramp(0.62, 0.36, d + 0.22 * (e.dy > 0 ? 0 : -e.dy) + 0.12 * fine)
        to(dry, 0.72 * bract)
        light(1 + bract * 0.24 * sin(e.dx * 26))
        const thorn = ramp(0.17, 0.05, hypot(e.dx, (e.dy + 0.1) * 0.55))
        to(soot, 0.75 * thorn)
        o.h = 0.2 * ramp(0, 0.75, e.edge) + 0.02 * pucker + 0.07 * bract * (0.5 - 0.6 * e.dy) + 0.1 * thorn + 0.03 * fine - 0.16
        o.q += 0.24 * bract + 0.2 * seam + 0.1 * fine
      },
    }
  },
  mango(tl) {
    const { o, N, fbm, set, to, light, base, accent, vary, stage, unripe, ripe, old, f, rng } = tl
    const ground = stage(blend(base, hex('6f9438'), 0.85), blend(base, hex('dd9420'), 0.7))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.28, y * 0.28, z * 0.28),
          fine = N(x * 9, y * 9, z * 9) - 0.5
        const side = 0.5 + 0.5 * cos(u * tau - 0.6)
        set(ground)
        to(hex('8c9c3c'), 0.8 * ramp(0.62, 0.2, side + 0.9 * cloud * vary + 0.35 * t) * (1 - 0.7 * ripe))
        to(accent, (0.92 - 0.57 * unripe) * ramp(0.62, 1.2, side * 0.85 + 0.45 * t + 1.1 * cloud * vary))
        to(dim(accent, 0.6), 0.45 * ramp(1.0, 1.5, side * 0.85 + 0.55 * t + 1.1 * cloud))
        light(0.98 + 0.1 * cloud + 0.03 * fine)
        o.h = 0.03 * cloud - (old ? old * 0.05 * abs(fbm(x * 1.2, y * 0.5, z * 1.2)) : 0)
        o.q += 0.1 * cloud + 0.05 * fine
      },
      marks(pen) {
        dots(tl, pen, 1500, [0.024, 0.06], { ink: hex('ecd487'), a: 0.6, h: 0.003, q: 0.08 })
        dots(tl, pen, 40 + 150 * min(1.6, old), [0.03, 0.12], { ink: soot, a: 0.55, q: 0.1 })
        // Sap that ran down from the stalk and dried.
        for (let i = 0; i < 3; i++) pen.line(rng(), 0.95, -1.57, 2 + 4 * rng(), 0.09, (k, e) => (pen.ink(k, hex2.umber, 0.32 * e), pen.gloss(k, -0.12 * e)))
        scuffs(tl, pen, 4, 1.6, 0.07, brown)
      },
    }
  },
  avocado(tl) {
    const { o, N, fbm, set, to, light, base, accent, vary, stage, unripe, ripe, old } = tl
    const ground = stage(blend(base, hex('4f7030'), 0.85), blend(base, hex('211a1a'), 0.8))
    return {
      skin() {
        const { x, y, z, t } = o
        const cloud = fbm(x * 0.5, y * 0.5, z * 0.5),
          b1 = N(x * 4.4, y * 4.4, z * 4.4),
          b2 = N(x * 8.5 + 3, y * 8.5, z * 8.5),
          b3 = N(x * 18, y * 18, z * 18)
        // Pebbled leather: rounded knobs with narrow creases between them.
        const knob = 1 - abs(2 * b1 - 1) ** 1.3 * 0.7 - abs(2 * b2 - 1) * 0.5
        set(ground)
        to(hex('4d5a2a'), 0.75 * ramp(-0.02, 0.3, cloud * vary) * (1 - 0.8 * ripe))
        to(hex('3a2230'), 0.55 * ramp(0.02, -0.3, cloud))
        light(0.78 + 0.5 * knob + 0.12 * (b3 - 0.5))
        to(accent, 0.45 * ramp(0.72, 1, knob) * ramp(0.4, 0.7, b3))
        to(brown, 0.6 * ramp(0.95, 0.99, t))
        o.h = 0.055 * knob + 0.01 * b3 - 0.03
        o.q += 0.16 * (0.5 - knob) + 0.1 * cloud
      },
      marks(pen) {
        dots(tl, pen, 700, [0.025, 0.06], { ink: hex('8a7a48'), a: 0.5, h: 0.006, q: 0.12 })
        scuffs(tl, pen, 6, 0.8, 0.08, hex('7a6040'))
      },
    }
  },
  coconut(tl) {
    const { o, N, fbm, set, to, light, accent, vary, stage, base, f } = tl
    // The husk leaves a fresh nut pale. It darkens as it dries.
    const ground = stage(hex('a9804f'), dim(base, 0.72)),
      straw = blend(accent, hex('d2ab74'), 0.5)
    return {
      skin() {
        const { x, y, z } = o
        const cloud = fbm(x * 0.35, y * 0.35, z * 0.35)
        // Coir is read in space, so its strands keep one thickness from end to end. Three
        // mats lie over each other, each combed a little off the axis.
        const w = 1.4 * (N(x * 0.5, y * 0.5, z * 0.5) - 0.5),
          v = 1.6 * (N(x * 0.8 + 9, y * 0.8, z * 0.8) - 0.5)
        const mat = (k, long, a) => {
          const d = N((x + a * y) * k + w, y * long + v, (z - a * y) * k + w)
          return 1 - abs(2 * d - 1)
        }
        const under = mat(8, 0.5, 0.22) ** 2.2,
          mid = mat(13, 0.62, -0.3) ** 2.6,
          top = mat(20, 0.9, 0.06) ** 2.8,
          fuzz = N(x * 19, y * 12, z * 19) - 0.5
        const strand = 0.36 * under + 0.42 * mid + 0.5 * top
        set(ground)
        light(0.62 + 0.72 * strand + 0.34 * fuzz + 0.35 * cloud * vary)
        to(straw, 0.62 * ramp(0.42, 0.98, strand + 0.2 * fuzz + 0.25 * cloud))
        to(soot, 0.36 * ramp(0.3, 0.06, strand + 0.15 * fuzz))
        // Bare shell where the fibre has come off.
        const bald = ramp(0.16, 0.34, fbm(x * 0.4 + 5, y * 0.4, z * 0.4))
        to(hex('5a3c26'), 0.45 * bald)
        o.h = (0.11 * strand + 0.03 * fuzz - 0.05) * (1 - 0.55 * bald)
        o.q += 0.04 * fuzz - 0.1 * bald
      },
      marks({ stamp, ink, lift, gloss }) {
        // Three germination pores, one of them softer and larger.
        for (let i = 0; i < 3; i++)
          stamp((f.phase / tau + i / 3) % 1, 0.93, 1.05 - 0.12 * i, (k, e, dx, dy, y) => {
            const d = e + 0.1 * sin(4 * Math.atan2(dy, dx) + i)
            ink(k, hex('3a281c'), ramp(0.82, 0.6, d))
            ink(k, hex('8a6a4a'), 0.65 * ramp(0.4, 0.2, d))
            lift(k, y, -0.28 * ramp(0.8, 0.35, d) + 0.05 * exp(-(((d - 0.82) / 0.1) ** 2)))
            gloss(k, -0.2 * ramp(0.6, 0.4, d))
          })
      },
    }
  },
  pomegranate(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('a3a04a'), 0.8), base)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.4, y * 0.4, z * 0.4),
          fine = N(x * 8, y * 8, z * 8) - 0.5
        set(ground)
        to(hex('e6b85e'), 0.55 * ramp(0, -0.3, cloud))
        const red = 0.62 + 0.3 * cos(u * tau - f.phase) + 1.3 * cloud * vary + 0.3 * (noise(u, t, 57, 5) - 0.5)
        to(accent, (0.93 - 0.53 * unripe) * ramp(0.12, 0.72, red))
        to(dim(accent, 0.6), 0.6 * ramp(0.75, 1.3, red))
        light(0.98 + 0.08 * fine + 0.12 * cloud)
        const edge = ramp(0.35, 0.08, rib(f, u)) * ramp(0.2, 0.4, t)
        to(hex('8f4a2c'), 0.3 * edge)
        o.h = 0.035 * cloud + 0.01 * fine
        o.q += 0.14 * cloud + 0.06 * fine
      },
      marks(pen) {
        dots(tl, pen, 900, [0.025, 0.075], { ink: hex('d9a15c'), a: 0.5, h: 0.004, q: 0.12 })
        dots(tl, pen, 70 + 80 * min(1.6, old), [0.05, 0.2], { ink: brown, a: 0.62, h: 0.006, q: 0.2 })
        scuffs(tl, pen, 9, 1.6, 0.11, hex('8a6238'))
      },
    }
  },
  strawberry(tl) {
    const { o, fbm, N, set, to, light, base, accent, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('d5dda0'), 0.88), dim(base, 0.72))
    return {
      skin() {
        const { x, y, z, t } = o
        const cloud = fbm(x * 1.4, y * 1.4, z * 1.4)
        set(ground)
        light(0.96 + 0.25 * cloud)
        to(hex('f0b48a'), 0.62 * ramp(0.85, 0.99, t + 0.1 * cloud))
        to(dim(base, 0.62), 0.35 * ramp(0.05, 0.3, cloud))
        o.h = 0.012 * cloud + 0.002 * N(x * 30, y * 30, z * 30)
        o.q += 0.08 * cloud
      },
      marks({ spread, stamp, ink, lift, gloss }) {
        // Each seed sits in a pit of its own with a bright rim.
        const count = 270,
          seed = hex('c08f3c')
        for (let i = 0; i < count; i++) {
          const [u, t] = spread(i, count, 0.35)
          if (t > 0.965) continue
          const size = 0.17 * (0.75 + 0.35 * sin(PI * t)),
            ripe = tl.rng()
          stamp(u, t, size, (k, e, dx, dy, y) => {
            lift(k, y, -0.05 * ramp(1, 0.15, e))
            ink(k, dim(ground, 0.6), 0.5 * ramp(0.85, 0.45, e))
            const d = hypot(dx / 0.21, (dy - 0.012) / 0.36) / size
            const on = ramp(1, 0.8, d)
            ink(k, blend(accent, seed, ripe), on)
            ink(k, brown, 0.4 * on * ramp(0.5, 1, d))
            lift(k, y, 0.05 * sqrt(max(0, 1 - d * d)))
            gloss(k, 0.18 * on)
          })
        }
      },
    }
  },
  watermelon(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f, rng } = tl
    const stripes = 10,
      width = Array.from({ length: stripes }, () => 0.2 + 0.07 * rng()),
      sway = Array.from({ length: stripes }, () => rng() * 9)
    const pale = stage(blend(base, hex('a9c47a'), 0.4), base)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.12, y * 0.12, z * 0.12),
          fine = N(x * 2.6, y * 2.6, z * 2.6) - 0.5,
          net = N(x * 1.1, y * 1.1, z * 1.1)
        set(pale)
        light(0.97 + 0.2 * cloud + 0.1 * fine)
        // Pale veins between the stripes branch from their feathered edges.
        const vein = 1 - abs(2 * N(x * 0.75 + fine, y * 0.55 + fine, z * 0.75) - 1)
        to(hex('57793a'), 0.34 * ramp(0.6, 0.98, vein) * ramp(0.3, 0.7, net) + 0.22 * ramp(0.55, 0.8, net))
        const s = u * stripes + 0.55 * (N(x * 0.16 + 3, y * 0.16, z * 0.16) - 0.5),
          i = ((round(s) % stripes) + stripes) % stripes
        const d = abs(s - round(s))
        const jag = 0.2 * (N(x * 0.62, y * 0.42 + sway[i], z * 0.62) - 0.5) + 0.13 * (N(x * 1.7, y * 0.85, z * 1.7) - 0.5) + 0.07 * (N(x * 4.2, y * 2, z * 4.2) - 0.5)
        const ends = ramp(0.01, 0.12, t) * ramp(0.995, 0.93, t)
        const body = width[i] * (0.62 + 0.38 * ends) + jag * vary
        const dark = ramp(0.05, -0.035, d - body)
        to(accent, 0.94 * dark)
        // Light flecks inside the dark stripes.
        to(hex('3f6a33'), 0.55 * dark * ramp(0.62, 0.85, N(x * 1.3 + 8, y * 0.7, z * 1.3)))
        light(1 - 0.08 * dark * fine)
        // It ripened on this side and never saw the sun.
        const lain = ramp(0.6, 0.95, 0.5 - 0.5 * cos(u * tau) + 0.35 * cloud) * ramp(0.12, 0.35, t) * ramp(0.95, 0.72, t)
        to(hex('e3c878'), 0.9 * lain * (1 - 0.35 * dark))
        to(hex2.umber, 0.55 * ramp(0.022, 0.012, t) + 0.4 * ramp(0.985, 0.995, t))
        o.h = 0.02 * cloud + 0.004 * fine
        o.q += 0.12 * cloud + 0.14 * lain + 0.04 * fine
      },
      marks(pen) {
        dots(tl, pen, 1400, [0.05, 0.12], { ink: hex('c3cf8c'), a: 0.2 })
        scuffs(tl, pen, 12, 5, 0.12, hex('b39c62'))
        dots(tl, pen, 30, [0.12, 0.4], { ink: hex('a48a56'), a: 0.45, h: 0.01, q: 0.2 })
      },
    }
  },
  pumpkin(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('6f8436'), 0.8), blend(base, hex('b9641e'), 0.6))
    const deep = blend(ground, hex('a8420c'), 0.7),
      pale = blend(ground, hex('f0b45a'), 0.75)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const back = rib(f, u),
          cloud = fbm(x * 0.11, y * 0.11, z * 0.11),
          fine = N(x * 2.4, y * 2.4, z * 2.4) - 0.5
        // A shallower crease runs down the middle of every rib.
        const mid = exp(-(((((u * f.ribs) % 1) - 0.5 + 0.05 * (N(3, y * 0.2, u * 20) - 0.5)) / 0.07) ** 2))
        const streak = 0.6 * noise(u + 0.01 * cloud, t, 97, 4) + 0.4 * noise(u, t, 211, 9) - 0.5
        set(ground)
        to(pale, 0.65 * ramp(0.02, 0.4, streak + 0.7 * cloud * vary))
        to(deep, 0.7 * ramp(0.75, 0.15, back) + 0.3 * mid + 0.5 * ramp(0.02, -0.34, streak + 0.5 * cloud))
        light(0.99 + 0.07 * fine + 0.12 * cloud)
        to(hex('8a8a3a'), 0.6 * ramp(0.89, 0.985, t + 0.06 * streak))
        to(hex('e8c074'), 0.55 * ramp(0.2, 0.05, t + 0.15 * cloud))
        to(hex2.umber, 0.6 * ramp(0.02, 0.008, t))
        o.h = 0.11 * streak + 0.02 * fine - 0.2 * mid * ramp(0.03, 0.2, t) * ramp(1, 0.86, t) + 0.05 * cloud
        o.q += 0.13 * cloud + 0.08 * fine + 0.1 * (1 - back)
      },
      marks(pen) {
        dots(tl, pen, 2600, [0.05, 0.13], { ink: hex('f3cf93'), a: 0.62, h: 0.008, long: 2.1, q: 0.1 })
        dots(tl, pen, 34, [0.18, 0.55], { ink: hex('c79a62'), a: 0.6, h: 0.03, q: 0.25 })
        scuffs(tl, pen, 16, 5.5, 0.13, hex('d3a873'), 0.035)
      },
    }
  },
  butternut(tl) {
    const { o, N, fbm, noise, set, to, light, base, vary, stage, unripe, ripe, old } = tl
    const ground = stage(blend(base, hex('a9b572'), 0.75), blend(base, hex('b9803f'), 0.55))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.2, y * 0.14, z * 0.2),
          fine = N(x * 4, y * 4, z * 4) - 0.5,
          streak = 0.5 * noise(u, t, 53, 4) + 0.5 * noise(u, t, 131, 9) - 0.5
        set(ground)
        to(hex('efcf98'), 0.55 * ramp(0, 0.36, streak + 0.9 * cloud * vary))
        to(hex('bf7f3e'), 0.4 * ramp(0, -0.36, streak + 0.8 * cloud))
        light(0.985 + 0.07 * fine)
        to(hex('8a9150'), 0.4 * ramp(0.93, 0.985, t + 0.1 * streak))
        to(brown, 0.6 * ramp(0.035, 0.015, t))
        o.h = 0.022 * streak + 0.008 * fine + 0.04 * cloud
        o.q += 0.12 * cloud + 0.06 * fine
      },
      marks(pen) {
        dots(tl, pen, 1100, [0.03, 0.07], { ink: hex('f4dfb4'), a: 0.5, long: 1.6, h: 0.003 })
        dots(tl, pen, 46, [0.06, 0.2], { ink: hex('9a6c3a'), a: 0.55, h: 0.006, q: 0.15 })
        scuffs(tl, pen, 14, 2.6, 0.07, hex('a87a48'), 0.01)
      },
    }
  },
  tomato(tl) {
    const { o, N, fbm, noise, set, to, light, base, vary, stage, unripe, ripe, old } = tl
    const ground = stage(blend(base, hex('7f9e3a'), 0.93), dim(base, 0.84))
    const warm = blend(hex('e2571a'), hex('4f7a2a'), unripe)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.4, y * 0.4, z * 0.4)
        set(ground)
        to(warm, 0.45 * ramp(0.02, 0.35, cloud * vary) + 0.75 * ramp(0.8, 0.97, t + 0.12 * cloud))
        to(hex('c9a03a'), 0.35 * ramp(0.945, 0.99, t + 0.05 * (noise(u, 0.4, 41, 3) - 0.5)))
        light(0.98 + 0.12 * cloud)
        to(brown, 0.6 * ramp(0.012, 0.004, t))
        o.h = 0.012 * cloud - (old ? old * 0.06 * abs(fbm(x * 1.1, y * 0.8, z * 1.1)) : 0)
        o.q += 0.06 * cloud
      },
      marks(pen) {
        dots(tl, pen, 1600, [0.012, 0.028], { ink: hex('f0a052'), a: 0.4 })
        dots(tl, pen, 12, [0.03, 0.07], { ink: hex('c9a25c'), a: 0.6, q: 0.2 })
        scuffs(tl, pen, 2, 0.6, 0.035, hex('b98a4a'))
      },
    }
  },
  aubergine(tl) {
    const { o, N, fbm, noise, set, to, light, base, vary, stage, unripe, ripe, old } = tl
    const ground = stage(blend(base, hex('6a3a6a'), 0.6), blend(base, hex('3f2718'), 0.45))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.3, y * 0.2, z * 0.3),
          streak = noise(u, t, 89, 4) - 0.5
        set(ground)
        to(hex('4a1c3c'), 0.55 * ramp(0, 0.4, cloud * vary + 0.4 * streak))
        light(0.95 + 0.3 * cloud + 0.14 * streak)
        // Skin the calyx has covered stays pale.
        to(hex('b59a9a'), 0.7 * ramp(0.79, 0.86, t + 0.05 * streak))
        to(brown, 0.75 * ramp(0.022, 0.008, t))
        o.h = 0.02 * cloud + 0.006 * streak - (old ? old * 0.07 * abs(fbm(x * 1.2, y * 0.35, z * 1.2)) : 0)
        o.q += 0.07 * cloud + 0.2 * ramp(0.02, 0.01, t)
      },
      marks(pen) {
        dots(tl, pen, 500, [0.014, 0.03], { ink: hex('7a5a72'), a: 0.35 })
        scuffs(tl, pen, 5, 1.4, 0.035, hex('7a5a4e'))
      },
    }
  },
  pepper(tl) {
    const { o, N, fbm, set, to, light, base, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('3f7a24'), 0.97), dim(base, 0.8))
    const warm = blend(hex('e0561a'), hex('6f9c3a'), unripe)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.4, y * 0.4, z * 0.4),
          back = rib(f, u)
        set(ground)
        to(dim(ground, 0.72), 0.5 * ramp(0.02, -0.35, cloud * vary) + 0.3 * ramp(0.5, 0.1, back))
        to(warm, 0.4 * ramp(0.1, 0.4, cloud) + 0.3 * ramp(0.84, 0.96, t))
        light(0.99 + 0.08 * cloud)
        to(hex('8a7a3a'), 0.6 * ramp(0.02, 0.005, t))
        o.h = 0.05 * cloud + 0.018 * (N(x * 1.6, y * 1.1, z * 1.6) - 0.5) - (old ? old * 0.08 * abs(fbm(x * 1.3, y * 0.4, z * 1.3)) : 0)
        o.q += 0.06 * cloud
      },
      marks(pen) {
        dots(tl, pen, 900, [0.012, 0.026], { ink: hex('f08a5a'), a: 0.25 })
        scuffs(tl, pen, 4, 1, 0.05, hex('a9763e'))
      },
    }
  },
  cucumber(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, rng } = tl
    const ground = stage(blend(base, hex('3f7a2c'), 0.6), blend(base, hex('b3a238'), 0.65))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.35, y * 0.2, z * 0.35),
          fine = N(x * 7, y * 7, z * 7) - 0.5
        // Pale lines start at the flower end and fade towards the stalk.
        const strip = ramp(0.5, 0.78, noise(u, t, 21, 2) + 0.5 * ramp(0.45, 0, t) - 0.22 + 0.2 * (noise(u, t, 70, 30) - 0.5))
        set(ground)
        light(0.95 + 0.4 * cloud * vary + 0.12 * fine)
        to(accent, 0.62 * strip * ramp(0.72, 0.1, t) + 0.35 * ramp(0.07, 0.01, t))
        to(hex('4f7a33'), 0.4 * ramp(0.05, 0.3, cloud))
        // The side on the ground stays light.
        to(hex('a8b865'), 0.5 * ramp(0.75, 1, 0.5 - 0.5 * cos(u * tau) + 0.3 * cloud))
        to(brown, 0.6 * ramp(0.012, 0.004, t))
        o.h = 0.03 * (noise(u, t, 17, 5) - 0.5) + 0.012 * cloud + 0.004 * fine
        o.q += 0.1 * cloud + 0.06 * fine
      },
      marks(pen) {
        dots(tl, pen, 2600, [0.018, 0.04], { ink: hex('8fa85a'), a: 0.35 })
        // Blunt warts, each with the pale scar of a spine.
        for (let i = 0; i < 100; i++) {
          const [u, t] = pen.spread(i, 100, 0.9),
            size = 0.13 + 0.12 * rng()
          pen.stamp(u, t, size, (k, e, dx, dy, y) => {
            pen.lift(k, y, 0.075 * (1 - e * e) ** 2)
            pen.ink(k, dim(ground, 0.8), 0.35 * ramp(1, 0.6, e))
            pen.ink(k, hex('d9d9ae'), 0.85 * ramp(0.3, 0.14, e))
          })
        }
        scuffs(tl, pen, 4, 1.4, 0.05, hex('b5a874'))
      },
    }
  },
  courgette(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(blend(base, hex('4f8436'), 0.6), blend(base, hex('6a6a2c'), 0.5))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.35, y * 0.22, z * 0.35),
          fine = N(x * 8, y * 8, z * 8) - 0.5
        const line = ramp(0.55, 0.9, 0.5 + 0.5 * cos(10 * tau * u) + 0.6 * (noise(u, t, 60, 14) - 0.5))
        set(ground)
        light(0.94 + 0.4 * cloud * vary + 0.1 * fine)
        to(accent, 0.24 * line)
        to(hex('a9b56c'), 0.55 * ramp(0.95, 0.985, t) + 0.5 * ramp(0.05, 0.012, t))
        to(hex('8ea45a'), 0.35 * ramp(0.8, 1, 0.5 - 0.5 * cos(u * tau) + 0.3 * cloud))
        o.h = 0.012 * (line - 0.5) + 0.012 * cloud
        o.q += 0.1 * cloud
      },
      marks(pen) {
        dots(tl, pen, 3600, [0.022, 0.062], { ink: accent, a: 0.72, long: 1.25, where: (u) => 0.45 + 0.4 * cos(10 * tau * u) })
        scuffs(tl, pen, 9, 1.8, 0.05, hex('b8a86c'))
        dots(tl, pen, 14, [0.05, 0.12], { ink: hex('a08a58'), a: 0.5, q: 0.2 })
      },
    }
  },
  maize(tl) {
    const { o, N, fbm, set, to, light, stage, old, f } = tl
    const { own } = kernels(f)
    const ground = stage(hex('f0e6a8'), hex('c9821a'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const { n, x: px, y: py } = kernel(f, u, t)
        const tone = own[n + 3],
          soft = own[n + 2],
          sunk = own[n + 1] < 0.3 ? 0.5 + 0.5 * tone : 0
        // Neighbours press most kernels into rounded blocks. Some stay nearly square.
        const power = 2.05 + 1.7 * soft ** 2.5,
          reach = (abs(px * 1.02) ** power + abs(py * 1.05) ** (power * 1.08)) ** (1 / power)
        const dome = sqrt(max(0, 1 - reach ** 2.4)),
          small = ramp(0.0, 0.09, t),
          cloud = fbm(x * 0.5, y * 0.4, z * 0.5),
          fine = N(x * 11, y * 11, z * 11) - 0.5
        set(ground)
        light(0.86 + 0.26 * tone + 0.16 * cloud + 0.05 * fine - 0.27 * sunk)
        to(hex('fbe79a'), 0.5 * ramp(0.62, 1, dome) * (0.25 + tone))
        // Skin thins towards the cob and darkens at the sides.
        to(hex('cf8a18'), 0.7 * ramp(0.72, 0.25, dome) * (0.75 + 0.5 * sunk))
        to(hex('6f4a14'), 0.86 * ramp(0.34, 0.02, dome))
        // A pale crescent marks the germ of some of them.
        to(hex('fff0bd'), 0.3 * (soft > 0.45 ? 1 : 0) * exp(-(((hypot(px, py + 0.5) - 0.5) / 0.14) ** 2)) * ramp(0.5, 0.8, dome))
        to(hex('e6d59a'), 0.75 * (1 - small))
        const dent = ramp(0.38, 0, hypot(px, py))
        o.h = (0.2 * dome * (0.4 + 0.6 * small) * (0.8 + 0.4 * tone) - 0.02 * dent * soft - 0.1) * (1 - 0.35 * sunk) - 0.05 * sunk - 0.07 * old * dent
        o.q += 0.4 * ramp(0.55, 0.1, dome) + 0.1 * (tone - 0.5) + 0.05 * fine
      },
    }
  },
  potato(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, rng } = tl
    const ground = stage(blend(base, hex('dbbd7c'), 0.7), blend(base, hex('8a8a4a'), 0.35))
    const soil = hex('5a4431')
    return {
      skin() {
        const { x, y, z } = o
        const cloud = fbm(x * 0.45, y * 0.45, z * 0.45),
          fine = N(x * 9, y * 9, z * 9) - 0.5
        // Flaking, netted cork.
        const net = N(x * 4 + 2 * fine, y * 2.6, z * 4 + 2 * fine),
          net2 = N(x * 11 + 3, y * 8, z * 11)
        set(ground)
        light(0.96 + 0.26 * cloud + 0.16 * fine)
        to(accent, 0.26 * ramp(0.55, 0.9, net) + 0.24 * ramp(0.6, 0.9, net2) + 0.3 * ramp(0.08, 0.32, cloud * vary))
        const dirt = ramp(0.1, 0.34, fbm(x * 0.7 + 4, y * 0.7, z * 0.7 + 2) + 0.24 * fine) * (0.75 - 0.45 * unripe)
        to(soil, 0.62 * dirt)
        o.h = 0.014 * cloud - 0.008 * ramp(0.5, 0.9, net) + 0.008 * fine + 0.02 * dirt * (0.6 + fine) - (old ? old * 0.08 * abs(fbm(x * 1.6, y * 1.1, z * 1.6)) : 0)
        o.q += 0.1 * dirt + 0.06 * fine
      },
      marks(pen) {
        dots(tl, pen, 420, [0.02, 0.06], { ink: accent, a: 0.6, h: 0.005 })
        // Eyes crowd at one end. Each is a sprout bud under a curved brow.
        for (let i = 0; i < 13; i++) {
          const u = (i * 0.618 + 0.1 * rng()) % 1,
            t = 0.06 + 0.86 * (i / 13) ** 0.8,
            size = 0.5 + 0.22 * rng()
          pen.stamp(u, t, size, (k, e, dx, dy, y) => {
            const x = dx / size,
              q = dy / size
            const brow = exp(-(((q - 0.22 + 0.55 * x * x) / 0.11) ** 2)) * ramp(0.95, 0.45, abs(x))
            const pit = exp(-((x / 0.42) ** 2) - ((q + 0.04) / 0.2) ** 2)
            pen.lift(k, y, 0.035 * brow - 0.13 * pit + 0.075 * exp(-((x / 0.11) ** 2) - ((q + 0.05) / 0.09) ** 2))
            pen.ink(k, soil, 0.5 * pit + 0.35 * brow * ramp(0.05, 0.35, q + 0.1))
          })
        }
        scuffs(tl, pen, 8, 1.6, 0.07, hex('7a5836'), -0.012)
      },
    }
  },
  carrot(tl) {
    const { o, N, fbm, noise, set, to, light, accent, vary, stage, old, rng, f } = tl
    const ground = stage(hex('eda04a'), hex('a95f2c'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.7, y * 0.35, z * 0.7),
          fine = N(x * 9, y * 9, z * 9) - 0.5
        // Growth rings close round the root, broken and never quite level.
        const wave = y * 1.9 + 1.5 * (N(x * 0.9, y * 0.8, z * 0.9) - 0.5),
          ring = N(3.1 + x * 0.6, wave * 1.3, 7.7 + z * 0.6) - 0.5,
          crack = 1 - abs(2 * N(9 + x * 0.8, wave * 2.3, 1.7 + z * 0.8) - 1),
          thin = N(x * 0.7, y * 9, z * 0.7) - 0.5,
          skin = N(x * 5, y * 2.4, z * 5) - 0.5
        const slit = ramp(0.86, 0.99, crack) * ramp(0.42, 0.6, N(x * 0.8 + 4, y * 1.7, z * 0.8))
        set(ground)
        light(0.97 + 0.26 * cloud * vary + 0.08 * fine + 0.08 * skin)
        to(hex('b8571c'), 0.42 * ramp(0, -0.35, ring + 0.5 * thin))
        to(hex('f0a765'), 0.42 * ramp(0.05, 0.4, ring + 0.6 * cloud))
        to(hex('8a451a'), 0.55 * slit)
        // Pale film where the skin was rubbed when it was washed.
        to(hex('f3c79a'), 0.36 * ramp(0.12, 0.34, fbm(x * 1.1 + 3, y * 0.8, z * 1.1) + 0.2 * fine))
        // The thin end never coloured up, and green light reached the shoulder.
        const tip = 1 - min(1, y / (0.2 * f.top))
        to(hex('ecd3a4'), 0.85 * ramp(0.12, 0.85, tip + 0.3 * cloud))
        to(hex('8d8a3e'), 0.62 * ramp(0.9, 0.975, t + 0.09 * cloud + 0.05 * thin))
        // A dark corky rim holds the stub of the leaves.
        const rim = o.a / f.wide
        if (t > 0.9) {
          to(hex('3f3022'), 0.88 * ramp(0.44, 0.33, rim + 0.05 * fine + 0.04 * sin(u * 40)))
          to(accent, 0.7 * ramp(0.2, 0.1, rim))
        }
        o.h = 0.035 * ring + 0.022 * thin + 0.006 * fine + 0.012 * skin - 0.05 * slit - (old ? 0.07 * old * abs(noise(u, t, 23, 3) - 0.5) : 0)
        o.q += 0.1 * cloud + 0.06 * fine + 0.12 * slit + (t > 0.9 ? 0.25 * ramp(0.44, 0.33, rim) : 0)
      },
      marks(pen) {
        // Level grooves where side roots came out: a dark cleft under a swollen lip.
        for (let i = 0; i < 135; i++) {
          const [u, t] = pen.spread(i, 135),
            size = (0.24 + 0.6 * rng() ** 1.6) * (0.45 + 0.55 * t),
            deep = 0.5 + 0.7 * rng(),
            thick = 0.034 + 0.024 * rng(),
            sag = 0.09 * (rng() - 0.5)
          if (t > 0.94) continue
          pen.stamp(u, t, size, (k, e, dx, dy, y) => {
            const x = dx / size,
              d = dy - sag * x * x - 0.03 * size * sin(5 * x + i),
              ends = ramp(1, 0.35, abs(x))
            const a = exp(-((d / thick) ** 2)) * ends * deep,
              lip = exp(-(((d - 2.6 * thick) / (1.7 * thick)) ** 2)) * ends * deep
            pen.ink(k, hex('6e3413'), 0.72 * a)
            pen.ink(k, hex('f4b47a'), 0.24 * lip)
            pen.lift(k, y, -0.085 * a + 0.034 * lip)
            pen.gloss(k, 0.18 * a)
          })
        }
        dots(tl, pen, 80, [0.03, 0.1], { ink: hex('6b4a2e'), a: 0.42, q: 0.1 })
        scuffs(tl, pen, 7, 2.4, 0.06, hex('f0bd8c'))
      },
    }
  },
  beetroot(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old } = tl
    const soil = hex('6a5140')
    const ground = stage(blend(base, accent, 0.5), base)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.5, y * 0.5, z * 0.5),
          fine = N(x * 8, y * 8, z * 8) - 0.5,
          ring = N(x * 0.35, y * 3.4 + 0.8 * cloud, z * 0.35) - 0.5
        set(ground)
        to(accent, 0.55 * ramp(0.02, 0.36, cloud * vary + 0.4 * ring))
        light(0.94 + 0.35 * cloud + 0.18 * fine)
        const net = N(x * 5 + fine, y * 6, z * 5 + fine)
        const crust = max(ramp(0.06, 0.32, fbm(x * 0.6 + 5, y * 0.8, z * 0.6)), ramp(0.8, 0.97, t + 0.18 * cloud), 0.7 * ramp(0.3, 0.12, t))
        to(soil, (0.32 + 0.34 * ramp(0.6, 0.95, net)) * crust)
        o.h = 0.03 * ring + 0.013 * fine * (0.5 + crust) + 0.02 * cloud - 0.008 * ramp(0.85, 1, net) * crust
        o.q += 0.14 * crust + 0.06 * fine - 0.05
      },
      marks(pen) {
        dots(tl, pen, 260, [0.025, 0.08], { ink: hex('8a6a55'), a: 0.5, h: 0.006, q: 0.1 })
        scuffs(tl, pen, 9, 1.6, 0.08, hex('7d5c48'), 0.012)
      },
    }
  },
  onion(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, rng } = tl
    const ground = stage(blend(base, hex('d9c48a'), 0.6), base)
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.4, y * 0.4, z * 0.4),
          line = noise(u, t, 63, 1) - 0.5,
          fine = noise(u + 0.003 * cloud, t, 197, 2) - 0.5
        // Dry outer scales tear away and show a fresher one beneath.
        const tear = ramp(0.0, 0.035, fbm(x * 0.33 + 11, y * 0.22, z * 0.33) - 0.1 + 0.05 * line)
        set(ground)
        to(hex('e0a552'), 0.55 * ramp(-0.02, -0.4, cloud * vary + 0.4 * line))
        light(0.97 + 0.22 * line + 0.2 * fine + 0.12 * cloud)
        to(accent, 0.45 * ramp(0.1, 0.42, line + 0.7 * fine) + 0.3 * ramp(0.05, 0.35, cloud))
        to(blend(ground, hex('cf8a40'), 0.5), 0.5 * tear)
        light(1 + 0.05 * tear)
        to(hex('c9a464'), 0.75 * ramp(0.78, 0.9, t + 0.06 * line))
        to(hex('9a7a4a'), 0.7 * ramp(0.075, 0.03, t))
        o.h = 0.014 * line + 0.008 * fine - 0.02 * tear + 0.05 * line * ramp(0.72, 0.88, t)
        o.q += 0.12 * cloud - 0.06 * tear + 0.3 * ramp(0.76, 0.88, t) + 0.25 * ramp(0.08, 0.03, t)
      },
      marks(pen) {
        for (let i = 0; i < 11; i++) pen.line(rng(), 0.2 + 0.5 * rng(), 1.57, 1 + 2.4 * rng(), 0.022, (k, e, dx, dy, y) => (pen.ink(k, hex2.umber, 0.6 * e), pen.lift(k, y, -0.012 * e)))
        dots(tl, pen, 40 + 120 * min(1.6, old), [0.03, 0.13], { ink: soot, a: 0.35, q: 0.1 })
      },
    }
  },
  garlic(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe, ripe, old, f } = tl
    const ground = stage(base, blend(base, hex('cdb98a'), 0.6))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.6, y * 0.6, z * 0.6),
          line = noise(u, t, 58, 1) - 0.5,
          fine = noise(u + 0.004 * cloud, t, 181, 3) - 0.5
        const wrinkle = noise(u + 0.02 * cloud, t, 107, 11) - 0.5
        set(ground)
        light(0.985 + 0.09 * line + 0.1 * fine + 0.07 * cloud)
        // Violet veins fade out over the paper.
        to(accent, (0.6 * ramp(0.08, 0.4, line + 0.35 * fine + 0.55 * cloud * vary) + 0.12) * ramp(0.98, 0.5, t) * (0.8 + 0.4 * unripe))
        to(hex('b59a72'), 0.4 * ramp(0.45, 0.05, rib(f, u)) * ramp(0.12, 0.3, t) * ramp(0.85, 0.6, t))
        to(hex('b89c6c'), 0.75 * ramp(0.14, 0.045, t + 0.05 * line) + 0.55 * ramp(0.8, 1, t + 0.1 * line))
        const flake = ramp(0.0, 0.2, fbm(x * 0.7 + 3, y * 0.5, z * 0.7) - 0.09)
        light(1 - 0.03 * flake)
        o.h = 0.01 * line + 0.012 * wrinkle + 0.006 * fine + 0.04 * line * ramp(0.65, 0.85, t)
        o.q += 0.1 * cloud + 0.12 * flake
      },
      marks(pen) {
        dots(tl, pen, 24 + 60 * min(1.6, old), [0.03, 0.12], { ink: hex('8a6c4a'), a: 0.4 })
        scuffs(tl, pen, 6, 1.4, 0.05, hex('a88a62'))
      },
    }
  },
  kiwi(tl) {
    const { o, N, fbm, set, to, light, accent, vary, stage } = tl
    const ground = stage(hex('8d8a4a'), hex('4f3820'))
    return {
      skin() {
        const { x, y, z, t } = o
        const cloud = fbm(x * 0.6, y * 0.6, z * 0.6),
          fuzz = 0.55 * (1 - abs(2 * N(x * 24, y * 9, z * 24) - 1)) + 0.45 * N(x * 15 + 4, y * 5, z * 15),
          fine = N(x * 21, y * 21, z * 21) - 0.5
        set(ground)
        light(0.8 + 0.34 * cloud * vary + 0.3 * fuzz + 0.16 * fine)
        to(accent, 0.3 * ramp(0.6, 0.95, fuzz))
        to(hex('6f7a3c'), 0.3 * ramp(0.05, 0.35, cloud))
        to(brown, 0.6 * (ramp(0.95, 0.99, t) + ramp(0.05, 0.02, t)))
        o.h = 0.018 * fuzz + 0.01 * fine + 0.02 * cloud
        o.q += 0.05 * fine
      },
      marks(pen) {
        dots(tl, pen, 260, [0.02, 0.05], { ink: hex('4a3319'), a: 0.5, h: 0.004 })
      },
    }
  },
  dragon(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage } = tl
    const ground = stage(hex('7f9f3c'), hex('8d2a48'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.4, y * 0.4, z * 0.4),
          fine = N(x * 8, y * 8, z * 8) - 0.5,
          line = noise(u, t, 47, 5) - 0.5
        set(ground)
        to(hex('ea5a92'), 0.55 * ramp(-0.02, 0.35, cloud * vary + 0.4 * line))
        to(dim(base, 0.7), 0.4 * ramp(0, -0.35, cloud))
        to(accent, 0.55 * ramp(0.88, 0.99, t))
        light(0.97 + 0.08 * fine + 0.1 * line)
        o.h = 0.03 * cloud + 0.02 * line + 0.005 * fine
        o.q += 0.1 * cloud + 0.05 * fine
      },
      marks(pen) {
        dots(tl, pen, 420, [0.02, 0.06], { ink: hex('f3a3bf'), a: 0.35 })
        scuffs(tl, pen, 6, 1.4, 0.06, hex('9a6a4a'))
      },
    }
  },
  lychee(tl) {
    const { o, N, fbm, set, to, light, base, accent, vary, stage, f } = tl
    const ground = stage(hex('9da04a'), hex('6a3a26'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const e = eye(f, u, t),
          cloud = fbm(x * 0.9, y * 0.9, z * 0.9),
          fine = N(x * 14, y * 14, z * 14) - 0.5,
          tip = ramp(0.16, 0.03, hypot(e.dx, e.dy))
        set(ground)
        to(accent, 0.55 * ramp(0.02, 0.36, cloud * vary) + 0.35 * ramp(0.09, 0, e.edge))
        to(dim(base, 0.62), 0.5 * ramp(0.05, -0.3, cloud))
        light(0.86 + 0.24 * e.dome + 0.16 * fine)
        to(hex('5a2620'), 0.6 * tip)
        o.h = 0.06 * sqrt(e.dome) + 0.035 * tip + 0.008 * fine - 0.05
        o.q += 0.08 * fine + 0.1 * (1 - e.dome)
      },
    }
  },
  fig(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, unripe } = tl
    const ground = stage(hex('7f9a48'), hex('2a1c22'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.55, y * 0.4, z * 0.55),
          line = 0.6 * noise(u + 0.01 * cloud, t, 41, 2) + 0.4 * noise(u, t, 97, 4) - 0.5,
          fine = N(x * 9, y * 9, z * 9) - 0.5
        set(ground)
        // Ribs stay green longest, near the neck most of all.
        to(accent, (0.75 - 0.3 * unripe) * ramp(0.05, 0.5, line + 0.9 * (t - 0.62) + 0.5 * cloud * vary))
        to(dim(base, 0.6), 0.4 * ramp(0.02, -0.35, line + cloud))
        // Bloom dulls the skin unevenly.
        to(hex('8c86a0'), 0.24 * ramp(-0.1, 0.3, cloud + 0.4 * fine))
        light(0.97 + 0.1 * fine)
        to(hex('a8553f'), 0.7 * ramp(0.035, 0.012, t))
        o.h = 0.035 * line + 0.02 * cloud + 0.004 * fine
        o.q += 0.12 * cloud + 0.05 * fine
      },
      marks(pen) {
        dots(tl, pen, 620, [0.018, 0.045], { ink: hex('c9b9a4'), a: 0.6, h: 0.003 })
        for (let i = 0; i < 9; i++) pen.line(tl.rng(), 0.25 + 0.4 * tl.rng(), 1.57, 0.6 + 1.1 * tl.rng(), 0.03, (k, e, dx, dy, y) => (pen.ink(k, hex('d9b9a0'), 0.45 * e), pen.lift(k, y, -0.02 * e)))
      },
    }
  },
  grapes(tl) {
    const { o, N, fbm, set, to, light, base, accent, vary, stage, f } = tl
    const dark = base[0] + base[1] < 160,
      ground = stage(hex('8da84a'), dark ? hex('3a2420') : hex('b58f45'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.7, y * 0.7, z * 0.7),
          fine = N(x * 9, y * 9, z * 9) - 0.5
        set(ground)
        to(dark ? hex('6a2a4a') : hex('d3cf7c'), 0.5 * ramp(0, 0.35, cloud * vary))
        // Light passes the rim of a berry, and wax greys the rest.
        to(dark ? hex('8f8fb0') : hex('dfe3b4'), (dark ? 0.42 : 0.24) * ramp(-0.4, 0.45, cloud + 0.35 * fine + 0.2 * cos(u * tau)))
        to(brown, 0.7 * ramp(0.035, 0.012, t) + 0.35 * ramp(0.95, 0.99, t))
        light(0.98 + 0.05 * fine)
        o.h = 0.004 * cloud
        o.q += 0.2 * ramp(-0.12, 0.25, cloud) + 0.05 * fine
      },
      marks(pen) {
        dots(tl, pen, 90, [0.014, 0.035], { ink: brown, a: 0.35 })
      },
    }
  },
  chilli(tl) {
    const { o, N, fbm, noise, set, to, light, vary, stage, old } = tl
    const ground = stage(hex('3f7a24'), hex('5f140f'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.9, y * 0.4, z * 0.9),
          line = noise(u, t, 31, 4) - 0.5
        set(ground)
        to(dim(ground, 0.66), 0.5 * ramp(0, -0.35, cloud * vary))
        to(hex('e0501c'), 0.3 * ramp(0.1, 0.4, cloud + 0.3 * line) * (1 - tl.unripe))
        light(0.99 + 0.07 * line)
        o.h = 0.02 * cloud + 0.012 * line - (old ? 0.05 * old * abs(fbm(x * 2.4, y * 0.5, z * 2.4)) : 0)
        o.q += 0.06 * cloud
      },
      marks(pen) {
        dots(tl, pen, 160, [0.01, 0.022], { ink: hex('f08a5a'), a: 0.25 })
        scuffs(tl, pen, 4, 1.2, 0.03, hex('b98a5a'))
      },
    }
  },
  beanpod(tl) {
    const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, f } = tl
    const ground = stage(hex('7fae45'), hex('b3a05c'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 1.2, y * 0.6, z * 1.2),
          fine = N(x * 15, y * 9, z * 15) - 0.5,
          line = noise(u, t, 37, 6) - 0.5
        // The seeds swell the pod one behind the other, and a seam runs down each edge.
        const c = (t - 0.12) * 9.5,
          bean = c > 0 && c < 7.4 ? cos((c - floor(c) - 0.5) * PI) : 0
        const seam = exp(-((sin(u * tau) / 0.09) ** 2))
        set(ground)
        light(0.93 + 0.3 * cloud * vary + 0.1 * fine + 0.12 * line + 0.1 * bean)
        to(accent, 0.45 * seam + 0.25 * ramp(0.06, 0.01, t))
        to(dim(base, 0.7), 0.25 * ramp(0.2, 0, bean) * ramp(0.1, 0.2, t))
        o.h = 0.05 * bean + 0.02 * seam + 0.006 * fine + 0.008 * line
        o.q += 0.08 * cloud + 0.06 * fine
      },
      marks(pen) {
        dots(tl, pen, 120, [0.012, 0.03], { ink: hex('7a6a34'), a: 0.4 })
        scuffs(tl, pen, 4, 1, 0.03, hex('a9995c'))
      },
    }
  },
  leek(tl) {
    const { o, N, fbm, noise, set, to, light, accent, vary, stage } = tl
    const ground = stage(hex('dfe8bf'), hex('d9cc9a'))
    return {
      skin() {
        const { x, y, z, u, t } = o
        const cloud = fbm(x * 0.6, y * 0.25, z * 0.6),
          line = noise(u, t, 71, 1) - 0.5,
          fine = noise(u + 0.003 * cloud, t, 211, 3) - 0.5
        set(ground)
        light(0.97 + 0.1 * line + 0.09 * fine + 0.06 * cloud)
        to(hex('b9cf84'), 0.8 * ramp(0.48, 0.78, t + 0.12 * cloud * vary + 0.08 * line))
        to(accent, 0.72 * ramp(0.72, 1.02, t + 0.12 * cloud + 0.1 * line))
        // The edge of the outer sheath runs up the shaft.
        const edge = abs(u - 0.31 - 0.05 * sin(5 * t))
        light(1 - 0.16 * exp(-((edge / 0.006) ** 2)))
        to(hex('b59a6c'), 0.6 * ramp(0.12, 0.05, t + 0.03 * line))
        o.h = 0.02 * line + 0.01 * fine - 0.03 * exp(-((edge / 0.007) ** 2))
        o.q += 0.1 * cloud
      },
      marks(pen) {
        dots(tl, pen, 40, [0.02, 0.07], { ink: hex('8a7a5a'), a: 0.35 })
        scuffs(tl, pen, 5, 2, 0.05, hex('c9b98a'))
      },
    }
  },
  mushroom(tl) {
    const { o, N, fbm, noise, set, to, light, accent, vary, stage } = tl
    const ground = stage(hex('f6f1e8'), hex('b59674'))
    return {
      skin() {
        const { x, y, z, u, t, a } = o
        const cloud = fbm(x * 0.8, y * 0.8, z * 0.8),
          fine = N(x * 9, y * 9, z * 9) - 0.5,
          silk = noise(u, t, 113, 5) - 0.5
        set(ground)
        light(0.97 + 0.1 * cloud * vary + 0.05 * fine)
        const under = y > 2.3 && y < 2.75 && a > 0.95 && a < 2.5,
          cap = ramp(2.6, 3, y)
        if (under) {
          // Gills stand close together under the cap.
          const gill = 0.5 + 0.5 * sin(u * tau * 78)
          to(accent, ramp(0.95, 1.1, a) * ramp(2.5, 2.3, a) * (0.6 + 0.4 * gill))
          o.h = -0.07 * gill
          o.q += 0.1
        } else {
          // Flat scales tear up on the cap, fibres run up the stem.
          const scale = ramp(0.5, 0.95, 0.6 * N(x * 2.6, y * 2.6, z * 2.6) + 0.55 * N(x * 8, y * 8, z * 8)) * cap
          to(hex('c4a47e'), 0.5 * scale + 0.25 * cap * ramp(3.6, 5, y))
          to(hex('b3916a'), 0.7 * ramp(0.5, 0.1, y + 0.4 * silk))
          light(1 + 0.12 * silk * (1 - cap))
          o.h = 0.014 * scale + 0.012 * silk * (1 - cap) + 0.005 * fine
          o.q += 0.06 * fine
        }
      },
      marks(pen) {
        dots(tl, pen, 60, [0.02, 0.07], { ink: hex('a98660'), a: 0.35 })
        dots(tl, pen, 16, [0.05, 0.14], { ink: hex('6b4f36'), a: 0.4, where: (u, t) => (t < 0.2 ? 1 : 0.1) })
      },
    }
  },
  // Here the skin is a single leaf, seen from both sides, with a stout midrib.
  cabbage(tl) {
    const { o, N, fbm, noise, crack, set, to, light, stage, unripe, ripe, old } = tl
    return {
      skin() {
        const { u, t } = o
        const x = abs(((u * 2) % 1) - 0.5) * 2,
          left = u % 0.5 < 0.25
        const warp = noise(u, t, 12, 9) - 0.5,
          cloud = noise(u, t, 7, 5) - 0.5,
          fine = noise(u, t, 230, 170) - 0.5
        const mid = exp(-((x / (0.012 + 0.075 * (1 - t) ** 1.4)) ** 2))
        // Side veins leave the midrib in turn on either side, and branch again.
        const v = t * 9 - x * (2.6 + 1.4 * x) + 0.55 * warp + (left ? 0.5 : 0),
          d = abs(v - round(v)),
          side = exp(-((d / (0.045 + 0.085 * (1 - x) * (1 - 0.5 * t))) ** 2)) * ramp(1, 0.75, x)
        const web = exp(-crack(u + 0.006 * warp, t, 34, 22) * 9),
          web2 = exp(-crack(u, t + 0.01 * warp, 84, 56) * 8)
        // The leaves carry their own green. A young head is brighter and more yellow.
        set([236 + 4 * unripe, 240 + 10 * unripe, 226 - 40 * unripe])
        light(0.9 + 0.16 * cloud + 0.05 * fine)
        const vein = max(mid, side * 0.85, 0.46 * web, 0.22 * web2)
        to([255, 255, 246], 0.85 * vein)
        light(1 - 0.09 * (1 - vein))
        if (old) to([196, 176, 110], 0.7 * ripe * ramp(0.7, 1, max(x, t) + 0.3 * warp))
        o.h = 0.22 * mid + 0.13 * side + 0.05 * web + 0.02 * web2 + 0.05 * cloud
        o.q += 0.1 * cloud - 0.05 * vein
      },
    }
  },
  // One small head of tight flower buds, used by them all.
  broccoli(tl) {
    const { o, N, fbm, set, to, light, base, accent, stage, unripe } = tl
    const ground = stage(hex('4f8040'), hex('b5a53a'))
    return {
      skin() {
        const { x, y, z, t } = o
        const cloud = fbm(x * 0.9, y * 0.9, z * 0.9),
          gap = N(x * 2.6, y * 2.6, z * 2.6)
        set(dim(ground, 0.5))
        to(accent, 0.7 * ramp(0.42, 0.06, t))
        light(0.85 + 0.5 * cloud + 0.3 * (gap - 0.5))
        o.h = -0.05
        o.q += 0.08
      },
      marks({ spread, stamp, ink, lift }) {
        // Buds sit in small rosettes: tight and blue-green on top, looser and yellower between.
        const count = 4300,
          bright = blend(ground, accent, 0.55),
          cool = blend(ground, hex('5a7f78'), 0.35 * (1 - unripe))
        for (let i = 0; i < count; i++) {
          const [u, t] = spread(i, count, 1)
          if (t < 0.2) continue
          const a = u * tau,
            group = N(3 + 5 * cos(a) * sin(PI * t), 9 * t, 3 + 5 * sin(a) * sin(PI * t))
          const size = 0.052 + 0.05 * tl.rng() ** 1.4,
            own = 0.72 + 0.42 * tl.rng() + 0.5 * (group - 0.5),
            c = blend(blend(dim(ground, own), dim(cool, own), tl.rng()), bright, 0.42 * tl.rng() ** 2)
          stamp(u, t, size, (k, e, dx, dy, y) => {
            const dome = sqrt(max(0, 1 - e * e))
            ink(k, dim(c, 0.58 + 0.56 * dome), ramp(1, 0.75, e))
            lift(k, y, size * 0.8 * dome * (0.6 + group))
          })
        }
      },
    }
  },
}
const hex2 = {
  lime: hex('b5bf4a'),
  butter: hex('f3c766'),
  rose: hex('e8b9a4'),
  umber: hex('4a3322'),
}

// Corky scratches and rubbed places from wind, leaves and handling.
function scuffs({ rng, vary }, { line, ink, lift, gloss }, count, long, size, c, h = 0.004) {
  for (let i = 0; i < count * (0.5 + 0.5 * vary); i++)
    line(rng(), 0.12 + 0.72 * rng(), rng() * tau, long * (0.25 + 0.9 * rng()), size * (0.5 + 0.6 * rng()), (k, e, dx, dy, y) => {
      ink(k, c, 0.72 * min(1, 1.6 * e))
      lift(k, y, h * e)
      gloss(k, 0.14 * e)
    })
}

// Oil glands swell and sink under a leathery peel.
function citrus(tl, look) {
  const { o, N, fbm, noise, set, to, light, base, accent, vary, stage, old, f } = tl
  const ground = stage(hex(look.unripe), hex(look.old)),
    deep = blend(ground, hex(look.shade), 0.9),
    glow = blend(ground, cream, 0.22),
    grain = look.grain
  return {
    skin() {
      const { x, y, z, u, t } = o
      const cloud = fbm(x * 0.45, y * 0.45, z * 0.45),
        bump = N(x * 1.5, y * 1.5, z * 1.5) - 0.5,
        // Cushions between the glands at two scales, and a grain finer than both.
        pad = N(x * 4.6 * grain, y * 4.6 * grain, z * 4.6 * grain) - 0.5,
        pebble = N(x * 9 * grain + 7, y * 9 * grain, z * 9 * grain) - 0.5,
        fine = N(x * 19, y * 19, z * 19) - 0.5
      const net = abs(2 * N(x * 6.4 * grain, y * 6.4 * grain + 3, z * 6.4 * grain) - 1)
      set(ground)
      to(deep, 0.6 * ramp(0, 0.34, cloud * vary) + 0.2 * ramp(0.05, -0.3, pad + 0.6 * pebble))
      to(glow, 0.5 * ramp(0.05, 0.4, pad + 0.5 * pebble))
      if (look.pale) to(accent, look.pale * ramp(-0.02, -0.34, cloud * vary))
      to(accent, look.green * (ramp(0.86, 0.99, t + 0.15 * cloud) + 0.6 * ramp(0.1, 0.02, t)))
      light(0.985 + 0.08 * bump + 0.1 * pad + 0.09 * pebble + 0.05 * fine)
      // Folds run out from the stalk and darken where they are deepest.
      const fold = crease(f, u, t) / 0.05,
        thin = ramp(0.8, 0.95, t) * (noise(u, 0.5, 29, 2) - 0.5) + ramp(0.12, 0.03, t) * (noise(u, 0.2, 23, 2) - 0.5)
      to(dim(deep, 0.72), 0.42 * min(1, fold))
      o.h = 0.03 * bump + look.rise * (0.55 * pad + 0.42 * pebble - 0.14 * (1 - net) ** 2 + 0.13 * fine) + 0.06 * thin - 0.03 * fold - (old ? 0.06 * old * abs(fbm(x * 1.4, y * 1.4, z * 1.4)) : 0)
      o.q += 0.08 * cloud - 0.1 * pad + 0.08 * fine + 0.12 * min(1, fold)
    },
    marks(pen) {
      dots(tl, pen, look.pores, look.size, { ink: dim(deep, 0.8), a: 0.3, h: -look.deep, q: 0.08 })
      // Between them the peel is stippled with many smaller pits.
      dots(tl, pen, look.pores * 1.3, [look.size[0] * 0.55, look.size[0]], { ink: dim(deep, 0.9), a: 0.22, h: -look.deep * 0.45 })
      dots(tl, pen, look.pores / 7, [look.size[0], look.size[1] * 0.8], { ink: glow, a: 0.42, h: look.deep * 0.3 })
      dots(tl, pen, 26, [0.025, 0.08], { ink: brown, a: 0.45, q: 0.1 })
      scuffs(tl, pen, 4, 0.8, 0.035, hex('b8935a'))
    },
  }
}
