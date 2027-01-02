import { Color, DataTexture, LinearFilter, LinearMipmapLinearFilter, MeshStandardMaterial, RepeatWrapping, RGBAFormat, ShaderChunk, Vector2, Vector3, Vector4 } from 'three'
import { plasterFinishes } from './finishes.js'
import { ageTile, plasterAge, plasterTile, random } from './tiles.js'

/** `ultra` is for close views and renderings: twice the resolution and finer steps. `high` marches relief and its shadows near the camera, `medium` keeps normals, joints and ageing, `low` is one small texture and a few operations. */
export const plasterDetail = {
  ultra: { size: 2048, age: 2048, steps: 32, near: 12 },
  high: { size: 1024, age: 1024, steps: 10, near: 7 },
  medium: { size: 512, age: 512, steps: 0, near: 0 },
  low: { size: 256, age: 256, steps: 0, near: 0 }
}
/** Thickness of the lost render in metres. */
export const lost = .016
// Thickness of its finishing coat.
const coat = '.004'
const none = { cracks: 0, patches: 0, loss: 0, damp: 0, runoff: 0, soot: 0, fade: 0 }
/** Ready mixtures of the ageing controls, each from 0 to 1. */
export const plasterWeathering = {
  new: { ...none },
  light: { ...none, cracks: .15, damp: .15, runoff: .2, soot: .12, fade: .15 },
  moderate: { cracks: .4, patches: .25, loss: .08, damp: .4, runoff: .45, soot: .3, fade: .35 },
  heavy: { cracks: .8, patches: .5, loss: .4, damp: .75, runoff: .75, soot: .55, fade: .7 }
}

function texture(data, size) {
  const t = new DataTexture(data, size, size, RGBAFormat)
  t.wrapS = t.wrapT = RepeatWrapping; t.magFilter = LinearFilter; t.minFilter = LinearMipmapLinearFilter; t.generateMipmaps = true; t.anisotropy = 8; t.needsUpdate = true
  return t
}
// Sand under the finish, seen from less than two metres. 64 KB, repeats every 0.19 m.
function sand() {
  const n = 128, r = random(5), z = Float32Array.from({ length: n * n }, r), d = new Uint8Array(n * n * 4), at = (i, j) => z[((j + n) % n) * n + (i + n) % n]
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) d.set([(at(i + 1, j) - at(i - 1, j)) * 127 + 128, (at(i, j + 1) - at(i, j - 1)) * 127 + 128, at(i, j) * 255, r() * 255], (j * n + i) * 4)
  return texture(d, n)
}

const vertexHead = `#include <common>
varying vec3 vPlWorld; varying vec3 vPlNormal; varying vec2 vPlWall; uniform vec3 plOrigin; uniform float plUnit;
#ifdef PL_GROUND
attribute float plasterGround; varying float vPlGround;
#endif
#ifdef PL_FACE
attribute vec4 plasterFace; attribute vec3 plasterEdge; varying vec4 vPlFace; varying vec3 vPlEdge; uniform float plClear;
#endif`
const vertexBody = `#include <project_vertex>
{
  vec4 plP = vec4( transformed, 1. ); vec3 plN = objectNormal;
  #ifdef USE_INSTANCING
    plP = instanceMatrix * plP; plN = mat3( instanceMatrix ) * plN;
  #endif
  vPlWorld = ( modelMatrix * plP ).xyz * plUnit; vPlNormal = normalize( mat3( modelMatrix ) * plN );
  vec3 t = vec3( vPlNormal.z, 0., -vPlNormal.x ); float l = length( t ); t = l > .02 ? t / l : vec3( 1., 0., 0. );
  #ifdef PL_UV
    vPlWall = uv;
  #else
    vPlWall = vec2( dot( vPlWorld - plOrigin, t ), dot( vPlWorld - plOrigin, cross( vPlNormal, t ) ) );
  #endif
  #ifdef PL_FACE
    vPlFace = plasterFace; vPlEdge = plasterEdge;
  #endif
  #ifdef PL_GROUND
    vPlGround = plasterGround * plUnit;
  #endif
}`

