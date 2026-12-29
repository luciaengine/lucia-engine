// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { InstanceStream, Mesh, setState } from '../core/gl.js';
import { clamp, lerp, normalize, TAU } from '../core/math.js';
import { buildShapes, refine } from './rock-shapes.js';
import './stone.js';

// Seven washes per palette: light, warm light, mid, warm mid, cool shade, warm shade, deep accent.
const PALETTES = {
  sage: ['#c9d0b8', '#dcd6b4', '#9db3a0', '#b3ad86', '#667a8c', '#76837a', '#3d5166'],
  ochre: ['#efc079', '#e8a855', '#cf9145', '#c07c3c', '#76777e', '#93673c', '#4a4e60'],
  umber: ['#cfac78', '#d0924e', '#b08f5c', '#b07e48', '#6c7d86', '#7f7862', '#46566a'],
  moss: ['#6d8f58', '#b3b970', '#7f9f5e', '#8c9a58', '#55775f', '#5f7350', '#3c5a56'],
  cream: ['#efe4c6', '#eed5a2', '#c2b999', '#c9a878', '#7f8b96', '#8d806c', '#525c70'],
  pale: ['#e9ebe2', '#ece1c8', '#bcc3bd', '#c8b69a', '#8796a6', '#918d86', '#5b677b'],
  warm: ['#dcc79a', '#e89a50', '#b5a67a', '#c67f42', '#557090', '#7b6a5c', '#344867'],
  dark: ['#93a196', '#a39f82', '#6d7f7e', '#86806a', '#4a6072', '#59645f', '#30455c'],
  sandstone: ['#f1e8d3', '#efd9b4', '#c0b298', '#cda679', '#949aa2', '#978878', '#666571'],
  cliff: ['#f5dfb3', '#f1c88e', '#c9a679', '#cc9058', '#8f8d95', '#9c8672', '#625a64'],
  slate: ['#e2dfd1', '#e2d1ae', '#aba99f', '#b8a083', '#828c96', '#888079', '#545b68'],
};
const NAMES = Object.keys(PALETTES);
const LAND = ['sandstone', 'cliff', 'slate', 'sandstone'].map((n) => NAMES.indexOf(n));
const CLIFF = NAMES.indexOf('cliff');
const SEABED = new Set(['dark', 'sage', 'moss']); // tints that belong under water
const PAINTS = new Float32Array(NAMES.flatMap((n) => PALETTES[n].flatMap((h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16) / 255))));

const NEAR = 0.8; // apparent width, in half heights of the picture, from which the outline gets notches

// Which sculpted boulder stands for which rock of the reference painting, by the item's `traced` number; the rest use worn boulders.
const CAST = { 0: 'group', 1: 'cream', 2: 'block', 3: 'warm', 9: 'block', 14: 'great', 15: 'cream', 17: 'group', 18: 'cream', 25: 'cream', 26: 'block', 27: 'cream', 28: 'warm', 29: 'cream', 30: 'block', 34: 'group', 35: 'warm' };

const VS = /* glsl */ `
#include <world>
#include <noise>
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aPaint; // distance to the facet border, facet random, outline number, openness of creases
layout(location = 4) in vec4 aFacet; // facet normal, kind (0 worn, 1 cut, 2 grass, 3 wall)
layout(location = 8) in vec4 iPlace; // foot, seed
layout(location = 9) in vec4 iTilt;  // x and z of the quaternion from up to the ground normal, lean toward -z and rise toward +x per unit of the shape
layout(location = 10) in vec4 iSize; // metres along x, y, z, palette + 16 * palette on dry land
layout(location = 11) in vec4 iTurn; // cos and sin of yaw, strata strength, width in metres
vec3 turn(vec3 p) { return vec3(iTurn.x * p.x + iTurn.y * p.z, p.y, iTurn.x * p.z - iTurn.y * p.x); }
vec3 tilt(vec3 v) {
  vec3 q = vec3(iTilt.x, 0., iTilt.y);
  return v + 2. * cross(q, cross(q, v) + sqrt(1. - dot(q, q)) * v);
}
vec3 shear(vec3 p) { p.y *= 1. + iTilt.w * p.x; return p - vec3(0., 0., iTilt.z * p.y); }
vec3 unshear(vec3 n) { return n + vec3(-iTilt.w * aPos.y * n.y, iTilt.z * n.z, 0.); } // the same for normals
#ifdef PAINT
out vec3 vWorld;
out vec3 vNormal;
out vec3 vFacet;
out vec2 vUv;
out vec4 vPaint;
out float vRise;
flat out vec4 vItem; // seed, palettes, strata, width
flat out vec2 vKind; // kind, foot height
#elif defined(OBJECT_MAP)
out float vTop;
#endif
void main() {
  vec3 q = turn(shear(aPos)) * iSize.xyz;
  vec3 world = iPlace.xyz + tilt(q);
#ifdef PAINT
  vNormal = tilt(turn(unshear(aNormal)) / iSize.xyz);
  // From close by the outline is chipped: notches of a hand's width, and smaller ones in them.
  // Flat faces stay flat: only their borders give way.
  float near = (aFacet.w < .5 ? 1. : smoothstep(.05, 0., aPaint.x)) * smoothstep(NEAR, NEAR * 2., iTurn.w / (max(distance(uCamPos.xyz, world), .1) * uCamFwd.w));
  if (near > 0.) {
    vec2 at = world.xz + world.y * vec2(.71, -.63);
    float notch = smoothstep(.54, .66, textureLod(uNoiseTex, at / 2.9, 0.).r) + .5 * smoothstep(.54, .64, textureLod(uNoiseTex, at.yx / .9, 0.).g);
    world -= normalize(vNormal) * notch * near * min(iTurn.w * .016, .03);
  }
  vWorld = world;
  vFacet = tilt(turn(unshear(aFacet.xyz)) / iSize.xyz);
  vUv = aUv * vec2(iSize.x, aFacet.w > 2.5 ? iSize.y : iSize.x) + iPlace.w * 17.;
  vPaint = vec4(aPaint.x * min(iSize.x, min(iSize.y, iSize.z)), aPaint.yzw);
  vRise = q.y;
  vItem = vec4(iPlace.w, iSize.w, iTurn.zw);
  vKind = vec2(aFacet.w, iPlace.y);
  gl_Position = uViewProj * vec4(world, 1.);
#elif defined(OBJECT_MAP)
  vTop = world.y;
  gl_Position = vec4(world.xz * uWorld.y * 2., -world.y / 64., 1.);
#else
  gl_Position = vec4((uShadowMat * vec4(world, 1.)).xyz * 2. - 1., 1.);
#endif
}`;

