// Enamel kitchen and courtyard ware. Every vessel is a pressed steel shell
// with a coloured outside, a pale liner and a dark rolled rim; fittings are
// riveted or welded where the period pieces were.
import { bend, circle, signs, slot } from '../geometry.js'
import { add, mul, sub, unit, cross, clamp, sample } from '../math.js'
import { tau, SHEET, palette, mottle, rimWear, soot, wallAt, revolve, shell, hoop, footWear, chipAt, scatterChips,
  rivet, band, pipe, flat, tab, perforated, potLid } from './enamel-parts.js'
import { ladleRest, jugMarks } from './enamel-plans.js'

const X=[1,0,0],Y=[0,1,0],Z=[0,0,1]
const along=(p,d,k)=>p.map((v,i)=>v+d[i]*k)
// Pressed stand ring under every flat-bottomed vessel; the ring is the only contact.
const footed=(f,wall)=>[[0,.004],[f-.005,.004],[f-.0015,.0012],[f,0],[f+.004,.0012],...wall]

// Steamed beech grip threaded on a wire bail, with crimped end ferrules.
function grip(b,id,at,half,r,P) {
  revolve(b,id,'wood',[[0,-half],[r*.68,-half],[r*.86,-half+.004],[r*.97,-half*.48],[r,0],[r*.97,half*.48],
    [r*.86,half-.004],[r*.68,half],[0,half]],{n:b.detail(20,12,8),at,axis:X,color:P.wood,
    wear:x=>Math.abs(x-at[0])<half*.6?.85:.45,dirt:.28})
  for (const s of signs) b.ring(id+'.ferrule.'+s,'steel',[at[0]+s*half,at[1],at[2]],r*.7,.0012,
    {axis:X,n:b.detail(16,10,6),sides:b.detail(6,4,4),color:P.steel,wear:.5})
}
// Hollow spout welded into the wall with a pressed collar; the bore is open.
function spout(b,id,outer,y0,mid,tip,r0,r1,P,shade) {
  const rx=wallAt(outer,y0).r-.0004,path=[[rx,y0,0],[rx+.012,y0+.002,0],...mid,tip]
  pipe(b,id,'enamel',path,u=>r0-(r0-r1)*u**.8,{bore:.0012,boreRows:3,color:P.coat,shade,
    wear:(x,y)=>y>tip[1]-.02?.78:.3,dirt:(x,y)=>y>tip[1]-.012?.38:.12})
  b.ring(id+'.collar','enamel',[rx+.0012,y0,0],r0-.0002,.0018,{axis:X,n:b.detail(28,16,8),sides:b.detail(8,6,4),
    color:P.coat,shade,wear:.4})
  b.ring(id+'.lip','enamel',tip,r1+.0002,.0009,{axis:unit(sub(tip,mid.at(-1))),n:b.detail(16,10,6),
    sides:b.detail(6,4,4),color:P.rim,wear:.85})
}
// Wall-mounted rivet pair: domed head outside, peened head on the liner.
function riveted(b,id,outer,y,x,r=.0024,s=1,offset=.0028) {
  const w=wallAt(outer,y),z=Math.sqrt(Math.max(0,w.r*w.r-x*x))
  const n=unit([x*w.nr/w.r,w.ny,s*z*w.nr/w.r]),p=[x,y,s*z]
  rivet(b,id,add(p,mul(n,offset)),n,r)
  rivet(b,id+'.peen',add(p,mul(n,-SHEET-.0001)),mul(n,-1),r*.85)
}

function enamelPot(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,n=b.detail(56,32,16),shade=mottle(plan,'pot')
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.009,.004],[R-.004,.008],[R-.001,.015],[R,.026],[R,.066],[R+.0018,.07],[R,.074],
    [R,H-.008],[R+.0006,H-.003],[R+.0012,H]])
  shell(b,'body',outer,{n,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:soot(.62)})
  hoop(b,'body.rim',R+.0005,H+.0001,.0022,{n,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,8,[.014,H-.004],{rimBias:true})
  // Stamped loop handles, flat against the wall and riveted twice.
  for (const s of signs) {
    const y=m.handleY,reach=m.handleReach,wx=z=>Math.sqrt(R*R-z*z)+.0014
    const path=bend([[s*wx(.048),y,-.048],[s*wx(.03),y,-.03],[s*(R+reach-.005),y,-.024],[s*(R+reach),y,0],
      [s*(R+reach-.005),y,.024],[s*wx(.03),y,.03],[s*wx(.048),y,.048]],.011,b.detail(5,3,2))
    band(b,'ear.'+s,'enamel',path,.016,.0025,Y,{color:P.coat,shade,dirt:.14,wear:x=>Math.abs(x)>R+reach*.55?.92:.42})
    for (const z of [-.04,.04]) riveted(b,'ear.'+s+'.rivet.'+(z>0?'front':'back'),outer,y,s*Math.sqrt(R*R-z*z),.0026,Math.sign(z))
  }
  b.rig='lid'
  potLid(b,plan,'lid',{Rr:R+.0005,Yr:H,rt:.0022,dh:.022,sd:.008},P)
  b.rig='fixed'
}

