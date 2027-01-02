// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { hashWord } from '../hash.js'

/** Shared shader vocabulary. A surface fills one Surface; blending, wetness and contact shade are applied afterwards. */
export const BASE_GLSL = /* glsl */`
struct Surface { vec3 colour; vec2 slope; float rough, metal, ao, lit, depth, pores, wets; };
vec2 gDx, gDy; float gFp = 0., gDist = 0., gWear = 0.; vec3 gV = vec3(0., 1., 0.), gSunL = vec3(0., 1., 0.), gI = vec3(0.);
#if NUM_DIR_LIGHTS == 1 && NUM_POINT_LIGHTS == 0 && NUM_SPOT_LIGHTS == 0 && NUM_RECT_AREA_LIGHTS == 0
#ifdef LIVING_CAVITIES
#define SUN_JOINTS
#endif
#if defined(SNOW_BED) && LEVEL > 0
#define SUN_SNOW
#endif
#endif
#if defined(SUN_JOINTS) || defined(SUN_SNOW)
float gSunHeight=0., gSunMatch=0.;
#endif
// The open fraction describes the missing face, never generic AO or atlas
// alpha. Estimate a circular aperture with a soft rim above the local bed.
float jointLight(float aperture,float fallback){
#ifdef SUN_JOINTS
  float hole=clamp(aperture,0.,1.);
  float visible=smoothstep(.05+.09*hole,.47+.36*hole,gSunHeight);
  return mix(fallback,1.-.56*hole*(1.-visible),gSunMatch);
#else
  return fallback;
#endif
}
#ifdef IMPRINTS
// Barycentric blend of independent texture origins. Explicit derivatives
// keep mip choice independent of hash discontinuities at triangle edges.
vec4 soilSample(sampler2D tex,vec2 q,vec2 dx,vec2 dy){
#ifdef CAMP_SOIL
  // Incommensurate rotations keep blend contrast constant on wet floors.
  const mat2 turn=mat2(.613,.79,-.79,.613);
  return .5+.7071*(textureGrad(tex,q,dx,dy)+textureGrad(tex,turn*q*1.173+.31,
    turn*dx*1.173,turn*dy*1.173)-1.);
#else
  vec2 skew=mat2(1.,0.,-.57735,1.1547)*q*1.56;
  ivec2 id=ivec2(floor(skew));
  vec2 f=fract(skew);
  int dir=1;
  if(f.x+f.y>1.){f=1.-f;id+=ivec2(1);dir=-1;}
  vec3 w=vec3(1.-f.x-f.y,f);
  w=w*w*(3.-2.*w);
  vec4 a=textureGrad(tex,q+hash4(id,523u).rg,dx,dy);
  vec4 b=textureGrad(tex,q+hash4(id+ivec2(dir,0),523u).rg,dx,dy);
  vec4 c=textureGrad(tex,q+hash4(id+ivec2(0,dir),523u).rg,dx,dy);
  return (a*w.x+b*w.y+c*w.z)/dot(w,vec3(1.));
#endif
}
vec3 gTex(vec2 q,float s){
  const mat2 r=mat2(.846,.533,-.533,.846);
  return soilSample(gNoise,r*q,r*gDx*s,r*gDy*s).rgb;
}
#else
vec3 gTex(vec2 q, float s){ return textureGrad(gNoise, q, gDx*s, gDy*s).rgb; }
#endif
// Seam at distance d with half width b. Below one pixel it fades instead of narrowing.
// Keep the normal defined if adjacent pixels round to the same point.
vec3 gFace(vec3 dx, vec3 dy){
  vec3 n=abs(cross(dx,dy));
  n.y=max(n.y,1e-15);
  return normalize(n);
}
float gSeam(float d, float b){ return (1. - smoothstep(b, b + gFp*1.1, d))*b/(b + gFp*.55); }
float gBox2(vec2 l, vec2 hs, float r){ vec2 q = abs(l) - hs + r; return r - length(max(q, 0.)) - min(max(q.x, q.y), 0.); }

#ifdef COVER
uniform sampler2D gCover; uniform vec2 gCoverRange;
// Planting seen from afar: the ground takes over its colour at the rate at which the plants thin out
void plantCover(vec2 p, float dist, inout vec3 colour, inout vec2 slope){ vec4 c = texture2D(gCover, (p - gBox.xy)/gBox.zw); float on = c.a*smoothstep(gCoverRange.x, gCoverRange.y, dist); if (on < .004) return; vec3 g = gTex(p*1.9, 1.9), h = gTex(p*7.3 + .3, 7.3), k = gTex(mat2(.8,.6,-.6,.8)*p*.47, .47); float gap = smoothstep(.0, .6, on*1.35 - .5*g.r*h.g); on = max(on*on, gap*on); colour = mix(colour, c.rgb*(.30 + .5*g.g + .26*h.r + .62*k.r), on); slope = mix(slope, (g.rb - .5)*.8, on); }
#endif
`

