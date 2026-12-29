// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, Mesh, setState } from '../core/gl.js';
import { clamp, lerp, rng, TAU } from '../core/math.js';
import { HERO } from '../world/hero.js';
import { pixelsPerMetre } from './beach.js';

// Schools of small silver fish. Every position is a function of time: fish follow closed routes with their own
// lag, lateral offset and slow drift. The CPU places them; the vertex shader bends the bodies.
// Each fish is one leaf-shaped brush mark on a strip that faces the viewer, with its shadow on the sand below.

// Side view in fish lengths: x along (0 nose .. 1 tail tips), y up. Half height of the body for t = x / TAIL.
const TAIL = 0.83;
const halfHeight = (t) => (0.098 * Math.sin(Math.PI * clamp(t * 0.95 + 0.02) ** 0.75) ** 0.95 + 0.005 + 0.008 * t) * Math.min(t / 0.09, 1) ** 0.5;
const FORK = [[0.77, 0.016], [0.85, 0.025], [0.92, 0.056], [1.035, 0.114], [0.992, 0.056], [0.955, 0.02], [0.94, 0]];
const FINS = [
  [...FORK, ...FORK.slice(0, -1).reverse().map(([x, y]) => [x, -y])],
  [[0.34, 0.085], [0.45, 0.127], [0.53, 0.074]],
  [[0.38, -0.085], [0.47, -0.116], [0.48, -0.08]],
  [[0.6, -0.055], [0.69, -0.078], [0.71, -0.03]],
];

/** Red: signed distance to the outline (1270 steps per length). Green: height within the body, belly to back. Covers 1.2 x 0.4 lengths. */
const DRAWING = { w: 384, h: 128 };
function drawing(gl) {
  const body = [];
  for (let i = 0; i <= 30; i++) body.push([(i / 30) * TAIL, halfHeight(i / 30)]);
  for (let i = 30; i > 0; i--) body.push([(i / 30) * TAIL, -halfHeight(i / 30)]);
  const distance = (poly, x, y) => {
    let d = 9, inside = false;
    poly.forEach(([ax, ay], i) => {
      const [bx, by] = poly[(i + 1) % poly.length], ex = bx - ax, ey = by - ay;
      const t = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey));
      d = Math.min(d, Math.hypot(x - ax - ex * t, y - ay - ey * t));
      if (ay > y !== by > y && x < ax + (ex * (y - ay)) / ey) inside = !inside;
    });
    return inside ? d : -d;
  };
  const data = new Uint8Array(DRAWING.w * DRAWING.h * 2);
  for (let j = 0, o = 0; j < DRAWING.h; j++)
    for (let i = 0; i < DRAWING.w; i++) {
      const x = ((i + 0.5) / DRAWING.w) * 1.2 - 0.1, y = ((j + 0.5) / DRAWING.h - 0.5) * 0.4;
      data[o++] = clamp(128 + 1270 * Math.max(...[body, ...FINS].map((p) => distance(p, x, y))), 0, 255);
      data[o++] = clamp(127.5 + (127.5 * y) / Math.max(halfHeight(clamp(x / TAIL)), 0.02), 0, 255);
    }
  return createTexture(gl, { ...DRAWING, format: 'rg8', data });
}

const VS_HEAD = /* glsl */ `
#include <world>
layout(location = 0) in vec2 aPos; // along and across the strip, 0..1
layout(location = 8) in vec4 iFish; // x, depth below the surface, z, heading
layout(location = 9) in vec4 iMove; // length, tail phase, tail swing, path curvature (1/m)
layout(location = 10) in vec2 iLook; // seed, presence
out vec2 vAt; // along, across in fish lengths
// Highest ground or rock around the fish, softened so it rises over boulders instead of jumping.
float floorBelow(vec2 p) {
  float s = 0.;
  for (int i = 0; i < 8; i++) {
    vec2 q = p + vec2(cos(float(i) * .785), sin(float(i) * .785)) * (i % 2 == 0 ? .28 : .6);
    s += max(textureLod(uHeightTex, worldUV(q), 0.).r, objectTop(q));
  }
  return s / 8.;
}
float room() { return uWave.x - floorBelow(iFish.xz); }
float depthIn(float room) { return min(iFish.y, max(room - .13, .5 * room)); }
float shownLength() { return iMove.x * (1. + .7 * uPaint.w); }
// Spine of the swimming fish, relative to its middle, in fish lengths on the water plane.
vec2 spineAt(float along) {
  vec2 fwd = vec2(cos(iFish.w), sin(iFish.w));
  float q = clamp(along, 0., 1.1), wave = sin(iMove.y - along * 4.6) * iMove.z * (.12 + q * q);
  return fwd * (.5 - along) + vec2(-fwd.y, fwd.x) * (wave + clamp(iMove.w * iMove.x, -.09, .09) * (q * q - .16));
}
vec2 headingAt(float along) { return normalize(spineAt(along - .06) - spineAt(along + .06)); }
`;

