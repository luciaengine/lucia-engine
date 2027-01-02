import { paintOf } from '../geometry.js'
import { TAU, mix, path, rnd, curve } from '../skin.js'
import { beam, block, tone } from '../craft.js'
import { dressed, placed, quads, lettering, measure, spun, slab, loft, rod, wire, ring, flow, fan } from '../still.js'
import { X, Y, Z } from '../math.js'
import { signs, brass, iron, cast, turned, tinge, mould, swell, ogee, relief, rect, arched, fielded, bricks, flats, studs, lattice, chain, loop, volute, marble, schedule } from './hall-parts.js'
import { lampAngles, screen, gear } from './hall-plans.js'

const {sin,cos,PI,round,max,min}=Math
const oak=0x86633d,mahogany=0x70432a,dark=0x4e3423,pine=0xa98457,gilt=0xc09a4a
const jointed=(w,tones)=>(id,a,b,size,side,key,o={})=>beam(w,id,a,b,size,{side,key,color:tinge(w,key,o.tones??tones),rough:.0003,cut:.003,...o})
/** Skirting, listed from the top edge down. */
const skirting=(w,h,d)=>[[0,h],[d*.35,h],...swell([d*.35,h-.004],[d*.8,h-.026],.004,w.detail(4,2,1)),[d*.8,h-.032],[d,h-.032],[d,0]]
/** Crowning cornice: fillet, ogee, corona and bed mould. */
const cornice=(w,h,d)=>[[0,h],[d,h],[d,h*.86],...ogee([d*.97,h*.84],[d*.70,h*.54],.007,w.detail(8,4,1)),[d*.70,h*.50],[d*.66,h*.50],[d*.66,h*.26],[d*.30,h*.26],...swell([d*.30,h*.24],[d*.08,h*.02],-.005,w.detail(5,2,1)),[0,-.001]]
const front=(x,y,z)=>(p,q,k)=>[x+p,y+q,z+k],back=(x,y,z)=>(p,q,k)=>[x-p,y+q,z-k]
/** Small turned rosette on a front. */
const rosette=(w,id,name,color,at,r)=>spun(w,id,name,color,[[r,0],[r,.004],[r*.86,.008],[r*.74,.004],[r*.60,.004],[r*.42,.011],[r*.20,.014],[0,.014]],{at,axis:'z',n:w.detail(24,12,6)})

function ticketWindow(w,b,m) {
  const wood=jointed(w,oak),L=m.width/2,S=m.shelf,T=S+.036,A=m.opening/2,q=w.detail(28,14,6),far=w.lod==='far'
  // Dado: posts, rails, two raised panels and a boarded office side.
  for (const i of signs) wood('post.'+i,[i*(L-.05),0,-.02],[i*(L-.05),m.head,-.02],[.10,.16],X,i+3)
  wood('rail.low',[-L+.10,.20,.03],[L-.10,.20,.03],[.12,.05],Y,6);wood('rail.high',[-L+.10,S-.055,.03],[L-.10,S-.055,.03],[.11,.05],Y,7);wood('muntin',[0,.26,.03],[0,S-.11,.03],[.09,.05],X,8)
  for (const i of signs) relief(w,'panel.'+i,'wood',tinge(w,i+12,oak),front(0,0,.055),rect(min(i*.045,i*(L-.10)),.26,max(i*.045,i*(L-.10)),S-.11),fielded)
  for (let i=0;i<8;i++) {const p=(m.width-.20)/8;wood('board.'+i,[-L+.10+(i+.5)*p,.02,-.052],[-L+.10+(i+.5)*p,S,-.052],[p+.004,.02],X,i+20,{tones:pine})}
  const round3=(z0,z1,x=L)=>[[-x,0,z0],[-x,0,z1],[x,0,z1],[x,0,z0]]
  mould(w,'skirting','wood',tinge(w,30,oak),skirting(w,.15,.026),round3(-.10,.06),Y)
  // Counter board over a bed mould and three scrolled consoles.
  const depth=m.front-m.rear,mid=(m.front+m.rear)/2,edge=[[S,L+.052,depth/2-.018,.02,0,mid],[S+.005,L+.062,depth/2-.007,.026,0,mid],[S+.018,L+.07,depth/2,.03,0,mid],[S+.030,L+.065,depth/2-.005,.028,0,mid],[T,L+.058,depth/2-.012,.022,0,mid]]
  loft(w,'shelf','wood',tinge(w,31,oak),far?[edge[2],[T,L+.07,depth/2,.03,0,mid]].map(([,...r],i)=>[i?T:S,...r]):edge,{wear:.25})
  mould(w,'shelf.bed','wood',tinge(w,32,oak),[[0,0],[.040,0],[.040,-.010],...swell([.036,-.012],[.008,-.044],-.007,w.detail(5,2,1)),[.008,-.050],[0,-.050]],round3(-.10,.06).map(p=>[p[0],S,p[2]]),Y)
  const scroll=[[.055,S-.30],[.066,S-.31],[.082,S-.295],...swell([.085,S-.27],[.11,S-.14],.022,w.detail(8,4,1)),...swell([.12,S-.12],[.27,S-.045],-.035,w.detail(10,5,1)),[.285,S-.038],[.285,S-.002],[.055,S-.002]]
  for (const [i,x] of [-L+.05,0,L-.05].entries()) {
    b.plate('console.'+i,'wood',scroll.map(([z,y])=>[z,y]).reverse(),.058,{rot:[0,-PI/2,0],at:[x,0,0],color:tinge(w,i+34,oak),bevel:.004})
    if (w.lod==='near') for (const s of signs) {
      w.sweep('console.eye.'+i+'.'+s,'wood',tinge(w,i+34,oak),volute([x+s*.029,S-.066,.225],[0,0,1],[0,1,0],.030,.006,-.4,-1.5,30),t=>mix(.0042,.0026,t),{n:7})
      w.sweep('console.curl.'+i+'.'+s,'wood',tinge(w,i+34,oak),volute([x+s*.029,S-.250,.076],[0,0,1],[0,1,0],.017,.004,1.4,1.4,24),t=>mix(.0032,.002,t),{n:6})
    }
  }
  // Head board with the round-headed opening, its architrave and keystone.
  const arc=path(q,t=>[A*cos(PI*t),m.spring+A*sin(PI*t)])
  b.plate('head','wood',[[-A,T],...arc.slice().reverse(),[A,T],[L-.10,T],[L-.10,m.head],[-L+.10,m.head],[-L+.10,T]].reverse(),.044,{at:[0,0,.02],color:tinge(w,38,oak),bevel:.0015})
  mould(w,'architrave','wood',tinge(w,39,oak),[[-.012,.004],[-.012,.012],[-.004,.018],[.012,.018],[.014,.013],[.040,.011],[.043,.016],...swell([.046,.022],[.060,.022],.004,w.detail(4,2,1)),[.063,.016],[.063,0]],[[A,T,.042],...arc.map(p=>[...p,.042]),[-A,T,.042]],Z)
  block(w,'keystone','wood',tinge(w,40,oak),[[m.spring+A-.014,.026,.024,0,.062],[m.spring+A+.070,.038,.030,0,.062],[m.spring+A+.070,.044,.034,0,.062],[m.spring+A+.084,.044,.034,0,.062]],{cut:.003})
  for (const i of signs) rosette(w,'rosette.'+i,'wood',tinge(w,41,oak),[i*(A+.112),m.head-.075,.042],.036)
  // Turned half columns stand on the shelf in front of the posts.
  for (const i of signs) turned(w,'column.'+i,'wood',tinge(w,i+44,oak),[[.040,T],[.040,T+.026],[.036,T+.030],[.040,T+.040],[.040,T+.050],[.030,T+.060],[.032,T+.30],[.036,T+.315],[.036,T+.330],[.030,T+.345],[.0305,T+.62],[.0255,m.head-.115],[.032,m.head-.105],[.032,m.head-.093],[.026,m.head-.085],[.027,m.head-.060],[.042,m.head-.030],[.046,m.head-.028],[.046,m.head]],{at:[i*(L-.05),0,.108],n:w.detail(32,18,9)})
  // Glazing: brass-edged transoms, a fanlight and one sheet of glass behind each bar.
  const gz=.020,G=m.grille
  if (true) {const o=arched(A-.002,G,m.spring,q)(0),c=[0,m.spring];w.skin('pane','window',0x9fadab,o.length,1,(_,v,i)=>{const p=o[i%o.length];return [mix(c[0],p[0],v),mix(c[1],p[1],v),gz,p[0],p[1],1]},{centre:true,reverse:true,wear:0,dirt:0})}
  const sash=(id,p,r,key,s=.016)=>wood(id,[...p,gz],[...r,gz],[s,.030],Math.abs(p[0]-r[0])>Math.abs(p[1]-r[1])?Y:X,key,{cut:.004})
  sash('transom',[-A,G],[A,G],50,.040);sash('springer',[-A,m.spring],[A,m.spring],51,.024)
  for (const i of signs) sash('bar.'+i,[i*A/3,G+.02],[i*A/3,m.spring-.012],i+53)
  const hub=A*.34;w.sweep('fan.hub','wood',tinge(w,56,oak),path(w.detail(20,10,5),t=>[hub*cos(PI*t),m.spring+hub*sin(PI*t),gz]),[.014,.009],{n:w.detail(8,6,4),normal:Z})
  for (let i=1;i<4;i++) {const a=i*PI/4;sash('fan.'+i,[hub*cos(a),m.spring+hub*sin(a)],[(A+.002)*cos(a),m.spring+(A+.002)*sin(a)],i+57,.013)}
  // Brass grille with a ring frieze and an arched pay opening above the turned dish.
  const z=.050,gate=.135,rise=.045,o={n:w.detail(10,6,4),wear:.1,dirt:.05},count=14,p=2*A/count,cap=x=>Math.abs(x)<gate?T+.105+rise*Math.sqrt(1-(x/gate)**2):T+.012
  for (const [id,y,r] of [['sill',T+.006,.006],['frieze',G-.078,.0045],['top',G-.016,.006]]) for (const s of id==='sill'?signs:[0]) rod(w,'grille.'+id+'.'+s,'brass',brass,s?[s*gate,y,z]:[-A-.004,y,z],s?[s*(A+.004),y,z]:[A+.004,y,z],r,o)
  w.sweep('grille.gate','brass',brass,[[-gate,T,z],[-gate,T+.105,z],...path(w.detail(18,10,5),t=>[-gate*cos(PI*t),T+.105+rise*sin(PI*t),z]).slice(1,-1),[gate,T+.105,z],[gate,T,z]],[.008,.006],{...o,normal:Z})
  for (let i=1;i<count;i++) {
    const x=-A+i*p;rod(w,'grille.bar.'+i,'brass',brass,[x,cap(x),z],[x,G-.016,z],.0042,o)
    if (!far) spun(w,'grille.knop.'+i,'brass',brass,[[.0042,-.010],[.0085,-.004],[.0085,.004],[.0042,.010]],{at:[x,(T+.17+G-.078)/2,z],n:w.detail(12,8,5)})
  }
  if (!far) for (let i=0;i<count;i++) ring(w,'grille.ring.'+i,'brass',brass,[-A+(i+.5)*p,G-.047,z],.0215,.003,{axis:'z',n:w.detail(22,12,6),sides:w.detail(6,4,3)})
  spun(w,'dish','wood',tinge(w,64,dark),[[.070,T],[.088,T+.004],[.100,T+.016],[.104,T+.022],[.102,T+.026],[.096,T+.025],...flow([[.092,T+.020],[.075,T+.011],[.045,T+.007],[0,T+.006]],w.detail(8,4,2))],{at:[0,0,.125],n:w.detail(48,24,12),wear:.45})
  // Entablature: architrave strip, frieze with a blank name board, dentils and cornice.
  const H=m.head,F=m.height-.115,zf=.125
  block(w,'frieze','wood',tinge(w,66,oak),[[H,L,.115,0,.010],[m.height-.006,L,.115,0,.010]],{cut:.003})
  mould(w,'frieze.foot','wood',tinge(w,67,oak),[[0,.040],[.010,.040],[.014,.034],[.022,.030],[.022,.012],[.016,.008],[.016,0],[0,0]],round3(-.105,zf).map(p=>[p[0],H,p[2]]),Y)
  const [bw,bh]=m.name,y=m.nameAt
  relief(w,'name.frame','wood',tinge(w,68,oak),front(0,y,zf),rect(-bw/2-.028,-bh/2-.028,bw/2+.028,bh/2+.028),[[0,0],[0,.016],[.004,.021],[.012,.021],[.016,.014],[.024,.012],[.028,.006]],{fill:false,grain:'x'})
  relief(w,'name.board','china',0x2b4051,front(0,y,zf+.006),rect(-bw/2,-bh/2,bw/2,bh/2),[[0,0],[.004,.0004]],{wear:0,dirt:.02})
  if (!far) relief(w,'name.line','brass',gilt,front(0,y,zf+.0068),rect(-bw/2+.016,-bh/2+.016,bw/2-.016,bh/2-.016),[[0,0],[.0022,0]],{fill:false,wear:0,dirt:0})
  const crown=cornice(w,.115,.085);mould(w,'cornice','wood',tinge(w,70,oak),crown,round3(-.105,zf).map(p=>[p[0],F,p[2]]),Y)
  slab(w,'cornice.top','wood',tinge(w,71,oak),[L+.083,(zf+.085+.105)/2],[m.height-.006,m.height],{r:.001,ease:0,at:[0,(zf+.085-.105)/2]})
  if (w.lod==='near') {const n=26,d=2*(L+.02)/n;bricks(w,'dentils','wood',tinge(w,72,oak),Array.from({length:n},(_,i)=>[-L-.02+(i+.22)*d,F+.006,zf-.002,-L-.02+(i+.78)*d,F+.030,zf+.024]))}
  // Roller blind behind the head board. Its cloth is measured again whenever the lath moves.
  const top=H-.02,low=T+.014,roll=H-.05
  for (const i of signs) wood('blind.bracket.'+i,[i*(A+.045),H-.10,-.075],[i*(A+.045),H-.005,-.075],[.016,.06],X,i+75)
  turned(w,'blind.roll','cloth',0xa9a184,[[0,-A-.036],[.021,-A-.036],[.021,A+.036],[0,A+.036]],{at:[0,top-.012,-.075],axis:'x',n:w.detail(20,12,7)})
  w.rig='blind'
  w.skin('blind.cloth','cloth',0xb3aa8b,1,w.detail(8,3,1),(u,v)=>[mix(-A-.03,A+.03,u),mix(roll-.40,top-.012,v),-.054-.021*(1-Math.min(1,(top-.012-mix(roll-.40,top-.012,v))/.02)),u*3,v*3,1],{wear:0,dirt:.03})
  b.bindings.set('blind',mesh=>{
    const g=mesh.geometry,a=g.attributes.position,rest=Array.from({length:a.count},(_,i)=>(top-.012-a.getY(i))/(top-.012-roll+.40))
    return ({drop})=>{rest.forEach((t,i)=>a.setY(i,mix(top-.012,roll-drop-.012,t)));a.needsUpdate=true;g.computeBoundingBox();g.computeBoundingSphere()}
  })
  w.rig='lath'
  beam(w,'blind.lath',[-A-.032,-.018,.022],[A+.032,-.018,.022],[.026,.010],{side:Y,color:tinge(w,78,oak),rough:0,cut:.003});wire(w,'blind.pull','cloth',0x8f866a,[[0,-.03,.024],[.004,-.034,.024],[0,-.04,.024]],.0015,{steps:4});turned(w,'blind.acorn','wood',tinge(w,79,dark),[[0,-.050],[.006,-.047],[.007,-.042],[.003,-.036]],{at:[0,0,.024],n:w.detail(10,7,4)})
  w.rig='fixed'
}

