// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, createTexture, drawFullscreen, generateMips, Mesh, setState } from '../core/gl.js';
import { rng } from '../core/math.js';

chunk('sky', /* glsl */ `
#include <frame>
#include <noise>
const vec3 SEA_RIM = vec3(.36, .57, .75); // the sea where it meets the sky, paled by the air
// Clear watercolour sky by height above the horizon: cream, pale turquoise, medium blue.
vec3 skyWash(float h) {
  vec3 c = mix(vec3(.915, .93, .905), vec3(.80, .895, .905), smoothstep(0., .13, h));
  c = mix(c, vec3(.60, .795, .895), smoothstep(.08, .28, h));
  c = mix(c, vec3(.44, .69, .865), smoothstep(.22, .50, h));
  c = mix(c, vec3(.32, .57, .80), smoothstep(.45, 1., h));
  if (uSkyRim.w <= 0.) return c;
  vec3 own = mix(uSkyRim.rgb, mix(uSkyRim.rgb, uSkyLow.rgb, .75), smoothstep(0., .10, h));
  own = mix(own, uSkyLow.rgb, smoothstep(.07, .24, h));
  return mix(c, mix(own, uSkyHigh.rgb, smoothstep(.16, .85, h)), uSkyRim.w);
}
// Warm light that gathers in the sky toward the sun, low over the horizon; nothing at noon.
vec3 skyGlow(vec3 dir) {
  float side = dot(normalize(dir.xz + 1e-4), normalize(uSun.xz + 1e-4)) * .5 + .5;
  return uGlow.rgb * (.30 * pow(side, 6.) * exp(-max(dir.y, 0.) * 5.) + .35 * pow(sat(dot(dir, uSun.xyz)), 18.));
}
// Painted sky colour for a world-space direction, softened for reflections: wash, blurred clouds, sun glow.
vec3 skyColor(vec3 dir) {
  float h = max(dir.y, 0.);
  float n = textureLod(uNoiseTex, dir.xz / (h + .35) * .17 - uBeat.yz * .0024, 2.).g;
  vec3 c = mix(skyWash(h), vec3(.955, .945, .925) * uCloudTint.rgb, smoothstep(.50, .68, n) * .6 * min(uSea.w, 1.4));
  return c + vec3(.10, .07, .02) * pow(sat(dot(dir, uSun.xyz)), 12.) * (1. - uSkyRim.w) + skyGlow(dir);
}
// Drifting cloud shadow on the ground or sea at xz: 1 in full sun, about .8 under a cloud.
float cloudShade(vec2 xz) {
  // The offset keeps the hero beach in the sun for the first minutes.
  vec2 p = xz + vec2(340., 120.) - uBeat.yz * 1.55;
  return 1. - .2 * min(uSea.w, 1.5) * smoothstep(.56, .72, textureLod(uNoiseTex, p / 420., 0.).g);
}
`);

// Cumulus are painted once into a panorama strip that covers TILE_AZ x TILE_EL degrees and repeats around the horizon.
const TILE_AZ = 120, TILE_EL = 30, TEX_W = 4096, TEX_H = 1024;

const PUFF_VS = /* glsl */ `
layout(location = 0) in vec2 aPos;
layout(location = 8) in vec4 iRect;  // centre and half size, degrees
layout(location = 9) in vec4 iColor; // rgb, opacity
layout(location = 10) in vec4 iEdge; // softness toward the upper left, softness toward the lower right, raggedness, seed
out vec2 vP; out vec2 vDeg; flat out vec4 vColor; flat out vec4 vEdge; flat out vec2 vHalf;
void main() {
  vP = (aPos * 2. - 1.) * 1.6;
  vColor = iColor; vEdge = iEdge; vHalf = iRect.zw;
  // Noise is looked up from the middle of the puff: its copy across the end of the strip must come out the same.
  vDeg = vP * iRect.zw;
  gl_Position = vec4((iRect.xy + vDeg) / vec2(${TILE_AZ}., ${TILE_EL}.) * 2. - 1., 0., 1.);
}`;
const PUFF_FS = /* glsl */ `
#include <noise>
in vec2 vP; in vec2 vDeg; flat in vec4 vColor; flat in vec4 vEdge; flat in vec2 vHalf;
out vec4 o;
void main() {
  // Lobes from ridged noise read as cauliflower; the fine octave is the bristle at the edge of the wash.
  vec2 big = noiseAt(vDeg + vEdge.w * 37., 32.).rg - .5, fine = noiseAt(vDeg + vEdge.w * 11., 6.5).rg - .5;
  float cell = noiseAt(vDeg + vEdge.w * 23., 27.).b;
  float d = 1. - length(vP) + (big.x * .8 + fine.x * .32 + (.45 - cell) * .55) * vEdge.z;
  float side = smoothstep(-.7, .7, dot(normalize(vP + 1e-4), normalize(vec2(1., -1.2))) + big.y);
  float soft = mix(vEdge.x, vEdge.y, side);
  float a = smoothstep(0., soft, d) * vColor.a;
  o = vec4(vColor.rgb * a, a);
}`;

