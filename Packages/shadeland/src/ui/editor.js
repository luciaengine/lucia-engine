// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { drawFullscreen, FULLSCREEN_VS, Mesh, setState, Target } from '../core/gl.js';
import { add, clamp, dot, lerp, rad, scale, smoothstep, sub, TAU } from '../core/math.js';
const SCULPT = ['size', 'strength'], SCATTER = ['size', 'density'];
const SMOOTH = 'Shift smooths', EACH = 'Press for one, drag for many';

// `does` explains the tool, `shift` what the Shift key changes.
// `glyph` is the little pen mark at the brush centre: line segments in px, y up, drawn in `mark` colour.
export const TOOLS = {
  look: { label: 'Look', key: 'Esc', does: 'Drag turns, scroll zooms, double-click goes close, Shift and right-drag moves' },
  raise: { group: 'sculpt', label: 'Raise', key: '1', options: SCULPT, does: 'Hold to pull up land', shift: 'Shift lowers', glyph: [0, 13, 0, 36, -7, 28, 0, 36, 7, 28, 0, 36] },
  lower: { group: 'sculpt', label: 'Lower', key: '2', options: SCULPT, does: 'Hold to dig down', shift: 'Shift raises', glyph: [0, 13, 0, 36, -7, 21, 0, 13, 7, 21, 0, 13] },
  push: { group: 'sculpt', label: 'Push', key: '3', options: SCULPT, does: 'Drag to move the land', shift: SMOOTH, glyph: [14, 0, 36, 0, 28, 7, 36, 0, 28, -7, 36, 0] },
  smooth: { group: 'sculpt', label: 'Smooth', key: '4', options: SCULPT, does: 'Rub to soften bumps', glyph: [-14, 18, -5, 24, -5, 24, 5, 18, 5, 18, 14, 24] },
  flatten: { group: 'sculpt', label: 'Flatten', key: '5', options: SCULPT, does: 'Levels to where you start', shift: SMOOTH, glyph: [-14, 13, 14, 13, 0, 36, 0, 20, -6, 26, 0, 20, 6, 26, 0, 20] },
  cliff: { group: 'sculpt', label: 'Cliff', key: '6', options: ['size', 'strength', 'cliff'], does: 'Lifts a steep plateau', shift: SMOOTH, glyph: [-13, 15, 0, 15, 0, 15, 1, 32, 1, 32, 14, 32] },
  noise: { group: 'sculpt', label: 'Roughen', key: '7', options: SCULPT, does: 'Adds bumps and hollows', shift: SMOOTH, glyph: [-14, 17, -7, 29, -7, 29, 0, 17, 0, 17, 7, 31, 7, 31, 14, 18] },
  'paint-sand': { group: 'paint', label: 'Sand', key: '8', options: SCULPT, does: 'Turns the ground to sand', tint: [0.95, 0.79, 0.56] },
  'paint-grass': { group: 'paint', label: 'Grass', key: '8', options: SCULPT, does: 'Turns the ground to meadow', tint: [0.66, 0.77, 0.42] },
  'paint-rock': { group: 'paint', label: 'Bare rock', key: '8', options: SCULPT, does: 'Turns the ground to rock', tint: [0.79, 0.66, 0.55] },
  'paint-auto': { group: 'paint', label: 'Natural', key: '8', options: SCULPT, does: 'Lets nature decide again', tint: [0.65, 0.8, 0.73] },
  // `foot` is the radius of ground an item keeps for itself, as a share of its scale; `dry` ones need land.
  // `body` is how far it reaches around its foot and how high, in the same way; palms lean, so they reach far.
  rock: { group: 'place', label: 'Rock', key: '9', options: SCATTER, does: EACH, scale: [0.4, 5], foot: 0.5, body: [0.6, 0.8] },
  stack: { group: 'place', label: 'Sea stack', key: '9', options: SCATTER, does: EACH, scale: [3.8, 12], foot: 0.4, body: [0.5, 1.1] },
  palm: { group: 'place', label: 'Palm', key: '9', options: SCATTER, does: EACH, scale: [5, 11], foot: 0.2, dry: true, body: [0.8, 1.2] },
  tree: { group: 'place', label: 'Tree', key: '9', options: SCATTER, does: EACH, scale: [3.5, 8.5], foot: 0.32, dry: true, body: [0.65, 1.2] },
  bush: { group: 'place', label: 'Bush', key: '9', options: SCATTER, does: EACH, scale: [0.8, 3.2], foot: 0.5, dry: true, body: [0.7, 1] },
  plant: { group: 'place', label: 'Plant', key: '9', options: SCATTER, does: EACH, scale: [0.6, 1.5], foot: 0.4, dry: true, body: [0.8, 1.1] },
  shell: { group: 'place', label: 'Shell', key: '9', options: SCATTER, does: EACH, scale: [0.12, 0.34], foot: 0.7 },
  erase: { group: 'place', label: 'Erase', key: '0', options: ['size'], does: 'Removes rocks, plants and grass', glyph: [-6, -6, 6, 6, -6, 6, 6, -6] },
};
// Items that can stand in each other's way; anything set into the blocks of a cliff wall would vanish inside them.
const SOLID = { ...Object.fromEntries(Object.entries(TOOLS).filter(([, t]) => t.foot)), slab: { label: 'Cliff wall', foot: 0.3 } };

