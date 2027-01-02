// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
// Keep the daylight palette for existing scenes and when scene lighting is unavailable.
import { LIGHTS } from '../lighting.js'
// Both levels sample integer world vertices. The far grid advances by one
// coarse cell, the fade by one fine cell. Texture coordinates never follow
// the camera. The outer mesh shares the exact inner perimeter vertices.
export const vertex = /* glsl */`
#include <common>
#include <fog_pars_vertex>
#include <shadowmap_pars_vertex>
uniform highp usampler2D bed;
uniform sampler2D apron;
uniform float thickness;
#ifdef USE_INSTANCING
attribute vec2 chipState;
#endif
uniform float cell, stride, resolution;
uniform vec2 anchor, focus, fadeRange;
uniform vec3 groundSun;
varying vec3 vAt, vNormalGround;
varying vec4 vState;
varying float vLight, vTrail;

vec4 fineAt(vec2 i) {
  uvec2 raw = texelFetch(bed, ivec2(mod(i, resolution)), 0).rg;
  float delta = float(int(raw.y & 65535u) - 32768) * (thickness / 32767.);
  return vec4(uintBitsToFloat(raw.x), delta,
    float((raw.y >> 16u) & 255u) / 255., float(raw.y >> 24u) * (.036 / 255.));
}
float outerHeight(vec2 i) {
  return texelFetch(apron, ivec2(i) & ivec2(255), 0).r;
}
vec4 distant(vec2 i) {
  vec2 dx = vec2(1., 0.), dz = dx.yx;
  vec3 n = vec3(outerHeight(i - dx) - outerHeight(i + dx), 2. * cell * stride,
                outerHeight(i - dz) - outerHeight(i + dz));
  return vec4(outerHeight(i), normalize(n));
}
vec4 coarseAt(vec2 p) {
  vec2 i = floor(p), t = fract(p);
  float d = 1.;
  if (t.x + t.y > 1.) { i += 1.; t = 1. - t; d = -1.; }
  return (1. - t.x - t.y) * distant(i) +
    t.x * distant(i + vec2(d, 0.)) + t.y * distant(i + vec2(0., d));
}
float nearHeight(vec2 i, float f) {
  vec2 s = fineAt(i).rg;
  return s.r + s.g * (f - 1.);
}
float occluder(vec2 i, vec2 ray, float rise, float d, float h) {
  vec4 s = fineAt(i + floor(ray * d + .5));
  return smoothstep(.003, .026 + d * cell * .09, s.r - h - rise * d * cell);
}
void main() {
  vec2 i = anchor + position.xz, dx = vec2(1., 0.), dz = dx.yx;
  float h, left, right, back, front, span, ao = 0.;
  vLight = 1.; vTrail = 0.;
  vState = vec4(0.);
  #ifdef USE_INSTANCING
  vAt = (instanceMatrix * vec4(position, 1.)).xyz;
  mat3 basis = mat3(instanceMatrix);
  vec3 scale2 = vec3(dot(basis[0],basis[0]), dot(basis[1],basis[1]), dot(basis[2],basis[2]));
  vec3 chipNormal = normalize(basis * (normal / max(scale2,vec3(1e-10))));
  vNormalGround = normalize(chipNormal + vec3(0., .34, 0.));
  vState.xy = chipState; vState.w = .18 * (1. - chipNormal.y);
  vLight = 1. - .86 * smoothstep(.015, .18, -chipState.x);
  #else
  if (position.y < .5) {
    vec2 dist = abs(i - focus);
    float f = 1. - smoothstep(fadeRange.x, fadeRange.y, max(dist.x, dist.y));
    vTrail = 1. - f;
    vec4 s = fineAt(i);
    vState.xyz = s.gba * f;
    h = s.r + (f - 1.) * s.g;
    left = nearHeight(i - dx, f); right = nearHeight(i + dx, f);
    back = nearHeight(i - dz, f); front = nearHeight(i + dz, f);
    span = cell;
    ao = max(0., (left + right + front + back - 4. * h) / (4. * cell));
    vState.w = min(.7, ao * .37);
    if (f > 0. && (abs(s.g) > .0001 || ao > .01)) {
      float horizontal = max(.001, length(groundSun.xz));
      vec2 ray = groundSun.xz / horizontal;
      float rise = groundSun.y / horizontal;
      float shade = max(occluder(i, ray, rise, 2., h), occluder(i, ray, rise, 5., h));
      shade = max(shade, occluder(i, ray, rise, 11., h));
      vLight = 1. - .94 * shade * f;
    }
    vNormalGround = normalize(vec3(left - right, 2. * span, back - front));
    if (f < 1.) {
      vec4 outer = coarseAt(i / stride);
      h = mix(outer.x, s.r, f);
      vNormalGround = mix(outer.yzw, vNormalGround, f);
      vState.w *= f;
    }
  } else {
    vec4 outer = distant(i / stride);
    h = outer.x; vNormalGround = outer.yzw;
    vec2 dist = abs(i - focus) / resolution;
    vTrail = 1. - smoothstep(.62, 1.43, length(dist));
  }
  vAt = vec3(i.x * cell, h, i.y * cell);
  #endif
  vec3 transformedNormal = normalMatrix * vNormalGround;
  vec4 worldPosition = modelMatrix * vec4(vAt, 1.);
  vec4 mvPosition = modelViewMatrix * vec4(vAt, 1.);
  gl_Position = projectionMatrix * mvPosition;
  #include <shadowmap_vertex>
  #include <fog_vertex>
}
`

