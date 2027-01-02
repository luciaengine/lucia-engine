// Six furnished interiors, modelled as small orthographic reliefs. Each
// slice gets its own mip chain. Paint in metres scaled to a 256-unit wall.
// No import of Three or the DOM, a plain module worker can run this file.
import { draw } from '../facade/draw.js'
import { roomKinds } from './pane.js'
import { Relief, grain, mix, noise, size, smooth } from './relief.js'

export { size }
export const layers = { walls: 0, furniture: 12, floor: 16, ceiling: 18, curtain: 21, sill: 26, count: 29 }
export const lamp = [108, 119]
// Height of the flame on the wall, strength and colour (0 ember, 1 lamp glass)
// for each kind of light. An electric lamp keeps its own seeded colour.
export const flames = {
  candle: { y: 100, power: .56, hue: .3 },
  candlestick: { y: 126, power: .8, hue: .38 },
  oil: { y: 111, power: .9, hue: .62 },
  electric: { y: lamp[1], power: 1, hue: 1 }
}

/** `lamp` wins over `year`. Without either the rooms have electric lamps. */
export function lampStyle({ lamp, year } = {}) {
  if (lamp !== undefined) {
    if (!Object.hasOwn(flames, lamp)) throw new RangeError('Choose ' + Object.keys(flames).join(', ') + ' for lamp.')
    return lamp
  }
  if (year === undefined) return 'electric'
  if (!Number.isInteger(year) || year < -4000 || year > 3000) throw new RangeError('year must be a whole number from -4000 to 3000.')
  return year < 1550 ? 'candle' : year < 1790 ? 'candlestick' : year < 1890 ? 'oil' : 'electric'
}
// Crop the empty space around the table to give the lamp more texels.
export const furnitureBox = [32, 0, 180, 158]

const dark = 0x443329, oak = 0x866043, brass = 0xac8650, porcelain = 0xdcd6c7
const bindings = [0x633f36, 0x6a5941, 0x3f5150, 0x867353, 0x594238, 0x495443, 0x774d40]
const sq = x => x * x
const choose = (list, i, seed) => list[Math.floor(draw(i, seed) * list.length)]

// Thrown stoneware. A foot ring and rolled lip sit proud of the glaze.
function jar(p, x, y, z, r, colour, shape = 0) {
  const vessel = [
    [[0, .56], [.08, .68], [.17, .65], [.35, .76], [1, .98], [1.32, 1], [1.55, .91], [1.83, .51], [2, .4], [2.26, .45]],
    [[0, .54], [.09, .61], [.19, .58], [.54, .79], [1.16, .86], [1.55, .71], [1.94, .36], [2.1, .3], [2.78, .35]],
    [[0, .53], [.11, .65], [.29, .84], [.74, 1], [1.22, .97], [1.39, .87], [1.51, .65], [1.65, .71]]
  ][shape]
  const [h, lip] = vessel.at(-1)
  p.turn(x, y, z, vessel, colour, .63, r)
  p.turn(x, y, z, [[h - .06, lip], [h, lip + .055], [h + .09, lip + .018]], colour, .78, r)
  p.oval(x, y + (h + .03) * r, (lip - .025) * r, r * .061, z + (lip + .06) * r, .1, 0x52483a)
  if (r > 7) p.area(x - r, y, 2 * r, h * r, (k, u, v) => {
    const t = (v - y) / r, d = (u - x) / r
    if (p.z[k] <= z || p.colour[k] !== colour) return
    const stripe = t - .055 * d * d
    const pattern = stripe > .77 && stripe < 1.29 && Math.cos(d * 19 + 3 * Math.sin(t * 13)) > .47
    p.value[k] *= .77 + .26 * smooth(t * 1.7) + .09 * noise(u * .4, v * .32)
    if (shape === 0 && (pattern || Math.abs(stripe - .7) < .043 || Math.abs(stripe - 1.36) < .046))
      p.colour[k] = 0x687d81
  })
}

// A flame is taller than wide, blue at the wick and widest below the middle.
function flame(p, x, y, z, h) {
  p.rod(x, y - 1.2, x, y + .8, .3, z, 0x2a211a)
  p.area(x - h, y, 2 * h, h, (k, u, v) => {
    const t = (v - y) / h, w = h * .27 * Math.sin(Math.PI * t ** .62) ** .8
    const q = (u - x) / w
    if (Math.abs(q) < 1) p.put(k, z + 4, t < .15 ? 0xf0a869 : 0xfff0c4, 1.9 - .5 * q * q)
  })
}

