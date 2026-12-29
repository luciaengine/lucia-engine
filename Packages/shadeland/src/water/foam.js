// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk, drawFullscreen, FULLSCREEN_VS, generateMips, setState, Target } from '../core/gl.js';
import { jumpFlood } from './shore.js';

const WEB_RES = 1024, TILE = 10; // texels and metres per repeat of the web texture
const FROTH = 32; // cells of froth across its texture
const WEB_RANGE = 0.4, WEB_FILL = 0.1; // thread distances (m) stored as 1 and, inside a webbed junction, as 0
const ROCK_RES = 1024;

chunk('crest', /* glsl */ `
#include <swash>
// How strong the crest of wave k is at p, 0..1: broken along its length, no two waves alike. exposure = shoreAt(p).b.
float crestPower(float k, vec2 p, float exposure) {
  float gate = smoothstep(.40, .56, textureLod(uNoiseTex, p / 61. + hash22(vec2(k, 3.7)), 0.).r);
  return min(wavePower(k, exposure), 1.) * gate;
}
`);

chunk('foam', /* glsl */ `
#include <crest>
uniform sampler2D uWebTex;  // tileable: rgb distance to the threads of small, medium and large cells (each set is part of the one before); a bubbles
uniform sampler2D uFrothTex; // tileable round bubbles of very different sizes, in cells: rg from the middle of the nearest one, b its radius, a depth inside it
uniform sampler2D uRockTex; // r distance to rocks and cliffs standing in the water (m), gb unit vector away from them, a their size 0..1, or down to -1 over stones just below the surface
struct Foam {
  float cover;  // 0..1 opacity of the foam on the surface here: crests near 1, thin films about .2
  float thick;  // 0..1 painted tone: 0 blue-grey underside, .35 pale grey, .7 white, 1 sunlit cream
  float shadow; // 0..1 darkening this foam casts on the ground below this point
};

struct Print {
  vec2 dx, dy; // steps of p from pixel to pixel (m)
  float px;    // their mean size (m)
  float seen;  // the same on a picture 882 pixels high: decides which details show, so a denser screen adds none
  float eye;   // distance from the eye (m)
  float far;   // 1 while drawing for the whole-island view, 0 for the beach
};

// Distances in metres. Smoothing the texture lifted the middle of the threads by about a texel; this brings the finest back to zero.
vec4 netOf(vec4 web) {
  vec3 d = web.rgb * ${WEB_RANGE + WEB_FILL} - ${WEB_FILL};
  return vec4(mix(d, sqrt(max(d * d - 1.3e-4, 0.)), step(0., d)), web.a);
}
// Broad shapes need no sharpness along the view, so a plain mip level by the pixel size px does (much cheaper than gradients).
vec4 noiseLod(vec2 q, float metres, float px) { return textureLod(uNoiseTex, q / metres, log2(max(px * 512. / metres, 1.))); }
vec4 webLod(vec2 q, vec2 shift, float px) { return netOf(textureLod(uWebTex, q / ${TILE}. + shift, log2(max(px * ${WEB_RES / TILE}, 1.)))); }
vec4 webAt(vec2 q, vec2 shift, vec2 dx, vec2 dy) { return netOf(textureGrad(uWebTex, q / ${TILE}. + shift, dx / ${TILE}., dy / ${TILE}.)); }
// How deep a point lies inside a thread (m, < 0 outside): half widths hw against the distances d of the three nets.
float inThread(vec3 hw, vec3 d) { vec3 c = hw - d; return max(c.x, max(c.y, c.z)); }
// Union of two shapes given as depth inside them, with a web of radius k where they meet.
float weld(float a, float b, float k) { float h = max(k - abs(a - b), 0.) / k; return max(a, b) + h * h * k * .25; }
// Rounded top of a cushion, from the depth inside its outline.
float cushion(float inside_) { return 1. - exp(-max(inside_, 0.) / .045); }
// Round lobes side by side: 1 on their tops, 0 in the sharp valleys between them.
float bumps(vec2 q, float spacing, float px) {
  float d = textureLod(uNoiseTex, q / (spacing * 16.), max(log2(px * 32. / spacing), 0.)).b;
  return 1. - min(d * d * 1.7, 1.);
}

// A cell of froth; each holds at most one bubble.
struct Bead {
  vec2 to;    // from the middle of the bubble to this point (m)
  float r;    // its radius (m)
  float in_;  // how deep this point lies inside it (m), < 0 outside
  float dice; // random per bubble
};
Bead beadAt(vec2 q, float cell, float px) {
  vec4 t = textureLod(uFrothTex, q / (cell * ${FROTH}.), log2(max(px * ${WEB_RES / FROTH}. / cell, 1.)));
  return Bead(t.xy * cell, max(t.z, .01) * cell, t.w * cell, fract(t.z * 97.));
}
// Lays a bubble over f: a white fleck from afar; close up a clear film with a hair-thin rim, a glint toward the sun and a
// soft shade beside it. milky: 1 keeps it a white bead.
void paintBead(inout Foam f, Bead b, float show, float milky, float px, float seen) {
  vec2 sun = normalize(uSun.xz), u = b.to / b.r;
  float size = b.r / seen, lit = dot(u, sun);
  float body = clamp(b.in_ / px + .5, 0., 1.) * show, clear = smoothstep(3.5, 8., size) * max(step(.25, b.dice), smoothstep(9., 14., size)) * (1. - milky);
  float rim = 1. - smoothstep(px * .6 + b.r * .05, px * 1.3 + b.r * .16, b.in_);
  float glint = max(smoothstep(.27, .17, length(u - sun * .50)), .6 * smoothstep(.16, .06, length(u + sun * .55)));
  float beside = smoothstep(-.1, .35, 1. - length(u + sun * .45)) * smoothstep(1.5, 4., size) * smoothstep(-.6, -.3, b.in_ / b.r);
  f.shadow = max(f.shadow, beside * show * .55);
  float tone = mix(mix(.82, .70 + .35 * lit, smoothstep(1.5, 4., size)), mix(.12 + .15 * lit, .95, max(rim * smoothstep(-1.2, .4, lit), glint)), clear);
  float cover = mix(.95, max(max(rim * mix(.55, .95, smoothstep(-.8, .6, lit)), glint), .16 + .18 * smoothstep(.2, -.9, lit)), clear);
  f.thick = mix(f.thick, tone, body);
  f.cover = mix(f.cover, max(cover, f.cover * .55), body);
}

struct Wave {
  float age;   // periods since its front crossed the still waterline
  float back;  // distance behind its front (m)
  float trail; // the same behind the mean front of this stretch of shore: the lace keeps its shape where single tongues run ahead
  float climb; // mean run-up of this stretch (m)
  float index;
  float size;  // how much foam it carries: about 1 for a strong wave at the default settings, up to 1.7
  float crest; // 0..1 how far it has risen toward breaking while it still travels
  float white; // 0..1 how much foam that crest carries at this point of its line
  float lull;  // 1 on stretches of shore this wave leaves quiet
  float rock;  // 1 beside rocks and cliffs, 0 a few metres off
  float coord; // distance of this point from the still waterline (m)
  float bend;  // 1 on the tight outward curves of islets and spits
};

// The net a wave drags behind its front, at one point.
struct Lace {
  vec3 hw;    // half widths of the small, medium and large threads (m)
  vec3 flat_; // how much of the swelling at their junctions is kept
  vec4 patch_, area; // noise that moves with the net
  float edge; // 0 at the front, about 1 where the net ends
  float thin; // 0 fresh .. 1 drained: it wears thin from the sea side
};
Lace laceAt(Wave w, vec2 q, float xi, vec2 shift, vec4 broad, float more, float px, float far) {
  Lace l;
  l.patch_ = noiseLod(q + shift * 5.3, 5.3, px);
  l.area = noiseLod(q - shift * 9.1, 9.1, px);
  l.edge = xi + (l.area.r - .5) * .7 + (broad.g - .5) * 1.1;
  l.thin = smoothstep(.26, .90, w.age + .22 * (l.edge - .6));
  // Junctions of the finer nets are flatter, so where these nets end no blobs stay behind. Far out all of them are.
  l.flat_ = vec3(.35, .45, mix(.8, .25, smoothstep(.25, .55, l.edge))) * (1. - .8 * l.thin);
  float old = smoothstep(.76, 1.14, w.age + (l.patch_.g - .5) * .3 - .1 * more);
  float inside_ = (1. - smoothstep(.78, .98, l.edge)) * max(smoothstep(-.24, -.04, w.age), smoothstep(.05, .75, w.white));
  // From afar the net is drawn plainly: even threads at least a pixel wide.
  float heavy = mix((.55 + 1.7 * smoothstep(.40, .75, l.patch_.g)) * mix(1., .62, smoothstep(.25, .65, l.edge)), 1., far * .8);
  vec3 hw = .006 + vec3(.005, .009, .018) * heavy * (1. + .7 * more) + vec3(-.2, .15, .40) * px * far;
  hw.xy -= .14 * vec2(1. - (1. - smoothstep(.24, .46, l.edge)) * smoothstep(.34, .45, l.area.g), smoothstep(.42, .66, l.edge + (l.area.b - .5) * .5));
  // Here and there the foam stays deep behind the front, its holes small and round; the roll opens from its back.
  float deep = smoothstep(.60, .70, l.area.g) * (1. - smoothstep(.10, .34, xi)) * smoothstep(-.06, .08, w.age) * (1. - smoothstep(.12, .45, w.age));
  float shut = mix(.8, -.35, smoothstep(-.12, .06, w.age));
  // Beside rocks it is torn open from the start.
  float solid = smoothstep(-.2, -.08, w.age) * (1. - smoothstep(shut - .3, shut + .2, xi)) * w.size * (1. - .8 * w.rock);
  // The strip a crest drags along at sea is denser near its line.
  float strip = w.white * (1. - smoothstep(-.24, -.08, w.age)) * smoothstep(.55, .0, xi);
  hw += .02 * min(more, 0.) + vec3(.0, .5, 1.) * (.06 * deep * (1. - far) + .3 * solid) + vec3(.01, .03, .05) * strip;
  // Late in its life the net tears, small cells first; quiet stretches never get a whole one.
  float gone = smoothstep(.56, .36, l.area.b * .3 + l.patch_.r * .7);
  hw -= vec3(.05, .04, .012 + .05 * old) * gone * mix(.25, 1., old) + vec3(.05, .04, .03) * w.lull * smoothstep(.35, .6, l.patch_.b);
  l.hw = mix(vec3(-.12), hw * mix(1., .32, l.thin) - .02 * old * old, inside_);
  return l;
}
float inLace(Lace l, vec4 web) {
  // Junctions swell with the threads that meet there; those too broad for them open into a small cell instead of staying
  // behind as solid flakes.
  vec3 d = web.rgb, c = min(l.hw - max(d, max(d * l.flat_, max(l.hw, 0.) * -.8)), d + l.hw * 3.4 + .005);
  return max(c.x, max(c.y, c.z));
}

// A piece of foam around one point: a net and a band welded together.
struct Shape {
  Lace lace;
  vec2 q, shift; // where the point lies in the net
  vec2 out_;     // across the band, toward its far side
  float stretch; // how much the net is pulled along out_
  float back;    // distance behind the edge of the net (m)
  float outer, wide; // distance behind the near side of the band, and its width (m)
  float fillet;  // radius of the weld (m)
  float torn;    // shaved off all around (m)
};
// How deep the point lies in the foam (m, < 0 outside), given the net there.
float inShape(Shape h, vec4 web) {
  return weld(min(inLace(h.lace, web), h.back - .01), min(h.outer, h.wide - h.outer), h.fillet) - h.torn;
}
// The same a small step away.
float inShapeAt(Shape h, vec2 to, float px) {
  float slide = dot(to, h.out_);
  h.back += slide;
  h.outer += slide;
  return inShape(h, webLod(h.q + to + h.out_ * slide * (h.stretch - 1.), h.shift, px));
}
// Light on the cushion: > 0 on slopes that face the sun.
float relief(Shape h, float body, float px) {
  float rise = cushion(body) - cushion(inShapeAt(h, normalize(uSun.xz) * .05, px));
  return rise * (rise > 0. ? 2.4 : 1.3);
}

// What shows from close by. windows: where finer nets cross the holes; busy: where bubbles crowd in the foam.
void closeUp(inout Foam f, Shape h, float body, float windows, float busy, float px, float seen_) {
  if (seen_ > .010) return;
  vec2 sun = normalize(uSun.xz);
  if (windows > 0. && f.cover < .95) for (int i = 0; i < 2; i++) {
    float k = i == 0 ? 4. : 16., seen = smoothstep(.0384, .024, seen_ * k);
    if (seen <= 0.) break;
    vec4 n = noiseLod(h.q * k + h.shift * 7., 7., px * k);
    float thread = inThread(vec3(-.1, .004, .012) + .020 * smoothstep(.40, .75, n.g) - .09 * smoothstep(.54, .40, n.r), max(webLod(h.q * k, h.shift.yx, px * k).rgb, -.012)) / k;
    float drawn = clamp(thread / px + .5, 0., 1.) * seen * windows * mix(.75, .45, n.b);
    f.thick = mix(f.thick, .8, drawn * (1. - f.cover));
    f.cover = max(f.cover, drawn);
  }
  // Every strand is a string of bubbles: big ones along its borders, small ones between them, holes where some have burst.
  for (int i = 0; i < 3; i++) {
    float cell = i == 0 ? .05 : i == 1 ? .018 : .0065, seen = smoothstep(5., 10., cell / seen_);
    // Bubbles stray two cells from the foam at most.
    if (seen <= 0. || body < -3. * cell || (i > 1 && busy <= 0. && body > cell)) break;
    Bead b = beadAt(h.q + float(i) * 3.1, cell, px);
    b.to += h.out_ * dot(h.out_, b.to) * (1. / h.stretch - 1.);
    b.r *= seen;
    // On the border of two cells the filter mixes the ways to both middles, which would pass for a middle; the depth tells.
    b.in_ = min(b.r - length(b.to), b.in_);
    // How deep in the foam the middle of the bubble lies decides for all of it; the smallest make do with this point.
    float loose = cell * (.2 + 1.8 * pow(b.dice, 9.));
    float at = i > 1 || body > 2. * cell ? body : inShapeAt(h, -b.to, px);
    float within = smoothstep(.5, 1.2, at / cell) * seen, disc = clamp(b.in_ / px - .3, 0., 1.);
    f.thick += within * busy * (dot(b.to / cell, sun) * .5 - .22 * (1. - smoothstep(px * .5, px * 1.5, abs(b.in_))));
    float burst = within * step(.86, b.dice) * step(float(i), 1.) * step(cell * .2, b.r) * smoothstep(1.5, 3., b.r / seen_);
    f.shadow = max(f.shadow, burst * disc * .5 * smoothstep(-.2, .5, dot(b.to / b.r, sun)));
    f.cover *= 1. - .92 * burst * disc;
    paintBead(f, b, step(-loose, at) * (1. - smoothstep(.2, .5, at / cell)) * seen, 0., px, seen_);
  }
  f.thick = sat(f.thick);
}

// One wave: the roll at its front and the lace it drags behind.
// base is p less its coord along out_, the direction to sea; rim the nearest point of the front, in coordinates that
// travel with it; depth: water over the ground (m).
Foam waveFoam(Wave w, vec2 base, vec2 rim, vec2 out_, vec2 sunShift, float depth, float more, Print pr) {
  Foam f = Foam(0., 0., 0.);
  float S = mix(1., 2.6, pr.far), aa = pr.px / S, seen = pr.seen / S; // from here on lengths are painted metres
  vec2 shift = hash22(vec2(w.index, 6.));
  float back = w.back / S, trail = w.trail / S, climb = w.climb / S;
  float top = max(excursion(clamp(w.age, 0., SW_UP)), 0.), ebb = climb * (1. - excursion(max(w.age, SW_UP)));
  float broken = smoothstep(-.28, .10, w.age);
  float rest = mix(1.9, 2.7, w.size) * (1. + .35 * more) * mix(1., .6, w.lull), full = rest + .45 * climb;
  float reach = rest * mix(.6, 1., broken) + .45 * climb * top;
  if (back > full * 1.7 || back < -.5) return f;

  // Position in the net. It opens while the wave climbs; draining water then carries it back to sea, fastest at the edge.
  float drag = .7 * exp(-max(trail, 0.) / 2.5), open = full / reach;
  float m = (trail + ebb * (.7 - drag)) * open, stretch = (1. + ebb * drag / 2.5) * open, xi = max(m, 0.) / full;
  // Around an islet all lines out to sea start from a few points, which would stretch the net into shards: there it stays put.
  float held = .8 * w.bend;
  vec2 q = base / S + out_ * mix(m, w.coord / S, held);
  stretch = mix(stretch, 1., held);
  vec2 dx = (pr.dx + out_ * dot(out_, pr.dx) * (stretch - 1.)) / S, dy = (pr.dy + out_ * dot(out_, pr.dy) * (stretch - 1.)) / S;
  rim /= S; // noise read here varies along the front only
  vec4 along = noiseLod(rim + shift * 40., 7., aa), broad = noiseLod(rim - shift * 43., 21., aa);
  // While it travels it starts as a thin line of dashes, pointed at both ends, that thicken and close up as it rises.
  // From afar such a line would be a wire along the whole coast: there only short stretches show, with long gaps between them.
  float away = smoothstep(18., 30., pr.eye);
  float standing = smoothstep(0., .12, w.crest) * (1. - smoothstep(-.12, .0, w.age)), dash = 0., stout = 0.;
  if (standing > 0.) {
    // Without the fine octaves, which would cut the dashes off bluntly.
    vec2 slow = noiseLod(rim + shift * 40., 7., .4).rg;
    dash = smoothstep(.0, mix(.38, .16, away), noiseLod(rim - shift * 43., 21., .4).r + (slow.r - .5) * mix(.8, .45, away) - mix(mix(.45, .24, w.crest) - .16 * smoothstep(-.42, -.20, w.age), .54, away));
    stout = smoothstep(.38, .62, slow.g);
    w.white = dash * standing * w.crest * mix(.4, 1., stout);
  }
  Lace lace = laceAt(w, q, xi, shift, broad, more, aa, pr.far);
  vec4 patch_ = lace.patch_, area = lace.area;
  // Threads keep wandering a little while they age.
  vec2 qw = q + (patch_.rg - .5) * (.12 + .22 * w.age);

  // Outline of the front: round lobes side by side, and lobes on lobes as the eye comes closer.
  float roll = smoothstep(-.24, -.06, w.age) * (1. - smoothstep(-.02, .12, w.age));
  float swash = smoothstep(-.06, .08, w.age), late = smoothstep(.34, .56, w.age);
  float knob = bumps(rim - shift * 7., .5, aa);
  // Out at sea they are shallow, or their valleys would cut the thin line into blunt pieces.
  float lobe = mix(.30, .10, standing * (1. - roll)) * (bumps(rim + shift * 9., 1.3, aa) - .6) + mix(mix(.05, .13, smoothstep(.36, .60, broad.r)), .20, roll) * (knob - .6);
  lobe = lobe * mix(1., .5, late);
  if (seen < .012) lobe += .012 * smoothstep(.012, .006, seen) * (bumps(rim, .16, aa) - .6);
  float outer = back + lobe + .03;
  // Its width: calm stretches, a few broad masses that open into the lace, a slim rope while the water drains.
  float mass = smoothstep(.48, .64, broad.g) * smoothstep(.36, .60, along.g);
  float lip = mix(mix(.07, .16, smoothstep(.35, .65, along.r)) + .24 * mass * (1. - smoothstep(.15, .4, w.age)), .06 + .07 * smoothstep(.3, .7, along.r), late);
  float wide = max(max(roll * mix(.14, .85, w.size) * (.45 + .7 * along.g + .35 * knob), swash * lip * mix(.85, 1.1, w.size) * (1. - smoothstep(.96, 1.1, w.age))),
                   dash * dash * mix(.10, .32, w.crest * w.crest) * mix(.6, 1.15, knob) * mix(.5, 1.6, stout) * standing);

  vec4 web = webAt(qw, shift, dx, dy);
  float torn = .3 * w.rock * smoothstep(.50, .40, broad.r) + .05 * (1. - smoothstep(0., .03, wide)) * (1. - swash) * (1. - roll);
  Shape h = Shape(lace, qw, shift, out_, stretch, min(back, outer), outer, wide, mix(.02 + .04 * swash, .02, smoothstep(.2, .5, xi)), torn);
  float body = inShape(h, web);
  // Round holes where the foam is thick, and rows of beads that carry on the line of a thread past its end.
  if (body > .02) body = mix(body, min(body, (.76 - web.a) * .16), smoothstep(.05, .09, back) * smoothstep(.42, .50, area.r) * (1. - pr.far) * (1. - roll));
  float tail = smoothstep(.86, .96, lace.edge) * (1. - smoothstep(1.1, 1.3, lace.edge)) * swash * (1. - .7 * lace.thin);
  body = max(body, (web.a - .46 - max(web.b, 0.) * 7.) * .11 - .15 * (1. - tail));
  // Dry-brush: here and there a border breaks into stipple.
  float dry = smoothstep(.40, .50, area.g) * smoothstep(.40, .50, patch_.r) * (1. - pr.far);
  // The dashes of a travelling crest fray out at their ends.
  dry = max(dry, .7 * standing * smoothstep(.15, .5, dash) * smoothstep(.95, .5, dash) * (1. - roll) * (1. - pr.far));
  float dots = 0.;
  if (dry > 0. && body > -.07 && body < .06) dots = smoothstep(.36, .46 + aa * 5., webLod(q * 2.1, shift.yx, aa * 2.1).a) * smoothstep(-.07, -.01, body);
  // Close up the bubbles below take over the border.
  float worn = .08 * (.05 * smoothstep(5., 10., .05 / seen) + .018 * smoothstep(5., 10., .018 / seen)) * (1. - pr.far);
  float cover = max(clamp((body - dry * .025 - worn) / aa + .5, 0., 1.), dry * dots);
  // A thin film trails beside some of the threads.
  float brush = textureLod(uDabTex, q.yx / 3.7, log2(max(aa * 277., 1.))).g;
  float film = .18 * smoothstep(-.05, -.03, body + (brush - .5) * .08) * smoothstep(.48, .56, patch_.b * .3 + area.g * .7) * swash * (1. - late) * (1. - pr.far) * smoothstep(.0, .06, back);

  float busy = smoothstep(.48, .58, patch_.g);
  float windows = smoothstep(.50, .60, area.b * .5 + patch_.r * .5 + .16 * smoothstep(-.14, .0, body)) * swash * (1. - smoothstep(.45, .75, lace.edge)) * (1. - .6 * lace.thin) * smoothstep(.02, .1, back);

  if (max(cover, film) > 0.) {
    // The lip itself is one soft shape: brush marks across it would look like piping.
    float curl = swash * smoothstep(lip + .06, lip * .6, outer);
    float tone = .64 + .2 * roll + .1 * curl + relief(h, body, aa) * smoothstep(.1, .3, max(wide, swash))
               + ((brush - .5) * mix(.9, .22, curl) + (patch_.r - .5) * mix(.9, .5, curl)) * (1. - .7 * roll);
    // The front hangs over the sand: a cool wash along its foot, lost along half of it.
    float band = .10 * smoothstep(.47, .66, along.g) * mix(1., 2.2, roll) * smoothstep(.05, .16, wide);
    tone = min(tone, mix(.10, 1., smoothstep(band * .4, band * 1.3 + 1e-4, outer + (patch_.g - .5) * .03)));
    if (roll > 0.) {
      vec2 at = q + shift * 9., up = at + normalize(uSun.xz) * .12;
      float puff = noiseLod(up, 8., aa).b - noiseLod(at, 8., aa).b + .5 * (noiseLod(up, 3.6, aa).b - noiseLod(at, 3.6, aa).b);
      tone = mix(tone, min(tone, .84 + puff * 2.), roll * smoothstep(.0, .1, body));
    }
    // Thin foam lets the sand through, and every other bridge far out is hardly more than a tint.
    float opaque = mix(.72, .97, smoothstep(.0, .035, body + .02 * (patch_.g - .5))) * mix(1., .8, smoothstep(.3, 1., xi) * (1. - smoothstep(.05, .1, body)));
    opaque *= mix(1., mix(.86, .98, smoothstep(.36, .58, patch_.r)), smoothstep(.0, .2, back));
    opaque *= 1. - .55 * smoothstep(.35, .65, lace.edge) * smoothstep(.50, .60, area.b) * swash;
    f.thick = sat(tone);
    f.cover = max(cover * opaque * mix(1., .85, lace.thin), film);
  }

  // The same shape, moved toward the sun, seen on the ground below. It fades as the threads wear thin.
  float slide = dot(sunShift, out_) / S, blur = .008 + depth * .02 + aa;
  vec2 to = sunShift / S + out_ * slide * (stretch - 1.);
  float shade = 0.;
  if (depth > 0. && (w.age > -.24 || w.white > 0.)) {
    float thin = lace.thin, edge = lace.edge;
    lace.hw = min(lace.hw, .08);
    shade = smoothstep(0., blur * 2., min(inLace(lace, webLod(qw + to, shift, aa)), back + slide) + .008) * smoothstep(.0, .05, depth);
    shade *= mix(.42, .80, smoothstep(.0, .15, depth)) * (1. - .4 * smoothstep(.6, 1.6, depth)) * mix(1., .35, thin) * mix(1., .5, smoothstep(.35, .7, edge));
  }
  // Contact line on the sand under the lobes, broken into accents.
  float drop = .012 + .05 * smoothstep(-.02, .06, lobe);
  float under = smoothstep(-drop - aa, -drop * .5 + aa, outer) * (1. - smoothstep(.0, .02, outer)) * smoothstep(.02, .14, wide) * smoothstep(.34, .50, along.g);
  f.shadow = max(shade, under);
  if (pr.far <= 0.) closeUp(f, h, body, windows, busy, aa, seen);
  return f;
}

// What the highest reach leaves on the sand: a string of drying beads, here and there two of them joined, a faint line
// where the water paused on its way back, and a few loose drops. washed: 0 where a newer wave has taken them away.
void residue(inout Foam f, float line, float run, float age, float index, vec2 p, vec2 base, vec2 out_, float washed, Print pr) {
  float S = mix(1., 2.6, pr.far), pause_ = line - .26 * run;
  float fade = washed * smoothstep(.46, .56, age) * (1. - smoothstep(1.45, 1.95, age)) * (1. - .8 * pr.far) * (1. - f.cover);
  if (line < -.3 * S || line > S + .3 * run || fade <= 0.) return;
  vec2 shift = hash22(vec2(index, 9.1));
  vec4 n = noiseLod(base + shift * 30., 4.7, pr.px), slow = noiseLod(base - shift * 30., 11., pr.px);
  float bent = .05 - (n.g - .5) * .16, off = (line - bent) / S, dry = smoothstep(.9, 1.6, age), aa = pr.px / S, seen_ = pr.seen / S;
  float stroke = clamp((.03 * (bumps(base / S + shift, .3, aa) - .78) - abs(off)) / aa + .3, 0., 1.) * .8;
  float second = clamp((.012 * smoothstep(.42, .54, n.r) - abs(pause_ - (slow.g - .5) * .5) / S) / aa + .3, 0., 1.) * smoothstep(.62, .7, age) * .4;
  float drawn = max(stroke, second) * fade;
  f.thick = mix(f.thick, .85, drawn);
  f.cover = max(f.cover, drawn);
  for (int i = 0; i < 3; i++) {
    float cell = i == 0 ? .085 : i == 1 ? .03 : .011, seen = smoothstep(2., 4., cell / seen_);
    if (seen <= 0. || (i > 1 && abs(off) > cell + .06)) break;
    Bead b = beadAt(p / S + float(i) * 5.3 + shift, cell, aa);
    // The middle of a bead decides whether it hangs on the string.
    float at = off - dot(b.to, out_), string = i == 0 ? step(abs(at), .055) * mix(.95, .5, dry) : smoothstep(cell + .06, cell * .5, abs(at)) * smoothstep(.60, .46, n.r) * mix(.7, .5, dry);
    float loose = i < 2 ? .05 * smoothstep(.7, .2, at) * step(0., at) : 0.;
    // The string holds none smaller than a pea and none larger than a thumb; from close by they turn out to be bubbles too.
    float over = b.r - clamp(b.r, i == 0 ? .018 : 0., .034);
    b.r -= over;
    b.in_ -= over;
    paintBead(f, b, step(b.dice, max(string, loose)) * fade * seen * mix(1., .8, dry), smoothstep(.002, .006, seen_), aa, seen_);
  }
}

// Impact foam, open lace and a pair of spreading crescents around everything that stands in the water. sea: unit vector out to sea.
void rockFoam(inout Foam f, vec2 p, vec4 rock, vec2 sea, Swash s, float more, Print pr) {
  float S = mix(1., 1.7, pr.far), aa = max(pr.px, .003) / S, r = rock.r / (S * mix(.7, 1.25, rock.a));
  if (r > 4.6 || rock.a < .01 || s.depth <= 0.) return;
  // Time since the last crest passed here, and which wave that was; the surge starts and ends at zero, so its wrap is invisible.
  float beat = s.phase + max(s.shore.g, 0.) / (uWave.y * CREST_PACE), since = fract(beat);
  float power = max(.6 * s.shore.b, crestPower(s.index + floor(beat), p, s.shore.b)) * mix(.4, 1.1, rock.a) * (1. - .7 * s.calm);
  float surge = smoothstep(0., .06, since) * (1. - smoothstep(.12, .95, since)) * power;
  vec4 n = noiseLod(p, 7.3, pr.px), wide = noiseLod(p, 23., pr.px);
  // Noses that face the sea take the blow; the lee and the recesses between rocks stay dark.
  float ahead = textureLod(uRockTex, worldUV(p + rock.gb * 1.5), 0.).r - rock.r, facing = dot(rock.gb, sea);
  float nose = mix(.18, 1., smoothstep(-.4, .6, facing + (wide.r - .5) * 1.6)) * mix(.4, 1., smoothstep(.5, 1.25, ahead));

  float reach = (.25 + 3. * surge * smoothstep(0., .2, since)) * nose * (.4 + 1.2 * n.g) * (1. + .3 * more);
  float fall = r / max(reach, .05);
  vec2 q = p / S + (n.rg - .5) * .5, shift = vec2(.31, .77);
  float burst = .35 * surge * (1. - smoothstep(.06, .30, since)) * (1. - smoothstep(.2, 1., fall));
  float foot = .10 * nose * (1. - smoothstep(.0, .6, fall)) * smoothstep(.40, .56, wide.g + .15 * surge);
  vec3 hw = vec3(-.02, .018, .034) * (.4 + 1.3 * n.r) * (1. + .7 * more) + (burst + foot) * vec3(.3, .7, 1.);
  // Away from the foot the cells never close.
  hw = min(hw, mix(vec3(.3), vec3(.012, .045, .085) * (.6 + .8 * n.g), smoothstep(.15, .5, r)));
  hw = mix(vec3(-.12), hw, (1. - smoothstep(.7, 1.15, fall)) * smoothstep(.02, .25, surge + foot * 4.));

  // Two unequal crescents leave the foot one after the other, curl around the seaward side and dissolve in the lee.
  Shape h = Shape(Lace(hw, vec3(.35, .4, .4), n, wide, fall, 0.), q, shift, rock.gb, 1., 1., -1., 0., .03, 0.);
  float even = r + (wide.r - .5) * .7 + (n.g - .5) * .12 - .35 * (rock.g * sea.y - rock.b * sea.x);
  for (int i = 0; i < 2; i++) {
    float at = .35 + 2.6 * since - .7 * float(i), life = sat(at / 2.6);
    float stroke = noiseLod(p + float(i) * vec2(3.1, 5.7) + s.index, 11., pr.px).r;
    float half_ = (i == 0 ? .13 : .08) * smoothstep(-.5, .6, facing + (stroke - .5) * 3.) * smoothstep(.40, .56, i == 0 ? n.g : n.r) * (1. - life) * smoothstep(.2, .5, at) * smoothstep(.0, .2, power);
    if (half_ > .006 && half_ - abs(even - at) > min(h.outer, h.wide - h.outer)) {
      h.outer = half_ + even - at;
      h.wide = half_ * 2.;
    }
  }
  float body = inShape(h, webAt(q, shift, pr.dx / S, pr.dy / S)), sunk = smoothstep(0., .05, s.depth);
  if (body < -.15) return;
  float brush = textureLod(uDabTex, q.yx / 2.3, log2(max(aa * 445., 1.))).g;
  Foam g = Foam(0., 0., 0.);
  g.thick = sat(.62 + relief(h, body, aa) + (brush - .5) * 1.1 + (n.r - .5) * .6);
  g.cover = clamp(body / aa + .5, 0., 1.) * mix(.97, .75, smoothstep(.3, 2.6, r)) * mix(.8, 1., smoothstep(0., .03, body));
  if (pr.far <= 0.) closeUp(g, h, body, smoothstep(.46, .56, n.g) * smoothstep(1.1, .7, fall) * smoothstep(.02, .25, surge), smoothstep(.44, .56, n.r), aa, pr.seen / S);
  g.cover *= sunk;
  f.thick = mix(f.thick, g.thick, g.cover);
  f.cover = max(f.cover, g.cover);
  f.shadow = max(f.shadow, g.shadow * sunk);
}

// All foam at p, drawn at the scale pr.far asks for.
Foam foamDrawn(vec2 p, Swash s, Print pr) {
  Foam f = Foam(0., 0., 0.);
  vec4 rock = textureLod(uRockTex, worldUV(p), 0.);
  bool near_ = s.coord < uWave.y * CREST_PACE + 6.;
  if (!near_ && rock.r > 8.) return f;

  // The slider makes threads thinner or thicker and the lace narrower or wider; near zero it fades everything.
  float slope = max(s.shore.a, .05), more = clamp(uSea.x - 1., -1., 1.);
  const float e = 1.5;
  vec4 around = vec4(shoreAt(p + vec2(e, 0)).g, shoreAt(p - vec2(e, 0)).g, shoreAt(p + vec2(0, e)).g, shoreAt(p - vec2(0, e)).g);
  vec2 out_ = around.xz - around.yw;
  float run = length(out_) / (2. * e), bend = smoothstep(.08, .22, (dot(around, vec4(1.)) - 4. * s.shore.g) / (e * e));
  out_ /= max(run * 2. * e, 1e-4);
  if (near_) {
    // Where two shores face each other the direction flips and fronts race: no wave can be drawn there.
    float one = smoothstep(.6, .9, run);
    vec2 base = p - out_ * s.coord;
    vec2 lean = out_ - seaward(p); // fronts follow the true waterline, waves the smoothed one
    float depth = max(s.depth, 0.);
    vec2 sunShift = normalize(uSun.xz) * min(.09 + depth * .5, .34);
    Swash top = s;
    top.crest = 0.;
    // White shows only on a crest that already stands well above the water, and never against a rock out at sea.
    float next = max(wavePower(s.index + 1., s.shore.b), .05);
    float risen = smoothstep(.28, .90, crestLift(top, s.shore.b) / (SIZE_SEEN * next)) * smoothstep(.15, .35, next) * smoothstep(1.5, 3.5, rock.r);
    // From far away a wave stays without white until it breaks.
    risen *= smoothstep(85., 60., pr.eye) * (1. - pr.far);

    // The newest wave first; what it hides is never computed. Tone is gathered as share-weighted sum.
    float open = 1., drawn = 0.;
    if (one > 0.) for (int j = 2; j >= 0; j--) {
      float behind = s.coord - s.front[j];
      if (open <= 0. || behind < -2.5 || behind > (7.5 + .8 * s.run[j]) * mix(1., 2.6, pr.far)) continue;
      Wave w;
      w.index = s.index + float(j - 1);
      w.age = s.phase + 1. - float(j);
      w.coord = s.coord;
      w.bend = bend;
      w.crest = j == 2 ? risen : 0.;
      w.white = 0.;
      w.rock = smoothstep(2.8, .6, rock.r) * max(rock.a, 0.);
      if (w.age > 1.2 || (w.age < -.24 && w.crest <= 0.)) continue;
      // The climb where this wave's front stands, so everything on the way to sea from there moves as one.
      float sway = j == 2 ? s.front.z - frontAt(w.age, s.run.z) : 0.;
      float front = frontAt(w.age, runup(w.index, base + out_ * s.front[j], s.shore.b) / slope) + sway;
      vec2 aside = vec2(-out_.y, out_.x) * 2.7;
      w.climb = (runup(w.index, base - aside, s.shore.b) + runup(w.index, base + aside, s.shore.b)) / slope * .5;
      w.trail = s.coord - frontAt(w.age, w.climb) - sway;
      // A crest bends around the stacks it meets.
      w.back = s.coord - front - 1.6 * max(rock.a, 0.) * exp(-rock.r * .7) * smoothstep(-.03, -.15, w.age);
      float power = wavePower(w.index, s.shore.b);
      w.lull = (1. - s.calm) * smoothstep(.50, .40, textureLod(uNoiseTex, base / 53. + hash22(vec2(w.index, 5.3)), 0.).g + .16 * (s.shore.b - .6));
      w.size = min(pow(power, .7) * mix(1., .6, smoothstep(.4, 1., slope)), 1.7) * mix(1., .6, w.lull);
      Foam g = waveFoam(w, base, base + lean * clamp(w.back, -.6, .8), out_, sunShift, depth, more, pr);
      float here = one * smoothstep(.02, .15, power) * mix(1., .6, w.lull), over = smoothstep(0., .25, w.back) * smoothstep(-.26, -.12, w.age);
      f.cover = max(f.cover, g.cover * here * open);
      f.shadow = max(f.shadow, g.shadow * here * open);
      float share = (1. - drawn) * g.cover * open;
      f.thick += share * g.thick;
      drawn += share;
      open *= 1. - over;
    }
    f.thick /= max(drawn, 1e-3);
    // Traces on the bare sand, unless a newer wave has washed them away.
    if (s.coord < 0. && slope < .5) {
      float swept = s.phase < SW_UP ? -s.run.y * max(excursion(s.phase), 0.) : -s.run.y;
      for (int j = 0; j < 2; j++) residue(f, s.coord + s.run[j], s.run[j], s.phase + float(1 - j), s.index + float(j - 1), p, base, out_, j == 0 ? smoothstep(.0, -.06, s.coord - swept) : 1., pr);
    }
  }
  // Stones that almost reach the surface part the lace.
  f.cover *= smoothstep(-.6, -.1, rock.a);
  rockFoam(f, p, rock, out_, s, more, pr);
  // Dark water stays between the foam and a wall that rises from the deep, or its steps would cut the white into teeth.
  float wall = smoothstep(.15, .5, s.depth) * smoothstep(.1, .4, rock.a);
  if (wall > 0.) f.cover *= clamp((rock.r - wall * (.34 - .30 * bumps(p, 1.7, pr.px))) / pr.px + .5, 0., 1.);
  float fade = smoothstep(0., .4, uSea.x);
  f.cover *= fade;
  f.shadow *= fade;
  return f;
}

// Foam at p (m). Seen from far away it is painted with a larger brush; the two sizes blend while the view zooms.
// dx, dy: steps of p from pixel to pixel (m), taken before any discard.
Foam foamAt(vec2 p, Swash s, vec2 dx, vec2 dy) {
  Foam f = Foam(0., 0., 0.);
  if (uSea.x <= 0.) return f;
  Print pr = Print(dx, dy, max(sqrt(length(dx) * length(dy)), 1e-4), 0., 0., 0.);
  pr.seen = pr.px * uScreen.y / 882.;
  pr.eye = distance(uCamPos.xyz, vec3(p.x, uWave.x, p.y));
  float far = smoothstep(.35, .65, uPaint.w);
  for (int i = 0; i < 2; i++) {
    float share = i == 0 ? 1. - far : far;
    if (share <= 0.) continue;
    pr.far = float(i);
    Foam g = foamDrawn(p, s, pr);
    f.cover += g.cover * share;
    f.thick += g.thick * share;
    f.shadow += g.shadow * share;
  }
  return f;
}
`);