function timetableFrames(w,b,m) {
  const wood=jointed(w,mahogany),{posts,panels}=screen(m),H=m.height,r=.026
  posts.forEach(([x,z],i)=>{
    const c=tinge(w,i+3,mahogany),at=[x,0,z]
    turned(w,'shoe.'+i,'lacquer',cast,[[m.foot-.003,0],[m.foot,.004],[m.foot,.014],[.044,.024],[.034,.030],[.033,.048],[.029,.052]],{at,n:w.detail(32,18,10)})
    turned(w,'post.'+i,'wood',c,[[r,.03],[r,.12],[.0225,.135],[.029,.150],[.029,.160],[.0225,.175],[r,.19],[r,m.sill-.05],[.0225,m.sill-.035],[.0285,m.sill-.022],[.0285,m.sill-.012],[.0225,m.sill],[r*.97,m.sill+.02],[r*.90,m.top+.04],[.021,m.top+.055],[.0285,m.top+.070],[.0285,m.top+.080],[.021,m.top+.095],[r*.9,m.top+.11],[r*.9,m.top+.245],[.034,m.top+.260],[.034,m.top+.272],[.018,m.top+.282]],{at,n:w.detail(28,16,8)})
    const y=m.top+.28;turned(w,'finial.'+i,'wood',c,[[.018,y],[.014,y+.012],...path(w.detail(12,6,3),t=>[.031*sin(mix(.45,PI-.35,t)),y+.052-.031*cos(mix(.45,PI-.35,t))]),[.010,y+.090],[.013,y+.098],[.008,H-y>.13?y+.125:H-.02],[0,H]],{at,n:w.detail(24,14,7),crisp:false})
  })
  const words=['ABFAHRT','ANKUNFT','FAHRPLAN']
  panels.forEach(([x,z,t],i)=>placed(w,[x,0,z],[0,t,0],()=>{
    const h=m.leaf/2-r*.93,k=i*20+10,g=.058,s=m.sill,T=m.top,D=.018,id=n=>n+'.'+i,ih=h-g
    for (const e of signs) wood(id('stile.'+e),[e*(h-g/2),.20,0],[e*(h-g/2),T+.06,0],[g,.036],X,k+e+1)
    for (const [n,y,q] of [['foot',.235,.07],['sill',s-.035,.07],['head',T+.03,.06]]) wood(id('rail.'+n),[-ih,y,0],[ih,y,0],[q,.036],Y,k+3+round(y*3))
    relief(w,id('panel'),'wood',tinge(w,k+9,mahogany),front(0,0,D),rect(-ih,.27,ih,s-.07),fielded.map(([a,c])=>[a,c*.8]))
    relief(w,id('panel.back'),'wood',tinge(w,k+9,mahogany),back(0,0,-D),rect(-ih,.27,ih,s-.07),[[-.008,-.004],[0,-.0035],[0,0],[.004,-.008],[.02,-.008]])
    // Glazed upper field: bead, sheet, glass and a boarded back.
    relief(w,id('bead'),'wood',tinge(w,k+10,mahogany),front(0,0,D),rect(-ih,s,ih,T),[[-.012,0],[-.012,.005],...swell([-.010,.007],[.004,.004],.004,w.detail(4,2,1)),[.008,-.002],[.010,-.012]],{fill:false})
    const W=2*ih-.014,SH=T-s-.014,map=(u,v,l=0)=>[-W/2+u,s+.007+v,-.002+l*.0004]
    const lie=i===panels.length-1&&panels.length>1
    schedule(w,id('sheet'),[W,SH],i+3,map,{word:words[i%3],paper:lie?0xe4dfcf:0xdcc684,accent:lie?0x2a2724:0x7c2a22})
    w.skin(id('glass'),'window',0x9fadab,1,1,(u,v)=>[mix(-ih+.006,ih-.006,u),mix(s+.006,T-.006,v),.007,u,v,1],{wear:0,dirt:0})
    bricks(w,id('back'),'wood',tinge(w,k+16,0x6f5535),[[-ih-.004,s-.004,-.0125,ih+.004,T+.004,-.005]])
    for (let j=0;j<5;j++) {const p=2*ih/5,x=-ih+j*p+.001;w.skin(id('back.'+j),'wood',tinge(w,k+11+j,pine),1,1,(u,v)=>[x+(1-u)*(p-.002),mix(s-.004,T+.004,v),-.0135,mix(s,T,v)/.28+j*.37,(x+u*p)/.28,1])}
    // Head board with a cornice and the heading in gilt capitals.
    const y0=T+.06,y1=y0+.135
    wood(id('board'),[-h,(y0+y1)/2,0],[h,(y0+y1)/2,0],[y1-y0,.028],Y,k+17)
    const ends=[[-h,y1-.010,-.014],[-h,y1-.010,.014],[h,y1-.010,.014],[h,y1-.010,-.014]]
    mould(w,id('cornice'),'wood',tinge(w,k+18,mahogany),[[0,.034],[.030,.034],[.030,.028],...ogee([.028,.026],[.008,.006],.003,w.detail(7,3,1)),[.008,0],[0,0]],[ends[1],ends[2]],Y);mould(w,id('cornice.back'),'wood',tinge(w,k+18,mahogany),[[0,.034],[.014,.034],[.014,.018],[0,.002]],[ends[3],ends[0]],Y)
    quads(w,id('cornice.top'),'wood',tinge(w,k+18,mahogany),[[[-h,y1+.0238,.043],[h,y1+.0238,.043],[h,y1+.0238,-.027],[-h,y1+.0238,-.027]]])
    if (w.lod!=='far') {const word=words[i%3],size=min(.052,.052*(2*h-.12)/measure(word,.052)),bold=lettering(word,size,{map:(p,q)=>[p,(y0+y1)/2-.008+q-size/2,.0146],weight:.17});quads(w,id('heading'),'china',0xd8b260,bold)}
    // Brass lock and two hinges on the glazed door.
    if (w.lod!=='far') {
      const plate=(n,x,y,a,c)=>{relief(w,id(n),'brass',brass,front(x,y,D),rect(-a,-c,a,c),[[0,0],[0,.0012],[.001,.002]],{wear:.2});studs(w,id(n+'.screws'),'brass',brass,signs.map(q=>[[x,y+q*(c-.006),D+.002],Z]),.0025,.0008)}
      plate('lock',h-g/2,(s+T)/2,.009,.026);turned(w,id('key.hole'),'lacquer',0x0c0b0a,[[.003,.0021],[0,.0023]],{at:[h-g/2,(s+T)/2,D],axis:'z',n:8})
      for (const q of [.12,.88]) {plate('hinge.'+q,-h+g*.62,mix(s,T,q),.012,.030);turned(w,id('hinge.pin.'+q),'brass',brass,[[0,-.034],[.003,-.033],[.0042,-.030],[.0042,.030],[.003,.033],[0,.034]],{at:[-h+g*.62-.013,mix(s,T,q),D+.002],n:w.detail(10,6,4)})}
    }
  }))
}

