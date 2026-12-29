import { BufferGeometry, Float32BufferAttribute } from 'three'

const random = seed => () => {
  seed = (seed + 0x6d2b79f5) | 0
  let t = Math.imul(seed ^ (seed >>> 15), 1 | seed)
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296
}
const range = (v, name, low = 0) => {
  if (!Array.isArray(v) || v.length !== 2 || !v.every(Number.isFinite) || !(v[0] > low) || v[1] < v[0]) throw new RangeError(`${name} is a range [min, max]`)
  return v
}
const GREY = [[.2, .175, .145], [.26, .225, .175], [.15, .14, .13], [.3, .24, .17]]

/**
 * Quarry stones laid on a wall face. Each stone is a low, slightly domed slab with worn edges in rough courses.
 * The mortar behind them is the wall itself. Works on every wall map, flat or round.
 */
export class StoneFacing {
  constructor() { this.position = []; this.normal = []; this.color = []; this.count = 0 }

  /** Lays stones between u0..u1 and v0..v1 and returns how many. */
  lay(map, { u = [0, map.length], v, openings = [], inside = () => true, course = [.07, .17], length = [.14, .5], fill = [.6, .85], keep = .95, proud = [.012, .04], rough = 0, colors = GREY, seed = 1 } = {}) {
    range(course, 'course'); range(length, 'length'); range(fill, 'fill'); range(proud, 'proud')
    if (![u, v].every(q => Array.isArray(q) && q.length === 2 && q.every(Number.isFinite))) throw new RangeError('A facing needs u and v as [from, to]')
    if (fill[1] > 1.2 || !(keep >= 0 && keep <= 1)) throw new RangeError('keep is a share up to 1, fill at most 1.2')
    if (!(rough >= 0 && rough <= 1)) throw new RangeError('rough is a share up to 1')
    if (!colors.length) throw new RangeError('A facing needs a colour')
    const r = random(seed), pick = ([a, b]) => a + (b - a) * r(), before = this.count
    const [u0, u1] = u, [v0, v1] = v, holes = openings.map(o => [o.u - o.w / 2, o.u + o.w / 2, o.v, o.v + o.h])
    for (let y = v0; y < v1;) {
      const h = pick(course), wave = r() * 9
      for (let s = u0 - r() * length[0]; s < u1;) {
        const l = length[0] + (length[1] - length[0]) * r() ** 1.7, gap = .012 + r() * .03 + (1 - fill[1]) * .08
        let a = s, c = s + l
        s = c + gap
        if (r() > keep) continue
        const k = pick(fill) * h, m = y + h / 2 + Math.sin(a * .7 + wave) * h * .25 + (r() - .5) * (h - k) * .8
        a = Math.max(a, u0 + .01); c = Math.min(c, u1 - .01)
        // Stones are cut at an opening, not left out.
        for (const [p, q, e, f] of holes) if (m + k / 2 > e && m - k / 2 < f && c > p && a < q) { if (a < p) c = p - .01; else if (c > q) a = q + .01; else c = a }
        if (c - a < .06) continue
        if (![[a, m - k / 2], [c, m - k / 2], [c, m + k / 2], [a, m + k / 2]].every(q => inside(q[0], q[1]))) continue
        const d = pick(proud), tone = colors[Math.floor(r() * colors.length)]
        if (rough) this.loose(map, (a + c) / 2, m, (c - a) / 2, k / 2, d, tone, r, { rough, holes, v, inside, phase: seed * 1.7 })
        else this.stone(map, (a + c) / 2, m, (c - a) / 2, k / 2, d, tone, r)
      }
      y += h
    }
    return this.count - before
  }

