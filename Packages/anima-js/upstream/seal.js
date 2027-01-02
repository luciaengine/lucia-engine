import { Matrix4, Vector3 } from 'three'

// A phocid drives both ankles laterally with the pelvis. On each pass the
// trailing web spreads to push, while the leading web presents its edge.
export const sealStroke={hz:1,speed:1.10/1.6}
export function sealRig(model){
  const {fore,hind,eyes,skin:size}=model.anchors
  if(size!==13||fore?.length!==2||hind?.length!==2||eyes?.length!==2)
    throw new TypeError('Expected paired fore and hind flippers')
  const skin=Array.from({length:size},()=>new Matrix4())
  const local=new Matrix4(),pivot=new Vector3()
  function joint(id,parent,x,y,z,yaw,roll=0,pitch=0,width=1){
    const m=skin[id].makeRotationY(yaw)
    if(roll)m.multiply(local.makeRotationX(roll))
    if(pitch)m.multiply(local.makeRotationZ(pitch))
    if(width!==1)m.multiply(local.makeScale(1,width,1))
    pivot.set(x,y,z).applyMatrix4(m)
    m.setPosition(x-pivot.x,y-pivot.y,z-pivot.z)
    if(parent>=0)m.premultiply(skin[parent])
  }
  return (phase,gain=1,turn=0,blink=0)=>{
    const drive=gain*Math.sin(phase),reversal=Math.cos(phase-.09)
    joint(2,-1,.094,0,0,-.013*drive,.021*drive)
    joint(1,2,.021,0,0,.068*gain*Math.sin(phase+.88)+.47*turn)
    joint(0,1,-.293,0,0,.153*gain*Math.sin(phase+.06)+turn)
    joint(3,2,.335,.04,0,.026*drive-.52*turn,0,.018*Math.cos(phase))
    joint(4,3,.557,.043,0,-.024*drive-.63*turn,-.033*drive,.014*drive)
    for(let i=0;i<2;i++){
      const side=i?-1:1,open=.5-.5*Math.tanh(2.9*side*reversal)
      const a=hind[i],b=fore[i],eye=eyes[i]
      joint(9+i,0,a[0],a[1],a[2],.273*gain*Math.sin(phase-.73)+side*.037,
        side*(.028+.086*gain*open))
      joint(11+i,9+i,-.593,a[1],a[2],-.119*gain*reversal,0,0,.38+.62*gain*open)
      joint(5+i,2,b[0],b[1],b[2],side*(.067+.19*Math.max(0,side*turn)+.021*drive),
        side*.07*drive,.048*Math.cos(phase))
      joint(7+i,4,eye[0],eye[1],eye[2],0,0,0,1-.94*blink)
    }
    return skin
  }
}
