import { X, Y, Z, O, hinge, compose, unit, sub, clamp } from '../math.js'

// Shop front and house entrance about 1900. Wall pieces hang on the plane
// z = 0 and face +Z. The bicycle rides towards +Z.
const signs=[-1,1]

export const specs = {
  // Painted board with a moulded frame. arch turns the low swept crest into a full pointed arch. Lettering is a panel.
  signBoard: {family:'street',size:[1,1.45,.04],measures:{width:1,height:1.45,crest:.10,arch:0,
    panels:[{id:'lettering',at:[0,.68,.0365],width:.89,height:1.25,yaw:0}]}},
  enamelSign: {family:'street',size:[.60,.40,.021],measures:{width:.60,height:.40,
    panels:[{id:'enamel',at:[0,.20,.0168],width:.54,height:.34,yaw:0}]}},
  // Glazed oak case with pinned notices.
  noticeCase: {family:'street',size:[.66,.92,.083],state:{door:0},measures:{width:.66,height:.92,depth:.07}},
  // Three pull knobs on one brass plate, one bell for each floor.
  bellPull: {family:'street',size:[.21,.15,.062],state:{pull:0},measures:{pitch:.062,travel:.022}},
  bootScraper: {family:'street',size:[.40,.235,.05],measures:{blade:[.27,.045],top:.16}},
  // Diamond frame, rod brake and mudguards. roll is one turn of the wheels, turn swings the fork from left to right.
  roadsterBicycle: {family:'street',size:[.56,1.034,1.822],state:{roll:0,turn:.5},
    measures:{radius:.35,rear:-.46,front:.63,crank:[0,.285,-.01],headLow:[0,.655,.44],headTop:[0,.80,.395],saddle:[0,1.0,-.235],gear:2.4,lock:.7}},
  // Stepped window pyramid of wrapped cartons.
  cartonPyramid: {family:'street',size:[.938,.56,.13],measures:{rows:7,carton:[.13,.08,.12]}},
  // Cones of refined sugar in blue paper.
  sugarLoaves: {family:'street',size:[.458,.40,.236],measures:{height:.40,radius:.075,pitch:.15}},
}
/** Measures a caller may set through planObject(kind,{measures}), with their limits. */
export const adjust={
  signBoard:{width:[.3,3],height:[.3,3],crest:[0,1.2],arch:[0,1]},
  enamelSign:{width:[.12,1.6],height:[.08,1.2]},
  noticeCase:{width:[.4,1.4],height:[.4,1.6]},
  cartonPyramid:{rows:[2,12]},
}
export function fit(plan) {
  const m=plan.measures,[panel]=m.panels??[]
  if (plan.kind==='signBoard') {
    if (m.crest>m.height*.8) throw new RangeError('The crest leaves no board')
    if (m.height-m.crest-.10<.0001) throw new RangeError('The crest leaves no room for lettering')
    plan.size=[m.width,m.height,.04]
    Object.assign(panel,{at:[0,(m.height-m.crest)/2,.0365],width:m.width-.11,height:m.height-m.crest-.10})
  } else if (plan.kind==='enamelSign') {
    plan.size=[m.width,m.height,.021]
    Object.assign(panel,{at:[0,m.height/2,.0168],width:m.width-.06,height:m.height-.06})
  } else if (plan.kind==='noticeCase') plan.size=[m.width,m.height,m.depth+.013]
  else if (plan.kind==='cartonPyramid') {
    if (!Number.isInteger(m.rows)) throw new RangeError('Expected whole rows of cartons')
    plan.size=[m.rows*(m.carton[0]+.004),m.rows*m.carton[1],.13]
  }
}
/** Hung pieces touch the wall near their corners and stand on the lower edge until a host hangs them. */
const wall=(contact,w,h)=>{
  for (const i of signs) for (const j of signs) contact('wall.'+i+'.'+j,[i*(w/2-.03),h/2+j*(h/2-.03),0],'fixed',.01,true,'wall',Z,Y)
  for (const i of signs) contact('foot.'+i,[i*(w/2-.03),0,.02],'fixed',.01)
}
const poses = {
  signBoard(m,s,{anchor,contact,box,access}) {
    wall(contact,m.width,m.height-m.crest)
    anchor('face','mount',[0,m.height/2,0],'fixed',Z,Y)
    access(.6,m.width)
    box('board',[0,m.height/2,.025],[m.width,m.height,.05])
  },
  enamelSign(m,s,{anchor,contact,box,access}) {
    wall(contact,m.width,m.height)
    anchor('face','mount',[0,m.height/2,0],'fixed',Z,Y)
    access(.6,m.width)
    box('plate',[0,m.height/2,.01],[m.width,m.height,.02])
  },
  noticeCase(m,state,{rigs,anchor,contact,box,access}) {
    const x=-m.width/2+.012,z=m.depth
    rigs.door=hinge(Y,-1.9*state.door,[x,0,z])
    wall(contact,m.width,m.height)
    anchor('lock','hand',[m.width/2-.03,m.height/2,z+.012],'door',Z,Y)
    box('case',[0,m.height/2,m.depth/2],[m.width,m.height,m.depth])
    box('door',[0,m.height/2,z],[m.width,m.height,.02],'door')
    access(.6,m.width)
  },
  bellPull(m,state,{rigs,anchor,contact,box,access,result}) {
    rigs.knob=hinge(X,0,O,[0,0,state.pull*m.travel])
    for (const i of signs) {
      contact('wall.'+i,[i*.09,.105,0],'fixed',.01,true,'wall',Z,Y)
      contact('foot.'+i,[i*.09,0,.004],'fixed',.004)
    }
    anchor('knob','hand',[0,.045,.05],'knob',Z,Y)
    box('plate',[0,.075,.02],[.21,.15,.04])
    access(.6,.6)
    result.travel=state.pull*m.travel
  },
  bootScraper(m,s,{anchor,contact,box,access}) {
    for (const i of signs) contact('foot.'+i,[i*m.blade[0]/2,0,0],'fixed',.02)
    anchor('blade','support',[0,m.top,0],'fixed',Z,Y)
    box('scraper',[0,.1,0],[.40,.2,.05])
    access(.4,.5)
  },
  roadsterBicycle(m,state,{rigs,anchor,contact,box,access,spaces,result}) {
    const spin=state.roll*2*Math.PI,R=m.radius,low=m.headLow,top=m.headTop,axis=unit(sub(top,low))
    rigs.steer=hinge(axis,(.5-state.turn)*2*m.lock,low)
    rigs.front=compose(rigs.steer,hinge(X,spin,[0,R,m.front]))
    rigs.rear=hinge(X,spin,[0,R,m.rear])
    rigs.crank=hinge(X,spin/m.gear,m.crank)
    for (const i of signs) rigs['pedal.'+i]=compose(rigs.crank,hinge(X,-spin/m.gear,[i*.13,m.crank[1],m.crank[2]+i*.17]))
    contact('tyre.rear',[0,0,m.rear],'fixed',.018)
    contact('tyre.front',[0,0,m.front],'fixed',.018,state.turn===.5)
    anchor('saddle','seat',m.saddle,'fixed',Z,Y)
    for (const i of signs) {
      anchor('grip.'+i,'hand',[i*.275,1.0,.20],'steer',Z,Y)
      anchor('pedal.'+i,'foot',[i*.13,m.crank[1]+.015,m.crank[2]+i*.17],'pedal.'+i,Z,Y)
    }
    box('wheel.rear',[0,R,m.rear],[.06,2*R,2*R])
    box('wheel.front',[0,R,m.front],[.06,2*R,2*R],'steer')
    box('frame',[0,.62,-.02],[.14,.75,.75])
    box('bars',[0,1.02,.29],[.60,.12,.32],'steer')
    box('travel',[0,.9,0],[.8,1.8,2.6],'fixed',spaces)
    access(.4,.8)
    result.travel=spin*R
  },
  cartonPyramid(m,s,{four,surface,box,anchor,access}) {
    const [w,h,d]=m.carton
    four(m.rows*w/2-.02,d/2-.01)
    surface('top',[0,m.rows*h,0],[w,d])
    anchor('top','support',[0,m.rows*h,0],'fixed',Z,Y)
    access(.5)
    for (let j=0;j<m.rows;j++) box('row.'+j,[0,(j+.5)*h,0],[(m.rows-j)*(w+.004),h,d])
  },
  sugarLoaves(m,s,{contact,box,anchor,access}) {
    anchor('tip','hand',[0,m.height*.8,.04],'fixed',Z,Y)
    access(.5)
    for (let i=0;i<3;i++) contact('loaf.'+i,[(i-1)*m.pitch,0,i===1?.04:-.04],'fixed',.05)
    box('loaves',[0,m.height/2,0],[.45,m.height,.24])
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown shopfront object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
/** Height of a board's outline at u = -1 … 1: straight shoulders with a swept crest, blending into a pointed arch. */
export const crestAt=(m,u)=>{
  const k=Math.abs(u),t=clamp((.72-k)/.72),bow=.45
  const swept=t*t*(3-2*t),arch=Math.sqrt(Math.max(0,(1+bow)**2-(k+bow)**2)/(1+2*bow))
  return m.height-m.crest+m.crest*(swept+(arch-swept)*m.arch)
}
