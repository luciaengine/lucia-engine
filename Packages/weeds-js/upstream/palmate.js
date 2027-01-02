// Hand-shaped leaves for crowns that come from elsewhere: horse chestnut, buckeye, kapok. Geometry and texture data are made
// on the CPU: no renderer, shader or DOM. Metres, y up.
import * as THREE from 'three'
import { build, stream } from './branching.js'
import {leafTransmittance,patchLeafShader} from './transmission.js'

const need = (ok, text) => { if (!ok) throw new RangeError(text) }, sat = x => Math.min(1, Math.max(0, x))
/** Height of the point where the leaflets meet, as part of the card. Below it runs the stalk. */
const HUB = 0.36

/**
 * Picture of two leaves side by side as `{ data, mipmaps, width, height }`, RGBA in linear light, `width = 2 * height`. The left one
 * has `leaflets` leaflets, the right one two less. `widest` is the place of the greatest width along a leaflet, `breadth` its
 * width as part of its length, `teeth` the depth of the saw edge. Colours are factors for the vertex colours. Smaller levels
 * keep the coverage of the blades at `cutoff`.
 */
export function palmatePixels({ size = 512, seed = 1, leaflets = 7, widest = 0.68, breadth = 0.38, teeth = 0.035, cutoff = 0.42 } = {}) {
  need(Number.isInteger(Math.log2(size)) && size >= 32 && size <= 1024, 'size must be a power of two from 32 to 1024')
  need(Number.isInteger(leaflets) && leaflets >= 5 && leaflets <= 9 && leaflets % 2, 'leaflets must be 5, 7 or 9')
  need(widest >= 0.3 && widest <= 0.8, 'widest must be from 0.3 to 0.8'); need(breadth >= 0.1 && breadth <= 0.7, 'breadth must be from 0.1 to 0.7'); need(teeth >= 0 && teeth <= 0.2, 'teeth must be from 0 to 0.2')
  const W = size * 2, alpha = new Float32Array(W * size), rgb = new Float32Array(W * size * 3).fill(0.8), r = stream(seed * 613 + 7)
  // Narrow wedge at the foot, broad shoulder, then a short point.
  const half = t => t <= 0 || t >= 1 ? 0 : t < widest ? Math.sin(t / widest * Math.PI / 2) ** 1.35 : 0.93 * Math.max(1 - ((t - widest) / (1 - widest)) ** 1.9, 0) + 0.07 * (1 - t) / (1 - widest)
  for (const leaf of [0, 1]) {
    const n = leaflets - leaf * 2, side = (n - 1) / 2, fan = side > 3 ? 2.25 : side > 2 ? 2.08 : 1.42, ox = leaf + 0.5
    const parts = Array.from({ length: n }, (_, i) => { const k = i - side, q = Math.abs(k) / side; return { q, a: k / side * fan + r.range(-0.05, 0.05), l: 0.61 * (1 - 0.42 * q ** 1.7) * r.range(0.95, 1.03), tone: r.range(0.9, 1.08), bend: r.range(-0.07, 0.07) } }).sort((a, b) => b.q - a.q)
    for (let j = 1; j < size - 1; j++) for (let i = 1; i < size - 1; i++) {
      const k = j * W + i + leaf * size, x = (i + 0.5) / size + leaf - ox, y = (j + 0.5) / size - HUB
      if (y < 0) { const a = sat((0.011 - 0.004 * j / size / HUB - Math.abs(x)) * size + 0.5); if (a > 0) { alpha[k] = a; rgb.set([1.25, 1.2, 0.8], k * 3) } }
      for (const p of parts) {   // the middle leaflet lies on top
        const s = Math.sin(p.a), c = Math.cos(p.a), t = (x * s + y * c) / p.l; if (t <= 0 || t >= 1) continue
        const v = (x * c - y * s) / p.l - p.bend * t * t, vein = t * 17 - Math.abs(v) * 13, edge = breadth / 2 * half(t) * (1 + teeth * (1 - 2 * (vein * 1.5 - Math.floor(vein * 1.5)))), a = sat((edge - Math.abs(v)) * p.l * size + 0.5)
        if (a <= alpha[k] * 0.3 || a <= 0) continue
        const e = Math.abs(v) / (edge + 1e-4), rib = Math.exp(-(((Math.abs(v) * p.l * size) / (1 + size * 0.0055 * (1 - t))) ** 2)), wave = Math.abs(vein - Math.round(vein)) * 2, line = Math.exp(-((wave * 5) ** 2)) * (1 - 0.5 * e)
        // Between the side veins the blade bulges, its two halves lean apart.
        const g = p.tone * (0.8 + 0.12 * t + 0.13 * wave * (1 - 0.4 * e) + (v > 0 ? 0.075 : -0.075) - 0.1 * e ** 6) + 0.1 * line + 0.42 * rib
        alpha[k] = Math.max(alpha[k], a); rgb.set([g * (1 + 0.12 * rib), g, g * (0.95 - 0.12 * rib)], k * 3)
      }
    }
  }
  const share = (a, k) => { let n = 0; for (const v of a) if (v * k > cutoff) n++; return n / a.length }, goal = share(alpha, 1)
  const pack = (a, c, k) => { const out = new Uint8Array(a.length * 4); for (let i = 0; i < a.length; i++) { for (let j = 0; j < 3; j++) out[i * 4 + j] = Math.min(255, c[i * 3 + j] * 127.5); out[i * 4 + 3] = Math.min(255, a[i] * k * 255) } return out }
  const mipmaps = [{ data: pack(alpha, rgb, 1), width: W, height: size }]
  for (let w = size, h = size / 2, a = alpha, c = rgb; ; w = Math.max(1, w / 2), h = Math.max(1, h / 2)) {
    const b = new Float32Array(w * h), e = new Float32Array(w * h * 3), m = mipmaps.at(-1), tall = m.height / h
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { let s = 0; for (let q = 0; q < tall; q++) for (const p of [0, 1]) { const i = (y * tall + q) * m.width + x * 2 + p, f = a[i] + 0.001; s += f; b[y * w + x] += a[i] / 2 / tall; for (let j = 0; j < 3; j++) e[(y * w + x) * 3 + j] += c[i * 3 + j] * f } for (let j = 0; j < 3; j++) e[(y * w + x) * 3 + j] /= s }
    let lo = 0.5, hi = 12; for (let i = 0; i < 14; i++) { const k = (lo + hi) / 2; if (share(b, k) < goal) lo = k; else hi = k }
    mipmaps.push({ data: pack(b, e, (lo + hi) / 2), width: w, height: h }); a = b; c = e; if (w === 1) break
  }
  return { data: mipmaps[0].data, mipmaps, width: W, height: size }
}
/** The same as a texture. Use it as `map` with `alphaTest` at the same cutoff, both sides and a colour of `0xffffff` times 2. */
export function createPalmateTexture(options) {
  const p = palmatePixels(options), t = new THREE.DataTexture(p.data, p.width, p.height, THREE.RGBAFormat)
  t.mipmaps = p.mipmaps; t.generateMipmaps = false; t.minFilter = THREE.LinearMipmapLinearFilter; t.magFilter = THREE.LinearFilter; t.anisotropy = 4; t.needsUpdate = true
  return t
}

