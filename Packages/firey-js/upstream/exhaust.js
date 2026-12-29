// The nozzle's local frame keeps the standing waves fixed to the engine.
// Traverse only the chord that hits the jet. In particular, do not quantize
// the edge at the nozzle exit to a stack of planes seen at a grazing angle.
export const exhaustVertex = `
  attribute vec4 fyPort, fyExtent, fyLean;
  void main() {
    vec3 p = position + vec3(0.,0.5,0.);
    vec3 shift = vec3(fyLean.x,0.,fyLean.y);
    vec3 world = fyPort.xyz + p * fyExtent.xyz + shift * (p.y*fyExtent.y);
    vec3 ray = world * (1.-fyX.w) - fyX.xyz;
    vDetail = vec4((ray - shift * ray.y) / fyExtent.xyz,fyExtent.w);
    vLocal = vec4(p,fyPort.w);
    // When the eye is inside, the only proxy fragments lie at the
    // far exit. Move the proxy forward on the very same rays so the
    // opaque faceplate cannot erase all the plasma in front of it.
    vec3 boxEye=abs(p-vDetail.xyz-vec3(0.,.5,0.));
    if(fyX.w<.5 && max(max(boxEye.x,boxEye.z),boxEye.y)<.5)world=mix(fyX.xyz,world,.19);
    gl_Position = projectionMatrix*modelViewMatrix*vec4(world,1.);
  }`

export function exhaustNodes({attribute,vec3,vec4,select,positionGeometry:v},u) {
  const port=attribute('fyPort','vec4'), scale=attribute('fyExtent','vec4'), lean=attribute('fyLean','vec4')
  const p=v.add(vec3(0,.5,0))
  const shift=vec3(lean.x,0,lean.y)
  const position=port.xyz.add(p.mul(scale.xyz)).add(shift.mul(p.y.mul(scale.y)))
  const ray=position.mul(u.fyX.w.oneMinus()).sub(u.fyX.xyz)
  const localRay=ray.sub(shift.mul(ray.y)).div(scale.xyz)
  const eye=v.sub(localRay).abs()
  const inside=eye.x.max(eye.y).max(eye.z).lessThan(.5).and(u.fyX.w.lessThan(.5))
  return {
    point:vec4(p,port.w), detail:vec4(localRay,scale.w),
    position:select(inside,position.mul(.19).add(u.fyX.xyz.mul(.81)),position)
  }
}

