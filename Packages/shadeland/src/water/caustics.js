// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, drawFullscreen, FULLSCREEN_VS, generateMips, setState, Target } from '../core/gl.js';
import { rng } from '../core/math.js';

// A slow net of light, painted into a repeating tile: the edges of a drifting cell web, each edge a loose wash that
// thins out softly, with a narrow bright strand along it that swells where edges meet. Both are stored as heights,
// different for every edge and node, so raising a threshold dissolves whole links instead of dimming the net.
// The way to the nearest edge is stored too: from close by, finer threads are drawn with it, sharp at any distance.
const RES = 1024;
const REPAINT = 20; // tiles per second: the web itself changes slowly, its sway is computed per pixel
const CELLS = 8; // per tile side
const TILE = '11.'; // metres at beach distance, as a GLSL float

chunk('caustics', /* glsl */ `
#include <shore>
#include <noise>
uniform sampler2D uCausticTex; // r: strands, above 1 at bright nodes, g: washes, ba: way to the nearest edge, in cells
vec4 causticTile(vec2 p, float metres, float lod) {
  return textureLod(uCausticTex, p / metres, max(lod - log2(metres), 0.));
}
// A line of light \`wide\` metres to each side; thinner than a pixel it dims instead of breaking up.
float thread(float off, float wide, float px) {
  float hair = px * .6, reach = max(wide, hair);
  return (1. - smoothstep(reach - hair, reach + hair, off)) * sat(wide / hair);
}
// Light the water surface focuses on something at groundXZ lying \`depth\` metres under water; px: metres per pixel on the surface.
// Screen it over the painted colour: c += light * (1. - c). Already scaled by the user's caustic strength.
vec3 causticsAt(vec2 groundXZ, float depth, float px) {
#ifdef ISLAND_IMMERSED
  // With the eye under water there is no air/water interface on the way
  // to the receiver. The light still fades as the sun path gets longer.
  float fade = smoothstep(.02, .32, depth) * exp(-.13 * depth) * (1. - smoothstep(5., 10., depth)) * uSea.y;
#else
  // At grazing angles refraction smears the net into bars along the line of sight, so it fades out there.
  vec3 eye = normalize(uCamPos.xyz - vec3(groundXZ.x, uWave.x, groundXZ.y));
  float fade = smoothstep(.06, .42, depth) * (1. - smoothstep(2.3, 4.4, depth)) * uSea.y;
  fade *= smoothstep(.10, .34, eye.y);
#endif
  if (fade < .004) return vec3(0.);
  // Every passing wave carries the net shoreward and back, and wakes the links it runs over.
  float e = 2.;
  vec4 shore = shoreAt(groundXZ);
  vec2 sea = vec2(shoreAt(groundXZ + vec2(e, 0)).g, shoreAt(groundXZ + vec2(0, e)).g) - shore.g;
  sea /= max(length(sea), e * .5);
  float ph = uBeat.x + (textureLod(uNoiseTex, groundXZ / 150., 0.).g - .5) * .9 + shore.g / (uWave.y * 2.5);
  float swing = sin(ph * TAU) + .28 * sin(ph * TAU * 2. + .7);
  float pulse = pow(.5 + .5 * cos(ph * TAU - .5), 3.);
  vec2 p = groundXZ - sea * swing * .15;
  // A broad bend keeps the repeats of the tile from lining up; the shift lays its links where the painting has them.
  p += (textureLod(uNoiseTex, groundXZ / 47., 5.).rg - .5) * 4. + vec2(.5, 9.5);
#ifdef ISLAND_IMMERSED
  // Keep the web at its physical size. Only filter its fine detail with distance.
  float level = 0., size = ${TILE}, k = 0.;
  px = max(px, 1e-4);
#else
  // Seen from further away the net is painted with larger cells; two sizes blend so zooming never makes it slide.
  float level = clamp(log2(uFocus.w / 19.), 0., 2.), size = exp2(floor(level)) * ${TILE}, k = smoothstep(.3, .7, fract(level));
  // The floor is further away than the surface.
  px = max(px, 1e-4) * (1. + depth * uSea.z / max(uCamPos.y - uWave.x, .3));
  #endif
  float lod = log2(px * ${RES}.) - .2;
  vec4 t = causticTile(p, size, lod);
  float quiet = textureLod(uNoiseTex, groundXZ / (size * 2.27) + vec2(.523, .080), 2.).r;
  if (k > .01) {
    t.rg = mix(t.rg, causticTile(p, size * 2., lod).rg, k);
    quiet = mix(quiet, textureLod(uNoiseTex, groundXZ / (size * 4.54) + vec2(.523, .080), 2.).r, k);
  }
  // Areas a few metres wide where the web rests; more of them in distant views, where the net is thin and hardly sparks.
  float far = sat(level * .7);
  float shoal = smoothstep(1.3, .7, depth), rest = smoothstep(.53, .40, quiet - .10 * far) * (1. - .9 * shoal);
  float deep = smoothstep(.8, 2.4, depth);
  // The painter loses a third of the web: broad stretches dissolve, and what is left swells and pales along every link.
  vec2 broad = textureLod(uNoiseTex, p / 14.3 + vec2(.45, .70), 3.).rg;
  float lost = smoothstep(.47, .57, broad.g) * (1. - rest) * (1. - .7 * far);
  float swell = mix(smoothstep(.36, .62, textureLod(uNoiseTex, p / 4.95 + vec2(.12, .58), 3.).r), .6, far) * (1. - .8 * lost);
  float low = -.06 + .15 * deep + .14 * rest + .06 * far - .10 * pulse + .18 * lost;
  float strand = smoothstep(low, low + .46, t.r) * mix(.5, 1., swell), node = smoothstep(.9, 1.5, t.r) * swell;
  // A flat glaze with a clear edge, laid over a softer one.
  float veil = .65 * smoothstep(low + .13, low + .22, t.g) + .35 * smoothstep(low + .04, low + .60, t.g);
  veil *= (1.4 + .4 * shoal) * mix(.36, 1.2, swell);
  // Cream turns to aqua over a hand's breadth and more, sooner in deeper water.
  float aqua = smoothstep(.20, .55, broad.r * 1.5 - .25 + smoothstep(.3, 1.4, depth) * .62 - .30);
  vec3 wash = mix(vec3(.64, .48, .14), vec3(.08, .46, .42), aqua), bright = mix(vec3(.98, .89, .52), vec3(.34, .84, .77), aqua);
  float near = smoothstep(.0190, .0100, px) * (1. - k);
  // At rest and from afar the web sinks back as a whole, so no arm is left hanging in open water.
  float calm = (1. - .84 * rest) * (1. - .5 * far);
  vec3 light = wash * veil * .50 * calm;
  light = mix(light, bright, strand * (.86 + .14 * pulse) * (1. - .14 * deep) * calm * (1. - near));
  light = mix(light, mix(vec3(.97, .92, .72), vec3(.62, .93, .84), aqua), node * smoothstep(.50, .25, low) * calm * (1. - .7 * far) * (1. - near));
  if (near > 0.) {
    // From close by a ribbon comes apart into loose strokes that wind around each other, the windows show a finer net,
    // and hairlines flicker inside that one. Everything bends with the same slow sway.
    float cell = size / ${CELLS}.;
    vec2 bend = vec2(sin(dot(p, vec2(3.7, 9.3)) + uTime * .50) + .5 * sin(dot(p, vec2(-15.1, 6.3)) - uTime * .37),
                     sin(dot(p, vec2(-8.1, 4.9)) - uTime * .43) + .5 * sin(dot(p, vec2(6.7, 13.9)) + uTime * .31));
    vec2 vary = smoothstep(.34, .64, textureLod(uNoiseTex, p / 2.3, 2.).rg);
    float dry = textureLod(uNoiseTex, p / .55, 3.).r - .5;
    float hub = smoothstep(.22, .55, textureLod(uCausticTex, p / size, 3.2).r);
    float body = smoothstep(low - .06, low + .20, t.g) * calm * mix(.22 + .10 * shoal, 1., swell);
    // Three strokes with a crisp edge each: a wide one in the colour of the ribbon, one in the other colour, the brilliant core.
    vec3 off = vec3(length(causticTile(p + bend * .022, size, lod).ba), length(causticTile(p - bend.yx * .026, size, lod).ba), length(t.ba)) * cell;
    float a = thread(off.x, mix(.010 + .012 * shoal, .066, vary.x * mix(.5, 1., swell)) + .022 * hub + dry * .012, px);
    float b = thread(off.y, mix(.003, .019, vary.y) + .010 * hub + dry * .007, px);
    float c = thread(off.z, mix(.0030, .0150, vary.x * swell) + .014 * hub * hub + dry * .004, px);
    // Bristles leave hairs along the strokes.
    vec2 hairs = smoothstep(.40, .56, vec2(textureLod(uNoiseTex, vec2(off.x * 11., (p.x + p.y) * .21), log2(px * 5600.)).r,
                                           textureLod(uNoiseTex, vec2(off.y * 13. + .4, (p.x - p.y) * .23), log2(px * 6600.)).g));
    hairs = mix(vec2(1.), .45 + .55 * hairs, smoothstep(.0045, .0018, px));
    a *= hairs.x;
    b *= hairs.y;
    vec3 other = mix(bright, mix(vec3(.30, .80, .74), vec3(.80, .72, .46), aqua), .7);
    vec3 close = mix(light, bright * .86, a * (.74 + .16 * shoal) * body);
    close = mix(close, other * .92, b * .66 * body);
    close = mix(close, mix(vec3(.97, .92, .74), vec3(.70, .93, .84), aqua), c * mix(.85, 1., hub) * body);
    light = mix(light, close, near);

    float near2 = smoothstep(.0095, .0035, px), near3 = smoothstep(.0046, .0018, px);
    float open = smoothstep(.32, .54, textureLod(uNoiseTex, p / 3.1 + .4, 2.).r) * (1. - .85 * veil);
    if (near2 > 0.) {
      vec2 q = vec2(-p.y, p.x) * 4.3 + bend.yx * .10;
      q += .11 * sin(q.yx * vec2(4.9, 5.7) + vec2(.6, 2.1));
      float knot = smoothstep(.16, .5, textureLod(uCausticTex, q / size, 3.2).r);
      vec4 u = causticTile(q, size, lod + 2.1);
      float wide = mix(.0014, .0058, vary.y) + .006 * knot + dry * .003;
      light += (wash * mix(.42, .80, knot) * thread(length(u.ba) * cell / 4.3, wide, px) + wash * .20 * smoothstep(.1, .8, u.g)) * open * near2;
    }
    if (near3 > 0.) {
      vec2 q = p.yx * 17.7 + bend * .5;
      q += .11 * sin(q.yx * vec2(5.3, 4.7) + vec2(1.6, .4));
      float flick = smoothstep(-.6, .9, sin(uTime * 1.1 + vary.x * 9. + p.x * 5.));
      light += wash * thread(length(causticTile(q, size, lod + 4.15).ba) * cell / 17.7, .0008 + .0010 * vary.x, px) * .62 * flick * near3 * (.20 + .80 * vary.y);
    }
  }
  // The resting floor is laid in flat aqua patches with one crisp edge.
  float plate = textureLod(uDabTex, groundXZ / (size * 1.1), 2.5).g;
  light += vec3(.02, .15, .15) * rest * smoothstep(.3, .9, depth) * smoothstep(.56, .60, plate) * smoothstep(.80, .60, plate) * (1. - veil);
  return min(light * fade, vec3(.94));
}
`);

