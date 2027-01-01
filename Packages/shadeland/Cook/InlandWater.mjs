// Native material sources adapted from xikhar/shadeland #1 and #3 (MIT, Shikhar 2026).
// See ../Licenses/LICENSE.txt. The native mesh builder supplies the streams at runtime.
import { Mesh, setState } from '../src/core/gl.js';

const spray = /* glsl */ `
vec3 toss(vec4 mark, float t, vec2 forward, vec3 right, vec3 up) {
  // Foam rolls out along the surface; beads leave the curtain in staggered fans.
  float id = mark.w, seed = fract(id * .75487), fan = sin(id * 2.4);
  bool foam = id < 37., mist = id >= 114.;
  float age = fract(t * (foam ? .83 + seed * .57 : 1.15 + seed * .68) + id * .568);
  float arc = 4. * age * (1. - age);
  vec2 drift = forward * (.17 + seed * .58) + vec2(-forward.y, forward.x) * fan * .49;
  float apex = foam ? .055 + .23 * seed : .105 + .42 * seed * seed;
  vec3 p = vec3(drift.x * age, apex * arc, drift.y * age);
  float size = foam ? (.106 + .13 * age) : .004 + .012 * fract(id * .326);
  if (mist) {
    p *= vec3(1.4, 1.22, 1.4);
    size = .003 + .005 * seed;
  }
  size *= smoothstep(0., .14, age) * (1. - smoothstep(.56, 1., age));
  vec2 q = mark.xy;
  if (foam) {
    // Fan the rising spray away from the impact, then flatten as it settles.
    q.y *= .7 + .7 * (1. - age);
    q.x += q.y * dot(vec2(right.x,right.z),drift) * .8;
  } else {
    // Stretch the drop along its projected velocity, rounding it off at the apex.
    vec3 v = vec3(drift.x, 4. * apex * (1. - 2. * age), drift.y);
    vec2 screen = vec2(dot(v, right), dot(v, up));
    q += screen * dot(q, screen) * 1.15;
  }
  return mark.z * (p + size * (right * q.x + up * q.y));
}`;

