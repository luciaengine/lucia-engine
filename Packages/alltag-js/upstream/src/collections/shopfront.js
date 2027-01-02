import { signs, paintOf } from '../geometry.js'
import { TAU, mix, path, rnd } from '../skin.js'
import { crafted, beam, block, turned, tone, sheet, oak, iron } from '../craft.js'
import { crestAt } from './shopfront-plans.js'

const {sin,cos,PI}=Math,brass=0xb58f4a,black=0x1c1d1c,cream=0xf0e9d6
const wraps=[0xe9e2cc,0xd9cba6,0xefe9da],bands=[0x9b3b2c,0x2f5470,0x3e6b4a,0xb4842e]
/** Square ring around the turning axis: rims, tyres, bands. */
const hoop=(r0,r1,z)=>[[r0,-z],[r1,-z],[r1,z],[r0,z],[r0,-z]]
/** Round ring in the plane of a wheel, whose axle runs along X. */
const ring=([x,y,z],r,n)=>path(n,t=>[x,y+r*cos(TAU*t),z+r*sin(TAU*t)])

const emitters={
  signBoard(w,b,m) {
    const paint=paintOf(w.plan),X=m.width/2-.022,n=m.crest?w.detail(40,20,8):1
    const top=u=>crestAt(m,u)-.022,across=t=>mix(2*t-1,sin((t-.5)*PI),m.arch) // closer steps where an arch springs
    for (const [id,z,reverse] of [['face',.034,false],['back',.010,true]]) w.skin(id,'paint',paint,n,w.detail(8,4,1),(u,v)=>{
      const c=across(u),x=c*X,y=mix(.022,top(c),v)
      return [x,y,z,x/.28,y/.28,.97+.03*sin(x*31+y*7)]
    },{reverse,wear:(x,y)=>.12+.5*Math.exp(-Math.max(0,y)/.05)})
    // Neighbours beside each corner keep the full width of the moulding up to the turn.
    const k=.02,low=.022,rise=top(1)
    const outline=[[-X+k,low],[X-k,low],[X,low],[X,low+k],[X,rise-k],...path(n,t=>[-X*across(t),top(across(t))]),[-X,rise-k],[-X,low+k],[-X,low],[-X+k,low]].map(([x,y])=>[x,y,.026])
    w.sweep('frame','paint',0x3a2a1f,outline,[.014,.022],{normal:[0,0,1],closed:true,n:w.detail(12,8,4),wear:.35})
    if (w.lod!=='far') w.sweep('line','brass',0xc79a45,[[-X+.03,.042,.0345],[X-.03,.042,.0345],...path(n,t=>[-across(t)*(X-.03),top(across(t))-.03,.0345]),[-X+.03,.042,.0345]],[.0035,.0012],{normal:[1,0,0],closed:true,n:4})
    for (const s of signs) beam(w,'batten.'+s,[s*X*.6,.03,.005],[s*X*.6,m.height-m.crest-.03,.005],[.05,.010],{side:[1,0,0],color:tone(w,s+4,oak),rough:0})
  },
  enamelSign(w,b,m) {
    const X=m.width/2,H=m.height,cut=.02,n=w.detail(20,12,4)
    // Pressed plate: a flat field, a soft shoulder and an edge turned to the wall.
    const ringAt=(d,k)=>{
      const x=X-d,y=H/2-d,c=Math.max(0,Math.min(Math.max(.002,cut-d*.6),x,y)),a=k*TAU+PI/4,q=1/Math.max(Math.abs(cos(a)),Math.abs(sin(a)))
      const X1=Math.max(-x+c,Math.min(x-c,q*cos(a)*x)),Y1=Math.max(-y+c,Math.min(y-c,q*sin(a)*y))
      const dx=q*cos(a)*x-X1,dy=q*sin(a)*y-Y1,l=Math.hypot(dx,dy)
      return l>1e-6?[X1+dx/l*Math.min(l,c),H/2+Y1+dy/l*Math.min(l,c)]:[X1,H/2+Y1]
    }
    const steps=[[0,.002],[0,.010],[.004,.0135],[.012,.0155],[.022,.016],[Math.min(X,H/2),.016]]
    w.skin('plate','enamel',cream,n*4,steps.length-1,(u,v,i,j)=>{
      const [d,z]=steps[j],[x,y]=ringAt(d,u)
      return [x,y,z,x/.28,y/.28,1]
    },{seam:true,wear:(x,y)=>.05+.7*Math.exp(-(Math.min(X-Math.abs(x),H/2-Math.abs(y-H/2)))/.012)})
    for (const i of signs) for (const j of signs) turned(w,'screw.'+i+'.'+j,'brass',brass,[[.0065,.014],[.0065,.018],[.003,.021],[0,.021]],{at:[i*(X-.022),H/2+j*(H/2-.022),0],axis:'z',n:w.detail(12,8,6)})
  },
  noticeCase(w,b,m) {
    const X=m.width/2,H=m.height,D=m.depth,f=.045,c=tone(w,3,oak)
    for (const s of signs) beam(w,'side.'+s,[s*(X-.011),0,D/2],[s*(X-.011),H,D/2],[.022,D],{side:[1,0,0],color:c,key:s+2,rough:0})
    for (const [id,y] of [['sill',.011],['head',H-.011]]) beam(w,id,[-X+.022,y,D/2],[X-.022,y,D/2],[.022,D],{side:[0,1,0],color:c,key:7,rough:0})
    sheet(w,'baize','#3e5a45',w.detail(8,4,1),w.detail(8,4,1),(u,v)=>[mix(-X+.02,X-.02,u),mix(.02,H-.02,v),.012],{size:[m.width,H]})
    // Pinned sheets of mixed size, slightly askew, corners lifting a little.
    const cols=Math.max(2,Math.round(m.width/.2)),rows=Math.max(2,Math.round(H/.27)),W=(2*X-.13)/cols,T=(H-.13)/rows
    for (let i=0;i<cols*rows;i++) {
      const r=k=>rnd(w.seed,i*7+k),cx=-X+.065+W*(i%cols+.5),cy=.065+T*(Math.floor(i/cols)+.5),a=(r(1)-.5)*.09
      const p=W*mix(.36,.46,r(2)),q=T*mix(.36,.46,r(3)),paper=[0xf3ecd8,0xe8dfc4,0xf6f2e6,0xdfc9a4][Math.floor(r(4)*4)]
      const put=(x,y,z)=>[cx+x*cos(a)-y*sin(a),cy+x*sin(a)+y*cos(a),z]
      sheet(w,'sheet.'+i,paper,w.detail(6,3,1),w.detail(8,4,1),(u,v)=>put(mix(-p,p,u),mix(-q,q,v),.0145+.004*(1-v)**3*(2*u-1)**2),{name:'paper',size:[2*p,2*q],wear:.05,dirt:.05})
      if (w.lod==='far') continue
      const lines=w.lod==='near'?Math.floor(q*2/.017)-1:3
      for (let k=0;k<lines;k++) {
        const y=q-(k+1.2)*2*q/(lines+1),x1=p*mix(.35,.82,rnd(w.seed,i*31+k)),h=k?.0016:.005
        b.box('print.'+i+'.'+k,'paint',put((x1-p*.82)/2,y,.0168),[x1+p*.82,h,.0006],{color:0x34302a,rot:[0,0,a],radius:0})
      }
      turned(w,'pin.'+i,'brass',brass,[[.0035,0],[.003,.003],[0,.004]],{at:put(0,q-.008,.0155),axis:'z',n:w.detail(10,6,5)})
    }
    w.rig='door'
    const z=D+.001
    for (const s of signs) beam(w,'stile.'+s,[s*(X-f/2),.002,z],[s*(X-f/2),H-.002,z],[f,.018],{side:[1,0,0],color:c,key:s+12,cut:.004,rough:0})
    for (const [id,y] of [['rail.low',f/2+.002],['rail.top',H-f/2-.002]]) beam(w,id,[-X+f,y,z],[X-f,y,z],[f,.018],{side:[0,1,0],color:c,key:15,cut:.004,rough:0})
    b.box('pane','window',[0,H/2,z],[2*(X-f)+.01,H-2*f+.01,.003],{rig:'door',radius:0})
    turned(w,'lock','brass',brass,[[.012,.009],[.012,.012],[.005,.012],[.005,.011],[0,.011]],{at:[X-f/2,H/2,z],axis:'z',n:w.detail(18,12,8)})
    w.rig='fixed'
  },
  bellPull(w,b,m) {
    const o={color:brass,wear:.35},n=w.detail(22,14,8)
    b.box('plate','brass',[0,.075,.004],[.21,.15,.008],{...o,radius:.003})
    b.box('plate.edge','brass',[0,.075,.0085],[.192,.132,.003],{...o,radius:.001})
    for (const i of [-1,0,1]) {
      const x=i*m.pitch
      b.box('tag.'+i,'enamel',[x,.112,.0108],[.048,.022,.003],{color:cream,radius:.001})
      if (w.lod==='near') for (const k of [-1,1]) b.box('name.'+i+'.'+k,'paint',[x-.004*(k>0),.112+k*.004,.0125],[.034-.006*(k>0),.0018,.0006],{color:black,radius:0})
      turned(w,'rose.'+i,'brass',brass,[[.021,.009],[.020,.014],[.012,.016],[.008,.018],[0,.018]],{at:[x,.045,0],axis:'z',n})
      w.rig=i?'fixed':'knob'
      turned(w,'knob.'+i,'brass',brass,[[.0045,.004],[.0045,.030],[.008,.034],[.0155,.041],[.017,.048],[.0145,.056],[.007,.061],[0,.062]],{at:[x,.045,0],axis:'z',crisp:false,n,wear:.6})
      w.rig='fixed'
    }
    for (const i of signs) for (const j of signs) turned(w,'screw.'+i+'.'+j,'brass',0x8d713c,[[.004,.008],[.004,.0105],[0,.0112]],{at:[i*.097,.075+j*.066,0],axis:'z',n:w.detail(10,6,5)})
  },
  bootScraper(w,b,m) {
    const [L,h]=m.blade,rust=(x,y)=>.3+.5*Math.exp(-Math.max(0,y)/.05)
    beam(w,'blade',[-L/2,m.top-h/2,0],[L/2,m.top-h/2,0],[h,.007],{side:[0,1,0],name:'steel',color:iron,cut:.002,rough:0,wear:.8})
    for (const s of signs) {
      const x=s*L/2
      w.sweep('post.'+s,'steel',iron,[[x,0,0],[x,.09,0],[x,.185,0]],[.012,.009],{normal:[1,0,0],n:w.detail(10,6,4),dirt:rust})
      turned(w,'knob.'+s,'steel',iron,[[.010,.18],[.017,.19],[.021,.206],[.017,.222],[.006,.232],[0,.235]],{at:[x,0,0],crisp:false,n:w.detail(18,12,8),wear:.5})
      turned(w,'foot.'+s,'steel',iron,[[.024,0],[.024,.008],[.014,.018],[.012,.022]],{at:[x,0,0],n:w.detail(18,12,8),dirt:rust})
      // Volute that braces the post on the outside.
      w.sweep('scroll.'+s,'steel',iron,path(w.detail(36,20,10),t=>{
        const a=mix(-PI/2,PI*1.9,t),r=mix(.033,.009,t)
        return [x+s*(.030+r*cos(a)),.062+(t<.02?-.0:0)+r*sin(a)*1.5,0]
      }),[.005,.008],{normal:[0,0,1],n:w.detail(8,6,4),wear:.4})
    }
  },
  roadsterBicycle(w,b,m) {
    const paint=w.plan.style.finish==='ivory'?paintOf(w.plan):black,R=m.radius,[cx,cy,cz]=m.crank,low=m.headLow,top=m.headTop
    const n=w.detail(14,8,5),rear=[0,R,m.rear],front=[0,R,m.front],nickel=0xb9b8ae,seat=[0,.80,-.185]
    const tube=(id,points,r,o={})=>w.sweep(id,'paint',paint,points,r,{n,wear:.18,dirt:.12,...o})
    const chrome=(id,points,r,o={})=>w.sweep(id,'steel',nickel,points,r,{n:w.detail(10,7,5),wear:.2,...o})
    tube('head',[low,top],.0175)
    tube('tube.top',[seat,[0,top[1]-.03,top[2]+.008]],.0135)
    tube('tube.down',[m.crank,[0,low[1]+.03,low[2]-.008]],.0145)
    tube('tube.seat',[m.crank,[0,.835,-.196]],.0145)
    for (const s of signs) {
      tube('stay.seat.'+s,[[s*.016,.785,-.186],[s*.048,.60,-.285],[s*.052,R+.012,m.rear]],.008)
      tube('stay.chain.'+s,[[s*.022,cy,cz-.03],[s*.045,cy+.02,-.16],[s*.052,R-.004,m.rear]],.009)
      block(w,'dropout.'+s,'paint',paint,[[R-.022,.003,.016,s*.052,m.rear],[R+.024,.003,.016,s*.052,m.rear]],{cut:.002})
    }
    const wheel=(rig,[x,y,z],hub)=>{
      w.rig=rig
      const round=w.detail(72,40,18)
      w.sweep(rig+'.tyre','rubber',0x2b2a28,ring([x,y,z],R-.0175,round),.0175,{closed:true,normal:[1,0,0],n:w.detail(12,8,5),dirt:.55,wear:.2})
      turned(w,rig+'.rim','steel',nickel,[[R-.046,-.011],[R-.033,-.015],[R-.029,-.013],[R-.029,.013],[R-.033,.015],[R-.046,.011],[R-.046,-.011]],{at:[x,y,z],axis:'x',n:round,wear:.3})
      turned(w,rig+'.hub','steel',nickel,[[0,-.05],[.006,-.05],[.006,-.036],[hub,-.034],[hub,-.030],[.013,-.027],[.013,.027],[hub,.030],[hub,.034],[.006,.036],[.006,.05],[0,.05]],{at:[x,y,z],axis:'x',n:w.detail(20,14,8)})
      const count=w.detail(36,36,18)
      for (let i=0;i<count;i++) {
        // Tangential spokes cross their neighbours and lead to alternate flanges.
        const a=i*TAU/count,lead=(i%4<2?1:-1)*.62,s=i%2?1:-1,r=R-.044
        const p=[x+s*.031,y+(hub-.003)*cos(a+lead),z+(hub-.003)*sin(a+lead)],q=[x+s*.002,y+r*cos(a),z+r*sin(a)]
        w.sweep(rig+'.spoke.'+i,'steel',nickel,[p,q],.0011,{n:w.detail(4,3,3),cap:false})
      }
      w.rig='fixed'
    }
    wheel('rear',rear,.024)
    wheel('front',front,.017)
    const guard=(id,[x,y,z],a0,a1)=>{
      const N=w.detail(36,20,8),r=R+.016
      w.skin(id,'paint',paint,w.detail(8,5,3),N,(u,v)=>{
        const a=mix(a0,a1,v),k=(u-.5)*2,d=r-.013*k*k
        return [x+.027*k,y+d*cos(a),z+d*sin(a),u*.2,v*4,1]
      },{reverse:true,wear:.15,dirt:.3})
      w.skin(id+'.under','paint',paint,w.detail(8,5,3),N,(u,v)=>{
        const a=mix(a0,a1,v),k=(u-.5)*2,d=r-.0015-.013*k*k
        return [x+.027*k,y+d*cos(a),z+d*sin(a),u*.2,v*4,.6]
      },{dirt:.6})
      const e=a=>[y+(r-.013)*cos(a),z+(r-.013)*sin(a)]
      for (const s of signs) { const [Y,Z]=e(mix(a0,a1,id==='guard.rear'?.12:.88)); chrome(id+'.stay.'+s,[[x+s*.05,y,z],[x+s*.027,Y,Z]],.0024,{n:4}) }
    }
    guard('guard.rear',rear,-2.0,.75)
    // Chainwheel, chain, sprocket and cranks on the rider's right.
    const X0=-.048,gear=.092,cog=gear/m.gear
    w.rig='crank'
    turned(w,'chainwheel','steel',nickel,hoop(gear-.012,gear,.0016),{at:[X0,cy,cz],axis:'x',n:w.detail(48,28,14)})
    for (let i=0;i<5;i++) { const a=i*TAU/5; beam(w,'spider.'+i,[X0,cy,cz],[X0,cy+(gear-.008)*cos(a),cz+(gear-.008)*sin(a)],[.012,.003],{side:[0,-sin(a),cos(a)],name:'steel',color:nickel,cut:.001,rough:0}) }
    turned(w,'axle','steel',nickel,[[0,-.085],[.008,-.085],[.008,.085],[0,.085]],{at:m.crank,axis:'x',n:w.detail(14,10,6)})
    for (const s of signs) beam(w,'crank.arm.'+s,[s*.076,cy,cz-s*.012],[s*.085,cy,cz+s*.176],[.016,.010],{side:[0,1,0],name:'steel',color:nickel,cut:.003,rough:0,taper:.8})
    for (const s of signs) {
      w.rig='pedal.'+s
      const z=cz+s*.17
      b.rod('pedal.pin.'+s,'steel',[s*.09,cy,z],[s*.175,cy,z],.0045,{rig:w.rig,color:nickel})
      for (const k of signs) b.box('pedal.block.'+s+'.'+k,'rubber',[s*.135,cy,z+k*.026],[.075,.018,.020],{rig:w.rig,radius:.004})
      for (const k of signs) b.box('pedal.end.'+s+'.'+k,'steel',[s*(.135+k*.040),cy,z],[.003,.014,.066],{rig:w.rig,color:nickel})
    }
    w.rig='fixed'
    turned(w,'bracket','paint',paint,[[0,-.036],[.021,-.036],[.021,.036],[0,.036]],{at:m.crank,axis:'x',n:w.detail(20,12,8)})
    const dz=m.rear-cz,dy=R-cy,D=Math.hypot(dz,dy),tilt=Math.atan2(dy,dz),open=Math.asin((gear-cog)/D)
    const links=[]
    for (const [r,Y,Z,a0,a1] of [[gear,cy,cz,tilt+PI/2+open,tilt-PI/2-open+TAU],[cog,R,m.rear,tilt-PI/2-open,tilt+PI/2+open]]) for (let i=0;i<=8;i++) {
      const a=mix(a0,a1,i/8); links.push([X0,Y+r*sin(a),Z+r*cos(a)])
    }
    w.sweep('chain','steel',0x55524a,[...links,links[0]],[.0045,.0035],{closed:true,normal:[1,0,0],n:w.detail(6,4,4),light:t=>w.lod==='near'?.8+.25*Math.sign(sin(t*TAU*56)):1})
    turned(w,'sprocket','steel',nickel,hoop(.012,cog,.0016),{at:[X0,R,m.rear],axis:'x',n:w.detail(24,14,8)})
    // Sprung leather saddle, tool bag below.
    const [,sy,sz]=m.saddle,leather=0x5a3a24
    w.skin('saddle','cloth',leather,w.detail(20,12,7),w.detail(18,10,5),(u,v)=>{
      const k=(u-.5)*2,wide=mix(.105,.022,Math.min(1,v*1.25)**.8)*(v<.08?.75+.25*v/.08:1),z=sz-.12+.27*v
      return [wide*sin(k*1.45)/sin(1.45),sy-.048*k*k*(1-.35*v)-.010*sin(PI*v)-.004,z,u*.5,v,1-.12*k*k]
    },{reverse:true,wear:.4,own:0})
    w.skin('saddle.under','cloth',0x3a271a,w.detail(20,12,7),w.detail(18,10,5),(u,v)=>{
      const k=(u-.5)*2,wide=mix(.105,.022,Math.min(1,v*1.25)**.8)*(v<.08?.75+.25*v/.08:1),z=sz-.12+.27*v
      return [wide*sin(k*1.45)/sin(1.45),sy-.004-.048*k*k*(1-.35*v)-.010*sin(PI*v)-.004,z,u*.5,v,.7]
    })
    for (const s of signs) {
      chrome('rail.'+s,[[s*.012,sy-.022,sz+.13],[s*.022,sy-.055,sz+.03],[s*.03,sy-.058,sz-.04],[s*.045,sy-.03,sz-.10]],.0035)
      const coil=w.detail(48,24,8)
      chrome('spring.'+s,path(coil,t=>[s*.052+.013*cos(t*TAU*4),mix(sy-.085,sy-.022,t),sz-.088+.013*sin(t*TAU*4)]),.0026,{n:w.detail(6,4,3)})
      chrome('yoke.'+s,[[s*.052,sy-.087,sz-.088],[s*.02,sy-.082,sz-.04],[0,sy-.075,sz+.0]],.004)
    }
    chrome('seatpost',[[0,.82,-.191],[0,sy-.05,sz+.002]],.0115)
    block(w,'bag','cloth',leather,[[sy-.165,.055,.026,0,sz-.125],[sy-.105,.062,.032,0,sz-.125],[sy-.092,.055,.027,0,sz-.125]],{cut:.012,wear:.35})
    // Everything on the fork turns with the bars.
    w.rig='steer'
    const crown=[0,low[1]-.022,low[2]+.007]
    block(w,'crown','steel',nickel,[[crown[1]-.012,.040,.014,0,crown[2]],[crown[1]+.010,.034,.013,0,crown[2]]],{cut:.005})
    for (const s of signs) tube('fork.'+s,[[s*.034,crown[1],crown[2]],[s*.044,.54,.478],[s*.050,.42,.535],[s*.052,R+.02,.60],[s*.052,R,m.front]],t=>mix(.0115,.007,t))
    guard('guard.front',front,-1.05,1.75)
    chrome('stem',[[0,top[1]-.02,top[2]+.006],[0,.965,.345]],.011)
    chrome('bars',path(w.detail(30,18,9),t=>{const k=(t-.5)*2,a=Math.abs(k); return [k*.275*(1-.06*a**6),.985+.018*sin(PI*Math.min(1,a*1.4)),.345+.040*sin(PI*Math.min(1,a*1.6))*(1-a)-(a>.45?.19*((a-.45)/.55)**1.25:0)]}),.011)
    for (const s of signs) {
      w.sweep('grip.'+s,'rubber',0x3a2d22,[[s*.262,.992,.238],[s*.2605,.988,.205],[s*.2585,.985,.148]],[.0165,.0155],{n:w.detail(12,8,5)})
      chrome('lever.'+s,[[s*.225,.965,.275],[s*.236,.955,.232],[s*.232,.957,.175]],.004)
    }
    chrome('brake.cross',[[-.225,.965,.275],[0,.955,.372],[.225,.965,.275]],.004)
    chrome('brake.rod',[[0,.955,.372],[0,.80,.425],[0,.715,.452]],.0032)
    // Oil lamp on its bracket, bell beside it.
    const L=[0,.875,.475]
    chrome('lamp.bracket',[[0,.86,.38],[0,.85,.44],[0,.835,.475]],[.010,.004],{normal:[1,0,0]})
    turned(w,'lamp','steel',nickel,[[0,-.035],[.034,-.032],[.038,.02],[.046,.045],[.050,.050],[.044,.050],[.012,.012],[0,.010]],{at:L,axis:'z',n:w.detail(26,16,9)})
    turned(w,'lamp.glass','window',0xe8e4d4,[[.045,.046],[.030,.052],[0,.055]],{at:L,axis:'z',crisp:false,n:w.detail(26,16,9)})
    turned(w,'lamp.chimney','steel',nickel,[[.016,.030],[.016,.050],[.022,.054],[.010,.066],[0,.067]],{at:L,n:w.detail(16,10,7)})
    turned(w,'bell','steel',nickel,[[.025,0],[.024,.008],[.017,.017],[.006,.021],[0,.022]],{at:[.09,1.012,.372],crisp:false,n:w.detail(20,12,8)})
    w.rig='fixed'
  },
  cartonPyramid(w,b,m) {
    const [W,H,D]=m.carton,label=bands[Math.floor(rnd(w.seed,3)*bands.length)]
    for (let j=0;j<m.rows;j++) for (let i=0;i<m.rows-j;i++) {
      const k=j*20+i,x=(i-(m.rows-j-1)/2)*(W+.004)+(rnd(w.seed,k)-.5)*.002,z=(rnd(w.seed,k+500)-.5)*.007,paper=tone(w,k+9,wraps)
      block(w,'carton.'+k,'paper',paper,[[j*H,W/2,D/2,x,z],[(j+1)*H-.0008,W/2,D/2,x,z]],{cut:.0015,wear:.04,dirt:0})
      if (w.lod==='far') continue
      const face=z+D/2
      b.box('band.'+k,'paper',[x,(j+.5)*H,face+.0004],[W-.006,H*.46,.0008],{color:label,radius:0,dirt:0})
      b.box('field.'+k,'paper',[x,(j+.5)*H,face+.0009],[W*.56,H*.30,.0008],{color:cream,radius:0,dirt:0})
      if (w.lod==='near') for (const [q,l] of [[.055,.40],[-.055,.28]]) b.box('print.'+k+'.'+q,'paint',[x,(j+.5+q)*H,face+.0014],[W*l,H*.045,.0004],{color:black,radius:0})
    }
  },
  sugarLoaves(w,b,m) {
    const {height:H,radius:R}=m,blue=[0x3d5a86,0x47658f]
    for (let i=0;i<3;i++) {
      const at=[(i-1)*m.pitch,0,i===1?.04:-.04],n=w.detail(36,20,10),neck=.80
      const r=t=>R*(1-.62*t**1.35)
      turned(w,'loaf.'+i,'clay',0xf6f3ea,path(w.detail(8,5,3),t=>{const v=mix(neck-.03,1,t);return [t===1?0:r(v)*Math.sqrt(1-Math.max(0,t-.35)**2/.4225)*.96,v*H]}),{at,crisp:false,n,wear:0,dirt:0})
      // The wrapper is folded in pleats and gathered below the tip.
      w.skin('paper.'+i,'paper',tone(w,i+3,blue),w.detail(72,36,14),w.detail(14,8,3),(u,v)=>{
        const y=v*neck,a=u*TAU,p=Math.abs(sin(a*9+v*2.4))*.0035*v+.004*sin(a*5+i)*v**6,k=r(y)+.0015+p
        return [at[0]+k*sin(a),y*H+(v>.95?.008*sin(a*7+i):0),at[2]+k*cos(a),u*2,v,.86+.16*Math.abs(sin(a*9+v*2.4))]
      },{seam:true,dirt:.05,wear:.05})
      b.box('label.'+i,'paper',[at[0],H*.27,at[2]+r(.27)+.0042],[.062,.052,.001],{color:cream,rot:[-.17,0,0],radius:0})
      w.sweep('twine.'+i,'cloth',0xb9a57e,path(w.detail(28,16,8),t=>{const a=t*TAU,k=r(.62)+.0045;return [at[0]+k*sin(a),H*(.62+.006*sin(a*2)),at[2]+k*cos(a)]}),.0016,{closed:true,n:w.detail(6,4,3)})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
