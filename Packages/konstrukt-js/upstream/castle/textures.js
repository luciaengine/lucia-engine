import { counts, measures } from '../limits.js'
// Procedural, tileable building materials as data textures. Generic: no names or data of a particular site.
import { DataTexture, RGBAFormat, RepeatWrapping, LinearFilter, LinearMipmapLinearFilter, SRGBColorSpace, NoColorSpace, MeshStandardMaterial } from 'three'

export function rng(seed) { let a = seed >>> 0; return () => { a = a + 0x6D2B79F5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 } }
const smooth = t => t * t * (3 - 2 * t), clamp = (x, a = 0, b = 1) => x < a ? a : x > b ? b : x

/** Tileable value noise of n*n lattice cells, sampled to a size*size field in 0..1. */
function noise(size, cells, seed, cellsY = cells) {
  const r = rng(seed), g = new Float32Array(cells * cellsY).map(r), out = new Float32Array(size * size)
  for (let y = 0; y < size; y++) {
    const fy = y / size * cellsY, j = Math.floor(fy), ty = smooth(fy - j), j1 = (j + 1) % cellsY
    for (let x = 0; x < size; x++) {
      const fx = x / size * cells, i = Math.floor(fx), tx = smooth(fx - i), i1 = (i + 1) % cells
      const a = g[j * cells + i], b = g[j * cells + i1], c = g[j1 * cells + i], d = g[j1 * cells + i1]
      out[y * size + x] = (a + (b - a) * tx) * (1 - ty) + (c + (d - c) * tx) * ty
    }
  }
  return out
}
function fbm(size, cells, octaves, seed, gain = .55, stretch = 1) {
  const out = new Float32Array(size * size); let amp = 1, sum = 0
  for (let o = 0; o < octaves; o++) { const n = noise(size, cells << o, seed + o * 17, Math.max(1, (cells * stretch) << o)); for (let i = 0; i < out.length; i++) out[i] += n[i] * amp; sum += amp; amp *= gain }
  for (let i = 0; i < out.length; i++) out[i] /= sum
  return out
}
function texture(data, size, srgb) {
  const t = new DataTexture(data, size, size, RGBAFormat)
  t.wrapS = t.wrapT = RepeatWrapping; t.magFilter = LinearFilter; t.minFilter = LinearMipmapLinearFilter
  t.generateMipmaps = true; t.anisotropy = 8; t.colorSpace = srgb ? SRGBColorSpace : NoColorSpace; t.needsUpdate = true
  return t
}
/** field(size) returns { height (metres), color(i) -> [r, g, b] 0..255, rough(i) } */
function bake(size, metres, { height, color, rough }) {
  const c = new Uint8Array(size * size * 4), n = new Uint8Array(size * size * 4), px = metres / size
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const i = y * size + x, k = i * 4, col = color(i)
    c[k] = clamp(col[0], 0, 255); c[k + 1] = clamp(col[1], 0, 255); c[k + 2] = clamp(col[2], 0, 255); c[k + 3] = 255
    const dx = (height[y * size + (x + 1) % size] - height[y * size + (x + size - 1) % size]) / (2 * px)
    const dy = (height[((y + 1) % size) * size + x] - height[((y + size - 1) % size) * size + x]) / (2 * px)
    const l = 1 / Math.sqrt(dx * dx + dy * dy + 1)
    n[k] = (-dx * l * .5 + .5) * 255; n[k + 1] = (-dy * l * .5 + .5) * 255; n[k + 2] = (l * .5 + .5) * 255; n[k + 3] = clamp(rough(i)) * 255
  }
  return { map: texture(c, size, true), normalMap: texture(n, size, false), metres }
}

