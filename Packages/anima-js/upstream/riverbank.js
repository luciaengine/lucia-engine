import { Matrix4, Vector3 } from 'three'
import { solver } from './joints.js'
import { clamp, makeFrame, makeSurface, mod, offset, smooth, TAU } from './frame.js'
import {footfall} from './footfall.js'
import {bankMeasures} from './wildlife-gaits.js'
import {sampleBurrowTrack} from './burrow-tracks.js'
import {cavyChew,cavyStep,mouseReach,mouseStart,ratStep,swimmingCrest} from './meadow-tracks.js'
import {ratArm,mouseBound,mouseTread} from './rodent-tracks.js'

const swimmers = Object.freeze(['eurasian-beaver', 'coypu', 'muskrat', 'water-vole'])
const burrowers = Object.freeze(['alpine-marmot', 'european-hamster', 'european-ground-squirrel',
  'house-mouse','brown-rat','black-rat','guinea-pig'])
const actions = Object.freeze({
  swim: Object.freeze(['swim', 'walk', 'forage', 'idle', 'alert']),
  land: Object.freeze(['walk', 'forage', 'alert', 'run', 'idle']),
})
// Support fractions, swing lift, then limb phases. On the faster
// crossing the diagonal pair releases before the other touches down.
const walk=[.627,.659,.034,0,.5,.741,.241]
const run=[.382,.391,.036,0,.5,.538,.038]
// Rat manus on the ground through 64% of the XROMM cycle.
// Keep diagonal couplets as speed increases into a running trot.
const ratWalk=[.64,.662,.043,0,.5,.571,.071]
const ratRun=[.372,.398,.057,0,.5,.537,.037]
// The ground camera resolves diagonal prints. At a full bound both
// pairs touch down together and flight follows the rear push.
const mouseWalk=[.518,.621,.046,0,.466,.491,.992]
const mouseRun=[.349,.349,.089,0,0,.644,.644]
// The surface swimmers propel themselves with alternate hind-foot sweeps.
// The beaver timing is the back-sway period. The muskrat's tail wave
// travels independently of the faster foot cycle (Fish, 1982).
const waterPeriod={'eurasian-beaver':1/.44,muskrat:1/2.5,coypu:.668,'water-vole':.665}
const { sin, cos, max, PI } = Math
const v = point => new Vector3().fromArray(point)
const bell = (a, b, t) => sin(Math.PI * clamp((t - a) / (b - a))) ** 2
const pulse = (period, start, duration, time) => bell(0, duration, mod(time - start, period))

export function bankGaits(key) {
  if (!swimmers.includes(key) && !burrowers.includes(key))
    throw new RangeError('Unknown riverbank mammal ' + String(key))
  return swimmers.includes(key) ? actions.swim : actions.land
}

