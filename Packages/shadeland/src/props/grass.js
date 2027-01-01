// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { InstanceStream, Mesh, setState, Target } from '../core/gl.js';
import { clamp, hash2, noise2, smoothstep, TAU } from '../core/math.js';
import '../render/meadow.js';

// Every tuft has a fixed place on a world-anchored lattice. Meadow layer k holds the tufts whose cell is a multiple
// of 2^k but not of 2^(k+1), and reaches further than layer k-1. Walking away, the finest tufts shrink to nothing
// while the remaining ones grow, so density follows the view without popping. Tiles of tufts are planted once on the
// CPU and again when their ground is edited; each frame lists the tufts in view, sorted by the detail they need.
// Under the grass lie generations of herbs, each half the size of the one before and only there close to the eye.
const SPACING = 0.0625; // metres between cells of layer 0
const REACH = [2.7, 9.5, 22, 66, 132, 264, 528, 1056]; // metres from the eye at which each layer has faded out (35 degree lens)
const TURF = 3; // layers below this one are short turf that covers the ground close to the eye
const LENS = Math.tan((35 * Math.PI) / 360);
const BLOCKS = 4; // a meadow tile is 4 x 4 blocks of 2 x 2 cells, one of which belongs to a coarser layer
const FAN_CELL = 2.6, FAN_CELLS = 8, FANS = 3; // beach grass stands in groups of up to three fans per cell
const VERGE_CELL = 0.48, VERGE_CELLS = 12; // low clumps that break the line between green and sand
const HERB_CELL = 0.08, HERB_CELLS = 8, HERB_REACH = [4.4, 2.1, 1]; // cell of the largest herbs, cells along a tile, reach of each generation
const LAYERS = [
  ...HERB_REACH.map((reach, k) => ({ herbs: true, level: k, slots: HERB_CELLS ** 2, tile: (HERB_CELLS * HERB_CELL) / 2 ** k, reach })),
  ...REACH.map((reach, k) => ({ level: k, slots: BLOCKS * BLOCKS * 3, tile: BLOCKS * 2 * SPACING * 2 ** k, reach })),
  { fans: true, slots: FAN_CELLS * FAN_CELLS * FANS, tile: FAN_CELLS * FAN_CELL, reach: 260 },
  { verge: true, slots: VERGE_CELLS ** 2, tile: VERGE_CELLS * VERGE_CELL, reach: 115 },
].map((layer, id) => ({ id, ...layer }));
const MEADOW = 0, TALL = 1, HANGING = 2, MOSS = 3, CLOVER = 4, ROSETTE = 5, SPEEDWELL = 6;
const LEAN = 0.17; // of meadow tufts, per unit of height lost over the 3 m around them
const FIELDS = 10; // per tuft: xyz, size, kind, seed, lean xz, stalks, flower species (0 = seed heads)
const SLOT_BYTES = FIELDS * 4 + 5; // with how far it has grown and whether it should
const FADE = 0.3; // seconds a tuft takes to shrink away or grow back after an edit
const REPLANT = 24; // edited tiles replanted per frame
const TILE_BYTES = 200; // of a tile without its tufts
const KEEP_BYTES = 24 * 2 ** 20; // planted tiles kept in memory; beyond that the ones longest out of sight are forgotten

const MAX_TUFTS = 16384;
const ROW = 256;
const SCREEN = 882; // picture height in px that detail and line widths are judged at
// Blade meshes: blades, segments, tallest tuft in px they suit. A tuft uses the first that fits.
const DETAIL = [[5, 2, 30], [9, 3, 80], [9, 5, Infinity], [15, 3, 80], [15, 5, Infinity], [26, 6, Infinity]];
const SHADOW_DETAIL = [15, 3];

const PLACE_VS = /* glsl */ `
layout(location = 0) in vec4 aPlace; // xz, size, blades
layout(location = 1) in vec4 aKind;  // kind, seed, lean
// One point per instance.
flat out vec4 vPlace;
flat out vec4 vKind;
void main() {
  vPlace = aPlace;
  vKind = aKind;
  gl_PointSize = 1.;
  gl_Position = vec4((vec2(gl_InstanceID % ROW, gl_InstanceID / ROW) + .5) / vec2(ROW, MAX_TUFTS / ROW) * 2. - 1., 0., 1.);
}`;

const PLACE_FS = /* glsl */ `
#include <meadow>
flat in vec4 vPlace;
flat in vec4 vKind;
layout(location = 0) out vec4 oRoot;  // xyz, blade length (0 = no tuft)
layout(location = 1) out vec4 oShape; // kind, seed, xz lean
layout(location = 2) out vec4 oSway;  // xz wind bend, blades
layout(location = 3) out vec4 oTone;  // ground colour at the root
void main() {
  vec2 p = vPlace.xy;
  float y = heightAt(p), bend;
  vec3 lie = meadowForm(p, bend);
  // The fine strokes right in front of the eye are left out: a tuft takes the colour of the wash it stands in.
  vec4 ground = meadowPaint(p, lie, bend, .03);
  // Worn earth keeps a few short tufts, so it never looks swept.
  float bare = vKind.x == 0. ? mix(1., vKind.y > .72 ? .65 : 0., smoothstep(.25, .75, ground.a)) : 1.;
  // The last hand's breadth before the eye stays free.
  float size = objectTop(p) > y + .08 ? 0. : vPlace.z * bare;
  if (uClimate.x < 38.) size *= 1. - smoothstep(uClimate.x-2.,uClimate.x,y);
  vec3 eye = uCamPos.xyz - vec3(p.x, y, p.y);
  oRoot = vec4(p.x, y, p.y, size * smoothstep(.2, .4, length(eye - vec3(0, clamp(eye.y, 0., size), 0))));

  // Slow gust fronts travel downwind over the meadow; each tuft flutters in its own rhythm.
  vec2 r = hash22(vKind.yy * 731.), wind = uWind.xy, across = vec2(-wind.y, wind.x);
  vec3 face = groundNormal(surfAt(p));
  float shelter = uClimate.y > .5 ? smoothstep(.15,2.8,heightAt(p-4.*wind)-y) : 0.;
  vec2 g = vec2(dot(p, wind) - uWind.w * 4.2, dot(p, across) * .45);
  float gust = smoothstep(.38, .68, textureLod(uNoiseTex, g / 95., 0.).r);
  float beat = sin(uWind.w * (3.1 + 1.7 * r.y) + r.x * TAU) + .5 * sin(uWind.w * 7.3 + r.y * TAU);
  if (uClimate.y > .5) wind -= face.xz * dot(face.xz,wind);
  vec2 sway = (1.-.85*shelter) * uWind.z * (wind * (.10 + .42 * gust) + (wind * .6 + across * (r.x - .5)) * beat * (.035 + .06 * gust));

  oShape = vKind;
  oSway = vec4(sway, vPlace.w, 0.);
  oTone = vec4(ground.rgb, 1.);
}`;

const TUFT = /* glsl */ `
#include <world>
#include <noise>
uniform sampler2D uRoot, uShape, uSway, uTone;
struct Tuft { vec3 root; float size, kind, seed; vec2 lean, bend; float blades; vec3 ground; };
Tuft tuft(float index) {
  int i = int(index);
  ivec2 c = ivec2(i % ROW, i / ROW);
  vec4 a = texelFetch(uRoot, c, 0), b = texelFetch(uShape, c, 0), s = texelFetch(uSway, c, 0);
  return Tuft(a.xyz, a.w, b.x, b.y, b.zw, s.xy, s.z, texelFetch(uTone, c, 0).rgb);
}
`;

const STEM = /* glsl */ `
#ifdef SHADOW
#define VIEW_DIR(p) uSun.xyz
#define PIXEL(p) (uSun.w * 1.3)
vec4 project(vec3 p) { return vec4((uShadowMat * vec4(p, 1.)).xyz * 2. - 1., 1.); }
#else
#define VIEW_DIR(p) normalize(uCamPos.xyz - p)
#define PIXEL(p) (distance(uCamPos.xyz, p) * 2. * uCamFwd.w / SCREEN)
vec4 project(vec3 p) { return uViewProj * vec4(p, 1.); }
#endif
out vec3 vWorld;
const vec4 NOWHERE = vec4(2., 2., 2., 1.);
const float NO_INK = .045; // too faint to show; green with none at all would get the ridge line the pen draws along bare hills

struct Stem { vec3 base, dir; float len, tilt, curl; vec2 bend; };
// A stem is a circular arc, so its length holds however far it droops.
vec3 along(Stem s, float t, out vec3 tangent) {
  float a = s.tilt + s.curl * t;
  vec3 up = vec3(0, 1, 0);
#ifndef SHADOW
  // Seen from above, tufts tip toward the top of the picture so they still read as strokes.
  vec3 f = vec3(uCamFwd.x, 0., uCamFwd.z);
  up = normalize(up + f / max(length(f), .05) * smoothstep(.35, 1., -uCamFwd.y) * .75);
#endif
  tangent = normalize(s.dir * sin(a) + up * cos(a) + vec3(s.bend.x, 0., s.bend.y) * 2. * t);
  vec2 arc = vec2(cos(s.tilt) - cos(a), sin(a) - sin(s.tilt)) / s.curl;
  return s.base + s.len * (s.dir * arc.x + up * arc.y + vec3(s.bend.x, -.35 * length(s.bend), s.bend.y) * t * t);
}
// Length left to a stem: right in front of the eye grass is cut down to short turf, so no blade towers over the
// picture. Beach grass that the eye has come to look at keeps its height.
float trimmed(vec3 root, float len, bool tall) {
#ifdef SHADOW
  return len;
#else
  vec3 q = uCamPos.xyz - root;
  float d = max(length(q - vec3(0, clamp(q.y, 0., len), 0)), .05), most = d * 2. * uCamFwd.w * .36 * (tall ? 1. + 5. * smoothstep(.5, .85, d / uFocus.w) : 1.);
  return most * (1. - exp(-len / most));
#endif
}
`;