/** Coursed masonry. wobble 0 = sawn ashlar, 1 = rough rubble. */
export function masonry({ size = 1024, metres = 4.8, course = [.27, .36], block = [.42, .95], joint = .009, wobble = .15, relief = .012, tones = [[206, 180, 138], [200, 173, 131], [212, 188, 147], [193, 166, 126]], mortar = [168, 150, 120], seed = 1 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  measures({ course: course[0], block: block[0] }, metres / 512, metres)
  measures({ course: course[1], block: block[1] }, metres / 512, 100000)
  const r = rng(seed), rows = []; let y = 0
  while (y < metres - course[0] * .6) { const h = course[0] + (course[1] - course[0]) * r(); rows.push([y, h]); y += h }
  const k = metres / y; for (const q of rows) { q[0] *= k; q[1] *= k }
  const rowOf = new Int16Array(size); rows.forEach(([a, h], j) => { for (let p = Math.floor(a / metres * size); p < Math.min(size, Math.ceil((a + h) / metres * size)); p++) rowOf[p] = j })
  const cells = rows.map(() => { const c = []; let x = 0; while (x < metres - block[0] * .6) { const w = block[0] + (block[1] - block[0]) * r() ** 1.3; c.push([x, w]); x += w } const s = metres / x, off = r() * metres; return { off, list: c.map(([a, w]) => ({ a: a * s, w: w * s, tone: tones[Math.floor(r() * tones.length)], l: .91 + r() * .16, h: r(), tilt: (r() - .5), tilt2: (r() - .5), worn: r() ** 3 })) } })
  const warpA = fbm(size, 10, 3, seed + 5), warpB = fbm(size, 10, 3, seed + 9), fine = fbm(size, 48, 4, seed + 13, .7), mid = fbm(size, 7, 4, seed + 21)
  const height = new Float32Array(size * size), id = new Array(size * size), edge = new Float32Array(size * size)
  const amp = .012 + wobble * .11
  for (let py = 0; py < size; py++) for (let px = 0; px < size; px++) {
    const i = py * size + px
    let X = px / size * metres + (warpA[i] - .5) * amp, Y = ((py / size * metres + (warpB[i] - .5) * amp) % metres + metres) % metres
    const j = rowOf[Math.min(size - 1, Math.floor(Y / metres * size))], [ra, rh] = rows[j], row = cells[j]
    X = ((X + row.off) % metres + metres) % metres
    let c = row.list[row.list.length - 1]; for (const q of row.list) if (X < q.a + q.w) { c = q; break }
    const u = X - c.a, v = Y - ra, e = Math.min(u, c.w - u, v, rh - v), round = .012 + wobble * .035
    const t = smooth(clamp((e - joint * .5) / round))
    edge[i] = clamp((e - joint * .3) / (joint * .7)); id[i] = c
    height[i] = t * (relief * (.5 + c.h) + ((u / c.w - .5) * c.tilt + (v / rh - .5) * c.tilt2) * relief * .8) + (fine[i] - .5) * (.004 + wobble * .012) * t - c.worn * relief * .9 * mid[i] * t
  }
  return bake(size, metres, {
    height, rough: i => .82 + fine[i] * .15,
    color: i => { const c = id[i], e = edge[i], l = c.l * (.8 + fine[i] * .28 + mid[i] * .14) * (1 - c.worn * .16); const q = [0, 1, 2].map(k => mortar[k] * (.72 + fine[i] * .3) * (1 - e) + c.tone[k] * l * e); return q }
  })
}
/** Face of one cut stone, without joints: slanting strokes of a broad chisel, small pits. For blocks that are laid one by one. */
export function tooled({ size = 512, metres = 1.2, strokes = 58, relief = .0022, tone = [226, 215, 192], seed = 15 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  counts({ strokes }, 1, 100000)
  const warp = fbm(size, 5, 3, seed), wide = fbm(size, 6, 3, seed + 3), fine = fbm(size, 64, 3, seed + 5, .7), r = rng(seed), height = new Float32Array(size * size), depth = Array.from({ length: strokes * 2 }, () => .45 + r() * .75)
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) { // the slant closes on itself at the edge of the tile
    const i = y * size + x, s = (((x + y) / size * strokes + (warp[i] - .5) * 3.4) % strokes + strokes) % strokes, k = Math.floor(s), f = s - k
    const cut = Math.max(0, 1 - Math.abs(f - .5) * 2.6) * depth[k] * smooth(clamp((wide[i] - .3) * 4)), pit = smooth(clamp((fine[i] - .66) * 9))
    height[i] = -cut * relief + (wide[i] - .5) * .004 + (fine[i] - .5) * .0016 - pit * .0022
  }
  return bake(size, metres, { height, rough: i => .86 + fine[i] * .12, color: i => { const l = .86 + (wide[i] - .5) * .2 + (fine[i] - .5) * .18 + height[i] * 14; return tone.map(t => t * l) } })
}
/** Hand-made brick, two stretchers and a header in turn. The joints lie on whole courses, so that the picture repeats without a seam. */
export function brickwork({ size = 1024, length = .28, header = .14, course = .1, joint = .012, units = 3, tones = [[148, 78, 57], [141, 73, 54], [156, 84, 61], [133, 68, 51], [152, 88, 66]], burnt = .035, mortar = [172, 160, 138], relief = .006, seed = 31 } = {}) {
  counts({ size }, 1, 2048)
  measures({ length, header, course }, .0001, 10000)
  counts({ units }, 1, 256)
  const unit = 2 * length + header, metres = unit * units, rows = 2 * Math.round(metres / course / 2), ch = metres / rows, r = rng(seed)
  counts({ rows }, 1, Math.floor(100000 / units))
  const cell = Array.from({ length: rows * units * 3 }, () => { const b = r() < burnt; return { tone: b ? [98, 58, 50] : tones[Math.floor(r() * tones.length)], l: .9 + r() * .2, h: r(), tilt: r() - .5, worn: r() < .12 ? .5 + r() * .5 : 0 } }), jog = Array.from({ length: rows }, () => (r() - .5) * .03)
  const wa = fbm(size, 12, 3, seed + 5), wb = fbm(size, 12, 3, seed + 9), fine = fbm(size, 64, 3, seed + 13, .7), mid = fbm(size, 9, 4, seed + 21), height = new Float32Array(size * size), edge = new Float32Array(size * size), id = new Array(size * size)
  for (let py = 0; py < size; py++) for (let px = 0; px < size; px++) {
    const i = py * size + px, Y = (py / size * metres + (wb[i] - .5) * .02 + metres) % metres, j = Math.min(rows - 1, Math.floor(Y / ch)), X = ((px / size * metres + (wa[i] - .5) * .02 + (j % 2) * unit * .4 + jog[j]) % metres + metres) % metres
    const k = Math.min(units - 1, Math.floor(X / unit)), x = X - k * unit, n = x < length ? 0 : x < 2 * length ? 1 : 2, a = n * length, w = n < 2 ? length : header, c = cell[(j * units + k) * 3 + n], e = Math.min(x - a, a + w - x, Y - j * ch, (j + 1) * ch - Y), t = smooth(clamp((e - joint * .5) / .009))
    edge[i] = clamp((e - joint * .3) / (joint * .6)); id[i] = c; height[i] = t * (relief * (.6 + .6 * c.h) + c.tilt * (x - a) * .012) + (fine[i] - .5) * .004 - c.worn * relief * mid[i] * 1.6 * t
  }
  return bake(size, metres, { height, rough: i => .8 + fine[i] * .18, color: i => { const c = id[i], e = edge[i], l = c.l * (.74 + fine[i] * .34 + mid[i] * .16) * (1 - c.worn * .22); return [0, 1, 2].map(k => mortar[k] * (.6 + fine[i] * .34) * (1 - e) + c.tone[k] * l * e) } })
}
/** Overlapping stone slates or tiles in rows; courses diminish optically through colour only. */
export function slates({ size = 1024, metres = 3.6, row = .24, width = [.2, .42], tones = [[126, 112, 92], [112, 102, 88], [138, 120, 96], [104, 98, 86]], moss = .5, seed = 3 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  measures({ row }, .0001, 10000)
  measures({ width: width[0] }, metres / 1024, metres)
  measures({ width: width[1] }, metres / 1024, 100000)
  const r = rng(seed), n = Math.round(metres / row), rh = metres / n
  counts({ rows: n }, 1, 1024)
  const rows = Array.from({ length: n }, () => { const c = []; let x = 0; while (x < metres - width[0] * .7) { const w = width[0] + (width[1] - width[0]) * r(); c.push([x, w]); x += w } const s = metres / x, off = r() * metres; return { off, list: c.map(([a, w]) => ({ a: a * s, w: w * s, tone: tones[Math.floor(r() * tones.length)], l: .8 + r() * .35, h: r(), drop: (r() - .5) * .025 })) } })
  const fine = fbm(size, 40, 4, seed + 3, .7), mid = fbm(size, 6, 4, seed + 7), height = new Float32Array(size * size), id = new Array(size * size), lip = new Float32Array(size * size)
  for (let py = 0; py < size; py++) for (let px = 0; px < size; px++) {
    const i = py * size + px, Y = py / size * metres, find = q => { const R = rows[(q % n + n) % n]; const X = (px / size * metres + R.off) % metres; let c = R.list[R.list.length - 1]; for (const p of R.list) if (X < p.a + p.w) { c = p; break } return [c, X] }
    let j = Math.floor(Y / rh), [c, X] = find(j), v = Y - j * rh
    if (v < c.drop + .012) { [c, X] = find(j - 1); v += rh }
    const u = Math.min(X - c.a, c.a + c.w - X), s = smooth(clamp((u - .003) / .008))
    height[i] = (.03 * (1 - v / (rh * 1.15)) + c.h * .012) * s + (fine[i] - .5) * .008; id[i] = c
    lip[i] = s * smooth(clamp(1.1 - (v - rh * .82) / (rh * .3)))
  }
  return bake(size, metres, { height, rough: i => .78 + fine[i] * .2, color: i => { const c = id[i], l = c.l * (.72 + fine[i] * .5) * (.45 + .55 * lip[i]), m = clamp((mid[i] - (1 - moss) * .75) * 3) * .55; return c.tone.map((t, k) => t * l * (1 - m) + [104, 108, 52][k] * (.7 + fine[i] * .5) * m) } })
}
/** Vertical boards with grain and nails. */
export function boards({ size = 512, metres = 1.6, width = .2, tone = [104, 82, 58], seed = 5 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  measures({ width }, .0001, 10000)
  const r = rng(seed), n = Math.round(metres / width), b = Array.from({ length: n }, () => ({ l: .75 + r() * .45, h: r(), s: Math.floor(r() * size) }))
  const grain = fbm(size, 64, 3, seed + 3, .6, 1 / 16), fine = fbm(size, 32, 3, seed + 5), height = new Float32Array(size * size), sh = new Float32Array(size * size)
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const i = y * size + x, j = Math.floor(x / size * n), u = x / size * n - j, e = Math.min(u, 1 - u) * width, s = smooth(clamp((e - .002) / .006))
    const ny = ((y / size * 2) % 1 - .12) * metres / 2, nx = (Math.abs(u - .5) - .25) * width, nail = Math.hypot(nx, ny) < .009 ? 1 : 0
    const g = grain[((y + b[j].s) % size) * size + x]; height[i] = s * (.012 + b[j].h * .003) + (g - .5) * .006 + nail * .005
    sh[i] = (.25 + .75 * s) * b[j].l * (.55 + g * .7 + fine[i] * .2) * (nail ? .35 : 1)
  }
  return bake(size, metres, { height, rough: () => .85, color: i => tone.map(t => t * sh[i]) })
}
/** Lead sheets with rolls along the fall. */
export function lead({ size = 512, metres = 2.8, sheet = .7, seed = 7 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  measures({ sheet }, .0001, 10000)
  const f = fbm(size, 6, 5, seed), g = fbm(size, 40, 3, seed + 3), height = new Float32Array(size * size), n = Math.round(metres / sheet)
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) { const i = y * size + x, u = (x / size * n) % 1, d = Math.min(u, 1 - u) * sheet; height[i] = d < .028 ? Math.sqrt(Math.max(0, .028 ** 2 - d * d)) : (f[i] - .5) * .012 - (Math.abs((y / size * 2) % 1 - .5) < .004 ? .006 : 0) }
  return bake(size, metres, { height, rough: i => .5 + f[i] * .3, color: i => { const l = .72 + f[i] * .45 + g[i] * .12; return [126 * l, 130 * l, 132 * l] } })
}
/** Lime plaster or daub with trowel marks and stains. */
export function plaster({ size = 512, metres = 3, tone = [206, 190, 158], seed = 9 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  const f = fbm(size, 5, 5, seed), g = fbm(size, 40, 3, seed + 3), height = f.map((v, i) => v * .02 + g[i] * .004)
  return bake(size, metres, { height, rough: () => .93, color: i => { const l = .72 + f[i] * .34 + g[i] * .12; return tone.map(t => t * l) } })
}
/** Straw thatch, fibres running down the slope. */
export function thatch({ size = 512, metres = 2.4, tone = [142, 120, 78], seed = 11 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  const a = fbm(size, 96, 2, seed, .7, 1 / 12), b = fbm(size, 5, 4, seed + 3), height = a.map((v, i) => v * .03 + b[i] * .05)
  return bake(size, metres, { height, rough: () => .95, color: i => { const l = .42 + a[i] * .75 + b[i] * .18, m = clamp((b[i] - .52) * 4) * .4; return tone.map((t, k) => t * l * (1 - m) + [86, 92, 48][k] * l * m) } })
}
/** Cobbles or trodden stony ground. */
export function cobbles({ size = 512, metres = 2.4, cells = 16, tone = [138, 124, 100], seed = 13 } = {}) {
  counts({ size }, 1, 2048)
  measures({ metres }, .0001, 10000)
  counts({ cells }, 1, 512)
  const r = rng(seed), pts = Array.from({ length: cells * cells }, () => [r(), r(), .75 + r() * .4]), fine = fbm(size, 32, 3, seed + 3), height = new Float32Array(size * size), sh = new Float32Array(size * size)
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const fx = x / size * cells, fy = y / size * cells, i0 = Math.floor(fx), j0 = Math.floor(fy); let a = 9, b = 9, l = 1
    for (let j = j0 - 1; j < j0 + 2; j++) for (let i = i0 - 1; i < i0 + 2; i++) { const q = pts[((j + cells) % cells) * cells + (i + cells) % cells], d = Math.hypot(fx - i - q[0], fy - j - q[1]); if (d < a) { b = a; a = d; l = q[2] } else if (d < b) b = d }
    const e = smooth(clamp((b - a) * 2.2)), i = y * size + x; height[i] = e * .03 + fine[i] * .006; sh[i] = (.45 + .55 * e) * l * (.75 + fine[i] * .4)
  }
  return bake(size, metres, { height, rough: () => .9, color: i => tone.map(t => t * sh[i]) })
}

const NOISE = `
float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fb(vec2 p){return vn(p)*.5+vn(p*2.03+7.)*.28+vn(p*4.1+3.)*.15+vn(p*8.3)*.07;}
`
/**
 * Material with large-scale weathering, so that no wall repeats its texture visibly:
 * stains below copings, damp and moss at the foot, algae on north sides, repairs in other stone.
 */
export function weathered(baked, { color = 0xffffff, stain = .5, moss = .5, patch = .3, bump = 1, side = 0, metalness = 0, roughness = 1 } = {}) {
  const map = baked.map.clone(), normalMap = baked.normalMap.clone()
  for (const t of [map, normalMap]) { t.repeat.set(1 / baked.metres, 1 / baked.metres); t.needsUpdate = true }
  const m = new MeshStandardMaterial({ map, normalMap, color, roughness, metalness, side })
  m.normalScale.set(bump, bump)
  m.onBeforeCompile = s => {
    Object.assign(s.uniforms, { uStain: { value: stain }, uMoss: { value: moss }, uPatch: { value: patch } })
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\nattribute vec2 wear;varying vec2 vWear;varying vec3 vWp;varying vec3 vWn;')
      .replace('#include <begin_vertex>', `#include <begin_vertex>
        vWear=wear; vec4 wpp=vec4(position,1.); vec3 wnn=normal;
        #ifdef USE_INSTANCING
        wpp=instanceMatrix*wpp; wnn=mat3(instanceMatrix)*wnn;
        #endif
        vWp=(modelMatrix*wpp).xyz; vWn=normalize(mat3(modelMatrix)*wnn);`)
    s.fragmentShader = s.fragmentShader.replace('#include <common>', `#include <common>
      varying vec2 vWear;varying vec3 vWp;varying vec3 vWn;uniform float uStain,uMoss,uPatch;${NOISE}`)
      .replace('#include <map_fragment>', `#include <map_fragment>
        vec2 wq=abs(vWn.y)>.7?vWp.xz:vec2(dot(vWp.xz,normalize(vec2(-vWn.z,vWn.x)+1e-4)),vWp.y);
        float big=fb(wq*.11+3.),mid=fb(wq*.55),streak=fb(vec2(wq.x*1.7,wq.y*.13));
        diffuseColor.rgb*=.66+.68*big; float gl=dot(diffuseColor.rgb,vec3(.33)); diffuseColor.rgb=mix(diffuseColor.rgb,vec3(gl)*vec3(.96,.94,.88),smoothstep(.46,.72,fb(wq*.23+40.))*.6*step(.01,uPatch)); diffuseColor.rgb*=mix(vec3(1.),vec3(1.09,.98,.84),smoothstep(.4,.7,mid));
        float pit=vn(wq*9.)*vn(wq*3.1); diffuseColor.rgb*=1.-.35*smoothstep(.42,.7,pit)*step(.01,uPatch); float cell=vn(floor(wq*vec2(.42,.6)+big*2.)); diffuseColor.rgb*=1.-uPatch*.45*smoothstep(.72,.8,cell)*smoothstep(.35,.55,mid);
        float under=(exp(-max(vWear.y-1.8,0.)*.22)*smoothstep(.42,.7,streak)+.45*exp(-max(vWear.y-1.8,0.)*1.6))*step(vWn.y,.5);
        diffuseColor.rgb*=1.-uStain*.75*under;
        float foot=exp(-max(vWear.x,0.)*.55); float north=smoothstep(.1,.9,-vWn.z)*.35;
        float mo=clamp((foot*1.1+north+smoothstep(.6,1.,vWn.y)*.45)*smoothstep(.36,.66,mid),0.,1.)*uMoss;
        diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.115,.13,.05)*(.6+mid),mo*.8);
        diffuseColor.rgb*=1.-foot*.28;`)
      .replace('#include <roughnessmap_fragment>', '#include <roughnessmap_fragment>\nroughnessFactor*=texture2D(normalMap,vNormalMapUv).a;')
      
  }
  m.customProgramCacheKey = () => 'konstruktjs-castle-weathered'
  return m
}
export { NOISE, noise, fbm }