const CELLS = /* glsl */ `
in vec2 vUv;
uvec3 pcg(uvec3 v) { v = v * 1664525u + 1013904223u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; v ^= v >> 16u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; return v; }
vec3 cellHash(ivec2 c, int n, int layer) { return vec3(pcg(uvec3((c % n + n) % n, layer))) / 4294967295.; }
`;

// Which small, medium and large cell a texel belongs to. Every cell joins the nearest larger one whole,
// so the borders of large cells are also borders of the smaller ones.
const CELL_FS = /* glsl */ `
${CELLS}
uniform sampler2D uNoiseTex;
out vec4 o;
float cellOf(inout vec2 uv, int n, int layer) {
  vec2 best = vec2(0.);
  float d = 9., id = 0.;
  ivec2 c = ivec2(floor(uv * float(n)));
  for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
    ivec2 k = c + ivec2(x, y);
    vec2 s = (vec2(k) + .5 + (cellHash(k, n, layer).xy - .5) * .74) / float(n);
    float q = distance(s, uv);
    if (q < d) { d = q; best = s; ivec2 w = (k % n + n) % n; id = float(w.x + w.y * n) + 1.; }
  }
  uv = best;
  return id;
}
void main() {
  vec2 uv = vUv + (textureLod(uNoiseTex, vUv * 2., 2.).rg - .5) * .05;
  float small = cellOf(uv, 36, 5), medium = cellOf(uv, 19, 6), large = cellOf(uv, 10, 7);
  o = vec4(small, medium, large, 1.);
}`;

