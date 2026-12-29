import { X, Y, Z, O, hinge } from '../math.js'

// Wooden working craft of northern European rivers and coasts, 1650 to 1900.
// The bow points to +X and port lies at -Z. The keel or flat bottom rests on
// y = 0 like every other model, so a hull can also stand on a slip or a bank.
// Afloat, lower the model by pose.draught: the `waterline` anchor marks the
// middle of the hull at that height and its direction points up. Every floor
// and deck lies above the load line, so a plain water surface never shows inside.
const signs=[-1,1]
/** Mast step of the barge. The shrouds end on the hinge axis, so they stay taut while it turns. */
export const tabernacle={at:[4.4,1.6,0],hounds:7.9,travel:1.53}

export const specs = {
  // Clinker boat for one or two rowers, with both oars laid on the thwarts.
  rowingBoat: {family:'street',size:[5.074,1.009,1.58],
    measures:{draught:.15,floor:.165,seat:.43,seats:[-1.72,-.35,.95],beam:1.55}},
  // Flat lighter with swim ends. load stacks billets in eight steps.
  cargoPunt: {family:'street',size:[9.162,1.17,2.37],state:{load:0},
    measures:{light:.14,laden:.28,floor:.30,hold:[-3.05,3.05],capacity:2200}},
  // Long river barge. mast 1 stands, mast 0 lies aft over the hold.
  riverBarge: {family:'street',size:[19.393,10.18,3.39],state:{mast:1,load:0},
    measures:{light:.26,laden:.48,floor:.50,hold:[-4.4,6.4],capacity:10000}},
  // Open clinker barge of an older build, towed from the bank or steered with the stream.
  towBarge: {family:'street',size:[18.325,6.67,3.095],state:{load:0},
    measures:{light:.20,laden:.40,floor:.44,mast:[.95,6.6],hold:[-3.9,4.2],capacity:9000}},
  // Round-bowed coaster with gaff sails on two masts, both furled.
  coastalSailer: {family:'street',size:[26.921,19.98,5.544],
    measures:{draught:2,deck:2.85,masts:[2.6,-5.9],beam:5.4}},
}

/** Metres of hull below the surface. Cargo carriers sink with their load. */
export const draughtOf=(m,state)=>m.draught??m.light+(m.laden-m.light)*state.load

