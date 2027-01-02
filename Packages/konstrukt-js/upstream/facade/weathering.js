// Weathered stone, worked out in the shader from the place in the world: nothing has to be unwrapped and nothing repeats visibly.
import { Color, DataTexture, LinearFilter, LinearMipmapLinearFilter, MeshStandardMaterial, RepeatWrapping, RGBAFormat, Vector2 } from 'three'

const LEDGES = 12
const randomFrom = seed => { let a = seed >>> 0; return () => { a = a + 0x6d2b79f5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 } }
let noise
/** Four tiling noises in one texture, shared by all weathered stones. */
function weatherNoise(size = 512) {
  if (noise) return noise
  const tile = (cells, octaves, seed) => {
    const out = new Float32Array(size * size); let sum = 0, gain = 1
    for (let o = 0; o < octaves && cells << o <= size; o++, gain /= 2) {
      const c = cells << o, grid = Float32Array.from({ length: c * c }, randomFrom(seed + o * 977)); sum += gain
      for (let y = 0, i = 0; y < size; y++) {
        const v = y * c / size, j = Math.floor(v), f = v - j, w = f * f * (3 - 2 * f), a = j * c, b = (j + 1) % c * c
        for (let x = 0; x < size; x++, i++) { const u = x * c / size, k = Math.floor(u), e = u - k, s = e * e * (3 - 2 * e), n = (k + 1) % c; out[i] += gain * ((grid[a + k] * (1 - s) + grid[a + n] * s) * (1 - w) + (grid[b + k] * (1 - s) + grid[b + n] * s) * w) }
      }
    }
    return out.map(v => v / sum)
  }
  const data = new Uint8Array(size * size * 4); [tile(size / 4, 2, 5), tile(8, 6, 6), tile(size / 8, 2, 7), tile(4, 5, 8)].forEach((t, k) => t.forEach((v, i) => { data[i * 4 + k] = v * 255 }))
  noise = new DataTexture(data, size, size, RGBAFormat); noise.wrapS = noise.wrapT = RepeatWrapping; noise.magFilter = LinearFilter; noise.minFilter = LinearMipmapLinearFilter
  noise.generateMipmaps = true; noise.anisotropy = 8; noise.needsUpdate = true
  return noise
}

