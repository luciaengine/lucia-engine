import {Vector4} from 'three';

// A ring travels in world metres. There is no global plane or persistent
// decal. A fragment participates only while its own pool still has water.
export const maxRings=12;
export function impactWaves(){
  const stamps=Array.from({length:maxRings},()=>new Vector4());
  const size=new Float32Array(maxRings);
  const hits=Array.from({length:maxRings},()=>({p:new Vector4(),time:1,energy:0}));
  const uniforms={impactCount:{value:0},impacts:{value:stamps},impactRadius:{value:size}};
  let slot=0;
  function impact(position,energy,age=0){
    if(!(energy>0))return;
    const h=hits[slot++%maxRings];
    h.p.set(position.x,position.y,position.z,0);
    h.time=age;
    h.energy=Math.min(1,energy);
  }
  function update(dt){
    let n=0;
    for(const h of hits)if(h.energy>0){
      h.time+=dt;
      const t=h.time;
      if(t>=.88){h.energy=0;continue;}
      if(t<0)continue;
      // Fast leading front, damped capillary train behind it.
      const k=t/.88;
      size[n]=.046+.495*t+.109*(1-Math.exp(-7*t));
      stamps[n++].copy(h.p).w=h.energy*(1-k)*(1-k);
    }
    uniforms.impactCount.value=n;
  }
  function reset(){
    for(const h of hits)h.energy=0;
    slot=uniforms.impactCount.value=0;
  }
  return {impact,update,uniforms,reset};
}

export const impulseNormals=/*glsl*/`
  uniform int impactCount;
  uniform vec4 impacts[${maxRings}];
  uniform float impactRadius[${maxRings}];
  vec4 contactWave(vec3 at,vec3 up,float pixel){
    vec4 result=vec4(0.);
    for(int i=0;i<${maxRings};i++){
      if(i>=impactCount)break;
      vec3 delta=at-impacts[i].xyz;
      float r2=dot(delta,delta);
      if(r2>.41)continue;
      delta-=up*dot(delta,up);
      float r=length(delta);
      float radius=impactRadius[i],u=radius-r;
      if(u<-.043||u>.21)continue;
      float amp=impacts[i].w*(1.-smoothstep(.004,.035,pixel));
      float phase=u*90.;
      float packet=smoothstep(-.043,-.004,u)*(1.-smoothstep(.0,.21,u));
      float ripple=cos(phase)*packet*amp;
      result.xyz+=delta*(.196*ripple/max(.023,r));
      result.w+=packet*amp*(.31+.3*cos(phase-1.6));
    }
    return result;
  }
`;
