import { Matrix4 } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, rnd, path, noise, softClamp } from '../skin.js'
import { quads } from '../still.js'
import { crafted, outdoor, beam, block, pole, cord, wisp, turned, wheel, sheet, tone, oak, pine, iron, linen, wobble } from '../craft.js'
import { cansOf } from './streettrade-plans.js'

const {sin,cos,abs}=Math,brass=0xb58f4a
const dyes=[0x7d3a30,0xc9b98f,0x3f5a6b,0xb8863b,0x5f6d4c]
// Folded cloth: the turned fold faces +Z, loose edges show at the back and sides.
function folded(w,id,y,h,[x,z],color,key) {
  const layers=6,q=.42
  w.skin(id,'cloth',color,w.detail(32,22,14),w.detail(16,10,6),(u,v)=>{
    const a=u*TAU,c=cos(a),s=sin(a),X=(2*v-1),Z=Math.sign(c)*abs(c)**q,Y=Math.sign(s)*abs(s)**.75
    const k=1-.03*X**8,d=.004*wobble(w.seed,key,v,2),sag=.004*sin(v*Math.PI)*Y
    return [X*(x+.003*wobble(w.seed,key+9,u,2)),Math.max(0,y+h/2+Y*h/2*k+(Y>0?sag:0)),(z+d)*Z*k,v*2*x/.28,u*1.6,
      .94+.06*sin(v*31+key)-(c<-.2?.16*Math.max(0,sin(Y*layers*Math.PI)):0)]
  },{seam:true,reverse:true})
  for (const e of signs) w.skin(id+'.side.'+e,'cloth',color,w.detail(32,22,14),w.detail(8,4,2),(u,v)=>{
    const a=u*TAU,c=cos(a),s=sin(a),Z=Math.sign(c)*abs(c)**q*v*.97,Y=Math.sign(s)*abs(s)**.75*v*.97
    return [e*(x+.003*wobble(w.seed,key+9,u,2)*v),Math.max(0,y+h/2+Y*h/2),z*Z,Z*z/.28,Y*h/.28,.80+.20*cos(Y*layers*Math.PI)]
  },{centre:true,seam:true,reverse:e<0})
}
const emitters={
  ladderWagon(w,b,m) {
    const [zr,zf]=m.axles,[bw,bl]=m.bed,F=m.floor,team=m.bar>=3
    for (const [rig,R] of [['rear',m.rear],['front',m.front]]) {
      w.rig=rig
      for (const s of signs) wheel(w,rig+'.wheel.'+s,[s*m.track,0,0],R,{spokes:rig==='rear'?12:10,key:R*100+s,hub:.12})
      w.rig=rig==='rear'?'fixed':'steer'
      const z=rig==='rear'?zr:zf
      beam(w,rig+'.axle',[-m.track+.10,R,z],[m.track-.10,R,z],[.11,.10],{color:tone(w,R*10,oak),key:R*50,cut:.010})
      for (const s of signs) {
        turned(w,rig+'.journal.'+s,'steel',iron,[[.034,s>0?.09:-.16],[.034,s>0?.16:-.09]],{at:[s*m.track,R,z],axis:'x',n:w.detail(16,10,7)})
        pole(w,rig+'.linch.'+s,[s*(m.track+.140),R-.06,z],[s*(m.track+.140),R+.06,z],.008,{name:'steel',color:iron,bow:0,steps:1})
      }
      // In front a block on the axle turns about the king pin below the fixed bolster.
      if (rig==='front') {
        beam(w,'turn.block',[-.42,.512,z],[.42,.512,z],[.11,.085],{color:tone(w,R*12,oak),key:R*61,cut:.008})
        w.rig='fixed'
        beam(w,'turn.plate',[-.40,.560,z],[.40,.560,z],[.07,.010],{name:'steel',color:iron,cut:.001,rough:0})
        turned(w,'king.pin','steel',iron,[[.016,R-.09],[.016,R-.065],[.030,R-.062],[.030,R-.05]],{at:[0,0,z],n:w.detail(12,8,6)})
      }
      beam(w,rig+'.bolster',[-.56,rig==='front'?.605:(R+F)/2+.012,z],[.56,rig==='front'?.605:(R+F)/2+.012,z],[.10,rig==='front'?.08:F-R-.125],{color:tone(w,R*11,oak),key:R*60,cut:.008})
    }
    beam(w,'perch',[0,m.rear-.09,zr],[0,.595,zf],[.09,.07],{side:[1,0,0],color:tone(w,31,oak),key:31})
    // Pole of the fore-carriage between two hounds. A cross bar rubs below the perch.
    w.rig='steer'
    const Y=z=>mix(m.front+.02,team?.62:.50,(z-zf-.02)/(m.bar-zf-.02))
    pole(w,'drawbar',[0,Y(zf+.02),zf+.02],[0,Y(m.bar-.012),m.bar-(team?.012:0)],team?[.048,.034]:[.045,.032],{color:tone(w,51,oak),key:51,bow:team?.004:.002,wear:.35})
    for (const s of signs) pole(w,'hound.'+s,[s*.30,m.front+.02,team?zf-.40:zf],[s*(team?.055:.03),Y(zf+.62),zf+.62],.028,{color:tone(w,s+53,oak),key:s+53,bow:.001})
    if (!team) {
      // A small wagon is drawn by hand on a cross bar.
      pole(w,'crossbar',[-.36,.50,m.bar-.05],[.36,.50,m.bar-.05],[.022,.022],{color:tone(w,56,oak),key:56,bow:.001})
      turned(w,'drawbar.band','steel',iron,[[.036,-.03],[.040,-.03],[.040,.02],[.036,.02]],{at:[0,.502,m.bar-.12],axis:'z',n:w.detail(18,12,8)})
    } else {
      const [xs,ys,zs]=m.trees,z0=zs-.17,y0=Y(z0)+.075,link=(id,at,r,n=[1,0,0])=>w.sweep(id,'steel',iron,path(w.detail(14,8,5),t=>{const a=t*TAU;return n[0]?[at[0],at[1]+r*sin(a),at[2]+1.5*r*cos(a)]:[at[0]+r*cos(a),at[1]+1.4*r*sin(a),at[2]]}),.0055,{closed:true,n:w.detail(6,4,3)})
      beam(w,'hound.rub',[-.36,m.front+.055,zf-.38],[.36,m.front+.055,zf-.38],[.055,.045],{color:tone(w,54,oak),key:54,cut:.006})
      turned(w,'hound.band','steel',iron,[[.050,-.02],[.056,-.02],[.056,.02],[.050,.02]],{at:[0,Y(zf+.50),zf+.50],axis:'z',n:w.detail(16,10,7)})
      beam(w,'splinter',[-.57,y0,z0],[.57,y0,z0],[.075,.055],{color:tone(w,57,oak),key:57,cut:.008,wear:.35})
      turned(w,'splinter.pin','steel',iron,[[.010,-.06],[.010,.030],[.024,.032],[.022,.044],[0,.048]],{at:[0,y0,z0],n:w.detail(12,8,6)})
      for (const s of signs) {
        w.sweep('splinter.stay.'+s,'steel',iron,[[s*.50,y0-.02,z0-.02],[s*.56,m.front+.055,zf+.05]],.010,{n:w.detail(8,5,4)})
        // Swingletrees hang on links and carry a trace hook at each end.
        w.sweep('swingletree.'+s,'wood',tone(w,s+58,oak),path(w.detail(12,6,4),t=>[s*xs+(t-.5)*.68,ys,zs]),t=>.017+.013*sin(Math.PI*t),{n:w.detail(12,8,5),wear:.45})
        link('tree.link.'+s,[s*xs,(y0+ys)/2,zs-.075],.040)
        turned(w,'tree.band.'+s,'steel',iron,[[.030,-.02],[.0335,-.02],[.0335,.02],[.030,.02]],{at:[s*xs,ys,zs],axis:'x',n:w.detail(14,8,6)})
        for (const e of signs) w.sweep('trace.hook.'+s+'.'+e,'steel',iron,[[0,.018,0],[0,-.022,.005],[0,-.036,.028],[0,-.022,.050],[0,.004,.054]].map(([x,y,z])=>[s*xs+e*.325+x,ys+y,zs+z]),.0055,{n:w.detail(6,4,3)})
      }
      // Shod tip with a ring and two breast chains.
      turned(w,'pole.shoe','steel',iron,[[.0345,-.20],[.0385,-.20],[.0385,-.03],[.030,0],[0,.004]],{at:[0,Y(m.bar)-.001,m.bar-.004],axis:'z',n:w.detail(16,10,7),wear:.5})
      link('pole.ring',[0,Y(m.bar-.08)-.012,m.bar-.08],.050,[0,0,1])
      w.sweep('pole.hook','steel',iron,[[0,.030,-.17],[0,.062,-.150],[0,.074,-.115],[0,.060,-.085]].map(([x,y,z])=>[x,Y(m.bar)+y,m.bar+z]),.008,{n:w.detail(7,5,3)})
      if (w.lod!=='far') for (const s of signs) for (let i=0;i<7;i++) {
        const o=.052+.003*i,q=Y(m.bar-.08)-.050-i*.043
        const link=path(w.detail(10,6,5),t=>{
          const a=t*TAU,c=.013*cos(a)
          return [s*o+(i%2?c:0),q+.027*sin(a),m.bar-.08+(i%2?0:c)]
        })
        w.sweep('breast.chain.'+s+'.'+i,'steel',iron,link,.0042,
          {closed:true,n:w.detail(5,3,3),normal:i%2?[0,0,1]:[1,0,0]})
      }
    }
    // Floor boards on two sills.
    w.rig='fixed'
    for (const s of signs) beam(w,'sill.'+s,[s*.40,F-.055,-bl/2],[s*.40,F-.055,bl/2],[.07,.06],{side:[1,0,0],color:tone(w,s+34,oak),key:s+34,cut:.007})
    for (let i=0;i<6;i++) beam(w,'board.'+i,[(i-2.5)*bw/6,F-.014,-bl/2-.03*rnd(w.seed,i)],[(i-2.5)*bw/6,F-.014,bl/2+.03*rnd(w.seed,i+9)],[bw/6-.005,.028],{side:[1,0,0],color:tone(w,i+40,pine),key:i+40,cut:.003})
    // Ladder sides lean outwards and are held by standards on both bolsters.
    for (const s of signs) {
      const at=(t,z)=>[s*mix(.50,.86,t),mix(F+.03,1.42,t),z]
      pole(w,'rail.low.'+s,at(.05,-1.44),at(.05,1.44),.030,{color:tone(w,s+60,oak),key:s+60,bow:.001})
      pole(w,'rail.top.'+s,at(1,-1.62),at(1,1.62),.034,{color:tone(w,s+63,oak),key:s+63,bow:.001})
      for (let i=0;i<11;i++) pole(w,'rung.'+s+'.'+i,at(.05,mix(-1.32,1.32,i/10)),at(1.02,mix(-1.38,1.38,i/10)),[.015,.013],{color:tone(w,i+70,pine),key:i+70+s,n:w.detail(7,5,4),steps:w.detail(3,2,1)})
      for (const z of [zr,zf]) beam(w,'standard.'+s+'.'+z,[s*.53,F-.12,z+.02],[s*.905,1.36,z+.02],[.045,.05],{side:[0,0,1],color:tone(w,s+z+90,oak),key:s+z*3+90})
    }
    // Hay keeps one buffer and settles towards the floor as it is unloaded.
    w.rig='load'
    const tones=[0xbfb797,0xa3a284,0xcac1a2,0xaeac8f,0xb6a981]
    const top=(x,z)=>m.heap*(1-abs(x)**3.2)**.7*(1-abs(z)**4)**.8*(.90+.50*noise(x*.5+3,z*.5+3,5,8)+.16*noise(x*.5+3,z*.5+3,17,31))
    w.skin('hay','hay',0xa8a386,w.detail(44,26,14),w.detail(64,36,18),(u,v)=>{
      const x=2*u-1,z=1-2*v,h=top(x,z),g=noise(u+3,v+3,60,90)
      return [x*mix(.50,.78,Math.min(1,h/.7)),F+.004+h+.07*g*Math.min(1,h*4),z*(bl/2+.03),u*3,v*7,.78+.45*g+.22*Math.min(1,h)]
    },{dirt:0,wear:0})
    for (let i=0;i<w.detail(420,150,0);i++) {
      const d=k=>rnd(w.seed,800+i*7+k),x=1.7*(d(0)-.5),z=1.8*(d(1)-.5),h=F+top(x,z)*.97,a=TAU*d(2),l=.06+.16*d(3)
      const X=x*mix(.50,.78,Math.min(1,top(x,z)/.7)),Z=z*(bl/2)
      w.sweep('straw.'+i,'hay',tones[i%5],[[X,h-.01,Z],[X+l*cos(a)*.6,h+.03*d(4)+.012,Z+l*sin(a)*.6],[X+l*cos(a),h+.05*(d(5)-.35),Z+l*sin(a)]],w.detail(.0014,.0021,.003),{n:3,cap:false,dirt:0,wear:0})
    }
    // Forked on in tufts that overlap and hang over the rails.
    const face=(x,z)=>{const h=top(x,z);return [x*mix(.50,.78,Math.min(1,h/.7)),F+.004+h,z*(bl/2+.03)]}
    for (let i=0,n=w.detail(2100,1080,320);i<n;i++) {
      const d=k=>rnd(w.seed,61000+i*7+k),x=1.9*(((i*.6180340+.04*d(0))%1)-.5),z=1.92*((i+d(1))/n-.5),e=.03,p=face(x,z),a=face(x+e,z),q=face(x,z+e),A=a.map((v,k)=>v-p[k]),B=q.map((v,k)=>v-p[k])
      const N=[B[1]*A[2]-B[2]*A[1],B[2]*A[0]-B[0]*A[2],B[0]*A[1]-B[1]*A[0]],L=Math.hypot(...N)||1,l=mix(.2,.42,d(2))*w.detail(1,1,1.4)
      wisp(w,'wisp.'+i,p,N.map(v=>v/L),{color:tones[i%5],length:l,width:l*mix(.34,.56,d(3)),angle:(d(4)-.5)*2,lift:.03+.05*d(5),root:.04,shade:mix(.8,1.14,d(5)),key:i,
        bound:([x,h,z])=>{
          const y=Math.max(F+.004,h),m=mix(.50,.86,Math.min(1,(y-F)/.75)),end=bl/2+.03
          return [softClamp(x,-m,m,y===F+.004||abs(z)>=end?0:.04*l),y,Math.max(-end,Math.min(end,z))]
        }})
    }
    w.rig='fixed'
    b.bindings.set('load',mesh=>{
      const g=mesh.geometry,p=g.attributes.position,rest=p.array.slice()
      let last=1
      return ({state})=>{
        mesh.visible=state.load>0
        if (!mesh.visible||state.load===last) return
        last=state.load
        for (let i=1;i<rest.length;i+=3) p.array[i]=F+.004+(rest[i]-F-.004)*last
        p.needsUpdate=true
        if (mesh.userData.slot!=='wisp') g.computeVertexNormals()
        g.computeBoundingBox();g.computeBoundingSphere()
      }
    })
  },
  spokedWheel(w,b,m) {
    w.floor=-Infinity
    w.frame=new Matrix4().makeRotationZ(Math.PI/2).setPosition(0,m.rest,0)
    wheel(w,'wheel',[0,0,0],m.radius,{spokes:12,hub:m.hub,key:4})
    turned(w,'box','steel',0x1c1a18,[[0,-m.hub-.0004],[.024,-m.hub-.0004]],{axis:'x',n:w.detail(20,14,8)})
    turned(w,'box.top','steel',0x1c1a18,[[.024,m.hub+.0004],[0,m.hub+.0004]],{axis:'x',n:w.detail(20,14,8)})
  },
  rungLadder(w,b,m) {
    const L=m.length/2,W=m.width/2,z=x=>W-.03*(x+L)/m.length
    for (const s of signs) pole(w,'rail.'+s,[-L,.033,s*z(-L)],[L,.033,s*z(L)],[.034,.030],{color:tone(w,s+2,pine),key:s+3,bow:.0008,n:w.detail(14,9,6)})
    if (!b.far) for (const s of signs) for (const j of signs) {
      const x=j*(L-.055),r=j>0?.030:.034
      cord(w,'binding.'+s+j,path(w.detail(66,36,16),t=>[x+.042*t*j,.033+r*cos(t*TAU*5),s*z(x)+r*sin(t*TAU*5)]),.004)
    }
    for (let i=0;i<m.rungs;i++) {
      const x=(i-(m.rungs-1)/2)*m.pitch,k=z(x)+.040
      w.sweep('rung.'+i,'wood',tone(w,i+10,oak),path(w.detail(8,4,1),t=>[x,.034,mix(-k,k,t)]),t=>.0125+.004*sin(Math.PI*t),{n:w.detail(10,7,5),wear:.45})
      if (w.lod!=='far') for (const s of signs) w.sweep('wedge.'+i+'.'+s,'wood',0x6d4a2c,[[x-.011,.034,s*(k+.0005)],[x+.011,.034,s*(k+.0005)]],.0016,{n:4})
    }
  },
  balanceScale(w,b,m) {
    const [,y]=m.pivot,A=m.arm,D=m.drop
    b.box('base','wood',[0,.026,0],[.44,.030,.20],{color:0x5d3d26,radius:.006,wear:.4})
    b.box('drawer','wood',[0,.026,.1002],[.20,.018,.002],{color:0x7a5535,radius:.0008})
    b.ball('drawer.knob','brass',[0,.026,.106],.006,{color:brass})
    for (const x of signs) for (const z of signs) turned(w,'foot.'+x+'.'+z,'brass',brass,[[0,0],[.013,0],[.016,.005],[.012,.012],[0,.012]],{at:[x*.19,0,z*.07],n:w.detail(16,10,7),dirt:.1})
    turned(w,'column','brass',brass,[[.045,.041],[.045,.048],[.030,.056],[.016,.080],[.013,.11],[.017,.125],[.013,.14],[.0105,.36],[.016,.375],[.016,.385],[.0105,.40],[.0095,y-.035],[.015,y-.025],[.015,y-.018],[.008,y-.012],[.008,y+.02],[.012,y+.035],[.007,y+.052],[.0095,y+.062],[0,y+.074]],{at:[0,0,-.030],n:w.detail(64,24,12),dirt:.1,wear:.35})
    // Offset the standard behind the pointer and scale, clear of the moving beam.
    b.plate('scale','brass',[...path(b.detail(16,10,6),t=>{const a=mix(-.5,.5,t);return [.115*sin(a),-.115*cos(a)]}),...path(b.detail(16,10,6),t=>{const a=mix(.5,-.5,t);return [.095*sin(a),-.095*cos(a)]})],.002,{at:[0,y,-.012],color:0xcdb176})
    b.rod('scale.stay','brass',[0,y-.105,-.030],[0,y-.105,-.012],.0025,{color:brass})
    if (w.lod!=='far') {
      // Engrave the fixed arc below the moving index, with a longer zero.
      const marks=path(24,(_,i)=>{
        const a=(i-12)*.038,width=i%3?.00052:.00094,inner=i===12?.096:i%3?.106:.101
        const tick=(x,r)=>[r*sin(a)+x*cos(a),y-r*cos(a)+x*sin(a),-.01094]
        return [tick(-width,.113),tick(width,.113),tick(width,inner),tick(-width,inner)]
      })
      quads(w,'scale.divisions','brass',0x342919,marks)
    }
    w.rig='beam'
    const arm=path(w.detail(36,14,8),t=>{const x=2*t-1;return [x*A,.012*(1-x*x),.004]})
    w.sweep('beam','brass',brass,arm,t=>{const k=abs(2*t-1);return [mix(.013,.0045,k),.0035]},{n:w.detail(20,8,6),normal:[0,1,0],wear:.4,dirt:.05})
    turned(w,'knife','steel',0x8a877c,[[0,-.041],[.006,-.041],[.006,.018],[0,.018]],{axis:'z',n:w.detail(32,12,6)})
    beam(w,'pointer',[0,-.0045,-.008],[0,-.100,-.008],[.004,.002],{side:[1,0,0],name:'steel',color:0x3a3733,cut:.0004,rough:0,taper:.35})
    for (const s of signs) {
      const id=s<0?'left':'right'
      w.rig=id
      w.sweep('hook.'+s,'brass',brass,path(w.detail(18,12,8),t=>{const a=TAU*(.95*t+.25);return [.007*cos(a),-.003+.008*sin(a),.004]}),.0016,{n:w.detail(7,5,4)})
      const P=m.pan,py=-D
      for (let i=0;i<3;i++) {
        const a=TAU*i/3+.5,n=w.detail(38,20,1),top=[0,-.012,.004],x=P*.96*sin(a),z=P*.96*cos(a)
        const end=[x,py+(w.lod==='far'?.022:.0284),z]
        if (w.lod!=='far') b.ring('lug.'+s+'.'+i,'brass',[x,py+.0255,z],.003,.00084,
          {rig:id,axis:[cos(a),0,-sin(a)],n:w.detail(18,9,6),sides:6,color:brass})
        const line=path(n*2,t=>top.map((v,k)=>mix(v,end[k],t)))
        w.sweep('chain.'+s+'.'+i,'brass',0x9c7b40,line,w.lod==='far'?.0011:(t,j)=>j%2?.0017:.0007,{n:w.detail(6,4,3),cap:false})
      }
      turned(w,'pan.'+s,'brass',brass,[[0,py],[P*.45,py+.002],[P*.8,py+.010],[P,py+.024],[P+.003,py+.025],[P+.002,py+.027],[P-.002,py+.026],[P*.79,py+.012],[P*.44,py+.004],[0,py+.0025]],{crisp:false,n:w.detail(80,28,16),wear:.45,dirt:.05})
    }
    w.rig='fixed'
  },
  trestleTable(w,b,m) {
    const T=m.top,u=T-m.slab
    for (let i=0;i<4;i++) beam(w,'top.'+i,[-.95+.004*i,T-m.slab/2,(i-1.5)*.2],[.95-.003*(3-i),T-m.slab/2,(i-1.5)*.2],[.197,m.slab],{color:tone(w,i+2,pine),key:i+2,cut:.003,rough:.0007})
    for (const x of signs) {
      const X=x*m.trestleX,c=tone(w,x+8,oak)
      beam(w,'head.'+x,[X,u-.040,-.37],[X,u-.040,.37],[.075,.08],{side:[1,0,0],color:c,key:x+9,cut:.006})
      for (const z of signs) for (const k of signs) beam(w,'leg.'+x+'.'+z+'.'+k,[X+k*.075,0,z*(m.spread+.03)],[X+k*.018,u-.03,z*(m.spread-.05)],[.044,.040],{side:[1,0,0],color:tone(w,x+z*2+k*4+20,oak),key:x+z*2+k*4+20})
      for (const z of signs) beam(w,'tie.'+x+'.'+z,[X-.085,.20,z*(m.spread+.025)],[X+.085,.20,z*(m.spread+.025)],[.022,.050],{color:tone(w,z+30,pine),key:z+x*2+33})
      beam(w,'stretcher.'+x,[X,.235,-m.spread-.03],[X,.235,m.spread+.03],[.040,.030],{side:[1,0,0],color:tone(w,x+36,pine),key:x+36})
    }
  },
  clothStack(w,b,m) {
    let y=0
    for (let i=0;i<m.layers;i++) {
      const h=[.068,.056,.062,.052,.062][i]*m.top/.30
      folded(w,'cloth.'+i,y,h+.002,[.295-.010*rnd(w.seed,i),.205-.012*rnd(w.seed,i+7)],tone(w,i*0+900+i,[dyes[i]]),i*13+3)
      y+=h
    }
    const r=m.bolt,X=.31,c=dyes[2]
    w.sweep('bolt','cloth',0x8a4b3a,path(w.detail(10,6,3),t=>[mix(-X,X,t),y+r-.003,0]),r,{n:w.detail(28,18,12),cap:false,light:(t,a)=>.95+.05*sin(t*40+a*9)})
    for (const s of signs) w.skin('bolt.end.'+s,'cloth',0x8a4b3a,w.detail(28,18,12),w.detail(12,6,3),(u,v)=>{
      const a=u*TAU,q=r*v
      return [s*(X+.0004),y+r-.003+q*cos(a),s*q*sin(a)*-1,q*cos(a)/.28,q*sin(a)/.28,v<.12?.35:.72+.28*cos(v*42-a)]
    },{seam:true,centre:true})
    // Loose tail of the bolt and two ties.
    w.sweep('tail','cloth',0x8a4b3a,[[0,y+r+.02,r*.86],[0,y+.045,r+.012],[0,y+.012,r+.030],[0,y+.004,r+.075]],[X-.002,.0016],{n:w.detail(14,10,6),normal:[1,0,0]})
    for (const s of signs) cord(w,'tie.'+s,path(w.detail(36,20,12),t=>[s*.19,y+r-.003+(r+.0025)*cos(t*TAU),(r+.0025)*sin(t*TAU)]),.003,{color:c,closed:true,n:w.detail(6,5,3)})
  },
  linenBooth(w,b,m) {
    const [px,pz]=m.post,{front:F,back:B,rail:R}=m,top=z=>z<0?F:B
    for (const x of signs) {
      for (const z of signs) pole(w,'post.'+x+'.'+z,[x*px,0,z*pz],[x*px,top(z)+.04,z*pz],[.036,.030],{color:tone(w,x+z*2+4,pine),key:x+z*2+4,bow:.002})
      // Side rails, a low tie and one brace keep the frame square on paving.
      pole(w,'rail.side.'+x,[x*(px-.055),F-.075,-pz-.045],[x*(px-.055),B-.075,pz+.045],R*.9,{color:tone(w,x+11,pine),key:x+11,bow:.001})
      pole(w,'tie.'+x,[x*(px-.055),.16,-pz-.08],[x*(px-.055),.16,pz+.08],.022,{color:tone(w,x+14,oak),key:x+14,bow:.002})
      pole(w,'brace.'+x,[x*(px-.03),1.55,-pz+.05],[x*(px-.44),F-.02,-pz+.05],.019,{color:tone(w,x+17,oak),key:x+17,bow:.001})
      if (w.lod!=='far') for (const z of signs) for (const [k,y] of [[0,top(z)-.03],[1,.16]]) cord(w,'lash.'+k+'.'+x+'.'+z,
        path(w.detail(60,30,16),t=>[x*(px-.02)+.062*cos(t*TAU*4),y-.035+.06*t,z*pz+.050*sin(t*TAU*4)]),.006,{n:w.detail(6,5,3)})
    }
    for (const z of signs) pole(w,'rail.'+(z<0?'front':'back'),[-px-.10,top(z),z*(pz+.045)],[px+.10,top(z),z*(pz+.045)],R,{color:tone(w,z+21,pine),key:z+21,bow:.001})
    pole(w,'tie.back',[-px-.06,.21,pz-.045],[px+.06,.21,pz-.045],.022,{color:tone(w,24,oak),key:24,bow:.002})
    // One sheet runs from the back hem over both rails to the front hem. It
    // sags between them and falls in soft folds where it hangs free.
    const e=pz+.045+R+.006,X=px+.13,over=t=>Math.max(0,sin(Math.PI*t))
    const at=(u,v)=>{
      const x=2*u-1,k=.5+.5*cos(x*17+wobble(w.seed,41,u,2)*2)
      if (v<.14||v>.80) {
        const s=v<.14?1:-1,d=v<.14?1-v/.14:(v-.80)/.20,H=(s>0?m.hem*.7:m.hem)*(.94+.06*wobble(w.seed,44+s,u,3)),h=top(s)
        return [x*X,h+R*.8-H*d,s*(e+d*(.012+.045*k))]
      }
      const t=(v-.14)/.66,h=mix(B,F,t)
      return [x*(X-.05*over(t)),h+R+.006-m.sag*over(t)*(.80+.20*cos(x*Math.PI))+.010*over(t)*wobble(w.seed,47,u,3),mix(e,-e,t)]
    }
    sheet(w,'roof',linen,w.detail(72,36,18),w.detail(44,24,14),at,{size:[2*X,2.5],light:(u,v)=>{
      const seam=Math.min(abs(u-1/3),abs(u-2/3))
      return (seam<.006?.80:.97)+.05*wobble(w.seed,50,v,3)+((v<.14||v>.80)?.10*cos((2*u-1)*17)-.02:0)
    }})
    if (w.lod==='near') for (const z of signs) for (const x of [-.98,-.5,0,.5,.98]) cord(w,'tack.'+x+'.'+z,
      path(14,t=>[x*px,top(z)+(R+.012)*cos(t*TAU),z*(pz+.045)+(R+.012)*sin(t*TAU)]),.0035,{closed:true,n:5})
  },
  iceCart(w,b,m) {
    const [hx,hz]=m.box,[y0,y1]=[m.floor,m.top],oakTone=tone(w,1,oak),paint=tone(w,3,[0xd9cfb2,0xb9c6bf,0xd2b98c]),line=tone(w,5,[0x7d3a30,0x35543f,0x3f5a6b])
    w.rig='wheels'
    for (const s of signs) wheel(w,'wheel.'+s,[s*m.track,0,0],m.radius,{spokes:12,key:7+s,width:.05,hub:.085,color:line})
    w.rig='fixed'
    beam(w,'axle',[-m.track+.07,m.radius,0],[m.track-.07,m.radius,0],[.05,.05],{name:'steel',color:iron,cut:.006,rough:0})
    // Leaf springs between the axle and two long sills that run out into the handles.
    for (const s of signs) {
      const x=s*(hx-.05)
      for (let i=0;i<3;i++) {const l=.36-.09*i,y=m.radius+.035+.012*i;w.sweep('leaf.'+i+'.'+s,'steel',iron,path(w.detail(12,8,4),t=>{const z=mix(-l,l,t);return [x,y+(z*z)*.55,z]}),[.022,.005],{normal:[1,0,0],n:w.detail(6,4,4)})}
      for (const z of signs) beam(w,'shackle.'+s+'.'+z,[x,m.radius+.10,z*.36],[x,y0-.05,z*.36],[.026,.010],{name:'steel',color:iron,cut:.002,rough:0,side:[1,0,0]})
      beam(w,'sill.'+s,[x,y0-.03,-hz],[x,y0-.03,hz],[.05,.06],{side:[1,0,0],color:oakTone,key:20+s})
      w.sweep('handle.'+s,'wood',oakTone,path(w.detail(12,8,4),t=>[x,y0-.03+.26*t*t*(3-2*t),-hz-.42*t]),t=>.021-.002*t,{n:w.detail(10,7,5)})
      // Props with a brace; they carry the cart while it stands.
      const f=[s*(hx-.10),0,-hz+.16]
      beam(w,'prop.'+s,[f[0],0,f[2]-.04],[f[0],y0-.05,f[2]],[.045,.04],{side:[1,0,0],color:oakTone,key:30+s})
      beam(w,'brace.'+s,[f[0],.20,f[2]-.02],[f[0],y0-.05,f[2]+.24],[.022,.022],{side:[1,0,0],color:oakTone,key:33+s})
    }
    pole(w,'grip',[-hx+.02,y0+.23,-hz-.42],[hx-.02,y0+.23,-hz-.42],.017,{color:oakTone,bow:0,key:40})
    beam(w,'prop.rail',[-hx+.10,.20,-hz+.14],[hx-.10,.20,-hz+.14],[.03,.03],{color:oakTone,key:41})
    // Panelled body, a little wider at the top.
    const k=y=>1+.05*(y-y0)/(y1-y0),half=(y,axis)=>axis==='x'?hx*k(y):hz+hx*(k(y)-1)
    block(w,'body','paint',paint,[[y0,hx,hz],[y1,half(y1,'x'),half(y1,'z')]],{cut:.006,wear:.16})
    for (const s of signs) for (const axis of ['x','z']) {
      const along=axis==='x'?'z':'x',put=(q,y,o)=>{const a=half(y,axis)+o,c=q*(half(y,along)+(Math.abs(q)===1?.004:0));return axis==='x'?[s*a,y,c]:[c,y,s*a]}
      const normal=axis==='x'?[1,0,0]:[0,0,1],rail=(id,y,h)=>beam(w,'rail.'+id+'.'+axis+s,put(-1,y,.006),put(1,y,.006),[h,.022],{side:[0,1,0],name:'paint',color:line,rough:0,cut:.003,key:50})
      rail('low',y0+.035,.07);rail('high',y1-.05,.06)
      const bays=axis==='x'?m.bays:1
      for (let i=0;i<=bays;i++) {
        const q=mix(-1,1,i/bays)*.965
        beam(w,'stile.'+axis+s+'.'+i,put(q,y0+.06,.006),put(q,y1-.07,.006),[.058,.022],{side:axis==='x'?[0,0,1]:[1,0,0],name:'paint',color:line,rough:0,cut:.003,key:60+i})
      }
      if (w.lod!=='far') for (let i=0;i<bays;i++) {
        const e=.05/half(y1,along)+.035/bays,a=mix(-1,1,i/bays)*.965+e,c=mix(-1,1,(i+1)/bays)*.965-e,yb=y0+.10,yt=y1-.11
        w.sweep('bead.'+axis+s+'.'+i,'paint',line,[[a,yb],[c,yb],[c,yt],[a,yt],[a,yb]].map(([q,y])=>put(q,y,.001)),[.006,.006],{normal,n:w.detail(6,4,4),dirt:0})
      }
    }
    // Zinc-lined top board with a moulded edge and a scalloped cloth under it.
    const X=half(y1,'x')+.035,Z=half(y1,'z')+.035
    block(w,'top','wood',oakTone,[[y1,X-.012,Z-.012],[y1+.010,X,Z],[y1+.030,X,Z],[y1+.036,X-.006,Z-.006]],{cut:.012})
    block(w,'tray','zinc',0xb7bcbb,[[y1+.036,X-.03,Z-.03],[y1+.040,X-.032,Z-.032]],{cut:.010})
    for (const s of signs) for (const axis of ['x','z']) {
      const L=axis==='x'?Z:X,D=axis==='x'?X:Z,n=Math.round(L/.075)
      sheet(w,'valance.'+axis+s,linen,n*w.detail(8,4,2),w.detail(4,2,1),(u,v)=>{
        const q=mix(-L,L,u),drop=.075+.028*abs(sin(u*n*Math.PI)),o=D+.003+.006*sin(u*n*TAU)*v,y=y1+.030-drop*v
        return axis==='x'?[s*o,y,q]:[q,y,s*o]
      },{size:[2*L,.1],reverse:(axis==='x')===(s<0),light:(u,v)=>.92+.08*sin(u*n*TAU)*v})
    }
    // Ice cans sunk in the box, their domed lids on top. The first lid slides aside.
    cansOf(m).forEach(([x,z],i)=>{
      const y=y1+.040,R=m.can
      turned(w,'collar.'+i,'steel',0xc9c9c2,[[R+.030,0],[R+.030,.012],[R+.008,.026],[R,.026],[R,-.0005]],{at:[x,y,z],n:w.detail(36,22,12)})
      turned(w,'ice.'+i,'cloth',[0xf0dfae,0xe6b5ae,0x8a5a3c][i%3],[[R-.004,.004],[R*.6,.014],[R*.25,.010],[0,.016]],{at:[x,y,z],n:w.detail(28,18,10),wear:0,dirt:0,crisp:false})
      w.rig=i?'fixed':'lid'
      const at=i?[x,y+.026,z]:[0,0,0]
      turned(w,'lid.'+i,'brass',brass,[[0,.0],[R+.014,.0],[R+.016,.012],[R+.006,.022],...path(w.detail(7,4,2),t=>{const a=t*1.38;return [(R-.004)*cos(a),.022+.085*sin(a)]}),[.012,.108],[.010,.122],[.022,.134],[.020,.148],[0,.154]],{at,n:w.detail(40,24,12),dirt:.05})
      w.rig='fixed'
    })
    // Stack of wafers in a glass jar, a water tin with the scoop.
    const [jx,jz]=m.jar,jy=y1+.040
    turned(w,'jar','window',0xdfe6e4,[[0,.001],[.058,.001],[.062,.010],[.062,.150],[.054,.166]],{at:[jx,jy,jz],n:w.detail(28,18,10),wear:0})
    turned(w,'jar.lid','brass',brass,[[.056,.164],[.058,.176],[.030,.186],[.010,.190],[.012,.204],[0,.208]],{at:[jx,jy,jz],n:w.detail(28,18,10)})
    if (w.lod!=='far') for (let i=0;i<7;i++) turned(w,'wafer.'+i,'paper',0xd9b27a,[[0,0],[.046,0],[.046,.006],[0,.006]],{at:[jx+.004*sin(i*2.3),jy+.004+i*.017,jz+.004*cos(i*1.7)],n:w.detail(16,10,6),wear:0,dirt:0})
    const [cx,cz]=m.tin
    turned(w,'tin','zinc',0xb7bcbb,[[0,0],[.050,0],[.055,.004],[.060,.105],[.064,.108],[.062,.112],[.056,.108],[.051,.012],[0,.012]],{at:[cx,jy,cz],n:w.detail(26,16,10)})
    w.sweep('scoop','steel',0xc9c9c2,[[cx-.02,jy+.015,cz],[cx+.05,jy+.14,cz],[cx+.10,jy+.225,cz+.01]],[.007,.004],{n:w.detail(6,4,4)})
  },
}
export function emit(b,plan) {
  // Wagon, wheel and ladder stand in the open, the other goods are looked after.
  emitters[plan.kind]((['ladderWagon','spokedWheel','rungLadder'].includes(plan.kind)?outdoor:crafted)(b),b,plan.measures)
}
