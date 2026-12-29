import { X, Y, Z, O, hinge } from '../math.js'

// Instruments and furniture of a concert platform about 1900. The player or reader is at +Z.
const signs=[-1,1]
export const specs = {
  // Wooden desk on a cast foot. tilt lays the desk from level to nearly upright.
  musicStand: {family:'street',size:[.50,1.223,.384],state:{tilt:.55},measures:{pivot:1.08,desk:[.50,.34],foot:.24}},
  // Railed step for the conductor with a reading desk.
  conductorStand: {family:'street',size:[1.24,1.253,1.089],measures:{deck:.24,rail:1.04,desk:1.16}},
  // Copper kettle drum on a folding iron tripod with six tuning handles.
  kettleDrum: {family:'street',size:[.752,.842,.72],measures:{head:.80,radius:.34,bowl:.36}},
  // Double bass leaning back on a floor stand.
  doubleBass: {family:'street',size:[.682,1.76,.496],measures:{body:1.11,length:1.78,lean:.17}},
  cello: {family:'street',size:[.464,1.197,.339],measures:{body:.756,length:1.21,lean:.17}},
  // Pedal harp with a fluted column.
  concertHarp: {family:'street',size:[.41,1.80,.959],measures:{height:1.78,strings:46}},
  // Grand piano, keyboard towards +Z. lid opens the top on its bass side.
  grandPiano: {family:'street',size:[1.50,1.03,2.10],state:{lid:0},measures:{key:.725,case:[.62,1.00],hinge:[-.745,1.0,0]}},
}
const poses = {
  musicStand(m,state,{rigs,anchor,contact,box,access}) {
    rigs.desk=hinge(X,-(.12+state.tilt*1.15),O,[0,m.pivot,0])
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; contact('foot.'+i,[m.foot*Math.sin(a),0,m.foot*Math.cos(a)],'fixed',.012) }
    anchor('sheet','support',[0,.012,0],'desk',Y,Z)
    anchor('stem','hand',[0,.8,0],'fixed',X,Y)
    box('foot',[0,.05,0],[.46,.10,.46]);box('stem',[0,.55,0],[.05,1.0,.05]);box('desk',O,[.50,.05,.34],'desk')
    access(.5,.6)
  },
  conductorStand(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('corner.'+x+'.'+z,[x*.58,0,z*.50],'fixed',.04)
    anchor('stand','support',[0,m.deck,.05],'fixed',Y,Z)
    anchor('score','support',[0,m.desk+.04,-.44],'fixed',Y,Z)
    for (const x of signs) anchor('rail.'+x,'hand',[x*.58,m.rail,0],'fixed',[x,0,0],Y)
    surface('deck',[0,m.deck,0],[1.1,.95])
    box('deck',[0,m.deck/2,0],[1.24,m.deck,1.1]);box('rail',[0,.65,-.53],[1.2,.8,.06])
    access(.8,1.2)
  },
  kettleDrum(m,s,{anchor,contact,surface,box,access}) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; contact('foot.'+i,[.30*Math.sin(a),0,.30*Math.cos(a)],'fixed',.014) }
    surface('head',[0,m.head,0],[.60,.60])
    anchor('head','support',[0,m.head,0],'fixed',Y,Z)
    anchor('rim','hand',[0,m.head-.03,m.radius],'fixed',Z,Y)
    box('kettle',[0,.60,0],[.72,.42,.72]);box('legs',[0,.2,0],[.62,.4,.62])
    access(.6,.8)
  },
  doubleBass:fiddle, cello:fiddle,
  concertHarp(m,s,{anchor,contact,box,access}) {
    for (const x of signs) { contact('front.'+x,[x*.18,0,-.40],'fixed',.02); contact('rear.'+x,[x*.18,0,.02],'fixed',.02) }
    anchor('neck','hand',[0,1.55,.14],'fixed',X,Y);anchor('strings','hand',[0,.95,-.10],'fixed',X,Y)
    box('base',[0,.08,-.19],[.42,.16,.56]);box('body',[0,.80,.20],[.42,1.2,.50]);box('column',[0,.95,-.42],[.12,1.7,.12])
    access(.7,.9)
  },
  grandPiano(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    rigs.lid=hinge(Z,state.lid*.72,O,m.hinge)
    for (const [i,[x,z]] of [[-.62,.62],[.62,.62],[-.38,-.98]].entries()) contact('castor.'+i,[x,0,z],'fixed',.02)
    anchor('keys','hand',[0,m.key,.90],'fixed',Y,Z);anchor('lid','hand',[1.40,.02,.2],'lid',X,Y)
    surface('keys',[0,m.key,.92],[1.22,.14])
    box('case',[0,.81,-.05],[1.5,.40,1.9]);box('legs',[0,.3,-.1],[1.36,.6,1.6]);box('lid',[0,1.6,0],[1.6,1.2,2],'fixed',spaces)
    access(.9,1.5)
    result.opening=state.lid*.72
  },
}
function fiddle(m,s,{anchor,contact,box,access}) {
  const k=m.length/1.78
  for (const x of signs) for (const z of signs) contact('stand.'+x+'.'+z,[x*.26*k,0,z*.20*k+.02],'fixed',.015)
  anchor('neck','hand',[0,1.42*k,-.12*k],'fixed',Z,Y)
  anchor('bow','edge',[0,.62*k,.16*k],'fixed',Z,Y)
  box('body',[0,.62*k,-.02*k],[.70*k,1.15*k,.44*k]);box('neck',[0,1.45*k,-.14*k],[.12*k,.66*k,.22*k])
  access(.7,.9)
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown concert object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