// Stamped strip handle: a root strap riveted to the wall, bent into a flat
// blade with turned-under edges and a hanging hole.
function bladeHandle(b,plan,id,outer,{y,zw,a,L,P,shade}) {
  const D=[0,Math.sin(a),Math.cos(a)],nrm=cross(X,D),K=[0,y,zw],p0=along(K,D,.012)
  const root=bend([[0,y-.03,zw],K,add(along(p0,D,.004),mul(nrm,.0014))],.008,b.detail(6,4,2))
  band(b,id+'.root','enamel',root,u=>.028-.004*u,.0022,X,{color:P.coat,shade,wear:.4,dirt:.12})
  const width=v=>v<.06?.024-.007*v/.06:.017+.009*(v-.06)/(L-.073)
  const k=b.detail(12,6,4),e=b.detail(12,8,6),outline=[]
  for (let i=0;i<=k;i++) {const v=-.003+(L-.01)*i/k;outline.push([-width(Math.max(0,v))/2,v])}
  for (let i=1;i<e;i++) {const f=Math.PI-Math.PI*i/e;outline.push([.013*Math.cos(f),L-.013+.013*Math.sin(f)])}
  for (let i=k;i>=0;i--) {const v=-.003+(L-.01)*i/k;outline.push([width(Math.max(0,v))/2,v])}
  flat(b,id+'.blade','enamel',outline,.0022,{origin:p0,u:X,v:D},{holes:[circle(.0055,b.detail(16,10,8),0,L-.015)],
    color:P.coat,shade,dirt:.12,wear:(x,yy,z)=>z>p0[2]+L*.45?.82:.35})
  b.ring(id+'.eye','enamel',along(p0,D,L-.015),.0057,.0008,{axis:nrm,n:b.detail(16,10,8),sides:b.detail(6,4,4),color:P.rim,wear:.85})
  if (!b.far) for (const s of signs) {
    const pts=[]
    for (let i=0;i<=8;i++) {const v=.006+(L-.034)*i/8;pts.push(add(along(p0,D,v),add(mul(X,s*(width(v)/2-.0012)),mul(nrm,.0016))))}
    b.tube(id+'.roll.'+s,'enamel',pts,.0011,{color:P.coat,shade,steps:b.detail(16,8,4),sides:b.detail(6,5,4),wear:.6})
  }
  for (const x of [-.0075,.0075]) riveted(b,id+'.rivet.'+(x>0?'right':'left'),outer,y-.018,x,.0024,1,.0026)
}

function saucepan(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,n=b.detail(64,32,16),shade=mottle(plan,'saucepan')
  const lip=(r,y,a)=>{const w=clamp((y-(H-.016))/.016)**2*Math.cos(a)**12;return [r+m.lip*w,y+.0025*w]}
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.009,.0035],[R-.0035,.0075],[R-.001,.014],[R-.0008,.024],[R,H-.006],[R+.0006,H-.002],[R+.0012,H]])
  shell(b,'body',outer,{n,deform:lip,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:soot(.58)})
  hoop(b,'body.rim',R+.0005,H+.0001,.0022,{n,deform:lip,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,6,[.014,H-.018],{})
  // Pouring lips on both sides lose their enamel first.
  for (const s of signs) {
    const [r,y]=lip(R+.0008,H-.0035,0)
    chipAt(b,plan,'lip.chip.'+s,[s*r,y,0],[s,0,0],.0022)
  }
  bladeHandle(b,plan,'handle',outer,{y:m.handleY,zw:R+.001,a:m.handleAngle,L:m.handleLength,P,shade})
}