function ribRadiator(w,b,m) {
  const color=paintOf(w.plan),n=m.sections,L=n*m.pitch/2,x0=-.06,c=m.column,yb=m.low,yt=m.height-.030-c,o={dirt:(x,y)=>.08+.3*Math.exp(-y/.1),wear:.12},far=w.lod==='far'
  const paint=(id,points,r,p={})=>w.sweep(id,'lacquer',color,points,r,{n:w.detail(8,6,4),...o,...p})
  const k=w.detail(9,5,2),oval=[...path(k,t=>[yb-c*sin(PI*t),c*cos(PI*t)]),...path(k,t=>[yt+c*sin(PI*t),-c*cos(PI*t)])]
  for (let i=0;i<n;i++) {
    const x=x0-L+(i+.5)*m.pitch,id='section.'+i,end=i===0||i===n-1
    // One loop per section: two flattened columns joined above and below.
    const loopY=[...oval,oval[0]].map(([y,z])=>[x,y,z]);paint(id,loopY,(t,j)=>{const z=Math.abs(loopY[j][2])/c;return [mix(.0235,.0245,z),mix(.030,.026,z)]},{n:w.detail(14,8,5),closed:true,normal:X})
    if (!far) {
      // Raised rib with a leaf at its head, cast on the front and back.
      for (const s of signs) {
        paint(id+'.rib.'+s,[[x,yb+.050,s*(c+.022)],[x,yb+.075,s*(c+.026)],[x,yt-.075,s*(c+.026)],[x,yt-.050,s*(c+.022)]],(t,j)=>[[.001,.006,.006,.001][j],[.002,.005,.005,.002][j]],{n:w.detail(6,4,3),normal:X})
        if (w.lod==='near') {
          // Lyre scrolls follow the rounding of the column, a boss sits between them.
          const on=(a,y,k=0)=>[x+a,y,s*(c+.0255*Math.sqrt(1-(a/.0247)**2)+k)]
          for (const q of signs) for (const [h,d] of [[yt-.055,1],[yb+.055,-1]]) paint(id+'.scroll.'+s+'.'+q+'.'+d,
            curve([[.0035,-.085],[.009,-.066],[.0145,-.046],[.0165,-.026],[.0145,-.009],[.0095,.000],[.0055,-.005],[.0065,-.013],[.0100,-.014]].map(([a,e])=>on(q*a,h+d*e)),19),(t,j)=>[.0026,.0024+.0010*sin(PI*t)],{n:5,normal:X})
          turned(w,id+'.boss.'+s,'lacquer',color,(s>0?p=>p:p=>p.map(([r,e])=>[r,-e]).reverse())([[.0125,-.004],[.0125,.0015],[.009,.004],[.005,.0065],[0,.007]]),{at:[x,(yb+yt)/2,s*(c+.026)],axis:'z',n:10,crisp:false,...o})
          paint(id+'.leaf.'+s,curve([[x,yt-.072,s*(c+.024)],[x,yt-.020,s*(c+.0265)],[x,yt+.016,s*(c+.0195)],[x,yt+.042,s*(c+.004)]],9),t=>[.0115*sin(PI*t**.75)+.0008,.0040*sin(PI*t**.75)+.0008],{n:8,normal:X})
        }
      }
      // A foil closes the middle of the loop.
      if (w.lod==='near') for (const y of [mix(yb,yt,.333),mix(yb,yt,.667)]) paint(id+'.tie.'+round(y*1e3),[[x,y,-c+.02],[x,y,0],[x,y,c-.02]],(t,j)=>[[.008,.011,.008][j],[.009,.013,.009][j]],{n:8,normal:X,cap:false})
    }
    if (end||n>12&&i===n>>1) for (const s of signs) {
      const f=[[x,yb-.030,s*(c-.012)],[x,yb-.070,s*(c+.012)],[x,.040,s*(c+.020)],[x,.016,s*(c+.028)],[x,.010,s*(c+.040)]]
      paint('leg.'+i+'.'+s,f,(t,j)=>[[.017,.019,.013,.014,.010][j],[.016,.018,.012,.014,.0095][j]],{n:w.detail(12,8,5),normal:X})
      slab(w,'claw.'+i+'.'+s,'lacquer',color,[.020,.020],[0,.009],{r:.008,ease:.003,at:[x,s*(c+.030)],...o})
    }
  }
  // Nipples between the sections and end caps, on both headers.
  for (const [y,name] of [[yb-c,'low'],[yt+c,'high']]) {
    rod(w,'header.'+name,'lacquer',color,[x0-L+.01,y,0],[x0+L-.01,y,0],.0185,{n:w.detail(14,8,5),...o})
    for (const s of signs) turned(w,'cap.'+name+'.'+s,'lacquer',color,(s>0?[[.021,0],[.021,.012],[.015,.014],[.015,.022],[0,.022]]:[[0,-.022],[.015,-.022],[.015,-.014],[.021,-.012],[.021,0]]),{at:[x0+s*(L-.010),y,0],axis:'x',n:6,...o})
  }
  // Air vent at one end, angle valve and rising supply at the other.
  const V=x0+L+.105,ya=yb-c
  w.sweep('vent','brass',brass,[[x0-L+.006,m.height-.07,0],[x0-L-.028,m.height-.07,0]],.0075,{n:w.detail(12,8,5)});turned(w,'vent.key','brass',brass,[[0,-.012],[.004,-.012],[.004,.010],[.008,.012],[.008,.017],[0,.018]],{at:[x0-L-.031,m.height-.07,0],n:w.detail(12,8,5)})
  w.sweep('supply','lacquer',color,[[x0+L-.004,ya,0],[V-.026,ya,0]],.0135,{n:w.detail(12,8,5),...o});w.sweep('riser','lacquer',color,[[V,.004,0],[V,ya-.02,0]],.0135,{n:w.detail(12,8,5),...o})
  turned(w,'floor.plate','brass',brass,[[.038,0],[.038,.002],[.032,.006],[.0145,.010]],{at:[V,0,0],n:w.detail(28,16,8)})
  turned(w,'valve.body','brass',brass,[[.0145,ya-.034],[.019,ya-.034],[.019,ya-.020],[.016,ya-.018],[.022,ya],[.022,ya+.012],[.017,ya+.020],[.019,ya+.022],[.019,ya+.036],[.012,ya+.042],[.009,ya+.058],[.0045,ya+.060],[.0045,.245]],{at:[V,0,0],n:w.detail(24,14,7)})
  for (const [q,s] of [[V-.042,.018],[V-.026,.020]]) turned(w,'valve.nut.'+s,'brass',brass,[[s-.002,0],[s,.002],[s,.012],[s-.002,.014],[.013,.014]],{at:[q,ya,0],axis:'x',n:6})
  w.rig='valve'
  turned(w,'wheel.rim','wood',0x1d1916,path(w.detail(10,6,4),t=>[.029+.006*sin(TAU*t),.010-.006*cos(TAU*t)]),{n:w.detail(30,18,9),crisp:false,light:(u,r)=>.9+.1*Math.abs(cos(u*TAU*4))})
  turned(w,'wheel.hub','brass',brass,[[0,-.002],[.008,-.002],[.008,.014],[.005,.018],[0,.019]],{n:w.detail(14,8,5)});for (let i=0;i<4;i++) {const a=i*PI/2+.3;rod(w,'wheel.arm.'+i,'brass',brass,[.006*cos(a),.008,.006*sin(a)],[.026*cos(a),.010,.026*sin(a)],.003,{n:w.detail(6,4,3)})}
  w.rig='fixed'
  if (!m.hood) return
  // Cover: moulded slab above a pierced and scalloped apron, on four scrolled brackets.
  const X1=L+.035,Z1=.128,y0=m.height+.105,ya0=y0-.030,drop=.098,top=[[y0-.032,X1-.004,Z1-.004,.006],[y0-.026,X1+.002,Z1+.002,.008],[y0-.020,X1+.006,Z1+.010,.010],[y0-.012,X1+.018,Z1+.020,.014],[y0-.009,X1+.020,Z1+.026,.016],[y0-.003,X1+.020,Z1+.026,.016],[y0,X1+.016,Z1+.022,.014]]
  loft(w,'cover','lacquer',color,(far?[top[4],top[6]].map(([,...r],i)=>[i?y0:y0-.032,r[0],r[1],r[2]]):top).map(r=>[...r,x0,0]),{...o,wear:.2})
  const apron=(id,W,seat,rot)=>{
    const cells=max(2,round(W/.074)),q=W/cells,e=w.detail(8,4,1),edge=[]
    for (let i=0;i<cells;i++) for (const t of path(e,f=>f).slice(i?1:0)) edge.push([-W/2+(i+t)*q,-drop+.022*(1-sin(PI*t))])
    const holes=far?[]:Array.from({length:cells},(_,i)=>{const cx=-W/2+(i+.5)*q,h=w.detail(16,8,4),d=q*.25
      // Trefoil below a small round eye.
      return [Array.from({length:h*2},(_,j)=>{const a=j*TAU/h/2,r=d*(.80+.28*cos(3*(a-PI/2)));return [cx+r*cos(a),-.058+r*sin(a)]}),...(i?[Array.from({length:h>>1},(_,j)=>{const a=j*TAU/(h>>1);return [cx-q/2+.0065*cos(a),-.030+.0065*sin(a)]})]:[])]}).flat()
    b.plate(id,'lacquer',[...edge,[W/2,0],[-W/2,0]],.006,{at:seat,rot,color,holes,bevel:.0012,wear:.15,dirt:.12})
  }
  for (const s of signs) apron('apron.'+s,2*X1,[x0,ya0,s*(Z1-.004)],s>0?[0,0,0]:[0,PI,0]);for (const s of signs) apron('apron.end.'+s,2*Z1-.02,[x0+s*(X1-.004),ya0,0],[0,s*PI/2,0])
  for (const i of signs) for (const s of signs) paint('bracket.'+i+'.'+s,[[x0+i*(L-m.pitch/2),yt+c*.6,s*(c*.8)],[x0+i*(L-m.pitch/2),yt+c+.030,s*(c+.012)],[x0+i*(L-m.pitch/2),yt+c+.055,s*(c+.040)],[x0+i*(L-m.pitch/2),ya0+.004,s*(c+.045)]],[.010,.006],{normal:X})
}