const BLADE_VS = /* glsl */ `
${TUFT}
${STEM}
layout(location = 0) in vec4 aBlade; // along, side, relative width, index
layout(location = 8) in vec4 aItem;  // tuft
out vec3 vStroke; // position along the stroke, across it (+ away from the sun), half width in pixels
flat out vec3 vRootTone;
flat out vec3 vTipTone;
flat out vec3 vGround;
flat out vec4 vMark; // object id, ink, seed, dry part of the length
void main() {
  Tuft t = tuft(aItem.x);
  bool tall = t.kind == 1., hang = t.kind == 2., moss = t.kind == 3.;
  float size = t.size > 0. ? sat(t.blades - aBlade.w) * trimmed(t.root, t.size, tall) : 0.;
  if (size <= 0.) { gl_Position = NOWHERE; return; }
  vec3 h = hash32(vec2(aBlade.w * 3.7 + 1., t.seed * 811.));
  // Any first few blades of a tuft are spread evenly from its heart to its rim.
  float rim = sqrt(fract(aBlade.w * .618 + .35 + t.seed)), az = aBlade.w * 2.39996 + t.seed * TAU + h.x * .7;
  vec3 dir = vec3(cos(az), 0., sin(az));
  dir.xz += t.lean * (hang ? 1.3 : 1.);
  dir = normalize(dir);

  Stem s;
  s.dir = dir;
  s.len = size * mix(1.08, .7, rim) * (.66 + (tall ? .62 : .5) * h.y);
  vec2 off = vec2(cos(az), sin(az)) * rim * t.size * (tall ? .16 : .18);
  // Meadow tufts lean down the slope, which tells how high the ground lies under each blade.
  s.base = t.root + vec3(off.x, moss ? -.1 * size : t.kind == 0. ? -.008 - dot(off, t.lean) / LEAN * .5 : -.02, off.y);
  s.tilt = mix(.06, tall ? .62 : .75, rim) + h.z * .12 + (hang ? .35 : 0.);
  s.curl = mix(.2, tall ? 1. : 1.05, h.z * rim) + (tall && h.x > .8 ? 1.1 : 0.) + (hang ? 1.1 : 0.);
  s.bend = t.bend * (tall ? 1. : .7);
  if (moss) {
    s.len = size * (.35 + .3 * h.y);
    s.base.xz = t.root.xz + vec2(cos(az), sin(az)) * rim * size * .5;
    s.tilt = mix(.05, .9, rim);
    s.bend = vec2(0.);
  }
  // A blade that was bitten off ends in a short slant.
  float whole = !moss && h.y < .16 ? .62 + 1.6 * h.y : 1.;
  vec3 tangent, p = along(s, aBlade.x * whole, tangent);

  float px = PIXEL(p), fine = smoothstep(25., 110., t.size / PIXEL(t.root)), close = smoothstep(90., 260., t.size / PIXEL(t.root));
  // Far tufts are a few broad strokes, near ones many thin ones. Some inner blades of tall grass are bare pen strokes.
  bool pen = tall && h.x > .74 && rim < .6;
  float slim = tall ? mix(.036, .014, fine) : mix(.040, .017, fine) * (h.z > .75 ? 1.6 : 1.) * (1. + .7 * close);
  if (moss) slim = .11;
  float half_ = clamp(s.len * (pen ? .007 : slim), px * (pen ? .5 : .75), px * mix(6., 11., close)) * (whole < 1. && aBlade.x < 1. ? max(aBlade.z, .7) : aBlade.z);
  if (aBlade.x == 0.) half_ *= 1. - (tall ? .5 : .85) * smoothstep(.8, 2., half_ / px);
  vec3 side = normalize(cross(tangent, VIEW_DIR(p)));
  p += side * aBlade.y * half_;

  // Three flat tones: blades on the sunny side are light, those behind are blue-green.
  float sunny = dot(dir.xz, normalize(uSun.xz)) * .5 + .5 + (h.x - .5) * .7;
  vec3 light = mix(t.ground, vec3(.83, .85, .52), .6 + .2 * close);
  vec3 mid = mix(t.ground, vec3(.50, .62, .31), .65 + .1 * close);
  vec3 dark = mix(t.ground, vec3(.27, .44, .28), .75);
  if (moss) {
    light = mix(t.ground, vec3(.80, .80, .38), .75);
    mid = mix(t.ground, vec3(.56, .63, .27), .75);
    dark = mix(t.ground, vec3(.34, .48, .25), .75);
  }
  if (tall) {
    // Some tufts have dried a little; in every one a few outer blades are straw or lime.
    float dry = smoothstep(.55, .95, t.seed) * .5;
    light = mix(vec3(.70, .74, .40), vec3(.86, .77, .48), dry);
    mid = mix(vec3(.49, .59, .28), vec3(.68, .64, .35), dry);
    dark = mix(vec3(.33, .45, .24), vec3(.45, .47, .25), dry);
    if (rim > .55 && h.y > .78) light = mid = dark = h.z > .5 ? vec3(.87, .78, .50) : vec3(.76, .81, .42);
  }
  vTipTone = sunny > .72 ? light : sunny > .3 ? mid : dark;
  if (pen) vTipTone = vec3(.28, .33, .19);
  vGround = t.ground;
  vRootTone = mix(vTipTone, tall ? vec3(.36, .46, .25) : t.ground * mix(vec3(.66, .78, .74), vec3(.46, .62, .55), close), .75);
  vStroke = vec3(aBlade.x, dot(side, uSun.xyz) > 0. ? -aBlade.y : aBlade.y, half_ / px);
  float dry = moss ? 0. : whole < 1. ? .05 : h.z > .62 ? .3 * fract(h.z * 9.) : 0.;
  vMark = vec4(fract(t.seed + floor(h.x * 3.) * .31), tall ? .2 : NO_INK, h.x, dry);
  vWorld = p;
  gl_Position = project(p);
}`;

const BLADE_FS = /* glsl */ `
#include <meadow>
#include <shadow>
#include <sky>
#include <gbuffer>
in vec3 vWorld;
in vec3 vStroke;
flat in vec3 vRootTone;
flat in vec3 vTipTone;
flat in vec3 vGround;
flat in vec4 vMark;
// Where a brush that runs dry leaves streaks: long marks that start and end along the blade.
float streaks(vec2 at, vec2 many, float edge, float halfWidth) {
  float w = clamp(many.x * .8 / halfWidth, .02, .3);
  return smoothstep(edge - w, edge + w, vnoise(at * many + vMark.z * vec2(97., 53.)));
}
void main() {
  vec3 up = vec3(0, 1, 0);
  float t = vStroke.x, side = vStroke.y, halfWidth = vStroke.z;
  vec3 c = mix(vRootTone, vTipTone, smoothstep(.02, .6, t));
  c *= 1. + .07 * smoothstep(.6, 1., t);
  // Blades wide enough to show it are folded along the middle: a light side and a shade side.
  float aa = fwidth(side), shade = smoothstep(.05 - aa, .05 + aa, side), wide = smoothstep(1.1, 2.4, halfWidth), close = smoothstep(1.8, 3.6, halfWidth);
  if (close > 0.) {
    c = mix(c, c * vec3(1.16, 1.13, 1.04), close * streaks(vec2(side, t), vec2(2.1, 2.6), .54, halfWidth));
    c = mix(c, c * vec3(.80, .88, .85), close * streaks(vec2(side, t + 4.), vec2(2.6, 2.1), .60, halfWidth));
    c = mix(c, c * vec3(.86, .92, .84), smoothstep(5., 9., halfWidth) * streaks(vec2(side, t + 9.), vec2(6., 6.), .62, halfWidth));
    // Ribs run the whole length, broken where the brush lifted.
    float lane = side * 2.4 + vMark.z, rib = smoothstep(1.3, .5, abs(fract(lane) - .5) * halfWidth / 2.4) * smoothstep(4., 7., halfWidth);
    rib *= smoothstep(.38, .5, vnoise(vec2(floor(lane) * 7.3 + vMark.z * 71., t * 5.)));
    c = mix(c, side < .05 ? c * .7 + vec3(.27, .27, .17) : c * vec3(.74, .84, .82), rib * .75);
    // The shadow of a neighbour lies slantwise across the lower part: crisp above, bled out below.
    float over = t - .12 - .42 * vMark.z + side * (vMark.z - .5) * .12;
    c = mix(c, c * vec3(.70, .80, .80), close * step(.3, fract(vMark.z * 7.)) * smoothstep(-.16, -.02, over) * smoothstep(.012, 0., over));
    // Dry tips: a ragged border, then straw, then brown.
    float dry = t - 1. + vMark.w + (vnoise(vec2(side * 2. + vMark.z * 31., t * 9.)) - .5) * .12;
    c = mix(c, vec3(.84, .74, .47), close * step(.01, vMark.w) * smoothstep(0., .03, dry) * .85);
    c = mix(c, vec3(.62, .46, .29), close * step(.01, vMark.w) * smoothstep(.0, .05, t - 1. + vMark.w * .3) * .7);
  }
  c *= mix(vec3(1.), mix(vec3(1.06, 1.05, 1.02), vec3(.76, .84, .82), shade), wide);
  // Light catches the fold and the sunny rim.
  float rim = smoothstep(1.7, .7, (1. + side) * halfWidth) * .55 + smoothstep(1.2, .3, abs(side - .05) * halfWidth) * .35;
  c = mix(c, c * .55 + vec3(.47, .46, .33), rim * smoothstep(2.4, 4.5, halfWidth) * smoothstep(.1, .4, t));
  float lit = sat(sunShadow(vWorld, up) * (1. - 2.2 * (1. - cloudShade(vWorld.xz))));
  // Shade draws all tones together; strokes keep their distance from the ground, or shaded turf would be a flat sheet.
  c = max(c + (c - vGround) * 1.2 * (1. - lit), 0.);
  writeSurface(meadowShade(c, lit), up, vMark.x, vMark.y);
}`;