function fryingPan(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,fb=m.base,a=m.handleAngle,L=m.handleLength,n=b.detail(64,32,16)
  const shade=mottle(plan,'pan')
  b.rig='fixed'
  const outer=footed(m.foot,[[fb-.002,H*.068],[fb+.003,H*.125],[fb+.007,H*.216],[fb+.013,H*.41],[fb+.019,H*.61],
    [fb+.024,H*.82],[R-.001,H*.943],[R+.0002,H]])
  shell(b,'body',outer,{n,coat:P.coat,liner:P.liner,shade,wear:rimWear(H,.26),dirt:soot(.72),linerDirt:.3})
  hoop(b,'body.rim',R-.0002,H+.0003,.0024,{n,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,7,[.008,H-.004],{rimBias:true})
  // Rolled tube handle on an iron strap, crimped flat at the end for a hanging ring.
  const D=[0,Math.sin(a),Math.cos(a)],U=[0,Math.cos(a),-Math.sin(a)],ts=[0,.036,R+.014],te=along(ts,D,L)
  const zAt=y=>wallAt(outer,y).r+.0013
  const strap=bend([[0,.012,zAt(.012)],[0,.03,zAt(.03)],ts,along(ts,D,.02)],.007,b.detail(5,3,2))
  band(b,'handle.strap','steel',strap,u=>u<.7?.022:.022-(u-.7)/.3*.009,.0024,X,{color:P.steel,wear:.5,dirt:.35})
  for (const x of [-.007,.007]) riveted(b,'handle.rivet.'+(x>0?'right':'left'),outer,.02,x,.0024,1,.0027)
  const k=b.detail(10,5,3),tubePts=[]
  for (let i=0;i<=k;i++) tubePts.push(along(ts,D,L*i/k))
  pipe(b,'handle.tube','enamel',tubePts,u=>u<.86?.0085:.0085-(u-.86)/.14*.0055,{capStart:true,color:P.coat,shade,
    wear:(x,y,z)=>z>ts[2]+L*.3?.86:.4,dirt:.2})
  b.ring('handle.ferrule','steel',ts,.0092,.0016,{axis:D,n:b.detail(24,14,8),sides:b.detail(8,6,4),color:P.steel,wear:.5})
  flat(b,'handle.tab','enamel',tab(.02,-.006,.012,b.detail(10,6,4)),.0018,{origin:te,u:X,v:D},
    {holes:[circle(.0055,b.detail(16,10,8),0,.0125)],color:P.coat,wear:.72,dirt:.15})
  // The ring passes through the hole and round the end of the tab.
  b.ring('handle.ring','steel',along(along(te,D,.0205),U,-.0121),.0135,.0016,
    {axis:X,n:b.detail(32,18,10),sides:b.detail(8,6,4),color:P.wire,wear:.6})
  // Pressed helper lug opposite, lapped under its root strap and riveted.
  const zb=y=>-(wallAt(outer,y).r+.0013),k0=[0,.034,-(R+.006)]
  const lug=bend([[0,.012,zb(.012)],[0,.028,zb(.028)],[0,.0326,-(R+.006)],[0,.0326,-(R+.016)]],.006,b.detail(5,3,2))
  band(b,'helper.root','enamel',lug,.03,.0022,X,{color:P.coat,shade,wear:.45,dirt:.22})
  flat(b,'helper.lug','enamel',tab(.042,-.002,.012,b.detail(12,8,4)),.0022,{origin:k0,u:X,v:[0,0,-1]},
    {holes:[slot(.024,.01,0,.016,b.detail(6,4,3))],color:P.coat,shade,wear:.6,dirt:.15})
  rivet(b,'helper.lap.rivet',[0,.0352,-(R+.011)],Y,.0022)
  riveted(b,'helper.rivet',outer,.02,0,.0024,-1,.0027)
}

function milkPot(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,a=m.handleAngle,L=m.handleLength,n=b.detail(56,32,16)
  const shade=mottle(plan,'milk')
  const beak=(r,y,ang)=>{const w=clamp((y-(H-.03))/.03)**2*Math.max(0,Math.cos(ang))**10;return [r+m.spout*w,y+.004*w]}
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.006,.004],[R-.002,.009],[R-.0005,.018],[R,.04],[R-.001,.09],[R-.0005,.106],
    [R+.002,.116],[R+.006,.123],[R+.009,H]])
  shell(b,'body',outer,{n,deform:beak,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:soot(.5),linerDirt:.22})
  hoop(b,'body.rim',R+.0085,H+.0003,.0022,{n,deform:beak,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,6,[.014,H-.03],{})
  const [br,by]=beak(R+.0088,H-.004,0)
  chipAt(b,plan,'beak.chip',[br,by,0],[.8,.6,0],.0024)
  // Saddle rosette shaped to the wall, carrying a rolled hollow handle.
  const hy=m.handleY,zr=wallAt(outer,hy).r,D=[0,Math.sin(a),Math.cos(a)],nrm=cross(X,D)
  const saddle=(r,y,ang)=>{const x=r*Math.cos(ang);return [x,y+Math.sqrt(zr*zr-x*x)-zr,r*Math.sin(ang)]}
  revolve(b,'handle.rosette','enamel',[[0,0],[.0175,0],[.0182,.0012],[.016,.003],[.0135,.0042],[0,.0042]],
    {ring:saddle,n:b.detail(28,16,8),at:[0,hy,zr-.0006],axis:Z,color:P.coat,shade,wear:.5,dirt:.15})
  for (const f of [Math.PI/2,Math.PI/2+1.95,Math.PI/2-1.95]) {
    const x=.0148*Math.cos(f),y=hy-.0148*Math.sin(f),z=zr-.0006+.0036+Math.sqrt(zr*zr-x*x)-zr
    rivet(b,'handle.rosette.rivet.'+f.toFixed(2),[x,y,z],[x/zr,0,1],.0021)
  }
  const c0=[0,hy,zr+.007],pts=bend([[0,hy,zr-.0008],c0,along(c0,D,.03)],.008,b.detail(4,3,2))
  const k=b.detail(8,4,3)
  for (let i=1;i<=k;i++) pts.push(along(c0,D,.03+(L-.03)*i/k))
  pipe(b,'handle.grip','enamel',pts,u=>u<.85?.0105-.0028*u/.85:.0077-(u-.85)/.15*.0042,{capStart:true,color:P.coat,shade,
    wear:(x,y,z)=>z>c0[2]+L*.35?.86:.4,dirt:.18})
  const te=along(c0,D,L)
  flat(b,'handle.tab','enamel',tab(.016,-.006,.01,b.detail(10,6,4)),.0024,{origin:te,u:X,v:D},
    {holes:[circle(.0042,b.detail(14,10,8),0,.011)],color:P.coat,wear:.75,dirt:.15})
  b.ring('handle.eye','enamel',along(te,D,.011),.0044,.0007,{axis:nrm,n:b.detail(14,10,8),sides:b.detail(6,4,4),color:P.rim,wear:.85})
}

