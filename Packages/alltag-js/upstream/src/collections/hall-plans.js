import { X, Y, Z, O, hinge } from '../math.js'

// Fittings of a station hall and its offices about 1900 to 1910. The public stands at +Z.
const signs=[-1,1],{sin,cos,PI,round}=Math

export const specs={
  // Front bay of a ticket office. blind lowers the roller blind behind the pane.
  ticketWindow: {family:'market',size:[1.49,2.62,.61],state:{blind:0},
    measures:{width:1.32,shelf:1.04,front:.31,rear:-.30,opening:.74,spring:1.76,grille:1.50,head:2.18,height:2.62,name:[.98,.19],nameAt:2.355}},
  // Glazed timetable frames, hinged between turned posts and set at an angle to each other.
  timetableFrames: {family:'market',size:[1.978,2.44,.583],
    measures:{leaves:3,leaf:.74,angle:.70,height:2.44,foot:.053,sill:.74,top:2.00}},
  // Cast-iron column radiator. valve turns the handwheel, measures.hood 0 leaves the pierced cover out.
  ribRadiator: {family:'market',size:[1.13,1.045,.31],state:{valve:0},
    measures:{sections:15,pitch:.062,height:.94,hood:1,column:.066,low:.15}},
  // Buffet counter with fielded panels, marble slab and brass foot rail. Shelves and drawers face the staff.
  barCounter: {family:'market',size:[2.60,1.08,.772],
    measures:{length:2.60,height:1.08,front:.27,rear:-.34,slab:.036,rail:[.175,.405]}},
  // Iron wheel on chains with opal globes. y = 0 is the lowest globe, the ceiling lies at drop.
  // light switches the lamps on one after the other, 0 is dark and 1 is full light.
  wheelChandelier: {family:'market',size:[1.18,1.90,1.18],state:{light:0},
    measures:{radius:.55,lamps:8,drop:1.90,globe:.082,ring:.33,crown:1.05}},
  // Rack for card tickets above a cupboard. open swings both doors, date rocks the dating press.
  ticketCupboard: {family:'market',size:[1.245,2.00,.532],state:{open:0,date:0},
    measures:{width:1.16,ledge:.90,base:1.02,top:1.885,height:2.00,front:.25,rear:-.25,rack:.05,columns:15,rows:4,door:[.5205,.655],press:1}},
  // Goods lift in a latticed shaft. gate opens the landing gate where the platform stands.
  goodsLift: {family:'market',size:[1.622,5.587,1.652],state:{lift:0,gate:0},
    measures:{width:1.56,depth:1.56,rise:2.60,car:2.00,floor:.13,clear:2.06,sheave:.15}},
}
/** Measures a caller may set through planObject(kind,{measures}), with their limits. */
export const adjust={
  timetableFrames:{leaves:[2,3],leaf:[.5,1.1],angle:[.1,1.3]},
  ribRadiator:{sections:[4,30],height:[.5,1.2],hood:[0,1]},
  barCounter:{length:[1.2,7]},
  wheelChandelier:{radius:[.3,1.1],lamps:[3,16],drop:[1.3,6]},
  ticketCupboard:{press:[0,1]},
  goodsLift:{rise:[2.4,7]},
}
const whole=(m,...keys)=>{for (const k of keys) if (!Number.isInteger(m[k])) throw new RangeError('Expected a whole number for '+k)}
/** Angles of the lamps, seen from above and counted from +Z towards +X. */
export const lampAngles=n=>Array.from({length:n},(_,i)=>(i+.5)*2*PI/n)
/** Posts [x, z] and leaves [x, z, yaw] of the timetable frames, centred on the origin. */
export function screen({leaves:n,leaf:w,angle:a}) {
  const yaw=n===3?[a,0,-a]:[a/2,-a/2],posts=[[0,0]]
  for (const t of yaw) {const [x,z]=posts.at(-1);posts.push([x+w*cos(t),z-w*sin(t)])}
  const mid=k=>(Math.min(...posts.map(p=>p[k]))+Math.max(...posts.map(p=>p[k])))/2,c=[mid(0),mid(1)]
  const at=posts.map(p=>p.map((v,k)=>v-c[k]))
  return {posts:at,panels:yaw.map((t,i)=>[(at[i][0]+at[i+1][0])/2,(at[i][1]+at[i+1][1])/2,t])}
}
/** Lifting gear above the shaft: top of the cage, height of the sheave axles. */
export const gear=m=>{const top=m.rise+m.floor+m.car+.50;return {top,axle:top+.14+m.sheave*.35}}
const mm=v=>round(v*1000)/1000
export function fit(plan) {
  const m=plan.measures
  if (plan.kind==='timetableFrames') {
    whole(m,'leaves')
    const {posts}=screen(m),span=k=>Math.max(...posts.map(p=>p[k]))-Math.min(...posts.map(p=>p[k]))+2*m.foot
    plan.size=[mm(span(0)),m.height,mm(span(1))]
  } else if (plan.kind==='ribRadiator') {
    whole(m,'sections','hood')
    plan.size=[mm(m.sections*m.pitch+.20),mm(m.height+m.hood*.105),m.hood?.31:.246]
  } else if (plan.kind==='barCounter') plan.size=[m.length,m.height,.772]
  else if (plan.kind==='wheelChandelier') {
    whole(m,'lamps')
    if (2*m.radius*sin(PI/m.lamps)<2*m.globe+.05) throw new RangeError('The globes do not fit round this ring')
    const a=lampAngles(m.lamps),wide=f=>Math.max(2*m.radius+.03,Math.max(...a.map(f))*m.radius-Math.min(...a.map(f))*m.radius+2*m.globe)
    plan.size=[mm(wide(sin)),m.drop,mm(wide(cos))]
  } else if (plan.kind==='ticketCupboard') whole(m,'press')
  else if (plan.kind==='goodsLift') plan.size=[1.622,mm(gear(m).axle+m.sheave+.014),1.652]
}

