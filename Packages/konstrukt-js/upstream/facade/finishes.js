import { counts, measures } from '../limits.js'
import { Color, DataTexture, LinearFilter, LinearMipmapLinearFilter, MeshStandardMaterial, RepeatWrapping, SRGBColorSpace, Vector4 } from 'three'

const rng = seed => () => { seed = seed + 0x6d2b79f5 | 0; let t = Math.imul(seed ^ seed >>> 15, 1 | seed); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 }
const mix = (a, b, t) => a + (b - a) * t
const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x))

export function noiseField(seed) {
  const r = rng(seed), v = Float32Array.from({ length: 4096 }, r), f = t => t * t * (3 - 2 * t)
  // n cells along x and m along y, both whole numbers, so that the field repeats after one unit.
  return (x, y, n, m = n) => {
    const a = x * n, b = y * m, i = Math.floor(a), j = Math.floor(b), u = f(a - i), w = f(b - j)
    const p = (i % n + n) % n, q = (j % m + m) % m * 67, p1 = p + 1 === n ? 0 : (p + 1) % n, q1 = (q / 67 + 1) % m * 67
    return mix(mix(v[p + q & 4095], v[p1 + q & 4095], u), mix(v[p + q1 & 4095], v[p1 + q1 & 4095], u), w)
  }
}
function texture(data, size, repeat, srgb) {
  const t = new DataTexture(data, size, size)
  t.wrapS = t.wrapT = RepeatWrapping; t.magFilter = LinearFilter; t.minFilter = LinearMipmapLinearFilter
  t.generateMipmaps = true; t.anisotropy = 8; t.repeat.set(...repeat); if (srgb) t.colorSpace = SRGBColorSpace
  t.needsUpdate = true
  return t
}
/** `paint(u, v)` returns [r, g, b, height in metres, roughness] for one repeating tile of w x h metres. */
export function tileMaps(size, w, h, paint) { const steps = tileSteps(size, w, h, paint); let r = steps.next(); while (!r.done) r = steps.next(); return r.value }
/** The same as a generator that pauses after every `rows` rows, so that a page can go on drawing meanwhile. Returns the maps. */
export function* tileSteps(size, w, h, paint, rows = 16) {
  counts({ size }, 1, 2048)
  measures({ w, h }, .000001, 100000)
  if (!(rows >= 1)) throw new RangeError('rows must be at least one')
  const color = new Uint8Array(size * size * 4), height = new Float32Array(size * size), rough = new Uint8Array(size * size * 4), normal = new Uint8Array(size * size * 4)
  for (let j = 0; j < size; j++) { if (j && j % rows === 0) yield; for (let i = 0; i < size; i++) {
    const k = j * size + i, [r, g, b, z, q] = paint((i + .5) / size, (j + .5) / size)
    const o = k * 4; color[o] = clamp(r, 0, 255); color[o + 1] = clamp(g, 0, 255); color[o + 2] = clamp(b, 0, 255); height[k] = z
    rough[o] = color[o + 3] = rough[o + 3] = 255; rough[o + 1] = clamp(q) * 255
  } }
  const z = (i, j) => height[((j + size) % size) * size + (i + size) % size]
  for (let j = 0; j < size; j++) { if (j && j % rows === 0) yield; for (let i = 0; i < size; i++) {
    const dx = (z(i - 1, j) - z(i + 1, j)) * size / (2 * w), dy = (z(i, j - 1) - z(i, j + 1)) * size / (2 * h), l = Math.hypot(dx, dy, 1)
    const o = (j * size + i) * 4; normal[o] = dx / l * 127 + 128; normal[o + 1] = dy / l * 127 + 128; normal[o + 2] = 127 / l + 128; normal[o + 3] = 255
  } }
  const repeat = [1 / w, 1 / h]
  return { map: texture(color, size, repeat, true), normalMap: texture(normal, size, repeat), roughnessMap: texture(rough, size, repeat), roughness: 1 }
}

