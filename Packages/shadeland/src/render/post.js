// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, drawFullscreen, FULLSCREEN_VS, generateMips, setState } from '../core/gl.js';

import { WATER_HEIGHT } from '../water/water.js';

const PAPER = 512;

// Cold-pressed paper, one texel per pixel at 882 px height: r relief lit from the upper left, g height of the tooth.
const PAPER_FS = /* glsl */ `
#include <noise>
out vec4 o;
const float N = ${PAPER}.;
float white(vec2 c) { return hash12(mod(c, N) + 17.) - .5; }
// Band-passed white noise: isotropic bumps about 4 px across, without the lattice look of value noise.
float tooth(vec2 p) {
  float h = 0.;
  for (int y = -6; y <= 6; y++) for (int x = -6; x <= 6; x++) {
    float d = float(x * x + y * y);
    h += white(p + vec2(x, y)) * (exp(-d / 1.5) / 1.5 - .85 * exp(-d / 12.) / 12.);
  }
  return h;
}
// Sparse curved fibres pressed into the sheet.
float fibres(vec2 p) {
  float h = 0.;
  vec2 c = floor(p / 32.);
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 g = c + vec2(x, y);
    vec4 k = vec4(hash22(mod(g, N / 32.) + 3.), hash22(mod(g, N / 32.) + 71.));
    vec2 q = rot2(k.z * 3.1416) * (p - (g + k.xy) * 32.);
    q.y += q.x * q.x * (k.w - .5) * .04;
    h = max(h, smoothstep(1.7, .2, abs(q.y)) * smoothstep(17., 6., abs(q.x)) * step(.35, k.w));
  }
  return h;
}
float height(vec2 p) { return tooth(p) + .16 * fibres(p); }
void main() {
  vec2 p = floor(gl_FragCoord.xy);
  float lit = height(p + vec2(1, -1)) - height(p + vec2(-1, 1));
  o = vec4(clamp(.5 + lit * .6, 0., 1.), clamp(.5 + tooth(p) * .9, 0., 1.), 0., 1.);
}`;

// Which samples of the g-buffer lie behind the still sea: a sheet at sea level, tested against every sample's depth, takes
// 1 off the alpha of the info target. Resolved, that alpha tells exactly how much of a pixel is land or air (1) or sea (0).
const SEA_FS = /* glsl */ `
#include <gread>
in vec2 vUv;
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oInfo;
void main() {
  vec3 ray = worldFromDepth(vUv, .5) - uCamPos.xyz;
  float t = (uWave.x - uCamPos.y) / min(ray.y, -1e-6);
  if (ray.y > -1e-6 || t <= 0.) discard;
  vec4 clip = uViewProj * vec4(uCamPos.xyz + ray * t, 1.);
  gl_FragDepth = min(clip.z / clip.w * .5 + .5, .9999999);
  oColor = vec4(0);
  oInfo = vec4(0, 0, 0, 1);
}`;

// How much a paint looks like foliage: greens, teal shadows and sunlit yellow-greens, but not ochre or slate.
const LEAFY = /* glsl */ `
float leafy(vec3 c) {
  float d = c.g - c.r;
  return max(smoothstep(.03, .12, d), smoothstep(-.05, .03, d) * smoothstep(.10, .22, c.g - c.b));
}`;

// Weight of the air in front of land: nothing up to the orbit target, .22 sixty metres behind it, .40 at 150 m.
// Laid in soft washes whose borders are broken by brush noise anchored to the ground.
const AIR = /* glsl */ `
float airAt(vec3 w, float z) {
  float beyond = z - uFocus.w * 1.03 - 2.;
  if (beyond <= 0.) return 0.;
  float t = (1. - exp(-beyond / 115.)) * 4.4 + (textureLod(uNoiseTex, (w.xz + w.y * .6) / 85., log2(z * uCamFwd.w * uScreen.w * 12.)).g - .5) * 1.6;
  float steps = floor(t) + smoothstep(.2, .8, fract(t));
  // The open slope of the first metres keeps the air from starting with a line, and the seabed keeps the colours of the sea.
  return max(steps, 0.) * .128 * smoothstep(0., 25., beyond) * smoothstep(-.4, .1, w.y - uWave.x);
}`;

