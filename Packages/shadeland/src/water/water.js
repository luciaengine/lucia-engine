// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { Mesh, setState } from '../core/gl.js';
import './caustics.js';
import './ripples.js';

// Uniform cells around the view, then rings that grow geometrically to the horizon.
const CORE = 108; // half width of the uniform part, in cells
const HALF = CORE + 72; // with the rings outside it
const GROWTH = 1.112, REACH = 9; // ring k lies (GROWTH^k - 1) * REACH cells outside the core
const TILE = 18; // cells per side of the tiles that are culled against the view
const RISE = 3; // how far waves and run-up can leave sea level (m)

// Swell and crest height, shared by the vertex shader (displacement) and the fragment shader (light).
export const SURFACE = /* glsl */ `
#include <swash>
// Open-sea swell: x height (m), yz slope. Calm inside the shallows and where it would be finer than the mesh.
vec3 swellAt(vec2 p, vec4 shore) {
  float amp = uWave.w * smoothstep(5., 34., shore.r) * mix(.45, 1., shore.b) * smoothstep(260., 60., distance(p, uCamPos.xz));
  if (amp <= 0.) return vec3(0.);
  vec3 s = vec3(0.);
  const vec4 W[4] = vec4[4](vec4(.80, .60, 17., .16), vec4(.97, -.24, 11., .10), vec4(.35, .94, 7.3, .065), vec4(-.55, .83, 4.6, .035));
  for (int i = 0; i < 4; i++) {
    float k = TAU / W[i].z, a = dot(p, W[i].xy) * k - uTime * sqrt(9.8 * k) * .55 + float(i) * 1.7;
    s += vec3(sin(a), W[i].xy * k * cos(a)) * W[i].w;
  }
  return s * amp;
}
// Direction to sea along the smoothed shoreline; z is near 1 where it is steady and falls to 0 where two shores face each other.
vec3 outward(vec2 p) {
  const float e = 1.5;
  vec2 g = vec2(shoreAt(p + vec2(e, 0)).g - shoreAt(p - vec2(e, 0)).g, shoreAt(p + vec2(0, e)).g - shoreAt(p - vec2(0, e)).g);
  float run = length(g) / (2. * e);
  return vec3(g / max(length(g), 1e-4), run);
}
// 1 when the water is looked across, 0 when it is looked into. up: height of the unit vector to the eye.
float lowness(float up) { return smoothstep(.56, .34, up); }
// The low shoulder of swell that follows the breaker. foot: this point carried back to the waterline, so its outline is
// fixed to the shore and only travels; steady: outward().z; low: 1 when seen across the water, where the traced cove, calm
// from above, keeps its swell too. x: strength 0..1, y: distance on its beach side (m).
vec2 shoulderAt(Swash s, vec2 foot, float steady, float low) {
  float line = s.later, nearer = s.crestAt;
  // The next breaker is still a shoulder itself until it rises.
  float k = s.index + 2.;
  if (s.coord < .5 * (line + nearer)) { line = nearer; k -= 1.; }
  vec2 n = textureLod(uNoiseTex, foot / 43. + k * .371, 2.).rg;
  float power = min(wavePower(k, s.shore.b), 1.) * smoothstep(.1, .6, s.shore.b) * (1. - .85 * s.calm * (1. - low));
  power *= smoothstep(5., 2.5, s.depth) * smoothstep(24., 17., line) * smoothstep(4., 8., line) * smoothstep(mix(.40, .30, low), .52, n.g) * smoothstep(.86, .96, steady);
  return vec2(power, line - s.coord + (n.r - .5) * 2.);
}
`;

export const WATER_HEIGHT = /* glsl */ `
${SURFACE}
// The mesh and the camera both use the same local waterline, including run-up and swell.
float surfaceHeight(vec2 xz, float cell) {
  float y = uWave.x;
  if (all(lessThan(abs(xz), vec2(uWorld.x * .5)))) {
    float h = heightAt(xz);
    vec4 shore = shoreAt(xz);
    Swash s = swashAt(xz, h);
    // Cells too coarse to carry a steep crest leave it to the shading.
    y = s.level + crestLift(s, shore.b) * smoothstep(0., .25, s.depth) * smoothstep(1.4, .4, cell) + swellAt(xz, shore).x * (1. + .14 * smoothstep(3., 8., s.depth) * smoothstep(18., 36., shore.r));
    if (s.coord > 3. && s.coord < 30.) {
      vec3 sea = outward(xz);
      vec2 roll = shoulderAt(s, xz - sea.xy * s.coord, sea.z, lowness((uCamPos.y - uWave.x) / max(distance(uCamPos.xyz, vec3(xz.x, uWave.x, xz.y)), .01)));
      y += .5 * uWave.w * roll.x * (roll.y > 0. ? exp(-roll.y * roll.y * 1.6) : exp(roll.y / 1.5)) * smoothstep(1.4, .4, cell);
    }
    // Hugs the sand a little past the edge of the film, but never climbs the land: coarse far cells would lift the sea with it.
    // It reaches as far as the last wave did, so foam left behind on the wet sand still has a surface to lie on.
    y = max(y, min(h + .01, max(s.level + .12, s.reach + .05)));
  } else y += swellAt(xz, vec4(200., 200., 1., 0.)).x * 1.14;
  return y;
}
`;

const VS = /* glsl */ `
${WATER_HEIGHT}
layout(location = 0) in vec2 aPos;
uniform vec3 uGrid; // centre xz, cell size
out vec3 vWorld;
void main() {
  vec2 a = abs(aPos), over = max(a - ${CORE}., 0.);
  vec2 xz = uGrid.xy + sign(aPos) * (min(a, vec2(${CORE}.)) + (pow(vec2(${GROWTH}), over) - 1.) * ${REACH}.) * uGrid.z;
  float cell = uGrid.z * pow(${GROWTH}, max(over.x, over.y));
  float y = surfaceHeight(xz, cell);
  vWorld = vec3(xz.x, y, xz.y);
  gl_Position = uViewProj * vec4(vWorld, 1.);
  // Pulled slightly toward the eye so the thin film never fights with the sand; the fragment shader does the exact test.
  float away = distance(uCamPos.xyz, vWorld);
  vec4 near = uViewProj * vec4(mix(vWorld, uCamPos.xyz, min(.4, .12 / max(away, .1) + .01)), 1.);
  gl_Position.z = near.z / near.w * gl_Position.w;
}`;