function candle(p, x, y, z, h, r) {
  p.block(x - r, y, 2 * r, h, z + r, 0xeadfbe, .6, '', .1)
  p.oval(x, y + h - .2, r, .55, z + r + .2, .2, 0xf6e6bd, 0, 1.15)
  // Wax that ran down one side and set.
  p.rod(x - r * .7, y + h - .6, x - r * .8, y + h * .56, .5, z + r, 0xeadfbe, .1)
  flame(p, x, y + h + 1, z + r, 7.4)
}

function flameStand(p, light) {
  const x = lamp[0], table = 76
  if (light === 'candle') {
    p.oval(x, table + 1, 11.5, 2.3, 18, 1.1, 0x77736a, .4)
    p.oval(x, table + 1.7, 9, 1.4, 19, .5, 0x4d4a44, .3)
    for (let i = 0; i < 9; i++) {
      const a = i * .7 - .4, b = a + .7
      p.rod(x + 14 + 3.4 * Math.cos(a), table + 3.4 + 2.9 * Math.sin(a), x + 14 + 3.4 * Math.cos(b), table + 3.4 + 2.9 * Math.sin(b), .75, 18, 0x77736a, .4)
    }
    p.turn(x, table + 1, 16, [[0, 3.4], [1, 3.8], [4, 2.6], [5, 3.1]], 0x77736a, .5)
    candle(p, x, table + 5, 17, 14, 1.75)
  } else if (light === 'candlestick') {
    p.oval(x, table + .7, 9.6, 1.8, 18, 1.2, 0x7d6138, .5)
    p.turn(x, table, 15, [[0, 8.7], [1.4, 9.3], [2.8, 7.6], [4, 3.4], [6, 2.2], [8, 3.9], [10, 2.1], [18, 1.5], [20, 2.8], [22, 1.5], [29, 1.7], [31, 3.2], [33, 2.4]], brass, .86)
    for (const s of [-1, 1]) {
      let u = x, v = table + 27
      for (let i = 1; i <= 9; i++) {
        const a = i / 9 * Math.PI * .86, U = x + s * 15.6 * (1 - Math.cos(a)) / 1.9, V = table + 27 - 4.4 * Math.sin(a) + 6 * (i / 9) ** 3
        p.rod(u, v, U, V, .95, 16, brass, .86)
        u = U; v = V
      }
      p.turn(u, v - .5, 15, [[0, 1.4], [1, 3.4], [2, 3.5], [2.6, 2.1], [5, 2.2]], brass, .86)
      candle(p, u, v + 4, 16, 9.5, 1.4)
    }
    p.turn(x, table + 32, 15, [[0, 1.6], [1, 3.5], [2, 3.6], [2.6, 2.1], [5, 2.2]], brass, .86)
    candle(p, x, table + 37, 16, 9.5, 1.4)
  } else {
    p.oval(x, table + .8, 9.4, 1.7, 18, 1.2, 0x554331, .38)
    p.turn(x, table, 15, [[0, 8.6], [1.4, 9], [3, 6.8], [5, 3], [9, 2.1], [12, 3.4], [14, 2.6]], brass, .86)
    p.turn(x, table + 13, 15, [[0, 3], [2, 7.2], [5, 9], [8, 8.4], [11, 4.2], [12, 3.7]], 0x6d7f74, .8)
    p.turn(x, table + 24.5, 15, [[0, 4], [1, 4.5], [3, 4.3], [4, 3.4]], brass, .86)
    p.rod(x + 4, table + 26.5, x + 8, table + 26.5, .55, 17, brass, .8)
    p.oval(x + 8.6, table + 26.5, 1.5, 1.5, 18, .5, brass, .8)
    // The glass keeps a bright edge and a veil of light around the flame.
    const y = table + 28.5
    p.area(x - 6, y, 12, 27, (k, u, v) => {
      const t = (v - y) / 27, r = 3 + 2.4 * Math.exp(-sq((t - .24) * 5.4)) - .5 * t, q = Math.abs(u - x) / r
      if (q < 1) p.put(k, 18 + r * Math.sqrt(1 - q * q), q > .8 ? 0xe5dccb : 0xf2d3a0, q > .8 ? .82 : .62 + .9 * Math.exp(-sq((t - .24) * 4)), .5)
    })
    flame(p, x, y + 1.6, 22, 9)
  }
}

