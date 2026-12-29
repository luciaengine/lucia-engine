import { readTrack } from './stride-tracks.js'
import { mod, smooth } from './frame.js'

// Grossi et al., control chicken, frames 16–46 and 46–78. Phase since
// either touchdown. Tenths of a pixel relative to a 128 px step:
// eye ahead of shoulder, shoulder elevation, eye above shoulder.
// Repeated/interlaced fields in the study rule out using playback speed.
const chicken=[
  [-108,-20,62],[-33,-16,64],[74,0,40],[118,9,11],
  [161,16,-4],[189,22,-21],[181,19,-30],[164,16,-32],
  [115,12,-30],[64,6,-27],[-3,2,-22],[-65,-2,-18],
  [-134,-4,-16],[-198,-11,-10],[-250,-20,2],[-239,-25,26],
]
export function chickenStep(cycle,lane) {
  return readTrack(chicken,mod(cycle*2,1),lane,true)*.1
}

// Head height in a hen feeding on compost. Three unequal dips, with
// a sideways reach before the second. The last rebound is much quicker.
// The caller chooses duration. Reach to the soil is solved per bird.
const search=[
  [0,0],[.074,.12],[.147,.169],[.201,.446],[.264,.512],
  [.307,.928],[.349,1],[.386,.824],[.469,.758],[.507,.693],
  [.573,.846],[.621,.923],[.691,1],[.727,.937],[.798,.913],
  [.83,1],[.857,.82],[.901,.496],[.933,.382],[.968,.069],[1,0],
]
export function grainDip(u){
  if(u<=0||u>=1)return 0
  let i=0
  while(search[i+1][0]<u)i++
  const a=search[i],b=search[i+1]
  const t=(u-a[0])/(b[0]-a[0])
  return a[1]+(b[1]-a[1])*t*t*(3-2*t)
}

// Indian runner, rear view, four complete cycles. Signed lean measured
// from tail to neck and neck to head, in milliradians. The body changes
// support before the head does. Phase zero is left touchdown.
const runner=[
  [25,43],[70,41],[90,49],[93,46],[84,29],[75,3],[65,-29],[38,-62],
  [-28,-70],[-52,-49],[-70,-36],[-105,-31],[-108,-16],[-76,16],[-51,45],
]
export function runnerLean(cycle,lane) {
  return -.001*readTrack(runner,mod(cycle,1),lane,true)
}

// Gosling, bank and water (Canada goose, resized for farm geese).
// Bill pitch and eye height above the throat afloat, then forward and
// vertical eye travel over the shoulder on land. Milliradians and
// thousandths of projected length. The last row joins the loop.
const gosling=[
  [90,25,4,-97],[69,28,-48,-111],[94,12,-69,-93],[133,17,-51,-36],
  [201,0,-45,15],[135,3,-39,46],[128,-10,-13,30],[-5,-12,3,17],
  [-81,-17,47,8],[-94,-25,64,-8],[-141,-15,49,2],[-167,-12,49,46],
  [-127,7,33,56],[-136,6,16,64],[-105,6,2,61],[-7,16,3,-18],
]
export function goslingScan(t,lane) {
  return readTrack(gosling,mod(t/3.2,1),lane,true)*.001
}

// Sand-side Laysan duckling, f427–472. The bill skims the sand,
// lifts partway through a shuffle, then plants again. Use the same
// gesture on land. Terrain contact is still the bill solver's job.
const dabble=[
  [0],[.453],[.856],[.957],[1],[.905],[.767],[.654],[.571],
  [.509],[.476],[.401],[.329],[.259],[.301],[.561],[.715],
  [.803],[.941],[1],[.936],[.908],[.826],[.771],[.419],[.152],[0],
]
export function ducklingDip(t){
  return Math.min(1,Math.max(0,readTrack(dabble,mod(t,1),0)))
}

