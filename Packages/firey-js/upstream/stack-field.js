import { mix } from './math.js'

// A parcel of smoke leaves the mouth straight up, takes on the speed of
// the wind and keeps rising ever more slowly. The path is a closed form of
// its age. This copy sizes the hull. The kernel below holds the same one.
export function course({exit,lift,wind,updraft},size){
  const total=wind+exit
  return {
    settle:2.3*size/exit*wind/(wind+.35*exit),
    slow:2*lift*size/total+.05,
    spread:mix(.17,.42,wind/total)
  }
}
export function trail(s,air,size,{settle,slow,spread},out={}){
  const {exit,wind,updraft}=air
  const root=Math.hypot(s,settle),drift=root-settle,turn=root>0?s/root:1
  const l=(1+s/slow)**(-1/3),climb=1.5*exit*slow*((1+s/slow)*l-1)
  out.x=wind*drift
  out.y=climb+updraft*drift
  out.dx=wind*turn
  out.dy=exit*l+updraft*turn
  // Mixing sets in gently, so the column leaves the mouth without a kink.
  const mixing=spread*climb+.012*wind*drift
  out.growth=mixing*mixing/(mixing+.6*size)
  out.radius=size+out.growth
  return out
}
// Outermost reach of the frayed edge plus the slow side to side sway.
export const reach=(p,larger)=>1.27*(larger+1.24*p.growth)+.43*p.growth

// March through the bent plume. Every sample asks for the age of the smoke
// at that place. Age surfaces are parallel planes, tilted half way between
// the mouth and the drift, so they never cross on the inside of the bend.
// Relief comes in three octaves that hand over as the eddies grow. All of
// it is tied to the moment of emission and drifts with the wind.
// Turns per second of one octave of relief. Smoke slows down as it rises,
// so every octave travels at the speed of the plume where it is in use.
// Rounded to whole turns in 1024 s, which lets the clock wrap there.
const octave=(name,level,tile)=>`
      l=1.0/sqrt(1.0+max(.0,exp2(${level}+.5)/2.3-.6*size)/(spread*1.5*leave*slow));
      later=slow*(1.0/(l*l*l)-1.0);
      turn=later/sqrt(later*later+settle*settle);
      float ${name}=floor(length(vec2(wind*turn,leave*l+fyAir.w*turn))*${tile}*1024.0+.5)/1024.0*(age-fyTime.x);`
