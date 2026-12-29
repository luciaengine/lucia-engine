// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, createTexture, updateTexture } from '../core/gl.js';
import { HERO } from '../world/hero.js';

// Axis along the traced beach: run-up there is drawn from the reference instead of from noise.
const FROM = HERO.coast[0], TO = HERO.coast[HERO.coast.length - 1];
const LENGTH = Math.hypot(TO[0] - FROM[0], TO[1] - FROM[1]);
const AXIS = [(TO[0] - FROM[0]) / LENGTH, (TO[1] - FROM[1]) / LENGTH];
const CENTRE = [(FROM[0] + TO[0]) / 2, (FROM[1] + TO[1]) / 2];
const BREAKER = 0.42; // uWave.w at the default settings (m)
const SPAN = 20; // metres of beach covered by the run-up table
const RUN_RES = 256;

const PAINTED_TIME = 6, PAINTED_PHASE = 0.12, PERIOD = 5.4; // the reference painting shows the rising front of wave 1
const UP = 0.44, UP_POWER = 2.2;
const PAIRING = 0.1, SWAY = 0.045; // how far waves come early or late, in periods: in pairs, and drifting
const STAGGER = 0.06; // how far neighbouring stretches of the traced beach are out of step, in periods

// Heights (mm) of the untouched beach under the points of HERO.wetEdge and HERO.foamEdge. Kept as numbers, so the
// painted waves do not depend on what has been sculpted there since.
const WET_HEIGHTS = [
  276, 277, 279, 280, 280, 278, 275, 274, 272, 272, 271, 275, 278, 280, 279, 277, 277, 276,
  275, 273, 273, 271, 272, 276, 280, 281, 279, 275, 272, 269, 271, 276, 278,
];
const FOAM_HEIGHTS = [
  125, 126, 125, 126, 127, 127, 127, 123, 119, 117, 118, 121, 128, 130, 132, 132, 131, 130,
  127, 123, 120, 120, 120, 124, 127, 128, 132, 135, 134, 127, 120, 116, 116, 117, 120, 121,
];

/** Beat at which the uneven clock of `wavePhase` shows the painted instant. */
const PAINTED_BEAT = (() => {
  let beat = 0;
  for (let i = 0; i < 40; i++) beat = 1 + PAINTED_PHASE + PAIRING * Math.cos(Math.PI * (beat - 0.22)) + SWAY * Math.cos(2.32 * beat);
  return beat;
})();
const vec2 = ([x, y]) => `vec2(${x.toFixed(5)}, ${y.toFixed(5)})`;

