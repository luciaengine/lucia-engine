import { signs } from '../geometry.js'
import { mix, rnd } from '../skin.js'
import { crafted, beam, block, tone, oak, pine } from '../craft.js'

const envelopes=[0xe6dcc0,0xd9c9a2,0xc9d0cf,0xeee8d6,0xc9ae84,0xb9c3c4]

export function emit(b,plan) {
  const w=crafted(b),m=plan.measures,L=m.length/2,D=m.depth/2,T=m.table,[W,Q]=m.frame,x0=-W/2,z0=m.rear,z1=z0+Q,h=(m.top-m.base)/m.rows,p=W/m.columns
  const wood=(id,a,c,size,side,key,tones=oak,o={})=>beam(w,id,a,c,size,{side,key,color:tone(w,key,tones),rough:.0006,...o})
  // Table with square legs, aprons, a stretcher shelf and a raised edge.
  for (const i of signs) for (const j of signs) wood('leg.'+i+'.'+j,[i*(L-.08),0,j*(D-.07)],[i*(L-.08),T-.04,j*(D-.07)],[.07,.07],[1,0,0],i*3+j+9)
  for (const j of signs) wood('apron.'+j,[-L+.10,T-.10,j*(D-.07)],[L-.10,T-.10,j*(D-.07)],[.12,.026],[0,1,0],j+20)
  for (const i of signs) {wood('apron.end.'+i,[i*(L-.08),T-.10,-D+.09],[i*(L-.08),T-.10,D-.09],[.12,.026],[0,1,0],i+24);wood('rail.'+i,[i*(L-.08),.16,-D+.09],[i*(L-.08),.16,D-.09],[.05,.04],[0,1,0],i+27)}
  for (let i=0;i<3;i++) wood('shelf.'+i,[-L+.05,.19,-.20+i*.20],[L-.05,.19,-.20+i*.20],[.19,.022],[0,0,1],i+30,pine)
  for (let i=0;i<5;i++) {const s=m.depth/5;wood('board.'+i,[-L,T-.018,-D+(i+.5)*s],[L,T-.018,-D+(i+.5)*s],[s-.002,.036],[0,0,1],i+36,oak)}
  wood('edge',[-L,T+.008,D-.012],[L,T+.008,D-.012],[.022,.018],[0,0,1],44)
  // Case: cheeks, floors with a brass label rail, dividers and a boarded back.
  for (const i of signs) wood('cheek.'+i,[i*(W/2+.012),T,(z0+z1)/2],[i*(W/2+.012),m.top+.012,(z0+z1)/2],[Q,.024],[0,0,1],i+50)
  for (let r=0;r<=m.rows;r++) {const y=m.base+r*h;wood('floor.'+r,[x0,y,(z0+z1)/2],[-x0,y,(z0+z1)/2],[Q-.004,.016],[0,0,1],r+54,pine);if (r<m.rows) {b.box('label.rail.'+r,'brass',[0,y,z1+.001],[W,.022,.004],{color:0xa9854a,radius:.001});if (w.lod!=='far') for (let c=0;c<m.columns;c++) b.box('label.'+r+'.'+c,'paper',[x0+(c+.5)*p,y,z1+.004],[p*.62,.017,.002],{color:0xefe6cd,radius:.0005})}}
  wood('plinth',[x0,(T+m.base)/2-.004,z1-.02],[-x0,(T+m.base)/2-.004,z1-.02],[m.base-T-.008,.02],[0,1,0],62)
  for (let c=1;c<m.columns;c++) wood('divider.'+c,[x0+c*p,m.base,(z0+z1)/2-.004],[x0+c*p,m.top,(z0+z1)/2-.004],[Q-.012,.010],[0,0,1],c+64,pine,{cut:.002})
  for (let i=0;i<8;i++) wood('back.'+i,[x0+(i+.5)*W/8,m.base,z0+.006],[x0+(i+.5)*W/8,m.top,z0+.006],[W/8-.002,.012],[1,0,0],i+76,pine,{cut:.002})
  wood('cornice',[-W/2-.05,m.top+.026,(z0+z1)/2+.004],[W/2+.05,m.top+.026,(z0+z1)/2+.004],[Q+.03,.028],[0,0,1],88)
  // Letters stand or lie in the holes.
  const holes=Array.from({length:m.rows*m.columns},(_,i)=>i).sort((a,c)=>rnd(w.seed,a+200)-rnd(w.seed,c+200)).slice(0,m.filled)
  for (const i of holes) {
    const r=Math.floor(i/m.columns),c=i%m.columns,x=x0+(c+.5)*p,y=m.base+r*h+.0085,count=w.detail(2+Math.floor(rnd(w.seed,i+300)*7),2,1),flat=rnd(w.seed,i+400)>.45;let at=0
    for (let k=0;k<count;k++) {const R=n=>rnd(w.seed,i*17+k*5+n),t=w.lod==='far'?.03:mix(.002,.007,R(1)),l=mix(.15,.19,R(2)),g=mix(.10,.125,R(3)),color=envelopes[Math.floor(R(4)*envelopes.length)]
      if (flat) b.box('letter.'+i+'.'+k,'paper',[x+(R(5)-.5)*.03,y+at+t/2,z1-.03-l/2-R(6)*.03],[g,t,l],{color,radius:.0008,rotation:[0,(R(7)-.5)*.14,0]})
      else b.box('letter.'+i+'.'+k,'paper',[x-p/2+.012+at+t/2,y+g/2,z1-.03-l/2-R(6)*.03],[t,g,l],{color,radius:.0008})
      at+=t+.0012}
  }
  // A tied bundle and a stamp pad wait on the table.
  block(w,'bundle','paper',envelopes[1],[[T+.001,.085,.058,.52,.18],[T+.065,.085,.058,.52,.18]],{cut:.003});for (const q of [0,1]) block(w,'twine.'+q,'cloth',0xa68a5c,[[T+.001,q?.0025:.0875,q?.0605:.0025,.52,.18],[T+.0675,q?.0025:.0875,q?.0605:.0025,.52,.18]],{cut:.0005})
  block(w,'pad','lacquer',0x26282a,[[T+.001,.06,.04,-.45,.22],[T+.016,.06,.04,-.45,.22]],{cut:.004});block(w,'pad.ink','cloth',0x2a2438,[[T+.016,.052,.032,-.45,.22],[T+.019,.052,.032,-.45,.22]],{cut:.003})
  w.sweep('stamp','wood',tone(w,95,oak),[[-.30,T+.001,.22],[-.30,T+.02,.22],[-.30,T+.03,.22],[-.30,T+.075,.22],[-.30,T+.10,.22]],(t,i)=>[.018,.018,.008,.009,.016][i],{n:w.detail(14,9,6)})
}