const feet=(contact,x,z,r,[cx,cz]=[0,0])=>{for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[cx+i*x,0,cz+j*z],'fixed',r)}
const slide=(dx,dy,dz)=>({x:X,y:Y,z:Z,origin:[dx,dy,dz]})
const poses={
  ticketWindow(m,state,{rigs,contact,anchor,surface,box,access,result}) {
    const low=m.shelf+.05,drop=state.blind*(m.head-.05-low)
    rigs.blind=rigs.fixed;rigs.lath=slide(0,m.head-.05-drop,-.075)
    feet(contact,m.width/2-.05,.05,.03,[0,-.03])
    surface('shelf',[0,m.shelf+.036,.17],[m.width,.24]);surface('desk',[0,m.shelf+.036,-.18],[m.width,.20])
    anchor('dish','cargo',[0,m.shelf+.045,.115],'fixed',Y,Z);anchor('name','mount',[0,m.nameAt,.172],'fixed',Z,Y)
    anchor('blind','hand',[0,-.03,0],'lath',Z,Y)
    box('dado',[0,m.shelf/2,-.02],[m.width+.05,m.shelf,.20]);box('shelf',[0,m.shelf,(m.front+m.rear)/2],[m.width+.14,.08,m.front-m.rear])
    box('front',[0,(m.shelf+m.height)/2,0],[m.width,m.height-m.shelf,.24])
    access(.8,1.2);result.drop=drop
  },
  timetableFrames(m,_,{contact,anchor,box,access}) {
    const {posts,panels}=screen(m)
    posts.forEach(([x,z],i)=>contact('post.'+i,[x,0,z],'fixed',.03))
    panels.forEach(([x,z,t],i)=>{
      const n=[sin(t),0,cos(t)]
      anchor('sheet.'+i,'mount',[x+n[0]*.01,(m.sill+m.top)/2,z+n[2]*.01],'fixed',n,Y)
      box('leaf.'+i,[x,m.height*.48,z],[m.leaf*cos(t)+.05,m.height*.95,m.leaf*Math.abs(sin(t))+.05])
    })
    access(.8,1.6)
  },
  ribRadiator(m,state,{rigs,contact,anchor,surface,box,access,result}) {
    const L=m.sections*m.pitch/2,x0=-.06
    rigs.valve=hinge(Y,-state.valve*3*PI,O,[L+x0+.105,.245,0])
    feet(contact,L-m.pitch/2,.093,.015,[x0,0]);contact('pipe',[L+x0+.105,0,0],'fixed',.016)
    anchor('valve','hand',[0,.014,0],'valve',Y,Z);anchor('vent','outlet',[x0-L-.02,m.height-.07,0],'fixed',[-1,0,0],Y);anchor('supply','joint',[L+x0+.105,0,0],'fixed',[0,-1,0],Z)
    if (m.hood) surface('cover',[x0,m.height+.105,0],[2*L+.08,.27])
    box('sections',[x0,m.height/2,0],[2*L,m.height,.20]);box('valve',[L+x0+.10,.13,0],[.10,.26,.08]);if (m.hood) box('hood',[x0,m.height+.04,0],[2*L+.08,.13,.31])
    access(.5,.8);result.turns=state.valve*1.5
  },
  barCounter(m,_,{contact,anchor,surface,box,access}) {
    const L=m.length/2
    feet(contact,L-.10,.24,.03,[0,-.03])
    surface('top',[0,m.height,(m.front+m.rear)/2],[m.length-.03,m.front-m.rear-.03]);surface('shelf',[0,.52,-.12],[m.length-.24,.30])
    anchor('serve','support',[0,m.height,.05],'fixed',Y,Z);anchor('rail','support',[0,m.rail[0]+.02,m.rail[1]],'fixed',Y,Z)
    box('body',[0,(m.height-m.slab)/2,-.04],[m.length-.08,m.height-m.slab,.52]);box('top',[0,m.height-m.slab/2,(m.front+m.rear)/2],[m.length,m.slab,m.front-m.rear])
    box('rail',[0,m.rail[0],m.rail[1]-.06],[m.length-.10,.10,.18])
    access(.8,m.length)
  },
  wheelChandelier(m,state,{contact,anchor,box,access,rigs,result}) {
    rigs.lit=rigs.fixed
    lampAngles(m.lamps).forEach((a,i)=>{
      const p=[m.radius*sin(a),0,m.radius*cos(a)];contact('globe.'+i,p,'fixed',.01)
      anchor('lamp.'+i,'joint',[p[0],m.globe,p[2]],'fixed',[0,-1,0],Z)
    })
    anchor('hook','mount',[0,m.drop,0],'fixed',Y,Z)
    box('wheel',[0,.20,0],[2*(m.radius+m.globe),.40,2*(m.radius+m.globe)]);box('chains',[0,(m.drop+.40)/2,0],[.30,m.drop-.40,.30])
    access(.6,1);result.burning=round(state.light*m.lamps)
  },
  ticketCupboard(m,state,{rigs,contact,anchor,surface,box,access,spaces,result}) {
    const [w,h]=m.door,a=state.open*1.85
    for (const s of signs) {rigs['door.'+(s<0?'left':'right')]=hinge(Y,s*a,O,[s*(w+.003),.135,m.front-.022])
      anchor('door.'+s,'hand',[-s*(w-.03),h*.55,.02],s<0?'door.left':'door.right',Z,Y)}
    rigs.jaw=hinge(X,state.date*.22,O,[.38,m.ledge+.150,.075])
    feet(contact,m.width/2-.04,.20,.02)
    surface('ledge',[-.12,m.ledge,.15],[.70,.18]);surface('shelf',[0,.44,-.02],[m.width-.10,.36])
    anchor('rack','cargo',[0,(m.base+m.top)/2,m.rack],'fixed',Z,Y)
    if (m.press) anchor('press','hand',[0,.045,.075],'jaw',Y,Z)
    box('cupboard',[0,m.ledge/2,0],[m.width+.04,m.ledge,m.front-m.rear]);box('rack',[0,(m.ledge+m.height)/2,(m.rack+m.rear)/2],[m.width+.04,m.height-m.ledge,m.rack-m.rear+.04])
    if (m.press) box('press',[.38,m.ledge+.11,.15],[.13,.22,.17])
    box('doors',[0,.5,m.front+.27],[1.2,1,.54],'fixed',spaces);access(.8,1.1);result.doorAngle=a
  },
  goodsLift(m,state,{rigs,contact,anchor,surface,box,access,spaces,result}) {
    const {top,axle}=gear(m),travel=state.lift*m.rise,turn=travel/m.sheave,x=-.60,z=m.depth/2+.012
    // Interlock: a gate only opens while the platform stands level with its landing.
    const level=t=>Math.max(0,1-Math.abs(state.lift-t)*40)*state.gate*1.9,low=level(0),high=level(1)
    rigs.car=slide(0,travel,0);rigs.weight=slide(0,-travel,0);rigs.rope=rigs.fixed;rigs.counter=rigs.fixed
    rigs.sheave=hinge(X,-turn,O,[0,axle,.13-m.sheave]);rigs.guide=hinge(X,-turn,O,[0,axle,m.sheave-.66])
    rigs.low=hinge(Y,-low,O,[x,.035,z]);rigs.high=hinge(Y,-high,O,[x,m.rise+.035,z])
    feet(contact,m.width/2-.02,m.depth/2-.02,.03)
    surface('platform',[0,m.floor,.13],[1.16,1.18],'car');anchor('goods','cargo',[0,m.floor,.13],'car',Y,Z)
    anchor('gate.low','hand',[1.14,1.0,.03],'low',Z,Y);anchor('gate.high','hand',[1.14,1.0,.03],'high',Z,Y);anchor('landing','mount',[0,m.rise+m.floor,m.depth/2],'fixed',Z,Y)
    for (const s of signs) box('side.'+s,[s*m.width/2,top/2,0],[.06,top,m.depth])
    box('rear',[0,top/2,-m.depth/2],[m.width,top,.06]);box('platform',[0,m.floor/2,.13],[1.26,m.floor,1.22],'car');box('gear',[0,(top+axle+m.sheave)/2,-.3],[.5,axle+m.sheave-top,1])
    box('approach',[0,1,m.depth/2+.7],[1.4,2,1.4],'fixed',spaces);access(1.2,1.4)
    Object.assign(result,{height:m.floor+travel,gates:[low,high]})
  },
}
export function pose(plan,state,api) {
  if (!Object.hasOwn(poses,plan.kind)) throw new RangeError('Unknown hall fitting '+plan.kind)
  poses[plan.kind](plan.measures,state,api)
}
