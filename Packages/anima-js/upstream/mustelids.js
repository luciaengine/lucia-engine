import {Matrix4,Quaternion,Vector3} from 'three'
import {solver} from './joints.js'
import {clamp,makeFrame,makeSurface,mod,offset,smooth,TAU} from './frame.js'
import {footfall} from './footfall.js'
import {prowlMeasures} from './wildlife-gaits.js'
import {badgerScan,martenProbe,otterKick,otterSteer,otterMeal,dryOff,wring} from './mustelid-tracks.js'

export const mustelidActions=Object.freeze([
  'walk','trot','run','bound','forage','alert','idle','rest','swim','shake',
])

const {sin,cos,max,min,sqrt,atan2,round,abs,tanh}=Math
const v=p=>new Vector3().fromArray(p)
const bell=(a,b,t)=>sin(Math.PI*clamp((t-a)/(b-a)))**2
const pulse=(period,start,duration,t)=>bell(start,start+duration,mod(t,period))
const states={swim:'swimming',forage:'foraging',alert:'watching',rest:'resting',bound:'bounding',
  run:'running',trot:'trotting',walk:'walking',idle:'idle',shake:'shaking'}
const labels={swimming:'Swimming',digging:'Digging',foraging:'Foraging',watching:'Alert',
  resting:'Resting',bounding:'Bounding',running:'Running',trotting:'Trotting',walking:'Walking',idle:'Idle',
  shaking:'Shaking'}

const lead=.35

// Distance column, period ratio, front/hind contact fractions, peak lift,
// then touchdown times for left/right fore and left/right hind.
const cycles={
  walk: [1,1,.654,.672,.139,0,.5,.748,.248],
  trot: [2,.684,.443,.458,.218,0,.5,.529,.029],
  run:  [3,.518,.309,.344,.296,0,.143,.638,.523],
  bound:[4,.554,.277,.262,.312,0,.051,.421,.463],
  swim: [5,1.083,0,0,0,0,.5,.684,.184]
}

