import { clamp, mod, smooth } from './frame.js'
import { readTrack } from './stride-tracks.js'
import { felineSleep } from './wildlife-gaits.js'

const phase=(track,t,j)=>clamp(.001*readTrack(track,t,j))
const liftSeconds=128/60
const pushSeconds=felineSleep.upTime-liftSeconds

// ZGN, 60 fps. Every eighth frame from 40 to 232. Normalized
// chest descent, advance, nose descent and motion of the croup.
const loaf=[
  [0,0,0,0],[0,17,5,0],[14,50,6,0],[50,59,16,0],
  [89,61,52,0],[126,80,96,0],[166,110,145,35],[206,151,210,112],
  [237,217,285,205],[270,304,363,311],[326,388,432,419],[386,462,478,515],
  [412,532,500,602],[428,580,513,673],[475,598,536,712],[536,611,570,712],
  [590,663,606,690],[646,774,649,700],[714,911,715,789],[794,1000,804,939],
  [876,1000,889,1000],[943,1000,941,1000],[982,1000,961,1000],[996,1000,994,1000],
  [1000,1000,1000,1000]
]
// Look up from the cushion without lifting the breast (336–464).
const liftHead=[1000,914,867,835,807,752,669,575,470,366,285,215,136,63,30,31,0]
// MrMiyabi777, 30 fps. Every third frame, 850–904. Pelvis, shoulder,
// head and forward travel. The first six samples precede the push.
const floorRise=[
  [0,0,0,0],[0,0,0,0],[0,0,0,0],[0,0,0,0],
  [0,0,0,0],[0,0,0,0],[14,0,0,16],[42,0,5,3],
  [60,0,0,0],[100,6,20,17],[164,4,112,44],[266,41,238,77],
  [356,153,294,108],[414,385,471,182],[552,636,771,287],[736,827,943,429],
  [876,904,957,610],[961,976,885,835],[1000,1000,1000,1000]
]
// Paw travel and relative clearance on the deck. Near paw first,
// then a faster extension of the far paw. Retractions use the paw
// paths after the camera settles, before the cat gathers its hind feet.
const nearReach=[
  [0,0],[12,39],[37,115],[86,334],[168,695],[294,995],
  [493,901],[698,683],[833,374],[918,177],[977,47],[1000,0]
]
const farReach=[
  [0,0],[37,115],[81,319],[207,760],[534,953],[812,597],[929,157],[1000,0]
]
const retract=[
  [0,0],[29,83],[117,289],[428,579],[731,542],[891,418],[965,175],[1000,0]
]
export function stretch(pose,time){
  const f=515+30*(mod(time,16)-4.5)
  if(f<460||f>817)return pose
  const lift=smooth(460,515,f)*(1-smooth(765,817,f))
  pose.stage=f>=515&&f<771?'stretching':'sleep'
  pose.lift=.176*lift
  pose.chin=1-.653*lift
  for(let i=0;i<2;i++){
    const back=f>(i?715:743)
    const t=back?clamp((f-(i?715:743))/28):clamp(i?(f-515)/44:(f-555)/28)
    const track=back?retract:i?nearReach:farReach
    pose.paw[i]=back?1-phase(track,t,0):phase(track,t,0)
    pose.arc[i]=phase(track,t,1)*(back?.53:1)
  }
  return pose
}

export function catBed(pose,age,left){
  const {feet,print,elbows}=pose
  const up=left<=felineSleep.upTime
  feet.fill(1)
  pose.recline=true
  pose.gather=0
  pose.stage=up?'waking':'sleep'
  pose.tail=pose.root=pose.hock=pose.hip=1
  pose.seat=0
  pose.lift=0
  pose.rib=1
  pose.cover=pose.lower=1
  pose.lean=.108
  print.fill(0)
  if(!up){
    const t=clamp((age-1.785)/3.2),f=40+192*t
    const front=phase(loaf,t,0),advance=phase(loaf,t,1)
    pose.seat=1-front
    pose.cover=smooth(40,109,f)
    pose.lower=phase(loaf,t,2)
    pose.lean=.108*advance+.049*(phase(loaf,t,3)-front)
    pose.chin=smooth(201,232,f)
    // The white front paws change station separately. A cushion
    // hides the rear feet. Their shifts are fitted to the pelvis.
    print[0]=1-smooth(175,194,f)
    print[1]=1-smooth(132,152,f)
    print[2]=1-smooth(108,136,f)
    print[3]=1-smooth(158,183,f)
    if(t<1)pose.stage='lying'
  }else if(left>pushSeconds){
    const u=clamp((felineSleep.upTime-left)*60/128)*16
    const i=Math.min(15,Math.floor(u))
    const lower=.001*(liftHead[i]+(u-i)*(liftHead[i+1]-liftHead[i]))
    pose.lift=.369*(1-lower)
    pose.chin=1-smooth(.021,.205,u/16)
  }else{
    const f=850+30*(pushSeconds-left),t=clamp((f-850)/54)
    // The hind feet emerge from under a long, low body on the deck.
    // The cushion starts from a tighter fold, so the first weight
    // shift opens the knee sideways before the torso rises.
    const hip=phase(floorRise,t,0),rib=phase(floorRise,t,1)
    const gaze=phase(floorRise,t,2),shift=phase(floorRise,t,3)
    pose.hip=1-hip
    pose.rib=1-rib
    pose.hock=1-smooth(879,900,f)
    pose.gather=smooth(861,874,f)*(1-smooth(885,894,f))
    pose.root=1-.5*(hip+rib)
    pose.tail=1-smooth(880,909,f)
    pose.lift=.369+.356*gaze+.113*shift
    pose.cover=1-smooth(891,910,f)
    pose.lean=(.108+.183*(rib-shift))*(1-smooth(895,909,f))
    feet[0]=1-smooth(891,896,f)
    feet[1]=1-smooth(901,908,f)
    feet[2]=1-smooth(864,883,f)
    feet[3]=1-smooth(895,901,f)
    pose.stage=f>=910?'idle':'rising'
  }
  elbows[0]=elbows[1]=pose.root
  return pose
}
