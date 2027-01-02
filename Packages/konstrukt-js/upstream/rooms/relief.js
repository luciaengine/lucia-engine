// Orthographic reliefs for the room paintings. Coordinates are in the
// painter's plane, y up, positive height towards the window. Only the four
// finished bytes per texel survive. No canvas, lights or geometry at runtime.
import { draw } from '../facade/draw.js'

export const size = 256
const clamp = t => Math.max(0, Math.min(1, t))
export const mix = (a, b, t) => a + (b - a) * t
export const smooth = t => (t = clamp(t), t * t * (3 - 2 * t))

export function noise(x, y) {
  const i = Math.floor(x), j = Math.floor(y), u = smooth(x - i)
  return mix(mix(draw(i, j), draw(i + 1, j), u), mix(draw(i, j + 1), draw(i + 1, j + 1), u), smooth(y - j)) - .5
}

// A few crooked, close pores over wider bands of early and late wood.
export function grain(along, across) {
  const t = across + 2.4 * noise(along * .014, across * .065) + .32 * noise(along * .057, across * .32)
  return 1 + .21 * noise(t * .58, along * .066) + .15 * noise(t * .18, along * .011) -
    .19 * Math.max(0, Math.sin(t * 3.6 + Math.sin(t * .74))) ** 6
}

const linear = Float32Array.from({ length: 256 }, (_, k) => k < 11 ? k / 3294.6 : ((k / 255 + .055) / 1.055) ** 2.4)
const srgb = Uint8ClampedArray.from({ length: 8192 }, (_, k) => {
  const t = k / 8191
  return 255 * (t < .0031308 ? 12.92 * t : 1.055 * t ** (1 / 2.4) - .055)
})
const slope = (a, b) => Math.abs(a - b) < 1.8 ? .5 * (a + b) : Math.abs(a) < Math.abs(b) ? a : b
const air = -1000

export class Relief {
  constructor() {
    // One scratch buffer for the entire array, at most 2 × 2 subpixels.
    const area = 4 * size * size
    this.z = new Float32Array(area)
    this.colour = new Uint32Array(area)
    this.value = new Float32Array(area)
    this.shine = new Uint8ClampedArray(area)
  }

  begin(samples, [x, y, w, h] = [0, 0, size, size]) {
    this.n = size * samples
    this.x = x; this.y = y
    this.dx = w / this.n; this.dy = h / this.n
    this.z.fill(air, 0, this.n * this.n)
  }

  area(x, y, w, h, visit) {
    const { n, dx, dy } = this
    const a = Math.max(0, Math.round((x - this.x) / dx)), b = Math.min(n, Math.round((x + w - this.x) / dx))
    const c = Math.max(0, Math.round((y - this.y) / dy)), d = Math.min(n, Math.round((y + h - this.y) / dy))
    for (let j = c; j < d; j++) for (let i = a; i < b; i++)
      visit(j * n + i, this.x + (i + .5) * dx, this.y + (j + .5) * dy)
  }

  put(k, z, colour, value = 1, shine = 0) {
    if (z < this.z[k]) return
    this.z[k] = z; this.colour[k] = colour; this.value[k] = value; this.shine[k] = shine * 255
  }

  // A planed board, stone or moulding. Wear catches light at the arris.
  block(x, y, w, h, z, c, bevel = .75, wood = '', shine = .035) {
    this.area(x, y, w, h, (k, u, v) => {
      const d = Math.min(u - x, x + w - u, v - y, y + h - v)
      const lip = Math.max(0, bevel - d)
      const g = wood === 'x' ? grain(u, v) : wood === 'y' ? grain(v, u) : 1
      this.put(k, z - lip * .8, c, g + Math.min(.25, lip * .24) * draw(k, 79), shine)
    })
  }

  oval(x, y, rx, ry, z, rise, c, shine = 0, value = 1) {
    this.area(x - rx, y - ry, 2 * rx, 2 * ry, (k, u, v) => {
      const t = 1 - ((u - x) / rx) ** 2 - ((v - y) / ry) ** 2
      if (t > 0) this.put(k, z + rise * Math.sqrt(t), c, value, shine)
    })
  }

  rod(x, y, X, Y, r, z, c, shine = 0) {
    const a = X - x, b = Y - y, den = a * a + b * b || 1
    this.area(Math.min(x, X) - r, Math.min(y, Y) - r, Math.abs(a) + 2 * r, Math.abs(b) + 2 * r, (k, u, v) => {
      const t = clamp(((u - x) * a + (v - y) * b) / den)
      const d = r * r - (u - x - a * t) ** 2 - (v - y - b * t) ** 2
      if (d >= 0) this.put(k, z + Math.sqrt(d), c, .94 + .1 * draw(k, 72), shine)
    })
  }