const wash = /* glsl */ `
float dabHash(vec2 p) {
  vec3 k = fract(p.xyx * vec3(.1031,.1030,.0973));
  k += dot(k, k.yzx + 33.33);
  return fract((k.x + k.y) * k.z);
}
float dab(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f *= f * (3. - 2. * f);
  return mix(mix(dabHash(i), dabHash(i+vec2(1,0)), f.x),
             mix(dabHash(i+vec2(0,1)), dabHash(i+1.), f.x), f.y);
}
// Tiny broken strokes, filtered in both axes for narrow ribbons and pools
// seen edge-on. Offset the smaller wash so their texel grids never align.
float flecks(vec2 p) {
  float px = max(fwidth(p.x), fwidth(p.y));
  float mask = .64*dab(p)+.36*dab(mat2(1.4,1.3,-1.3,1.4)*p+5.);
  return (1.-smoothstep(.27,.84,px))*smoothstep(.68,.82,mask);
}
vec4 cascadePaint(vec4 mark, vec2 paint, float t) {
  vec3 white = vec3(.996,.985,.934), pale = vec3(.77,.91,.86);
  if (mark.w > 1.5) {
    vec2 p = mark.xy;
    float r = length(p);
    if (mark.w >= 37.) {
      float px = max(.05,.55*fwidth(r));
      float sun = dot(p,vec2(-.55,.83));
      float light = smoothstep(-.19,.18,sun+.35-r*.26);
      vec3 bead = mix(vec3(.43,.69,.76),white,light);
      bead = mix(bead,pale,.75*smoothstep(.54,.83,r));
      float glint = 1.-smoothstep(.1,.32,length(p-vec2(-.25,.34)));
      return vec4(mix(bead,vec3(1.),glint),1.-smoothstep(.78-px,.78+px,r));
    }
    float d = r + .46 * (dab(3.4*p + mark.w + t*.7)-.5);
    float lit = smoothstep(-.38,.08, p.y-.42*p.x+.2-d*.24);
    float froth = flecks(8.*p + mark.w + .32*t);
    vec3 mist = mix(vec3(.73,.86,.85),white,lit);
    float spatter = dab(22.*p+mark.w+.52*t);
    float billow = dab(6.*p+mark.w-.48*t);
    float edge = d-.12*froth+.29*(spatter-.5)+.36*(billow-.5);
    return vec4(mix(mist,white,froth),(.78+.22*froth)*(1.-smoothstep(.43,.96,edge)));
  }
  if (mark.w > .5) {
    vec2 p = mark.xy;
    float r = length(p);
    vec2 tile = p * (paint.x / 4.);
    vec2 drift = tile + .055*vec2(sin(9.*tile.y+t),cos(8.*tile.x-t));
    float noise = .14*(dab(drift*4.+.4*t)-.5);
    float d = length(tile) + noise;
    float edge = r + noise;
    // Thin advancing rims, torn into patches that trail off into clear water.
    vec2 outward = p / max(.14,r);
    vec2 wash = .38*outward + vec2(.32*d+.07*drift.x,d-.135*t);
    float lace = dab(10.*wash);
    float broken = dab(28.*wash+3.);
    float phase = 23.*d - 3.1*t + .95*(broken-.5);
    float rings = sin(phase);
    float rim = rings + 1.17*lace + .53*broken - .79;
    float aa = min(.36,.09*fwidth(phase));
    float foam = smoothstep(.68-aa,.97+aa,rim);
    float churn = mark.z*(1.-smoothstep(.18,.59,edge+.37*(lace-.5)));
    float beads = flecks(28.*wash) + .73*flecks(51.*wash+7.);
    foam = min(1.,foam+churn+beads*smoothstep(-.5,.65,rim));
    vec3 c = mix(vec3(.22,.58,.57),pale,.48+.19*rings+.22*broken);
    float cover = (1.-smoothstep(.57,.98,edge)) * (.12+.31*churn+.77*foam);
    return vec4(mix(c,white,foam),min(1.,cover));
  }
  if (mark.w < -50.) {
    float r = length(mark.xy);
    return vec4(mix(white,pale,.46*r),.91*(1.-smoothstep(.42,.95,r)));
  }
  if (mark.w < -1.5) {
    // Foam pulled into streaks, with gaps that grow as it breaks apart.
    float flow = mark.y - t;
    float arc = smoothstep(.10,.58,mark.z);
    float eddy = dab(vec2(mark.w,6.*flow))-.5;
    float w = mark.x + .9*eddy;
    float grain = dab(vec2(4.*(paint.x/.17 + .9*eddy)+mark.w,22.*flow));
    float spray = smoothstep(.28,.65,grain+.65*eddy);
    float streak = 1.-smoothstep(.06,.98,abs(w)+.55*(grain-.5));
    return vec4(mix(pale,white,spray),arc*streak*(.17+.77*spray));
  }
  // Both washes and their broken highlights travel downstream. No frame noise.
  float u = mark.x, steep = mark.z, flow = mark.y - t;
  // Sample the continuous noise lattice in meters. Preserve the original
  // spacing at the default brush size, including where the stream widens.
  float tile = paint.x / 1.9;
  float bend = dab(vec2(3.*tile,1.9*flow));
  float q = tile + .083*(bend-.5) + .025*sin(5.*tile + 3.*flow);
  float px = fwidth(q);
  float close = 1.-smoothstep(.004,.022,px);
  float fine = 1.-smoothstep(.012,.069,px);
  float twist = dab(vec2(17.*q,7.*flow))-.5;
  q += .032*twist + .027*sin(4.*flow+6.*q);
  float fold = dab(vec2(5.*q,2.8*flow));
  float stroke = dab(vec2(14.*q,4.2*flow));
  float grain = dab(vec2(32.*q,6.5*flow));
  float body = .57*fold + .33*stroke + .1*bend;
  // The rock splits the flow into veils. Anchor the gaps to the channel,
  // not the moving highlights, so a split persists as the water falls.
  float channel = tile+.046*sin(4.*mark.y+3.*tile)+.032*twist;
  float seams = dab(vec2(5.*channel+2.3,1.36*mark.y));
  float split = smoothstep(.56,.86,seams)*smoothstep(.06,.49,steep);
  float veil = .5+.5*cos(10.*channel+1.3*mark.y);
  vec3 c = mix(vec3(.21,.44,.48),vec3(.49,.77,.71),smoothstep(.17,.72,body));
  c = mix(c, pale, clamp(.42*steep + .18*body+.32*veil,0.,1.));
  float broken = fine * (grain-.5);
  float foam = smoothstep(.60,.73,.64*stroke + .36*fold + .19*broken + .055*steep);
  float glint = smoothstep(.71,.82,grain+.26*(fold-.5)) * fine;
  // Thin brush hairs ride inside the larger folds. Keep their length in
  // travel time, so they stretch as the curtain accelerates.
  float hairs = dab(vec2(73.*q,10.*flow));
  float cracks = dab(vec2(52.*q,14.*flow));
  float fibers = close*(hairs-.5);
  float glints = smoothstep(.68,.85,hairs+.34*(cracks-.5));
  float edge = abs(u + (q - tile)) + .063*(stroke-.5) + .07*fibers;
  float fringe = smoothstep(.74,.97,edge+.22*broken)*smoothstep(.23,.68,stroke);
  float lace = flecks(vec2(39.*q,18.*flow));
  float froth = .73*foam+.55*glint+fringe+.52*glints*close+.4*veil*steep;
  froth += lace*smoothstep(.41,.7,stroke);
  c += .16*broken + .27*fibers + close*.09*(cracks-.5);
  c = mix(c, pale, smoothstep(.38,.8,froth));
  c = mix(c, white, smoothstep(.59,1.12,froth+.47*fibers));
  float fleck = lace*.91 + glints*.44*close*smoothstep(.41,.72,stroke);
  float alpha = (1.-smoothstep(.65,1.03,edge+.09*broken))*(.94-.49*split);
  if (mark.w < 0.) {
    // Narrow strands hold their course while smaller flecks accelerate
    // through them. Leave glimpses of rock between the falling streams.
    float fall = smoothstep(.07,.53,steep);
    float strand = dab(vec2(12.*tile+.28*bend,1.5*mark.y));
    float gaps = smoothstep(.51,.81,strand + .19*twist);
    float streak = smoothstep(.31,.77,dab(vec2(31.*q,11.*flow)));
    float bubbles = dab(vec2(55.*tile,32.*flow));
    float aeration = smoothstep(.32,.68,.44*streak+.36*bubbles+.20*body);
    // A clear tongue of deeper water rolls over the lip before it
    // aerates. Keep the notch fixed while the highlights travel through it.
    float throat = u + .16*sin(4.3*mark.y+.42);
    float center = 1.-smoothstep(.15,.66,abs(throat));
    float crest = 1.-smoothstep(.15,.78,mark.y+.29*fall);
    float outlet = mark.y-.055*u*u+.035*(seams-.5);
    float start = smoothstep(-.02,.08,outlet);
    float ripple = smoothstep(.50,.82,.62*stroke+.38*fold+.21*broken);
    vec3 clear = mix(vec3(.12,.37,.36),vec3(.27,.65,.59),.31+.51*body+.18*stroke);
    clear += vec3(.08,.15,.13)*ripple;
    float rim = smoothstep(.41,.89,abs(throat)+.28*twist);
    clear = mix(clear,pale,.61*rim*ripple+.22*glint);
    // A short band of shadow under the overhang anchors the current.
    clear *= mix(vec3(.43,.58,.64),vec3(1.),smoothstep(.03,.31,outlet));
    alpha *= (1.-fall*.86*gaps)*start;
    c = mix(c,white,fall*(.14+.79*aeration));
    c = mix(c,clear,crest*(.71+.28*center));
    fleck *= start*(1.-crest*(.56+.39*center));
    float brook = smoothstep(-1.,-.88,mark.w);
    float ledge = smoothstep(-.87,-.66,mark.w);
    vec3 pool = mix(clear,vec3(.11,.33,.32),.34+.23*rim);
    float riffle = smoothstep(.31,.72,.40*body+.31*stroke+.29*bubbles+.19*broken);
    float churn = smoothstep(.34,.66,.49*streak+.28*bubbles+.23*lace+.13*broken);
    pool = mix(pool,pale,min(1.,.22*ripple+ledge*(.36+.56*riffle)));
    pool = mix(pool,white,ledge*churn*.89);
    c = mix(c,pool,brook);
    fleck *= mix(1.,.16+.84*ledge,brook);
  }
  c = mix(c,vec3(.17,.30,.32),split*.85);
  // Local whitewater follows the receiving shelf. Keep the lateral
  // breakup in the same units as the moving current on either side.
  float foamBreak = dab(vec2(19.*tile+twist,18.*flow));
  float impact = smoothstep(.0,.13,paint.y) * smoothstep(.08,.81,paint.y + .46*(foamBreak-.5) + .26*(stroke-.5));
  impact *= 1.-smoothstep(.55,1.,abs(u));
  c = mix(c,mix(pale,white,.43+.57*grain),impact);
  alpha = max(alpha,impact);
  float dust = fleck*(1.-smoothstep(.98,1.11,abs(u)));
  return vec4(mix(c,white,min(1.,dust)),max(alpha,min(1.,dust)));
}`;

