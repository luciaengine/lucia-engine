import { X, Y, Z, O, hinge } from '../math.js'

// Reading, games and music about 1900 to 1914. Everything lies on a table or a
// floor with the reader or player at +Z.
const signs=[-1,1]
/** Height of an open page above the table, from the gutter outwards. */
export const page=(s,[w,rise,edge])=>{
  const t=Math.min(1,Math.max(0,s/w))
  return edge+(rise-edge)*(1-t)**1.1+.0085*Math.sin(Math.PI*Math.min(1,t*1.12))**2*(1-t*.6)-(t<.06?.006*(1-t/.06)**2:0)
}
/** A mid-game position, files a to h from -X and ranks 1 to 8 from +Z. */
export const position={white:'Kg1 Qd3 Ra1 Rf1 Bc4 Be3 Nc3 Nf3 Pa2 Pb2 Pc2 Pd4 Pf2 Pg2 Ph2'.split(' '),
  black:'kg8 qd8 ra8 re8 bc8 bg7 nf6 na6 pa7 pb6 pc6 pf7 pg6 ph7 pe5'.split(' ')}
export const cards=7

export const specs = {
  // Closed cloth-bound book, its spine at -X.
  boundBook: {family:'market',size:[0.146,0.032,0.21],measures:{board:.0028,block:.026}},
  // turn carries one leaf from the right page over to the left.
  openBook: {family:'market',size:[0.297,0.023,0.208],state:{turn:0},measures:{page:[.140,.021,.0065],length:.200}},
  bookPile: {family:'market',size:[0.195,0.176,0.252],measures:{books:5}},
  foldedNewspaper: {family:'market',size:[0.301,0.013,0.215],measures:{copies:1,layers:4}},
  openNewspaper: {family:'market',size:[0.737,0.016,0.552],measures:{sheet:[.75,.55]}},
  letterSet: {family:'market',size:[0.334,0.018,0.229],measures:{pen:[.105,.0068,.045],envelope:[-.075,.0012,.055]}},
  // fan spreads seven cards of a hand around their lower ends.
  playingCards: {family:'market',size:[0.297,0.017,0.112],state:{fan:1},measures:{card:[.063,.088],pivot:[-.06,.105],spread:.95}},
  chessBoard: {family:'market',size:[0.42,0.104,0.42],measures:{pitch:.045,top:.019}},
  violin: {family:'market',size:[0.758,0.089,0.271],measures:{body:.356,scale:.327,top:.0425}},
  // Shaped wooden case with violin and bow. lid opens it to the rear.
  violinCase: {family:'market',size:[0.772,0.136,0.272],state:{lid:0},measures:{split:.076,top:.110,swing:1.8,rear:-.121}},
  teddyBear: {family:'market',size:[0.231,0.292,0.205],measures:{head:.222,seat:.075}},
  // spin 0 lies on its side. The top rises on its point as it gathers speed.
  spinningTop: {family:'market',size:[0.062,0.05,0.058],state:{spin:0},measures:{height:.074,radius:.029,belly:.040,turns:14}},
}
const poses = {
  boundBook(m,s,{anchor,contact,surface,box,access}) {
    for (const i of signs) for (const j of signs) contact('board.'+i+'.'+j,[i*.055,0,j*.09],'fixed',.01)
    anchor('spine','hand',[-.07,.016,0],'fixed',Z,Y)
    surface('cover',[0,.032,0],[.12,.19])
    box('book',[0,.016,0],[.142,.032,.21])
    access(.4,.4)
  },
  openBook(m,s,{rigs,anchor,contact,box,access,result}) {
    rigs.leaf=rigs.fixed
    for (const i of signs) for (const j of signs) contact('board.'+i+'.'+j,[i*.11,0,j*.09],'fixed',.01)
    anchor('page.left','hand',[-.13,.012,.05],'fixed',Z,Y)
    anchor('page.right','hand',[.13,.012,.05],'fixed',Z,Y)
    anchor('read','support',[0,.024,0],'fixed',Y,[0,0,-1])
    box('book',[0,.0125,0],[.30,.025,.206])
    access(.4,.5)
    result.leafAngle=s.turn*Math.PI
  },
  bookPile(m,s,{anchor,contact,surface,box,access}) {
    for (const i of signs) for (const j of signs) contact('board.'+i+'.'+j,[i*.07,0,j*.09],'fixed',.01)
    anchor('top','cargo',[0,.176,0],'fixed',Y,Z)
    anchor('grip','hand',[0,.09,.12],'fixed',X,Z)
    surface('top',[0,.176,0],[.10,.15])
    box('books',[0,.088,0],[.20,.176,.25])
    access(.4,.5)
  },
  foldedNewspaper(m,s,{anchor,contact,surface,box,access}) {
    for (const i of signs) for (const j of signs) contact('lie.'+i+'.'+j,[i*.12,0,j*.08],'fixed',.02)
    anchor('grip','hand',[0,.006*m.copies,.11],'fixed',X,Y)
    surface('page',[0,.010+.012*(m.copies-1),0],[.24,.18])
    box('paper',[0,.006*m.copies,0],[.30,.012*m.copies,.224])
    access(.4,.5)
  },
  openNewspaper(m,s,{anchor,contact,box,access}) {
    for (const i of signs) for (const j of signs) contact('lie.'+i+'.'+j,[i*.21,0,j*.2],'fixed',.03)
    for (const i of signs) anchor('grip.'+i,'hand',[i*.36,.010,.15],'fixed',Z,Y)
    box('sheet',[0,.008,0],[.737,.016,.55])
    access(.5,.8)
  },
  letterSet(m,s,{anchor,contact,box,access}) {
    for (const i of signs) contact('sheet.'+i,[-.04+i*.06,0,-.03],'fixed',.02)
    contact('pen',[.12,0,.04],'fixed',.005)
    anchor('pen','hand',m.pen,'fixed',[.45,0,-.893],Y)
    anchor('envelope','hand',m.envelope,'fixed',X,Y)
    box('letter',[0,.009,0],[.33,.018,.24])
    access(.4,.5)
  },
  playingCards(m,s,{rigs,anchor,contact,box,access}) {
    const [px,pz]=m.pivot
    for (let i=0;i<cards;i++) rigs['card'+i]=hinge(Y,s.fan*m.spread*(.5-i/(cards-1)),O,[px,0,pz])
    contact('pack',[.105,0,0],'fixed',.02)
    contact('hand',[px,0,-.02],'fixed',.02)
    anchor('pack','hand',[.105,.0172,0],'fixed',Y,Z)
    for (let i=0;i<cards;i++) anchor('card.'+i,'hand',[0,.0003+i*.00055,-.155],'card'+i,X,Y)
    box('pack',[.105,.0085,0],[.07,.017,.09])
    box('hand',[px,.002,0],[.16,.004,.13])
    access(.4,.4)
  },
  chessBoard(m,s,{anchor,contact,surface,box,access}) {
    const q=m.pitch
    for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*.19,0,j*.19],'fixed',.008)
    for (const i of signs) anchor('side.'+i,'hand',[i*.21,.01,0],'fixed',Z,Y)
    // Every square by its name, a1 at the near left.
    for (let i=0;i<8;i++) for (let j=0;j<8;j++) anchor('square.'+'abcdefgh'[i]+(j+1),'cargo',[(i-3.5)*q,m.top,(3.5-j)*q],'fixed',Y,Z)
    surface('squares',[0,m.top,0],[8*q,8*q])
    box('board',[0,m.top/2,0],[.42,m.top,.42])
    box('men',[0,.06,0],[.36,.08,.36])
    access(.5,.5)
  },
  violin(m,s,{anchor,contact,box,access}) {
    for (const j of signs) contact('back.'+j,[-.10,0,j*.02],'fixed',.03)
    contact('scroll',[.285,0,0],'fixed',.008)
    anchor('neck','hand',[.13,.045,0],'fixed',X,Y)
    anchor('chin','support',[-.27,.045,-.05],'fixed',Y,X)
    anchor('scroll','mount',[.27,.03,0],'fixed',X,Y)
    box('body',[-.10,.03,0],[.36,.06,.208])
    box('neck',[.19,.025,0],[.22,.05,.05])
    contact('bow',[-.34,0,.150],'fixed',.006)
    anchor('frog','hand',[-.34,.012,.150],'fixed',X,Y)
    box('bow',[-.003,.006,.153],[.758,.012,.026])
    access(.5,.7)
  },
  violinCase(m,s,{rigs,anchor,contact,box,access}) {
    rigs.lid=hinge(X,-s.lid*m.swing,O,[0,m.split,m.rear])
    for (const i of signs) for (const j of signs) contact('foot.'+i+'.'+j,[i*.29+.02,0,j*(i>0?.040:.075)],'fixed',.008)
    anchor('grip','hand',[.02,.052,.143],'fixed',X,Z)
    anchor('lid','hand',[.02,.02,.235],'lid',Z,Y)
    anchor('violin','cargo',[.03,.03,0],'fixed',Y,Z)
    box('case',[0,.038,0],[.78,.076,.25])
    box('lid',[0,.017,-m.rear],[.78,.034,.25],'lid')
    access(.5,.8)
  },
  teddyBear(m,s,{anchor,contact,box,access}) {
    contact('seat',[0,0,-.045],'fixed',.03)
    for (const i of signs) contact('heel.'+i,[i*.062,0,.075],'fixed',.012)
    anchor('body','hand',[0,.12,-.05],'fixed',Z,Y)
    anchor('paw','hand',[.10,.115,.045],'fixed',Z,Y)
    box('bear',[0,.15,0],[.21,.30,.21])
    access(.4,.4)
  },
  spinningTop(m,s,{rigs,anchor,contact,box,access,spaces,result}) {
    // Pivot about the steel point until the widest ring also meets the table.
    const rise=Math.min(1,s.spin*5),lean=(1-rise*rise*(3-2*rise))*Math.atan2(m.belly,m.radius)
    const turn=s.spin*m.turns*2*Math.PI,tip=[-.036,0,0]
    const a=hinge(Z,-lean,O,tip),b=hinge(Y,turn)
    rigs.top={x:mulDir(a,b.x),y:mulDir(a,b.y),z:mulDir(a,b.z),origin:tip}
    contact('tip',[-.036,0,0],'fixed',.002)
    contact('belly',[tip[0]+Math.hypot(m.belly,m.radius),0,0],'fixed',.003,rise===0)
    anchor('stem','hand',[0,m.height,0],'top',Y,Z)
    box('top',[-.005,.026,0],[.062,.05,.058])
    box('dance',[0,.06,0],[.3,.12,.3],'fixed',spaces)
    access(.4,.4)
    result.spinAngle=turn
  },
}
const mulDir=(f,[x,y,z])=>[0,1,2].map(i=>x*f.x[i]+y*f.y[i]+z*f.z[i])
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown pastime object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}

export const adjust={foldedNewspaper:{copies:[1,12]}}
export function fit(plan) {
  if (plan.kind!=='foldedNewspaper') return
  const m=plan.measures
  if (!Number.isInteger(m.copies)) throw new RangeError('Expected a whole number for copies')
  plan.size[1]=.013+(m.copies-1)*.012
}
