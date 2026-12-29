// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk } from '../core/gl.js';

// Close-up structure of bare stone, painted over a finished base colour. Each pattern holds smaller copies of itself and the
// smaller ones gather along the marks of the larger, so big planes stay calm and their borders keep breaking up.
chunk('stone', /* glsl */ `
#include <fractal>
vec4 noiseOn(Patch s, vec2 k, float shift) { return textureGrad(uNoiseTex, s.p * k + shift, s.dx * k, s.dy * k); }
vec4 cellsOn(Patch s, float size, float shift) { vec2 k = vec2(1. / (size * 24.)); return textureGrad(uCellTex, s.p * k + shift, s.dx * k, s.dy * k); }

// A round growth with lobed edges in the middle of some cells: x cover, y place from centre (0) to rim (1).
vec2 rosette(vec4 cell, float wide, float share, float fray) {
  vec2 off = (cell.ba - .5) / .6;
  float turn = atan(off.y, off.x + 1e-5), g = cell.g * 40.;
  float r = (.17 + .13 * fract(g)) * (1. + .13 * sin(turn * 5. + g) + .09 * sin(turn * 9. - g * 2.) + .06 * sin(turn * 17. + g * 3.) + fray);
  float at = length(off) / r, soft = 1.2 / (wide * r);
  return vec2(smoothstep(1. + soft, 1. - soft, at) * smoothstep(1. - share, 1.04 - share, cell.g) * smoothstep(.02, .10, cell.r), min(at, 1.));
}

// \`steep\`: 1 on walls, where the patch must have y upward. \`busy\`: 1 near edges and the foot. \`own\`: random per face; most faces rest,
// with marks along their borders only. \`beds\`: strength of layering. \`brush\`: fineDabs of the same patch.
vec3 stoneMarks(vec3 c, Patch s, vec2 toSun, float lit, float steep, float height, float rise, float under, float busy, float own, float beds, vec4 brush) {
  float px = s.px, seen = smoothstep(.016, .005, px);
  if (seen > 0.) {
    vec4 wide = noiseOn(s, vec2(1. / 9.), .13), mid = noiseOn(s, vec2(1. / 2.3), .57);
    float rest = smoothstep(.64, .56, own) * smoothstep(.0007, .003, px) * (1. - busy); // from right before it, a quiet face shows its small marks too
    float gather = max(busy, smoothstep(.50, .62, wide.r * .6 + mid.g * .4) * (1. - rest)), crisp = mix(.5, 1., smoothstep(.006, .002, px));

    // Shade glows with light from sea and sand, so its marks can be read from close by.
    float shade = 1. - lit, close = smoothstep(.0025, .001, px);
    vec3 bounce = mix(vec3(dot(c, vec3(.3, .59, .11))), c, .7) * mix(vec3(1.24, 1.25, 1.28), vec3(1.38, 1.30, 1.21), smoothstep(-.10, .10, brush.x + (mid.b - .5) * .3));
    c = mix(c, bounce, shade * smoothstep(.005, .0015, px) * (1. - under));

    // Chips on chips and cracks that fork: every copy keeps to the borders of the one before it.
    float chips = max(mix(.35, 1., gather) * (1. - .8 * rest), .9 * close * shade), forks = max(mix(.6, 1., gather) * (1. - .85 * rest), close * shade), pen = 0., tone = 0., grain = 0., size = 1.15, crack = 0.;
    vec2 rims = vec2(0);
    mat2 m = mat2(.92, .39, -.39, .92);
    for (int i = 0; i < 5; i++) {
      float cell = size / px, there = smoothstep(5., 16., cell);
      if (there <= 0.) break;
      vec2 k = vec2(1., .66) / (size * 24.), bend = (mid.rg - .5) * .35 * size;
      vec4 t = textureGrad(uCellTex, (m * s.p + bend) * k + float(i) * .29, (m * s.dx) * k, (m * s.dy) * k);
      float gap = t.r * cell / 1.8, chip = smoothstep(.46, .52, t.g) * chips * there;
      float fine = smoothstep(800., 400., cell); // nearer, the steps of the texture's 8 bits would show in its thin lines
      float side = dot((t.ba - .5) / .6, m * toSun), edge = min(.16, 9. / cell), rim = smoothstep(edge, edge * .5, t.r) * fine;
      tone += (t.g - .5) * mix(.25, 1., chips) * there;
      rims = max(rims, vec2(smoothstep(.08, .14, side), smoothstep(-.08, -.14, side)) * rim * chip);
      pen = max(pen, smoothstep(.95, .15, gap) * smoothstep(.40, .52, i == 0 ? wide.g : mid.r) * forks * there * fine * exp2(-.35 * float(i)));
      if (i == 1) crack = smoothstep(.16, .05, t.r);
      if (i > 1) grain = max(grain, smoothstep(.80, .84, t.g) * smoothstep(.34, .34 + 4. / cell, t.r) * there * smoothstep(34., 18., cell)); // always small, however near
      // Some planes are broken up all over, the others only along their borders.
      chips = max(chips * smoothstep(.62, .22, t.r), .9 * smoothstep(.66, .70, t.g) * smoothstep(.03, .10, t.r));
      forks *= smoothstep(.50, .12, t.r);
      m = mat2(.60, .80, -.80, .60) * m;
      size *= .26;
    }

    // Beds that split into thinner beds, each with a lit lip or a shaded hollow under the ledge above.
    float ledge = 0., lip = 0., layer = 0.;
    beds *= 1. - .75 * rest;
    if (beds > 0.) {
      float y = rise + (wide.g - .5) * .26 + (mid.r - .5) * .05, thick = .58, open = beds;
      for (int i = 0; i < 4; i++) {
        float there = smoothstep(4., 12., thick / px);
        if (there <= 0.) break;
        float u = y / thick + float(i) * 3.7, f = fract(u), h = hash11(floor(u) + float(i) * 17.), aa = px / thick;
        float body = smoothstep(0., aa, f) * smoothstep(1., 1. - aa, f);
        layer += (h - .5) * body * open * there;
        ledge = max(ledge, smoothstep(.80 - aa, .80 + aa, f + (brush.x) * .2) * step(h, .45) * open * there);
        lip = max(lip, smoothstep(.84 - aa, .84 + aa, f + (brush.y) * .2) * step(.62, h) * open * there);
        open *= step(.56, fract(h * 7.3));
        thick *= .31;
      }
    }

    float value = clamp(tone * .46 * (1. - .5 * rest) + layer * .26 + brush.x * .16, -.45, .45);
    vec3 mark = c * mix(vec3(1.), value > 0. ? vec3(1.42, 1.34, 1.18) : vec3(.34, .40, .56), abs(value));
    mark = mix(mark, mark * mix(vec3(1.04, .98, .91), vec3(.96, 1., 1.02), smoothstep(-.05, .05, brush.y)), .8);
    mark = mix(mark, mix(mark * vec3(1.26, 1.25, 1.22), vec3(1., .96, .86), .40 * lit), max(rims.x, lip) * mix(.75, 1., lit) * crisp);
    mark *= 1. - vec3(.32, .30, .20) * max(rims.y, ledge) * .9 * crisp;

    float glow = shade * (1. - under);
    mark = max(mark, min(c * mix(1., .78, glow), mix(vec3(.30, .30, .355), vec3(.42, .40, .44), glow))); // only cracks and the seat go darker than a luminous slate

    // Crystals sit in clusters.
    float cluster = smoothstep(.54, .62, mid.g) * (1. - under);
    mark = mix(mark, brush.y > 0. ? mix(mark, vec3(.99, .96, .90), .5) : mark * vec3(.56, .52, .54), grain * cluster * .8);
    mark = mix(mark, mark * mix(vec3(.58, .55, .60), vec3(.40, .37, .40), lit), pen * .9 * crisp);

    // Seepage leaves a ledge here and there, runs down in a tongue that narrows and wavers, and breaks off at the beds it crosses.
    if (steep > 0.) {
      vec2 q = vec2(s.p.x + (mid.g - .5) * .16 + brush.x * .02, -(rise + (wide.g - .5) * .26)) / vec2(.62, 1.74), i = floor(q);
      vec3 h = hash32(i + 23.);
      vec2 e = (q - i - vec2(.3 + .4 * h.y, .04)) * vec2(.62, 1.74);
      float along = e.y / mix(.35, 1.6, h.z), wide1 = mix(.018, .16, fract(h.y * 17.) * fract(h.z * 13.)) * sqrt(max(1. - along, 0.)) * (1. + brush.y * .8);
      float drip = step(h.x, .55) * smoothstep(wide1 + px, wide1 - px, abs(e.x)) * smoothstep(0., .02, e.y) * smoothstep(1., .55, along) * (1. - .8 * ledge);
      mark *= mix(vec3(1.), vec3(.74, .71, .72), drip * steep * (1. - under) * mix(.9, .5, rest));
    }

    // Lichen on a few dry faces, crusts of coral weed under water.
    float dry = smoothstep(.5, 1.1, height), crust = max(dry * max(step(.7, fract(own * 7.31)) * mix(.6, 1., lit), .8 * close * shade), under * .8);
    if (crust > 0.) {
      vec4 big = cellsOn(s, .34, .21), small = cellsOn(s, .085, .63);
      float many = smoothstep(.46, .60, mid.r * .5 + wide.g * .5);
      vec2 a = rosette(big, .34 / px, .55 * many, brush.x * .5), b = rosette(small, .085 / px, .5 * many, brush.x * .3) * vec2(smoothstep(6., 20., .085 / px), 1.);
      bool top = a.x > b.x;
      vec2 r = top ? a : b;
      float kind = fract((top ? big.g : small.g) * 23.);
      vec3 hue = kind < .45 ? vec3(.69, .74, .58) : kind < .78 ? vec3(.91, .87, .71) : vec3(.80, .52, .25);
      if (under > .5) hue = kind < .4 ? vec3(.74, .50, .52) : kind < .7 ? vec3(.80, .74, .58) : vec3(.45, .55, .38);
      float light = dot(c, vec3(.3, .59, .11));
      hue *= mix(.30, 1.05, smoothstep(.15, .85, light)) * (1. + brush.x * .35 + tone * .2);
      hue *= mix(.84, 1.08, smoothstep(.55, .80, r.y));
      mark = mix(mark, hue, r.x * crust * .7);
    }

    // Olive weed and barnacles around the waterline, weed fuzz below it.
    float tidal = smoothstep(.65, .15, height + (mid.r - .5) * .9);
    if (tidal > 0.) {
      vec2 k = vec2(4.2, 1.5);
      vec4 fuzz = textureGrad(uDabTex, s.p.yx * k, s.dx.yx * k, s.dy.yx * k);
      float weed = smoothstep(.50, .56, mid.g * .55 + fuzz.r * .45) * tidal;
      vec3 green = mix(vec3(.60, .66, .46), vec3(.82, .86, .62), smoothstep(.45, .55, fuzz.g));
      mark = mix(mark, mark * green * 1.08, weed * mix(.75, .55, under));
      // Barnacles crowd in a few cracks, hardly lighter than the stone.
      const float SHELL = .015;
      float band = smoothstep(-.75, -.15, height) * smoothstep(.42, .12, height + (wide.r - .5) * .5) * crack * smoothstep(.53, .58, mid.g) * smoothstep(4., 9., SHELL / px);
      if (band > 0.) {
        vec4 shell = cellsOn(s, SHELL, .41);
        vec2 off = (shell.ba - .5) / .6;
        float g = fract(shell.g * 31.), wide = .16 + .32 * g * g, d = length(off) / wide, soft = 1.2 * px / (SHELL * wide);
        float live = band * step(.35, shell.g) * smoothstep(.02, .08, shell.r), slit = smoothstep(.14 + soft, .14, abs(off.x + off.y * (g - .5)) / wide) * step(d, .5) * smoothstep(5., 8., SHELL * wide / px);
        vec3 cone = mix(vec3(dot(mark, vec3(.3, .59, .11))) * vec3(1.04, 1., .95), mark, .3) * mix(.88, 1.24, smoothstep(-.05, .05, dot(off, toSun) + .03));
        mark = mix(mark, cone * (1. - .4 * slit), smoothstep(1. + soft, 1. - soft, d) * live);
      }
    }
    c = mix(c, mark, seen);
  }
  return c;
}

// The same for any ground or solid. \`s\` comes from patchOn(world, n); \`height\` is metres above the present sea level.
vec3 stoneDetail(vec3 c, Patch s, vec3 n, float height, float under) {
  vec3 a = abs(n);
  vec2 toSun = a.y > max(a.x, a.z) ? uSun.xz : a.x > a.z ? uSun.zy : uSun.xy;
  float steep = smoothstep(.57, .40, a.y);
  vec4 block = cellsOn(s, 2.6, .77); // where the surface has no faces of its own, blocks this wide take their part
  return stoneMarks(c, s, toSun, smoothstep(-.05, .35, dot(n, uSun.xyz)), steep, height, s.p.y, under, smoothstep(.12, .03, block.r), block.g, steep * .8, fineDabs(s, 3.));
}
`);
