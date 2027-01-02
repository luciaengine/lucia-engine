// Conifers with real boughs and needle sprays for the classic and the node renderer. Geometry and texture data are made on
// the CPU: no renderer, shader or DOM. Metres, y up, stem base at the origin.
import * as THREE from 'three'
import { build, stream } from './branching.js'
import {treeOptics} from './leaf-optics.js'

/**
 * `foot` is the bare share of the stem, `whorls` rings of boughs per metre, `pitch` the rise of the boughs at the foot and at
 * the top, `sag` how far they hang, `lift` how far their tips turn up again. `spray` gives length, width and drop of a spray,
 * `hang` the share of extra sprays below the bough, `crown` a rounded head and `wild` its irregular growth.
 */
export const coniferForms = {
  spruce: { height: 18, spread: 3.3, foot: 0.05, whorls: 2.5, boughs: 7, pitch: [-0.1, 0.75], sag: 0.34, lift: 0.2, taper: 0.78, spray: [0.82, 0.66, 0.42], from: 0.14, hang: 1, green: [0x34502c, 0x3f5d33, 0x2b4427], bark: [0x5a473a, 0x6a5444] },
  fir: { height: 20, spread: 3.2, foot: 0.08, whorls: 2.3, boughs: 7, pitch: [-0.05, 0.4], sag: 0.16, lift: 0.08, taper: 0.66, spray: [0.84, 0.76, 0.16], from: 0.1, hang: 0.6, green: [0x2f4d2f, 0x3b5a38, 0x28422b], bark: [0x77716a, 0x6c665e] },
  larch: { height: 19, spread: 2.9, foot: 0.13, whorls: 2.3, boughs: 6, pitch: [-0.12, 0.6], sag: 0.14, lift: 0.26, taper: 0.74, spray: [0.86, 0.56, 0.7], from: 0.16, hang: 1, green: [0x6d8c3f, 0x7c9a49, 0x5f7e38], bark: [0x74594a, 0x80685a] },
  pine: { height: 17, spread: 3.5, foot: 0.46, whorls: 2.1, boughs: 5, pitch: [0.05, 0.75], sag: 0.05, lift: 0.2, taper: 0, spray: [0.74, 0.95, -0.2], from: 0.5, hang: 1, crown: true, wild: 1, green: [0x476341, 0x557049, 0x3b5638], bark: [0x5d4d43, 0xa5663f] }
}
const needleForms = {
  spruce: { twigs: 0.075, spread: 0.92, reach: 0.44, needle: 0.036, step: 0.0085, lean: 0.95 },
  fir: { twigs: 0.105, spread: 1.0, reach: 0.46, needle: 0.05, step: 0.0095, lean: 1.2 },
  larch: { twigs: 0.11, spread: 0.8, reach: 0.44, needle: 0.05, tuft: 0.034 },
  pine: { twigs: 0.26, spread: 0.85, reach: 0.42, needle: 0.12, step: 0.015, lean: 0.72, from: 0.35 },
  tuft: { twigs: 0, needle: 0.44, step: 0.022, lean: 1.05, from: 0.45, width: 1.5, loose: 0.9, single: true }
}
const known = (form, set) => { if (!Object.hasOwn(set, form)) throw new RangeError('Unknown conifer form: ' + form) }

/**
 * Picture of one spray as `{ data, mipmaps, width, height }`, RGBA in linear light. It grows from the middle of the lower edge.
 * Colours are factors for the vertex colours. `tuft` is the brush of a single pine shoot. Smaller levels keep the coverage of the needles at `cutoff`.
 */