function lampStand(p, kind, light) {
  if (light !== 'electric') return flameStand(p, light)
  const [x, y] = lamp, pendant = kind >= 4
  if (pendant) {
    p.rod(x, y + 9, x, 161, .68, 13, 0x3a3731)
    p.turn(x, y, 13, [[6, 6], [14, 4], [15, 2], [18, 2]], 0x534735, .52)
  } else {
    p.oval(x, 76.6, 10.3, 1.7, 18, 1.3, 0x554331, .38)
    p.turn(x, 76, 15, [[0, 9.5], [1.3, 10], [2.8, 8.6], [3.5, 6.1], [5, 5], [6.2, 4.6],
      [7, 5], [8, 3.4], [11, 1.6], [21, 1.25], [22.5, 2.5], [24, 1.5], [37, 1.3]], brass, .86)
    if (kind >= 2) p.turn(x, 84, 15, [[0, 3.5], [3, 4.6], [7, 4], [12, 1.8], [14, 2]], 0x4b5952, .83)
    p.oval(x, y + 13, 1.5, 2.2, 15, 1.5, brass, .82)
  }
  // Silk stretched over ribs, or an enamel reflector with a bright underside.
  const drum = kind === 5, old = kind < 2, base = y - (pendant ? 2 : 11)
  const bottom = drum ? 16 : pendant ? 19 : old ? 10 : 16, top = drum ? 15.6 : old ? 5 : 8.4
  const height = pendant ? 12 : 23
  p.area(x - bottom - 1, base - 2, 2 * bottom + 2, height + 5, (k, u, v) => {
    const dx = u - x, t = (v - base - sq(dx / bottom) * 1.6) / height
    if (t < 0 || t > 1) return
    const radius = mix(bottom, top, drum ? t : t ** .76) - (drum ? 0 : 1.4) * Math.sin(t * Math.PI)
    if (Math.abs(dx) >= radius) return
    const a = Math.asin(dx / radius), z = 17 + radius * Math.cos(a)
    const ribs = .93 + .07 * Math.cos(38 * a + .2 * t)
    const rim = t < .065 || t > .94
    const lit = (.47 + .63 * Math.cos(a) ** 2) * (1.13 - .63 * sq(t - .46) * 3.1)
    if (old && Math.abs(Math.sin(a * 3.5)) < .105) p.put(k, z, brass, .55, .27)
    else if (pendant && !drum) p.put(k, z, 0x45605a, rim ? .64 : 1, .46)
    else p.put(k, z, rim ? 0xb39465 : 0xf6e1bb, lit * ribs * (rim ? .66 : 1), .015)
  })
  p.oval(x, base + .4, bottom * .96, 1.52, 37, .1, 0xfce6ae, 0, 1.24)
}

function runner(p, colour) {
  p.area(52, 30, 47, 51, (k, u, v) => {
    const x = u - 76 + 2.2 * Math.sin(v * .045) + .047 * (v - 63)
    const width = 17 + .026 * (76 - v), t = x / width
    if (Math.abs(t) > 1 || v > 79) return
    const phase = t * 10 + 1.2 * Math.sin(4 * t + v * .037) + .68 * Math.cos(7.5 * t - v * .041)
    const hem = 41 + t * 4.4 + 3.7 * Math.sin(3.3 * t + 1.5) + 1.4 * Math.cos(phase)
    if (v < hem) return
    const bend = smooth((78 - v) / 9), fold = .89 * Math.cos(phase) - .31 * Math.sin(2 * phase)
    const woven = .96 + .055 * Math.cos(3.45 * v + fold) + .085 * draw(k, 16)
    const edge = Math.abs(t) > .936 || Math.abs(v - hem - 3.4) < .68
    p.put(k, 21 + bend * (1.8 + fold * 2.6), edge ? 0x987c5b : colour,
      woven * (1 + bend * .27 * fold) * (.79 + .21 * smooth((v - hem) / 7)), .02)
  })
}

