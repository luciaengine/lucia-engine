import { X, Y, Z, O, hinge } from '../math.js'

// Kitchen, cellar and boiler room of a large house or inn about 1900. Fronts face +Z.
const signs=[-1,1]

export const specs = {
  // Cast-iron sections bolted one behind the other. open swings the fire door.
  sectionalBoiler: {family:'market',size:[.90,1.66,1.515],state:{open:0},
    measures:{width:.78,shoulder:.98,top:1.30,sections:8,pitch:.15,front:.62,door:[.36,.27],doorAt:.76,travel:1.9}},
  // Free-standing range, fired from the front. open lowers the left oven door.
  kitchenRange: {family:'market',size:[2.30,.856,1.10],state:{open:0},
    measures:{length:2.10,depth:.90,plate:.82,front:.45,oven:[.52,.36],ovens:[-.62,.62],sill:.24,travel:1.5}},
  // Sheet-metal hood that hangs over a range on four rods. y = 0 is its lower rim, a stub at the top takes the pipe.
  rangeHood: {family:'market',size:[2.50,.62,1.325],measures:{rim:[1.24,.65],skirt:.11,neck:[.42,.22],shoulder:.46,pipe:.13,top:.62,rods:[1.05,.46]}},
  // Stone trough on two piers with a slab and a tap behind.
  stoneSink: {family:'market',size:[1.20,1.34,.61],
    measures:{length:1.20,depth:.56,rim:.84,bowl:.17,wall:.07,spout:[0,1.09,-.06]}},
  // Column with two taps for a bar counter. pull opens the right tap.
  beerFont: {family:'market',size:[.44,.665,.245],state:{pull:0},
    measures:{arm:.43,taps:[-.13,.13],spout:.30,reach:.105,travel:.9}},
  // Wooden rack for lying bottles, necks to the front.
  bottleRack: {family:'market',size:[1.30,1.62,.36],measures:{columns:12,rows:7,pitch:.098,first:.14,rise:.205,depth:.30}},
  // Tipped coal, highest in the middle.
  coalHeap: {family:'market',size:[2.21,.78,1.805],measures:{radius:[1.06,.86],height:.74,lump:.055}},
  // Post with four double-sided frames and a blank sign.
  noticeStand: {family:'market',size:[1.04,2.58,1.04],measures:{base:.45,frame:[.64,.93],sill:1.05,gap:.08,sign:[.80,.34]}},
}