const FS = /* glsl */ `
#include <shadow>
#include <paint>
#include <gbuffer>
#include <world>
#include <stone>
uniform vec3 uPaints[COUNT];
in vec3 vWorld;
in vec3 vNormal;
in vec3 vFacet;
in vec2 vUv;
in vec4 vPaint;
in float vRise;
flat in vec4 vItem;
flat in vec2 vKind;
// Random height around 0 along a path of straight stretches, one per unit of \`x\`.
float zigzag(float x, float seed) { float i = floor(x); return mix(hash11(i + seed), hash11(i + 1. + seed), x - i) - .5; }

// Line of constant pixel width where f crosses zero.
float line(float f, float slope, float width) { return 1. - smoothstep(width - .6, width + .6, abs(f) / max(slope, 1e-5)); }

// The sun in the coordinates of a patch, found from how both the patch and the world change across the screen.
vec2 sunIn(Patch s) {
  vec3 a = dFdx(vWorld), b = dFdy(vWorld);
  float aa = dot(a, a), ab = dot(a, b), bb = dot(b, b), u = dot(uSun.xyz, a), v = dot(uSun.xyz, b);
  vec2 q = (s.dx * (bb * u - ab * v) + s.dy * (aa * v - ab * u)) / max(aa * bb - ab * ab, 1e-20);
  return q / max(length(q), 1.);
}

// A painted face before its close-up marks go on: colour, how much sun it has, outline number and strength, and what \`stoneMarks\` asks for.
struct Face { vec3 c; float lit; float id; float ink; float steep; float rise; float under; float busy; float own; float beds; };

// Cliffs and stacks: tall planes with one wash each, in the colours of the bare cliffs of the ground.
Face wall(vec3 n, vec3 f, float sun) {
  float seed = vItem.x, face = vPaint.y, far = uPaint.w, px = length(fwidth(vUv)) + 1e-5, near = smoothstep(.12, .04, px);
  vec2 uv = vUv + (dabsAt(vUv, 3.).xy - .5) * .16;
  vec4 broad = dabsAt(uv * vec2(1., .45), 7.5), fine = dabsAt(uv.yx * vec2(.6, 1.) + 3.7, 3.6);
  // Every block has slipped a little against its neighbours, so no bed runs on across them.
  float slip = hash11(seed * 91. + vPaint.z * 3.7), way = 6.2832 * hash11(seed * 53. + vPaint.z * 1.9);
  float bed = vWorld.y + dot(vWorld.xz, vec2(cos(way), sin(way))) * mix(.14, .36, slip) + slip * 2.6, rust = noiseAt(vec2(dot(vWorld.xz, vec2(.09, -.07)) + seed * 3., bed), 11.).g;

  // Away from the sun the faces still turn in light thrown up by sea and sand, from the picture's left.
  float key = dot(f, uSun.xyz) * sun, fill = dot(f, normalize(vec3(-.62, .45, .62)));
  float t = max(key, fill * .62) + (face - .5) * .16;
  t += .05 * (smoothstep(.40, .49, t) * 2. - 1.) * smoothstep(.14, .04, abs(t - .445)); // a plane is clearly lit or clearly not
  // Cool washes run across whole recesses and pool at the feet.
  float cool = smoothstep(.47, .53, noiseAt(vWorld.xz + vWorld.y * .35, 43.).g * .75 + fine.r * .25 + .20 * smoothstep(6., .5, vWorld.y - uWave.x)) * (1. - .4 * far);
  t += (broad.r - .5) * .14 - (1. - vPaint.w) * .16 + (fine.g - .5) * .05 * near - .22 * cool;
  float hue = .23 + (rust - .5) * 1.7 + (broad.g - .5) * .5 + (face - .5) * .5 * (1. - far);
  vec3 light = mix(vec3(.945, .860, .690), vec3(.915, .755, .530), smoothstep(.42, .47, hue));
  light = mix(light, vec3(.86, .66, .46), smoothstep(.76, .81, hue) * .6);
  vec3 middle = mix(vec3(.725, .665, .575), vec3(.765, .610, .440), smoothstep(.36, .50, hue));
  vec3 dark = mix(vec3(.545, .540, .580), vec3(.575, .490, .430), smoothstep(.42, .78, hue));
  vec3 c = mix(mix(dark, middle, smoothstep(.13, .18, t)), light, smoothstep(.42, .47, t));
  c = mix(c, vec3(.57, .54, .59), .6 * cool * smoothstep(.9, .2, t));
  // Neighbouring planes differ in value, the ones the sun only grazes are the cooler.
  c *= mix(vec3(.84, .86, .92), vec3(1.03, 1.02, 1.), smoothstep(.42, .60, key + (face - .5) * .5 + .3 * smoothstep(.44, .40, t)));
  c = mix(mix(vec3(.590, .560, .605), vec3(.665, .580, .525), smoothstep(.52, .56, fine.g * .5 + broad.r * .5) * .8), c, smoothstep(-.16, -.06, t)); // the darkest planes still glow with light from sand and sea
  c *= 1. + (fine.r - .5) * .13 * uPaint.y;

  // Rust beds start and end within a face; a few long cracks climb it.
  c *= mix(vec3(1.), vec3(.90, .80, .70), smoothstep(.60, .64, rust + (fine.r - .5) * .12) * smoothstep(.46, .56, broad.g) * .7);
  // Both run in straight stretches with sudden turns, and give way to the finer marks from close by.
  float steep = smoothstep(.75, .5, abs(f.y));
  float seam = bed / 2.3 + zigzag(vUv.x * .7, face * 31.) * .24, some = smoothstep(.52, .60, broad.r * .5 + hash11(floor(seam + .5) + seed * 31.) * .5);
  float ink = line(fract(seam + .5) - .5, fwidth(seam), .8) * some * .55 * steep;
  float crack = vUv.x / 3. + zigzag(vUv.y * .55 + seed * 9., face * 57.) * .24 + vUv.y * (face - .5) * .12 + face * 7.;
  ink = max(ink, line(fract(crack) - .5, fwidth(crack), mix(.7, 1.3, fine.b)) * smoothstep(.52, .58, noiseAt(vec2(floor(crack) * 3.7 + face * 9., vUv.y * .5), 14.).g));
  c = mix(c, vec3(.27, .22, .22), ink * .75 * near * smoothstep(.004, .012, px) * min(uPaint.x, 1.));

  // Upper rims are chipped and catch the light, the seat of every block is dark.
  float rim = smoothstep(.10, .30, n.y - f.y) * smoothstep(.35, .5, broad.g + fine.r * .3);
  c = mix(c, vec3(.985, .925, .79), rim * smoothstep(-.05, .25, t) * .75);
  c *= 1. - vec3(.26, .27, .20) * smoothstep(.4, .05, vPaint.w);

  float above = vWorld.y - uWave.x;
  float height = above + (fine.r - .5) * .5, wet = smoothstep(.85, .45, height);
  c = mix(c, c * vec3(.76, .78, .69), wet);
  c *= mix(vec3(1.), vec3(.62, .80, .84), smoothstep(.0, -.8, height));
  // Where it sinks into the wall behind, the seam closes without a line.
  vec4 ground = surfAt(vWorld.xz);
  float slope = length(ground.xy), apart = (vWorld.y - textureLod(uHeightTex, worldUV(vWorld.xz), 0.).r) / sqrt(1. + slope * slope);
  float joined = smoothstep(.45, .05, apart) * smoothstep(.8, 1.6, slope);
  float id = fract(seed * 13.7 + vPaint.z * .377 * step(far, .5) + .05);
  return Face(c * mix(vec3(.93, .91, .95), uSunCol.rgb, smoothstep(-.02, .16, key)), smoothstep(-.05, .3, key), id, mix(.35, 1., smoothstep(.40, .55, broad.r)) * (1. - joined),
    steep, bed, smoothstep(.0, -.2, above), max(smoothstep(.30, .0, vPaint.x), smoothstep(.8, .3, vPaint.w)), face, .8 * steep);
}

// Boulders and stones: planes broken by overlapping translucent dabs. Under water their shade turns blue and their outlines fade.
Face boulder(vec3 n, vec3 f, float sun) {
  float seed = vItem.x, width = vItem.w, face = vPaint.y, open = vPaint.w, cut = step(.5, vKind.x);
  float tile = clamp(width * 1.7, .3, 5.), px = length(fwidth(vUv)) + 1e-5;
  float detail = smoothstep(18., 70., width / px);
  vec2 uv = vUv + (dabsAt(vUv, 3.).xy - .5) * min(tile * .05, .12);
  vec4 broad = dabsAt(uv, tile * 3.), fine = dabsAt(uv.yx + 3.7, tile * 1.2), patches = dabsAt(uv * 1.13 + 6.1, tile * 2.9), washed = dabsAt(uv.yx + 1.9, tile * 2.4);
  float nl = dot(f, uSun.xyz);

  // Side light: faces turned to the left of the sun stay warm, the others go to slate.
  vec2 az = normalize(uSun.xz + 1e-4);
  float side = dot(f.xz, vec2(az.y, -az.x)), height = vWorld.y - uWave.x, under = smoothstep(.04, -.12, height);
  float strata = vItem.z * smoothstep(.75, .45, abs(f.y));

  float v = .19 + .76 * nl + .10 * side + (broad.r - .5) * .34 * uPaint.y + (face - .5) * .16 * cut;
  // Beds: x a random per bed, y the distance to the nearest seam that shows.
  vec2 layer = vec2(.5);
  if (strata > 0.) {
    float y = (vRise + (noiseAt(vUv, tile * 3.).r - .5) * width * .3) / (width * .15), seam = floor(y + .5);
    layer = vec2(hash11(floor(y) + seed * 91.), abs(y - seam) + step(.55, hash11(seam * 1.7 + seed * 53.)));
    v += (layer.x - .5) * .22 * strata;
  }
  // Worn flanks fall into the mid and shade washes sooner, as painted boulders do.
  v -= .16 * smoothstep(.78, .35, f.y) * (1. - cut);
  v = min(v, mix(.36 + (fine.r - .5) * .12, 1., sun)) - (1. - open) * .42;
  v += (fine.g - .5) * .07 + under * ((washed.g - .5) * .22 - .03);

  vec3 p[7];
  int paints = int(vItem.y + .5), here = paints % 16, dry = paints / 16;
  // A stone of the sea floor that came up with the ground bleaches to the colours of the land.
  float bleached = smoothstep(.4, 1.2, vKind.y - uWave.x);
  for (int i = 0; i < 7; i++) p[i] = mix(uPaints[here * 7 + i], uPaints[dry * 7 + i], bleached);
  float warm = smoothstep(.42, .58, .5 + (broad.g - .5) * .6 + side * .28 + (face - .5) * .5 * cut + (layer.x - .5) * .45 * strata);
  vec3 c = mix(p[6], mix(p[4], p[5], warm), smoothstep(-.12, -.04, v));
  c = mix(c, mix(p[2], p[3], warm * .8), smoothstep(.39, .45, v));
  c = mix(c, mix(p[0], p[1], warm * .8), smoothstep(.63, .69, v));
  c *= 1. + ((fine.r - .5) * .16 - broad.b * .07) * uPaint.y;

  // Under water the shade side turns slate blue.
  float deep = smoothstep(-.3, -2.4, height);
  c = mix(vec3(dot(c, vec3(.3, .59, .11))), c, 1. + .5 * under);
  vec3 slate = mix(vec3(.30, .47, .55), vec3(.16, .40, .52), deep) * mix(.86, 1.12, broad.r);
  c = mix(c, slate * 1.12, under * .42 * smoothstep(.57, .50, v + (patches.g - .5) * .5));
  c = mix(c, slate, under * .55 * smoothstep(.37, .30, v + (washed.g - .5) * .45));

  // Sage and mint wash over half of the sunlit top.
  c = mix(c, mix(vec3(.52, .67, .59), vec3(.42, .66, .66), deep) * mix(.92, 1.08, fine.r), .5 * under * smoothstep(.49, .53, washed.r * .6 + broad.g * .4));

  // Overlapping washes that ignore the planes: half tones across the border of light and shade, then stains.
  float seen = detail * uPaint.y * mix(.5, 1., under), lit = smoothstep(.22, .62, v);
  c = mix(c, mix(p[4], p[2], .5) * mix(.9, 1.08, lit), .8 * seen * smoothstep(.53, .56, patches.r) * smoothstep(.45, .16, abs(v - .46)));
  c = mix(c, mix(vec3(.46, .45, .47), vec3(.90, .60, .38), lit), .36 * seen * smoothstep(.55, .58, patches.g));
  c = mix(c, mix(vec3(.22, .47, .50), vec3(.58, .77, .66), lit), .34 * seen * smoothstep(.55, .58, washed.r));
  c = mix(c, mix(vec3(.10, .18, .34), vec3(.95, .92, .82), lit), .45 * seen * smoothstep(.58, .61, washed.g));
  // The great ones carry a patch of ochre and one of pale mint on their upper planes.
  float great = under * smoothstep(1.1, 1.5, width) * lit;
  c = mix(c, vec3(.84, .96, .86), .7 * great * smoothstep(.50, .54, broad.r));
  c = mix(c, vec3(1., .62, .26), .6 * great * smoothstep(.52, .56, broad.g * .7 + fine.g * .3));
  float stain = smoothstep(.58, .64, noiseAt(vUv + 1.3, tile * 1.9).g * .62 + fine.g * .38 + .05 * (1. - cut));
  c = mix(c, p[3] * mix(.72, 1.08, smoothstep(.3, .7, v)), stain * mix(.2, .6, smoothstep(.25, .5, v)));
  // Light thrown up by the floor fills the foot of the shade, and the crest above it catches the sun.
  float foot = smoothstep(.34, .10, vRise / width + (washed.b - .5) * .1) * smoothstep(.42, .30, v);
  c = mix(c, vec3(.45, .62, .64) * mix(1., .72, deep), .6 * foot * seen * smoothstep(.42, .48, fine.g) * mix(.35, 1., under));
  float crest = smoothstep(.09, .03, abs(v - .56)) * smoothstep(.52, .56, washed.b * .3 + broad.g * .7);
  c = mix(c, vec3(.93, .90, .76), .5 * crest * seen);
  float bed = smoothstep(.20, .12, layer.y + (fine.r - .5) * .22) * strata;
  c = mix(c, c * vec3(.84, .73, .64), bed * .8);
  float dash = smoothstep(.80, .85, dabsAt(vUv * vec2(1., 1.7) + 8.1, tile * .75).r) * smoothstep(.62, .72, v);
  c = mix(c, vec3(.985, .965, .90), dash * .7 * detail);

  // Chipped pale borders and broken pen lines where planes meet.
  float chip = 1. - smoothstep(.5, 1., vPaint.x / (width * (.012 + .035 * broad.g)));
  c = mix(c, mix(c * 1.18, vec3(.985, .955, .875), .55), chip * smoothstep(.34, .60, v) * mix(.65, .8, cut) * smoothstep(.40, .5, fine.r + .15 * cut));
  vec3 ink = mix(p[6], vec3(.20, .16, .15), .6);
  float gap = noiseAt(vUv + 5., tile * 1.1).r;
  float pen = line(vPaint.x, fwidth(vPaint.x), 1.) * smoothstep(.44, .52, gap) * cut;
  float crack = dot(vUv, vec2(cos(face * 9.), sin(face * 9.))) / (width * .38) + (noiseAt(vUv, tile * .9).g - .5) * .9;
  pen = max(pen, line(fract(crack) - .5, fwidth(crack), .8) * smoothstep(.57, .62, noiseAt(vUv + 2., tile * .9).r) * step(.35, face) * mix(.5, 1., cut) * (1. - under));
  pen = max(pen, line(layer.y, fwidth(layer.y), .9) * smoothstep(.48, .56, gap) * strata);
  c = mix(c, ink, pen * .8 * detail * min(uPaint.x, 1.));

  // Shade on dry land is a luminous slate; only seams and the seat are darker.
  // Its planes still differ: those turned to sand and sky are paler.
  vec3 glow = mix(vec3(.545, .52, .565), vec3(.61, .54, .50), smoothstep(.52, .58, patches.g * .8 + fine.r * .2)) * mix(.94, 1.04, fine.g) * (1. + (face - .5) * .3 * cut + .20 * side + .16 * f.y) * mix(.7, 1., open);
  c = mix(max(c, glow), c, max(under, smoothstep(.40, .56, v)));

  // Damp foot with a little moss, then the dark seat on the ground.
  float low = smoothstep(.4, .1, vKind.y - uWave.x);
  float damp = smoothstep(.42, .30, height + (fine.r - .5) * .3) * low;
  float moss = smoothstep(.52, .60, broad.r) * smoothstep(.8, .45, height) * smoothstep(.1, .3, height) * low;
  c = mix(c, c * vec3(.80, .92, .62), moss * .7);
  c *= mix(vec3(1.), vec3(.66, .66, .68), damp * (1. - under));
  c *= mix(vec3(1.), mix(vec3(.82, .82, .87), vec3(.70, .72, .84), under), smoothstep(.12, 0., vRise / width + (fine.g - .5) * .1) * .8);

  float broken = smoothstep(.40, .56, noiseAt(vWorld.xz + vWorld.y, max(width * 4., 2.)).r);
  float press = mix(.35, 1., smoothstep(.12, .5, width)) * mix(1., min(broken * 1.4, 1.) * mix(1., .8, deep), under);
  // Its contour is brushed on as a dark edge that swells, thins and breaks.
  float facing = dot(n, normalize(uCamPos.xyz - vWorld)), swell = mix(.03, .17, broken) * (1. - .35 * deep);
  float away = smoothstep(.35, -.35, dot(n.xz, az)); // the sunward half of the contour is lost in the light
  c = mix(c, vec3(.13, .24, .28), .7 * under * detail * away * smoothstep(swell, swell * .6, facing) * (1. - cut));
  press *= mix(mix(.25, 1., away), 1., smoothstep(.5, 1.2, width));
  // The mossy stone of the deep is only a blurred green ghost.
  if (here == MOSS && under > .5) {
    c = p[0];
    sun = nl = 1.;
    press = 0.;
  }
  float busy = max(cut * smoothstep(width * .10, 0., vPaint.x), max(smoothstep(.22, .04, vRise / width), smoothstep(.8, .3, open)));
  return Face(sunTint(c, mix(.8, 1., sun * smoothstep(-.1, .2, nl))), sun * smoothstep(-.05, .3, nl), fract(seed * 13.7 + vPaint.z * .377 + .05), press, 0., vRise, under, busy, fract(face + seed), strata);
}

// A stone on dry land is matte and of one colour, between grey and tan: its planes differ in value, and what grows or rusts on it is only an accent.
vec3 matte(vec3 c, float lit, vec4 brush) {
  const vec3 LUMA = vec3(.3, .59, .11);
  float ashore = smoothstep(.1, .4, vKind.y - uWave.x), light = dot(c, LUMA);
  vec3 stone = mix(vec3(.82, .77, .68), vec3(.87, .75, .58), hash11(vItem.x * 77.)) * mix(vec3(.96, .98, 1.08), vec3(1.), lit);
  stone = mix(stone, vec3(.90, .70, .47), .7 * smoothstep(.20, .27, brush.x));
  stone = mix(stone, vec3(.72, .77, .62), .7 * smoothstep(.22, .29, -brush.y));
  // Borders of cut planes are worn to a ragged half tone.
  float worn = smoothstep(1., .4, vPaint.x / (vItem.w * (.012 + .07 * max(brush.x + .25, 0.)))) * step(.5, vKind.x);
  light = mix(light, mix(.54, .72, lit), .6 * worn);
  light = min(light, .76 + (light - .76) * .3); // the brightest plane is cream
  return mix(c, stone / dot(stone, LUMA) * light, .78 * ashore);
}

Face turf(vec3 f, float sun) {
  float g = .40 + .50 * dot(f, uSun.xyz) + (dabsAt(vUv, 1.8).r - .5) * .35 + (vPaint.y - .5) * .3;
  vec3 c = washes(vec3(.36, .50, .33), vec3(.54, .66, .38), vec3(.70, .74, .42), min(g, mix(.3, 1., sun)), vPaint.y - .5);
  return Face(sunTint(c, max(sun, .6)), 1., fract(vItem.x * 13.7 + .71), .3, 0., 0., 0., 0., 0., 0.);
}

void main() {
  vec3 n = normalize(vNormal), f = normalize(vFacet);
  float sun = sunShadow(vWorld, n);
  Patch s = patchOf(vUv);
  vec2 toSun = sunIn(s);
  vec4 brush = fineDabs(s, 3.);
  float above = vWorld.y - uWave.x;
  bool sod = abs(vKind.x - 2.) < .5, grass = sod && above + brush.x * .1 > .3, loose = vKind.x < 1.5; // turf dies where the sea reaches it and leaves bare rock
  Face o;
  if (vKind.x > 2.5 || (sod && !grass)) o = wall(n, f, sun);
  else if (grass) o = turf(f, sun);
  else o = boulder(n, vKind.x < .5 ? normalize(f * vec3(1., .62, 1.)) : f, sun); // worn boulders are gentle; the brush sees them steeper
  if (!grass) o.c = stoneMarks(o.c, s, toSun, o.lit, o.steep, above, o.rise, o.under, o.busy, o.own, o.beds, brush);
  if (loose) o.c = matte(o.c, o.lit, brush);
  writeSurface(o.c, n, o.id, o.ink);
}`;

