import { Matrix4, Vector3 } from 'three'
import { TAU } from './frame.js'

const {sin,cos,sqrt,atan2}=Math
export const rayStroke={hz:1.91,speed:1.1*.39/.94,waves:1.31,tip:.115*.45}

// The wave runs from the leading to the trailing edge. Integrate out
// along the fin rays so the margins also draw in as they lift.
export function rayRig(model){
  const {stations,rails,tail,tailBone,skin:size}=model.anchors
  if(stations?.length!==17||rails?.length!==4||tail?.length!==9||size!==111)
    throw new TypeError('Expected an articulated stingray disc')
  const skin=Array.from({length:size},()=>new Matrix4())
  const pivot=new Vector3(),pitch=new Matrix4(),k=TAU*rayStroke.waves/.39
  return (phase,amplitude=1,turn=0)=>{
    for(let s=0;s<2;s++){
      const side=s?-1:1,base=1+s*3*stations.length
      for(let i=0;i<stations.length;i++){
        const x=stations[i],theta=phase-k*(stations[0]-x)
        let z=rails[0],last=0
        for(let j=1;j<rails.length;j++){
          const r=rails[j],width=r-rails[j-1]
          const a=amplitude*rayStroke.tip*((r-rails[0])/(rails[3]-rails[0]))**1.61*(1-side*turn)
          const height=a*sin(theta),dy=height-last,dz=sqrt(width*width-dy*dy)
          z+=dz;last=height
          const bone=skin[base+(j-1)*stations.length+i]
          bone.makeRotationX(-side*atan2(dy,dz)).multiply(pitch.makeRotationZ(Math.atan(a*k*cos(theta))))
          pivot.set(x,0,side*r).applyMatrix4(bone)
          bone.setPosition(x-pivot.x,height-pivot.y,side*z-pivot.z)
        }
      }
    }
    let x=tail[0],z=0
    for(let i=1;i<tail.length;i++){
      const u=i/(tail.length-1),angle=u*(.137*sin(phase-u*3.1)+turn)
      const d=tail[i-1]-tail[i]
      x-=d*cos(angle);z+=d*sin(angle)
      skin[tailBone+i-1].makeRotationY(angle).setPosition(x-cos(angle)*tail[i],0,z+sin(angle)*tail[i])
    }
    return skin
  }
}