/** Large soft stains in world space, so that repeating tiles do not show on big walls. WebGL only; other renderers ignore it. */
function weathered(material, amount, scale = .35) {
  material.onBeforeCompile = s => {
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\nvarying vec3 vFacadeWorld;')
      .replace('#include <begin_vertex>', `#include <begin_vertex>
      #ifdef USE_INSTANCING
        vFacadeWorld = ( modelMatrix * instanceMatrix * vec4( transformed, 1. ) ).xyz;
      #else
        vFacadeWorld = ( modelMatrix * vec4( transformed, 1. ) ).xyz;
      #endif`)
    s.fragmentShader = s.fragmentShader.replace('#include <common>', `#include <common>
      varying vec3 vFacadeWorld;
      float fcHash( vec3 p ) { p = fract( p * .3183099 + .1 ); p *= 17.; return fract( p.x * p.y * p.z * ( p.x + p.y + p.z ) ); }
      float fcNoise( vec3 x ) { vec3 i = floor( x ), f = fract( x ); f = f * f * ( 3. - 2. * f );
        return mix( mix( mix( fcHash( i ), fcHash( i + vec3( 1, 0, 0 ) ), f.x ), mix( fcHash( i + vec3( 0, 1, 0 ) ), fcHash( i + vec3( 1, 1, 0 ) ), f.x ), f.y ),
          mix( mix( fcHash( i + vec3( 0, 0, 1 ) ), fcHash( i + vec3( 1, 0, 1 ) ), f.x ), mix( fcHash( i + vec3( 0, 1, 1 ) ), fcHash( i + vec3( 1, 1, 1 ) ), f.x ), f.y ), f.z ); }`)
      .replace('#include <map_fragment>', `#include <map_fragment>
      { vec3 q = vFacadeWorld * ${scale.toFixed(3)}; float n = fcNoise( q ) * .5 + fcNoise( q * vec3( 3.1, 1.1, 3.1 ) ) * .3 + fcNoise( q * 7.3 ) * .2;
        diffuseColor.rgb *= 1. + ( n - .5 ) * ${(2 * amount).toFixed(3)}; }`)
  }
  material.customProgramCacheKey = () => 'facade' + amount + scale
  return material
}

/**
 * Procedural materials for the facade zones, all in metres: brick, rubbed (gauged brick), stone, plinth, slate, metal, wood, sash, glass, room, curtain, iron, gilt.
 * Colours are sRGB hex values. `variation` sets how much single bricks differ, 0 is one even firing. Dispose with `dispose()`.
 */