function colander(b,plan,P) {
  const m=plan.measures,R=m.radius,rb=m.bottom,H=m.height,fh=m.footHeight,y0=fh+.0006,n=b.detail(64,32,16)
  const shade=mottle(plan,'colander')
  b.rig='fixed'
  revolve(b,'stand','enamel',[[m.foot,0],[m.foot+.0012,.0006],[rb+.0016,fh],[rb+.0004,fh],[m.foot-.0008,.0012],[m.foot,0]],
    {n,color:P.coat,shade,wear:(x,y)=>y<.003?.8:.3,dirt:.3})
  hoop(b,'stand.roll',m.foot+.0002,.0016,.0016,{n,color:P.rim,wear:.88})
  // Punched floor: one centre hole, rings of six and twelve.
  const holeK=b.detail(14,8,6),holes=[]
  if (!b.far) {
    holes.push(circle(m.holeRadius,holeK))
    for (let i=0;i<6;i++) {const q=i*tau/6;holes.push(circle(m.holeRadius,holeK,.02*Math.cos(q),.02*Math.sin(q)))}
    for (let i=0;i<12;i++) {const q=(i+.5)*tau/12;holes.push(circle(m.holeRadius,holeK,.043*Math.cos(q),.043*Math.sin(q)))}
  }
  const disc=circle(rb+.0005,n)
  b.plate('floor.under','enamel',disc,.0006,{at:[0,fh+.0003,0],rot:[-Math.PI/2,0,0],holes,color:P.coat,bevel:0,dirt:.3})
  b.plate('floor.top','enamel',disc,.0006,{at:[0,fh+.0009,0],rot:[-Math.PI/2,0,0],holes,color:P.liner,bevel:0,dirt:.22,wear:.3})
  // Staggered wall perforation; the band below the rim stays whole for strength.
  if (b.far) shell(b,'wall',[[rb,y0],[R,H]],{n,coat:P.coat,liner:P.liner,shade})
  else {
    const rows=5
    perforated(b,'wall',{r0:rb,y0,r1:R,y1:H,cols:b.detail(32,24,0),rows,hole:m.holeRadius,
      pierced:(c,r)=>r<rows-1&&(c+r)%2===0,coat:P.coat,liner:P.liner,edge:P.ground,shade,
      wear:(x,y)=>y>H-.008?.7:.25,dirt:.15})
  }
  b.ring('wall.corner','enamel',[0,fh+.0012,0],rb+.0004,.0022,{n,sides:b.detail(8,6,4),color:P.coat,wear:.4})
  hoop(b,'wall.rim',R+.0004,H,.0024,{n,color:P.rim})
  // Flat lugs with hanging holes, riveted on bent root straps.
  const yl=H-.011,S=Math.hypot(R-rb,H-y0),wn=[(H-y0)/S,-(R-rb)/S],rAt=y=>rb+(R-rb)*(y-y0)/(H-y0)
  for (const s of signs) {
    const root=bend([[s*(rAt(yl-.028)+.002),yl-.028,0],[s*(rAt(yl-.009)+.002),yl-.009,0],[s*(rAt(yl)+.005),yl-.0013,0],
      [s*(rAt(yl)+.014),yl-.0013,0]],.005,b.detail(5,3,2))
    band(b,'lug.root.'+s,'enamel',root,.042,.0022,Z,{color:P.coat,shade,wear:.45,dirt:.15})
    flat(b,'lug.plate.'+s,'enamel',tab(.05,-.003,.009,b.detail(12,8,4)),.0022,{origin:[s*(rAt(yl)+.0035),yl,0],u:[0,0,s],v:[s,0,0]},
      {holes:[circle(.0062,b.detail(16,10,8),0,.018)],color:P.coat,shade,dirt:.12,
        wear:x=>Math.abs(x)>rAt(yl)+.02?.86:.4})
    b.ring('lug.eye.'+s,'enamel',[s*(rAt(yl)+.0215),yl,0],.0064,.0008,{n:b.detail(16,10,8),sides:b.detail(6,4,4),color:P.rim,wear:.85})
    for (const z of [-.011,.011]) {
      const y=yl-.02,base=[s*rAt(y),y,z],nn=[s*wn[0],wn[1],0]
      rivet(b,'lug.rivet.'+s+'.'+(z>0?'front':'back'),add(base,mul(nn,.0029)),nn,.0023)
      rivet(b,'lug.peen.'+s+'.'+(z>0?'front':'back'),add(base,mul(nn,-.0007)),mul(nn,-1),.002)
    }
  }
}

function kettle(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,pY=m.pivotY,ex=m.earX,rise=m.bailRise,n=b.detail(64,32,16)
  const shade=mottle(plan,'kettle')
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.01,.005],[R-.005,.011],[R-.0015,.022],[R,.038],[R-.0005,.054],[R-.004,.07],[R-.011,.086],
    [R-.021,.1],[R-.032,.112],[R-.043,.123],[R-.05,.131],[m.neck+.0005,.137],[m.neck,H]])
  shell(b,'body',outer,{n,coat:P.coat,liner:P.liner,shade,dirt:soot(.75),
    wear:(x,y)=>y>H-.006?.8:y<.004?.75:y>.1?.3:.18})
  hoop(b,'body.rim',m.neck+.0004,H+.0001,.002,{n,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,9,[.012,.13],{})
  potLid(b,plan,'lid',{Rr:m.neck+.0004,Yr:H,rt:.002,dh:.016,sd:.007,knob:.85},P)
  spout(b,'spout',outer,.05,[[.138,.064,0],[.154,.088,0],[.167,.118,0],[.18,.146,0],[.196,.163,0]],m.spoutTip,.019,.0075,P,shade)
  // Ears: straps lying on the shoulder, standing up to the bail pivots.
  for (const s of signs) {
    const w=y=>wallAt(outer,y).r+.0009
    const strap=bend([[s*w(.108),.108,0],[s*w(.121),.121,0],[s*ex,pY-.003,0],[s*ex,pY+.007,0]],.004,b.detail(4,3,2))
    band(b,'ear.'+s,'enamel',strap,.014,.0018,Z,{color:P.coat,shade,wear:.5,dirt:.12})
    const at=wallAt(outer,.113),nn=[s*at.nr,at.ny,0]
    rivet(b,'ear.rivet.'+s,[s*at.r+nn[0]*.0021,.113+nn[1]*.0021,0],nn,.0024)
    b.ring('ear.washer.'+s,'steel',[s*(ex+.0016),pY,0],.0034,.0008,{axis:X,n:b.detail(14,10,6),sides:4,color:P.steel,wear:.6})
  }
  // Wire bail with hooked ends through the ears; swings back onto the shoulder.
  b.rig='bail'
  const xs=ex+.0062,xi=ex-.0055,gy=pY+rise
  const wire=bend([[-xi,pY+.005,0],[-xi,pY,0],[-xs,pY,0],[-xs,pY+.075,0],[-.045,gy,0],[.045,gy,0],[xs,pY+.075,0],
    [xs,pY,0],[xi,pY,0],[xi,pY+.005,0]],.012,b.detail(5,3,2))
  b.tube('bail.wire','steel',wire,.0028,{color:P.wire,steps:b.detail(96,48,24),sides:b.detail(10,7,5),wear:.55,dirt:.1})
  grip(b,'bail.grip',[0,gy,0],.041,.0109,P)
  b.rig='fixed'
}

