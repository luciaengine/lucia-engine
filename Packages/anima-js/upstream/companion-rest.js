import { clamp, mod, smooth } from './frame.js'
import { readTrack } from './stride-tracks.js'
import { catBed, stretch } from './feline-rest.js'
import { felineSleep, canineSleep } from './wildlife-gaits.js'

// Support heights in thousandths of the standing height. The three
// columns keep the haunches, sternum and chin clear of the floor, fitted
// to the lower envelope of the weighted coats at both detail levels.
const restingHeights={
  'domestic-cat':[362,361,333],  'red-fox':[346,364,266],  'wolf':[443,465,293],
  'lynx':[383,380,354],  'wildcat':[426,424,354],  'raccoon-dog':[605,639,319],
  'golden-jackal':[411,435,247],  'border-collie':[449,473,278],  'shepherd-dog':[459,481,300],
  'dachshund':[542,603,514],  'kitten':[419,422,450],  'persian-cat':[627,634,436],
  'persian-kitten':[651,654,471],  'norwegian-forest-cat':[479,502,369],  'norwegian-forest-kitten':[500,521,450],
  'siamese-cat':[261,322,327],  'siamese-kitten':[294,365,415],  'bernese-mountain-dog':[491,513,348],
  'farm-dog':[422,445,243],  'farm-terrier':[472,504,257],  'labrador':[451,475,317],
  'puppy':[502,538,307],  'black-cat':[391,392,354],  'white-cat':[387,388,354],
  'calico-cat':[384,384,354],  'airedale-terrier':[402,440,352],
  'chow-chow':[608,630,616],  'pomeranian':[672,722,706]
}

// Fold the forearm under the sternum. Solve the forward distance from
// the elbow, using the unscaled rig lengths, before fixing the pad.
export function restGeometry(key,height,limb){
  const fit=restingHeights[key]
  if(!fit)return null
  const [a,b,c,d]=limb
  const [pelvis,sternum,head]=fit
  const h=height
  const upper=a.distanceTo(b),forearm=b.distanceTo(c),shin=c.distanceTo(d)
  const pad=d.y+h
  const level=sternum*.001
  const elbow=pad*1.854
  const foreHeight=level*h+a.y
  const retreat=Math.sqrt(Math.max(.011*upper*upper,upper*upper-(foreHeight-elbow)**2))
  const wrist=clamp(.65*pad,0,.81*shin)
  const x=a.x-retreat+forearm*.978+Math.sqrt(shin*shin-wrist*wrist)
  return {level,hip:h*(pelvis-sternum)*.001,chin:h*head*.001,
    reach:Math.max(d.x+.054*h,x),angle:-Math.acos(wrist/shin)}
}

// Rear view, 30 Hz, frames 42–90. Tail-base descent and lateral travel,
// projected tail angle, ear rise. Garden tabby, 25 Hz, frames 484–514.
// Rear contour, brow drop and foreleg motion. See docs/MOTION.md.
const sitDown=[
  [0,0,0,0],[2,-2,69,0],[10,-9,182,1],[24,-15,289,2],
  [57,-15,346,3],[97,-4,322,7],[156,7,307,14],[242,13,333,29],
  [346,18,392,37],[443,11,472,35],[525,-15,621,39],[630,-42,795,43],
  [812,-49,923,51],[930,-49,982,59],[975,-45,1009,61],[995,-41,1010,54],
  [1000,-38,998,53]
]
const standUp=[
  [1000,0,0],[996,20,14],[996,35,23],[978,64,50],[933,140,64],
  [851,190,71],[731,206,69],[573,222,54],[388,250,52],[204,266,38],
  [72,254,22],[16,225,19],[10,212,23],[0,257,33],[0,294,25],
  [0,274,4]
]
// Greyhound DOG001 / 0019. Normalized progress of the model root,
// hip, knee, hock and the two elbows. The elbow asymmetry is real.
const getUp=[
  [0,0,0,0,0,0],[19,34,9,0,27,35],[63,126,16,0,82,97],
  [145,305,54,0,167,179],[242,510,100,0,327,303],[358,594,160,111,534,467],
  [498,650,273,269,676,511],[626,717,401,409,782,435],[726,768,543,555,866,336],
  [806,809,668,683,903,491],[868,854,764,779,883,722],[906,885,827,850,830,813],
  [939,935,879,906,800,922],[963,961,916,928,850,992],[976,968,938,950,942,1000],
  [983,978,959,957,989,1000],[1000,1000,1000,1000,1000,1000]
]
// Excel, 30 Hz, two-frame intervals. Withers and tail base, followed
// by deviations in projected trunk position and muzzle height. The
// cued dog keeps watching the handler, so the final chin rest is added.
const dogDown=[
  [0,0,0,0],[34,4,11,-22],[96,12,4,-73],
  [155,41,6,-133],[206,87,33,-211],[279,143,68,-259],
  [382,198,110,-270],[491,294,134,-278],[610,456,123,-249],
  [701,576,109,-210],[786,677,79,-166],[893,818,39,-105],
  [966,945,10,-46],[1000,1000,0,0]
]
const dogSit=[
  [0,0,0,0],[0,13,29,26],[0,63,43,56],
  [0,183,46,57],[0,407,51,45],[0,704,47,30],
  [40,880,48,-5],[298,930,32,-34],[568,980,5,-33],
  [1000,1000,0,0]
]
const sitToDown=[
  [0,0,0,0],[108,24,-5,-57],[239,48,-7,-101],
  [313,89,0,-151],[405,89,2,-168],[582,48,-15,-132],
  [785,8,-21,-81],[901,-24,-5,-43],[948,-56,5,-15],
  [1000,-73,0,0]
]
const value=(track,t,j)=>.001*readTrack(track,t,j)
const phase=(track,t,j)=>clamp(value(track,t,j))

