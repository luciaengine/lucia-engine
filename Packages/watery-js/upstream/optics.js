import {columnGLSL} from './column.js';
import {reflectedRayGLSL} from './reflected-ray.js';

// Linear colour and conventional perspective depth at matching resolution.
// All positions, surface normals and unit directions are in view space.
export const waterOpticsGLSL=columnGLSL+/*glsl*/`
uniform sampler2D waterBedColor,waterBedDepth;
uniform vec2 waterPixel,waterProjectionOffset;
uniform vec4 waterClip;
uniform float waterCapture;

float waterMetres(vec2 uv){
  float depth=textureLod(waterBedDepth,uv,0.).x;
  return waterClip.x/((1.-depth)+depth*(waterClip.x/waterClip.y));
}
vec2 waterScreen(vec3 p){
  return .5+waterProjectionOffset+p.xy*waterClip.zw/max(.001,-p.z);
}
float waterAspect(vec2 uv){
  vec2 edge=min(uv,1.-uv);
  return smoothstep(.002,.064,min(edge.x,edge.y));
}

${reflectedRayGLSL}
vec4 reflectedBank(vec3 start,vec3 ray,vec3 plane,float footprint){
  if(dot(ray,plane)<.01||ray.z>.32)return vec4(0.);
  vec4 hit=reflectedRay(waterBedDepth,waterClip,start,ray,vec2(.14,63.),waterProjectionOffset);
  if(hit.w<=0.)return vec4(0.);
  vec2 uv=hit.xy*waterPixel;
  float confidence=hit.w*waterAspect(uv)*smoothstep(.04,.31,hit.z*dot(ray,plane));
  confidence*=1.-smoothstep(24.,63.,hit.z);
  if(confidence<=0.)return vec4(0.);
  // Keep the soft highlight on broad surfaces without pulling the sky
  // or a foreground boot into a one-pixel reed.
  float softness=clamp(.65+footprint*4.,.65,2.4);
  float depth=-start.z-ray.z*hit.z;
  vec3 centre=textureLod(waterBedColor,uv,0.).rgb,pigment=centre;
  for(int i=-1;i<=1;i+=2){
    vec2 tap=uv+waterPixel*(float(i)*floor(softness+.5));
    float delta=abs(waterMetres(tap)-depth);
    float weight=(1.-smoothstep(.028+.002*depth,.095+.014*depth,delta))*min(.25,.25*softness);
    pigment+=(textureLod(waterBedColor,tap,0.).rgb-centre)*weight;
  }
  return vec4(min(vec3(2.),pigment),confidence);
}

// Snell refraction through the water column. Keep the unperturbed hit at
// a foreground discontinuity so a boot or reed never smears over the bank.
vec3 waterBelow(vec3 p,vec3 incidence,vec3 n,vec3 up,inout float depth,out float path,out float contact,
    out vec4 receiver){
  vec2 uv=gl_FragCoord.xy*waterPixel;
  float bedZ=waterMetres(uv);
  float distanceToBed=max(.0,bedZ+p.z);
  float line=distanceToBed/max(.05,-incidence.z);
  float down=max(.0,-dot(incidence,up));
  // The actual opaque bank, a root or a stone can emerge well inside
  // the survey strip. Reuse its resolved depth, also at grazing angles.
  contact=line*max(.22,down);
  float apparent=line*max(.035,down);
  // A multisample depth resolve may pick a subpixel rather than the
  // centre. Stay with the known depth inside that projected uncertainty.
  float error=clamp(.5*bedZ*dot(abs(up.xy),waterPixel/waterClip.zw),.0001,.07);
  depth=mix(depth,min(depth+.36,apparent),.76*smoothstep(error,2.*error,abs(depth-apparent)));
  vec3 ray=refract(incidence,n,1./1.333);
  path=depth/max(.3,-dot(ray,up));
  vec2 bend=waterScreen(p+ray*path);
  // A single visible layer cannot reveal the bed behind a sharp edge.
  // Limit the shift near that edge and retain contact under the actor.
  vec2 delta=bend-uv;
  float extent=length(delta);
  bend=uv+delta*min(1.,.092/max(.0001,extent));
  vec2 texel=(floor(bend/waterPixel)+.5)*waterPixel;
  float sampleZ=waterMetres(texel);
  // Compare signed distances below the same local water plane. At a
  // grazing angle, even a perfectly level bed has very different camera
  // depths at the two UVs. Above-water foreground is never a bed sample.
  vec3 sight=vec3((texel-.5-waterProjectionOffset)/waterClip.zw,-1.);
  float drop=dot(p-sampleZ*sight,up);
  float positive=smoothstep(.0,.06,drop)*smoothstep(.0,.073,distanceToBed);
  float edge=1.-smoothstep(.31+path*.64,1.03+path*1.75,abs(drop-line*down));
  float amount=positive*edge*waterAspect(bend);
  vec3 bottom=mix(textureLod(waterBedColor,uv,0.).rgb,textureLod(waterBedColor,bend,0.).rgb,amount);
  // Recover the very point whose colour was read. The depth texel is a
  // nearest sample, the colour is bilinear. Reproject the plane through
  // that depth to the actual colour UV to avoid stepping between texels.
  // Keep the nominal plane through subpixel MSAA uncertainty.
  vec3 bentSight=vec3((bend-.5-waterProjectionOffset)/waterClip.zw,-1.);
  float realDrop=mix(depth,drop,smoothstep(error,2.*error,abs(drop-depth)));
  float fall=-dot(bentSight,up);
  float planeZ=(realDrop-dot(p,up))/max(.018,fall);
  vec3 hit=bentSight*mix(sampleZ,planeZ,smoothstep(.018,.056,fall))-p;
  // Rejected foreground and the last pixels of a limited screen trace
  // fade the light instead of sliding its coordinates towards the eye.
  float available=1.-smoothstep(.078,.112,extent);
  receiver=vec4(hit,available*amount);
  path*=mix(.67,1.,smoothstep(.0,.24,distanceToBed));
  return bottom;
}
// Original entry point for callers that only need the bed colour.
vec3 waterBelow(vec3 p,vec3 incidence,vec3 n,vec3 up,inout float depth,out float path,out float contact){
  vec4 receiver;
  return waterBelow(p,incidence,n,up,depth,path,contact,receiver);
}

// Trace backwards from the receiver to the sun's entry on the mean
// surface. The two wave fields already contain the ripple deflections.
// Input and output are vectors in the same frame, relative to the viewer's
// surface hit. An offset is stable even in worlds far from the origin.
vec3 waterSunEntry(vec3 bedOffset,vec3 up,vec3 toSun,out float sunPath){
  vec3 down=refract(-toSun,up,1./1.333);
  sunPath=max(0.,-dot(bedOffset,up))/max(.4,-dot(down,up));
  return bedOffset-down*sunPath;
}

// Both irradiance layers have unit mean. Multiply their deviations around
// that mean so narrow bright folds also have dimmer interstices. The two
// depths of focus differ. Return a signed irradiance adjustment, not glow.
float waterBedFocus(vec2 irradiance,float column,float energy){
  float nearWeight=smoothstep(.012,.19,column);
  float swell=smoothstep(.13,1.67,column);
  float blur=max(.0,column-.61);
  vec2 response=vec2(.26+.82*swell,1.83/(1.+1.78*blur*blur));
  vec2 flux=1.+(irradiance-1.)*response*nearWeight;
  return clamp(flux.x*flux.y-1.,-.86,2.4)*clamp(energy,.0,1.);
}
`;