const sky = [[0, 1, 0]]; for (const [y, n] of [[0.72, 5], [0.3, 7], [-0.25, 5]]) for (let i = 0; i < n; i++) { const a = (i + y) / n * Math.PI * 2, q = Math.sqrt(1 - y * y); sky.push([Math.cos(a) * q, y, Math.sin(a) * q]) }
/**
 * How much sky every shoot of a crown sees, from 0 to 1, and the direction from which most of it comes. Leaves shade each other
 * by their real area, so that gaps between the boughs go dark by themselves. Returns `[{ open, toward: [x, y, z] }]`.
 */
export function crownLight(shoots, { cell = 0.55, reach = 5, block = 0.5 } = {}) {
  need(Number.isFinite(cell) && cell > 0 && Number.isFinite(reach) && reach > cell && Number.isFinite(block) && block >= 0, 'cell, reach and block must be finite, reach more than one cell')
  const cells = new Map(), key = (x, y, z) => ((Math.round(x / cell) + 512) * 1024 + Math.round(y / cell) + 512) * 1024 + Math.round(z / cell) + 512
  for (const { position: [x, y, z], size: [w, l] } of shoots) { const k = key(x, y, z); cells.set(k, (cells.get(k) ?? 0) + w * l * 0.55 / cell ** 3) }
  const seen = new Map(), steps = Math.floor(reach / cell)
  return shoots.map(({ position: [x, y, z] }) => {
    const f = cell / 2, id = key(x * 2, y * 2, z * 2); let hit = seen.get(id); if (hit) return hit   // neighbours share their light
    const to = [0, 0, 0]; let sum = 0, all = 0
    for (const [a, b, c] of sky) { let area = 0; for (let i = 1; i <= steps; i++) area += cells.get(key(x + a * i * cell, y + b * i * cell, z + c * i * cell)) ?? 0; const t = Math.exp(-block * area * cell), w = b > 0 ? 0.5 + b : 0.25; sum += t * w; all += w; to[0] += a * t * w; to[1] += b * t * w; to[2] += c * t * w }
    const l = Math.hypot(...to) || 1; hit = { open: sum / all, toward: to.map(v => v / l) }; seen.set(id, hit); return hit
  })
}

