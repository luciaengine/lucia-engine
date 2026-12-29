import { X, Y, Z, O, hinge, compose } from '../math.js'

// Cellar and grape harvest goods of a Southern Palatinate wine village, 1975–1985.
// Width across X, height along Y, depth along Z in metres. +Z faces the operator.
const signs=[-1,1]
const tau=Math.PI*2

export const specs = {
  // 250 L oak cask on its bilge, steadied by two loose wedges. Head with the tap hole faces +Z.
  wineBarrel: {family:'market',size:[.70,.73,.95],state:{bung:0},
    measures:{length:.95,bilge:.35,head:.285,stave:.026,headInset:.04,hoopZ:[.17,.35,.445],
      bung:[0,.70,0],bungRadius:.024,bungLift:.16,tap:[0,.14,.447],tapRadius:.016,chock:[.10,.26,.09],capacity:250}},
  // Two saddle bearers on tusk-tenoned rails. The wedge board sits level with the cask's bilge.
  caskStand: {family:'market',size:[.78,.47,.76],
    measures:{saddleY:.30,axisY:.65,saddleRadius:.3345,cradleZ:.27,bearer:[.78,.47,.07],footX:.315,
      railX:.26,rail:[.06,.08,.76],railTop:.27,board:[.62,.03,.16],load:400}},
  // Oval staved harvest tub with two pierced ear staves.
  woodenTub: {family:'market',size:[.83,.52,.60],
    measures:{top:[.80,.60],bottom:[.72,.52],height:.40,wall:.022,floor:.045,earRise:.12,grip:[.10,.03],capacity:100}},
  // Back-carried staved hotte. The flat side with the shoulder straps faces +Z.
  grapeHotte: {family:'market',size:[0.5,0.82,0.421],
    measures:{height:.72,backRise:.10,top:[.50,.24,.14],bottom:[.32,.15,.10],wall:.014,floor:.03,
      strapX:.10,strapY:[.12,.60],strap:[.036,.004],strapSlack:.06,capacity:45}},
  // Two-man carrying vessel. Ash poles run through four forged lugs.
  harvestHod: {family:'market',size:[1.70,.58,.56],
    measures:{height:.58,bottomRadius:.25,topRadius:.21,wall:.018,floor:.035,poleY:.40,poleZ:.252,
      poleLength:1.70,poleRadius:.019,lugX:.11,capacity:75}},
  // 25 L glass balloon in a woven willow cover.
  demijohn: {family:'market',size:[.39,.515,.39],
    measures:{radius:.18,cover:.195,coverTop:.365,lip:.50,neck:.031,foot:.125,base:.018,handleY:.34,capacity:25}},
  // Hand-cranked bottle brush. One crank turn spins the brush four times.
  bottleWasher: {family:'market',size:[.605,.26,.20],state:{crank:0},
    measures:{spindleY:.235,crankY:.14125,gearX:.2025,gear:[.075,36],pinion:[.01875,9],armX:.2275,armRadius:.085,
      gripX:[.2325,.3025],posts:[.0575,.1775],brush:[-.2725,-.1025,.026],board:[-.3025,.2175,.10],boardY:[.018,.04],
      feetX:[-.2425,.1575],tray:[-.2925,-.0525,.085],ratio:4}},
  // Brass cask tap resting on its shank and spout. The key makes a quarter turn.
  barrelTap: {family:'market',size:[.072,.10,.18],state:{turn:0},
    measures:{tail:[.011,.10],mouth:[.0105,.055,.055],body:[.019,.046],bore:.006,key:[.072,.062]}},
  // Banded beech mallet on its side, handle towards the operator.
  cooperMallet: {family:'market',size:[.17,.101,.42],
    measures:{head:[.17,.095,.095],band:[.101,.02,.063],handle:[.0165,.365],axisY:.0505,mass:1.4}},
  // Bridge puller. The screw bites the bung and the wing nut draws the spindle up.
  bungPuller: {family:'market',size:[.148,.257,.05],state:{draw:0},
    measures:{span:.118,shoe:[.03,.008,.05],crown:.125,hub:[.016,.142],spindle:[.006,.245],tip:.004,
      screw:[.009,.04],travel:.045,turns:9,handle:[.13,.012]}},
  // Turned T-handle corkscrew lying on its handle and the point of the worm.
  corkscrew: {family:'market',size:[.10,.028,.104],
    measures:{handle:[.10,.014],reach:.09,worm:[.055,.0032,.0013],coils:5}},
  // Shallow pewter tasting cup with a thumb ring.
  tastingCup: {family:'market',size:[.108,.028,.086],
    measures:{radius:.043,foot:.022,base:.003,lip:.026,handleReach:.054,capacity:.07}},
  // Glass sampling pipette, open at both ends, lying on its chamber.
  wineThief: {family:'market',size:[.056,.044,.50],
    measures:{length:.50,bulb:[.022,.27,.33],tube:.008,tip:.005,bore:.004,collar:.0115,handle:[.40,.47,.034],capacity:.2}},
  // Tinned cellar funnel lying on its rim and spout, bowl open towards +Z.
  fillingFunnel: {family:'market',size:[.26,.242,.328],
    measures:{length:.296,rim:.13,spout:[.012,.12],throat:.018,tipZ:-.159,handle:[.17,.25,.03],capacity:3}},
}