const FS = /* glsl */ `
${SURFACE}
#include <fractal>
#include <foam>
#include <gread>
#include <sky>
#include <caustics>
#include <ripples>
uniform sampler2D uSceneTex;
uniform sampler2D uSceneDepth;
uniform sampler2D uSceneInfo;
in vec3 vWorld;
out vec4 o;
#ifdef ISLAND_SURFACE
layout(location = 1) out vec4 surfaceInfo;
#endif

// Bed colours the ramp was measured over: wet sand at the waterline and the paler floor further out.
const vec3 SAND = vec3(.875, .745, .600), FLOOR = vec3(.890, .810, .650);

// Colour of water over sand by depth (m), measured from the reference painting.
vec3 depthRamp(float d) {
  vec3 c = mix(SAND, vec3(.808, .678, .549), sat(d / .07));
  c = mix(c, vec3(.712, .738, .622), sat((d - .07) / .20));
  c = mix(c, vec3(.665, .785, .690), sat((d - .27) / .34));
  c = mix(c, vec3(.500, .745, .705), sat((d - .61) / .44));
  c = mix(c, vec3(.245, .635, .695), sat((d - 1.05) / .60));
  c = mix(c, vec3(.110, .535, .670), sat((d - 1.65) / .75));
  c = mix(c, vec3(.050, .400, .620), sat((d - 2.40) / 1.10));
  c = mix(c, vec3(.040, .340, .580), sat((d - 3.50) / 1.40));
  return mix(c, vec3(.045, .315, .560), sat((d - 4.90) / 4.));
}

// World position behind screen point uv at view depth z. Built from the camera axes: the inverse matrix loses metres far out.
vec3 behind(vec2 uv, float z) {
  vec2 s = (uv * 2. - 1.) * uCamFwd.w * vec2(uLens.z, 1.);
  vec3 right = vec3(uView[0].x, uView[1].x, uView[2].x), up = vec3(uView[0].y, uView[1].y, uView[2].y);
  return uCamPos.xyz + (uCamFwd.xyz + right * s.x + up * s.y) * z;
}

// The same point, exact between pixels: depth is only known at pixel centres, so the ray of uv is cut with the surface there.
vec3 between(vec2 uv, float z, vec2 from, vec3 n) {
  vec3 c = behind(from, z), ray = behind(uv, 1.) - uCamPos.xyz;
  float face = dot(ray, n);
  return abs(face) > .08 * length(ray) ? uCamPos.xyz + ray * (dot(c - uCamPos.xyz, n) / face) : c;
}

// Translucent planes of paint scattered over the water, long in q.x; cell holds one, share is the part of cells that do.
// Each has one crisp edge (toward -y, the sunny side) and one that melts away; it thins out at one end and is cut to a corner at the other.
// px: metres of q per pixel.
float strokes(vec2 q, vec2 cell, float share, float seed, float px) {
  vec4 dab = textureLod(uDabTex, q / vec2(9., 4.) + seed * .1, log2(px * 250.));
  float paint = 0., load = mix(.6, 1., smoothstep(.38, .62, dab.g));
  vec2 base = floor(q / cell - .5);
  for (int i = 0; i < 4; i++) {
    vec2 id = base + vec2(i & 1, i >> 1);
    vec3 h = hash32(id + seed), k = hash32(id * 1.7 + seed + 31.);
    if (h.x > share) continue;
    vec2 r = q - (id + .5 + (h.yz - .5) * .9) * cell;
    float len = cell.x * mix(.25, .52, k.x), u = r.x / len;
    if (abs(u) >= 1.) continue;
    r.y += cell.y * ((k.z - .5) * .3 + (k.x - .5) * .3 * u) * u;
    float end = (u > 0.) == (k.y > .5) ? min(1., (1. - abs(u)) * 2.6) : sqrt(1. - u * u);
    float thick = cell.y * mix(.10, .34, k.y) * end + px * .3, v = r.y / thick;
    float body = smoothstep(-1. - px / thick, -1. + px / thick, v) * (1. - smoothstep(mix(-.2, .85, k.z), 1.05, v));
    body *= smoothstep(0., min(.3, .4 * len), (1. - abs(u)) * len);
    // One in four was laid with a drying brush.
    if (h.z > .75) body *= smoothstep(-.10, .16, dab.a - .7 * smoothstep(.85, 1.05, abs(u)));
    paint += (1. - paint) * body * load * mix(.55, 1., h.y);
  }
  return paint;
}

// Dabs of light threaded on wandering diagonal lines, one to a cell: a few broad ones among many crumbs.
float beads(vec2 q, vec2 cell, vec2 size, float share, float px) {
  vec2 id = floor(q / cell), at = (id + .5) * cell;
  // Only where the noise lets a short chain appear; the constants put one where the painting has it.
  float open = textureLod(uNoiseTex, at / 31. + vec2(.922, .781), 3.).g;
  if (open < .60) return 0.;
  vec3 h = hash32(id + cell.x * 97.), k = hash32(id * 1.3 + 17.);
  float along = at.y - 1.1 * at.x - 3. * sin(at.x * .11) - .3 * sin(2.6 * at.x - 1.04) + 95.3;
  float off = abs(fract(along / 15. + .5) - .5) * 10.;
  // They keep together in clusters with empty water between them.
  float group = hash11(floor(at.x / .62) + 7.);
  if (off > .015 + .10 * h.y * h.z || group < .45 || h.x > share) return 0.;
  vec2 r = q - at - (k.xy - .5) * cell * .4;
  r.y += r.x * (h.z - .35) * .8;
  float ragged = textureLod(uDabTex, q * 1.9, max(0., log2(px * 1900.))).r - .5;
  vec2 half_ = size * mix(vec2(.2, .35), vec2(1.), h.y * h.y);
  float e = length(r / half_) + ragged * .7, aa = px / half_.y;
  return (1. - smoothstep(1. - aa, 1. + aa, e)) * (k.z > .66 ? 1. : mix(.35, .65, h.x / share)) * (.8 + .2 * sin(uTime * (.8 + h.y) + h.x * 40.));
}

// What the painter lays on the surface: x light strokes, y dark strokes, z glints. low: 1 when seen across the water.
vec3 surfacePaint(vec2 p, float scale, float px, float low) {
  vec2 drift = uTime * vec2(.055, .02), q = p / scale;
  px /= scale;
  vec3 o = vec3(0.);
  if (low < .5 && px < .05) o.z = max(beads(q + drift, vec2(.30, .17), vec2(.14, .045), .5, px), beads(q + drift, vec2(.095, .07), vec2(.042, .028), .7, px)) * smoothstep(.05, .02, px);
  // They gather in a few patches and leave the rest of the water quiet; those seen across the water are thinner.
  float amount = smoothstep(0., .3, abs(low - .5) * 2.) * smoothstep(.535, .60, textureLod(uNoiseTex, q / 37. + .37, 3.).g);
  if (amount <= 0.) return o;
  // A painter's strokes lie level in the picture. They keep to eight fixed headings on the water, so they never turn with
  // the camera; one heading melts into the next.
  float turn = (atan(uView[2].x, uView[0].x) + PI) * 8. / PI, first = floor(turn), next = smoothstep(.35, .65, turn - first);
  // Close to the beach the brush is fuller than further out.
  float slim = scale > 1. ? 2. : 1.;
  for (int i = 0; i < 2; i++) {
    float w = amount * (i == 0 ? 1. - next : next), heading = mod(first + float(i), 8.);
    if (w <= 0.) continue;
    vec2 r = q * rot2(-heading * PI / 8.) + drift;
    if (low < .5) {
      r.y += (textureLod(uNoiseTex, r / vec2(31., 23.) + uTime * .0011, 4.).r - .5) * 2.2;
      r.y *= slim;
      o.x += w * strokes(r, vec2(2.6, .60), .62, 3. + heading, px * slim);
      o.y += w * strokes(r * vec2(1., .7) + 7.3, vec2(3.2, .70), .6, 11. + heading, px * slim * .8);
    } else {
      r.y += (textureLod(uNoiseTex, r / vec2(13., 9.), 4.).r - .5) * .5;
      o.x += w * strokes(r, vec2(2.3, .36), .7, 3. + heading, px);
      o.y += w * strokes(r * vec2(.8, .7) + 7.3, vec2(2.3, .42), .7, 11. + heading, px * .8);
    }
  }
  return o;
}

// The open sea from high above, as a painter lays it. q: metres along and across the wind over the metres one pixel of an
// 882 pixel high picture covers, so sizes below are pixels on the paper. px: pixels of that picture per real pixel.
// x: washes, -1..1, each firm on one side and bled out on the other, y: loose clusters of pale strokes, z: tiny white wavelets, w: grain.
vec4 farPaint(vec2 q, float px) {
  vec4 dab = textureLod(uDabTex, q / 640., max(0., log2(px * 1.6)));
  vec2 n = textureLod(uNoiseTex, q / vec2(2600., 1300.), 1.).rg + (dab.rg - .5) * .07;
  vec2 dark = vec2(n.x - .50, .50 - n.y), firm = smoothstep(-.004, .004, dark) * (1. - smoothstep(.0, .20, dark));
  vec4 o = vec4(firm.x - firm.y, 0., 0., dab.a - .5);
  vec2 gust = textureLod(uNoiseTex, q / vec2(1500., 1000.) + .37, 3.).rg;
  float cluster = smoothstep(.55, .68, gust.r);
  if (cluster > 0.) {
    // Every gust bends the strokes its own way. .045: they are tuned in units of about 22 pixels.
    q = (q + vec2(0., (gust.g - .5) * 150.)) * .045;
    px *= .045;
    o.y = strokes(q, vec2(2.1, .40), .55, 5., px) * cluster;
    o.z = strokes(q + 1.4, vec2(1.1, .30), .035, 9., px) * cluster;
  }
  return o;
}

// Small wind waves, laid as tone on clear water. They keep to a few drifting flocks; each generation is a quarter as long as
// the one before and shows only while its crests lie some fifty pixels apart, so mostly one is drawn. Every stroke is long,
// lighter or darker than the water but never both, firm in front and melting away behind.
// px: metres per pixel, paper: the same for a picture 882 pixels high, crowd: raises the share of rippled water.
// x: change of tone, -1..1, y: hair-thin glints on a few crests.
vec2 windRipples(vec2 p, float px, float paper, float crowd) {
  vec2 wind = normalize(uWind.xy + 1e-4), sum = vec2(0.);
  float size = .52;
  for (int i = 0; i < 3; i++, size *= .25) {
    float apart = size / paper, seen = smoothstep(22., 42., apart) * smoothstep(190., 100., apart);
    if (seen <= 0.) continue;
    float a = float(i) * .45 - .3;
    vec2 dir = rot2(a) * wind;
    float flock = smoothstep(.58, .74, textureLod(uNoiseTex, (p - dir * uTime * .05) / (size * 60.) + a, 3.).r + crowd);
    if (flock <= 0.) continue;
    vec2 q = vec2(dot(p, vec2(-dir.y, dir.x)), dot(p, dir)) / size;
    q.y -= uTime * .42 / sqrt(size); // longer waves run faster
    q.y += 1.1 * sin(q.x * .19 + 1.5 * sin(q.y * .17 + a * 40.)) + .10 * sin(q.x * .8 - q.y * .7);
    float aa = px / size;
    vec3 h = hash32(vec2(mod(floor(q.y), 4096.), a * 311.));
    // Strokes grow shorter and thinner toward the rim of the flock.
    float t = sat(.42 * sin(q.x * mix(.40, .70, h.x) + h.y * TAU) + .33 * sin(q.x * mix(.9, 1.5, h.z) + h.x * 40.) + mix(-.55, .35, flock));
    // The middle runs ahead of the ends, which bends the stroke.
    float v = .50 + (h.y - .5) * .2 + .34 * t - fract(q.y), wide = .50 * sqrt(t) + 1e-3;
    float body = smoothstep(-.06 - aa, .06 + aa, v) * (1. - smoothstep(0., wide, v)) * smoothstep(0., .25, t);
    sum.x += seen * body * (h.z > .35 ? mix(.5, 1., h.x) : -.8);
    if (h.x > .66) sum.y += seen * (1. - smoothstep(aa * .3, aa * 1.2, abs(v))) * smoothstep(.35, .8, t);
  }
  return sum;
}

// Motes and pairs of bubbles hanging in the shallows, two layers deep. x: pale paint, y: dark paint.
vec2 motes(vec2 p, vec2 slant, float column, float px) {
  const float CELL = .17;
  vec2 o = vec2(0.);
  for (int i = 0; i < 2; i++) {
    float deep = .10 + .24 * float(i);
    vec2 q = p + slant * deep + uTime * vec2(.011, .006) * float(1 + i), id = floor(q / CELL);
    float life = uTime * .06 + hash12(id + 5.), born = floor(life);
    vec3 h = hash32(id + born * 7. + float(i) * 53.);
    if (h.z > .62) continue;
    vec2 r = q - (id + .5 + (h.xy - .5) * .6) * CELL;
    float here = sin((life - born) * PI) * smoothstep(deep, deep + .1, column), size = mix(.0022, .0048, fract(h.z * 17.));
    if (h.z < .16) {
      // Two bubbles: a thin rim, darker inside, a spark on the sunny side.
      for (int j = 0; j < 2; j++) {
        float big = size * (j == 0 ? 1.9 : 1.1), e = length(r - (j == 0 ? vec2(0.) : vec2(.010, -.007))), aa = px * .8;
        o.x = max(o.x, here * (1. - smoothstep(aa * .6, aa * 1.6, abs(e - big))) * .75);
        o.x = max(o.x, here * (1. - smoothstep(big * .22, big * .22 + aa, length(r - (j == 0 ? vec2(0.) : vec2(.010, -.007)) - normalize(uSun.xz) * big * .5))));
        o.y = max(o.y, here * (1. - smoothstep(big - aa, big + aa, e)) * .25);
      }
    } else {
      r = r * rot2(h.x * TAU);
      float dot_ = 1. - smoothstep(size - px, size + px, length(r * vec2(.55, 1.4)));
      if (h.y > .5) o.x = max(o.x, dot_ * here * .7); else o.y = max(o.y, dot_ * here * .55);
    }
  }
  return o * smoothstep(.0034, .0018, px);
}

// Crest lines of the ripples: ridges where the slope vanishes across a sharp bend of the surface.
float ringLine(vec2 p, vec3 ring, float px) {
  const float E = .06;
  vec2 gx = (rippleAt(p + vec2(E, 0.)).yz - ring.yz) / E, gy = (rippleAt(p + vec2(0., E)).yz - ring.yz) / E;
  float b = .5 * (gx.y + gy.x), c = .5 * (gx.x - gy.y), bend = .5 * (gx.x + gy.y) - length(vec2(b, c));
  if (bend > -.15) return 0.;
  vec2 n = abs(b) > 1e-5 ? normalize(vec2(b, bend - gx.x)) : gx.x < gy.y ? vec2(1., 0.) : vec2(0., 1.);
  float off = abs(dot(ring.yz, n) / bend), broken = textureLod(uDabTex, p / 3.1, 2.).g;
  return (1. - smoothstep(px * .5, px * 1.6, off)) * smoothstep(.15, .7, -bend) * smoothstep(.002, .012, ring.x) * smoothstep(.42, .56, broken);
}

// Colour mirrored at p along r: a few steps through the depth buffer, else the sky. a: 1 where something stands there.
vec4 mirror(vec3 p, vec3 r) {
  vec3 sky = skyColor(r) / max(uSeaTint.rgb, .05); // already in the light of the hour, which the last pass lays over all water
  float t = .4;
  for (int i = 0; i < 14; i++) {
    t *= 1.5;
    vec4 c = uViewProj * vec4(p + r * t, 1.);
    vec2 uv = c.xy / c.w * .5 + .5;
    if (c.w <= 0. || uv.y > 1. || abs(uv.x - .5) > .5) break;
    float z = linearDepth(textureLod(uSceneDepth, uv, 0.).r);
    if (z < c.w && z > c.w - t * .6 - .5) return vec4(mix(sky, textureLod(uSceneTex, uv, 0.).rgb, .75), 1.);
  }
  return vec4(sky, 0.);
}

// Dabs whose tile spans about \`metres\`, in steps of two that melt into each other: tied to the water, yet as large on the
// paper at every distance when metres grows with the depth a pixel covers.
vec2 steadyDabs(vec2 p, float metres) {
  float level = log2(metres), size = exp2(floor(level));
  return mix(textureLod(uDabTex, p / size, 2.).rg, textureLod(uDabTex, p / (size * 2.), 2.).rg, smoothstep(.3, .7, fract(level)));
}

// The body of a wave as overlapping paint: ahead: distance on the beach side of its lip (m), wide: size of its face (m).
// The trough is an even dark band; firm: softness of its edge toward the beach, as a share of the size.
void rollWave(inout vec3 c, float ahead, float wide, float power, float shallow, float firm) {
  float x = ahead / wide;
  float trough = smoothstep(.30, .62, x) * (1. - smoothstep(1. - firm, 1. + firm, x));
  float face = smoothstep(-.03, .03, x) * (1. - smoothstep(.55, .95, x)), lip = smoothstep(-.03, .02, x) * (1. - smoothstep(.10, .42, x));
  float back_ = (1. - smoothstep(.0, 1.5, -x)) * (1. - smoothstep(-.03, .03, x));
  vec3 jade = mix(mix(c * 1.12, vec3(.10, .52, .58), .6), vec3(.40, .72, .63), shallow);
  c = mix(c, mix(c * vec3(.56, .78, .82), vec3(.05, .36, .46), .30), trough * power * .78);
  c = mix(c, jade, face * power * .55);
  c = mix(c, mix(mix(c, vec3(.36, .76, .74), .55), vec3(.62, .88, .80), shallow), lip * power * .62);
  c = mix(c, mix(mix(c, vec3(.17, .62, .68), .45), vec3(.50, .80, .72), shallow), back_ * power * .38);
}

void main() {
  vec2 p = vWorld.xz, uv = gl_FragCoord.xy * uScreen.zw;
  bool inside = all(lessThan(abs(p), vec2(uWorld.x * .5)));
  vec3 toEye = uCamPos.xyz - vWorld;
  float dist = length(toEye);
  vec3 V = toEye / dist;
  Patch grain = patchOf(p);
  float px = length(fwidth(p)), fine = grain.px;

  // Exact occlusion: the mesh is drawn slightly in front, so compare along the view ray.
  float rawDepth = texture(uSceneDepth, uv).r, away = 1. / gl_FragCoord.w, back = linearDepth(rawDepth);
  vec3 hit = behind(uv, back);
  // Heights read back from the depth buffer lose precision with distance, on some machines more than on others.
  float slack = back * .0012, climb = clamp(fwidth(hit.y), 1e-4, fine * 4.); // more is the outline of something, not its slope
  if (rawDepth < 1.) {
    // How far the scene stands above the film here. The sand may rise through it a little (both are meshes); objects may not.
    float over = (away - back) * dist / away * max(V.y, .03);
    if (over > .035 + dist * .0003 || (over > .003 && hit.y - heightAt(hit.xz) > .04 + slack)) discard;
  }

  float ground = inside ? heightAt(p) : uWorld.w;
  Swash s = swashAt(p, ground);
  vec4 shore = inside ? shoreAt(p) : vec4(200., 200., 1., 0.);
  Foam f = foamAt(p, s, grain.dx, grain.dy);
  float cover = inside ? smoothstep(0., .006, s.depth) : 1.;
  // Without surf the waterline is drawn: a thin broken line that laps a few centimetres to and fro, with a dark wet rim outside it.
  float still_ = inside ? smoothstep(.15, .05, s.power) * smoothstep(.045, .02, fine) * smoothstep(.4, .2, abs(s.depth)) : 0., steep = .1, rim_ = 0., line = 0.;
  if (still_ > 0.) {
    vec2 n = textureLod(uNoiseTex, p / 3.7 + uTime * vec2(.004, .003), 3.).rg;
    steep = max(length(surfAt(p).rg), .02);
    float sea = s.depth / steep + (n.r - .5) * .12 + .018 * sin(uTime * .9 + n.g * 25.), aa = max(fine, .002);
    cover = mix(cover, smoothstep(-aa, aa, sea), still_);
    line = still_ * smoothstep(-aa, aa, sea) * (1. - smoothstep(0., aa * 1.5, sea - mix(.012, .035, n.g))) * smoothstep(.40, .50, textureLod(uDabTex, p / 2.3, 2.).g);
    rim_ = still_ * smoothstep(-.085, -.035, sea) * (1. - smoothstep(-aa, aa, sea));
  }
  float drawn = max(max(cover, rim_), max(f.cover, f.shadow));
  if (drawn < .01) discard;

  vec3 ring = rippleAt(p);
  vec3 swell = swellAt(p, shore);
  // Crest strength here, whatever part of the wave this point is on.
  Swash top = s;
  top.crest = 0.;
  float crest = crestLift(top, shore.b) / max(uWave.w, .05) * smoothstep(0., .25, s.depth);
  // From close by: broad facets of slightly different teal, and wind ripples that crowd on the back of a wave.
  float near = smoothstep(15., 9., dist) * smoothstep(.02, .25, s.depth) * smoothstep(.14, .34, V.y), glint = 0., facet = 0.;
  if (near > 0.) {
    float paper = dist * uCamFwd.w / 441.;
    facet = smoothstep(.42, .62, steadyDabs(p + uTime * vec2(.02, .012), 3200. * paper).r) * .7 - .35;
    float windy = smoothstep(0., .25, uWind.z);
    if (windy > 0.) {
      vec2 ripple = windRipples(p, fine, paper, .10 * crest * smoothstep(-.2, .3, s.crest) * smoothstep(3., 1., s.crest)) * windy;
      facet += ripple.x * 1.3;
      glint = ripple.y * near;
    }
    facet *= near;
  }

  // What lies under water is read straight behind this pixel, so every rock and fish stays one whole shape at any angle
  // and shares one position for colour, depth and light. Refraction only makes it waver by a few pixels.
  float column = max(vWorld.y - ground, 0.), low = lowness(V.y);
  float seen = rawDepth < 1. ? 1. : 0.;
  vec2 wob = textureLod(uNoiseTex, p / 6.3 + uTime * vec2(.011, .007), 4.).rg + textureLod(uNoiseTex, p / 2.9 - uTime * vec2(.009, .014), 4.).rg - 1.;
  vec2 shift = wob * .10 * min(column, 1.2) - ring.yz * .6;
  vec4 qc = uViewProj * vec4(hit + vec3(shift.x, 0., shift.y) * smoothstep(0., .3, column), 1.);
  if (column > .02 && seen > 0. && qc.w > 0.) {
    // Toward the border of the picture the offset dies out: there is nothing to read beyond it.
    vec2 slip = (qc.xy / qc.w * .5 + .5 - uv) * uScreen.xy, rand = min(gl_FragCoord.xy, uScreen.xy - gl_FragCoord.xy);
    vec2 quv = uv + slip * min(1., 9. / max(length(slip), 1e-3)) * smoothstep(0., 24., min(rand.x, rand.y)) * uScreen.zw;
    float bentDepth = textureLod(uSceneDepth, quv, 0.).r;
    vec3 bent = behind(quv, linearDepth(bentDepth));
    // Never look at something standing above the water, nor at the ink line around it.
    vec2 rimUv = quv + vec2(0., (quv.y < uv.y ? -3. : 3.) * uScreen.w);
    vec3 rim = behind(rimUv, linearDepth(textureLod(uSceneDepth, rimUv, 0.).r));
    if (bentDepth < 1. && max(bent.y, rim.y) < vWorld.y + .01) {
      vec2 centre = (floor(quv * uScreen.xy) + .5) * uScreen.zw;
      float z = linearDepth(bentDepth);
      vec3 n = octDecode(texelFetch(uSceneInfo, ivec2(quv * uScreen.xy), 0).rg);
      uv = quv;
      hit = between(quv, z, centre, n);
    }
  }
  vec3 bed = textureLod(uSceneTex, uv, 0.).rgb;
  float sunk = max(vWorld.y - hit.y, 0.), d = seen > 0. ? sunk : column;
  // The lip of a shelf hides the drop behind it. hidden: 1 where the line of sight grazes such a lip and the floor falls away
  // beyond. It depends on the surface point alone, so it is the same on both sides of the edge seen in the picture.
  float hidden = 0.;
  if (inside && column > .02 && V.y < .9) {
    const float DOWN[8] = float[8](.2, .45, .75, 1.1, 1.6, 2.2, 2.9, 3.6);
    vec2 ahead = -V.xz / max(V.y, .1);
    float nearest = column; // least clearance between the line of sight and the floor so far (m)
    for (int i = 0; i < 8; i++) {
      float clearance = vWorld.y - DOWN[i] - textureLod(uHeightTex, worldUV(p + ahead * DOWN[i]), 0.).r;
      // The rock faces of the ground stand up to a metre away from the height map, so the window is wide.
      hidden = max(hidden, smoothstep(.02, .28, clearance - nearest) * smoothstep(1.8, .8, abs(nearest)));
      nearest = min(nearest, clearance);
      if (nearest < -1.8) break; // too far inside the floor for anything behind it to show
    }
    hidden *= smoothstep(.9, .8, V.y) * smoothstep(.02, .12, column);
  }
  // There, and everywhere across the water, the wash follows the floor under the surface instead, averaged over a few metres:
  // what is seen through it may jump, the colour never does.
  float even = max(low, hidden);
  if (even > 0. && inside) {
    float mean = column * 2.;
    for (int i = 0; i < 6; i++) {
      float a = float(i) * 1.0472 + .4;
      mean += max(vWorld.y - textureLod(uHeightTex, worldUV(p + vec2(cos(a), sin(a)) * (i % 2 == 0 ? 1.4 : 2.8)), 0.).r, 0.);
    }
    d = mix(d, mix(column, mean / 8., smoothstep(.15, 1.2, column)), even);
  }
  d = min(d, 12.) * cover;
  // Across the water the eye only looks into the nearest shallows; further out the surface closes.
  float sight = V.y < .12 ? .15 * smoothstep(.05, .12, V.y) : mix(.15, 1., smoothstep(.12, .30, V.y));
  sight = mix(sight, 1., max(smoothstep(.4, .25, column), smoothstep(14., 8., dist)));
  // Rocks and fish stand clear of the floor.
  float solid = 0., stone = 0., floorDepth = d, glow = 0., glowAt = 0., lost = hidden;
  if (seen > 0. && inside && sunk < 7. && sight > 0.) {
    float bottom = heightAt(hit.xz), up = hit.y - bottom;
    floorDepth = vWorld.y - bottom;
    // Across the water their feet dissolve, so nothing seems to hang in the blue.
    solid = smoothstep(.03 + slack, .14 + 2. * slack, up) * smoothstep(6., 4., sunk) * mix(1., smoothstep(0., .3, up / max(floorDepth, .1)) * smoothstep(3.4, 1.2, sunk), low) * sight;
    // Fish are lit evenly: they face straight away from the sun, which no visible rock does.
    stone = solid * smoothstep(-.97, -.85, dot(octDecode(textureLod(uSceneInfo, uv, 0.).rg), uSun.xyz));
    if (stone > 0.) {
      // The faces of steep ground stand out as well, but are floor: only what the object map knows is a stone.
      ivec2 cell = ivec2(worldUV(hit.xz) * float(textureSize(uObjTex, 0).x) - .5);
      float top = -100.;
      for (int i = 0; i < 4; i++) top = max(top, texelFetch(uObjTex, cell + ivec2(i & 1, i >> 1), 0).r);
      float known = smoothstep(-.5, -.3, top - hit.y);
      solid = mix(solid - stone, solid, known);
      stone *= known;
    }
    // Deep down a stone is a soft glow without an edge, and further down nothing at all.
    if (floorDepth > 2.3 && low < 1.) {
      vec2 reach = clamp(.35 / fine, 1.5, 40.) * uScreen.zw;
      float sum = step(1e-3, stone), murk = sum * smoothstep(2.3, 3.2, sunk);
      glow = murk * smoothstep(6., 4., sunk);
      glowAt = sum * sunk;
      for (int i = 0; i < 6; i++) {
        float a = float(i) * 1.0472;
        vec2 at = uv + vec2(cos(a), sin(a)) * reach * (i % 2 == 0 ? 1. : .5);
        vec3 q = behind(at, linearDepth(textureLod(uSceneDepth, at, 0.).r));
        float w = smoothstep(-.5, -.3, objectTop(q.xz) - q.y), under = vWorld.y - q.y;
        sum += w;
        murk += w * smoothstep(2.3, 3.2, under);
        glow += w * smoothstep(2.3, 3.2, under) * smoothstep(6., 4., under);
        glowAt += w * under;
      }
      murk /= max(sum, .01);
      glow *= (1. - low) / 7.;
      glowAt /= max(sum, .01);
      lost = max(lost, murk * smoothstep(0., 2., sum) * (1. - low));
      solid *= 1. - murk;
      stone *= 1. - murk;
    }
  }

  // The first centimetres of still water are two flat washes, not a blend.
  if (still_ > 0.) {
    float wob_ = (textureLod(uDabTex, p / 4.1, 3.).r - .5) * .03, aa = max(fine * steep, .002);
    d = mix(d, mix(.02, .085, smoothstep(.045 - aa, .045 + aa, d + wob_)), still_ * (1. - smoothstep(.105 - aa, .105 + aa, d + wob_)));
  }

  // Uneven washes: broad patches of slightly deeper or shallower colour.
  // Strokes grow with the size of a pixel on the water, as a painter's brush does; two sizes blend.
  float zoom = clamp(log2(fine / .0135), 0., 7.), z0 = exp2(floor(zoom)), zk = smoothstep(.3, .7, fract(zoom)), afar = smoothstep(1., 3.5, zoom);
  float wash = textureLod(uNoiseTex, p / (29. * z0), 1.5).r - .5;
  vec2 dab = textureLod(uDabTex, p / (17. * z0), 3.).rg - .5;
  if (zk > 0.) {
    wash = mix(wash, textureLod(uNoiseTex, p / (58. * z0), 1.5).r - .5, zk);
    dab = mix(dab, textureLod(uDabTex, p / (34. * z0), 3.).rg - .5, zk);
  }
  float tone = 1. + uPaint.y * (wash * .75 + dab.x * .34 * (1. - .7 * afar)) * smoothstep(.05, .7, d);
  float deep = d / uSea.z * tone;
  vec3 body = depthRamp(deep);
  // From afar the open sea is two or three very broad washes of blue.
  if (afar > 0.) {
    float wide = textureLod(uNoiseTex, p / 390. + .21, 2.).g;
    vec3 open = mix(vec3(.075, .345, .585), vec3(.135, .455, .665), smoothstep(.36, .56, wide));
    body = mix(body, mix(open, vec3(.215, .565, .725), smoothstep(.50, .74, wide)), afar * mix(.75, .40, uPaint.w) * smoothstep(2.4, 5., deep));
  }
  // Hue drifts between green and blue inside a depth zone.
  body += vec3(-.02, .025, -.03) * (dab.y * 1.6 * (1. - .7 * afar) + wash) * uPaint.y * smoothstep(.2, 1., deep) * (1. - .5 * smoothstep(2.5, 5., deep));
  float clear = exp(-max(deep, sunk / uSea.z * tone * low) * mix(.55, .75, low)) * seen * sight * (1. - lost);
  vec3 detail = clamp(bed / mix(SAND, FLOOR, smoothstep(.05, .5, d)), 0., 1.4);
  vec3 c = body * mix(vec3(1.), detail, clear);
  c *= mix(vec3(1.), mix(vec3(.90, .95, .96), vec3(.80, .92, .92), smoothstep(.03, .08, d)), still_ * smoothstep(.4, .1, d));
  c = mix(c, mix(body * 1.12, vec3(.07, .47, .48), smoothstep(5., 3.6, glowAt)), glow * .65);
  if (solid > 0.) {
    // Stones and fish are painted through the water above them. Stones then sink into the colour of the floor around them:
    // their planes stay readable, their own hue and the ink around them fade with depth, here and there completely.
    float over = sunk / uSea.z * tone;
    vec3 around = mix(depthRamp(mix(over, floorDepth / uSea.z * tone, .35)), body, low);
    vec3 tint = depthRamp(over);
    vec3 own = mix(mix(bed, tint, 1. - exp(-over * .3)), tint * mix(vec3(.9), clamp(bed / FLOOR * vec3(.98, .90, .88), 0., 1.2), exp(-over * .17)), stone);
    float value = clamp(.84 + (dot(bed, vec3(.4, .45, .15)) - .5) * 1.5, mix(.45, .68, smoothstep(.40, .60, dab.y + .5)), 1.1);
    float veil = stone * (.02 + .36 * (1. - exp(-over * mix(.8, 1.6, low)))) * smoothstep(.0, .25, over);
#ifdef ISLAND_SURFACE
    // A grazing ray travels farther through water than a vertical ray.
    // Only the portion of a mesh behind the displaced surface is affected.
    float submergedPath = min(sunk / max(.28, V.y), max(0., length(hit - vWorld))) / max(.3, uSea.z);
    float absorption = smoothstep(.015, .18, sunk) * (1. - exp(-.60 * submergedPath));
    own = mix(own, own * vec3(.56, .93, 1.) + vec3(.01, .05, .09), absorption);
#endif
    c = mix(c, mix(own, around * value, veil), solid);
  }
  c *= mix(mix(cloudShade(p), 1., .4 * afar), 1., clear);

  // Light net on whatever lies under water, kept off its shaded sides.
  float lit = 1.;
  if (seen > 0. && d < 4.) {
    vec3 n = octDecode(textureLod(uSceneInfo, uv, 0.).rg);
    lit = mix(1., smoothstep(-.1, .45, dot(n, uSun.xyz)) * smoothstep(.30, .62, dot(bed, vec3(.4, .45, .15))) * (1. - .45 * stone), sight * (1. - hidden * (1. - solid)));
  }
  // Across the water the net follows the smoothed floor along the bent ray, so it never tears at a shelf.
  vec2 netAt = hit.xz, slant = refract(-V, vec3(0., 1., 0.), .75).xz;
  netAt = mix(netAt, p + slant / sqrt(1. - dot(slant, slant)) * d, even * (1. - solid));
  vec3 net = causticsAt(netAt + shift * .5, mix(d, sunk, solid) / uSea.z, mix(px * .5, fine, smoothstep(.1, .5, V.y))) * lit * (1. - .7 * f.shadow) * cover;
  // Seen across the water the surface sheen washes the net out.
  c += net * smoothstep(.05, .22, V.y) * mix(.5, 1., smoothstep(.15, .6, V.y)) * (1. - c);

  // Strokes painted on the surface itself.
  vec3 paint = vec3(0.);
  if (deep > .6) {
    paint = surfacePaint(p, z0, fine, low);
    if (zk > .01) paint = mix(paint, surfacePaint(p, z0 * 2., fine, low), zk);
  }
  float offshore = smoothstep(1.7, 3.6, deep), mid = smoothstep(.7, 2., deep), level = smoothstep(.017, .075, V.y);
  // Enclosed water carries no swell.
  paint.xy = min(paint.xy * uPaint.y, 1.) * level * (1. - uPaint.w) * (1. - max(glow, .6 * stone)) * smoothstep(.15, .5, shore.b);
  c = mix(c, mix(c * vec3(.60, .82, .90), vec3(.035, .295, .53), .7 * offshore), paint.y * mix(.22 * mid, mix(.75, .42, low), offshore));
  c = mix(c, mix(vec3(.36, .75, .78), mix(vec3(.114, .498, .753), vec3(.26, .58, .77), .6 * low), offshore), paint.x * mix(.24 * mid, mix(.70, .34, low), offshore));
  // From high above the strokes give way to washes and flecks that keep their size on the paper: two sizes blend.
  float high = smoothstep(0., .25, uWind.z) * uPaint.w * offshore * smoothstep(.12, .25, V.y);
  if (high > 0.) {
    float paper = log2(max(fine * uScreen.y / 882., 1e-4)), size = exp2(floor(paper)), next = smoothstep(.3, .7, fract(paper));
    vec2 wind = normalize(uWind.xy + 1e-4), q = vec2(dot(p, wind) - uTime * .35, dot(p, vec2(-wind.y, wind.x))) / size;
    vec4 far = next < 1. ? farPaint(q, fine / size) : vec4(0.);
    if (next > 0.) far = mix(far, farPaint(q * .5, fine / size * .5), next);
    c *= 1. + high * (far.x * vec3(.26, .13, .075) + far.w * vec3(.10, .06, .04));
    c = mix(c, vec3(.42, .72, .86), far.y * high * .27);
    c = mix(c, vec3(.90, .96, .97), far.z * high * .6);
  }

  // Waves on their way in: rounded shoulders of green glass over a dark trough. Everything is anchored to the waterline,
  // so the shapes travel with the wave instead of being cut out of a pattern it runs through.
  crest *= smoothstep(.10, .45, d);
  // Only the water within a few metres of one of the two crests is changed by it.
  float off = min(abs(s.crest), abs(s.coord - s.later));
  if (inside && s.coord > 0. && s.coord < 32. && off < 5.5) {
    vec3 sea = outward(p);
    vec2 foot = p - sea.xy * s.coord, roll = shoulderAt(s, foot, sea.z, low);
    float shallow = smoothstep(2.2, .5, deep);
    // Across the water its face is most of what is seen of it.
    rollWave(c, roll.y, mix(1.5, 2.4, low), roll.x * mix(.8, 1., low) * smoothstep(.3, 1., d), shallow, .35);
    float power = smoothstep(0., .35, crest) * smoothstep(5., 2.5, deep) * smoothstep(.5, .85, sea.z);
    if (power > .01) {
      // The band swells and narrows along the shore; its edge is crisp in some places, and melts away in others.
      vec2 n = textureLod(uNoiseTex, foot / 31. + s.index * .37, 3.).rg, m = textureLod(uNoiseTex, foot / 9. + s.index * .61, 3.).rg;
      float size = mix(1., 1.7, shore.b * (1. - s.calm)), broad = smoothstep(.34, .66, mix(n.r, m.r, .4)), wide = size * mix(.32, .92, broad);
      float strong = smoothstep(.36, .58, mix(n.g, m.g, .4));
      rollWave(c, -s.crest + (m.g - .5) * .35, wide, power * mix(.15, 1., strong), shallow, max(mix(.65, .08, strong * smoothstep(.40, .58, m.r)), fine / wide));
      // Pale streaks lean back from the lip and taper out to sea while the wave stands.
      float back_ = s.crest / size;
      if (back_ > 0. && back_ < 1. && fine < .03) {
        vec2 lean = foot - vec2(-sea.y, sea.x) * back_ * (.3 + back_) * .6 * size;
        float touch = textureLod(uNoiseTex, lean / 1.3, max(0., log2(fine * 400.))).r - mix(.47, .73, back_);
        touch = smoothstep(0., .07, touch) * smoothstep(.37, .52, m.g);
        c = mix(c, vec3(.725, .902, .863), touch * smoothstep(.0, .08, back_) * smoothstep(1., .5, back_) * .42 * smoothstep(.2, .5, crest) * power * smoothstep(.03, .018, fine));
      }
    }
  }

  // Swell light: facets toward the sun lift, the far sides sink. Ripples are drawn as thin broken crest lines.
  float slope = dot(swell.yz, -uSun.xz) * (1. - .7 * afar) + clamp(dot(ring.yz, -uSun.xz), -.06, .06);
  c += (slope > 0. ? vec3(.30, .42, .40) : vec3(.30, .34, .26)) * clamp(slope, -.35, .35);
  if (abs(ring.x) + abs(ring.y) + abs(ring.z) > .002) c = mix(c, vec3(.88, .97, .96), max(ringLine(p, ring, max(fine, .008)) * .35, ringlets(p, fine) * .30) * cover);

  // Close up: facets and ripples, and what drifts in the clear water below them.
  c *= 1. + facet * vec3(.20, .10, .07);
  c = mix(c, vec3(.88, .98, .97), glint * .28);
  if (fine < .0034 && column > .1) {
    vec2 mote = motes(p, -V.xz / max(V.y, .2) * .75, column, fine) * smoothstep(2.6, 1.2, deep) * (1. - f.cover);
    c = mix(mix(c, c * vec3(.48, .58, .60), mote.y), vec3(.93, .97, .93), mote.x);
  }
  // Water climbs a little where it touches stone and catches the light there, in a hair-thin broken line.
  if (stone > 0. && fine < .009 && sunk < climb * 1.3) {
    float broken = smoothstep(.46, .54, textureLod(uDabTex, p / 1.3, 2.).g);
    c = mix(c, vec3(.90, .97, .94), stone * broken * smoothstep(.009, .005, fine) * (1. - smoothstep(climb * .6, climb * 1.3, sunk)) * .4);
  }

  // Low angles: sky and land mirrored in loose horizontal patches, then a plain wash up to the horizon.
  float graze = 1. - max(V.y, 0.), fresnel = pow(max(graze, 0.), 5.);
  vec3 n = normalize(vec3(wob * .06 + dab * .05 - swell.yz * .8 - clamp(ring.yz, -.08, .08), 1.).xzy);
#ifdef ISLAND_SURFACE
  // Keep the reflection normal with the foreground depth for Lucia's camera effects.
  surfaceInfo = vec4(.5 + .5 * n.xz / (abs(n.x) + n.y + abs(n.z)), fresnel, 0.);
#endif
  if (fresnel > .06) {
    float sheen = wash + dab.x * .5;
    vec3 r = reflect(-V, n);
    r.y = abs(r.y) + .06;
    vec4 image = mirror(vWorld, normalize(r));
    // Whatever stands in the sea hangs below its waterline as a few broken level strokes.
    float tall = clamp(dist * 2. * uCamFwd.w * uScreen.w / max(V.y, .008), .001, 64.); // metres of sea one pixel covers in depth
    float bars = smoothstep(.45, .52, steadyDabs(p + uTime * .03, max(130. * tall, 3.)).r) * .55;
    c = mix(c, image.rgb, cover * level * smoothstep(.06, .11, fresnel) * mix(fresnel * .5 * smoothstep(-.12, .14, sheen + (fresnel - .5) * .2), max(fresnel, .35) * bars, image.a));
    float far = smoothstep(50., 420., dist) * smoothstep(.36, .12, V.y);
    vec3 plain = mix(vec3(.298, .576, .733), vec3(.184, .502, .702), smoothstep(.0, .10, V.y));
    c = mix(c, plain * (1. + sheen * .22 * level), far * .88);
    // The open sea is laid in overlapping planes about as tall on the paper everywhere: slate, turquoise and petrol.
    float planes = smoothstep(18., 60., dist) * smoothstep(.32, .14, V.y) * offshore * (1. - .8 * uPaint.w);
    if (planes > 0.) {
      vec2 t = steadyDabs(p, 260. * tall);
      c = mix(c, vec3(.06, .33, .53), smoothstep(.45, .41, t.r) * planes * .42);
      c = mix(c, vec3(.13, .54, .68), smoothstep(.55, .60, t.g) * planes * .40);
      c = mix(c, vec3(.36, .56, .74), smoothstep(.56, .60, t.r) * planes * .42);
    }
    // Air lies over the last strip of sea and lifts it toward the sky, except for the line of the horizon.
    // The mesh ends at the far plane, where it meets the colour painted into the backdrop.
    c = mix(c, vec3(.55, .76, .88), .2 * smoothstep(.045, .008, V.y));
    c = mix(c, SEA_RIM, max(smoothstep(.05, .0, V.y) * .5, smoothstep(900., 3700., dist)));
  }

  if (paint.z > 0.) {
    // From close by every glint turns out to be a family of smaller ones.
    vec4 chips = fineCells(grain, .035, 1.2);
    c = mix(c, vec3(.933, .965, .933), paint.z * (1. - chips.x) * smoothstep(-.55, -.30, chips.y) * smoothstep(.6, 1.6, deep) * level * (1. - solid) * mix(.95, .6, afar));
  }
  c = mix(c, vec3(.953, .918, .824), line * .85);

  // Foam: what it shades below (lighter where the front rests on bare sand), then the cushion itself, blue-grey low down and cream on top.
  vec3 shadeTint = mix(vec3(.84, .79, .77), mix(vec3(.70, .72, .74), vec3(.62, .77, .84), smoothstep(.15, .7, d)), smoothstep(.0, .03, s.depth));
  c *= mix(vec3(1.), shadeTint, f.shadow);
  vec3 foam = mix(vec3(.788, .827, .918), vec3(.875, .902, .918), smoothstep(0., .35, f.thick));
  foam = mix(mix(foam, vec3(.973, .965, .949), smoothstep(.35, .70, f.thick)), vec3(.984, .976, .961), smoothstep(.70, 1., f.thick));
  // Thin veils are milk over sand: only a dense cushion is thick enough to show blue shade.
  c = mix(c, mix(vec3(.935, .925, .895), foam, smoothstep(.35, .8, f.cover)), f.cover);
  // Outside the still waterline the sand is only darkened.
  vec3 scene = textureLod(uSceneTex, gl_FragCoord.xy * uScreen.zw, 0.).rgb;
  o = vec4(mix(scene * mix(vec3(1.), vec3(.84, .79, .76), rim_), c, max(cover, max(f.cover, f.shadow))), 1.);
}`;