// Wave timing on the beach. The curve was measured from a film of such a beach:
// a front crosses the still waterline at x = 0, decelerates to its highest reach at x = .44,
// stalls until .50 and drains back by .86 while the next front approaches from offshore.
chunk('swash', /* glsl */ `
#include <shore>
#include <noise>
const float SW_UP = ${UP}, SW_HOLD = .50, SW_DOWN = .86;
const float CREST_PACE = 2.5; // speed of an incoming crest (m/s)
const float SIZE_SEEN = ${BREAKER}; // breaker height at the default settings (m)
uniform sampler2D uRunTex; // run-up height (m) along the traced beach: r highest reach, g the painted wave; b 1 while that beach exists

struct Swash {
  float level;  // water surface height at this point (m)
  float depth;  // level minus ground (m); > 0 where water covers the ground
  float behind; // distance seaward of the water edge (m); < 0 on the dry side
  float phase;  // 0..1 through the wave that currently owns the beach
  float index;  // that wave's integer index: seed per-wave variation with it
  float power;  // strength of the wave this point belongs to, the incoming one from its trough outward; see wavePower
  float crest;  // distance seaward of the NEXT wave's crest line (m); < 0 when the crest is still further out
  float crestAt; // how far from the beach that crest line currently runs (m)
  float wet;    // 0 dry sand .. 1 soaked
  float sheen;  // 1 on a fresh mirror-like film, fading as it soaks in
  float reach;  // ground height of the highest reach of the current or previous wave (m)
  float coord;  // distance seaward of the still waterline measured along the wave's path (m), with the lobes of the front; < 0 up the beach
  vec3 run;     // how far up the beach the previous, current and next wave climb (m, along the ground)
  vec3 front;   // coord of the fronts of those three waves
  float later;  // coord of the crest line of the wave after the next one
  float calm;   // 1 in the traced cove, where run-up and timing follow the painting
  vec4 shore;   // shoreAt(p)
};

// Fraction of the maximum run-up at phase x >= 0. Negative during the trough.
float excursion(float x) {
  if (x < SW_UP) return 1. - pow(max(1. - x / SW_UP, 0.), ${UP_POWER.toFixed(1)});
  float down = 1. - pow(max(x - SW_HOLD, 0.) / (SW_DOWN - SW_HOLD), 1.7);
  float h = sat(.5 + (down + .35) / .3);
  return mix(-.35, down, h) + .15 * h * (1. - h);
}
// Heavy (odd) and light waves take turns, .45 to 1.15; 0 and 1 are the ones in the painting.
float waveStrength(float k) {
  float r = hash11(k * 7.31), strong = mod(k, 2.);
  return abs(k - .5) < 1. ? 1. : mix(.45 + .40 * r * r, .85 + .30 * r, strong);
}
// Strength of wave k where the exposure is shoreAt(p).b, scaled by the wave settings: 0 on still water.
float wavePower(float k, float exposure) { return waveStrength(k) * exposure * uWave.w / SIZE_SEEN; }
float calmAt(vec2 p) {
  return texelFetch(uRunTex, ivec2(0), 0).b * smoothstep(17., 9.5, distance(p, ${vec2(CENTRE)}));
}
// Phase in periods. Waves come at uneven intervals, a longer one after each heavy wave; the clock slows down and speeds
// up but never stops. Around the island they arrive at different times, changing by less than .03 per metre: a crest
// covers ${(PERIOD * 2.5).toFixed(1)} m in a period, so anything steeper would tear it or make it leap.
// y: the part of x by which this stretch of the traced beach is ahead of its neighbours.
vec2 waveClock(vec2 p) {
  vec2 r = p - ${vec2(CENTRE)};
  float calm = calmAt(p), drift = .20 * sin(dot(r, vec2(.045, .054))) + .10 * sin(dot(r, vec2(-.110, .075)));
  float beat = uBeat.x + ${(PAINTED_BEAT - PAINTED_TIME / PERIOD).toFixed(5)} + drift * (1. - calm);
  float phase = beat - ${PAIRING} * cos(PI * (beat - .22)) - ${SWAY} * cos(2.32 * beat);
  if (calm <= 0.) return vec2(phase, 0.);
  // On the traced beach stretches of 2 to 4 m come early or late, others with every wave, and all in step at the painted
  // instant. The numbers were searched for a spread of .5 to .7 s within each of the first sixteen waves.
  float u = dot(r, ${vec2(AXIS)}), turn = beat - ${PAINTED_BEAT.toFixed(5)};
  vec2 early = vec2(.7 * sin(u * .88 + 1.43) + .3 * sin(u * 1.27 + 2.39), .7 * sin(u * .80 + 2.56) + .3 * sin(u * 1.19 + 3.05));
  float ahead = ${STAGGER} * calm * (1. - exp(-4. * turn * turn)) * dot(early, vec2(cos(turn * 1.63), sin(turn * 1.63)));
  return vec2(phase + ahead, ahead);
}
float wavePhase(vec2 p) { return waveClock(p).x; }
// Maximum run-up height of wave k above sea level (m).
float runup(float k, vec2 p, float exposure) {
  float lobes = textureLod(uNoiseTex, p / 34. + k * .371, 6.).g, strength = waveStrength(k);
  float open = uWave.z * exposure * (.45 + .6 * strength) * (.55 + .9 * lobes);
  float calm = calmAt(p);
  if (calm <= 0.) return open;
  // Waves 0 and 1 are the ones in the painting; the others stay inside the same wet border.
  vec4 traced = textureLod(uRunTex, vec2(dot(p - ${vec2(CENTRE)}, ${vec2(AXIS)}) / ${SPAN.toFixed(1)} + .5, .5), 0.);
  float own = k == 1. ? traced.g : traced.r * (1. - .5 * max(1. - strength, 0.) - .34 * abs(lobes - .5) * min(abs(k - .5) - .5, 1.));
  return mix(open, own * exposure * uWave.z / .3, calm);
}
// Position (coord) of a wave front of the given age in periods; run = its climb in metres.
float frontAt(float age, float run) {
  if (age >= 0.) return -run * excursion(age);
  // Over the last stretch the crest eases from its pace at sea to the pace of the climb, so it does not jerk at the waterline.
  float pace = uWave.y * CREST_PACE, ease = max(age + .15, 0.) / .15;
  return -age * pace + (pace - run * ${(UP_POWER / UP).toFixed(1)}) * age * ease * ease;
}

// How far the crest line of wave k lags behind an even one (m, < 0 where it leads) while it stands at coord 'at': a soft
// meander of its own, which it carries along and loses as it runs in, where the lobes of the beach take over.
float meander(float k, vec2 p, float calm, float at) {
  float grown = smoothstep(0., 3.5, at), bow = 0.;
  if (grown <= 0.) return 0.;
  vec2 turn = hash22(vec2(k, 8.1)) * TAU;
  if (calm > 0.) {
    float u = dot(p - ${vec2(CENTRE)}, ${vec2(AXIS)});
    u += .9 * sin(u * .37 + turn.y);
    bow = calm * (.25 * sin(u * .50 + turn.x) + .17 * sin(u * 1.03 + turn.y) + .06 * sin(u * 2.3 + turn.x * 3.));
  }
  // Elsewhere it is read in place: carried back to a curved shore it would fan out into rays.
  if (calm < 1.) bow += (1. - calm) * 1.8 * (textureLod(uNoiseTex, p / 60. + turn, 3.).r - .5);
  return bow * grown;
}

// Lobes on lobes along the front (m, > 0 where it leads): x where they come to rest, y how far the finer ones are ahead of or
// behind that while the wave runs up. They sit on the nearest point of the waterline, so they ride up with the front.
// px: metres per pixel; a size is drawn once it covers some thirty pixels. The traced beach has its own large ones.
vec2 frontLobes(vec2 p, vec4 shore, float x, float calm, float px) {
  vec3 seen = smoothstep(vec3(.048, .0105, .0034), vec3(.020, .005, .0014), vec3(px));
  seen.x *= 1. - calm;
  if (max(seen.x, seen.y) <= 0. || shore.r > 4. || shore.r < -8.) return vec2(0.);
  vec2 rim = p - seaward(p) * shore.r;
  // Sixteen cells to a tile: round tips, narrower bays between them that never cut in deep.
  vec3 cell = vec3(textureLod(uNoiseTex, rim / 19.2, 0.).b, textureLod(uNoiseTex, rim / 4.8 + .37, 0.).b, textureLod(uNoiseTex, rim / 1.28 + .71, 0.).b);
  vec3 lobe = (exp(-2. * cell * cell) - .6) * vec3(.26, .100, .034) * seen;
  // Here lively, there quiet.
  vec2 lively = textureLod(uNoiseTex, rim / 9.7, 3.).rg;
  lobe.yz *= smoothstep(.40, .62, lively.r) + .4;
  float rush = 1. - smoothstep(.1, .3, abs(fract(x + .35) - .5));
  return vec2(lobe.x + lobe.y + lobe.z, rush * dot(lobe.yz, smoothstep(.3, .7, lively.gr) * 1.4 - .7));
}

Swash swashAt(vec2 p, float ground) {
  Swash s;
  vec4 shore = shoreAt(p);
  vec2 clock = waveClock(p);
  float k = floor(clock.x), x = clock.x - k, sea = uWave.x;
  float a0 = runup(k, p, shore.b), a1 = runup(k - 1., p, shore.b), a2 = runup(k - 2., p, shore.b), an = runup(k + 1., p, shore.b);
  float slope = max(shore.a, .05);
  s.shore = shore;
  s.calm = calmAt(p);
  s.phase = x;
  s.index = k;
  // Heights measure the beach face, the distance field takes over offshore, and its smoothed copy far out. On a terrace or
  // behind a ridge height says little about the way there: distance keeps a front from crossing such ground in one leap.
  // The traced beach is even up to where the painted waves reach, .28 m.
  float high = ground - sea, up = high / slope, land = 1. - smoothstep(0., .8, shore.r);
  float even = s.calm * smoothstep(.36, .30, high);
  up = max(up, mix(up, -shore.r, .7 * (1. - even)));
  float px = distance(uCamPos.xyz, vec3(p.x, ground, p.y)) * 2. * uCamFwd.w * uScreen.w;
  vec2 lobes = frontLobes(p, shore, x, s.calm, px) * smoothstep(4., 1., shore.r);
  if (even * land > 0. && lobes != vec2(0.)) {
    // Where the traced front lies flat or runs askew to the waterline the lobes would stretch and fold over.
    vec2 aside = ${vec2(AXIS)} * .15;
    vec2 tilt = surfAt(p).rg - ${vec2(AXIS)} * (runup(k, p + aside, shore.b) - runup(k, p - aside, shore.b)) / .3 * max(excursion(x), 0.);
    float fall = length(tilt), square = sat(-dot(tilt, seaward(p)) / max(fall, 1e-4));
    lobes *= mix(1., min(fall / slope, 1.) * square * square, even * land);
  }
  float still = mix(mix(shore.r, -up, land), shore.g, smoothstep(1., 3.5, shore.r)) + lobes.x, rise = max(-still, 0.) * slope;
  // Out at sea a crest is one long line: there the coordinate takes back what the clock is ahead, and the beach gets its
  // uneven arrival only as the wave runs in.
  s.coord = still + lobes.y - clock.y * uWave.y * CREST_PACE * smoothstep(0., 3., shore.r);
  // Water there is a film that follows the ground.
  float lift = land * (high - up * slope) + lobes.x * slope;
  s.run = vec3(a1, a0, an) / slope;
  s.front = vec3(frontAt(x + 1., s.run.x), frontAt(x, s.run.y), frontAt(x - 1., s.run.z));
  s.later = frontAt(x - 2., s.run.z);
  // Only what a crest changes around it needs its exact line.
  if (abs(s.coord - s.front.z) < 10.) s.front.z += meander(k + 1., p, s.calm, s.front.z);
  if (abs(s.coord - s.later) < 10.) s.later += meander(k + 2., p, s.calm, s.later);
  // Whichever wave is highest owns the edge, so nothing jumps when k advances.
  float edge = min(min(s.front.x, s.front.y), s.front.z);
  // Only the swash follows the edge; the sea beyond keeps its level while waves come and go.
  s.level = sea + lift + lobes.y * slope - edge * slope * (1. - smoothstep(0., 3. + abs(edge), s.coord - max(edge, 0.)));
  s.depth = s.level - ground;
  s.behind = s.coord - edge;
  s.crestAt = s.front.z;
  s.crest = s.coord - s.crestAt;
  s.power = wavePower(s.crest > -1.5 ? k + 1. : k, shore.b);
  float top0 = x < SW_UP ? max(a0 * excursion(x), 0.) : a0;
  float soft = .012 + .02 * slope;
  float w0 = smoothstep(-soft, soft, top0 - rise), w1 = smoothstep(-soft * (1. + 2. * x), soft * (1. + 2. * x), a1 - rise), w2 = smoothstep(-soft * 3., soft * 3., a2 - rise);
  // Older borders dry out during the period, so they are gone by the time their wave drops out of the count.
  s.wet = max(w0, max(w1 * mix(1., .55, x), w2 * .55 * (1. - x)));
  // A light wave does not reach the border its heavy forerunner left, which only dries back a little.
  s.reach = sea + lift + max(top0, mix(max(a1, a2 * .85), max(a0, a1 * .85), smoothstep(.55, 1., x)));
  float bare = SW_HOLD + (SW_DOWN - SW_HOLD) * pow(sat(1. - rise / max(a0, 1e-3)), 1. / 1.7);
  float since = x > bare ? x - bare : x + 1. - (SW_HOLD + (SW_DOWN - SW_HOLD) * pow(sat(1. - rise / max(a1, 1e-3)), 1. / 1.7));
  s.sheen = s.wet * (1. - smoothstep(0., .55, max(since, 0.)));
  return s;
}
// Surface height the incoming crest adds (m): a hump that steepens on its shoreward side, peaks a few metres out and
// collapses into the swash at the waterline. Heavy waves rise far out, light ones close in,
// none in sheltered water. exposure = shoreAt(p).b.
float crestLift(Swash s, float exposure) {
  float power = wavePower(s.index + 1., exposure) * smoothstep(.1, .6, exposure), far = clamp(11.5 * power, 3., .92 * uWave.y * CREST_PACE);
  float env = smoothstep(far, far * .4, s.crestAt) * smoothstep(0., 2.2, s.crestAt) * (1. - .15 * s.calm);
  return SIZE_SEEN * power * env * (s.crest < 0. ? 1. - smoothstep(0., .9, -s.crest) : exp(-s.crest / 2.2));
}
`);

