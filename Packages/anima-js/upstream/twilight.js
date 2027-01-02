import {Matrix4,Vector2,Vector3} from 'three'
import {makeFrame,orient,offset,smooth,TAU,makeSurface,followPath} from './frame.js'
import { flightTrace, wingMotion } from './insect-flight-tracks.js'
import {canSignal} from './litter.js'
import {solver} from './joints.js'
import {readTrack} from './stride-tracks.js'

// Synchronized 120 Hz views, frames 386–409. A constrained fit to the
// mirrored wrist and tip paths on this rig. YXZ joint angles (listed
// x, y, z) in milliradians. Hold limb lengths through the folded return.
const wingBeat=[
  [-710,-242, -73,  -27, -31, -46,  195, -68, -31,  312, 225,  -5],
  [-568,-269, -58,    0,  -9, -40,  111, -48, -17,  198, 168,  -2],
  [-432,-253, -45,   36,  17, -26,   78, -32,  -7,  133, 121,  -1],
  [-297,-201, -39,   69,  58, -27,   50, -16,  -4,   93,  85,  -1],
  [-136,-115, -44,  110, 116, -61,   12,  -2, -11,   73,  63,  -1],
  [ -31, -48, -55,  141, 190, -98,   -5, -37, -26,  109,  72,  -3],
  [   1, -20, -77,  177, 318,-137,   18,-131, -52,  231, 143,  -7],
  [ -51, -26,-105,  217, 527,-173,   76,-228, -86,  435, 302, -10],
  [-187, -41,-118,  227, 799,-189,  141,-268,-118,  656, 511,  -9],
  [-347, -47, -99,  206, 990,-156,  228,-227,-122,  780, 620,  -3],
  [-489, -55, -64,  171, 990, -67,  372,-145,-102,  780, 620,   4],
  [-628,-118, -35,  117, 990, -17,  473, -69, -80,  780, 620,   8],
  [-770,-203, -20,   52, 990,  -8,  518, -27, -69,  780, 620,   8],
  [-933,-236, -26,  -16, 699,  19,  591, -31, -73,  780, 620,  -1],
  [-998,-144, -64,  -34, 270,  11,  591, -58, -75,  766, 553, -10],
  [-960,-102, -93,  -44,  45, -22,  480, -85, -69,  641, 416, -12],
  [-845,-175, -89,  -40, -31, -43,  326, -84, -50,  468, 304,  -9]
]
const batBeat=(t,phase)=>TAU*(120/16.78)*t+phase+.224*Math.sin(3.42*t)

function makeBat(model,pose) {
  const anchors=model.anchors
  const {sin,cos}=Math
  const skin=pose.skin=Array.from({length:anchors.skin},()=>new Matrix4())
  const {delta}=solver(skin),v=arr=>new Vector3().fromArray(arr)
  const arms=anchors.arms.map(a=>a.map(v)),ears=anchors.ears.map(v),head=v(anchors.head),tail=v(anchors.tail)
  const angles=new Float64Array(12)
  pose.transforms={body:new Matrix4()}
  return function bat(t,phase) {
    const beat=batBeat(t,phase),u=beat/TAU
    const glide=(0.5+0.5*sin(2.894*t+phase))**9
    const amp=1-0.764*glide
    for(let i=0;i<12;i++)angles[i]=.001*amp*readTrack(wingBeat,u-Math.floor(u),i,true)
    for(let i=0;i<2;i++) {
      const s=i*2-1,id=i?9:4
      const [a,b,c,d,ankle]=arms[i]
      delta(id,a,a,s*angles[0]+.172*pose.bank,s*angles[1],angles[2])
      delta(id+1,b,b,s*angles[3],s*angles[4],angles[5]).premultiply(skin[id])
      delta(id+2,c,c,s*angles[6],s*angles[7],angles[8]).premultiply(skin[id+1])
      delta(id+3,d,d,s*angles[9],s*angles[10],angles[11]).premultiply(skin[id+2])
      delta(id+4,ankle,ankle,-s*.068*amp*cos(beat),.12*pose.bank,.171*amp*cos(beat-1.67))
    }
    delta(14,tail,tail,0,0.304*pose.bank,0.112*amp*cos(beat-1.67))
    delta(1,head,head,-0.36*pose.bank,0.182*sin(t*3.94+phase),-0.152-0.31*pose.pitch)
    for(let i=0;i<2;i++) delta(2+i,ears[i],ears[i],0.081*cos(4.54*t+i),
      0.132*sin(t*8.14+i*2.7),0.11+0.082*sin(beat-i)).premultiply(skin[1])
    pose.state=glide>0.49?'glide':Math.abs(pose.bank)>0.26?'turn':'hawking'
    pose.action=pose.state==='glide'?'Gliding':pose.state==='turn'?'Banking':'Hunting in flight'
  }
}