const fragmentHead = `#include <common>
varying vec3 vPlWorld; varying vec3 vPlNormal; varying vec2 vPlWall;
uniform sampler2D plTile, plAge, plSand; uniform vec4 plMeasure, plTurn, plAgeA, plAgeB, plAshlar, plBond; uniform vec3 plBase, plMasonColor, plMortar; uniform float plUnit, plGround, plSpread, plVary, plPitch; uniform vec2 plRows, plRows2;
vec2 plPx2;
#ifdef PL_LOSS
uniform sampler2D plMason; uniform vec4 plMasonSize;
#endif
#ifdef PL_GROUND
varying float vPlGround;
#endif
vec2 plDx, plDy, plShiftA, plShiftB; float plMix, plPx, plFine, plTop, plRough, plDepth, plBare; vec2 plSlope; vec3 plT, plB, plN;
float plHash( float n ) { return fract( sin( n * 91.17 ) * 4375.85 ); }
vec2 plInto( vec2 w ) { return vec2( w.x * plTurn.x + w.y * plTurn.y, w.y * plTurn.x - w.x * plTurn.y ) / plMeasure.xy; }
vec2 plShift( float i ) { return vec2( floor( plHash( i + plTurn.z ) * plRows.y ) / plRows.y, floor( plHash( i + 37.3 + plTurn.z ) * plRows.x ) / plRows.x ); }
vec4 plRead( vec2 uv ) { return mix( textureGrad( plTile, uv + plShiftA, plDx, plDy ), textureGrad( plTile, uv + plShiftB, plDx, plDy ), plMix ); }
#ifdef PL_ASHLAR
// x: height of a block face or joint, y: depth into the joint 0..1. z: number of the block
vec3 plBlock( vec2 w ) {
  float row = floor( w.y / plAshlar.y ), x = w.x / plAshlar.x + mod( row, 2. ) * plBond.x, col = floor( x );
  vec2 c = vec2( fract( x ) * plAshlar.x, w.y - row * plAshlar.y ), e = min( c, plAshlar.xy - c );
  if ( plBond.y < .5 ) { e.x = 1e3; col = 0.; }
  float half_ = plAshlar.z * .5; vec2 soft = max( vec2( plBond.z ), plPx2 * .8 ), line = clamp( ( half_ + soft - e ) / soft, 0., 1. ) * min( vec2( 1. ), ( half_ + plBond.z * .5 ) / ( plPx2 * .6 + 1e-5 ) ); float cut = max( line.x, line.y );
  float face = plBond.w * min( 1., min( ( e.x - half_ ) / ( plAshlar.x * .5 - half_ ), ( e.y - half_ ) / ( plAshlar.y * .5 - half_ ) ) );
  return vec3( max( face, 0. ) * ( 1. - cut ) - plAshlar.w * cut, cut, row * 17.3 + col * 5.1 );
}
#endif
#ifdef PL_FACE
// Place on the front, distances to both corners; one number for each corner, depth behind the face.
varying vec4 vPlFace; varying vec3 vPlEdge; uniform float plSink;
#endif
#ifdef PL_LOSS
vec2 plGx, plGy; // Fixed gradients: this is read inside branches and after parallax.
float plLost( vec2 w ) {
  // Two layings of the pattern take turns over a wall, so that no gap comes back after a few metres.
  vec2 o = plTurn.zw * 1.7, a = w / ${ageTile.width}. + o, b = vec2( -w.x * .83, w.y * .83 ) / ${ageTile.width}. + o.yx, gx = plGx / ${ageTile.width}., gy = plGy / ${ageTile.width}.;
  float m = smoothstep( .3, .7, textureLod( plAge, w * .0371 + o, 0. ).a ), f = mix( textureGrad( plAge, a, gx, gy ).g, textureGrad( plAge, b, gx, gy ).g, m );
  return ( f - .5 ) / sqrt( m * m + ( 1. - m ) * ( 1. - m ) ) + .5 + ( textureGrad( plAge, w * 1.31 + .4, plGx * 1.31, plGy * 1.31 ).g - .5 ) * .035; }
// How much render is gone. Edges stay sharp up close and soften with distance.
// With coat = 1 it asks for the finishing coat alone, which breaks away wider than the render below it.
float plGone( vec2 w, float bias, float coat ) {
  float f, cut = plAgeA.z * .42 + bias; if ( plAgeA.z <= 0. ) return 0.;
  coat *= .012 + .13 * smoothstep( .45, .85, textureGrad( plAge, w * .31 + plTurn.wz, plGx * .31, plGy * .31 ).a );
  #ifdef PL_FACE
  if ( vPlEdge.z < plSink ) {
    // Towards a corner both walls follow one pattern, so the gaps meet.
    vec2 q = vPlFace.xy + w - vPlWall, d = max( vPlFace.zw + vec2( w.x - vPlWall.x, vPlWall.x - w.x ), 0. ); f = plLost( q ); float wide = .16 + .7 * textureLod( plAge, q * .47, 0. ).a; // No straight line where that begins.
    if ( d.x < wide ) f = mix( plLost( vec2( vPlEdge.x + d.x, q.y ) ), f, smoothstep( .02, wide, d.x ) );
    if ( d.y < wide ) f = mix( plLost( vec2( vPlEdge.y + d.y, q.y ) ), f, smoothstep( .02, wide, d.y ) );
    coat *= smoothstep( .02, .3, min( d.x, d.y ) );
  } else
  #endif
  #ifdef PL_FACE
    f = plLost( w + vPlFace.xy - vPlWall );
  #else
    f = plLost( w );
  #endif
  cut += coat; float e = .006 + plPx * .1; return cut <= .001 ? 0. : smoothstep( cut + e, cut - e, f );
}
float plBias;
float plGone( vec2 w, float bias ) { return plGone( w, bias, 0. ); }
#endif
// Cracks and repairs: laid in two ways that take turns; both fade out where they change over.
vec2 plOdd( vec2 w, out vec2 turn, out float full ) {
  #ifdef PL_FACE
    w += vPlFace.xy - vPlWall;
  #endif
  vec2 o = plTurn.zw * 1.7; float m = textureLod( plAge, w * .0413 + o.yx, 0. ).a - .5; full = smoothstep( .01, .06, abs( m ) ); turn = m < 0. ? vec2( 1. ) : vec2( -1., 1. ); return w * turn / ${ageTile.width}. + ( m < 0. ? o : o.yx );
}
// Height above the deepest point in metres.
float plHeight( vec2 w ) {
  vec2 s = plMix < .5 ? plShiftA : plShiftB; float h = textureGrad( plTile, plInto( w ) + s, plDx, plDy ).b * plMeasure.z;
  #ifdef PL_ASHLAR
    vec3 b = plBlock( w ); h = h * ( 1. - .7 * b.y ) + b.x;
  #endif
  #ifdef PL_LOSS
    #if defined( PL_CORE )
      h = mix( h, plMeasure.z * .5 - plSink, plGone( w, plBias ) );
    #else
      h -= ${coat} * plGone( w, plBias, 1. );
    #endif
    #if defined( PL_CORE )
    #elif defined( PL_CUT )
      if ( vPlEdge.z >= plSink ) h -= ${lost} * plGone( w, plBias );
    #else
      h -= ${lost} * plGone( w, plBias );
    #endif
  #endif
  return h;
}
#if PL_STEPS > 0
float plShade( vec3 dir ) {
  float n = dot( dir, plN ); if ( n <= 0. ) return 1.;
  vec2 go = vec2( dot( dir, plT ), dot( dir, plB ) ) / max( n, .04 ); float s = length( go ), room = max( plTop - plDepth, 0. ), near = ( 1. - smoothstep( float( PL_NEAR ) * .5, float( PL_NEAR ), length( vViewPosition ) * plUnit ) ) * smoothstep( .3, .15, plFine / plPitch ), dark = 0.;
  float reach = min( room, .09 / max( s, .001 ) );
  if ( near > 0. ) { float j = fract( 52.98 * fract( dot( gl_FragCoord.xy, vec2( .0671, .00584 ) ) ) );
    for ( int i = 0; i < PL_STEPS; i++ ) { float k = ( float( i ) + .35 + .65 * j ) / float( PL_STEPS ); k *= k; float up = reach * k; dark = max( dark, ( plHeight( plAt + go * up ) - plDepth - up - .00012 ) / ( .0004 + .05 * s * up ) ); }
  }
  return mix( 1. / ( 1. + plSpread * plSpread * s * .5 ), 1. - clamp( dark, 0., 1. ), near );
}
#else
float plShade( vec3 dir ) { float n = dot( dir, plN ); if ( n <= 0. ) return 1.; return 1. / ( 1. + plSpread * plSpread * sqrt( max( 0., 1. - n * n ) ) / max( n, .04 ) * .5 ); }
#endif
`.replace('vec2 plSlope;', 'vec2 plSlope, plAt;')