// Leaves, petals and grains are one mesh bent into shape here and painted by LEAF_FS.
const LEAF = /* glsl */ `
layout(location = 0) in vec4 aLeaf; // along, side, part, place of the part
layout(location = 8) in vec4 aItem; // tuft, which of its stalks, flower species (0 = seed head), petals the mesh has
out vec3 vLeaf;       // along and across in leaf lengths, side -1..1 (+ away from the sun)
flat out vec3 vTone;
flat out vec3 vDeep;  // shade, throat and veins
flat out vec4 vMark;  // object id, ink, seed, what it is
flat out vec2 vSunny; // the sun in the plane of a flower's heart
const float STEM = 0., PETAL = 1., HEART = 2., BLADE = 3., TRIFOLIATE = 4., GRAIN = 5.;
// shape: half width, place of the widest point, share of the outline kept before the tip, notch; all in leaf lengths.
// lift bends the tip toward the face, twist lays one edge over the neighbour.
vec3 leaf(vec3 base, vec3 axis, vec3 face, float len, vec4 shape, float lift, float fold, float twist) {
  float k = aLeaf.x * shape.z - shape.y;
  k /= k < 0. ? shape.y : 1. - shape.y;
  float x = aLeaf.x - shape.w * step(.99, aLeaf.x) * (1. - abs(aLeaf.y)), y = aLeaf.y * shape.x * sqrt(max(1. - k * k, 0.));
  vec3 off = normalize(cross(face, axis)), n = cross(axis, off);
  vLeaf = vec3(x, y, dot(off, uSun.xyz) > 0. ? -aLeaf.y : aLeaf.y);
  return base + len * (axis * x + off * y + n * (lift * x * x + abs(y) * fold + twist * y));
}
vec3 thread(vec3 p, vec3 tangent, float width) {
  vec3 side = normalize(cross(tangent, VIEW_DIR(p)));
  vLeaf = vec3(aLeaf.x, 0., dot(side, uSun.xyz) > 0. ? -aLeaf.y : aLeaf.y);
  return p + side * aLeaf.y * max(width, PIXEL(p) * .5);
}
// Two directions that span the plane a flower or a clover leaf lies in.
void spanPlane(vec3 n, out vec3 e1, out vec3 e2) { e1 = normalize(cross(n, vec3(.3, .1, 1.))); e2 = cross(n, e1); }
`;

const FLOWER_VS = /* glsl */ `
${TUFT}
${STEM}
${LEAF}
// Species: seed head, daisy, buttercup, cranesbill, poppy, cornflower.
const float PETALS[6] = float[6](0., 13., 5., 5., 5., 9.);
const vec4 OUTLINE[6] = vec4[6](vec4(0), vec4(.17, .62, .95, .05), vec4(.50, .66, .90, .04), vec4(.44, .72, .88, .15), vec4(.62, .62, .86, .05), vec4(.25, .84, .92, .24));
const float EYE[6] = float[6](0., .38, .33, .20, .28, .32);
const vec3 TONE[6] = vec3[6](vec3(0), vec3(.985, .975, .93), vec3(.97, .80, .27), vec3(.76, .65, .86), vec3(.95, .57, .47), vec3(.60, .67, .90));
const vec3 THROAT[6] = vec3[6](vec3(0), vec3(.80, .80, .70), vec3(.89, .55, .13), vec3(.50, .32, .66), vec3(.62, .20, .22), vec3(.44, .38, .72));
const vec3 CORE[6] = vec3[6](vec3(0), vec3(.96, .75, .20), vec3(.84, .60, .14), vec3(.95, .88, .60), vec3(.42, .30, .26), vec3(.50, .38, .64));
void main() {
  Tuft t = tuft(aItem.x);
  int species = int(aItem.z);
  bool bloom = species > 0;
  float size = t.size > 0. ? trimmed(t.root, t.size, t.kind == 1.) : 0., part = aLeaf.z;
  if (size <= 0.) { gl_Position = NOWHERE; return; }
  vec3 h = hash32(vec2(aItem.y * 5.1 + 2., t.seed * 577.));
  float az = (aItem.y + h.x * .6) / 3. * TAU + t.seed * 9.;
  Stem s;
  s.dir = normalize(vec3(cos(az), 0., sin(az)) + vec3(t.lean.x, 0., t.lean.y));
  s.base = t.root + s.dir * size * (bloom ? .25 * h.z : .1);
  s.len = size * (bloom ? .8 + .5 * h.y : 1.15 + .3 * h.y);
  s.tilt = .08 + .22 * h.z;
  s.curl = bloom ? .3 : .35 + .35 * h.y;
  s.bend = t.bend * 1.15;
  vec3 tangent, p;
  vMark = vec4(fract(t.seed + .17), bloom ? NO_INK : .3, fract(t.seed * 7. + h.x + aLeaf.w * .37), STEM);
  // A stalk in seed that would be cut to half its height is left out: it thins and loses its grains one after the other.
  float stay = bloom ? 1. : smoothstep(.42, .6, size / t.size);
  if (stay <= 0.) { gl_Position = NOWHERE; return; }
  vSunny = vec2(0.);
  if (part < .5) {
    vec3 q = along(s, aLeaf.x, tangent);
    p = mix(q, thread(q, tangent, s.len * (bloom ? .006 : .0035)), stay);
    vTone = bloom ? vec3(.38, .53, .28) : vec3(.60, .52, .30);
    vDeep = bloom ? vec3(.30, .46, .28) : vec3(.42, .48, .26);
  } else if (part == 3.) {
    vec3 q = along(s, .3 + .2 * aLeaf.w, tangent), sd = normalize(cross(tangent, VIEW_DIR(q)));
    p = leaf(q, normalize(tangent + sd * (aLeaf.w > .5 ? 1.1 : -1.1)), VIEW_DIR(q), s.len * .22, vec4(.15, .45, 1., 0.), 0., .3, 0.);
    vTone = vec3(.42, .58, .30);
    vDeep = vec3(.28, .45, .27);
    vMark.w = BLADE;
  } else if (part < 4.5) {
    vec3 top = along(s, 1., tangent), view = VIEW_DIR(top), e1, e2;
    // Some of the younger stalks still carry a bud. Open flowers turn halfway to the viewer.
    bool bud = aItem.y > 0. && h.x < .3;
    float open_ = bud ? .08 : .8 + .2 * h.z;
    vec3 n = bud ? tangent : normalize(view + vec3(0, .9, 0) + s.dir * .5);
    spanPlane(n, e1, e2);
    float radius = max(min(t.size, size * 1.5) * (.085 + .035 * h.x) * (bud ? .75 : 1.), PIXEL(top) * 1.6), eye = EYE[species];
    if (part == 2.) {
      if (bud) { gl_Position = NOWHERE; return; }
      p = top + (e1 * aLeaf.x + e2 * aLeaf.y) * radius * eye + n * radius * (.08 + eye * .5 * (1. - dot(aLeaf.xy, aLeaf.xy)));
      vLeaf = vec3(aLeaf.xy, 0.);
      vSunny = vec2(dot(e1, uSun.xyz), dot(e2, uSun.xyz));
      vTone = CORE[species];
      vDeep = vTone * vec3(.74, .62, .56);
      vMark.w = HEART;
    } else {
      bool sepal = part == 4.;
      float many = sepal ? 5. : min(PETALS[species], aItem.w);
      if (aLeaf.w >= many) { gl_Position = NOWHERE; return; }
      float own = fract(aLeaf.w * .618 + h.z), a = (aLeaf.w + .25 * (own - .5) + (sepal ? .5 : 0.)) / many * TAU + h.y * TAU, rise = mix(1.45, .2, open_) + (own - .5) * .25 - (sepal ? .3 * open_ : 0.);
      vec3 out_ = e1 * cos(a) + e2 * sin(a), axis = out_ * cos(rise) + n * sin(rise), face = n * cos(rise) - out_ * sin(rise);
      if (sepal) {
        p = leaf(top - n * radius * .06, axis, face, radius * .62, vec4(.24, .4, 1., 0.), 0., .3, 0.);
        vTone = vec3(.47, .60, .32);
        vDeep = vec3(.30, .45, .26);
        vMark.w = BLADE;
      } else {
        vec4 outline = OUTLINE[species];
        outline.x = min(outline.x * PETALS[species] / many, .62);
        p = leaf(top + out_ * radius * eye * .4 * open_, axis, face, radius * (.86 + .28 * own), outline, -.16 * open_, .3, .16);
        // Petals on the far side from the sun lie in a pale wash of shade.
        vTone = TONE[species] * (dot(out_, uSun.xyz) < -.2 ? vec3(.88, .87, .93) : vec3(1.));
        vDeep = THROAT[species];
        vMark.w = PETAL;
      }
    }
  } else {
    // Feathery head: barbs overlap along the end of the stalk and lean with the wind. Close by each barb is a
    // spikelet of four grains. A hand's breadth at most, however tall the stalk; the eye's distance does not shorten it.
    float ear = min(t.size * .3, max(.12, PIXEL(s.base) * 9.));
    vec3 q = along(s, 1. - (1. - aLeaf.w) * min(ear / s.len, .5), tangent), view = VIEW_DIR(q), sd = normalize(cross(tangent, view));
    float odd = fract(aLeaf.w * 6.18 + t.seed), flip = fract(aLeaf.w * 5.) < .45 ? -1. : 1.;
    vec3 ax = normalize(tangent + sd * flip * mix(.40, .08, aLeaf.w) * (.6 + .6 * odd));
    float len = ear * mix(.62, .38, aLeaf.w) * (.8 + .4 * odd) * smoothstep(0., .4, stay * 1.4 - odd);
    if (len <= 0.) { gl_Position = NOWHERE; return; }
    vec4 outline = vec4(max(.125, PIXEL(q) * .6 / len), .3, 1., 0.);
    if (part > 5.5) {
      float k = part - 6.;
      q += ax * len * k * .2;
      ax = normalize(ax + sd * (mod(k, 2.) < .5 ? .26 : -.26));
      len *= .46 - .04 * k;
      odd = fract(odd + k * .381);
      outline.x = .16;
    }
    p = leaf(q, ax, view, len, outline, 0., 0., 0.);
    vTone = odd > .62 ? vec3(.90, .83, .60) : odd > .25 ? vec3(.80, .69, .43) : vec3(.60, .47, .27);
    vDeep = vTone * vec3(.70, .64, .58);
    vMark.w = GRAIN;
  }
  vWorld = p;
  gl_Position = project(p);
}`;

