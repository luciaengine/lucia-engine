// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk } from '../core/gl.js';

// Colour of the painted meadow, shared by the ground and everything that grows out of it.
// Every lookup states its level of detail, so the chunk works in vertex and fragment shaders alike.
chunk('meadow', /* glsl */ `
#include <world>
#include <noise>
// Lie of the land averaged over a disc 14 m wide, so a hill turns from light to shade once instead of at every dent.
// Walls taller than that are left out: turf on a cliff top belongs to the plateau, not to the drop.
// bend: curvature (1/m), + on crests and brinks, - in hollows.
vec3 meadowForm(vec2 p, out float bend) {
  const float R = 7.;
  float h = textureLod(uHeightTex, worldUV(p), 0.).r, sum = 0.;
  vec2 grad = vec2(0.);
  for (int i = 0; i < 10; i++) {
    float a = float(i) * TAU / 10.;
    vec2 d = vec2(cos(a), sin(a));
    float rise = textureLod(uHeightTex, worldUV(p + d * R), 0.).r - h;
    sum += clamp(rise, -.5 * R, .5 * R);
    grad += d * rise * smoothstep(1.25 * R, .85 * R, abs(rise));
  }
  grad *= .2 / R;
  bend = -.4 * sum / (R * R);
  return normalize(vec3(-grad.x, 1., -grad.y));
}

vec4 meadowNoise(vec2 p, float metres, float px) { return textureLod(uNoiseTex, p / metres, max(log2(px * 512. / metres), 0.)); }
// Dabs laid along a direction (radians), rounded to sixteenths of a turn; neighbouring turns meet in a dry-brush border.
vec4 dabsAlong(vec2 p, float angle, vec2 metres, float px) {
  float a = angle / (PI / 8.) + 16., k = floor(a), lod = max(log2(px * 1024. / min(metres.x, metres.y)), 0.);
  float k0 = mod(k, 8.), k1 = mod(k + 1., 8.);
  vec4 u = textureLod(uDabTex, rot2(k0 * PI / 8.) * p / metres + k0 * .37, lod), v = textureLod(uDabTex, rot2(k1 * PI / 8.) * p / metres + k1 * .37, lod);
  return mix(u, v, smoothstep(.36, .64, a - k + (u.b - v.b) * .2));
}
// Border of a wash: crisp in some places, bled out in others.
float washAt(float v, float edge, float bleed) { float w = mix(.018, .11, bleed); return smoothstep(edge - w, edge + w, v); }

// n and bend come from meadowForm; px: metres per pixel, patterns smaller than that are left out. a = bare earth 0..1.
vec4 meadowPaint(vec2 p, vec3 n, float bend, float px) {
  vec4 big = meadowNoise(p, 90., px), mid = meadowNoise(p, 37., px);
  // Washes sweep slantwise down the slope; on level ground they wander.
  vec2 fall = n.xz + (big.rg - .5) * .25;
  // The wobble keeps the seams between two brush directions ragged.
  float lay = atan(fall.y, fall.x) + 1. + (meadowNoise(p, 29., px).r - .5) * .6;
  vec4 coat = dabsAlong(p, lay, vec2(74., 56.), px), dab = dabsAlong(p, lay, vec2(21., 16.), px);
  float bleed = smoothstep(.42, .60, mid.g), rough = (dab.r - .5) * .05 + (dab.a - .5) * .03;

  // The painter's key light stands a little further to the left than the sun, so that hills show both their sides.
  float face = dot(n, normalize(vec3(-.62, .80, -.16))) - .78;
  float t = face + (big.g - .5) * .16 + (coat.g - .5) * .07 + rough;

  // Sunlit: pale straw where the slope meets the light, fresh green on the flat, sage where it turns away.
  vec3 c = mix(vec3(.585, .675, .425), vec3(.700, .745, .425), washAt(t, -.045, bleed));
  c = mix(c, vec3(.800, .785, .455), washAt(t, .035, 1. - bleed));
  c = mix(c, vec3(.860, .815, .510), washAt(t, .115, bleed));
  // Overlapping transparent washes: small shifts of hue, never of plane.
  c = mix(c, c * vec3(.90, .955, .86), washAt(coat.r, .57, bleed));
  c = mix(c, c * vec3(1.055, 1.03, 1.02) + .012, washAt(1. - coat.r, .60, 1. - bleed));
  c = mix(c, c * vec3(.93, .97, .95), washAt(dab.g, .64, .2));
  c = mix(c, vec3(.545, .650, .400), .55 * washAt(-bend + (dab.g - .5) * .05, .030, bleed));

  // One connected shade with a crisp painted border and a rim of light along it.
  float turn = t + .125, shade = 1. - washAt(turn, 0., bleed * .3);
  c = mix(c, vec3(.865, .855, .570), .55 * smoothstep(.055, .012, turn) * smoothstep(.0, .05, bend));
  vec3 cool = mix(vec3(.385, .540, .475), vec3(.500, .635, .490), washAt(turn + (coat.r - .5) * .16, -.055, bleed));
  cool = mix(cool, vec3(.455, .600, .490), .75 * washAt(coat.g + rough, .60, 1. - bleed));
  cool = mix(cool, vec3(.352, .505, .455), .6 * washAt(1. - coat.g + rough, .66, bleed));
  cool = mix(cool, vec3(.530, .655, .505), .5 * washAt(dab.g + (coat.r - .5) * .4, .70, .15));
  c = mix(c, cool, shade);

  // Bare earth: a few long scars on crests and brinks, and a worn path.
  vec2 e = vec2(1.5, 0.);
  float way = textureLod(uNoiseTex, p / 210. + .13, 1.).g - .5;
  vec2 slip = vec2(textureLod(uNoiseTex, (p + e.xy) / 210. + .13, 1.).g, textureLod(uNoiseTex, (p + e.yx) / 210. + .13, 1.).g) - .5 - way;
  float trail = abs(way) * e.x / max(length(slip), .01) + (dab.g - .5) * 1.4;
  float path = smoothstep(.95, .55, trail) * smoothstep(.86, .93, n.y) * smoothstep(.52, .58, meadowNoise(p + 50., 160., px).r);
  float scar = smoothstep(.014, .034, bend) * washAt(dabsAlong(p + 20., lay + .2, vec2(66., 44.), px).r + rough, .80, .15 + .5 * bleed);
  float earth = max(path, scar);
  vec3 soil = mix(vec3(.800, .690, .510), vec3(.870, .775, .600), washAt(dab.r * .4 + coat.r * .6, .5, .4));
  c = mix(c, mix(soil, soil * vec3(.78, .82, .92), shade), earth * .85);

  // Underfoot the washes break up into short strokes of two values.
  float close = smoothstep(.022, .008, px);
  if (close > 0.) {
    vec4 tuft = dabsAlong(p, lay + .8, vec2(5.5, 4.), px), fine = dabsAlong(p, lay + (tuft.g - .5) * 1.6, vec2(3.1, 1.3), px), tip = dabsAlong(p + 7.7, lay + (tuft.r - .5) * 2., vec2(1.5, .5), px);
    float lush = close * (1. - .7 * earth), thick = washAt(tuft.r, .54, .6);
    c = mix(c, c * vec3(.87, .93, .84), lush * .8 * washAt(tuft.r, .60, 0.));
    c = mix(c, c * vec3(1.05, 1.04, 1.02), lush * washAt(tuft.g, .60, 0.));
    c = mix(c, c * vec3(.87, .93, .85), lush * thick * washAt(fine.r, .60, 0.));
    c = mix(c, c * vec3(1.10, 1.08, 1.03), lush * washAt(fine.g, .67, 0.));
    c = mix(c, c * vec3(.84, .91, .82), lush * thick * washAt(tip.r, .63, 0.));
    c = mix(c, c * vec3(1.12, 1.10, 1.03), lush * mix(.25, .9, thick) * washAt(tip.g, .66, 0.));
  }
  return vec4(c, earth);
}

// Shadow falling on the meadow. It is the same wash as the shade of the hills, so the two run together instead of adding up.
vec3 meadowShade(vec3 c, float lit) { return mix(mix(c, mix(vec3(.345, .490, .390), c, .42), uShadeCol.w), c * uSunCol.rgb, lit); }
`);
