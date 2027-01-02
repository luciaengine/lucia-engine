import { X, Y, Z, O, hinge } from '../math.js'

// Boiler and engine room gear about 1900 to 1914. Long tools lie along X, business end at +X.
const signs=[-1,1]
export const specs = {
  // Broad scoop with a T-handle for throwing coal.
  stokerShovel: {family:'garden',size:[1.15,0.129,0.271],measures:{tip:.56,grip:[-.585,.045,0],shaft:.0165}},
  // Long bar that lifts and breaks clinker on the grate.
  sliceBar: {family:'garden',size:[2.2,0.025,0.102],measures:{length:2.2,radius:.0125}},
  fireRake: {family:'garden',size:[2.103,0.101,0.284],measures:{length:2.1,radius:.0115}},
  // tip lifts the legs and rolls the barrow over its wheel. load heaps the coal.
  coalBarrow: {family:'garden',size:[0.649,0.571,1.545],state:{tip:0,load:.75},measures:{axle:[0,.19,.56],swing:.95,grip:[.25,.52,-.74],floor:.325}},
  // press dents the sprung bottom of the can.
  oilCan: {family:'garden',size:[0.113,0.331,0.32],state:{press:0},measures:{radius:.056,spout:[0,.325,.23]}},
  cottonWaste: {family:'garden',size:[0.275,0.117,0.228],measures:{size:[.30,.12,.25]}},
  openSpanner: {family:'garden',size:[0.613,0.021,0.104],measures:{jaw:.046,small:.036,length:.62}},
  // lid is also the cup. bail swings the wire handle.
  teaCan: {family:'garden',size:[0.135,0.255,0.123],state:{lid:0,bail:1},measures:{radius:.058,height:.155,pivot:.132,rise:.115}},
  // Engine-room log on a board. sheet turns the top page.
  logBoard: {family:'garden',size:[0.224,0.025,0.333],state:{sheet:0},measures:{half:[.112,.165],top:.0085,hinge:-.128}},
}
const poses = {
  stokerShovel(m,s,{anchor,contact,box,access}) {
    contact('blade.1',[.50,0,.07],'fixed',.03);contact('blade.-1',[.50,0,-.07],'fixed',.03)
    for (const i of signs) contact('handle.'+i,[-.572,0,i*.055],'fixed',.01)
    anchor('grip','hand',m.grip,'fixed',Z,Y)
    anchor('shaft','hand',[-.10,.085,0],'fixed',X,Y)
    anchor('blade','cargo',[.40,.02,0],'fixed',Y,X)
    anchor('edge','edge',[m.tip,.004,0],'fixed',X,Y)
    box('blade',[.40,.05,0],[.36,.10,.27]);box('shaft',[-.18,.08,0],[.84,.08,.04])
    access(.8,1.2)
  },
  sliceBar(m,s,{anchor,contact,box,access}) {
    const L=m.length/2
    contact('tip',[L-.02,0,0],'fixed',.02);contact('middle',[0,0,0],'fixed',.01);contact('eye',[-L+.05,0,0],'fixed',.02)
    anchor('grip','hand',[-L+.12,m.radius,0],'fixed',X,Y)
    anchor('lower','hand',[-L+.80,m.radius,0],'fixed',X,Y)
    anchor('tip','edge',[L,.004,0],'fixed',X,Y)
    box('bar',[0,.0125,0],[2*L,.025,.05])
    access(.6,2.2)
  },
  fireRake(m,s,{anchor,contact,box,access}) {
    const L=m.length/2
    for (const i of signs) contact('head.'+i,[L-.013,0,i*.10],'fixed',.01)
    contact('eye',[-L+.05,0,0],'fixed',.02)
    anchor('grip','hand',[-L+.12,.016,0],'fixed',X,Y)
    anchor('lower','hand',[-L+.80,.05,0],'fixed',X,Y)
    anchor('head','edge',[L-.013,.004,0],'fixed',Z,Y)
    box('bar',[-.05,.05,0],[2*L-.1,.10,.04]);box('head',[L-.013,.055,0],[.03,.11,.26])
    access(.6,2.1)
  },
  coalBarrow(m,s,{rigs,anchor,contact,surface,box,access,result}) {
    const [,ay,az]=m.axle,a=s.tip*m.swing,at=(x,y,z)=>[x,y-ay,z-az]
    // Everything but the wheel turns about the axle.
    rigs.body=hinge(X,a,O,m.axle);rigs.coal=hinge(X,a,O,m.axle)
    contact('wheel',[0,0,az],'fixed',.03)
    for (const i of signs) contact('leg.'+i,at(i*.20,0,-.27),'body',.02,s.tip===0)
    for (const i of signs) anchor('handle.'+(i>0?'right':'left'),'hand',at(i*m.grip[0],m.grip[1],m.grip[2]),'body',Z,Y)
    anchor('load','cargo',at(0,m.floor+.05,.06),'body',Y,Z)
    anchor('lip','outlet',at(0,.545,.53),'body',Z,Y)
    if (!s.tip&&!s.load) surface('floor',[0,m.floor,.02],[.36,.44])
    box('tray',at(0,.44,.10),[.62,.30,.95],'body')
    box('handles',at(0,.45,-.55),[.56,.14,.45],'body')
    box('wheel',[0,ay,az],[.06,2*ay,2*ay])
    access(.9,1.0)
    result.angle=a
  },
  oilCan(m,s,{rigs,anchor,contact,box,access}) {
    rigs.bottom=hinge(Y,0,O,[0,.0085*s.press,0])
    for (const i of signs) {contact('x.'+i,[i*.054,0,0],'fixed',.004);contact('z.'+i,[0,0,i*.054],'fixed',.004)}
    anchor('grip','hand',[0,.115,-.058],'fixed',Y,[0,0,-1])
    anchor('spout','outlet',m.spout,'fixed',[0,.8,.6],[0,.6,-.8])
    anchor('fill','fill',[0,.13,0],'fixed',Y,Z)
    box('can',[0,.065,0],[.12,.13,.12]);box('spout',[0,.23,.13],[.02,.20,.20])
    access(.4,.4)
  },
  cottonWaste(m,s,{anchor,contact,box,access}) {
    const [x,h,z]=m.size
    for (const i of signs) {contact('x.'+i,[i*x*.28,0,0],'fixed',.03);contact('z.'+i,[0,0,i*z*.28],'fixed',.03)}
    anchor('grip','hand',[0,h*.6,0],'fixed',X,Y)
    box('bundle',[0,h/2,0],m.size)
    access(.4,.4)
  },
  openSpanner(m,s,{anchor,contact,box,access}) {
    const L=m.length/2
    for (const i of signs) contact('head.'+i,[i*(L-.09),0,0],'fixed',.03)
    anchor('grip','hand',[-.06,.012,0],'fixed',X,Y)
    anchor('jaw.large','joint',[L-.035,.012,.012],'fixed',X,Y)
    anchor('jaw.small','joint',[-L+.030,.012,-.010],'fixed',[-1,0,0],Y)
    box('spanner',[0,.011,0],[2*L,.022,.10])
    access(.4,.7)
  },
  teaCan(m,s,{rigs,anchor,contact,box,access}) {
    const t=s.lid,u=Math.min(1,Math.max(0,(t-.2)/.25)),v=Math.max(0,(t-.45)/.55)
    // The bail falls aside first. The cup lifts straight off, turns over and stands beside the can.
    const e=v*v*(3-2*v),flip=Math.PI*e,h=.148+.062*u
    rigs.lid=hinge(Z,-flip,O,[.150*e,(h+.10*Math.sin(Math.PI*e))*(1-e)+(.0515+.10*Math.sin(Math.PI*e))*e,0])
    rigs.bail=hinge(X,Math.max(1-s.bail,Math.min(1,t/.2))*1.75,O,[0,m.pivot,0])
    for (const i of signs) {contact('x.'+i,[i*.052,0,0],'fixed',.004);contact('z.'+i,[0,0,i*.052],'fixed',.004)}
    anchor('grip','hand',[0,m.rise,0],'bail',X,Y)
    anchor('cup','hand',[0,.050,0],'lid',Y,Z)
    if (t>.3) anchor('mouth','outlet',[0,m.height,0],'fixed',Y,Z)
    box('can',[0,.08,0],[.12,.16,.12]);box('cup',[0,.025,0],[.09,.05,.09],'lid')
    access(.4,.4)
  },
  logBoard(m,s,{rigs,anchor,contact,surface,box,access}) {
    const [x,z]=m.half
    for (const i of signs) for (const j of signs) contact('board.'+i+'.'+j,[i*(x-.02),0,j*(z-.02)],'fixed',.02)
    // The top sheet curls over the clip. Its end follows the same curve as the mesh.
    rigs.sheet=hinge(X,0,O,[0,m.top,m.hinge])
    anchor('clip','mount',[0,.022,-.150],'fixed',X,Y)
    anchor('edge','hand',[-x,.004,.04],'fixed',Z,Y)
    anchor('pencil','hand',[.100,.012,.03],'fixed',Z,Y)
    anchor('writing','support',[0,m.top+.002,.02],'fixed',Y,[0,0,-1])
    surface('page',[0,m.top+.002,.02],[.17,.24])
    box('board',[0,.008,0],[2*x,.016,2*z])
    access(.4,.5)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown stokehold object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