// Small herbs between the tufts: clover, rosettes of plain leaves, speedwell.
const HERB_VS = /* glsl */ `
${TUFT}
${STEM}
${LEAF}
void main() {
  Tuft t = tuft(aItem.x);
  float size = t.size > 0. ? trimmed(t.root, t.size, false) : 0., i = aLeaf.w;
  bool clover = t.kind == 4., rosette = t.kind == 5., stalk = aLeaf.z < .5;
  // Which stalk of the herb this part belongs to: clover has four with three leaflets each, speedwell two with four petals.
  float which = stalk ? i : clover ? floor(i / 3.) : floor(i / 4.) - 1.;
  bool petal = !clover && !rosette && !stalk && i > 3.5;
  if (size <= 0. || (stalk && (rosette || (!clover && i > 1.5))) || (rosette && i > 4.5 + 5. * t.seed) || (clover && which > 1.5 + 2.5 * t.seed)) { gl_Position = NOWHERE; return; }
  vec3 h = hash32(vec2(which * 3.3 + 1., t.seed * 613.)), g = hash32(vec2(i * 2.7 + 5., t.seed * 377.)), up = vec3(0, 1, 0), p, e1, e2;
  float az = which * 2.39996 + t.seed * 40. + h.x;
  vec3 dir = vec3(cos(az), 0., sin(az)), reach = size * (dir * (.2 + .65 * h.y) + up * (clover ? .25 + .75 * fract(h.z + t.seed * 5.) : .7 + .4 * h.z)), top = t.root + reach;
  reach.xz += t.bend * size * .25;
  vec3 leafy = mix(t.ground, mix(vec3(.40, .60, .33), vec3(.66, .76, .40), h.x), .7) * (.95 + .1 * g.x);
  vTone = leafy;
  vDeep = mix(t.ground * vec3(.52, .68, .60), leafy * .7, .5);
  vMark = vec4(fract(t.seed + which * .23), NO_INK, g.y, STEM);
  vSunny = vec2(0.);
  if (stalk) {
    float u = aLeaf.x;
    p = thread(t.root + vec3(reach.x, 0., reach.z) * u * u + up * reach.y * u * (2. - u), reach, size * .02);
  } else if (clover) {
    // Nearly level, so that leaves of neighbours lie over instead of cutting through each other.
    vec3 n = normalize(up + dir * .12 + VIEW_DIR(top) * .2);
    spanPlane(n, e1, e2);
    float a = (mod(i, 3.) + h.z * 3. + .12 * g.x) / 3. * TAU;
    p = leaf(top, e1 * cos(a) + e2 * sin(a), n, size * (.34 + .12 * h.x), vec4(.47, .62, .95, .06), -.05, .08, 0.);
    vMark.w = TRIFOLIATE;
  } else if (petal) {
    vec3 n = normalize(up * .8 + VIEW_DIR(top) + dir * .3);
    spanPlane(n, e1, e2);
    float a = (mod(i, 4.) + h.z) / 4. * TAU;
    p = leaf(top, e1 * cos(a) + e2 * sin(a), n, max(size * .30, PIXEL(top) * 1.2), vec4(.46, .62, .92, 0.), -.05, .1, .12);
    vTone = t.seed > .35 ? vec3(.52, .62, .90) : vec3(.96, .95, .92);
    vDeep = t.seed > .35 ? vec3(.90, .92, .97) : vec3(.86, .82, .52);
    vMark.w = PETAL;
  } else {
    float a = i * 2.39996 + t.seed * 40. + g.z * .5, rise = rosette ? mix(.18, 1.05, i / 9.) : .45;
    vec3 out_ = vec3(cos(a), 0., sin(a));
    vec4 outline = vec4(t.seed > .55 ? .24 : .13, .56, 1., 0.);
    p = leaf(t.root, out_ * cos(rise) + up * sin(rise), up * cos(rise) - out_ * sin(rise), size * (rosette ? 1. - .04 * i : .6) * (.75 + .4 * g.y), outline, -.28, .3, 0.);
    vMark.w = BLADE;
  }
  vWorld = p;
  gl_Position = project(p);
}`;