const DRAWN = /* glsl */ `
uniform sampler2D uDrawing;
vec2 drawnAt(vec2 at) { return (texture(uDrawing, vec2((at.x + .1) / 1.2, at.y / .4 + .5)).rg * 255. - vec2(128., 127.5)) / vec2(1270., 127.5); }
`;

const VS = /* glsl */ `
${VS_HEAD}
flat out vec2 vLook;
flat out float vBack; // which edge of the strip is the back: 0 lower, 1 upper, between while the fish turns over
void main() {
  float deep = room();
  vAt = vec2(aPos.x * 1.2 - .1, (aPos.y - .5) * .4);
  vec3 mid = vec3(iFish.x, uWave.x - depthIn(deep), iFish.z), toEye = uCamPos.xyz - mid;
  vec2 spine = spineAt(vAt.x), fwd = headingAt(vAt.x);
  vec3 p = mid + (vec3(spine.x, 0., spine.y) + normalize(cross(toEye, vec3(fwd.x, 0., fwd.y))) * vAt.y) * shownLength();
  vec3 across = normalize(cross(toEye, vec3(cos(iFish.w), 0., sin(iFish.w))));
  vBack = .5 + .5 * clamp(dot(across, vec3(uView[0][1], uView[1][1], uView[2][1])) * 3., -1., 1.);
  vLook = vec2(iLook.x, iLook.y * smoothstep(.12, .27, deep) * mix(1., .8, uPaint.w));
  gl_Position = vLook.y > .01 ? uViewProj * vec4(p, 1.) : vec4(2., 2., 2., 1.);
}`;

