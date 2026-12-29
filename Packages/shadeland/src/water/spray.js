// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { Mesh, setState } from '../core/gl.js';
import { clamp, hash2, smoothstep } from '../core/math.js';

// Splashes on cliffs and rocks, and droplets off the breaking roll. Nothing is simulated: the CPU only
// lists where water can burst, and the shaders derive every shape from uTime and the swash timing.
const MAX_BURSTS = 400;
const MAX_ROLLS = 220;
const PLUMES = 2;
const DROPS = 45;
const ROLL_DROPS = 7;
const ROW = 9; // metres of cliff that one wave strikes as a whole: one tall splash, the rest low
const SLICE_MS = 0.8; // CPU time per frame for re-listing emitters while the island is being sculpted
const ROCKS = { rock: { radius: 0.47, height: 0.6 }, stack: { radius: 0.38, height: 1 } }; // relative to item.scale

const SUNWARD = 'const vec2 SUNWARD = vec2(-.55, .83);'; // on the picture, where every painted light comes from

const BURST = /* glsl */ `
#include <crest>
uniform sampler2D uRockTex; // r distance to rocks standing in the water (m), a their size 0..1
layout(location = 0) in vec3 aPos;     // corner in [-1,1], particle number
layout(location = 8) in vec4 iPlace;   // x, z, outward direction
layout(location = 9) in vec2 iBody;    // splash height of a strong average wave (m), seed
layout(location = 10) in vec3 iGroup;  // place in a row of neighbours along the contact line, their number, seed of the row
const vec4 GONE = vec4(0., 0., 2., 1.);
struct Burst { float age, height, apex, wave; vec2 foot; }; // seconds since the crest hit, metres, seconds to full height, wave number, where rock and water meet
// How long before it reaches the waterline (periods, < 0) the foam front of a wave passes a point off metres out to sea.
// Stacks hold it back by bend metres.
float passing(float off, float run, float bend) {
  float hi = 0., lo = -(off + bend) / (uWave.y * CREST_PACE) - .15;
  for (int i = 0; i < 6; i++) {
    float mid = (lo + hi) * .5;
    if (frontAt(mid, run) + bend * smoothstep(-.03, -.15, mid) > off) lo = mid; else hi = mid;
  }
  return hi;
}
// Height of rock or ground above the sea.
float topAt(vec2 p) { return max(objectTop(p), textureLod(uHeightTex, worldUV(p), 0.).r) - uWave.x; }
bool inRock(vec2 p) { return topAt(p) > .05; }
// Moves p along n to where rock and water meet, at most out_ metres seaward or in_ metres inland.
// False where nothing stands out of the water there: open sea, a stone awash, a flat beach.
bool toContact(inout vec2 p, vec2 n, float out_, float in_) {
  bool inside = inRock(p), found = false;
  vec2 stride = n * (inside ? out_ : -in_) / 8.;
  for (int i = 0; i < 8 && !found; i++) {
    p += stride;
    found = inRock(p) != inside;
  }
  for (int i = 0; i < 4; i++) {
    stride *= .5;
    p += inRock(p) == inside ? stride : -stride;
  }
  return found && max(topAt(p - n * .3), topAt(p - n * .7)) > .3;
}
// The crest that last hit this emitter. In each row one neighbour takes the blow and throws the tall fan;
// the splash then runs along the contact line to both sides, much lower.
Burst burstAt() {
  vec2 p = iPlace.xy, n = iPlace.zw;
  vec4 shore = shoreAt(p), rock = textureLod(uRockTex, worldUV(p), 0.);
  // The full height of the roll strikes about half a metre behind its first lobes.
  float offshore = max(mix(shore.r, shore.g, smoothstep(1.5, 5., shore.r)) - .6, 0.);
  float ph = wavePhase(p) - passing(offshore, uWave.z * shore.b / max(shore.a, .05), 1.6 * rock.a * exp(-rock.r * .7)), k = floor(ph);
  vec2 draw = hash22(vec2(k, iGroup.z * 91.));
  float away = abs(iGroup.x - floor((draw.x + draw.y) * .5 * iGroup.y)), power = crestPower(k, p, shore.b);
  Burst b = Burst((ph - k) * uWave.y - .12 * min(away, 3.), 0., 1., k, p);
  if (power < .22 || b.age <= 0. || !toContact(b.foot, n, 5., 1.5)) return b;
  // No splash outgrows the rock it breaks on.
  float stands = max(topAt(b.foot - n * .7), max(topAt(b.foot - n * 1.6), topAt(b.foot - n * 3.)));
  b.height = min(iBody.x, .25 + .25 * stands) * mix(.7, 1., power) * pow(uWave.w / .42, .8)
    * (away < .5 ? 1. : mix(.35, .65, hash12(vec2(k, iBody.y * 57.))));
  b.apex = .45 + .1 * sqrt(b.height);
  return b;
}
float surfaceAt(vec2 p) {
  float ground = heightAt(p);
  Swash s = swashAt(p, ground);
  return max(s.level + crestLift(s, s.shore.b) * smoothstep(0., .25, s.depth), min(ground, uWave.x + .3));
}
// Projects p with the depth of a point bias metres nearer, so ledges and ripples do not slice the billboards.
vec4 clipToward(vec3 p, float bias) {
  vec4 c = uViewProj * vec4(p, 1.), near = uViewProj * vec4(p - uCamFwd.xyz * bias, 1.);
  c.z = near.z / near.w * c.w;
  return c;
}
float pixelsPerMetre(vec3 p) { return uScreen.y * .5 / (uCamFwd.w * max(dot(p - uCamPos.xyz, uCamFwd.xyz), .01)); }
`;

