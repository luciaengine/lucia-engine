import {readTrack} from './stride-tracks.js'
import {clamp,mod,smooth} from './frame.js'
import {otterMealSeconds} from './wildlife-gaits.js'

// Dickerson et al., Fig. 1c. A three-harmonic fit to the midpoints
// of the plotted fur-marker bars, resampled every .05 cycles. The
// underlying spine estimate in the paper is almost purely sinusoidal.
const coat=[
  [-50],[275],[586],[827],[964],[992],[931],[799],[602],[337],
  [15],[-329],[-638],[-857],[-960],[-957],[-877],[-747],[-572],[-341]
]

// Hz from the coat radius behind the shoulder, in cm (see MOTION.md).
// Columns after Hz are fitted wind-up, active and repeat seconds,
// followed by the peak skull roll in radians. A thin mustelid shakes
// faster and finishes the same number of reversals in less time.
export const dryOff={
  badger:[5.331,.236,1.012,5.4,.455],otter:[5.928,.209,.931,5,.493],
  'pine-marten':[8.257,.182,.641,4.4,.472],'stone-marten':[8.07,.188,.653,4.3,.481],
  polecat:[8.559,.168,.627,4.1,.471],stoat:[17.432,.105,.307,3.7,.449],
  'least-weasel':[22.144,.103,.246,3.4,.424]
}

export function wring(m,x,extra=0){
  if(!m||x<=0)return 0
  const d=m[2]+extra,y=x-m[1]
  if(y>=d)return 0
  if(y<0)return -.215*m[4]*Math.sin(Math.PI*x/m[1])**2
  // Only the loose ear and brush inherit the marker asymmetry.
  const cycle=m[0]*y
  const roll=extra?.001*readTrack(coat,mod(cycle+.008,1),0,true):Math.sin(2*Math.PI*cycle)
  return m[4]*roll*smooth(0,.247,cycle)*Math.exp(-1.274*y/d)*(1-smooth(.515*d,d,y))
}

// One pass in Lagrasse, not a periodic beat. After fitting the apparent
// body line, take the three tangent angles of a quadratic through the
// rear six stations, then the back and nose residuals. Every fourth
// 30 Hz frame, 360–464. Milliradians and thousandths of projected length.
const steering=[
  [151,106,60,-5,-25],[80,108,135,0,-23],[20,118,211,-1,-11],
  [10,98,182,-2,-7],[0,53,105,-2,1],[-45,4,52,-3,14],
  [-50,-3,44,0,17],[-27,-36,-45,3,18],[-18,-45,-72,3,10],
  [-44,-82,-120,5,10],[-59,-147,-234,5,12],[-37,-161,-283,1,11],
  [49,-96,-239,-7,22],[144,103,63,-14,12],[242,247,252,-13,-18],
  [121,184,245,-5,-4],[92,132,171,-2,2],[82,48,15,2,-1],
  [2,-26,-53,1,4],[-95,-36,23,4,0],[-124,-66,-8,6,5],
  [-84,-60,-36,2,-4],[-30,-50,-69,4,-11],[-88,-93,-98,6,1],
  [-66,-48,-30,2,-20],[-60,-88,-116,2,-18],[-93,-109,-125,4,-5]
]
export function otterSteer(t,lane){
  const u=mod(t,4)
  return .001*readTrack(steering,clamp(u*30/104),lane)*smooth(0,.27,u)*(1-smooth(3.12,3.47,u))
}

// Korkeasaari Zoo. Projected hind toe behind and below the visible
// haunch. Retain the timing and curvature of the sweep only. This
// animal turns toward the camera, so the apparent limb length changes.
const kick=[
  [43,11],[42,8],[41,6],[36,7],[36,12],[31,16],
  [21,17],[20,18],[21,17],[19,19],[12,21],[10,25],
  [1,30],[12,39],[20,33],[32,19],[27,1]
]
export function otterKick(phase,lane){
  const q=readTrack(kick,phase,lane,true)
  return lane?clamp((q-1)/38):clamp((q-1)/42)
}

// The fish first appears between the paws just after 1 s in the Gijón
// recording. Use that time as zero. After the visible gape at 3.00–3.04,
// the projected distance from muzzle to fish drops 202, 186, 120, 81,
// 56 px at 3.00, 3.04, 3.08, 3.20 and 3.40 s. Do not infer a chew rate
// through the occlusion. The rise out of the water and release are fitted.
export function otterMeal(out,t) {
  const close=.067*smooth(1.7,2,t)+.098*smooth(2,2.04,t)+.424*smooth(2.04,2.08,t)+
    .25*smooth(2.08,2.2,t)+.161*smooth(2.2,2.4,t)
  out.rise=smooth(.03,.53,t)*(1-smooth(2.561,otterMealSeconds,t))
  out.paws=smooth(.047,.472,t)*(1-smooth(2.52,2.991,t))
  out.transfer=smooth(.372,.561,t)*(1-smooth(2.351,2.554,t))
  out.raise=smooth(.493,.921,t)*(1-close)
  out.gape=.39+.193*smooth(.414,.491,t)-.583*smooth(.55,.672,t)+
    .849*smooth(1.887,2,t)*(1-smooth(2.04,2.368,t))+
    .344*smooth(2.077,2.341,t)*(1-smooth(2.459,2.851,t))
  out.swallow=smooth(2.387,2.903,t)
  return out
}

// The two visits to the log occur at different heights. Nose-to-paw
// gap in image pixels and vertical muzzle offset per 100 eye widths.
// Use the face and the paws: the shoulder label flips to the spine.
const log=[
  [75,46],[62,46],[41,45],[30,42],[33,40],
  [44,42],[55,44],[62,42],[68,42],[66,44],
  [63,45],[53,48],[44,50],[35,46],[26,42],
  [21,39],[21,43],[26,47],[35,51],[53,48],
  [67,47],[75,49],[84,49],[88,47],[87,45]
]
export function martenProbe(seconds,lane=0){
  const x=readTrack(log,mod(seconds,4)/4,lane,true)
  return lane?(x-45)*.008:clamp((85-x)/59)
}

// Lubo Ondrasko, four-frame spacing from 1061 to 1209 at 25 Hz.
// Muzzle height in the frame and projected nose-to-ear separation.
// The contraction of that line marks the turn towards the camera.
const watch=[
  [124,42],[119,42],[96,32],[96,41],[94,46],[90,41],
  [88,43],[87,45],[86,46],[84,44],[82,45],[76,38],
  [80,35],[83,38],[84,38],[76,38],[63,27],[58,19],
  [62,23],[71,29],[88,40],[96,42],[103,41],[104,46],
  [102,44],[98,46],[90,44],[76,55],[64,50],[55,51],
  [56,45],[64,47],[73,56],[77,51],[79,45],[81,53],
  [83,49],[86,58]
]
export function badgerScan(t,lane=0){
  const u=clamp(t/5.92),v=readTrack(watch,u,lane)
  return lane?clamp((50-v)/31):clamp((123-v)/68)
}