export function needlePixels(form = 'spruce', { size = 512, seed = 1, cutoff = 0.4 } = {}) {
  known(form, needleForms)
  if (!Number.isInteger(Math.log2(size)) || size < 32 || size > 2048) throw new RangeError('size must be a power of two from 32 to 2048')
  const f = needleForms[form], r = stream(seed * 977 + 3), alpha = new Float32Array(size * size), rgb = new Float32Array(size * size * 3).fill(0.8)
  const line = (x0, y0, x1, y1, w0, w1, tone) => {
    const X0 = x0 * size, Y0 = y0 * size, dx = (x1 - x0) * size, dy = (y1 - y0) * size, l2 = dx * dx + dy * dy || 1, w = Math.max(w0, w1) * size + 1
    for (let y = Math.max(0, Math.floor(Math.min(Y0, Y0 + dy) - w)); y <= Math.min(size - 1, Math.max(Y0, Y0 + dy) + w); y++) for (let x = Math.max(0, Math.floor(Math.min(X0, X0 + dx) - w)); x <= Math.min(size - 1, Math.max(X0, X0 + dx) + w); x++) {
      const t = Math.min(1, Math.max(0, ((x + 0.5 - X0) * dx + (y + 0.5 - Y0) * dy) / l2)), a = Math.min(1, Math.max(0, (w0 + (w1 - w0) * t) * size - Math.hypot(x + 0.5 - X0 - dx * t, y + 0.5 - Y0 - dy * t) + 0.5)), k = y * size + x
      if (a <= 0) continue
      alpha[k] = Math.max(alpha[k], a)
      if (a > 0.35) for (let c = 0; c < 3; c++) rgb[k * 3 + c] = tone[c]
    }
  }
  const wood = [1.5, 0.92, 0.72], shoot = (x, y, angle, length, girth, order) => {
    const sin = Math.sin(angle), cos = Math.cos(angle)
    if (order < 1 && f.twigs) for (let d = f.twigs * 0.8, s = 1; d < length * 0.94; d += f.twigs / 2, s = -s) shoot(x + sin * d, y + cos * d, angle + s * f.spread * r.range(0.86, 1.12), f.reach * (1 - d / length) ** 0.75 * r.range(0.8, 1.05) + 0.03, girth * 0.6, order + 1)
    line(x, y, x + sin * length, y + cos * length, girth, girth * 0.5, wood)
    const needle = (d, s, lean, k = 1) => {
      const a = angle + s * lean * (f.loose ? r.range(1 - f.loose, 1 + f.loose * 0.6) : r.range(0.85, 1.15)), l = f.needle * r.range(0.8, 1.15) * k * Math.min(1, 0.45 + (length - d) * 9), px = x + sin * d, py = y + cos * d, g = r.range(0.72, 1.12) * (d > length * 0.72 ? 1.3 : 1)
      line(px, py, px + Math.sin(a) * l, py + Math.cos(a) * l, 0.0026 * (f.width ?? 1), 0.0012 * (f.width ?? 1), [g * (d > length * 0.72 ? 1.12 : 1), g, g * 0.86])
    }
    if (f.tuft) for (let d = order ? 0.02 : 0.05; d <= length; d += f.tuft) { const n = 11; for (let i = 0; i < n; i++) needle(Math.min(d, length), 1, (i / n * 2 - 1) * 2.5, 0.85) }
    else for (let d = length * (f.from ?? 0); d <= length; d += f.step) for (const s of [-1, 1]) needle(d, s, f.lean * (1 - 0.55 * Math.max(0, d / length - 0.8) * 5 * 0.8))
  }
  shoot(0.5, 0, 0, f.single ? 0.7 : 0.93, f.single ? 0.011 : 0.0052, 0)
  const share = (a, k) => { let n = 0; for (const v of a) if (v * k > cutoff) n++; return n / a.length }, goal = share(alpha, 1)
  const pack = (a, c, k) => { const out = new Uint8Array(a.length * 4); for (let i = 0; i < a.length; i++) { for (let j = 0; j < 3; j++) out[i * 4 + j] = Math.min(255, c[i * 3 + j] * 127.5); out[i * 4 + 3] = Math.min(255, a[i] * k * 255) } return out }
  const mipmaps = [{ data: pack(alpha, rgb, 1), width: size, height: size }]
  for (let n = size / 2, a = alpha, c = rgb; n >= 1; n /= 2) {
    const b = new Float32Array(n * n), e = new Float32Array(n * n * 3), m = n * 2
    for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) { let s = 0; for (const [p, q] of [[0, 0], [1, 0], [0, 1], [1, 1]]) { const i = (y * 2 + q) * m + x * 2 + p, w = a[i] + 0.001; s += w; b[y * n + x] += a[i] / 4; for (let j = 0; j < 3; j++) e[(y * n + x) * 3 + j] += c[i * 3 + j] * w } for (let j = 0; j < 3; j++) e[(y * n + x) * 3 + j] /= s }
    let lo = 0.5, hi = 12; for (let i = 0; i < 14; i++) { const k = (lo + hi) / 2; if (share(b, k) < goal) lo = k; else hi = k }
    mipmaps.push({ data: pack(b, e, (lo + hi) / 2), width: n, height: n }); a = b; c = e
  }
  return { data: mipmaps[0].data, mipmaps, width: size, height: size }
}
/** The same as a texture. Use it as `map` with `alphaTest` at the same cutoff, both sides and a colour of `0xffffff` times 2. */
export function createNeedleTexture(form, options) {
  const p = needlePixels(form, options), t = new THREE.DataTexture(p.data, p.width, p.height, THREE.RGBAFormat)
  t.mipmaps = p.mipmaps; t.generateMipmaps = false; t.minFilter = THREE.LinearMipmapLinearFilter; t.magFilter = THREE.LinearFilter; t.anisotropy = 4; t.needsUpdate = true
  return t
}