const head = /* glsl */`
varying vec3 vWeatherP; varying vec3 vWeatherN; uniform sampler2D wsNoise; uniform vec3 wsSoot, wsMoss, wsLow, wsHigh, wsMid; uniform vec2 wsDamp, wsZone, wsLay; uniform vec4 wsLook; uniform vec3 wsLedge[ ${LEDGES} ];
vec4 weatherAt( vec3 p, vec3 w ) { return texture2D( wsNoise, p.zy ) * w.x + texture2D( wsNoise, p.xz ) * w.y + texture2D( wsNoise, p.xy ) * w.z; }
vec3 weatherW;
float weatherH( vec3 p ) { vec4 f = weatherAt( p * 2.3, weatherW ), g = weatherAt( p * vec3( .5, 4.1, .5 ), weatherW ); return wsLook.z * ( .0009 * f.r * wsLook.y + .0032 * f.g + .0014 * wsLay.x * g.g - .0012 * wsLook.y * smoothstep( .62, .9, f.b ) ); }`
const colour = /* glsl */`
vec3 wn = normalize( vWeatherN ), ww = pow( abs( wn ), vec3( 5. ) ); ww /= ww.x + ww.y + ww.z;
vec4 nf = weatherAt( vWeatherP * 2.3, ww ), nm = weatherAt( vWeatherP * .41 + 3.1, ww ), nb = weatherAt( vWeatherP * .083 + 7.7, ww ), nd = weatherAt( vWeatherP * vec3( .5, 4.1, .5 ), ww );
diffuseColor.rgb *= mix( mix( wsLow, wsMid, step( wsZone.x, vWeatherP.y ) ), wsHigh, step( wsZone.y, vWeatherP.y ) );
// run-offs: dark drips below every ledge, washed stone between them
float across = dot( vWeatherP.xz, normalize( vec2( - wn.z, wn.x ) + 1e-5 ) ), st = texture2D( wsNoise, vec2( across * .9, vWeatherP.y * .035 ) ).g * .6 + texture2D( wsNoise, vec2( across * .23 + .4, vWeatherP.y * .02 ) ).g * .4;
float upright = 1. - smoothstep( .35, .8, abs( wn.y ) ), run = 0., washed = 0., drip = smoothstep( .46, .62, st );
for ( int i = 0; i < ${LEDGES}; i ++ ) { float d = wsLedge[ i ].x - vWeatherP.y; if ( d > 0. && wsLedge[ i ].z > 0. ) { float r = wsLedge[ i ].y * ( .22 + 2.6 * drip );
  run = max( run, wsLedge[ i ].z * smoothstep( 0., .05, d ) * exp( - pow( d / r, 1.4 ) ) * mix( .6, 1., drip ) ); washed = max( washed, ( 1. - drip ) * smoothstep( .1, .3, d ) * exp( - d / wsLedge[ i ].y * .8 ) ); } }
float pit = smoothstep( .66, .9, nf.b ) * wsLook.y;
float tone = 1. + wsLook.w * ( .42 * ( nm.g - .5 ) + .4 * ( nb.a - .5 ) + .22 * wsLay.x * ( nd.g - .5 ) ) + wsLook.y * .2 * ( nf.r - .5 ) - .22 * pit;
diffuseColor.rgb *= tone * ( 1. + .16 * washed * upright + .1 * smoothstep( .5, .9, wn.y ) ) * mix( vec3( 1. ), vec3( 1.05, 1., .9 ), clamp( ( nm.a - .4 ) * 2.2, - .6, 1. ) * wsLook.w );
float dirt = clamp( run * upright * ( .55 + .9 * nm.g ) + .28 * smoothstep( .54, .74, nb.g ) * wsLook.w + .4 * wsLay.y * smoothstep( - .35, - .9, wn.y ), 0., .86 );
diffuseColor.rgb = mix( diffuseColor.rgb, wsSoot * ( .6 + .8 * nm.g ), dirt );
float wet = 1. - smoothstep( wsDamp.x, wsDamp.x + wsDamp.y, vWeatherP.y + 1.6 * ( nm.g - .5 ) ), green = wsLook.x * ( smoothstep( .35, .85, wn.y ) * smoothstep( .4, .62, nm.a * .5 + nf.g * .5 ) + wet * .75 * smoothstep( .36, .6, nm.g ) );
diffuseColor.rgb = mix( diffuseColor.rgb, wsMoss * ( .5 + nf.g ), clamp( green, 0., .9 ) );`
// Uneven run-offs: a table with one row for every side of the house and ledge, across it the way along the wall. It holds [profile, length, strength] of the runs.
const WIDE = 4096, SIDES = 4
const uneven = /* glsl */`bool alongZ = abs( wn.x ) > abs( wn.z ); float way = alongZ ? vWeatherP.z : vWeatherP.x, side = ( alongZ ? 0. : 2. ) + step( 0., alongZ ? wn.x : wn.z );
float upright = 1. - smoothstep( .35, .8, abs( wn.y ) ), run = 0., washed = 0., sway = ( texture2D( wsNoise, vec2( way * .31, vWeatherP.y * .43 ) ).g - .5 ) * .09 + ( nf.r - .5 ) * .018, patchy = smoothstep( .4, .62, nm.g * .7 + nb.g * .3 );
for ( int i = 0; i < ${LEDGES}; i ++ ) { float d = wsLedge[ i ].x - vWeatherP.y; if ( d > 0. && wsLedge[ i ].z > 0. ) {
  vec4 t = texture2D( wsRuns, vec2( ( way + sway * smoothstep( 0., .8, d ) - wsSpan.x ) / wsSpan.y, ( side * ${LEDGES}. + float( i ) + .5 ) / ${LEDGES * SIDES}. ) );
  float q = d / ( wsLedge[ i ].y * 4.6 * max( t.g, .04 ) ), body = smoothstep( q * .7, q * .7 + .4, t.r ) * exp( - q * q * .55 ) * t.b;
  run = max( run, wsLedge[ i ].z * smoothstep( 0., .03, d ) * max( body, .7 * patchy * exp( - d / ( wsLedge[ i ].y * .3 ) ) ) ); washed = max( washed, smoothstep( .55, .7, nb.g ) * smoothstep( .1, .3, d ) * exp( - d / wsLedge[ i ].y ) ); } }
`
const evenRuns = colour.slice(colour.indexOf('float across'), colour.indexOf('float pit')), unevenColour = colour.replace(evenRuns, () => uneven).replace('.16 * washed', '.07 * washed')