const FS = /* glsl */ `
#include <fractal>
#include <paint>
#include <gbuffer>
${DRAWN}
uniform bool uSolid;
in vec2 vAt;
flat in vec2 vLook;
flat in float vBack;
const vec3 GLEAM = vec3(.88, 1.03, 1.07), INK = vec3(.03, .31, .40);
// Blue-grey back, a pale silver flank with one soft streak below the middle, a cool belly. u: along, v: height within the body.
vec3 zones(float u, float v) {
  float soft = max(fwidth(v) * .5, .05), run = sat((u - .1) / .72), taper = sqrt(4. * run * (1. - run));
  vec3 c = mix(vec3(.72, .88, .94), vec3(.50, .65, .71), smoothstep(-soft, soft, v - .34));
  c = mix(c, GLEAM, smoothstep(soft, -soft, abs(v - .04) - .22 * taper) * step(.001, taper));
  c = mix(c, vec3(.50, .66, .73), smoothstep(soft, -soft, abs(v + .42) - .12 * taper) * step(.001, taper) * .85);
  return mix(c, vec3(.62, .78, .85), smoothstep(soft, -soft, v + .78));
}
// What the eye finds from closer by. y: height above the spine in fish lengths, px: fish lengths per pixel, k: strokes of the brush.
vec3 detail(vec3 c, float u, float y, float v, float px, float seed, vec4 k) {
  float skin = smoothstep(.21, .25, u) * smoothstep(.83, .77, u) * smoothstep(.98, .92, abs(v)), hold = smoothstep(.02, .006, px);
  // The flank breaks light like the inside of a shell.
  float hue = v * 2.2 + u * 3. + k.x * 1.6 + seed;
  c = mix(c, c * mix(vec3(1.10, .92, 1.), vec3(.88, 1.05, .97), smoothstep(-.25, .25, sin(hue * 2.4))), (.35 + .65 * hold) * .7 * smoothstep(.55, .3, abs(v + .1)));
  c *= 1. + .10 * k.y * hold;
  // Scales: rows that narrow with the body, each free edge an arc toward the tail, every second row half a scale on.
  vec2 q = vec2(u * 46., v * 5.);
  float row = floor(q.y), across = fract(q.y) - .5, at = q.x + .5 * mod(row, 2.) + across * across * 1.9, own = hash12(vec2(floor(at), row) + floor(seed));
  float along = fract(at), size = 1. / (46. * px), seen = skin * smoothstep(3.5, 9., size);
  float rim = smoothstep(1.4, .4, min(along, 1. - along) * size);
  c = mix(c, c * mix(vec3(.80, .86, .92), vec3(1.05), smoothstep(.1, .5, own + .3 * (.5 - along))), seen * .8);
  // The back: a sea-green gloss, crossed by darker, wavy bars.
  float back = smoothstep(.27, .37, v) * hold, bars = sin(u * 75. + 5. * k.x + 3. * v + seed);
  c = mix(c, c * mix(vec3(1.04, 1.12, 1.08), vec3(.74, .84, .94), smoothstep(-.2, .3, bars + 1.5 * k.y)), back * smoothstep(.12, .2, u) * smoothstep(.84, .76, u));
  c = mix(c, c * vec3(.60, .70, .78), rim * seen * .6);
  // Finer rays fan out on each scale.
  float ray = abs(fract(across * 7. + .5) - .5) / 7. * size;
  c = mix(c, c * .84, smoothstep(1.1, .3, ray) * smoothstep(.25, .6, along) * skin * smoothstep(16., 30., size) * .6);
  // One by one they turn to the sun and flash.
  float flash = smoothstep(.93, .97, sin(TAU * own + uTime * 1.9 + u * 5.)) * smoothstep(.05, .15, along) * smoothstep(1., .85, along);
  c = mix(c, vec3(1.02, 1.06, 1.06), flash * seen * smoothstep(-.75, -.5, v) * .9);
  // Lateral line: a row of small dashes that sinks a little behind the gill.
  float lateral = abs(v - .22 - .16 * exp(-9. * max(u - .2, 0.))) * .09 / px;
  c = mix(c, c * vec3(.55, .66, .74), smoothstep(1.1, .3, lateral) * skin * hold * step(.3, fract(q.x)) * .8);
  // Rays that spread through the fins.
  float tail = smoothstep(.83, .87, u), fin = max(tail, step(.99, abs(v)));
  float fan = mix(u * 60. - abs(y) * 45., y / max(u - .70, .05) * 26., step(.8, u));
  float slat = abs(fract(fan) - .5) / max(fwidth(fan), 1e-4);
  c = mix(c, vec3(.72, .86, .90), fin * hold * .7);
  return mix(c, c * vec3(.55, .66, .74), smoothstep(1.1, .2, slat) * fin * smoothstep(.5, .2, fwidth(fan)) * .8);
}
void main() {
  vec2 up = drawnAt(vAt), down = drawnAt(vAt * vec2(1., -1.));
  float px = length(vec2(dFdx(vAt.y), dFdy(vAt.y))); // fish lengths per pixel
  float nib = px * sqrt(max(uScreen.y / 882., 1.)); // on a finer picture the pen gets finer, but not by as much
  float u = vAt.x, seed = vLook.x * 37.;
  // The tail and its root (half a fiftieth of the length wide) never get thinner than the brush can draw.
  float d = mix(down.r, up.r, vBack) + clamp(.95 * nib - .02, 0., .02) * smoothstep(.62, .78, u);
  float press = mix(.85, 1.15, smoothstep(.35, .65, noiseAt(vec2(u * .5, sign(vAt.y) * .2) + seed, 1.).r));
  float line = .65 * nib * press * smoothstep(8., 22., 1. / px);
  vec4 strokes = dabsAt(vAt * vec2(1., 3.) + seed, .9) - .5;
  vec3 c = mix(zones(u, down.g), zones(u, up.g), vBack);
  c = mix(c, vec3(.56, .74, .81), smoothstep(.76, .84, u));
  float v = mix(down.g, up.g, vBack), y = vAt.y * (vBack * 2. - 1.);
  c = detail(c, u, y, v, px, seed, strokes) * vec3(.90, .92, .94);
  // Gill and eye shrink to a touch of the brush with distance; the breast fin is left out when there is no room to draw it.
  // Eye and fin belong to a flank, so a fish that shows its back has neither.
  float flank = smoothstep(.4, .8, abs(vBack * 2. - 1.)), near = smoothstep(.014, .008, px) * flank, mark = smoothstep(.045, .03, px);
  float gill = smoothstep(1.2, .3, abs(u - .205 + v * v * .05) / px) * smoothstep(.75, .5, abs(v + .1));
  vec2 g = vec2(u - .285 - y * .5, y + .034);
  float breast = length(g * vec2(1., 3.8)) - .052;
  c = mix(c, vec3(.70, .82, .87) * (1. - .22 * smoothstep(1., .2, abs(fract(g.y * 170.) - .5) / (170. * px)) * smoothstep(.0035, .0015, px)), smoothstep(px, -px, breast) * near * .8);
  c = mix(c, INK, max(gill * .36 * mark, smoothstep(1.1, .3, abs(breast) / px) * .35 * smoothstep(.2, .26, u) * near));
  // The eye: dark rim, pale ring, pupil, a spark.
  float eye = length(vec2(u - .092, y - .012));
  c = mix(c, vec3(.42, .52, .60), smoothstep(px, -px, eye - .0185) * near);
  c = mix(c, vec3(.98, 1., .93), smoothstep(px, -px, eye - .0155) * near);
  c = mix(c, INK, smoothstep(px, -px, eye - max(.0092, .5 * px)) * mark * flank);
  c = mix(c, vec3(1.05), smoothstep(px, -px, length(vec2(u - .088, y - .0155)) - .003) * near);
  c = mix(c, vec3(.95, 1., 1.02), uPaint.w); // a single pale stroke from far away
  c = mix(INK, c, smoothstep(.1, 1.3, d / nib + 1.5 * uPaint.w));
  float inside = d + line, a = smoothstep(-.5 * px, .5 * px, inside) * vLook.y;
  // Whatever the mark covers whole writes depth, so its border runs inside the contour. The water reads one depth per pixel
  // but blends colours: the ink holds little red, or the sand that mixes in would turn it brown.
  bool solid = inside > .95 * nib && vLook.y > .96;
  if (solid != uSolid || a < .01) discard;
  // Facing away from the sun keeps the net of light, which belongs on the sand, off the fish.
  writeSurface(sunTint(c, 1.), -uSun.xyz, 0., 0.);
  // The soft rim lies at the depth of the ground and keeps its normal too.
  if (!solid) {
    oColor.a = a;
    oInfo.a = 0.;
  }
}`;

