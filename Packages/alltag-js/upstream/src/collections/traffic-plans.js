import { X, Y, Z, O, hinge } from '../math.js'

// Motor vehicles of the present day, and the signals they obey. Vehicles travel along +Z on axles along X.
// roll is one turn of the wheels, turn moves the front wheels, .5 is straight on.
const signs=[-1,1]

export const specs={
  // Small five-door hatchback, 4 m long.
  cityCar: {family:'street',size:[2.02,1.468,4.09],state:{roll:0,turn:.5},
    measures:{radius:.31,tread:.19,track:.735,axles:[-1.27,1.27],half:.87,ends:[-2.0,2.05],sill:.21,belt:.92,roof:1.47,seat:.52}},
  // High-roofed delivery van without rear windows.
  parcelVan: {family:'street',size:[2.34,2.36,5.486],state:{roll:0,turn:.5},
    measures:{radius:.34,tread:.21,track:.86,axles:[-1.62,1.68],half:1.0,ends:[-2.75,2.70],sill:.26,belt:1.18,roof:2.36,seat:.95}},
  // Low-floor town bus with three doors on the -X side, for traffic on the right.
  townBus: {family:'street',size:[2.86,3.045,12.046],state:{roll:0,turn:.5},
    measures:{radius:.48,tread:.28,track:1.08,axles:[-2.75,3.15],half:1.275,ends:[-6,6],sill:.29,belt:1.02,roof:2.95,seat:.80}},
  // Signal on a post at the kerb. It faces the oncoming traffic along +Z; a small head repeats it at eye level.
  // aspect 0 is red, .5 amber, 1 green; walk 0 the red and 1 the green figure; side swings the pedestrian head from -X, 0, to +X, 1.
  signalPost: {family:'street',size:[.355,3.30,.475],state:{aspect:0,walk:0,side:0},
    measures:{radius:.05,height:3.30,lamps:[3.10,2.84,2.58],repeater:[1.62,1.51,1.40],figures:[2.29,2.06],lens:.10}},
}
export function pose(plan,state,{rigs,anchor,contact,surface,box,spaces,result}) {
  const m=plan.measures,R=m.radius,spin=state.roll*2*Math.PI,[z0,z1]=m.ends??O,car=plan.kind==='cityCar',bus=plan.kind==='townBus'
  if (!Object.hasOwn(specs,plan.kind)) throw new RangeError('traffic: unknown kind '+plan.kind)
  if (plan.kind==='signalPost') {
    // A lit lens stands proud of the dark one, an unlit one is drawn back behind it.
    const lit=(id,on,rig=v=>v)=>{rigs[id]=rig({x:X,y:Y,z:Z,origin:[0,0,on?0:-.03]})}
    for (const k of [0,1,2]) lit('lamp.'+k,Math.round(state.aspect*2)===k)
    const a=-Math.PI/2+state.side*Math.PI,out=[Math.sin(a),0,Math.cos(a)],right=[Math.cos(a),0,-Math.sin(a)]
    rigs.figures={x:right,y:Y,z:out,origin:[0,0,0]}
    for (const k of [0,1]) lit('figure.'+k,Math.round(state.walk)===k,f=>({x:right,y:Y,z:out,origin:out.map(v=>v*f.origin[2])}))
    contact('foot',O,'fixed',.09);anchor('signal','read',[0,m.lamps[1],.2],'fixed',Z,Y);anchor('button','hand',[0,1.05,.07],'fixed',Z,Y)
    box('post',[0,m.height/2,0],[.2,m.height,.2]);box('head',[0,m.lamps[1],.08],[.32,.86,.34]);box('stand',[0,1,.55],[.7,2,.7],'fixed',spaces);return
  }
  rigs.rear=hinge(X,spin,O,[0,R,m.axles[0]])
  for (const s of signs) {
    // The front wheels roll about an axle that turns with the steering.
    const a=(state.turn-.5)*.9,yaw=v=>[v[0]*Math.cos(a)+v[2]*Math.sin(a),v[1],v[2]*Math.cos(a)-v[0]*Math.sin(a)],f=hinge(X,spin,O,O)
    rigs['front.'+s]={x:yaw(f.x),y:yaw(f.y),z:yaw(f.z),origin:[s*m.track,R,m.axles[1]]}
    for (const [i,z] of m.axles.entries()) {
      contact('wheel.'+i+'.'+s,[s*m.track,0,z],'fixed',m.tread/2)
      box('wheel.'+i+'.'+s,[s*m.track,R,z],[m.tread+.02,2*R,2*R])
    }
    anchor('headlamp.'+s,'mount',[s*m.half*.72,car?.66:bus?.62:.86,z1-.06],'fixed',Z,Y)
  }
  // Seat of the driver, left of the middle.
  anchor('driver','seat',[m.half*.45,m.seat,bus?4.75:car?.02:.86],'fixed',Z,Y)
  surface('roof',[0,m.roof,bus?0:car?-.6:-.9],[m.half*1.3,(z1-z0)*(car?.3:.55)])
  box('body',[0,(m.sill+m.roof)/2,(z0+z1)/2],[2*m.half,m.roof-m.sill,z1-z0])
  if (bus) for (const [i,z] of [4.75,.55,-4.35].entries()) box('door.'+i,[-m.half-.45,1,z],[.9,2,1.2],'fixed',spaces)
  box('travel',[0,m.roof/2,z1+1],[2*m.half,m.roof,2],'fixed',spaces)
  result.travel=spin*R
}
