import { clamp, mod, smooth, TAU } from './frame.js'
import { readTrack } from './stride-tracks.js'

// Normalized phase, thousandths. See docs/MOTION.md for views and
// transfer limits. None of the frame counts sets the game's wing rate.
const white=[[902],[783],[561],[216],[-232],[-610],[-832],[-944],
  [-928],[-803],[-564],[-235],[174],[523],[770],[929]]
const bee=[[792],[904],[670],[342],[74],[-193],[-471],[-786],
  [-935],[-919],[-705],[-424],[-43],[248],[568]]
// Sympetrum. Separate fore and hind reversals, plus projected sweep.
const darter=[
  [ -920,  574, -938,  709], [-1000,  467, -753,  884],
  [ -944,  448, -452, 1000], [ -798,  317,  -97,  860],
  [ -518,   45,  247,  466], [ -131, -273,  567,    4],
  [  308, -592,  820, -428], [  705, -898,  968, -721],
  [  940,-1000, 1000, -889], [ 1000, -819,  904,-1000],
  [  920, -480,  686, -983], [  728,  -78,  374, -850],
  [  458,  316,  -16, -657], [  154,  691, -448, -360],
  [ -155,  988, -826,   77], [ -493, 1000,-1000,  478]
]
// Diptera viewed from above. Ray direction and visible wing area.
const fly=[
  [ 1000,  419], [  858, -123],
  [  642, -314], [  405, -172],
  [   53, -347], [ -296, -336],
  [ -589, -317], [ -858, -590],
  [-1000, -958], [ -988, -573],
  [ -914,   35], [ -630,  558],
  [ -332,  927], [   62,  951],
  [  421,  920], [  779,  761]
]
const gnat=[
  [ 1000,  935], [  763,  391],
  [  293, -402], [ -132, -883],
  [ -455, -857], [ -677, -311],
  [ -843, -304], [ -896, -438],
  [ -919, -547], [ -934, -487],
  [ -841, -378], [ -616,   18],
  [ -315,  388], [   79,  729],
  [  474,  938], [  769,  924]
]
// Macroglossum. Mean sweep after pooling the two wings. Elevation
// and the sign of the feathering rotation are fitted to the wing joint.
const sphinx=[[-539],[-475],[-370],[-351],[-399],[-370],[-158],[186],
  [499],[662],[674],[594],[439],[184],[-146],[-429]]

export function flightTrace(model){
  switch(model.key){
    case 'dragonfly':case 'damselfly':return darter
    case 'hawk-moth':case 'silk-moth':return sphinx
    case 'bumblebee':case 'honeybee':case 'red-mason-bee':
    case 'hornet':case 'european-hornet':case 'ichneumon-wasp':return bee
    case 'common-midge':case 'common-mosquito':case 'mosquito':case 'crane-fly':return gnat
    case 'hoverfly':case 'house-fly':case 'robber-fly':return fly
    default:return model.motion==='flutter'?white:null
  }
}

// Return signed elevation, sweep (rad) and twist (rad). Caller reuses
// the two result vectors for both sides, even with multiple instances.
export function wingMotion(out,trace,beat,hind,lag=0){
  const u=mod((beat-(hind&&trace!==darter?lag:0))/TAU,1),lane=trace===darter&&hind?2:0
  const p=.001*readTrack(trace,u,lane,true)
  const speed=.001*(readTrack(trace,mod(u+.0625,1),lane,true)-
    readTrack(trace,mod(u-.0625,1),lane,true))
  if(trace===darter)return out.set(p,.00017*readTrack(trace,u,lane+1,true),.473*speed)
  if(trace===sphinx)return out.set(-1.29*p,.788*p,-.47*speed)
  if(trace===fly||trace===gnat){
    const area=.001*readTrack(trace,u,1,true)
    return out.set(.94*p,.407*p-.105*speed,(.665-.28*area)*speed)
  }
  if(trace===white)return out.set(1.256*p,-.148*speed,.302*speed)
  return out.set(1.16*p,.365*speed,.528*speed)
}

// Common blue. Fraction of visible blue surface lost when the wings
// close during a turn. Use it as a timing cue, not as a metric angle.
const close=[[0],[36],[86],[286],[366],[413],[526],[655],[710],
  [878],[1000],[875],[754],[762],[537],[124],[0]]
export function blueFold(u){
  return .204+1.188*clamp(.001*readTrack(close,clamp(u),0))
}

// Honeybee leaving an inflorescence. Projected body angle and rise
// at three-frame intervals. Preserve the path supplied by the host.
const departure=[
  [  -16,    0], [  -32,    8],
  [   47,   27], [  142,   61],
  [  307,  106], [  538,  147],
  [  761,  190], [  850,  240],
  [  891,  306], [  871,  382],
  [  737,  452], [  591,  531],
  [  503,  615], [  414,  703],
  [  291,  787], [  237,  862],
  [  237,  932], [  204, 1000]
]
export function beeLift(u){
  return .001*readTrack(departure,clamp(u),1)
}
export function beePitch(u){
  return .001*(readTrack(departure,clamp(u),0)+16-220*smooth(.65,1,u))*smooth(0,.191,u)
}

// Thorax offset from the line of the moving flower, expressed as
// an angular correction around the fixed proboscis tip.
const aim=[[198],[209],[193],[200],[205],[243],[166],[177],
  [187],[77],[8],[150],[93],[181],[143],[9]]
export function mothAim(u){
  return (.001*readTrack(aim,mod(u,1),0,true)-.151)*.83
}
