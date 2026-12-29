import { X, Y, Z, O, hinge } from '../math.js'

// Show furniture of a wealthy house, about 1660 to 1820. Fronts face +Z.
const signs=[-1,1]

export const specs = {
  // Low chair in black wood with spiral members and a caned seat.
  spiralChair: {family:'street',size:[.50,.95,.49],measures:{seat:.42,width:.50,depth:.46,back:.93}},
  // Tall two-door cupboard with metal marquetry. open swings both doors.
  marquetryCupboard: {family:'street',size:[1.52,3.05,.66],state:{open:0},
    measures:{body:[1.36,.50],door:[.42,2.60],hinge:[.665,.262],shelves:[.95,1.48,2.01]}},
  // Writing cabinet with small drawers on a spiral-legged stand. open swings the centre door.
  drawerCabinet: {family:'street',size:[1.13,1.56,.51],state:{open:0},
    measures:{stand:.74,body:[1.04,.42],top:1.44,door:[.36,.40]}},
  // Domed casket on its own stand. lid turns on the rear edge.
  casketStand: {family:'street',size:[.98,1.16,.60],state:{lid:0},
    measures:{stand:.62,body:[.84,.48],rim:.96}},
  // Two-door chest with a marble slab and corner columns.
  marbleCommode: {family:'street',size:[1.60,.92,.60],state:{open:0},
    measures:{top:.92,body:[1.46,.50],door:[.13,.77],slab:.035}},
  // Slab inlaid with coloured stones on four fluted columns.
  inlaidTable: {family:'street',size:[1.50,.84,.90],measures:{top:.84,slab:.05,columns:[.56,.28],radius:.062}},
  // Four branches on a tripod pedestal. Each wick anchor is the root of a flame.
  branchCandelabrum: {family:'street',size:[.594,1.828,.594],
    measures:{branch:.25,cup:1.62,candle:.20,wick:.008}},
  // Single light for a table or cabinet.
  pillarCandlestick: {family:'street',size:[.17,.548,.17],
    measures:{cup:.36,candle:.18,wick:.008}},
  // Porcelain jar with a domed cover.
  coveredJar: {family:'street',size:[.32,.56,.32],measures:{rim:.44,radius:.16}},
  // Single light on a gilt tripod.
  tripodTorchere: {family:'street',size:[.456,1.638,.397],measures:{cup:1.42,candle:.21,wick:.008}},
  // Fluted pedestal for a vase or a candlestick.
  flutedStand: {family:'street',size:[.34,1.02,.34],measures:{top:1.02,radius:.095}},
  // Great table with an inlaid slab on a carved trestle of scrolled buttresses.
  buttressTable: {family:'street',size:[2.74,.92,1.37],measures:{top:.92,slab:.05,trestle:.66}},
  // Carved drum with a cover between metal mounts.
  mountedVase: {family:'street',size:[.24,.58,.24],measures:{rim:.40,radius:.09}},
  // Long upholstered stool with turned feet.
  longStool: {family:'street',size:[1.20,.44,.46],measures:{seat:.44,rail:.27}},
}
const feet=(contact,x,z,r=.02)=>{ for (const s of signs) for (const q of signs) contact('foot.'+s+'.'+q,[s*x,0,q*z],'fixed',r) }
const doors=(m,state,rigs,x,z)=>{ for (const [id,s] of [['left',-1],['right',1]]) rigs[id]=hinge(Y,s*state.open*1.9,O,[s*x,0,z]) }
const wicks=(m,anchor,list)=>{
  for (const [id,[x,z]] of list) anchor('wick.'+id,'mount',[x,m.cup+m.candle+m.wick,z],'fixed',Y,Z)
}
const poses = {
  spiralChair(m,s,{anchor,contact,surface,box,access}) {
    feet(contact,m.width/2-.03,m.depth/2-.03)
    anchor('seat','seat',[0,m.seat,0],'fixed',Z,Y)
    anchor('rail','hand',[0,m.back-.05,-.26],'fixed',Z,Y)
    surface('seat',[0,m.seat,0],[m.width-.08,m.depth-.08])
    box('seat',[0,m.seat/2,0],[m.width,m.seat,m.depth])
    box('back',[0,.68,-.23],[m.width,.50,.08])
    access(.7,.7)
  },
  marquetryCupboard(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    const [x,z]=m.hinge
    doors(m,state,rigs,x,z)
    feet(contact,.62,.19,.04)
    for (const [i,y] of m.shelves.entries()) surface('shelf.'+i,[0,y+.012,-.01],[1.26,.42])
    for (const [id,s] of [['left',-1],['right',1]]) {
      anchor('key.'+id,'hand',[-s*(x-.05),1.42,.03],id,Z,Y)
      box('door.'+id,[-s*x/2,1.51,.012],[x,2.18,.03],id)
    }
    box('body',[0,1.52,-.02],[1.40,3.04,.52])
    access(.9,1.5)
    result.angle=state.open*1.9
  },
  drawerCabinet(m,state,{rigs,anchor,contact,surface,box,access}) {
    const [w,h]=m.door,y=(m.stand+m.top)/2
    rigs.door=hinge(Y,-state.open*1.9,O,[-w/2,y,m.body[1]/2+.004])
    feet(contact,.46,.17)
    anchor('door','hand',[w-.03,0,.03],'door',Z,Y)
    surface('top',[0,1.56,0],[.80,.30])
    box('stand',[0,m.stand/2,0],[1.08,m.stand,.46])
    box('body',[0,(m.stand+1.56)/2,0],[1.14,1.56-m.stand,.50])
    box('door',[w/2,0,.01],[w,h,.02],'door')
    access(.7,1.1)
  },
  casketStand(m,state,{rigs,anchor,contact,box,access}) {
    rigs.lid=hinge(X,-state.lid*1.75,O,[0,m.rim,-m.body[1]/2])
    feet(contact,.41,.22)
    anchor('lid','hand',[0,.04,m.body[1]+.02],'lid',Z,Y)
    for (const s of signs) anchor('handle.'+s,'hand',[s*.45,.80,0],'fixed',[s,0,0],Y)
    box('stand',[0,m.stand/2,0],[.96,m.stand,.58])
    box('body',[0,(m.stand+m.rim)/2,0],[.90,m.rim-m.stand,.54])
    box('lid',[0,.10,m.body[1]/2],[.90,.20,.54],'lid')
    access(.7,.9)
  },
  marbleCommode(m,state,{rigs,anchor,contact,surface,box,access}) {
    doors(m,state,rigs,.60,.235)
    feet(contact,.66,.20,.03)
    surface('top',[0,m.top,0],[1.54,.54])
    surface('shelf',[0,.462,-.01],[1.2,.40])
    for (const [id,s] of [['left',-1],['right',1]]) {
      anchor('key.'+id,'hand',[-s*.56,.46,.03],id,Z,Y)
      box('door.'+id,[-s*.30,.45,.012],[.60,.64,.03],id)
    }
    box('body',[0,m.top/2,-.01],[1.56,m.top,.56])
    access(.8,1.5)
  },
  inlaidTable(m,s,{anchor,contact,surface,box,access}) {
    feet(contact,.60,.32,.05)
    anchor('edge','edge',[0,m.top,.44],'fixed',Z,Y)
    surface('top',[0,m.top,0],[1.44,.84])
    box('plinth',[0,.05,0],[1.30,.10,.74])
    box('top',[0,m.top-.05,0],[1.50,.10,.90])
    for (const x of signs) for (const z of signs) box('column.'+x+'.'+z,[x*m.columns[0],.42,z*m.columns[1]],[.13,.64,.13])
    access(.8,1.4)
  },
  branchCandelabrum(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; contact('foot.'+i,[.24*Math.sin(a),0,.24*Math.cos(a)],'fixed',.03) }
    wicks(m,anchor,[['right',[m.branch,0]],['front',[0,m.branch]],['left',[-m.branch,0]],['rear',[0,-m.branch]]])
    box('foot',[0,.12,0],[.50,.24,.50])
    box('shaft',[0,.75,0],[.18,1.02,.18])
    box('branches',[0,1.55,0],[.60,.60,.60])
    access(.6,.7)
  },
  pillarCandlestick(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; contact('foot.'+i,[.07*Math.sin(a),0,.07*Math.cos(a)],'fixed',.01) }
    wicks(m,anchor,[['top',[0,0]]])
    anchor('grip','hand',[0,.22,0],'fixed',Z,Y)
    box('body',[0,.274,0],[.17,.548,.17])
    access(.4,.4)
  },
  coveredJar(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) { const a=i*Math.PI/2; contact('foot.'+i,[.08*Math.sin(a),0,.08*Math.cos(a)],'fixed',.01) }
    anchor('knob','hand',[0,.54,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    box('jar',[0,.28,0],[.32,.56,.32])
    access(.4,.5)
  },
  tripodTorchere(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<3;i++) { const a=i*2*Math.PI/3; contact('foot.'+i,[.205*Math.sin(a),0,.205*Math.cos(a)],'fixed',.03) }
    wicks(m,anchor,[['top',[0,0]]])
    box('foot',[0,.16,0],[.45,.32,.40])
    box('shaft',[0,.95,0],[.22,1.26,.22])
    access(.6,.6)
  },
  flutedStand(m,s,{anchor,contact,surface,box,access}) {
    feet(contact,.14,.14)
    anchor('top','mount',[0,m.top,0],'fixed',Y,Z)
    surface('top',[0,m.top,0],[.28,.28])
    box('stand',[0,m.top/2,0],[.34,m.top,.34])
    access(.5,.6)
  },
  buttressTable(m,s,{anchor,contact,surface,box,access}) {
    feet(contact,m.trestle+.06,.45,.05)
    for (const q of signs) anchor('edge.'+q,'edge',[0,m.top,q*.68],'fixed',[0,0,q],Y)
    surface('top',[0,m.top,0],[2.68,1.31])
    box('trestle',[0,.38,0],[1.6,.76,1.05])
    box('top',[0,m.top-.07,0],[2.74,.14,1.37])
    access(.8,2.4)
  },
  mountedVase(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) { const a=i*Math.PI/2; contact('foot.'+i,[.09*Math.sin(a),0,.09*Math.cos(a)],'fixed',.01) }
    anchor('knob','hand',[0,.55,0],'fixed',Y,Z)
    anchor('mouth','fill',[0,m.rim,0],'fixed',Y,Z)
    box('vase',[0,.29,0],[.24,.58,.24])
    access(.4,.5)
  },
  longStool(m,s,{anchor,contact,surface,box,access}) {
    feet(contact,.54,.17)
    for (const x of [-.3,.3]) anchor('seat.'+x,'seat',[x,m.seat,0],'fixed',Z,Y)
    surface('seat',[0,m.seat,0],[1.10,.38])
    anchor('edge','edge',[0,.36,.22],'fixed',Z,Y)
    box('stool',[0,m.seat/2,0],[1.20,m.seat,.46])
    access(.6,1.2)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown cabinetry object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