function furniture(p, kind, light) {
  const modern = kind === 5, shop = kind === 4, old = kind < 2
  const timber = modern ? 0xb19978 : shop ? 0x866644 : 0x775038
  const left = shop ? 40 : 47, right = shop ? 204 : 186
  for (const x of [left + 11, right - 11]) {
    if (old || shop || modern) p.block(x - 4.5, -1, 9, 67, 7, timber, 1.2, 'y')
    else p.turn(x, -1, 5, [[0, 3.1], [5, 3.8], [10, 2.7], [37, 3.6], [39, 5.2],
      [42, 3.7], [50, 5.7], [54, 4.4], [55, 5.4], [67, 5.5]], timber, .14)
  }
  if (old || shop) p.block(left + 8, 14, right - left - 16, 5, 4, timber, 1, 'x')
  p.block(left + 4, 57, right - left - 8, 13, 10, timber, 1.4, 'x')
  if (!old && !shop) for (const offset of [7, 71]) {
    p.block(left + offset, 58, 60, 10, 11, timber, .85, 'x')
    p.oval(left + offset + 30, 63, 2.7, 1.5, 12, 2, brass, .68)
  }
  p.block(left, 68, right - left, 4.6, 15, timber, .94, 'x', .18)
  p.area(left - 1, 72.6, right - left + 2, 7.5, (k, u, v) => {
    const d = v - 76, side = Math.abs(u - (left + right) * .5)
    if (side > (right - left) * .5 + 1 - .41 * (d + 3.4)) return
    const under = (x, r) => Math.exp(-sq((u - x) / r) - sq(d / 1.9))
    const contact = 1 - (shop || modern ? 0 : .72) * under(lamp[0], 11) - .76 * under(151, 12) - .62 * under(75, 15)
    p.put(k, 16 - d * .48, 0xb5926d, contact * grain(u, v * 3) * (1.55 - .83 * sq(d / 5)), .14)
  })
  if (!old && !shop) runner(p, modern ? 0x677873 : 0x754f44)
  if (!shop) for (let i = 0; i < 3; i++) {
    const x = 60 + [1, 0, 4][i], y = 77 + i * 4, w = 27 - 2 * i
    p.block(x, y, w, 4.15, 25, bindings[(kind + i) % bindings.length], .58)
    if (i !== 1) p.block(x + 2, y + .81, w - 3, 2.27, 25.6, 0xab997f, .27, 'x')
    else for (const j of [2, 4, w - 3]) p.block(x + j, y, .65, 4, 25.3, brass, .23)
  }
  jar(p, 151, 76, 17, 10.7, shop ? 0x8b6550 : porcelain, shop ? 2 : 0)
  if (shop) {
    p.block(53, 76, 26, 13, 20, dark, 1, 'x')
    for (const x of [58, 64, 71]) p.rod(x, 88, x - 6, 103 + x % 4, 1.5, 15, oak)
    p.block(180, 61, 13, 26, 20, 0x454947, 1.4, '', .33)
    p.block(173, 85, 29, 6, 23, 0x77756d, 1.2, '', .5)
  }
  lampStand(p, kind, light)
}

function books(p, x, y, width, seed) {
  let left = x
  for (let j = 0; left < x + width - 3; j++) {
    const w = 2.4 + draw(j, seed) * 3.3, h = 12 + draw(seed, 19 + j) * 8.6
    const lean = j === 3 || j === 9 ? .25 : j === 4 ? .102 : 0
    const c = choose(bindings, seed, j), colour = draw(seed, j + 4)
    if (left + w + h * lean > x + width) break
    p.area(left, y, w + h * lean, h + 1, (k, u, v) => {
      const t = v - y, q = (u - left - t * lean) / w
      if (q < 0 || q >= 1 || t > h - lean * q * w) return
      const mark = (t > h - 5 && t < h - 4.12 || t > 1.8 && t < 2.33) && colour > .38
      p.put(k, 7.6 + colour * 1.8 + .67 * Math.sin(q * Math.PI), mark ? brass : c, .76 + colour * .36, .12)
    })
    left += w + h * lean + .32
  }
}

function shelf(p, x, y, w, library, seed) {
  p.block(x, y, w, 80, 2, 0x4d392b, 1, 'y')
  for (const a of [x, x + w - 4.7]) p.block(a, y - 1, 4.7, 81, 13, oak, .9, 'y')
  for (let i = 0; i < 3; i++) {
    const b = y + 4 + 24.7 * i
    p.block(x - 1, b - 3.6, w + 2, 3.8, 14, oak, .7, 'x')
    if (library && i !== 1) books(p, x + 5.2, b, w - 10.2, seed + i)
    else {
      let left = x + 7
      for (let j = 0; j < 5; j++) {
        const r = 4.2 + draw(3 * j + i, seed) * 2.8
        if (left + r * 2 > x + w - 5) break
        jar(p, left + r, b, 5.7, r, choose([porcelain, 0x8c9786, 0x996c49, 0xb7b6ac], j + seed, i), (j + i) % 3)
        left += 2 * r + 2 + 5 * draw(j, seed + i)
      }
    }
  }
  p.block(x - 2, y + 76, w + 4, 4.6, 15, oak, .97, 'x')
  p.block(x - 3, y + 80, w + 6, 2, 16, 0x90694b, .7, 'x')
}