function drawRuns(data, ledges, { places, corners, seed, from, span }) {
  const px = WIDE / span; data.fill(0)
  for (let i = 0; i < ledges.length; i++) if (ledges[i][2] > 0) for (let side = 0; side < SIDES; side++) {
    const r = randomFrom(seed * 7919 + i * 131 + side * 17 + 1), row = (side * LEDGES + i) * WIDE, used = [], along = side < 2 ? 2 : 0, y = ledges[i][0]
    const add = (at, k = 1) => {
      if (used.some(u => Math.abs(u - at) < .03)) return; used.push(at)
      const half = (.016 + .1 * r() ** 2.4 + (r() < .08 ? .16 : 0)) * k, long = .08 + .92 * r() ** 1.5, strong = .45 + .55 * r(), skew = .75 + .5 * r()
      for (let x = Math.max(0, Math.ceil((at - half - from) * px)); x <= Math.min(WIDE - 1, (at + half - from) * px); x++) {
        const t = (x / px + from - at) / half, v = (1 - Math.abs(t) ** (t < 0 ? skew : 1 / skew)) * 255, q = (row + x) * 4; if (v > data[q]) data.set([v, long * 255, strong * 255, 255], q)
      }
    }
    for (const p of places) if (p[1] - y > -.2 && p[1] - y < .9 && r() < .42) add(p[along] + (r() - .5) * .06)
    for (const c of corners) if (r() < .6) add(c[along ? 1 : 0] + (r() - .5) * .05, 1.25)
    // clusters of chance runs with long clean stretches between them
    for (let x = from; x < from + span;) { if (r() < .55) { const end = x + .3 + 1.6 * r(); while (x < end) { add(x); x += .05 + .55 * r() ** 1.6 } } x += .5 + 3 * r() }
  }
}
const relief = /* glsl */`
{ weatherW = ww; float h0 = weatherH( vWeatherP ); vec2 dh = vec2( weatherH( vWeatherP + dFdx( vWeatherP ) ), weatherH( vWeatherP + dFdy( vWeatherP ) ) ) - h0;
  vec3 sx = dFdx( - vViewPosition ), sy = dFdy( - vViewPosition ), r1 = cross( sy, normal ), r2 = cross( normal, sx ); float det = dot( sx, r1 );
  normal = normalize( abs( det ) * normal - sign( det ) * ( dh.x * r1 + dh.y * r2 ) ); }`

/**
 * Stone that has stood outside: grain, bedding, stains, dark run-offs below ledges, moss on what lies flat and a green foot.
 * `ledges` are up to 12 [y, reach, strength]: heights in the world below which soot runs down. `damp` [y, fade] keeps walls green up to y, fading out over `fade` metres.
 * `low` and `high` [y, colour] change the stone below and above a height. Heights count in world metres, so move the model first.
 * `bedding` is the strength of the level layers of the stone, 0 for plaster and other work without a direction. `undersides` is the soot on faces that look down.
 * `runs` { seed, places, corners, from, span } gives every run-off its own place, width, length and strength, with clean stretches between them; `true` takes the defaults. See `startRunOffs`.
 * Other options go to the MeshStandardMaterial, for example `vertexColors` for the tone of single stones or `map`.
 */