// Finds pen lines in the g-buffer. oLine: paint of the surface that owns the line, weighted by a, half the pen pressure.
// oContour: how much of that pressure belongs to a silhouette, and how much ink the size of the shape allows.
const EDGE_FS = /* glsl */ `
#include <gread>
#include <noise>
${LEAFY}
${AIR}
uniform sampler2D uColorTex;
uniform sampler2D uInfoTex;
uniform sampler2D uDepthTex;
layout(location = 0) out vec4 oLine;
layout(location = 1) out vec4 oContour;
const float REACH[8] = float[8](4., 7., 10., 14., 19., 25., 32., 40.);

// Pen pressure (outline, silhouette, crease) at the middle of five pixels along \`dir\`, the paint, the id and
// the depth that own the line.
struct Line { vec3 press; vec3 paint; float depth; float id; };

Line scan(ivec2 p, ivec2 dir) {
  ivec2 hi = textureSize(uDepthTex, 0) - 1;
  float d[5]; vec3 info[5]; vec4 paint[5];
  for (int i = 0; i < 5; i++) {
    ivec2 q = clamp(p + (i - 2) * dir, ivec2(0), hi);
    d[i] = texelFetch(uDepthTex, q, 0).r;
    info[i] = texelFetch(uInfoTex, q, 0).rgb;
    paint[i] = texelFetch(uColorTex, q, 0);
  }
  Line l = Line(vec3(0), paint[2].rgb, min(d[2], min(d[1], d[3])), info[2].b);
  // The two borders of the middle pixel. A border belongs to the nearer (or the inkier) side and is drawn only there.
  for (int k = 1; k < 3; k++) {
    // Window depth is linear across a plane, so only true steps survive the slope test. Relative to distance.
    float rise = abs(d[k + 1] - d[k]) - 1.4 * max(abs(d[k] - d[k - 1]), abs(d[k + 2] - d[k + 1]));
    float jump = max(rise, 0.) * linearDepth(min(d[k], d[k + 1])) / uLens.x;
    vec4 a = paint[k - 1], b = paint[k + 2];
    bool first = jump > .008 ? d[k] < d[k + 1] : a.a > b.a;
    vec4 own = first ? a : b;
    // Resolved ids are blends along edges; dividing by the local range makes every crossing add up to one line. Halves that
    // fall on two pixels weigh a little more, or a steep line would break into dashes.
    float top = max(max(info[k - 1].b, info[k].b), max(info[k + 1].b, info[k + 2].b));
    float range = top - min(min(info[k - 1].b, info[k].b), min(info[k + 1].b, info[k + 2].b));
    bool ids = range > .006;
    if (first == (k == 2)) {
      float outer = ids ? min(abs(info[k + 1].b - info[k].b) / range * 1.4, 1.) : smoothstep(.012, .04, jump);
      // Seams inside one mass of stone or leaves are drawn lighter than its contour; from afar only the contour is left.
      float gap = max(smoothstep(mix(.01, .016, uPaint.w), .04, jump), 1. - min(a.a, b.a) / max(own.a, .01));
      outer *= mix(mix(.5, .06, uPaint.w), 1., gap);
      // Bare hills carry no ink of their own, nor does the meadow on them when seen from afar, but the ridge line
      // against whatever lies far behind is drawn; from afar only where that is sea or sky, for land against land is told
      // by colour. The edge of the shelf under the sea is no ridge.
      vec2 at = gl_FragCoord.xy * uScreen.zw;
      float behind = max(d[k], d[k + 1]);
      if (own.a < .01 && worldFromDepth(at, d[2]).y > uWave.x)
        own.a = (behind >= 1. || worldFromDepth(at, behind).y < uWave.x ? 1. : 1. - uPaint.w) * leafy(own.rgb) * smoothstep(mix(.03, .012, uPaint.w), mix(.10, .05, uPaint.w), jump) * (info[first ? k - 1 : k + 2].b < .004 ? 1. : uPaint.w);
      float press = outer * own.a;
      if (press > .02) {
        l.paint = own.rgb;
        l.id = info[first ? k - 1 : k + 2].b;
      }
      l.press.x = min(l.press.x + press, 1.);
      l.press.y = max(l.press.y, press * gap);
    }
    if (k == 2 && !ids) l.press.z = smoothstep(.16, .75, length(octDecode(info[3].rg) - octDecode(info[2].rg))) * paint[2].a * (1. - .8 * uPaint.w);
  }
  return l;
}

// Direction away from the shape that owns the line, judged a few pixels around so that it turns smoothly along the edge.
vec2 outside(ivec2 p, float id, float z) {
  ivec2 hi = textureSize(uInfoTex, 0) - 1;
  vec2 sum = vec2(0);
  for (int i = 0; i < 12; i++) {
    float a = float(i) * .5236;
    vec2 d = vec2(cos(a), sin(a));
    ivec2 q = clamp(p + ivec2(round(d * mix(4.5, 8., uPaint.w) * uScreen.y / 882.)), ivec2(0), hi);
    float away = linearDepth(texelFetch(uDepthTex, q, 0).r) / z;
    sum += d * (abs(texelFetch(uInfoTex, q, 0).b - id) > .003 && away > .99 || away > 1.03 ? 1. : 0.);
  }
  return sum;
}

// How far that shape reaches inward, in pixels at 882 px height.
float breadth(ivec2 p, float id, vec2 outward) {
  if (dot(outward, outward) < .01) return 2.;
  ivec2 hi = textureSize(uInfoTex, 0) - 1;
  vec2 inward = -normalize(outward) * uScreen.y / 882.;
  float wide = 2.;
  // Things that stand in front of the shape, like blades and flowers on a hill, do not end it.
  for (int i = 0; i < 8; i++)
    if (abs(texelFetch(uInfoTex, clamp(p + ivec2(round(inward * REACH[i])), ivec2(0), hi), 0).b - id) < .003) wide = REACH[i];
  return wide;
}

void main() {
  ivec2 p = ivec2(gl_FragCoord.xy);
  int s = max(1, int(uScreen.y / 1764. + .5));
  Line h = scan(p, ivec2(s, 0)), v = scan(p, ivec2(0, s));
  vec3 e = max(h.press, v.press);
  oLine = oContour = vec4(0);
  if (max(e.x, e.z) < .02) return;
  float depth = min(h.depth, v.depth), z = linearDepth(depth);
  vec3 w = worldFromDepth(gl_FragCoord.xy * uScreen.zw, depth);
  // Pen pressure is anchored to the object; its scale follows the distance in octaves (one tile per picture height),
  // so it neither swims nor pops.
  float lod = log2(z * uCamFwd.w * 2.), f = fract(lod);
  vec2 q = vec2(w.x + w.y * .63, w.z - w.y * .81);
  float tile = exp2(floor(lod)), fine = log2(512. * uScreen.w) + f;
  float n = mix(textureLod(uNoiseTex, q / tile, fine).r, textureLod(uNoiseTex, q / tile * .5, fine - 1.).r, f);
  float id = h.press.x > v.press.x ? h.id : v.id;
  vec2 outward = outside(p, id, z), turn = abs(outward);
  // A slanting chain of pixels has gaps that its pressure makes up for.
  e *= max(turn.x, turn.y) > .5 ? length(turn) / max(turn.x, turn.y) : 1.2;
  float contour = e.y / max(e.x, .01);
  // Lost edges: the line gives way on the side turned to the sun, first inside a shape, and dissolves with the depth of the water.
  vec2 sun = (mat3(uView) * uSun.xyz).xy;
  float toSun = dot(outward, sun) / max(length(outward) * length(sun), 1e-3), lit = smoothstep(.1, .8, toSun);
  float sunk = smoothstep(0., 1.5, uWave.x - w.y);
  float far = contour * uPaint.w;
  float lost = lit * mix(1., .3, contour * (1. - sunk)) + sunk * .5;
  n += .03 * far - .13 * lost;
  float press = max(e.x * mix(.12, 1., smoothstep(.32, .47, n)) * (1. + .45 * smoothstep(.5, .66, n)), e.z * .8 * smoothstep(.42, .58, n));
  press *= (1. - .45 * sunk) * (1. + .22 * far);
  vec3 own = h.press.x > v.press.x ? h.paint : v.paint;
  // Foliage gets a finer nib than stone, and far things a finer one than near.
  press *= mix(1., .88, leafy(own)) * mix(1.12, 1., smoothstep(9., 30., z)) * (1. - 1.1 * airAt(w, z));
  // A small shape, and from afar every shape, would drown in a full line: it keeps a faint one, on its shadow side only.
  float small = max(smoothstep(42., 14., breadth(p, id, outward)), uPaint.w * .7);
  press *= 1. - small * smoothstep(-.2, .4, toSun);
  oLine = vec4(own, 1.) * min(press * .5, 1.);
  oContour = vec4(contour, 1. - .7 * small, 0, 0) * oLine.a;
}`;