function stove(p, x, kind) {
  const tile = [0, 0x778679, 0xb2b5a2, 0x849689][kind]
  p.rod(x + 27, 149, x + 27, 258, 5, 6, 0x484441, .28)
  p.block(x, 0, 54, 92, 14, tile, 3)
  p.block(x + 4, 91, 46, 74, 11, tile, 3)
  for (const [left, y, w, h, count, rows, z] of [[x, 6, 54, 80, 4, 5, 18], [x + 4, 95, 46, 65, 3, 4, 15]]) {
    p.area(left, y, w, h, (k, u, v) => {
      const a = (u - left) / w, b = (v - y) / h, du = (a * count) % 1 - .5, dv = (b * rows) % 1 - .5
      const edge = Math.max(Math.abs(du), Math.abs(dv)), d = du * du + dv * dv
      const relief = .43 * smooth((.5 - edge) * 11) + .27 * Math.exp(-sq((d - .119) * 20)) +
        .56 * Math.exp(-d * 24) + .13 * Math.cos(du * 19) * Math.cos(dv * 19) * smooth(1 - d * 7.6)
      const glaze = .95 + .11 * noise(u * .4, v * .26) + .086 * draw(Math.floor(a * count), Math.floor(b * rows))
      p.put(k, z + relief - 3.7 * (2 * a - 1) ** 4, tile, glaze, .35)
    })
  }
  for (const [y, w] of [[1, 59], [87, 60], [160, 53]]) {
    const l = x + (54 - w) / 2
    p.block(l + 2, y - 1, w - 4, 8, 18, tile, 2)
    p.block(l + 1, y + 1, w - 2, 3.8, 20, tile, 1.05, '', .33)
    p.block(l, y + 4, w, 2.8, 22, tile, 1, '', .2)
  }
  p.block(x + 13, 21, 28, 27, 21, 0x706955, 2, '', .43)
  p.block(x + 15, 23, 24, 23, 22, 0x423e37, 1.8, '', .23)
  for (let i = 0; i < 6; i++) p.block(x + 19 + 2.6 * i, 26, 1.4, 12, 23, 0x262421, .43)
  p.oval(x + 37, 41, 1.72, 1.66, 24, 1.65, brass, .83)
}

// A hazy valley in a stepped frame. Distant ridges merge into the sky,
// dark trees break the near shore, with just a sliver of reflected light.
function picture(p, x, y, gilt) {
  const frame = gilt ? 0xb89c68 : 0x82664d
  p.block(x, y, 67, 49, 5, frame, 1.5, 'x', .27)
  p.block(x + 2, y + 2, 63, 45, 5.8, gilt ? oak : dark, 1.2, 'y')
  p.block(x + 4.5, y + 4.5, 58, 40, 6.8, 0xcbb68d, 1.1, '', .31)
  p.area(x + 6, y + 6, 55, 37, (k, u, v) => {
    const a = u - x - 6, b = v - y - 6
    const far = 19 + 2 * Math.sin(a * .14) + 4 * noise(a * .1, 2) + 1.3 * noise(a * .6, 4)
    const hill = 13 + 4 * Math.cos(a * .134) + 3 * noise(a * .14, 6) + 1.4 * noise(a * .5, 9)
    const bank = 6 + 7 * Math.sin(a * .098 - 2) + 4 * noise(a * .12, 7) + 4 * noise(a * .73, 1)
    const cloud = noise(a * .098, b * .27)
    let colour = b > 28 + cloud * 9 ? 0x99a6a7 : 0xd5c8ac
    if (b < far) colour = 0x93968a
    if (b < hill) colour = 0x596756
    if (b < 10 + noise(a * .09, 3) && b > bank) colour = 0xaba690
    if (b < bank || b < 24 - Math.abs(7 - a) * 3 + cloud * 8) colour = 0x3e4b3b
    p.put(k, 6.82, colour, .89 + .42 * cloud + .31 * draw(k, 89))
  })
}