const fragmentBody = `#include <color_fragment>
{
  plN = normalize( vNormal ); plT = normalize( ( viewMatrix * vec4( normalize( abs( vPlNormal.y ) > .9998 ? vec3( 1., 0., 0. ) : vec3( vPlNormal.z, 0., -vPlNormal.x ) ), 0. ) ).xyz ); plB = cross( plN, plT );
  #ifdef PL_UV
    // Follow the unrolled coordinates, for instance round an arch.
    { vec3 px = dFdx( vViewPosition ), py = dFdy( vViewPosition ); vec2 a = dFdx( vPlWall ), b = dFdy( vPlWall ); vec3 u = cross( py, plN ) * a.x + cross( plN, px ) * b.x, v = cross( py, plN ) * a.y + cross( plN, px ) * b.y; float m = max( dot( u, u ), dot( v, v ) ); if ( m > 0. ) { m = inversesqrt( m ) * ( dot( cross( px, py ), plN ) < 0. ? -1. : 1. ); plT = normalize( -u * m ); plB = normalize( -v * m ); if ( dot( cross( plT, plB ), plN ) < 0. ) { plT = -plT; plB = -plB; } } }
  #endif
  if ( ! gl_FrontFacing ) { plN = -plN; }
  vec2 w = vPlWall; plPx2 = fwidth( w ); plPx = max( length( dFdx( w ) ), length( dFdy( w ) ) ); plFine = sqrt( abs( dFdx( w.x ) * dFdy( w.y ) - dFdx( w.y ) * dFdy( w.x ) ) ); plDx = dFdx( plInto( w ) ); plDy = dFdy( plInto( w ) );
  { float k = 1. + .9 * smoothstep( .26, .5, plFine / plPitch ); plDx *= k; plDy *= k; } // Bumps of only a few pixels would shimmer.
  plBare = 0.; plTop = plMeasure.z; plAt = w;
  float ground = plGround;
  #ifdef PL_GROUND
    ground = vPlGround;
  #endif
  float above = vPlWorld.y - ground; vec2 far_ = vec2( dot( vPlWorld.xz, vec2( .83, .56 ) ), vPlWorld.y );
  vec4 broad = texture2D( plAge, far_ * .043 + plTurn.zw ), mid = texture2D( plAge, w * .121 + plTurn.zw ), fine = texture2D( plAge, w * .83 );
  // The tile is laid with shifting offsets, so that no repeat shows. Shifts keep to whole grooves.
  float pick = mid.a * 9., i = floor( pick ); plShiftA = plShift( i ); plShiftB = plShift( i + 1. ); plMix = smoothstep( .42, .58, pick - i );
  #if PL_LOW
    plShiftA = vec2( 0. ); plMix = 0.;
  #endif
  #ifdef PL_ASHLAR
    plTop += max( plBond.w, 0. );
  #endif
  #ifdef PL_LOSS
    plBias = plAgeA.z * ( .16 * smoothstep( 1.4, 0., above ) + ( broad.a - .5 ) * .3 );
    plGx = dFdx( vPlWall ); plGy = dFdy( vPlWall );
    #ifdef PL_CUT
      if ( vPlEdge.z < plSink && plGone( w, plBias ) > .5 ) discard;
    #endif
  #endif
  #if PL_STEPS > 0
  {
    // Parallax: walk along the view into the relief.
    vec3 eye = normalize( vViewPosition ); float n = max( dot( eye, plN ), .12 ), close = ( 1. - smoothstep( float( PL_NEAR ) * .35, float( PL_NEAR ) * .7, length( vViewPosition ) * plUnit ) ) * smoothstep( .3, .15, plFine / plPitch );

    #if defined( PL_CORE ) && defined( PL_LOSS )
      bool walk = true; float sink = plSink;
    #else
      bool walk = plMeasure.z > .003; const float sink = 0.;
    #endif
    if ( close > 0. && walk ) { vec2 run = -vec2( dot( eye, plT ), dot( eye, plB ) ) / n * close; float total = plTop, at = 0., was = 0., gap = 0.;
      #ifdef PL_ASHLAR
        total += plAshlar.w;
      #endif
      float middle = plMeasure.z * .5 - sink; total = max( total, plTop - middle ); float stride = total / float( PL_STEPS );
      for ( int k = 0; k <= PL_STEPS; k++ ) { float depth = stride * float( k ), h = plHeight( w + run * ( depth - ( plTop - middle ) ) ); if ( h >= plTop - depth ) { float d = h - ( plTop - depth ); at = depth - stride * ( k == 0 ? 0. : d / max( d + gap, 1e-6 ) ); break; } gap = plTop - depth - h; at = depth; }
      plAt = w + run * ( at - ( plTop - middle ) ); }
  }
  #endif
  w = plAt; vec2 uv = plInto( w ); vec4 tile = plRead( uv ); vec2 s = ( tile.rg * 255. - 128. ) / 127. * plMeasure.w; plSlope = vec2( s.x * plTurn.x - s.y * plTurn.y, s.x * plTurn.y + s.y * plTurn.x );
  float tone = tile.a + .5, hollow = 1. - tile.b;
  #if ! PL_LOW
    float seen = smoothstep( .004, .0008, plFine ); vec4 grain = texture2D( plSand, w * 5.3 ); plSlope += ( grain.rg - .5 ) * .34 * seen; tone *= 1. + ( grain.b - .5 ) * .16 * seen;
  #endif
  vec3 c = diffuseColor.rgb; plRough = .93;
  c *= 1. + ( broad.a - .5 ) * .16 * plVary + ( mid.a - .5 ) * .1 * plVary + ( fine.a - .5 ) * .05 * plVary;
  float keep = 1.; // Cracks spare fresh repairs.
  #ifdef PL_PATCHES
  {
    vec2 turn; float full; vec2 q = plOdd( w + ( vec2( fine.a, texture2D( plAge, w * .83 + .41 ).a ) - .5 ) * .028, turn, full ); vec4 p = textureGrad( plAge, q, dFdx( vPlWall ) / ${ageTile.width}., dFdy( vPlWall ) / ${ageTile.width}. ); float d = ( ( p.b - .5 ) * 2. - ( 1. - plAgeA.y ) * .85 ) * ${ageTile.patch} - .1 * ( 1. - full ), m = smoothstep( -.003 - plPx, .003 + plPx, d ), rim = ( 1. - smoothstep( .0008, .003 + plPx * 1.5, abs( d + .001 ) ) ) * smoothstep( .4, .8, texture2D( plAge, w * 1.9 ).a );
    vec4 sweep = texture2D( plAge, vec2( w.x * 1.1 + w.y * .5, w.y * 2.3 - w.x * .5 ) );
    float k = clamp( mid.g * 1.4 - .2 + ( broad.g - .5 ) * .6, 0., 1. ); plSlope *= 1. - .72 * m; plSlope += m * ( vec2( sweep.a, sweep.g ) - .5 ) * .07; hollow = mix( hollow, .5, m * .7 ); tone = mix( tone, 1., m * .6 ); c = mix( c, mix( c, plBase, .55 ) * ( .76 + .42 * k ), m * .85 ); c *= 1. - .22 * rim; keep -= .7 * m;
  }
  #endif
  #ifdef PL_ASHLAR
    vec3 block = plBlock( w ); float e = max( .0008, plPx * .5 ), hx = plBlock( w + vec2( e, 0. ) ).x - plBlock( w - vec2( e, 0. ) ).x, hy = plBlock( w + vec2( 0., e ) ).x - plBlock( w - vec2( 0., e ) ).x;
    plSlope = plSlope * ( 1. - .75 * block.y ) + clamp( vec2( hx, hy ) / ( 2. * e ), -2.5, 2.5 ); c *= ( 1. - .32 * block.y * min( 1., plAshlar.w * 80. ) ) * ( 1. + ( plHash( block.z ) - .5 ) * .07 * plVary * ( 1. - block.y ) );
  #endif
  c *= tone;
  #ifdef PL_FADE
    // Limewash goes first where rain and wind reach it: on the crests and in large soft areas.
    float worn = smoothstep( .98 - plAgeB.z, 1.62 - plAgeB.z, broad.a * .5 + mid.a * .3 + fine.a * .3 + ( tile.b - .5 ) * .5 ); vec3 grey = vec3( dot( c, vec3( .3, .59, .11 ) ) ); c = mix( c, mix( c, grey * 1.1, .4 ), plAgeB.z * .6 ); c = mix( c, plBase * tone * ( .94 + .12 * fine.a ), worn * .8 );
  #endif
  #ifdef PL_CRACKS
  {
    vec2 q = w + ( vec2( texture2D( plAge, w * .7 ).a, texture2D( plAge, w * .7 + .37 ).a ) - .5 ) * .03; vec2 turn, gx = dFdx( vPlWall ) / ${ageTile.width}., gy = dFdy( vPlWall ) / ${ageTile.width}.; float full; vec2 at = plOdd( q, turn, full ); float px = plRows2.x, cell = px * ${ageTile.width}.;
    float d = textureGrad( plAge, at, gx, gy ).r * ${ageTile.crack}, dx = textureGrad( plAge, at + vec2( px, 0. ), gx, gy ).r * ${ageTile.crack} - textureGrad( plAge, at - vec2( px, 0. ), gx, gy ).r * ${ageTile.crack}, dy = textureGrad( plAge, at + vec2( 0., px ), gx, gy ).r * ${ageTile.crack} - textureGrad( plAge, at - vec2( 0., px ), gx, gy ).r * ${ageTile.crack}; vec2 away = vec2( dx, dy ) * turn / ( 2. * cell );
    d = mix( max( abs( dx ), abs( dy ) ) * .5, d, smoothstep( .45, .9, d / cell ) ) + ( texture2D( plAge, w * 7.3 ).a - .5 ) * .0007; // Between the samples the two sides tell where the line is.
    float open = keep * full * smoothstep( 1.02 - plAgeA.x, 1.12 - plAgeA.x, broad.g * .6 + mid.g * .5 + .12 ), wide = ( .0003 + .0014 * plAgeA.x * fine.a * fine.a ) * open, soft = max( plPx * .8, .0005 ), line = open * ( 1. - smoothstep( wide, wide + soft, d ) ) * min( 1., wide * 2.6 / soft + .12 );
    c *= 1. - .78 * line; c *= 1. - .1 * open * ( 1. - smoothstep( 0., .012, d ) );
    // Broken lips turn away from the crack.
    plSlope += away * open * .7 * smoothstep( wide + .003, wide, d ) * smoothstep( .003, .0008, plFine );
  }
  #endif
  #ifdef PL_SOOT
    // Rain washes the open face. Soot stays in hollows, joints and sheltered streaks.
    { float veil = texture2D( plAge, vec2( far_.x * .31, far_.y * .045 ) ).a, m = plAgeB.y * clamp( .25 + veil * .75 + ( broad.a - .5 ) * .7 + ( hollow - .5 ) * .7, 0., 1.4 );
    #ifdef PL_ASHLAR
      m += plAgeB.y * block.y * .5;
    #endif
    c *= mix( vec3( 1. ), vec3( .3, .29, .28 ), clamp( m * .72, 0., .8 ) ); }
  #endif
  #ifdef PL_RUNOFF
    { float a = texture2D( plAge, vec2( far_.x * .97, far_.y * .037 + .2 ) ).a, b = texture2D( plAge, vec2( far_.x * 2.9, far_.y * .06 ) ).a, m = smoothstep( .62, .95, a * .7 + b * .36 ) * plAgeB.x; c *= mix( vec3( 1. ), vec3( .66, .64, .6 ), m * .75 ); c = mix( c, c * 1.16, smoothstep( .3, .08, a ) * plAgeB.x * .4 ); }
  #endif
  #ifdef PL_LOSS
  {
    plBare = plGone( w, plBias );
    #ifdef PL_CUT
      if ( vPlEdge.z < plSink ) plBare = 0.; // The wall behind shows through the gap.
    #endif
    float e = max( .0022, plPx ); vec2 g = vec2( plGone( w + vec2( e, 0. ), plBias ) - plGone( w - vec2( e, 0. ), plBias ), plGone( w + vec2( 0., e ), plBias ) - plGone( w - vec2( 0., e ), plBias ) ) / ( 2. * e );
    vec4 m = texture2D( plMason, w / plMasonSize.xy ); float stone = smoothstep( .22, .5, m.b ), rim = plGone( w, plBias, 1. ) * ( 1. - plBare ); vec2 lip = vec2( plGone( w + vec2( e, 0. ), plBias, 1. ) - plGone( w - vec2( e, 0. ), plBias, 1. ), plGone( w + vec2( 0., e ), plBias, 1. ) - plGone( w - vec2( 0., e ), plBias, 1. ) ) / ( 2. * e ); float smear = smoothstep( .5, .85, fine.g * .75 + texture2D( plAge, w * 2.3 ).a * .4 ); vec3 wall = mix( plMortar, mix( plMasonColor * ( 1. + ( mid.a - .5 ) * .4 ), plMortar, .12 + .6 * smear ), stone ) * ( m.a + .5 );
    // The finishing coat breaks away first, so undercoat shows round the bare wall.
    plSlope = mix( plSlope, plSlope * .5 + ( vec2( fine.a, mid.a ) - .5 ) * .2, rim ) - clamp( lip * ${coat}, -1.2, 1.2 ) * ( 1. - plBare ); c = mix( c, plBase * ( .72 + .3 * fine.a ) * ( 1. + ( texture2D( plAge, w * 3.1 ).a - .5 ) * .2 ), rim * .9 ); c = mix( c, wall * ( .86 + .3 * fine.a ), plBare ); plSlope = mix( plSlope, ( m.rg * 255. - 128. ) / 127. * plMasonSize.z, plBare ) - clamp( g * .016, -1.6, 1.6 ); hollow = mix( hollow, .5, plBare );
  }
  #endif
  #ifdef PL_DAMP
  {
    float edge = plAgeB.w * ( .45 + 1.1 * texture2D( plAge, vec2( far_.x * .13, .31 ) ).a + .28 * mid.a + .12 * fine.a ), t = ( above ) / max( edge, .01 ), wet = smoothstep( 1.02, .8, t ), salt = smoothstep( .78, 1., t ) * smoothstep( 1.22, 1.02, t ) * ( .2 + .8 * smoothstep( .35, .8, texture2D( plAge, w * 1.7 ).a ) ) * smoothstep( .3, .75, mid.a + ( fine.a - .5 ) * .5 ), moss = smoothstep( .32, 0., above ) * smoothstep( .35, .8, mid.g ) * plAgeB.w;
    float strong = min( 1., plAgeB.w * 1.6 ); c *= mix( vec3( 1. ), vec3( .6, .57, .52 ), wet * strong ); c = mix( c, vec3( .74, .72, .67 ), salt * .34 * strong ); c = mix( c, vec3( .09, .1, .055 ), moss * .5 ); plRough -= .14 * wet * strong;
  }
  #endif
  // Splashed dirt along the foot of the wall.
  c *= 1. - .16 * smoothstep( .3, 0., above ) * plAgeA.w * ( .5 + fine.a );
  diffuseColor.rgb = max( c, 0. );
  #if PL_STEPS > 0
    plDepth = plHeight( w );
  #endif
}`