// Drawing with the pen: shared by the paint pass and, for contours that stand against the sea, the final pass.
const PEN = /* glsl */ `
${LEAFY}
uniform sampler2D uEdgeTex;
uniform sampler2D uContourTex;
const float R = .70710678;
const float NIB = .55, CUT = .22; // reach of the blur in pixels, and how much of the ridge is cut away
const vec2 DIRS[8] = vec2[8](vec2(1, 0), vec2(R, R), vec2(0, 1), vec2(-R, R), vec2(-1, 0), vec2(-R, -R), vec2(0, -1), vec2(R, -R));

// Blurring the one-pixel edges and cutting the ridge at a threshold gives smooth strokes that swell and taper with
// pressure. The nib is hair-fine and hardly grows on dense screens. Returns the paint next to the line and how much
// ink lies there.
vec4 stroke(vec2 at, vec2 px) {
  px *= NIB * inversesqrt(max(uScreen.y / 882., 1.));
  vec4 ink = textureLod(uEdgeTex, at, 0.);
  vec2 kind = textureLod(uContourTex, at, 0.).rg;
  float crowd = 0., near = ink.a;
  for (int i = 0; i < 8; i++) {
    vec2 d = DIRS[i] * px;
    vec4 ring = textureLod(uEdgeTex, at + d, 0.) * .62;
    ink += ring + textureLod(uEdgeTex, at + d * 2., 0.) * .15;
    near += ring.a;
    kind += textureLod(uContourTex, at + d, 0.).rg * .62;
    crowd += textureLod(uEdgeTex, at + d * 4.5 / NIB, 0.).a;
  }
  float line = smoothstep(CUT, CUT + .3, ink.a * .34 * mix(.75, 1.25, uPaint.x * .5)) * min(kind.g / max(near, 1e-4), 1.);
  if (line > 0.) {
    // A stroke comes in on one side and goes out on another. What does not is a dot, and is left out. A trace is enough:
    // strokes that run between two of the eight directions are barely met, and would break into dashes.
    float mark[8], runs = 0.;
    for (int i = 0; i < 8; i++) mark[i] = smoothstep(.004, .05, textureLod(uEdgeTex, at + DIRS[i] * px * 2.2 / NIB, 0.).a);
    for (int i = 0; i < 8; i++) runs = max(runs, min(mark[i], max(mark[(i + 3) % 8], mark[(i + 4) % 8])));
    line *= runs;
  }
  // Where outlines would pile up into a blot, a painter leaves most of them out, but not the silhouette.
  float spare = smoothstep(.3, .8, kind.r / max(ink.a, 1e-4));
  return vec4(ink.rgb / max(ink.a, 1e-4), line * mix(1., mix(.25, .7, spare), smoothstep(.8, 2., crowd)));
}

// The hand is not steady: strokes wander by about a pixel.
vec2 wobble(float scale) { return (textureLod(uNoiseTex, gl_FragCoord.xy / scale / 460., 4.).rg - .5) * 3. * scale * uScreen.zw; }

vec3 inkOver(vec3 c, vec3 own, float line) {
  vec3 pen = mix(mix(vec3(.24, .19, .16), vec3(.12, .20, .15), leafy(own)), own * .44, mix(.6, .95, uPaint.w));
  return mix(c, pen, line * min(.78 * uPaint.x, .94));
}`;