const TOP_FS = /* glsl */ `
in float vTop;
out vec4 o;
void main() { o = vec4(vTop, 0., 0., 1.); }`;

// What a rock leaves on the ground, multiplied into the painted terrain: a soft violet stain around the foot on land;
// under water a pale wash that runs into its neighbours, a blue shadow cast away from the sun, and the flat dark pebbles of the sea floor.
const STAIN_VS = /* glsl */ `
#include <world>
layout(location = 0) in vec2 aPos;
layout(location = 8) in vec4 iSpot; // centre xz, half extents
layout(location = 9) in vec4 iCast; // length of the shadow (m), 1 for a pebble, seed
out vec2 vAt;
out vec2 vXZ;
out float vUnder;
out float vAbove; // height of the ground over the sea (m)
flat out vec4 vSpot;
flat out vec4 vCast;
flat out vec2 vAway;
void main() {
  vAway = -normalize(uSun.xz + 1e-4);
  vUnder = smoothstep(.05, -.3, heightAt(iSpot.xy) - uWave.x);
  float far = iCast.x * vUnder * mix(.5, 1., smoothstep(.15, .4, max(iSpot.z, iSpot.w))); // small stones hardly cast one
  vAt = aPos * (iSpot.zw * 1.5 + far * .6) + vAway * far * .5;
  vXZ = iSpot.xy + vAt;
  vSpot = iSpot;
  vCast = vec4(far, iCast.yzw);
  float ground = heightAt(vXZ);
  vAbove = ground - uWave.x;
  gl_Position = uViewProj * vec4(vXZ.x, ground + .012, vXZ.y, 1.);
}`;
const STAIN_FS = /* glsl */ `
#include <frame>
#include <noise>
in vec2 vAt;
in vec2 vXZ;
in float vUnder;
in float vAbove;
flat in vec4 vSpot;
flat in vec4 vCast;
flat in vec2 vAway;
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oInfo;
void main() {
  float size = max(vSpot.z, vSpot.w), t = vCast.x > 0. ? clamp(dot(vAt, vAway) / vCast.x, 0., 1.) : 0.;
  vec2 q = (vAt - vAway * vCast.x * t) / (vSpot.zw * (1. - .14 * t) * mix(mix(1., .8, vUnder), 1., smoothstep(0., .4, t))); // hidden under the stone on its sunny side
  vec4 rough = dabsAt(vXZ + vCast.z * 9., max(size * 2.6, .5));
  float a = atan(q.y, q.x), s = vCast.z * 40.;
  float r = length(q) + (rough.r - .5) * .16 * (1. - vUnder) + (.09 * sin(a * 3. + s) + .055 * sin(a * 5. + s * 2.3) + .03 * sin(a * 11. + s * 3.1)) * vUnder, edge = fwidth(r) * .8 + .01;
  float land = smoothstep(1.32, .86, r), sea = smoothstep(1.04 + edge, 1.04 - edge, r);
  float great = smoothstep(.2, .6, size), wash = smoothstep(1.5, 1.42, r + (rough.g - .35) * 1.1) * (1. - vCast.y);
  vec3 blue = mix(vec3(.46, .68, .79), vec3(.60, .79, .85), smoothstep(.45, .55, rough.g) * .6 + .4 * t);
  blue *= mix(1., mix(.56, .84, smoothstep(0., .6, t)), great); // only the great ones sit in a dark contact
  if (vCast.y > .5) blue = mix(vec3(.34, .50, .56), vec3(.52, .64, .64), vCast.z);
  // What a stone under water leaves does not climb a bank out of it.
  vec3 wet = mix(mix(vec3(1.), vec3(.86, .93, .94), wash), blue, sea);
  oColor = vec4(mix(mix(vec3(1.), vec3(.74, .77, .89), land * (1. - vCast.y)), mix(wet, vec3(1.), smoothstep(-.2, .1, vAbove)), vUnder), 1.);
  oInfo = vec4(1.);
}`;