/** Heights known along a traced line, resampled along the beach axis and lightly smoothed. */
function alongBeach(line, heights) {
  const at = line.map(([x, z], i) => ({ u: (x - CENTRE[0]) * AXIS[0] + (z - CENTRE[1]) * AXIS[1], h: heights[i] / 1000 }));
  const raw = Float32Array.from({ length: RUN_RES }, (_, i) => {
    const u = ((i + 0.5) / RUN_RES - 0.5) * SPAN;
    if (u <= at[0].u) return at[0].h;
    const j = at.findIndex((p) => p.u > u);
    if (j < 0) return at[at.length - 1].h;
    const a = at[j - 1], b = at[j];
    return a.h + ((b.h - a.h) * (u - a.u)) / (b.u - a.u);
  });
  return raw.map((_, i) => {
    let sum = 0, weight = 0;
    for (let d = -5; d <= 5; d++) {
      const w = Math.exp((-d * d) / 9);
      sum += w * raw[Math.min(RUN_RES - 1, Math.max(0, i + d))];
      weight += w;
    }
    return sum / weight;
  });
}

export default function create(ctx) {
  const { gl, terrain, shared } = ctx;
  const climbed = 1 - (1 - PAINTED_PHASE / UP) ** UP_POWER;
  const high = alongBeach(HERO.wetEdge, WET_HEIGHTS), painted = alongBeach(HERO.foamEdge, FOAM_HEIGHTS);
  const table = (shared.uRunTex = createTexture(gl, { w: RUN_RES, h: 1, format: 'rgba16f' }));
  let seed = null;
  const trace = () => {
    if (terrain.seed === seed) return;
    seed = terrain.seed;
    const data = new Float32Array(RUN_RES * 4);
    for (let i = 0; i < RUN_RES; i++) data.set([high[i], painted[i] / climbed, seed === 1 ? 1 : 0, 0], i * 4);
    updateTexture(gl, table, data, 0, 0, RUN_RES, 1);
  };
  trace();
  terrain.onChange(trace);
  return { name: 'swash' };
}