export function makeBankMammal({
  model, ground = makeSurface(), water = ground, path,
  activity = swimmers.includes(model?.key) ? 'swim' : 'walk', phase = 0,
} = {}) {
  const key = model?.key
  if (!model?.anchors?.legs || model.anchors.legs.length !== 4 ||
    !bankKey(key) || !Number.isFinite(phase)) {
    throw new TypeError('Expected a riverbank mammal model and a finite phase')
  }
  const actionsForKey = bankGaits(key), aquatic = swimmers.includes(key)
  const mouse=key==='house-mouse',cavy=key==='guinea-pig',longTail=mouse||key==='brown-rat'||key==='black-rat'
  const cadence=mouse?39:longTail?26:cavy?22:0
  const rat=longTail&&!mouse
  // A rat's trailing tail contributes to framing, not to the leverage
  // of its limbs or to the size of each vertical body movement.
  const { anchors } = model, span = anchors.scale-(longTail?anchors.tailLength:0)
  const hips = v(anchors.hips), chest = v(anchors.chest), neck = v(anchors.neck)
  const head = v(anchors.head), ears = anchors.ears.map(v), eyes = anchors.eyes.map(v)
  const jaw = v(anchors.jaw), tail = v(anchors.tail), chin=v(anchors.chin??anchors.jaw), legs = anchors.legs.map(row => row.map(v))
  const tailPoints = (anchors.tailPoints?.length === 9 ? anchors.tailPoints.map(v) :
    Array.from({ length: 9 }, (_, i) => tail.clone().add(new Vector3(-anchors.tailLength * i / 8, 0, 0))))
  const half = hips.clone().lerp(chest, 0.48)
  const skin = Array.from({ length: 34 }, () => new Matrix4())
  const { delta, segment, elbow, extend, hock } = solver(skin)
  const paws = legs.map(() => ({ position: new Vector3(), toe:new Vector3(), up:new Vector3(), planted:true }))
  const pose = Object.assign(makeFrame(), {
    phase, skin, transforms: { body: new Matrix4() }, paws,
    rise: 0, flight: 0, heading: phase, gait: activity,
  })

  const hip = new Vector3(), rib = new Vector3(), mid = new Vector3()
  const skull = new Vector3(), scruff = new Vector3(), size = new Vector3()
  const A = new Vector3(), B = new Vector3(), C = new Vector3(), D = new Vector3()
  const world=new Vector3(),target=new Vector3(),tip=new Vector3(),eyeTarget=new Vector3()
  const tailA=new Vector3(),tailB=new Vector3()
  const vertical=new Vector3(0,1,0),lateral=new Vector3(0,0,1)
  const land=footfall(ground,path,phase,true),pool=aquatic?footfall(water,path,phase):null
  const heel=legs.map(leg=>leg[3].clone().setY(model.foot))
  const toes=legs.map(leg=>leg[4].clone().setY(model.foot).add(new Vector3(anchors.toe,0,0)))
  const measures=bankMeasures[key],paddleHeight=key==='eurasian-beaver'?-model.foot*.085:0
  const inward=new Matrix4(),trackedPosture={},sitToEat=key==='alpine-marmot'||key==='european-ground-squirrel'

  return function sample(frame = {}) {
    const time = frame.seconds
    if (!Number.isFinite(time)) throw new RangeError('Expected a finite sample time')
    let mode = frame.gait ?? activity
    if (!actionsForKey.includes(mode)) mode = 'idle'
    const swimming=mode==='swim'||aquatic&&!!frame.afloat,fast=mode==='run'
    const gait=mode==='walk'?(rat?ratWalk:mouse?mouseWalk:walk):
      fast?(rat?ratRun:mouse?mouseRun:run):null
    const baseTime=swimming?waterPeriod[key]:fast&&mouse?.095:fast&&cavy?.32:measures[1]*(fast?.62:1)
    const period=path||swimming?frame.strideSeconds??baseTime:16/Math.round(16/baseTime)
    const distance=fast||swimming?measures[2]:gait?measures[0]:0
    const length=distance*16/period
    const laps=max(1,Math.round(length/(TAU*span*(swimming?1.061:1.468))))
    const radius=distance?length/(TAU*laps):1
    const step=swimming?pool:land
    const pace=step.start(pose,frame,time,period,distance,radius)
    const here=pose.uv,c=cos(pose.heading),s=sin(pose.heading),surface=swimming?water:ground
    const weight=distance?clamp(frame.strideWeight??1)*(path?smooth(.0002,span*.039,pace):1):0
    const cycleAt=frame.stridePhase??time/period+phase/TAU
    const beat=TAU*cycleAt,swimBeat=beat+.114*(1-weight)*sin(time*2.39+phase)
    const breathing = span * 0.0025 * sin(time * (mode === 'idle' ? 1.5 : 2.6) + phase)
    const forage = mode === 'forage' ? 1 : 0
    const sourceTrack=forage?sampleBurrowTrack(key,'forage',frame.actionTime??time,phase,trackedPosture):null
    const alert = mode === 'alert' ? 1 : 0
    const resting = mode === 'idle' ? 1 : 0
    const locomotion = mode === 'run' ? weight : 0
    const cyclePhase = mod(cycleAt, 1)
    const tracked=(rat||cavy)&&gait?weight:0
    const bounding=mouse&&fast?weight:0,treading=mouse&&mode==='walk'?weight:0
    const recoil=mouse&&fast?frame.actionTime??time:-1
    const torso=cavy?cavyStep:ratStep
    const stretch=tracked?torso(cyclePhase,cavy?2:3)*(cavy?.364:.417)*tracked:
      bounding?.871*mouseBound(cyclePhase,0)*bounding:0
    const nod=rat&&tracked?ratStep(cyclePhase,2)*.581*tracked:
      recoil>=0?mouseStart(recoil,1)*.34*weight:0
    const sniffAt=mouse&&alert?Math.max(0,frame.actionTime??mod(time,8)):0
    const pull=sniffAt?mouseReach(sniffAt,0):0
    const reach=sniffAt?mouseReach(sniffAt,1):0
    const mouth=cavy&&forage?mod(time*22/16+phase/TAU,1):0
    const flight=fast?(mouse?bell(.705,1,cyclePhase):
      bell(rat?.372:.382,rat?.463:.462,mod(cyclePhase,.5)))*weight:0
    const rise=span*(bounding?.0076:.0046)*flight
    const bodySink = span * (.004 * forage + .008 * resting) + (rat&&gait?-model.foot*(fast?.047:.079)*weight:0) +
      (mouse&&gait?-model.foot*(fast?.033:.046)*weight:0)
    const lookDown = clamp(frame.lookDown ?? (sourceTrack?0:forage ? 0.76 : resting ? 0.13 : 0))
    const scan = 0.12 * sin(time * 1.28 + phase) + 0.072 * sin(time * 0.69 - 0.4)
    const lookYaw = frame.lookYaw ?? (treading?mouseTread(cyclePhase,2)*treading+scan*.19:
      scan*(1-alert*.68-resting*.5-.86*bounding))
    // The beaver study resolves the silhouette above water. Keep that
    // crest independent of the submerged hind-foot sweeps.
    const surfacePhase=swimming?mod(time*.125+phase/TAU,1):0
    const headWave=swimming?swimmingCrest(surfacePhase,0):0
    const waterBob=swimming?swimmingCrest(surfacePhase,1):0
    const noseBob=swimming?swimmingCrest(surfacePhase,2):0
    const swimBob=swimming?span*(.198*waterBob+.002*sin(swimBeat))*weight+breathing:0
    const stance = key==='alpine-marmot'?1.143:key==='european-ground-squirrel'?1.234:key==='european-hamster'?.832:
      mouse?1.086:longTail?.924:0
    const upright = alert*stance+(sourceTrack?.upright??0)+2.94*reach-.783*pull
    const waterline = key==='eurasian-beaver'?-.022:key==='muskrat'?-.023:key==='coypu'?-.014:-.026
    const height=swimming?span*waterline+swimBob:
      -model.foot-bodySink+breathing+span*(bounding?mouseBound(cyclePhase,2)*bounding:.004*cos(beat*2)*weight)+rise
      +(tracked?torso(cyclePhase,1)*span*.534*tracked:0)
    pose.position.addScaledVector(pose.up,height)
    pose.seconds=time
    pose.gait=mode
    pose.rise=rise
    pose.flight=flight
    pose.state=mode==='swim'?'swimming':mode==='forage'?'foraging':mode==='alert'?'watching':
      mode==='run'?'running':mode==='walk'?'walking':'idle'
    pose.action=({swimming:'Swimming',foraging:'Foraging',watching:'Alert',
      running:'Running',walking:'Walking',idle:'Idle'})[pose.state]
    const bodyLength=chest.x-hips.x
    const walkPitch=tracked?weight*torso(cyclePhase,0):gait?
      (bounding?mouseBound(cyclePhase,1)*bounding:.027*weight*sin(beat-.52))+
      (recoil>=0?.464*mouseStart(recoil,0)*weight:0):0
    const foragePitch=sourceTrack?(sourceTrack.upright?0:sourceTrack.bodyPitch):-.126
    const pitch=(swimming?.006*sin(swimBeat-.5)+.22*headWave:walkPitch)+
      (upright||.109*alert)+forage*foragePitch-.059*resting+(mouse?0:rat?.044:cavy?.031:.091)*locomotion*sin(beat)
    const twist=(swimming?(key==='eurasian-beaver'?.086:.042)*sin(swimBeat-.8)*weight:
      treading?-mouseTread(cyclePhase,3)*treading:(mouse?.008:.034)*weight*sin(beat+.55))+.033*forage*sin(time*4.1)
    hip.copy(hips)
    rib.copy(chest)
    const arc=bodyLength*(1-cos(pitch))
    const rearSupport=smooth(0,.27,Math.abs(upright))
    const rock=.416-.358*rearSupport
    hip.x+=rock*arc-span*.011*forage+span*.014*flight-.52*bodyLength*stretch
    rib.x-=(1-rock)*arc-span*.012*flight-.48*bodyLength*stretch
    hip.y-=rock*bodyLength*sin(pitch)+bodySink*.31
    if(paddleHeight)hip.y+=paddleHeight*alert
    rib.y+=(1-rock)*bodyLength*sin(pitch)-bodySink*.376
    hip.z-=twist*bodyLength*.45
    rib.z+=twist*bodyLength*.55
    mid.copy(hip).lerp(rib,.48)
    mid.y+=span*(.005*sin(time*2.6+phase)+(swimming?.006*sin(swimBeat*2):bounding?.82*bounding*mouseBound(cyclePhase,3):.004*locomotion*sin(beat-1.2)))
    delta(0,hips,hip,twist*.42,-twist,pitch*(.72-.136*rearSupport))
    delta(1,half,mid,0,-twist*.62,pitch,size.set(1+stretch+.008*locomotion,1+.006*breathing/span,1+.009*breathing/span))
    delta(2,chest,rib,-twist*.48,twist*.31,pitch*.927)
    // Keep the head attached to the raised chest. The nose dips through
    // the last part of the nibble while the cheeks remain on the neck.
    const dip=lookDown*(.241+.064*sin(time*5.7+phase))
    scruff.copy(neck).applyMatrix4(skin[2])
    skull.subVectors(head,neck).applyAxisAngle(vertical,lookYaw*.712)
      .applyAxisAngle(lateral,pitch*.654-.37*dip+.063*alert).add(scruff)
    skull.x+=span*.477*pull
    if(bounding)skull.y+=span*.691*mouseBound(cyclePhase,4)*bounding
    if(treading){
      skull.x-=span*mouseTread(cyclePhase,1)*treading
      skull.z-=span*.714*mouseTread(cyclePhase,0)*treading
    }
    skull.y+=span*((swimming?.033+.152*(noseBob-waterBob):0)-.038*lookDown+nod+.348*reach+.005*sin(time*2.32+phase))
    const sniff=cadence?(.39+.61*pulse(2.24,phase,1.312,time))*sin(time*cadence+phase):0
    const gaze=(swimming?.076+.881*headWave:-.028)-.93*dip+.144*alert-.073*resting+
      (sourceTrack?.headPitch??0)+.036*sin(time*2.81+phase)+.029*sniff+.85*nod
    if(forage&&!swimming){
      // A low graze should end just above the ground under the nose.
      tip.subVectors(chin,head).applyAxisAngle(lateral,gaze).add(skull)
      surface.point(here.x+c*tip.x-s*tip.z,here.y+s*tip.x+c*tip.z,time,world)
      const floor=world.sub(pose.position).dot(pose.up)
      const clearance=span*((key==='eurasian-beaver'?.021:.014)+.008*sin(time*7.9+phase))
      skull.y+=clamp(floor+clearance-tip.y,-span*.112,span*.071)
    }
    segment(3,neck,head,scruff,skull)
    delta(4,head,skull,.024*sin(time*.89+phase),lookYaw,gaze)

    const blink = max(resting * 0.45,
      0.94 * pulse(4.7, 0.15 + phase, 0.17, time),
      0.80 * pulse(7.2, 3.0 + phase, 0.14, time),
      0.42 * forage * (0.5 + 0.5 * sin(time * 4.9 + phase)))
    for (let i = 0; i < 2; i++) {
      const side = i ? 1 : -1
      const twitch = pulse(4.15, 0.16 + i * 1.46 + phase, 0.26, time)
      const fold = swimming ? 0.18 : 0
      delta(5 + i, ears[i], ears[i], -side * (0.028 + 0.15 * twitch + 0.12 * alert + fold),
        -0.29 * lookYaw + side * 0.08 * twitch, 0.04 * sin(time * 1.42 + i) - 0.07 * fold)
        .premultiply(skin[4])
      eyeTarget.copy(eyes[i])
      eyeTarget.z -= side * span * 0.0018 * sin(lookYaw)
      delta(7 + i, eyes[i], eyeTarget, 0, 0, 0,
        size.set(1, 1 - 0.91 * blink, 1)).premultiply(skin[4])
    }
    const chew=forage?(cavy?clamp(cavyChew(mouth,0)):
      .5+.5*sin(time*(cadence||(key==='eurasian-beaver'?8.5:5.2))+phase)):0
    target.copy(jaw)
    if(cavy&&forage)target.x-=span*.0065*cavyChew(mouth,1)
    delta(9,jaw,target,0,0,-(cavy?.073:.035)*chew-.018*sin(time*1.8)*resting)
      .premultiply(skin[4])

    // Articulate a constant-length chain. Every ball joint starts at
    // the preceding endpoint, even during a beaver's steering stroke.
    const paddle=key==='eurasian-beaver',rudder=key==='muskrat'
    const amplitude=swimming&&rudder?weight*(.1219*clamp(pace,.25,.75)-.0066):0
    const wave=TAU*2.35*time+phase
    let previousZ=0
    tailA.copy(tailPoints[0]).applyMatrix4(skin[0])
    for(let i=0;i<8&&!cavy;i++){
      const u=(i+.5)/8
      let angle=swimming?(paddle?.134:.213)*weight*sin(swimBeat-u*3.1):
        treading?.211*u+mouseTread(mod(cyclePhase-.137*u,1),4)*treading:
        longTail?.28*sin(time*1.76-u*4.4+phase)*(.28+u)+.09*weight*sin(beat-u*6.4)+.211*u:
        (key==='european-ground-squirrel'?.263:.142)*sin(time*2.14-u*2.762+phase)
      let lift=swimming?-.076+.057*weight*sin(swimBeat-u*2.47):
        longTail?.218*Math.exp(-4*u)+.054*sin(time*2.16-4*u+phase):
        (paddle?.178:rudder?.173:.09)+.067*cos(time*2.059-u*3)
      if(upright)lift+=.282*upright
      const a=tailPoints[i],b=tailPoints[i+1]
      // Set each link's change of height and horizontal position.
      // Accumulating absolute angles would flatten the travelling wave.
      if(swimming&&rudder){
        const t=(i+1)/8
        const z=amplitude*t**1.5*sin(wave-3.57*t)
        const link=a.distanceTo(b),level=.014+.052*sin(swimBeat-.312*u)
        lift=Math.atan2(b.y-a.y,a.x-b.x)+level
        angle=Math.asin(clamp((z-previousZ)/(link*cos(level)),-.941,.941))
        previousZ+=link*cos(level)*sin(angle)
      }
      delta(10+i,a,tailA,0,angle,lift)
      tailB.copy(b).applyMatrix4(skin[10+i])
      const floor=longTail?anchors.tailWidth*.61*(1-u*.77):span*.027
      if(!swimming&&tailB.y< -height+floor){
        const change=Math.asin(clamp((tailA.y+height-floor)/a.distanceTo(b),-.89,.89))
        lift=change+Math.atan2(b.y-a.y,a.x-b.x)
        delta(10+i,a,tailA,0,angle,lift)
        tailB.copy(b).applyMatrix4(skin[10+i])
      }
      tailA.copy(tailB)
    }

    for (let i = 0; i < 4; i++) {
      const [a, b, c0, d] = legs[i]
      const fore = i < 2, side = i % 2 ? 1 : -1, id = 18 + i * 4
      A.copy(a).applyMatrix4(skin[fore ? 2 : 0])
      const pad=paws[i]
      const gather=fore&&forage&&sitToEat?clamp(sourceTrack.entry*(1.026-i*.026)):0
      let flex=0,roll=0,arm=-1
      if(swimming){
        // Draw the forepaws under the throat. Feather the recovering
        // hind paw inward and turn the toes out on the return sweep.
        const H=-model.foot
        if(fore){
          const tuck=side*.013*weight*sin(swimBeat)
          D.set(A.x+H*(.467+tuck),A.y-H*(.366+.041*sin(swimBeat+.67)*weight),A.z*.735)
          flex=.873
          roll=-.543+.087*tuck
          delta(id+3,d,D,0,side*.238,roll)
        }else{
          const theta=swimBeat+(i===2?0:PI),drive=sin(theta)*weight
          const reach=cos(theta)*weight
          D.set(A.x+H*(.524*reach-.262),A.y-H*(.608+.203*drive-.049*reach),
            A.z+side*H*(.246+.169*drive))
          roll=-1.108-.587*drive+.312*reach
          flex=.513-.308*drive
          delta(id+3,d,D,0,side*(.244+.313*drive),roll)
        }
        pad.toeDown=pad.planted=false
        pad.up.copy(pose.up)
      }else if(alert&&fore&&upright>0){
        const fold=sin(time*2.7+phase+i*.21)
        D.set(A.x+span*(.063+.008*fold),A.y-span*(.094+.019*fold),A.z*.68)
        flex=.713
        roll=-.764-.214*fold
        delta(id+3,d,D,0,0,roll)
        pad.toeDown=pad.planted=false
        pad.up.copy(pose.up)
      }else{
        const duty=gait?gait[fore?0:1]:1
        const part=gait?mod(cycleAt+gait[3+i],1):0
        if(rat&&fore&&gait)arm=part<=duty?.64*part/duty:.64+.36*(part-duty)/(1-duty)
        const air=gait?clamp((part-duty)/(1-duty)):0
        const arc=sin(PI*air)**2
        let lift=arc*span*(gait?gait[2]:0)*(fore?1:.737)*weight
        const claw=toes[i]
        // Keep the entire station independent of instantaneous speed.
        // A path may accelerate while the toe is bearing weight.
        let x=claw.x+span*(fore?.008:-.006)*(gait?1:0),z=claw.z
        if(arm>=0)x-=(-model.foot)*(fast?.36:.373)
        if(mouse&&gait&&fore)x-=(-model.foot)*(fast?.242:.255)
        const breakover=smooth(.697*duty,duty,part)*(1-smooth(.09,.74,air))
        roll=-weight*((fore?.316:.279)*breakover+(fore?.472:.282)*bell(.021,.784,air))
        if(arm>=0)roll=-weight*(.361*breakover+.137*bell(.021,.784,air))
        if(mouse&&fore&&gait)roll=-weight*(.353*breakover+.192*arc)
        flex=arc*weight
        if(forage&&fore&&!sitToEat){
          const at=mod(time*(key==='eurasian-beaver'?1.01:.79)+phase/TAU+i*.5,1)
          const rake=bell(.041,.463,at)
          const measuredReach=sourceTrack?.pawForward
          const measuredSpread=sourceTrack?.pawSpread
          const reach=measuredReach==null?.039+.062*rake:
            clamp(measuredReach*bodyLength/span,-.035,.13)+.028*rake
          x+=span*reach
          z+=side*span*(measuredSpread==null?.016+.006*rake:measuredSpread*.5+.006*rake)
          lift+=span*.022*rake
          flex+=.336+.412*rake
          roll=-.261*rake
        }
        step.place(pad,x,z,part,duty,lift,weight?1:0,side*span*.007*arc)
        // Lift the wrist from its actual support on the ground, then
        // close the fingers below the mouth as the hind legs take load.
        if(gather)roll+=gather*(.568+.081*chew)
        step.roll(skin[id+3],claw,roll)
        if(arm>=0&&air>0){
          // The radius turns out as the wrist clears the ground. Rotate
          // about the foot's own long axis without translating the toe.
          const hand=skin[id+3]
          target.copy(claw).applyMatrix4(hand)
          const turn=ratArm(arm,4)*side*weight*bell(-.021,.975,air)
          hand.multiply(inward.makeRotationX(turn))
          tip.copy(claw).applyMatrix4(hand).sub(target)
          hand.setPosition(world.setFromMatrixPosition(hand).sub(tip))
        }
        D.copy(d).applyMatrix4(skin[id+3])
        pad.planted=pad.toeDown&&Math.abs(roll)<1e-8
        if(gather){
          const arc=4*gather*(1-gather)
          target.copy(chin).applyMatrix4(skin[4])
          const spacing=(sourceTrack.pawSpread==null?.078:sourceTrack.pawSpread*.5)*bodyLength
          target.z+=side*spacing
          target.y-=bodyLength*(.078+.014*chew)
          target.x+=bodyLength*.051
          skin[id+3].multiply(inward.makeRotationY(side*gather*.987))
          tip.copy(d).applyMatrix4(skin[id+3]).sub(D)
          skin[id+3].setPosition(world.setFromMatrixPosition(skin[id+3]).sub(tip))
          tip.copy(claw).applyMatrix4(skin[id+3])
          // Use the observed marmot wrist offset where it can be
          // resolved. Only hand spacing is visible in the frontal shot.
          target.sub(tip)
          if(sourceTrack.pawForward!=null){
            target.x+=.161*(A.x+sourceTrack.pawForward*bodyLength-D.x-target.x)
            target.y+=.089*(A.y-sourceTrack.pawNormal*bodyLength-D.y-target.y)
          }
          target.multiplyScalar(gather)
          target.x+=bodyLength*.098*arc
          target.z+=side*bodyLength*.072*arc
          D.add(target)
          tip.setFromMatrixPosition(skin[id+3]).add(target)
          skin[id+3].setPosition(tip)
          flex+=gather*.713
          pad.planted=pad.toeDown=false
          pad.up.lerp(pose.up,gather).normalize()
        }
      }
      if(!swimming&&!(alert&&fore&&upright)){
        A.x+=span*(arm>=0?.007:fore?mouse?.031:.046:longTail?.053:.032)*Math.tanh((D.x-d.x)*7.82/span)*(1-gather)
        A.y+=span*(fore?.006:longTail?.022:.003)*flex*(1-gather)
      }
      const shin=c0.distanceTo(d)
      const tilt=(fore?-.37:longTail?-1:key==='eurasian-beaver'?-.29:-.52)-flex*(fore?.34:.3)+
        clamp(-(D.x-d.x)/span*(fore?2.65:2.1),-.67,.82)
      if(!fore)hock(a,b,c0,d,A,C,D,tilt)
      else{
        C.set(shin*sin(tilt),shin*cos(tilt),c0.z-d.z)
        if(swimming)C.set(-.84,.456,side*.26).setLength(shin)
        if(gather)C.lerp(tip.set(-.756,-.41,side*.521).multiplyScalar(shin),gather).setLength(shin)
        C.add(D)
        if(arm>=0){
          // The recorded zero axes are relative to the sternum. Work
          // back from the grounded wrist through the two rigid links.
          // Bound scapular translation before solving the elbow.
          const alpha=ratArm(arm,2),beta=alpha+ratArm(arm,3)
          const upper=a.distanceTo(b),lower=b.distanceTo(c0),H=-model.foot
          const sx=C.x+upper*cos(alpha)-lower*cos(beta)
          const sy=C.y-upper*sin(alpha)+lower*sin(beta)
          const gain=weight*(fast?.67:1)
          const dx=(sx-A.x)/H,dy=(sy-A.y)/H
          A.x+=gain*H*.342*dx/Math.hypot(.342,dx*.79)
          A.y+=gain*H*(dy<0?-.283*Math.tanh(-dy/.283):.196*Math.tanh(dy/.196))
          A.z-=side*upper*ratArm(arm,1)*gain
        }
        extend(A,C,D,a.distanceTo(b)+b.distanceTo(c0),shin)
      }
      elbow(a,b,c0,A,C,B,fore,side,alert*.78,false,true,gather)
      if(arm>=0){
        const turn=.093+ratArm(arm,0)-ratArm(arm,1)
        B.sub(A).applyAxisAngle(tip.subVectors(C,A).normalize(),side*turn*weight).add(A)
      }
      segment(id,a,b,A,B)
      segment(id+1,b,c0,B,C)
      segment(id+2,c0,d,C,D)
      target.copy(heel[i]).applyMatrix4(skin[id+3])
      offset(pad.position,pose,target.x,target.y,target.z)
      target.copy(toes[i]).applyMatrix4(skin[id+3])
      offset(pad.toe,pose,target.x,target.y,target.z)
    }
    pose.transforms.body.copy(skin[1])
    return pose
  }
}

function bankKey(key) { return swimmers.includes(key) || burrowers.includes(key) }