const LEAF_FS = /* glsl */ `
#include <meadow>
#include <paint>
#include <shadow>
#include <sky>
#include <gbuffer>
in vec3 vWorld;
in vec3 vLeaf;
flat in vec3 vTone;
flat in vec3 vDeep;
flat in vec4 vMark;
flat in vec2 vSunny;
void main() {
  vec3 up = vec3(0, 1, 0), c = vTone;
  vec2 q = vLeaf.xy;
  float side = vLeaf.z, kind = vMark.w, seed = vMark.z;
  bool petal = kind == 1.;
  // Veins fan out over a petal, run along a grain and leave the rib of a leaf slantwise; a line runs wherever \`vein\` passes a whole number.
  float vein = petal ? q.y / (q.x * .8 + .12) * 3.6 : kind == 5. ? side * 1.6 + seed : (q.x - abs(q.y) * .9) * 7. + seed;
  float wVein = max(fwidth(vein), 1e-4), wSide = max(fwidth(side), 1e-4), wAcross = max(fwidth(q.y), 1e-5), px = max(length(fwidth(q)), 1e-5);
  float line = smoothstep(1.1, .4, abs(fract(vein + .5) - .5) / wVein) * smoothstep(.36, .2, wVein), seen = smoothstep(.12, .04, px);
  float rim = smoothstep(1.5, .5, (1. - abs(side)) / wSide) * smoothstep(.3, .12, wSide);
  float away = smoothstep(-wSide, wSide, side - .05);
  if (kind == 0.) {
    c = mix(vDeep, vTone, smoothstep(.02, .6, q.x)) * mix(1.06, .84, away);
  } else if (petal) {
    // The throat runs out along the veins; a neighbour shades one edge.
    float ragged = (vnoise(vec2(vein * 1.3 + seed * 40., q.x * 2.)) - .5) * .3;
    c = mix(c, mix(c, vDeep, .85), smoothstep(.40, .30, q.x + ragged));
    c = mix(c, c * vec3(.90, .87, .93), seen * smoothstep(.45, .55, side + ragged));
    c = mix(c, c * 1.05 + .02, seen * smoothstep(.62, .66, vnoise(q * vec2(4., 9.) + seed * 60.)));
    c = mix(c, mix(c, vDeep, .5), line * smoothstep(1., .55, q.x));
    c = mix(c, min(c * 1.08 + .05, 1.), rim * .7);
  } else if (kind == 2.) {
    // Little cells in rings, each with a lit and a shaded side.
    float r = length(q), ring = floor(r * 3. + .5), many = max(ring * 6., 1.), turn = ring * .37 + seed, a = atan(q.y, q.x + 1e-4) / TAU * many + turn;
    float centre = (floor(a) + .5 - turn) / many * TAU;
    vec2 off = q * 3. - ring * vec2(cos(centre), sin(centre));
    float cell = smoothstep(.50, .50 - max(px * 4., .08), length(off)), shown = smoothstep(.24, .15, px), pick = hash12(vec2(floor(a), ring) + seed * 9.);
    c = mix(vTone, vDeep, smoothstep(.6, .95, r) * .7) * (1. - .2 * smoothstep(.1, .3, -dot(q, vSunny)));
    vec3 bead = mix(c * 1.08 + .05, vDeep, .5 * step(.62, pick)) * mix(vec3(1.), vec3(.80, .76, .80), smoothstep(.05, .05 + px * 4., -dot(off, vSunny)));
    c = mix(c, mix(vDeep * .78, bead, cell), shown);
  } else {
    bool grain = kind == 5.;
    float rib = smoothstep(1.2, .4, abs(q.y) / wAcross) * smoothstep(.10, .03, px);
    c *= mix(vec3(1.), mix(vec3(1.07, 1.05, 1.), vec3(.80, .87, .85), away * (kind == 4. ? .45 : 1.)), smoothstep(.6, .25, wSide));
    if (!grain) {
      c = mix(c, vDeep, .5 * smoothstep(.30, 0., q.x));
      // Between two veins the leaf swells: one half of each field is lit.
      c = mix(c, c * vec3(1.10, 1.08, 1.02), smoothstep(.32, .14, wVein) * smoothstep(.5, .5 + 2. * wVein, fract(vein)));
      c = mix(c, vDeep, line * .45);
      c = mix(c, c * vec3(.88, .93, .84), seen * smoothstep(.60, .66, vnoise(q * 5. + seed * 60.)));
      if (kind == 4.) {
        float mark = q.x + abs(q.y) * .7 - .62;
        c = mix(c, c * .55 + vec3(.40, .42, .32), seen * .75 * smoothstep(-.14, -.02, mark) * smoothstep(px, 0., mark));
      }
    } else c = mix(c, vDeep, max(line * .6, .6 * smoothstep(.12, 0., q.x) + .5 * smoothstep(.75, .95, q.x)));
    c = mix(c, c * .6 + vec3(.40, .40, .27), rib * (kind == 4. ? .25 : .6));
    c = mix(c, c * .6 + vec3(.42, .41, .29), rim * (kind == 4. ? .3 : .6) * (1. - away));
  }
  float lit = sat(sunShadow(vWorld, up) * (1. - 2.2 * (1. - cloudShade(vWorld.xz))));
  // Shade washes leaves into the green of the meadow. Petals keep their own hue and ears most of it, or they would look see-through.
  float own = petal || kind == 2. ? 1. : kind == 5. ? .6 : 0.;
  writeSurface(mix(meadowShade(c, lit), sunTint(c, lit), own), up, vMark.x, vMark.y);
}`;

const SHADOW_FS = `void main() {}`;

// Painted ground stain below a tuft: a green underwash in the meadow, a broken olive wash that runs out onto sand.
const STAIN_VS = /* glsl */ `
${TUFT}
layout(location = 0) in vec2 aPos;
layout(location = 8) in vec4 aItem; // tuft
out vec2 vDisc;
out vec2 vGround;
flat out vec4 vStain;
void main() {
  Tuft t = tuft(aItem.x);
  if (t.size <= 0.) { gl_Position = vec4(2., 2., 2., 1.); return; }
  vec2 away = -normalize(uSun.xz), ahead = normalize(uCamFwd.xz + 1e-4), across = vec2(-ahead.y, ahead.x);
  // A dab as wide as the tuft on the picture, drawn out toward the shadow side.
  bool tall = t.kind == 1.;
  vec2 xz = t.root.xz + t.size * (across * aPos.x + ahead * aPos.y * .62) * (tall ? 1.05 : t.kind > 3. ? .65 : .75) + t.size * (tall ? t.lean * .4 : away * .22);
  vDisc = aPos;
  vGround = xz;
  vStain = vec4(t.kind > 3. ? vec3(.80, .89, .83) : tall ? vec3(.90, .92, .74) : vec3(.86, .93, .84), t.seed);
  // Lifted toward the eye, so the wash lies on uneven ground without moving on the picture.
  vec3 p = vec3(xz.x, heightAt(xz), xz.y), eye = uCamPos.xyz - p;
  gl_Position = uViewProj * vec4(p + eye * min(.5, (.03 + .08 * t.size) / length(eye) / max(normalize(eye).y, .15)), 1.);
}`;

const STAIN_FS = /* glsl */ `
#include <noise>
#include <gbuffer>
in vec2 vDisc;
in vec2 vGround;
flat in vec4 vStain;
void main() {
  float n = texture(uNoiseTex, vDisc * .13 + vStain.w * 7.).r - .5, d = dabsAt(vGround + vStain.w * 9., 5.).r - .5;
  float a = 1. - smoothstep(.52, .60, length(vDisc) + n * .9 + d * .6);
  oColor = vec4(mix(vec3(1), vStain.rgb, a), 1.);
  oInfo = vec4(1);
}`;

/** Collects ribbons and leaves as vec4 vertices. */
class Shapes {
  constructor() {
    this.verts = [];
    this.index = [];
  }

  /** A strip of `widths.length - 1` segments ending in a point. `vertex(along, side, width)` returns one vertex. */
  ribbon(widths, vertex) {
    const first = this.verts.length / 4, last = widths.length - 1;
    widths.forEach((w, i) => {
      if (i < last) this.verts.push(...vertex(i / last, -1, w));
      this.verts.push(...vertex(i / last, i < last ? 1 : 0, w));
    });
    for (let i = 0; i < last; i++) {
      const a = first + i * 2;
      this.index.push(a, a + 1, a + 2);
      if (i < last - 1) this.index.push(a + 1, a + 3, a + 2);
    }
    return this;
  }

  /**
   * An outline to be bent in the vertex shader. Fineness 0 is a kite of four triangles, 1 follows a round outline,
   * 2 adds a middle line that can hold a notch and a fold.
   */
  leaf(part, place, fineness = 0) {
    const o = this.verts.length / 4, rows = [[0.42, 0.84], [0.16, 0.42, 0.7, 0.92], [0.16, 0.4, 0.64, 0.85, 1]][fineness];
    const sides = fineness > 1 ? [-1, 0, 1] : [-1, 1], n = sides.length;
    this.verts.push(0, 0, part, place);
    for (const u of rows) for (const v of sides) this.verts.push(u, v, part, place);
    for (let k = 0; k < n - 1; k++) this.index.push(o, o + 1 + k, o + 2 + k);
    for (let a = o + 1; a < o + 1 + (rows.length - 1) * n; a += n) for (let k = a; k < a + n - 1; k++) this.index.push(k, k + n, k + 1, k + 1, k + n, k + n + 1);
    if (fineness < 2) {
      const tip = this.verts.length / 4;
      this.verts.push(1, 0, part, place);
      this.index.push(tip - 2, tip, tip - 1);
    }
    return this;
  }

  leaves(part, count, fineness) {
    for (let i = 0; i < count; i++) this.leaf(part, i, fineness);
    return this;
  }

  /** Disc around the origin, for the heart of a flower. */
  heart(part, sides) {
    const o = this.verts.length / 4;
    this.verts.push(0, 0, part, 0);
    for (let i = 0; i < sides; i++) {
      this.verts.push(Math.cos((i / sides) * TAU), Math.sin((i / sides) * TAU), part, 0);
      this.index.push(o, o + 1 + i, o + 1 + ((i + 1) % sides));
    }
    return this;
  }

  stem(segments, place = 0) {
    return this.ribbon(Array(segments + 1).fill(1), (t, side) => [t, side, 0, place]);
  }

  mesh(gl) {
    return new Mesh(gl, { attrs: [{ loc: 0, size: 4, data: new Float32Array(this.verts) }], index: new Uint16Array(this.index) });
  }
}