const PLUME_VS = /* glsl */ `
${BURST}
const int STEPS = 5;
out vec3 vP;
flat out vec4 vFan; // seed, age over time to full height, sideways lean, height (m)
struct Reach { vec2 half_, end; float steps; };
// Follows the contact line from start in up to STEPS strides. Past a gap it goes one stride straight on and ends.
// half_: where one even bend through all the points is midway (Simpson's rule backwards, no array needed).
Reach follow(vec2 start, vec2 stride, vec2 n) {
  vec2 p = start, sum = vec2(0);
  float steps = 0.;
  bool on = true;
  for (int i = 0; i < STEPS && on; i++) {
    vec2 next = p + stride, met = next;
    on = toContact(met, n, .8, .6);
    if (on) next = met;
    sum += (p + next) * .5;
    p = next;
    steps++;
  }
  return Reach((6. * sum / steps - start - p) * .25, p, steps);
}
void main() {
  float i = aPos.z;
  vec2 n = iPlace.zw;
  Burst b = burstAt();
  float tall = b.height * (i < .5 ? 1. : .6), t = (b.age - i * .16) / b.apex;
  vec3 h = hash32(vec2(b.wave + i * 17., iBody.y * 63.));
  gl_Position = GONE;
  if (tall < .12 || t <= 0. || t >= 2.2) return;
  vec3 right = normalize(cross(uCamFwd.xyz, vec3(0, 1, 0))), camUp = cross(right, uCamFwd.xyz);
  vec3 up = normalize(mix(vec3(0, 1, 0), camUp, smoothstep(.35, .9, -uCamFwd.y)) + vec3(n.x, 0., n.y) * .3);
  // A curved sheet standing on the contact line. It follows the line step by step to both sides and ends at the first gap,
  // so it never reaches out over open water.
  vec2 side = vec2(-n.y, n.x), middle = b.foot + side * (h.y - .5) * 1.2 * i;
  if (i > .5 && !toContact(middle, n, .8, .6)) return;
  side *= dot(side, right.xz) < 0. ? -1. : 1.;
  vec2 stride = side * min(1.3 * tall, 1.5) / float(STEPS) * (aPos.x < 0. ? -1. : 1.);
  Reach line = follow(middle, stride, n), other = follow(middle, -stride, n);
  tall *= mix(.3, 1., (line.steps + other.steps) / float(2 * STEPS)); // a short stretch of rock throws a low fan, not a spike
  vP.y = mix(-.45 / tall, 1.26, aPos.y * .5 + .5);
  vFan = vec4(h.z * 7. + iBody.y, t, (h.x - .5) * .3, tall);
  // One bend through the start, the middle and the end: a notch in the rock must not fold the sheet.
  float u = abs(aPos.x);
  vec2 foot = middle * (1. - u) * (1. - 2. * u) + line.half_ * 4. * u * (1. - u) + line.end * u * (2. * u - 1.);
  // It thins out around a corner of the rock and where it would be seen edge-on, before it could look folded.
  vec2 way = middle * (4. * u - 3.) + line.half_ * (4. - 8. * u) + line.end * (4. * u - 1.);
  way /= max(length(way), 1e-3);
  vP.z = max(u, max(smoothstep(.85, .5, dot(way, normalize(stride))), smoothstep(.45, .2, abs(dot(way, right.xz)))));
  // The fan opens toward both sides of the picture on its way up, so it does not vanish when seen along the coast.
  vec2 xz = foot + n * (.08 + .2 * i) + right.xz * aPos.x * .3 * tall * sat(vP.y);
  vP.x = dot(xz - middle, right.xz) / tall; // measured on the picture, so a crooked contact line does not distort the pattern
  gl_Position = clipToward(vec3(xz.x, surfaceAt(foot), xz.y) + up * vP.y * tall, .45);
}`;