/** Rest tilt of the tap. Negative about X, so the tail and the spout mouth share the ground. */
export function tapRest(m) {
  const [tailR,tailL]=m.tail,[mouthR,drop,reach]=m.mouth
  const angle=-Math.atan2(drop-tailR,reach-mouthR+tailL)
  return {angle,lift:tailR*Math.cos(angle)-tailL*Math.sin(angle)}
}

/** Lying funnel axis d, its upward normal u and the spout tip centre. */
export function funnelRest(m) {
  const angle=Math.atan2(m.rim-m.spout[0],m.length),c=Math.cos(angle),s=Math.sin(angle)
  return {angle,d:[0,s,c],u:[0,c,-s],tip:[0,m.spout[0]*c,m.tipZ]}
}

/**
 * Downward slope of the corkscrew shank. The worm keeps its full coil up to
 * `full` of its length, and that last full coil bears on the ground at `touch`.
 */
export function wormRest(m) {
  const [length,coil,wire]=m.worm,full=.85,s=m.reach-(1-full)*length
  const angle=Math.asin((m.handle[1]-wire)/Math.hypot(s,coil))-Math.atan2(coil,s)
  const c=Math.cos(angle),k=Math.sin(angle)
  return {angle,full,d:[0,-k,c],u:[0,c,k],root:[0,m.handle[1],0],touch:[0,0,s*c-coil*k]}
}

const along=(p,d,k)=>p.map((v,i)=>v+d[i]*k)

