import { X, Y, Z, O, hinge } from '../math.js'

// Potter's yard. Width across X, height along Y, depth along Z in metres.
const signs=[-1,1]

export const specs = {
  // Pegged drying bench with five thick boards on two splayed end frames.
  dryingBench: {family:'market',size:[1.45,.81,.64],
    measures:{width:1.45,depth:.64,top:.81,slab:.054,postX:.505,postZ:.238,postWidth:.09,postDepth:.082,postTopZ:.182,
      headWidth:.098,headHeight:.098,headDepth:.606,sillY:.224,sillWidth:.114,sillHeight:.092,bed:.756,shoulder:.658}},
  storageUrn: {family:'market',size:[.39,.44,.39],measures:{height:.44,foot:.088,opening:.099,wall:.014,floor:.021,capacity:22}},
  // Pouring lip towards -X, pulled strap handle towards +X.
  clayJug: {family:'market',size:[.238,.32,.181],
    measures:{height:.32,foot:.049,opening:.039,wall:.009,floor:.016,handle:[.137,.22,0],lip:[-.064,.318,0],capacity:3}},
  // Hand-turned board on a spindle block, carrying a freshly thrown bowl.
  turningBoard: {family:'market',size:[.452,.231,.452],state:{turn:0},
    measures:{radius:.226,face:.112,disc:.041,bowlHeight:.119,bowlFloor:.024,base:.167,footZ:.084,footLength:.235,footWidth:.048}},
  wickerTray: {family:'market',size:[.477,.096,.357],
    measures:{rx:.23,rz:.17,baseX:.173,baseZ:.117,rim:.087,weave:.0115,floor:.0068}},
  // Beetle for wedging clay and a hank of cord.
  potterTools: {family:'market',size:[.293,.084,.323],
    measures:{headLength:.152,headRadius:.042,headX:-.065,headZ:-.105,cordX:.083}},
}

const pot=(m,{anchor,contact,box,spaces,access})=>{
  for (let i=0;i<4;i++) {
    const a=i*Math.PI/2
    contact('foot.'+i,[(m.foot-.004)*Math.cos(a),0,(m.foot-.004)*Math.sin(a)],'fixed',.006)
  }
  anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
  anchor('floor','cargo',[0,m.floor,0],'fixed',Y,Z)
  box('reach',[0,m.height+.15,0],[.34,.30,.34],'fixed',spaces)
  access(.5,.6)
}
const poses = {
  dryingBench(m,state,{anchor,contact,surface,box,access}) {
    for (const a of signs) {
      for (const b of signs) contact('leg.'+a+'.'+b,[a*m.postX,0,b*m.postZ],'fixed',.04)
      anchor('end.'+a,'hand',[a*(m.width/2),m.top-m.slab/2,0],'fixed',[a,0,0],Y)
      box('frame.'+a,[a*m.postX,m.bed/2,0],[m.sillWidth+.03,m.bed,m.depth-.05])
    }
    anchor('centre','support',[0,m.top,0])
    surface('top',[0,m.top,0],[1.42,.61])
    box('top',[0,m.top-m.slab/2,0],[m.width,m.slab,m.depth])
    access(.70,1.4)
  },
  storageUrn(m,state,api) {
    pot(m,api)
    for (const s of signs) api.anchor('shoulder.'+s,'hand',[s*.17,.30,0],'fixed',[s,0,0],Y)
    api.box('urn',[0,m.height/2,0],[.39,m.height,.39])
  },
  clayJug(m,state,api) {
    pot(m,api)
    api.anchor('handle','hand',m.handle,'fixed',X,Y)
    api.anchor('lip','outlet',m.lip,'fixed',[-1,0,0],Y)
    api.box('jug',[0,m.height/2,0],[.19,m.height,.19])
    api.box('strap',[.107,.225,0],[.076,.15,.03])
  },
  turningBoard(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    const angle=state.turn*2*Math.PI
    rigs.wheel=hinge(Y,angle,O)
    for (const s of signs) for (const f of signs) contact('runner.'+s+'.'+f,[f*(m.footLength/2-.012),0,s*m.footZ],'fixed',.02)
    anchor('axis','joint',[0,m.face,0],'fixed',Y,Z)
    anchor('bowl','fill',[0,m.face+m.bowlFloor,0],'wheel',Y,Z)
    anchor('rim','hand',[m.radius,m.face-.012,0],'wheel',X,Y)
    surface('disc',[0,m.face,0],[2*m.radius,2*m.radius],'wheel')
    box('base',[0,.041,0],[2*m.base,.082,2*m.base])
    box('board',[0,m.face-m.disc/2,0],[2*m.radius,m.disc,2*m.radius])
    box('bowl',[0,m.face+m.bowlHeight/2,0],[.25,m.bowlHeight,.25])
    access(.6,.8)
    result.turnAngle=angle
  },
  wickerTray(m,state,{anchor,contact,surface,box,access}) {
    for (const a of signs) {
      for (const b of signs) contact('reed.'+a+'.'+b,[a*.115,0,b*.069],'fixed',.009)
      anchor('rim.'+a,'hand',[a*m.rx,m.rim,0],'fixed',[a,0,0],Y)
    }
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('weave',[0,m.floor,0],[.22,.15])
    box('tray',[0,.048,0],[.475,.096,.355])
    access(.5,.6)
  },
  potterTools(m,state,{anchor,contact,box,access}) {
    contact('head',[m.headX,0,m.headZ],'fixed',.03)
    contact('butt',[m.headX,0,.14],'fixed',.008)
    contact('cord',[m.cordX,0,.01],'fixed',.03)
    anchor('haft','hand',[m.headX,.024,.094],'fixed',Z,Y)
    anchor('binding','hand',[m.cordX,.02,0],'fixed',Z,Y)
    box('head',[m.headX,m.headRadius,m.headZ],[m.headLength,2*m.headRadius,2*m.headRadius])
    box('haft',[m.headX,.03,.049],[.036,.05,.225])
    box('cord',[m.cordX,.013,0],[.115,.026,.2])
    access(.4,.5)
  },
}

export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown pottery object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