const PLUME_FS = /* glsl */ `
#include <fractal>
${SUNWARD}
in vec3 vP;           // xy: in units of the splash height, water line at 0; z: 0 in the middle of the sheet, 1 at its ends
flat in vec4 vFan;
out vec4 o;
// Depth inside the untorn water (m, < 0 outside): tongues of uneven height on a broad body.
// q: where this bit of water is at the highest moment, in splash heights, x measured between the rays of the fan.
float tongues(vec2 q) {
  float s = vFan.x;
  vec4 n = textureLod(uNoiseTex, vec2(q.x * .5 + s, s * .37 + q.y * .04), 0.);
  float rise = max(n.r - .4, 0.) * 3.2, tip = textureLod(uNoiseTex, vec2(q.x * .95 - s, s * .61), 0.).g;
  float height = (.38 + min(rise, 1.) * (.3 + .4 * smoothstep(.35, .7, tip))) * sat(1.1 - q.x * q.x * 1.4) * sat(4. - 4. * vP.z * vP.z) - .06;
  return (height - q.y) * vFan.w * .5;
}
// Draws the edge out into fingers, and those into finer ones, along the rays of the fan. Calm stretches stay smooth.
float fingers(Patch s, vec2 p, float d) {
  float size = .5;
  for (int i = 0; i < 4; i++) {
    float seen = smoothstep(4., 12., size / s.px);
    if (seen <= 0.) break;
    vec2 k = vec2(1.5, .5) / (size * 8.);
    vec4 n = textureGrad(uNoiseTex, p * k + vFan.x + float(i) * .37, s.dx * k, s.dy * k);
    float pull = (n.r - .5) * size * (i == 0 ? 1.4 : 2.4 * smoothstep(.4, .6, n.g)) * seen;
    d += min(pull, pull * sat(1. + d / size * 2.)); // nothing grows out of thin air
    size *= .32;
  }
  return d;
}
// Depth inside the threads of water that is thrown apart (m, < 0 in the holes): threads inside threads along the flight.
// open: 0 a closed body, 1 half of it holes.
float threads(Patch s, vec2 p, float open) {
  float size = .4, sum = 0.;
  for (int i = 0; i < 4; i++) {
    float seen = i == 0 ? 1. : smoothstep(5., 14., size / s.px);
    if (seen <= 0.) break;
    vec2 k = vec2(1.3, .6) / (size * 8.);
    sum += (textureGrad(uNoiseTex, p * k - vFan.x * 1.7 + float(i) * .23, s.dx * k, s.dy * k).g - .47) * seen * (i == 0 ? 1. : .9);
    size *= .36;
  }
  return (sum + mix(.42, -.02, open)) * .3;
}
struct Drop { float d, lit, r; }; // depth inside it and inside its sunlit part (m), radius (m)
// Drops thrown off the edge, round them finer ones, and finer mist round those. d: depth inside the water (m).
Drop spatter(Patch s, float d, float busy) {
  Drop drop = Drop(-1e3, 0., 0.);
  mat2 m = mat2(1.);
  float size = .085;
  for (int i = 0; i < 4; i++) {
    float seen = smoothstep(6., 16., size / s.px);
    if (seen <= 0.) break;
    vec2 g = (m * s.p) / size + vFan.x * 7., id = floor(g);
    vec3 h = hash32(id + float(i) * 41.);
    vec2 v = ((g - id - .5 - (h.xy - .5) * .36) * m) * vec2(1.1, .62 + .4 * h.y);
    float near = max(d, drop.d), want = (near > 0. ? .12 : exp(near / (size * (i == 0 ? 6. : 4.)))) * busy;
    float grain = fract(h.z * 37.), radius = .32 * smoothstep(0., .5, want - .1 - h.z) * (.25 + .75 * grain * grain) * seen;
    float speck = smoothstep(2.4, 1.2, radius * size / s.px), inside_ = (radius - length(v)) * size - speck * 3. * s.px; // specks would only flicker
    if (inside_ > drop.d) drop = Drop(inside_, (radius * .92 - length(v - SUNWARD * radius * .38)) * size, radius * size);
    m = TURN * m;
    size *= .42;
  }
  return drop;
}
float cushion(float d) { return 1. - exp(-max(d, 0.) / .12); }
void main() {
  float t = vFan.y, tall = vFan.w, u = t - 1., pixel = 2. * uCamFwd.w / (uScreen.y * gl_FragCoord.w); // metres
  // All water flies its own parabola: the pattern rises out of the sea, slows, spreads and falls back.
  vec2 q = vec2((vP.x - vFan.z * vP.y) / (1. + .3 * u), (vP.y + u * u) / (1. + .5 * u));
  Patch free = patchOf(q * tall); // for round drops
  q.x /= 1. + .35 * max(q.y, 0.);
  vec2 p = q * tall;
  p += (noiseAt(p + vFan.x * 9., 7.).rg - .5) * .5 * sat(p.y); // rays bend and curl on their way up
  Patch s = patchOf(p);
  free.px = s.px = pixel; // one scale for the whole sheet, so that its bends do not show in the painting
  float loose = smoothstep(.9, 2., t);
  float folds = noiseAt(p * vec2(1.7, .45) - vFan.x * 3., 3.).r;
  // Drops fly in strings.
  float busy = mix(.04, 1., smoothstep(.45, .66, noiseAt(p * vec2(1.6, .4) + vFan.x * 5., 4.).g));
  // A ragged fringe joins the splash to the sea from the first moment to the last.
  float hem = (.12 + .3 * noiseAt(vec2(vP.x * tall + vFan.x, vFan.x), 5.).r) * smoothstep(0., .25, t) * smoothstep(2., 1.2, t) * sat(1.3 - vP.x * vP.x) * sat(4. - 4. * vP.z * vP.z) - vP.y * tall;
  // Water thins toward the tips and tears there first.
  float lost = loose * tall * .22, thick = .2 * sat(1.25 - .8 * q.y), open = smoothstep(.02, .4, vP.y + loose * .4);
  float whole = min(max(tongues(q) - lost, hem), threads(s, p, open));
  float d = fingers(s, p, min(whole, thick));
  Drop drop = spatter(free, whole, busy);
  float shape = max(d, drop.d), w = clamp(fwidth(shape), .4 * pixel, 2. * pixel), cover = smoothstep(-w, w, shape);
  if (cover < .01) discard;
  // Broad blue-grey planes on the side away from the sun, broken by strokes along the flight. From close by the light
  // picks out finer relief.
  float reach = clamp(s.px * 14., .012, .1);
  vec2 sunward = SUNWARD * reach;
  float sun = fingers(s, p + sunward, min(min(max(tongues(q + sunward / tall) - lost, hem - sunward.y), threads(s, p + sunward, open)), thick));
  vec4 dab = fineDabs(stretched(s, vec2(2.4, .5)), 4.);
  float relief = (cushion(sun) - cushion(d)) * pow(.1 / reach, .8) + dab.x * .35 + dab.w * .15 + (folds - .47) * 1.1;
  vec3 c = vec3(.985, .98, .965);
  c = mix(c, vec3(.87, .915, .96), smoothstep(.1, .15, relief));
  c = mix(c, vec3(.77, .85, .93), smoothstep(.34, .39, relief + dab.y * .2));
  // Each drop: white toward the sun, a blue-grey crescent on the other side, and light coming through its foot.
  vec3 bead = mix(vec3(.72, .81, .91), vec3(.99, .985, .97), smoothstep(-w, w, drop.lit));
  bead = mix(bead, vec3(.86, .93, .96), smoothstep(-w, w, -drop.lit - drop.r * .2) * smoothstep(3., 8., drop.r / s.px));
  c = mix(c, bead, smoothstep(-w, w, drop.d));
  // The lowest hand's breadth breaks up in dry strokes over the foam on the sea.
  float alpha = cover * smoothstep(-.02, .06, vP.y * tall - .04 + (folds - .47) * .4 + (dab.x + dab.w) * .16) * (1. - smoothstep(1.7, 2.2, t));
  o = vec4(c * alpha, alpha);
}`;

