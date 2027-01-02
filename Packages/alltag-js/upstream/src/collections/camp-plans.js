import { X, Y, Z, O, hinge } from '../math.js'

// Canvas, poles and fire for a camp in the open. Entrances face +Z.
const signs=[-1,1]

export const specs = {
  // Two-pole ridge tent. open folds both door flaps back.
  ridgeTent: {family:'garden',size:[4.516,2.27,6.516],state:{open:.7},
    measures:{half:1.45,length:3.4,ridge:2,pole:2.27,guy:[2.2,3.2],capacity:4}},
  // Round pavilion with scalloped valance and a turned finial.
  roundTent: {family:'garden',size:[6.12,4.85,6.12],
    measures:{radius:2.4,wall:1.35,peak:3.9,door:.62,guy:3.25}},
  // Sagging cloth on six poles.
  shadeSail: {family:'garden',size:[5.516,2.50,4.396],measures:{half:[2.2,1.7],ridge:2.4,eave:2.05,sag:.22}},
  firePit: {family:'garden',size:[1.31,.365,1.30],measures:{radius:.55,bed:.09,flame:[.5,1.2]}},
  // Cauldron on a three-pole tripod. raise takes up the chain.
  kettleTripod: {family:'garden',size:[1.717,2.01,1.514],state:{raise:0},
    measures:{apex:1.88,foot:.96,pot:[.31,.40],bottom:.46,travel:.42,capacity:55}},
  // Split firewood in two rows, sawn ends to the front and back. split 0 stacks round logs along X.
  logStack: {family:'garden',size:[1.55,1.097,1.97],measures:{length:1.5,radius:.10,rows:6,pitch:.205,split:1}},
  // Two forked posts with notched rails for tools, poles or staves.
  poleRack: {family:'garden',size:[1.88,1.307,.84],measures:{width:1.7,rail:1.15,slots:8,pitch:.19,sill:.10}},
  // Pennant on a socketed pole with a crossed foot.
  flagPole: {family:'garden',size:[1.84,4.04,1.16],measures:{height:4,cloth:[1.25,.72],top:3.86,foot:.58}},
}
export const adjust={logStack:{split:[0,1]}}
export function fit(plan) {
  if (plan.kind==='logStack'&&!Number.isInteger(plan.measures.split)) throw new RangeError('Expected split 0 or 1')
}
const poses = {
  ridgeTent(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    for (const s of signs) {
      contact('pole.'+s,[0,0,s*m.length/2],'fixed',.035)
      for (const z of signs) contact('hem.'+s+'.'+z,[s*m.half,0,z*m.length/2],'fixed',.03)
      anchor('pole.'+s,'support',[0,m.ridge,s*m.length/2],'fixed',[0,0,s],Y)
      box('slope.'+s,[s*m.half*.62,m.ridge*.36,0],[m.half*.76,m.ridge*.72,m.length])
    }
    rigs.doors=rigs.fixed
    anchor('entrance','cargo',[0,.9,m.length/2],'fixed',Z,Y)
    surface('floor',O,[2*m.half-.5,m.length-.3])
    box('inside',[0,.6,0],[1.6,1.2,m.length-.3],'fixed',spaces)
    access(1,1.6)
    result.doorWidth=1.6*state.open
  },
  roundTent(m,s,{anchor,contact,surface,box,access,spaces}) {
    contact('mast',O,'fixed',.05)
    for (let i=0;i<8;i++) {
      const a=Math.PI/8+i*Math.PI/4
      contact('peg.'+i,[m.guy*Math.cos(a),0,m.guy*Math.sin(a)],'fixed',.03)
    }
    anchor('entrance','cargo',[0,.8,m.radius],'fixed',Z,Y)
    anchor('mast','support',[0,m.peak-.3,0],'fixed',Z,Y)
    surface('floor',O,[3.3,3.3])
    box('wall',[0,m.wall/2,0],[2*m.radius,m.wall,2*m.radius])
    box('roof',[0,2.2,0],[2.8,1.7,2.8])
    box('inside',[0,.9,0],[3.3,1.8,3.3],'fixed',spaces)
    access(1,1.4)
  },
  shadeSail(m,s,{anchor,contact,surface,box,access,spaces}) {
    const [x,z]=m.half
    for (const a of signs) for (const c of [-1,0,1]) {
      contact('pole.'+a+'.'+c,[a*x,0,c*z],'fixed',.035)
      box('pole.'+a+'.'+c,[a*x,1.15,c*z],[.08,2.3,.08])
    }
    anchor('corner','mount',[x,m.eave,z],'fixed',Z,Y)
    surface('shade',O,[2*x-.4,2*z-.4])
    box('under',[0,.9,0],[2*x-.2,1.8,2*z-.2],'fixed',spaces)
    access(.8,2)
  },
  firePit(m,s,{anchor,contact,box,access,spaces}) {
    for (let i=0;i<6;i++) contact('stone.'+i,[m.radius*Math.cos(i*Math.PI/3),0,m.radius*Math.sin(i*Math.PI/3)],'fixed',.06)
    anchor('fire','cargo',[0,m.bed,0],'fixed',Y,Z)
    anchor('pot','support',[0,.34,0],'fixed',Z,Y)
    box('ring',[0,.09,0],[1.34,.18,1.34])
    box('flame',[0,m.flame[1]/2,0],[2*m.flame[0],m.flame[1],2*m.flame[0]],'fixed',spaces)
    access(.8,1.2)
  },
  kettleTripod(m,state,{rigs,anchor,contact,box,access,spaces,result}) {
    const lift=state.raise*m.travel
    rigs.pot=hinge(Y,0,O,[0,lift,0])
    for (let i=0;i<3;i++) {
      const a=.5+i*2*Math.PI/3
      contact('pole.'+i,[m.foot*Math.cos(a),0,m.foot*Math.sin(a)],'fixed',.03)
      box('pole.'+i,[m.foot*.75*Math.cos(a),.45,m.foot*.75*Math.sin(a)],[.3,.9,.3])
    }
    anchor('hook','joint',[0,m.apex-.08,0],'fixed',X,Y)
    anchor('mouth','fill',[0,m.bottom+m.pot[1],0],'pot',Y,Z)
    anchor('chain','hand',[0,m.apex-.45,0],'fixed',Y,Z)
    box('pot',[0,m.bottom+.21,0],[.68,.44,.68],'pot')
    box('fire',[0,.2,0],[.8,.4,.8],'fixed',spaces)
    access(.7,1.2)
    result.clearance=m.bottom+lift
  },
  logStack(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('row.'+x+'.'+z,[x*.7,0,z*.80],'fixed',.05)
    anchor('top','support',[0,m.rows*.175+.03,0],'fixed',Z,Y)
    anchor('end','hand',m.split?[0,.6,.95]:[m.length/2,.6,0],'fixed',m.split?Z:X,Y)
    box('lower',[0,.28,0],[1.6,.56,1.86])
    box('upper',[0,.82,0],[1.6,.60,m.split?1.86:1.3])
    access(.7,1)
  },
  poleRack(m,s,{anchor,contact,box,access}) {
    for (const x of signs) for (const z of signs) contact('foot.'+x+'.'+z,[x*m.width/2,0,z*.38],'fixed',.03)
    for (let i=0;i<m.slots;i++) anchor('slot.'+i,'mount',[(i-(m.slots-1)/2)*m.pitch,m.rail,.05],'fixed',Z,Y)
    box('rack',[0,.62,0],[1.9,1.24,.2])
    box('sill',[0,m.sill/2,.2],[1.8,m.sill,.2])
    access(.7,1.6)
  },
  flagPole(m,s,{anchor,contact,box,access}) {
    for (const s of signs) {
      contact('foot.x.'+s,[s*(m.foot-.03),0,0],'fixed',.03)
      contact('foot.z.'+s,[0,0,s*(m.foot-.03)],'fixed',.03)
    }
    anchor('hoist','mount',[.03,m.top-m.cloth[1]/2,0],'fixed',X,Y)
    anchor('grip','hand',[0,1.2,0],'fixed',Y,Z)
    box('foot',[0,.06,0],[1.16,.12,1.16])
    box('pole',[0,2,0],[.09,4,.09])
    access(.5,.9)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown camp object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
