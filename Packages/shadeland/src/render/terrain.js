// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, gridMesh, Mesh, setState } from '../core/gl.js';
import './meadow.js';
import '../props/stone.js';

const CELLS = 32; // quads along one side of a patch
const LEVELS = 6; // quadtree depth: the finest patches are SIZE / 2^LEVELS metres wide
const RANGE = 4; // a patch of side s splits while its LOD distance is below RANGE * s
const LARGEST = 32; // metres: patches never get wider than this, however far the eye
const STEP = 4; // smooth ground keeps every STEPth row inside a patch (half that in the widest ones) and all vertices on its border
const STEEP = 0.95; // rise over run above which bare rock, and so block relief, may appear
const FOCUS = 0.7; // share of the orbit distance that counts as LOD distance at the orbit target
const MAX_PATCHES = 2048;

// Rock is one solid cut by leaning vertical joints (2D cells) and, inside every column, tilted beds.
// Vertices and pixels evaluate the same cells at the undisplaced ground point, so paint and silhouette agree.
chunk('rock-blocks', /* glsl */ `
#include <world>
#include <noise>
struct Block {
  vec2 col;      // column cell
  vec2 centre;   // its centre (xz)
  float layer;   // bed index within the column
  float thick;   // bed thickness (m)
  float f;       // 0 at the foot of the block .. 1 at its top
  float joint;   // distance to the nearest vertical joint (m)
  vec3 colRnd;
  vec3 rnd;
};
const float COLUMN = 5.2;
// Cells are looked up where the wall crosses mid height, so joints climb the whole face instead of cutting across it.
Block blockAt(vec3 p, vec2 slope) {
  Block b;
  float s = max(length(slope), .9);
  vec2 foot = p.xz + slope / (s * s) * clamp(5.5 - p.y, -6., 6.) * smoothstep(.36, .9, length(slope)) + p.y * vec2(.12, -.09);
  vec2 q = foot / COLUMN + (textureLod(uNoiseTex, foot / 23., 2.).rg - .5) * .3;
  vec2 i0 = floor(q), c1 = vec2(0.), c2 = vec2(0.);
  float d1 = 9., d2 = 9.;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 i = i0 + vec2(x, y), c = i + .08 + .84 * hash22(i + 3.7), e = c - q;
    float d = dot(e, e);
    if (d < d1) { d2 = d1; c2 = c1; d1 = d; c1 = c; b.col = i; }
    else if (d < d2) { d2 = d; c2 = c; }
  }
  b.joint = (d2 - d1) / (2. * max(length(c2 - c1), .05)) * COLUMN;
  b.centre = p.xz + (c1 - q) * COLUMN;
  b.colRnd = hash32(b.col + 11.3);
  b.thick = mix(3.2, 7., b.colRnd.x);
  float v = (p.y + dot(p.xz, vec2(.16, .09)) + b.colRnd.y * 5.) / b.thick;
  b.layer = floor(v);
  b.f = v - b.layer;
  b.rnd = hash32(b.col * 1.7 + b.layer * 7.13);
  return b;
}
// 1 on a wall, 0 on a low bank: the ground has to fall far within a few metres and, where it lies under water, to rise out of it.
float wallAt(vec3 p, vec2 slope) {
  vec2 up = 3. * slope / max(length(slope), 1e-3);
  float top = textureLod(uHeightTex, worldUV(p.xz + up), 0.).r;
  return smoothstep(2.2, 4., top - textureLod(uHeightTex, worldUV(p.xz - up), 0.).r) * max(smoothstep(-.6, .2, p.y - uWave.x), smoothstep(.6, 1.8, top - uWave.x));
}
// Pushes columns and blocks out of the wall. Every term fades out at joints and bed edges:
// the offset is continuous, so the grid never shows as teeth.
vec3 rockOffset(vec3 p, vec4 surf) {
  float k = smoothstep(.15, .8, surf.a) * smoothstep(.36, .84, length(surf.xy));
  if (k <= 0.) return vec3(0.);
  // A bank lower than the blocks has no room for them: pushed about, it would only tear.
  k *= wallAt(p, surf.xy);
  Block b = blockAt(p, surf.xy);
  // Joints lie at middle depth: whole columns stand back or come forward, and no slit is cut between two that stand proud.
  float round1 = smoothstep(0., 1.3, b.joint), bed = smoothstep(0., .4, b.f) * smoothstep(1., .6, b.f);
  float push = .25 + round1 * (1.1 * b.colRnd.z - .5 + bed * .35 * b.rnd.x) + (textureLod(uNoiseTex, p.xz / 61., 2.).r - .5) * 3.;
  vec2 dir = -surf.xy / max(length(surf.xy), 1e-3);
  return vec3(dir.x, 0., dir.y) * push * k;
}
`);

chunk('ground-patch', /* glsl */ `
#include <rock-blocks>
layout(location = 0) in vec2 aPos;
layout(location = 8) in vec3 iPatch; // corner xz, side
// Odd vertices slide onto the next coarser grid before that grid takes over, so patches never crack or pop.
// The LOD distance depends on the orbit target only: orbiting leaves every vertex where it is.
vec3 groundPoint() {
  vec2 xz = iPatch.xy + aPos * iPatch.z, d = xz - uFocus.xz;
  // The widest patches have no coarser neighbour to meet.
  float lod = iPatch.z >= ${LARGEST}. ? 0. : length(vec3(d, ${FOCUS} * uFocus.w)) / (${RANGE}. * iPatch.z);
  xz -= fract(aPos * ${CELLS / 2}.) * ${2 / CELLS} * iPatch.z * sat((lod - 1.5) / .4);
  return vec3(xz.x, heightAt(xz), xz.y);
}
`);

const VS = /* glsl */ `
#include <ground-patch>
out vec3 vWorld;
out vec3 vGround; // the same point before the rock displacement; every pattern is painted on it
void main() {
  vGround = groundPoint();
  vWorld = vGround + rockOffset(vGround, surfAt(vGround.xz));
  gl_Position = uViewProj * vec4(vWorld, 1.);
}`;

const SHADOW_VS = /* glsl */ `
#include <ground-patch>
void main() {
  vec3 p = groundPoint();
  vec4 c = uShadowMat * vec4(p + rockOffset(p, surfAt(p.xz)), 1.);
  gl_Position = vec4(c.xyz * 2. - 1., 1.);
}`;