/** Relief from a depth function: parallax and shadow on the high level, slopes on medium, plain tone on low. */
export const reliefGLSL = (name, { relief, feature, mean }) => /* glsl */`
void ${name}Relief(inout vec2 p, inout Surface s){ float fade = 1. - smoothstep(${(feature * 0.12).toFixed(5)}, ${(feature * 0.5).toFixed(5)}, gFp); s.depth = ${(-mean).toFixed(5)}; s.ao = ${(1 - mean / relief / 1.5).toFixed(3)};
#if LEVEL > 1 && NUM_DIR_LIGHTS > 0
  s.lit = .88;
#endif
  if (fade <= 0.) return;
#if LEVEL > 1
  float near = 1. - smoothstep(3., 6., gDist); if (near > 0.) { vec2 st = -gV.xz/max(gV.y, .25)*${relief.toFixed(5)}*near, o = p; float tv = 1.;
    for (int j = 1; j <= 7; j++) { float h = 1. - float(j)/7., t = 1. + ${name}Depth(o + st*(1. - h))/${relief.toFixed(5)}; if (t >= h) { float a = t - h, b = h + 1./7. - tv; h += a/max(a + b, 1e-4)/7.; p = o + st*(1. - h); break; } tv = t; p = o + st*(1. - h); } }
#endif
#if LEVEL > 0
  float e = max(.0009, gFp*.6), h = ${name}Depth(p); vec2 g = vec2(h - ${name}Depth(p + vec2(e, 0.)), h - ${name}Depth(p + vec2(0., e)))/e; s.slope = g*min(1., 1.4/max(length(g), 1e-4))*fade; s.depth = mix(s.depth, h, fade);
#else
  s.depth = mix(s.depth, ${name}Depth(p), fade);
#endif
#if LEVEL > 1 && NUM_DIR_LIGHTS > 0
  float shade = 1. - smoothstep(5., 12., gDist); if (shade > 0.) { vec2 sl = gSunL.xz/max(gSunL.y, .2); float oc = 0.; for (int j = 1; j <= 3; j++) { float u = float(j)*${(relief / 3).toFixed(5)}; oc = max(oc, ${name}Depth(p + sl*u) - h - u); } s.lit = mix(.88, 1. - .85*smoothstep(0., ${(relief * 0.22).toFixed(5)}, oc), shade*fade); }
#endif
  s.ao = mix(s.ao, clamp(1. + s.depth/${(relief * 1.5).toFixed(5)}, 0., 1.), fade); }
`

