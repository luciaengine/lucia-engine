// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk } from './gl.js';

// Colours everywhere are display-space (what you read off the reference is what you write);
// there is no tone mapping. World units are metres, Y up, sea level at uWave.x.

chunk('noise', /* glsl */ `
uniform sampler2D uNoiseTex; // tileable: r,g smooth fbm in [0,1], b worley F1, a white noise
uniform sampler2D uDabTex;   // tileable brush dabs: r,g two independent patch values, b pigment rims, a bristle streaks
float hash11(float p) { p = fract(p * .1031); p *= p + 33.33; p *= p + p; return fract(p); }
float hash12(vec2 p) { vec3 q = fract(vec3(p.xyx) * .1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec2 hash22(vec2 p) { vec3 q = fract(vec3(p.xyx) * vec3(.1031, .1030, .0973)); q += dot(q, q.yzx + 33.33); return fract((q.xx + q.yz) * q.zy); }
vec3 hash32(vec2 p) { vec3 q = fract(vec3(p.xyx) * vec3(.1031, .1030, .0973)); q += dot(q, q.yxz + 33.33); return fract((q.xxy + q.yzz) * q.zyx); }
// One texture tile spans \`metres\`.
vec4 noiseAt(vec2 p, float metres) { return texture(uNoiseTex, p / metres); }
vec4 dabsAt(vec2 p, float metres) { return texture(uDabTex, p / metres); }
float vnoise(vec2 p) {
  vec2 i = floor(p), f = p - i;
  f = f * f * (3. - 2. * f);
  return mix(mix(hash12(i), hash12(i + vec2(1, 0)), f.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), f.x), f.y);
}
mat2 rot2(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }
float sat(float x) { return clamp(x, 0., 1.); }
`);

// Detail that never runs out. A pattern holds smaller copies of itself; copies whose marks have just become a few pixels
// wide fade in as the eye comes closer. Far away nothing is sampled, and close up at most four copies are.
chunk('fractal', /* glsl */ `
#include <frame>
#include <noise>
uniform sampler2D uCellTex; // tileable irregular cells, 24 to a tile: r distance to the border, g random per cell, ba place in the cell
// A piece of surface: plane coordinates in metres, how they change across the screen, and metres per pixel.
struct Patch { vec2 p; vec2 dx; vec2 dy; float px; };
Patch patchOf(vec2 p) {
  vec2 dx = dFdx(p), dy = dFdy(p);
  return Patch(p, dx, dy, max(sqrt(abs(dx.x * dy.y - dx.y * dy.x)), 1e-5));
}
// The plane that suits a face of a solid best. \`n\` must be constant over a face or change slowly.
Patch patchOn(vec3 w, vec3 n) {
  vec3 a = abs(n), dx = dFdx(w), dy = dFdy(w);
  float px = max(sqrt(length(cross(dx, dy))), 1e-5);
  if (a.y > max(a.x, a.z)) return Patch(w.xz, dx.xz, dy.xz, px);
  if (a.x > a.z) return Patch(w.zy, dx.zy, dy.zy, px);
  return Patch(w.xy, dx.xy, dy.xy, px);
}
Patch stretched(Patch s, vec2 k) { return Patch(s.p * k, s.dx * k, s.dy * k, s.px); }
const mat2 TURN = mat2(.80, .60, -.60, .80);

// Brush dabs inside brush dabs. One tile of the coarsest copy spans \`top\` metres, its marks are a third to a
// twenty-fifth of that. x, y: two independent tones around 0, about -.5 to .5; z: pigment rims 0..1; w: bristles around 0.
vec4 fineDabs(Patch s, float top) {
  float fit = log2(top / (s.px * 260.)) * .4307; // copies shrink by five
  if (fit <= 0.) return vec4(0);
  vec4 sum = vec4(0);
  mat2 m = mat2(1.);
  float k = 1. / top, fade = min(fit, 1.);
  for (int i = 0; i < 4; i++) {
    float left = fit - float(i);
    if (left <= 0.) break;
    vec4 t = textureGrad(uDabTex, m * s.p * k + float(i) * .37, m * s.dx * k, m * s.dy * k) - vec4(.5, .5, 0., .5);
    sum += t * smoothstep(0., 1., left) * (i == 0 ? 1. : .8);
    m = TURN * m;
    k *= 5.;
  }
  return sum;
}

// Cells inside cells: cracks, crazed glaze, grains, bubbles, scales. The coarsest cells are \`size\` metres wide, each
// copy is four times finer. x: lines 0..1, thin and lighter copy by copy; y: random tone per cell around 0;
// zw: slope of the cushioned cells, for light: dot(zw, direction to the light in the plane) is positive on the lit side.
vec4 fineCells(Patch s, float size, float line) {
  float fit = log2(size / (s.px * 5.)) * .5;
  if (fit <= 0.) return vec4(0);
  vec4 sum = vec4(0);
  mat2 m = mat2(1.);
  float k = 1. / (size * 24.);
  for (int i = 0; i < 4; i++) {
    float left = fit - float(i);
    if (left <= 0.) break;
    float seen = smoothstep(0., 1., left), wide = size * exp2(-2. * float(i)) / s.px; // pixels per cell
    vec4 t = textureGrad(uCellTex, m * s.p * k + float(i) * .29, m * s.dx * k, m * s.dy * k);
    // Lines stay about as wide on screen as a fine pen, whatever the copy.
    float gap = t.r * wide / 1.8, pen = min(line, wide * .12);
    sum.x = max(sum.x, (1. - smoothstep(pen * .5, pen * .5 + 1., gap)) * seen * exp2(-.6 * float(i)));
    sum.y += (t.g - .5) * seen * (i == 0 ? 1. : .7);
    sum.zw += (t.ba - .5) * m * smoothstep(.55, 0., t.r) * seen;
    m = TURN * m;
    k *= 4.;
  }
  return sum;
}
`);