function door(p, x, plain, modern) {
  const timber = modern ? 0xb5ab9c : 0x806049
  p.block(x, -6, 81, 195, 5.13, timber, 1.7, 'y')
  for (const u of [x - 1, x + 76]) p.block(u, -1, 6, 192, 7.1, timber, 1.12, 'y')
  p.block(x - 2, 185, 85, 6, 8.2, timber, 1.36, 'x')
  if (plain) {
    for (let i = 0; i < 6; i++) p.block(x + 5 + i * 11.8, 0, 11.8, 185, 5.34, oak, .8, 'y')
    for (const y of [26, 142]) {
      p.block(x + 4, y, 49, 3.2, 7.2, 0x48453c, .7)
      for (const u of [8, 44]) p.oval(x + u, y + 1.5, 1.2, 1.2, 7.8, .91, 0x776b56, .34)
    }
  } else if (!modern) for (const a of [11, 43]) for (const [b, h] of [[13, 55], [79, 96]]) {
    p.block(x + a, b, 27, h, 5.7, timber, .79, 'y')
    p.block(x + a + 1.4, b + 1.4, 24.2, h - 2.8, 6.6, 0x947159, 1.23, 'y')
    p.block(x + a + 3, b + 3, 21, h - 6, 6.64, 0x70503a, .1, 'y')
    p.block(x + a + 4, b + 4, 19, h - 8, 7.95, timber, 1.61, 'y')
  }
  p.block(x + 69, 74, 4.2, 14, 7.2, 0x65533b, 1.1, '', .39)
  p.oval(x + 71, 84, 3.38, 3.6, 9, 3.42, brass, .84)
}

function wall(p, kind, other) {
  const plain = kind === 0, rich = kind === 1 || kind === 2, shop = kind === 4, modern = kind === 5
  const plaster = [0xb4a690, 0xd1c2a8, 0xb1b5a3, 0xc5b69d, 0xb5ac9f, 0xe1dfd8][kind]
  p.area(0, 0, 256, 256, (k, x, y) => {
    const uneven = noise(x * .036, y * .025), grain = noise(x * .22, y * .19)
    const a = x * .37 + .31 * uneven, b = y * .27 + .06 * grain
    const damask = rich || kind === 3 ? .047 * Math.cos(a + .64 * Math.cos(b)) +
      .079 * Math.sin(b + Math.cos(a * 2)) * Math.cos(2 * a) : 0
    p.put(k, .22 * uneven + .11 * grain, plaster, .913 + .091 * uneven + .09 * grain + damask)
  })
  if (plain || shop) {
    for (const x of [6, 123, 235]) p.block(x, 0, 11, 256, 3, dark, 1.15, 'y')
    p.block(0, 209, 256, 12, 3.2, oak, 1.17, 'x')
    p.area(16, 142, 220, 68, (k, x, y) => {
      const d = Math.abs(Math.abs(x - 126) + (y - 142) * .85 - 108)
      if (d < 5) p.put(k, 2.7 - Math.max(0, d - 4), oak, grain(y * 1.27, d))
    })
  } else if (!modern) {
    const colour = rich ? 0x745741 : 0x8e816e
    p.block(0, 0, 256, 70, .7, colour, 0, 'y')
    for (let x = 0; x < 256; x += 32) {
      p.block(x + 1.5, 6, 29, 59, 2, colour, 1.54, 'y')
      p.block(x + 4, 8, 24, 55, 3.2, rich ? 0x674e39 : 0x7d715f, 2.1, 'y')
    }
    p.block(0, 66, 256, 6.3, 3.75, colour, 1.41, 'x')
    p.block(0, 71, 256, 2.62, 4.8, rich ? 0x9b8056 : 0xa2967e, .82, 'x')
  }
  p.block(0, 0, 256, 8, 3.8, modern ? 0xbab5a8 : dark, .93, 'x')
  p.block(0, 244, 256, 12, 3.1, plain || shop ? dark : 0xc3b8a7, 2, 'x')
  if (!plain && !shop) for (const y of [243, 249, 253]) p.block(0, y, 256, 2.6, 4.3, porcelain, .86)
  if (!other) {
    door(p, plain ? 33 : 23, plain || shop, modern)
    if (rich || modern || kind === 3) picture(p, 140, 116, rich)
    else shelf(p, 142, 87, 80, false, kind)
  } else {
    shelf(p, 23, 86, 88, !plain && !shop, 32 + kind)
    if (kind >= 1 && kind <= 3) stove(p, 170, kind)
    else if (modern) picture(p, 150, 128, false)
    else {
      p.block(144, 158, 75, 4, 5, oak, .7, 'x')
      for (let i = 0; i < 5; i++) {
        const x = 151 + i * 14, y = 140 - draw(i, kind) * 32
        p.rod(x, 162, x + i - 2, y + 4, 1.74, 7, oak)
        p.block(x - 3, y, 8.5, 12, 9.1, 0x65625a, 1.4, '', .42)
      }
    }
  }
}