const poses = {
  rowingBoat(m,s,{anchor,contact,box,surface,access,spaces}) {
    for (const x of [-1.7,0,1.5]) contact('keel.'+x,[x,0,0],'fixed',.03)
    m.seats.forEach((x,i)=>{
      anchor('seat.'+i,'seat',[x,m.seat,0],'fixed',[-1,0,0],Y)
      surface('thwart.'+i,[x,m.seat,0],[.22,.95])
    })
    for (const z of signs) anchor('rowlock.'+z,'joint',[m.seats[1]-.36,.60,z*.76],'fixed',Y,X)
    anchor('painter','mount',[2.36,.74,0],'fixed',X,Y)
    box('hull',[0,.32,0],[4.7,.64,1.5])
    box('stem',[2.2,.55,0],[.6,.8,.5])
    box('board',[0,1.1,0],[5.4,2.2,2.4],'fixed',spaces)
    access(.7,1.6)
  },
  cargoPunt(m,s,{anchor,contact,box,surface,access,spaces,rigs}) {
    rigs.load=rigs.fixed
    for (const x of signs) for (const z of signs) contact('bottom.'+x+'.'+z,[x*2.6,0,z*.9],'fixed',.1)
    for (const x of signs) {
      anchor('post.'+(x>0?'bow':'stern'),'mount',[x*3.92,1.12,-.45],'fixed',Y,X)
      surface('deck.'+(x>0?'bow':'stern'),[x*4,.89,0],[.8,1.7])
    }
    anchor('pole','hand',[0,.964,1.13],'fixed',X,Y)
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[m.hold[1]-m.hold[0],1.85])
    box('hull',[0,.45,0],[8.8,.90,2.4])
    if (s.load) box('load',[0,m.floor+.34*s.load+.02,0],[6.1,.68*s.load+.04,1.8])
    box('handling',[0,1.2,0],[9.4,2.4,3],'fixed',spaces)
    access(.7,3)
  },
  riverBarge(m,s,{anchor,contact,box,surface,access,spaces,rigs,result}) {
    const {at,hounds,travel}=tabernacle,bow=[9.04,2.13,0]
    rigs.load=rigs.fixed
    rigs.mast=hinge(Z,(1-s.mast)*travel,O,at)
    // The forestay pays out through a tackle. Its mesh spans one metre of the
    // stay rig and is drawn out to pose.stay by the renderer.
    const f=rigs.mast,head=[0,1,2].map(k=>f.origin[k]+f.y[k]*hounds)
    const [dx,dy]=[head[0]-bow[0],head[1]-bow[1]]
    rigs.stay=hinge(Z,Math.atan2(-dx,dy),O,bow)
    result.stay=Math.hypot(dx,dy)
    for (const x of signs) for (const z of signs) contact('bottom.'+x+'.'+z,[x*5,0,z*1.1],'fixed',.1)
    anchor('bitt.bow','mount',[7.5,1.73,0],'fixed',Y,X)
    anchor('bitt.stern','mount',[-7.75,1.75,-.55],'fixed',Y,X)
    anchor('helm','hand',[-7.75,2.06,0],'fixed',Y,X)
    anchor('masthead','mount',[0,hounds+.5,0],'mast',Y,X)
    anchor('hinge','joint',O,'mast',Z,Y)
    anchor('load','cargo',[-.6,m.floor,0],'fixed',Y,Z)
    surface('floor',[-.6,m.floor,0],[7.6,2.4])
    box('hull',[0,.7,0],[17.6,1.4,3.3])
    if (s.load) box('load',[-.6,m.floor+.55*s.load+.02,0],[7.4,1.1*s.load+.04,2.7])
    box('shelter',[-5.6,1.7,0],[2.45,1.35,2.5])
    box('mast',[0,4,0],[.3,9,.5],'mast')
    box('mooring',[0,1.4,0],[20.4,2.8,4.4],'fixed',spaces)
    access(.8,4)
  },
  towBarge(m,s,{anchor,contact,box,surface,access,spaces,rigs}) {
    rigs.load=rigs.fixed
    for (const x of signs) for (const z of signs) contact('bottom.'+x+'.'+z,[x*3.6,0,z*.9],'fixed',.1)
    anchor('towline','mount',[m.mast[0],m.mast[1]-.39,.08],'fixed',X,Y)
    anchor('helm','hand',[-5.45,2.51,0],'fixed',Y,X)
    for (const z of signs) { anchor('bitt.bow.'+z,'mount',[6.12,1.75,z*.5],'fixed',Y,X); anchor('bitt.stern.'+z,'mount',[-5.62,1.45,z*.5],'fixed',Y,X) }
    anchor('load','cargo',[0,m.floor,0],'fixed',Y,Z)
    surface('floor',[0,m.floor,0],[m.hold[1]-m.hold[0],1.9])
    box('hull',[0,.65,0],[14.6,1.3,2.9])
    if (s.load) box('load',[0,m.floor+.55*s.load+.02,0],[8,1.1*s.load+.04,2.1])
    box('mast',[m.mast[0],m.mast[1]/2,0],[.3,m.mast[1],.3])
    box('sweep',[-8,1.45,0],[5.3,2.5,.2])
    box('mooring',[0,1.4,0],[18.4,2.8,4.2],'fixed',spaces)
    access(.8,4)
  },
  coastalSailer(m,s,{anchor,contact,box,surface,access,spaces}) {
    for (const x of [-9,-3,3,8]) contact('keel.'+x,[x,0,0],'fixed',.12)
    const [main,mizzen]=m.masts
    anchor('bitt.bow','mount',[6.75,4,0],'fixed',Y,X)
    for (const z of signs) {
      anchor('fairlead.bow.'+z,'mount',[7.6,4.05,z*2.05],'fixed',[0,0,z],Y)
      anchor('fairlead.stern.'+z,'mount',[-8.7,4.1,z*1.8],'fixed',[0,0,z],Y)
      anchor('gangway.'+z,'mount',[-1,3.63,z*2.68],'fixed',[0,0,z],Y)
    }
    anchor('helm','hand',[-8.5,4.62,0],'fixed',Y,X)
    anchor('truck.main','mount',[main+.23,19.9,0],'fixed',Y,X)
    anchor('truck.mizzen','mount',[mizzen,12.6,0],'fixed',Y,X)
    anchor('hatch','cargo',[-1,3.3,0],'fixed',Y,Z)
    surface('deck',[-1,m.deck,0],[11,4.6])
    box('hull',[0,2,0],[20.4,4,5.4])
    box('rudder',[-10.9,2.2,0],[1,4.4,.3])
    box('bowsprit',[12.6,5.3,0],[5.2,2.4,.5])
    box('mast.main',[main,11,0],[.6,16,.6])
    box('mast.mizzen',[mizzen,7.6,0],[.5,9.6,.5])
    box('boom.main',[-1.5,4.95,0],[7.8,1.4,.7])
    box('boom.mizzen',[-8.9,5.6,0],[5.6,1.2,.6])
    box('mooring',[1,3,0],[29,6,7.4],'fixed',spaces)
    access(1,6)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown watercraft object '+plan.kind)
  const m=plan.measures,draught=draughtOf(m,state)
  api.result.draught=draught
  api.anchor('waterline','support',[0,draught,0],'fixed',Y,X)
  describe(m,state,api)
  return api.result
}
