import { X, Y, Z } from '../math.js'

// Household and storage goods of classical antiquity. +Z faces the user.
const signs=[-1,1]
export const specs = {
  // Pointed wine amphora held upright by a turned three-legged ring.
  amphoraStand: {family:'market',size:[.419,1.10,.405],measures:{height:1.10,toe:.09,belly:.165,shoulder:.72,ring:.30,mouth:.062,capacity:26}},
  // Four amphorae side by side in a low timber frame.
  amphoraRack: {family:'market',size:[1.66,1.10,.512],measures:{height:1.10,toe:.09,belly:.165,mouth:.062,pitch:.385,rail:.42}},
  // Large earthenware store jar with a stone lid.
  dolium: {family:'market',size:[1.10,1.31,1.10],measures:{belly:.55,shoulder:.74,mouth:.24,height:1.31,capacity:450}},
  // Bronze lamp stand on three feet with an oil lamp on its dish.
  lampStand: {family:'market',size:[.341,1.318,.391],measures:{height:1.26,dish:.115,flame:[.112,1.318,0]}},
  // Folding stool with crossed curved legs and a leather seat.
  curvedStool: {family:'market',size:[.558,.484,.444],measures:{seat:.45,width:.50,depth:.38}},
  // Marble bench on two carved supports.
  marbleBench: {family:'market',size:[1.70,.46,.50],measures:{seat:.46,slab:.09,supportX:.56}},
}
const jar=(m,x,{anchor,box})=>{
  anchor('mouth.'+x,'fill',[x,m.height,0],'fixed',Y,Z)
  for (const s of signs) anchor('handle.'+x+'.'+s,'hand',[x+s*.12,.90,0],'fixed',[s,0,0],Y)
  box('jar.'+x,[x,.60,0],[2*m.belly,1.0,2*m.belly])
}
const poses = {
  amphoraStand(m,s,api) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; api.contact('foot.'+i,[.215*Math.sin(a),0,.215*Math.cos(a)],'fixed',.015) }
    jar(m,0,api)
    api.box('stand',[0,.16,0],[.40,.32,.40])
    api.access(.5,.6)
  },
  amphoraRack(m,s,api) {
    for (const x of signs) for (const z of signs) api.contact('post.'+x+'.'+z,[x*.79,0,z*.22],'fixed',.03)
    for (let i=0;i<4;i++) jar(m,(i-1.5)*m.pitch,api)
    api.box('frame',[0,m.rail/2,0],[1.66,m.rail,.52])
    api.access(.6,1.6)
  },
  dolium(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) contact('foot.'+i,[.17*Math.cos(i*Math.PI/2),0,.17*Math.sin(i*Math.PI/2)],'fixed',.03)
    anchor('mouth','fill',[0,m.height-.10,0],'fixed',Y,Z)
    anchor('lid','hand',[0,m.height,0],'fixed',X,Y)
    box('jar',[0,.60,0],[1.0,1.2,1.0])
    access(.6,1.0)
  },
  lampStand(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3+Math.PI/2; contact('foot.'+i,[.215*Math.sin(a),0,.215*Math.cos(a)],'fixed',.012) }
    anchor('flame','mount',m.flame,'fixed',Y,Z)
    anchor('dish','support',[0,m.height,0],'fixed',Y,Z)
    anchor('shaft','hand',[0,.80,0],'fixed',X,Y)
    box('feet',[0,.07,0],[.40,.14,.40])
    box('shaft',[0,.70,0],[.06,1.12,.06])
    access(.4,.5)
  },
  curvedStool(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('foot.'+x+'.'+z,[x*.235,0,z*.19],'fixed',.018)
    anchor('seat','seat',[0,m.seat,0],'fixed',Z,Y)
    surface('seat',[0,m.seat,0],[.44,.34])
    for (const x of signs) anchor('rail.'+x,'hand',[x*.27,m.seat+.03,0],'fixed',[x,0,0],Y)
    box('stool',[0,m.seat/2,0],[.58,m.seat,.44])
    access(.6,.8)
  },
  marbleBench(m,s,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('plinth.'+x+'.'+z,[x*m.supportX,0,z*.17],'fixed',.05)
    for (const x of [-.5,0,.5]) anchor('seat.'+x,'seat',[x,m.seat,0],'fixed',Z,Y)
    for (const x of signs) anchor('edge.'+x,'edge',[x*.85,m.seat-.04,0],'fixed',[x,0,0],Y)
    surface('seat',[0,m.seat,0],[1.6,.42])
    box('slab',[0,m.seat-m.slab/2,0],[1.7,m.slab,.5])
    for (const x of signs) box('support.'+x,[x*m.supportX,.185,0],[.16,.37,.42])
    access(.6,1.7)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown antique object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
