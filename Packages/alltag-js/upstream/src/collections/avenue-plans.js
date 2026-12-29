import { X, Y, Z, O, hinge, compose, point } from '../math.js'

// Clock, arc lamp and refreshment kiosk of a town square about 1900 to 1910.
const signs=[-1,1],{sin,cos,tan,asin,sqrt,min,max,PI,round,floor}=Math,TAU=2*PI

export const specs={
  // Round dial in a moulded rim. y = 0 is the lowest point of the case. mount 0 sits flat on the wall z = 0 and faces +Z,
  // 1 projects from that wall with its dials facing ±X, 2 hangs from a ceiling at the top edge and faces ±Z.
  // time runs through one half day. numerals 0 is Roman, 1 Arabic. reach is the gap between wall and case, drop the one below the ceiling.
  dialClock: {family:'street',size:[.928,.928,.131],state:{time:.17},
    measures:{radius:.40,mount:0,faces:1,numerals:0,reach:.18,drop:.50}},
  // Crook mast with a hanging arc lamp. The arm points to +X, a second one to -X, the inspection door faces +Z.
  // light 0 is dark. As it rises, the glow fills the globe from below, where the arc throws its light.
  arcLamp: {family:'street',size:[1.642,10,.56],state:{light:0},measures:{height:10,reach:1.10,arms:1}},
  // Panelled kiosk with a counter hatch towards +Z and a door at the back. diameter is measured across the corner posts.
  // open swings the three front shutters up into awnings. roof 0 is a plain tent, 1 a full bell. stock 0 leaves the wares out, words 0 the lettering.
  newsKiosk: {family:'street',size:[2.91,3.9,2.91],state:{open:0},
    measures:{diameter:2.50,height:3.90,sides:8,roof:1,stock:1,words:1,counter:1.02}},
}
/** Measures a caller may set through planObject(kind,{measures}), with their limits. */
export const adjust={
  dialClock:{radius:[.15,1.2],mount:[0,2],faces:[1,2],numerals:[0,1],reach:[.08,1.5],drop:[.12,4]},
  arcLamp:{height:[5,16],reach:[.7,2.2],arms:[1,2]},
  newsKiosk:{diameter:[1.9,4],height:[3.4,5],sides:[6,16],roof:[0,1],stock:[0,1],words:[0,1]},
}
/** Case of the clock: centre, outer radius, height of the dial over the middle plane, and front edge of the rim. */
export function clockCase(m) {
  const R=m.radius,rim=R*1.13+.012,wall=m.mount===0,face=wall?.055+.08*R:.040+.06*R,front=face+.020+.06*R
  const gap=.055+.05*R
  return {rim,face,front,back:wall?0:-front,arm:2*rim+gap,cap:.05+.04*R,centre:[0,rim,m.mount===1?m.reach+rim:0]}
}
/** Heights of the arc lamp. k scales the ironwork gently with the mast. */
export function lampFrame(m) {
  const k=max(.8,min(1.2,sqrt(m.height/10))),tube=.034*k,rise=.54*m.reach,spring=m.height-tube-rise
  return {k,tube,rise,spring,globe:.205,axis:spring-.93,base:.28*k}
}
/** Corner radius, half facet angle, wall plane and heights of the kiosk. Facet i faces i steps from +Z towards +X. */
export function kioskFrame(m) {
  const n=m.sides,a=PI/n,R=m.diameter/2,wall=R*cos(a),eave=.655*m.height,head=eave-.36,counter=m.counter
  const transom=counter+.73*(head-counter),half=R*sin(a)-.058
  return {n,a,R,wall,eave,head,transom,half,over:.30,neck:.885*m.height,door:floor(n/2),flap:transom-counter-.012,hinge:wall+.006,yaw:i=>i*2*a}
}
const mm=v=>round(v*1000)/1000
const whole=(m,...keys)=>{for (const k of keys) if (!Number.isInteger(m[k])) throw new RangeError('Expected a whole number for '+k)}
export function fit(plan) {
  const m=plan.measures
  if (plan.kind==='dialClock') {
    whole(m,'mount','faces','numerals')
    if (m.mount===0&&m.faces===2) throw new RangeError('A dial flat on the wall has one face')
    const c=clockCase(m),d=2*c.rim
    plan.size=(m.mount===0?[d,d,c.front]:m.mount===1?[2*c.front,c.arm+c.cap,m.reach+d]:[d,d+m.drop,2*c.front]).map(mm)
  } else if (plan.kind==='arcLamp') {
    whole(m,'arms')
    const f=lampFrame(m),out=m.reach+.262
    plan.size=[mm(m.arms===2?2*out:out+f.base),m.height,mm(max(2*f.base,.524))]
  } else if (plan.kind==='newsKiosk') {
    whole(m,'sides','stock','words')
    const f=kioskFrame(m)
    if (f.half<.17) throw new RangeError('The facets are too narrow for a hatch')
    const r=(f.wall+f.over)/cos(f.a),at=Array.from({length:f.n},(_,i)=>(2*i+1)*f.a),span=g=>r*(max(...at.map(g))-min(...at.map(g)))
    plan.size=[mm(span(sin)),m.height,mm(span(cos))]
  }
}

