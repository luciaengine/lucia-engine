import { readTrack } from './stride-tracks.js'
import { clamp, mod } from './frame.js'

// Projected angles of the two optical tentacles in milliradians, then
// transverse and longitudinal head travel in thousandths of body length.
// Tip landmarks are hand-corrected. Optical flow alone sticks to the gravel.
const roman=[
  [360,332,-11,18],[351,328,-10,16],[373,316,-7,12],[451,277,-2,11],
  [423,274,3,8],[399,273,6,8],[407,234,7,8],[424,236,5,0],
  [413,255,4,-5],[376,255,3,-2],[297,275,1,-4],[296,281,1,-8],
  [300,295,1,-11],[313,282,2,-14],[307,308,-1,-18],[324,357,-2,-19],
]
const arion=[
  [1426,963,-12,-21],[1416,1012,-10,-19],[1431,1001,-9,-15],[1374,970,-6,-11],
  [1351,966,-3,-8],[1315,907,-4,-3],[1299,825,-5,2],[1299,810,-5,6],
  [1291,837,-3,9],[1273,867,0,12],[1233,881,0,11],[1217,923,2,12],
  [1143,988,10,9],[1106,1026,15,9],[1069,1023,16,6],[1044,1058,13,2],
]

// Projected lengths during emergence, far and near upper pair followed
// by the two short tactile tentacles. Normalise each against its own
// visible maximum. Complete the last obscured lower tip at the seam.
const emerge=[
  [0,0,0,0],[0,0,0,0],[24,0,0,0],[52,0,0,0],
  [68,0,0,0],[66,0,0,0],[64,17,0,0],[65,31,0,0],
  [66,43,14,0],[71,57,38,12],[82,63,56,35],[96,82,84,66],
  [100,88,92,81],[98,90,94,93],[95,83,98,94],[91,82,96,98],
  [89,91,97,96],[92,92,100,94],[97,98,100,99],[100,100,100,100],
]

// Outline shortening and broadening after touch. The study shows
// contact near the tail. Distribute it between both ends for an alarm.
const recoil=[
  [0,0],[2,5],[26,22],[29,46],[100,73],[109,122],
  [169,151],[189,182],[192,208],[196,226],[198,251],[200,272],
]

export function trailPhase(t,slug) {
  // Reverse the non-periodic search slowly at each end of its arc.
  const k=mod(t/(slug?4.55:10.51),2)
  return k<1?k:2-k
}
export function feelerGuide(slug,phase,lane) {
  return .001*readTrack(slug?arion:roman,phase,lane)
}
export function emergeLength(phase,index) {
  return clamp(.01*readTrack(emerge,phase,index))
}
export function slugRecoil(phase,lane) {
  return Math.max(0,.001*readTrack(recoil,phase,lane))
}
