import { Vector3 } from 'three'
import { smooth } from './frame.js'
import { readTrack } from './stride-tracks.js'
const {sin,cos,max,sqrt,tanh,PI}=Math

// Shine et al., JEB 2017, Figs. 3–4. Five-percent intervals of stance.
// Unit directions of upper arm and forearm (forward, outward), then
// projected manus pitch and medial angle. Units of .001 and milliradians.
// Each entry combines the sagittal and frontal mean curves.
const walk=[
  [-36,216,464,-174,-267,688],[-133,194,403,-184,-232,733],[-242,175,373,-190,-211,757],
  [-323,159,342,-199,-215,747],[-381,156,291,-202,-243,710],[-434,163,229,-201,-276,668],
  [-492,174,162,-195,-312,634],[-548,185,97,-192,-346,604],[-594,200,36,-192,-370,574],
  [-629,218,-24,-194,-394,543],[-661,232,-87,-197,-426,511],[-691,244,-150,-194,-459,480],
  [-719,251,-214,-190,-497,456],[-746,255,-281,-181,-546,435],[-771,253,-350,-176,-613,408],
  [-791,251,-421,-168,-707,375],[-812,251,-488,-159,-853,347],[-834,257,-522,-142,-1084,351],
  [-859,268,-501,-114,-1445,412],[-879,282,-418,-79,-1868,515],[-889,293,-312,-53,-2185,613]
]
const quick=[
  [-54,117,442,-193,-260,489],[-132,105,399,-194,-246,496],[-227,98,358,-196,-241,497],
  [-326,96,319,-195,-244,492],[-416,97,280,-195,-251,480],[-500,103,234,-190,-267,471],
  [-573,114,182,-184,-288,463],[-635,129,123,-176,-318,454],[-682,144,65,-168,-347,445],
  [-720,159,2,-160,-386,428],[-747,170,-65,-154,-433,403],[-766,177,-136,-152,-487,370],
  [-779,182,-212,-149,-560,335],[-787,183,-284,-147,-651,307],[-794,183,-350,-140,-777,293],
  [-801,180,-394,-128,-941,302],[-810,176,-415,-111,-1171,337],[-822,173,-405,-88,-1452,396],
  [-836,170,-366,-65,-1756,473],[-848,169,-309,-40,-2023,552],[-858,169,-247,-22,-2213,620]
]
const canter=[
  [-97,139,432,-166,-284,333],[-184,133,396,-167,-276,332],[-288,130,358,-169,-271,332],
  [-395,131,319,-169,-267,332],[-497,134,278,-168,-269,332],[-584,138,235,-167,-276,333],
  [-651,141,190,-167,-284,330],[-701,143,136,-165,-305,323],[-738,143,74,-163,-337,311],
  [-761,141,10,-160,-375,293],[-776,138,-62,-156,-433,274],[-787,133,-132,-153,-508,260],
  [-796,132,-201,-146,-607,253],[-804,133,-260,-141,-742,257],[-812,137,-305,-131,-915,272],
  [-822,144,-331,-122,-1134,304],[-834,154,-343,-110,-1403,347],[-846,165,-337,-97,-1682,401],
  [-858,176,-318,-83,-1943,457],[-868,185,-290,-68,-2145,513],[-875,192,-260,-61,-2290,560]
]

// Grebenkov's Kaliningrad Zoo walk. The 12 swings share normalised
// print progress and clearance. The trunk channels are withers, rump
// and nose height after removing each stride's camera drift.
const front=[
  [0,0],[31,23],[66,63],[122,112],[243,132],[398,126],
  [564,99],[735,86],[876,65],[959,30],[1000,0]
]
const rear=[
  [0,0],[32,30],[109,59],[223,80],[346,74],[507,48],
  [624,33],[743,20],[863,12],[958,10],[1000,0]
]
const back=[
  [-52,14,-6],[-51,36,12],[-41,41,2],[-13,15,2],
  [23,-13,7],[30,-33,14],[29,-54,25],[24,-54,37],
  [18,-30,55],[7,4,47],[-1,21,5],[8,32,-35],
  [16,25,-48],[17,12,-41],[7,-14,-44],[-22,-4,-32]
]
export function bearSwing(fore,free,lane){
  return .001*readTrack(fore?front:rear,free,lane)
}
export function bearLift(gait,t,lane){
  const guide=.001*readTrack(back,t,lane,true)
  if(gait==='walk')return .696*guide
  if(gait==='trot')return .883*guide
  // In the canter the body rocks over the coupled middle beat. Keep
  // the measured walk profile only as a secondary movement.
  return .335*guide-.048+.055*cos(2*PI*(t-(lane===1?.537:.831)))
}