const FS = /* glsl */ `
#include <frame>
#include <noise>
uniform vec4 uSites[${CELLS * CELLS}]; // position inside the cell, random, slow pulse
uniform float uClock;
in vec2 vUv;
out vec4 o;
int wrap(ivec2 c) { c = (c % ${CELLS} + ${CELLS}) % ${CELLS}; return c.y * ${CELLS} + c.x; }
void main() {
  // Smooth waves that repeat with the tile bow the straight edges of the web.
  vec2 u = vUv * TAU, drift = uClock * vec2(.031, .023);
  vec2 bend = vec2(sin(u.y * 2. + 1.4 * sin(u.x - drift.x)) + .7 * sin(u.x * 3. - u.y * 4. + drift.y) + .22 * sin(u.y * 9. + u.x * 5.),
                   sin(u.x * 3. + 1.2 * sin(u.y + drift.y)) + .7 * sin(u.y * 4. + u.x * 3. - drift.x) + .22 * sin(u.x * 10. - u.y * 4.));
  vec2 q = vUv * ${CELLS}. + bend * .15, f = fract(q);
  // Where the bend stretches the web, distances shrink back so ribbons keep their width.
  vec2 qx = dFdx(q), qy = dFdy(q);
  float even = clamp(${RES / CELLS}. * sqrt(abs(qx.x * qy.y - qx.y * qy.x)), .4, 2.);
  ivec2 c = ivec2(floor(q)), home = ivec2(0);
  vec2 near = vec2(0.);
  float best = 9.;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 r = vec2(x, y) + uSites[wrap(c + ivec2(x, y))].xy - f;
    float d = dot(r, r);
    if (d < best) { best = d; near = r; home = ivec2(x, y); }
  }
  // Distances to the two closest edges of this cell: both vanish at a node.
  float e1 = 9., e2 = 9., along = 0.;
  vec2 way = vec2(0.);
  int a = wrap(c + home), b = a, third = a;
  for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
    if (x == 0 && y == 0) continue;
    int id = wrap(c + home + ivec2(x, y));
    vec2 r = vec2(home + ivec2(x, y)) + uSites[id].xy - f, v = normalize(r - near), m = .5 * (near + r);
    float d = dot(m, v);
    if (d < e1) { e2 = e1; third = b; e1 = d; b = id; along = m.x * v.y - m.y * v.x; way = v * d; }
    else if (d < e2) { e2 = d; third = id; }
  }
  e1 /= even; e2 /= even;
  vec4 sa = uSites[a], sb = uSites[b];
  // The same position along the edge from either side of it.
  if (sa.z < sb.z) along = -along;
  float pair = sa.z + sb.z, knot = fract((pair + uSites[third].z) * 17.3);
  vec3 seed = fract(pair * vec3(7.31, 23.7, 41.9));
  float beat = .5 * (sa.w + sb.w), node = exp(-e2 * 7.);
  float loose = vnoise(vec2(along * 3.2 + 40., seed.y * 97.)), patchy = vnoise(vec2(along * 5.5 + 80., seed.z * 89.));
  float bristle = texture(uDabTex, vUv * 5.).a - .5;
  // Strands run along one side of their wash and taper to a hair between the nodes, but never end in open water.
  float side = (vnoise(vec2(along * 2.6 + 20., seed.x * 71.)) - .5) * .05 * (1. - node), off = abs((sa.z < sb.z ? -e1 : e1) - side);
  float opaque = mix(mix(.006, .017, smoothstep(.30, .75, patchy * .6 + seed.x * .5)), .014 + .027 * knot * (.6 + .4 * beat), node);
  float thin = mix(.030 + .070 * loose, .095, node);
  float rank = mix(.34 + .66 * seed.x, .40 + .55 * knot, smoothstep(.25, .7, node));
  o.r = (1. - smoothstep(opaque - .007, opaque + .009, off + bristle * .008)) * rank * mix(mix(.55, 1., smoothstep(.3, .7, loose)), 1., node) * (.88 + .24 * bristle);
  o.g = exp(-e1 * e1 / (thin * thin)) * rank * (.72 + .28 * patchy + .2 * bristle);
  // Three nodes in five carry a small bright dab.
  float size = .075 * step(.4, knot) * (.6 + .4 * beat);
  o.r += .6 * smoothstep(size + .006, size - .006, .5 * (e1 + e2) + e1 * .8 + bristle * .03) * step(.01, size);
  o.ba = way / even;
}`;