chunk('world', /* glsl */ `
#include <frame>
uniform sampler2D uHeightTex; // r: terrain height (m)
uniform sampler2D uSurfTex;   // rg: dh/dx, dh/dz; b: grass cover 0..1; a: bare rock 0..1
vec2 worldUV(vec2 xz) { return xz * uWorld.y + .5; }
// B-spline filtered height: no bilinear creases, so waterlines stay smooth at any zoom.
float heightAt(vec2 xz) {
  vec2 st = worldUV(xz) * uWorld.z - .5, i = floor(st), f = st - i, g = 1. - f;
  vec2 w0 = g * g * g / 6., w1 = (4. - 6. * f * f + 3. * f * f * f) / 6., w3 = f * f * f / 6., w2 = 1. - w0 - w1 - w3;
  vec2 a = w0 + w1, b = w2 + w3;
  vec2 p0 = (i + w1 / a - .5) / uWorld.z, p1 = (i + w3 / b + 1.5) / uWorld.z;
  return a.y * (a.x * textureLod(uHeightTex, p0, 0.).r + b.x * textureLod(uHeightTex, vec2(p1.x, p0.y), 0.).r)
       + b.y * (a.x * textureLod(uHeightTex, vec2(p0.x, p1.y), 0.).r + b.x * textureLod(uHeightTex, p1, 0.).r);
}
vec4 surfAt(vec2 xz) { return textureLod(uSurfTex, worldUV(xz), 0.); }
// Rock tops from above (m), -100 where there is none.
uniform sampler2D uObjTex;
float objectTop(vec2 xz) { return textureLod(uObjTex, worldUV(xz), 0.).r; }
vec3 groundNormal(vec4 surf) { return normalize(vec3(-surf.x, 1., -surf.y)); }
`);

chunk('shore', /* glsl */ `
#include <world>
uniform sampler2D uShoreTex; // r: signed distance to the still waterline (m, + at sea); g: the same smoothed over ~6 m; b: exposure to open sea 0..1; a: foreshore slope (rise/run)
vec4 shoreAt(vec2 xz) { return textureLod(uShoreTex, worldUV(xz), 0.); }
// Unit vector pointing out to sea.
vec2 seaward(vec2 xz) {
  float e = 1.5;
  vec2 g = vec2(shoreAt(xz + vec2(e, 0)).r - shoreAt(xz - vec2(e, 0)).r, shoreAt(xz + vec2(0, e)).r - shoreAt(xz - vec2(0, e)).r);
  return g / max(length(g), 1e-4);
}
`);