const levels = { full: { ring: 1, bough: 1, step: 1, size: 1, bend: 2, sides: 5 }, mid: { ring: 0.78, bough: 0.86, step: 1.8, size: 1.5, bend: 1, sides: 3 }, low: { ring: 0.62, bough: 0.72, step: 4, size: 2.7, bend: 1, sides: 0 } }
/**
 * Grows one conifer. Returns `{ wood, leaves }`, two geometries with vertex colours; `leaves` carries texture coordinates for
 * `createNeedleTexture`. `detail` is `full` next to the viewer, `mid` from about 14 m or `low` from about 45 m.
 */
export function growNeedleTree(form = 'spruce', { seed = 1, height, spread, detail = 'full', form: changes } = {}) {
  if (typeof form === 'string') known(form, coniferForms)
  if (!Object.hasOwn(levels, detail)) throw new RangeError('Unknown conifer detail: ' + detail)
  const f = { ...(typeof form === 'string' ? coniferForms[form] : form), ...changes }, H = height ?? f.height, R = spread ?? f.spread * H / f.height, lv = levels[detail], r = stream(seed * 4793 + 11)
  for (const [k, v] of Object.entries({ height: H, spread: R })) if (!(v > 0) || !Number.isFinite(v)) throw new RangeError(k + ' must be more than zero')
  const V = (x = 0, y = 0, z = 0) => new THREE.Vector3(x, y, z), wood = { p: [], n: [], u: [], c: [] }, leaf = { p: [], n: [], u: [], c: [] }, tones = f.green.map(g => new THREE.Color(g)), bark = f.bark.map(g => new THREE.Color(g))
  const mix = (a, b, t) => a + (b - a) * t, girth = H * 0.0118
  // The stem wanders a little. Boughs leave from its axis.
  const sway = [r.range(-1, 1), r.range(-1, 1), r() * 6], stem = t => V(sway[0] * H * 0.006 * Math.sin(t * 5 + sway[2]) * t, H * t, sway[1] * H * 0.006 * Math.sin(t * 4 + sway[2] * 2) * t), thick = t => girth * (1 - t) ** 0.9 * (1 + 0.5 * Math.exp(-t * H * 1.8)) + 0.006
  const tube = (at, radius, steps, sides, tone) => {
    const ring = Array.from({ length: steps + 1 }, (_, i) => { const p = at(i / steps), y = at(Math.min(1, i / steps + 0.01)).sub(at(Math.max(0, i / steps - 0.01))).normalize(), x = V(Math.abs(y.y) > 0.8 ? 1 : 0, Math.abs(y.y) > 0.8 ? 0 : 1, 0).cross(y).normalize(), z = V().crossVectors(x, y), q = radius(i / steps); return Array.from({ length: sides + 1 }, (_, k) => { const a = k / sides * 6.2832, n = V().addScaledVector(x, Math.cos(a)).addScaledVector(z, Math.sin(a)); return [p.clone().addScaledVector(n, q), n, k / sides, i / steps] }) })
    for (let i = 0; i < steps; i++) for (let k = 0; k < sides; k++) for (const [a, b] of [[0, 0], [1, 1], [1, 0], [0, 0], [0, 1], [1, 1]]) { const [p, n, u, v] = ring[i + a][k + b], c = tone(v, u); wood.p.push(p.x, p.y, p.z); wood.n.push(n.x, n.y, n.z); wood.u.push(u, v); wood.c.push(c.r, c.g, c.b) }
  }
  const trunkTone = v => bark[0].clone().lerp(bark[1], Math.min(1, Math.max(0, (v - 0.25) * 2.4))).multiplyScalar(0.82 + 0.3 * r())
  tube(t => stem(t).setY(H * t - (t ? 0 : 0.15)), thick, detail === 'full' ? 22 : detail === 'mid' ? 8 : 3, detail === 'full' ? 11 : detail === 'mid' ? 6 : 4, trunkTone)
  const Y = V(), X = V(), Z = V(), n = V(), c = new THREE.Color()
  /** A bent card: `o` base, `d` direction, `side` its width, `drop` how far the tip hangs. */
  const spray = (o, d, side, l, w, drop, out, tone, dark) => {
    const steps = lv.bend; Y.copy(d); X.copy(side).addScaledVector(d, -side.dot(d)).normalize(); Z.crossVectors(X, Y); if (Z.y < 0) Z.negate()
    n.copy(out).multiplyScalar(0.62).addScaledVector(Z, 0.55); n.y += 0.32; n.normalize()
    const at = (u, v) => { const e = v * l; return [o.x + Y.x * e + X.x * (u - 0.5) * w, o.y + Y.y * e + X.y * (u - 0.5) * w - drop * l * v * v, o.z + Y.z * e + X.z * (u - 0.5) * w] }
    for (let i = 0; i < steps; i++) for (const [u, k] of [[0, 0], [1, 0], [1, 1], [0, 0], [1, 1], [0, 1]]) { const v = (i + k) / steps, g = dark + (1 - dark) * v; leaf.p.push(...at(u, v)); leaf.n.push(n.x, n.y, n.z); leaf.u.push(u, v); leaf.c.push(tone.r * g, tone.g * g, tone.b * g) }
  }
  const rings = Math.max(4, Math.round(H * (1 - f.foot) * f.whorls * lv.ring)), [SL, SW, SD] = f.spray, wide = lv.size
  for (let w = 0; w < rings; w++) {
    const wild = f.wild ?? 0, t = Math.min(1, Math.max(0, (w + r.range(-0.35, 0.35) * (1 + wild)) / (rings - 1))), y = f.foot + ((f.crown ? 0.86 : 0.985) - f.foot) * t, turn = r() * 6.28
    const reach = R * (f.crown ? Math.sqrt(Math.max(0.02, 1 - ((t - 0.36) / 0.68) ** 2)) : (1 - t) ** f.taper * (0.72 + 0.28 * Math.min(1, t * 7)) + 0.03) * r.range(0.82, 1.12), count = Math.max(3, Math.round(f.boughs * lv.bough * (f.crown ? r.range(0.6, 1.1) : 1)))
    for (let i = 0; i < count; i++) {
      const a = turn + (i + r.range(-0.28, 0.28)) / count * 6.2832, out = V(Math.cos(a), 0, Math.sin(a)), over = V(-out.z, 0, out.x), l = reach * r.range(0.72 - 0.34 * wild, 1.14), pitch = mix(...f.pitch, t ** 1.3) + r.range(-0.1, 0.1) * (1 + 2.6 * wild), bow = r.range(-0.12, 0.12) * (1 + 2.5 * wild), base = stem(y)
      const bough = u => base.clone().addScaledVector(out, l * u * Math.cos(pitch)).addScaledVector(over, l * bow * u * u).setY(base.y + l * (Math.sin(pitch) * u - f.sag * (1 - t * 0.7) * Math.sin(u * 2.4) + f.lift * u ** 3))
      const thin = Math.min(thick(y) * 0.5, 0.012 + l * 0.0085)
      if (lv.sides) tube(bough, u => thin * (1 - 0.82 * u), detail === 'full' ? 5 : 2, lv.sides, () => bark[1].clone().multiplyScalar(0.62))
      c.copy(r.pick(tones)).multiplyScalar(r.range(0.82, 1.18))
      const step = Math.max(0.1, SL * 0.27) * lv.step, places = Math.max(1, Math.ceil(l * (1 - f.from) / step))
      for (let p = 0; p < places; p++) {
        const u = f.from + (1 - f.from) * (p + r.range(0.1, 0.7)) / places, o = bough(u), d = bough(Math.min(1, u + 0.04)).sub(bough(u - 0.04)).normalize(), dark = f.crown ? 0.72 : 0.34 + 0.4 * u, room = Math.min(1, 0.52 + l * 0.42)
        for (const s of [-1, 1]) {
          const len = SL * wide * room * r.range(0.75, 1.15) * (f.crown ? 1 : 1.12 - 0.42 * u), dir = d.clone().multiplyScalar(0.72).addScaledVector(over, s * r.range(0.55, 0.95)); dir.y += r.range(-0.18, 0.14) + (f.crown ? 0.35 : 0); dir.normalize()
          spray(o, dir, V().crossVectors(dir, V(0, 1, 0)).addScaledVector(V(0, 1, 0), s * r.range(-0.55, 0.35)), len, len * SW, SD * r.range(0.6, 1.2), out, c, dark)
        }
        if ((detail !== 'low' || f.crown) && r() < f.hang) { // hanging sprays of spruce and larch, upright ones of a pine
          const len = SL * (f.crown ? wide ** 0.5 : wide) * room * r.range(0.6, 0.95), dir = f.crown ? d.clone().multiplyScalar(0.5).add(V(r.range(-0.4, 0.4), 1, r.range(-0.4, 0.4))).normalize() : d.clone().multiplyScalar(0.55).add(V(0, -1, 0)).addScaledVector(over, r.range(-0.3, 0.3)).normalize()
          spray(o, dir, f.crown ? over : d.clone(), len, len * SW, 0, out, c, dark * 0.85)
        }
      }
      const tip = bough(0.93), d = bough(1).sub(bough(0.9)).normalize(), len = SL * wide * Math.min(1, 0.55 + l * 0.35)
      spray(tip, d, over, len, len * SW * 0.9, SD * 0.4, out, c, 0.85)
    }
  }
  // leader
  for (let i = 0; i < 3; i++) { const a = i * 1.05; c.copy(tones[1]); spray(stem(0.965), V(0, 1, 0), V(Math.cos(a), 0, Math.sin(a)), H * 0.035 + 0.25, 0.2 * wide ** 0.5, 0, V(0, 1, 0), c, 0.9) }
  return treeOptics({ wood: build(wood.p, wood.n, wood.u, wood.c), leaves: build(leaf.p, leaf.n, leaf.u, leaf.c) },typeof form==='string'?form:'needle')
}