const turn=(a,p)=>[p[0]*cos(a)+p[2]*sin(a),p[1],p[2]*cos(a)-p[0]*sin(a)]
const poses={
  dialClock(m,state,{rigs,contact,anchor,box,access,result}) {
    const c=clockCase(m),a=-state.time*TAU,r=c.rim,[,y,z]=c.centre
    // Both dials read clockwise: the rear one is the front one turned about the vertical.
    for (let i=0;i<m.faces;i++) {
      const yaw=(m.mount===1?PI/2:0)+i*PI,seat=hinge(Y,yaw,O,c.centre),n=turn(yaw,Z),id=i?'rear':'front'
      rigs[id+'Hour']=compose(seat,hinge(Z,a,O,[0,0,c.face+.008]));rigs[id+'Minute']=compose(seat,hinge(Z,a*12,O,[0,0,c.face+.014]))
      anchor('dial.'+id,'support',[n[0]*c.face,y,z+n[2]*c.face],'fixed',n,Y)
    }
    if (m.mount===0) {
      for (const i of signs) for (const j of signs) contact('wall.'+i+'.'+j,[i*r*.6,y+j*r*.6,0],'fixed',.012,true,'wall',Z,Y)
      anchor('back','mount',[0,y,0],'fixed',[0,0,-1],Y)
    } else if (m.mount===1) {
      for (const [k,h] of [c.arm+c.cap*.5,c.arm-r*.7].entries()) contact('wall.'+k,[0,h,0],'fixed',.012,true,'wall',Z,Y)
      anchor('back','mount',[0,c.arm,0],'fixed',[0,0,-1],Y)
      box('arm',[0,c.arm-.02,(m.reach+r)/2],[.10,.16,m.reach+r])
    } else {
      contact('case',[0,0,0],'fixed',.012)
      anchor('ceiling','mount',[0,2*r+m.drop,0],'fixed',Y,Z)
      box('tube',[0,2*r+m.drop/2,0],[.10,m.drop,.10])
    }
    const thick=c.front-c.back,wide=[2*r,2*r,thick]
    box('case',[0,y,m.mount===0?thick/2:z],m.mount===1?[thick,2*r,2*r]:wide)
    access(.6,.8);result.hours=state.time*12
  },
  arcLamp(m,state,{rigs,contact,anchor,box,access,result}) {
    const f=lampFrame(m),b=f.base
    for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*(b-.04),0,j*(b-.04)],'fixed',.03)
    box('base',[0,.65*f.k,0],[2*b,1.3*f.k,2*b]);box('mast',[0,(1.3*f.k+f.spring)/2,0],[.22*f.k,f.spring-1.3*f.k,.22*f.k])
    for (let i=0;i<m.arms;i++) {
      const s=i?-1:1;rigs['lit.'+i]=rigs.fixed
      anchor('lamp.'+i,'joint',[s*m.reach,f.axis,0],'fixed',[0,-1,0],Z)
      box('lamp.'+i,[s*m.reach,f.axis+.24,0],[.55,1.06,.55]);box('arm.'+i,[s*m.reach/2,f.spring+f.rise/2,0],[m.reach,f.rise,.10])
    }
    anchor('door','hand',[0,.62*f.k,.20*f.k],'fixed',Z,Y)
    access(.7,.9);Object.assign(result,{brightness:state.light,axis:f.axis})
  },
  newsKiosk(m,state,{rigs,contact,anchor,surface,box,access,spaces,result}) {
    const f=kioskFrame(m),t=state.open*1.72,L=f.flap,p=.42*L,rod=.52*L
    // Each shutter hangs from the transom. Its stays slide on a rail at the post, so they always reach.
    const swing=hinge(X,-t,O,[0,f.transom,f.hinge]),grip=point(swing,[0,-p,-.010]),slip=grip[2]-(f.hinge-.010),lean=asin(slip/rod)
    for (const i of [-1,0,1]) {
      const yaw=hinge(Y,f.yaw(i),O,O)
      rigs['flap.'+i]=compose(yaw,swing);rigs['stay.'+i]=compose(yaw,hinge(X,lean,O,grip))
      anchor('shutter.'+i,'hand',[0,-L+.05,.03],'flap.'+i,Z,Y)
    }
    for (let i=0;i<f.n;i++) {const c=(2*i+1)*f.a;contact('corner.'+i,[(f.R-.03)*sin(c),0,(f.R-.03)*cos(c)],'fixed',.04)}
    surface('counter',[0,m.counter,f.wall+.10],[2*f.half,.24]);surface('floor',[0,.12,0],[1.3*f.wall,1.3*f.wall])
    anchor('serve','support',[0,m.counter,f.wall+.10],'fixed',Y,Z)
    const d=f.yaw(f.door),n=turn(d,Z);anchor('door','hand',[n[0]*(f.wall+.03),1.05,n[2]*(f.wall+.03)],'fixed',n,Y)
    box('body',[0,f.eave/2,0],[2*f.wall,f.eave,2*f.wall]);box('counter',[0,m.counter-.03,f.wall+.12],[2*f.half,.08,.24]);box('roof',[0,(f.eave+f.neck)/2,0],[2*(f.wall+f.over),f.neck-f.eave,2*(f.wall+f.over)])
    box('shutters',[0,(m.counter+f.transom)/2+.1,f.wall+L/2],[2*f.wall,f.transom-m.counter+.2,L],'fixed',spaces);access(.9,1.8)
    result.shutterAngle=t
  },
}
export function pose(plan,state,api) {
  if (!Object.hasOwn(poses,plan.kind)) throw new RangeError('Unknown town square object '+plan.kind)
  poses[plan.kind](plan.measures,state,api)
}