const lights = ShaderChunk.lights_fragment_begin.replace(/getDirectionalLightInfo\( directionalLight, directLight \);/g, '$&\n\t\tdirectLight.color *= plShade( directLight.direction );')
const features = { cracks: 'PL_CRACKS', patches: 'PL_PATCHES', loss: 'PL_LOSS', damp: 'PL_DAMP', runoff: 'PL_RUNOFF', soot: 'PL_SOOT', fade: 'PL_FADE' }

function ashlarPlan(finish, change) {
  if (change === null || (!finish.ashlar && !change)) return null
  const a = { course: .42, length: .84, joint: .012, depth: .008, bevel: .004, rise: 0, bond: .5, upright: true, ...finish.ashlar, ...change }
  if (!(a.course > a.joint + 2 * a.bevel) || !(a.length > a.joint + 2 * a.bevel) || !(a.joint >= 0) || !(a.depth >= 0) || !(a.bevel > 0) || !(a.rise >= 0)) throw new RangeError('Invalid ashlar measures.')
  return a
}

/**
 * One finish with its colour and age. `material` fits any wall: it takes its coordinates from the place of the wall in metres.
 * `curved` and `plain` need UVs in metres; `plain` leaves joints to real relief. `reveal` keeps only level joints.
 * Needs `WebGLRenderer`. Other renderers show the plain colour.
 */