const BORDER_FS = /* glsl */ `
uniform sampler2D uCells;
uniform int uLevel;
in vec2 vUv;
out vec2 o;
void main() {
  vec2 e = 1. / vec2(textureSize(uCells, 0));
  float c = texture(uCells, vUv)[uLevel], r = texture(uCells, vUv + vec2(e.x, 0.))[uLevel], u = texture(uCells, vUv + vec2(0., e.y))[uLevel];
  o = c != r ? vUv + vec2(e.x * .5, 0.) : c != u ? vUv + vec2(0., e.y * .5) : vec2(9.);
}`;

// Distance to the cell borders with every hole rounded: a point only counts as open when a disc fits around it.
// The disc is a fixed share of the largest one the cell holds, so junctions swell into webs and no hole closes.
const WEB_FS = /* glsl */ `
${CELLS}
uniform sampler2D uCells;
uniform sampler2D uSmall;
uniform sampler2D uMedium;
uniform sampler2D uLarge;
out vec4 o;
float border(sampler2D t, vec2 uv, out vec2 away) {
  vec2 v = uv - textureLod(t, uv, 0.).rg;
  v -= round(v);
  float d = length(v);
  away = v / max(d, 1e-6);
  return d * ${TILE}.;
}
float rounded(sampler2D t, int level, float cell, float share) {
  vec2 uv = vUv, to, dir;
  float id = textureLod(uCells, uv, 0.)[level];
  float hold = border(t, uv, dir), best = hold;
  // The point of this cell furthest from its borders tells how large a disc it holds.
  for (int i = 0; i < 160; i++) {
    float a = float(i) * 2.39996;
    to = uv + vec2(cos(a), sin(a)) * sqrt(float(i) / 160.) * cell * .9 / ${TILE}.;
    if (textureLod(uCells, to, 0.)[level] == id) hold = max(hold, border(t, to, dir));
  }
  float radius = hold * share;
  border(t, uv, dir);
  for (int i = 0; i < 16; i++) {
    to = uv + dir * radius / 16. / ${TILE}.;
    if (textureLod(uCells, to, 0.)[level] == id) uv = to;
    best = max(best, border(t, uv, dir));
  }
  return (best - radius + ${WEB_FILL}) / ${WEB_RANGE + WEB_FILL};
}
void main() {
  float bubble = 0.;
  const int n = 72;
  vec2 g = vUv * float(n);
  ivec2 c = ivec2(floor(g));
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec3 h = cellHash(c + ivec2(x, y), n, 17);
    bubble = max(bubble, h.z - length(g - vec2(c + ivec2(x, y)) - .15 - h.xy * .7) * 1.25);
  }
  o = vec4(rounded(uSmall, 0, 10. / 36., .35), rounded(uMedium, 1, 10. / 19., .35), rounded(uLarge, 2, 1., .35), bubble);
}`;