export function createFacadeFinishes({ brick = 0xa4533d, mortar = 0xb9a48c, stone = 0xcbb894, plinth = 0xb7a582, slate = 0x5b6068, metal = 0x4b5150, wood = 0x4a3324, sash = 0x5a4634, variation = 1, size = 1024, seed = 5 } = {}) {
  counts({ size }, 4, 2048)
  measures({ variation })
  const rgb = hex => { const c = new Color(hex).convertLinearToSRGB(); return [c.r * 255, c.g * 255, c.b * 255] }
  const n1 = noiseField(seed), n2 = noiseField(seed + 7), B = rgb(brick), M = rgb(mortar), S = rgb(stone), P = rgb(plinth), L = rgb(slate), W = rgb(wood)
  const pick = Array.from({ length: 4096 }, rng(seed + 1))
  // Cross bond: a course of stretchers, a course of headers, every second stretcher course shifted.
  const bw = 2.08, bh = 2.0, rows = 24 // a multiple of the bond of four courses
  const brickPaint = (u, v) => {
    const y = v * rows, row = Math.floor(y), head = row % 2, count = head ? 16 : 8, shift = head ? .25 : row % 4 ? .5 : 0
    const x = u * count + shift, col = Math.floor(x) % count, fx = (x % 1) * bw / count, fy = (y % 1) * bh / rows
    const edge = Math.min(fx, bw / count - fx, fy, bh / rows - fy) - .0045, rough = n2(u, v, 61) - .5
    const t = clamp(edge / .0025 + rough * .8), k = pick[(row * 37 + col * 11) & 4095], k2 = pick[(row * 91 + col * 53 + 7) & 4095]
    const shade = .99 + (k - .5) * .3 * variation + (k2 > .93 ? -.22 * variation : 0) + (n1(u, v, 47) - .5) * .16, warm = (k2 - .5) * 16 * variation
    return [0, 1, 2].map(i => mix(M[i] * (.86 + rough * .3), B[i] * shade + [warm, warm * .5, 0][i], t)).concat(t * .004 + rough * .0012 * t, mix(.96, .8, t))
  }
  const grain = (base, w, tooling) => (u, v) => {
    const f = n1(u, v, 6) * .3 + n2(u, v, 23) * .25 + n1(u, v, 60) * .25 + n2(u, v, 64) * .2 - .5, bed = n2(u, v, 20, 40) - .5, tool = tooling * Math.sin(v * w * 2 * Math.PI * 60)
    return [...base.map((c, i) => c * (1 + f * .34 + bed * .06) + [2, 0, -4][i] * f * 4), f * .003 + tool * .0004, .9 + f * .1]
  }
  const sw = 2, sh = 2, sr = 12, sc = 8
  const slatePaint = (u, v) => {
    const y = v * sr, row = Math.floor(y), x = u * sc + (row % 2 ? .5 : 0) + 1e-6, col = Math.floor(x) % sc, fx = (x % 1) * sw / sc, fy = y % 1
    const k = pick[(row * 71 + col * 29 + 3) & 4095], k2 = pick[(row * 13 + col * 97 + 5) & 4095], gap = Math.min(fx, sw / sc - fx), g = clamp(gap / .004), low = clamp(fy * sh / sr / .006)
    const grainy = n1(u, v, 63) - .5, shade = (.9 + k * .2 + grainy * .16) * mix(.42, 1, g) * mix(.4, 1, low)
    return [...L.map((c, i) => c * shade + (k2 - .5) * [6, 2, -5][i]), (1 - fy) * .009 * g + grainy * .001, .62 + k2 * .2]
  }
  const woodPaint = (u, v) => { const f = n1(u, v, 48, 12) * .6 + n2(u, v, 9) * .4 - .5; return [...W.map(c => c * (1 + f * .5)), f * .0012, .62 + f * .2] }
  const materials = {
    brick: weathered(new MeshStandardMaterial(tileMaps(size, bw, bh, brickPaint)), .2),
    rubbed: weathered(new MeshStandardMaterial(tileMaps(size >> 2, 1, 1, grain(B.map(c => c * .92), 1, 0))), .2, .8),
    stone: weathered(new MeshStandardMaterial(tileMaps(size >> 1, 1.6, 1.6, grain(S, 1.6, 0))), .22, .8),
    plinth: weathered(new MeshStandardMaterial(tileMaps(size >> 1, 1.6, 1.6, grain(P, 1.6, 1))), .28, .8),
    slate: weathered(new MeshStandardMaterial(tileMaps(size, sw, sh, slatePaint)), .2, .3),
    metal: weathered(new MeshStandardMaterial({ color: metal, metalness: .25, roughness: .55 }), .3, .7),
    wood: new MeshStandardMaterial(tileMaps(size >> 2, .8, .8, woodPaint)),
    sash: new MeshStandardMaterial({ color: sash, roughness: .6 }),
    glass: new MeshStandardMaterial({ color: 0x10161a, metalness: .1, roughness: .06, envMapIntensity: 1.3, transparent: true, opacity: .55 }),
    room: new MeshStandardMaterial({ color: 0x17120e, roughness: 1 }),
    curtain: new MeshStandardMaterial({ color: 0xd9d2c2, roughness: 1 }),
    iron: new MeshStandardMaterial({ color: 0x23262a, metalness: .6, roughness: .55 }),
    gilt: new MeshStandardMaterial({ color: 0xb48a3c, metalness: .85, roughness: .38 })
  }
  for (const [name, m] of Object.entries(materials)) m.name = name
  return {
    materials,
    dispose() { for (const m of Object.values(materials)) { for (const k of ['map', 'normalMap', 'roughnessMap']) m[k]?.dispose(); m.dispose() } }
  }
}

