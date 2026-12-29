import { X, Y, Z, O, hinge, compose } from '../math.js'

// Market and goods traffic by hand and horse, northern Europe, 1650 to 1880:
// timber, iron tyres, linen and leather. Everything faces +X, port lies at -Z.
// The booth is the exception and faces its customers along +Z.
const signs=[-1,1],{sin,cos,asin,PI}=Math
const mix=(a,b,t)=>a+(b-a)*t

/**
 * Bodies the harness is cut for, in metres. The origin is the ground below the
 * middle of the barrel and the horse faces +X. Each ring lists the distance
 * from its centre to the skin every 15 degrees, from the top line down to the
 * underside, as the widest reading of a horse at rest. Build 0 is a light
 * draught horse of 1.62 m at the withers with a girth of 2.0 m, build 1 a
 * heavy cold-blooded horse of the same height with a girth of 2.4 m.
 */
const bodies=[{
  collar:{at:[.682,1.395],up:[-.526,.850],ring:[.336,.330,.306,.274,.260,.254,.252,.257,.272,.297,.330,.346,.356]},
  girth:{at:[.12,1.15],up:[0,1],ring:[.358,.350,.336,.321,.310,.306,.308,.315,.327,.343,.356,.364,.366]},
  hip:{at:[-.62,1.15],up:[0,1],ring:[.406,.411,.408,.369,.339,.319,.309]},
  seat:{at:[-.5,1.10],ring:[.435,.440,.430,.405,.355,.315,.300]},
  spine:[1.553,1.555,1.533,1.508,1.496,1.494,1.495,1.499,1.516,1.546,1.594,1.655],
},{
  collar:{at:[.700,1.380],up:[-.507,.862],ring:[.378,.374,.356,.333,.316,.314,.320,.335,.362,.405,.444,.470,.484]},
  girth:{at:[.12,1.15],up:[0,1],ring:[.382,.379,.374,.369,.368,.373,.384,.398,.412,.429,.440,.445,.446]},
  hip:{at:[-.66,1.15],up:[0,1],ring:[.442,.457,.471,.430,.407,.388,.381]},
  seat:{at:[-.5,1.10],ring:[.545,.550,.550,.510,.440,.390,.375]},
  spine:[1.592,1.577,1.550,1.528,1.520,1.518,1.520,1.524,1.539,1.568,1.623,1.682],
}]
const blend=(a,b,t)=>Array.isArray(a)?a.map((v,i)=>blend(v,b[i],t)):typeof a==='object'?
  Object.fromEntries(Object.keys(a).map(k=>[k,blend(a[k],b[k],t)])):mix(a,b,t)
/** Height of the back, listed every .1 m from x = -.65. */
export function spineAt(body,x) {
  const q=Math.min(body.spine.length-1.001,Math.max(0,(x+.65)/.1)),i=Math.floor(q)
  return mix(body.spine[i],body.spine[i+1],q-i)
}
/** Skin of a ring at angle a from its top, over to the +Z side. d stands off outwards. */
export function ringAt({at,up,ring},a,d=0) {
  const k=ring.length-1,q=Math.min(Math.abs(a)/(PI/12),k),i=Math.min(k-1,Math.floor(q)),t=q-i
  const g=j=>ring[Math.max(0,Math.min(k,j<0?-j:j))],[p0,p1,p2,p3]=[g(i-1),g(i),g(i+1),g(i+2)]
  const r=p1+.5*t*(p2-p0+t*(2*p0-5*p1+4*p2-p3+t*(3*(p1-p2)+p3-p0)))+d
  return [at[0]+up[0]*r*cos(a),at[1]+up[1]*r*cos(a),r*sin(a)]
}
/** Everything the harness hangs on, derived from the chosen build. */
export function harnessOf(m) {
  const body=blend(...bodies,m.build)
  const tug=ringAt(body.collar,2.28,.105),side=ringAt(body.girth,1.80,.030)
  const z=Math.max(side[2],tug[2])+.004
  // The trace is one rigid length from the loop below the pad to the swingletree.
  const loop=[body.girth.at[0],side[1],z],bar=z+.085
  return {body,tug:[tug[0],tug[1],z],loop,bar,reach:m.trace}
}
const swing=(m,loop,t)=>mix(asin((loop[1]-m.rest)/m.trace),asin((loop[1]-m.hitch)/(m.trace+.05)),t)