const SHADOW_VS = /* glsl */ `
${VS_HEAD}
flat out vec2 vShade; // strength, softness
flat out float vDeep; // the water veils deep shadows, so they are painted darker
void main() {
  float deep = room(), high = max(deep - depthIn(deep), 0.);
  vAt = vec2(aPos.x * 1.2 - .1, (aPos.y - .5) * .4);
  vec2 fwd = headingAt(vAt.x), p = iFish.xz + (spineAt(vAt.x) + vec2(fwd.y, -fwd.x) * vAt.y) * shownLength();
  // Kept a body length away from the fish to the lower right, whatever the depth: a second school beside the first.
  // Most of the way that the view adds over deep sand is taken back.
  vec3 toEye = uCamPos.xyz - vec3(iFish.x, uWave.x, iFish.z);
  p -= uSun.xz / max(uSun.y, .35) * .62 + toEye.xz / max(toEye.y, length(toEye.xz)) * max(high - .35, 0.);
  vDeep = smoothstep(.4, 1.2, deep);
  vShade = vec2(iLook.y * smoothstep(.12, .27, deep) * mix(1., .35, smoothstep(.8, 3.2, high)) * (1. - uPaint.w), .018 + .03 * smoothstep(.3, 2., high));
  gl_Position = vShade.x > .01 ? uViewProj * vec4(p.x, heightAt(p) + .02, p.y, 1.) : vec4(2., 2., 2., 1.);
}`;

const SHADOW_FS = /* glsl */ `
#include <gbuffer>
${DRAWN}
in vec2 vAt;
flat in vec2 vShade;
flat in float vDeep;
void main() {
  float a = smoothstep(-vShade.y, vShade.y, drawnAt(vAt).r + .007) * vShade.x;
  oColor = vec4(mix(vec3(1.), mix(vec3(.29, .66, .78), vec3(.05, .26, .46), vDeep), a), 1.);
  oInfo = vec4(1.);
}`;

const STEPS = 256; // samples per closed route
const SQUEEZE = 2.2; // schools narrow in bends, so inner fish keep swimming forward and outer ones need not race

/** Closed smooth route through `pts` [[x, z], ...], resampled at equal distances. */
class Route {
  constructor(pts) {
    const n = pts.length, dense = [];
    for (let i = 0; i < n; i++)
      for (let k = 0; k < 32; k++) {
        const t = k / 32, p = (j, c) => pts[(i + j + n) % n][c];
        dense.push([0, 1].map((c) => 0.5 * (2 * p(0, c) + (p(1, c) - p(-1, c)) * t + (2 * p(-1, c) - 5 * p(0, c) + 4 * p(1, c) - p(2, c)) * t * t + (3 * p(0, c) - p(-1, c) - 3 * p(1, c) + p(2, c)) * t ** 3)));
      }
    dense.push(dense[0]);
    const at = [0];
    for (let i = 1; i < dense.length; i++) at.push(at[i - 1] + Math.hypot(dense[i][0] - dense[i - 1][0], dense[i][1] - dense[i - 1][1]));
    this.length = at[at.length - 1];
    this.xz = new Float32Array(STEPS * 2);
    for (let i = 0, j = 0; i < STEPS; i++) {
      const d = (i / STEPS) * this.length;
      while (at[j + 1] < d) j++;
      const k = (d - at[j]) / (at[j + 1] - at[j]);
      for (const c of [0, 1]) this.xz[i * 2 + c] = lerp(dense[j][c], dense[j + 1][c], k);
    }
    // Round off tight corners: a few binomial passes, about 0.3 m wide.
    const near = (i) => ((i + STEPS) % STEPS) * 2;
    for (let pass = 0; pass < 20; pass++) {
      const old = this.xz.slice();
      for (let i = 0; i < STEPS; i++) for (const c of [0, 1]) this.xz[i * 2 + c] = (old[near(i - 1) + c] + 2 * old[i * 2 + c] + old[near(i + 1) + c]) / 4;
    }
    this.bend = new Float32Array(STEPS); // curvature averaged over about a metre (1/m)
    const reach = Math.max(2, Math.round((0.6 * STEPS) / this.length)), { xz } = this;
    for (let i = 0; i < STEPS; i++) {
      let sum = 0;
      for (let w = -reach; w <= reach; w++) {
        const a = near(i + w - reach), b = near(i + w), c = near(i + w + reach);
        const ux = xz[b] - xz[a], uz = xz[b + 1] - xz[a + 1], vx = xz[c] - xz[b], vz = xz[c + 1] - xz[b + 1];
        sum += Math.abs(Math.atan2(ux * vz - uz * vx, ux * vx + uz * vz)) / (Math.hypot(ux, uz) || 1);
      }
      this.bend[i] = sum / (2 * reach + 1);
    }
  }

