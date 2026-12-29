import {clamp,mod} from './frame.js'

// Side-view head-to-torso silhouette samples from licensed foraging clips.
// headDip=0 is the raised scan; 1 is the low, bill-near-substrate posture.
// Foot phase is deliberately not included: the sparrow feet are occluded.
const ground=Object.freeze({
  'house-sparrow':Object.freeze({
    period:5,loop:true,headAngle:-.18,
    samples:Object.freeze([
      [0,.82],[1.9,.88],[2.0,.90],[2.1,.58],[2.25,.25],[2.4,.28],
      [2.5,.87],[3.0,.84],[5,.82],
    ]),
  }),
  'carrion-crow':Object.freeze({
    period:7.6,loop:true,headAngle:-.16,
    samples:Object.freeze([
      [0,.86],[5.4,.86],[5.6,.68],[5.8,.24],[6.0,.16],[6.6,.14],
      [7.0,.14],[7.3,.14],[7.43,.34],[7.55,.796],[7.6,.86],
    ]),
  }),
})

// Adult waterline motion remains shallow in the source clips. Values are
// model-height fractions (heave) and radians (pitch/dip), not hidden paddle
// rates; underwater leg motion continues to use the existing family profile.
const water=Object.freeze({
  mallard:Object.freeze({heave:.016,pitch:.012,dip:.03,headDip:.10}),
  'greylag-goose':Object.freeze({heave:.012,pitch:.01,dip:.022,headDip:.08}),
})

export function birdGroundTrack(key) {
  return ground[key]??null
}

export function birdWaterTrack(key) {
  return water[key]??null
}

export function sampleBirdGroundTrack(key,time,out={}) {
  const track=ground[key]
  if(!track)return null
  if(!Number.isFinite(time))throw new TypeError('Expected finite track time')
  const t=track.loop?mod(time,track.period):clamp(time,0,track.period)
  const samples=track.samples
  let lo=0
  while(lo<samples.length-2&&t>samples[lo+1][0])lo++
  const a=samples[lo],b=samples[lo+1],u=(t-a[0])/(b[0]-a[0])
  out.headDip=a[1]+(b[1]-a[1])*u
  out.action=key==='carrion-crow'?(t>=5.7?'Looking around':'Foraging'):
    out.headDip>.72?'Pecking':'Foraging'
  return out
}

