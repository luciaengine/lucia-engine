import { X, Y, Z, O, hinge } from '../math.js'

// Travelling about 1900. Users stand at +Z, the cab drives towards +Z.
const signs=[-1,1]

export const specs = {
  // Open four-wheeled cab for two. roll turns the rear wheels once, hood raises the leather top.
  openCab: {family:'street',size:[1.53,1.272,4.61],state:{roll:0,hood:0},
    measures:{rear:.52,front:.38,axles:[-.78,.86],track:.66,seat:.80,box:1.10,floor:.46,
      hinge:[0,1.02,-.46],bow:.78,fold:[2.80,3.32],spread:.48,shaft:3.24,step:[.70,.36,.06]}},
  // Closed cab on the same undercarriage. roll turns the rear wheels once, open swings the door at +X.
  closedCab: {family:'street',size:[1.53,2.02,4.60],state:{roll:0,open:0},
    measures:{rear:.52,front:.38,axles:[-.78,.86],track:.66,seat:.80,box:1.10,floor:.46,
      body:[-1.12,.37],door:[-.42,.16],width:.51,belt:1.16,roof:1.92,shaft:3.24,step:[.70,.36,.06]}},
  // Standing on its long edge, handle up.
  suitcase: {family:'street',size:[.648,.46,.214],measures:{body:[.64,.41,.19],cane:0,handle:.45}},
  hatBox: {family:'street',size:[.372,.316,.361],measures:{radius:.172,lid:.20,handle:.30}},
  gladstoneBag: {family:'street',size:[.453,.376,.238],measures:{frame:.27,handle:.355}},
  // Chocolate or matches from four drawers. pull opens the lowest one.
  coinAutomat: {family:'street',size:[.52,1.82,.384],state:{pull:0},
    measures:{slot:[.115,1.335,.172],drawer:[0,.80,.17],pitch:.085,travel:.075}},
  // Public weighing machine. The hand runs once round the dial up to 120 kg.
  personScale: {family:'street',size:[.52,1.82,.78],state:{load:0},
    measures:{platform:[0,.135,.13],plate:[.44,.44],axis:1.50,face:.022,hand:.155,capacity:120}},
  coatStand: {family:'street',size:[.554,1.90,.635],measures:{hooks:6,height:1.66,ring:.52,radius:.19}},
}
// Wheels, seats, box and shafts of a four-wheeled cab for one horse.
const cab=(m,state,{rigs,anchor,contact,surface,box,access,spaces,result})=>{
  const turn=state.roll*2*Math.PI,[zr,zf]=m.axles
  rigs.rear=hinge(X,turn,O,[0,m.rear,zr])
  rigs.front=hinge(X,turn*m.rear/m.front,O,[0,m.front,zf])
  for (const s of signs) {
    contact('rear.'+s,[s*m.track,0,zr],'fixed',.03)
    contact('front.'+s,[s*m.track,0,zf],'fixed',.03)
    box('rear.'+s,[s*m.track,m.rear,zr],[.16,2*m.rear,2*m.rear])
    box('front.'+s,[s*m.track,m.front,zf],[.16,2*m.front,2*m.front])
    anchor('seat.'+s,'seat',[s*.24,m.seat,-.70],'fixed',Z,Y)
    anchor('step.'+s,'support',[s*m.step[0],m.step[1],m.step[2]],'fixed',Y,Z)
    anchor('trace.'+s,'mount',[s*.36,.62,1.22],'fixed',Z,Y)
    anchor('shaft.'+s,'mount',[s*.27,1.10,m.shaft],'fixed',Z,Y)
    box('shaft.'+s,[s*.31,.86,2.28],[.10,.50,1.95])
  }
  anchor('coachman','seat',[0,m.box,.72],'fixed',Z,Y)
  anchor('reins','hand',[0,1.32,1.02],'fixed',Z,Y)
  surface('floor',[0,m.floor,0],[.80,.42])
  box('box',[0,.92,.80],[.92,.50,.90])
  box('travel',[0,1.1,0],[1.9,2.2,6],'fixed',spaces)
  access(.8,2)
  result.travel=turn*m.rear
}
const poses = {
  openCab(m,state,api) {
    // Four nested leather shells open like a fan around one axle.
    for (let i=0;i<4;i++) api.rigs['bow'+i]=hinge(X,state.hood*i*m.spread,O,m.hinge)
    cab(m,state,api)
    api.box('body',[0,.72,-.45],[1.08,.70,1.50])
    if (state.hood>.5) api.box('hood',[0,1.45,-.62],[1.12,.80,1.20])
  },
  closedCab(m,state,api) {
    const [z0,z1]=m.body,[d0,d1]=m.door
    api.rigs.door=hinge(Y,-state.open*1.25,O,[m.width,m.floor,d1])
    cab(m,state,api)
    api.anchor('door','hand',[.03,m.belt-.075-m.floor,d0-d1+.10],'door',X,Y)
    api.box('body',[0,1.18,(z0+z1)/2],[2*m.width+.06,1.56,z1-z0+.06])
    api.box('entry',[1.15,1,(d0+d1)/2],[1.1,2,.9],'fixed',api.spaces)
  },
  suitcase(m,s,{anchor,four,box,access}) {
    four(.26,.07)
    anchor('handle','hand',[0,m.handle,0],'fixed',Y,X)
    anchor('top','support',[0,m.body[1]+.008,0],'fixed',Y,Z)
    box('case',[0,.21,0],[m.body[0],.42,m.body[2]])
    access(.5,.7)
  },
  hatBox(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) contact('base.'+i,[.15*Math.cos(i*Math.PI/2),0,.15*Math.sin(i*Math.PI/2)],'fixed',.02)
    anchor('handle','hand',[0,m.handle,0],'fixed',Y,X)
    box('box',[0,.12,0],[.36,.24,.36])
    access(.5,.6)
  },
  gladstoneBag(m,s,{anchor,four,box,access}) {
    four(.16,.08)
    anchor('handle','hand',[0,m.handle,0],'fixed',Y,X)
    box('bag',[0,.14,0],[.46,.28,.24])
    access(.5,.6)
  },
  coinAutomat(m,state,{rigs,anchor,four,box,access,result}) {
    four(.20,.13)
    rigs.drawer=hinge(Y,0,O,[m.drawer[0],m.drawer[1],m.drawer[2]+state.pull*m.travel])
    anchor('slot','mount',[m.slot[0]+.029,m.slot[1]+.03,m.slot[2]],'fixed',Z,Y)
    anchor('pull','hand',[0,0,.03],'drawer',Z,Y)
    box('foot',[0,.06,0],[.48,.12,.34])
    box('stem',[0,.40,0],[.20,.56,.20])
    box('case',[0,1.22,0],[.46,1.16,.32])
    access(.6,.9)
    result.open=state.pull*m.travel
  },
  personScale(m,state,{rigs,anchor,four,surface,box,access,result}) {
    four(.21,.31)
    rigs.hand=hinge(Z,-state.load*2*Math.PI,O,[0,m.axis,-.27+.105+m.face])
    anchor('stand','support',m.platform,'fixed',Y,Z)
    anchor('dial','mount',[0,m.axis,-.27+.105],'fixed',Z,Y)
    anchor('rail','hand',[0,1.12,-.10],'fixed',Z,Y)
    surface('platform',m.platform,m.plate)
    box('platform',[0,.067,.05],[.50,.134,.66])
    box('column',[0,.76,-.27],[.20,1.24,.18])
    box('head',[0,m.axis,-.27],[.48,.48,.22])
    access(.6,1)
    result.kilograms=state.load*m.capacity
  },
  coatStand(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) {
      const a=(i+.5)*Math.PI/2
      contact('foot.'+i,[.29*Math.sin(a),0,.29*Math.cos(a)],'fixed',.02)
    }
    for (let i=0;i<m.hooks;i++) {
      const a=i*2*Math.PI/m.hooks,d=[Math.sin(a),0,Math.cos(a)]
      anchor('hook.'+i,'support',[.24*d[0],m.height,.24*d[2]],'fixed',d,Y)
    }
    anchor('umbrella','cargo',[.13,.10,0],'fixed',Y,Z)
    box('foot',[0,.27,0],[.60,.54,.60])
    box('post',[0,1.1,0],[.10,1.1,.10])
    box('hooks',[0,1.72,0],[.60,.34,.60])
    access(.4,.8)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown travel object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}

export const adjust={suitcase:{cane:[0,1]}}
export function fit(plan) {
  if (plan.kind!=='suitcase') return
  const m=plan.measures
  if (!Number.isInteger(m.cane)) throw new RangeError('Expected a whole number for cane')
}
