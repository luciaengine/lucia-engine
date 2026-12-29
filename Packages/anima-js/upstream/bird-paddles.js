import { Matrix4, Vector3 } from 'three'
import { airLeg } from './bird-legs.js'
import { makeFrame, mod, orient, TAU } from './frame.js'
import { readTrack } from './stride-tracks.js'

// Stereo, 250 Hz, 31 sweeps from 30 trials. Each row gives the stroke-side
// hock x and rise in thousandths of trunk length, fan width per mille,
// then tarsometatarsus and middle toe angle from down in mrad, and lateral
// toe displacement per mille of toe length. Both feet share the same loop.
const sweep=[
  [43,2,147,-1002,480,-14],[46,2,183,-950,218,24],
  [45,5,299,-706,56,40],[38,14,583,-294,28,54],
  [30,25,858,182,100,70],[22,37,969,579,221,109],
  [6,45,947,921,427,143],[-6,50,893,1198,660,194],
  [-8,56,874,1370,891,227],[-6,63,859,1430,1113,139],
  [-1,70,763,1425,1337,45],[3,76,615,1328,1523,6],
  [11,75,447,1154,1657,-36],[14,72,353,959,1731,-78],
  [7,73,298,755,1724,-100],[11,70,272,554,1677,-103],
  [18,62,255,397,1635,-98],[15,55,230,232,1592,-106],
  [14,53,207,69,1528,-109],[16,44,193,-87,1439,-102],
  [29,32,183,-227,1318,-89],[33,24,175,-417,1196,-68],
  [23,17,154,-671,1000,-29],[29,8,138,-877,749,-42]
]

// The toes rotate through the vertical on entry into the water. A
// walking sole samples only the underside. Here either face or an edge
// can meet the bed. Project the whole fan onto the local bed normal and
// move its socket before solving the two rigid leg lengths.
export function liftWebbedFeet(model){
  if(!model.anchors.paddleTip)return null
  const toe=model.parts.find(o=>o.part==='feet').geo.getAttribute('position')
  const axes=makeFrame(),delta=new Vector3()
  return function clear(pose,bed,scale){
    const up=bed.up
    orient(axes,pose.up,pose.forward,pose.bank,pose.pitch)
    const x=axes.forward.dot(up),y=axes.up.dot(up),z=axes.across.dot(up)
    const level=delta.subVectors(pose.position,bed.position).dot(up)/scale
    for(const blade of pose.transforms.feet){
      const m=blade.elements
      const a=m[0]*x+m[1]*y+m[2]*z,b=m[4]*x+m[5]*y+m[6]*z,c=m[8]*x+m[9]*y+m[10]*z
      let min=Infinity
      for(let j=0;j<toe.count;j++){
        const d=a*toe.getX(j)+b*toe.getY(j)+c*toe.getZ(j)
        if(d<min)min=d
      }
      const lift=-(level+m[12]*x+m[13]*y+m[14]*z+min)
      if(lift>0){
        m[12]+=lift*x
        m[13]+=lift*y
        m[14]+=lift*z
      }
    }
  }
}

// The videos are of submerged birds. Retarget the smaller surface stroke
// around a fixed hip. Duckling cadence comes from surface footage. Length
// scaling for other ages and sizes is a playback choice.
export function makePaddles(model,length,phase,flight) {
  const {feet,hock,ball,paddleTip,width}=model.anchors
  if(!paddleTip||!hock||!ball)return null
  const heel=new Vector3(...hock),pad=new Vector3(...ball)
  const tip=new Vector3(...paddleTip).sub(pad)
  const tilt=Math.atan2(tip.x,-tip.y)
  const a=heel.length(),b=heel.distanceTo(pad)
  const out=.053,along=Math.sqrt(1-out*out)
  const rate=3.78*Math.sqrt(.17/length)
  const narrow=model.key==='great-crested-grebe'?.81:1
  const root=new Vector3(),target=new Vector3(),shift=new Vector3()
  const turn=new Matrix4()
  return function paddle(t,body,toes,i) {
    const sign=i?1:-1
    root.fromArray(feet)
    root.z=sign*width[0]*.334
    if(body)root.applyMatrix4(body)
    else if(flight&&model.anchors.airHead)airLeg(root,width)
    let spread,upper,lower,blade,roll
    if(flight){
      spread=.31
      upper=1.605
      lower=1.313
      blade=1.457
      roll=.072
    }else{
      const u=mod(t*rate+phase/TAU+i*.5,1)
      upper=.644+(.046-.001*readTrack(sweep,u,0,true))*3.08+.0071*readTrack(sweep,u,1,true)
      spread=.126+.843*readTrack(sweep,u,2,true)*.001
      lower=.084+.000778*readTrack(sweep,u,3,true)
      blade=.000927*readTrack(sweep,u,4,true)
      roll=.000836*readTrack(sweep,u,5,true)
    }
    // Move the digit socket along the two measured arcs, then turn the
    // toes about that socket. The hip stays put even at full extension.
    target.set(along*(-a*Math.sin(upper)-b*Math.sin(lower)),
      along*(-a*Math.cos(upper)-b*Math.cos(lower)),sign*out*(a+b)).add(root)
    toes.makeRotationZ(-blade).multiply(turn.makeRotationX(-sign*roll))
      .multiply(turn.makeRotationZ(-tilt)).scale(shift.set(1,1,narrow*spread))
    toes.setPosition(target.sub(shift.copy(pad).applyMatrix4(toes)))
  }
}