// One head of a cumulus, made of smaller heads, made of smaller ones still. Each has a crisp crown and a lit side toward
// the upper left, falls into blue-grey below, and dissolves at its foot, where the next head stands in front of it.
const BILLOW_FS = /* glsl */ `
#include <noise>
in vec2 vP; in vec2 vDeg; flat in vec4 vColor; flat in vec4 vEdge; flat in vec2 vHalf;
out vec4 o;
// Height of the lobes at q, in radii of the head. \`busy\` 0..1 brings in the small ones.
float lobes(vec2 q, float busy) {
  q += (noiseAt(q + vEdge.w * 7., 6.).rg - .5) * .5;
  return (.46 - noiseAt(q + vEdge.w * 31., 12.).b) * .55 + (.46 - noiseAt(q + vEdge.w * 17., 6.).b) * .26 * mix(.35, 1., busy) + (.46 - noiseAt(q + vEdge.w * 5., 2.9).b) * .12 * busy;
}
float dome(vec2 p) { return sqrt(max(1.2 - dot(p, p), 0.)); }
void main() {
  vec2 q = vDeg / vHalf.y, toSun = vec2(-.51, .86) * .2;
  float drift = noiseAt(q + vEdge.w * 13., 7.).g - .5, busy = smoothstep(-.02, .16, drift), here = lobes(q, busy);
  float rise = (dome(vP) + here - dome(vP + toSun * vHalf.y / vHalf) - lobes(q + toSun, busy)) / .2;
  float light = rise * .75 + dot(vP, vec2(-.22, .42)) + drift * .7 - vColor.g + .34;
  vec3 c = mix(vec3(.715, .760, .850), vec3(.795, .840, .905), smoothstep(-.62, -.52, light));
  c = mix(c, vec3(.865, .905, .940), smoothstep(-.30, -.22, light));
  c = mix(c, mix(vec3(.985, .972, .935), vec3(.985, .935, .860), vColor.r * smoothstep(.45, .1, light)), smoothstep(.02, .09, light));
  float d = 1. - length(vP) + here * vEdge.z;
  float a = smoothstep(0., mix(vEdge.x, vEdge.y, smoothstep(.25, -.75, vP.y + drift)), d) * vColor.a;
  o = vec4(c * a, a);
}`;

const VS = /* glsl */ `
#include <frame>
out vec3 vDir;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2. - 1.;
  // A sky direction has no origin. Unprojecting the far plane and then
  // subtracting the eye loses precision as the camera travels.
  vec2 slope = p * uCamFwd.w * vec2(uLens.z, 1.);
  vDir = transpose(mat3(uView)) * vec3(slope, -1.);
  gl_Position = vec4(p, 1., 1.);
}`;