function barCounter(w,b,m) {
  const wood=jointed(w,mahogany),L=m.length/2,H=m.height,S=H-m.slab,xb=L-.055,zf=.21,zr=m.rear+.05,far=w.lod==='far',bays=max(2,round((2*xb-.09)/.62)),step=(2*xb-.09)/bays
  // Carcass: pilasters, rails and one raised panel to each bay, ends panelled as well.
  const y0=.24,y1=S-.17,px=i=>-xb+.045+i*step
  wood('rail.low',[-xb+.002,.18,zf-.025],[xb-.002,.18,zf-.025],[.12,.044],Y,4);wood('rail.high',[-xb+.002,(y1+S)/2,zf-.025],[xb-.002,(y1+S)/2,zf-.025],[S-y1,.044],Y,5)
  for (let i=0;i<=bays;i++) {
    const x=px(i),z=zf+.006
    wood('pilaster.'+i,[x,.12,zf-.022],[x,S-.002,zf-.022],[.09,.056],X,i+8,{cut:.004})
    // Applied shaft with three flutes between a base and a cap.
    if (!far) relief(w,'shaft.'+i,'wood',tinge(w,i+8,mahogany),front(x,0,z),rect(-.032,y0+.03,.032,y1-.03),[[0,0],[0,.008],[.002,.010]])
    if (w.lod==='near') for (let f=-1;f<2;f++) w.sweep('reed.'+i+'.'+f,'wood',tinge(w,i+8,mahogany),[[x+f*.018,y0+.045,z+.010],[x+f*.018,y0+.052,z+.010],[x+f*.018,y1-.052,z+.010],[x+f*.018,y1-.045,z+.010]],(t,j)=>[[.001,.0072,.0072,.001][j],[.001,.0045,.0045,.001][j]],{n:8,normal:X})
    rosette(w,'pilaster.boss.'+i,'wood',tinge(w,i+8,mahogany),[x,(y1+S)/2-.008,z],.026)
    if (i<bays) relief(w,'panel.'+i,'wood',tinge(w,i+20,mahogany),front(0,0,zf-.003),rect(x+.045,y0,x+step-.045,y1),fielded.map(([d,h])=>[d*1.15,h]))
  }
  for (const s of signs) {
    const map=(p,q,k)=>[s*(xb+k),q,-s*p],a=(zf+zr)/2,e=(zf-zr)/2
    for (const [i,z] of [zr+.035,zf-.035].entries()) wood('end.stile.'+s+'.'+i,[s*(xb-.022),0,z],[s*(xb-.022),S-.002,z],[.07,.044],Z,s*3+i+34)
    for (const [i,y,h] of [[0,.18,.12],[1,(y1+S)/2,S-y1]]) wood('end.rail.'+s+'.'+i,[s*(xb-.022),y,zr+.07],[s*(xb-.022),y,zf-.07],[h,.044],Y,s*5+i+44)
    relief(w,'end.panel.'+s,'wood',tinge(w,s+50,mahogany),map,rect(-s*a-e+.07,y0,-s*a+e-.07,y1),fielded);bricks(w,'end.lining.'+s,'wood',tinge(w,s+52,pine),[[min(s*(xb-.044),s*(xb-.052)),.12,zr+.004,max(s*(xb-.044),s*(xb-.052)),S-.03,zf-.05]])
  }
  const wrap=(y,z=zf+.006,x=xb)=>[[-x,y,zr],[-x,y,z],[x,y,z],[x,y,zr]]
  mould(w,'skirting','wood',tinge(w,54,mahogany),skirting(w,.135,.026),wrap(0),Y)
  mould(w,'surbase','wood',tinge(w,55,mahogany),[[0,.030],[.006,.030],...swell([.006,.026],[.016,.012],.004,w.detail(4,2,1)),[.016,.004],[.010,0],[0,0]],wrap(y1+.012),Y)
  mould(w,'bed','wood',tinge(w,56,mahogany),[[0,0],[.034,0],[.034,-.010],...ogee([.032,-.012],[.010,-.040],.004,w.detail(8,3,1)),[.010,-.046],[0,-.046]],wrap(S),Y)
  if (!far) mould(w,'nosing','brass',brass,[[0,0],[.0365,0],[.0385,-.003],[.0365,-.006],[0,-.006]],wrap(S-.002),Y,{wear:.2})
  marble(w,'slab',[L,(m.front-m.rear)/2],S,H,0xd8d2c4,0x7f8482,{at:[0,(m.front+m.rear)/2]})
  // Staff side: uprights, shelves and a row of drawers with turned knobs.
  const inner=xb-.050,z1=zf-.05
  for (let i=1;i<bays;i++) wood('upright.'+i,[px(i),.02,(zr+z1)/2],[px(i),S,(zr+z1)/2],[z1-zr,.022],Z,i+60,{tones:pine})
  for (const [i,y] of [.12,.49].entries()) for (let j=0;j<3;j++) {const d=(z1-zr)/3;wood('shelf.'+i+'.'+j,[-inner,y+.012,zr+(j+.5)*d],[inner,y+.012,zr+(j+.5)*d],[d-.001,.022],Z,i*3+j+70,{tones:pine})}
  wood('kick',[-xb+.04,.055,zr+.045],[xb-.04,.055,zr+.045],[.11,.02],Y,79,{tones:pine})
  wood('drawer.rail',[-inner,S-.19,zr+.02],[inner,S-.19,zr+.02],[.030,.040],Y,80);wood('drawer.head',[-inner,S-.014,zr+.02],[inner,S-.014,zr+.02],[.028,.040],Y,81);slab(w,'drawer.floor','wood',tinge(w,82,pine),[inner,(z1-zr-.06)/2],[S-.180,S-.166],{r:0,ease:0,at:[0,(z1+zr+.02)/2]})
  bricks(w,'lining','wood',tinge(w,83,pine),[[-inner,.13,z1-.004,inner,S-.18,z1+.004]])
  for (let i=0;i<bays;i++) {
    const a=i?px(i)+.013:-inner+.002,c=i===bays-1?inner-.002:px(i+1)-.013
    relief(w,'drawer.'+i,'wood',tinge(w,i+84,mahogany),back((a+c)/2,0,zr+.004),rect(-(c-a)/2,S-.172,(c-a)/2,S-.030),[[0,-.02],[0,.010],[.004,.012]],{grain:'x'})
    for (const s of c-a>.4?signs:[0]) turned(w,'knob.'+i+'.'+s,'wood',tinge(w,95,dark),[[0,-.034],[.011,-.032],[.015,-.024],[.013,-.016],[.007,-.010],[.008,0]],{at:[(a+c)/2+s*(c-a)*.25,S-.100,zr-.008],axis:'z',n:w.detail(16,10,6),crisp:false})
  }
  // Brass foot rail on cast brackets, its ends closed by balls.
  const [ry,rz]=m.rail,R=.0195,e=L-.075,q=w.detail(18,10,6)
  rod(w,'rail','brass',brass,[-e,ry,rz],[e,ry,rz],R,{n:q,wear:.5})
  for (const s of signs) spun(w,'rail.ball.'+s,'brass',brass,(s>0?p=>p:p=>p.map(([r,y])=>[r,-y]).reverse())([[R+.004,-.012],[R+.004,-.002],[R-.002,0],...path(w.detail(12,6,3),t=>[.027*sin(mix(.75,PI,t)),.020-.027*cos(mix(.75,PI,t))])]),{at:[s*e,ry,rz],axis:'x',n:q})
  const brackets=max(2,round(2*xb/1.25)+1)
  for (let i=0;i<brackets;i++) {
    const x=px(round(i*bays/(brackets-1)))
    turned(w,'bracket.plate.'+i,'brass',brass,[[.036,0],[.036,.004],[.028,.009],[.016,.012]],{at:[x,.185,zf+.004],axis:'z',n:q});w.sweep('bracket.'+i,'brass',brass,[[x,.185,zf+.008],[x,.182,zf+.05],[x,.160,rz-.075],[x,.143,rz-.030],[x,ry-R-.006,rz]],(t,j)=>[.0135,.012,.010,.010,.012][j],{n:w.detail(12,8,5)})
    turned(w,'bracket.collar.'+i,'brass',brass,[[R,-.017],[R+.005,-.016],[R+.0065,-.010],[R+.0065,.010],[R+.005,.016],[R,.017]],{at:[x,ry,rz],axis:'x',n:q})
  }
}