/** World offset (in core cells) of lattice coordinate a: uniform inside CORE, geometric outside. Same as in the vertex shader. */
const spread = (a) => Math.sign(a) * (Math.min(Math.abs(a), CORE) + (GROWTH ** Math.max(Math.abs(a) - CORE, 0) - 1) * REACH);

/** Square grid of integer cells from -HALF to HALF, indexed tile by tile so each tile can be drawn on its own. */
function lattice() {
  const side = 2 * HALF + 1, pos = new Int16Array(side * side * 2), index = new Uint32Array(4 * HALF * HALF * 6), tiles = [];
  let o = 0;
  for (let j = -HALF; j <= HALF; j++) for (let i = -HALF; i <= HALF; i++) (pos[o++] = i), (pos[o++] = j);
  o = 0;
  for (let tj = 0; tj < 2 * HALF; tj += TILE)
    for (let ti = 0; ti < 2 * HALF; ti += TILE) {
      tiles.push([ti, tj, ti + TILE, tj + TILE].map((v) => spread(v - HALF)));
      for (let j = tj; j < tj + TILE; j++)
        for (let i = ti; i < ti + TILE; i++) {
          const a = j * side + i, b = a + 1, c = a + side, d = c + 1;
          index[o++] = a; index[o++] = c; index[o++] = b;
          index[o++] = b; index[o++] = c; index[o++] = d;
        }
    }
  return { pos, index, tiles };
}