const ROW = 16; // floats per copy: four vec4

const skinMesh = (gl, { pos, normal, uv, paint, facet, index }) => new Mesh(gl, {
  attrs: [
    { loc: 0, size: 3, data: pos }, { loc: 1, size: 3, data: normal }, { loc: 2, size: 2, data: uv },
    { loc: 3, size: 4, data: paint }, { loc: 4, size: 4, data: facet },
  ],
  index,
});

/**
 * Every placed copy of one shape. `select` packs the copies a pass needs into the stream: the distant ones from `first`,
 * then the near ones and those right before the eye, so shadows draw them all while the painted pass draws `far` coarse,
 * `near` fine and `close` in the finest mesh. Last come `tiny` ones, coarse and without a shadow.
 */
class Batch {
  constructor(gl, shape) {
    this.gl = gl;
    this.shape = shape;
    this.fine = skinMesh(gl, shape.fine);
    this.coarse = skinMesh(gl, shape.coarse);
    this.finest = null;
    this.count = this.first = this.far = this.near = this.close = this.tiny = 0;
    this.rows = new Float32Array(ROW * 8);
    this.balls = new Float32Array(4 * 8); // bounding spheres
    this.level = new Uint8Array(8);
  }

  add(row, ball) {
    if (this.count === this.level.length) {
      for (const key of ['rows', 'balls', 'level']) {
        const old = this[key];
        this[key] = new old.constructor(old.length * 2);
        this[key].set(old);
      }
    }
    this.rows.set(row, this.count * ROW);
    this.balls.set(ball, this.count * 4);
    this.count++;
  }