function coffeePot(b,plan,P) {
  const m=plan.measures,H=m.height,[hx,hy]=m.hinge,n=b.detail(56,32,16),shade=mottle(plan,'coffee')
  const cone=y=>m.base-(m.base-m.top-.0083)*(y-.022)/.158
  b.rig='fixed'
  const outer=footed(m.foot,[[m.base-.0025,.005],[m.base-.0002,.012],[m.base,.022],[cone(.06),.06],[cone(.1),.1],
    [cone(.14),.14],[cone(.18),.18],[m.top+.0045,.19],[m.top+.0015,.195],[m.top+.0002,H]])
  shell(b,'body',outer,{n,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:soot(.55),linerDirt:.35})
  hoop(b,'body.rim',m.top+.0006,H+.0001,.002,{n,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,8,[.012,H-.012],{})
  spout(b,'spout',outer,.05,[[.1,.064,0],[.11,.09,0],[.12,.125,0],[.131,.158,0],[.142,.185,0],[.152,.2,0]],m.spoutTip,.016,.0062,P,shade)
  // Strap handle rising to a three-knuckle hinge above the rim.
  const wr=y=>wallAt(outer,y).r+.0016
  const strap=bend([[hx,hy-.003,0],[hx+.0005,.19,0],[-wr(.172),.172,0],[-wr(.158),.158,0],[-.1,.15,0],[-.12,.128,0],
    [-.12,.085,0],[-.101,.058,0],[-wr(.056),.056,0],[-wr(.036),.036,0]],.01,b.detail(5,3,2))
  band(b,'handle.strap','enamel',strap,.018,.003,Z,{color:P.coat,shade,wear:x=>x<-.105?.9:.45,dirt:.15})
  riveted(b,'handle.rivet.top',outer,.165,-wallAt(outer,.165).r,.0026,1,.0034)
  riveted(b,'handle.rivet.foot',outer,.045,-wallAt(outer,.045).r,.0026,1,.0034)
  for (const s of signs) b.rod('hinge.knuckle.'+s,'enamel',[hx,hy,s*.0048],[hx,hy,s*.0095],.0032,
    {color:P.coat,n:b.detail(14,10,6),wear:.7})
  b.rod('hinge.pin','steel',[hx,hy,-.0106],[hx,hy,.0106],.0011,{color:P.steel,n:b.detail(8,6,4)})
  for (const s of signs) b.ball('hinge.head.'+s,'steel',[hx,hy,s*.0106],[.0019,.0011,.0019],{axis:Z,n:b.detail(10,8,6),color:P.steel})
  // Lid, tab and centre knuckle turn together about the pin.
  b.rig='lid'
  const Rr=m.top+.0006,Yb=H+.0022
  potLid(b,plan,'lid',{Rr,Yr:H,rt:.002,dh:.012,sd:.006,knob:.8},P)
  flat(b,'lid.tab','enamel',[[-.008,-.004],[.008,-.004],[.008,.0165],[-.008,.0165]],.0016,
    {origin:[-(Rr+.004-.007),Yb+.0042,0],u:Z,v:[-1,0,0]},{color:P.coat,shade,wear:.6,dirt:.1})
  rivet(b,'lid.tab.rivet',[-(Rr+.004-.0055),Yb+.0051,0],Y,.0019)
  b.rod('lid.knuckle','enamel',[hx,hy,-.0045],[hx,hy,.0045],.0032,{color:P.coat,n:b.detail(14,10,6),wear:.75})
  b.rig='fixed'
}

function teaPot(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,n=b.detail(56,32,16),shade=mottle(plan,'tea')
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.018,.0055],[R-.01,.013],[R-.0045,.024],[R-.001,.038],[R,.052],[R-.0015,.068],[R-.006,.083],
    [R-.014,.097],[R-.025,.108],[R-.036,.1155],[R-.0415,.118],[R-.0435,.12],[R-.0438,H]])
  shell(b,'body',outer,{n,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:(x,y)=>y<.01?.42:.1,linerDirt:.4})
  hoop(b,'body.rim',R-.0434,H+.0001,.0018,{n,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,7,[.012,.112],{})
  spout(b,'spout',outer,.05,[[.11,.062,0],[.12,.08,0],[.127,.1,0],[.135,.117,0],[.146,.127,0]],m.spoutTip,.016,.0065,P,shade)
  // Hollow tube handle, welded on with flattened blobs.
  const up=wallAt(outer,.098).r,lo=wallAt(outer,.032).r
  b.tube('handle','enamel',[[-(up-.001),.098,0],[-(up+.016),.106,0],[-.11,.108,0],[-.126,.098,0],[-.132,.075,0],
    [-.126,.05,0],[-.11,.034,0],[-.094,.029,0],[-(lo-.001),.032,0]],.0065,
    {steps:b.detail(48,24,12),sides:b.detail(12,8,5),color:P.coat,shade,wear:x=>x<-.12?.9:.4,dirt:.12})
  for (const [x,y] of [[-(up-.001),.098],[-(lo-.001),.032]]) b.ball('handle.weld.'+y,'enamel',[x,y,0],[.0042,.0088,.0088],
    {color:P.coat,n:b.detail(14,10,6),shade,wear:.35})
  b.rig='lid'
  potLid(b,plan,'lid',{Rr:R-.0434,Yr:H,rt:.0018,dh:.011,sd:.007,knob:1,knobStyle:'enamel'},P)
  b.rig='fixed'
}