function makeGnat(model,pose,midge) {
  const trace=flightTrace(model),swing=new Vector3()
  const pivots=Object.fromEntries(model.parts.map(p=>[p.part,p.pivot]))
  const m=pose.transforms=Object.fromEntries(model.parts.map(p=>[p.part,new Matrix4().setPosition(p.pivot)]))
  const temp=new Matrix4()
  return function gnat(t,phase) {
    const beat=TAU*t*(midge?8.23:9.11)+phase
    wingMotion(swing,trace,beat,false)
    for(const s of [-1,1]) {
      const side=s<0?'L':'R',wing='silkwing'+side,legs='legs'+side,plume='plume'+side
      m[wing].makeRotationX(-s*(.1+.788*swing.x)).multiply(temp.makeRotationY(s*(swing.y-.151)))
        .multiply(temp.makeRotationZ(1.19*swing.z)).setPosition(pivots[wing])
      m[legs].makeRotationZ(-0.287+0.124*Math.sin(5.683*t+s+phase)).multiply(temp.makeRotationX(s*0.072*Math.cos(4.02*t+s)))
        .setPosition(pivots[legs])
      m[plume].makeRotationY(s*0.201*Math.cos(4.12*t+phase)).multiply(temp.makeRotationZ(0.114*Math.sin(6.642*t+s)))
        .setPosition(pivots[plume])
    }
    m.abdomen.makeRotationZ((midge?0.087:0.32)+0.085*Math.cos(5.783*t+phase))
      .multiply(temp.makeRotationY(0.112*Math.sin(3.91*t))).setPosition(pivots.abdomen)
    pose.state='swarm'
    pose.action=midge?'Swarming':'Circling'
  }
}

function makeFlyingGlowWorm(model,pose) {
  const pivots=Object.fromEntries(model.parts.map(p=>[p.part,p.pivot]))
  const m=pose.transforms=Object.fromEntries(model.parts.map(p=>[p.part,new Matrix4().setPosition(p.pivot)]))
  const sides=[-1,1].map(s=>{
    const side=s<0?'L':'R'
    return {s,wing:'silkwing'+side,cover:'elytron'+side,legs:'legs'+side}
  })
  const tmp=new Matrix4(),extent=new Vector3(),delta=pivots.lantern.clone().sub(pivots.abdomen)
  return function signal(t,phase,input) {
    const {sin,cos}=Math
    // Slow the membrane stroke for inspection. The covers have their own
    // hinges and barely move while the flexible wings reverse direction.
    const beat=TAU*7.46*t+phase+.347*sin(3.43*t+phase)
    const stroke=sin(beat-.093*cos(beat)),fold=cos(beat)
    const open=pose.flight=input.wingOpen??1
    const coverLift=smooth(.03,.61,open),unfold=smooth(.22,.91,open)
    for(const {s,wing,cover,legs} of sides) {
      m[cover].makeRotationZ((-.658-.036*sin(t*4.31+phase+s))*coverLift)
        .multiply(tmp.makeRotationY(s*(.313+.021*stroke)*coverLift)).setPosition(pivots[cover])
      m[wing].makeRotationX((-s*(.093+.865*stroke)-.21*pose.bank)*unfold)
        .multiply(tmp.makeRotationY(s*(-1.056+(1.453+.226*fold)*unfold)))
        .multiply(tmp.makeRotationZ((.562*fold-.089*stroke)*unfold))
        .scale(extent.setScalar(.024+.976*unfold)).setPosition(pivots[wing])
      m[legs].makeRotationZ(.074+.111*cos(3.48*t+s+phase))
        .multiply(tmp.makeRotationX(s*.079*sin(3.32*t+phase))).setPosition(pivots[legs])
    }
    const raise=(.221+.081*sin(2.42*t+phase))*open
    m.abdomen.makeRotationZ(raise).multiply(tmp.makeRotationY(.066*sin(t*2.7+phase))).setPosition(pivots.abdomen)
    // A mostly continuous glow with two short, uneven interruptions.
    const cycle=t*.44+phase/TAU+.021*sin(t*2.3+phase)
    const u=cycle-Math.floor(cycle)
    const dark=smooth(.192,.225,u)*(1-smooth(.249,.282,u))+
      smooth(.779,.81,u)*(1-smooth(.825,.851,u))
    pose.glow=canSignal(input)&&open>.4?(.949+.045*sin(t*2.1+phase))*(1-dark):0
    const light=.024+.976*pose.glow
    m.lantern.makeScale(light,light,light).setPosition(delta).premultiply(m.abdomen)
    pose.state='signal'
    pose.action=open<.4?'Resting':pose.glow>.12?'Signalling in flight':'Searching in flight'
  }
}