const FS = /* glsl */ `
#include <swash>
#include <shadow>
#include <sky>
#include <rock-blocks>
#include <meadow>
#include <stone>
#include <gbuffer>
uniform sampler2D uPaintTex; // what the visitor painted: r sand, g grass, b rock
in vec3 vWorld;
in vec3 vGround;

Patch spot; // the painted point of the ground with its footprint, taken before any branch
float gPx;   // larger side of the footprint in metres
float gMean; // mean of both sides: grazing views stretch a pixel along the ground only
vec3 strewn; // share of places taken by coarse, middling and fine grains; each zone sets its own, main() lays them once
float motley; // share of those grains that keep the colour of the sand

// Phase of the broad tones, chosen so that the cove gets its warm corner, its beach ridge and its two sheens where the reference painting has them.
const vec2 SAND_PHASE = vec2(52.5, 0.), RIDGE_PHASE = vec2(6., 11.), SHEEN_PHASE = vec2(16.7, 16.25);
// The wind keeps one direction all over the island and lays the sand along its x axis; it only wavers.
const mat2 WIND = mat2(.940, .342, -.342, .940);
vec4 noiseG(vec2 p, float m) { return textureGrad(uNoiseTex, p / m, spot.dx / m, spot.dy / m); }
// Only the broad octaves: large calm shapes without a ragged coast.
vec4 calm(vec2 p, float m) { return textureLod(uNoiseTex, p / m, 3.4); }
vec4 dabsG(vec2 p, float m) { return textureGrad(uDabTex, p / m, spot.dx / m, spot.dy / m); }
// Detail of a given size (m) fades out before it gets close to a pixel.
float seen(float size) { return 1. - smoothstep(.22, .6, gPx / size); }
// Border of a wash: crisp in some places, bled out in others.
float wash(float v, float t, float bleed) { float w = mix(.022, .20, bleed); return smoothstep(t - w, t + w, v); }
// Direction to the sun in the ground plane.
vec2 sunward() { return uSun.xz / max(length(uSun.xz), 1e-3); }

// Sparse single brush strokes: one long edge crisp, the other bled out.
float strokes(vec2 p, float cell, float angle, float amount, float seed) {
  vec2 wob = (noiseG(p, cell * 2.3).rg - .5) * .34, q = p / cell + wob, i0 = floor(q - .5);
  float a = 0.;
  for (int k = 0; k < 4; k++) {
    vec2 i = i0 + vec2(k & 1, k >> 1);
    vec3 h = hash32(i + seed);
    if (h.x > amount) continue;
    vec2 c = i + .5 + (h.yz - .5) * .4;
    float an = angle + (h.z - .5) * .5;
    vec2 e = rot2(an) * (q - c) / vec2(mix(.28, .5, h.y), mix(.07, .17, h.z));
    float body = 1. - length(max(abs(e) - vec2(.62, .3), 0.) / vec2(.38, .7));
    float side = smoothstep(-.7, .7, h.y > .5 ? e.y : -e.y);
    a = max(a, smoothstep(0., mix(.1, .9, side), body) * mix(.55, 1., h.y));
  }
  return a;
}

// Loose grains and shell crumbs: rgb colour, a coverage.
vec4 crumbs(vec2 p, float cell, float amount) {
  vec2 q = p / cell, i = floor(q);
  vec3 h = hash32(i + 5.1);
  float k = fract(h.x * 91.7), r = mix(.05, .20, k * k * k), aa = gPx / cell * .5;
  // A mark is too plain to be looked at closely: before it is a dozen pixels wide it gives way to the grains and modelled crumbs.
  float vis = seen(cell * .4) * smoothstep(13., 8., 2. * r * cell / spot.px);
  if (h.x > amount || vis <= 0.) return vec4(0.);
  vec2 e = (q - i - .5 - (h.yz - .5) * .5) * vec2(1., 1.35);
  // Chipped outlines: somewhere between a disc and a leaning diamond.
  float a = 1. - smoothstep(r - aa, r + aa, mix(length(e), abs(e.x + e.y * (h.y - .5) * 2.) + abs(e.y), h.z));
  k = fract(h.y * 37.);
  vec3 c = k < .6 ? vec3(.66, .47, .30) : k < .75 ? vec3(.86, .56, .43) : k < .88 ? vec3(.70, .63, .68) : vec3(.99, .95, .88);
  return vec4(c, a * vis * .7);
}

// One size of loose grains strewn over paint c: tiny chipped cells, each with a lit and a shaded side. Some are the colour of the
// paint they lie on, the others cream, honey, rose, and now and then white or umber. cell: metres between two places for a grain;
// share: how many are taken; plain: how many of those keep the colour of the paint.
vec3 grains(vec3 c, float cell, float share, float shift, float plain) {
  float wide = cell / spot.px, there = smoothstep(2.6, 5.5, wide);
  if (there <= 0. || share <= .004) return c;
  float k = 1. / (cell * 24.);
  vec4 t = textureGrad(uCellTex, spot.p * k + shift, spot.dx * k, spot.dy * k);
  // The texture repeats every 24 cells; a slow drift of the draw, taken at the middle of each grain, hides that.
  vec2 at = t.ba - .5, middle = spot.p - at * cell / .6;
  float draw = fract(t.g + 2. * textureLod(uNoiseTex, middle / 4.3, 4.).r), kind = (draw - 1. + share) / share, soft = 1.3 / wide;
  if (kind <= 0.) return c;
  there *= smoothstep(0., .08, kind);
  float rim = .12 + .30 * fract(kind * 7.), side = dot(at, sunward()), within = min(t.r, .72 - 2.6 * length(at)), odd = step(plain, kind), hue = (kind - plain) / (1. - plain);
  vec3 g = kind < plain * .5 ? c * vec3(1.035, 1.04, 1.05) : hue < 0. ? c * vec3(.965, .945, .915) : hue < .40 ? vec3(.990, .940, .835) : hue < .67 ? vec3(.880, .715, .510) : hue < .87 ? vec3(.840, .760, .755) : hue < .935 ? vec3(.990, .975, .940) : vec3(.640, .490, .375);
  g = mix(c, g, mix(1., .75, odd)) * mix(mix(vec3(.945, .930, .925), vec3(.84, .79, .79), odd), vec3(1.02), smoothstep(-.03, .05, side));
  c *= 1. - vec3(.10, .13, .125) * mix(.35, 1., odd) * there * smoothstep(rim - .16, rim, within) * smoothstep(.02, -.08, side);
  return mix(c, g, there * smoothstep(rim - soft * .5, rim + soft * .5, within));
}

// Ripple marks whose crests carry finer ripples. s: ground with its y axis across the crests; size: metres from crest to crest.
// Crests run side by side and only sway; now and then one forks. x: slope, + toward +y; y: height, -1 in the troughs .. 1 on the crests.
vec2 ripples(Patch s, float size) {
  vec2 sum = vec2(0.);
  float on = 1.;
  for (int i = 0; i < 3; i++) {
    float there = smoothstep(6., 18., size / s.px);
    if (there <= 0.) break;
    vec4 bend = textureLod(uNoiseTex, s.p / (size * vec2(170., 120.)) + float(i) * .31, 1.5);
    // Two forks facing each other hold one extra crest between them; the turn of phase around them is whole, so nothing tears.
    vec2 q = s.p / (size * vec2(19., 11.)), c = floor(q);
    vec3 h = hash32(c + 151. + float(i));
    vec2 e = (q - c - .5 - (h.xy - .5) * vec2(.2, .4)) * vec2(19., 11.);
    float split = atan(e.y + 1e-5, e.x + 3.5) - atan(e.y + 1e-5, e.x - 3.5);
    split = (split - TAU * floor(split / TAU + .5)) * step(h.z, .6) * smoothstep(8., 5., abs(e.x)) * smoothstep(4., 2., abs(e.y));
    float w = TAU * (s.p.y / size + (bend.r - .5) * 4.) + split, a = on * there * smoothstep(.36, .52, bend.g);
    w += .5 * sin(w); // steep on one side, long on the other
    sum += a * vec2(cos(w), sin(w));
    on *= .8 * smoothstep(-.1, .5, a * sin(w));
    size *= .27;
  }
  return sum;
}

// What small animals leave behind: pits with a thrown-up lip, and the tracks of crabs. x: light, y: shade.
vec2 traces(vec2 p) {
  float there = smoothstep(.0052, .0026, gPx);
  if (there <= 0.) return vec2(0.);
  vec2 sum = vec2(0.), sun = sunward(), q = p / 1.7, i = floor(q);
  vec3 h = hash32(i + 211.);
  if (h.x < .4) {
    vec2 e = (q - i - .5 - (h.yz - .5) * .6) * 1.7;
    float r = mix(.014, .038, h.y * h.y), d = length(e), side = dot(e, sun) / max(d, 1e-4);
    d = d / r + (noiseG(p, .5).r - .5) * .9;
    float bowl = smoothstep(1.02, .92, d), lip = smoothstep(.96, 1.06, d) * smoothstep(1.75, 1.15, d);
    sum += vec2(lip * smoothstep(-.1, .5, side) + bowl * smoothstep(-.35, -.75, side) * .8, bowl * smoothstep(-.45, .05, side) + lip * smoothstep(-.3, -.8, side) * .6);
  }
  q = p / 4.4;
  i = floor(q);
  h = hash32(i + 97.);
  if (h.x < .42) {
    vec2 e = rot2(h.y * TAU) * (q - i - .5) * 4.4;
    float v = e.y - .22 * sin(e.x * 1.9 + h.z * 6.) - .05 * sin(e.x * 6.1), a = abs(v), leg = clamp(floor((a - .016) / .013), 0., 2.);
    float u = fract(e.x / .052 + leg * .37 + step(0., v) * .5) - .5;
    vec2 f = vec2(u * .052 + (a - .016 - leg * .013) * .5, a - .0225 - leg * .013), g = rot2(h.y * TAU) * sun;
    float dent = smoothstep(1.15, .75, length(f / vec2(.0062, .0052))), side = dot(vec2(f.x, f.y * sign(v)), g) / .004;
    float walk = smoothstep(1.7, 1.2, abs(e.x)) * smoothstep(.30, .42, noiseG(p, 1.9).r);
    sum += dent * walk * vec2(smoothstep(-.1, -.7, side), smoothstep(-.4, .2, side));
  }
  return min(sum, 1.) * there;
}

// Dry sand from close by: wind-laid strokes inside strokes, soft patches of ripple marks, drifts of grains, a few traces of life.
vec3 windblown(vec3 c, vec2 p, float inland) {
  float near = smoothstep(.0090, .0025, spot.px);
  if (near <= 0.) return c;
  vec4 lull = noiseG(p, 5.3), gust = noiseG(p + 17., 2.1);
  Patch w = Patch(WIND * p + vec2(0., (calm(p, 31.).r - .5) * 2.4), WIND * spot.dx, WIND * spot.dy, spot.px);
  vec4 d = fineDabs(stretched(w, vec2(.5, 1.)), 2.1);
  // Ripples lie square to the wind, in long patches over about a quarter of the beach.
  float field = smoothstep(.52, .62, calm(w.p * vec2(1., .5) + 5., 27.).g) * smoothstep(.0044, .0022, spot.px) * smoothstep(.1, .5, inland);
  float busy = smoothstep(.42, .60, lull.g + d.y * .2), edge = .05, laid = near * mix(.12, .7, busy) * (1. - .6 * field);
  c = mix(c, c * vec3(.978, .938, .880), laid * smoothstep(.15 - edge, .15 + edge, d.x));
  c = mix(c, mix(c, vec3(1., .965, .880), .50), laid * smoothstep(.16 - edge, .16 + edge, d.y));
  c = mix(c, c * vec3(.985, .940, .920), laid * smoothstep(.21, .28, d.x - d.y));
  c *= 1. + d.w * .04 * near;

  vec2 r = vec2(0.), along = WIND * p;
  if (field > 0.) r = ripples(Patch(along.yx, w.dx.yx, w.dy.yx, w.px), .105) * field;
  float lit = -r.x * clamp((WIND * sunward()).x * 1.6, -1., 1.);
  c = mix(c, vec3(1., .965, .875), .23 * smoothstep(.15, .60, lit));
  c = mix(c, c * vec3(.965, .925, .885), smoothstep(.15, .60, -lit));

  vec2 mark = traces(p);
  c = mix(c, vec3(1., .965, .880), .75 * mark.x);
  c = mix(c, c * vec3(.74, .65, .64), .85 * mark.y);

  // Grains gather in the lee of the ripples, along the tide line and in a few drifts; between them the sand lies smooth.
  float tide = smoothstep(.45, .12, abs(inland - .12)) * smoothstep(.40, .55, gust.r);
  float heap = gust.g + d.x * .22 + r.x * .06 - r.y * .05, drift = max(smoothstep(.57, .70, heap), tide * .8);
  strewn = vec3(.16 * drift, mix(.012, .34, drift), mix(.05, .50, max(drift, .35 * busy)));
  // With the nose in the sand more drifts come out: heaped against a crisp border on the windward side, thinning out behind it.
  float nose = smoothstep(.0022, .0012, spot.px);
  if (nose > 0.) {
    float lee = noiseG(w.p * vec2(.45, 1.) + 3., 1.9).r + d.x * .16 + d.y * .08 - r.y * .07;
    float bank = smoothstep(.515, .53, lee) * smoothstep(.68, .54, lee);
    c = mix(c, c * vec3(.965, .930, .890), nose * bank * .6);
    strewn = max(strewn, nose * vec3(.20, .62, .70) * bank);
    motley = mix(.70, .35, nose);
  }
  return c;
}

// inland: metres from the usual reach of the waves.
vec3 drySand(vec2 p, float inland, float form, float slope) {
  // Only the broad marks of the brush: whatever is finer belongs to the close view.
  float blunt = max(gMean, .035);
  vec2 w = WIND * p + (calm(p, 61.).rg - .5) * 9.;
  vec4 wide = textureLod(uDabTex, w / vec2(24., 17.), log2(blunt * 60.)), brush = textureLod(uDabTex, w / vec2(9., 5.5) + .37, log2(blunt * 186.));
  float dry = (brush.a - .5) * .04 * seen(.1), bleed = smoothstep(.40, .56, noiseG(p, 13.).g);
  vec4 cloud = calm(w * vec2(.5, 1.), 17.);
  float warm = calm(p + SAND_PHASE, 60.).r;
  // Large soft washes first; a few of them keep one crisp side. Loose strokes come last and stay rare.
  vec3 c = mix(vec3(.978, .878, .712), vec3(.961, .832, .645), smoothstep(.44, .66, warm + (cloud.r - .5) * .7));
  c = mix(c, vec3(.988, .936, .808), .50 * wash(cloud.g - (warm - .55) * .9 + (wide.g - .5) * .16 + dry, .56, .25 + .75 * bleed));
  c = mix(c, vec3(.953, .808, .612), .60 * wash(wide.r + (warm - .55) * .35 + (cloud.r - .5) * .5 + dry, .60, bleed));
  c = mix(c, vec3(.937, .775, .572), .34 * wash(brush.r + (cloud.r - .5) * .5 + dry, .68, .15 + .85 * bleed));
  c = mix(c, vec3(.992, .945, .830), .26 * wash(brush.g - (cloud.r - .5) * .5 + dry, .70, 1. - .8 * bleed));

  // An even band runs along the wet edge and ends in a wandering ridge: light and crisp above, bled out below.
  float s = inland - .9 - (calm(p + RIDGE_PHASE, 24.).g - .5) * 2.4 - (brush.g - .5) * .06 - dry;
  float band = smoothstep(.02, -.02 - .22 * bleed, s), open = 1. - band;
  c = mix(c, vec3(.996, .930, .790), .85 * open * exp(-max(s, 0.) * 2.6));
  c = mix(c, mix(vec3(.953, .822, .632), vec3(.961, .840, .660), smoothstep(-.1, -1., s) + (wide.g - .5) * .6), band * .94);
  c = mix(c, vec3(.918, .765, .572), .55 * band * exp(min(s, 0.) * 5.) * smoothstep(.36, .56, noiseG(p, 7.).r));

  float loose = open * seen(.3) * smoothstep(.50, .60, noiseG(p, 19.).b * .3 + wide.g * .7);
  if (loose > 0.) {
    c = mix(c, vec3(.918, .750, .535), .30 * loose * strokes(w, 1.15, 0., .22, 0.));
    c = mix(c, vec3(.996, .950, .845), .22 * loose * strokes(w + 40., 1.3, 0., .16, 9.));
  }
  c = mix(c, vec3(.930, .760, .575), sat(-form * 2.2) * .45);
  // Banks and painted slopes only turn a warmer tone.
  c *= mix(vec3(1.), vec3(.975, .925, .870), smoothstep(.3, .8, slope));

  float grain = noiseG(p, 6.1).a - .5, mottle = noiseG(p, 1.7).r - .5;
  c *= 1. + grain * .05 * seen(.03) + mottle * .05 * seen(.12);
  c = windblown(c, p, inland);
  vec4 d = crumbs(p, .11, .5 * smoothstep(.56, .72, noiseG(p, 23.).r));
  return mix(c, d.rgb, d.a);
}

// Pinprick holes where air escapes from soaked sand: a dark dot with a lit lip on the far side from the sun.
vec3 airHoles(vec3 c, float cell, float share) {
  float wide = cell / spot.px, there = smoothstep(9., 16., wide), k = 1. / (cell * 24.);
  if (there <= 0.) return c;
  vec4 t = textureGrad(uCellTex, spot.p * k + .09, spot.dx * k, spot.dy * k);
  if (t.g < 1. - share) return c;
  vec2 e = (t.ba - .5) / .6;
  float d = length(e) * wide, r = max(mix(.05, .11, fract(t.g * 40.)) * wide, .9);
  c = mix(c, vec3(.975, .900, .815), .7 * there * smoothstep(r + 2., r + 1., length(e * wide + sunward() * r * .7)));
  return mix(c, c * vec3(.68, .59, .55), there * smoothstep(r + .6, r - .6, d));
}

// Rills cut by the backwash: a stem rises out of smooth sand and forks one to four times on the way to the sea; some branches
// stop early, others close around an islet of sand and run on as one. x: groove, y: its lit bank.
// A fork is a fold of the plane, so every generation costs one fold.
vec2 rills(vec2 p, vec2 sea) {
  const float CELL = .58;
  vec2 across = vec2(-sea.y, sea.x), q = p / CELL, i0 = floor(q - .5), sum = vec2(0.);
  float there = smoothstep(.0075, .0035, gPx), light = clamp(dot(across, sunward()) * 1.6, -1., 1.);
  if (there <= 0.) return sum;
  float bend = calm(p, 4.1).r - .5;
  for (int k = 0; k < 4; k++) {
    vec2 i = i0 + vec2(k & 1, k >> 1);
    vec3 h = hash32(i + 61.);
    if (h.x > .16) continue;
    vec2 e = p - (i + .5 + (h.yz - .5) * .7) * CELL;
    float grow = mix(.6, 1.15, fract(h.x * 53.)), x = dot(e, across) / grow, y = dot(e, sea) / grow + .33, flip = 1.;
    x += bend * .12 + .022 * sin(y * 13. + h.y * TAU) + .008 * sin(y * 31. + h.z * TAU);
    if (y < 0. || y > .72) continue;
    float at = 0., len = mix(.13, .24, h.z), open = mix(.035, .075, h.y), wide = mix(.0022, .0045, h.z), path = h.y * 7.;
    float forks = 1. + floor(fract(h.z * 23.) * 4.), rise = smoothstep(0., .12, y);
    for (int g = 0; g < 5; g++) {
      if (float(g) > forks) break;
      // No groove is wider than three pixels, however close the eye.
      float pen = clamp(wide, spot.px * .55, spot.px * 1.2), a = min(wide / pen * 1.4, 1.) * rise;
      vec2 luck = hash22(vec2(path, h.x * 91. + float(g)));
      // A branch that is cut short runs dry before it can fork again.
      bool dry = g > 0 && luck.x < .26;
      float reach = len * (dry ? .55 : 1.), run = smoothstep(at - .012, at + .012, y) * smoothstep(at + reach * 1.08, at + reach * (dry || float(g) == forks ? .35 : .98), y);
      sum.x = max(sum.x, a * run * smoothstep(pen * 1.35, pen * .55, abs(x)));
      float bank = x * flip * light;
      sum.y = max(sum.y, a * run * smoothstep(pen * 2.6, pen * 1.8, abs(x)) * smoothstep(pen * .9, pen * 1.3, -bank));
      if (dry) break;
      // Beyond its fork a stem runs on as two, which part for good or meet again.
      float next = len * mix(.5, 1.1, luck.y), u = max(y - at - len, 0.) / next, s = x < 0. ? -1. : 1.;
      bool islet = luck.x > .74;
      path = path * 2. + s;
      flip *= s;
      x = abs(x) - open * (islet ? 2.4 * max(u - u * u, 0.) : mix(.35, 1.65, hash11(path + h.z * 9.)) * u / (u + .8) * 1.5);
      at += len;
      len = next;
      open *= .56;
      wide *= .74;
    }
  }
  return sum * there;
}

// Seconds since water last left a point that lies rise metres above the sea. A wave that did not get there does not count.
float sinceBare(Swash s, float rise) {
  float slope = max(s.shore.a, .05);
  vec2 top = s.run.yx * slope, bare = SW_HOLD + (SW_DOWN - SW_HOLD) * pow(clamp(1. - rise / max(top, 1e-3), 0., 1.), vec2(1. / 1.7));
  return uWave.y * (top.x > rise && s.phase > bare.x ? s.phase - bare.x : top.y > rise ? s.phase + 1. - bare.y : s.phase + 1.5);
}

// Granulated pigment: pale flecks and a few small pits, just large enough to be told apart from the painter's distance.
vec3 flecks(vec3 c, float cell, float amount) {
  if (cell < 1.3 * spot.px) return c;
  float k = 1. / (cell * 24.);
  vec4 t = textureGrad(uCellTex, spot.p * k + .37, spot.dx * k, spot.dy * k);
  float there = smoothstep(1.3, 2.6, cell / spot.px) * mix(.3, 1., smoothstep(.002, .006, spot.px)), body = smoothstep(.10, .35, t.r) * there;
  float rich = amount * smoothstep(.35, .60, noiseG(spot.p, 2.3).g);
  c = mix(c, mix(c, vec3(.965, .840, .690), .40), body * smoothstep(.68, .74, t.g) * mix(.12, 1., rich));
  return mix(c, c * vec3(.86, .80, .75), there * smoothstep(.20, .12, length(t.ba - .5) + .5 * t.g) * mix(.15, 1., rich));
}

// up: metres from the highest reach, + on the wet side. film: 1 where a mirror film is left. since: seconds since the water left.
// bared: 1 where the sand lies open, 0 where water covers it.
vec3 wetSand(vec2 p, vec2 sea, float up, float film, float since, float bared, vec3 view) {
  vec4 n = noiseG(p, 9.), dab = dabsG(p, 6.);
  float near = smoothstep(.0095, .0045, spot.px);
  // Soaked sand is dark and warm; it pales within seconds, the higher ground first.
  float pale = smoothstep(0., 1., since / 2.3 + (n.b - .4) * .25 - .1 * smoothstep(.3, 1.4, up));
  vec3 c = mix(vec3(.878, .738, .585), vec3(.852, .668, .482), smoothstep(.40, .62, n.g + (dab.r - .5) * .12));
  c *= mix(vec3(.910, .835, .750), vec3(1.), pale) * (1. + vec3(.03, .055, .075) * smoothstep(1.8, 3.6, since));

  // Where the film still stands it mirrors the sky: soft sheens fixed to the sand, combed one way like the dry sand above.
  // They shrink toward the sea; under water there is nothing to mirror, and the bed looks a little paler.
  c = mix(vec3(.920, .795, .615), c, mix(.45, 1., bared));
  vec2 q = WIND * p + (calm(p, 23.).rg - .5) * vec2(0., 1.6);
  float level = textureLod(uNoiseTex, q * vec2(.12, .45), 1.).r - .5;
  vec4 brush = textureLod(uDabTex, q * vec2(.17, .42), max(log2(gPx * 430.), 2.5)); // soft at any distance: a film has no grain
  float lasting = 1. - smoothstep(.9, 3.6, since), graze = pow(1. - sat(-view.y), 3.);
  float pool = calm(p + SHEEN_PHASE, 40.).r + level * .16 + (brush.r - .5) * .10 + (dab.g - .5) * .16 + .20 * (smoothstep(.1, 1.2, up) - .55) + .16 * exp(-since * 3.) - .04 * (1. - lasting);
  float sky = smoothstep(.32, .56, pool) * mix(.45, 1., film) * bared;
  c = mix(c, mix(vec3(.840, .758, .695), vec3(.815, .752, .715), smoothstep(-.06, .06, level)), sky * .74);
  // Broken reflections inside the sheens, blue-grey and ivory; over the warm sand between them no more than a breath.
  float bands = smoothstep(.54, .70, brush.r + (n.r - .5) * .35) * smoothstep(.02, .3, up) * bared;
  c = mix(c, mix(vec3(.800, .775, .770), vec3(.945, .880, .800), smoothstep(.48, .52, brush.g)), bands * mix(.06, mix(.16 + .22 * near, .62, sat(graze * 1.6)), smoothstep(.2, .45, sky)) * mix(.55, 1., lasting));
  c = mix(c, mix(skyColor(vec3(view.x, -view.y, view.z)), vec3(.90, .84, .80), .35), max(sky, .35 * film * bared) * graze * .75);

  // Grains combed by the water: pale flecks and small pits, thick in places.
  float comb = smoothstep(.44, .58, calm(p + vec2(3., 8.), 21.).g) * (1. - .7 * sky);
  c = flecks(c, .026, comb);

  // Scratches left by older edges run parallel to the present one; between them lie finer ones.
  float gap = .8, faint = 1.;
  for (int i = 0; i < 3; i++) {
    float there = smoothstep(14., 30., gap / gPx);
    if (there <= 0.) break;
    vec4 t = noiseG(p + float(i) * 5.3, gap * 4.);
    float lane = up / gap + (n.r - .5) * 1.9 / gap + (t.g - .5) * .7, line = abs(fract(lane) - .5) * gap / max(gPx, .006);
    float mark = (1. - smoothstep(.5, 1.5, line)) * smoothstep(.54, .62, t.r) * step(.05, up) * there * faint;
    c = mix(c, hash11(floor(lane) + float(i) * 17.) < .55 ? vec3(.955, .860, .760) : c * vec3(.83, .77, .72), .34 * mark);
    gap *= .26;
    faint *= .8;
  }

  // From close by: branching rills, air holes, and grains that stand out of the film.
  if (near > 0.) {
    vec4 d = fineDabs(stretched(Patch(rot2(.5) * p, rot2(.5) * spot.dx, rot2(.5) * spot.dy, spot.px), vec2(.45, 1.)), 1.9);
    c = mix(c, c * vec3(.965, .930, .890), near * .45 * smoothstep(.12, .20, d.x));
    c = mix(c, mix(c, vec3(.965, .885, .800), .28), near * .5 * smoothstep(.12, .20, d.y));
    vec2 rill = rills(p, sea) * smoothstep(.45, .75, up);
    c = mix(c, c * vec3(.80, .735, .70), .4 * rill.x);
    c = mix(c, vec3(.975, .905, .830), .25 * rill.y);
    c = airHoles(c, .034, .20 * smoothstep(.42, .6, n.g + d.x * .2));
    // The film lies smooth; grains stand out only where it ends.
    float edge = smoothstep(.12, .4, sky) * smoothstep(.95, .6, sky) + smoothstep(.22, .05, abs(up - .08));
    float rough = min(edge, 1.) * smoothstep(.42, .58, noiseG(p, 2.9).r + d.x * .15);
    strewn = vec3(.07 * rough, .24 * rough, mix(.02, .34, rough));
  }
  vec4 s = crumbs(p, .19, .10);
  return mix(c, s.rgb, s.a * .8);
}

vec3 seaFloor(vec2 p, float depth, float off) {
  vec4 n = noiseG(p, 27.), k = noiseG(p, 13.);
  vec3 c = mix(vec3(.885, .755, .580), vec3(.945, .855, .690), smoothstep(.1, 1.1, depth));
  c = mix(c, vec3(.975, .915, .770), .6 * wash(n.r, .57, k.g));
  float ripple = sin(off * 7. + (k.r - .5) * 17. + (n.g - .5) * 22.);
  c *= 1. + .045 * smoothstep(.1, .9, ripple) * seen(.35) * smoothstep(.2, .8, depth) * smoothstep(.45, .6, n.g);
  // Long olive strokes and blotches, laid in two transparent coats.
  vec2 q = rot2(.62) * p;
  float a = wash(noiseG(q * vec2(.34, 1.), 15.).r + (dabsG(p, 9.).r - .5) * .08, .60, k.g);
  float b = wash(noiseG(p + 31., 11.).r + (dabsG(p, 6.).g - .5) * .16, .63, .1);
  float deep = smoothstep(.12, .7, depth);
  c = mix(c, vec3(.60, .54, .39), (.52 * a + .34 * b) * deep);
  if (deep * seen(.3) > 0.) c = mix(c, vec3(.52, .50, .37), .5 * strokes(p + 13., 2.3, 0., .5, 21.) * deep * seen(.3));

  // From close by: ripples on ripples, dark litter in their troughs, shell specks.
  float near = smoothstep(.011, .005, spot.px);
  if (near > 0.) {
    mat2 m = rot2(.4);
    vec2 r = ripples(Patch(m * p, m * spot.dx, m * spot.dy, spot.px), .24) * near * smoothstep(.05, .4, depth) * smoothstep(.42, .56, k.r);
    float lit = -r.x * clamp(dot(m * sunward(), vec2(0., 1.)) * 1.6, -1., 1.);
    c = mix(c, c * vec3(1.05, 1.055, 1.06), smoothstep(.2, .6, lit));
    c = mix(c, c * vec3(.90, .90, .905), smoothstep(.2, .6, -lit));
    float litter = smoothstep(.1, .8, -r.y) * near;
    c = mix(c, c * vec3(.80, .78, .72), litter * .6 * smoothstep(.52, .62, dabsG(p, .8).r));
    strewn = vec3(.05 + .16 * litter, .08 + .28 * litter, .1);
  }

  // Reef and weed further out: clumps with lit crowns and dark feet.
  float reef = wash(noiseG(p, 74.).r + (n.r - .5) * .55 + (dabsG(p, 17.).r - .5) * .16, .60, .12) * smoothstep(1.1, 2.4, depth) * smoothstep(9., 15., off);
  if (reef > 0.) {
    float clump = noiseG(p + (k.rg - .5) * 3., 38.).b, hue = dabsG(p, 21.).g;
    vec3 g = mix(vec3(.46, .50, .33), vec3(.62, .47, .32), smoothstep(.52, .60, hue));
    g = mix(g, vec3(.70, .68, .44), smoothstep(.30, .22, clump) * .8);
    c = mix(c, mix(g, vec3(.25, .33, .29), smoothstep(.42, .56, clump)), reef * .85);
  }

  vec2 w = p / 1.3, i = floor(w);
  vec3 h = hash32(i + 77.);
  if (h.x < .3 && seen(.12) > 0.) {
    vec2 e = rot2(h.y * 6.3) * (w - i - .5 - (h.yz - .5) * .5) * 1.3 / mix(.05, .17, h.z * h.z);
    e.y *= 1.4;
    vec2 drop = rot2(h.y * 6.3) * uSun.xz * .5;
    float aa = gPx / .1, body = smoothstep(1. + aa, 1. - aa, length(e)), foot = smoothstep(1.35, .8, length(e + drop));
    vec3 stone = mix(vec3(.55, .56, .46), vec3(.80, .62, .40), step(.6, h.y));
    c = mix(c, c * vec3(.62, .64, .68), foot * seen(.12) * .8);
    c = mix(c, stone * mix(.72, 1.12, smoothstep(-.2, .2, dot(e, drop) + .1)), body * seen(.12) * deep);
  }
  return c;
}

// The nearest of the three heart-shaped leaflets of a clover leaf of radius one. x: distance to its rim, - inside;
// y: place along its midrib, z: across it; axis: direction of the midrib.
vec3 leaflet(vec2 e, float spin, out vec2 axis) {
  float third = TAU / 3., a = spin + third * floor((atan(e.y, e.x + 1e-5) - spin) / third + .5);
  axis = vec2(cos(a), sin(a));
  vec2 l = vec2(dot(e, axis), dot(e, vec2(-axis.y, axis.x))), v = vec2(l.x, abs(l.y));
  // Two lobes with a notch between them, drawn together into the stalk.
  return vec3(min(length(v - vec2(.64, .21)) - .25, max(dot(v, vec2(-.642, .767)), dot(v - vec2(.64, .21), vec2(.767, .642)))), l);
}

// The meadow floor between the blades, from close by: short strokes in three generations, cushions of moss, clover, crumbs of
// bare earth with tiny stones.
vec3 undergrowth(vec3 c, vec2 p, float earth) {
  float near = smoothstep(.0095, .0045, spot.px);
  if (near <= 0.) return c;
  vec4 n = noiseG(p, 3.7), m = noiseG(p + 9., 1.3);
  mat2 lean = n.r + (m.r - .5) * .3 > .5 ? rot2(.9) : rot2(1.75);
  vec4 d = fineDabs(stretched(Patch(lean * p, lean * spot.dx, lean * spot.dy, spot.px), vec2(.30, 1.)), 1.25);
  float open = max(smoothstep(.35, .75, earth), .9 * smoothstep(.60, .64, m.g + d.y * .22) * smoothstep(.46, .56, n.g)), lush = near * (1. - open);
  c = mix(c, c * vec3(.80, .885, .80), lush * .85 * smoothstep(.09, .14, d.x));
  c = mix(c, c * vec3(1.13, 1.10, 1.02), lush * .85 * smoothstep(.11, .16, d.y));
  c = mix(c, c * vec3(.70, .82, .76), lush * .7 * smoothstep(.24, .29, d.x - d.y * .5));

  vec2 sun = sunward();
  float moss = smoothstep(.31, .26, n.b + (m.r - .5) * .5) * smoothstep(.50, .56, m.a * .06 + n.g) * lush * smoothstep(.0050, .0028, spot.px);
  if (moss > 0.) {
    float swell = noiseG(p + sun * .018, 3.7).b - n.b;
    vec4 tuft = fineCells(spot, .016, 0.);
    float lit = swell * 9. + dot(tuft.zw, sun) * 1.2 + tuft.y * .35;
    vec3 g = mix(vec3(.415, .515, .285), vec3(.600, .660, .330), smoothstep(-.12, .02, lit));
    c = mix(c, mix(g, vec3(.745, .765, .430), smoothstep(.22, .34, lit)), moss * .85);
  }
  float clover = smoothstep(.50, .56, noiseG(p + 23., 6.1).r + (m.b - .4) * .12) * lush * smoothstep(.0045, .0022, spot.px), veins = smoothstep(.0016, .0009, spot.px);
  for (int l = 0; l < 2; l++) {
    vec2 q = p / .042 + float(l) * vec2(.5, .37), i = floor(q);
    vec3 h = hash32(i + 131. + float(l) * 57.);
    if (clover <= 0. || h.x > .56) continue;
    vec2 e = (q - i - .5 - (h.yz - .5) * .24) / .40, axis;
    float soft = spot.px / .030, spin = h.y * TAU;
    vec3 leaf = leaflet(e, spin, axis);
    float across = abs(leaf.z);
    // Each half of a leaflet is a plane of its own, folded along the midrib.
    vec3 g = mix(vec3(.330, .520, .335), vec3(.500, .665, .370), h.z);
    g *= mix(.86, 1.12, smoothstep(-.35, .35, dot(axis, sun) * .4 + sign(leaf.z) * dot(vec2(-axis.y, axis.x), sun)));
    float chevron = leaf.y - .56 + across * .75;
    g = mix(g, vec3(.735, .810, .600), .55 * smoothstep(.075 + soft * .5, .075 - soft * .5, abs(chevron) + across * .10) * step(.3, h.z));
    float rib = smoothstep(soft * 1.3, soft * .3, across), side = smoothstep(soft * 1.2, soft * .3, abs(fract((leaf.y - across * .8) * 7.) - .5) / 7.);
    g = mix(g, g * vec3(1.16, 1.12, 1.08), veins * max(rib, .5 * side));
    vec2 unused;
    c = mix(c, c * vec3(.62, .73, .72), clover * .75 * smoothstep(soft, -soft, leaflet(e + sun * .20, spin, unused).x));
    c = mix(c, g, clover * smoothstep(soft * .5, -soft * .5, leaf.x));
  }

  // Bare earth shows its own strokes and stones.
  float soil = open * near;
  if (soil > 0.) {
    vec3 e = mix(c, vec3(.790, .675, .500) * dot(c, vec3(.6, .8, .3)), .85 * smoothstep(.75, .35, earth));
    e = mix(e, e * vec3(.86, .80, .74), smoothstep(.07, .11, d.x));
    e = mix(e, e * vec3(1.09, 1.08, 1.05), smoothstep(.09, .13, d.y));
    c = mix(c, e, soil);
    c = grains(c, .028, .22 * soil, .31, .70);
    c = grains(c, .010, .36 * soil, .51, .70);
  }
  return c;
}

// Rock seen from above: straight-edged facets about a metre wide, each a plane of its own.
// xy: how far it leans, z: metres to its nearest edge, w: random; toSun: metres from its middle toward the sun.
vec4 facetAt(vec2 p, out float toSun) {
  const float WIDE = 1.35;
  vec2 q = p / WIDE + (calm(p, 9.).rg - .5) * .5, i0 = floor(q), c1 = vec2(0.), c2 = vec2(0.), own = vec2(0.);
  float d1 = 9., d2 = 9.;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 i = i0 + vec2(x, y), c = i + hash22(i + 41.), e = c - q;
    float d = dot(e, e);
    if (d < d1) { d2 = d1; c2 = c1; d1 = d; c1 = c; own = i; }
    else if (d < d2) { d2 = d; c2 = c; }
  }
  vec3 h = hash32(own + 17.);
  // Most facets are broken once more.
  float an = h.x * TAU, cut = dot(q - c1, vec2(cos(an), sin(an))) - (h.y - .5) * .3;
  float edge = min((d2 - d1) / (2. * max(length(c2 - c1), .05)), h.z < .75 ? abs(cut) : 9.) * WIDE;
  h = fract(h + (h.z < .75 ? step(0., cut) : 0.) * vec3(.43, .61, .37));
  toSun = dot(q - c1, sunward()) * WIDE;
  return vec4(h.xy - .5, edge, h.z);
}

// lying: 1 on level ground, where the slabs are seen from above.
// sun: 1 where the shadow map leaves the wall lit; it is folded into the painted planes here.
vec3 rock(vec3 g, vec4 surf, vec3 form, float lying, float sea, float sun, Patch face, out vec3 n, out float id, out float ink) {
  Block b = blockAt(g, surf.xy);
  float toSun = 0.;
  vec4 facet = lying > 0. ? facetAt(g.xz, toSun) : vec4(0., 0., 9., .5);
  vec2 wall = normalize(form.xz + 1e-4);
  vec3 side = vec3(-wall.y, 0., wall.x);
  float y = b.f * b.thick, upright = 1. - lying;
  vec2 at = vec2(dot(g.xz - b.centre, side.xz) / COLUMN, b.f - .5);
  // Blocks are chipped by slanted cuts into a few broad faces, each with its own tilt.
  float an = b.rnd.y * 6.28, cut = dot(at, vec2(cos(an), sin(an))) - (b.rnd.z - .5) * .3;
  float chip = dot(at, vec2(sin(an * 1.7), cos(an * 1.7))) - .28;
  vec2 k = fract(b.rnd.xz * 17.3 + step(0., cut) * .47 + step(0., chip) * .29);
  n = vec3(wall.x, 0., wall.y) + side * ((b.colRnd.z - .5) * 1.3 + (k.x - .5) * .9) + vec3(0., mix(.0, .7, k.y), 0.);
  // Here and there the top of a bed breaks off in an uneven ledge, a few chips long. It catches the sun; in shade it almost vanishes.
  vec4 chipped = textureLod(uNoiseTex, (g.xz + g.y * vec2(.21, -.17)) / 7.3, max(log2(gPx * 70.), 0.));
  float deep = mix(.04, .35, smoothstep(.36, .64, chipped.r)), lip = step(fract(b.rnd.y * 7.3 + b.colRnd.x), .35) * upright * smoothstep(.47, .52, chipped.g + (chipped.b - .5) * .12);
  lip *= smoothstep(deep + .02 + gPx * .5, max(deep - .02 - gPx * .5, 0.), b.thick - y) * smoothstep(.02, .10, b.joint);
  float ledge = lip * mix(.12, 1., sun) + smoothstep(.75, .35, length(surf.xy));
  n = mix(normalize(n), vec3(0., 1., 0.), min(ledge, 1.) * .7);
  n = normalize(mix(n, vec3(facet.x * .95, 1., facet.y * .95), lying));

  vec2 q = abs(wall.x) > abs(wall.y) ? g.zy : g.xy;
  if (lying > .5) q = g.xz * 1.6;
  vec4 d = textureLod(uDabTex, q / 14., log2(gPx * 73.)), m = calm(q, 41.);
  // Overlapping dabs up to a metre long keep every plane alive.
  vec4 dab = textureLod(uDabTex, rot2(b.colRnd.y * 1.2 - .2) * q / 6.7 + b.colRnd.xy, max(log2(gPx * 300.), 1.5));
  // Away from the sun the faces still turn in light thrown up by sea and sand, from the picture's left.
  float key = dot(n, uSun.xyz) * sun, fill = dot(n, normalize(vec3(-.62, .45, .62)));
  float t = max(key - .35 * lying, fill * .62 * upright) + (d.r - .5) * .10 + (dab.g - .5) * .06;
  // Cream and ochre washes run on across the faces.
  float hue = (d.g - .5) * .5 + (dab.r - .5) * .16 + b.colRnd.x * .22 * upright + (m.g - .5) * 1.6 + .40 - lying * (.25 - .3 * facet.w);
  vec3 light = mix(vec3(.945, .875, .725), vec3(.92, .77, .55), smoothstep(.47, .55, hue));
  light = mix(light, vec3(.87, .66, .45), smoothstep(.74, .80, hue) * .7);
  vec3 mid = mix(vec3(.735, .680, .600), vec3(.775, .625, .455), smoothstep(.45, .60, hue));
  vec3 dark = mix(vec3(.490, .485, .540), vec3(.52, .44, .40), smoothstep(.5, .8, hue));
  // Level facets lie open to the whole sky and differ little; each falls off gently from its sunny edge.
  dark = mix(dark, mid, .72 * lying);
  light = mix(light, mid, .30 * lying);
  vec3 c = mix(mix(dark, mid, smoothstep(.20, .24, t)), light, smoothstep(.46, .49, t));
  float lively = mix(.3, 1., smoothstep(.40, .60, m.r));
  c = mix(c, c * vec3(.92, .89, .885), lively * smoothstep(.56, .62, dab.r));
  c = mix(c, c * vec3(1.06, 1.05, 1.03), lively * smoothstep(.56, .62, dab.g));
  // Where the washes run calm the thin beds of the rock show instead.
  vec4 thin = textureLod(uDabTex, (q + b.colRnd.zx * 3.) / vec2(10., 4.3), max(log2(gPx * 240.), 1.));
  float layered = smoothstep(.45, .85, upright), beds = layered * (1. - lively) * seen(.3);
  c = mix(c, c * vec3(.88, .825, .79), beds * smoothstep(.54, .60, thin.r));
  c = mix(c, c * vec3(1.07, 1.06, 1.03), beds * smoothstep(.56, .62, thin.g));

  // Few fractures, hair-thin and broken.
  float crack = mix(min(abs(cut), abs(chip) + .4 * step(.5, b.rnd.x)) * COLUMN, facet.z, lying), hair = max(.008, gPx * .55);
  c = mix(c, vec3(.36, .29, .27), .45 * smoothstep(hair * 1.8, hair * .6, crack) * smoothstep(.45, .7, b.rnd.y + lying * .4) * smoothstep(.50, .62, d.g + lying * .06) * seen(.15));
  // Chipped rims of the facets catch the light on one side and drop a narrow shadow on the other.
  c *= 1. + vec3(.08, .075, .06) * lying * clamp(toSun * 1.6, -1., 1.);
  float chips = (dab.r - .5) * .22 + .05 * smoothstep(.45, .60, d.r); // whole stretches of edge are worn away
  c = mix(c, vec3(.975, .915, .790), .55 * lying * smoothstep(.10, .06, facet.z + chips) * smoothstep(.05, .25, toSun) * mix(.4, 1., sun) * seen(.10));
  c = mix(c, c * vec3(.70, .67, .74), .75 * lying * smoothstep(.08, .04, facet.z + chips) * smoothstep(-.05, -.25, toSun) * seen(.10));
  // Rust strata span whole columns; they show on walls only, since on level ground they would trace its contours.
  float bed = (g.y + dot(g.xz, vec2(.16, .09))) * .55 + m.r * 2., line = abs(fract(bed) - .5) / .55;
  c = mix(c, c * vec3(.86, .70, .56), .55 * smoothstep(.16, .04, line + (d.r - .5) * .3) * smoothstep(.48, .6, m.b + d.g * .4) * layered * seen(.2));

  float w = max(.02, gPx * .6), some = smoothstep(.62, .74, d.r * .35 + b.rnd.x * .65);
  float seam = min(b.joint, min(y, b.thick - y) * 1.3);
  float kissed = smoothstep(.30, .50, t);
  c = mix(c * mix(vec3(1.), vec3(1.04, 1.05, 1.08), lip * (1. - kissed)), vec3(.985, .92, .78), .7 * lip * kissed);
  // Recesses between the columns gather a soft cool shade; only a few carry a pen line.
  c *= 1. - vec3(.26, .25, .18) * upright * smoothstep(.42, .26, b.joint + (d.r - .5) * .4) * (1. - .5 * step(.46, t));
  c = mix(c, vec3(.25, .20, .19), smoothstep(w * 1.6, w * .5, seam) * some * upright * .6);
  c = stoneDetail(c, face, form, g.y - sea, 0.);
  float wet = smoothstep(.8, .45, g.y - sea + (d.r - .5) * .5);
  c = mix(c, c * vec3(.58, .60, .50), wet);
  id = upright > .5 ? fract(dot(b.col, vec2(.371, .713)) + b.layer * .293) : .5;
  ink = mix(.05, .6, some) * upright;
  float lit = smoothstep(-.02, .16, key);
  return c * mix(vec3(.82, .80, .845), uSunCol.rgb, lit);
}

// Slope and cover averaged over a ring of radius r (m); steepest: the largest slope met there.
vec4 around(vec2 p, float r, out float steepest) {
  vec4 a = surfAt(p + vec2(r, 0)), b = surfAt(p - vec2(r, 0)), c = surfAt(p + vec2(0, r)), d = surfAt(p - vec2(0, r));
  steepest = sqrt(max(max(dot(a.xy, a.xy), dot(b.xy, b.xy)), max(dot(c.xy, c.xy), dot(d.xy, d.xy))));
  return (a + b + c + d) * .25;
}

// Share of the ground within half a metre that lies in the sun.
float openness(vec3 wp) {
  vec4 c = uShadowMat * vec4(wp + vec3(0., .06, 0.), 1.);
  float s = 0.;
  for (int i = 0; i < 8; i++) s += shadowTap(c.xyz + (uShadowMat * vec4(SHADOW_TAPS[i].x * .7, 0., SHADOW_TAPS[i].y * .7, 0.)).xyz);
  return s / 8.;
}

void main() {
  vec3 g = vGround;
  vec2 p = g.xz;
  spot = patchOf(p);
  gPx = max(length(spot.dx), length(spot.dy));
  gMean = sqrt(length(spot.dx) * length(spot.dy));
  strewn = vec3(0.);
  motley = .70;
  vec4 surf = surfAt(p);
  float sea = uWave.x, up = g.y - sea;
  vec3 n = groundNormal(surf);

  vec4 tuft = dabsG(p, 6.), lump = noiseG(p, 15.);
  float slope = length(surf.xy), level = smoothstep(.6, .35, slope);
  // On a slope the brush marks would draw the edge of the turf out into teeth; there it hangs over in round clumps.
  float clump = noiseG(p, 8.).b;
  vec2 fray = mix(vec2((exp(-2. * clump * clump) - .6) * .5), tuft.rg - .5, level), swing = mix(calm(p, 15.), lump, level).rg - .5;
  float border = surf.b - .5 + fray.x * .55 * seen(.25) + swing.x * 1.1 + .4 * smoothstep(.75, 1., surf.b);
  float turf = smoothstep(.02, .3, surf.b) * smoothstep(-.06, .06, border);
  // Slope and cover over a few metres carry the big value planes.
  const float r = 1.4;
  float steepest, farther;
  vec4 mean = around(p, r, steepest), wide = around(p, r + 2., farther);
  // Rock shows where the land really breaks off. A smooth slope stays green even if it is steep here and there:
  // moderate walls count only where they are broad, and small breaks bare the earth.
  steepest = max(slope, steepest);
  // Under water sand lies over everything but the feet of cliffs.
  if (up < .2 && steepest > 1.) {
    float wall = max(smoothstep(-.6, .2, up), wallAt(g, surf.xy));
    surf.a *= wall;
    mean.a *= wall;
    steepest *= wall;
  }
  float scarp = smoothstep(1.40, 1.65, steepest) * smoothstep(.18, .36, mean.a), sheer = smoothstep(2., 2.5, steepest);
  float cliff = max(scarp * smoothstep(1.25, 1.5, length(wide.xy)), sheer);
  vec3 form = groundNormal(mean);
  Patch face = patchOn(g, form);
  // Hillsides stay green down to the rock; only sand a visitor has painted there keeps its place.
  vec3 brushed = textureLod(uPaintTex, worldUV(p), 0.).rgb, painted = smoothstep(.3, .6, brushed);
  float crumble = dabsG(p, 1.7).r - .5;
  painted.z = smoothstep(.42, .56, brushed.b + (crumble * .85 + (tuft.r - .5) * .7) * smoothstep(0., .2, brushed.b) * smoothstep(1., .8, brushed.b));
  float inland = smoothstep(1.1, 1.22, up + swing.x * .9 + fray.y * .5);
  float sandy = painted.x, hillside = smoothstep(.47, .53, slope + (lump.g - .5) * .3 + (tuft.r - .5) * .12) * inland * (1. - sandy);
  float rocky = smoothstep(-.05, .05, surf.a - .5 + (tuft.r - .5) * .3 + (lump.r - .5) * .3), scuffed = rocky * scarp * (1. - cliff) * (1. - max(painted.y, painted.z));
  float stone = max(painted.z, rocky * cliff * max(level, smoothstep(.2, .4, mean.a)));
  stone = max(stone, cliff * smoothstep(1.12, 1.28, slope + (tuft.r - .5) * .3) * (1. - max(painted.x, painted.y)));
  // Where rock is let into turf there is no sand between the two.
  turf = mix(turf, 1. - stone, max(hillside, smoothstep(.7, .95, surf.a + surf.b) * smoothstep(.02, .1, surf.a) * inland)) * (1. - stone * level);
  // Between rock faces turf holds on ledges only.
  float hold = smoothstep(1.02, .92, slope + crumble * .10 + (lump.g - .5) * .3);
  // Nothing green grows where the sea washes over.
  turf = smoothstep(.42, .58, smoothstep(.3, .7, turf) * mix(1., hold, cliff)) * smoothstep(.22, .38, up + fray.y * .2);
  stone *= 1. - turf;
  float bare = 1. - max(turf, stone);

  // Bare ledges between rock faces are rock too, not little beaches.
  float ledge = max(cliff * step(.7, slope), smoothstep(.28, .42, mean.a)) * bare * (1. - sandy) * (1. - level);
  stone += ledge;
  bare -= ledge;

  float shadow = sunShadow(vWorld, form) * (1. - 2.2 * (1. - cloudShade(p)));
  float sun = shadow * smoothstep(-.02, .16, dot(form, uSun.xyz));
  vec3 c = vec3(0.);
  float id = 0., ink = 0.;
  if (bare > 0.) {
    vec4 shore = shoreAt(p);
    // Only the zones a pixel lies in are painted: dry sand, wet sand, sea floor, with short overlaps.
    float high = -1e3, wet = 0., film = 0., since = 0., bared = 1.;
    vec2 offing = seaward(p);
    if (up < uWave.z * 3.2 + .1) {
      Swash sw = swashAt(p, g.y);
      high = (sw.reach - g.y) / max(shore.a, .05) + (tuft.g - .5) * .05;
      wet = max(smoothstep(-.02, .02, high), smoothstep(.35, .6, sw.wet) * .55);
      since = sinceBare(sw, max(up, 0.));
      film = sw.wet * mix(1., .6, smoothstep(.2, 2.6, since));
      bared = smoothstep(.15, 0., sw.behind);
    }
    if (wet < 1.) {
      c = drySand(p, (up - uWave.z * .95) / max(shore.a, .07), dot(n, uSun.xyz) - uSun.y, slope);
      c *= 1. - .10 * exp(min(high, 0.) * 5.) * step(high, 0.);
    }
    if (wet > 0. && up > -.25) {
      vec3 dryer = strewn;
      vec3 damp = wetSand(p, offing, high, film, since, bared, normalize(vWorld - uCamPos.xyz));
      strewn = mix(dryer, strewn, wet);
      c = mix(c, damp * (1. - vec3(.10, .13, .14) * exp(-max(high, 0.) * 9.)), wet);
    }
    if (up < 0.) c = mix(c, seaFloor(p, -up, shore.g), smoothstep(0., -.25, up));
    c = grains(c, .021, strewn.x, 0., motley);
    c = grains(c, .0085, strewn.y, .41, motley);
    c = grains(c, .0034, strewn.z, .73, motley);
    c = mix(c, c * vec3(.80, .80, .82), smoothstep(.02, .2, surf.b) * smoothstep(-.30, -.04, border) * .5 * (1. - hillside));
    // Shade on sand is thin, cool and blue-grey with a breath of lilac, and thins out toward its edges.
    if (sun < 1.) c *= mix(mix(vec3(.695, .800, 1.035), vec3(.755, .775, 1.02), .3 * wash(lump.r, .5, .5)) * (1. + .16 * openness(vWorld)), vec3(1.), sat(sun));
  }
  if (turf > 0.) {
    float bend;
    vec3 lie = meadowForm(p, bend);
    vec4 field = meadowPaint(p, lie, bend, gMean);
    // Where the ground broke away without baring rock, earth shows in a few strokes.
    float scar = smoothstep(.44, .56, scuffed * .75 + (tuft.g - .5) * .9 + (lump.g - .5) * .5) * smoothstep(0., .3, scuffed);
    vec3 soil = mix(vec3(.790, .655, .490), vec3(.865, .755, .580), smoothstep(.44, .56, tuft.r)) * mix(vec3(.74, .78, .90), vec3(1.), smoothstep(.50, .58, field.r));
    field = mix(field, vec4(soil, 1.), scar * .9);
    vec3 m = undergrowth(field.rgb, p, field.a) * mix(vec3(.80, .86, .82), vec3(1.), max(smoothstep(.02, .30, border), max(hillside, stone + level * smoothstep(.02, .1, surf.a))));
    // Gravel lies scattered where painted rock runs out into the turf.
    float gravel = smoothstep(.10, .45, brushed.b) * smoothstep(.35, .55, tuft.g + crumble * .4);
    m = grains(grains(m, .24, .45 * gravel, .13, 0.), .11, .30 * gravel, .57, 0.);
    c = mix(c, meadowShade(m, sat(shadow)), turf / (turf + bare));
    n = form;
  }
  if (stone > 0.) {
    vec3 tilt;
    vec3 k = rock(g, surf, form, smoothstep(.84, .36, slope), sea, shadow, face, tilt, id, ink);
    c = mix(c, k, stone);
    n = normalize(mix(n, tilt, stone));
    ink *= stone;
  }
  if (uClimate.x < 38. && g.y > uClimate.x - 5.) {
    float drift = 3.8*(lump.r-.5) + 1.9*(tuft.g-.5) - 2.*dot(form.xz,uWind.xy);
    float snow = smoothstep(-1.,1.4,g.y-uClimate.x+drift-3.*max(0.,slope-.55));
    snow *= smoothstep(.35,.8,form.y) * (1.-max(painted.x,max(painted.y,painted.z)));
    vec3 ice = mix(vec3(.52,.66,.82),vec3(1.,.987,.94),clamp(shadow*(.48+.68*dot(form,uSun.xyz)),0.,1.));
    c = mix(c, ice + .06*(tuft.g-.5), snow);
    ink *= 1.-.7*snow;
  }
  if ((uClimate.y > .5 || (uClimate.w > .5 && painted.x > .1)) && sandy > .1 && up > 1.) {
    float lee = smoothstep(.1,2.5,heightAt(p-uWind.xy*4.)-g.y);
    vec2 air = uWind.xy - form.xz*dot(form.xz,uWind.xy);
    float dust = noiseG(p-air*uTime*1.7*uWind.z,6.).r;
    vec3 ochre = mix(vec3(.65,.42,.41),vec3(1.,.79,.49),smoothstep(-.6,.25,dot(form.xz,uWind.xy)));
    c = mix(c,ochre,sandy*(.38+.24*(1.-lee)*dust*min(1.,uWind.z)));
  }
  writeSurface(c, n, id, ink);
}`;