// Round bubbles that touch but never overlap, a few big ones among many small.
const FROTH_FS = /* glsl */ `
${CELLS}
out vec4 o;
vec2 seat(ivec2 k) { return vec2(k) + .1 + .8 * cellHash(k, ${FROTH}, 23).xy; }
void main() {
  vec2 q = vUv * ${FROTH}.;
  ivec2 c = ivec2(floor(q));
  o = vec4(0., 0., .1, -9.);
  for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
    ivec2 k = c + ivec2(x, y);
    vec2 mid = seat(k);
    float room = 9., dice = cellHash(k, ${FROTH}, 24).x;
    for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) if (i != 0 || j != 0) room = min(room, distance(mid, seat(k + ivec2(i, j))));
    float r = room * .5 * mix(.3, 1., dice * dice), in_ = r - distance(q, mid);
    if (in_ > o.w) o = vec4(q - mid, r, in_);
  }
}`;

const SOFTEN_FS = /* glsl */ `
uniform sampler2D uWeb;
in vec2 vUv;
out vec4 o;
void main() {
  vec2 e = 1. / vec2(textureSize(uWeb, 0));
  o = vec4(0.);
  float w = 0.;
  for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++) {
    float k = exp(-float(x * x + y * y) / 4.);
    o += k * texture(uWeb, vUv + vec2(x, y) * e);
    w += k;
  }
  o /= w;
}`;

