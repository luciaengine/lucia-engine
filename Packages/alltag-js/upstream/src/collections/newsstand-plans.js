import { X, Y, Z, O, hinge } from '../math.js'

// Wares and fittings of a news and book stall about 1900. The buyer stands at +Z.
const signs=[-1,1]

export const specs={
  // Bound books side by side, some leaning, with a lying pile at the right end. The seed deals the volumes.
  bookRow: {family:'market',size:[.66,.235,.171],measures:{length:.66,height:.235,depth:.17,pile:.19}},
  // Folded newspapers in piles on a sloping board with a front lip.
  paperBoard: {family:'market',size:[1.24,.234,.584],measures:{length:1.24,depth:.60,front:.045,back:.215,columns:5}},
  // Four stepped tiers of illustrated magazines, each leaning behind a lath.
  magazineSteps: {family:'market',size:[1.04,1.04,.488],measures:{length:1.04,height:1.04,depth:.52,tiers:4,each:5}},
  // Revolving stand with three columns of picture postcards on each of four faces.
  postcardStand: {family:'market',size:[.441,1.742,.424],state:{spin:0},
    measures:{height:1.742,foot:.25,half:.165,bottom:.60,top:1.60,rows:6,columns:3}},
  // Open cigar boxes on two steps, lids up. The seed decides how many cigars are left.
  cigarBoxes: {family:'market',size:[.74,.31,.37],measures:{length:.74,depth:.36,step:.10,box:[.215,.052,.145],columns:3}},
}
const corners=(contact,x,z,r)=>{for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*x,0,j*z],'fixed',r)}
const poses={
  bookRow(m,_,{contact,anchor,box,access}) {
    corners(contact,m.length/2-.02,m.depth/2-.02,.012)
    anchor('spines','hand',[0,m.height*.6,m.depth/2],'fixed',Z,Y)
    box('books',[-m.pile/2,m.height/2,0],[m.length-m.pile,m.height,m.depth]);box('pile',[m.length/2-m.pile/2,.06,0],[m.pile,.12,m.depth])
    access(.5,.8)
  },
  paperBoard(m,_,{contact,anchor,surface,box,access}) {
    corners(contact,m.length/2-.02,m.depth/2-.02,.012)
    for (let i=0;i<m.columns;i++) anchor('pile.'+i,'hand',[(i-(m.columns-1)/2)*.24,.13,.18],'fixed',Z,Y)
    surface('board',[0,(m.front+m.back)/2,0],[m.length-.04,m.depth-.04])
    box('board',[0,.115,0],[m.length,.23,m.depth-.02])
    access(.7,1.4)
  },
  magazineSteps(m,_,{contact,anchor,box,access}) {
    corners(contact,m.length/2-.012,m.depth/2-.03,.012)
    for (let i=0;i<m.tiers;i++) {const t=i/m.tiers;anchor('tier.'+i,'cargo',[0,.06+t*m.height*.84,m.depth/2-.05-t*(m.depth-.06)],'fixed',Z,Y);box('tier.'+i,[0,(i+1)*m.height/m.tiers/2,m.depth/2-(i+.5)*m.depth/m.tiers],[m.length,(i+1)*m.height/m.tiers,m.depth/m.tiers])}
    access(.7,1.3)
  },
  postcardStand(m,state,{rigs,contact,anchor,box,access,result}) {
    rigs.rack=hinge(Y,state.spin*2*Math.PI,O)
    for (let i=0;i<3;i++) {const a=Math.PI/2+i*2*Math.PI/3;contact('foot.'+i,[(m.foot-.02)*Math.cos(a),0,(m.foot-.02)*Math.sin(a)],'fixed',.015)}
    anchor('axis','joint',[0,m.top,0],'fixed',Y,Z);anchor('face','hand',[0,(m.bottom+m.top)/2,m.half],'rack',Z,Y);anchor('edge','edge',[m.half,m.bottom+.1,m.half],'rack',X,Y)
    box('foot',[0,.06,0],[2*m.foot,.12,2*m.foot]);box('post',[0,.35,0],[.05,.50,.05]);box('rack',[0,(m.bottom+m.top)/2,0],[2*m.half,m.top-m.bottom,2*m.half],'rack')
    access(.6,.9);result.cards=4*m.rows*m.columns
  },
  cigarBoxes(m,_,{contact,anchor,surface,box,access}) {
    corners(contact,m.length/2-.02,m.depth/2-.02,.012)
    for (const r of [0,1]) for (let i=0;i<m.columns;i++) anchor('box.'+r+'.'+i,'cargo',[(i-1)*.24,.02+r*m.step+m.box[1],.09-r*.18],'fixed',Y,Z)
    surface('step',[0,m.step+.016,-.09],[m.length,.17]);box('front',[0,.09,.09],[m.length,.18,.18]);box('rear',[0,.155,-.09],[m.length,.31,.18])
    access(.5,.9)
  },
}
export function pose(plan,state,api) {
  if (!Object.hasOwn(poses,plan.kind)) throw new RangeError('Unknown news stall object '+plan.kind)
  poses[plan.kind](plan.measures,state,api)
}