const NO_GLYPH = [];
const EDGE = 112; // m from the centre that the brush can reach
const MARGIN = 16; // m beyond it where a pointer still leads the brush along the edge
const TAP = 0.06; // s of work that even the shortest press does
const RINGS = 44;
const CLIMB = 0.27; // m above the tide that ordinary waves reach

const RING_VS = /* glsl */ `
#include <swash>
layout(location = 0) in vec2 aPos;  // along the ring 0..1, side of the line -1..1
layout(location = 8) in vec4 iRing; // centre xz, radius, seed
layout(location = 9) in vec4 iLook; // height source (0 water or ground, 1 ground, 2 uLevel), opacity, dashes, line half width in px
uniform float uLevel, uPx;
out vec4 vLine; // along, distance from the centre line (px), half width (px), dashes
out float vAlpha;
out vec3 vWorld;
vec3 ringAt(float t) {
  // A pen circle: slightly out of round, and its end runs a little past its start.
  float a = t * TAU * 1.05 + iRing.w * TAU;
  float r = iRing.z * (1. + .017 * sin(a * 2. + iRing.w * 40.) + .010 * sin(a * 5. + iRing.w * 17.) + .006 * sin(a * 11. + iRing.w * 9.) + .05 * (t - .5));
  vec2 p = iRing.xy + r * vec2(cos(a), sin(a));
  float h = heightAt(p), y = iLook.x > 1.5 ? uLevel : iLook.x > .5 ? h : max(h, swashAt(p, h).level);
  return vec3(p.x, y + .015 + .0015 * uFocus.w, p.y);
}
void main() {
  vWorld = ringAt(aPos.x);
  vec4 c = uViewProj * vec4(vWorld, 1.), n = uViewProj * vec4(ringAt(aPos.x + .004), 1.);
  vec2 dir = (n.xy / max(n.w, uLens.x) - c.xy / max(c.w, uLens.x)) * uScreen.xy;
  dir = normalize(dir + vec2(1e-5, 0.));
  float w = (iLook.w + 1.) * uPx;
  gl_Position = c + vec4(vec2(-dir.y, dir.x) * aPos.y * w * 2. * uScreen.zw * c.w, 0., 0.);
  float depth = max(uWave.x - vWorld.y, 0.);
  vAlpha = iLook.y * (iLook.x > .5 && iLook.x < 1.5 ? smoothstep(.04, .2, depth) * exp(-depth * .55) : 1.);
  vLine = vec4(aPos.x, aPos.y * (iLook.w + 1.), iLook.w, iLook.z);
}`;

const RING_FS = /* glsl */ `
#include <gread>
#include <noise>
uniform sampler2D uSceneDepth;
uniform vec3 uTint, uPen;
in vec4 vLine;
in float vAlpha;
in vec3 vWorld;
out vec4 o;
void main() {
  float along = vLine.x, d = abs(vLine.y), w = vLine.z;
  float press = vnoise(vec2(along * 17., w * 7.)), dry = vnoise(vec2(along * 210., vLine.y * .8));
  // Pressure swells and thins the line; it starts and ends in a point, and skips a little where it is lightest.
  float taper = smoothstep(0., .05, along) * smoothstep(1., .95, along);
  float pen = min(w * .4, 1.4) * mix(.3, 1., press) * taper;
  float ink = (1. - smoothstep(pen - .7, pen + .7, d)) * mix(1., smoothstep(.12, .5, dry), smoothstep(.45, .1, press));
  float halo = (1. - smoothstep(w - 1.6, w, d + (dry - .5) * w * .35)) * mix(.7, 1., dry);
  float a = max(ink * .95, halo * .8) * vAlpha;
  if (vLine.w > 0.) a *= smoothstep(.31, .25, abs(fract(along * vLine.w) - .5));
  a *= smoothstep(0., .02, along) * smoothstep(1., .98, along);
  // Behind a hill the ring stays visible, faintly.
  float gap = linearDepth(gl_FragCoord.z) - linearDepth(texture(uSceneDepth, gl_FragCoord.xy * uScreen.zw).r);
  a *= mix(1., .28, smoothstep(.1, .5, gap - .012 * uFocus.w));
  o = vec4(mix(uTint, uPen, ink), a);
}`;