function horizontal(p, i) {
  if (i === 0 || i === 2) {
    for (let x = 0; x < 256; x += 16) {
      const c = draw(x, i) < .5 ? 0x957151 : 0x866447, split = 33 + draw(x, 27) * 190
      p.block(x, -1, 16, split + 1, 1, c, .95, 'y')
      p.block(x, split, 16, 257 - split, 1, c, .88, 'y')
    }
    if (i === 2) for (let y = 16; y < 256; y += 50) p.block(0, y, 256, 13, 14, dark, 1.55, 'x')
  } else if (i === 1) {
    for (let x = 0; x < 256; x += 32) for (let y = 0; y < 256; y += 32)
      p.block(x, y, 32, 32, 1, (x + y) % 64 ? 0x8a7b67 : 0x9d816c, 1.14)
  } else {
    p.area(0, 0, 256, 256, (k, x, y) => {
      const d = Math.min(x, y, 256 - x, 256 - y), r = Math.hypot(x - 128, y - 128)
      let h = .07 * noise(x * .19, y * .25)
      if (i === 3) {
        for (const b of [5, 9, 19]) h += 1.62 * Math.exp(-sq((d - b) * .75))
        if (r < 37) {
          const a = Math.atan2(y - 128, x - 128)
          h += 1.54 * Math.exp(-sq((r - 32) / 1.72)) + .84 * Math.exp(-sq((r - 27) / 1.5)) +
            2.46 * Math.exp(-sq((r - 17) / 7)) * (.5 + .5 * Math.cos(14 * a + .2 * r)) + 3.8 * Math.exp(-sq(r / 7))
        }
      }
      p.put(k, h, i === 3 ? 0xd7cfbf : 0xe1dfd8)
    })
  }
}

// A curved leaf or petal. Broadside blades show a central fold, others
// turn nearly edge-on. The stems and leaves actually occlude one another.
function blade(p, x, y, z, angle, length, width, colour, curl, petal) {
  const a = Math.cos(angle), b = Math.sin(angle), r = width + Math.abs(curl)
  p.area(x + Math.min(a * length, 0) - r, y + Math.min(b * length, 0) - r,
    Math.abs(a * length) + 2 * r, Math.abs(b * length) + 2 * r, (k, u, v) => {
      const t = ((u - x) * a + (v - y) * b) / length
      if (t <= 0 || t >= 1) return
      const arch = 4 * t * (1 - t)
      const w = width * (petal ? Math.sqrt(arch) * (.44 + .91 * t) : arch * (1.33 - .66 * t))
      const q = ((v - y) * a - (u - x) * b - arch * curl) / w
      if (Math.abs(q) > 1) return
      const ridge = (1 - Math.abs(q)) * arch
      const h = petal ? 2 * t + q * q * 1.4 : 2.9 * ridge + 1.5 * arch
      const l = .58 + .51 * t + .13 * q + (petal ? .22 * q * q : .077 * Math.cos(42 * t - 3 * q))
      p.put(k, z + h, colour, l, .053)
    })
}

function sill(p, i) {
  if (i === 2) {
    jar(p, 82, 5, 5, 40, 0xb9c4c0, 1)
    jar(p, 151, 3, 43, 35, 0xa57a5a, 2)
    jar(p, 196, 4, 63, 16, porcelain)
    return
  }
  const clay = i ? 0x747e78 : 0xaa7051, seed = i * 41
  p.turn(121, 3, 0, [[0, 36], [3, 38], [6, 37], [61, 50], [64, 54], [75, 55], [78, 53]], clay, i ? .41 : .075)
  p.oval(121, 79, 51, 7, 9, 1.3, 0x443329)
  p.area(63, 4, 116, 77, (k, u, v) => {
    if (p.colour[k] !== clay) return
    const h = v - 4.7 * sq((u - 121) / 55)
    p.value[k] *= .82 + .14 * noise(u * .16, v * .18) + .11 * noise(u * .65, v * .8) +
      .025 * Math.sin(v * 2.1) - .32 * Math.exp(-sq((h - 60) / 3.8)) - .3 * smooth((21 - v) / 16)
  })
  const greens = [0x52613a, 0x394b31, 0x6a764a, 0x738053, 0x475637]
  for (let j = 0; j < 42; j++) {
    const a = .17 + draw(j, seed + 1) * 2.7
    const m = 11 + draw(j, 12) * 65, x = 119 + m * Math.cos(a), y = 81 + m * Math.sin(a)
    const z = 10 + j * .92
    p.rod(117 + 30 * (draw(j, 8) - .5), 80, x, y, 1.13, z - 1, 0x495236)
    for (const dir of [-1, 1])
      blade(p, x, y, z, a + dir * (draw(j, seed + 9) * 1.45 + .22), 13 + draw(j, 51) * 21,
        3 + draw(j, 3) * 6, choose(greens, j, dir + seed), 5 * dir, false)
  }
  const petals = i ? [0xe8dec7, 0xd7cfba, 0xcbbca8] : [0xa44b44, 0xb06155, 0x8e3937, 0xbc6c5a]
  for (let j = 0; j < 8; j++) {
    const x = 46 + j * 21 + 11 * draw(j, seed), y = 126 + draw(j, 16 + seed) * 77
    p.rod(107 + 31 * draw(j, 33), 81, x, y, .97, 19 + 3 * j, 0x53603f)
    for (let s = 0; s < 7 + j % 4; s++) {
      const k = j * 10 + s, a = s * 2.4 + j, xx = x + s * 1.62 * Math.cos(a), yy = y + s * 1.2 * Math.sin(a)
      const r = 3 + 5.2 * draw(k, 57), z = 54 + 3 * j + .33 * s
      for (let t = 0; t < 5; t++) blade(p, xx, yy, z, a + t * 1.27, r * (.67 + .59 * draw(k, t)), r * .42,
        choose(petals, k, t), .4, true)
      p.oval(xx, yy, .99, .83, z + 1.4, .67, 0xc29758)
    }
  }
}