/** Whether a box of sea (x0, z0, x1, z1, height range y0..y1) can touch the picture: false when all its corners lie beyond one edge. */
function inView(m, x0, z0, x1, z1, y0, y1) {
  let left = 0, right = 0, below = 0, above = 0;
  for (let k = 0; k < 8; k++) {
    const x = k & 1 ? x1 : x0, z = k & 2 ? z1 : z0, y = k & 4 ? y1 : y0;
    const cx = m[0] * x + m[4] * y + m[8] * z + m[12], cy = m[1] * x + m[5] * y + m[9] * z + m[13], w = m[3] * x + m[7] * y + m[11] * z + m[15];
    if (cx < -w) left++;
    if (cx > w) right++;
    if (cy < -w) below++;
    if (cy > w) above++;
  }
  return left < 8 && right < 8 && below < 8 && above < 8;
}

export default function create(ctx) {
  const { gl, camera } = ctx;
  const { pos, index, tiles } = lattice();
  const mesh = new Mesh(gl, { attrs: [{ loc: 0, size: 2, data: pos, type: gl.SHORT }], index });
  const prog = ctx.program('water', VS, FS);
  const still = new Float32Array(4), perTile = TILE * TILE * 6;
  return {
    name: 'water',
    /** Runs with the composite target bound (scene colour already copied in, depth attached). */
    drawWater() {
      const { target, dist } = camera.pose, { fwd, viewProj } = camera;
      // Cells double with distance and the grid moves in whole cells: vertices stay put on the water.
      const cell = 2 ** Math.round(Math.log2(dist * 0.0085)), ahead = dist * 0.35;
      const snap = (v) => Math.round(v / cell) * cell;
      const x = snap(target[0] + fwd[0] * ahead), z = snap(target[2] + fwd[2] * ahead);
      const { scene, gbuffer } = ctx.targets, sea = ctx.params.tide;
      setState(gl, { cull: null });
      prog.use().set({
        uGrid: [x, z, cell],
        uSceneTex: scene.color[0],
        uSceneDepth: gbuffer.depth,
        uSceneInfo: gbuffer.color[1],
        uRippleWin: ctx.modules.ripples?.window || still,
      });
      gl.bindVertexArray(mesh.vao);
      // Neighbouring visible tiles share a draw call.
      for (let t = 0, from = -1; t <= tiles.length; t++) {
        const b = tiles[t], on = b && (ctx.generateAssets || inView(viewProj, x + b[0] * cell, z + b[1] * cell, x + b[2] * cell, z + b[3] * cell, sea - RISE, sea + RISE));
        if (on && from < 0) from = t;
        if (on || from < 0) continue;
        gl.drawElements(gl.TRIANGLES, (t - from) * perTile, mesh.indexType, from * perTile * 4);
        from = -1;
      }
      gl.bindVertexArray(null);
    },
  };
}
