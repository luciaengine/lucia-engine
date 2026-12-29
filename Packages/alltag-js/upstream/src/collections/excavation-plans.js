import { X, Y, Z, O, hinge } from '../math.js'

// Archaeological field kit. Hand tools lie along +X, their working end at +X.
const signs=[-1,1]
export const bucket={foot:.111,floor:.013,bottomRadius:.108,rim:.289,mouth:.145,pivot:.246,wire:.0024,
  pivotX:.161,rise:.190,drop:2.4101,full:.260}
export const tray={length:.400,depth:.270,height:.110,floor:.010,side:.012,end:.013,holeY:.079,
  holeWidth:.115,holeHeight:.026,full:.054}
/** Inside radius of the pail at height y. */
export const innerRadius=y=>bucket.bottomRadius+(bucket.mouth-bucket.bottomRadius)*(y-bucket.floor)/(.28-bucket.floor)

export const specs = {
  // Moulded builder's pail. bail 0 rests the wire on the rim, 1 lifts it upright.
  digBucket: {family:'garden',size:[.334,.291,.320],state:{fill:0,bail:0,finds:0},measures:{...bucket,capacity:13}},
  trowel: {family:'garden',size:[.271,.080,.066],measures:{blade:[.135,.064],grip:[-.080,.048,0],tip:[.135,.001,0]}},
  dustBrush: {family:'garden',size:[.232,.020,.050],measures:{grip:[-.055,.011,0],tuft:[.114,.0027,0]}},
  // Shallow crate for sorted finds. finds reveals the fragments one by one.
  findsTray: {family:'garden',size:[.402,.110,.272],state:{fill:0,finds:1},measures:{...tray}},
  // Peg lying on one face. Its point belongs 150 mm below grade.
  surveyStake: {family:'garden',size:[.65,.067,.038],measures:{length:.65,half:.019,buried:.15,eye:[.17,.053,0]}},
  // One metre staff with true centimetre marks on the +Z face.
  levelStaff: {family:'garden',size:[.0502,1,.0187],measures:{length:1,width:.05,depth:.018}},
  photoScale: {family:'garden',size:[.30,.004,.035],measures:{length:.30,width:.035,height:.004}},
}

function soil(m,state,{result,rigs,anchor}) {
  const level=m.floor+(m.full-m.floor)*state.fill
  rigs.sediment=hinge(Y,0,O,[0,level,0])
  rigs.finds=rigs.sediment
  anchor('soil','cargo',[0,level,0],'fixed',Y,Z)
  result.level=level
  return level
}
const poses = {
  digBucket(m,state,api) {
    const {result,rigs,anchor,contact,surface,box,access,spaces}=api
    rigs.bail=hinge(X,(1-state.bail)*m.drop,O,[0,m.pivot,0])
    for (const s of signs) {
      contact('foot.x.'+s,[s*m.foot,0,0],'fixed',.006)
      contact('foot.z.'+s,[0,0,s*m.foot],'fixed',.006)
      anchor('pivot.'+s,'joint',[s*m.pivotX,m.pivot,0],'fixed',X,Y)
    }
    anchor('grip','hand',[0,m.rise,0],'bail',X,Y)
    anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    const level=soil(m,state,api),r=innerRadius(level)
    surface('soil',[0,level,0],[r*1.3,r*1.3])
    box('pail',[0,m.rim/2,0],[.316,m.rim,.316])
    box('lift',[0,.35,0],[.40,.70,.40],'fixed',spaces)
    access(.5,.6)
    result.litres=state.fill*m.capacity
  },
  trowel(m,state,{anchor,contact,box,access}) {
    anchor('grip','hand',m.grip,'fixed',[.814955,.579524,0],Y)
    anchor('tip','edge',m.tip,'fixed',X,Y)
    contact('pommel',[-.1192,0,0],'fixed',.004)
    contact('point',[m.blade[0]-.004,0,0],'fixed',.004)
    box('blade',[m.blade[0]/2,.004,0],[m.blade[0],.008,m.blade[1]])
    box('handle',[-.078,.042,0],[.114,.076,.036])
    access(.4,.4)
  },
  dustBrush(m,state,{anchor,contact,box,access}) {
    anchor('grip','hand',m.grip,'fixed',X,Y)
    anchor('bristles','edge',m.tuft,'fixed',X,Y)
    contact('handle',[-.109,0,0],'fixed',.004)
    for (const s of signs) contact('tuft.'+s,[.110,0,s*.012],'fixed',.004)
    box('brush',[0,.0105,0],[.232,.021,.050])
    access(.4,.4)
  },
  findsTray(m,state,api) {
    const {anchor,contact,surface,box,access,spaces}=api
    for (const s of signs) {
      const x=s*(m.length-m.end)/2
      for (const z of signs) contact('corner.'+s+'.'+z,[x,0,z*(m.depth/2-.022)],'fixed',.006)
      anchor('grip.'+s,'hand',[x,m.holeY,0],'fixed',Z,Y)
      box('end.'+s,[x,m.height/2,0],[m.end,m.height,m.depth])
      box('side.'+s,[0,m.height/2,s*(m.depth-m.side)/2],[m.length,m.height,m.side])
    }
    const level=soil(m,state,api)
    surface('soil',[0,level,0],[m.length-2*m.end,m.depth-2*m.side])
    box('floor',[0,m.floor/2,0],[m.length,m.floor,m.depth])
    box('sort',[0,.25,0],[.5,.5,.4],'fixed',spaces)
    access(.5,.6)
  },
  surveyStake(m,state,{anchor,contact,box,access,result}) {
    for (const x of [-.22,.31]) contact('face.'+x,[x,0,0],'fixed',.01)
    anchor('grip','hand',[.08,m.half,0],'fixed',X,Y)
    anchor('tie','mount',m.eye,'fixed',Z,Y)
    anchor('point','edge',[-m.length/2,m.half,0],'fixed',[-1,0,0],Y)
    // Direction points from the ground out along the shaft.
    anchor('grade','joint',[m.buried-m.length/2,m.half,0],'fixed',X,Y)
    box('stake',[.05,m.half,0],[m.length-.1,2*m.half,2*m.half])
    access(.4,.65)
    result.buried=m.buried
  },
  levelStaff(m,state,{anchor,contact,box,access}) {
    for (const s of signs) contact('foot.'+s,[s*.02,0,0],'fixed',.006)
    anchor('grip','hand',[0,.5,0],'fixed',Y,Z)
    anchor('zero','support',[0,0,m.depth/2],'fixed',Z,Y)
    anchor('one','support',[0,m.length,m.depth/2],'fixed',Z,Y)
    box('staff',[0,m.length/2,0],[m.width,m.length,m.depth])
    access(.6,.5)
  },
  photoScale(m,state,{anchor,contact,box,access}) {
    for (const s of signs) contact('end.'+s,[s*.145,0,0],'fixed',.006)
    anchor('grip','hand',[0,.002,0],'fixed',X,Y)
    anchor('zero','support',[-m.length/2,m.height,0],'fixed',X,Y)
    anchor('end','support',[m.length/2,m.height,0],'fixed',X,Y)
    box('rule',[0,m.height/2,0],[m.length,m.height,m.width])
    access(.4,.4)
  },
}

export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown excavation object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