// A duckling drops its bill and then reaches over the breast as the
// feet lose support. The exit shows the same low reach in reverse.
// Frames 0–18 and 176–204. Index by immersion so a crossing can stop
// or reverse without an extra clock. Ends have zero correction.
const bank=[
  [0,0],[.019,-.017],[.081,-.075],[.185,-.19],[.258,-.243],
  [.211,-.183],[.142,-.087],[.071,-.034],[.019,-.006],[0,0],
]
export function bankReach(depth,lane){
  return readTrack(bank,depth,lane)
}

// Feral pigeon, Berlin. Remove camera motion using the paving, then
// subtract uniform forward travel from the eye position over one step.
// The first two contacts bracket an almost stationary glance.
const eye=[[218],[139],[59],[-22],[-103],[-177],[-239],[-206],[-96],[45],[168],[215]]
export function pigeonHold(cycle) {
  return .001*readTrack(eye,mod(2*cycle+.337,1),0,true)
}

// A white stork near Cernay. The ankle goes up before it comes forward.
// Progress along the projected print-to-print line, then elevation above
// that line in exposed leg lengths. Both lanes are in thousandths.
const wader=[
  [0,0],[11,37],[36,100],[86,147],[156,168],[249,181],[359,184],
  [476,176],[612,157],[738,119],[848,70],[932,35],[982,8],[1000,0]
]
export function storkStep(swing,lane) {
  return .001*readTrack(wader,swing,lane)
}

const gait=Object.freeze({
  // Cycle frequencies are nominal playback settings. The runner and
  // mallard views bound the pace. The chicken contributes phase shape.
  hen:Object.freeze({cycleHz:1.60,stance:0.59,bodyBob:0.026,headCounter:0.035,roll:0}),
  'domestic-pigeon':Object.freeze({cycleHz:1.92,stance:.679,bodyBob:.036,headCounter:.051,roll:0}),
  'runner-duck':Object.freeze({cycleHz:2.03,stance:0.594,bodyBob:0.021,headCounter:0.052,roll:0.065}),
  'domestic-duck':Object.freeze({cycleHz:1.53,stance:0.58,bodyBob:0.024,headCounter:0.045,roll:0.048}),
  'domestic-drake':Object.freeze({cycleHz:1.53,stance:0.58,bodyBob:0.024,headCounter:0.045,roll:0.048}),
  duckling:Object.freeze({bodyBob:0.014,headCounter:0.028,roll:0}),
  gosling:Object.freeze({bodyBob:0.017,headCounter:0.032,roll:0}),
})

const water=Object.freeze({
  // Only the body silhouette is visible above water in these clips; the
  // hidden paddle rate stays on the family profile in birds.js.
  duckling:Object.freeze({heave:0.012,pitch:0.012,dip:0.008,headDip:0.12}),
  gosling:Object.freeze({heave:0.015,pitch:0.014,dip:0.010,headDip:0.12}),
})

export function yardBirdGait(key) {
  return gait[key]??null
}

export function yardBirdWaterTrack(key) {
  return water[key]??null
}

// Side-view measurements from the white hen in seconds 116–127 of the
// credited sand-bath clip. Fields are (seconds, (bodyY-combY)/bodyHeight,
// bodyBoxWidth/330 px, mean 5 Hz image-difference). The last sample is an
// eased loop seam for the compact 12 s action, not an observed recovery.
const dust=[
  [0,.257,.879,5.925],[1,.334,.882,4.938],[2,.014,1.436,14.119],
  [3,.096,1.112,8.828],[4,.241,1.009,2.822],[5,.276,1.006,1.599],
  [6,.319,1.055,10.559],[7,.368,1.009,6.582],[8,.346,1.167,8.689],
  [9,.311,1.000,4.638],[10,.282,1.045,1.622],[11,.080,1.321,32.862],
  [12,.257,.879,5.925],
]

const dustFields=['headRise','silhouette','motion']
function sample(table,time,out,fields) {
  if(!Number.isFinite(time))throw new TypeError('Expected finite track time')
  const t=Math.max(table[0][0],Math.min(table[table.length-1][0],time))
  let lo=0
  while(lo<table.length-2&&t>table[lo+1][0])lo++
  const a=table[lo],b=table[lo+1],u=(t-a[0])/(b[0]-a[0])
  for(let i=0;i<fields.length;i++)out[fields[i]]=a[i+1]+(b[i+1]-a[i+1])*u
  return out
}

