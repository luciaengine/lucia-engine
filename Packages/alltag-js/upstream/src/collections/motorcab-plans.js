import { X, Y, Z, O, hinge } from '../math.js'

// Motor cab of about 1908: upright brass radiator, open driver's seat, closed body with a leather rear. It travels along +Z.
const signs=[-1,1]

export const specs={
  // roll is one turn of the wheels, open swings the door at +X, flag tips the arm of the taximeter.
  motorLandaulet: {family:'street',size:[1.622,2.10,3.815],state:{roll:0,open:0,flag:0},
    measures:{radius:.41,axles:[-1.27,1.43],track:.68,floor:.68,belt:1.30,roof:2.07,half:.62,back:-1.52,rear:-.64,front:-.06,dash:.84,nose:1.66,seat:1.06,bench:1.08,board:.42,meter:[.47,1.42,.16]}},
}
export function pose(plan,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
  if (!Object.hasOwn(specs,plan.kind)) throw new RangeError('Unknown motor cab '+plan.kind)
  const m=plan.measures,turn=state.roll*2*Math.PI,R=m.radius
  for (const [i,id] of ['rear','front'].entries()) {
    rigs[id]=hinge(X,turn,O,[0,R,m.axles[i]])
    for (const s of signs) {
      contact('wheel.'+id+'.'+s,[s*m.track,0,m.axles[i]],'fixed',.03)
      box('wheel.'+id+'.'+s,[s*m.track,R,m.axles[i]],[.12,2*R,2*R])
    }
  }
  rigs.door=hinge(Y,-state.open*1.25,O,[m.half,m.floor,m.front-.02])
  rigs.flag=hinge(X,state.flag*Math.PI/2,O,[m.meter[0],m.meter[1]+.075,m.meter[2]])
  anchor('driver','seat',[-.28,m.seat,.22],'fixed',Z,Y);anchor('mate','seat',[.22,m.seat,.22],'fixed',Z,Y)
  anchor('wheel','hand',[-.28,1.33,.53],'fixed',Y,Z)
  for (const s of signs) {
    anchor('seat.'+s,'seat',[s*.26,m.bench,-1.10],'fixed',Z,Y)
    anchor('step.'+s,'support',[s*m.track,m.board+.02,-.30],'fixed',Y,Z)
    box('board.'+s,[s*m.track,m.board,.12],[.24,.05,1.60])
  }
  anchor('door','hand',[.03,m.belt-.10-m.floor,-.44],'door',X,Y)
  surface('floor',[0,m.floor,-.38],[.90,.46])
  box('body',[0,(m.floor+m.belt)/2,(m.back+m.front)/2],[2*m.half,m.belt-m.floor,m.front-m.back])
  box('cabin',[0,(m.belt+m.roof)/2,(m.back+m.front)/2],[2*m.half,m.roof-m.belt,m.front-m.back])
  box('canopy',[0,m.roof,.42],[1.24,.10,1.0])
  box('driver.seat',[0,.86,.20],[1.10,.40,.46]);box('bonnet',[0,.86,1.24],[.62,.66,.86])
  box('entry',[1.15,1,-.35],[1.1,2,.8],'fixed',spaces);box('travel',[0,1.05,.3],[1.9,2.1,5],'fixed',spaces)
  access(.9,2)
  result.travel=turn*R
}
