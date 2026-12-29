import { X, Y, Z, O, hinge } from '../math.js'

// Showroom and evening garden. Visitors stand at +Z.
const signs=[-1,1]

export const specs = {
  // Glazed table case. The lid is hinged along the back edge.
  displayCase: {family:'street',size:[1.206,1.053,.664],state:{lid:0},
    measures:{deck:.80,top:1.055,inside:[1.10,.54],hinge:[0,1.035,-.31],travel:1.15}},
  // Low plinth with a recessed bed for a scale model.
  modelTable: {family:'street',size:[1.80,.74,1.212],measures:{bed:.70,rim:.74,inside:[1.66,1.06]}},
  // Crank-driven 36 : 18 gear pair on a board. turn is one crank revolution.
  gearPair: {family:'street',size:[.66,.46,.24],state:{turn:0},
    measures:{module:.010,teeth:[36,18],axisY:.27,axisX:[-.105,.165],face:.024,ratio:2,crank:.115}},
  // Folding easel with a painted earthenware plate.
  plateStand: {family:'street',size:[.29,.309,.208],measures:{radius:.145,lean:.30,ledge:.030}},
  parkLantern: {family:'street',size:[.52,3.98,.52],measures:{height:3.98,light:3.23,base:.26}},
  // Drooping string of bulbs between two weighted poles.
  festoonLights: {family:'street',size:[4.36,2.66,.36],measures:{span:4,height:2.6,sag:.42,bulbs:11,foot:.18}},
}
const poses = {
  displayCase(m,state,{rigs,anchor,four,surface,box,access,spaces,result}) {
    const a=-state.lid*m.travel
    rigs.lid=hinge(X,a,O,m.hinge)
    four(.555,.275)
    anchor('lid','hand',[0,.010,.625],'lid',X,Y)
    anchor('hinge','joint',m.hinge,'fixed',X,Y)
    anchor('exhibit','cargo',[0,m.deck,0],'fixed',Z,Y)
    surface('deck',[0,m.deck,0],m.inside)
    box('case',[0,.91,0],[1.20,.27,.64])
    box('legs',[0,.40,0],[1.16,.80,.60])
    box('lift',[0,1.35,0],[1.2,.7,.8],'fixed',spaces)
    access(.8,1.4)
    result.lidAngle=-a
  },
  modelTable(m,s,{anchor,four,surface,box,access}) {
    four(.72,.42)
    anchor('model','cargo',[0,m.bed,0],'fixed',Z,Y)
    surface('bed',[0,m.bed,0],m.inside)
    box('plinth',[0,.32,0],[1.56,.64,.96])
    box('top',[0,m.rim-.05,0],[1.80,.10,1.20])
    access(.9,1.8)
  },
  gearPair(m,state,{rigs,anchor,four,box,access,result}) {
    const a=-state.turn*2*Math.PI
    rigs.wheel=hinge(Z,a,O,[m.axisX[0],m.axisY,0])
    rigs.pinion=hinge(Z,-a*m.ratio,O,[m.axisX[1],m.axisY,0])
    four(.29,.095)
    anchor('crank','hand',[m.crank,0,.105],'wheel',Z,Y)
    anchor('output','joint',[0,0,.045],'pinion',Z,Y)
    box('board',[0,.015,0],[.66,.03,.24])
    box('wheel',[m.axisX[0],m.axisY,.01],[.38,.38,.05])
    box('pinion',[m.axisX[1],m.axisY,.01],[.20,.20,.05])
    access(.5,.8)
    result.wheelAngle=a
    result.pinionAngle=-a*m.ratio
  },
  plateStand(m,s,{anchor,contact,box,access}) {
    for (const x of signs) contact('front.'+x,[x*.075,0,.070],'fixed',.006)
    contact('rear',[0,0,-.115],'fixed',.006)
    anchor('plate','cargo',[0,m.ledge+m.radius,.015],'fixed',Z,Y)
    anchor('rim','hand',[0,.29,-.045],'fixed',Y,Z)
    box('plate',[0,.165,-.01],[.29,.28,.12])
    access(.4,.5)
  },
  parkLantern(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) contact('base.'+i,[(m.base-.03)*Math.cos(i*Math.PI/2),0,(m.base-.03)*Math.sin(i*Math.PI/2)],'fixed',.03)
    anchor('light','mount',[0,m.light,0],'fixed',Y,Z)
    box('base',[0,.31,0],[.52,.62,.52])
    box('post',[0,1.7,0],[.13,2.2,.13])
    box('head',[0,3.45,0],[.52,1.06,.52])
    access(.6,.7)
  },
  festoonLights(m,s,{anchor,contact,box,access,spaces}) {
    for (const x of signs) {
      for (const z of signs) contact('foot.'+x+'.'+z,[x*m.span/2,0,z*(m.foot-.03)],'fixed',.03)
      anchor('pole.'+x,'support',[x*m.span/2,m.height-.05,0],'fixed',[x,0,0],Y)
      box('pole.'+x,[x*m.span/2,m.height/2,0],[.08,m.height,.08])
      box('foot.'+x,[x*m.span/2,.05,0],[.36,.10,.36])
    }
    for (let i=0;i<m.bulbs;i++) {
      const t=(i+1)/(m.bulbs+1)
      anchor('bulb.'+i,'mount',[m.span*(t-.5),m.height-.05-4*m.sag*t*(1-t)-.115,0],'fixed',Y,Z)
    }
    box('below',[0,.95,0],[m.span-.2,1.9,.8],'fixed',spaces)
    access(.6,2)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown exhibition object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