// Time is the source frame, relative to the first retained observation.
// A short fitted return at the end of each take closes the pose on seek.
// Pigeon Vicon, 100 Hz. Body-relative yaw, head pitch and roll in mrad,
// anterior and lateral offsets in mm. The neck resolves the translation.
const steady=[
  [0,392,-166,65,11,-11],[54,430,-163,73,9,-13],
  [61,56,-85,-161,8,-12],[86,86,-85,-168,16,-12],
  [89,70,-146,-163,16,-12],[94,-40,-402,-120,18,-10],
  [99,-60,-422,-113,22,-7],[139,-14,-409,-111,20,-8],
  [147,142,-294,261,17,-5],[183,165,-305,273,17,-5],
  [191,115,-107,467,15,5],[203,138,-101,483,19,11],
  [212,151,-115,457,18,9],[217,114,-175,163,17,6],
  [219,112,-177,121,17,4],[244,117,-166,122,20,0],
  [253,259,-34,15,5,-4],[266,273,-53,5,15,-11],
  [297,278,-49,20,12,-11],[300,188,-72,-16,12,-10],
  [304,-136,-92,-130,9,-7],[307,-256,-59,-155,8,-4],
  [337,-241,-62,-147,11,-4],[339,-313,-47,-142,10,-4],
  [343,-632,21,-121,2,-2],[345,-709,42,-105,-3,1],
  [357,-687,36,-108,2,15],[371,-675,37,-98,2,12],
  [373,-731,47,-87,0,12],[378,-1100,139,-31,-12,10],
  [382,-1166,170,-10,-20,10],[420,-1121,172,-11,-18,9],
  [422,-1050,168,-10,-17,7],[427,-604,150,-30,-14,3],
  [430,-537,146,-30,-12,1],[461,-530,138,-34,-8,0],
  [464,-625,159,-41,-10,0],[468,-946,213,-21,-18,1],
  [471,-1021,232,-6,-22,3],[502,-991,231,-4,-21,3],
  [505,-854,206,-39,-20,1],[509,-380,119,-101,-15,-5],
  [512,-303,101,-118,-10,-8],[568,-319,95,-130,-9,-9],
  [571,-411,119,-139,-10,-9],[574,-680,178,-79,-14,-6],
  [577,-951,223,82,-19,-4],[580,-1030,255,256,-23,-2],
  [583,-926,298,331,-23,0],[587,-737,233,192,-20,3],
  [595,-754,176,97,-17,6],[624,-745,176,91,-17,4],
  [639,-191,-46,25,-2,0],[653,392,-166,65,11,-11]
]
const moving=[
  [0,-745,164,-32,-24,7],[4,-739,122,-1,-24,8],
  [9,-884,-76,66,-20,23],[15,-771,-101,76,-14,37],
  [34,-375,-101,64,0,25],[51,-191,-105,60,-9,10],
  [58,-140,-90,56,-15,6],[70,-95,-69,24,13,17],
  [80,-52,-62,20,-11,15],[88,-163,-53,29,-29,13],
  [96,48,-16,-26,0,7],[100,33,-22,-32,12,5],
  [115,81,-13,-36,-24,4],[122,188,15,-16,-8,-3],
  [128,141,9,-20,8,2],[144,-95,28,-18,-29,7],
  [150,-200,32,-15,-21,13],[158,-136,23,-15,4,18],
  [174,93,34,-17,-19,11],[182,-217,-29,185,-8,17],
  [188,-136,-36,184,5,24],[196,-62,-31,196,1,26],
  [217,-87,-21,193,-24,23],[229,-155,-31,185,12,22],
  [236,-156,-41,173,1,18],[246,-88,-24,179,-22,18],
  [253,320,-17,65,-11,-1],[256,361,-35,54,1,-9],
  [262,273,-49,53,10,-8],[279,50,-32,52,-24,1],
  [285,-295,-69,151,-10,19],[287,-344,-75,159,-3,26],
  [293,-313,-80,151,8,34],[307,-148,-68,152,-23,28],
  [311,-26,-114,121,-15,19],[315,-3,-167,87,6,13],
  [320,-34,-180,65,20,14],[325,-106,-175,68,9,20],
  [340,-203,-166,75,-18,16],[347,-517,-19,115,-5,28],
  [353,-445,-16,123,2,32],[370,-186,-15,134,-18,29],
  [372,-76,-16,123,-19,25],[376,292,-4,85,-12,8],
  [378,356,4,74,-7,-1],[386,261,-12,48,5,-5],
  [395,135,3,67,-8,6],[407,21,29,63,-27,6],
  [413,-293,-70,121,-14,20],[416,-350,-101,137,0,31],
  [422,-315,-114,137,10,38],[440,-148,-109,129,-8,29],
  [442,-74,-103,119,-8,25],[446,256,-44,80,-3,8],
  [448,336,-29,76,-1,1],[475,312,-29,76,-2,2],
  [490,-246,81,12,-15,6],[505,-745,164,-32,-24,7]
]
// Height loss of the centroid of the four head markers, normalised.
// The bill-to-surface solve determines the final range.
const inspect=[
  [0,0],[35,24],[43,113],[52,132],[77,310],[106,225],
  [114,220],[122,266],[139,250],[143,315],[148,504],[154,823],
  [161,1000],[164,950],[171,698],[180,404],[189,300],[200,276],
  [204,235],[214,107],[227,76],[243,67],[251,0],[264,0],
  [274,0],[280,0]
]

// Barn owl, frames 7084–7589 at 25 Hz. Heading estimated from the eyes,
// crown and projected facial disc. Lanes 2–4: nod, roll and crown height.
const disc=[
  [0,-213,23,83,0],[24,-278,-19,64,-15],[44,-217,0,85,11],
  [47,-249,2,83,19],[49,-471,-46,72,37],[52,-877,-39,49,52],
  [57,-903,-32,23,75],[64,-1051,-30,13,91],[66,-1175,-25,0,98],
  [69,-1343,14,0,108],[90,-1343,14,0,108],[94,-1182,-26,0,102],
  [96,-808,-88,0,88],[97,-486,-96,0,61],[98,-268,-48,17,42],
  [99,-148,-14,42,18],[101,-155,-6,38,12],[112,-181,3,42,33],
  [130,-169,0,38,39],[134,-164,0,38,37],[136,1,-17,38,43],
  [137,196,-15,24,43],[139,653,-54,16,31],[141,999,-95,0,0],
  [142,1141,-123,0,-12],[145,1102,-117,0,-33],[155,1200,-124,0,-38],
  [163,1178,-112,0,-38],[170,654,-67,0,14],[222,779,-68,0,36],
  [324,612,-99,0,30],[440,508,-28,0,54],[457,487,-14,0,59],
  [458,236,-22,43,72],[459,5,0,87,82],[460,-315,-27,62,93],
  [462,-870,11,39,86],[464,-953,8,7,82],[473,-933,-1,8,93],
  [500,-912,-58,17,42],[503,-448,-212,65,21],[505,-192,-152,133,-24],
  [512,-213,23,83,0]
]