const FS = /* glsl */ `
#include <sky>
#include <gbuffer>
uniform sampler2D uCloudTex;
in vec3 vDir;
void main() {
  vec3 dir = normalize(vDir);
  float az = atan(dir.x, -dir.z), el = degrees(asin(clamp(dir.y, -1., 1.)));
  vec2 deg = vec2(degrees(az), el);
  float h = max(dir.y, 0.);
  // Uneven bands: the wash was laid in broad, slightly tilted strokes that dried at different speeds.
  // Scales and tilt repeat exactly after 360 degrees. Near the zenith, fade cylindrical coords into
  // pole-free upper-hemisphere noise so looking straight up has no polar pinch.
  vec2 q = deg + vec2(0., deg.x * 42. / 360.);
  float bandCyl = textureLod(uNoiseTex, q / vec2(120., 42.), 0.).g - .5, streakCyl = textureLod(uNoiseTex, q / vec2(120., 14.) + .37, 0.).r - .5;
  float cap = smoothstep(.35, .82, h);
  vec2 topP = dir.xz / (h + .65);
  float bandTop = textureLod(uNoiseTex, topP * .85, 0.).g - .5, streakTop = textureLod(uNoiseTex, topP * 2.1 + .37, 0.).r - .5;
  float band = mix(bandCyl, bandTop, cap), streak = mix(streakCyl, streakTop, cap);
  vec3 c = skyWash(max(h + (band * .34 + streak * .07) * smoothstep(0., .2, h), 0.));
  c = mix(c, mix(vec3(.90, .945, .94), mix(uSkyLow.rgb, uCloudTint.rgb, .35), uSkyRim.w), smoothstep(.06, .24, band + streak * .4) * mix(.45, .30, uSkyRim.w) * smoothstep(.05, .2, h));
  c += skyGlow(dir);
  if (uSeaTint.w > 0.) {
    // Stars: flecks of body colour, one to some cells of a net that turns with the sky, few of them large.
    vec2 net = vec2(deg.x * cos(radians(min(el, 80.))), el) / 1.7, id = floor(net);
    vec3 k = hash32(id + floor(deg.x / 60.) * 31.);
    float size = mix(.028, .085, k.z * k.z * k.z), there = step(.62, fract(k.x * 7.3)) * smoothstep(1., 9., el);
    float star = smoothstep(size, size * .35, length(net - id - .2 - k.xy * .6)) * there;
    c = mix(c, vec3(.96, .95, .90), star * uSeaTint.w * (.55 + .45 * sin(uTime * (1. + 2. * k.y) + k.z * 40.)) * smoothstep(.0, .3, .9 - size));
  }

  // Scroll the painted panorama with the breeze. Vary the rate slightly by
  // elevation and keep the change in height bounded so banks stay on the horizon.
  vec2 drift = uBeat.yz;
  float travel = (.52 * drift.x + .21 * drift.y);
  float shear = .85 * (sin(.19 * travel + el * .20) - sin(el * .20));
  float lift = 1.2 * (sin(.12 * drift.y + az * 3.) - sin(az * 3.)) * smoothstep(0., 12., el);
  vec2 uv = vec2((deg.x - travel - shear) / ${TILE_AZ}., (el - lift) / ${TILE_EL}.);
  vec2 dx = dFdx(uv), dy = dFdy(uv);
  dx.x -= round(dx.x); // the azimuth jumps by whole tiles behind the viewer
  dy.x -= round(dy.x);
  vec4 cloud = textureGrad(uCloudTex, uv, dx, dy);
  // Fewer clouds: whole banks fade. More clouds: a second, shifted set joins behind the first.
  cloud *= smoothstep(0., .25, uSea.w - .75 * textureLod(uNoiseTex, vec2(uv.x, .5), 0.).g - .05);
  // The sky wash shows through where the white was laid thin.
  cloud *= 1. - .28 * smoothstep(.44, .66, textureLod(uNoiseTex, uv * vec2(9., 2.6), 0.).r);
  vec4 extra = textureGrad(uCloudTex, uv * vec2(1., .8) + vec2(.43, 0.), dx, dy) * sat(uSea.w - 1.);
  cloud += extra * (1. - cloud.a);
  cloud *= step(0., el) * smoothstep(${TILE_EL}., ${TILE_EL - 3}., el);

  float sun = sat(dot(dir, uSun.xyz));
  c = mix(c, uSunCol.rgb * vec3(1., .97, .86), .55 * pow(sun, 14.) * (1. - uSkyRim.w) + .35 * smoothstep(.9985, .9992, sun + band * .0006) * (1. - uSkyRim.w));
  if (uSkyRim.w > 0.) {
    // The disc of the hour: a pale coin with a soft rim, at night the moon with its grey seas.
    float disc = smoothstep(.99895, .99915, sun + band * .0003), seas = smoothstep(.45, .6, textureLod(uNoiseTex, dir.xy * 9., 0.).r) * uSkyLow.w;
    c = mix(c, mix(vec3(1.04, .93, .74), vec3(.93, .94, .90) - seas * .14, uSkyLow.w), disc * uSkyRim.w * (1. - uCloudTint.w));
  }
  vec3 tint = mix(uSunCol.rgb, vec3(1.), uSkyRim.w);
  // Clouds near the sun catch its colour along their feet.
  c = cloud.rgb * mix(vec3(1.), tint, .5) * uCloudTint.rgb + skyGlow(dir) * cloud.a * .8 + c * (1. - cloud.a);
  c = mix(c, SEA_RIM, sat(.5 - dir.y / fwidth(dir.y)));
  writeSurface(c, vec3(0, 1, 0), 0., 0.);
}`;

