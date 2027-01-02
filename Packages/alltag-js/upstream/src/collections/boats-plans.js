import { X, Y } from '../math.js'

// Working craft for rivers and ponds. The keel line runs along X, the bow points to +X.
const signs=[-1,1]
export const specs = {
  // Flat-bottomed plank boat with rising ends, three thwarts and a small foredeck.
  riverBoat: {family:'street',size:[7.475,1.067,1.956],measures:{length:7.4,beam:1.9,side:.62,draught:.20,thwart:.40,capacity:1200}},
  // Pair of sweep oars and a boat hook lying on two billets.
  // One oar ready to use: place `pivot` on the thole and turn it. The grip points to -X, the blade stands on edge.
  sweepOar: {family:'street',size:[3.4,.15,.066],measures:{inboard:.79,pivot:.075,blade:[.72,.15]}},
  oarPair: {family:'street',size:[3.62,.136,.52],measures:{length:3.6,blade:[.72,.15]}},
}
const poses = {
  riverBoat(m,s,{anchor,contact,surface,box,access,result}) {
    result.draught=m.draught
    for (const x of signs) for (const z of signs) contact('chine.'+x+'.'+z,[x*1.6,0,z*.55],'fixed',.06)
    for (const x of [-1.9,.2,1.8]) anchor('thwart.'+x,'seat',[x,m.thwart,0],'fixed',X,Y)
    for (const z of signs) anchor('tholepin.'+z,'joint',[-.18,m.side+.06,z*.90],'fixed',Y,X)
    anchor('waterline','mount',[0,m.draught,0],'fixed',Y,X)
    anchor('painter','joint',[3.42,.86,0],'fixed',X,Y)
    surface('floor',[0,.08,0],[3.6,1.1])
    box('hull',[0,.36,0],[6.2,.72,1.9])
    access(.8,3)
  },
  sweepOar(m,s,{anchor,contact,box,access}) {
    contact('blade',[2.3,0,0],'fixed',.03)
    anchor('pivot','joint',[0,m.pivot,0],'fixed',Y,X)
    anchor('grip','hand',[.07-m.inboard,m.pivot,0],'fixed',[-1,0,0],Y)
    box('oar',[.91,.075,0],[3.4,.15,.07])
    access(.6,2)
  },
  oarPair(m,s,{anchor,contact,box,access}) {
    for (const x of signs) for (const z of signs) contact('billet.'+x+'.'+z,[x*.95,0,z*.20],'fixed',.03)
    for (const z of signs) anchor('grip.'+z,'hand',[-1.72,.105,z*.12],'fixed',[-1,0,0],Y)
    box('oars',[0,.08,0],[m.length,.16,.5])
    access(.6,2)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown boat object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
