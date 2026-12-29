import { X, Y, Z, O, hinge, compose } from '../math.js'

// Goods and vehicles of travelling traders. +Z faces the operator, except on
// the wagon, whose drawbar points along +Z.
const signs=[-1,1]
/** Places of the three ice cans: sideways offset, first place and spacing along the cart. */
export const cansOf=({row:[x,z,step]})=>[0,1,2].map(i=>[i%2?x:-x,z-i*step])

export const specs = {
  // Four-wheeled ladder wagon for a pair of horses. roll turns the rear wheels once,
  // load heaps hay, turn swings the fore-carriage with its pole, .5 is straight on.
  // bar is the reach of the pole; below 3 m it becomes the cross-bar handle of a hand wagon.
  ladderWagon: {family:'market',size:[1.856,1.457,5.57],state:{roll:0,load:0,turn:.5},
    measures:{rear:.52,front:.42,axles:[-.95,.95],track:.70,floor:.72,bed:[1.0,2.9],bar:3.95,lock:.30,trees:[.42,.47,1.74],heap:.95,capacity:900}},
  spokedWheel: {family:'market',size:[1.04,.20,1.04],measures:{radius:.52,hub:.10,rest:.10}},
  rungLadder: {family:'market',size:[2.70,.068,.48],measures:{length:2.7,width:.40,rungs:9,pitch:.285}},
  // Equal-arm balance. tilt .5 is level, 1 lowers the pan at +X.
  balanceScale: {family:'market',size:[.73,.74,.212],state:{tilt:.5},
    measures:{pivot:[0,.665,0],arm:.27,swing:.44,drop:.42,pan:.092,capacity:4}},
  trestleTable: {family:'market',size:[1.90,.761,.80],measures:{top:.76,slab:.034,trestleX:.62,spread:.29,load:120}},
  clothStack: {family:'market',size:[.622,.412,.42],measures:{layers:5,top:.30,bolt:.055}},
  // Linen roof on a lashed pole frame. The high side at -Z faces the customer.
  linenBooth: {family:'market',size:[2.70,2.192,1.832],measures:{post:[1.22,.78],front:2.15,back:1.86,rail:.028,sag:.10,hem:.30}},
  // Ice seller's cart on two wheels, standing on its props with the handles at -Z.
  // roll turns the wheels once, lid slides the first lid aside.
  iceCart: {family:'market',size:[1.20,1.37,2.14],state:{roll:0,lid:0},
    measures:{radius:.46,track:.515,floor:.64,top:1.10,box:[.36,.82],bays:3,can:.115,row:[.06,.52,.35],jar:[.17,-.48],tin:[-.17,-.56]}},
}
export const adjust={ladderWagon:{bar:[2.2,4.4]}}
export function fit(plan) {
  if (plan.kind==='ladderWagon') plan.size[2]=1.62+plan.measures.bar
}
const poses = {
  ladderWagon(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    const turn=state.roll*2*Math.PI,[zr,zf]=m.axles
    rigs.rear=hinge(X,turn,O,[0,m.rear,zr])
    rigs.steer=hinge(Y,(state.turn-.5)*2*m.lock,[0,0,zf])
    rigs.front=compose(rigs.steer,hinge(X,turn*m.rear/m.front,O,[0,m.front,zf]))
    rigs.load=rigs.fixed
    for (const s of signs) {
      contact('rear.'+s,[s*m.track,0,zr],'fixed',.035)
      contact('front.'+s,[s*m.track,0,zf],'steer',.035)
      box('rear.'+s,[s*m.track,m.rear,zr],[.2,2*m.rear,2*m.rear])
      box('front.'+s,[s*m.track,m.front,zf],[.2,2*m.front,2*m.front],'steer')
      box('side.'+s,[s*.68,1.08,0],[.34,.68,m.bed[1]])
    }
    const team=m.bar>=3
    anchor('drawbar','hand',[0,team?.62:.50,m.bar],'steer',Z,Y)
    box('drawbar',[0,.54,(m.bar+zf+.42)/2],[team?1.52:.74,.24,m.bar-zf-.42],'steer')
    // One swingletree for the traces of each horse.
    if (team) for (const s of signs) anchor('hitch.'+s,'mount',[s*m.trees[0],m.trees[1],m.trees[2]],'steer',Z,Y)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[m.bed[0]-.1,m.bed[1]-.1])
    box('floor',[0,m.floor-.03,0],[m.bed[0],.06,m.bed[1]])
    if (state.load) box('hay',[0,m.floor+m.heap*state.load/2,0],[1.3,m.heap*state.load,m.bed[1]])
    box('travel',[0,1,(m.bar-1.62)/2],[2.2,2,m.bar+3.15],'fixed',spaces)
    access(1,1.4)
    result.travel=turn*m.rear
    result.kilograms=state.load*m.capacity
  },
  spokedWheel(m,s,{anchor,contact,box,access}) {
    contact('hub',O,'fixed',.04)
    for (const s of signs) anchor('tyre.'+s,'hand',[s*m.radius,m.rest,0],'fixed',[s,0,0],Y)
    anchor('bore','joint',[0,2*m.rest,0],'fixed',Y,Z)
    box('wheel',[0,m.rest,0],[1.04,.08,1.04])
    box('hub',[0,m.rest,0],[.16,2*m.rest,.16])
    access(.6,.9)
  },
  rungLadder(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('rail.'+x+'.'+z,[x*(m.length/2-.05),0,z*(m.width/2-(x>0?.03:0))],'fixed',.02)
    for (const x of signs) anchor('carry.'+x,'hand',[x*.5,.035,.18],'fixed',X,Y)
    anchor('foot','support',[-m.length/2,.035,0],'fixed',[-1,0,0],Y)
    anchor('head','support',[m.length/2,.035,0],'fixed',X,Y)
    box('ladder',[0,.035,0],[m.length,.07,m.width+.06])
    access(.6,1.4)
  },
  balanceScale(m,state,{rigs,anchor,four,box,access,result}) {
    const a=(.5-state.tilt)*m.swing,[x,y,z]=m.pivot
    rigs.beam=hinge(Z,a,O,m.pivot)
    four(.19,.07)
    for (const s of signs) {
      const end=[x+s*m.arm*Math.cos(a),y+s*m.arm*Math.sin(a),z],id=s<0?'left':'right'
      rigs[id]=hinge(Y,0,O,end)
      anchor('pan.'+id,'cargo',[0,-m.drop+.006,0],id,Y,Z)
      box('pan.'+id,[0,-m.drop/2,0],[.19,m.drop,.19],id)
    }
    anchor('pivot','joint',m.pivot,'fixed',Z,Y)
    box('base',[0,.02,0],[.44,.04,.20])
    box('column',[0,.35,0],[.05,.70,.05])
    access(.5,.8)
    result.beamAngle=a
  },
  trestleTable(m,s,{anchor,four,surface,box,access}) {
    four(m.trestleX+.05,m.spread)
    anchor('centre','support',[0,m.top,0],'fixed',Z,Y)
    surface('top',[0,m.top,0],[1.82,.72])
    box('top',[0,m.top-m.slab/2,0],[1.9,m.slab,.80])
    for (const x of signs) box('trestle.'+x,[x*m.trestleX,.36,0],[.20,.72,.70])
    access(.7,1.8)
  },
  clothStack(m,s,{anchor,four,surface,box,access}) {
    four(.24,.15)
    anchor('bolt','hand',[0,m.top+2*m.bolt,.0],'fixed',X,Y)
    anchor('stack','cargo',[0,m.top,0],'fixed',Y,Z)
    box('stack',[0,m.top/2,0],[.60,m.top,.42])
    box('bolt',[0,m.top+m.bolt,0],[.62,2*m.bolt,2*m.bolt])
    access(.5,.7)
  },
  linenBooth(m,s,{anchor,contact,surface,box,access}) {
    const [px,pz]=m.post
    for (const x of signs) for (const z of signs) {
      const h=z<0?m.front:m.back
      contact('post.'+x+'.'+z,[x*px,0,z*pz],'fixed',.035)
      box('post.'+x+'.'+z,[x*px,h/2,z*pz],[.09,h,.09])
    }
    for (const x of signs) anchor('hang.'+x,'mount',[x*.6,m.front-m.rail,-pz],'fixed',[0,-1,0],Z)
    anchor('counter','support',[0,0,0],'fixed',Y,Z)
    surface('floor',[0,0,0],[2*px-.2,2*pz-.2])
    box('roof',[0,m.front-.12,0],[2.7,.36,1.94])
    access(1,2.4)
  },
  iceCart(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    const turn=state.roll*2*Math.PI,[hx,hz]=m.box,board=m.top+.040,cans=cansOf(m),[x,z]=cans[0]
    rigs.wheels=hinge(X,turn,O,[0,m.radius,0])
    // Up over the collar first, then down onto the board beside the can.
    const u=state.lid,lift=.026*(1-u)+.10*Math.sin(Math.PI*u)
    rigs.lid=hinge(Y,0,O,[x+.30*u,board+lift,z+.10*u])
    for (const s of signs) {
      contact('wheel.'+s,[s*m.track,0,0],'fixed',.03)
      contact('prop.'+s,[s*(hx-.10),0,-hz+.12],'fixed',.02)
      box('wheel.'+s,[s*m.track,m.radius,0],[.18,2*m.radius,2*m.radius])
      anchor('grip.'+s,'hand',[s*(hx-.12),m.floor+.23,-hz-.42],'fixed',[0,0,-1],Y)
    }
    anchor('lid','hand',[0,.14,0],'lid',Y,Z)
    cans.forEach(([a,c],i)=>anchor('can.'+i,'fill',[a,board+.02,c],'fixed',Y,Z))
    surface('board',[0,board,0],[2*hx,2*hz])
    box('body',[0,(m.floor+m.top)/2,0],[2*hx+.12,m.top-m.floor+.08,2*hz+.12])
    box('handles',[0,m.floor+.10,-hz-.21],[2*hx,.30,.46])
    box('travel',[0,1,0],[1.8,2,3.4],'fixed',spaces)
    access(1,1.2)
    result.travel=turn*m.radius
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown trade object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