const CREAM = [0.985, 0.972, 0.935], SHADE = [0.815, 0.85, 0.895], DEEP = [0.745, 0.785, 0.86], VEIL = [0.88, 0.93, 0.935];

/**
 * One cumulus: towers on the crisp side, shoulders and thin strips trailing off on the other, which dissolves into the sky.
 * Returns ordered [puffs, brush] groups; 'billow' paints modelled heads, 'inside' paints only where the cloud already is,
 * 'lift' washes paint away again.
 */
function cumulus(rand, x, y, w, h) {
  const veil = [], strips = [], heads = [], belly = [], lift = [], wisps = [];
  const dir = rand() < 0.7 ? 1 : -1; // where the tail points
  const peak = -0.35 + rand() * 0.2;
  const crown = (u) => (u < peak ? Math.pow(Math.max((u + 1) / (peak + 1), 0), 0.55) : Math.pow(Math.max((1 - u) / (1 - peak), 0), 1.35));
  const puff = (list, u, py, rx, ry, color, alpha, softA, softB, rough) => list.push([x + u * w * dir, py, rx, ry, ...color, alpha, softA, softB, rough, rand()]);
  const head = (px, py, r, foot) => heads.push([px, py, r * (1.1 + rand() * 0.35), r, rand() < 0.3 ? 1 : 0.2, Math.max(0, 0.78 - (py - y) / (h * 0.62)), 0, 0.97, 0.05, foot, 1, rand()]);

  for (let i = 0; i < 6; i++) puff(veil, rand() * 1.1 - 0.2, y + h * (0.1 + rand() * 0.6), w * 0.42, h * 0.36, VEIL, 0.42, 0.6, 1, 1);
  for (let i = 0; i < 7; i++) puff(strips, rand() * 1.9 - 0.6, y + h * (rand() * 0.16 - 0.03), w * (0.25 + rand() * 0.3), h * (0.05 + rand() * 0.05), rand() < 0.45 ? SHADE : CREAM, 0.75, 0.35, 0.9, 1);
  // Low banks far out are only strips.
  const n = h < 1.5 ? 0 : 6 + Math.round((w / h) * 1.3);
  for (let i = 0; i < n; i++) {
    const u = ((i + 0.5) / n) * 2 - 1 + (rand() - 0.5) * 0.3, top = h * crown(u) * (0.62 + 0.38 * rand());
    if (top < h * 0.2) continue;
    // Heads stand in front of each other from the top down, each with smaller ones budding from its crown.
    let r = h * (0.2 + 0.17 * rand()) * (0.5 + 0.5 * crown(u));
    for (let py = y + Math.max(top - r * 0.8, r * 0.3); py > y + r * 0.2; py -= r * (0.75 + rand() * 0.6)) {
      const px = x + (u + (rand() - 0.5) * 0.16) * w * dir;
      head(px, py, r, 0.9);
      for (let k = 0; k < 2; k++) {
        const a = Math.PI * (0.12 + 0.86 * rand()), s = r * (0.28 + 0.3 * rand());
        head(px + Math.cos(a) * r * 1.05, py + Math.sin(a) * r * 0.8, s, 0.8);
      }
      r *= 0.95 + rand() * 0.35;
    }
    puff(belly, u, y + top * (0.02 + rand() * 0.12), r * (1.6 + rand()), r * (0.6 + rand() * 0.5), rand() < 0.4 ? DEEP : SHADE, 0.4 + rand() * 0.25, 0.5, 1, 1);
    // Scraps torn off by the wind.
    if (rand() < 0.5) puff(wisps, u * 1.25, y + top * (0.5 + rand() * 0.75), r * (0.5 + rand() * 0.6), r * (0.1 + rand() * 0.14), VEIL, 0.7, 0.3, 0.9, 1.9);
  }
  heads.sort((a, b) => b[1] - b[3] * 0.4 - (a[1] - a[3] * 0.4));
  for (let i = 0; i < 4; i++) puff(lift, 0.45 + rand() * 0.65, y + h * (0.1 + rand() * 0.4), w * 0.2, h * 0.14, CREAM, 0.45, 0.25, 1, 1.2);
  for (let i = 0; i < 7; i++) puff(lift, rand() * 2 - 1, y + h * 0.02, w * 0.32, h * 0.2, CREAM, 0.5, 0.9, 1, 1);
  return [[veil, 'over'], [wisps, 'over'], [heads, 'billow'], [belly, 'inside'], [lift, 'lift'], [strips, 'over']];
}