const start = `
  vec3 ray=normalize(detail.xyz);
  vec3 origin=localPos.xyz;
  vec3 eye=origin-detail.xyz;
  if(fyX.w<.5 && max(max(abs(eye.x),abs(eye.z)),abs(eye.y-.5))<.5) { origin=eye; }
  vec3 b=vec3(.5,1.0,.5)-origin;
  vec3 d=step(vec3(0.0),ray);
  vec3 hit=(d*b+(vec3(1.0)-d)*(vec3(1.0)-b))/max(abs(ray),vec3(.0000001));
  float span=min(hit.x,min(hit.y,hit.z));
  // Integrate only the visible side of the receiving plane. With no
  // floor, the uniform (0,0,0,1) leaves the optical interval untouched.
  float entry=dot(fyY.xyz,origin)+fyY.w;
  float slope=dot(fyY.xyz,ray);
  if(entry<0.0){
    if(slope<.000001){return vec4(0.0);}
    float skip=-entry/slope;
    origin=origin+ray*skip;
    span=span-skip;
  }else if(slope<-.000001){
    span=min(span,-entry/slope);
  }
  if(span<.00003){return vec4(0.0);}
  float t=fyTime.x;
  float throttle=clamp(fyTime.y*detail.w,0.0,1.35);
  float pressure=fyWind.z;
  float phase=localPos.w*.034;
  float stretch=.135+.865*sqrt(throttle);
  float alive=smoothstep(.0,.11,throttle);
  float flicker=.964+.056*fyZ.x+.172*fyZ.y;
  // Clip the march to a conservative cylinder. In the first cells
  // a box can be three times the width of the luminous jet.
  float a=dot(ray.xz,ray.xz);
  if(a>.000001 && fyTime.w!=5.0){
    float farY=max(origin.y,origin.y+span*ray.y)/stretch;
    float cutoff=min(.5,.217+farY*(.362+.411*(1.0-pressure)));
    float projection=dot(origin.xz,ray.xz);
    float discriminant=projection*projection-a*(dot(origin.xz,origin.xz)-cutoff*cutoff);
    if(discriminant<=0.0){return vec4(0.0);}
    float reach=sqrt(discriminant);
    float first=max(0.0,(-projection-reach)/a);
    span=min(span,(-projection+reach)/a)-first;
    if(span<.00003){return vec4(0.0);}
    origin=origin+first*ray;
  }
  // Move samples towards the hot exit where the mean free path is
  // shortest. The Jacobian below keeps the total optical path intact,
  // whichever way the camera faces.
  float nearExit=min(origin.y,origin.y+span*ray.y);
  float skew=clamp(1.34*ray.y*span/stretch,-.78,.78)*(1.0-smoothstep(.0,.32,nearExit/stretch));
  float absorption=5.6*alive*(.31+.8*throttle);
  vec3 integral=vec3(0.0);
  float transmit=1.0;
  for(int i=0;i<COUNT;i++){
    float node=(float(i)+.5)/STEPS;
    float segment=(span/STEPS)*(1.0+skew*(2.0*node-1.0));
    float optical=absorption*segment;
    vec3 sampleAt=origin+ray*(node*(1.0-skew*(1.0-node))*span);
    float y=sampleAt.y/stretch;
    vec2 p=sampleAt.xz*2.0;
    float radius=length(p);
    if(y>=1.0 || radius>=1.0){continue;}
    float gate=(1.0-smoothstep(.61,1.0,y))*(1.0-smoothstep(.78,.999,radius));
    gate=gate*smoothstep(.0,.164,dot(fyY.xyz,sampleAt)+fyY.w);
    vec3 coord=vec3(p.x*.62+phase,y*1.24-t*.814,p.y*.62);
    vec4 shear=fieldAt(coord*.71,0.0)-vec4(.5);
    vec4 vortices=fieldAt(coord*1.94+shear.zxy*.26,0.0)-vec4(.5);
    vec4 detailEddy=fieldAt(coord*4.43+vortices.xyz*.128,0.0)-vec4(.5);
    float noise=shear.g*.62+vortices.z*.32+detailEddy.y*.19;
    float density=0.0;
    float energy=0.0;
    float shock=0.0;
    float skirt=0.0;
    float aperture=0.0;
    vec3 tint=vec3(0.0);
`