// Paint surfaces (edge-preserving brush filter, pigment rims), then draw the pen lines over them.
const PAINT_FS = /* glsl */ `
#include <gread>
#include <noise>
${PEN}
${AIR}
uniform sampler2D uColorTex;
uniform sampler2D uInfoTex;
uniform sampler2D uDepthTex;
in vec2 vUv;
out vec4 o;
const vec3 LUMA = vec3(.3, .59, .11);

// Distance cools first (yellow and red go before green and blue), then pales. Bright sand gives way last.
vec3 distant(vec3 c, float air) {
  float l = dot(c, LUMA);
  air *= 1. - .5 * smoothstep(.72, .9, l);
  c = mix(c, l * vec3(.82, 1.04, 1.06), min(air * mix(.7, 1.5, leafy(c)), .8));
  return mix(c, vec3(.663, .769, .761), air);
}

// Where land stands before the sea a pixel holds a bit of both, but the sea is painted over it later. Returns the paint of
// the land alone, and in a the share of the sea; 0 where the ground just slips under the water. \`front\`: depth of the land.
vec4 unmixed(float sea, inout float front) {
  ivec2 p = ivec2(gl_FragCoord.xy), hi = textureSize(uDepthTex, 0) - 1;
  vec4 bed = vec4(0), land = vec4(0);
  vec4 c[9]; float part[9];
  for (int i = 0; i < 9; i++) {
    ivec2 q = clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), hi);
    c[i] = texelFetch(uColorTex, q, 0);
    part[i] = texelFetch(uInfoTex, q, 0).a;
    front = min(front, texelFetch(uDepthTex, q, 0).r);
    bed += vec4(c[i].rgb, 1.) * step(part[i], .01);
  }
  vec3 w = worldFromDepth(vUv, front);
  // Gap between the land and the sea behind it, against the length one pixel covers on the water.
  float gap = (w.y - uWave.x) / max(uCamPos.y - w.y, .1), one = 2. * uCamFwd.w * uScreen.w * linearDepth(front) / max(uCamPos.y - uWave.x, .1);
  if (bed.a < 1. || (uCamPos.y > w.y && gap < 3. * one)) return vec4(0);
  bed.rgb /= bed.a;
  for (int i = 0; i < 9; i++) land += vec4(max(c[i].rgb - (1. - part[i]) * bed.rgb, 0.), part[i]) * (i == 4 ? 3. : 1.);
  return vec4(land.rgb / land.a, sea);
}

vec3 brush(vec4 paint, float px, float close, vec2 frag) {
  vec3 c = paint.rgb;
  float k = uPaint.y * mix(.4, 1., max(paint.a, leafy(c)));
  if (k < .01) return c;
  // Ragged wash borders: the lookup wanders by about a pixel.
  vec2 at = vUv + (textureLod(uNoiseTex, frag / px / 96., log2(5.3 / px)).rg - .5) * 3. * px * min(k, 1.5) * uScreen.zw;
  vec2 r = px * mix(1., .72, uPaint.w) * (.75 + .25 * k) * uScreen.zw;
  vec3 mid = textureLod(uColorTex, at, 0.).rgb, sum = vec3(0), all = vec3(0);
  float weight = 0., calm = 0., thin = 0., sides[4];
  // Eight overlapping sectors; the calmest ones win, which flattens strokes and keeps their borders.
  for (int i = 0; i < 8; i++) {
    vec2 d = DIRS[i], t = vec2(-d.y, d.x);
    vec3 s0 = textureLod(uColorTex, at + d * 1.4 * r, 0.).rgb;
    vec3 s1 = textureLod(uColorTex, at + (d * 2.9 + t * .8) * r, 0.).rgb;
    vec3 s2 = textureLod(uColorTex, at + (d * 2.9 - t * .8) * r, 0.).rgb;
    // A tip or a blade: both sides differ from the middle in the same way.
    float rise = dot(s0 - mid, LUMA);
    if (i < 4) sides[i] = rise;
    else thin = max(thin, rise * sides[i - 4]);
    vec3 m = (mid + s0 + s1 + s2) * .25;
    vec3 var = (mid * mid + s0 * s0 + s1 * s1 + s2 * s2) * .25 - m * m;
    float w = 1. / (1. + 9e4 * pow(max(dot(var, vec3(1)), 0.), 1.5));
    w *= w;
    sum += m * w;
    weight += w;
    calm = max(calm, w);
    all += s1 + s2;
  }
  all /= 16.;
  // Among crisp little shapes no sector is calm: they are the painting already and stay, like everything hair-thin.
  c = mix(c, sum / weight, min(k * .85, 1.) * smoothstep(.0002, mix(.006, .1, close), calm) * smoothstep(.012, .003, thin));
  float l = dot(c, LUMA), around = dot(all, LUMA);
  // Colour creeps a little into the neighbouring wash; pigment settles along the darker side of a border.
  c += ((all - around) - (c - l)) * .16 * min(k, 1.5);
  float rim = sat((around - l - .02) * 4.) * min(k, 2.);
  return max(mix(vec3(l), c, 1. + .22 * rim) * (1. - .13 * rim), 0.);
}

void main() {
  float scale = uScreen.y / 882.;
  vec2 px = scale * uScreen.zw;
  vec4 paint = texture(uColorTex, vUv);
  float depth = texture(uDepthTex, vUv).r;
  vec3 c = paint.rgb;
  if (depth < 1.) {
    float z = linearDepth(depth), air = airAt(worldFromDepth(vUv, depth), z);
    // Far shapes are laid in with a broader brush, near ones with a fine one.
    float close = smoothstep(13., 1.5, z);
    c = distant(brush(paint, scale * (1. + air) * mix(1., .35, close), close, gl_FragCoord.xy), air);
  }
  float land = texture(uInfoTex, vUv).a, sea = 0.;
  if (land > .01 && land < .99) {
    float front = depth;
    vec4 own = unmixed(1. - land, front);
    sea = round(own.a * 4.);
    if (sea > 0.) c = distant(own.rgb, airAt(worldFromDepth(vUv, front), linearDepth(front)));
  }
  vec4 ink = stroke(vUv + wobble(scale), px);
  o.a = 0.;
  if (ink.a > .01) {
    float near = depth, far = depth;
    for (int i = 0; i < 8; i++) {
      float d = textureLod(uDepthTex, vUv + DIRS[i] * 3. * px, 0.).r;
      near = min(near, d);
      far = max(far, d);
    }
    // Water will cover a submerged background and bend whatever is drawn on it, so a contour
    // that stands against the sea waits in alpha for the final pass.
    if (linearDepth(far) > linearDepth(near) + .3 && worldFromDepth(vUv, far).y < uWave.x + uWave.z + .1 && worldFromDepth(vUv, near).y > uWave.x) {
      o.a = ink.a;
      ink.a = 0.;
    }
  }
  o.rgb = inkOver(c, ink.rgb, ink.a);
  // Alpha carries two things to the final pass: quarters of sea in this pixel (times two) and the waiting ink.
  o.a += sea * 2.;
}`;