function wheelChandelier(w,b,m) {
  const R=m.radius,g=m.globe,y=m.ring,angles=lampAngles(m.lamps),at=(a,r,h)=>[r*sin(a),h,r*cos(a)],far=w.lod==='far',o={wear:.1,dirt:.06},n=w.detail(96,48,24),c=iron
  // Hoop with rolled edges, riveted where the spokes land.
  turned(w,'hoop','steel',c,[[R-.004,y-.034],[R+.004,y-.034],[R+.004,y+.034],[R-.004,y+.034],[R-.004,y-.034]],{n,...o})
  for (const s of signs) ring(w,'hoop.edge.'+s,'steel',c,[0,y+s*.034,0],R,.0085,{n,sides:w.detail(8,5,3),...o})
  if (!far) ring(w,'hoop.gilt','brass',brass,[0,y,0],R+.0045,.003,{n,sides:w.detail(6,4,3)})
  // Turned hub, flat twisted spokes and a drop finial.
  turned(w,'hub','steel',c,[[0,y-.150],[.010,y-.147],[.020,y-.130],[.022,y-.118],[.012,y-.100],[.016,y-.090],[.034,y-.066],[.050,y-.040],[.054,y-.030],[.054,y+.030],[.050,y+.036],[.034,y+.050],[.022,y+.075],[.026,y+.085],[.018,y+.100],[0,y+.108]],{n:w.detail(36,20,10),...o})
  if (!far) ring(w,'hub.band','brass',brass,[0,y,0],.055,.005,{n:w.detail(36,18,10),sides:w.detail(8,4,3)})
  const heads=[],glow=[]
  angles.forEach((a,i)=>{
    const out=[sin(a),0,cos(a)],side=[cos(a),0,-sin(a)],p=at(a,R,0),top=2*g
    // Spokes are bars set on edge with a quarter twist on either side of the middle.
    const k=w.detail(16,4,1);w.skin('spoke.'+i,'steel',c,4,k,(_,v,e,j)=>{
      // Spread the twist over enough sections to avoid a half-turn in one quad.
      const span=max(.4,4/k),t=k<4?0:PI*2*Math.min(1,Math.max(0,.5+(v-.5)/span))
      const f=mix(.05,R-.004,v),q=(e%4+.5)*PI/2,h=.0078*Math.sign(cos(q)),d=.0078*Math.sign(sin(q)),u=h*cos(t)-d*sin(t),s=h*sin(t)+d*cos(t)
      return [out[0]*f+side[0]*u,y+s,out[2]*f+side[2]*u,f/.28,e*.05,1]
    },{seam:false,...o})
    heads.push(...signs.map(s=>[at(a,R+.004,y+s*.018),out]))
    // Pendant: stem, scrolled stays in the plane of the hoop, brass gallery and globe.
    turned(w,'stem.'+i,'brass',brass,[[.034,top-.020],[.045,top-.020],[.047,top-.016],[.047,top+.004],[.043,top+.010],[.030,top+.018],[.018,top+.030],[.012,top+.036],[.0075,top+.048],[.0075,y-.062],[.012,y-.056],[.012,y-.046],[.008,y-.040]],{at:p,n:w.detail(28,16,8),wear:.12})
    if (!far) for (const s of signs) wire(w,'stay.'+i+'.'+s,'steel',c,[...volute([p[0]+side[0]*s*.030,y-.082,p[2]+side[2]*s*.030],[side[0]*s,0,side[2]*s],Y,.017,.005,PI*.9,-1.2,10).reverse(),...[[.030,-.052],[.052,-.040]].map(([q,h])=>[p[0]+side[0]*s*q,y+h,p[2]+side[2]*s*q])],.0036,{steps:w.detail(30,14,5),n:w.detail(7,4,3),...o})
    // Opal globe with its neck in the gallery. Unlit glass is milky, the burning one lies just over it.
    const m0=w.detail(22,12,8),profile=e=>path(m0,t=>{const q=mix(0,PI-.52,t);return [(g+e)*sin(q),g-(g+e)*cos(q)]})
    turned(w,'globe.'+i,'china',0xe9e4d6,profile(0),{at:p,n:w.detail(32,18,12),crisp:false,wear:0,dirt:.02,light:(u,r,y)=>.90+.10*y/(2*g)})
    if (w.lod==='near') turned(w,'pip.'+i,'brass',brass,[[0,top+.0285],[0,top+.029]],{at:p,n:6})
    w.rig='lit';const before=b.batches.get('lit/glow')?.i.length??0
    turned(w,'glow.'+i,'glow',0xffe3b3,path(m0,t=>{const q=mix(.02,PI-.54,t);return [(g+.0007)*sin(q),g+.0004-(g+.0007)*cos(q)]}),{at:p,n:w.detail(32,18,12),crisp:false,wear:0,dirt:0,light:(u,r,y)=>.78+.22*sin(PI*min(1,y/(2*g)))})
    w.rig='fixed';glow.push(b.batches.get('lit/glow').i.length)
  })
  studs(w,'rivets','steel',c,heads,.006,.004)
  b.bindings.set('lit',mesh=>({burning})=>{mesh.visible=burning>0;mesh.geometry.setDrawRange(0,burning?glow[burning-1]:0);mesh.castShadow=false})
  // Four chains rise to a crown ring, from there one heavier chain to the ceiling hook.
  const C=min(m.crown,m.drop-.32),r=.075,four=m.lamps%4===0?angles.filter((_,i)=>i%(m.lamps/4)===0).map(a=>a+PI/m.lamps):path(3,(_,i)=>i*PI/2+PI/4),k={wire:w.lod==='far'?.003:.0032,wide:.0105,pitch:.036}
  ring(w,'crown','steel',c,[0,C,0],r,.0075,{n:w.detail(40,20,10),sides:w.detail(8,5,3),...o})
  four.forEach((a,i)=>{
    const u=[sin(a),0,cos(a)],low=at(a,R,y+.044),high=at(a,r,C-.008)
    loop(w,'eye.'+i,'steel',c,at(a,R,y+.050),u,Y,.012,.0036,1,w.detail(16,9,5));loop(w,'crown.eye.'+i,'steel',c,at(a,r,C-.014),u,Y,.012,.0036,1,w.detail(16,9,5))
    const a0=at(a,R-.006,y+.062),b0=at(a,r+.004,C-.026);chain(w,'chain.'+i,'steel',c,a0,b0,k)
    rod(w,'crown.arm.'+i,'steel',c,at(a,r,C),[0,C+.052,0],.0055,{n:w.detail(8,5,4),...o})
  })
  spun(w,'crown.knop','brass',brass,[[0,C+.028],[.010,C+.030],[.018,C+.042],[.020,C+.052],[.014,C+.066],[.006,C+.072],[.006,C+.080],[0,C+.081]],{n:w.detail(20,12,6)})
  loop(w,'crown.shackle','steel',c,[0,C+.092,0],X,Y,.014,.0042,1,w.detail(18,9,5))
  const T=m.drop;turned(w,'rose','brass',brass,[[0,T-.052],[.010,T-.050],[.014,T-.040],[.030,T-.034],[.058,T-.022],[.066,T-.016],[.066,T-.010],[.078,T-.006],[.078,T]],{n:w.detail(40,22,10),wear:.05});turned(w,'rose.top','brass',brass,[[.078,T],[0,T]],{n:w.detail(40,22,10)})
  loop(w,'hook','steel',c,[0,T-.066,0],X,Y,.015,.0045,1,w.detail(18,9,5));chain(w,'main','steel',c,[0,C+.104,0],[0,T-.080,0],{pitch:.044,wire:.0044,wide:.013})
}