/**
 * Needle brushes for the shoots of any tree, for crowns that come from elsewhere. `shoots` is a list of
 * `{ position: [x, y, z], quaternion: [x, y, z, w], size: [width, length], color }`: the base, +Y to the tip, metres, an optional `[r, g, b]`.
 * `rise` turns the shoots up to the light. A brush is made of `planes` crossed cards around its shoot and takes `createNeedleTexture('tuft')`. `shootIndex` in `userData`
 * names the shoot of every six points, so that a host can hand over its own attributes such as wind weights.
 */
export function growNeedleTufts(shoots, { seed = 1, planes = 3, keep = 1, scale = 1, rise = 0, color = 0x476341 } = {}) {
  if (!Array.isArray(shoots)) throw new TypeError('shoots must be a list')
  if (!Number.isInteger(planes) || planes < 1 || planes > 6) throw new RangeError('planes must be a whole number from 1 to 6')
  if (!(keep > 0 && keep <= 1)) throw new RangeError('keep must be more than 0 and at most 1')
  if (!(scale > 0) || !Number.isFinite(scale)) throw new RangeError('scale must be more than zero')
  if (!(rise >= 0 && rise <= 1)) throw new RangeError('rise must be from 0 to 1')
  const r = stream(seed * 6151 + 29), turnUp = new THREE.Quaternion(), aim = new THREE.Vector3(), leaf = { p: [], n: [], u: [], c: [] }, index = [], V = () => new THREE.Vector3(), o = V(), y = V(), x = V(), z = V(), side = V(), face = V(), n = V(), q = new THREE.Quaternion(), base = new THREE.Color(color)
  shoots.forEach((shoot, i) => {
    const pick = r(), turn = r() * Math.PI, tone = r.range(0.8, 1.2), warm = r.range(0.94, 1.08); if (pick >= keep) return
    o.fromArray(shoot.position); q.fromArray(shoot.quaternion); y.set(0, 1, 0).applyQuaternion(q)
    if (rise) { aim.set(r.range(-0.7, 0.7), 1, r.range(-0.7, 0.7)).normalize().lerp(y, 1 - rise * r.range(0.4, 1)).normalize(); q.premultiply(turnUp.setFromUnitVectors(y, aim)); y.copy(aim) }
    x.set(1, 0, 0).applyQuaternion(q); z.set(0, 0, 1).applyQuaternion(q)
    const [w, l] = shoot.size, width = w * scale, length = l * scale, c = shoot.color ?? [base.r, base.g, base.b]
    for (let k = 0; k < planes; k++) {
      const a = turn + k / planes * Math.PI; side.copy(x).multiplyScalar(Math.cos(a)).addScaledVector(z, Math.sin(a)); face.crossVectors(side, y)
      for (const [u, v] of [[0, 0], [1, 0], [1, 1], [0, 0], [1, 1], [0, 1]]) {
        const e = (u - 0.5) * width, g = tone * (0.62 + 0.38 * v)
        leaf.p.push(o.x + side.x * e + y.x * v * length, o.y + side.y * e + y.y * v * length, o.z + side.z * e + y.z * v * length)
        // rounded like the brush: outwards at the rims, forwards at the tip
        n.copy(side).multiplyScalar((u - 0.5) * 1.3).addScaledVector(y, 0.25 + 0.4 * v).addScaledVector(face, 0.35); n.y += 0.35; n.normalize()
        leaf.n.push(n.x, n.y, n.z); leaf.u.push(u, v); leaf.c.push(c[0] * g * warm, c[1] * g, c[2] * g * (2 - warm))
      }
      index.push(i)
    }
  })
  const g = build(leaf.p, leaf.n, leaf.u, leaf.c); g.userData.shootIndex = index; g.userData.species='needle'; return g
}