const DROP_VS = /* glsl */ `
${BURST}
${SUNWARD}
out vec2 vP;
flat out vec3 vDrop; // tail length over radius, radius (pixels), opacity
flat out vec2 vSun;  // toward the sun, in the axes of the quad
// Quad stretched along the on-screen velocity: slow drops are round, fast ones teardrops.
void place(vec3 p, vec3 v, float radius, float fade) {
  vec3 right = normalize(cross(uCamFwd.xyz, vec3(0, 1, 0))), up = cross(right, uCamFwd.xyz);
  float px = pixelsPerMetre(p);
  // In pixels; distance shrinks drops far less than the scene, like a painter who dots them with one brush.
  // Specks thinner than a pixel keep that width and grow faint instead.
  float seen = radius * 14. * pow(px, .38);
  radius = clamp(seen, .6, 14.) / px;
  fade *= smoothstep(.15, .6, seen);
  gl_Position = GONE;
  if (fade < .02) return;
  vec2 sv = vec2(dot(v, right), dot(v, up));
  float speed = length(sv), tail = clamp(speed * .035 / radius, 0., 2.2), pad = 1. + 1.2 / (radius * px);
  vec2 d = speed > .01 ? sv / speed : vec2(0, 1);
  vP = vec2(aPos.x * pad, aPos.y > 0. ? pad : -pad - tail);
  vec2 q = (vec2(d.y, -d.x) * vP.x + d * vP.y) * radius;
  vDrop = vec3(tail, radius * px, fade);
  vSun = vec2(dot(SUNWARD, vec2(d.y, -d.x)), dot(SUNWARD, d));
  gl_Position = clipToward(p + right * q.x + up * q.y, .25);
}
void main() {
  float i = aPos.z;
  vec2 n = iPlace.zw, side = vec2(-n.y, n.x);
  gl_Position = GONE;
#ifdef ROLL
  // Thrown off the crest line while it runs the last three metres to the beach.
  vec4 shore = shoreAt(iPlace.xy);
  float ph = wavePhase(iPlace.xy), k = floor(ph + .5), seconds = (ph - k) * uWave.y;
  vec3 h = hash32(vec2(i * 3.7 + k * 11., iBody.y * 83.)), g = hash32(vec2(iBody.y * 47. + k, i * 5.1));
  float born = -3. / CREST_PACE * h.x, age = seconds - born;
  float open = smoothstep(.4, .85, shore.b) * step(g.z, .75 * smoothstep(.38, .62, textureLod(uNoiseTex, iPlace.xy / 31. + k * .29, 0.).r));
  if (age < 0. || age > .9 || open < .02 || uWave.w < .02) return;
  vec2 xz = iPlace.xy + n * (-born * CREST_PACE) + side * (h.y - .5) * 3.4;
  vec3 v = vec3(-n.x * 1.6, 1.1 + 1.7 * g.x, -n.y * 1.6) * sqrt(uWave.w / .42);
  v.xz += side * (g.y - .5) * 1.1;
  vec3 p = vec3(xz.x, uWave.x + uWave.w * .75, xz.y) + v * age - vec3(0., 4.9 * age * age, 0.);
  place(p, v - vec3(0., 9.8 * age, 0.), mix(.016, .046, h.z * h.z), open * smoothstep(0., .06, age));
#else
  Burst b = burstAt();
  vec3 h = hash32(vec2(i * 3.7 + b.wave * 11., iBody.y * 83.)), g = hash32(vec2(iBody.y * 47. + b.wave, i * 5.1));
  float age = b.age - b.apex * (.28 + .45 * h.x);
  // Low splashes only spit a few.
  if (b.height < .12 || age <= 0. || i >= 5. + 45. * sat(b.height - .25)) return;
  // Every fifth drop leads a string: the followers leave in the same direction, slower and larger.
  float lead = floor(i / 5.), rank = i - lead * 5.;
  vec3 d = hash32(vec2(lead * 9.1 + b.wave * 3., iBody.y * 29.));
  // The pull that lets the sheet reach its height in b.apex seconds, so drops and sheet fly together.
  float apex = b.height * mix(.55, 1.3, d.x) * (1. - rank * .11) * (.85 + .3 * h.y), pull = 2. * b.height / (b.apex * b.apex);
  float up = sqrt(2. * pull * apex), flight = 2. * up / pull;
  if (age > flight * 1.05) return;
  vec2 out_ = (n * (.25 + .9 * d.z) + side * ((d.y - .5) * 1.3 + (h.z - .5) * .4)) * b.height / b.apex;
  vec3 v = vec3(out_.x, up, out_.y);
  vec2 foot = b.foot + n * .3;
  vec3 p = vec3(foot.x, uWave.x, foot.y) + v * age - vec3(0., .5 * pull * age * age, 0.);
  p.xz += side * (g.x - .5) * .6;
  float radius = mix(.008, .055, g.y * g.y * g.y) * (1. - .45 * age / flight);
  place(p, v - vec3(0., pull * age, 0.), radius, smoothstep(.06, .2, age) * (1. - smoothstep(.85, 1.05, age / flight)));
#endif
}`;