export function createWeatheredStone({ stone = 0xb9ab8c, soot = 0x3c372f, moss = .35, mossColor = 0x4d5427, damp, low, high, ledges = [], grain = 1, relief: depth = 1, contrast = 1, bedding = 1, undersides = 1, roughness = .94, runs, ...rest } = {}) {
  const pair = v => v === undefined || Array.isArray(v) && v.length === 2 && Number.isFinite(v[0])
  if (![moss, grain, depth, contrast, bedding, undersides].every(v => v >= 0) || moss > 1) throw new RangeError('Weathering needs a moss from 0 to 1 and other strengths from zero.')
  if (!Array.isArray(ledges) || ledges.length > LEDGES || ledges.some(l => l.length !== 3 || !l.every(Number.isFinite) || !(l[1] > 0) || !(l[2] >= 0 && l[2] <= 1))) throw new RangeError(`Give up to ${LEDGES} ledges as [y, reach, strength].`)
  if (![damp, low, high].every(pair) || damp && !(damp[1] > 0)) throw new RangeError('damp, low and high start with a height.')
  const material = new MeshStandardMaterial({ roughness, ...rest }), uniforms = {
    wsNoise: { value: weatherNoise() }, wsSoot: { value: new Color(soot) }, wsMoss: { value: new Color(mossColor) }, wsDamp: { value: new Vector2(...damp ?? [-1e4, 1]) },
    wsZone: { value: new Vector2(low?.[0] ?? -1e6, high?.[0] ?? 1e6) }, wsLow: { value: new Color(low?.[1] ?? stone) }, wsMid: { value: new Color(stone) }, wsHigh: { value: new Color(high?.[1] ?? stone) },
    wsLook: { value: [moss, grain, depth, contrast] }, wsLay: { value: new Vector2(bedding, undersides) }, wsLedge: { value: Array.from({ length: LEDGES }, (_, i) => ledges[i] ?? [-1e6, 1, 0]).flat() }
  }
  material.name = 'weathered'; material.userData.weathering = uniforms
  if (runs) {
    const table = new DataTexture(new Uint8Array(WIDE * SIDES * LEDGES * 4), WIDE, SIDES * LEDGES, RGBAFormat); table.magFilter = table.minFilter = LinearFilter
    uniforms.wsRuns = { value: table }; uniforms.wsSpan = { value: new Vector2() }; material.addEventListener('dispose', () => table.dispose()); startRunOffs(material, runs === true ? {} : runs)
  }
  material.onBeforeCompile = s => {
    Object.assign(s.uniforms, uniforms)
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\nvarying vec3 vWeatherP; varying vec3 vWeatherN;').replace('#include <begin_vertex>', `#include <begin_vertex>
      { vec4 q = vec4( position, 1. ); vec3 n = normal;
      #ifdef USE_INSTANCING
        q = instanceMatrix * q; n = mat3( instanceMatrix ) * n;
      #endif
      vWeatherP = ( modelMatrix * q ).xyz; vWeatherN = normalize( mat3( modelMatrix ) * n ); }`)
    s.fragmentShader = s.fragmentShader.replace('#include <common>', '#include <common>' + head + (runs ? '\nuniform sampler2D wsRuns; uniform vec2 wsSpan;' : '')).replace('#include <color_fragment>', '#include <color_fragment>' + (runs ? unevenColour : colour)).replace('#include <normal_fragment_maps>', '#include <normal_fragment_maps>' + relief)
  }
  material.customProgramCacheKey = () => runs ? 'weathered runs' : 'weathered'
  return material
}

/**
 * Draw the uneven run-offs of a stone made with `runs` again, for example once the balusters stand.
 * Some runs start at `places` [x, y, z] just above a ledge and at `corners` [x, z] below every ledge, the others by chance. `from` and `span` are the metres along x and z the table covers.
 */
export function startRunOffs(material, { places = [], corners = [], seed = 1, from = -30, span = 80 } = {}) {
  const u = material?.userData?.weathering; if (!u?.wsRuns) throw new TypeError('Give a weathered stone made with `runs`.')
  if (!(span > 0) || ![from, span, seed].every(Number.isFinite) || !places.every(p => p.length === 3 && p.every(Number.isFinite)) || !corners.every(c => c.length === 2 && c.every(Number.isFinite))) throw new RangeError('Run-offs need places [x, y, z], corners [x, z], a seed and a span above zero.')
  const l = u.wsLedge.value, ledges = []; for (let i = 0; i < l.length; i += 3) ledges.push(l.slice(i, i + 3)) // a ledge keeps its row
  drawRuns(u.wsRuns.value.image.data, ledges, { places, corners, seed, from, span }); u.wsSpan.value.set(from, span); u.wsRuns.value.needsUpdate = true
}