const ROCK_SEED_FS = /* glsl */ `
#include <world>
in vec2 vUv;
layout(location = 0) out vec2 oSeed;
layout(location = 1) out vec4 oMask;
void main() {
  vec2 xz = (vUv - .5) * uWorld.x;
  float cliff = step(uWave.x, heightAt(xz)) * smoothstep(.55, .8, length(surfAt(xz).rg));
  bool solid = objectTop(xz) > uWave.x + .15 || cliff > .5;
  oSeed = solid ? vUv : vec2(9.);
  oMask = vec4(solid);
}`;

const ROCK_FIELD_FS = /* glsl */ `
#include <world>
uniform sampler2D uSeed;
uniform sampler2D uMask;
in vec2 vUv;
out vec4 o;
void main() {
  // Averaging a few neighbours hides the texel steps of the object map.
  vec4 sum = vec4(0.);
  float w = 0.;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 uv = vUv + vec2(x, y) / ${ROCK_RES}., s = texture(uSeed, uv).rg;
    float k = exp(-float(x * x + y * y) * .6);
    vec2 v = (uv - s) * uWorld.x;
    float d = s.x > 8. ? 99. : length(v);
    float size = s.x > 8. ? 0. : sqrt(textureLod(uMask, s, 4.).r);
    sum += k * vec4(max(d - .12, 0.), v / max(d, 1e-3), size);
    w += k;
  }
  sum /= w;
  float under = smoothstep(-.60, -.25, objectTop(vUv * uWorld.x - uWorld.x * .5) - uWave.x) * smoothstep(1., 1.5, sum.r);
  o = vec4(sum.r, sum.gb / max(length(sum.gb), 1e-3), mix(min(sum.a * 1.3, 1.), -1., under));
}`;

