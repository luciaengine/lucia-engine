import { X, Y, Z, O, hinge, compose } from '../math.js'

// Horse-drawn carriages about 1820 and a berlin of about 1750. They travel along +Z on axles along X.
const signs=[-1,1],TAU=2*Math.PI

export const specs = {
  // Four-seat coach on C-springs with a box for the driver and a seat behind.
  // roll is one turn of the rear wheels. The front wheels turn 1.4 times with
  // ten spokes, so the loop from 1 back to 0 stays seamless. turn swings the front axle
  // and the pole from left to right, .5 is straight. The lock keeps the wheels
  // clear of the body. open swings one door.
  travellingCoach: {family:'street',size:[1.764,2.509,5.95],state:{roll:0,turn:.5,open:0},
    measures:{lock:.22,axles:[-1.25,1.25],radii:[.70,.50],track:.74,floor:.80,belt:1.32,roof:2.22,half:.96,width:.59,door:.31,box:[0,1.80,1.52],bar:[1.98,.66],pole:4.0}},
  // Older four-seat coach. Its body lies on two leather straps between two perches, without steel springs.
  berlinCoach: {family:'street',size:[1.764,2.353,6.023],state:{roll:0,turn:.5,open:0},
    measures:{lock:.22,axles:[-1.32,1.32],radii:[.70,.50],track:.74,floor:.80,belt:1.36,roof:2.20,half:.92,width:.60,door:.31,box:[0,1.62,1.46],bar:[2.05,.62],pole:4.0,strap:.31,perch:.45}},
  // Closed two-seat carriage without a driver's box. The driver rides a horse.
  postChaise: {family:'street',size:[1.764,2.187,4.95],state:{roll:0,turn:.5,open:0},
    measures:{lock:.22,axles:[-.95,.95],radii:[.70,.50],track:.74,floor:.78,belt:1.26,roof:2.10,half:.66,width:.55,door:.29,bar:[1.52,.62],pole:3.3}},
  // Light open two-wheeler with shafts, resting on its prop. hitched swings the prop up for the road.
  travellingGig: {family:'street',size:[1.644,1.90,3.071],state:{roll:0,hitched:0},
    measures:{radius:.66,track:.68,seat:1.12,shaft:[.30,.98],tip:2.35}},
}
const wheels=(m,state,rigs,contact,box,result)=>{
  const travel=state.roll*TAU*m.radii[0]
  rigs.steer=hinge(Y,(.5-state.turn)*2*m.lock,[0,0,m.axles[1]])
  for (const [i,id] of ['rear','front'].entries()) {
    const on=i?'steer':'fixed',roll=hinge(X,travel/m.radii[i],O,[0,m.radii[i],m.axles[i]])
    rigs[id]=i?compose(rigs.steer,roll):roll
    for (const s of signs) {
      contact('wheel.'+id+'.'+s,[s*m.track,0,m.axles[i]],on,.025)
      box('wheel.'+id+'.'+s,[s*m.track,m.radii[i],m.axles[i]],[.24,2*m.radii[i],2*m.radii[i]],on)
    }
  }
  result.travel=travel
}
const closed=(m,state,{rigs,anchor,contact,surface,box,spaces,result})=>{
  wheels(m,state,rigs,contact,box,result)
  // The door of the +X side hangs on its front post.
  rigs.door=hinge(Y,-state.open*1.7,O,[m.width+.004,m.floor+.05,m.door])
  const [z,x]=m.bar
  for (const s of signs) for (const [k,q] of [['inner',.12],['outer',1]]) anchor('trace.'+k+'.'+s,'joint',[s*x*q,.74,z],'steer',Z,Y)
  anchor('pole','joint',[0,.96,m.pole-.04],'steer',Z,Y)
  anchor('door','hand',[.03,.62,-2*m.door+.06],'door',X,Y)
  surface('roof',[0,m.roof+.08,0],[2*m.width-.2,2*m.half-.3])
  box('body',[0,(m.floor+m.roof)/2,0],[2*m.width+.06,m.roof-m.floor+.12,2*m.half+.06])
  box('carriage',[0,.62,0],[1.3,.26,m.axles[1]-m.axles[0]])
  box('pole',[0,.82,(z+m.pole)/2],[.10,.36,m.pole-z],'steer')
  box('door',[0,.62,-m.door],[.06,1.24,2*m.door],'door')
  box('travel',[0,1.25,.8],[2.4,2.5,m.pole+3.4],'fixed',spaces)
  box('entry',[1.25,1,0],[1.1,2,1.4],'fixed',spaces)
}
const poses = {
  travellingCoach(m,state,api) {
    const {anchor,box}=api
    closed(m,state,api)
    for (const s of signs) {
      anchor('seat.rear.'+s,'seat',[s*.27,1.20,-.58],'fixed',Z,Y)
      anchor('seat.front.'+s,'seat',[s*.27,1.20,.58],'fixed',[0,0,-1],Y)
    }
    anchor('driver','seat',m.box,'fixed',Z,Y)
    anchor('footman','seat',[0,1.62,-1.36],'fixed',Z,Y)
    for (const s of signs) anchor('lamp.'+s,'mount',[s*.715,1.62,.86],'fixed',Z,Y)
    box('box',[0,1.5,1.5],[1.0,1.1,.8]);box('rumble',[0,1.5,-1.36],[.95,1.1,.5])
  },
  berlinCoach(m,state,api) {
    const {anchor,box}=api
    closed(m,state,api)
    for (const s of signs) {
      anchor('seat.rear.'+s,'seat',[s*.27,1.20,-.54],'fixed',Z,Y)
      anchor('seat.front.'+s,'seat',[s*.27,1.20,.54],'fixed',[0,0,-1],Y)
      anchor('footman.'+s,'stand',[s*.24,.985,-1.40],'fixed',Z,Y)
    }
    anchor('driver','seat',m.box,'fixed',Z,Y)
    box('box',[0,1.3,1.55],[1.0,.8,.8]);box('rear',[0,1.1,-1.40],[.95,.5,.4])
  },
  postChaise(m,state,api) {
    closed(m,state,api)
    for (const s of signs) api.anchor('seat.'+s,'seat',[s*.25,1.18,-.30],'fixed',Z,Y)
    for (const s of signs) api.anchor('lamp.'+s,'mount',[s*.675,1.56,.57],'fixed',Z,Y)
  },
  travellingGig(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    rigs.wheels=hinge(X,state.roll*TAU,O,[0,m.radius,0])
    rigs.prop=hinge(X,state.hitched*1.45,[0,.89,.98])
    for (const s of signs) {
      contact('wheel.'+s,[s*m.track,0,0],'fixed',.025)
      box('wheel.'+s,[s*m.track,m.radius,0],[.20,2*m.radius,2*m.radius])
      anchor('shaft.'+s,'joint',[s*m.shaft[0],m.shaft[1],m.tip-.1],'fixed',Z,Y)
      anchor('seat.'+s,'seat',[s*.22,m.seat,-.12],'fixed',Z,Y)
    }
    contact('prop',[0,0,.98],'fixed',.02,!state.hitched)
    surface('seat',[0,m.seat,-.10],[.86,.40])
    box('body',[0,1.2,-.05],[1.0,1.0,1.1])
    box('shafts',[0,m.shaft[1],1.45],[.70,.14,1.8])
    box('travel',[0,1,.9],[2,2,4],'fixed',spaces)
    access(.6,1)
    result.travel=state.roll*TAU*m.radius
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown carriage '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