const DROP_FS = /* glsl */ `
in vec2 vP;
flat in vec3 vDrop;
flat in vec2 vSun;
out vec4 o;
void main() {
  // Round head at the origin, tail tapering behind it. From close by the tail breaks up into a string of beads.
  float back = max(-vP.y, 0.), tail = vDrop.x, taper = 1. - back / (1. + tail), near = smoothstep(3., 7., vDrop.y);
  float d = vP.y > 0. ? length(vP) - 1. : length(vec2(vP.x, back / (1. + tail))) - 1. + .35 * (1. - taper) * tail * abs(vP.x);
  float beads = min(length(vP * vec2(1., .85)) - 1., min(length(vP + vec2(.12, 1. + tail * .4)) - .34, length(vP + vec2(-.1, 1. + tail * .85)) - .19));
  d = mix(d, beads, near);
  float w = fwidth(d), alpha = smoothstep(w, -w, d) * vDrop.z;
  if (alpha < .01) discard;
  float lit = .92 - length(vP - vSun * .38);
  vec3 c = mix(vec3(.72, .81, .91), vec3(.99, .985, .97), max(smoothstep(-w, w, lit), .75 * (1. - near)));
  c = mix(c, vec3(.86, .93, .96), smoothstep(-w, w, -lit - .2) * near);
  o = vec4(c * alpha, alpha);
}`;