// West Delray, 23.976 Hz. Height difference between withers and
// tail base, fore-aft sway, relative nose and shoulder displacements.
// The near forepaw remains stationary in the lift.
const sitBack=[
  [0,0,0,0],[21,-27,25,-8],[47,-44,29,-16],
  [88,-51,25,-24],[149,-66,61,-11],[197,-55,43,10],
  [273,-34,33,10],[354,-6,77,14],[468,14,117,22],
  [584,23,125,23],[728,18,105,31],[862,16,59,24],
  [1000,0,0,0]
]
const standForward=[
  [1000,0,0,0],[972,9,-29,8],[891,24,-53,19],
  [786,33,-63,20],[669,46,-76,5],[542,51,-71,-3],
  [435,45,-39,-2],[339,36,-6,2],[224,29,6,5],
  [136,20,15,5],[82,9,12,3],[44,0,13,4],
  [16,-3,8,3],[0,0,0,0]
]
function canineSit(pose,age,left){
  const down=24/23.976,up=26/23.976
  const scale=clamp((age+left-.143)/(down+up),.51,1)
  const rising=left<up*scale
  const t=rising?clamp(1-left/(up*scale)):clamp(age/(down*scale))
  const track=rising?standForward:sitBack
  const low=phase(track,t,0)
  const {feet,elbows,print}=pose
  pose.stage=rising?t<1?'rising':'idle':t===0?'idle':t===1?'sit':'sitting'
  pose.root=pose.seat=pose.hip=low
  pose.tail=smooth(.032,.853,low)
  pose.lean=value(track,t,1)
  pose.turn=.172*low+.513*value(track,t,2)
  pose.shoulder=.062*low+.933*value(track,t,3)
  pose.hock=low
  elbows[0]=elbows[1]=low
  print.fill(1)
  feet[1]=0
  if(rising){
    feet[0]=1-smooth(.331,.64,t)
    feet[2]=1-smooth(.187,.484,t)
    feet[3]=1-smooth(.646,.949,t)
  }else{
    feet[0]=smooth(.164,.456,t)
    feet[2]=smooth(.391,.716,t)
    feet[3]=smooth(.697,.995,t)
  }
  return pose
}