export function createPlaster({ finish = 'smooth', colour, base = 0xb5a78e, weathering = 'light', age = {}, seed = 1, detail = 'high', turn = 0, ashlar, masonry = 'brick', masonColour, mortarColour = 0xa89a84, ground = 0, groundAttribute = false, variation = 1, unit = 1, origin = [0, 0, 0], shared, ...options } = {}) {
  const F = plasterFinishes[finish], D = plasterDetail[detail]
  if (![turn, ground, variation].every(Number.isFinite)) throw new RangeError('Choose finite turn, ground and variation values.')
  if (!Number.isFinite(unit) || unit <= 0) throw new RangeError('Choose a finite unit above zero.')
  if (!Object.hasOwn(plasterFinishes, finish)) throw new RangeError('Unknown plaster finish: ' + finish)
  if (!Object.hasOwn(plasterDetail, detail)) throw new RangeError('Choose the detail ultra, high, medium or low.')
  if (!Object.hasOwn(plasterWeathering, weathering)) throw new RangeError('Choose the weathering new, light, moderate or heavy.')
  if (!['brick', 'rubble'].includes(masonry)) throw new RangeError('Choose brick or rubble masonry.')
  if (!Number.isInteger(seed)) throw new TypeError('Expected an integer seed.')
  const own = !shared, set = shared ?? createPlasterSet(), blocks = ashlarPlan(F, ashlar), state = { ...plasterWeathering[weathering] }
  const check = change => { for (const [k, v] of Object.entries(change)) { if (!Object.hasOwn(none, k)) throw new RangeError('Unknown ageing control: ' + k); if (!Number.isFinite(v) || v < 0 || v > 1) throw new RangeError('Ageing runs from 0 to 1: ' + k) } }
  check(age); Object.assign(state, age)
  const t = set.tile(F.tile, D.size), r = random(seed * 31 + 7), angle = turn * Math.PI / 180, on = new Set()
  const uniforms = {
    plTile: { value: t.texture }, plAge: { value: set.age(D.age) }, plSand: { value: set.sand() }, plMason: { value: null }, plMasonSize: { value: new Vector4(1, 1, 1, .01) },
    plMeasure: { value: new Vector4(t.width, t.height, t.relief, t.slope) }, plRows: { value: new Vector2(t.rows || 1024, t.columns || 1024) }, plRows2: { value: new Vector2(1 / D.age, 0) }, plTurn: { value: new Vector4(Math.cos(angle), Math.sin(angle), r() * 9, r() * 9) }, plSpread: { value: t.spread }, plPitch: { value: t.pitch }, plVary: { value: variation },
    plAgeA: { value: new Vector4() }, plAgeB: { value: new Vector4() }, plBase: { value: new Color(base) }, plMasonColor: { value: new Color(masonColour ?? (masonry === 'brick' ? 0x8a5b48 : 0x8f8475)) }, plMortar: { value: new Color(mortarColour) },
    plAshlar: { value: new Vector4(1, 1, 0, 0) }, plBond: { value: new Vector4() }, plGround: { value: ground / unit }, plOrigin: { value: new Vector3(...origin).divideScalar(unit) }, plUnit: { value: 1 / unit }, plSink: { value: lost + (blocks?.depth ?? 0) }, plClear: { value: lost + (blocks?.depth ?? 0) + (blocks?.rise ?? 0) }
  }
  if (blocks) uniforms.plAshlar.value.set(blocks.length, blocks.course, blocks.joint, blocks.depth)
  const made = new Map()
  const refresh = () => {
    const s = state; uniforms.plAgeA.value.set(s.cracks, s.patches, s.loss, Math.min(1, s.damp + s.runoff)); uniforms.plAgeB.value.set(s.runoff, s.soot, s.fade, s.damp)
    let grown = false; for (const k in features) if (s[k] > 0 && !on.has(k)) { on.add(k); grown = true }
    if (s.loss > 0 && !uniforms.plMason.value) { const m = set.tile(masonry, Math.min(512, D.size)); uniforms.plMason.value = m.texture; uniforms.plMasonSize.value.set(m.width, m.height, m.slope, m.relief) }
    if (grown) for (const m of made.values()) { m.needsUpdate = true }
  }
  refresh()
  const build = kind => {
    const m = new MeshStandardMaterial({ color: colour ?? F.colour, roughness: 1, metalness: 0, ...options }), face = ['wall', 'gaps', 'skin', 'core'].includes(kind), uv = face || kind === 'plain' || kind === 'curved', joints = blocks && kind !== 'plain' && kind !== 'skin'
    m.name = `plaster-${finish}${kind === 'material' ? '' : '-' + kind}`
    const bond = blocks && new Vector4(blocks.bond, blocks.upright && kind !== 'reveal' ? 1 : 0, blocks.bevel, kind === 'reveal' ? 0 : blocks.rise)
    const head = () => [uv && 'PL_UV', joints && 'PL_ASHLAR', groundAttribute && 'PL_GROUND', face && 'PL_FACE', (kind === 'gaps' || kind === 'skin') && 'PL_CUT', kind === 'core' && 'PL_CORE', ...[...on].map(k => features[k])].filter(Boolean).map(k => `#define ${k}\n`).join('') + `#define PL_STEPS ${D.steps}\n#define PL_NEAR ${D.near}\n#define PL_LOW ${detail === 'low' ? 1 : 0}\n`
    m.onBeforeCompile = s => {
      Object.assign(s.uniforms, uniforms, blocks ? { plBond: { value: bond } } : {})
      if (uv) s.defines = { ...s.defines, USE_UV: '' }
      s.vertexShader = head() + s.vertexShader.replace('#include <common>', vertexHead).replace('#include <project_vertex>', vertexBody)
      // The wall behind reads the shadow map in front of the render, whose thickness is finer than the map.
      if (kind === 'core') s.vertexShader = s.vertexShader.replace('#include <shadowmap_vertex>', `#if defined( USE_SHADOWMAP ) && NUM_DIR_LIGHT_SHADOWS + NUM_SPOT_LIGHT_COORDS + NUM_POINT_LIGHT_SHADOWS > 0\nworldPosition.xyz += normalize( mat3( modelMatrix ) * objectNormal ) * plClear;\n#endif\n#include <shadowmap_vertex>`)
      s.fragmentShader = head() + s.fragmentShader.replace('#include <common>', fragmentHead).replace('#include <color_fragment>', fragmentBody)
        .replace('#include <roughnessmap_fragment>', '#include <roughnessmap_fragment>\nroughnessFactor *= plRough;')
        .replace('#include <normal_fragment_maps>', '#include <normal_fragment_maps>\nnormal = normalize( normal - plT * plSlope.x - plB * plSlope.y );')
        .replace('#include <lights_fragment_begin>', lights)
    }
    m.customProgramCacheKey = () => 'plaster' + head()
    return m
  }
  const get = kind => { let m = made.get(kind); if (!m) made.set(kind, m = build(kind)); return m }
  return {
    finish: F, ashlar: blocks, detail, tile: t, seed,
    /** For any flat wall. */
    get material() { return get('material') },
    /** The same without upright joints, for reveals. */
    get reveal() { return get('reveal') },
    /** For UVs in metres, for instance from `wallUVs` or `FacadeMesh`. */
    get curved() { return get('curved') },
    /** UVs in metres and no drawn joints: the skin of `plasterRelief` and `plasterEdges`. */
    get plain() { return get('plain') },
    /** Materials of `createPlasterWall`, where lost render opens real gaps: `wall` is only drawn, `gaps` and `skin` are cut open, `core` is the bare wall behind. */
    face: kind => get(kind),
    get age() { return { ...state } },
    /** Changes ageing while the scene runs. */
    setAge(change) { check(change); Object.assign(state, change); refresh() },
    textureBytes: () => set.bytes,
    dispose() { for (const m of made.values()) m.dispose(); made.clear(); if (own) set.dispose() }
  }
}