const STREAM_VS = /* glsl */ `
${BURST}
flat out vec4 vFoot;  // emitter xz, outward direction
flat out vec4 vFlow;  // age, height, seed, opacity
void main() {
  Burst b = burstAt();
  gl_Position = GONE;
  float age = b.age - b.apex;
  if (b.height < .7 || age <= 0. || age > 2.1) return;
  vec2 n = iPlace.zw;
  vFoot = vec4(b.foot, n);
  vFlow = vec4(age, b.height, iBody.y + b.wave * .37, smoothstep(0., .25, age) * (1. - smoothstep(1.3, 2.1, age)));
  vec3 right = normalize(cross(uCamFwd.xyz, vec3(0, 1, 0))), up = cross(right, uCamFwd.xyz);
  vec3 c = vec3(vFoot.x, uWave.x + b.height * .4, vFoot.y) - vec3(n.x, 0., n.y) * .6;
  float r = 1.5 + b.height * .5;
  if (pixelsPerMetre(c) * r < 8.) return;
  gl_Position = uViewProj * vec4(c + (right * aPos.x + up * aPos.y) * r - uCamFwd.xyz * r, 1.);
}`;

const STREAM_FS = /* glsl */ `
#include <fractal>
#include <gread>
uniform sampler2D uSceneDepth;
uniform sampler2D uSceneInfo;
flat in vec4 vFoot;
flat in vec4 vFlow;
out vec4 o;
// Water in the run-off: rivulets that split into finer ones as the eye comes closer.
float rivulets(Patch s, vec2 p) {
  float size = .3, sum = 0.;
  for (int i = 0; i < 4; i++) {
    float seen = smoothstep(4., 12., size / s.px);
    if (seen <= 0.) break;
    vec2 k = vec2(1.4, .11) / (size * 8.);
    vec4 n = textureGrad(uNoiseTex, p * k + vFlow.z + float(i) * .31, s.dx * k, s.dy * k);
    sum += (n.r - .5) * seen * (i == 0 ? 1. : .55);
    size *= .3;
  }
  return sum;
}
void main() {
  // Projected onto whatever rock is behind the quad, so streams follow its ledges.
  vec2 uv = gl_FragCoord.xy * uScreen.zw;
  vec3 p = worldFromDepth(uv, texture(uSceneDepth, uv).r);
  vec2 d = p.xz - vFoot.xy;
  float y = p.y - uWave.x, x = dot(d, vec2(-vFoot.w, vFoot.z));
  float bend = noiseAt(vec2(y * .3 + vFlow.z, x * .3), 6.).r - .5;
  Patch s = patchOf(vec2(x + bend * .5, y + vFlow.x * 1.7));
  float steep = 1. - smoothstep(.5, .85, octDecode(texture(uSceneInfo, uv).rg).y);
  float reach = vFlow.y * .5 * (1. - .35 * vFlow.x), edge = 1. - smoothstep(.9, 1.7, length(vec2(x, dot(d, vFoot.zw) * .5)));
  if (y < .06 || y > reach || steep * edge < .02) discard;
  float cut = .09 + .2 * smoothstep(.35, 1., y / reach) + .16 * smoothstep(.45, 0., y / reach) + .08 * vFlow.x, w = .6 * s.px / .3 + .006;
  float line = rivulets(s, s.p) - cut, sun = rivulets(s, s.p + vec2(-.02, 0.)) - cut;
  float alpha = smoothstep(-w, w, line) * steep * edge * vFlow.w * .6;
  if (alpha < .01) discard;
  vec3 c = mix(vec3(.975, .975, .965), vec3(.76, .84, .92), max(smoothstep(.02, .03, sun - line), smoothstep(.035, .01, line)));
  o = vec4(c * alpha, alpha);
}`;

