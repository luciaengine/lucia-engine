import { Data3DTexture, LinearFilter, RGFormat } from 'three'
import { clamp, mix, random, sampleRandom, smooth } from './math.js'

// At each height, trace the rising gas back to its time at the inlet.
// The same continuous signal drives every section of a stream, including
// the interval before t=0. No previous frame or eye position is required.
const vents=[
  // horizontal anchor, broad radius, rise potential, ellipse orientation
  [-.094, .044,.106, .88, .22],
  [ .109,-.032,.094, .99,1.52],
  [ .009,-.126,.113, .75, .32],
  [-.028, .156,.081, .68, .01],
  [-.245,-.077,.072, .52,1.43],
  [ .239, .093,.084, .57,1.28],
  [ .068, .211,.064, .43, .14],
  [-.166, .173,.054, .45, .29],
  [ .197,-.178,.063, .49, .24]
]

function stream(seed){
  const rand=random(seed)
  const noise=Float32Array.from({length:1024},()=>rand()*2-1)
  return x=>{
    const i=Math.floor(x),u=x-i
    return mix(noise[i&1023],noise[(i+1)&1023],u*u*(3-2*u))
  }
}

export function createFuelField({seed=6138,preset='campfire',count=32,capacity=1}={}){
  // Multi-port plumes share at most three delayed volumes in a single
  // texture. Reuse the scratch field and preserve the same cost for a
  // line of nine or a hundred ports. A single hearth needs only one.
  const layers=capacity===1?1:3
  const n=count<20?21:count<45?(layers>1?26:30):(layers>1?34:40), ny=Math.round(n*1.41)
  const values=new Float32Array(n*ny*n*2)
  const bytes=new Uint8Array(values.length*layers)
  const texture=new Data3DTexture(bytes,n,ny,n*layers)
  texture.magFilter=texture.minFilter=LinearFilter
  texture.format=RGFormat
  texture.name='FireyJS • fuel and enthalpy'
  // The host may compile a cold emitter before its first fuel update.
  texture.needsUpdate=true
  // A shape keeps its character for a given seed. Different appliances
  // have different inlets even when the host reuses one scene seed.
  const intake=({brazier:431,barrel:78,sconce:689,forge:1131,wall:72})[preset]??0
  const noise=stream(seed+113+intake),rand=random(seed+8417+intake)

  const torch=preset==='torch'||preset==='sconce'
  const forced=preset==='forge'||preset==='stove'
  const style=torch?.49:forced?.849:preset==='barrel'?.83:1
  const roots=vents.map(([x,z,r,h,angle],i)=>({
    x:x*style*1.24,z:z*style*1.31,r:r*(torch?.78:.965),h:h*(forced?.87:1),angle,
    phase:rand()*879.6,sense:i%2?1:-1
  }))
  // Backtrace each horizontal section to its release time. The inverse
  // of y = .73 a + 1.25 a² is shared with the shader. Adjacent sections
  // therefore carry the same bend and the same fuel pulse up the column.
  // This avoids round end caps and gaps between discrete blobs of fuel.
  const stride=2*n,plane=stride*ny
  const sections=Array.from({length:ny},(_,j)=>{
    const y=(j+.5)/ny,age=(Math.sqrt(.5329+5*y)-.73)*.4
    return {y,age,draw:Math.exp(-(torch?1.69:1.034)*age),base:j*stride}
  })
  const center={x:0,y:0,z:0}
  function advect(time,offset){
    values.fill(0)
    let weight=0,mx=0,my=0,mz=0
    for(const {y,age,draw,base} of sections){
      const born=time-age
      // Shared pressure disturbances pinch the neck before the rising
      // cap curls back. Each vent still has its own burning perimeter.
      const plume=.69*noise(2.07*born+5.14)+.31*noise(4.17*born+47.2)
      const tiltX=noise(2.43*born+471),tiltZ=noise(2.81*born+97)
      const wave=born*14.19+plume*2.56+noise(1.33*born)*3.11
      const surge=Math.sin(wave)
      const gather=draw*(1+.21*age*surge)
      for(const root of roots){
        const {x,z,r,h,phase:phi,sense}=root
        const progress=age/(.194+.434*h)
        if(progress>=1.38)continue
        const f=born*4.48+phi
        const feed=clamp(.861+.536*noise(f)+.273*noise(f*2.131)+.196*plume+.079*surge,.123,1.42)
        const shear=noise(f*1.36+131)
        const fuel=(.767+.273*feed+.134*noise(f*.633+24))*(.997+.058*plume)
        const p=progress/fuel
        if(p>=1)continue
        const turn=.32*phi+age*(8.1+2.6*shear)*sense
        const curl=(.25+1.17*age)*(.048+.044*surge)
        const wander=(.012+.316*age)*(torch?.86:1)
        const px=x*gather+wander*(.69*noise(f*1.23+371)+.97*tiltX)+curl*Math.cos(turn)
        const pz=z*gather+wander*(.72*noise(f*1.14+96)+.84*tiltZ)+curl*Math.sin(turn)
        const a=root.angle+sense*(.57*shear+age*3.79+.31*Math.sin(wave+.13*phi))
        const cs=Math.cos(a),sn=Math.sin(a)
        const stretch=1-.723*smooth(.4,1,p)
        const breadth=(.72+.33*feed)*(1.007+.103*smooth(.0,.11,age)+.137*surge)
        const rx=.018+1.402*r*breadth*stretch
        const rz=.018+r*(.624+.138*noise(f+337))*breadth*stretch
        const fold=.847*shear+.169*surge
        const mass=feed*(1-.287*p)*(1-smooth(.62,1,p))*(1-smooth(.91,1,y))
        const heat=clamp(.66+.26*feed-.197*p+.217*noise(f*1.183+137))
        const weightHere=mass*heat*rx*rz*(.6+age)
        weight+=weightHere;mx+=px*weightHere;my+=y*weightHere;mz+=pz*weightHere
        // Compact bent cross section. Only touch the cells under the sheet.
        const u=(px+.5)*n-.5,v=(pz+.5)*n-.5
        const bx=(Math.abs(cs)*rx+Math.abs(sn)*rz*1.32)*n
        const bz=(Math.abs(sn)*rx+Math.abs(cs)*rz*1.32)*n
        const l=Math.max(0,Math.ceil(u-bx)),right=Math.min(n-1,Math.floor(u+bx))
        const lo=Math.max(0,Math.ceil(v-bz)),hi=Math.min(n-1,Math.floor(v+bz))
        const A=cs/(n*rx),B=sn/(n*rx),C=-sn/(n*rz),D=cs/(n*rz)
        for(let k=lo;k<=hi;k++){
          const dz=k-v
          let i=base+k*plane+l*2
          for(let j=l;j<=right;j++,i+=2){
            const dx=j-u
            const s=dx*A+dz*B
            const t=dx*C+dz*D+fold*(s*s-.234)
            const d=1-s*s-t*t
            if(d<=0)continue
            const dm=d*d*mass
            values[i]+=dm
            values[i+1]+=dm*heat
          }
        }
      }
    }
    for(let j=0;j<values.length;j+=2){
      const m=values[j]
      if(m===0){bytes[offset+j]=bytes[offset+j+1]=0;continue}
      bytes[offset+j]=Math.min(255,Math.round(255*m/(.681+m*.83)))
      bytes[offset+j+1]=Math.min(255,255*values[j+1]/(.024+m))
    }
    const inv=1/Math.max(.00001,weight*layers)
    center.x+=mx*inv;center.y+=my*inv;center.z+=mz*inv
    return clamp(.442+weight/ny*(torch?47:forced?36:31),.576,1.39)
  }

  let previous=NaN,light=0
  function update(time){
    if(time===previous)return light
    previous=time
    light=0
    center.x=center.y=center.z=0
    for(let i=0;i<layers;i++)light+=advect(time-.274*i-.103*i*i,values.length*i)
    light/=layers
    texture.needsUpdate=true
    return light
  }
  return {texture,update,center,layers,margin:.5/n,dispose:()=>texture.dispose()}
}