function curtain(p, i) {
  if (i === 4) {
    for (const x of [0, 196]) {
      p.block(x, 0, 60, 256, 1, dark)
      for (let y = -3; y < 256; y += 12) {
        p.block(x, y, 60, 10.1, 4, 0x8b7861, 1, 'x')
        p.block(x, y + 8, 60, 2.1, 5, 0xb8a489, .6, 'x')
      }
      p.block(x + (x ? 0 : 53), 0, 7, 256, 6, 0x746451, 1.4, 'y')
    }
    return
  }
  const net = i === 3, spread = [49, 88, 132, 132][i]
  for (const side of [0, 1]) {
    const sign = 1 - 2 * side
    p.area(side ? 256 - spread - 4 : 0, 0, spread + 4, 256, (k, u, y) => {
      const x = side ? 256 - u : u, h = y / 256, pull = i < 2 ? Math.sin(Math.PI * h ** .69) : 0
      const width = spread - pull * (i ? 23 : 27) + 1.5 * Math.sin(y / 46 + side)
      if (x > width || net && x > 128) return
      const q = x * spread / width
      const phase = q * .286 + .72 * Math.sin(q * .146 + side + h) +
        .64 * Math.cos(h * 4.6 + q * .084) + .39 * Math.sin(q * .46) * (1 - h)
      const fold = Math.cos(phase) + .21 * Math.sin(2 * phase - .4) + .14 * Math.cos(3 * phase)
      const seam = !net && (Math.abs(x - width + 3.2) < .7 || Math.abs(y - 7 - fold) < .82)
      const cord = !i && Math.abs(y - 87 - sign * (x - 9) * .19) < 2.7
      const fabric = 1 + .055 * (draw(k, 2) - .5) + .026 * Math.cos(2.85 * x + phase)
      const z = 6 + (net ? .83 : 2.7) * fold * (1 - pull * .54) + (cord ? 1.5 : 0)
      const l = fabric * (1 + (net ? .11 : .24) * fold - .32 * h ** 10) * (.76 + .24 * smooth(x / 8))
      p.put(k, z, seam ? 0xcac0a8 : cord ? 0xa7895e : 0xe9e5d9, l)
    })
  }
}

/** The paintings of every room, one plain array of bytes. The same options give the same bytes in a worker and on the page. */
export function paintPanels(options) {
  const light = lampStyle(options), bytes = size * size * 4, data = new Uint8Array(bytes * layers.count)
  const p = new Relief()
  for (let i = 0; i < layers.count; i++) {
    const table = i >= layers.furniture && i < layers.floor, cutout = table || i >= layers.curtain
    p.begin(cutout ? 2 : 1, table ? furnitureBox : undefined)
    if (i < layers.furniture) wall(p, i % roomKinds.length, i >= roomKinds.length)
    // The early houses share a trestle table and the two later ones share
    // turned legs. The workshop and modern room each have their own plate.
    else if (table) furniture(p, [0, 2, 4, 5][i - layers.furniture], light)
    else if (i < layers.curtain) horizontal(p, i - layers.floor)
    else if (i < layers.sill) curtain(p, i - layers.curtain)
    else sill(p, i - layers.sill)
    p.finish(data.subarray(i * bytes, (i + 1) * bytes), [lamp[0], table ? flames[light].y : lamp[1], table ? 48 : 122], table ? .55 : cutout ? .16 : .35)
  }
  return data
}