export function makeMustelid({model,ground=makeSurface(),water=ground,path,activity='walk',phase=0,loopSeconds=0}={}) {
  const key=model?.key,c=model?.anchors,motion=prowlMeasures[key]
  if(c?.legs?.length!==4||!motion||!Number.isFinite(phase)||!(loopSeconds>=0&&Number.isFinite(loopSeconds)))
    throw new TypeError('Expected a mustelid, finite phase and a non-negative loop length')
  const brock=key==='badger',otter=key==='otter',small=key==='stoat'||key==='least-weasel'
  const marten=key.endsWith('marten'),span=model.span,H=-model.foot
  const hips=v(c.hips),chest=v(c.chest),neck=v(c.neck),head=v(c.head),jaw=v(c.jaw),nose=v(c.nose)
  const ears=c.ears.map(v),eyes=c.eyes.map(v),eyeH=c.eyeSize[1],legs=c.legs.map(row=>row.map(v))
  const tail=v(c.tail),link=c.tailLength/8,spine=hips.clone().lerp(chest,.5)
  const backLength=hips.distanceTo(chest),neckLength=chest.distanceTo(head)
  const skin=Array.from({length:34},()=>new Matrix4())
  const {delta,shaft,segment,elbow,extend}=solver(skin)
  const paws=legs.map(()=>({position:new Vector3(),toe:new Vector3(),up:new Vector3(),planted:false}))
  const pose=Object.assign(makeFrame(),{phase,skin,transforms:{body:new Matrix4()},paws,rise:0,flight:0})
  const hip=new Vector3(),rib=new Vector3(),mid=new Vector3(),skull=new Vector3(),scruff=new Vector3()
  const A=new Vector3(),B=new Vector3(),C=new Vector3(),D=new Vector3(),tip=new Vector3()
  const size=new Vector3(),q=new Vector3(),r=new Vector3(),temp=new Vector3(),next=new Vector3()
  const previous=path?null:skin.map(()=>new Matrix4())
  let before=null,transition=-Infinity,lastTime=-Infinity,lastMode='',phaseOffset=phase/TAU,lastPeriod=1,shift=0,lastSpeed=0
  const left=new Quaternion(),right=new Quaternion(),other=new Vector3()
  let along,speed,now,facing
  // The host may supply a path. Outside the lab the fallback route is a
  // broad meander. The lab closes it inside the preview clearing.
  function trail(t,out){
    const d=along+speed*(t-now)
    const drift=span*(.80*(sin(d/(span*3.8)+phase*.29)-sin(phase*.29))+
      .25*(sin(d/(span*2.15)-phase*.41)-sin(-phase*.41)))
    return out.set(d*cos(facing)-drift*sin(facing),d*sin(facing)+drift*cos(facing))
  }
  const route=path||(loopSeconds?null:trail)
  const land=footfall(ground,route,phase,true),pool=otter?footfall(water,route,phase):null
  const catchPose=otter&&c.lip?{grip:new Vector3()}:null
  const heel=c.legs.map(row=>v(row[4]).setY(model.foot))
  const claws=heel.map((a,i)=>a.clone().add(new Vector3(c.pawLength*.786+c.clawLength*(i>=2&&brock?.472:.865),0,0)))

  return frame=>{
    const t=now=frame.seconds
    if(!Number.isFinite(t))throw new RangeError('Expected a finite sample time')
    let mode=frame.gait||activity||'walk'
    if(!mustelidActions.includes(mode)||mode==='swim'&&!otter)mode='idle'
    const swim=mode==='swim'||otter&&!!frame.afloat
    const gait=swim?cycles.swim:cycles[mode],bound=mode==='bound',run=mode==='run'
    const rest=mode==='rest'?1:0,dig=mode==='forage'&&brock
    const sniffAt=frame.actionTime??t+phase*4/TAU
    const probing=mode==='forage'&&(marten||key==='polecat')
    const feed=mode==='forage'?probing?.092+.908*martenProbe(sniffAt):1:0
    const watch=mode==='alert'?1:clamp(frame.alarm??0)
    // The local alert interval on the NRW least-weasel clip rises at about
    // .25 s, holds upright through 1.75 s, then lowers toward the ground.
    const alertAge=max(0,frame.actionTime??t)
    const rearCue=small&&mode==='alert'?smooth(0,.25,alertAge)*(1-smooth(1.75,2.25,alertAge)):0
    const rear=rearCue*(key==='least-weasel'?1:key==='stoat'?.5:0)
    // The roll travels from the head to the hips in 0.6 of a cycle while
    // the root, heading and planted paws stay where the host put them.
    const wet=mode==='shake'&&!swim?dryOff[key]:null
    const since=wet?mod(t+phase*wet[3]/TAU,wet[3])-lead:0
    const lag=wet?.6/wet[0]:0
    const brace=wet?smooth(0,wet[1],since)*(1-smooth(wet[1]+.7*wet[2],wet[1]+wet[2]+lag,since)):0
    const rollHead=wring(wet,since),rollNeck=.93*wring(wet,since-.12*lag)
    const rollRib=.802*wring(wet,since-.4*lag),rollMid=.54*wring(wet,since-.7*lag)
    const rollHip=.34*wring(wet,since-lag)
    const collar=brock?(mode==='walk'?2.98:mode==='trot'?3.64:0):0
    const pace=collar?2/collar:swim?.936:gait?motion[0]*gait[1]:1
    const period=frame.strideSeconds>0?frame.strideSeconds:loopSeconds?
      loopSeconds/max(1,round(loopSeconds/pace)):pace
    const drive=gait?clamp(frame.strideWeight??1):0
    const distance=gait?motion[gait[0]]*drive:0
    speed=distance/period
    if(t<lastTime-1e-6)shift=0
    else if(t>lastTime&&t-lastTime<.126)shift+=(lastSpeed-speed)*t
    along=frame.pathDistance??speed*t+shift
    facing=frame.heading??phase
    if(t<lastTime-1e-6){
      transition=-Infinity
      lastMode=''
      phaseOffset=phase/TAU
    }else if(previous&&lastMode&&lastMode!==mode&&t>lastTime&&t-lastTime<.126){
      before??=previous.map(m=>m.clone())
      for(let j=0;j<34;j++)before[j].copy(previous[j])
      transition=t
      phaseOffset+=t/lastPeriod-t/period
    }
    const cycleAt=frame.stridePhase??t/period+phaseOffset
    const unit=mod(cycleAt,1),beat=TAU*unit
    const length=speed*loopSeconds
    const radius=length>0?length/(TAU*max(1,round(length/(TAU*span*(swim?1.08:1.55))))):1
    const rig=swim?pool:land
    const measured=rig.start(pose,frame,t,period,distance,radius)
    const power=drive*(path?smooth(.0001,.032*span,measured):1)
    const gaitPower=swim?0:power
    const wave=sin(beat*2-.386),breathe=sin(t*(rest?1.53:small?5.39:3.26)+phase)
    const steerAt=t+phase*4/TAU
    const immersion=swim?clamp(frame.submerged??0):0
    const meal=catchPose&&swim&&frame.feedingFish?otterMeal(catchPose,sniffAt):null
    if(otter)pose.meal=meal
    const handle=meal?.rise??0
    const jawAim=otter?clamp(frame.jawAim??0):0,gape=otter?clamp(meal?.gape??frame.bite??0):0
    const dive=immersion*power,surface=swim?(1-immersion)*power:0
    const steerRoot=surface?otterSteer(steerAt,0)*surface:0
    const steerMid=surface?otterSteer(steerAt,1)*surface:0
    const steerTip=surface?otterSteer(steerAt,2)*surface:0
    const kick=dive*(bell(.03,.383,unit)-.87*bell(.554,.969,unit))
    // Approximate two heave pulses per stride at the collar. Convert
    // mean |a| of a sinusoid to displacement at its measured frequency.
    const heave=collar?min(.109*H,(mode==='walk'?.336:.792)*9.81/(4*TAU*collar*collar))*wave*gaitPower:0
    const airborne=bound?bell(.724,1,unit)+.226*bell(.328,.421,unit):
      run?bell(.452,.523,unit)*.129:
      mode==='trot'?(brock?.008:.186)*bell(.455,.5,mod(unit,.5)):0
    const spring=(bound||run)?gaitPower:0
    const tuck=bell(.076,.711,unit)*spring
    const rise=H*(bound?.243:run?.111:.046)*airborne*power
    const flex=(brock?.115:otter?.189:.263)*tuck
    const bodyH=H*(1-(brock?.314:otter?.251:small?.312:.416)*rest-
      (brock?.157:otter?.068:.119)*feed-.034*brace+.016*breathe+
      (collar?0:gaitPower)*((mode==='trot'?.047:.022)*cos(beat*2-2.37))+.081*tuck)+rise+.458*heave
    const height=swim?-H*(.262+.967*immersion)+H*((.034*sin(beat)+.013*sin(beat*2+.7))*surface+.008*breathe):bodyH
    pose.position.addScaledVector(pose.up,height)
    pose.seconds=t
    pose.gait=mode
    pose.rise=rise
    pose.flight=airborne*power
    pose.state=dig?'digging':mode==='walk'&&!power?'idle':mode==='shake'&&swim?'swimming':states[mode]
    pose.action=meal?meal.raise>.44?'Holding fish':'Feeding':swim&&immersion>.55?'Diving':labels[pose.state]

    const seek=mod(alertAge,8)
    const scan=brock&&watch?watch*badgerScan(seek)*(1-smooth(6.51,7.85,seek)):watch
    const spanX=chest.x-hips.x
    const nod=spring*(.171*cos(beat+.775)-.086*tuck)
    const twist=swim?.034*surface*sin(beat-.8)-.176*steerRoot:.068*gaitPower*sin(beat+.45)+.032*feed*sin(t*4.3)
    const push=H*((small?.083:marten?.323:.174)*scan-.116*feed-.039*rest)
    const counter=collar?-.542*heave:H*(.044*wave*gaitPower+.021*surface*sin(beat)+.096*kick)
    hip.copy(hips)
    rib.copy(chest)
    hip.x+=spanX*flex*.5
    rib.x-=spanX*flex*.5+.22*push
    hip.y+=counter-.376*spanX*nod
    rib.y+=push-counter+.558*spanX*nod
    hip.z-=twist*spanX*.38
    rib.z+=twist*spanX*.42
    // Hips carry the weight. Rotate a fixed-length trunk over them
    // instead of lifting a shoulder point straight up from its rest X.
    if(rear){
      const theta=atan2(rib.y-hip.y,rib.x-hip.x)+1.373*rear
      rib.x=hip.x+backLength*cos(theta)
      rib.y=hip.y+backLength*sin(theta)
    }
    if(handle){
      // The hindquarters sink a little while the forefeet come together.
      const lean=atan2(rib.y-hip.y,rib.x-hip.x)+.286*handle
      hip.y-=H*.201*handle
      rib.x=hip.x+backLength*cos(lean)
      rib.y=hip.y+backLength*sin(lean)
      meal.grip.set(rib.x+H*1.011,rib.y+H*.236,rib.z)
    }
    mid.copy(hip).lerp(rib,.5)
    mid.y+=H*(.014*breathe+.277*tuck+.04*surface*sin(beat*2)-.154*kick)
    if(surface)mid.z+=span*otterSteer(steerAt,3)*surface
    const slope=atan2(rib.y-hip.y,rib.x-hip.x)-atan2(chest.y-hips.y,spanX)
    delta(0,hips,hip,twist*.42+rollHip,-twist,slope*.723+.589*flex-.21*kick)
    delta(1,spine,mid,rollMid,-twist*.72,slope,size.set(1-flex*.857,1+.013*breathe,1+.02*breathe))
    delta(2,chest,rib,-twist*.55+rollRib,twist*.35,slope*.731-.654*flex)

    const inspect=.097*sin(t*1.243+phase)+.073*sin(t*.71-.3)
    const turn=brock&&watch?.484*badgerScan(seek,1)*scan:0
    let look=frame.lookYaw??(inspect*(1-.37*scan-.76*rest)*(1-.8*brace)*(1-immersion)+turn+
      (surface?surface*otterSteer(steerAt,4)*2.65:0))
    if(handle)look+=(.121*meal.raise-look)*handle
    const sniff=.5+.5*sin(t*(small?7.891:4.71)+phase)
    const dip=clamp(frame.lookDown??feed)
    const rearView=brock&&mode==='alert'?1-scan:0
    const gather=(brock?.121:.168)*gaitPower*cos(beat-1.11)
    skull.copy(head).add(q.subVectors(rib,chest))
    skull.x+=H*(.037*scan-.046*rest+.031*gather-.062*rearView)
    skull.y+=H*(.043*breathe+(collar?0:.044)*wave*gaitPower+.13*scan-.116*rest-.219*tuck-.052*brace)
    skull.z-=H*(.391*sin(look)+.021*sin(t*3.8+phase))
    if(small&&mode==='alert'){
      const tilt=atan2(head.y-chest.y,head.x-chest.x)+.179+.876*rear
      const length=sqrt(max(0,neckLength**2-(skull.z-rib.z)**2))
      skull.x=rib.x+length*cos(tilt)
      skull.y=rib.y+length*sin(tilt)
    }
    let gaze=(brock?-.124:-.076)+.028*sin(3.21*t+phase)+.084*gather+.121*scan-.151*rest-.11*brace
    if(rear)gaze+=rear*(.161+.074*sin(t*4.138+phase))
    if(swim){
      skull.y+=H*(.131*(1-immersion)-.021*surface*sin(beat)-.21*dip+.143*jawAim)
      gaze=.024+.029*surface*sin(beat-1.12)-.719*dip+.18*scan-.057*kick+.062*jawAim
      if(handle){
        // Keep the eye on the food, folding at the base of the neck.
        const theta=.891+.384*meal.raise
        const reach=sqrt(max(0,neckLength**2-(skull.z-rib.z)**2))
        skull.x+=handle*(rib.x+reach*cos(theta)-skull.x)
        skull.y+=handle*(rib.y+reach*sin(theta)-skull.y)
        gaze+=handle*(-.728+.616*meal.raise-gaze)
      }
    }else if(dip||rearView||rest){
      const angle=-(brock?.769:otter?.64:.861)-.057*sniff-(probing?martenProbe(sniffAt,1):0)
      const amount=dip+rearView*.838
      gaze+=(angle-gaze)*amount
      const snout=H*(.122+.036*sniff)+c.noseSize*.446
      const target=snout-height-(nose.x-head.x)*sin(gaze)-(nose.y-head.y)*cos(gaze)
      skull.y+=(target-skull.y)*amount
      skull.x-=H*.212*amount
      if(rest){
        skull.y=H*(otter?.501:brock?.482:small?.511:marten?.408:.474)-height
        gaze+=.038
      }
    }
    scruff.copy(neck)
    scruff.lerp(q.copy(neck).add(temp.subVectors(rib,chest)),.512)
    scruff.addScaledVector(temp.subVectors(skull,head),.488)
    const lean=atan2(skull.y-rib.y,skull.x-rib.x)-atan2(head.y-chest.y,head.x-chest.x)
    delta(3,neck,scruff,rollNeck,look*.49,lean*.816)
    delta(4,head,skull,.041*sin(t*.907+phase)+rollHead,look,gaze)
    const blink=max(.978*rest,.9*brace,.969*pulse(4.87,.11+phase,.19,t),.943*pulse(7.11,3.02+phase,.16,t))
    // Ears trail the skull by a quarter cycle and ring out after it stops.
    const flop=wet?(brock?.4:marten?.75:.55)*(wring(wet,since-.25/wet[0]-.012,1.6/wet[0])-rollHead):0
    for(let i=0;i<2;i++){
      const side=i?1:-1,twitch=pulse(4.33,.12+i*1.55+phase,.3,t)
      delta(5+i,ears[i],ears[i],flop-side*(.04+.261*twitch+.108*scan+.2*brace+(swim?.28:0)),
        -.23*look+side*.214*twitch,.078*sin(t*1.4+i)-.113*rest).premultiply(skin[4])
      q.copy(eyes[i]);q.y-=eyeH*.279*blink
      delta(7+i,eyes[i],q,0,0,0,size.set(1,1-.962*blink,1)).premultiply(skin[4])
    }
    delta(9,jaw,jaw,0,0,-.038*sniff*feed-.011*rest-(c.lip?.444:.152)*gape).premultiply(skin[4])

    tip.copy(tail).applyMatrix4(skin[0])
    q.copy(tail)
    for(let i=0;i<8;i++){
      const u=(i+.5)/8
      const quiet=brock?-.661+.591*u:otter?-.284+.359*u:marten?-.496+.477*u:-.428+.384*u
      // A steer is independent of the paw cycle. Submerged, a vertical
      // wave travels from the pelvis toward the tip, then the back
      // straightens at half a cycle. The return wave is deeper.
      let pitch,yaw
      if(swim){
        const z=2*u-1
        yaw=steerMid+.5*z*(steerTip-steerRoot)+z*z*(.5*(steerRoot+steerTip)-steerMid)
        const delay=.195*u
        pitch=(-.064+.026*sin(beat-u*2.83))*surface+
          dive*(.401*bell(.008+delay,.306+delay,unit)-.526*bell(.548+delay,.831+delay,unit))
      }else{
        pitch=quiet+.058*sin(t*1.117-u*2.137+phase)+.288*spring*sin(beat-2.4*u)+.149*spring+.219*scan+.056*feed
        yaw=(marten?.312:otter?.238:.16)*sin(t*2.412-u*3.414+phase)+
          .129*spring*sin(beat-2.112*u)+(rest?1.48*max(.093,u*1.75):0)+
          (wet?(otter?.5:brock?.7:1)*(.45+.85*u)*wring(wet,since-lag*(1+.9*u),.3/wet[0]):0)
      }
      next.set(-cos(yaw)*cos(pitch),sin(pitch),sin(yaw)*cos(pitch)).multiplyScalar(link).add(tip)
      if(!swim){
        const radius=otter?.397-.282*u:marten?.302:brock?.231:.192
        next.y=max(next.y,-height+H*(radius*(1-u**5)+.058))
      }
      r.copy(q);r.x-=link
      segment(10+i,q,r,tip,next)
      tip.copy(next)
      q.copy(r)
    }

    for(let i=0;i<4;i++){
      const [a,b,c0,d]=legs[i],fore=i<2,side=i%2?1:-1,id=18+i*4
      const pad=paws[i],joint=fore?2:0
      A.copy(a).applyMatrix4(skin[joint])
      let flexion=0,roll=0
      const tuckPaw=fore&&rear?rearCue:0
      const carry=fore&&meal?meal.paws:0
      if(swim){
        const at=mod(unit-.5*(i%2),1)
        if(fore){
          // Keep the shoulder socket under the pelt as the elbow folds.
          A.z-=side*H*.131
          // The forefeet reach briefly before the wrists tuck back.
          // In the submerged glide the forearms stay alongside the ribs.
          const sweep=surface*bell(.36,.762,at)
          D.set(A.x-H*(.377-.615*sweep+.319*dive),A.y-H*(.499+.257*sweep-.208*dive),
            side*H*(.504+.151*sweep-.048*dive))
          roll=-2.307+1.131*sweep-.19*dive
          flexion=.449+.241*(1-sweep)
          if(carry){
            // Roll the pads inward, carrying the fish across the wrists.
            A.x+=H*.088*carry
            D.lerp(q.copy(meal.grip).add(temp.set(-.151*H,-.164*H,side*.253*H)),carry)
            roll+=(.528-roll)*carry
          }
        }else{
          // Surface: alternate. Under water: kick together through
          // poses A-C, coast in D, draw the heels forward in E-G.
          const back=otterKick(at,0),down=otterKick(at,1)
          const stroke=smooth(.024,.367,unit)*(1-smooth(.557,.934,unit))
          const push=surface*back+dive*stroke
          const depth=surface*down+dive*(.29*bell(.004,.365,unit)+.767*bell(.572,.993,unit))
          D.set(A.x-H*(.128+.669*push),A.y-H*(.28+.546*depth-.214*stroke*dive),
            A.z+side*H*(.088+.133*depth))
          roll=-1.263-1.358*push-.196*dive
          flexion=.591-.325*push
        }
        delta(id+3,d,D,0,side*(.167+.172*flexion+.413*carry),roll)
        pad.planted=pad.toeDown=false
        pad.up.copy(pose.up)
      }else{
        const duty=gait?gait[fore?2:3]:1
        const part=gait?mod(cycleAt-gait[5+i],1):0
        const air=clamp((part-duty)/max(.001,1-duty))
        const arc=sin(air*Math.PI)**2
        const scrape=dig&&fore
        const scoop=scrape?mod(t*1.776+.5*i+phase,1):0
        const sweep=scrape?sin(scoop*TAU):0
        const tip0=claws[i]
        const x=tip0.x+H*((fore?-.112:.094)*gaitPower+(fore?.089:.314)*rest+
          (scrape?.322*sweep-.048:0))
        const z=tip0.z*(1+.138*rest)
        const lift=arc*(gait?H*gait[4]*power:0)*(fore?1:.876)+
          (part>duty?rise:0)+(scrape?.199*H*bell(.491,.997,scoop):0)
        rig.place(pad,x,z,part,duty,lift,power,side*H*(.047*arc*gaitPower+.051*sweep))
        const pushOff=smooth(duty*.671,duty,part)*(1-smooth(.09,.74,air))
        roll=-gaitPower*((fore?.429:.553)*pushOff+(fore?.745:.466)*bell(.016,.738,air))-
          (scrape?.481*(.5+.5*cos(scoop*TAU)):0)
        roll-=tuckPaw*(.744+.087*sin(t*5.31+phase+side*.54))
        rig.roll(skin[id+3],tip0,roll)
        D.copy(d).applyMatrix4(skin[id+3])
        pad.planted=pad.toeDown&&abs(roll)<1e-8&&!scrape
        if(scrape)pad.toeDown=false
        if(tuckPaw){
          // The shoulder carries the forearm. Fold the wrist loosely
          // below the sternum as the support transfers to the hind feet.
          q.set(A.x-a.x+H*.17*tuckPaw,A.y-a.y+H*(.118*tuckPaw-.081),0)
          q.y+=H*.019*tuckPaw*sin(4.2*t+side)
          q.z+=side*H*.047*tuckPaw
          D.add(q)
          temp.setFromMatrixPosition(skin[id+3]).add(q)
          skin[id+3].setPosition(temp)
          pad.planted=pad.toeDown=false
        }
        flexion=arc*gaitPower+.536*abs(sweep)
      }
      // Slide the top of the limb inside its own fur sleeve and keep
      // the wrist-to-pad segment straight across the plantar pivot.
      const wanted=D.x-d.x
      if(!swim)A.x+=H*.32*tanh(wanted*(fore?1.262:.618)/H)*(1-tuckPaw)
      const tilt=atan2(c0.x-d.x,c0.y-d.y)
      const angle=tilt+(fore?-.615:.794)*roll-(fore?.271:.199)*flexion
      const shank=d.distanceTo(c0)
      C.set(D.x+sin(angle)*shank,D.y+cos(angle)*shank,D.z+c0.z-d.z)
      const reach=a.distanceTo(b)+b.distanceTo(c0)
      if(swim){
        const fold=fore?-.361-1.955*carry:.556
        C.set(sin(fold),cos(fold),side*(fore?-.231+.809*carry:.116)).setLength(shank).add(D)
        extend(A,C,D,reach,shank)
      }else{
        q.subVectors(C,A)
        const over=q.length()-reach*.939
        const give=.5*(over+sqrt(over*over+H*H*.0037))
        A.addScaledVector(q.normalize(),give)
      }
      elbow(a,b,c0,A,C,B,fore,side,rest,false,true,tuckPaw*.66+.778*carry)
      shaft(id,a,b,A,B)
      shaft(id+1,b,c0,B,C)
      shaft(id+2,c0,d,C,D)
    }
    // A wildlife actor already blends between activities. Standalone
    // samplers interpolate on a contiguous timeline and reset on seek.
    if(previous){
      const blend=transition>-Infinity?smooth(transition,transition+.28,t):1
      if(transition>-Infinity&&blend<1)for(let i=0;i<skin.length;i++){
        if(!blend){skin[i].copy(before[i]);continue}
        before[i].decompose(q,left,size)
        skin[i].decompose(r,right,other)
        skin[i].compose(q.lerp(r,blend),left.slerp(right,blend),size.lerp(other,blend))
      }
      for(let j=0;j<34;j++)previous[j].copy(skin[j])
    }
    for(let i=0;i<4;i++){
      const pad=paws[i]
      q.copy(heel[i]).applyMatrix4(skin[21+i*4])
      offset(pad.position,pose,q.x,q.y,q.z)
      q.copy(claws[i]).applyMatrix4(skin[21+i*4])
      offset(pad.toe,pose,q.x,q.y,q.z)
      if(previous&&t<transition+.28)pad.planted=pad.toeDown=false
    }
    lastTime=t
    lastPeriod=period
    lastSpeed=speed
    lastMode=mode
    return pose
  }
}