// Great tit, frames 490–549 at 25 Hz. Bill heading and elevation.
const tit=[
  [0,702,-66],[5,694,-70],[6,642,83],[8,492,224],
  [11,481,241],[13,536,402],[20,541,401],[21,588,283],
  [32,612,274],[33,342,153],[34,0,32],[38,6,23],
  [39,-273,-7],[40,-716,-35],[46,-728,-32],[52,-694,92],
  [59,-681,133],[68,-636,105],[71,-214,82],[74,309,14],
  [77,702,-66]
]
// Sparrow, frames 448–579 at 30 Hz. Bib centroid relative to crown width.
const sparrow=[
  [0,764,-111],[18,776,-97],[20,580,-97],[21,268,-92],
  [22,106,-85],[31,-4,-79],[32,-101,-78],[33,-548,-73],
  [42,-646,-56],[43,-564,-52],[55,-560,-88],[57,216,-113],
  [59,409,-88],[79,456,-87],[82,333,-96],[84,-573,-70],
  [85,-682,-39],[92,-614,9],[94,-693,38],[95,-531,50],
  [97,-657,56],[111,-618,14],[112,-601,-35],[113,-184,-70],
  [114,-78,-81],[121,14,-90],[122,603,-82],[125,628,3],
  [131,608,15],[153,764,-111]
]
// Wagtail, frames 1624–1896 at 25 Hz. Tail tangent on the lateral view.
const wag=[
  [0,184],[4,166],[8,227],[12,374],[16,266],
  [20,316],[24,284],[28,-96],[36,214],[40,299],
  [44,132],[56,410],[64,343],[96,426],[100,514],
  [140,587],[144,660],[152,638],[156,784],[160,705],
  [164,547],[168,501],[172,550],[176,464],[196,525],
  [200,441],[232,501],[236,566],[240,493],[264,515],
  [272,449],[294,449],[306,227],[315,184]
]

// Non-uniform monotone Hermite interpolation keeps long fixations still
// without rounding off the short saccades between them.
function interval(rows,t){
  let a=0,b=rows.length-1
  while(b-a>1){
    const mid=(a+b)>>1
    if(rows[mid][0]<=t)a=mid
    else b=mid
  }
  return a
}
function slope(a,b){
  return a*b>0?2*a*b/(a+b):0
}
function channel(rows,i,t,k){
  const a=rows[i],b=rows[i+1],before=rows[i-1],after=rows[i+2]
  const dt=b[0]-a[0],u=(t-a[0])/dt,v=1-u,d=(b[k]-a[k])/dt
  const p=before?slope((a[k]-before[k])/(a[0]-before[0]),d):0
  const q=after?slope(d,(after[k]-b[k])/(after[0]-b[0])):0
  return a[k]+u*u*(3-2*u)*(b[k]-a[k])+u*v*dt*(v*p-u*q)
}

export function pigeonDip(seconds){
  // The main contact precedes the next step on the 3.2 s feeding route.
  const tick=mod((seconds+.816)*100,320)
  return tick>=280?0:channel(inspect,interval(inspect,tick),tick,1)*.001
}

function samplePigeon(out,seconds,walk,weight){
  const data=walk?moving:steady
  const t=mod(seconds*100,data[data.length-1][0]),j=interval(data,t)
  out.yaw+=weight*.001*channel(data,j,t,1)
  out.pitch+=weight*.001*channel(data,j,t,2)
  out.roll+=weight*.001*channel(data,j,t,3)
  // The walking rig already holds the eye over the print longitudinally.
  out.bend+=weight*(walk?-.0021:-.0096)*channel(data,j,t,4)
  out.turn-=weight*.0086*channel(data,j,t,5)
}

export function pigeonGaze(out,seconds,walk) {
  out.yaw=out.pitch=out.roll=out.bend=out.turn=0
  if(walk<1)samplePigeon(out,seconds,false,1-walk)
  if(walk>0)samplePigeon(out,seconds,true,+walk)
  return out
}

export function wagtailPitch(time) {
  const t=mod(time*25,315)
  // Leave clearance for the much longer outer rectrices on a flat patch.
  return -.096+.616*channel(wag,interval(wag,t),t,1)*.001
}

export function perchedGaze(entry){
  const {key,profile,length}=entry
  const owl=profile==='owl',raptor=['kite','soar','falcon','hawk'].includes(profile)
  const parus=key==='great-tit'||key==='blue-tit'
  const take=owl||raptor?disc:parus||profile==='nuthatch'||profile==='round'?tit:sparrow
  const scale=owl?1:raptor?.431:parus||key.endsWith('-sparrow')?1:profile==='woodpecker'?.617:.83
  const rate=take===disc?25:take===tit?25:30
  const clock=key==='barn-owl'||key==='great-tit'||key==='house-sparrow'?rate:
    rate*clamp(Math.pow((owl||raptor?.35:.15)/length,.279),.64,1.08)
  const out={yaw:0,pitch:0,roll:0,lift:0}
  return function gaze(time) {
    const t=mod(time*clock,take[take.length-1][0]),i=interval(take,t)
    out.yaw=.001*scale*channel(take,i,t,1)
    out.pitch=.001*scale*channel(take,i,t,2)
    if(take===disc){
      out.roll=.001*scale*channel(take,i,t,3)
      out.lift=.001*scale*channel(take,i,t,4)
    }
    return out
  }
}