// Allow the scene to sample either direction at an arbitrary time.
// The host's rest interval may be shorter than a full study.
export function restPosture(feline,canid) {
  if(!feline&&!canid)return null
  const pose={feet:[0,0,0,0],elbows:[0,0],print:[0,0,0,0],paw:[0,0],arc:[0,0]}
  const down=feline?1.6:canineSleep.downTime,rise=feline?1.2:canineSleep.upTime
  return (mode,sec,age,left)=>{
    if(mode!=='rise'&&mode!=='sleep'&&mode!=='sit')return null
    pose.turn=pose.dip=pose.lateral=pose.lean=pose.shoulder=0
    pose.chin=0
    pose.recline=false
    pose.paw.fill(0)
    pose.arc.fill(0)
    if(feline&&mode==='sleep'&&left==null)return stretch(catBed(pose,6,Infinity),sec)
    // Keep brief stops seated so that all four paws can reset.
    if(feline&&mode==='sleep'&&age+left<3.82)mode='sit'
    let viaSeat=false
    const passClock=mod(sec,16)
    if(feline&&((mode==='rise'&&passClock>=5)||(mode==='sleep'&&left!=null))){
      if(mode==='rise'){
        age=passClock-5.085
        left=15.914-passClock
      }
      const rate=clamp((age+left-.114)/(felineSleep.downTime+felineSleep.upTime),.403,1)
      age/=rate
      left/=rate
      if(age>=1.785)return catBed(pose,age,left)
      mode='sit'
      left=10
    }
    if(mode==='rise'){
      const pass=passClock
      if(pass>=12.56)return canineSit(pose,pass-12.72,15.863-pass)
      viaSeat=pass>=6.28
      const clock=viaSeat?pass-6.28:pass
      age=clock-.615
      left=3.38+rise-clock
    }else{
      if(left==null||mode!=='sit'&&!(mode==='sleep'&&canid))return null
      // A very short stop cannot contain a whole down and up.
      if(age+left<1.38){age=0;left=2}
      if(mode==='sit'&&canid)return canineSit(pose,age,left)
    }
    const scale=clamp((age+left-.114)/(down+rise),.41,1)
    const up=left<=rise*scale
    const t=up?clamp(1-left/(rise*scale)):clamp(age/(down*scale))
    const {feet,elbows,print}=pose
    print.fill(feline?1:0)
    pose.seat=0
    let amount
    pose.stage=up?t<1?'rising':'idle':t<=0?'idle':t>=1?feline?'sit':'sleep':'settling'
    if(feline){
      if(up){
        amount=phase(standUp,t,0)
        // The near hand reaches first. The rear paws move only once
        // the hocks are opening. The last part of the step is inferred.
        feet[0]=1-smooth(.552,.849,t)
        feet[1]=1-smooth(.289,.558,t)
        feet[2]=1-smooth(.86,1,t)
        feet[3]=1-smooth(.674,.859,t)
        pose.dip=Math.max(0,value(standUp,t,1)-.186*(1-amount))*(1-smooth(.784,1,t))
        pose.shoulder=value(standUp,t,2)*smooth(0,.15,t)*(1-smooth(.69,1,t))
        pose.lean=pose.dip*.604
        pose.tail=1-smooth(.38,.982,t)
      }else{
        amount=phase(sitDown,t,0)
        feet[0]=smooth(.002,.186,t)
        feet[1]=smooth(.147,.308,t)
        feet[2]=smooth(.547,.799,t)
        feet[3]=smooth(.301,.48,t)
        pose.lateral=1.32*(value(sitDown,t,1)+.038*amount)
        pose.turn=.046*amount-.876*value(sitDown,t,3)
        pose.tail=clamp(.467*amount+.533*value(sitDown,t,2)/.998)
      }
      pose.hip=pose.hock=elbows[0]=elbows[1]=amount
    }else if(up){
      amount=1-phase(getUp,t,0)
      pose.chin=amount*(1-smooth(.011,.709,t))
      pose.hip=1-phase(getUp,t,1)
      pose.hock=1-.5*(phase(getUp,t,2)+phase(getUp,t,3))
      elbows[0]=1-phase(getUp,t,4)
      elbows[1]=1-phase(getUp,t,5)
      pose.lean=.198*(amount-pose.hock)+.132*(amount-pose.hip)
      pose.tail=1-smooth(.369,.948,t)
      // No steps in the measured lift. The study resets print spacing
      // only at the end, before the next gait can take over.
      feet[0]=1-smooth(.707,.85,t)
      feet[1]=1-smooth(.846,1,t)
      feet[2]=1-smooth(.863,1,t)
      feet[3]=1-smooth(.674,.832,t)
    }else if(viaSeat){
      // A folded hind leg carries the hip while the elbows lower in
      // front. Move each paw in its own short interval between poses.
      const f=30*t*down,u=clamp(f/18),v=clamp((f-22)/18)
      const sit=phase(dogSit,u,1),lay=phase(sitToDown,v,0)
      amount=sit
      pose.seat=sit*(1-lay)
      pose.chin=smooth(.671,1,t)
      pose.hip=sit-.596*(value(sitToDown,v,1)+.073*lay)
      pose.hock=sit
      pose.tail=smooth(2,19,f)
      pose.lean=value(dogSit,u,2)+value(sitToDown,v,2)
      pose.turn=value(dogSit,u,3)+value(sitToDown,v,3)
      pose.shoulder=-.075*(sit-phase(dogSit,u,0))
      elbows[0]=elbows[1]=sit
      feet[0]=smooth(14,19,f)
      feet[1]=smooth(10,15,f)
      feet[2]=smooth(3,10,f)
      feet[3]=smooth(7,13,f)
      print[0]=1-smooth(22,27,f)
      print[1]=1-smooth(29,36,f)
      print[2]=1-smooth(24,31,f)
      print[3]=1-smooth(32,40,f)
      if(t>0&&f<22)pose.stage=f<18?'sitting':'sit'
    }else{
      // The first down goes straight from standing to the ground.
      // Keep the offset between the shoulder drop and the pelvis.
      const f=(t*down-.146)*30+20,u=clamp((f-20)/26)
      const rib=phase(dogDown,u,0),hip=phase(dogDown,u,1)
      amount=.454*rib+.546*hip
      pose.hip=hip
      pose.hock=.391*hip+.609*smooth(28,45,f)
      elbows[0]=.714*rib+.286*smooth(24,39,f)
      elbows[1]=.714*rib+.286*smooth(31,43,f)
      pose.tail=smooth(24,46,f)
      pose.lean=.727*value(dogDown,u,2)
      pose.turn=value(dogDown,u,3)
      pose.chin=smooth(.455,.936,t)
      pose.shoulder=.119*(rib-hip)
      feet[0]=smooth(21,27,f)
      feet[1]=smooth(30,39,f)
      feet[2]=smooth(26,32,f)
      feet[3]=smooth(33,39,f)
    }
    pose.root=amount
    return pose
  }
}