const GLYPH_VS = /* glsl */ `
#include <frame>
layout(location = 0) in vec2 aPos;
uniform vec4 uAnchor; // world position, px per css px
out vec2 vPx;
void main() {
  vPx = aPos * 46.;
  vec4 c = uViewProj * vec4(uAnchor.xyz, 1.);
  gl_Position = c + vec4(vPx * uAnchor.w * 2. * uScreen.zw * c.w, 0., 0.);
}`;

const GLYPH_FS = /* glsl */ `
#include <noise>
uniform vec4 uSegs[4];
uniform vec3 uMark;
in vec2 vPx;
out vec4 o;
float seg(vec2 p, vec4 s) {
  if (s == vec4(0)) return 1e3;
  vec2 a = p - s.xy, b = s.zw - s.xy;
  return length(a - b * sat(dot(a, b) / dot(b, b)));
}
void main() {
  vec2 p = vPx + (vec2(vnoise(vPx * .16), vnoise(vPx * .16 + 9.)) - .5) * 1.8;
  float d = min(min(seg(p, uSegs[0]), seg(p, uSegs[1])), min(seg(p, uSegs[2]), seg(p, uSegs[3])));
  float ink = 1. - smoothstep(1.0, 2.2, d), halo = 1. - smoothstep(3.2, 4.8, d);
  o = vec4(mix(vec3(.985, .955, .89), uMark, ink), max(ink, halo * .85));
}`;

// What only the GPU knows: how far away the things at the pointer and in the middle of the picture are,
// and how high the waves climb the beach at the brush.
const PROBE_FS = /* glsl */ `
#include <gread>
#include <swash>
uniform sampler2D uSceneDepth;
uniform vec4 uAt;      // pointer in pixels, brush xz
uniform float uSpread; // pixels between the samples
out vec4 o;
float nearest(vec2 at) {
  ivec2 last = ivec2(uScreen.xy) - 1;
  float z = uLens.y;
  // Leaves have gaps: the nearest thing around the point counts.
  for (int k = 0; k < 9; k++) {
    ivec2 q = ivec2(at + (vec2(k % 3, k / 3) - 1.) * uSpread);
    z = min(z, linearDepth(texelFetch(uSceneDepth, clamp(q, ivec2(0), last), 0).r));
  }
  return z;
}
void main() {
  // Wave 0 is a full-sized one. Waves are drawn larger from afar, which must not move the line where plants can stand.
  float climb = runup(0., uAt.zw, shoreAt(uAt.zw).b) / (1. + .7 * uPaint.w);
  o = vec4(nearest(uAt.xy), nearest(uScreen.xy * .5), climb, 1.);
}`;