export const bearStride={
  walk:{period:1.27,fore:walk,duty:[.646,.646,.63,.63],land:[0,.5,.825,.325],gain:1},
  trot:{period:.725,fore:quick,duty:[.455,.455,.455,.455],land:[0,.5,.802,.302],gain:1.32},
  run:{period:.584,fore:canter,duty:[.397,.397,.397,.397],land:[0,.333,.668,0],gain:1.54}
}

// The paw flattens under load, then the heel lifts about the planted
// toes. Ease the extra rotation into swing as the arm passes the chest.
export function bearRoll(table,u,free){
  const pitch=.001*readTrack(table,u,4)
  const tilt=max(0,-pitch-.318)
  return -1.71*tanh(tilt/1.574)*smooth(.418,.658,u)*(1-smooth(.036,.797,free))
}

// The elbow is the junction of the humerus and forearm. The model
// splits the forearm in two, while the study marks the wrist and toe.
// Preserve both internal lengths when closing the two triangles.
export function makeBearFore(height){
  const axis=new Vector3(),pole=axis.clone(),guide=axis.clone(),upper=axis.clone(),lower=axis.clone()
  const H=height
  function vector(v,table,p,channel,side){
    const x=.001*readTrack(table,p,channel),z=.001*readTrack(table,p,channel+1)*side
    v.set(x,-sqrt(max(.001,1-x*x-z*z)),z).normalize()
  }
  function meet(a,d,b,l,r,side,front){
    axis.subVectors(d,a)
    const span=max(axis.length(),.00001)
    axis.divideScalar(span)
    const along=(l*l-r*r+span*span)/(2*span)
    const reach=sqrt(max(0,l*l-along*along))
    if(front){
      pole.set(axis.y,-axis.x,side*.274).projectOnPlane(axis).normalize()
      // The hind edge of the arm stays behind the load axis. Filter
      // side changes when a nearly extended elbow crosses that axis.
      guide.copy(upper).projectOnPlane(axis)
      guide.multiplyScalar(1/sqrt(guide.lengthSq()+.064))
      pole.lerp(guide,.62*max(0,pole.dot(guide))).normalize()
    }else pole.set(-axis.y,axis.x,side*.052).projectOnPlane(axis).normalize()
    b.copy(a).addScaledVector(axis,along).addScaledVector(pole,reach)
  }
  return (gait,left,p,free,weight,row,A,B,C,D)=>{
    const table=gait.fore
    const side=left?-1:1
    const u=free>0?1-smooth(.086,.862,free):p
    const w=weight*(free>0?1-.83*sin(free*PI)**2:1)
    vector(upper,table,u,0,side)
    vector(lower,table,u,2,side)
    const a=row[0].distanceTo(row[1]),b=row[1].distanceTo(row[2]),c=row[2].distanceTo(row[3])
    let r=(b+c)*(.988-.162*sin(free*PI)**2)
    guide.copy(D).addScaledVector(lower,-r).addScaledVector(upper,-a).sub(A)
    A.x+=w*H*.153*tanh(guide.x/(.153*H))
    A.y+=w*H*.133*tanh(guide.y/(.133*H))
    A.z+=w*H*.079*tanh(guide.z/(.079*H))
    // The paw on this rig is long relative to the measured manus.
    // Allocate the remaining flexion to the extra lower link, keeping
    // the elbow behind the wrist as the heel lifts.
    const hand=guide.copy(A).addScaledVector(upper,a).distanceTo(D)/(b+c)
    r+=w*((b+c)*(.8+.195*tanh((hand-.8)/.191))-r)
    const range=a+r,span=A.distanceTo(D)
    if(span>.918*range){
      const fit=range*(.918+.07*(1-Math.exp((.918-span/range)/.07)))
      A.lerp(D,1-fit/span)
    }
    meet(A,D,B,a,r,side,true)
    meet(B,D,C,b,c,side,false)
  }
}