function blades(gl, count, segments) {
  const shapes = new Shapes(), widths = Array.from({ length: segments + 1 }, (_, i) => Math.min(1, 0.65 + (1.2 * i) / segments) * (1 - (i / segments) ** 2.6));
  for (let b = 0; b < count; b++) shapes.ribbon(widths, (t, side, w) => [t, side, w, b]);
  return shapes.mesh(gl);
}

/** Stalks with open flowers and buds. Meshes with fewer petals than a species has draw wider ones. */
function flower(gl, segments, petals, fineness) {
  const shapes = new Shapes().stem(segments).leaves(1, petals, fineness);
  if (fineness > 0) shapes.heart(2, 14).leaves(3, 2, fineness).leaves(4, 5);
  else if (segments > 1) shapes.heart(2, 6).leaves(3, 2);
  return new Batch(shapes.mesh(gl), petals);
}

/** Seed heads of `barbs` barbs, each one brush mark or a spikelet of `grains`. */
function head(gl, segments, barbs, grains) {
  const shapes = new Shapes().stem(segments);
  for (let b = 0; b < barbs; b++)
    if (grains) for (let k = 0; k < grains; k++) shapes.leaf(6 + k, b / (barbs - 1));
    else shapes.leaf(5, b / (barbs - 1));
  return new Batch(shapes.mesh(gl));
}

function herb(gl, segments, fineness) {
  const shapes = new Shapes();
  for (let k = 0; k < 4; k++) shapes.stem(segments, k);
  return new Batch(shapes.leaves(3, 12, fineness).mesh(gl));
}

function disc(gl, sides) {
  const pos = [0, 0], index = [];
  for (let i = 0; i < sides; i++) {
    const a = (i / sides) * TAU;
    pos.push(Math.cos(a), Math.sin(a));
    index.push(0, i + 1, ((i + 1) % sides) + 1);
  }
  return new Mesh(gl, { attrs: [{ loc: 0, size: 2, data: new Float32Array(pos) }], index: new Uint16Array(index) });
}

/** The instances one mesh is drawn for, listed again whenever the view changes. */
class Batch {
  /** `petals`: how many the mesh has, passed on to the shader. */
  constructor(mesh, petals = 0) {
    this.mesh = mesh;
    this.petals = petals;
    this.items = [];
    this.first = 0;
    this.count = 0;
  }

  push(tuft, stalk = 0, species = 0) {
    this.items.push(tuft, stalk, species, this.petals);
  }

  store(stream) {
    this.count = this.items.length / 4;
    this.first = stream.reserve(this.count);
    stream.data.set(this.items, this.first * 4);
    this.items.length = 0;
  }
}

/** Decides where tufts grow. Everything is a function of the lattice cell and the ground there. */
class Planter {
  constructor(ctx) {
    this.ctx = ctx;
    this.out = new Float32Array(FIELDS);
  }

  /** User paint 0..1: channel 0 sand, 3 ground cleared of plants. */
  painted(x, z, channel) {
    const { paint, paintRes: n, size } = this.ctx.terrain;
    const u = clamp((x / size + 0.5) * n - 0.5, 0, n - 1.001), v = clamp((z / size + 0.5) * n - 0.5, 0, n - 1.001);
    const i = u | 0, j = v | 0, fx = u - i, fz = v - j, o = (j * n + i) * 4 + channel, down = n * 4;
    return ((paint[o] * (1 - fx) + paint[o + 4] * fx) * (1 - fz) + (paint[o + down] * (1 - fx) + paint[o + down + 4] * fx) * fz) / 255;
  }

  /** How well grass holds against user paint: 0 none, 1 undisturbed, between on the rim of painted sand. */
  allowed(x, z, luck) {
    if (this.painted(x, z, 3) > 0.5) return 0;
    if (this.painted(x, z, 0) < 0.45) return 1;
    const e = 0.6, deep = Math.min(this.painted(x - e, z, 0), this.painted(x + e, z, 0), this.painted(x, z - e, 0), this.painted(x, z + e, 0));
    return deep < 0.5 && luck < 0.3 ? 0.6 : 0;
  }

  put(x, y, z, size, kind, seed, leanX, leanZ, stalks = 0, colour = 0) {
    this.out.set([x, y, z, size, kind, seed, leanX, leanZ, stalks, colour]);
    return true;
  }

  /** Tuft of the meadow lattice in cell (i, j) of a layer; false where none grows. */
  meadow(level, i, j) {
    const { terrain, params } = this.ctx, k = 2 ** level, a = i * k, b = j * k, cell = SPACING * k;
    const rx = hash2(a, b, 1), rz = hash2(a, b, 2), x = (i + (rx - 0.5) * 0.9) * cell, z = (j + (rz - 0.5) * 0.9) * cell;
    if (Math.max(Math.abs(x), Math.abs(z)) > terrain.size * 0.49) return false;
    const y = terrain.heightAt(x, z);
    if (y - params.tide < 0.7) return false;
    const luck = hash2(a, b, 3), r = hash2(a, b, 4), seed = hash2(a, b, 5), hold = this.allowed(x, z, luck);
    if (!hold) return false;
    if (hold < 1) return level >= TURF && this.put(x, y, z, hold * (0.3 + 0.3 * r), TALL, seed, 0, 0);
    const cover = terrain.grassAt(x, z);
    // Thin turf on worn ground: a few short tufts, seen from close by only.
    if (cover < 0.45) return cover > 0.22 && level < TURF && luck < 0.4 && this.put(x, y, z, 0.06 + 0.07 * r, MEADOW, seed, 0, 0);

    // Tufts hang over the brink of a drop, not down an even slope.
    const e = 1.5, west = terrain.heightAt(x - e, z), east = terrain.heightAt(x + e, z), north = terrain.heightAt(x, z - e), south = terrain.heightAt(x, z + e);
    const drop = (h) => Math.max(y - h - 1, 0), fx = drop(east) - drop(west), fz = drop(south) - drop(north), fall = Math.hypot(fx, fz);
    if (fall > 0.45 && y - terrain.heightAt(x - (fx / fall) * e, z - (fz / fall) * e) > -0.7) return level > 0 && this.put(x, y, z, level < TURF ? 0.2 + 0.2 * r : 0.45 + 0.3 * r, HANGING, seed, fx / fall, fz / fall);

    // Tufts are tallest in the heart of a clump and dwindle toward the clearings, where only the finest layers grow.
    const wide = 2 ** Math.max(0, level - TURF - 1), clump = noise2(x / (4.5 * wide), z / (4.5 * wide), 31) + 0.45 * noise2(x / (1.7 * wide), z / (1.7 * wide), 32);
    const heart = smoothstep(0, 0.7, clump);
    let size;
    if (level < TURF) {
      if (luck > (level ? 0.7 : 0.6) + 0.3 * smoothstep(-0.4, 0.1, clump)) return false;
      size = 0.07 + 0.03 * level + 0.08 * r + 0.16 * heart;
    } else {
      // Clearings keep every other tuft, and a low one.
      const open = clump < 0.3 * luck - 0.12;
      if (open && r > 0.5) return false;
      size = open ? 0.18 + 0.32 * r : 0.22 + 0.3 * heart * (0.6 + 0.8 * r);
    }
    const drift = noise2(x / 7, z / 7, 41) + 0.3 * (r - 0.5);
    let stalks = 0, colour = 0;
    if (level > 1 && drift > 0.05 && hash2(a, b, 6) < 0.03 + 0.09 * level) {
      stalks = 1 + Math.floor(2.99 * hash2(a, b, 7));
      const hue = noise2(x / 8, z / 8, 43) + 0.9 * (hash2(a, b, 8) - 0.5);
      colour = hue < 0.02 ? 1 : hue < 0.3 ? 2 : hue < 0.62 ? (noise2(x / 11, z / 11, 44) > 0.42 ? 5 : 3) : 4;
      size = clamp(size, 0.2, 0.36);
    }
    // Grasses in seed stand in drifts of their own and show close to the eye only.
    if (level < TURF && !stalks && noise2(x / 5, z / 5, 45) > 0.15 && hash2(a, b, 9) < 0.05) {
      stalks = 1 + Math.floor(1.99 * hash2(a, b, 7));
      size = 0.2 + 0.1 * r;
    }
    return this.put(x, y, z, size, MEADOW, seed, ((west - east) / e) * LEAN, ((north - south) / e) * LEAN, stalks, colour);
  }

