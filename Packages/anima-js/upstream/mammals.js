import {Matrix4,Vector3} from 'three'
import {clamp,makeFrame,makeSurface,mod,offset,smooth,TAU} from './frame.js'
import {greater,solver} from './joints.js'
import {footfall} from './footfall.js'
import {readTrack} from './stride-tracks.js'
import {smallMeasures} from './wildlife-gaits.js'
import {mouseBound,mouseTread} from './rodent-tracks.js'
import {sampleBurrowTrack} from './burrow-tracks.js'

const {sin,cos,max,exp,round,sqrt,tanh}=Math
const vec=v=>new Vector3().fromArray(v)

// A compact, symmetric fit in millimetres. Phase zero is the forward
// extreme of the ankle, just before toe contact. Columns are ankle XYZ
// and knee XYZ relative to the pelvis (Z positive outwards). See
// docs/motion.md for the OIST baseline, exclusions and retargeting.
const mouse=[
  [8.36,.41,-1.07, 1.42,2.1,1.05],
  [5.48,-1.63,2.25, .48,.31,1.21],
  [-.57,-2.36,2.87, -.98,-1.96,.81],
  [-4.47,-1.07,1.64, -1.61,-2.01,.26],
  [-4.98,.12,-.36, -1.49,-.99,-.29],
  [-4.67,.76,-1.57, -1.07,-.57,-.81],
  [-4.09,1.11,-2.01, -.68,-.21,-1.12],
  [-2.46,1.17,-1.51, .53,-.01,-.87],
  [.94,.83,-1.29, 1.67,.97,-.53],
  [6.11,.54,-.74, 2.01,2.22,.47]
]

// Ball and hock angles fitted together with the plantar contact fixed.
// Adjacent pairs are the walking and scurrying solutions in radians.
const rockerFit=[
  [.147,.628,.083,.623],
  [.043,.715,0,.781],
  [0,.769,0,.915],
  [0,.829,0,1.09],
  [0,.938,.051,1.275],
  [.015,1.091,.161,1.465],
  [.062,1.272,.305,1.674],
  [.134,1.477,.467,1.917],
  [.222,1.705,.658,2.195],
  [.329,1.952,.905,2.477],
  [.469,2.211,1.217,2.704],
  [.658,2.465,1.491,2.827],
  [.901,2.683,1.571,2.9],
  [1.186,2.825,1.508,2.93],
  [1.437,2.873,1.288,2.93],
  [1.399,2.913,.944,2.871],
  [1.115,2.913,.533,2.617],
  [.681,2.735,.177,2.191],
  [.241,2.326,0,1.724],
  [0,1.822,0,1.301],
  [0,1.361,.096,.944],
  [.085,.995,.195,.681],
  [.186,.733,.23,.54],
  [.217,.608,.184,.522]
]

const pivot=new Vector3(),swingMatrix=new Matrix4()
const transformed=new Vector3()
// The carrier may move and turn after the prey was sampled. Refresh
// the published toe positions from the final suspended skeleton.
export function suspendedPaws(pose,model) {
  const scale=pose.scale??1,forward=scale*(pose.aspect??1)
  const {legs,toe}=model.anchors
  for(let i=0;i<4;i++){
    const p=pose.paws[i],joint=pose.skin[21+4*i]
    p.planted=p.toeDown=false
    p.up.copy(pose.up)
    const d=legs[i][3]
    transformed.set(d[0],model.foot,d[2]).applyMatrix4(joint)
    offset(p.position,pose,transformed.x*forward,transformed.y*scale,transformed.z*scale)
    transformed.fromArray(legs[i][4])
    if(toe!=null){transformed.x+=toe;transformed.y=model.foot}
    transformed.applyMatrix4(joint)
    offset(p.toe,pose,transformed.x*forward,transformed.y*scale,transformed.z*scale)
  }
  return pose
}
// Apply the same passive rotation to adjacent links, preserving their
// common joint when the grip on the scruff takes the animal's weight.
export function suspendSmall(pose,model,amount,swing=0){
  const {skin}=pose,{legs,head,tail}=model.anchors
  for(let i=0;i<6;i++) {
    const j=i<4?18+4*i:i===4?4:10
    pivot.fromArray(i<4?legs[i][0]:i===4?head:tail).applyMatrix4(skin[j])
    const a=amount*(i<2?.236:i<4?-.318:i===4?-.189:.621)+.42*swing
    swingMatrix.makeRotationZ(a)
    const c=1-cos(a),s=sin(a)
    swingMatrix.setPosition(c*pivot.x+s*pivot.y,c*pivot.y-s*pivot.x,0)
    for(let k=j;k<(i<4?j+4:i===4?10:18);k++)skin[k].premultiply(swingMatrix)
  }
  return suspendedPaws(pose,model)
}