const poses = {
  sectionalBoiler(m,state,{rigs,anchor,contact,box,access,result}) {
    const [w,h]=m.door,a=state.open*m.travel,z=m.front
    rigs.door=hinge(Y,-a,O,[-w/2,m.doorAt,z+.03])
    for (const x of signs) for (const s of signs) contact('base.'+x+'.'+s,[x*.38,0,s*.5],'fixed',.03)
    anchor('fire','fill',[0,m.doorAt,z],'fixed',Z,Y)
    anchor('handle','hand',[w-.03,0,.05],'door',Z,Y)
    anchor('flow','joint',[0,1.66,-.30],'fixed',Y,Z)
    for (const s of signs) anchor('return.'+s,'joint',[s*.44,.28,-.44],'fixed',[s,0,0],Y)
    anchor('flue','joint',[0,.62,-.81],'fixed',[0,0,-1],Y)
    box('boiler',[0,.67,0],[.86,1.34,1.36])
    box('door',[w/2,0,.02],[w,h,.05],'door')
    access(.9,1.5)
    result.doorAngle=a
  },
  kitchenRange(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    const a=state.open*m.travel
    rigs.oven=hinge(X,a,O,[m.ovens[0],m.sill+.01,m.front+.005])
    for (const x of signs) for (const s of signs) contact('base.'+x+'.'+s,[x*.95,0,s*.36],'fixed',.03)
    surface('plate',[0,m.plate,0],[m.length-.04,m.depth-.04])
    anchor('plate','support',[0,m.plate,0],'fixed',Y,Z)
    anchor('oven','cargo',[m.ovens[0],m.sill+.04,.2],'fixed',Z,Y)
    anchor('handle','hand',[0,m.oven[1]-.05,.05],'oven',Z,Y)
    box('body',[0,.41,0],[m.length,.82,m.depth])
    access(.9,2)
    result.doorAngle=a
  },
  rangeHood(m,state,{anchor,contact,box,access}) {
    const [x,z]=m.rods
    for (const i of signs) for (const j of signs) {contact('rim.'+i+'.'+j,[i*(m.rim[0]-.02),0,j*(m.rim[1]-.02)],'fixed',.02);anchor('rod.'+i+'.'+j,'mount',[i*x,m.top,j*z],'fixed',Y,Z)}
    anchor('pipe','joint',[0,m.top,0],'fixed',Y,Z)
    anchor('range','mount',O,'fixed',[0,-1,0],Z)
    box('skirt',[0,.12,0],[2*m.rim[0],.24,2*m.rim[1]]);box('neck',[0,(m.shoulder+.24)/2,0],[1.4,m.shoulder-.24,.8]);box('pipe',[0,(m.shoulder+m.top)/2,0],[.3,m.top-m.shoulder,.3])
    access(.9,2)
  },
  stoneSink(m,state,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const s of signs) contact('pier.'+x+'.'+s,[x*.44,0,s*.17],'fixed',.03)
    surface('bowl',[0,m.rim-m.bowl,.03],[m.length-2*m.wall,m.depth-2*m.wall])
    anchor('spout','outlet',m.spout,'fixed',[0,-1,0],Z)
    anchor('tap','hand',[0,1.24,-.20],'fixed',Y,Z)
    box('sink',[0,.42,.03],[m.length,.84,m.depth])
    box('slab',[0,1.09,-.28],[m.length,.50,.06])
    access(.7,1.2)
  },
  beerFont(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    const a=state.pull*m.travel
    rigs.lever=hinge(X,a,O,[m.taps[1],m.arm+.035,m.reach-.02])
    for (const x of signs) for (const s of signs) contact('foot.'+x+'.'+s,[x*.17,0,.03+s*.09],'fixed',.01)
    for (const [i,x] of m.taps.entries()) anchor('spout.'+i,'outlet',[x,m.spout,m.reach],'fixed',[0,-1,0],Z)
    anchor('lever','hand',[0,.10,0],'lever',Y,Z)
    surface('tray',[0,.03,.03],[.38,.18])
    box('font',[0,.33,.03],[.44,.66,.24])
    access(.4,.6)
    result.leverAngle=a
  },
  bottleRack(m,state,{anchor,contact,box,access,result}) {
    for (const x of signs) for (const s of signs) contact('leg.'+x+'.'+s,[x*.62,0,s*.14],'fixed',.02)
    for (let r=0;r<m.rows;r++) anchor('row.'+r,'cargo',[0,m.first+r*m.rise,0],'fixed',Z,Y)
    box('rack',[0,.81,0],[1.30,1.62,.34])
    access(.6,1.3)
    result.count=m.rows*m.columns
  },
  coalHeap(m,state,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) contact('toe.'+i,[.9*m.radius[0]*Math.cos(i*Math.PI/2),0,.9*m.radius[1]*Math.sin(i*Math.PI/2)],'fixed',.05)
    anchor('top','cargo',[0,m.height,0],'fixed',Y,Z)
    box('foot',[0,.18,0],[1.7*m.radius[0],.36,1.7*m.radius[1]])
    box('crown',[0,.52,0],[.9*m.radius[0],.42,.9*m.radius[1]])
    access(.8,1.6)
  },
  noticeStand(m,state,{anchor,contact,box,access}) {
    for (const x of signs) for (const s of signs) contact('base.'+x+'.'+s,[x*.4,0,s*.4],'fixed',.03)
    const [w,h]=m.frame,r=(m.gap+w/2)*Math.SQRT1_2
    for (let i=0;i<4;i++) {
      const a=(i+.5)*Math.PI/2,d=[Math.sin(a),0,Math.cos(a)]
      anchor('sheet.'+i,'mount',[r*Math.SQRT2*d[0],m.sill+h/2,r*Math.SQRT2*d[2]],'fixed',[d[2],0,-d[0]],Y)
    }
    anchor('sign','mount',[0,2.41,.04],'fixed',Z,Y)
    box('base',[0,.16,0],[.9,.32,.9])
    box('frames',[0,m.sill+h/2,0],[1.04,h,1.04])
    box('sign',[0,2.41,0],[.8,.34,.08])
    access(.7,1.4)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown basement object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