export function makeTwilight({model,water,ground,phase=0,path}={}) {
  const surface=ground??water??makeSurface()
  const bat=model.key==='common-pipistrelle',midge=model.key==='common-midge'
  const beetle=model.key==='lesser-glow-worm'
  const pose=Object.assign(makeFrame(),{phase,flight:1,pitch:0,bank:0})
  const animate=bat?makeBat(model,pose):beetle?makeFlyingGlowWorm(model,pose):makeGnat(model,pose,midge)
  const here=new Vector2(),before=here.clone(),after=here.clone(),front=new Vector3()
  const centre=makeFrame(),frame=makeFrame()
  function curve(t,out) {
    if(path) {followPath(path,t,out);return}
    if(beetle){
      const a=phase+t*1.737+.085*Math.sin(2.62*t+phase)
      out.set(.221*Math.sin(a),.193*Math.cos(a)+.019*Math.sin(a*2.38))
      return
    }
    const a=phase+t*(bat?1.54:1.04)
    const r=bat?0.843:0.026
    out.set(r*Math.sin(a),r*(0.48*Math.sin(a*2+0.51)+0.152*Math.sin(a*2.62)))
  }
  return function sample(input) {
    const t=input.seconds
    curve(t,here);curve(t-0.008,before);curve(t+0.008,after)
    surface.sample(here.x,here.y,t,centre)
    // Keep lens-scale soil roughness out of aerial steering.
    if(!surface.center&&surface.frame) orient(frame,surface.frame.up,surface.frame.forward)
    else orient(frame,centre.up,centre.forward)
    const rise=beetle?.129+.027*Math.sin(1.54*t+phase)+.0039*Math.sin(6.11*t):bat?0.816+0.113*Math.sin(t*3.481+phase)+.0037*Math.cos(batBeat(t,phase)-1.41):
      0.082+0.0059*Math.sin(3.453*t+phase)+0.0012*Math.sin(6.142*t)
    front.copy(frame.forward).multiplyScalar(after.x-before.x).addScaledVector(frame.across,after.y-before.y)
    orient(pose,frame.up,front)
    frame.position.copy(centre.position)
    offset(pose.position,frame,0,rise,0)
    pose.seconds=t
    pose.pitch=input.pitch??(beetle?.087+.102*Math.cos(1.54*t+phase):bat?.187*Math.cos(3.481*t+phase):.07+.219*Math.sin(2.262*t+phase))
    pose.bank=input.bank??(beetle?.156+.083*Math.sin(2.96*t+phase):bat?.48*Math.sin(1.54*t+phase+.36):.18*Math.sin(t*3.827+phase))
    animate(t,phase,input)
    return pose
  }
}