function enamelBowl(b,plan,P) {
  const m=plan.measures,R=m.radius,H=m.height,n=b.detail(64,32,16),shade=mottle(plan,'bowl')
  b.rig='fixed'
  const outer=footed(m.foot,[[m.foot+.012,.004],[R-.04,.009],[R-.027,.018],[R-.016,.03],[R-.008,.045],[R-.0025,.06],
    [R-.0002,.074],[R+.0005,.083],[R+.001,H]])
  shell(b,'bowl',outer,{n,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:(x,y)=>y<.01?.45:.1})
  hoop(b,'bowl.rim',R+.0005,H+.0001,.0026,{n,color:P.rim})
  footWear(b,'bowl',m.foot)
  scatterChips(b,plan,'bowl.chip',outer,8,[.01,H-.004],{rimBias:true})
  // Hanging tab drawn out under the rim at the back.
  const ty=H-.0045,rw=wallAt(outer,ty).r-.0003,phi=.012/rw,c=rw+.011,outline=[]
  for (let i=0;i<=6;i++) {const p=phi-2*phi*i/6;outline.push([rw*Math.sin(p),rw*Math.cos(p)])}
  for (let i=0;i<=8;i++) {const f=Math.PI*i/8;outline.push([-.011*Math.cos(f),c+.011*Math.sin(f)])}
  flat(b,'tab','enamel',outline,.0014,{origin:[0,ty,0],u:X,v:[0,0,-1]},
    {holes:[circle(.0045,b.detail(14,10,8),0,c)],color:P.coat,shade,wear:.6,dirt:.12})
  b.ring('tab.eye','enamel',[0,ty,-c],.0047,.0008,{n:b.detail(14,10,8),sides:b.detail(6,4,4),color:P.rim,wear:.85})
}

function washBasin(b,plan,P) {
  const m=plan.measures,R=m.radius,Hf=m.height,wl=m.well,f=m.foot,n=b.detail(72,36,16),shade=mottle(plan,'basin')
  b.rig='fixed'
  const wall=footed(f,[[f+.013,.005],[f+.027,.012],[f+.041,.025],[f+.052,.042],[wl-.005,.06],[wl-.0015,.076],[wl,.087],[wl+.0015,Hf-.001]])
  shell(b,'well',wall,{n,coat:P.coat,liner:P.liner,shade,wear:(x,y)=>y<.004?.7:.22,dirt:(x,y)=>y<.012?.4:.14,linerDirt:.25})
  footWear(b,'well',f)
  scatterChips(b,plan,'well.chip',wall,8,[.01,Hf-.006],{})
  // Broad flange with a hanging hole, dished up towards the rolled edge.
  const lift=(x,y)=>.003*clamp((Math.hypot(x,y)-wl)/(R-wl))
  const holes=[circle(wl-.0002,n),circle(.006,b.detail(16,10,8),0,R-.0125)]
  for (const [id,col,dy] of [['flange.under',P.coat,-.00035],['flange.top',P.liner,.00035]]) flat(b,id,'enamel',circle(R-.0005,n),.0007,
    {origin:[0,Hf+dy,0],u:X,v:[0,0,-1]},{lift,holes,color:col,shade,wear:(x,y,z)=>Math.hypot(x,z)>R-.012?.75:.3,dirt:.15})
  b.ring('flange.crease','enamel',[0,Hf+.0004,0],wl+.0004,.0013,{n,sides:b.detail(8,6,4),color:P.liner,wear:.35})
  hoop(b,'flange.rim',R-.0002,Hf+.003,.0024,{n,color:P.rim})
  b.ring('flange.eye','enamel',[0,Hf+.0018,-(R-.0125)],.0062,.0009,{n:b.detail(16,10,8),sides:b.detail(6,4,4),color:P.rim,wear:.85})
  for (let i=0;i<b.detail(4,2,0);i++) {
    const q=tau*sample(plan.seed,'flange.chip',i),r=wl+.006+.018*sample(plan.seed,'flange.chip.r',i)
    chipAt(b,plan,'flange.chip.'+i,[r*Math.cos(q),Hf+.0007+lift(r,0),r*Math.sin(q)],Y,.0022)
  }
}