export default function create(ctx) {
  const { gl, canvas, camera, params, terrain } = ctx;

  const calm = { matches: false };
  const brushUniform = ctx.frame.get('uBrush');
  const options = { size: 0.58, strength: 0.45, density: 0.5, cliff: 6 };
  // Below the smallest radius a brush would fall between the cells of the terrain.
  const radius = () => clamp(0.04 * 15 ** options.size * Math.max(camera.pose.dist * camera.tanHalf, 1.5), 0.4, 42);
  /** Size of an item to be placed (m) for a position of the slider. */
  const sizeAt = (k) => lerp(...TOOLS[tool].scale, clamp(k) ** 1.6);

  let tool = 'look', width = canvas.clientWidth, height = canvas.clientHeight;
  const pointer = { x: 0, y: 0, inside: false, shift: false, touch: false };
  const hit = {}, spot = {}, spotB = {};
  const rayAt = (x, y) => camera.ray((x / width) * 2 - 1, 1 - (y / height) * 2);
  /** Meets a ray with the level plane at `y`. */
  function onPlane(ray, y, out) {
    const t = (y - ray.origin[1]) / ray.dir[1];
    if (!(t > 0) || t > camera.pose.dist * 9) return false;
    out.x = ray.origin[0] + ray.dir[0] * t; out.y = y; out.z = ray.origin[2] + ray.dir[2] * t; out.t = t;
    return true;
  }
  /** What the pointer appears to touch: the ground, or the sea where it lies in front. */
  function onSurface(ray, out) {
    const g = terrain.raycast(ray.origin, ray.dir);
    if (g && g[1] >= params.tide) {
      out.x = g[0]; out.y = g[1]; out.z = g[2];
      out.t = Math.hypot(g[0] - ray.origin[0], g[1] - ray.origin[1], g[2] - ray.origin[2]);
      return true;
    }
    return onPlane(ray, params.tide, out);
  }

  const sight = { target: new Target(gl, { w: 1, h: 1, color: ['rgba32f'], filter: 'nearest' }), buffer: gl.createBuffer(), data: new Float32Array(4), fence: null, eye: null, ray: null, cos: 1, thing: null, middle: Infinity, x: 0, z: 0, climb: CLIMB };
  gl.bindBuffer(gl.PIXEL_PACK_BUFFER, sight.buffer);
  gl.bufferData(gl.PIXEL_PACK_BUFFER, 16, gl.STREAM_READ);
  gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null);
  const sightProgram = ctx.program('look-probe', FULLSCREEN_VS, PROBE_FS);
  const sightUniforms = { uAt: new Float32Array(4), uSpread: 1, uSceneDepth: null };
  /** Looks into the depth of the finished picture. The answer arrives a few frames later, so nothing ever waits for the GPU. */
  function askSight() {
    if (sight.fence) return;
    const px = canvas.width / width, { uAt } = sightUniforms;
    sight.eye = camera.eye;
    sight.ray = rayAt(pointer.x, pointer.y).dir;
    sight.cos = dot(sight.ray, camera.fwd);
    uAt[0] = pointer.x * px; uAt[1] = canvas.height - pointer.y * px; uAt[2] = brush.x; uAt[3] = brush.z;
    sightUniforms.uSpread = 5 * px;
    sightUniforms.uSceneDepth = ctx.targets.gbuffer.depth;
    sight.target.bind();
    setState(gl, { depth: false, write: false });
    sightProgram.use().set(sightUniforms);
    drawFullscreen(gl);
    gl.bindBuffer(gl.PIXEL_PACK_BUFFER, sight.buffer);
    gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.FLOAT, 0);
    gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null);
    sight.fence = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
  }
  function hearSight() {
    if (!sight.fence || gl.clientWaitSync(sight.fence, 0, 0) === gl.TIMEOUT_EXPIRED) return;
    gl.deleteSync(sight.fence);
    sight.fence = null;
    gl.bindBuffer(gl.PIXEL_PACK_BUFFER, sight.buffer);
    gl.getBufferSubData(gl.PIXEL_PACK_BUFFER, 0, sight.data);
    gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null);
    const [depth, middle, climb] = sight.data, { uAt } = sightUniforms;
    sight.thing = add(sight.eye, scale(sight.ray, depth / sight.cos));
    sight.middle = middle;
    sight.x = uAt[2]; sight.z = uAt[3]; sight.climb = climb;
  }
  const surfaceAt = (x, z) => Math.max(terrain.heightAt(x, z), params.tide);
  // ---- Brush --------------------------------------------------------------------------------------------------
  const brush = { x: 0, y: 0, z: 0, on: false, edge: false };
  const step = { tool: '', x: 0, z: 0, radius: 1, strength: 0, dt: 0, level: 0, dx: 0, dz: 0 };
  const pushDir = [1, 0];
  // The next item: `luck` varies the size it takes from the slider; `fit` is the size that has room under the brush, 0 if none has; `block` says why.
  const next = { scale: 1, luck: 0, yaw: 0, fit: 0, block: '' };
  const latest = { x: 0, z: 0, reach: 0 }; // the item just placed; the brush does not complain about it
  // { px, pz: last brush position, level: height where it began, splash: seconds to the next one, time: seconds worked, placed,
  // plucked: { x, y, at }: where the pointer was and when the eraser last took something from under it }
  let stroke = null;
  let lastRay = null;
  let rest = null; // { x, y: pointer where sculpting ended, left: it has moved on since, free: the camera has }

  /** Tool in effect, with Shift taken into account. */
  function effective() {
    if (!pointer.shift || TOOLS[tool].group !== 'sculpt') return tool;
    return tool === 'raise' ? 'lower' : tool === 'lower' ? 'raise' : 'smooth';
  }
  function rollNext() {
    if (!TOOLS[tool].scale) return;
    next.luck = (Math.random() - 0.5) * 0.3;
    next.yaw = Math.random() * TAU;
    next.scale = sizeAt(options.size + next.luck);
  }

  function aim() {
    const ray = rayAt(pointer.x, pointer.y);
    const looking = tool === 'look';
    brush.on = !looking && (pointer.inside || !!stroke);
    brush.edge = false;
    if (looking) rest = null;
    if (rest) {
      // Land that has risen under the pointer must not pull the brush up its slope: the next press goes on where this one ended.
      rest.left ||= Math.hypot(pointer.x - rest.x, pointer.y - rest.y) > (pointer.touch ? 24 : 6);
      rest.free ||= Math.hypot(...sub(ray.origin, lastRay.origin)) > 0.01 * camera.pose.dist;
      if (!brush.on) return;
      if (!rest.left && !rest.free) return void (brush.y = surfaceAt(brush.x, brush.z));
      if (pointer.touch) rest = null; // a finger comes down where it wants to work
    }
    if (!brush.on) { lastRay = ray; return; }
    const met = onSurface(ray, hit), out = met ? Math.max(Math.abs(hit.x), Math.abs(hit.z)) - EDGE : 0, found = met && out < MARGIN;
    brush.edge = out > 0;
    if ((rest || (stroke && TOOLS[tool].group === 'sculpt')) && lastRay && onPlane(lastRay, brush.y, spot) && onPlane(ray, brush.y, spotB)) {
      // While land rises under a resting pointer the brush stays put instead of creeping up the new slope toward the
      // viewer; as the pointer travels, the brush finds its way back under it.
      const dx = spotB.x - spot.x, dz = spotB.z - spot.z;
      const travel = (Math.hypot(dx, dz) * height) / (2 * spotB.t * camera.tanHalf), pull = found ? 1 - Math.exp(-travel / 130 - (rest?.free ? ctx.dt * 6 : 0)) : 0;
      brush.x = clamp(lerp(brush.x + dx, hit.x, pull), -EDGE, EDGE);
      brush.z = clamp(lerp(brush.z + dz, hit.z, pull), -EDGE, EDGE);
      if (rest && Math.hypot(brush.x - hit.x, brush.z - hit.z) < radius() * 0.02) rest = null;
    } else {
      rest = null;
      if (found) { brush.x = clamp(hit.x, -EDGE, EDGE); brush.z = clamp(hit.z, -EDGE, EDGE); }
      else brush.on = !!stroke;
    }
    brush.y = surfaceAt(brush.x, brush.z);
    lastRay = ray;
    if (brush.on && TOOLS[tool].scale) measure();
  }

  function splash(x, z, r, strength) {
    if (terrain.heightAt(x, z) < params.tide) ctx.modules.ripples?.splash(x, z, r, strength);
  }

  function startStroke() {
    aim();
    if (!brush.on) return;
    rest = null;
    lastRay = rayAt(pointer.x, pointer.y);
    ctx.world.begin();
    stroke = { px: brush.x, pz: brush.z, level: brush.y, splash: 0, time: 0, placed: false, plucked: null };
  }
  function endStroke() {
    if (!stroke) return;
    ctx.world.commit();
    stroke = null;
    if (TOOLS[tool].group === 'sculpt') rest = { x: pointer.x, y: pointer.y, left: false, free: false };
  }

  function sculpt(dt) {
    const r = radius(), s = options.strength, now = effective(), dx = brush.x - stroke.px, dz = brush.z - stroke.pz;
    const moved = Math.hypot(dx, dz), n = Math.min(3, Math.ceil(moved / (r * 0.6)) || 1);
    step.tool = now;
    step.radius = r;
    // Raising scales with the brush, so a wide brush builds a hill in the time a small one builds a mound; below 1 m it works gently, at the pace of a close view.
    step.strength = now === 'raise' || now === 'lower' || now === 'cliff' ? s * Math.min(3.4 * r * r, 2.7 + 0.75 * r, 11) : now === 'push' ? 0.3 + 0.7 * s : s;
    step.level = now === 'cliff' ? stroke.level + options.cliff : stroke.level;
    step.dt = dt / n;
    step.dx = dx / n;
    step.dz = dz / n;
    for (let i = 1; i <= n; i++) {
      step.x = stroke.px + (dx * i) / n;
      step.z = stroke.pz + (dz * i) / n;
      apply({ ...step });
    }
    if (moved > r * 0.01) {
      const k = Math.min(1, moved / (r * 0.3));
      pushDir[0] = lerp(pushDir[0], dx / moved, k);
      pushDir[1] = lerp(pushDir[1], dz / moved, k);
    }
    stroke.px = brush.x;
    stroke.pz = brush.z;
    stroke.splash -= dt;
    if (stroke.splash <= 0 && TOOLS[now].group === 'sculpt') {
      stroke.splash = 0.22;
      const a = Math.random() * TAU, q = Math.sqrt(Math.random()) * r * 0.8;
      splash(brush.x + Math.cos(a) * q, brush.z + Math.sin(a) * q, clamp(r * 0.3, 0.3, 3), 0.006 + 0.01 * s);
    }
  }

  const CORE = 0.35; // share of two neighbours' feet that may not overlap when the user picks the spot
  const spacing = () => lerp(3.4, 1.08, options.density);
  /** Why a plant cannot stand here: water, or sand that the waves keep wet. Empty where it can. */
  function wet(x, z) {
    if (!TOOLS[tool].dry) return '';
    const above = terrain.heightAt(x, z) - params.tide, climb = Math.hypot(x - sight.x, z - sight.z) < 12 ? sight.climb : CLIMB;
    return above < 0 ? 'Needs dry land' : above < Math.max(climb, 0.15) ? 'Too close to the waves' : '';
  }
  /**
   * Largest size up to `scale` that has room on a spot; not positive when a neighbour covers it, or would bury it. Distances are in summed
   * foot radii, `same` to items of its own kind and `other` to the rest. Things much smaller than the item never stand in its way.
   */
  function room(x, z, scale, same, other) {
    const { foot } = TOOLS[tool], minor = scale * foot * 0.35;
    let fit = scale, depth = 0, tomb = '';
    for (const type in SOLID) {
      const gap = type === tool ? same : other, { dry, label } = SOLID[type], block = `Too close to a ${label.toLowerCase()}`;
      for (const i of ctx.scatter.items[type]) {
        const theirs = i.scale * SOLID[type].foot;
        if (i.hidden || theirs < minor) continue;
        const dx = i.x - x, dz = i.z - z, d = dx * dx + dz * dz, reach = (fit * foot + theirs) * gap;
        if (d >= reach * reach && d >= theirs * theirs) continue;
        const away = Math.sqrt(d);
        if (!dry && theirs - away > depth) { depth = theirs - away; tomb = block; }
        if (away >= reach) continue;
        fit = (away / gap - theirs) / foot;
        next.block = block;
        if (fit <= 0) return fit;
      }
    }
    if (fit * foot > depth * 2) return fit;
    next.block = tomb;
    return 0;
  }
  /** Finds out what can stand on the very spot under the brush: a deliberate press may crowd its neighbours and settle for a smaller size. */
  function measure() {
    next.fit = 0;
    next.scale = sizeAt(options.size + next.luck); // the slider may have moved
    if ((next.block = wet(brush.x, brush.z))) return;
    const fit = room(brush.x, brush.z, next.scale, CORE, CORE);
    if (fit >= TOOLS[tool].scale[0]) next.fit = fit;
    else if (Math.hypot(brush.x - latest.x, brush.z - latest.z) < latest.reach) next.block = '';
  }
  function drop(x, z, scale) {
    const foot = scale * TOOLS[tool].foot;
    latest.x = x; latest.z = z; latest.reach = foot;
    apply({tool: "erase", x, z, radius: foot * CORE}); // clears the pebbles it lands on
    apply({tool, x, z, scale, yaw: next.yaw});
    splash(x, z, clamp(scale * 0.5, 0.2, 4), clamp(scale * 0.05, 0.02, 0.2));
    rollNext();
  }
  function scatter() {
    if (!stroke.placed) {
      if (!next.fit) return void (latest.reach = 0); // a press that does nothing has to say why
      drop(brush.x, brush.z, next.fit);
      stroke.placed = true;
    } else if (Math.hypot(brush.x - stroke.px, brush.z - stroke.pz) > radius() * 0.03) {
      for (let i = 0; i < 4; i++) {
        const a = Math.random() * TAU, q = Math.sqrt(Math.random()) * radius();
        const x = brush.x + Math.cos(a) * q, z = brush.z + Math.sin(a) * q;
        if (Math.max(Math.abs(x), Math.abs(z)) < EDGE && !wet(x, z) && room(x, z, next.scale, spacing(), 1) === next.scale) drop(x, z, next.scale);
      }
    } else return;
    stroke.px = brush.x;
    stroke.pz = brush.z;
  }

  /** Takes away the thing under the pointer. The brush lies on the ground behind it, often far from its foot. */
  function pluck() {
    const { thing } = sight, { plucked } = stroke;
    if (!thing || (plucked && stroke.time - plucked.at < 0.4 && Math.hypot(pointer.x - plucked.x, pointer.y - plucked.y) < 14)) return;
    const ray = rayAt(pointer.x, pointer.y), d = sub(thing, ray.origin), away = Math.hypot(...d);
    if (dot(d, ray.dir) < away * 0.9995 || (onSurface(ray, spot) && away > spot.t - 0.3)) return; // seen elsewhere, or it is the ground itself
    let closest = 1, found = null;
    for (const type in TOOLS) {
      const { body } = TOOLS[type];
      if (!body) continue;
      for (const i of ctx.scatter.items[type]) {
        const near = Math.hypot(i.x - thing[0], i.z - thing[2]) / (body[0] * i.scale), up = thing[1] - terrain.heightAt(i.x, i.z);
        if (near >= closest || i.hidden || up < 0 || up > body[1] * i.scale) continue;
        closest = near;
        found = { type, x: i.x, z: i.z };
      }
    }
    if (!found) return;
    apply({tool, x: found.x, z: found.z, radius: 1e-3, type: found.type});
    stroke.plucked = { x: pointer.x, y: pointer.y, at: stroke.time };
  }

  function work(dt) {
    const { group } = TOOLS[tool];
    if (tool === 'erase') {
      pluck();
      apply({tool, x: brush.x, z: brush.z, radius: radius()});
      apply({ tool: 'clear', x: brush.x, z: brush.z, radius: radius(), strength: 3, dt });
    } else if (group === 'place') scatter();
    else sculpt(dt);
    stroke.time += dt;
  }

  // ---- Cursor drawing -----------------------------------------------------------------------------------------
  const SEG = 180, strip = new Float32Array((SEG + 1) * 4);
  for (let i = 0; i <= SEG; i++) strip.set([i / SEG, -1, i / SEG, 1], i * 4);
  const ringData = new Float32Array(RINGS * 4), lookData = new Float32Array(RINGS * 4);
  const rings = new Mesh(gl, {
    mode: gl.TRIANGLE_STRIP,
    attrs: [
      { loc: 0, size: 2, data: strip },
      { loc: 8, size: 4, data: ringData, divisor: 1, dynamic: true },
      { loc: 9, size: 4, data: lookData, divisor: 1, dynamic: true },
    ],
  });
  const quad = new Mesh(gl, { mode: gl.TRIANGLE_STRIP, attrs: [{ loc: 0, size: 2, data: new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]) }] });
  const ringProgram = ctx.program('brush-ring', RING_VS, RING_FS), glyphProgram = ctx.program('brush-glyph', GLYPH_VS, GLYPH_FS);
  const CREAM = [0.985, 0.955, 0.89], CORAL = [0.8, 0.36, 0.28], INK = [0.24, 0.227, 0.29];
  const ringUniforms = { uLevel: 0, uPx: 1, uTint: CREAM, uPen: INK, uSceneDepth: null };
  const glyphUniforms = { uAnchor: new Float32Array(4), uSegs: new Float32Array(16), uMark: CORAL };
  let count = 0;
  function ring(x, z, r, seed, source, alpha, dashes, w) {
    const o = count++ * 4;
    ringData[o] = x; ringData[o + 1] = z; ringData[o + 2] = r; ringData[o + 3] = seed;
    lookData[o] = source; lookData[o + 1] = alpha; lookData[o + 2] = dashes; lookData[o + 3] = w;
  }

  function layRings() {
    const { x, z } = brush, r = radius(), now = TOOLS[effective()], scatters = !!now.scale;
    count = 0;
    ringUniforms.uPen = scatters && !next.fit && next.block ? CORAL : INK;
    if (brush.edge) return ring(x, z, r, 0.13, 0, 0.6, 22, 3.4);
    ring(x, z, r, 0.13, 0, 1, scatters || tool === 'erase' ? 34 : 0, now.tint ? 5.5 : 3.4);
    if (now.group === 'sculpt' || now.group === 'paint') {
      ring(x, z, r, 0.13, 1, 0.75, 0, 3);
      ring(x, z, r * 0.5, 0.61, 0, 0.5, 26, 2.2);
    }
    if (now === TOOLS.cliff || (now === TOOLS.flatten && stroke)) {
      ringUniforms.uLevel = (stroke ? stroke.level : brush.y) + (now === TOOLS.cliff ? options.cliff : 0);
      ring(x, z, r * 0.8, 0.37, 2, 0.75, 44, 2.6);
    }
    if (!scatters) return;
    // The next item at its true size, and a sunflower of dots that shows how close the others will stand.
    const mean = sizeAt(options.size) * now.foot;
    if (next.fit || next.block) ring(x, z, (next.fit || now.scale[0]) * now.foot, 0.4, 0, 1, 0, 4.2);
    if (!next.fit) return;
    const gap = Math.max(mean * 2 * spacing(), r / 5.6);
    for (let i = 1; count < RINGS; i++) {
      const q = gap * 0.95 * Math.sqrt(i), a = i * 2.39996 + next.yaw;
      if (q > r * 0.96) break;
      ring(x + Math.cos(a) * q, z + Math.sin(a) * q, Math.min(mean * 0.5, gap * 0.16), (i * 0.37) % 1, 0, 0.8, 0, 2.8);
    }
  }

  function layGlyph() {
    const { uAnchor, uSegs } = glyphUniforms, now = effective(), glyph = TOOLS[now].glyph || NO_GLYPH;
    const bob = stroke && !calm.matches ? Math.sin(ctx.time * 9) * 2.5 : 0;
    uAnchor[0] = brush.x; uAnchor[1] = brush.y; uAnchor[2] = brush.z; uAnchor[3] = canvas.width / width;
    uSegs.fill(0);
    if (now === 'push') {
      // The arrow lies in the picture plane, along the way the ground is being pushed.
      const a = rad(camera.pose.yaw), rx = pushDir[0] * Math.cos(a) - pushDir[1] * Math.sin(a);
      const up = (-pushDir[0] * Math.sin(a) - pushDir[1] * Math.cos(a)) * Math.sin(rad(camera.pose.pitch)), l = Math.hypot(rx, up) || 1;
      for (let i = 0; i < glyph.length; i += 2) {
        uSegs[i] = (glyph[i] * rx - glyph[i + 1] * up) / l;
        uSegs[i + 1] = (glyph[i] * up + glyph[i + 1] * rx) / l;
      }
    } else for (let i = 0; i < glyph.length; i++) uSegs[i] = glyph[i] + (i & 1 ? (now === 'lower' ? -bob : bob) : 0);
    return glyph.length > 0;
  }

  function drawBrush(warming) {
    layRings();
    rings.update(8, ringData);
    rings.update(9, lookData);
    ringUniforms.uPx = canvas.width / width;
    ringUniforms.uTint = TOOLS[tool].tint || CREAM;
    ringUniforms.uSceneDepth = ctx.targets.gbuffer.depth;
    setState(gl, { depth: false, write: false, blend: 'alpha' });
    ringProgram.use().set(ringUniforms);
    rings.draw(count);
    if (!layGlyph() && !warming) return;
    glyphProgram.use().set(glyphUniforms);
    quad.draw();
  }


  // Record resolved operations so a reload never depends on a pointer ray, frame rate or random draw.
  let operations = [], changes = 0;
  ctx.world.onChange(() => changes++);
  function apply(op) {
    const { tool, x, z } = op;
    if (tool === 'erase') ctx.scatter.erase(x, z, op.radius, op.type ? [op.type] : undefined);
    else if (TOOLS[tool]?.scale) ctx.scatter.place(tool, x, z, { scale: op.scale, yaw: op.yaw });
    else terrain.brush(op);
    operations.push(op);
  }
  function finish() {
    if (!stroke) return null;
    if (stroke.time < TAP && brush.on) work(TAP - stroke.time);
    const before = changes;
    endStroke();
    ctx.world.finish();
    return changes === before ? null : { tide: params.tide, wild: params.wild, operations };
  }
  return {
    name: 'editor',
    input({ phase, id, x, y, shift = false, settings = {} }) {
      if (!Object.hasOwn(TOOLS, id)) throw new RangeError('Unknown island tool');
      if (id !== tool && !stroke) { tool = id; rest = null; rollNext(); }
      Object.assign(options, settings);
      width = canvas.clientWidth;
      height = canvas.clientHeight;
      Object.assign(pointer, { x: x * width, y: y * height, shift, inside: phase !== 'leave' });
      if (phase === 'down' && !stroke) { operations = []; startStroke(); }
      if (phase === 'up' || phase === 'leave') return finish();
      return null;
    },
    replay(edit) {
      const { tide, wild } = params;
      params.set('tide', edit.tide);
      params.set('wild', edit.wild);
      ctx.world.begin();
      operations = [];
      for (const op of edit.operations) apply(op);
      ctx.world.finish();
      params.set('tide', tide);
      params.set('wild', wild);
    },
    update(dt) {
      if (ctx.editing === false) { brushUniform.fill(0); return; }
      width = canvas.clientWidth;
      height = canvas.clientHeight;
      hearSight();
      aim();
      if (dt > 0 && stroke && brush.on) work(dt);
      brushUniform.set([brush.x, brush.z, brush.on ? radius() : 0, stroke ? options.strength : 0]);
    },
    drawOverlay() {
      if (ctx.editing !== false && brush.on) { drawBrush(false); if (!ctx.generateAssets) askSight(); }
    },
  };
}