chunk('shadow', /* glsl */ `
#include <frame>
#include <noise>
uniform sampler2DShadow uShadowTex;
const vec2 SHADOW_TAPS[8] = vec2[8](vec2(-.33, -.12), vec2(.21, -.38), vec2(.42, .19), vec2(-.12, .41), vec2(-.79, .33), vec2(.31, .84), vec2(.86, -.28), vec2(-.41, -.83));
// One comparison with the shadow map; \`at\`: map coordinates and depth. Always use this, never textureLod: for Direct3D that
// is translated into an instruction that vertex shaders do not have, which takes the whole graphics context down.
float shadowTap(vec3 at) { return textureGrad(uShadowTex, at, vec2(0.), vec2(0.)); }
// 1 = sunlit. Edges wobble with the brush texture so shadows look painted, not filtered. Every level of detail is explicit,
// so it may be called from any branch.
float sunShadow(vec3 wp, vec3 n) {
  vec3 q = wp + n * uSun.w * 1.6;
  vec4 c = uShadowMat * vec4(q, 1.);
  if (any(greaterThan(abs(c.xy - .5), vec2(.495))) || c.z > 1.) return 1.;
  float px = 2. * distance(wp, uCamPos.xyz) * uCamFwd.w * uScreen.w;
  vec2 wob = (textureLod(uDabTex, (wp.xz + wp.y * .37) / 3.1, log2(max(px * 330., 1.))).rg - .5) * uSun.w * 3.;
  c.xy += (uShadowMat * vec4(wob.x, 0., wob.y, 0.)).xy;
  vec2 texel = 1. / vec2(textureSize(uShadowTex, 0));
  float s = 0.;
  for (int i = 0; i < 8; i++) s += shadowTap(vec3(c.xy + SHADOW_TAPS[i] * texel * 1.8, c.z - .0004));
  return smoothstep(.12, .88, s / 8.);
}
`);

chunk('paint', /* glsl */ `
#include <frame>
#include <noise>
// Three flat washes split at .34 and .68 of v; wob in [-1,1] breaks the borders like a dry brush.
vec3 washes(vec3 shade, vec3 mid, vec3 light, float v, float wob) {
  v += wob * .16;
  return mix(mix(shade, mid, smoothstep(.29, .39, v)), light, smoothstep(.62, .74, v));
}
// Applies the warm sun tint or the cool shade tint to a painted colour.
vec3 sunTint(vec3 c, float lit) { return c * mix(mix(vec3(1.), uShadeCol.rgb, uShadeCol.w), uSunCol.rgb, lit); }
`);

chunk('gbuffer', /* glsl */ `
layout(location = 0) out vec4 oColor; // rgb painted colour, a ink strength for outlines on this surface (0..1)
layout(location = 1) out vec4 oInfo;  // rg octahedral world normal, b object id hash (outlines appear where it changes), a 1
vec2 octEncode(vec3 n) {
  n /= abs(n.x) + abs(n.y) + abs(n.z);
  vec2 e = n.y >= 0. ? n.xz : (1. - abs(n.zx)) * vec2(n.x >= 0. ? 1. : -1., n.z >= 0. ? 1. : -1.);
  return e * .5 + .5;
}
void writeSurface(vec3 color, vec3 normal, float id, float ink) {
  oColor = vec4(color, ink);
  oInfo = vec4(octEncode(normal), id, 1.);
}
`);

chunk('gread', /* glsl */ `
#include <frame>
vec3 octDecode(vec2 e) {
  e = e * 2. - 1.;
  vec3 n = vec3(e.x, 1. - abs(e.x) - abs(e.y), e.y);
  if (n.y < 0.) n.xz = (1. - abs(n.zx)) * vec2(n.x >= 0. ? 1. : -1., n.z >= 0. ? 1. : -1.);
  return normalize(n);
}
float linearDepth(float d) { float z = d * 2. - 1.; return 2. * uLens.x * uLens.y / (uLens.y + uLens.x - z * (uLens.y - uLens.x)); }
vec3 worldFromDepth(vec2 uv, float d) { vec4 p = uInvViewProj * vec4(vec3(uv, d) * 2. - 1., 1.); return p.xyz / p.w; }
`);