const stock=[0xcfb98a,0xb98d5f,0x9fae8c,0xd9d0ba,0xc79a86,0x9db0b6,0xd8c26f]
function ticketCupboard(w,b,m) {
  const wood=jointed(w,oak),L=m.width/2,E=m.ledge,F=m.front,B=m.rear,[dw,dh]=m.door,far=w.lod==='far',near=w.lod==='near'
  // Lower cupboard.
  for (const s of signs) {
    wood('side.'+s,[s*(L-.011),.02,(F+B)/2],[s*(L-.011),E-.03,(F+B)/2],[F-B-.002,.022],Z,s+4);wood('stile.'+s,[s*(L-.028),.10,F-.012],[s*(L-.028),E-.03,F-.012],[.056,.024],X,s+7)
  }
  wood('rail.low',[-L+.056,.115,F-.012],[L-.056,.115,F-.012],[.034,.024],Y,10);wood('rail.high',[-L+.056,E-.069,F-.012],[L-.056,E-.069,F-.012],[.078,.024],Y,11)
  const floor=(id,y,z0,z1,key,x=L-.022)=>slab(w,id,'wood',tinge(w,key,pine),[x,(z1-z0)/2],[y,y+.018],{r:0,ease:.001,at:[0,(z0+z1)/2]})
  floor('floor',.10,B+.012,F-.026,12);floor('shelf',.42,B+.012,F-.08,13)
  for (let i=0;i<8;i++) {const p=(m.width-.044)/8;wood('back.'+i,[-L+.022+(i+.5)*p,.02,B+.006],[-L+.022+(i+.5)*p,m.height-.006,B+.006],[p+.002,.012],X,i+15,{tones:pine,cut:.002})}
  mould(w,'skirting','wood',tinge(w,25,oak),skirting(w,.10,.020),[[-L,0,B],[-L,0,F],[L,0,F],[L,0,B]],Y)
  const mid=(F+B)/2,d=(F-B)/2;loft(w,'ledge','wood',tinge(w,26,oak),far?[[E-.03,L+.03,d+.012,.01,0,mid+.012],[E,L+.03,d+.012,.01,0,mid+.012]]:[[E-.030,L+.010,d,.004,0,mid+.006],[E-.024,L+.012,d+.002,.006,0,mid+.006],[E-.018,L+.026,d+.010,.010,0,mid+.011],[E-.010,L+.030,d+.012,.012,0,mid+.012],[E-.003,L+.028,d+.010,.010,0,mid+.012],[E,L+.022,d+.006,.008,0,mid+.012]],{wear:.3})
  // Parcels of tickets on the shelves, seen when the doors stand open.
  if (!far) for (let i=0;i<14;i++) {const R=k=>rnd(w.seed,i*7+k+500),x=mix(-L+.12,L-.12,(i%7+.5)/7)+(R(1)-.5)*.03,y=i<7?.118:.438,h=mix(.05,.14,R(2)),z=.02+(R(3)-.5)*.10,c=tone(w,i+30,[0xb59a6c,0xa88c60,0x8f8f86]);block(w,'parcel.'+i,'paper',c,[[y,.052,.036,x,z],[y+h,.052,.036,x,z]],{cut:.003,wear:0});quads(w,'parcel.label.'+i,'paper',0xe8dfc6,[[[x-.030,y+h*.3,z+.0364],[x+.030,y+h*.3,z+.0364],[x+.030,y+h*.8,z+.0364],[x-.030,y+h*.8,z+.0364]]])}
  // Doors are drawn from their hinge pins.
  for (const s of signs) {
    w.rig=s<0?'door.left':'door.right'
    const o=-s,x0=.002,cx=q=>o*(x0+q),st=.062,z=.010,W=dw
    const vert=(id,q,k)=>beam(w,'door.'+s+'.'+id,[cx(q),0,z],[cx(q),dh,z],[st,.022],{side:X,color:tinge(w,k,oak),key:k,rough:0,cut:.003}),hor=(id,y,h,k)=>beam(w,'door.'+s+'.'+id,[cx(st),y,z],[cx(W-st),y,z],[h,.022],{side:Y,color:tinge(w,k,oak),key:k,rough:0,cut:.003})
    vert('hang',st/2,s+50);vert('meet',W-st/2,s+53);hor('low',.035,.07,s+56);hor('high',dh-.031,.062,s+59)
    const a=cx(st),c=cx(W-st);relief(w,'door.'+s+'.panel','wood',tinge(w,s+62,oak),front(0,0,z+.011),rect(min(a,c),.07,max(a,c),dh-.062),fielded.map(([q,h])=>[q,h*.8]))
    relief(w,'door.'+s+'.inside','wood',tinge(w,s+62,oak),back(0,0,z-.011),rect(-max(a,c),.07,-min(a,c),dh-.062),[[-.008,-.004],[0,-.004],[.02,-.004]])
    for (const y of [.09,dh-.09]) turned(w,'door.'+s+'.pin.'+y.toFixed(2),'brass',brass,[[0,-.030],[.0035,-.028],[.005,-.024],[.005,.024],[.0035,.028],[0,.030]],{at:[0,y,.021],n:w.detail(12,8,5)})
    turned(w,'door.'+s+'.knob','brass',brass,[[.013,.021],[.013,.024],[.006,.027],[.006,.036],[.012,.040],[.014,.046],[.011,.052],[0,.054]],{at:[cx(W-st/2),dh*.55,0],axis:'z',n:w.detail(20,12,7),wear:.35})
    if (s>0&&!far) {relief(w,'door.escutcheon','brass',brass,front(cx(W-st/2),dh*.55-.055,.021),rect(-.008,-.015,.008,.015),[[0,0],[0,.001],[.001,.0018]]);quads(w,'door.keyhole','lacquer',0x0d0c0b,[[[-.0018,-.008,0],[.0018,-.008,0],[.0018,.002,0],[-.0018,.002,0]]].map(q=>q.map(([x,y])=>[cx(W-st/2)+x,dh*.55-.055+y,.0230])))}
    w.rig='fixed'
  }
  // Rack: cheeks, dividers and floors, a brass guard and the tickets stacked behind it.
  const z1=m.rack,z0=B+.012,T=m.top,rows=m.rows,cols=m.columns,iw=m.width-.044,p=iw/cols,h=(T-m.base)/rows,t=.006
  for (const s of signs) wood('cheek.'+s,[s*(L-.011),E,(z1+B)/2],[s*(L-.011),m.height-.006,(z1+B)/2],[z1-B,.022],Z,s+70)
  wood('rack.foot',[-L+.022,(E+m.base)/2-.004,z1-.014],[L-.022,(E+m.base)/2-.004,z1-.014],[m.base-E-.010,.024],Y,73)
  for (let r=0;r<=rows;r++) slab(w,'rack.floor.'+r,'wood',tinge(w,r+75,oak),[iw/2,(z1-z0)/2],[m.base+r*h-.010,m.base+r*h],{r:0,ease:.0015,at:[0,(z0+z1)/2]})
  slab(w,'rack.top','wood',tinge(w,80,oak),[L-.022,(z1-z0)/2],[T,T+.016],{r:0,ease:0,at:[0,(z1+z0)/2]})
  bricks(w,'dividers','wood',tinge(w,81,oak),Array.from({length:rows},(_,r)=>Array.from({length:cols-1},(_,c)=>{const x=-iw/2+(c+1)*p;return [x-t/2,m.base+r*h,z0,x+t/2,m.base+(r+1)*h-.010,z1-.003]})).flat())
  const tw=p-t-.008,td=.0305,zt=z1-.012,label=[],print=[],edges=[],frames=[]
  for (let r=0;r<rows;r++) for (let c=0;c<cols;c++) {
    const i=r*cols+c,R=k=>rnd(w.seed,i*11+k+900),x=-iw/2+(c+.5)*p,y=m.base+r*h,id='tickets.'+i,tall=h-.045,full=R(1)>.90?.012:mix(.25,1,R(2))*tall,color=tone(w,i+100,[stock[Math.floor(R(3)*stock.length)]]),other=tone(w,i+100,[stock[Math.floor(R(4)*stock.length)]]),split=full>.05&&R(5)>.5
    bricks(w,id,'paper',color,[[x-tw/2,y+.004,zt-td,x+tw/2,y+.004+full*(split?.6:1),zt]]);if (split) bricks(w,id+'.upper','paper',other,[[x-tw/2+.0006,y+.004+full*.6,zt-td,x+tw/2-.0004,y+.004+full,zt-.0006]])
    if (far) continue
    for (let k=1;k<full/(near?.0032:.008);k++) {const q=y+.004+k*(near?.0032:.008);if (q<y+.003+full) edges.push([[x-tw/2,q,zt+.0002],[x+tw/2,q,zt+.0002],[x+tw/2,q+.0006,zt+.0002],[x-tw/2,q+.0006,zt+.0002]])}
    // The lowest ticket is pushed forward for the next traveller.
    if (near) {bricks(w,id+'.next','paper',color,[[x-tw/2+.001,y+.0006,zt-td,x+tw/2-.001,y+.0016,zt+.010+R(6)*.004]])
      label.push([[x-tw*.38,y+h-.030,z1+.0025],[x+tw*.38,y+h-.030,z1+.0025],[x+tw*.38,y+h-.014,z1+.0025],[x-tw*.38,y+h-.014,z1+.0025]]);for (let k=0;k<2;k++) {const a=x-tw*.30,g=tw*mix(.3,.6,R(k+7)),q=y+h-.0205-k*.005;print.push([[a,q,z1+.0028],[a+g,q,z1+.0028],[a+g,q+.0018,z1+.0028],[a,q+.0018,z1+.0028]])}
      frames.push([x-tw*.42,y+h-.0325,z1-.003,x+tw*.42,y+h-.0305,z1+.004],[x-tw*.42,y+h-.0135,z1-.003,x+tw*.42,y+h-.0118,z1+.004],[x-tw*.42,y+h-.0305,z1-.003,x-tw*.385,y+h-.0135,z1+.004],[x+tw*.385,y+h-.0305,z1-.003,x+tw*.42,y+h-.0135,z1+.004])}
  }
  quads(w,'ticket.edges','paper',0x7d6f58,edges);quads(w,'labels','paper',0xece3ca,label);quads(w,'label.print','paper',0x3a3632,print);bricks(w,'label.frames','brass',brass,frames)
  if (!far) for (let r=0;r<rows;r++) {bricks(w,'label.back.'+r,'wood',tinge(w,r+85,oak),[[-iw/2,m.base+(r+1)*h-.036,z1-.011,iw/2,m.base+(r+1)*h-.010,z1+.002]]);rod(w,'guard.'+r,'brass',brass,[-iw/2,m.base+r*h+.046,z1-.006],[iw/2,m.base+r*h+.046,z1-.006],.0022,{n:w.detail(8,5,3)})}
  const crown=cornice(w,m.height-T-.012,.040);mould(w,'cornice','wood',tinge(w,90,oak),crown,[[-L,T+.012,B],[-L,T+.012,z1],[L,T+.012,z1],[L,T+.012,B]],Y);slab(w,'cornice.top','wood',tinge(w,91,oak),[L+.039,(z1+.039-B)/2],[m.height-.006,m.height],{r:.001,ease:0,at:[0,(z1+.039+B)/2]})
  if (m.press) datePress(w,[.38,E,.150])
  // Loose tickets on the ledge.
  if (!far) for (let i=0;i<5;i++) {const R=k=>rnd(w.seed,i*5+k+700),c=stock[Math.floor(R(1)*stock.length)];placed(w,[-.20+i*.030+R(2)*.02,E+.0002+i*.0011,.150+(R(3)-.5)*.05],[0,(R(4)-.5)*2.4,0],()=>{bricks(w,'loose.'+i,'paper',c,[[-.0285,0,-.01525,.0285,.0009,.01525]]);const q=(x,z,X,Z)=>[[x,.0010,Z],[X,.0010,Z],[X,.0010,z],[x,.0010,z]];if (near) quads(w,'loose.print.'+i,'paper',0x46403a,[q(-.018,-.011,.018,-.0088),q(-.022,-.005,.010,-.0034),q(-.022,.000,.022,.0022),q(-.022,.0075,-.004,.0092),q(.008,.0065,.022,.0105)])})}
}
/** Cast dating press: the ticket goes through the throat, the rocking jaw prints. */
function datePress(w,[x,y,z]) {
  const black=0x272a2c,o={wear:.12,dirt:.04},far=w.lod==='far',half=.026
  slab(w,'press.foot','lacquer',black,[.058,.078],[y,y+.010],{r:.014,ease:.003,at:[x,z-.002],...o})
  loft(w,'press.body','lacquer',black,[[y+.010,.046,.062,.014,x,z-.004],[y+.022,.034,.052,.014,x,z-.006],[y+.040,half+.002,.046,.012,x,z-.010],[y+.092,half,.044,.012,x,z-.012]],{caps:[false,true],...o})
  // Cheeks carry the axle of the jaw.
  for (const s of signs) {loft(w,'press.cheek.'+s,'lacquer',black,[[y+.090,.005,.040,.004,x+s*.022,z-.016],[y+.128,.005,.034,.004,x+s*.022,z-.030],[y+.160,.005,.020,.004,x+s*.022,z-.060],[y+.168,.005,.012,.004,x+s*.022,z-.070]],o);turned(w,'press.nut.'+s,'steel',0x8c8d8b,s>0?[[.010,0],[.010,.006],[.006,.008],[0,.008]]:[[0,-.008],[.006,-.008],[.010,-.006],[.010,0]],{at:[x+s*.027,y+.150,z-.075],axis:'x',n:6})}
  if (!far) {relief(w,'press.gilt','brass',gilt,front(x,y+.068,z+.0364),rect(-.019,-.017,.019,.017),[[0,0],[0,.0006],[.0016,.0006]],{fill:false,wear:0});bricks(w,'press.table','steel',0x9a9b97,[[x-.020,y+.092,z-.03,x+.020,y+.094,z+.034]])}
  w.rig='jaw'
  loft(w,'jaw.block','lacquer',black,[[-.050,.0155,.036,.006,0,.062],[-.020,.0160,.038,.008,0,.062],[.004,.0160,.040,.010,0,.058],[.022,.012,.030,.010,0,.052],[.030,.006,.020,.005,0,.048]],o)
  loft(w,'jaw.tail','lacquer',black,[[-.012,.0145,.034,.006,0,.004],[.012,.0145,.034,.008,0,.008]],o)
  turned(w,'jaw.knob','wood',0x3a2116,[[.008,.022],[.008,.036],[.014,.042],...path(w.detail(10,5,3),t=>[.021*sin(mix(.7,PI,t)),.060-.021*cos(mix(.7,PI,t))])],{at:[0,0,.052],n:w.detail(22,14,8),crisp:false,wear:.4})
  turned(w,'jaw.wheel','brass',brass,[[0,-.0225],[.015,-.0225],[.0165,-.021],[.0165,-.017],[.015,-.0155]],{at:[0,-.020,.062],axis:'x',n:w.detail(20,12,6)})
  turned(w,'jaw.axle','steel',0x8c8d8b,[[0,-.026],[.006,-.026],[.006,.026],[0,.026]],{axis:'x',n:w.detail(12,8,5)})
  w.rig='fixed'
}