const light=[2.58,1.85,.94],heavy=[2.66,1.88,1.10]
export const specs = {
  // Pole-framed booth. Its pitched linen sheds water behind the trader.
  canvasBooth: {family:'market',size:[2.53,2.45,2.08],measures:{counter:.84,posts:[1.14,.80],front:2.34,back:1.94,trestle:.78}},
  barrowWood: {family:'market',size:[1.75,.73,.69],measures:{radius:.23,axle:.66,grip:[-.86,.55],load:90}},
  handDray: {family:'market',size:[2.69,1.04,1.31],state:{load:0,roll:0,hitched:0},
    measures:{radius:.52,track:.53,floor:.66,bed:[-.72,.72],width:.76,grip:1.94,prop:.98,capacity:350}},
  // Long low dray. The seed loads either casks or sacks. roll is one turn of the
  // rear wheels towards +X. The front wheels turn 1.5 times with ten spokes, so
  // the loop from 1 back to 0 stays seamless. turn swings the front axle and the
  // pole from left to right, .5 is straight.
  drayCart: {family:'market',size:[6.92,1.42,1.86],state:{roll:0,turn:.5,load:0},
    measures:{rear:.42,front:.28,lock:.45,axles:[-1.18,1.34],track:[.80,.46],floor:.74,bed:[-1.95,1.95],width:1.28,pole:4.95,
      splinter:[2.02,.62],spread:.60,capacity:2200}},
  // Harness of one horse without the horse. hitch 0 drops the traces behind it.
  draughtHarness: {family:'market',size:[...light],state:{hitch:0},
    measures:{build:0,withers:1.62,trace:1.96,hitch:.62,rest:.034}},
}
export const adjust={draughtHarness:{build:[0,1]}}
export function fit(plan) {
  if (plan.kind!=='draughtHarness') return
  plan.size=light.map((v,k)=>mix(v,heavy[k],plan.measures.build))
}
/** true for a dray of casks, false for sacks. */
export const caskLoad=seed=>((seed^seed>>>7)&1)===0