// A knot splits once. Use the same point and time for a short shower of
// fragments and a dry acoustic transient. Four slots cover their flight,
// even after a seek or a missed frame. Coordinates are fractions of a port.
export const splitPeriod=.761
export function splitAt(seed,slot,preset,out={}){
  if(out.slot===slot)return out
  let cursor=(seed^0x44333)+Math.imul(slot,84541)
  const ash=preset==='embers',torch=preset==='sconce'||preset==='torch'
  const chance=ash?.31:torch?.47:preset==='forge'?.44:.81
  const angle=sampleRandom(cursor+=0x6d2b79f5)*6.2831853,r=(.11+.219*sampleRandom(cursor+=0x6d2b79f5))*(torch?.57:1)
  out.slot=slot
  out.x=Math.cos(angle)*r
  out.z=Math.sin(angle)*r
  out.y=ash?.017:torch?.042:.084+sampleRandom(cursor+=0x6d2b79f5)*.122
  out.time=(slot+.08+.84*sampleRandom(cursor+=0x6d2b79f5))*splitPeriod
  out.strength=sampleRandom(cursor+=0x6d2b79f5)>chance?0:(.19+.81*sampleRandom(cursor+=0x6d2b79f5)**1.74)*(ash?.61:torch?.66:1)
  out.swirl=sampleRandom(cursor+=0x6d2b79f5)*6.2831853
  return out
}

// Sample the inlet at emission time. For a burner the pilot stays lit.
// Negative samples refer to the end of the last cycle, before t=0.
export function jetSupply(preset,time) {
  if(preset==='dragon'){
    const u=time-6.68*Math.floor(time/6.68)
    const breath=smooth(.064,.474,u)*(1-smooth(4.09,4.55,u))
    const surge=Math.exp(-((u-.529)**2)/.049)
    const pause=Math.exp(-((u-2.22)**2)/.064)
    return breath*clamp(.931+.067*Math.sin(time*5.2)+.18*surge-.379*pause)
  }
  const u=time-5.63*Math.floor(time/5.63)
  const boost=smooth(.11,.426,u)*(1-smooth(2.91,3.407,u))
  return .086+.914*boost
}
