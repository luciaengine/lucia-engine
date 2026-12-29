import { X, Y, Z, O, hinge } from '../math.js'

// Motor vehicles that stand along streets. They travel along +Z on axles along X.
// roll is one turn of the wheels. The seed picks the paint.
const signs=[-1,1],TAU=2*Math.PI

export const specs = {
  // Two-door saloon about 1936 with separate wings, running boards and a spare wheel on the tail.
  prewarSaloon: {family:'street',size:[1.36,1.42,3.26],state:{roll:0},
    measures:{radius:.31,axles:[-1.05,1.05],track:.56,belt:.92,roof:1.41,half:.53,seat:.52,tail:-1.48,nose:1.52}},
  // Bonneted lorry about 1936 with a timber bed and drop sides.
  dropsideLorry: {family:'street',size:[2.05,2.06,5.51],state:{roll:0},
    measures:{radius:.41,axles:[-1.55,1.75],track:.82,belt:1.34,roof:2.08,half:.72,seat:1.02,bed:1.02,tail:-2.92,nose:2.55}},
  // Five-door hatchback about 2010.
  compactCar: {family:'street',size:[1.99,1.47,4.06],state:{roll:0},
    measures:{radius:.30,axles:[-1.24,1.30],track:.73,belt:.94,roof:1.47,half:.82,seat:.55,tail:-2.00,nose:2.02}},
  // High-roofed delivery van about 2010 without windows behind the cab.
  deliveryVan: {family:'street',size:[2.34,2.37,5.42],state:{roll:0},
    measures:{radius:.34,axles:[-1.62,1.72],track:.86,belt:1.24,roof:2.36,half:.99,seat:.98,tail:-2.66,nose:2.66}},
  // Step-through motor scooter on its centre stand.
  motorScooter: {family:'street',size:[0.67,1.10,1.81],state:{roll:0},
    measures:{radius:.215,axles:[-.62,.62],track:0,seat:.80,grip:[.30,.98,.42]}},
}
export function pose(plan,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
  if (!Object.hasOwn(specs,plan.kind)) throw new RangeError('Unknown motor vehicle '+plan.kind)
  const m=plan.measures,turn=state.roll*TAU,[za,zb]=m.axles,R=m.radius
  for (const [i,id] of ['rear','front'].entries()) rigs[id]=hinge(X,turn,O,[0,R,m.axles[i]])
  result.travel=turn*R
  if (plan.kind==='motorScooter') {
    contact('wheel.rear',[0,0,za],'fixed',.02);contact('wheel.front',[0,0,zb],'fixed',.02)
    for (const s of signs) { contact('stand.'+s,[s*.16,0,-.22],'fixed',.015);anchor('grip.'+s,'hand',[s*m.grip[0],m.grip[1],m.grip[2]],'fixed',[s,0,0],Y) }
    anchor('rider','seat',[0,m.seat,-.18],'fixed',Z,Y);anchor('pillion','seat',[0,m.seat,-.50],'fixed',Z,Y)
    box('body',[0,.52,-.1],[.42,.66,1.5]);box('steering',[0,.92,.42],[.68,.32,.24])
    box('travel',[0,.6,0],[1,1.4,2.6],'fixed',spaces)
    access(.7,1)
    return result
  }
  for (const [i,id] of ['rear','front'].entries()) for (const s of signs) {
    contact('wheel.'+id+'.'+s,[s*m.track,0,m.axles[i]],'fixed',.05)
    box('wheel.'+id+'.'+s,[s*m.track,R,m.axles[i]],[.24,2*R,2*R])
  }
  const lorry=plan.kind==='dropsideLorry',cab=lorry?.62:plan.kind==='deliveryVan'?1.05:plan.kind==='compactCar'?.20:-.05
  for (const s of signs) anchor('seat.'+s,'seat',[s*m.half*.48,m.seat,cab],'fixed',Z,Y)
  if (lorry) { surface('bed',[0,m.bed,-1.45],[1.86,2.76]);box('bed',[0,m.bed+.2,-1.45],[2.0,.5,2.9]) }
  else surface('roof',[0,m.roof,(m.tail+cab)/2],[m.half*1.4,(cab-m.tail)*.55])
  box('body',[0,(R+m.belt)/2,(m.tail+m.nose)/2],[2*m.half,m.belt-R,m.nose-m.tail])
  box('cabin',[0,(m.belt+m.roof)/2,cab-(lorry?0:.3)],[2*m.half*.9,m.roof-m.belt,lorry?1:1.5])
  box('travel',[0,m.roof/2,.6],[2*m.half+.5,m.roof,m.nose-m.tail+1.6],'fixed',spaces)
  access(.9,2)
  return result
}