/** n sheets of cols x rows cells over [-1, 1], numbered in z, one instance per emitter. */
function sheets(gl, n, cols = 1, rows = 1) {
  const pos = [], index = [];
  for (let i = 0; i < n; i++)
    for (let y = 0; y <= rows; y++)
      for (let x = 0; x <= cols; x++) {
        const v = pos.length / 3;
        pos.push((x / cols) * 2 - 1, (y / rows) * 2 - 1, i);
        if (x < cols && y < rows) index.push(v, v + 1, v + cols + 2, v, v + cols + 2, v + cols + 1);
      }
  const none = new Float32Array(0);
  return new Mesh(gl, {
    index: new Uint16Array(index),
    attrs: [
      { loc: 0, size: 3, data: new Float32Array(pos) },
      { loc: 8, size: 4, data: none, divisor: 1, dynamic: true },
      { loc: 9, size: 2, data: none, divisor: 1, dynamic: true },
      { loc: 10, size: 3, data: none, divisor: 1, dynamic: true },
    ],
  });
}

/** Direction toward open water around a point and how much of the surroundings it fills (0..1). */
function openSea(terrain, sea, x, z) {
  let dx = 0, dz = 0, open = 0;
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2, c = Math.cos(a), s = Math.sin(a);
    for (const r of [5, 11, 20, 45]) {
      const w = clamp((sea - terrain.heightAt(x + c * r, z + s * r)) / 1.5) / 48;
      dx += c * w;
      dz += s * w;
      open += w;
    }
  }
  const l = Math.hypot(dx, dz) || 1;
  return { dx: dx / l, dz: dz / l, open };
}

/** Lists burst points on steep coast and rocks, and roll points along beaches. Yields between strips of the map. */
function* findEmitters({ terrain, scatter, params }) {
  const { heights, res, size, cell } = terrain, sea = params.tide, step = 4;
  const bursts = new Map(), rolls = new Map();
  // One emitter per grid square, the one nearest its middle: an edit elsewhere never moves it.
  const keep = (map, grid, e) => {
    const i = Math.floor(e.x / grid), j = Math.floor(e.z / grid), key = i * 4096 + j;
    e.off = Math.hypot(e.x - (i + 0.5) * grid, e.z - (j + 0.5) * grid);
    e.seed = hash2(i, j);
    if (!map.has(key) || map.get(key).off > e.off) map.set(key, e);
  };
  for (let j = 0; j < res - step; j += step) {
    if (j % 16 === 0) yield;
    for (let i = 0; i < res - step; i += step) {
      const o = j * res + i, land = heights[o] > sea;
      if (land === heights[o + step] > sea && land === heights[o + step * res] > sea) continue;
      let x = (i + 0.5) * cell - size / 2, z = (j + 0.5) * cell - size / 2, gx = 0, gz = 0;
      for (let k = 0; k < 3; k++) {
        const h = terrain.heightAt(x, z) - sea;
        gx = (terrain.heightAt(x + 0.5, z) - terrain.heightAt(x - 0.5, z));
        gz = (terrain.heightAt(x, z + 0.5) - terrain.heightAt(x, z - 0.5));
        const m = clamp(h / Math.max(gx * gx + gz * gz, 0.01), -2, 2);
        x -= gx * m;
        z -= gz * m;
      }
      const g = Math.hypot(gx, gz);
      if (g < 0.01 || Math.abs(terrain.heightAt(x, z) - sea) > 0.4) continue;
      const nx = -gx / g, nz = -gz / g;
      const slope = Math.max(terrain.slopeAt(x, z), terrain.slopeAt(x - nx * 1.2, z - nz * 1.2));
      const { dx, dz, open } = openSea(terrain, sea, x, z);
      const facing = nx * dx + nz * dz;
      if (slope > 0.8 && open > 0.3 && facing > 0) keep(bursts, 2.2, { x: x + nx * 0.35, z: z + nz * 0.35, nx, nz, size: 1.5 + 0.3 * smoothstep(0.8, 1.8, slope), rank: open, row: `${Math.floor(x / ROW)},${Math.floor(z / ROW)}` });
      else if (slope < 0.45 && open > 0.2) keep(rolls, 3, { x, z, nx, nz, size: 1, rank: open });
    }
  }
  const list = [...bursts.values()];
  for (const type in ROCKS)
    for (const it of scatter.items[type]) {
      const top = it.y + it.scale * (it.squash || ROCKS[type].height), r = it.scale * ROCKS[type].radius;
      if (it.hidden || it.y > sea - 0.25 || top < sea + 0.3 || it.scale < 0.7) continue;
      const { dx, dz, open } = openSea(terrain, sea, it.x, it.z);
      if (open < 0.45) continue;
      // Waves come in from open water, so only the half facing it is hit.
      const n = Math.max(1, Math.round((Math.PI * r) / 2)), a0 = Math.atan2(dz, dx);
      for (let k = 0; k < n; k++) {
        const a = a0 + ((k + 0.5) / n - 0.5) * 2.7, nx = Math.cos(a), nz = Math.sin(a);
        list.push({ x: it.x + nx * r * 0.7, z: it.z + nz * r * 0.7, nx, nz, size: clamp(r * 1.5, 0.5, 1.8), seed: (it.seed + k * 0.618) % 1, rank: open, row: `${it.x},${it.z}` });
      }
    }
  const byRow = new Map(); // Map.groupBy is missing in older Safari
  for (const e of list) {
    if (!byRow.has(e.row)) byRow.set(e.row, []);
    byRow.get(e.row).push(e);
  }
  for (const row of byRow.values()) {
    const nx = row.reduce((s, e) => s + e.nx, 0), nz = row.reduce((s, e) => s + e.nz, 0);
    row.sort((a, b) => (a.x - b.x) * nz - (a.z - b.z) * nx).forEach((e, i) => (e.group = [i, row.length, row[0].seed]));
  }
  const pick = (l, max) => (l.length > max ? l.sort((a, b) => b.rank - a.rank || a.seed - b.seed).slice(0, max) : l);
  return { bursts: pick(list, MAX_BURSTS), rolls: pick([...rolls.values()], MAX_ROLLS) };
}