function butterDish(b,plan,P) {
  const m=plan.measures,hx=m.length/2-.035,hz=m.width/2-.035,n=b.detail(64,32,16),shade=mottle(plan,'butter')
  // Rounded oblong section: each profile radius offsets a fixed core rectangle.
  const sq=(d,y,a)=>{const c=Math.cos(a),s=Math.sin(a);return [(hx+d)*Math.sign(c)*Math.abs(c)**.5,y,(hz+d)*Math.sign(s)*Math.abs(s)**.5]}
  b.rig='fixed'
  const tray=[[-hz,.004],[.012,.004],[.0185,.0012],[.021,0],[.0245,.0014],[.027,.004],[.0285,.012],[.0295,.02],
    [.031,.0235],[.0355,.0245],[.0365,.026]]
  shell(b,'tray',tray,{n,ring:sq,coat:P.coat,liner:P.liner,shade,wear:(x,y)=>y>.022?.75:y<.003?.7:.2,dirt:.15,linerDirt:.25})
  hoop(b,'tray.rim',.036,.0263,.0018,{n,ring:sq,color:P.rim})
  b.tube('tray.foot.iron','steel',Array.from({length:n},(_,i)=>sq(.021,.0006,i*tau/n)),.0006,
    {closed:true,steps:n,sides:b.detail(8,8,4),color:0x34322e,wear:.9})
  b.rig='lid'
  const lo=.0254
  const under=[[-hz,.0735],[0,.0708],[.0195,.0628],[.0272,.0515],[.0305,.0352],[.031,lo+.0002],[.0326,lo]]
  const top=[[.0326,lo],[.0331,lo+.001],[.0324,.035],[.0287,.052],[.0205,.064],[0,.0725],[-hz,.0755]]
  revolve(b,'lid.under','enamel',under,{n,ring:sq,color:P.liner,wear:.25,dirt:.12})
  revolve(b,'lid.top','enamel',top,{n,ring:sq,color:P.coat,shade,wear:(x,y)=>y<.03?.8:.25,dirt:.1})
  hoop(b,'lid.edge',.0322,lo+.0012,.0011,{n,ring:sq,color:P.rim})
  revolve(b,'lid.knob','enamel',[[0,.0752],[.007,.0752],[.006,.0797],[.0105,.0837],[.0115,.0867],[.0095,.0897],[.005,.0907],[0,.091]],
    {n:b.detail(24,14,8),color:P.coat,shade,wear:.65})
  b.ring('lid.knob.rim','enamel',[0,.0867,0],.0112,.0008,{n:b.detail(24,14,8),sides:b.detail(6,5,4),color:P.rim,wear:.8})
  for (let i=0;i<b.detail(3,2,0);i++) {
    const q=tau*sample(plan.seed,'butter.chip',i),p=sq(.0318,.031,q),c=Math.cos(q),s=Math.sin(q)
    chipAt(b,plan,'lid.chip.'+i,p,[Math.sign(c)*Math.abs(c)**.5,.15,Math.sign(s)*Math.abs(s)**.5],.0018)
  }
  b.rig='fixed'
}

function lunchPail(b,plan,P) {
  const m=plan.measures,R=m.radius,ov=m.oval,H=m.height,pY=m.pivotY,rise=m.bailRise,n=b.detail(56,32,16)
  const shade=mottle(plan,'pail')
  b.rig='fixed'
  const outer=footed(m.foot,[[R-.006,.004],[R-.002,.009],[R-.0005,.018],[R,.03],[R,.098],[R-.0035,.104],[R-.0045,.108],
    [R-.0045,H-.002],[R-.004,H]])
  shell(b,'body',outer,{n,oval:ov,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:soot(.55),linerDirt:.3})
  hoop(b,'body.rim',R-.0042,H,.0018,{n,oval:ov,color:P.rim})
  footWear(b,'body',m.foot,{oval:ov})
  scatterChips(b,plan,'body.chip',outer,7,[.012,.096],{oval:ov})
  // Slip-over lid with a riveted wire lifting bridge.
  const under=[[0,.1305],[.05,.127],[R-.0065,.1222],[R-.0018,.1222],[R-.0018,.106],[R-.0005,.106]]
  const top=[[R-.0005,.106],[R-.0002,.11],[R-.0002,.1235],[R-.003,.127],[.055,.1325],[0,.1345]]
  revolve(b,'lid.under','enamel',under,{n,oval:ov,color:P.liner,wear:.25,dirt:.15})
  revolve(b,'lid.top','enamel',top,{n,oval:ov,color:P.coat,shade,wear:(x,y)=>y<.124?.7:.3,dirt:.12})
  hoop(b,'lid.edge',R-.0004,.1072,.0009,{n,oval:ov,color:P.rim})
  b.tube('lid.bridge','steel',[[-.022,.1335,0],[-.019,.141,0],[0,.1445,0],[.019,.141,0],[.022,.1335,0]],.0018,
    {steps:b.detail(16,10,6),sides:b.detail(8,6,4),color:P.wire,wear:.6})
  for (const s of signs) b.ball('lid.bridge.foot.'+s,'steel',[s*.022,.1337,0],[.0034,.0014,.0034],{n:b.detail(10,8,6),color:P.steel})
  for (const s of signs) {
    const ear=bend([[s*(R+.0013),.08,0],[s*(R+.0013),.092,0],[s*(R+.0058),.098,0],[s*(R+.0058),.112,0]],.004,b.detail(4,3,2))
    band(b,'ear.'+s,'enamel',ear,.014,.0016,Z,{color:P.coat,shade,wear:.5,dirt:.12})
    rivet(b,'ear.rivet.'+s,[s*(R+.0028),.086,0],[s,0,0],.0022)
    rivet(b,'ear.peen.'+s,[s*(R-SHEET-.0001),.086,0],[-s,0,0],.0019)
    b.ring('ear.washer.'+s,'steel',[s*(R+.0071),pY,0],.0032,.0006,{axis:X,n:b.detail(14,10,6),sides:4,color:P.steel,wear:.6})
  }
  b.rig='bail'
  const xs=R+.0105,xi=R+.002,gy=pY+rise
  const wire=bend([[-xi,pY-.004,0],[-xi,pY,0],[-xs,pY,0],[-xs,pY+.065,0],[-.046,gy,0],[.046,gy,0],[xs,pY+.065,0],
    [xs,pY,0],[xi,pY,0],[xi,pY-.004,0]],.011,b.detail(5,3,2))
  b.tube('bail.wire','steel',wire,.0026,{color:P.wire,steps:b.detail(96,48,24),sides:b.detail(10,7,5),wear:.55,dirt:.1})
  grip(b,'bail.grip',[0,gy,0],.04,.009,P)
  b.rig='fixed'
}