// Around jagged rocks neighbouring points look back at different corners. Averaging over a disc that grows with the
// distance leaves round outlines and steady directions, so nothing drawn from them breaks into rays.
const ROCK_SOFTEN_FS = /* glsl */ `
#include <world>
uniform sampler2D uField;
in vec2 vUv;
out vec4 o;
void main() {
  vec4 here = textureLod(uField, vUv, 0.), sum = here;
  if (here.r > 14.) { o = here; return; }
  float radius = (.5 + .5 * here.r) * uWorld.y;
  for (int i = 1; i <= 32; i++) {
    float a = float(i) * 2.39996;
    sum += textureLod(uField, vUv + vec2(cos(a), sin(a)) * sqrt(float(i) / 32.) * radius, 0.);
  }
  sum /= 33.;
  o = vec4(mix(here.r, sum.r, smoothstep(.1, 1.2, here.r)), sum.gb / max(length(sum.gb), 1e-3), sum.a);
}`;

export default function create(ctx) {
  const { gl, shared, terrain, params } = ctx;
  const pass = (target, name, fs, uniforms) => {
    target.bind();
    ctx.program(name, FULLSCREEN_VS, fs).use().set(uniforms || {});
    drawFullscreen(gl);
  };

  function bakeWeb() {
    const size = { w: WEB_RES, h: WEB_RES, wrap: 'repeat' };
    const seeds = () => new Target(gl, { ...size, color: ['rg32f'], filter: 'nearest' });
    const cells = new Target(gl, { ...size, color: ['rgba32f'], filter: 'nearest' });
    const start = seeds(), pairs = [0, 1, 2].map(() => [seeds(), seeds()]);
    const raw = new Target(gl, { ...size, color: ['rgba16f'] }), web = new Target(gl, { ...size, color: ['rgba16f'], mips: true });
    setState(gl, { depth: false, write: false });
    pass(cells, 'web-cells', CELL_FS);
    const nearest = pairs.map((pair, uLevel) => {
      pass(start, 'web-borders', BORDER_FS, { uCells: cells.color[0], uLevel });
      return jumpFlood(ctx, start.color[0], pair, WEB_RES / 4, true);
    });
    pass(raw, 'web', WEB_FS, { uCells: cells.color[0], uSmall: nearest[0], uMedium: nearest[1], uLarge: nearest[2] });
    pass(web, 'web-soften', SOFTEN_FS, { uWeb: raw.color[0] });
    generateMips(gl, web.color[0]);
    const aniso = gl.getExtension('EXT_texture_filter_anisotropic');
    if (aniso) gl.texParameterf(gl.TEXTURE_2D, aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    [cells, start, raw, ...pairs.flat()].forEach((t) => t.dispose());
    return web.color[0];
  }
  shared.uWebTex = bakeWeb();
  const froth = new Target(gl, { w: WEB_RES, h: WEB_RES, wrap: 'repeat', color: ['rgba16f'], mips: true });
  setState(gl, { depth: false, write: false });
  pass(froth, 'froth', FROTH_FS);
  generateMips(gl, froth.color[0]);
  shared.uFrothTex = froth.color[0];

  const rockSize = { w: ROCK_RES, h: ROCK_RES };
  const rockPair = [0, 1].map(() => new Target(gl, { ...rockSize, color: ['rg32f'], filter: 'nearest' }));
  const rockSeed = new Target(gl, { ...rockSize, color: ['rg32f', 'r8'], filter: 'nearest' });
  const rockMask = new Target(gl, { w: ROCK_RES, h: ROCK_RES, color: ['r8'], mips: true });
  const [rough, rocks] = [0, 1].map(() => new Target(gl, { ...rockSize, color: ['rgba16f'] }));
  shared.uRockTex = rocks.color[0];

  function rebuildRocks() {
    setState(gl, { depth: false, write: false });
    pass(rockSeed, 'rock-seed', ROCK_SEED_FS);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, rockSeed.fbo);
    gl.readBuffer(gl.COLOR_ATTACHMENT1);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, rockMask.fbo);
    gl.blitFramebuffer(0, 0, ROCK_RES, ROCK_RES, 0, 0, ROCK_RES, ROCK_RES, gl.COLOR_BUFFER_BIT, gl.NEAREST);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, rockSeed.fbo);
    gl.readBuffer(gl.COLOR_ATTACHMENT0);
    generateMips(gl, rockMask.color[0]);
    const uSeed = jumpFlood(ctx, rockSeed.color[0], rockPair, 32);
    pass(rough, 'rock-field', ROCK_FIELD_FS, { uSeed, uMask: rockMask.color[0] });
    pass(rocks, 'rock-soften', ROCK_SOFTEN_FS, { uField: rough.color[0] });
  }

  let stale = true, version = -1;
  terrain.onChange((rect) => (stale ||= rect.height !== false));
  params.on((key) => (stale ||= key === 'tide'));
  return {
    name: 'foam',
    prepass() {
      if (!stale && version === ctx.objectVersion) return;
      rebuildRocks();
      stale = false;
      version = ctx.objectVersion;
    },
  };
}
