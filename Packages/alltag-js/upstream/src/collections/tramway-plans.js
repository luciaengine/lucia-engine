import { X, Y, Z, O, hinge } from '../math.js'

// Two-axled electric tram of about 1905 with open platforms. The cars travel along +Z on metre gauge, y = 0 is the top of the rail.
const signs=[-1,1]
const car={radius:.40,axles:[-.95,.95],gauge:.53,half:1.0,saloon:2.75,ends:4.05,floor:.80,apron:1.58,eaves:2.56,roof:3.16,bench:1.24,windows:5}

export const specs={
  // roll is one turn of the wheels. pole raises the trolley pole from the roof to a wire at 7 m.
  tramMotorCar: {family:'street',size:[2.32,5.425,8.53],state:{roll:0,pole:.52},measures:{...car,motor:1,mast:3.30,length:4.60,travel:.90}},
  // Trailer without motor, pole and lamps.
  tramTrailer: {family:'street',size:[2.32,3.15,8.53],state:{roll:0},measures:{...car,motor:0}},
}
export function pose(plan,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
  if (!Object.hasOwn(specs,plan.kind)) throw new RangeError('Unknown tramway object '+plan.kind)
  const m=plan.measures,spin=state.roll*2*Math.PI
  for (const [i,z] of m.axles.entries()) {
    rigs['axle'+i]=hinge(X,spin,O,[0,m.radius,z])
    for (const s of signs) {
      contact('wheel.'+i+'.'+s,[s*m.gauge,0,z],'fixed',.03)
      box('wheel.'+i+'.'+s,[s*m.gauge,m.radius,z],[.12,2*m.radius,2*m.radius])
    }
  }
  if (m.motor) {
    const a=state.pole*m.travel,tip=[0,m.mast+m.length*Math.sin(a),-m.length*Math.cos(a)]
    // The pole trails behind its base; the wheel at its tip runs under the wire.
    rigs.pole=hinge(X,a,O,[0,m.mast,0])
    anchor('wire','joint',[0,.05,-m.length],'pole',Y,Z)
    result.wire=tip[1]+.05*Math.cos(a)
    anchor('driver','support',[0,m.floor,3.45],'fixed',Z,Y)
    anchor('controller','hand',[-.34,1.86,3.72],'fixed',Y,Z)
  }
  for (const s of signs) {
    for (let i=0;i<8;i++) anchor('seat.'+s+'.'+i,'seat',[s*.70,m.bench,(i-3.5)*.62],'fixed',[-s,0,0],Y)
    for (const e of signs) anchor('step.'+s+'.'+e,'support',[s*.98,.42,e*3.08],'fixed',[s,0,0],Z)
    anchor('coupling.'+s,'joint',[0,.56,s*4.24],'fixed',[0,0,s],Y)
    box('side.'+s,[s*(m.half-.03),(m.floor+m.eaves)/2,0],[.10,m.eaves-m.floor,2*m.saloon])
    box('bench.'+s,[s*.70,1.03,0],[.48,.46,2*m.saloon-.1])
    box('apron.'+s,[0,(m.floor+m.apron)/2,s*3.78],[1.7,m.apron-m.floor,.60])
  }
  surface('aisle',[0,m.floor,0],[.88,2*m.ends-.8])
  box('frame',[0,.62,0],[1.7,.30,7.9])
  box('roof',[0,(m.eaves+m.roof)/2,0],[2.31,m.roof-m.eaves,8.3])
  box('travel',[0,1.6,5.2],[2.4,3.2,1.9],'fixed',spaces)
  access(.9,8)
  result.travel=spin*m.radius
}