/** Patch index for ground without relief: coarse cells inside, every border vertex kept so neighbours still meet. */
function smoothIndex(step) {
  const out = [], last = CELLS - step, at = (i, j) => j * (CELLS + 1) + i;
  for (let z = 0; z < CELLS; z += step)
    for (let x = 0; x < CELLS; x += step) {
      const ring = [];
      const edge = (x0, z0, x1, z1, fine) => {
        const n = fine ? step : 1;
        for (let k = 0; k < n; k++) ring.push(at(x0 + ((x1 - x0) * k) / n, z0 + ((z1 - z0) * k) / n));
      };
      const a = x + step, b = z + step;
      edge(x, z, x, b, x === 0);
      edge(x, b, a, b, z === last);
      edge(a, b, a, z, x === last);
      edge(a, z, x, z, z === 0);
      // Fan from a corner that touches no subdivided edge.
      const hub = ring.indexOf(at(x === 0 ? a : x, z === 0 ? b : z)), n = ring.length;
      for (let k = 1; k < n - 1; k++) out.push(ring[hub], ring[(hub + k) % n], ring[(hub + k + 1) % n]);
    }
  return new Uint16Array(out);
}

export default function create(ctx) {
  const { gl, terrain } = ctx;
  const { size, res, heights } = terrain;
  const grid = gridMesh(CELLS, CELLS);
  const batch = (index) => {
    const data = new Float32Array(MAX_PATCHES * 3);
    const mesh = new Mesh(gl, {
      attrs: [
        { loc: 0, size: 2, data: grid.pos },
        { loc: 8, size: 3, data, divisor: 1, dynamic: true },
      ],
      index,
    });
    return { mesh, data, count: 0 };
  };
  const relief = batch(grid.index), smooth = batch(smoothIndex(STEP)), wide = batch(smoothIndex(STEP / 2));
  const batches = [relief, smooth, wide];
  const prog = ctx.program('terrain', VS, FS);
  const shadow = ctx.program('terrain-shadow', SHADOW_VS, 'void main() {}');

  // Height range of every quadtree node and whether it holds steep ground, finest level last.
  const bounds = Array.from({ length: LEVELS + 1 }, (_, l) => ({ lo: new Float32Array(4 ** l), hi: new Float32Array(4 ** l), steep: new Uint8Array(4 ** l) }));
  const leaves = 1 << LEVELS, span = res / leaves;
  function measure({ x0, z0, x1, z1, height }) {
    if (height === false) return; // only paint has changed
    const cell = (v) => Math.min(leaves - 1, Math.max(0, Math.floor((v / size + 0.5) * leaves)));
    const { lo, hi, steep } = bounds[LEVELS], limit = ((STEEP * size) / res) ** 2;
    for (let j = cell(z0 - 1); j <= cell(z1 + 1); j++)
      for (let i = cell(x0 - 1); i <= cell(x1 + 1); i++) {
        let a = Infinity, b = -Infinity, s = 0;
        for (let v = Math.max(0, j * span - 2); v < Math.min(res, (j + 1) * span + 2); v++)
          for (let u = Math.max(0, i * span - 2); u < Math.min(res, (i + 1) * span + 2); u++) {
            const h = heights[v * res + u];
            if (h < a) a = h;
            if (h > b) b = h;
            if (u + 1 < res && v + 1 < res) s = Math.max(s, (heights[v * res + u + 1] - h) ** 2 + (heights[(v + 1) * res + u] - h) ** 2);
          }
        lo[j * leaves + i] = a;
        hi[j * leaves + i] = b;
        steep[j * leaves + i] = s > limit ? 1 : 0;
      }
    for (let l = LEVELS - 1; l >= 0; l--) {
      const n = 1 << l, up = bounds[l], down = bounds[l + 1];
      for (let j = 0; j < n; j++)
        for (let i = 0; i < n; i++) {
          const a = j * 4 * n + i * 2, b = a + 2 * n;
          up.lo[j * n + i] = Math.min(down.lo[a], down.lo[a + 1], down.lo[b], down.lo[b + 1]);
          up.hi[j * n + i] = Math.max(down.hi[a], down.hi[a + 1], down.hi[b], down.hi[b + 1]);
          up.steep[j * n + i] = down.steep[a] | down.steep[a + 1] | down.steep[b] | down.steep[b + 1];
        }
    }
  }
  terrain.onChange(measure);

  const planes = new Float32Array(16);
  let floor = -Infinity, rough = relief;
  /** Side planes of a projection whose visible x and y run from `min` to w. */
  function setPlanes(m, min) {
    for (let c = 0; c < 4; c++) {
      const w = m[c * 4 + 3];
      for (let a = 0; a < 2; a++) {
        planes[a * 8 + c] = m[c * 4 + a] - min * w;
        planes[a * 8 + 4 + c] = w - m[c * 4 + a];
      }
    }
  }
  function visit(l, i, j) {
    const n = 1 << l, side = size / n, k = j * n + i, { lo, hi, steep } = bounds[l];
    if (hi[k] < floor) return;
    const x = i * side - size / 2, z = j * side - size / 2, y0 = lo[k] - 1, y1 = hi[k] + 1;
    for (let o = 0; o < 16; o += 4) {
      const a = planes[o], b = planes[o + 1], c = planes[o + 2];
      // Rock displacement moves vertices up to a metre sideways.
      if (a * (a > 0 ? x + side + 1 : x - 1) + b * (b > 0 ? y1 : y0) + c * (c > 0 ? z + side + 1 : z - 1) + planes[o + 3] < 0) return;
    }
    const { target, dist } = ctx.camera.pose, half = side / 2;
    const dx = Math.max(Math.abs(target[0] - x - half) - half, 0), dz = Math.max(Math.abs(target[2] - z - half) - half, 0);
    if (side > LARGEST || (l < LEVELS && Math.hypot(dx, dz, FOCUS * dist) < RANGE * side)) {
      for (let q = 0; q < 4; q++) visit(l + 1, i * 2 + (q & 1), j * 2 + (q >> 1));
      return;
    }
    const to = steep[k] ? rough : side < LARGEST ? smooth : wide;
    if (to.count === MAX_PATCHES) return;
    to.data[to.count * 3] = x;
    to.data[to.count * 3 + 1] = z;
    to.data[to.count * 3 + 2] = side;
    to.count++;
  }
  function drawPatches(matrix, min, lowest, steepBatch) {
    for (const b of batches) b.count = 0;
    floor = lowest;
    rough = steepBatch;
    setPlanes(matrix, min);
    visit(0, 0, 0);
    for (const { mesh, data, count } of batches) {
      mesh.update(8, data.subarray(0, count * 3));
      mesh.draw(count);
    }
  }

  const { data, offsets } = ctx.frame;
  const shadowMat = data.subarray(offsets.uShadowMat, offsets.uShadowMat + 16);
  return {
    name: 'terrain-surface',
    drawShadow() {
      shadow.use();
      // The open sea floor lies too deep to throw a visible shadow.
      drawPatches(shadowMat, 0, ctx.params.tide - 2, wide);
    },
    drawOpaque() {
      setState(gl, { cull: 'back' });
      prog.use().set({ uPaintTex: terrain.paintTex });
      drawPatches(ctx.camera.viewProj, -1, -Infinity, relief);
    },
  };
}