const poses = {
  canvasBooth(m,s,{anchor,contact,box,surface,access,spaces}) {
    const [px,pz]=m.posts
    for (const x of signs) for (const z of signs) contact('post.'+x+'.'+z,[x*px,0,z*pz],'fixed',.03)
    anchor('counter','support',[0,m.counter,.52],'fixed',Z,Y)
    for (const x of signs) anchor('rail.'+x,'mount',[x*.6,m.front-.03,pz],'fixed',Z,Y)
    surface('counter',[0,m.counter,.52],[2.16,.56])
    box('counter',[0,m.counter-.025,.52],[2.2,.05,.60])
    for (const x of signs) {
      box('trestle.'+x,[x*m.trestle,.40,.52],[.30,.80,.56])
      for (const z of signs) box('post.'+x+'.'+z,[x*px,1,z*pz],[.07,2,.07])
    }
    box('roof',[0,2.14,.0],[2.5,.56,2.1])
    box('selling',[0,1.1,1.3],[2.4,2.2,.9],'fixed',spaces)
    access(1,2.2)
  },
  barrowWood(m,s,{rigs,anchor,contact,box,surface,access}) {
    const [gx,gy]=m.grip
    contact('wheel',[m.axle,0,0],'fixed',.03)
    for (const z of signs) {
      contact('leg.'+z,[-.40,0,z*.235],'fixed',.02)
      anchor('grip.'+z,'hand',[gx+.06,gy,z*.29],'fixed',X,Y)
    }
    anchor('load','cargo',[0,.42,0],'fixed',Y,Z)
    surface('floor',[0,.40,0],[.62,.36])
    box('wheel',[m.axle,m.radius,0],[2*m.radius,2*m.radius,.16])
    box('tray',[.0,.45,0],[.90,.40,.62])
    box('handles',[-.62,.48,0],[.46,.16,.62])
    access(.7,1.2)
  },
  handDray(m,s,{rigs,anchor,contact,box,surface,access,result}) {
    rigs.load=rigs.fixed
    // roll is one turn of the wheels while the cart moves along +X.
    rigs.wheels=hinge(Z,-s.roll*2*Math.PI,[0,m.radius,0])
    rigs.prop=hinge(Z,-s.hitched*1.4,[m.prop,m.floor-.02,0])
    result.travel=s.roll*2*Math.PI*m.radius
    for (const z of signs) {
      contact('wheel.'+z,[0,0,z*m.track],'fixed',.035)
      box('wheel.'+z,[0,m.radius,z*m.track],[2*m.radius,2*m.radius,.24])
      anchor('grip.'+z,'hand',[m.grip-.1,.92,z*.30],'fixed',X,Y)
    }
    contact('prop',[m.prop,0,0],'fixed',.03,!s.hitched)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[m.bed[1]-m.bed[0]-.06,m.width-.08])
    box('bed',[0,m.floor+.08,0],[m.bed[1]-m.bed[0],.36,m.width+.06])
    box('shafts',[1.35,.78,0],[1.2,.30,.72])
    if (s.load) box('load',[0,m.floor+.24*s.load+.02,0],[1.3,.48*s.load+.04,m.width-.06])
    access(.9,2)
  },
  drayCart(m,s,{rigs,anchor,contact,box,surface,access,spaces,result}) {
    rigs.load=rigs.fixed
    const travel=s.roll*2*PI*m.rear
    rigs.steer=hinge(Y,(.5-s.turn)*2*m.lock,[m.axles[1],0,0])
    for (const [id,R,x,t] of [['rear',m.rear,m.axles[0],m.track[0]],['front',m.front,m.axles[1],m.track[1]]]) {
      const on=id==='front'?'steer':'fixed',roll=hinge(Z,-travel/R,O,[x,R,0])
      rigs[id]=id==='front'?compose(rigs.steer,roll):roll
      for (const z of signs) {
        contact(id+'.'+z,[x,0,z*t],on,.04)
        box(id+'.'+z,[x,R,z*t],[2*R,2*R,.26],on)
      }
    }
    result.travel=travel
    const [sx,sy]=m.splinter
    // One swingletree of the harness hooks on at each of these eyes.
    for (const z of signs) anchor('hitch.'+z,'joint',[sx+.06,sy,z*m.spread],'steer',X,Y)
    anchor('pole','hand',[m.pole-.12,.88,0],'steer',X,Y)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[m.bed[1]-m.bed[0]-.1,m.width-.16])
    box('bed',[0,m.floor-.06,0],[3.9,.16,m.width+.06])
    for (const z of signs) box('stakes.'+z,[0,m.floor+.34,z*(m.width/2-.01)],[3.7,.68,.10])
    box('pole',[(sx+m.pole)/2,.75,0],[m.pole-sx,.30,.16],'steer')
    if (s.load) box('load',[-.05,m.floor+.44*s.load+.02,0],[3.6,.88*s.load+.04,m.width-.16])
    box('team',[3.9,1.1,0],[2.6,2.2,2],'steer',spaces)
    access(.9,4)
  },
  draughtHarness(m,s,{rigs,anchor,contact,box,access,spaces,result}) {
    const h=harnessOf(m),{body,loop,tug,bar}=h,a=swing(m,loop,s.hitch)
    rigs.traces=hinge(Z,a,O,[loop[0],loop[1],0])
    for (const z of signs) {
      contact('swingletree.'+z,[loop[0]-m.trace*cos(a),0,z*(bar-.08)],'fixed',.03,s.hitch===0)
      anchor('tug.'+z,'joint',[tug[0],tug[1],z*tug[2]],'fixed',X,Y)
    }
    // Hook this point on the hitch of a vehicle.
    anchor('hitch','joint',[-m.trace-.05,0,0],'traces',[-1,0,0],Y)
    const top=ringAt(body.collar,0,.1)
    anchor('collar','hand',top,'fixed',Y,X)
    box('collar',[body.collar.at[0],body.collar.at[1],0],[.55,.95,2*(tug[2]+.02)])
    box('pad',[body.girth.at[0],1.15,0],[.20,.86,2*loop[2]+.04])
    box('breeching',[-.55,1.32,0],[.90,.50,2*loop[2]+.02])
    box('traces',[-m.trace*.75,0,0],[m.trace*.5,.10,2*bar],'traces')
    box('horse',[.1,1.05,0],[2.9,2.1,1],'fixed',spaces)
    access(1,2.6)
    result.withers=m.withers
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown carting object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