/** Sawn timber. The transverse footprint turns with the board. */
export const WOOD_GLSL = /* glsl */`
// Saw a plane through nested growth rings. Change the cut per board.
// The same diverted fibre steers latewood, vessels, splits and the normal.
vec3 gWood(float u,float v,float seed,float width,bool along,vec3 light,vec3 dark,out float f){
  vec2 dx=along?gDx:gDx.yx, dy=along?gDy:gDy.yx;
  vec4 cut=hash4(ivec2(int(seed*4149.),61),61u);
  float bay=u*.94+cut.z*3.2;
  vec4 id=hash4(ivec2(int(floor(bay)),int(seed*1949.)),62u);
  vec2 d=vec2((fract(bay)-.21-.58*id.x)/.94,v-width*.81*(id.y-.5));
  float radius=(.003+.009*id.w)*(width>.12?1.36:.94);
  vec2 spindle=d*vec2(.31+.21*id.w,1.);
  float r=length(spindle)/radius;
  float branch=step(width>.12?.47:(width<.095?.82:.69),id.z)*(1.-smoothstep(1.,5.3,r));
  float flow=v-.71*d.y*branch+.0018*sin(9.*u+7.*v+cut.w*21.)+.00064*sin(29.*u-23.*v+cut.z*9.);
  float bend=1.71*u+cut.y*15.;
  float heart=flow+width*(cut.x-.5)*1.8+.006*sin(bend)+.0023*sin(7.*u+seed*21.);
  float slice=.016+.083*cut.y+.0075*sin(bend*1.41);
  float radial=length(vec2(heart,slice));
  float rate=154.+135.*cut.z;
  float widthPx=max(.00001,abs(dx.y)+abs(dy.y)+.034*(abs(dx.x)+abs(dy.x)));
  float band=widthPx*rate*(.16+abs(heart)/radial+.42*branch);
  // Fine fibres and long fibres have different transverse bandwidth.
  vec2 longScale=vec2(.59,11.3), fineScale=vec2(8.73,92.);
  vec3 ray=textureGrad(gNoise,vec2(u,flow)*longScale+cut.zw,dx*longScale,dy*longScale).rgb;
  vec3 fibre=textureGrad(gNoise,vec2(u,flow)*fineScale+cut.wy,dx*fineScale,dy*fineScale).rgb;
  float phase=radial*rate+.29*sin(radial*278.+cut.x*9.)+.094*sin(radial*946.+cut.w*7.)+1.1*(ray.g-.5)+.11*(fibre.r-.5);
  float late=abs(fract(phase)-.5);
  float ring=1.-smoothstep(.019,.12+.31*band,late);
  ring=mix(ring,.14,smoothstep(.15,.83,band));
  float pore=smoothstep(.57,.77,fibre.g+.31*(ray.r-.5))*(1.-smoothstep(.0008,.0038,widthPx));
  float tone=.53+.74*(ray.b-.5)+.82*(fibre.r-.5)-.23*ring;
  vec3 c=mix(dark,light,clamp(tone,0.,1.))*(.96+.16*cut.y);
  c*=1.04-.224*ring-.39*pore+.34*(fibre.b-.5)+.082*sin(phase*6.283)*(1.-smoothstep(.17,.79,band));
  // Cut vessels are short, with open ends concentrated in the earlywood.
  vec2 stretch=vec2(1.14,6.37);
  vec2 vessels=vec2(u,flow+.0011*ray.g)*stretch+cut.yz;
  vec4 holes=textureGrad(gMineral,vessels,dx*stretch,dy*stretch);
  float exposed=(1.-ring)*(1.-smoothstep(.00076,.004,widthPx));
  float pit=exposed*(1.-smoothstep(.14,.43,holes.r+.12*(ray.r-.5)));
  float rayFleck=exposed*smoothstep(.62,.85,holes.r+.58*(ray.r-.5));
  c*=1.-.32*pit+.17*rayFleck;
  c+=vec3(.105,.092,.081)*smoothstep(.67,.81,ray.r+.31*(fibre.r-.5))*exposed;
  float visible=branch*(1.-smoothstep(radius*.51,radius*2.7,gFp));
  float core=(1.-smoothstep(.53,1.04,r+.36*(ray.b-.5)))*visible;
  float whorl=(1.-smoothstep(.05,.17+widthPx/radius,abs(r-1.08)))*visible;
  c=mix(c,dark*(.24+.54*fibre.b),.93*core+.38*whorl);
  f=clamp(.5+.97*(fibre.r-.5)+.24*(ray.g-.5)-.32*ring-.25*pore-.38*pit+.21*rayFleck,0.,1.);
  return c;
}
`

export const { floor, min, max, abs, hypot, sqrt } = Math
export const clamp = (v, a = 0, b = 1) => min(b, max(a, v))
export const smooth = (a, b, v) => { const t = clamp((v - a) / (b - a)); return t * t * (3 - 2 * t) }
export const mix = (a, b, t) => a + (b - a) * t
/** Distance to the edge of a rounded box, positive inside. The same as gBox2. */
export const box = (x, z, hx, hz, r) => { const u = abs(x) - hx + r, v = abs(z) - hz + r; return r - hypot(max(u, 0), max(v, 0)) - min(max(u, v), 0) }
/** Smooth value noise from 0 to 1. */
export function swellNoise(x, z, salt) {
  const i = floor(x), j = floor(z), u = smooth(0, 1, x - i), v = smooth(0, 1, z - j)
  const a = mix(hashWord(i, j, salt) & 65535, hashWord(i + 1, j, salt) & 65535, u)
  const b = mix(hashWord(i, j + 1, salt) & 65535, hashWord(i + 1, j + 1, salt) & 65535, u)
  return mix(a, b, v) / 65536
}