  // A stone that does not keep to its course: courses rise and sink, tall stones are often two thin ones, some are flatter.
  // The shift fades out beside openings and at the ends of the field.
  loose(map, u, m, w, h, d, tone, r, { rough, holes, v, inside, phase }) {
    let free = Math.min(m - h - v[0], v[1] - m - h)
    for (const [p, q, e, f] of holes) free = Math.min(free, Math.max(p - u - w, u - w - q, e - m - h, m - h - f))
    const shift = Math.max(0, Math.min(1, free / .2)) * rough * (.045 * Math.sin(u * 1.9 + m * .8 + phase) + .026 * Math.sin(u * 4.7 - m * 2.3 + phase * 2) + (r() - .5) * .02)
    const y = [-w, w].every(x => [-h, h].every(z => inside(u + x, m + shift + z))) ? m + shift : m
    if (h > .036 && r() < .36 * rough) {
      const low = h * (.3 + r() * .3), rest = h - low - .005, up = r() < .5 ? 1 : -1, slip = () => (r() - .5) * w * .08
      this.stone(map, u + slip(), y + up * (h - low), w * .92, low, d * (.7 + r() * .6), tone, r)
      this.stone(map, u + slip(), y - up * (h - rest), w * (.7 + r() * .22), rest, d * (.7 + r() * .6), tone.map(c => c * (.78 + r() * .06)), r)
    } else this.stone(map, u, y, w, h * (1 - rough * (.22 - r() * .24)), d, tone, r)
  }

  /** One stone around u, v with half width w, half height h and projection d. */
  stone(map, u, v, w, h, d, tone, r = random(1)) {
    const N = map.normal(u), U = map.tangent(u), V = [0, 1, 0], n = 8
    // Wall maps may run to the left seen from outside. The faces look outwards either way.
    const right = N[0] * -U[2] + N[2] * U[0] > 0
    const turn = r() * .5 - .25, rim = [], top = [], shade = .8 + r() * .4, tilt = (r() - .5) * .12, bevel = Math.min(.02, h * .45)
    for (let i = 0; i < n; i++) { // blocky outline with broken corners, two points at each that never swap places
      const q = i >> 1, e = i & 1, sx = q === 0 || q === 3 ? 1 : -1, sy = q < 2 ? 1 : -1, along = (q % 2 === 0) === (e === 1), cut = .1 + r() ** 1.5 * .85
      const x = sx * w * (along ? 1 - Math.min(.7, Math.max(.06, cut * h / w)) : 1 - r() * .05), y = sy * h * (along ? 1 - r() * .24 : 1 - Math.max(.26, cut)) + x * tilt * (h / w) + turn * h * (x / w) * .6
      rim.push([x, y]); top.push([x * Math.max(.3, 1 - bevel / w), y * Math.max(.3, 1 - bevel / h)])
    }
    const at = (q, o) => map(u + q[0], v + q[1], -o), out = top.map(() => d * (.72 + r() * .4))
    const side = q => {
      const g = Math.hypot(q[0] / w, q[1] / h) || 1, a = q[0] / w / g * .75, c = q[1] / h / g * .75, m = Math.hypot(1, a, c)
      return N.map((x, i) => (x + U[i] * a + V[i] * c) / m)
    }
    const flat = N.map((x, i) => x + U[i] * (r() - .5) * .25 + V[i] * (r() - .5) * .25)
    const put = (p, m, f) => { this.position.push(...p); this.normal.push(...m); this.color.push(tone[0] * shade * f, tone[1] * shade * f, tone[2] * shade * f) }
    const face = (a, b, c) => { put(...a); put(...(right ? b : c)); put(...(right ? c : b)) }
    const middle = at([0, 0], d * 1.08)
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n, na = side(rim[i]), nb = side(rim[j]), a = at(rim[i], -.004), b = at(rim[j], -.004), e = at(top[i], out[i]), f = at(top[j], out[j])
      face([a, na, .62], [b, nb, .62], [f, nb, 1])
      face([a, na, .62], [f, nb, 1], [e, na, 1])
      face([middle, flat, 1], [e, flat, 1], [f, flat, 1])
    }
    this.count++
  }

  /** Position, normal and vertex colour, 24 triangles per stone. */
  geometry() {
    const g = new BufferGeometry()
    for (const key of ['position', 'normal', 'color']) g.setAttribute(key, new Float32BufferAttribute(this[key], 3))
    return g
  }
}