/** Keeps the baked textures. Give one set to every plaster of a scene, then each finish is baked and stored once. */
export function createPlasterSet({ seed = 1 } = {}) {
  const tiles = new Map(), ages = new Map(); let grain = null
  return {
    /** Baked tile with its texture. */
    tile(name, size = 1024) {
      const key = name + size; let t = tiles.get(key)
      if (!t) { const baked = plasterTile(name, { size, seed }); tiles.set(key, t = { ...baked, texture: texture(baked.data, size) }); t.texture.name = 'plaster ' + name }
      return t
    },
    age(size = 1024) { let t = ages.get(size); if (!t) { ages.set(size, t = texture(plasterAge({ size, seed }).data, size)); t.name = 'plaster ageing' } return t },
    sand() { return grain ??= sand() },
    /** Texture memory in bytes with mipmaps. */
    get bytes() { let sum = grain ? 128 * 128 * 4 : 0; for (const t of tiles.values()) sum += t.size ** 2 * 4; for (const s of ages.keys()) sum += s * s * 4; return Math.round(sum * 4 / 3) },
    dispose() { for (const t of tiles.values()) t.texture.dispose(); for (const t of ages.values()) t.dispose(); grain?.dispose(); tiles.clear(); ages.clear(); grain = null }
  }
}