export const stackBody=(count,stride)=>`
  float wind=fyAir.z;
  float leave=fyForm.x;
  float life=fyForm.z;
  float halfA=fyNozzle.x;
  float halfB=fyNozzle.y;
  float size=sqrt(halfA*halfB);
  float larger=max(halfA,halfB);
  float settle=2.3*size/leave*wind/(wind+.35*leave)+.0001;
  float slow=2.0*fyForm.y*size/(wind+leave)+.05;
  float spread=mix(.17,.42,wind/(wind+leave));
  // Ray in a frame with x downwind and z across.
  vec3 far=localPos.xyz-detail.xyz;
  vec3 back=fyEye.xyz;
  if(fyEye.w<.5){back=fyEye.xyz-localPos.xyz;}
  float ahead=max(length(back),.0001);
  vec3 step3=back/(-ahead);
  if(fyEye.w>.5){ahead=fyForm.w;}
  vec3 dir=vec3(step3.x*fyAir.x+step3.z*fyAir.y,step3.y,step3.z*fyAir.x-step3.x*fyAir.y);
  vec3 stop=vec3(far.x*fyAir.x+far.z*fyAir.y,far.y,far.z*fyAir.x-far.x*fyAir.y);
  vec3 start=stop-dir*ahead;
  vec3 sun=vec3(fySun.x*fyAir.x+fySun.z*fyAir.y,fySun.y,fySun.z*fyAir.x-fySun.x*fyAir.y);
  float hc=fyNozzle.z*fyAir.x+fyNozzle.w*fyAir.y;
  float hs=fyNozzle.w*fyAir.x-fyNozzle.z*fyAir.y;
  float lee=sqrt(halfA*halfA*hc*hc+halfB*halfB*hs*hs);
  // Eye depth per unit along the ray.
  float slope=fyDepth.y/ahead;
  if(fyEye.w>.5){slope=fySun.w;}
  float limit=ahead;
  if(fyClip.z>.5){
    float opaque=fyClip.x/(1.0-fyDepth.x*(1.0-fyClip.x/fyClip.y));
    if(fyEye.w>.5){opaque=mix(fyClip.x,fyClip.y,fyDepth.x);}
    limit=min(ahead,ahead-(fyDepth.y-opaque)/slope);
  }
  float root=sqrt(life*life+settle*settle);
  vec2 last=vec2(wind*life/root,leave*pow(1.0+life/slow,-.3333)+fyAir.w*life/root);
  vec2 plane=normalize(last/length(last)+vec2(.0,1.0001));
  float scatter=fySmoke.w;
  float toward=dot(dir,sun);
  float glow=mix(1.0,.55+.45*min(4.5,.51/pow(max(.02,1.49-1.4*toward),1.5)),.25+.6*scatter);
  float jitter=fract(52.9829189*fract(.06711056*fyDepth.z+.00583715*fyDepth.w));
  float t=max(.0,fyClip.w);
  float s=life*.3;
  float open=1.0;
  float light=.0;
  float sky=.0;
  float depthSum=.0;
  float inside=.0;
  float phase=detail.w;
  for(int i=0;i<${count};i++){
    if(t>=limit||open<.012){break;}
    vec3 p=start+dir*t;
    float h=dot(p.xy,plane);
    float l=1.0;
    float drift=.0;
    float climb=.0;
    vec2 way=vec2(.0,1.0);
    if(h<=.0){s=.0;}
    for(int j=0;j<4;j++){
      root=sqrt(s*s+settle*settle);
      l=pow(1.0+s/slow,-.3333333);
      drift=root-settle;
      climb=1.5*leave*slow*((1.0+s/slow)*l-1.0);
      way=vec2(wind*s/root,leave*l+fyAir.w*s/root);
      if(h>.0&&j<3){s=clamp(s+(h-dot(vec2(wind*drift,climb+fyAir.w*drift),plane))/dot(way,plane),.0,life);}
    }
    float speed=length(way);
    way=way/speed;
    float mixing=spread*climb+.012*wind*drift;
    float growth=mixing*mixing/(mixing+.6*size);
    float radius=size+growth;
    vec2 d=p.xy-vec2(wind*drift,climb+fyAir.w*drift);
    float along=dot(d,way);
    // Inside the mouth the relief keeps moving up at the speed of the outlet.
    float age=s;
    if(h<=.0){age=h/(leave*plane.y);along=p.y-leave*age;}
    // Slow meanders belong to the emission time and travel downwind.
    float sway=(.6*sin(fyBeat.x-fyBeat.z*s+phase*17.0)+.4*sin(fyBeat.y-fyBeat.w*s+phase*31.0))*growth;
    float swing=(.6*sin(fyBeat.y-fyBeat.w*s+phase*11.0)+.4*sin(fyBeat.x-fyBeat.z*s+phase*43.0))*growth;
    float n=d.x*(-way.y)+d.y*way.x-.24*sway;
    float z=p.z-.36*swing;
    // The stoker never feeds evenly. Fuller and thinner stretches follow
    // each other, and the plume bulges or necks with them.
    float full=.5*sin(fyBeat.y-fyBeat.w*s+phase*23.0)+.5*sin(1.0+fyBeat.x-fyBeat.z*s+phase*37.0);
    float neck=.5*sin(2.0+fyBeat.y-fyBeat.w*s+phase*53.0)-.5*sin(fyBeat.x-fyBeat.z*s+phase*29.0);
    // The oval of the mouth relaxes into a round section.
    float even=s/(2.0*slow+size/leave);
    even=even*even/(1.0+even*even);
    float axisA=mix(halfA,size,even)+growth*(1.0+.24*full);
    float axisB=mix(halfB,size,even)+growth*(1.0+.24*neck);
    vec2 c=vec2((z*hs-n*hc)/axisA,(n*hs+z*hc)/axisB);
    float r=length(c);
    // The first layers of dense smoke fill the picture. Tread softly there.
    float span=${stride}*radius*(.5+1.7*(1.0-open))*(1.0+.012*float(i));
    float gap=sqrt(n*n+z*z)-1.27*(larger+1.24*growth);
    if(s>=life){gap=length(vec3(d,z))-1.27*(larger+1.24*growth);}
    if(r>1.27||s>=life){
      t+=max(span,.72*gap);
      inside=.0;
    }else{
      if(inside<.5){t+=span*(jitter-.5)*.85;inside=1.0;}
      p=start+dir*t;
      float scale=log2(2.3*radius);
      float level=floor(scale);
      float f=scale-level;
      float tile=exp2(-level);
      // Parcels carry the relief. It sinks through the section with age.
      float turn=.0;
      float later=.0;${octave('fineTurn','level-1.0','2.0*tile')}${octave('midTurn','level','tile')}${octave('wideTurn','level+1.0','.5*tile')}
      vec3 q=vec3(along,n-.055*speed*age,z+.04*speed*age)*tile+vec3(phase*3.7,phase*7.3,phase*5.9);
      vec4 a=fieldAt(q*2.0+vec3(fineTurn,.0,.0),.0);
      vec4 b=fieldAt(q+vec3(midTurn+.37,.11,.73),.0);
      vec4 e=fieldAt(q*.5+vec3(wideTurn+.19,.61,.29),.0);
      float wa=.38*(1.0-f);
      float wb=mix(.62,.38,f);
      float we=.62*f;
      float bump=.5+1.45*((a.x*wa+b.x*wb+e.x*we)/(wa+wb+we)-.5);
      vec3 facet=(a.yzw-vec3(.5))*wa+(b.yzw-vec3(.5))*wb+(e.yzw-vec3(.5))*we;
      facet=facet*2.6/(wa+wb+we);
      float ripe=s*leave/size;
      ripe=ripe*ripe/(1.0+ripe*ripe);
      float fray=mix(.34,.86,ripe)*(1.0+.3*s/life);
      float body=1.0-r+(bump-.5)*fray+.13*(1.0-ripe);
      float dense=smoothstep(.0,mix(.18,.4,s*s/(s*s+16.0*slow*slow)),body);
      // No smoke below the rim, except where it folds down in the lee.
      dense=dense*smoothstep(-.1,.08,(p.y+max(.0,p.x-lee)*.8)/size);
      float old=s/life;
      float thin=pow(size*size*leave/(radius*radius*speed),fySmoke.y)*exp(-s*fySmoke.z);
      float mass=fySmoke.x*localPos.w/size*thin*(1.0-smoothstep(.35,1.0,old))*(1.0+.38*full);
      float amount=1.0-exp(-mass*dense*span);
      if(amount>.0002){
        // Way out of the section towards the sun and towards the sky.
        float sn=sun.y*way.x-sun.x*way.y;
        vec2 sc=vec2((sun.z*hs-sn*hc)/axisA,(sn*hs+sun.z*hc)/axisB);
        float qa=max(dot(sc,sc),.08/(radius*radius));
        float qb=dot(c,sc);
        float exitPath=(sqrt(max(.0,qb*qb+qa*(1.0-min(1.0,r*r))))-qb)/qa;
        float shade=mass*exitPath*(.35+.45*bump);
        float direct=mix(exp(-shade),.45*exp(-shade*.16)+.55*exp(-shade*.6),scatter);
        float solid=1.0-exp(-mass*radius*.9);
        float facing=facet.x*dot(sun.xy,way)+facet.y*sn+facet.z*sun.z;
        // Folds hold their own shade. Thin smoke is lit right through.
        float folds=clamp(.6+.95*facing+.75*(bump-.45),.04,1.9);
        direct=direct*mix(1.0,folds,solid*mix(.9,.62,scatter));
        float up=n*way.x/radius;
        float cover=exp(-mass*radius*max(.0,1.0-up)*mix(.5,.22,scatter));
        float above=(.42+.58*cover)*mix(1.0,clamp(.72+.42*(facet.y*way.x+facet.x*way.y)+.9*(bump-.5),.12,1.4),solid*.8);
        float share=open*amount;
        light+=share*direct*glow;
        sky+=share*above;
        depthSum+=share*t;
        open=open*(1.0-amount);
      }
      t+=span;
    }
  }
  float alpha=1.0-open;
  if(alpha<.002){return vec4(.0,.0,.0,fyDepth.y);}
  return vec4(light/alpha,sky/alpha,min(1.0,alpha*1.012),max(.0001,fyDepth.y-(ahead-depthSum/alpha)*slope));
`
// The march hands over amounts of light. Colour is applied to the sum.
export const stackColour=`
  vec4 r=localPos;
  vec3 air=mix(fyGround.rgb,fySky.rgb,clamp(r.y*1.25-.15,.0,1.0));
  return vec4(fyTint.rgb*(fyKey.rgb*r.x+air*r.y),r.z);
`
export const stackVertex=`
  attribute vec4 fyPort, fyLean;
  attribute float fyGain;
  void main(){
    vLocal=vec4(position,fyGain);
    vDetail=fyPort;
    vNozzle=fyLean;
    vec4 eye=modelViewMatrix*vec4(position,1.);
    vEyeZ=-eye.z;
    gl_Position=projectionMatrix*eye;
    // The hull may reach past the far plane. Its own depth is never used.
    gl_Position.z=.5*gl_Position.w;
  }`
export function stackNodes({attribute,vec4,modelViewMatrix,cameraProjectionMatrix,positionGeometry:v}){
  const eye=modelViewMatrix.mul(vec4(v,1)),clip=cameraProjectionMatrix.mul(eye)
  return {point:vec4(v,attribute('fyGain','float')),detail:attribute('fyPort','vec4'),
    clip:vec4(clip.xy,clip.w.mul(.5),clip.w),viewDepth:eye.z.negate()}
}