// Sample the surface once per full-screen triangle vertex, never per pixel.
const FINAL_VS = /* glsl */ `
${WATER_HEIGHT}
flat out float vImmersion;
out vec2 vUv;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  vUv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
  vImmersion = -4.;
  if (uBeat.w > 0. && uCamPos.y < uWave.x + 3.) {
    float surface = surfaceHeight(uCamPos.xz, 0.);
    vImmersion = surface - uCamPos.y;
  }
}`;

const FINAL_FS = /* glsl */ `
#include <sky>
#include <shadow>
#include <gread>
#include <noise>
${PEN}
uniform sampler2D uInfoTex;
uniform sampler2D uDepthTex;
uniform sampler2D uCompTex, uCompositeDepth;
uniform sampler2D uSceneTex;
uniform sampler2D uPaperTex;
flat in float vImmersion;
in vec2 vUv;
out vec4 o;

// The painting shows a clear noon. This lays another hour and the weather over it.
// sea: share of the pixel that is water.
vec3 hourOver(vec3 c, float sea) {
  float depth = textureLod(uDepthTex, vUv, 0.).r, scale = uScreen.y / 882.;
  vec3 ray = worldFromDepth(vUv, .5) - uCamPos.xyz;
  ray = normalize(ray);
  bool sky = depth >= 1. && sea < .5;
  float t = depth < 1. ? linearDepth(depth) / max(dot(ray, uCamFwd.xyz), .05) : 4000.;
  if (sea > .5 && ray.y < -1e-5) t = min(t, max((uWave.x - uCamPos.y) / ray.y, 0.));
  vec3 p = uCamPos.xyz + ray * t, base = min(c, 1.2);
  base = mix(base, vec3(dot(base, vec3(.3, .59, .11))), (sea > .5 ? .62 : .42) * uCloudTint.w); // rain washes the colour out

  if (!sky) {
    vec3 tint;
    if (sea > .5) {
      float white = smoothstep(.60, .86, min(c.r, min(c.g, c.b)));
      tint = mix(uSeaTint.rgb, uFoamTint.rgb, white);
    } else {
      vec3 n = octDecode(texelFetch(uInfoTex, ivec2(vUv * uScreen.xy), 0).rg);
      float lit = smoothstep(-.12, .30, dot(n, uSun.xyz));
      if (lit > 0.) lit *= sunShadow(p, n);
      tint = mix(uShadeTint.rgb, uSunTint.rgb, lit);
    }
    vec3 shown = base * tint;
    // Toward the horizon the sea takes on the colour of the sky above it.
    if (sea > .5) shown = mix(shown, mix(uSkyRim.rgb, uSkyLow.rgb, .4) * vec3(.62, .64, .72), smoothstep(30., 420., t) * smoothstep(.30, .03, -ray.y) * .72 * uSkyRim.w);

    if (sea > .5) {
      // A road of light under the sun or moon: level strokes that crowd toward the middle.
      vec2 to = normalize(uSun.xz + 1e-4), dir = normalize(ray.xz + 1e-4);
      float aside = acos(clamp(dot(to, dir), -1., 1.)), wide = mix(.05, .42, smoothstep(.0, .5, -ray.y));
      float road = exp(-pow(aside / wide, 2.)) * smoothstep(-.9, -.12, ray.y);
      if (road > .01 && uGlow.r > 0.) {
        float tall = clamp(t * 2. * uCamFwd.w * uScreen.w / max(-ray.y, .02), .001, 40.) * scale;
        float level = log2(max(120. * tall, 1.5)), size = exp2(floor(level));
        vec2 q = p.xz + uTime * vec2(.09, .05);
        float d = mix(textureLod(uDabTex, q / size, 1.5).r, textureLod(uDabTex, q / (size * 2.), 1.5).r, smoothstep(.3, .7, fract(level)));
        shown += uGlow.rgb * (road * .12 + .50 * smoothstep(.60 - .16 * road, .66 - .16 * road, d) * road);
      }
    }
    c = shown;
  }

  // Mist lies on the sea and thins out upward; the far shore pales first. Its borders are broken like any other wash.
  if (uAir.w > 0. || uCloudTint.w > 0.) {
    float far = min(t, 900.), k = .10, a = -k * ray.y * far;
    float low = exp(-k * max(uCamPos.y - uWave.x, 0.)) * far * (abs(a) < 1e-3 ? 1. : (exp(a) - 1.) / a);
    float thick = uAir.w * (.017 * low + .0062 * far) + uCloudTint.w * .0022 * far;
    vec2 at = sky ? ray.xz * 90. / max(ray.y + .25, .1) : p.xz + p.y * .6;
    float wisps = textureLod(uNoiseTex, at / 95. + uTime * vec2(.0016, .0007), 2.).g - .5;
    float mist = 1. - exp(-thick * (1. + wisps * 2.2));
    float steps = mist * 7. + (textureLod(uDabTex, at / 31., 3.).r - .5) * .9;
    mist = clamp(mix(mist, (floor(steps) + smoothstep(.25, .75, fract(steps))) / 7., .55), 0., .96);
    vec3 air = uAir.rgb + skyGlow(ray) * .7;
    c = mix(c, air, mist);
  }
  // Rain: three sheets of slanting strokes, the near ones long and few.
  if (uCloudTint.w > 0.) {
    float fall = 0., lean = .10 + .09 * uWind.z;
    vec2 s = vUv * uScreen.xy / uScreen.y;
    for (int i = 0; i < 3; i++) {
      float f = float(i), cell = mix(.030, .011, f * .5), long_ = mix(.30, .12, f * .5);
      vec2 q = vec2(s.x + s.y * lean + f * .37, s.y / long_ + uTime * mix(5.2, 6.4, f * .5));
      float col = floor(q.x / cell), h = hash12(vec2(col, f * 17.)), row = q.y + h * 9.;
      vec2 r = vec2(fract(q.x / cell) - .5, fract(row));
      float on = step(1. - .55 * uCloudTint.w, hash12(vec2(col, floor(row) + f * 51.)));
      float nib = mix(.045, .075, f * .5) + .7 * uScreen.w / cell;
      fall += on * smoothstep(nib, nib * .3, abs(r.x + (h - .5) * .7)) * smoothstep(0., .5, r.y) * smoothstep(1., .92, r.y) * mix(.30, .16, f * .5);
    }
    c = mix(c, uAir.rgb * 1.12 + .06, min(fall, .5));
  }
  float flash = uFoamTint.w;
  if (flash > 0.) c = mix(c, c * vec3(1.55, 1.65, 1.85) + vec3(.05, .06, .10), flash);
  return c;
}
#ifdef ISLAND_IMMERSED
#include <caustics>

// Use the opaque receiver, even when the surface is completely outside
// the view. A closer surface already has the refracted light from water.js.
vec3 submerged(vec3 c, float depth, bool receiver) {
  vec2 slope = (vUv * 2. - 1.) * uCamFwd.w * vec2(uLens.z, 1.);
  vec3 ray = transpose(mat3(uView)) * vec3(slope, -1.);
  float z = linearDepth(depth);
  vec3 hit = uCamPos.xyz + ray * z;
  float path = min(90., z * length(ray));
  float clarity = max(.3, uSea.z);
  float below = max(0., uWave.x - hit.y);
  if (receiver && depth < 1. && below > .02 && uSea.y > 0. && uSun.y > 0.) {
    vec3 n = octDecode(textureLod(uInfoTex, vUv, 0.).rg);
    float sun = smoothstep(0., .22, uSun.y) * smoothstep(-.08, .55, dot(n, uSun.xyz));
    float lit = smoothstep(.12, .48, dot(c, vec3(.4, .45, .15)));
    // Project the net down the refracted sunlight. Using world position
    // rather than screen coordinates also carries it up the sides of rocks.
    vec3 light = refract(-uSun.xyz, vec3(0., 1., 0.), .75);
    vec2 at = hit.xz - light.xz * below / max(.5, -light.y);
    float px = 2. * z * uCamFwd.w * uScreen.w / max(.22, abs(dot(n, normalize(ray))));
    vec3 net = causticsAt(at, below / clarity, px);
    c += net * sun * lit * (1. - c);
  }
  // Recover the cool sand and turquoise shallows of the surface palette.
  // Red is absorbed first. In-scattering lowers contrast along longer rays.
  float sunDepth = clamp(vImmersion, 0., 12.) / clarity;
  vec3 transmission = exp(-vec3(.155, .060, .040) * path / clarity);
  vec3 direct = c * exp(-vec3(.20, .065, .038) * (sunDepth + 1.));
  vec3 haze = mix(vec3(.055, .53, .62), vec3(.025, .29, .46), 1. - exp(-.16 * sunDepth));
  return direct * transmission + haze * (1. - transmission);
}
#endif

vec3 comp(vec2 off) { return textureLod(uCompTex, vUv + off * uScreen.zw, 0.).rgb; }

// Water, painted rims and thresholded shapes end on whole pixels. Averaging along a border, never across it, takes the
// stairs out and leaves the border as crisp as it was. Quiet paint is not touched.
vec3 evened(vec3 c) {
  // Red counts for more than in brightness: stone and water are often equally light.
  const vec3 TONE = vec3(.6, .4, 0);
  float mid = dot(c, TONE);
  vec4 l = vec4(dot(comp(vec2(-.5, .5)), TONE), dot(comp(vec2(.5)), TONE), dot(comp(vec2(-.5)), TONE), dot(comp(vec2(.5, -.5)), TONE));
  float lo = min(mid, min(min(l.x, l.y), min(l.z, l.w))), hi = max(mid, max(max(l.x, l.y), max(l.z, l.w)));
  float border = smoothstep(.04, .12, hi - lo);
  if (border <= 0.) return c;
  vec2 along = vec2(l.z + l.w - l.x - l.y, l.y + l.w - l.x - l.z);
  // The closer a border runs to a pixel row, the longer its steps and the further the average has to reach.
  along = clamp(along / (min(abs(along.x), abs(along.y)) + .02), -8., 8.);
  vec3 a = comp(along / 6.), b = comp(along / -6.), e = comp(along * .5), f = comp(along * -.5);
  // Where both ends differ from the middle in the same way there is no border but a flower, a leaf or a grain: it stays.
  vec2 ends = vec2(dot(a, TONE) - mid, dot(e, TONE) - mid) * vec2(dot(b, TONE) - mid, dot(f, TONE) - mid);
  vec2 whole = smoothstep(vec2(.045, .01), vec2(.012, .001), ends);
  vec3 near = mix(c, (a + b) * .5, whole.x);
  return mix(c, mix(near, (near + (e + f) * .5) * .5, whole.x * whole.y), border);
}

void main() {
  gl_FragDepth = texture(uCompositeDepth, vUv).r;
  vec3 c = texture(uCompTex, vUv).rgb;
  vec4 scene = texelFetch(uSceneTex, ivec2((vUv * uScreen.xy)), 0);
  float sea = floor(scene.a * .5 + .01), line = scene.a - sea * 2., scale = uScreen.y / 882.;
  if (sea > .5) {
    // Water is drawn whole pixels at a time. Its rim along the land is mixed anew from the finished water next to it.
    ivec2 p = ivec2((vUv * uScreen.xy)), hi = textureSize(uCompTex, 0) - 1;
    vec4 water = vec4(0);
    for (int i = 0; i < 9; i++) {
      ivec2 q = clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), hi);
      water += vec4(texelFetch(uCompTex, q, 0).rgb, 1.) * step(texelFetch(uInfoTex, q, 0).a, .01);
    }
    bool dry = worldFromDepth(vUv, texelFetch(uDepthTex, p, 0).r).y > uWave.x;
    if (water.a > 0.) c = mix(dry ? c : scene.rgb, water.rgb / water.a, sea * .25);
  } else c = evened(c);
  if (line > .01) {
    // Foam and spray lie over the pen.
    line *= 1. - smoothstep(.62, .85, min(c.r, min(c.g, c.b)));
    c = inkOver(c, stroke(vUv + wobble(scale), scale * uScreen.zw).rgb, line);
  }
  if (uSunTint.w > 0.) c = hourOver(c, sea > .5 ? step(.45, sea * .25) : 1. - texelFetch(uInfoTex, ivec2(vUv * uScreen.xy), 0).a);
  // The sheet is fixed to the screen and keeps its size relative to the picture.
  vec2 p = (vUv * uScreen.xy) / scale;
  vec2 paper = texture(uPaperTex, p / ${PAPER}.).rg * 2. - 1.;
  vec4 slow = noiseAt(p, 1500.), cloudy = noiseAt(p, 330.);
  float hi = max(c.r, max(c.g, c.b)), lo = min(c.r, min(c.g, c.b));
  float white = smoothstep(.80, .93, lo);
  // Dense screens have room for a second, finer tooth.
  float dense = smoothstep(1.2, 2., scale);
  paper = mix(paper, paper * .8 + (texture(uPaperTex, p * 2.13 / ${PAPER}. + .31).rg * 2. - 1.) * .6, dense);
  // Blue and green pigments are coarse: they collect in the hollows of the paper.
  float pigment = smoothstep(.05, .35, max(c.g, c.b) - c.r) * smoothstep(.12, .4, hi);
  // The tooth shows where the brush ran dry and drowns in wet washes, most of all in deep blue.
  float dry = mix(.3, 1.3, smoothstep(.38, .62, noiseAt(p + 700., 800.).r)) * (1. - .6 * smoothstep(.35, .6, c.b - c.r));
  float grain = ((paper.x * .010 - paper.y * .004) * (1. - .6 * white) - paper.y * .012 * pigment) * dry - (cloudy.r - .5) * .07 * pigment;
  vec3 warm = (slow.g - .5) * vec3(.05, .006, -.05) * (1. - white);
  float immersion = smoothstep(0., .22, vImmersion);
#ifdef ISLAND_IMMERSED
  if (vImmersion > -.32) {
    float depth = textureLod(uCompositeDepth, vUv, 0.).r;
    float opaque = textureLod(uDepthTex, vUv, 0.).r;
    // The displaced film crosses the near plane before the eye enters
    // the sea. Hand only submerged hits to the direct underwater path
    // before clipping can reveal a frame of dry seabed. The two paths
    // crossfade from the original paint, never through each other.
    vec2 slope = (vUv * 2. - 1.) * uCamFwd.w * vec2(uLens.z, 1.);
    float rayY = (transpose(mat3(uView)) * vec3(slope, -1.)).y;
    float wet = (opaque < 1.) ? smoothstep(.01, .11, vImmersion - rayY * linearDepth(opaque)) : 0.;
    float wetPath = wet * smoothstep(-.32, -.07, vImmersion) * (1. - immersion);
    vec3 original = c;
    if (wetPath > 0. && rayY < 0.)
      c += wetPath * (submerged(scene.rgb, opaque, true) - original);
    if (immersion > 0.)
      c += immersion * (submerged(original, depth, depth >= opaque) - original);
  }
  // Let Lucia fade atmospheric height fog as the camera enters the water.
  o = vec4(c * (1. + uPaint.z * (grain + warm)), 1. - immersion);
#else
  if (immersion > 0.) {
    float path = linearDepth(textureLod(uCompositeDepth, vUv, 0.).r);
    float veil = .07 + .13 * (1. - exp(-path * .09 / max(uSea.z, .1)));
    c = mix(c, vec3(.07, .47, .54), immersion * veil);
  }
  o = vec4(c * (1. + uPaint.z * (grain + warm)), 1.);
#endif
}`;