export default function create(ctx) {
  const { gl, scatter, params } = ctx;
  const plumes = sheets(gl, PLUMES, 10, 2), drops = sheets(gl, DROPS), streams = sheets(gl, 1), roll = sheets(gl, ROLL_DROPS);
  const plumeProg = ctx.program('spray-plume', PLUME_VS, PLUME_FS);
  const dropProg = ctx.program('spray-drop', DROP_VS, DROP_FS);
  const rollProg = ctx.program('spray-drop', DROP_VS, DROP_FS, { ROLL: 1 });
  const streamProg = ctx.program('spray-stream', STREAM_VS, STREAM_FS);

  let stale = true, search = null, seen = '', nBursts = 0, nRolls = 0;
  ctx.terrain.onChange((rect) => (stale ||= rect.height));
  params.on((key) => (stale ||= key === 'tide'));

  function fill(meshes, list) {
    const place = new Float32Array(list.length * 4), body = new Float32Array(list.length * 2), group = new Float32Array(list.length * 3);
    list.forEach((e, i) => {
      place.set([e.x, e.z, e.nx, e.nz], i * 4);
      body.set([e.size, e.seed], i * 2);
      if (e.group) group.set(e.group, i * 3);
    });
    for (const m of meshes) {
      m.update(8, place);
      m.update(9, body);
      m.update(10, group);
    }
    return list.length;
  }

  return {
    name: 'spray',
    update() {
      const version = `${scatter.version.rock},${scatter.version.stack}`;
      if (!search) {
        if (!stale && version === seen) return;
        stale = false;
        seen = version;
        search = findEmitters(ctx);
      }
      // Stills (dt = 0) need the finished list at once.
      const start = performance.now();
      let step = search.next();
      while (!step.done && (!ctx.dt || performance.now() - start < SLICE_MS)) step = search.next();
      if (!step.done) return;
      nBursts = fill([streams, plumes, drops], step.value.bursts);
      nRolls = fill([roll], step.value.rolls);
      search = null;
    },
    drawOverlay() {
      const { gbuffer } = ctx.targets;
      setState(gl, { write: false, blend: 'premul' });
      streamProg.use().set({ uSceneDepth: gbuffer.depth, uSceneInfo: gbuffer.color[1] });
      streams.draw(nBursts);
      plumeProg.use();
      plumes.draw(nBursts);
      dropProg.use();
      drops.draw(nBursts);
      rollProg.use();
      roll.draw(nRolls);
    },
  };
}