/**
 * Hand-shaped leaves on the shoots of any crown, for `createPalmateTexture`. A shoot is `{ position, quaternion, size: [width,
 * length], color }`, its base at the position and +y towards its tip. `keep` is the share of leaves that is drawn, always a part of
 * the same choice, `scale` their size, `face` how far they turn to the light, `droop` how far the leaflets hang, `cells` the
 * grid of one leaf (1 flat, 2 folded at the stalk, 4 next to the viewer) and `shade` how dark the inside of the crown gets.
 */
export function growPalmateLeaves(shoots, { seed = 1, keep = 1, scale = 1, face = 0.6, droop = 0.2, cells = 2, shade = 0.85, color = 0x3d5226, light } = {}) {
  if (!Array.isArray(shoots)) throw new TypeError('shoots must be a list')
  need(keep > 0 && keep <= 1, 'keep must be more than 0 and at most 1'); need(scale > 0 && Number.isFinite(scale), 'scale must be more than zero')
  for (const [k, v] of Object.entries({ face, droop, shade })) need(v >= 0 && v <= 1, k + ' must be from 0 to 1')
  need([1, 2, 4].includes(cells), 'cells must be 1, 2 or 4')
  const open = light ?? crownLight(shoots); if (open.length !== shoots.length) throw new RangeError('light must have one entry per shoot')
  const r = stream(seed * 7577 + 41), V = () => new THREE.Vector3(), o = V(), x = V(), y = V(), z = V(), p = V(), n = V(), to = V(), q = new THREE.Quaternion(), base = new THREE.Color(color), leaf = { p: [], n: [], u: [], c: [] }, index = []
  const across = cells === 1 ? [0, 1] : cells === 2 ? [0, 0.5, 1] : [0, 0.25, 0.5, 0.75, 1], along = cells === 1 ? [0, 1] : cells === 2 ? [0, HUB, 1] : [0, HUB, 0.58, 0.8, 1]
  shoots.forEach((s, i) => {
    const pick = r(), tone = r.range(0.78, 1.2), warm = r.range(0.92, 1.1), tilt = [r.range(-1, 1), r.range(-0.6, 0.6), r.range(-1, 1)], half = r() < 0.7 ? 0 : 1; if (pick >= keep) return
    const { open: lit, toward } = open[i]; o.fromArray(s.position); q.fromArray(s.quaternion); y.set(0, 1, 0).applyQuaternion(q); z.set(0, 0, 1).applyQuaternion(q); to.fromArray(toward)
    if (z.dot(to) < 0) z.negate()
    p.fromArray(tilt).multiplyScalar(0.45).add(to); z.lerp(p.normalize(), face).normalize(); y.y -= 0.25; y.addScaledVector(z, -y.dot(z)); if (y.lengthSq() < 1e-6) y.set(z.y, -z.x, 0); y.normalize(); x.crossVectors(y, z)
    const w = s.size[0] * scale, l = s.size[1] * scale, c = s.color ?? [base.r, base.g, base.b], dark = 1 - shade + shade * Math.min(1, lit * 1.25) ** 1.4, grid = []
    for (const v of along) for (const u of across) {
      const a = u - 0.5, b = v - HUB, far = b < 0 ? a * a : a * a + b * b, fall = -droop * far * 2.4 * l
      p.copy(o).addScaledVector(x, a * w).addScaledVector(y, v * l).addScaledVector(z, fall)
      n.copy(z).addScaledVector(x, a * droop * 4.4).addScaledVector(y, Math.max(0, b) * droop * 4.4).normalize().multiplyScalar(0.62).addScaledVector(to, 0.38).normalize()
      const g = tone * dark * (0.86 + 0.2 * v); grid.push([p.toArray(), n.toArray(), [(u + half) / 2, v], [c[0] * g * warm, c[1] * g, c[2] * g * (2 - warm)]])
    }
    const m = across.length
    for (let j = 0; j < along.length - 1; j++) for (let k = 0; k < m - 1; k++) { const a = j * m + k, turn = (k < (m - 1) / 2) === (j > 0) ? [a, a + 1, a + m, a + 1, a + m + 1, a + m] : [a, a + 1, a + m + 1, a, a + m + 1, a + m]; for (const t of turn) { const [P, N, U, C] = grid[t]; leaf.p.push(...P); leaf.n.push(...N); leaf.u.push(...U); leaf.c.push(...C) } index.push(i, i) }
  })
  const g = build(leaf.p, leaf.n, leaf.u, leaf.c); g.userData.shootIndex = index; g.userData.species='horseChestnut'; return g
}