  // Turn a sequence of [height, radius] points about the vertical axis.
  turn(x, y, z, profile, c, shine = .35, scale = 1) {
    // Monotone cubic join. Angular joins give a stack of visible rings
    // when the tall window is reflected in the shoulder of a jug.
    const tangent = profile.map(([h, r], i) => {
      const a = profile[i - 1], b = profile[i + 1]
      const lo = a && (r - a[1]) / (h - a[0]), hi = b && (b[1] - r) / (b[0] - h)
      return !a ? hi : !b ? lo : lo * hi <= 0 ? 0 : 2 * lo * hi / (lo + hi)
    })
    for (let i = 1; i < profile.length; i++) {
      const [a, r] = profile[i - 1], [b, s] = profile[i], w = Math.max(r, s) * scale
      this.area(x - w, y + a * scale, 2 * w, (b - a) * scale, (k, u, v) => {
        const t = ((v - y) / scale - a) / (b - a)
        const bend = (b - a) * t * (1 - t) * mix(tangent[i - 1], -tangent[i], t)
        const radius = (mix(r, s, smooth(t)) + bend) * scale
        const d = radius * radius - (u - x) ** 2
        if (d > 0) this.put(k, z + Math.sqrt(d), c, .98 + .04 * draw(k, i), shine)
      })
    }
  }

  // A finite horizon around each point darkens recesses and casts feathered
  // shadows across the receiving surface. Use the same heights for normals.
  finish(out, lamp, lampWeight) {
    const { n, dx, dy, z, colour, value, shine } = this
    const taps = []
    for (let i = 0; i < 24; i++) {
      const r = 1 + 13 * (i / 24) ** 2, a = i * 2.399963, x = Math.cos(a), y = Math.sin(a)
      taps.push(Math.round(r * x / dx), Math.round(r * y / dy), r, .14 + .065 * (y - x))
    }
    const samples = n / size, count = samples * samples, mass = 1 / count
    for (let j = 0; j < n; j += samples) for (let i = 0; i < n; i += samples) {
      let red = 0, green = 0, blue = 0, coverage = 0
      for (let t = j; t < j + samples; t++) for (let s = i; s < i + samples; s++) {
        const k = t * n + s, h = z[k]
        if (h === air) continue
        const x = this.x + (s + .5) * dx, y = this.y + (t + .5) * dy
        let occ = 0
        // Interleave the horizon samples over the 2 × 2 cutout samples.
        // Even a fully covered output texel visits only 24 neighbours.
        for (let q = 4 * ((t - j) * samples + s - i); q < taps.length; q += 4 * count) {
          const u = s + taps[q], v = t + taps[q + 1], r = taps[q + 2]
          if (u < 0 || u >= n || v < 0 || v >= n) continue
          const rise = z[v * n + u] - h - r * .27
          if (rise > 0) occ += taps[q + 3] * rise / (rise + r)
        }
        const ax = s && s + 1 < n ? slope(z[k - 1] - h, h - z[k + 1]) / dx : 0
        const ay = t && t + 1 < n ? slope(z[k - n] - h, h - z[k + n]) / dy : 0
        const nz = 1 / Math.sqrt(1 + ax * ax + ay * ay), nx = ax * nz, ny = ay * nz
        const lx = lamp[0] - x, ly = lamp[1] - y, lz = lamp[2] - h
        const inv = 1 / Math.sqrt(lx * lx + ly * ly + lz * lz + 1)
        const window = Math.max(0, -.54 * nx + .58 * ny + .61 * nz)
        const local = Math.max(0, (lx * nx + ly * ny + lz * nz) * inv)
        const ao = 1 / (1 + occ * count * 1.42)
        const bounce = .225 + .065 * Math.max(0, -ny)
        const diffuse = (bounce + 1.06 * mix(window, local, lampWeight)) * ao
        // Broad reflection of the tall window and a smaller pin of lamplight.
        let glint = 0
        if (shine[k]) {
          const strip = Math.max(0, -.38 * nx + .18 * ny + .906 * nz)
          const half = Math.max(0, (local + nz) / Math.sqrt(Math.max(.05, 2 + 2 * lz * inv)))
          glint = (strip ** 30 * .55 + Math.min(1, half) ** 36 * .34) * shine[k] / 255 * ao
        }
        const c = colour[k], light = diffuse * value[k] * (.975 + .05 * draw(k, 331))
        red += linear[c >> 16 & 255] * light + glint
        green += linear[c >> 8 & 255] * light + glint * .94
        blue += linear[c & 255] * light + glint * .84
        coverage++
      }
      const k = 4 * (j / samples * size + i / samples)
      out[k] = srgb[Math.round(8191 * clamp(red * mass))]
      out[k + 1] = srgb[Math.round(8191 * clamp(green * mass))]
      out[k + 2] = srgb[Math.round(8191 * clamp(blue * mass))]
      out[k + 3] = Math.round(255 * coverage * mass)
    }
  }
}