  /** Herb of generation `level` in cell (i, j). Moss, clover and speedwell each keep to their own patches, with quiet ground between. */
  herb(level, i, j) {
    const { terrain, params } = this.ctx, k = 0.5 ** level, cell = HERB_CELL * k, n = 100 + level * 10;
    const x = (i + hash2(i, j, n + 1)) * cell, z = (j + hash2(i, j, n + 2)) * cell;
    if (Math.max(Math.abs(x), Math.abs(z)) > terrain.size * 0.49) return false;
    const y = terrain.heightAt(x, z);
    if (y - params.tide < 0.7 || terrain.grassAt(x, z) < 0.22 || this.allowed(x, z, 1) < 1 || terrain.slopeAt(x, z) > 0.9) return false;
    const luck = hash2(i, j, n + 3), r = hash2(i, j, n + 4), wide = 0.4 + 0.6 * k;
    const damp = noise2(x / (1.5 * wide), z / (1.5 * wide), n + 5), patch = noise2(x / (0.8 * wide), z / (0.8 * wide), n + 6) + 0.4 * noise2(x / 3.1, z / 3.1, 62);
    const kind = damp > 0.28 && luck < 0.3 ? MOSS : patch > 0 && luck < 0.05 + 0.5 * patch ? CLOVER : damp < -0.25 && luck < 0.16 ? SPEEDWELL : luck > 0.88 ? ROSETTE : -1;
    return kind > 0 && this.put(x, y, z, (kind === MOSS ? 0.08 + 0.04 * r : kind === CLOVER ? 0.048 + 0.026 * r : 0.036 + 0.03 * r) * k, kind, hash2(i, j, n + 7), 0, 0);
  }

  /** Beach grass: fan `n` of the group in cell (i, j). Groups stand on the border of green and sand, with long gaps between them. */
  fan(i, j, n) {
    const { terrain, params } = this.ctx, turn = hash2(i, j, 21) * TAU;
    let x = (i + 0.15 + 0.7 * hash2(i, j, 22)) * FAN_CELL, z = (j + 0.15 + 0.7 * hash2(i, j, 23)) * FAN_CELL;
    if (terrain.heightAt(x, z) - params.tide < 0.75) return false;
    if (noise2(x / 8, z / 8, 51) + 0.4 * (hash2(i, j, 24) - 0.5) < -0.05 || (n === 2 && hash2(i, j, 25) < 0.4)) return false;
    const e = 1.3, west = terrain.grassAt(x - e, z), east = terrain.grassAt(x + e, z), north = terrain.grassAt(x, z - e), south = terrain.grassAt(x, z + e);
    const around = (west + east + north + south) / 4;
    if (around < 0.1 || around > 0.85) return false;
    if (n) {
      const a = turn + n * 2.4, d = 0.3 + 0.45 * hash2(i, j, 26 + n);
      x += Math.cos(a) * d;
      z += Math.sin(a) * d;
    }
    const y = terrain.heightAt(x, z), hold = this.allowed(x, z, hash2(i, j, 30 + n));
    if (!hold || y - params.tide < 0.7 || terrain.slopeAt(x, z) > 0.6 || terrain.rockAt(x, z) > 0.5) return false;
    // The whole group bends one way: out over the sand and off to one side.
    const ox = west - east + 0.8 * Math.cos(turn), oz = north - south + 0.8 * Math.sin(turn), l = Math.hypot(ox, oz) + 1e-3, bow = 0.3 + 0.35 * hash2(i, j, 34);
    const size = hold * (0.75 + 0.4 * hash2(i, j, 35)) * [1, 0.72, 0.5][n];
    return this.put(x, y, z, size, TALL, hash2(i, j, 36 + n), (ox / l) * bow, (oz / l) * bow, n ? 0 : Math.floor(3.99 * hash2(i, j, 40)));
  }

  /** Clump on the line where green meets sand, in cell (i, j). A third of them lean out over the sand; short gaps stay open. */
  verge(i, j) {
    const { terrain, params } = this.ctx, x = (i + hash2(i, j, 61)) * VERGE_CELL, z = (j + hash2(i, j, 62)) * VERGE_CELL;
    if (Math.max(Math.abs(x), Math.abs(z)) > terrain.size * 0.49) return false;
    const y = terrain.heightAt(x, z);
    if (y - params.tide < 0.7) return false;
    // Sand ends at the foot of the dunes or where a visitor painted; looking at the cover is dear, so skip the rest.
    if ((y < 1.05 || y > 2.1) && this.painted(x, z, 0) + this.painted(x, z, 1) < 0.02) return false;
    if (noise2(x / 1.9, z / 1.9, 63) < -0.4 || !this.allowed(x, z, 1)) return false;
    const [grass, rock] = terrain.coverAt(x, z);
    if (grass < 0.3 || rock > 0.3) return false;
    const e = 0.7, ox = terrain.grassAt(x - e, z) - terrain.grassAt(x + e, z), oz = terrain.grassAt(x, z - e) - terrain.grassAt(x, z + e), l = Math.hypot(ox, oz);
    if (l < 0.35) return false;
    // Clumps crowd toward the sand, so that they stand over the line itself.
    const r = hash2(i, j, 64), bow = (hash2(i, j, 65) < 0.35 ? 0.75 : 0.2) / l, px = x + (ox / l) * 0.3, pz = z + (oz / l) * 0.3;
    return this.put(px, terrain.heightAt(px, pz), pz, 0.28 + 0.27 * r * r, TALL, hash2(i, j, 66), ox * bow, oz * bow);
  }

  /** What grows in slot `s` of a tile goes to `out`; false where nothing does. */
  slot({ layer, i, j }, s) {
    if (layer.herbs) return this.herb(layer.level, i * HERB_CELLS + (s % HERB_CELLS), j * HERB_CELLS + Math.floor(s / HERB_CELLS));
    if (layer.fans) {
      const cell = Math.floor(s / FANS);
      return this.fan(i * FAN_CELLS + (cell % FAN_CELLS), j * FAN_CELLS + Math.floor(cell / FAN_CELLS), s % FANS);
    }
    if (layer.verge) return this.verge(i * VERGE_CELLS + (s % VERGE_CELLS), j * VERGE_CELLS + Math.floor(s / VERGE_CELLS));
    const block = Math.floor(s / 3), k = (s % 3) + 1;
    return this.meadow(layer.level, i * BLOCKS * 2 + (block % BLOCKS) * 2 + (k & 1), j * BLOCKS * 2 + Math.floor(block / BLOCKS) * 2 + (k >> 1));
  }
}

/** The planted tiles. Those that have been out of sight longest are forgotten when memory runs short; they grow back the same. */
class Tiles {
  constructor(planter) {
    this.planter = planter;
    this.maps = LAYERS.map(() => new Map());
    this.bytes = 0;
    this.pass = 0; // counts the listings of what is in view
  }

  at(layer, i, j) {
    const map = this.maps[layer.id], key = j * 4096 + i;
    let tile = map.get(key);
    if (!tile) {
      map.set(key, (tile = { layer, key, i, j, stale: true, planted: false, moving: false, seen: 0, data: null, now: null, goal: null }));
      this.bytes += TILE_BYTES;
    }
    tile.seen = this.pass;
    return tile;
  }

  /** Fills or refreshes a tile. Tufts that lost their ground keep their shape while they shrink away. */
  plant(tile) {
    const { slots } = tile.layer, first = !tile.planted;
    for (let s = 0; s < slots; s++) {
      const grows = this.planter.slot(tile, s);
      if (grows && !tile.data) {
        tile.data = new Float32Array(slots * FIELDS);
        tile.now = new Float32Array(slots);
        tile.goal = new Uint8Array(slots);
        this.bytes += slots * SLOT_BYTES;
      }
      if (!tile.data) continue;
      if (grows) tile.data.set(this.planter.out, s * FIELDS);
      tile.goal[s] = grows ? 1 : 0;
    }
    if (first && tile.data) tile.now.set(tile.goal);
    tile.stale = false;
    tile.planted = true;
    tile.moving = !first && !!tile.data;
  }

  /** Moves the tufts of an edited tile toward being there or gone. */
  settle(tile, step) {
    const { now, goal } = tile;
    let left = false;
    tile.moving = false;
    for (let s = 0; s < now.length; s++) {
      if (now[s] !== goal[s]) {
        now[s] = goal[s] ? Math.min(1, now[s] + step) : Math.max(0, now[s] - step);
        tile.moving ||= now[s] !== goal[s];
      }
      left ||= now[s] > 0;
    }
    if (!left && !tile.moving) this.strip(tile);
  }

  /** Bare tiles hold no tufts in memory. */
  strip(tile) {
    if (tile.data) this.bytes -= tile.layer.slots * SLOT_BYTES;
    tile.data = tile.now = tile.goal = null;
  }

  /** Marks the tiles that touch a rectangle in metres; without one, all of them. */
  soil(rect) {
    LAYERS.forEach(({ tile: w }, n) => {
      const map = this.maps[n];
      if (!rect) return map.forEach((t) => (t.stale = true));
      const i0 = Math.floor(rect.x0 / w), i1 = Math.floor(rect.x1 / w), j0 = Math.floor(rect.z0 / w), j1 = Math.floor(rect.z1 / w);
      if ((i1 - i0 + 1) * (j1 - j0 + 1) > map.size) {
        for (const t of map.values()) if (t.i >= i0 && t.i <= i1 && t.j >= j0 && t.j <= j1) t.stale = true;
      } else for (let j = j0; j <= j1; j++) for (let i = i0; i <= i1; i++) {
        const t = map.get(j * 4096 + i);
        if (t) t.stale = true;
      }
    });
  }

  clear() {
    for (const map of this.maps) map.clear();
    this.bytes = 0;
  }