const winds = new WeakMap()
/**
 * Lets the leaves of `growPalmateLeaves` flutter: their stalks hold still, the tips lift and turn in gusts that run through the
 * crown. Patches a built-in material for `WebGLRenderer`, alone or instanced, and keeps an `onBeforeCompile` it already has.
 * `strength` is 0 for calm and 1 for a fresh breeze, `lift` the way of a tip in metres. Call `update(seconds, strength)` per frame.
 * Calling it again on the same material returns the same wind and changes only the options given, with one shader patch.
 */
export function createPalmateWind(material, options = {}) {
  if (!material?.isMaterial) throw new TypeError('material must be a material')
  const { strength = 0.5, lift = 0.045, direction = [1, 0], translucency=1 } = options ?? {}, given = key => options != null && Object.hasOwn(options, key)
  const pass=leafTransmittance('horseChestnut',translucency)
  need(Number.isFinite(strength) && strength >= 0 && strength <= 2, 'strength must be from 0 to 2'); need(Number.isFinite(lift) && lift >= 0 && lift <= 0.5, 'lift must be from 0 to 0.5')
  need(Array.isArray(direction) && direction.length === 2 && direction.every(Number.isFinite), 'direction must be two finite numbers')
  const l = Math.hypot(...direction); need(l > 0, 'direction must not be zero')
  const wind = winds.get(material)
  if (wind) {
    const v = wind.uniforms.uPalmWind.value
    if (given('strength')) v.z = strength
    if (given('lift')) v.w = lift
    if (given('direction')) v.x = direction[0] / l, v.y = direction[1] / l
    if (given('translucency')) wind.uniforms.uPalmPass.value.fromArray(pass)
    return wind
  }
  const uniforms = { uPalmTime: { value: 0 }, uPalmWind: { value: new THREE.Vector4(direction[0] / l, direction[1] / l, strength, lift) } }, before = material.onBeforeCompile, key = material.customProgramCacheKey
  uniforms.uPalmPass={value:new THREE.Vector3(...pass)}
  material.onBeforeCompile = function (shader, renderer) {
    before?.call(this, shader, renderer); Object.assign(shader.uniforms, uniforms)
    shader.vertexShader = shader.vertexShader.replace('#include <common>', '#include <common>\nuniform float uPalmTime; uniform vec4 uPalmWind;').replace('#include <begin_vertex>', `#include <begin_vertex>
    { vec3 palmAt = position;
      #ifdef USE_INSTANCING
      palmAt = (instanceMatrix * vec4(position, 1.)).xyz;
      #endif
      float palmTip = smoothstep(${HUB}, 1., uv.y), palmRun = dot(palmAt.xz, uPalmWind.xy), palmGust = .35 + .65 * smoothstep(-.3, 1., sin(uPalmTime * .8 - palmRun * .45) + .5 * sin(uPalmTime * 1.7 - palmRun * .9 + palmAt.y * .6)),
        palmPhase = dot(palmAt, vec3(2.3, 1.9, 2.7)), palmTurn = sin(uPalmTime * 5.3 + palmPhase) + .5 * sin(uPalmTime * 8.9 + palmPhase * 1.7);
      transformed += (normal * palmTurn + vec3(uPalmWind.x, .25, uPalmWind.y) * .6) * palmTip * palmGust * uPalmWind.z * uPalmWind.w; }`)
    if(shader.fragmentShader.includes('#include <lights_fragment_begin>')){
      shader.fragmentShader='uniform vec3 uPalmPass;\n'+shader.fragmentShader.replace('#include <map_fragment>',`#include <map_fragment>
        #ifdef USE_MAP
          weedsVein=(sampledDiffuseColor.r-sampledDiffuseColor.g)*12.;
        #endif`)
      patchLeafShader(shader,{pass:'uPalmPass'})
    }
  }
  // Without a key of its own the material is told apart by the hook it had. The default key would read this wrapper.
  const plain = key === THREE.Material.prototype.customProgramCacheKey ? String(before ?? '') : null
  material.customProgramCacheKey = function () { return (plain ?? (key ? key.call(this) : '')) + '/palmate-wind' }
  material.needsUpdate = true
  const handle = { uniforms, update(seconds, force) { uniforms.uPalmTime.value = seconds; if (force !== undefined) uniforms.uPalmWind.value.z = force } }
  winds.set(material, handle)
  return handle
}