const poses = {
  wineBarrel(m,state,{result,rigs,anchor,contact,box,access,spaces}) {
    const lift=state.bung*m.bungLift,r=m.bilge,half=m.length*.5
    rigs.bung=hinge(Y,0,O,[0,lift,0])
    contact('bilge',O,'fixed',.03)
    for (const s of signs) {
      contact('chock.'+s,[s*(m.chock[0]+m.chock[1])*.5,0,0],'fixed',.04)
      anchor('chime.'+s,'hand',[0,r+m.head-.012,s*(half-.012)],'fixed',[0,0,s],Y)
    }
    anchor('bunghole','fill',m.bung,'fixed',Y,Z)
    anchor('bung','hand',[0,m.bung[1]+.022,0],'bung',Y,Z)
    anchor('tap','outlet',m.tap,'fixed',Z,Y)
    box('cask',[0,r,0],[2*r,2*r,m.length])
    box('bung',[0,m.bung[1]+.008,0],[.062,.044,.062],'bung')
    box('sample',[0,m.bung[1]+.32,0],[.40,.64,.40],'fixed',spaces)
    box('draw',[0,.30,half+.25],[.50,.60,.50],'fixed',spaces)
    access(.70,.80)
    result.bungTravel=lift
    result.bungOpen=lift>.06
  },
  caskStand(m,state,{anchor,four,box,surface,access,spaces}) {
    four(m.footX,m.cradleZ)
    anchor('cradle','cargo',[0,m.saddleY,0],'fixed',Z,Y)
    for (const s of signs) {
      anchor('saddle.'+s,'support',[0,m.axisY-m.saddleRadius,s*m.cradleZ],'fixed',Y,Z)
      anchor('rail.'+s,'hand',[s*m.railX,m.railTop-m.rail[1]*.5,0],'fixed',Z,Y)
      box('bearer.'+s,[0,m.bearer[1]*.5,s*m.cradleZ],m.bearer)
      box('rail.'+s,[s*m.railX,m.railTop-m.rail[1]*.5,0],m.rail)
    }
    surface('board',[0,m.saddleY,0],[m.board[0],m.board[2]])
    box('board',[0,m.saddleY-m.board[1]*.5,0],m.board)
    box('load',[0,m.saddleY+.365,0],[.74,.73,1],'fixed',spaces)
    access(.70,.90)
  },
  woodenTub(m,state,{anchor,contact,box,surface,access,spaces}) {
    const [bx,bz]=m.bottom,[tx,tz]=m.top,flare=(tx-bx)*.5/m.height
    const earX=tx*.5+flare*m.earRise*.6-m.wall*.5,earY=m.height+m.earRise*.6
    for (const s of signs) {
      contact('chime.x.'+s,[s*(bx*.5-m.wall*.5),0,0],'fixed',.02)
      contact('chime.z.'+s,[0,0,s*(bz*.5-m.wall*.5)],'fixed',.02)
      anchor('handle.'+s,'hand',[s*earX,earY,0],'fixed',[s,0,0],Y)
      box('ear.'+s,[s*(tx*.5+flare*m.earRise*.5-m.wall*.5),m.height+m.earRise*.5,0],[m.wall+.012,m.earRise,m.grip[0]+.05])
    }
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[bx-2*m.wall-.04,bz-2*m.wall-.04])
    box('tub',[0,m.height*.5,0],[tx,m.height,tz])
    box('carry',[0,.52,0],[tx+1.1,1.04,tz+.1],'fixed',spaces)
    access(.60,.90)
  },
  grapeHotte(m,state,{anchor,contact,box,surface,access,spaces}) {
    const [tw,tf,tb]=m.top,[bw,bf,bb]=m.bottom,[y0,y1]=m.strapY
    const backAt=y=>bb+(tb-bb)*y/m.height
    for (const s of signs) {
      contact('chime.x.'+s,[s*(bw*.5-m.wall*.5),0,0],'fixed',.016)
      anchor('strap.'+s,'mount',[s*m.strapX,(y0+y1)*.5,backAt((y0+y1)*.5)+m.strapSlack],'fixed',Z,Y)
    }
    contact('chime.front',[0,0,-bf+m.wall*.5],'fixed',.016)
    contact('chime.back',[0,0,bb-m.wall*.5],'fixed',.016)
    anchor('back','mount',[0,(y0+y1)*.5,backAt((y0+y1)*.5)],'fixed',Z,Y)
    anchor('rim','hand',[0,m.height,-tf],'fixed',[0,0,-1],Y)
    anchor('mouth','fill',[0,m.height,(tb-tf)*.5],'fixed',Y,Z)
    anchor('load','cargo',[0,m.floor,(bb-bf)*.5],'fixed',Y,Z)
    surface('floor',[0,m.floor,(bb-bf)*.5],[bw-.07,bf+bb-.07])
    box('body',[0,m.height*.5,(tb-tf)*.5],[tw+.008,m.height,tf+tb+.008])
    box('backrest',[0,m.height+m.backRise*.5,tb-.05],[tw*.72,m.backRise,.10])
    box('straps',[0,(y0+y1)*.5,tb+m.strapSlack*.5-.004],[2*m.strapX+.05,y1-y0+.06,m.strapSlack+.012])
    box('tip',[0,m.height+.30,(tb-tf)*.5],[.60,.60,.60],'fixed',spaces)
    access(.60,.60)
  },
  harvestHod(m,state,{anchor,four,box,surface,spaces}) {
    const foot=(m.bottomRadius-m.wall*.5)*Math.SQRT1_2,reach=m.poleLength*.5-.07
    four(foot,foot)
    for (const s of signs) {
      for (const f of signs) {
        anchor('grip.'+s+'.'+f,'hand',[s*reach,m.poleY,f*m.poleZ],'fixed',[s,0,0],Y)
        anchor('lug.'+s+'.'+f,'joint',[s*m.lugX,m.poleY,f*m.poleZ],'fixed',X,Y)
      }
      box('pole.'+s,[0,m.poleY,s*m.poleZ],[m.poleLength,.056,.056])
      box('bearer.'+s,[s*(m.poleLength*.5+.08),.52,0],[.60,1.04,.80],'fixed',spaces)
    }
    anchor('mouth','fill',[0,m.height,0],'fixed',Y,Z)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[.30,.30])
    box('body',[0,m.height*.5,0],[2*m.bottomRadius,m.height,2*m.bottomRadius])
  },
  demijohn(m,state,{anchor,four,box,access}) {
    const foot=m.foot*Math.SQRT1_2
    four(foot,foot)
    for (const s of signs) anchor('handle.'+s,'hand',[s*.166,m.handleY+.012,0],'fixed',[s,0,0],Y)
    anchor('neck','hand',[0,m.lip-.06,0],'fixed',Z,Y)
    anchor('mouth','fill',[0,m.lip,0],'fixed',Y,Z)
    box('body',[0,m.coverTop*.5+.01,0],[2*m.cover,m.coverTop+.02,2*m.cover])
    box('neck',[0,(m.coverTop+.02+m.lip+.015)*.5,0],[.10,m.lip+.015-m.coverTop-.02,.10])
    access(.50,.50)
  },
  bottleWasher(m,state,{result,rigs,anchor,contact,box,access,spaces}) {
    const angle=tau*state.crank,[b0,b1,br]=m.brush,[x0,x1,hz]=m.board
    const crank=[0,m.crankY,0],spindle=[0,m.spindleY,0]
    // The handle leaves the top away from the operator. Spur gears reverse the brush.
    rigs.crank=hinge(X,-angle,crank,crank)
    rigs.brush=hinge(X,m.ratio*angle,spindle,spindle)
    for (const x of m.feetX) for (const s of signs) contact('foot.'+(x<0?'brush':'crank')+'.'+s,[x,0,s*(hz-.015)],'fixed',.012)
    anchor('crank','hand',[(m.gripX[0]+m.gripX[1])*.5,m.crankY+m.armRadius,0],'crank',X,Y)
    anchor('brush','mount',[b0-.015,m.spindleY,0],'fixed',[-1,0,0],Y)
    anchor('spindle','joint',[m.posts[0],m.spindleY,0],'fixed',X,Y)
    anchor('crankshaft','joint',[m.posts[1],m.crankY,0],'fixed',X,Y)
    box('base',[(x0+x1)*.5,m.boardY[1]*.5,0],[x1-x0,m.boardY[1],2*hz])
    box('tray',[(m.tray[0]+m.tray[1])*.5,m.boardY[1]+.0125,0],[m.tray[1]-m.tray[0],.025,2*m.tray[2]])
    box('frame',[(m.posts[0]+m.posts[1])*.5,(m.boardY[1]+m.spindleY+.022)*.5,0],
      [m.posts[1]-m.posts[0]+.016,m.spindleY+.022-m.boardY[1],.12])
    box('gears',[m.gearX,(m.crankY-m.gear[0]+m.spindleY+m.pinion[0])*.5,0],
      [.016,m.spindleY+m.pinion[0]-m.crankY+m.gear[0]+.008,2*m.gear[0]+.008])
    box('brush',[(b0-.015+m.posts[0])*.5,m.spindleY,0],[m.posts[0]-b0+.015,2*br,2*br],'brush')
    box('crank',[(m.armX+m.gripX[1])*.5,m.crankY+m.armRadius*.5,0],[m.gripX[1]-m.armX+.01,m.armRadius+.026,.028],'crank')
    box('bottle',[b0-.20,m.spindleY,0],[.37,.12,.12],'fixed',spaces)
    box('swing',[(m.armX+m.gripX[1])*.5,m.crankY,0],[m.gripX[1]-m.armX+.02,2*m.armRadius+.04,2*m.armRadius+.04],'fixed',spaces)
    access(.60,.70)
    result.crankAngle=angle
    result.brushAngle=m.ratio*angle
  },
  barrelTap(m,state,{result,rigs,anchor,contact,box,access}) {
    const {angle,lift}=tapRest(m),[tailR,tailL]=m.tail,[mouthR,drop,reach]=m.mouth
    const quarter=state.turn*Math.PI*.5
    rigs.tap=hinge(X,angle,O,[0,lift,0])
    rigs.key=compose(rigs.tap,hinge(Y,quarter,O,O))
    contact('shank',[0,-tailR,-tailL],'tap',.006)
    contact('spout',[0,-drop,reach-mouthR],'tap',.006)
    anchor('key','hand',[0,m.key[1]-.012,0],'key',X,Y)
    anchor('inlet','mount',[0,0,-tailL],'tap',[0,0,-1],Y)
    anchor('spout','outlet',[0,-drop,reach],'tap',[0,-1,0],Z)
    box('shank',[0,0,-(tailL+m.body[0])*.5],[.034,.034,tailL-m.body[0]],'tap')
    box('body',[0,-.004,0],[2*m.body[0],m.body[1]+.012,2*m.body[0]],'tap')
    box('spout',[0,-drop*.5,(m.body[0]+reach+mouthR)*.5],[.024,drop,reach+mouthR-m.body[0]],'tap')
    box('key',[0,(m.body[1]*.5+m.key[1])*.5,0],[m.key[0],m.key[1]-m.body[1]*.5,.014],'key')
    access(.30,.30)
    // Share of the plug bore that lines up with the waterway.
    result.opening=Math.sin(quarter)
    result.restAngle=angle
  },
  cooperMallet(m,state,{anchor,contact,box,access}) {
    const y=m.axisY,[hx]=m.head,[r,reach]=m.handle
    for (const s of signs) {
      contact('band.'+s,[s*m.band[2],0,0],'fixed',.03)
      anchor('face.'+s,'edge',[s*hx*.5,y,0],'fixed',[s,0,0],Y)
    }
    anchor('grip','hand',[0,y,reach-.09],'fixed',Z,Y)
    box('head',[0,y,0],[hx,m.band[0],m.band[0]])
    box('handle',[0,y,(m.band[0]*.5+reach)*.5],[2*r+.008,2*r+.008,reach-m.band[0]*.5])
    access(.40,.40)
  },
  bungPuller(m,state,{result,rigs,anchor,contact,box,access,spaces}) {
    const lift=state.draw*m.travel,[hubR,hubTop]=m.hub,[rodR,gripY]=m.spindle
    rigs.spindle=hinge(Y,0,O,[0,lift,0])
    rigs.nut=hinge(Y,-tau*m.turns*state.draw,O,O)
    for (const s of signs) contact('shoe.'+s,[s*m.span*.5,0,0],'fixed',.014)
    anchor('handle','hand',[0,gripY,0],'spindle',X,Y)
    anchor('nut','hand',[0,hubTop+.007,0],'nut',X,Y)
    anchor('screw','mount',[0,m.tip,0],'spindle',[0,-1,0],Z)
    box('bridge',[0,hubTop*.5,0],[m.span+m.shoe[0],hubTop,m.shoe[2]])
    box('spindle',[0,(m.tip+gripY)*.5,0],[2*m.screw[0],gripY-m.tip,2*m.screw[0]],'spindle')
    box('handle',[0,gripY,0],[m.handle[0],2*m.handle[1],2*m.handle[1]],'spindle')
    box('nut',[0,hubTop+.008,0],[.056,.02,.016],'nut')
    box('turn',[0,gripY,0],[m.handle[0]+.08,.16+m.travel,m.handle[0]+.08],'fixed',spaces)
    access(.35,.35)
    result.lift=lift
    result.pitch=m.travel/m.turns
  },
  corkscrew(m,state,{anchor,contact,box,access}) {
    const {d,root,touch}=wormRest(m),[len,r]=m.handle,tip=along(root,d,m.reach)
    for (const s of signs) contact('handle.'+s,[s*len*.3,0,0],'fixed',.008)
    contact('worm',touch,'fixed',.002)
    anchor('grip','hand',root,'fixed',X,Y)
    anchor('worm','mount',tip,'fixed',d,Y)
    box('handle',root,[len,2*r,2*r])
    box('worm',[0,(root[1]+r*.3)*.5,(r+tip[2])*.5],[.012,root[1]+r*.3,tip[2]-r])
    access(.25,.25)
  },
  tastingCup(m,state,{anchor,four,box,access}) {
    const foot=m.foot*Math.SQRT1_2
    four(foot,foot,'fixed',0)
    anchor('handle','hand',[m.handleReach,m.lip-.008,0],'fixed',X,Y)
    anchor('mouth','fill',[0,m.lip,0],'fixed',Y,Z)
    anchor('sip','spill',[-m.radius,m.lip,0],'fixed',[-1,0,0],Y)
    box('cup',[0,(m.lip+.002)*.5,0],[2*m.radius,m.lip+.002,2*m.radius])
    box('handle',[m.handleReach,.015,0],[.024,.026,.012])
    access(.20,.20)
  },
  wineThief(m,state,{anchor,contact,box,access}) {
    const [r,s0,s1]=m.bulb,half=m.length*.5,[h0,h1,hx]=m.handle
    contact('chamber.tip',[0,0,s0-half],'fixed',.006)
    contact('chamber.top',[0,0,s1-half],'fixed',.006)
    anchor('grip','hand',[0,r,(h0+h1)*.5-half],'fixed',Z,Y)
    anchor('thumb','hand',[0,r,half],'fixed',Z,Y)
    anchor('tip','outlet',[0,r,-half],'fixed',[0,0,-1],Y)
    box('tube',[0,r,0],[2*r,2*r,m.length])
    box('handle',[hx*.5+m.tube*.5,r,(h0+h1)*.5-half],[hx-m.tube,.012,h1-h0+.012])
    access(.30,.60)
  },
  fillingFunnel(m,state,{anchor,contact,box,access}) {
    const {d,u,tip}=funnelRest(m),mouth=along(tip,d,m.length),[r0,neck]=m.spout,[h0,h1,rise]=m.handle
    const rimLow=along(mouth,u,-m.rim),throat=along(tip,d,neck)
    contact('rim',[0,0,rimLow[2]],'fixed',.01)
    contact('spout',[0,0,along(tip,u,-r0)[2]],'fixed',.006)
    const coneAt=s=>m.throat+(m.rim-m.throat)*(s-neck)/(m.length-neck)
    const mid=(h0+h1)*.5
    anchor('handle','hand',along(along(tip,d,mid),u,coneAt(mid)+rise),'fixed',d,u)
    anchor('spout','outlet',tip,'fixed',d.map(v=>-v),u)
    anchor('mouth','fill',mouth,'fixed',d,u)
    const top=along(mouth,u,m.rim)
    box('bowl',[0,top[1]*.5,(throat[2]+rimLow[2])*.5],[2*m.rim,top[1],rimLow[2]-throat[2]])
    box('spout',[0,(throat[1]+m.throat)*.5,(tip[2]+throat[2])*.5],[2*m.throat,throat[1]+m.throat,throat[2]-tip[2]+.008])
    access(.40,.40)
  },
}

// Appends transform, contact, support and clearance data for one cellar kind.
// The dispatcher owns state validation and the shared result arrays.
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown cellar object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