export default function create(ctx) {
  const { gl, shared } = ctx;
  const target = new Target(gl, { w: RES, h: RES, color: ['rgba16f'], wrap: 'repeat', mips: true });
  shared.uCausticTex = target.color[0];
  const prog = ctx.program('caustic-tile', FULLSCREEN_VS, FS);
  const rand = rng(47);
  const seeds = Array.from({ length: CELLS * CELLS }, () => Array.from({ length: 7 }, rand));
  const sites = new Float32Array(CELLS * CELLS * 4);
  let painted = -1;
  return {
    name: 'caustics',
    prepass() {
      const t = Math.floor(ctx.time * REPAINT) / REPAINT;
      if (t === painted || ctx.params.caustics <= 0) return;
      painted = t;
      seeds.forEach(([x, z, id, fx, fz, a, b], i) => {
        sites[i * 4] = 0.14 + 0.72 * x + 0.085 * Math.sin(t * (0.22 + 0.3 * fx) + a * 6.283);
        sites[i * 4 + 1] = 0.14 + 0.72 * z + 0.085 * Math.sin(t * (0.22 + 0.3 * fz) + b * 6.283);
        sites[i * 4 + 2] = id;
        sites[i * 4 + 3] = 0.5 + 0.5 * Math.sin(t * (0.5 + 0.5 * a) + b * 6.283);
      });
      target.bind();
      setState(gl, { depth: false, write: false });
      prog.use().set({ uSites: sites, uClock: t });
      drawFullscreen(gl);
      generateMips(gl, target.color[0]);
    },
  };
}