function ladle(b,plan,P) {
  const m=plan.measures,R=m.bowlRadius,rest=ladleRest(m),beta=rest.beta,n=b.detail(48,28,16),shade=mottle(plan,'ladle')
  b.rig='fixed'
  // The profile carries the exact polar angle that touches the table.
  const psis=[0,.25,.5,.75,1,1.2,1.35,1.48,Math.PI/2].filter(p=>Math.abs(p-beta)>.04)
  psis.push(beta)
  psis.sort((p,q)=>p-q)
  const outer=[...psis.map(p=>[R*Math.sin(p),-R*Math.cos(p)]),[R+.0006,.002]]
  const placed={rot:[beta,0,0],at:[0,R,0]}
  shell(b,'bowl',outer,{n,...placed,coat:P.coat,liner:P.liner,shade,wear:(x,y)=>y<.003?.75:.3,dirt:.15})
  b.ring('bowl.rim','enamel',rest.place([0,.0022,0]),R,.002,{rot:[beta,0,0],n,sides:b.detail(8,8,4),color:P.rim,wear:.82})
  for (let i=0;i<b.detail(4,2,0);i++) {
    const q=Math.PI*(.2+1.6*sample(plan.seed,'ladle.chip',i))+Math.PI/2
    const nb=[Math.cos(q),.1,Math.sin(q)]
    chipAt(b,plan,'bowl.chip.'+i,rest.place([R*Math.cos(q),-.004,R*Math.sin(q)]),rest.dir(nb),.0018)
  }
  const world=rest.pts.map(rest.place)
  band(b,'handle','enamel',world,u=>u<.2?.018:.018-.006*Math.min(1,(u-.2)/.5),.0022,X,{color:P.coat,shade,dirt:.12,
    wear:(x,y,z)=>z>rest.grip[2]-.03?.8:.4})
  for (const psi of [1.46,1.53]) {
    const nb=[0,-Math.cos(psi),Math.sin(psi)]
    rivet(b,'handle.rivet.'+psi,rest.place(mul(nb,R+.0026)),rest.dir(nb),.0022)
    rivet(b,'handle.peen.'+psi,rest.place(mul(nb,R-SHEET-.0001)),rest.dir(mul(nb,-1)),.0019)
  }
}

function measuringJug(b,plan,P) {
  const m=plan.measures,H=m.height,n=b.detail(56,32,16),shade=mottle(plan,'jug')
  const wall=y=>m.radius+(m.top-m.radius)*y/H
  const beak=(r,y,a)=>{const w=clamp((y-(H-.035))/.035)**2*Math.max(0,Math.cos(a))**14;return [r+m.spout*w,y+.005*w]}
  b.rig='fixed'
  const outer=footed(m.foot,[[wall(0)-.004,.004],[wall(.008)-.0015,.008],[wall(.014)-.0004,.014],[wall(.02),.02],
    [wall(.152),.152],[wall(.156)+.0003,.156],[wall(H)+.0008,H]])
  shell(b,'body',outer,{n,deform:beak,coat:P.coat,liner:P.liner,shade,wear:rimWear(H),dirt:(x,y)=>y<.01?.4:.1,linerDirt:.28})
  hoop(b,'body.rim',wall(H)+.0004,H+.0001,.0022,{n,deform:beak,color:P.rim})
  footWear(b,'body',m.foot)
  scatterChips(b,plan,'body.chip',outer,6,[.012,H-.036],{})
  const [br,by]=beak(wall(H)+.0008,H-.004,0)
  chipAt(b,plan,'beak.chip',[br,by,0],[.8,.6,0],.0024)
  // Fired-on graduation in quarter litres facing the user, with a spine.
  const marks=jugMarks(m),k=b.detail(8,5,3),edge=Math.PI/2+.17
  marks.forEach((y,i)=>{
    const half=i%2?.17:.09,r=wall(y)+.0006,pts=[]
    for (let j=0;j<=k;j++) {const q=Math.PI/2-.17+(half+.17)*j/k;pts.push([r*Math.cos(q),y,r*Math.sin(q)])}
    b.tube('scale.mark.'+i,'enamel',pts,.0007,{steps:2*k,sides:b.detail(6,4,4),color:P.mark,wear:.3})
  })
  const ya=marks[0]-.004,yb=marks[3]+.002
  b.rod('scale.spine','enamel',[(wall(ya)+.0006)*Math.cos(edge-.34),ya,(wall(ya)+.0006)*Math.sin(edge-.34)],
    [(wall(yb)+.0006)*Math.cos(edge-.34),yb,(wall(yb)+.0006)*Math.sin(edge-.34)],.0007,{color:P.mark,n:b.detail(6,4,4)})
  // D strap handle riveted top and bottom.
  const wr=y=>wall(y)+.0015
  const strap=bend([[-wr(.132),.132,0],[-wr(.15),.15,0],[-.082,.152,0],[-.094,.13,0],[-.094,.07,0],[-.08,.048,0],
    [-wr(.046),.046,0],[-wr(.034),.034,0]],.011,b.detail(5,3,2))
  band(b,'handle.strap','enamel',strap,.016,.0028,Z,{color:P.coat,shade,wear:x=>x<-.088?.9:.45,dirt:.14})
  for (const y of [.141,.04]) riveted(b,'handle.rivet.'+y,outer,y,-wallAt(outer,y).r,.0025,1,.0033)
}

const emitters={enamelPot,saucepan,fryingPan,milkPot,colander,kettle,coffeePot,teaPot,enamelBowl,washBasin,
  butterDish,lunchPail,ladle,measuringJug}

export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown enamel object '+plan.kind)
  make(b,plan,palette(plan))
}