  /** Forgets tiles out of view until a quarter of the allowance is free again. */
  trim() {
    if (this.bytes <= KEEP_BYTES) return;
    const hidden = this.maps.flatMap((map) => [...map.values()].filter((t) => t.seen < this.pass)).sort((a, b) => a.seen - b.seen);
    for (const tile of hidden) {
      if (this.bytes <= KEEP_BYTES * 0.75) break;
      this.strip(tile);
      this.maps[tile.layer.id].delete(tile.key);
      this.bytes -= TILE_BYTES;
    }
  }
}

/** Grass, beach grass, meadow flowers and the herbs between them. */
export default function create(ctx) {
  const { gl, terrain, params } = ctx;
  const defines = { MAX_TUFTS, ROW, LEAN, SCREEN: SCREEN.toFixed(1) };
  const place = ctx.program('grass-place', PLACE_VS, PLACE_FS, defines);
  const stain = ctx.program('grass-stain', STAIN_VS, STAIN_FS, defines);
  const blade = ctx.program('grass-blades', BLADE_VS, BLADE_FS, defines);
  const bloom = ctx.program('grass-flowers', FLOWER_VS, LEAF_FS, defines);
  const leafy = ctx.program('grass-herbs', HERB_VS, LEAF_FS, defines);
  const cast = ctx.program('grass-shadow', BLADE_VS, SHADOW_FS, { ...defines, SHADOW: 1 });

  const fans = DETAIL.map(([count, segments]) => new Batch(blades(gl, count, segments)));
  // Each from far to near.
  const flowers = [flower(gl, 1, 5, 0), flower(gl, 3, 9, 0), flower(gl, 4, 13, 2)];
  const heads = [head(gl, 1, 4), head(gl, 3, 11), head(gl, 4, 20, 4)];
  const herbs = [herb(gl, 1, 0), herb(gl, 2, 1), herb(gl, 3, 2)];
  const casters = new Batch(blades(gl, ...SHADOW_DETAIL)), stains = new Batch(disc(gl, 9));
  const batches = [...fans, ...flowers, ...heads, ...herbs, casters, stains], stream = new InstanceStream(gl, [8]);
  const draw = (list) => list.forEach((b) => stream.draw(b.mesh, b.first, b.count));

  const placed = new InstanceStream(gl, [0, 1]), point = new Mesh(gl, { mode: gl.POINTS, attrs: [], count: 1 });
  const store = new Target(gl, { w: ROW, h: MAX_TUFTS / ROW, color: ['rgba32f', 'rgba16f', 'rgba16f', 'rgba16f'], filter: 'nearest' });
  const [uRoot, uShape, uSway, uTone] = store.color;
  const tufts = { uRoot, uShape, uSway, uTone };

  const tiles = new Tiles(new Planter(ctx));
  const listedFor = new Float32Array(16); // view the current list was made for
  let tide = params.tide, seed = terrain.seed, settled = false; // settled: every tile in that view is planted and fully grown
  terrain.onChange(({ x0, z0, x1, z1 }) => {
    const e = 2; // tufts look this far around them
    settled = false;
    tiles.soil({ x0: x0 - e, z0: z0 - e, x1: x1 + e, z1: z1 + e });
  });

  /** Lists one tuft for drawing. `d`: distance in metres through the 35 degree lens. */
  function add(layer, data, o, grown, d) {
    const kind = data[o + 4], tall = kind === TALL, seed = data[o + 5];
    const reach = layer.fans && o % (FANS * FIELDS) ? layer.reach * 0.45 : layer.reach;
    const near = 1 - smoothstep(0.7, 1, (d * (1 + 0.4 * seed)) / reach);
    if (near <= 0 || placed.count === MAX_TUFTS) return;
    const grow = layer.herbs ? 1 : Math.min(Math.sqrt(Math.max(d / (tall ? 14 : 12), 1)), tall ? 2.6 : 4), size = data[o + 3] * grown * near * grow;
    const px = (size * SCREEN) / (2 * LENS * d);
    if (px < 1.5) return;
    const many = kind === MOSS ? 15 : tall ? clamp((layer.verge ? 9 : 5) + 0.14 * px, 5, 26) : clamp(3.6 + 0.085 * px, 4, !layer.herbs && layer.level < TURF ? 9 : 15);
    const tuft = placed.reserve(1);
    placed.data.set([data[o], data[o + 2], size, many, kind, seed, data[o + 6], data[o + 7]], tuft * placed.stride);
    if (kind >= CLOVER) {
      herbs[px > 80 ? 2 : px > 38 ? 1 : 0].push(tuft);
      if (px > 20) stains.push(tuft);
      return;
    }
    let k = 0;
    while (many > DETAIL[k][0] || px > DETAIL[k][2]) k++;
    fans[k].push(tuft);
    if (tall ? layer.fans : kind === MEADOW && layer.level >= TURF && px > 20) stains.push(tuft);
    if (tall && d < 60) casters.push(tuft);
    const detail = px > 160 ? 2 : px > 40 ? 1 : 0, species = data[o + 9];
    for (let s = 0; s < data[o + 8]; s++) (species ? flowers : heads)[detail].push(tuft, s, species);
  }

  /** Walks the tiles in view, plants what is new or edited and lists every tuft inside the frame. */
  function gather(dt) {
    const { eye, fwd, right, up, tanHalf, aspect } = ctx.camera, zoom = tanHalf / LENS;
    const tanX = tanHalf * aspect, secX = Math.hypot(1, tanX), secY = Math.hypot(1, tanHalf), limit = terrain.size / 2;
    const sees = (dx, dy, dz, r) => {
      const f = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
      return f > -r && Math.abs(dx * right[0] + dz * right[2]) - f * tanX < r * secX && Math.abs(dx * up[0] + dy * up[1] + dz * up[2]) - f * tanHalf < r * secY;
    };
    let work = dt ? REPLANT : Infinity;
    tiles.pass++;
    LAYERS.forEach((layer) => {
      const { tile: w, slots } = layer, reach = layer.reach / zoom, r = w * 0.9 + 1.5;
      const i0 = Math.floor(Math.max(eye[0] - reach, -limit) / w), i1 = Math.floor(Math.min(eye[0] + reach, limit - 1e-3) / w);
      const j0 = Math.floor(Math.max(eye[2] - reach, -limit) / w), j1 = Math.floor(Math.min(eye[2] + reach, limit - 1e-3) / w);
      for (let j = j0; j <= j1; j++)
        for (let i = i0; i <= i1; i++) {
          const x = (i + 0.5) * w - eye[0], z = (j + 0.5) * w - eye[2], y = terrain.heightAt(x + eye[0], z + eye[2]) - eye[1];
          if (x * x + y * y + z * z > (reach + r) ** 2 || !sees(x, y, z, r)) continue;
          const tile = tiles.at(layer, i, j);
          if (tile.stale && (!tile.planted || work-- > 0)) tiles.plant(tile);
          if (tile.stale || tile.moving) settled = false;
          if (tile.moving) tiles.settle(tile, dt ? dt / FADE : 1);
          if (!tile.data) continue;
          const { data, now } = tile;
          for (let s = 0, o = 0; s < slots; s++, o += FIELDS) {
            if (!now[s]) continue;
            const dx = data[o] - eye[0], dy = data[o + 1] - eye[1], dz = data[o + 2] - eye[2];
            if (sees(dx, dy, dz, data[o + 3] * 2 + 0.3)) add(layer, data, o, now[s], Math.hypot(dx, dy, dz) * zoom);
          }
        }
    });
    tiles.trim();
  }

  return {
    name: 'grass',
    prepass(dt) {
      if (seed !== terrain.seed) {
        seed = terrain.seed;
        tiles.clear();
        settled = false;
      }
      if (tide !== params.tide) {
        tide = params.tide;
        tiles.soil();
        settled = false;
      }
      const { viewProj } = ctx.camera;
      if (!settled || listedFor.some((v, i) => v !== viewProj[i])) {
        listedFor.set(viewProj);
        settled = true;
        placed.clear();
        stream.clear();
        if (ctx.generateAssets) {
          // Cook every mesh detail. Native views supply the camera-local instance streams.
          placed.reserve(1);
          for (const batch of batches) batch.push(0);
        } else gather(dt);
        for (const b of batches) b.store(stream);
        placed.upload();
        stream.upload();
      }
      if (!placed.count) return;
      // The list only changes with the view, but the wind bends the tufts in every frame.
      store.bind();
      setState(gl, { depth: false, write: false });
      place.use();
      placed.draw(point, 0, placed.count);
    },
    drawShadow() {
      // Only beach grass casts blades of shadow; the stain stands in for the rest.
      cast.use().set(tufts);
      draw([casters]);
    },
    drawOpaque() {
      setState(gl, { write: false, blend: 'mul' });
      stain.use().set(tufts);
      draw([stains]);
      setState(gl);
      blade.use().set(tufts);
      draw(fans);
      bloom.use().set(tufts);
      draw(flowers);
      draw(heads);
      leafy.use().set(tufts);
      draw(herbs);
    },
  };
}