export function lakes(ctx) {
const VS = /* glsl */ `
#include <frame>
layout(location = 0) in vec3 aPos;
out vec3 vPos;
void main() {
  vPos = aPos;
  gl_Position = uViewProj * vec4(aPos,1.);
}`;

const FS = /* glsl */ `
#include <world>
#include <noise>
in vec3 vPos;
out vec4 o;
void main() {
  vec2 p = vPos.xz;
  float d = vPos.y-heightAt(p);
  if (d <= 0. || vPos.y <= uWave.x) discard;
  vec2 wind = uWind.xy;
  float lee = smoothstep(.1,3.,heightAt(p-wind*6.)-vPos.y);
  float t = uTime * uWind.z;
  vec2 across = vec2(-wind.y,wind.x);
  float gust = textureLod(uNoiseTex, (p-wind*t)/22., 0.).r;
  float eddy = textureLod(uNoiseTex, p/6. + t*.03, 0.).g;
  float ripple = sin(dot(p,wind)*4.-t*2.6+gust*8.+eddy*5.) + sin(dot(p,across)*1.6+t*1.8+gust*9.);
  float light = (1.-lee)*min(1.,uWind.z);
  vec3 water = mix(vec3(.47,.84,.73),vec3(.09,.43,.54),smoothstep(0.,4.,d+.68*(gust-.5)));
  water += .05*(eddy-.5) + .09*(gust-.5);
  water += light*(.021*ripple+.44*smoothstep(1.6,1.95,ripple)*smoothstep(.3,.66,gust));
  water = mix(vec3(.88,.96,.85),water,smoothstep(.02,.24,d+.035*ripple*light));
  o = vec4(water,1.);
}`;


  const gl = ctx.gl;
  const program = ctx.program('lakes', VS, FS);
  const attrs = [3].map((size,loc) => ({loc, size, data:new Float32Array(size)}));
  const mesh = new Mesh(gl, {attrs, count:1, mode:gl.TRIANGLES});
  setState(gl);
  program.use();
  mesh.draw();
}
export function waterfalls(ctx) {
const VS = /* glsl */ `
#include <swash>
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aMark;
layout(location = 2) in vec4 aFlow;
out vec2 vPaint;
out vec4 vMark;
out float vCover;
out vec2 vGroundXZ;
${spray}
void main() {
  vec3 p = aPos;
  vec2 aUpstream = aFlow.xy;
  vPaint = aFlow.zw;
  bool seaFoam = false;
  if (aMark.w < -50.) {
    // Free-falling beads separate from the lip with slightly different
    // horizontal velocities. Fall time comes from the actual drop height.
    float id = -aMark.w;
    float seed = fract(id*.75487);
    float duration = sqrt(aMark.z/4.905);
    float age = fract(uTime/duration+fract(id*.5261));
    vec2 delta = aUpstream;
    vec2 lateral = vec2(-delta.y,delta.x)/max(.01,length(delta));
    p.xz += age*(delta*(1.025+.21*seed)+lateral*.43*sin(id*2.7));
    p.y -= aMark.z*age*age;
    vec3 right = transpose(uView)[0].xyz, up = transpose(uView)[1].xyz;
    vec3 velocity = vec3(delta.x,-2.*age*aMark.z,delta.y);
    vec2 screen = vec2(dot(velocity,right),dot(velocity,up));
    vec2 q = aMark.xy + screen*dot(aMark.xy,screen)*(.048/max(1.,length(screen)*.25));
    float size = (.013+.033*fract(id*.377))*smoothstep(.05,.4,age);
    p += size*(right*q.x+up*q.y);
    vGroundXZ = p.xz;
    gl_Position = uViewProj*vec4(p,1.);
    vMark = aMark;
    vCover = 1.-smoothstep(.88,1.,age);
    return;
  }
  if (aMark.w < 0.) {
    // Let separated ropes clear the lip by slightly different distances.
    float fall = smoothstep(.10,.68,aMark.z);
    float channel = aMark.w < -1.5 ? aMark.w : aFlow.z/1.9;
    float fold = sin(11.*channel+.75*sin(8.*(aMark.y-uTime)))+.42*sin(23.*channel);
    p.xz -= aUpstream * fall * (.12+.085*fold);
  }
  // The generated stone buttresses stand proud of the height field.
  // Negative marks already have downhill strip heights. Raising an isolated
  // vertex to the top of a stone would make the flow climb the bank.
  if (aMark.w >= 0. && aMark.w < .5) {
    for (int i = 0; i <= 14; ++i) {
      float d = float(i) * .25;
      float rock = objectTop(p.xz + aUpstream * d);
      p.y = max(p.y, rock + .28 - .8 * d * d);
    }
  } else if (aMark.w >= .5) {
    if (p.y < uWave.x + .5) {
      float bed = heightAt(p.xz);
      if (bed < uWave.x + .35) {
        Swash s = swashAt(p.xz, bed);
        seaFoam = aMark.w < 1.5 && bed < uWave.x + .14;
        float crest = crestLift(s, s.shore.b) * smoothstep(0., .25, s.depth);
        p.y = max(p.y, s.level + crest + .045);
      }
    }
    if (aMark.w > 1.5) {
      if (aMark.z > 0.) p.y = max(p.y, objectTop(p.xz) + .12);
      p += toss(vec4(aMark.xy,abs(aMark.z),aMark.w), uTime, -aUpstream, transpose(uView)[0].xyz, transpose(uView)[1].xyz);
    }
  }
  // As with the sea spray, allow a little depth for the rock details
  // missing from the coarse top map. Never pull through the near plane.
  float bias = aMark.w < .5 ? .23 + .82 * aMark.z : .055;
  if (aMark.w < 0.) bias = .08;
  bias = min(bias, .055 * distance(p, uCamPos.xyz));
  vec4 clip = uViewProj * vec4(p, 1.);
  if (seaFoam && clip.w > uLens.x * 2.) {
    // Match the water grid's distance-dependent depth offset. Otherwise
    // the sea hides even foam that is physically above its surface.
    float away = distance(p, uCamPos.xyz);
    vec4 nearer = uViewProj * vec4(mix(p, uCamPos.xyz, min(.4, .16 / away + .01)), 1.);
    clip.z = nearer.z * clip.w / nearer.w;
  } else if (clip.w > uLens.x + bias) {
    vec4 nearer = uViewProj * vec4(p - uCamFwd.xyz * bias, 1.);
    clip.z = nearer.z * clip.w / nearer.w;
  }
  vGroundXZ = p.xz;
  gl_Position = clip;
  // Let the sea paint take over from the current in the shallows.
  float shore = smoothstep(.08, .52, (aMark.w < .5 ? p.y : aPos.y) - uWave.x);
  vCover = aMark.w > 1.5 ? 1. : mix(aMark.w > .5 ? .87 : .06, 1., shore);
  vMark = aMark;
  // A rock can lift just one side of the sheet several metres. Carry the
  // paint up with it, rather than stretching one highlight over a whole face.
  if (aMark.w < .5) vMark.y -= (p.y - aPos.y) * .105;
}`;

const FS = /* glsl */ `
#include <world>
uniform sampler2D uPaintTex;
in vec2 vGroundXZ;
in vec4 vMark;
in vec2 vPaint;
in float vCover;
out vec4 o;
${wash}
void main() {
  vec4 c = cascadePaint(vMark, vPaint, uTime);
  // The centerline avoids beaches, but the wider sheet and its animated
  // fringes can still overlap a sandy bank. Use the live ground maps here.
  vec2 uv = worldUV(vGroundXZ);
  float up = textureLod(uHeightTex, uv, 0.).r - uWave.x;
  vec4 surface = surfAt(vGroundXZ);
  float bare = 1. - smoothstep(.36, .55, max(surface.b, surface.a));
  float beach = bare * (1. - smoothstep(.43, .56, length(surface.xy))) * (1. - smoothstep(1.8, 1.95, up));
  float sand = smoothstep(.30, .45, textureLod(uPaintTex, uv, 0.).r);
  c.a *= vCover * (1. - max(beach, sand) * smoothstep(-.06, 0., up));
  o = vec4(c.rgb * c.a, c.a);
}`;


  const gl = ctx.gl;
  const program = ctx.program('waterfalls', VS, FS);
  const attrs = [3, 4, 4].map((size,loc) => ({loc, size, data:new Float32Array(size)}));
  const mesh = new Mesh(gl, {attrs, count:1, mode:gl.TRIANGLE_STRIP});
  setState(gl, {write:false, blend:'premul'});
  program.use().set({uPaintTex:ctx.terrain.paintTex});
  mesh.draw();
}