  bendAt(s) {
    const f = (((s / this.length) % 1) + 1) % 1 * STEPS, i = Math.floor(f) % STEPS;
    return lerp(this.bend[i], this.bend[(i + 1) % STEPS], f - Math.floor(f));
  }

  /** Point `s` metres along, `side` metres to the right of travel, written to out[o], out[o + 1]. */
  point(s, side, out, o) {
    const { xz } = this, f = (((s / this.length) % 1) + 1) % 1 * STEPS, i = Math.floor(f) % STEPS, k = f - Math.floor(f);
    const a = ((i + STEPS - 1) % STEPS) * 2, b = i * 2, c = ((i + 1) % STEPS) * 2, d = ((i + 2) % STEPS) * 2;
    const tx = lerp(xz[c] - xz[a], xz[d] - xz[b], k), tz = lerp(xz[c + 1] - xz[a + 1], xz[d + 1] - xz[b + 1], k), l = Math.hypot(tx, tz) || 1;
    side /= 1 + SQUEEZE * Math.abs(side) * lerp(this.bend[i], this.bend[(i + 1) % STEPS], k);
    out[o] = lerp(xz[b], xz[c], k) - (tz / l) * side;
    out[o + 1] = lerp(xz[b + 1], xz[c + 1], k) + (tx / l) * side;
  }

  /** The [s, side] that `point` maps to (x, z). */
  locate(x, z) {
    const { xz } = this, p = [0, 0];
    let best = 1e9, s = 0;
    for (let i = 0; i < STEPS; i++) {
      const d = Math.hypot(xz[i * 2] - x, xz[i * 2 + 1] - z);
      if (d < best) (best = d), (s = (i / STEPS) * this.length);
    }
    for (let step = this.length / STEPS; step > 1e-4; step /= 2)
      for (const t of [s - step, s + step]) {
        this.point(t, 0, p, 0);
        const d = Math.hypot(p[0] - x, p[1] - z);
        if (d < best) (best = d), (s = t);
      }
    const q = [0, 0];
    this.point(s, 0, p, 0);
    this.point(s, 1e-3, q, 0);
    const side = ((x - p[0]) * (q[0] - p[0]) + (z - p[1]) * (q[1] - p[1])) / Math.hypot(q[0] - p[0], q[1] - p[1]);
    return [s, side / Math.max(1 - SQUEEZE * Math.abs(side) * this.bendAt(s), 0.3)];
  }
}

// The painted schools: [first, last] entry of HERO.fish and the loop each group swims.
const HERO_ROUTES = [
  { fish: [0, 6], loop: [[60, -20.45], [60.75, -19.95], [61.7, -19.6], [63, -19.2], [64.5, -19.4], [66, -20.4], [67.7, -21.7], [69, -23.4], [68.4, -25.3], [66.2, -26], [64.2, -25], [63.4, -23.2], [62.9, -21.6], [61.8, -20.95], [60.6, -20.95]] },
  { fish: [6, 12], loop: [[65.6, -21.4], [64.3, -20.75], [63, -20], [61.9, -19.1], [61.5, -18], [62.1, -17.1], [63.4, -17.2], [64.4, -18.3], [65.6, -19.6], [67.1, -20.9], [68.2, -22.6], [67.6, -23.7], [66.5, -22.5]] },
  { fish: [12, 26], loop: [[69.6, -16.9], [68.5, -16.4], [67.4, -16.05], [66.3, -16.05], [65.2, -15.95], [64.2, -16.05], [63.4, -16.6], [62.9, -17.5], [63.1, -18.6], [64, -19.6], [65.3, -20.4], [67, -21], [68.8, -21.5], [70.6, -21], [71.3, -19.6], [70.8, -17.9]] },
];
const HERO_DEPTH = 0.35, HERO_TIME = 6;
const SCHOOLS = 10;
const SEGMENTS = 10; // of the strip a fish is painted on
const APART = 0.42; // metres between neighbours
const SHADOW = [0.24, 0.55]; // where a fish's shadow seems to lie, in metres from the fish, for the usual view from the south