function paintClouds(ctx) {
  const { gl } = ctx;
  const tex = createTexture(gl, { w: TEX_W, h: TEX_H, wrap: 'repeat', mips: true, aniso: 4 });
  const fbo = gl.createFramebuffer();
  gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
  gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
  gl.viewport(0, 0, TEX_W, TEX_H);
  gl.clearColor(0, 0, 0, 0);
  gl.clear(gl.COLOR_BUFFER_BIT);

  const rand = rng(7), clouds = [];
  const bank = (count, y, spread, w, h) => {
    for (let i = 0; i < count; i++) {
      const k = 0.55 + rand() * 0.75;
      clouds.push([((i + rand() * 0.8) / count) * TILE_AZ, y + (rand() - 0.5) * spread, w * k * (0.8 + rand() * 0.5), h * k]);
    }
  };
  // A few high ones, then the banks toward the horizon with the tallest in front.
  bank(3, 13.5, 3, 11, 6);
  bank(5, 1.1, 0.7, 9, 1.1);
  bank(3, 6.5, 2, 12, 6.4);
  bank(4, 1.9, 1, 12.5, 11);

  const quad = new Float32Array([0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1]);
  const mesh = new Mesh(gl, {
    attrs: [
      { loc: 0, size: 2, data: quad },
      ...[8, 9, 10].map((loc) => ({ loc, size: 4, data: new Float32Array(4), divisor: 1, dynamic: true })),
    ],
  });
  const wash = ctx.program('bake-clouds', PUFF_VS, PUFF_FS), billow = ctx.program('bake-billows', PUFF_VS, BILLOW_FS);
  setState(gl, { depth: false, write: false, blend: 'premul' });
  for (const c of clouds) {
    for (const [puffs, brush] of cumulus(rand, ...c)) {
      if (!puffs.length) continue;
      const all = [-TILE_AZ, 0, TILE_AZ].flatMap((dx) => puffs.map((p) => [p[0] + dx, ...p.slice(1)]));
      [8, 9, 10].forEach((loc, i) => mesh.update(loc, new Float32Array(all.flatMap((p) => p.slice(i * 4, i * 4 + 4)))));
      (brush === 'billow' ? billow : wash).use();
      if (brush === 'inside') gl.blendFuncSeparate(gl.DST_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ZERO, gl.ONE);
      else if (brush === 'lift') gl.blendFunc(gl.ZERO, gl.ONE_MINUS_SRC_ALPHA);
      else gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      mesh.draw(all.length);
    }
  }
  generateMips(gl, tex);
  gl.deleteFramebuffer(fbo);
  return tex;
}

export default function create(ctx) {
  const { gl } = ctx;
  const uCloudTex = paintClouds(ctx);
  const prog = ctx.program('sky', VS, FS);
  return {
    name: 'sky',
    drawOpaque() {
      setState(gl, { write: false });
      prog.use().set({ uCloudTex });
      drawFullscreen(gl);
    },
  };
}