export default function create(ctx) {
  const { gl, targets } = ctx;
  const edgeProg = ctx.program('ink-edges', FULLSCREEN_VS, EDGE_FS);
  const paintProg = ctx.program('ink-paint', FULLSCREEN_VS, PAINT_FS);
  const finalProg = ctx.program('final', FINAL_VS, FINAL_FS);
  const seaProg = ctx.program('sea-share', FULLSCREEN_VS, SEA_FS);
  const edges = ctx.screenTarget('edges', { color: ['rgba8', 'rg8'] });

  const paper = createTexture(gl, { w: PAPER, h: PAPER, wrap: 'repeat', mips: true });
  const fbo = gl.createFramebuffer();
  gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
  gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, paper, 0);
  gl.viewport(0, 0, PAPER, PAPER);
  setState(gl, { depth: false, write: false });
  ctx.program('bake-paper', FULLSCREEN_VS, PAPER_FS).use();
  drawFullscreen(gl);
  generateMips(gl, paper);
  gl.deleteFramebuffer(fbo);

  return {
    name: 'post',
    /** Runs after everything solid is drawn. */
    drawOpaque() {
      setState(gl, { write: false, blend: 'add' });
      gl.blendEquationSeparate(gl.FUNC_ADD, gl.FUNC_REVERSE_SUBTRACT);
      gl.blendFuncSeparate(gl.ZERO, gl.ONE, gl.ONE, gl.ONE);
      seaProg.use();
      drawFullscreen(gl);
    },
    /** Opaque g-buffer -> painted, ink-outlined scene colour (sampled by the water). */
    drawInk() {
      const { gbuffer, scene } = targets;
      const [uColorTex, uInfoTex] = gbuffer.color;
      setState(gl, { depth: false, write: false });
      edges.bind();
      edgeProg.use().set({ uColorTex, uInfoTex, uDepthTex: gbuffer.depth });
      drawFullscreen(gl);
      scene.bind();
      paintProg.use().set({ uColorTex, uInfoTex, uEdgeTex: edges.color[0], uContourTex: edges.color[1], uDepthTex: gbuffer.depth });
      drawFullscreen(gl);
    },
    /** Composite (scene + water) -> canvas. Default framebuffer already bound. */
    drawFinal() {
      setState(gl, { depth: false, write: true });
      finalProg.use().set({ uCompositeDepth: targets.comp.depth, uCompTex: targets.comp.color[0], uSceneTex: targets.scene.color[0], uEdgeTex: edges.color[0], uContourTex: edges.color[1], uInfoTex: targets.gbuffer.color[1], uDepthTex: targets.gbuffer.depth, uPaperTex: paper });
      drawFullscreen(gl);
    },
  };
}