const ashlarGLSL = /* glsl */`
uniform vec4 fsAshlar; uniform vec4 fsAshlarLook; uniform vec4 fsAshlarStones[ ASHLAR_STONES ];
float faHash( vec2 p ) { vec3 q = fract( vec3( p.xyx ) * .1031 ); q += dot( q, q.yzx + 33.33 ); return fract( ( q.x + q.y ) * q.z ); }
float faNoise( vec2 p ) { vec2 i = floor( p ), f = fract( p ); f = f * f * ( 3. - 2. * f );
  return mix( mix( faHash( i ), faHash( i + vec2( 1, 0 ) ), f.x ), mix( faHash( i + vec2( 0, 1 ) ), faHash( i + vec2( 1, 1 ) ), f.x ), f.y ); }
float faFbm( vec2 p ) { return faNoise( p ) * .5 + faNoise( p * 2.3 + 7. ) * .3 + faNoise( p * 5.1 + 3. ) * .2; }
// xy: number of the block, z: distance to its nearest joint in metres
vec3 faBlock( vec2 m ) {
  float row = floor( m.y / fsAshlar.x ), seed = fsAshlarLook.w, len = mix( fsAshlar.y, fsAshlar.z, faHash( vec2( row, seed ) ) );
  float x = m.x / len + 50. * faHash( vec2( row + .5, seed ) ), i = floor( x );
  #define FA_CUT( k ) ( ( k ) + ( faHash( vec2( ( k ), row * 3.7 + seed ) ) - .5 ) * .5 )
  if ( x < FA_CUT( i ) ) i -= 1.; else if ( x >= FA_CUT( i + 1. ) ) i += 1.;
  float bed = m.y - row * fsAshlar.x;
  return vec3( i, row, min( min( x - FA_CUT( i ), FA_CUT( i + 1. ) - x ) * len, min( bed, fsAshlar.x - bed ) ) );
}`

/**
 * Coursed ashlar that never repeats: every block takes its length, tone and stone from its place on the wall.
 * `stones` mixes in other quarries, `share` is the part of all blocks each of them gets. Lengths in metres.
 */
export function createAshlar({ stone = 0xcbb894, stones = [], course = .42, length = [.55, 1.15], joint = .008, variation = .12, relief = 1, roughness = .92, seed = 1 } = {}) {
  measures({ course, joint, variation, relief, roughness })
  if (!(course > 0 && length[0] > 0 && length[1] >= length[0])) throw new RangeError('Courses and blocks need positive sizes.')
  if (stones.reduce((sum, s) => sum + s.share, 0) > 1) throw new RangeError('The shares of the other stones exceed one.')
  let sum = 0
  const list = stones.map(s => { const c = new Color(s.color); return new Vector4(c.r, c.g, c.b, sum += s.share) }), c = new Color(stone)
  list.push(new Vector4(c.r, c.g, c.b, 2))
  const material = new MeshStandardMaterial({ roughness })
  material.name = 'ashlar'
  material.defines = { ...material.defines, USE_UV: '', ASHLAR_STONES: list.length }
  const uniforms = { fsAshlar: { value: new Vector4(course, ...length, joint) }, fsAshlarLook: { value: new Vector4(variation, relief, 0, seed) }, fsAshlarStones: { value: list } }
  material.userData.ashlar = uniforms
  material.onBeforeCompile = s => {
    Object.assign(s.uniforms, uniforms)
    s.fragmentShader = s.fragmentShader.replace('#include <common>', '#include <common>\n' + ashlarGLSL)
      .replace('#include <map_fragment>', `#include <map_fragment>
      vec3 faB = faBlock( vUv ); vec2 faW = fwidth( vUv ); float faPixel = max( max( faW.x, faW.y ), 1e-4 );
      float faWide = max( fsAshlar.w * .5, faPixel * .6 ), faJoint = ( 1. - smoothstep( faWide * .7, faWide * 1.5, faB.z ) ) * min( 1., fsAshlar.w * .5 / faWide );
      float faNear = 1. - smoothstep( .004, .03, faPixel ), faGrain = faFbm( vUv * vec2( 26., 40. ) + faB.xy * 9. ) - .5;
      { float pick = faHash( faB.xy * 1.7 + fsAshlarLook.w ); vec3 stone = fsAshlarStones[ ASHLAR_STONES - 1 ].rgb;
        for ( int i = ASHLAR_STONES - 2; i >= 0; i -- ) if ( pick < fsAshlarStones[ i ].w ) stone = fsAshlarStones[ i ].rgb;
        float tone = ( faHash( faB.xy + 11.3 ) - .5 ) * 2. * fsAshlarLook.x, warm = ( faHash( faB.xy + 5.9 ) - .5 ) * fsAshlarLook.x * .7;
        float veins = faFbm( vUv * vec2( 1.3, 9. ) + faB.xy * 3.1 ) - .5;
        stone *= ( 1. + tone + veins * .16 + faGrain * .2 * faNear ) * vec3( 1. + warm, 1., 1. - warm );
        diffuseColor.rgb *= mix( stone, stone * .42, faJoint ); }`)
      .replace('#include <normal_fragment_maps>', `#include <normal_fragment_maps>
      { float h = ( - faJoint * .006 + faGrain * .0022 * faNear + min( faB.z, .02 ) * .06 ) * fsAshlarLook.y;
        vec3 px = dFdx( - vViewPosition ), py = dFdy( - vViewPosition ), r1 = cross( py, normal ), r2 = cross( normal, px ); float det = dot( px, r1 ) * faceDirection;
        normal = normalize( abs( det ) * normal - sign( det ) * ( dFdx( h ) * r1 + dFdy( h ) * r2 ) * faNear ); }`)
  }
  material.customProgramCacheKey = () => 'ashlar' + list.length
  return material
}