export default function create(ctx) {
  const { gl, terrain, params } = ctx;
  const FLOATS = { 8: 4, 9: 4, 10: 2 };
  const strip = [], index = [];
  for (let i = 0; i <= SEGMENTS; i++) strip.push(i / SEGMENTS, 0, i / SEGMENTS, 1);
  for (let i = 0; i < SEGMENTS * 2; i += 2) index.push(i, i + 1, i + 2, i + 1, i + 3, i + 2);
  const mesh = new Mesh(gl, {
    attrs: [{ loc: 0, size: 2, data: new Float32Array(strip) }, ...Object.entries(FLOATS).map(([loc, size]) => ({ loc: +loc, size, data: new Float32Array(0), divisor: 1, dynamic: true }))],
    index: new Uint16Array(index),
  });
  const paint = ctx.program('fish', VS, FS), cast = ctx.program('fish-shadow', SHADOW_VS, SHADOW_FS);
  const uDrawing = drawing(gl);

  let schools = [], count = 0, seed = null, stale = true, rocks = '';
  const data = { 8: null, 9: null, 10: null };
  const p = new Float32Array(6);

  /** Individual habits; `s`, `side` place the fish on its route. */
  const habits = (rand, s, side, length, depth) => ({
    s, side, length, depth, seed: rand(), slip: 0, sway0: 0,
    a: rand() * TAU, b: rand() * TAU, c: rand() * TAU, fa: 0.25 + 0.25 * rand(), fb: 0.8 + 0.6 * rand(), fc: 0.22 + 0.2 * rand(),
  });

  /** Metres swum at time t: cruising with slow surges and an occasional burst. Always forward. */
  const swum = (g, t) => g.speed * (t + 0.48 * Math.sin(t * 0.52 + g.phase) + 0.16 * Math.sin(t * 1.13 + g.phase * 2.3) + 0.05 * Math.sin(t * 2.6 + g.phase * 0.7));
  const drift = (f, t) => 0.12 * Math.sin(t * f.fa + f.a) + 0.025 * Math.sin(t * f.fb + f.b);
  const sway = (f, t) => 0.13 * Math.sin(t * f.fc + f.c) + 0.03 * Math.sin(t * f.fb + f.a);
  /** Fixes the drift so that the fish is exactly at (s, side) at time g.t0. */
  const anchor = (g, f) => {
    f.s -= swum(g, g.t0) + drift(f, g.t0);
    f.sway0 = sway(f, g.t0);
    return f;
  };
  // Every fish is placed just before, at and just after the current moment; heading and turn follow from that.
  const LOOK = 0.3, along = [0, 0, 0];
  let breathe = 1;
  function advance(g, t) {
    for (let i = 0; i < 3; i++) along[i] = swum(g, t + (i - 1) * LOOK);
    breathe = 0.72 + 0.28 * Math.cos((t - g.t0) * 0.21);
  }
  function locate(g, f, t) {
    for (let i = 0; i < 3; i++) {
      const at = t + (i - 1) * LOOK;
      g.route.point(f.s + along[i] + drift(f, at), f.side * breathe + sway(f, at) - f.sway0, p, i * 2);
    }
    return Math.atan2(p[5] - p[1], p[4] - p[0]);
  }

  function heroSchools() {
    const rand = rng(77);
    return HERO_ROUTES.map(({ fish: [from, to], loop }, k) => {
      const g = { route: new Route(loop), speed: 0.55, phase: [2.6, 0.4, 5.1][k], t0: HERO_TIME, shown: 1, fixed: true };
      advance(g, HERO_TIME);
      g.fish = HERO.fish.slice(from, to).map(([x, z, heading]) => {
        const length = (k === 2 ? 0.5 : 0.44) * (0.94 + 0.12 * rand());
        const f = anchor(g, habits(rand, ...g.route.locate(x, z), length, HERO_DEPTH));
        const off = heading - locate(g, f, HERO_TIME);
        f.slip = Math.atan2(Math.sin(off), Math.cos(off));
        return f;
      });
      return g;
    });
  }

  const swimmable = (x, z) => {
    const d = params.tide - terrain.heightAt(x, z);
    return d > 0.75 && d < 4.4;
  };
  // Boulders that nearly reach the surface: [x, z, radius to keep].
  let boulders = [];
  const ROCKS = ['rock', 'stack', 'slab'];
  const findBoulders = () =>
    ROCKS.flatMap((type) => ctx.scatter.items[type])
      .filter((i) => !i.hidden && i.scale > 0.8 && i.y < params.tide && i.y + i.scale * 0.5 > params.tide - 0.6)
      .map((i) => [i.x, i.z, i.scale * 0.5 + 0.6]);
  const open = (x, z) => swimmable(x, z) && !boulders.some((b) => Math.hypot(b[0] - x, b[1] - z) < b[2]);
  const clear = ({ xz }) => {
    for (let i = 0; i < STEPS * 2; i += 16) if (!open(xz[i], xz[i + 1])) return false;
    return true;
  };

  /** Finds a loop along the depth contours for school `g`, away from the others; null when the sea has no room. */
  function plan(g) {
    const rand = rng(g.id * 7919 + terrain.seed * 13 + 1);
    for (let tries = 0; tries < 1000; tries++) {
      const x = (rand() - 0.5) * 210, z = (rand() - 0.5) * 190, bend = rand() * TAU, wide = 2 + 1.8 * rand(), long = 5 + 6 * rand();
      if (!open(x, z)) continue;
      const apart = tries < 600 ? 20 : 9, turn = g.id % 2 ? TAU : -TAU;
      if (terrain.seed === 1 && Math.hypot(x - HERO.target[0], z - HERO.target[1]) < 22) continue;
      if (schools.some((o) => o !== g && o.at && Math.hypot(o.at[0] - x, o.at[1] - z) < apart)) continue;
      const [nx, , nz] = terrain.normalAt(x, z, 2), l = Math.hypot(nx, nz), pts = [];
      // Downhill; level sea floor has no such direction, so any will do.
      const dx = l > 1e-5 ? nx / l : 1, dz = l > 1e-5 ? nz / l : 0;
      for (let i = 0; i < 10; i++) {
        const a = (i / 10) * turn, r = 1 + 0.22 * Math.sin(a * 2 + bend) + 0.12 * Math.sin(a * 3 + bend * 2);
        const u = Math.cos(a) * long * r, v = Math.sin(a) * wide * r;
        pts.push([x - dz * u + dx * v, z + dx * u + dz * v]);
      }
      // Building a route is the expensive part: corners and midpoints weed out nearly every bad loop first.
      if (!pts.every(([ax, az], i) => open(ax, az) && open((ax + pts[(i + 1) % 10][0]) / 2, (az + pts[(i + 1) % 10][1]) / 2))) continue;
      const route = new Route(pts);
      if (!clear(route)) continue;
      g.at = [x, z];
      return route;
    }
    g.at = null;
    return null;
  }

  function wildSchool(id) {
    const rand = rng(id * 977 + 3), g = { id, speed: 0.4 + 0.2 * rand(), phase: rand() * TAU, t0: 0, shown: 0, route: null, at: null };
    const n = 11 + Math.floor(rand() * 10), size = 0.36 + 0.16 * rand();
    g.fish = Array.from({ length: n }, (_, i) => anchor(g, habits(rand, -(i * 0.34 + 0.5 * rand()), (rand() - 0.5) * 1.7 * Math.sin(((i + 1) / (n + 1)) * Math.PI) ** 0.5, size * (0.88 + 0.24 * rand()), 0.28 + 0.24 * rand())));
    return g;
  }

  function populate() {
    schools = terrain.seed === 1 ? heroSchools() : [];
    for (let i = 0; i < SCHOOLS; i++) schools.push(wildSchool(i));
    if (globalThis.swimSchool) {
      for (const g of schools) g.habits = new Float64Array(g.fish.flatMap(f => [
        f.s, f.side, f.length, f.depth, f.seed, f.slip, f.sway0, f.a, f.b, f.c, f.fa, f.fb, f.fc,
      ]));
    }
    const all = schools.reduce((n, g) => n + g.fish.length, 0);
    for (const loc in data) data[loc] = new Float32Array(all * FLOATS[loc]);
  }

  /** A school whose route was built over fades away, then gathers again on a new one. */
  function settle(dt) {
    if (stale) boulders = findBoulders();
    let planned = false;
    for (const g of schools) {
      if (g.fixed) continue;
      if (stale) {
        g.blocked = !g.route || !clear(g.route);
        g.search = g.blocked;
      }
      if (g.blocked) {
        g.shown = dt > 0 ? Math.max(g.shown - dt * 0.8, 0) : 0;
        // One search per frame keeps sculpting smooth; stills need them all at once.
        if (g.shown === 0 && g.search && !(planned && dt > 0)) {
          planned = true;
          g.search = false;
          g.route = plan(g);
          g.blocked = !g.route;
          if (dt === 0 && g.route) g.shown = 1;
        }
      } else g.shown = dt > 0 ? Math.min(g.shown + dt * 0.5, 1) : 1;
    }
    stale = false;
  }

  /** Eases fish apart that come too close, or that cover a neighbour's shadow; evenly, without a jump when two cross. */
  function spread(place, n) {
    for (let pass = 0; pass < 3; pass++)
      for (let i = 0; i < n; i++)
        for (let j = i + 1; j < n; j++) {
          const dx = place[j * 4] - place[i * 4], dz = place[j * 4 + 2] - place[i * 4 + 2];
          if (Math.abs(dx) > 1 || Math.abs(dz) > 1) continue;
          for (let k = -1; k < 2; k++) {
            const x = dx - k * SHADOW[0], z = dz - k * SHADOW[1], d = Math.hypot(x, z), free = k ? 0.32 : APART;
            if (d >= free) continue;
            const push = ((k ? 0.25 : 0.5) * (free - d)) / (d + 0.03);
            place[i * 4] -= x * push;
            place[i * 4 + 2] -= z * push;
            place[j * 4] += x * push;
            place[j * 4 + 2] += z * push;
          }
        }
  }

  /** Places every fish at time t and uploads those in view. */
  function swim(t) {
    const place = data[8], move = data[9], face = data[10];
    let n = 0;
    for (const g of schools) {
      if (g.shown === 0) continue;
      if (g.habits) {
        globalThis.swimSchool(t, g.route.length, g.speed, g.phase, g.t0, g.shown, +!!g.fixed, n,
          g.route.xz.buffer, g.route.bend.buffer, g.habits.buffer, place.buffer, move.buffer, face.buffer);
        n += g.fish.length;
        continue;
      }
      advance(g, t);
      const slipping = g.fixed ? Math.exp(-(((t - HERO_TIME) / 1.6) ** 2)) : 0;
      for (const f of g.fish) {
        const heading = locate(g, f, t);
        const ax = p[2] - p[0], az = p[3] - p[1], bx = p[4] - p[2], bz = p[5] - p[3], l = Math.hypot(ax, az) + Math.hypot(bx, bz);
        const speed = l / (2 * LOOK), turn = Math.atan2(ax * bz - az * bx, ax * bx + az * bz) / Math.max(l * 0.5, 0.08);
        place.set([p[2], f.depth, p[3], heading + f.slip * slipping], n * 4);
        move.set([f.length, (t * 3.2 + (along[1] + drift(f, t)) * 11 + f.a) % TAU, 0.02 + 0.03 * clamp(speed), clamp(turn, -1.6, 1.6)], n * 4);
        face.set([f.seed, g.shown], n * 2);
        n++;
      }
    }
    if (globalThis.separateFish) globalThis.separateFish(n, place.buffer);
    else spread(place, n);
    count = 0;
    for (let i = 0; i < n; i++) {
      // The radius takes in the shadow.
      if (!ctx.generateAssets && !pixelsPerMetre(ctx, place[i * 4], params.tide - place[i * 4 + 1], place[i * 4 + 2], 1.6)) continue;
      if (i > count) for (const loc in data) data[loc].copyWithin(count * FLOATS[loc], i * FLOATS[loc], (i + 1) * FLOATS[loc]);
      count++;
    }
    if (count) for (const loc in data) mesh.update(+loc, data[loc].subarray(0, count * FLOATS[loc]));
  }

  terrain.onChange(({ height }) => (stale ||= height));
  params.on((key) => (stale ||= key === 'tide'));

  return {
    name: 'fish',
    update(dt) {
      if (terrain.seed !== seed) {
        seed = terrain.seed;
        stale = true;
        populate();
      }
      const now = ROCKS.map((type) => ctx.scatter.version[type]).join();
      stale ||= now !== rocks;
      rocks = now;
      settle(dt);
      swim(ctx.time);
    },
    drawOpaque() {
      if (!count) return;
      setState(gl, { write: false, blend: 'mul', offset: [-2, -40] });
      cast.use().set({ uDrawing });
      mesh.draw(count);
      setState(gl);
      paint.use().set({ uDrawing, uSolid: 1 });
      mesh.draw(count);
      // Soft edges and fading fish: coverage travels in alpha, so the ink channel underneath must keep its value.
      setState(gl, { blend: 'alpha', write: false });
      gl.colorMask(true, true, true, false);
      paint.set({ uSolid: 0 });
      mesh.draw(count);
      gl.colorMask(true, true, true, true);
    },
  };
}