  /** `level(x, y, z, r)` returns 0 to skip a copy, 1 for coarse, 2 for fine, 3 for the finest mesh, 4 for tiny. */
  select(stream, level) {
    const { balls, rows } = this;
    this.far = this.near = this.close = this.tiny = 0;
    for (let i = 0, o = 0; i < this.count; i++, o += 4) {
      const l = (this.level[i] = level(balls[o], balls[o + 1], balls[o + 2], balls[o + 3]));
      if (l === 1) this.far++;
      else if (l === 2) this.near++;
      else if (l === 3) this.close++;
      else if (l === 4) this.tiny++;
    }
    this.first = stream.reserve(this.far + this.near + this.close + this.tiny);
    const near = this.first + this.far, next = [0, this.first, near, near + this.near, near + this.near + this.close];
    for (let i = 0; i < this.count; i++) {
      if (!this.level[i]) continue;
      const to = next[this.level[i]]++ * ROW, from = i * ROW;
      for (let c = 0; c < ROW; c++) stream.data[to + c] = rows[from + c];
    }
  }

  draw(stream) {
    stream.draw(this.coarse, this.first, this.far);
    stream.draw(this.fine, this.first + this.far, this.near);
    stream.draw(this.coarse, this.first + this.far + this.near + this.close, this.tiny);
    if (!this.close) return;
    this.finest ||= skinMesh(this.gl, refine(this.shape.fine, this.shape.fine.index.length > 6000 ? 1 : 2));
    stream.draw(this.finest, this.first + this.far + this.near, this.close);
  }
}