/**
 * Fine-grained stone dressed with the boaster: short parallel chisel strokes in level bands instead of a cloudy grain.
 * `course` cuts the surface into bonded blocks with a smooth drafted `margin` and a mortar joint. Without it every face is one stone.
 * `strokes` is the distance between two chisel strokes and `depth` their height, both in metres. Repeats every 1.6 m, or every 4 courses and 3 blocks.
 */
export function createTooledStone({ size = 1024, stone = 0xb9a88c, joint = 0x6f6655, course = 0, length = 1.05, strokes = .013, depth = .00045, margin = .022, seed = 3, name = 'stone' } = {}) {
  counts({ size }, 8, 2048)
  measures({ strokes, length }, .000001, 100000)
  measures({ course }, 0, 100000)
  measures({ depth, margin })
  const rgb = hex => { const c = new Color(hex).convertLinearToSRGB(); return [c.r * 255, c.g * 255, c.b * 255] }, S = rgb(stone), J = rgb(joint)
  const n1 = noiseField(seed), n2 = noiseField(seed + 9), hash = (a, b) => { const s = Math.sin(a * 127.1 + b * 311.7 + seed) * 43758.5453; return s - Math.floor(s) }, soft = t => { t = clamp(t); return t * t * (3 - 2 * t) }
  const rows = 4, w = course ? length * 3 : 1.6, h = course ? course * rows : 1.6, band = .1, bands = Math.max(1, Math.round(h / band)), count = Math.round(w / strokes)
  const maps = tileMaps(size, w, h, (u, v) => {
    const grain = n1(u, v, 61) * .5 + n2(u, v, 64) * .5 - .5, bed = n2(u, v, 5, 9) - .5; let edge = 1, tone = 0, key = 0
    if (course) {
      const y = v * rows, row = Math.min(rows - 1, Math.floor(y)), cut = i => (i + (row % 2 ? .5 : 0) + (hash((i + 6) % 3, row) - .5) * .22) / 3
      let i = 2; while (u < cut(i)) i--; if (u >= cut(3)) i = 3 // a cut near the edge of the tile may lie on either side of it
      const a = cut(i), b = cut(i + 1)
      edge = Math.min((u - a) * w, (b - u) * w, (y - row) * course, (row + 1 - y) * course); key = (i + 6) % 3 + row * 3; tone = hash(key, 7) - .5
    }
    const line = Math.floor(v * bands), slant = (hash(line, key) - .5) * .4, s = (u * count + slant * v * h / band + hash(line, 3) + (n1(u, v, 14) - .5) * .7) * 2 * Math.PI
    const inner = course ? soft((edge - margin) / .006) : 1, stroke = Math.sin(s) * inner * (.55 + .9 * n2(u, v, 21)), body = course ? soft((edge - .003) / .004) : 1
    const shade = 1 + grain * .13 + bed * .05 + tone * .13 + stroke * .022 + (inner - 1) * -.025, warm = tone * 7
    return [0, 1, 2].map(i => J[i] * (1 - body) + (S[i] * shade + [warm, warm * .3, -warm * .6][i]) * body).concat(stroke * depth + grain * .0005 + body * .004 * (course ? 1 : 0), .93 + grain * .08)
  })
  for (const t of [maps.map, maps.normalMap, maps.roughnessMap]) t.anisotropy = 16
  return new MeshStandardMaterial({ name, ...maps })
}
