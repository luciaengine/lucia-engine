import { X, Y, Z } from '../math.js'

// Stores and pens behind a smallholding before machine baling. Fronts face +Z.
const signs=[-1,1]
export const specs = {
  // Round rick of loose hay on a bed of brushwood, thatched and roped down.
  hayRick: {family:'garden',size:[4.24,4.62,4.24],measures:{foot:1.72,eave:2.12,eaveY:2.25,peak:4.35,ropes:8,capacity:2600}},
  // Bundles of brushwood for the oven, laid in rows between four stakes.
  faggotStack: {family:'garden',size:[1.62,1.32,1.867],measures:{rows:4,first:5,radius:.17,length:1.5,pitch:.345,stake:1.32}},
  // Dung stead with a kerb of planks on three sides.
  dungHeap: {family:'garden',size:[2.9,.92,2.36],measures:{half:[1.40,1.13],post:.92,board:.56,heap:.86}},
  // Boarded sty with a turf-pitched roof and a railed run before it.
  pigSty: {family:'garden',size:[2.12,1.622,3.465],measures:{half:.94,back:-1.55,front:-.25,run:1.75,eaves:[1.02,1.42],rail:.86,hole:[.56,.74]}},
}
const poses = {
  hayRick(m,s,{anchor,contact,box,access,result}) {
    for (let i=0;i<4;i++) contact('foot.'+i,[m.foot*.9*Math.cos(i*Math.PI/2+.785),0,m.foot*.9*Math.sin(i*Math.PI/2+.785)],'fixed',.3)
    anchor('peak','cargo',[0,m.peak,0],'fixed',Y,Z)
    anchor('cut','hand',[0,1.1,m.foot+.1],'fixed',Z,Y)
    box('stack',[0,m.eaveY/2,0],[2*m.foot,m.eaveY,2*m.foot])
    box('thatch',[0,(m.eaveY+m.peak)/2,0],[m.eave*1.5,m.peak-m.eaveY,m.eave*1.5])
    access(1.2,3.6)
    result.kilograms=m.capacity
  },
  faggotStack(m,s,{anchor,contact,box,access}) {
    const w=(m.first-1)/2*m.pitch
    for (const x of signs) for (const z of signs) contact('row.'+x+'.'+z,[x*m.length*.3,0,z*w],'fixed',.1)
    anchor('top','cargo',[0,m.radius*2+(m.rows-1)*m.pitch*.86,0],'fixed',Y,X)
    box('stack',[0,.62,0],[m.length,1.24,2*w+.34])
    access(.8,1.8)
  },
  dungHeap(m,s,{anchor,contact,box,access}) {
    const [x,z]=m.half
    for (const a of signs) for (const b of signs) contact('post.'+a+'.'+b,[a*x,0,b*z],'fixed',.04)
    anchor('heap','cargo',[0,m.heap*.8,-.1],'fixed',Y,Z)
    box('heap',[0,m.heap*.4,0],[2*x,m.heap*.8,2*z])
    access(1.1,2.4)
  },
  pigSty(m,s,{anchor,contact,box,access}) {
    const depth=m.front-m.back
    for (const a of signs) { contact('rear.'+a,[a*m.half,0,m.back],'fixed',.04);contact('run.'+a,[a*m.half,0,m.run],'fixed',.04) }
    anchor('entry','outlet',[0,.02,m.front+.03],'fixed',Z,Y)
    anchor('trough','fill',[.52,.22,m.run-.42],'fixed',Y,X)
    box('hut',[0,.62,(m.back+m.front)/2],[2*m.half+.1,1.24,depth+.1])
    for (const a of signs) box('rail.'+a,[a*m.half,.44,(m.front+m.run)/2],[.09,.86,m.run-m.front-.12])
    box('rail.front',[0,.44,m.run],[2*m.half,.86,.09])
    access(.9,1.9)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown croft object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