function goodsLift(w,b,m) {
  const W=m.width/2,D=m.depth/2,{top,axle}=gear(m),far=w.lod==='far',near=w.lod==='near',steel=0x46524d,grey=0x6b6d69,R=m.rise,wood=jointed(w,dark)
  const bars=[],heads=[],flat=(a,c,n,wd,t)=>bars.push([a,c,n,wd,t]),side=s=>(x,y,k)=>[s*(W-.004+k),y,-s*x],rear=(x,y,k)=>[-x,y,-D+.004-k],face=(x,y,k)=>[x,y,D-.004+k]
  // Four corner angles on base plates.
  for (const i of signs) for (const j of signs) {
    const c=[i*W,j*D];flat([c[0]-i*.035,.008,c[1]-j*.003],[c[0]-i*.035,top,c[1]-j*.003],[0,0,j],.070,.006);flat([c[0]-i*.003,.008,c[1]-j*.035],[c[0]-i*.003,top,c[1]-j*.035],[i,0,0],.070,.006)
    slab(w,'base.'+i+'.'+j,'lacquer',steel,[.066,.066],[0,.010],{r:.006,ease:.002,at:[c[0]-i*.035,c[1]-j*.035]})
    for (const [p,q] of [[-.022,.030],[.030,-.022]]) turned(w,'bolt.'+i+'.'+j+'.'+p,'steel',grey,[[.011,.010],[.011,.018],[.009,.020],[0,.020]],{at:[c[0]-i*(.035+p),0,c[1]-j*(.035+q)],n:6})
  }
  // Panels between flat bands, front openings framed for both landings.
  const clear=m.clear,floors=[.012,R+.010],bands=[.040]
  for (let y=1.33;y<top-.5;y+=(top-.04)/round((top-.04)/1.3)) bands.push(y)
  bands.push(top-.036)
  const panel=(id,map,N,U,x0,x1,ys)=>{
    for (const y of ys) {flat(map(x0,y,.004),map(x1,y,.004),N,.044,.005);for (let i=0,n=round((x1-x0)/.19);i<=n;i++) heads.push([map(mix(x0+.03,x1-.03,i/n),y,.0065),N])}
    for (let i=1;i<ys.length;i++) lattice(w,id+'.'+i,steel,map,[x0+.004,x1-.004],[ys[i-1]+.010,ys[i]-.010],N,{pitch:.150})
  }
  for (const s of signs) panel('side.'+s,side(s),[s,0,0],Z,-D+.006,D-.006,bands)
  panel('rear',rear,[0,0,-1],X,-W+.006,W-.006,bands)
  panel('front.low',face,Z,X,-W+.006,W-.006,[clear+.050,R-.050]);panel('front.high',face,Z,X,-W+.006,W-.006,[R+clear+.050,top-.036])
  for (const [i,y] of floors.entries()) for (const s of signs) {
    // Narrow strips on either side of the gates.
    flat([s*.632,y,D-.003],[s*.632,y+clear+.03,D-.003],Z,.038,.008);lattice(w,'strip.'+i+'.'+s,steel,face,s>0?[.650,W-.066]:[-W+.066,-.650],[y,y+clear+.02],Z,{pitch:.060,rivets:false,bar:.010})
  }
  // Sill of the upper landing: a channel with a chequered plate.
  bricks(w,'sill','lacquer',steel,[[-W,R+m.floor-.10,D-.010,W,R+m.floor-.004,D-.002],[-W,R+m.floor-.014,D-.060,W,R+m.floor-.004,D+.020],[-W,.004,D-.060,W,.014,D+.016]])
  flats(w,'frame','lacquer',steel,bars);studs(w,'frame.rivets','lacquer',steel,heads,.0085,.005)
  // Head frame of rolled channels carrying two grooved sheaves.
  const channel=(id,a,c,u,h,t=.040)=>{const d=[c[0]-a[0],0,c[2]-a[2]],x=Math.abs(d[0])>0,y=a[1];bricks(w,id,'lacquer',steel,x?[[a[0],y,a[2]-.004,c[0],y+h,a[2]+.004],[a[0],y,a[2],c[0],y+.008,a[2]+u*t],[a[0],y+h-.008,a[2],c[0],y+h,a[2]+u*t]].map(q=>[q[0],q[1],min(q[2],q[5]),q[3],q[4],max(q[2],q[5])]):[[a[0]-.004,y,a[2],a[0]+.004,y+h,c[2]],[a[0],y,a[2],a[0]+u*t,y+.008,c[2]],[a[0],y+h-.008,a[2],a[0]+u*t,y+h,c[2]]].map(q=>[min(q[0],q[3]),q[1],q[2],max(q[0],q[3]),q[4],q[5]]))}
  for (const s of signs) {channel('head.side.'+s,[s*(W-.004),top-.004,-D],[s*(W-.004),top-.004,D],-s,.10);channel('head.cross.'+s,[-W+.01,top-.004,s*(D-.004)],[W-.01,top-.004,s*(D-.004)],-s,.10);channel('gear.beam.'+s,[s*.075,top+.040,-D+.004],[s*.075,top+.040,D-.004],s,.08,.034)}
  const sz=.13-m.sheave,gz=m.sheave-.66,r=m.sheave
  for (const [id,z] of [['sheave',sz],['guide',gz]]) {
    for (const s of signs) {b.plate(id+'.bearing.'+s,'lacquer',[[-.070,0],[.070,0],[.070,.012],[.040,.020],[.030,axle-top-.110],...path(w.detail(10,6,3),t=>[.030*cos(PI*t),axle-top-.118+.030*sin(PI*t)]),[-.030,axle-top-.110],[-.040,.020],[-.070,.012]],.032,{at:[s*.090,top+.118,z],rot:[0,PI/2,0],color:steel,bevel:.002});for (const q of signs) turned(w,id+'.bolt.'+s+'.'+q,'steel',grey,[[.009,top+.130],[.009,top+.138],[0,top+.139]],{at:[s*.090,0,z+q*.055],n:6})}
    w.rig=id
    const rim=[[r-.040,-.022],[r+.012,-.022],[r+.014,-.018],[r+.012,-.012],[r-.002,-.006],[r-.004,0],[r-.002,.006],[r+.012,.012],[r+.014,.018],[r+.012,.022],[r-.040,.022],[r-.040,-.022]];turned(w,id+'.rim','lacquer',steel,rim,{axis:'x',n:w.detail(48,26,14),wear:.3})
    turned(w,id+'.hub','lacquer',steel,[[.018,-.034],[.034,-.034],[.038,-.030],[.038,.030],[.034,.034],[.018,.034]],{axis:'x',n:w.detail(24,14,8)});turned(w,id+'.axle','steel',grey,[[0,-.118],[.015,-.118],[.017,-.115],[.017,.115],[.015,.118],[0,.118]],{axis:'x',n:w.detail(16,10,6)})
    for (let i=0;i<5;i++) {const a=i*TAU/5,u=[0,cos(a),sin(a)];w.sweep(id+'.spoke.'+i,'lacquer',steel,[[0,u[1]*.032,u[2]*.032],[0,u[1]*(r-.034),u[2]*(r-.034)]],(t)=>[mix(.013,.010,t),.010],{n:w.detail(10,6,4),normal:X,cap:false})}
    w.rig='fixed'
  }
  // Wire ropes: one across the sheaves, one to the platform and one to the counterweight.
  const rr=.0065,rope=(id,pts)=>w.sweep(id,'steel',0x6b6a62,pts,rr,{n:w.detail(8,5,3),lay:near?.05:0}),q=w.detail(12,6,3)
  rope('rope.over',[...path(q,t=>[0,axle+(r+.004)*sin(t*PI/2),sz+(r+.004)*cos(t*PI/2)]),...path(q,t=>[0,axle+(r+.004)*cos(t*PI/2),gz-(r+.004)*sin(t*PI/2)])])
  const hitch=m.floor+m.car+.120,wy=R+.95
  const hang=(rig,z,rest,end)=>{
    w.rig=rig;rope(rig,[[0,axle,z],[0,rest,z]]);w.rig='fixed'
    b.bindings.set(rig,mesh=>{const g=mesh.geometry,p=g.attributes.position,list=Array.from({length:p.count},(_,i)=>(axle-p.getY(i))/(axle-rest));let last;return ({height})=>{if (height===last) return;last=height;const e=end(height-m.floor);list.forEach((t,i)=>p.setY(i,mix(axle,e,t)));p.needsUpdate=true;g.computeBoundingBox();g.computeBoundingSphere()}})
  }
  hang('rope',.134,hitch,t=>hitch+t);hang('counter',-.664,wy+.02,t=>wy+.02-t)
  // Guides: T-rails for the platform and two rods for the weight.
  for (const s of signs) {bricks(w,'rail.'+s,'steel',grey,[[min(s*.722,s*.728),.012,.10,max(s*.722,s*.728),top,.16],[min(s*.690,s*.722),.012,.126,max(s*.690,s*.722),top,.134]]);for (const y of bands) bricks(w,'rail.clip.'+s+'.'+y.toFixed(2),'lacquer',steel,[[min(s*.728,s*(W-.008)),y-.02,.105,max(s*.728,s*(W-.008)),y+.02,.155]]);rod(w,'weight.guide.'+s,'steel',grey,[s*.24,.012,-.66],[s*.24,top,-.66],.010,{n:w.detail(10,6,4)})}
  for (const y of [.03,top-.03]) bricks(w,'weight.beam.'+y.toFixed(1),'lacquer',steel,[[-W+.01,y-.018,-.70,W-.01,y+.018,-.688]].flatMap(q=>[q,[-.27,y-.018,-.70,-.21,y+.018,-.645],[.21,y-.018,-.70,.27,y+.018,-.645]]))
  w.rig='weight'
  for (let i=0;i<5;i++) block(w,'weight.'+i,'lacquer',steel,[[wy-.62+i*.10,.205,.044,0,-.66],[wy-.612+i*.10,.210,.048,0,-.66],[wy-.532+i*.10,.210,.048,0,-.66],[wy-.524+i*.10,.205,.044,0,-.66]],{cut:.008,wear:.15})
  for (const s of signs) {rod(w,'weight.rod.'+s,'steel',grey,[s*.10,wy-.64,-.66],[s*.10,wy-.06,-.66],.009,{n:w.detail(10,6,4)});for (const e of [0,1]) turned(w,'weight.shoe.'+s+'.'+e,'brass',brass,[[.011,-.025],[.020,-.025],[.020,.025],[.011,.025]],{at:[s*.24,wy-.55+e*.32,-.66],n:w.detail(14,8,5)});bricks(w,'weight.arm.'+s,'lacquer',steel,[0,1].map(e=>[min(s*.2,s*.222),wy-.565+e*.32,-.668,max(s*.2,s*.222),wy-.535+e*.32,-.652]))}
  bricks(w,'weight.yoke','lacquer',steel,[[-.13,wy-.075,-.675,.13,wy-.045,-.645]]);turned(w,'weight.socket','steel',grey,[[.012,wy-.046],[.020,wy-.040],[.020,wy-.020],[.012,wy+.03],[.008,wy+.034]],{at:[0,0,-.66],n:w.detail(14,8,5)})
  w.rig='car'
  // Platform: channel frame, planks and wearing strips.
  const F=m.floor,cx=.60,z0=-.47,z1=.735,zc=.13
  for (const s of signs) {channel('car.side.'+s,[s*cx,F-.105,z0],[s*cx,F-.105,z1],-s,.075);channel('car.cross.'+s,[-cx,F-.105,s>0?z1-.004:z0+.004],[cx,F-.105,s>0?z1-.004:z0+.004],-s,.075)}
  const planks=9;for (let i=0;i<planks;i++) {const p=(z1-z0)/planks;wood('plank.'+i,[-cx-.004,F-.016,z0+(i+.5)*p],[cx+.004,F-.016,z0+(i+.5)*p],[p-.003,.030],Z,i+3,{wear:.5})}
  for (const x of [-.36,0,.36]) flats(w,'strip.wear.'+x,'steel',grey,[[[x,F,z0+.02],[x,F,z1-.02],Y,.032,.004]]);studs(w,'strip.nails','steel',grey,[-.36,0,.36].flatMap(x=>path(8,t=>[[x,F+.002,mix(z0+.05,z1-.05,t)],Y])),.006,.002)
  // Sling: uprights with guide shoes, crosshead, stays, and hand rails over a low lattice.
  const ct=F+m.car
  for (const s of signs) {
    bricks(w,'sling.'+s,'lacquer',steel,[[min(s*.612,s*.620),F-.10,zc-.035,max(s*.612,s*.620),ct+.04,zc+.035],[min(s*.612,s*.650),F-.10,zc-.035,max(s*.612,s*.650),ct+.04,zc-.028],[min(s*.612,s*.650),F-.10,zc+.028,max(s*.612,s*.650),ct+.04,zc+.035]])
    for (const y of [F-.05,ct-.03]) bricks(w,'shoe.'+s+'.'+y.toFixed(2),'brass',brass,[[min(s*.650,s*.712),y-.04,zc-.022,max(s*.650,s*.712),y+.04,zc-.006],[min(s*.650,s*.712),y-.04,zc+.006,max(s*.650,s*.712),y+.04,zc+.022],[min(s*.650,s*.686),y-.04,zc-.022,max(s*.650,s*.686),y+.04,zc+.022]])
    const map=(x,y,k)=>[s*(.606+k),y,-s*x],N=[s,0,0],list=[]
    for (const e of signs) list.push([[s*.604,F,zc+e*.585],[s*.604,F+.98,zc+e*.585],N,.034,.006],[[s*.608,ct-.02,zc+e*.02],[s*.608,F+.98,zc+e*.57],N,.026,.006])
    list.push([[s*.604,F+.97,zc-.60],[s*.604,F+.97,zc+.60],N,.034,.006],[[s*.604,F+.05,zc-.60],[s*.604,F+.05,zc+.60],N,.034,.006]);flats(w,'guard.'+s,'lacquer',steel,list)
    if (!far) lattice(w,'guard.lattice.'+s,steel,map,[-s*zc-.57,-s*zc+.57],[F+.06,F+.96],N,{pitch:.19,bar:.014})
    rod(w,'handrail.'+s,'wood',tinge(w,20,dark),[s*.604,F+1.0,zc-.60],[s*.604,F+1.0,zc+.60],.018,{n:w.detail(14,8,5)})
    studs(w,'sling.rivets.'+s,'lacquer',steel,[F+.02,F+.5,F+.97,ct-.02,ct+.02].flatMap(y=>signs.map(e=>[[s*.612,y,zc+e*.016],[-s,0,0]])),.008,.005)
  }
  for (const s of signs) channel('crosshead.'+s,[-.65,ct-.02,zc+s*.040],[.65,ct-.02,zc+s*.040],s,.10,.030);bricks(w,'crosshead.plate','lacquer',steel,[[-.07,ct+.080,zc-.075,.07,ct+.090,zc+.075],[-.07,ct-.03,zc-.075,.07,ct-.02,zc+.075]])
  turned(w,'hitch','steel',grey,[[0,ct-.050],[.014,ct-.050],[.014,ct+.088],[.024,ct+.090],[.024,ct+.100],[.016,ct+.104],[.012,hitch+.02],[.008,hitch+.024]],{at:[0,0,.134],n:w.detail(16,9,6)})
  // Hinged lattice gates for both landings.
  for (const id of ['low','high']) {
    w.rig=id;const G=1.236,h=clear-.02,N=Z,map=(x,y,k)=>[x,y,k],list=[]
    for (const x of [.016,G-.030]) list.push([[x,0,0],[x,h,0],N,.036,.010]);for (const y of [.018,.96,h-.018]) list.push([[0,y,.0005],[G-.012,y,.0005],N,.036,.009])
    flats(w,id+'.frame','lacquer',steel,list);lattice(w,id+'.a',steel,map,[.034,G-.048],[.036,.942],N,{pitch:.128,bar:.014});lattice(w,id+'.b',steel,map,[.034,G-.048],[.978,h-.036],N,{pitch:.128,bar:.014})
    studs(w,id+'.rivets','lacquer',steel,[.016,G-.030].flatMap(x=>[.018,.96,h-.018].flatMap(y=>[[[x-.008,y+.006,.005],N],[[x+.008,y-.006,.005],N]])),.006,.004)
    for (const y of [.18,.98,h-.18]) turned(w,id+'.pin.'+y.toFixed(1),'steel',grey,[[0,-.044],[.006,-.043],[.0095,-.036],[.0095,.036],[.006,.043],[0,.044]],{at:[-.003,y,.002],n:w.detail(12,8,5)})
    if (true) {relief(w,id+'.latch','brass',brass,front(G-.032,1.0,.005),rect(-.017,-.060,.017,.060),[[0,0],[0,.003],[.002,.005]],{wear:.2});w.sweep(id+'.handle','brass',brass,[[G-.032,1.012,.010],[G-.032,1.012,.034],[G-.046,1.012,.040],[G-.130,1.010,.040],[G-.140,1.006,.038]],(t,j)=>[.0075,.007,.0075,.0085,.004][j],{n:w.detail(12,7,4),wear:.4})}
    w.rig='fixed'
  }
}
const emitters={ticketWindow,timetableFrames,ribRadiator,barCounter,wheelChandelier,ticketCupboard,goodsLift}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