export function sampleHenDustTrack(time,out={}) {
  return sample(dust,time,out,dustFields)
}

// Sofia Zoo, 25 Hz. Height of the upper train edge relative to the
// blue breast and descent of the breast, every fourth frame from 243.
// The male turns during the lift. The rise is clearer than the width.
const raising=[
  [8,275],[10,277],[17,281],[33,289],[53,295],[81,301],[119,316],
  [153,322],[178,329],[199,332],[215,333],[237,340],[251,341]
]
// Lateral and vertical positions of the turkey's wattle during a turn.
// Use the timing of the turn. Projected travel includes body rotation.
const wattle=[
  [297,259],[298,257],[300,255],[304,253],[310,253],[320,251],[336,250],
  [365,243],[397,241],[427,243],[442,243],[454,248],[482,249]
]
// Red comb centre and first visible upper white coverts on the lek.
// Local camera frames 3942–4056 in increments of six. Some increase
// in the area is due to the male turning in place.
const lek=[
  [335,165,73],[335,165,77],[318,150,492],[308,154,828],[283,173,817],
  [274,177,802],[270,177,824],[268,178,968],[269,178,1061],[269,178,851],
  [268,177,820],[268,177,750],[268,178,646],[268,177,592],[268,178,544],
  [268,178,547],[268,177,535],[268,177,544],[267,180,536],[265,180,543]
]
const at=(track,time,lane)=>readTrack(track,Math.min(1,Math.max(0,time)),lane)
const envelope=(q,a,b,c,d)=>smooth(a,b,q)*(1-smooth(c,d,q))
export const peacockTrainRattleHz=25.6
export const peacockTrainShiverHz=10.4
export const peacockWingShakeHz=5.4
export function samplePeacockDisplayTrack(q,out={}) {
  if(!Number.isFinite(q))throw new TypeError('Expected finite track time')
  const rise=Math.min(1,Math.max(0,(at(raising,q/1.92,0)-8)/243))
  const lower=1-smooth(9.49,11.74,q)
  out.raise=rise*lower
  out.spread=envelope(q,.351,2.6,8.8,11.57)
  out.tuck=(at(raising,q/1.92,1)-275)/66*lower
  // Shivering erects the coverts, rattling follows in short bouts.
  out.shiver=envelope(q,.25,.68,1.82,2.63)
  out.rattle=envelope(q,2.76,3.04,4.23,4.48)+envelope(q,5.08,5.37,7.26,7.61)
  out.wing=envelope(q,1.87,2.46,3.16,3.87)+envelope(q,5.52,6,6.42,7.13)
  return out
}

export function sampleCourtship(key,q,out={}) {
  if(key==='indian-peacock'){
    samplePeacockDisplayTrack(q,out)
    out.turn=.173*out.tuck
    out.nod=-.074*out.tuck
    out.body=.019*out.raise
    out.neck=-.156*out.tuck
    return out
  }
  const tom=key==='turkey',black=key==='black-grouse'
  const hold=envelope(q,.38,tom?2.16:black?1.39:2.55,9.52,11.54)
  out.raise=hold
  out.spread=envelope(q,.66,tom?2.73:black?1.69:2.97,9.22,11.19)
  out.body=(tom?-.041:black?.034:.083)*hold
  out.neck=(tom?.143:black?.015:.119)*hold
  out.wing=envelope(q,.68,tom?2.37:2.26,9.17,11.18)
  if(tom) {
    const t=(q-2.56)/3.003
    out.turn=hold*((at(wattle,t,0)-297)*.0031-.274)
    out.nod=hold*((259-at(wattle,t,1))*.006-.212)
  }else{
    const t=(q-(black?.27:2.02))/4.56
    out.turn=hold*((335-at(lek,t,0))*.0061-.157)*(black?1:.411)
    out.nod=hold*((165-at(lek,t,1))*.006+(black?.064:.198))
    if(black)out.spread*=.81+.19*smooth(75,1013,at(lek,t,2))
  }
  return out
}