export const fragment = /* glsl */`
#include <common>
#include <fog_pars_fragment>
#include <bsdfs>
#include <lights_pars_begin>
#include <shadowmap_pars_fragment>
#include <shadowmask_pars_fragment>
uniform sampler2D grains, trail;
uniform mat4 modelViewMatrix;
uniform float thickness, resolution, cell;
${LIGHTS}
uniform int soil, debugView;
varying vec3 vAt, vNormalGround;
varying vec4 vState;
varying float vLight, vTrail;

void main() {
  vec3 n = normalize(vNormalGround);
  vec3 eye = groundEye(vAt);
  vec2 p = vAt.xz;
  float pixel = max(length(dFdx(vAt)), length(dFdy(vAt)));
  float pressed = vState.y, sink = max(0., -vState.x) / thickness;
  // Continue beyond the last displaced cells as a soft colour and normal
  // trace. The visual track fades before the outer address can wrap.
  float scuff = 0., trenchShade = 0.;
  if (vTrail > .0001) {
    vec2 uv = (p / (cell * 3.) + .5) / resolution;
    float cut = texture2D(trail, uv).r;
    scuff = cut * vTrail;
    if (cut > .005) {
      vec2 e = vec2(.68 / resolution, 0.);
      vec2 gradient = vec2(texture2D(trail, uv + e).r - texture2D(trail, uv - e).r,
        texture2D(trail, uv + e.yx).r - texture2D(trail, uv - e.yx).r);
      float steepness = min(4.5, thickness / (cell * 4.08));
      n = normalize(n + vec3(gradient.x, 0., gradient.y) * vTrail * steepness);
      if (soil == 0) {
        // A low sun cannot reach the floor across the opposite wall.
        // Leave the sunward face bright as the displaced geometry tapers.
        vec2 ray = groundSun.xz * (min(.41, cut * thickness) / max(.45, groundSun.y));
        float ahead = texture2D(trail, uv + ray * (.69 / (3. * cell * resolution))).r;
        float occlusion = smoothstep(.032, .28, cut - ahead);
        float exposed = smoothstep(.07, .56, dot(n.xz, groundSun.xz));
        trenchShade = vTrail * smoothstep(.015, .46, cut) * (.49 + .45 * occlusion) * (1. - .82 * exposed);
      }
    }
    pressed = min(1., pressed + scuff);
    sink += scuff;
  }
  vec3 skyColour = groundFill(vAt, n);
  float bank = smoothstep(.0008, .048, vState.x);
  float broken = max(bank, (1. - n.y) * smoothstep(.02, .22, pressed));
  float sky = clamp(.54 + .46 * n.y - vState.w * .58, .22, 1.);
  float shadow = getShadowMask();
  #if defined(USE_SHADOWMAP) && NUM_DIR_LIGHT_SHADOWS == 1 && NUM_POINT_LIGHT_SHADOWS == 0 && NUM_SPOT_LIGHT_SHADOWS == 0
    // A small moving directional map may end on the visible ground.
    // Feather its last texels without losing local occlusion in a print.
    vec3 sc = vDirectionalShadowCoord[0].xyz / vDirectionalShadowCoord[0].w;
    vec2 edge = abs(sc.xy - .5);
    shadow = mix(shadow, 1., smoothstep(.396, .499, max(edge.x, edge.y)));
  #endif
  float light = shadow * vLight;
  light *= 1. - trenchShade;
  vec2 r = mat2(.8, .6, -.6, .8) * p;
  vec4 drift = texture2D(grains, r * vec2(.058, .123));
  vec4 grains1 = texture2D(grains, p * .41 + drift.rg * .019);
  vec4 grains2 = texture2D(grains, r * 2.27);
  vec4 facets = texture2D(grains, p * 1.53 + drift.rg * .012);
  // Side walls expose fresh grains all the way down. Project on the two
  // vertical planes to prevent long streaks in a deep, nearly upright cut.
  vec2 slope = n.xz * n.xz;
  vec4 wallX = texture2D(grains, vAt.zy * .94);
  vec4 wallZ = texture2D(grains, vAt.xy * .94);
  vec4 wall = mix(wallX, wallZ, slope.y / max(.001, slope.x + slope.y));
  float vertical = 1. - smoothstep(.13, soil == 1 ? .6 : .8, n.y);
  grains1 = mix(grains1, wall, vertical);
  vec4 crystals = mix(texture2D(grains, vAt.zy * 2.67), texture2D(grains, vAt.xy * 2.67),
    slope.y / max(.001, slope.x + slope.y));
  grains2 = mix(grains2, crystals, vertical);
  facets = mix(facets, crystals, vertical);
  vec2 coarse = (grains1.rg - .5) * 2.;
  vec2 fine = (grains2.rg - .5) * 2.;
  float micro = 1. - smoothstep(.0012, .009, pixel);
  float chip = (grains1.a - .5) * 2.;
  float crust = smoothstep(.35, .64, grains1.a + .25 * (grains2.a - .5));
  vec3 colour;
  float rough = 1.;
  float ao = max(.18, 1. - vState.w) * (1. - .24 * sink);
  if (soil == 0) {
    // Compressed snow is denser and transmits more blue skylight.
    // Microfacets live in the surface, and vanish below a pixel.
    vec4 flakes = mix(vec4(.5), texture2D(grains, r * 7.1), micro);
    vec2 bump = coarse * (.086 + .29 * broken) + fine * (.155 + .14 * broken) + (flakes.rg - .5) * .34;
    bump += (drift.rg - .5) * vec2(.11, .143);
    n = normalize(n + vec3(bump.x, (wall.a - .5) * vertical * .68, bump.y) * (1. - .36 * pressed));
    float ndl = max(0., dot(n, groundSun));
    float frost = .944 + .096 * (drift.a - .5) + .047 * chip + .085 * (grains2.a - .5) + .10 * (flakes.a - .5);
    float crustLight = 1. + broken * (.37 * chip - .24 * (1. - crust));
    vec3 blue = mix(vec3(.56, .71, .82), vec3(.087, .365, .84), clamp(sink * .86 + broken * .32, 0., 1.));
    vec3 scatter = skyColour * blue * sky * ao;
    vec3 direct = sunlight * (.036 + .687 * ndl) * light * (1. - .39 * sink);
    colour = (scatter + direct) * frost * crustLight * (1. - .07 * pressed);
    vec3 h = groundHalf(groundSun + eye);
    float sparkle = smoothstep(.783, .99, facets.b) * smoothstep(.18, .64, dot(h, n));
    sparkle *= smoothstep(.33, .85, grains2.a) * micro * smoothstep(.64, .94, vNormalGround.y) * (1. - .84 * pressed);
    colour += sunlight * light * (sparkle * 1.19 + .025 * pow(max(0., dot(n, h)), 17.));
    rough = .87 - .19 * pressed;
  } else if (soil == 1) {
    // A softened waterline follows the cavity. Let fine soil break up
    // the wet margin without reflecting the individual triangle edges.
    float wetDepth = vState.z + scuff * .032;
    float shore = smoothstep(.20, .46, sink + .13 * chip + .07 * (grains2.a - .5) + .16 * (drift.a - .5));
    float pool = shore * smoothstep(.0006, .012, wetDepth);
    // Metre-wide fields of drying crust and soaked soil. Water darkens the
    // porous bed first, then closes its fine relief and shines as a whole.
    float field = .55 * drift.a + .45 * texture2D(grains, p * .113).a;
    float soaked = smoothstep(.37, .58, field + .07 * chip);
    float damp = clamp(.12 + .70 * soaked + .22 * pressed + .09 * chip, 0., 1.);
    float calm = smoothstep(.84, 1., damp + .06 * (grains2.a - .5)) * smoothstep(.93, .992, vNormalGround.y) * (1. - .8 * smoothstep(.1, .5, vState.w));
    vec3 level = n;
    // Shift the crumbs by their own height, so they stand up at a low angle.
    // The filter follows the area of a pixel, as the map is anisotropic.
    float grainy = sqrt(length(dFdx(vAt)) * length(dFdy(vAt)));
    float near = 1. - smoothstep(.0014, .009, grainy);
    vec2 lean = eye.xz / max(.38, eye.y) * (grains2.a - .45) * .011 * near * (1. - vertical);
    vec2 q = p + lean, s = mat2(.8, .6, -.6, .8) * q;
    grains2 = mix(texture2D(grains, s * 2.27), crystals, vertical);
    fine = (grains2.rg - .5) * 2.;
    vec4 grit = mix(vec4(.5), mix(texture2D(grains, s * 5.1), crystals, vertical), near);
    vec4 dust = mix(vec4(.5), texture2D(grains, q * 15.7), 1. - smoothstep(.0006, .0036, grainy));
    // Crumbs stand on the crust. Their tops dry first and turn pale.
    float crumb = smoothstep(.50, .72, grit.a) * (1. - .55 * pressed);
    vec2 bump = (coarse * (.27 + .15 * broken) + fine * .42 + (grit.rg - .5) * .5 + (dust.rg - .5) * .12) * (1. - .45 * damp);
    n = normalize(n + vec3(bump.x, 0., bump.y));
    float ndl = max(0., dot(n, groundSun));
    vec3 earth = mix(vec3(.158, .108, .066), vec3(.036, .0235, .0142), damp);
    earth *= 1. - .18 * smoothstep(.04, .37, sink);
    earth *= max(.3, 1. + .52 * chip + .62 * (grains2.a - .5) + .5 * (grit.a - .5) + .28 * (dust.a - .5));
    // Dark gaps between the crumbs.
    earth *= 1. - .5 * near * (1. - smoothstep(.16, .42, .6 * grit.a + .4 * grains2.a)) * (1. - .6 * damp);
    float crisp = smoothstep(.42, .66, .6 * grains1.a + .4 * grains2.a) * (1. - .85 * damp);
    earth = mix(earth, vec3(.235, .168, .108) * (.8 + .5 * dust.a), (.28 + .5 * crumb) * crisp);
    // A bank turned away from the sun still sees the lit ground before it.
    vec3 bounce = sunlight * .11 * smoothstep(.02, .5, 1. - n.y);
    colour = earth * (skyColour * sky + bounce + sunlight * ndl * light) * ao;
    rough = .92 - .40 * damp;
    vec3 halfway = groundHalf(groundSun + eye);
    vec3 dull = mix(n, level, .55);
    colour += sunlight * light * .012 * damp * pow(max(0., dot(normalize(dull), halfway)), 14.);
    // A closed film follows the broad slope, not the grains below it.
    vec3 wetFace = normalize(level + vec3(bump.x, 0., bump.y) * .10);
    float mirror = pow(1. - max(.10, dot(eye, wetFace)), 5.);
    vec3 above = sceneActive ? skyColour * vec3(1.5, 1.22, .98) : vec3(.63, .73, .8);
    float skin = calm * (.72 + .28 * smoothstep(.3, .6, grains1.a));
    colour = mix(colour, above * sky * ao * (.4 + .6 * light), skin * (.03 + .42 * mirror));
    colour += sunlight * light * skin * .32 * pow(max(0., dot(wetFace, halfway)), 190.);
    // Near a low sun the sky is far brighter than overhead. A wet face that
    // mirrors this part of the sky shines over a wide area.
    vec3 seen = 2. * dot(eye, wetFace) * wetFace - eye;
    float around = pow(max(0., dot(seen, groundSun)), 9.) * (.25 + .75 * light);
    colour += sunlight * around * (.05 + .30 * mirror) * (.55 * skin + .25 * damp) * ao;
    rough = mix(rough, .24, skin);
    // A saturated bed catches the sky. Blend radiance at the irregular
    // waterline so a steep wall cannot turn into a tilted stripe of chrome.
    if (pool > 0.) {
      vec3 film = normalize(vec3(.006 * coarse.x, 1., .006 * coarse.y));
      float grazing = pow(1. - max(0., dot(eye, film)), 4.);
      float sediment = smoothstep(.004, .031, wetDepth);
      vec3 silt = mix(vec3(.038, .025, .015), vec3(.066, .045, .027), sediment);
      // The soft light under a shallow, turbid film comes from a wider
      // solid angle than the direct illumination of the earth below it.
      float filmLight = shadow * mix(.12 + .51 * max(0., groundSun.y), vLight, .26);
      vec3 water = silt * (skyColour * .93 + sunlight * max(0., groundSun.y) * filmLight) * (1. + .05 * chip);
      vec3 dome = mix(skyColour * 1.09, sceneActive ? skyColour * vec3(2.3, 1.9, 1.52) : vec3(.65, .76, .9), grazing);
      water += dome * (.03 + .40 * grazing) * (.45 + .32 * sediment + .11 * sky) * (.5 + .5 * shadow);
      vec3 mirrored = 2. * dot(eye, film) * film - eye;
      water += sunlight * pow(max(0., dot(mirrored, groundSun)), 9.) * (.05 + .42 * grazing) * (.25 + .75 * shadow);
      water += sunlight * .41 * filmLight * pow(max(0., dot(film, halfway)), 278.);
      colour = mix(colour, water * (.91 + .09 * ao), pool);
      n = normalize(mix(n, film, pool));
      rough = mix(rough, .09, pool);
    }
  } else {
    float wet = soil == 3 ? 1. : 0.;
    float ripples = 1. - smoothstep(.008, .053, pixel);
    float ridge = (p.y + .24 * p.x) * 47. + drift.a * 5.1 + grains1.a * .21 + texture2D(grains, r * .023).a * 15.;
    float wave = (sin(ridge) - .37 * sin(2. * ridge)) * (1. - pressed) * ripples;
    wave *= smoothstep(.18, .66, drift.a) * (1. - .64 * wet);
    vec4 grit = mix(vec4(.5), texture2D(grains, p * 8.3), micro);
    vec2 bump = (coarse * (.084 + broken * .13) + fine * .21 + (grit.rg - .5) * .42) * (1. - (.41 + .31 * wet) * pressed)
      + wave * vec2(.037, .172);
    n = normalize(n + vec3(bump.x, 0., bump.y));
    float ndl = max(0., dot(n, groundSun));
    vec3 dune = mix(vec3(.66, .437, .244), vec3(.314, .175, .079), wet);
    // Saturation darkens the compacted lugs. Let the raised sand
    // between them pick up light even under a grazing view.
    float damp = wet * smoothstep(.33, .85, drift.a + .21 * chip);
    float lug = wet * smoothstep(.642, .84, pressed);
    dune *= 1. + .22 * (drift.a - .5) + .068 * chip + .54 * (facets.b - .5) * micro + .22 * (grit.a - .5)
      - .21 * pressed - .16 * damp - .31 * lug;
    colour = dune * (skyColour * sky + sunlight * ndl * light) * ao;
    float sheen = pow(1. - max(0., dot(n, eye)), 5.);
    float smoothBed = smoothstep(.33, .79, n.y);
    colour += wet * (.11 + damp * .22 + lug * .088) * sheen * skyColour * smoothBed;
    colour += sunlight * light * (.013 + wet * .093 + damp * .083 - lug * .028)
      * pow(max(0., dot(n, groundHalf(groundSun + eye))), 33. + damp * 28.);
    rough = .96 - wet * .53;
  }
  colour *= 1. - .21 * scuff;
  if (debugView == 1) colour = vec3(sink, bank, pressed);
  if (debugView == 2) colour = n * .5 + .5;
  if (debugView == 3) colour = vec3(vState.z * 25., rough, ao);
  if (debugView == 4) colour = vec3(light, sky, vState.w);
  if (debugView == 5) { gl_FragColor = vec4(vAt.y, vAt.x, vAt.z, 1.); return; }
  gl_FragColor = vec4(colour, 1.);
  #include <tonemapping_fragment>
  #include <colorspace_fragment>
  #include <fog_fragment>
}
`