export function makeMammal({model,ground=makeSurface(),path,activity='walk',phase=0}={}) {
  const key=model?.key,measures=smallMeasures[key],a=model?.anchors
  if(!measures||!Number.isFinite(phase)||typeof ground?.sample!=='function')
    throw new TypeError('Expected a supported mammal, finite phase and sampled ground')
  if(path!=null&&typeof path!=='function')throw new TypeError('Expected path(seconds, outVector2)')
  if(a?.skin!==34||a.legs?.length!==4)throw new TypeError('Expected an articulated small mammal pack')
  const mole=key==='european-mole',shrew=key==='common-shrew',dormouse=key==='edible-dormouse'
  const vole=key==='common-vole',specific=mole?.38:dormouse?.81:vole?.78:shrew?.89:1
  const mouseKey=key==='wood-mouse',grounded=vole||shrew||mole
  const hips=vec(a.hips),chest=vec(a.chest),neck=vec(a.neck),head=vec(a.head)
  const spine=hips.clone().lerp(chest,.5)
  const brush=a.brush.map(vec),ears=a.ears.map(vec),eyes=a.eyes.map(vec)
  const legs=a.legs.map(l=>l.map(vec)),nose=vec(a.nose)
  const skin=Array.from({length:34},()=>new Matrix4())
  const paws=legs.map(()=>({position:new Vector3(),toe:new Vector3(),up:new Vector3(),planted:true}))
  const pose=Object.assign(makeFrame(),{phase,skin,transforms:{body:new Matrix4()},paws,rise:0})
  const pathFeet=footfall(ground,path,phase)
  const {delta,shaft,hock,elbow,extend}=solver(skin)
  const inward=new Matrix4(),posture={},pawStroke={},bodyLength=chest.x-hips.x
  const muzzleLength=nose.distanceTo(head),muzzleTilt=Math.atan2(nose.y-head.y,nose.x-head.x)
  const A=new Vector3(),B=new Vector3(),C=new Vector3(),D=new Vector3()
  const q=new Vector3(),hip=new Vector3(),rib=new Vector3(),skull=new Vector3(),mark=new Vector3()
  const u=new Vector3(),size=new Vector3(),tip=new Vector3(),trail=makeFrame()
  const H=-model.foot,mm=.001*a.scale
  const [length,step,foreDuty,hindDuty,lag,dash]=measures

  return frame=>{
    const t=frame?.seconds
    if(!Number.isFinite(t))throw new TypeError('Expected finite elapsed seconds')
    const action=frame.state==='resting'||frame.action==='Resting'?'idle':frame.gait||activity||'walk'
    const run=action==='run',dig=mole&&action==='dig',alert=action==='alert',feed=action==='forage'
    const climbStrength=dormouse?clamp(frame.climbing??(frame.onTrunk?1:0)):0
    const sourceTrack=feed||dig?sampleBurrowTrack(key,action,frame.actionTime??t,phase,posture):
      climbStrength?sampleBurrowTrack(key,'climb',frame.actionTime??t,phase,posture):null
    const travel=run||action==='walk',dist=run?dash:length
    const base=mouseKey&&run?.101:step*(run?.648:1),duration=frame.strideSeconds??(path?base:16/round(16/base))
    const speed=travel?dist/duration:0,laps=max(1,round(speed*16/(TAU*(dormouse?.244:.159))))
    const pace=pathFeet.start(pose,frame,t,duration,travel?dist:0,travel?speed*16/(TAU*laps):1)
    const active=travel?clamp(frame.strideWeight??(path?smooth(.0002,.024,pace):1)):0
    const unit=mod(frame.stridePhase??t/duration+phase/TAU,1),beat=TAU*unit
    const stir=sin(t*(shrew?13.49:6.14)+phase),breath=sin((mole?5.53:9.51)*t+phase)
    const half=mouseKey&&run?active:0,wander=mouseKey&&!run?active:0
    const hop=run?(grounded?.008:half?.015:.039)*specific*H*active*(1-cos(beat*2)):0
    const sway=wander?-13.72*mouseTread(unit,3)*wander:active*specific*(half?.22:1)*sin(beat-.46)
    const wave=half?0:active*sin(beat*2-1.42)
    const work=dig&&sourceTrack?sourceTrack.work:0
    const sniff=(1-active)*(.56+.44*sin(3.21*t+phase))
    const lift=H*((mole?.007:shrew?-.076:vole?-.047:-.019)*active+.026*wave+.012*breath)+
      (half?bodyLength*mouseBound(unit,2)*half:0)
    pose.position.addScaledVector(pose.up,H+lift+hop)
    pose.rise=hop
    pose.seconds=t
    pose.state=dig?'digging':alert?'listening':feed?'foraging':!active?'resting':run?'scurrying':'walking'
    pose.action=dig?'Digging':alert?'Listening':feed?'Foraging':!active?'Resting':run?'Scurrying':'Walking'
    const foragePitch=feed?(sourceTrack?.bodyPitch??(mole||shrew?-.024:-.046)):0
    const climbPitch=climbStrength*(sourceTrack?.bodyPitch??0)
    // The projected back angle can include the slope of a leaf bank.
    // Preserve the dip without forcing the shoulder below its planted hand.
    const lean=foragePitch<0?.152*tanh(foragePitch/.152):foragePitch
    const pitch=(alert?.132:lean)+climbPitch+.017*wave+.012*work+
      (half?.79*mouseBound(unit,1)*half:0)
    hip.copy(hips);rib.copy(chest)
    hip.y+=H*(.047*wave-.037*sniff)
    rib.y+=H*(-.042*wave+.019*breath+.049*sniff-.063*work+(mole&&feed?.048:0))+sin(pitch)*bodyLength
    rib.x-=(1-cos(pitch))*bodyLength
    const flexion=half?.768*mouseBound(unit,0)*half:0
    rib.x+=bodyLength*flexion*.5
    hip.x-=bodyLength*flexion*.5
    hip.z=-H*.101*sway
    rib.z=H*.063*sway
    delta(0,hips,hip,.047*sway,-.068*sway,pitch*.453)
    q.copy(hip).lerp(rib,.5)
    if(half)q.y+=half*bodyLength*mouseBound(unit,3)
    delta(1,spine,q,0,-.044*sway,pitch,
      size.set(1+flexion,1+.019*breath,1+.022*breath))
    delta(2,chest,rib,-.038*sway,.069*sway,pitch)
    const listen=alert?.117:0,search=sin(t*3.48+phase)+.354*sin(t*5.36+.946)
    const turn=(.047+.116*sniff+listen)*search+.027*sway+
      (wander?mouseTread(unit,2)*wander:0)
    const sourceHeadWeight=feed?1:climbStrength
    let nod=pitch+listen-(sourceTrack?0:(shrew||mole?.041:.096))*feed+
      (sourceTrack?.headPitch??0)*sourceHeadWeight+.061*sniff+(shrew?.055:.032)*stir-.041*work
    skull.copy(head).applyMatrix4(skin[2])
    if(half)skull.y+=bodyLength*mouseBound(unit,4)*half
    if(wander){
      skull.x-=bodyLength*mouseTread(unit,1)*wander
      skull.z-=bodyLength*mouseTread(unit,0)*wander
    }
    skull.y+=H*(.021*sniff+.013*wave-(shrew||mole?.073:.109)*feed)
    if(feed){
      const c=cos(pose.heading),s=sin(pose.heading)
      const reach=muzzleLength*cos(nod+muzzleTilt)
      const x=skull.x+reach*cos(turn),z=skull.z-reach*sin(turn)
      ground.sample(pose.uv.x+c*x-s*z,pose.uv.y+s*x+c*z,t,trail)
      const floor=q.subVectors(trail.position,pose.position).dot(pose.up)+H*(shrew?.089:mole?.168:.142)
      const limit=Math.asin(clamp((floor-skull.y)/muzzleLength,-.98,.98))-muzzleTilt
      nod=greater(nod,limit,.09)
    }
    delta(3,neck,q.copy(neck).applyMatrix4(skin[2]),0,turn*.56,nod*.571)
    delta(4,head,skull,.034*stir,turn,nod)
    for(let i=0;i<2;i++){
      const twitch=exp(-((mod(t+phase+i*.113,2.84)-1.12)**2)*208)*sin(38.45*t)
      const blink=1-.961*exp(-((mod(t+phase+i*.003,3.719)-.647)**2)*1546)
      const side=i?1:-1
      delta(5+i,ears[i],ears[i],side*(.131*sniff+.184*twitch),side*(.284*twitch+.511*listen),.078*stir)
        .premultiply(skin[4])
      delta(7+i,eyes[i],eyes[i],0,0,0,size.set(1,blink,1)).premultiply(skin[4])
    }
    delta(9,nose,q.copy(nose).addScaledVector(size.set(.18,.244,.065),mm*sin(46.234*t)),0,0,.048*stir)
      .premultiply(skin[4])

    for(let i=0;i<4;i++){
      const front=i<2,side=i%2?1:-1,hand=front&&mole
      const [a,b,c,d,e]=legs[i],joint=18+4*i,paw=paws[i]
      // The half-bound staggers the hands and gathers the feet. The
      // measured shrew and vole trials always retain ground support.
      const duty=!run?(front?foreDuty:hindDuty):mouseKey?.38:grounded?
        (front?.478:.528):front?.389:.423
      const phaseOffset=run&&mouseKey?(front?(i?.223:0):.546):
        (side>0?.5:0)+(front?0:run?(grounded?.424:.477):lag)
      const b0=mod(unit-phaseOffset,1)
      const markerPhase=mod(b0+.026,1)
      const air=clamp((b0-duty)/(1-duty)),arc=sin(air*Math.PI)**2
      const digging=hand&&dig
      const stroke=digging?sampleBurrowTrack(key,'dig',frame.actionTime??t,
        phase+(side>0?Math.PI:0),pawStroke):null
      const pull=stroke?.paw??0
      const height=active*arc*(run?(mouseKey?8.23:grounded?4.07:5.76):hand?2.75:front?3.57:4.28)*mm+pull*mm*7
      const toeOut=side*mm*((front?.922:1.886)*arc*active+8.78*pull)
      let reach=e.x+mm*(digging?6.43-12.86*pull:front?.806:-.46)
      const gather=feed&&front&&vole?clamp(sourceTrack.entry*(1.1-.04*i)):0
      if(feed&&front&&!vole&&sourceTrack?.pawForward!=null){
        A.copy(a).applyMatrix4(skin[2])
        reach+=(A.x+sourceTrack.pawForward*bodyLength-reach)*sourceTrack.entry
      }
      const station=front?reach-active*H*(hand?.018:.063):reach+active*(a.x+(run?2.437:1.55)*mm-reach)
      const shift=!front&&run?-.052*arc:0
      pathFeet.place(paw,station,e.z,b0,duty,height,active,toeOut,smooth(duty,1,b0)+shift)
      const rocker=smooth(duty*.486,duty+.037,b0)*(1-smooth(.05,.81,air))
      const turn=run?.423:.559
      const clock=b0<duty?turn*b0/duty:turn+(1-turn)*air
      const roll=-active*(front?(hand?.293:.586)*(rocker+.289*arc):max(0,readTrack(rockerFit,clock,run?2:0,true)))-.277*pull+.586*gather
      pathFeet.roll(skin[joint+3],e,roll)
      D.copy(d).applyMatrix4(skin[joint+3])
      if(gather){
        // The feeding vole sits low. Keep the forefeet together under
        // the snout instead of stretching both forearms to the ground.
        const arc=4*gather*(1-gather)
        A.copy(a).applyMatrix4(skin[2])
        mark.copy(nose).applyMatrix4(skin[4])
        mark.x-=bodyLength*.043
        mark.y-=bodyLength*.083
        mark.z+=side*bodyLength*.113
        mark.x+=.125*(A.x+bodyLength*sourceTrack.pawForward-mark.x)
        mark.y+=.07*(A.y-bodyLength*sourceTrack.pawNormal-mark.y)
        skin[joint+3].multiply(inward.makeRotationY(side*gather*.847))
        q.copy(d).applyMatrix4(skin[joint+3]).sub(D)
        skin[joint+3].setPosition(u.setFromMatrixPosition(skin[joint+3]).sub(q))
        q.copy(e).applyMatrix4(skin[joint+3])
        mark.sub(q).multiplyScalar(gather)
        mark.x+=bodyLength*.059*arc
        mark.y+=bodyLength*.061*arc
        D.add(mark)
        q.setFromMatrixPosition(skin[joint+3]).add(mark)
        skin[joint+3].setPosition(q)
        q.copy(e).applyMatrix4(skin[joint+3])
        offset(paw.toe,pose,q.x,q.y,q.z)
        paw.toeDown=false
        paw.up.lerp(pose.up,gather).normalize()
      }
      q.set(d.x,model.foot,d.z).applyMatrix4(skin[joint+3])
      offset(paw.position,pose,q.x,q.y,q.z)
      paw.planted=paw.toeDown&&Math.abs(roll)<1e-7&&!digging
      const shoulder=front?skin[2]:skin[0]
      A.copy(a).applyMatrix4(shoulder)
      A.x+=active*mm*(front?3.6:1.24)*cos(TAU*(b0+.019))
      if(!front&&!mole)A.x+=active*H*.062*cos(TAU*b0)
      A.z+=side*pull*mm*2.7
      // Target the measured ankle in the moving pelvis, then constrain
      // its reach against the planted metatarsal. This keeps the toes
      // stationary without forcing the hock to translate with them.
      const power=active*mm*specific*(run?1.26:1)
      C.copy(c).applyMatrix4(shoulder)
      if(front){
        C.x+=power*6.79*cos(TAU*(b0+.033))
        C.y+=power*(3.46*arc-.86*sin(TAU*b0))
        C.z+=side*power*(.77+1.079*arc)
      } else {
        C.x+=power*readTrack(mouse,markerPhase,0,true)
        C.y+=power*readTrack(mouse,markerPhase,1,true)
        C.z+=side*power*readTrack(mouse,markerPhase,2,true)
      }
      const span=c.distanceTo(d)
      u.subVectors(C,D)
      // A soft reach limit preserves a continuous ankle velocity through
      // vertical, even on a short stride or a raised toe at push-off.
      const bend=u.y/span-(hand?.093:.378)
      u.y=span*((hand?.093:.378)+.5*(bend+sqrt(bend*bend+.137)))
      if(!front&&active){
        const angle=readTrack(rockerFit,clock,run?3:1,true)
        const z=clamp(u.z,-.46*span,.46*span)
        const flat=sqrt(span*span-z*z)
        u.set(-cos(angle)*flat,sin(angle)*flat,z)
        u.add(D).lerp(C,.352)
        C.lerp(u,active)
        C.y+=.422*power*readTrack(mouse,markerPhase,1,true)
      } else C.copy(D).addScaledVector(u.normalize(),span)
      mark.copy(b).applyMatrix4(shoulder)
      if(!front){
        mark.x+=power*readTrack(mouse,markerPhase,3,true)
        mark.y+=power*readTrack(mouse,markerPhase,4,true)
        mark.z+=side*power*readTrack(mouse,markerPhase,5,true)
      } else {
        mark.x+=power*3.1*cos(TAU*(b0+.16))
        mark.y+=power*2.54*arc
      }
      if(front){
        u.subVectors(C,D).setLength(span)
        if(gather)u.lerp(q.set(-.756,.315,side*.557).multiplyScalar(span),gather).setLength(span)
        C.copy(D).add(u)
        extend(A,C,D,a.distanceTo(b)+b.distanceTo(c),span)
        elbow(a,b,c,A,C,B,true,side,.69,false,true,gather,mark,.49*active)
      }else{
        const aim=Math.atan2(C.x-D.x,Math.max(span*.068,C.y-D.y))
        if(wander){
          // The tracked ankle moves across the pelvis. A planar hock
          // discards that axis and puts too much lift in the swing.
          // Keep the 3D rocker target, with the toe as the fixed pivot.
          u.copy(C)
          u.z=c.z+hip.z-hips.z+side*power*readTrack(mouse,markerPhase,2,true)
          u.sub(D).setLength(span)
        }
        if(wander<1)hock(a,b,c,d,A,C,D,aim,active*.34)
        if(wander){
          C.lerp(u.add(D),wander).sub(D).setLength(span).add(D)
          extend(A,C,D,a.distanceTo(b)+b.distanceTo(c),span)
        }
        elbow(a,b,c,A,C,B,false,side,.41,false,true,0,mark,.73)
      }
      shaft(joint,a,b,A,B)
      shaft(joint+1,b,c,B,C)
      shaft(joint+2,c,d,C,D)
    }
    // A slight phase delay down the vertebrae lets the tip trail a
    // change of pace. Only a low, unplumed tail needs surface samples.
    tip.copy(brush[0]).applyMatrix4(skin[0])
    for(let i=0;i<8;i++){
      const f=(i+1)/8,p=brush[i],end=brush[i+1]
      q.subVectors(end,p)
      const bend=(wander?mouseTread(mod(unit-.16*f,1),4)*wander:.117*active*sin(beat-.52*i))+(.079+sniff*.127)*sin(t*3.11+phase-.42*i)
      u.set(cos(bend)*q.x-sin(bend)*q.z,q.y,cos(bend)*q.z+sin(bend)*q.x)
      u.y+=mm*f*(dormouse?1.831:.482)*sin(3.42*t-.614*i)
      u.add(tip)
      if(!dormouse&&!mole&&u.y<-.46*H){
        const c=cos(pose.heading),s=sin(pose.heading)
        ground.sample(pose.uv.x+c*u.x-s*u.z,pose.uv.y+s*u.x+c*u.z,t,trail)
        const floor=q.subVectors(trail.position,pose.position).dot(pose.up)+mm*(2.52-1.32*f)
        u.y=max(floor,u.y)
      }
      shaft(10+i,p,end,tip,u)
      tip.copy(u)
    }
    return pose
  }
}
