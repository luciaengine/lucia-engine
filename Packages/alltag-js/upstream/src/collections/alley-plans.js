import { Y, Z } from '../math.js'

// Things that fill an old town lane between about 1750 and 1930. +Z faces the passer-by.
const signs=[-1,1]
export const specs = {
  // Laundry on a rope between two walls. The rope ends are at rope height, y = 0 is the lowest hem.
  washLine: {family:'street',size:[6,1.855,.126],measures:{span:6,rope:1.85,sag:.22}},
  // Two-wheeled push cart standing on its props, handles towards +Z.
  pushCart: {family:'street',size:[1.18,1.0,2.455],measures:{radius:.42,axle:[0,.42,-.28],bed:.66,grip:[.29,.85,1.31]}},
  // Greengrocer's stall with a striped awning and sloping crates.
  fruitStall: {family:'street',size:[2.20,2.45,1.328],measures:{table:.78,eaves:2.02,ridge:2.45,crates:[4,2]}},
}
/** Measures a caller may set through planObject(kind,{measures}), with their limits. */
export const adjust={washLine:{span:[2,14]}}
/** Rope sag and nominal size follow the span. */
export function fit(plan) {
  if (plan.kind!=='washLine') return
  const m=plan.measures
  m.sag=.10+.02*m.span
  plan.size=[m.span,1.855,.126]
}
const poses = {
  washLine(m,s,{anchor,contact,box,access}) {
    for (const x of signs) {
      anchor('rope.'+x,'mount',[x*m.span/2,m.rope,0],'fixed',[x,0,0],Y)
      contact('hem.'+x,[x*.3,0,0],'fixed',.02)
    }
    box('cloth',[0,m.rope/2,0],[m.span-.3,m.rope,.16])
    access(.6,m.span)
  },
  pushCart(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) {
      contact('wheel.'+x,[x*.50,0,m.axle[2]],'fixed',.03)
      contact('prop.'+x,[x*.30,0,.62],'fixed',.03)
      anchor('grip.'+x,'hand',[x*m.grip[0],m.grip[1],m.grip[2]],'fixed',Z,Y)
    }
    anchor('load','cargo',[0,m.bed,0],'fixed',Y,Z)
    surface('bed',[0,m.bed,-.22],[.70,1.5])
    box('cart',[0,.5,-.2],[1.18,1,1.9])
    access(.8,1.2)
  },
  fruitStall(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('post.'+x+'.'+z,[x*1.02,0,z*.46],'fixed',.03)
    anchor('table','support',[0,m.table,0],'fixed',Y,Z)
    surface('table',[0,m.table,0],[1.96,.86])
    box('table',[0,m.table/2,0],[2.1,m.table,1.0])
    box('awning',[0,2.2,.1],[2.24,.5,1.62],'fixed')
    access(.9,2.2)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown alley object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