function supersonic(methane){
  return `
    float fuel=${methane?'1.0':'0.0'};
    // A pressure train fixed to the lip, inside a faster moving shear
    // layer. The two sides of a compression occupy different fractions
    // of the cell. Smearing each fold by its projected sample length
    // avoids a rippled moire at low angles and at reduced quality.
    float expansion=1.0-pressure;
    float unstable=y*(.27+.73*y);
    float cell=mix(.174,.216,fuel)*(.81+.24*throttle)+expansion*.108;
    // The leading compression stays attached. Weak pressure waves
    // are convected through the rest of the jet, pulling the outer
    // sheet with them. High-frequency fluctuations are exposure averaged.
    float convected=t-(.286+.217*radius)*y;
    float wavelet=sin(convected*13.41+1.18*sin(convected*4.77)+phase*31.37);
    float eddy=.62*wavelet+.38*sin(convected*21.37-phase*14.23);
    float shearPulse=.73*eddy+.27*fyZ.x;
    float station=y/cell;
    float travel=station*(1.0+.034*station-.036*shearPulse-.081*fyZ.y)+.03+.032*shear.y+unstable*noise*.352;
    float place=fract(travel);
    float wave=.5-.5*cos(6.28318*place);
    float decay=exp(-y*(2.29-.39*fuel));
    float bell=mix(.332,.282,fuel)*(1.0+(.34-wave)*.138*decay*pressure)+y*(mix(-.121,.031,fuel)+.442*expansion);
    bell=bell*(1.0+(.013+.092*unstable)*shearPulse+.049*fyZ.y);
    aperture=bell;
    vec2 u=p+(.012+.185*unstable)*(shear.xw+vortices.xy*.47);
    float normalized=length(u)/bell;
    float mantle=normalized+noise*(.043+1.41*unstable)+detailEddy.y*(.018+unstable*.39);
    float spine=exp(-normalized*normalized*4.67);
    float core=(1.0-smoothstep(.35,1.0,mantle))*exp(-y*2.39);
    float outer=1.0-smoothstep(.86,1.1+unstable*.52,mantle);
    float lean=place-.584;
    float axial=abs(lean)*mix(1.712,2.404,step(0.0,lean));
    float blur=segment*(length(ray.xz)/bell+abs(ray.y)/(cell*stretch));
    float spread=.049+.189*y+blur*.39;
    float foldAt=(normalized-axial+noise*.047)/spread;
    float fold=exp(-foldAt*foldAt)*(.089+.16*y)/spread;
    float falloff=abs(lean+.046)*mix(1.66,1.31,fuel)+normalized*mix(1.09,1.32,fuel);
    float throat=1.0-smoothstep(.054,.68+blur*.12,falloff+noise*.079);
    float disk=exp(-abs(lean-.046+normalized*.134)*12.0)*exp(-normalized*normalized*1.35);
    float lift=mix(.29,.262,fuel);
    shock=(fold*lift+throat*mix(.493,.926,fuel)+disk*mix(.337,.104,fuel))*decay*pressure*(1.0-smoothstep(.63,.98,normalized));
    float layer=(mantle-.909)/(.091+unstable*.214);
    float rim=exp(-layer*layer);
    // Filaments trace individual nozzle sectors and are carried away
    // as surrounding air mixes in. No 2-D noise is attached to camera.
    vec4 threads=fieldAt(vec3(u*3.31,phase*.83+y*1.04-t*.527)+vortices.wxy*.081,0.0)-vec4(.5);
    float grain=(threads.x+threads.y*.438)*.802;
    float fuelAir=clamp(.441+grain*.93+noise*.917+vortices.w*.56+detailEddy.w*.29,.04,1.0);
    skirt=rim*clamp(.669+grain*1.76+noise*.77+.188*shearPulse,.08,1.31);
    // The tight combustion wave packet is strongest in the first
    // few diameters. Afterburner light lives along the shear boundary,
    // a methalox jet has a long cyan core and shorter hot knots.
    float induction=1.0-smoothstep(.26,.86,y);
    float natural=fyWind.w;
    float burning=clamp(.37+vortices.x*.57+noise*1.52+detailEddy.y*.43,.02,1.0);
    float blend=smoothstep(.081,.57,y)*outer*burning;
    float stem=exp(-y*15.61)*(1.0-smoothstep(.73,.982,mantle));
    float lip=(1.0-smoothstep(.04,.143,y))*exp(-abs(normalized-.756)*6.26);
    float stream=.373+.574*fuelAir+.752*grain+(.103+.176*unstable)*shearPulse;
    float turbulent=mix(1.0,clamp(.827+1.663*noise+.86*detailEddy.y,.08,1.4),smoothstep(.211,.78,y));
    float contact=mix(.763,.389,fuel);
    float layerHeat=skirt*contact+core*mix(.221,.097,fuel)+outer*.046;
    density=(layerHeat+stem*.751+lip*(.271+grain*.59))*max(.23,stream)
      +shock*(.95+.118*eddy)+blend*mix(.184,.439,fuel)*(1.0+.327*shearPulse);
    density=density*gate*mix(.38,1.0,induction)*turbulent;
    energy=clamp(core*.12+shock*.852+spine*.05+stem*.148+fuelAir*.114+lip*.117,0.0,1.0);
    vec3 inside=mix(fyBody.rgb,fyCore.rgb,smoothstep(.17,.761,energy));
    vec3 film=mix(fyEdge.rgb,fyBody.rgb,.19+skirt*.65);
    tint=mix(film,inside,clamp(.18+core*.27+shock*1.78+spine*.28,0.0,1.0));
    vec3 hot=mix(vec3(6.7,2.12,.667),vec3(3.43,.57,.291),fuel);
    float chem=smoothstep(.04,.413,shock+core*.179)*(1.0-skirt*.61)*induction;
    float mixHeat=clamp((.59+fuelAir*.39)*chem*(1.0-fuel)+
      smoothstep(.12,.77,y+noise*.43)*(.19+.58*burning)*fuel*(1.0-skirt*.51),0.0,.73);
    tint=mix(tint,hot,natural*mixHeat);
    tint=tint*(.501+energy*.394+shock*.92+fuelAir*.47+grain*.32+stem*.31+.061*shearPulse);
  `
}
const vacuum=`
  // Geometry at the nozzle exit defines the fans. In vacuum they open
  // immediately. Weak inner and outer sheets spread apart, gas density
  // falls off and the only flicker is carried downstream from the bell.
  float fan=1.0-pressure;
  float release=fyZ.y*(1.0-smoothstep(.22,.96,y));
  float gradient=.29+.518*fan+release*.11;
  aperture=.28+y*gradient;
  vec2 u=(p+shear.xy*.076*y)/aperture;
  float d=length(u);
  float angle=atan2(p.y,p.x+.00001);
  float age=t-y*.62;
  float shove=.52*sin(age*17.82+sin(7.86*age))+.48*fyZ.x;
  vec4 ribbons=fieldAt(vec3(u*.861,phase*.83-age*.28)+shear.zxy*.035,0.0)-vec4(.5);
  float filament=ribbons.x*.652+ribbons.y*.661+vortices.x*.18;
  float mottling=clamp(.65+filament*1.24+noise*.65,.064,1.3);
  // Match the footprint of a ray interval, especially when looking
  // into the bell. Sampling a sheet thinner than the interval produces
  // false compression rings. Preserve the integrated light of each fan.
  vec2 normalFan=u/max(d,.0001);
  float arc=dot(vec2(-normalFan.y,normalFan.x),ray.xz)*segment/max(radius,.015);
  float modulation=exp(-87.0*arc*arc);
  float sections=1.0+(.153*cos(angle*17.0+.84*sin(age*1.96)+.746*noise)+.074*cos(angle*29.0))*modulation;
  float slopeFan=(2.0*dot(normalFan,ray.xz)-d*gradient*ray.y/stretch)/aperture;
  float deltaFan=slopeFan*segment;
  float variance=deltaFan*deltaFan*.316;
  float off=d+(noise*.17+filament*.057-shove*.038)*(.137+y);
  float width0=.061+.233*y;
  float width1=.132+.191*y;
  float peak0=inversesqrt(width0*width0+variance);
  float peak1=inversesqrt(width1*width1+variance);
  float wall=(off-.925)*peak0;
  float shoulder=(off-.583)*peak1;
  skirt=exp(-wall*wall)*sections*width0*peak0;
  float plenum=exp(-shoulder*shoulder)*width1*peak1;
  float primary=exp(-off*off*3.48);
  float fringe=exp(-d*d*.93)*mottling*sections;
  float taper=exp(-y*4.86)*(1.0-smoothstep(.724,1.0,radius));
  float lip=(1.0-smoothstep(.31,1.0,off))*exp(-y*25.4);
  shock=pressure*exp(-y*4.31)*smoothstep(.0,.91,.5+.5*cos(y*39.0))*primary;
  density=(primary*.281+skirt*.473+fringe*.157+plenum*.367+lip*.952+shock)*taper*gate;
  density=density*clamp(.67+.48*mottling+.09*shove,.4,1.41);
  energy=clamp(primary*.348+plenum*.376+exp(-y*9.72)*.51+skirt*.199+filament*.228,0.0,1.0);
  tint=mix(fyEdge.rgb,fyBody.rgb,smoothstep(.068,.738,energy));
  tint=mix(tint,fyCore.rgb,pow(smoothstep(.353,.982,energy+lip*.264),1.87));
  tint=tint*(.414+.362*mottling+plenum*.297+lip*.362+skirt*.147);
`
const hall=`
  // Rotating, diffuse excitation in the annular channel. The cathode
  // is mounted above the outer ring. Its thin jet bends towards the
  // main discharge while the axial core remains almost stationary.
  float turn=atan2(p.y,p.x+.00001);
  float rotation=turn*3.0-6.64*t+1.17*sin(turn+3.99*t)+phase*4.7;
  float spokes=.83+.139*sin(rotation-13.0*y)+.037*cos(13.0*turn+rotation*1.36);
  vec2 vent=vec2(-.373,.101)*exp(-9.43*y);
  float plume=length(p-vent+shear.zw*y*.096)/(.017+.307*y);
  float neutral=exp(-plume*plume*1.072)*exp(-11.89*y)*smoothstep(.013,.029,y);
  float d=length(p+(shear.xw*.091+vortices.zy*.043)*y);
  float nearRing=.282-.253*smoothstep(.0,.32,y);
  float thickness=.032+.486*y;
  float stepSize=segment*(2.0*length(ray.xz)+.61*abs(ray.y)/stretch);
  float filtered=inversesqrt(thickness*thickness+stepSize*stepSize*.278);
  float x=(d-nearRing+noise*.061*y)*filtered;
  float annulus=exp(-x*x*1.37)*thickness*filtered;
  float halo=exp(-x*x*.35);
  float jet=exp(-abs(d-.276)*14.31)*exp(-y*12.7);
  aperture=.028+.249*y;
  float center=d*inversesqrt(aperture*aperture+stepSize*stepSize*.16);
  float beam=exp(-center*center);
  float glow=exp(-d*d*8.46);
  skirt=annulus*(spokes+noise*.278);
  density=((skirt*.69+halo*.146+glow*.097+jet*.211)*exp(-y*12.47)+
    (beam*.855+glow*.083)*exp(-y*7.61)+neutral*1.86)*gate*(1.0-smoothstep(.71,.95,d));
  density=density*clamp(.964+noise*.313+vortices.z*.179,.54,1.25);
  energy=clamp(annulus*.62+jet*.64+beam*.93+noise*.059+neutral,0.0,1.0);
  tint=mix(fyEdge.rgb,fyBody.rgb,clamp(energy+beam*.43,0.0,1.0));
  tint=mix(tint,fyCore.rgb,smoothstep(.59,1.14,energy+.3*jet)*exp(-y*10.61));
  tint=tint*(.48+skirt*.93+jet*.63+beam*.94+neutral*.72);
`
const end=`
    float alpha=1.0-exp(-optical*density);
    vec3 color=tint*(.33+throttle*.71)*flicker;
    if(fyTime.w==1.0){color=vec3(density);}
    if(fyTime.w==2.0){color=vec3(energy,shock,skirt);}
    if(fyTime.w==3.0){color=vec3(.5)+shear.xyz;}
    if(fyTime.w==4.0){color=vec3(shock,skirt,aperture);}
    if(fyTime.w==5.0){color=vec3(.06,.41,.81);alpha=optical*.09;}
    integral=integral+color*(transmit*alpha);
    transmit=transmit*(1.0-alpha);
    if(transmit<.004){break;}
  }
  return vec4(integral/max(.0001,1.0-transmit),1.0-transmit);
`
export const exhaustKernels = Object.freeze({
  afterburner:supersonic(false),methalox:supersonic(true),vacuum,hall
})
export function exhaustBody(kind, count) {
  const wide=kind==='hall'||kind==='vacuum'
  const steps=count<24?(wide?29:22):count<48?(wide?46:38):64
  // Leave the loop bound constant for both graphics backends.
  return (start + exhaustKernels[kind] + end)
    .replaceAll('STEPS',steps+'.0').replaceAll('COUNT',String(steps))
}