/** Shortest rotation from straight up to `n`: x and z of its quaternion, whose y is 0. */
function tiltTo(n) {
  const l = Math.sqrt(2 + 2 * n[1]);
  return [n[2] / l, -n[0] / l];
}

function discMesh(gl) {
  const pos = [0, 0], index = [], N = 20;
  for (const r of [0.55, 1])
    for (let i = 0; i < N; i++) pos.push(Math.cos((i / N) * TAU) * r, Math.sin((i / N) * TAU) * r);
  for (let i = 0; i < N; i++) {
    const a = 1 + i, b = 1 + ((i + 1) % N);
    index.push(0, b, a, a, b, b + N, a, b + N, a + N);
  }
  return new Mesh(gl, {
    attrs: [{ loc: 0, size: 2, data: new Float32Array(pos) }, ...[8, 9].map((loc) => ({ loc, size: 4, data: new Float32Array(4), divisor: 1, dynamic: true }))],
    index: new Uint16Array(index),
  });
}

export default function create(ctx) {
  const { gl } = ctx;
  const shapes = buildShapes();
  const batches = (list) => list.map((s) => new Batch(gl, s));
  const traced = Object.fromEntries(Object.entries(shapes.traced).map(([k, s]) => [k, new Batch(gl, s)]));
  const pools = Object.fromEntries(['pebble', 'small', 'rock', 'stack', 'buttress'].map((k) => [k, batches(shapes[k])]));
  const debris = { small: batches(shapes.small.slice(3)), rock: batches(shapes.rock.slice(2, 5)) }; // loose stones of the cliffs
  const worn = pools.small.slice(0, 3);
  // Meshes each scatter type draws with.
  const groups = {
    rock: [...pools.small, ...pools.rock, ...Object.values(traced)],
    stack: pools.stack,
    slab: [...pools.buttress, ...debris.small, ...debris.rock],
    pebble: pools.pebble,
  };
  const types = Object.keys(groups), seen = {};
  const solid = [...groups.rock, ...groups.stack, ...groups.slab];
  const stains = discMesh(gl);
  let spots = 0;

  const paint = ctx.program('rocks', VS, FS, { PAINT: 1, NEAR: NEAR.toFixed(2), COUNT: PAINTS.length / 3, MOSS: NAMES.indexOf('moss') });
  const shadow = ctx.program('rocks-shadow', VS, 'void main() {}');
  const tops = ctx.program('rocks-top', VS, TOP_FS, { OBJECT_MAP: 1 });
  const stain = ctx.program('rocks-stain', STAIN_VS, STAIN_FS);

  const pick = (list, item) => list[(Math.floor(item.seed * 9973) + (item.variant | 0)) % list.length];
  const footing = (item) => clamp(item.scale * 0.4, 0.25, 2); // how far from its centre a rock feels the slope

  /** A buttress leans from its foot back to the rim of the wall, and its top follows the turf along the wall. */
  function placeButtress(item) {
    const { scale: size, seed, high, yaw } = item, batch = pick(pools.buttress, item), tall = batch.shape.height, c = Math.cos(yaw), s = Math.sin(yaw);
    const { out, run } = item;
    if (ctx.rockShapes) ctx.rockShapes.set(item, tall);
    batch.add(
      [item.x + s * out, item.y, item.z + c * out, seed, 0, 0, run / (size * tall), (item.skew * size) / high, size, high / tall, size, 0, c, s, 1, size],
      [item.x + s * (out - run * 0.5), item.y + high * 0.45, item.z + c * (out - run * 0.5), Math.hypot(size, high) * 0.58],
    );
  }

  function place(type, item) {
    if (item.high) return placeButtress(item);
    const { scale: size, seed } = item, role = item.traced === undefined ? null : CAST[item.traced] || 'worn';
    const ground = ctx.terrain.normalAt(item.x, item.z, footing(item));
    const land = LAND[Math.floor(seed * 7919) % LAND.length], tone = item.tint in PALETTES ? NAMES.indexOf(item.tint) : type === 'slab' ? CLIFF : land;
    const dry = SEABED.has(item.tint) ? land : tone;
    let yaw = item.yaw, batch, lean = 0.6, strata = 0, sx = size, sy, sz = size, width = size;
    if (role) {
      // The painting gives width and apparent height at a 55 degree view; split that into height and depth.
      batch = traced[role] || pick(worn, item);
      if (traced[role]) yaw = 0;
      lean = 0.4;
      const [ex, ez] = batch.shape.spans[Math.round((((yaw / TAU) % 1) + 1) * 32) % 32], seenHeight = item.squash * size;
      sx = size / (2 * ex);
      sz = (seenHeight * 1.12) / (2 * ez);
      sy = (seenHeight * 0.48) / batch.shape.height;
    } else {
      if (type === 'stack') {
        batch = pick(pools.stack, item);
        [lean, strata, width] = [0, 1, size * 0.5];
      } else {
        batch = pick(type === 'pebble' ? pools.pebble : (type === 'slab' ? debris : pools)[size < 0.9 ? 'small' : 'rock'], item);
      }
      sy = item.squash && type !== 'stack' ? (item.squash * size) / batch.shape.height : size;
    }
    const up = normalize([lerp(0, ground[0], lean), lerp(1, ground[1], lean), lerp(0, ground[2], lean)]);
    const tall = sy * batch.shape.height;
    if (ctx.rockShapes) ctx.rockShapes.set(item, batch.shape.height);
    batch.add(
      [item.x, item.y, item.z, seed, ...tiltTo(up), 0, 0, sx, sy, sz, tone + 16 * dry, Math.cos(yaw), Math.sin(yaw), strata, width],
      [item.x, item.y + tall * 0.4, item.z, Math.hypot(type === 'stack' ? size * 0.45 : Math.max(sx, sz) * 0.62, tall * 0.65)],
    );
  }

  // Pebbles under 0.35 m belong to beach.js.
  const drawn = (type, item) => !item.hidden && (type !== 'pebble' || item.scale >= 0.35);

  /** Two rows per stain: centre and half extents; shadow length, 1 for a flat pebble of the sea floor, seed. */
  function stainsOf(type, i, spot, cast) {
    const r = i.scale * (type === 'stack' ? 0.38 : 0.47), deep = r * (type === 'rock' && i.squash ? clamp(i.squash * 1.1, 0.5, 1) : 0.88);
    const tall = i.scale * (type === 'stack' ? 1 : (i.squash || 0.8) * 0.75);
    spot.push(i.x, i.z, r, deep);
    cast.push(type === 'stack' ? 0 : tall, 0, i.seed, 0);
    if (i.traced === undefined || i.scale < 0.5) return;
    for (let k = 0, n = 3 + Math.floor(i.scale * 2.5); k < n; k++) {
      const h = (s) => (i.seed * (k * 7.31 + s) * 91.7) % 1, a = h(3) * TAU, d = i.scale * (0.62 + 0.75 * h(5)), size = 0.035 + 0.07 * h(8) ** 2;
      spot.push(i.x + Math.cos(a) * d, i.z + Math.sin(a) * d * 0.8, size * (1 + 0.6 * h(11)), size * 0.8);
      cast.push(0, 1, h(13), 0);
    }
  }

  function rebuild() {
    const dirty = types.filter((t) => seen[t] !== ctx.scatter.version[t]);
    if (!dirty.length) return;
    for (const type of dirty) {
      seen[type] = ctx.scatter.version[type];
      for (const b of groups[type]) b.count = 0;
      for (const item of ctx.scatter.items[type]) if (drawn(type, item)) place(type, item);
    }
    const spot = [], cast = [];
    for (const type of ['rock', 'stack', 'pebble']) for (const i of ctx.scatter.items[type]) if (drawn(type, i) && i.tint !== 'moss') stainsOf(type, i, spot, cast);
    spots = spot.length / 4;
    stains.update(8, new Float32Array(spot));
    stains.update(9, new Float32Array(cast));
    ctx.objectsDirty = true;
    chosenFor.fill(NaN);
  }

  // A rock tilts with the ground around it, which can change while the height under its centre stays.
  ctx.terrain.onChange(({ x0, z0, x1, z1, height }) => {
    if (!height) return;
    const feels = (i) => {
      const r = footing(i) + ctx.terrain.cell; // heights are read between samples
      return !i.high && i.x > x0 - r && i.x < x1 + r && i.z > z0 - r && i.z < z1 + r;
    };
    for (const type of types) if (seen[type] === ctx.scatter.version[type] && ctx.scatter.items[type].some(feels)) seen[type] = -1;
  });

  const every = [...solid, ...groups.pebble], stream = new InstanceStream(gl, [8, 9, 10, 11]);
  const chosenFor = new Float32Array(21).fill(NaN); // view matrix, focus, distance and buffer height the current selection was made for
  const wanted = new Float32Array(21);
  const planes = new Float32Array(24);

  /** Keeps what the camera or the shadow map can see; copies larger than about 140 px get the fine mesh, those that fill the picture the finest. */
  function choose() {
    const { camera } = ctx, m = camera.viewProj, { target: focus, dist } = camera.pose, { h } = ctx.targets.gbuffer;
    wanted.set(m);
    wanted.set(focus, 16);
    wanted[19] = dist;
    wanted[20] = h;
    if (wanted.every((v, i) => v === chosenFor[i])) return;
    chosenFor.set(wanted);
    for (let p = 0; p < 6; p++) {
      const axis = p >> 1, sign = p & 1 ? -1 : 1, o = p * 4;
      for (let k = 0; k < 4; k++) planes[o + k] = m[k * 4 + 3] + sign * m[k * 4 + axis];
      const l = Math.hypot(planes[o], planes[o + 1], planes[o + 2]);
      for (let k = 0; k < 4; k++) planes[o + k] /= l;
    }
    const [ex, ey, ez] = camera.eye, casters = clamp(dist * 0.78, 13, 150) * 1.5, pixel = (2 * camera.tanHalf) / h;
    const level = (x, y, z, r) => {
      const away = Math.hypot(x - ex, y - ey, z - ez), tiny = r < 3.5 * pixel * away;
      let seen = true;
      for (let o = 0; o < 24 && seen; o += 4) seen = planes[o] * x + planes[o + 1] * y + planes[o + 2] * z + planes[o + 3] > -r;
      if (!seen) return !tiny && Math.hypot(x - focus[0], z - focus[2]) < casters + r ? 1 : 0;
      if (tiny) return 4;
      return r * 1.7 > NEAR * camera.tanHalf * (away - r) ? 3 : r > 70 * pixel * away ? 2 : 1;
    };
    select(every, ctx.generateAssets ? (x, y, z, r) => r > 3 ? 3 : r > .7 ? 2 : 1 : level);
  }

  function select(batches, level) {
    stream.clear();
    for (const b of batches) b.select(stream, level);
    stream.upload();
  }

  return {
    name: 'rocks',
    update: rebuild,
    drawObjectMap() {
      // The map covers the whole island, so everything goes in; the next pass selects for the camera again.
      select(solid, () => 1);
      chosenFor.fill(NaN);
      setState(gl);
      tops.use();
      for (const b of solid) stream.draw(b.coarse, b.first, b.far);
    },
    drawShadow() {
      choose();
      shadow.use();
      for (const b of solid) stream.draw(b.coarse, b.first, b.far + b.near + b.close);
    },
    drawOpaque() {
      setState(gl, { write: false, blend: 'mul', offset: [-2, -6] });
      stain.use();
      stains.draw(spots);
      setState(gl, { cull: 'back' });
      paint.use().set({ uPaints: PAINTS });
      for (const b of every) b.draw(stream);
    },
  };
}
