import { signs } from '../geometry.js'
import { TAU, mix, rnd, noise, path, limit, sheetThickness, aboveFloor, softClamp } from '../skin.js'
import { outdoor, beam, pole, cord, stone, wisp, tone, oak, bark } from '../craft.js'

const {sin,cos,abs,PI}=Math
// Straw on a roof greys within a season.
const thatch=[0xb7a270,0xab986a,0xbeaa76,0xa39168,0xb09c6b]
const grey=[0x87745d,0x7b6a55,0x927e66],hay=[0xa8a386,0x9f9d80,0xb4ad8f,0xa5a387],straw=[0xb39650,0x9a8045,0xc4a964,0x8a7340],twig=[0x6b533e,0x7a5f45,0x5c4838,0x83694c],dung=[0x3b2c1c,0x4a3822,0x2f2417,0x6b5530]
const board=(w,id,a,b,size,k,o={})=>beam(w,id,a,b,size,{color:tone(w,k,grey),key:k,cut:.003,...o})

const emitters={
  hayRick(w,b,m) {
    // Brushwood keeps the hay off the ground.
    const N=w.detail(20,14,8)
    for (let i=0;i<N;i++) { const a=i/N*TAU,r=m.foot*.97;pole(w,'bed.'+i,[r*.55*cos(a),.045,r*.55*sin(a)],[r*cos(a+.1),.045,r*sin(a+.1)],[.045,.03],{color:tone(w,i+3,twig),key:i+3,n:8,steps:2,bow:0}) }
    // Body swells towards the eaves. Thin beds show where each load was trodden in.
    const U=w.detail(96,48,20),V=w.detail(36,18,8),R=t=>mix(m.foot,m.eave-.19,t**.8)+.05*sin(PI*t)
    w.skin('stack','hay',hay[0],U,V,(u,t)=>{
      const n=noise(u,t,64,7,11),f=noise(u,t,190,26,23),bed=noise(u*.3,t,5,24,5),a=u*TAU,r=R(t)-.09+.10*n*limit(t*6)+.025*f,y=.05+t*(m.eaveY-.05)
      return [r*cos(a),y,r*sin(a),u*28,t*5,.86+.30*n+.20*f+.22*bed-.45*limit((t-.90)/.10)]
    },{seam:true,wear:0,dirt:.1,reverse:true})
    w.skin('underside','hay',hay[2],U,1,(u,v)=>{
      const r=(R(0)-.09+.025*noise(u,0,190,26,23))*v,a=u*TAU
      return [r*cos(a),.05,r*sin(a),r*cos(a)*3,r*sin(a)*3,.68]
    },{centre:true,reverse:true})
    for (let i=0;i<w.detail(1500,400,0);i++) {
      const r=k=>rnd(w.seed,3000+i*6+k),a=TAU*r(0),t=.03+.90*r(1),q=R(t)-.045,l=mix(.10,.34,r(2)**2),y=.05+t*(m.eaveY-.05),d=(r(3)-.5)*.8*l/q,h=-(.35+.65*r(4))*l*.9,o=.01+.05*r(5)
      w.sweep('stalk.'+i,'hay',hay[i%4],[0,.5,1].map(k=>[(q+o*sin(k*PI))*cos(a+d*k),Math.max(.01,y+h*k-.03*k*k),(q+o*sin(k*PI))*sin(a+d*k)]),w.detail(.0016,.0026,.004),{n:3,cap:false,wear:0,dirt:0,light:.7+.7*r(5)})
    }
    // Thatch in overlapping courses, its cut eave stands clear of the hay.
    const rows=w.detail(9,7,4),H=m.peak-m.eaveY,P=t=>[(m.eave-.03)*(1-t)**.92*(1+.10*sin(PI*t)),m.eaveY-.10+(H+.02)*t]
    for (let j=0;j<rows;j++) {
      const t0=j/rows,t1=Math.min(1,(j+1.25)/rows),c=thatch[1+j%2*3]
      w.skin('thatch.'+j,'hay',c,U,2,(u,v)=>{
        const a=u*TAU,q=rnd(w.seed,j*131+Math.round(u%1*U)),[r,y]=P(mix(t0,t1,v)),e=(1-v)*(j?.035:0)+.012*(q-.5)*(j?1:0)
        return [(r+e)*cos(a),y+(1-v)*(j?-.03*q:0),(r+e)*sin(a),u*30,v*1.2+j*.37,.78+.34*q+.25*v+.12*noise(u,v,40,3,j+70)]
      },{seam:true,wear:0,dirt:0,reverse:true})
    }
    for (let i=0,n=w.detail(2600,1300,380);i<n;i++) {
      const d=k=>rnd(w.seed,21000+i*6+k),t=.94*(1-Math.sqrt(1-(i+d(0))/n)),a=i*2.39996+.2*d(1),[r,y]=P(t),[r2,y2]=P(t+.02),nr=y2-y,ny=r-r2,q=Math.hypot(nr,ny),N=[nr/q*cos(a),ny/q,nr/q*sin(a)],l=mix(.34,.62,d(2))*(1-.45*t)*w.detail(1,1,1.35)
      wisp(w,'straw.'+i,[(r+.02)*cos(a),y+.02,(r+.02)*sin(a)],N,{color:thatch[i%5],length:l,width:l*mix(.34,.52,d(3)),angle:(d(4)-.5)*.34,lift:.012+.018*d(5),root:.02,shade:mix(.90,1.12,d(5)),key:i,sag:.04,
        bound:p=>{const h=Math.hypot(p[0],p[2]),k=Math.min(1,(m.eave-.004)/Math.max(h,1e-6));return [p[0]*k,Math.max(m.eaveY-.22,p[1]),p[2]*k]}})
    }
    for (let i=0,n=w.detail(2200,1100,300);i<n;i++) {
      const d=k=>rnd(w.seed,33000+i*6+k),t=.06+.90*(i+d(0))/n,a=i*2.39996+.2*d(1),q=R(t)-.02,l=mix(.26,.5,d(2))*w.detail(1,1,1.4)
      wisp(w,'hay.'+i,[q*cos(a),.05+t*(m.eaveY-.05),q*sin(a)],[cos(a),0,sin(a)],{color:hay[i%4],length:l,width:l*mix(.34,.56,d(3)),angle:(d(4)+d(2)-1)*1.1,lift:.03+.05*d(5),root:.04,shade:mix(.88,1.12,d(5)),key:i,bound:p=>[p[0],aboveFloor(p[1],.01,.04*l),p[2]]})
    }
    const eave=path(w.detail(64,32,16),t=>[(m.eave-.05)*cos(t*TAU),m.eaveY-.12,(m.eave-.05)*sin(t*TAU)])
    w.sweep('eave','paper',thatch[1],eave,.05,{closed:true,n:w.detail(8,8,4),wear:0,dirt:0,light:.8})
    w.skin('soffit','paper',0x6b5a30,U,1,(u,v)=>{const a=u*TAU,r=mix(m.eave-.05,m.eave-.42,v);return [r*cos(a),m.eaveY-.12+.03*v,r*sin(a),u*20,v,.55]},{seam:true,wear:0,dirt:0,reverse:false})
    // Straw ropes weighted with stones hold the thatch in a storm.
    for (let i=0;i<m.ropes;i++) {
      const a=(i+.5)/m.ropes*TAU,k=limit(rnd(w.seed,i+90)),drop=.35+.35*k,pts=path(w.detail(14,9,5),t=>{const [r,y]=P(1-t);return [(r+.055)*cos(a),y+.05,(r+.055)*sin(a)]})
      cord(w,'rope.'+i,[...pts,[(m.eave-.02)*cos(a),m.eaveY-.12-drop,(m.eave-.02)*sin(a)]],.019,{color:0x6a4928,n:w.detail(6,5,3)})
      const y=m.eaveY-.16-drop,r=m.eave-.075
      cord(w,'sling.'+i,path(w.detail(16,10,6),t=>{
        const d=r+.063*cos(t*TAU)
        return [d*cos(a),y+.078*sin(t*TAU),d*sin(a)]
      }),.009,{closed:true,n:4,color:0x654421})
      stone(w,'weight.'+i,[(m.eave-.075)*cos(a),m.eaveY-.16-drop,(m.eave-.075)*sin(a)],[.061,.08,.066],{key:i+100})
    }
    for (const [j,t] of [.28,.62].entries()) { const [r,y]=P(t);cord(w,'band.'+j,path(w.detail(48,24,12),k=>[(r+.05)*cos(k*TAU),y+.03,(r+.05)*sin(k*TAU)]),.018,{color:0x735533,closed:true,n:w.detail(6,5,3)}) }
    // Cross lashings keep adjacent radial ropes from slipping off the stack.
    for (let i=0;i<m.ropes;i++) {
      const a=(i+.5)*TAU/m.ropes
      cord(w,'stay.'+i,path(w.detail(18,10,6),u=>{
        const [r,y]=P(.28+.34*u),q=a+u*TAU/m.ropes
        return [(r+.066)*cos(q),y+.052,(r+.066)*sin(q)]
      }),.015,{color:0x74502d,n:w.detail(6,4,3)})
    }
    cord(w,'binding',path(w.detail(36,20,10),t=>{
      const r=.125-.024*t
      return [r*cos(3*t*TAU),m.peak+.012+t*.055,r*sin(3*t*TAU)]
    }),.012,{color:0x694529,n:5})
    // Twisted top knot around the rick pole.
    pole(w,'pole',[0,m.peak-.35,0],[0,m.peak+.27,0],[.035,.028],{color:tone(w,7,oak),key:7,bow:0,n:w.detail(10,7,5)})
    w.sweep('knot','paper',thatch[0],[[0,m.peak-.22,0],[0,m.peak-.06,0],[0,m.peak+.06,0],[0,m.peak+.17,0]],t=>mix(.17,.05,t)+.03*sin(t*PI),{n:w.detail(18,12,8),wear:0,dirt:0})
  },
  faggotStack(w,b,m) {
    const L=m.length/2,n=w.detail(34,19,6)
    for (let j=0;j<m.rows;j++) for (let i=0;i<m.first-j;i++) {
      const k=j*7+i,y=m.radius+j*m.pitch*.86,z=(i-(m.first-1-j)/2)*m.pitch,flip=rnd(w.seed,k)<.5?-1:1,id='faggot.'+k
      // Rods crowd in the middle under two withes and spread at the ends.
      const waist=t=>.78+.42*abs(2*t-1)**2.2
      w.sweep(id+'.core','wood',tone(w,k+20,twig),path(w.detail(6,4,2),t=>[mix(-L+.17,L-.20,t),y,z]),t=>m.radius*.68*waist(t)/1.2,{n:w.detail(14,8,6),wear:0,light:.05})
      // Broken twigs fill the ends, so the dark middle never shows as a drum.
      for (let q=0;q<w.detail(16,8,0);q++) { const r=o=>rnd(w.seed,7400+k*61+q*4+o),a=q*2.39996,g=m.radius*.78*Math.sqrt((q+.5)/w.detail(16,8,1)),e=q%2?1:-1,c=(h,f)=>[e*h,Math.max(.012,y+g*f*sin(a)),z+g*f*cos(a)];pole(w,id+'.twig.'+q,c(L-.32,.8),c(L-.03-.10*r(0),1.04),[.011,.007],{color:tone(w,k*5+q+300,twig),key:q+k,n:w.detail(5,3,3),steps:1,bow:0}) }
      for (let q=0;q<n;q++) {
        const r=o=>rnd(w.seed,400+k*97+q*5+o),a=q/n*TAU+r(0)*.5,s=m.radius*(.70+.16*r(1)),e=.10*r(2),at=t=>{const g=s*waist(t)/1.2;return [flip*mix(-L+.03+e,L-.02-.10*r(3),t),Math.max(.012,y+g*sin(a+.25*t)),z+g*cos(a+.25*t)]}
        w.sweep(id+'.rod.'+q,'wood',tone(w,k*3+q+60,[...twig,...bark]),path(w.detail(5,3,2),at),t=>mix(.013,.005,t)*w.detail(1,1.25,2.4),{n:w.detail(5,4,3),wear:0,cap:w.lod==='near'})
      }
      for (const x of signs) cord(w,id+'.withe.'+x,path(w.detail(18,12,7),t=>[x*L*.42,Math.max(.012,y+m.radius*.76*sin(t*TAU)),z+m.radius*.76*cos(t*TAU)]),.009,{color:0x7d6440,closed:true,n:w.detail(6,5,3)})
    }
    const zs=((m.first-1)/2)*m.pitch+m.radius+.045
    for (const x of signs) for (const z of signs) pole(w,'stake.'+x+'.'+z,[x*.52,0,z*zs],[x*.52,m.stake,z*zs],[.030,.022],{color:tone(w,x+z*2+5,oak),key:x+z*2+6,steps:3,bow:0})
    // The two longest rods mark the outer length in every level.
    for (const x of signs) pole(w,'long.'+x,[x*.1,m.radius*.35,x*m.pitch*.5],[x*.81,m.radius*.35,x*m.pitch*.5],[.014,.008],{color:tone(w,x+9,twig),key:x+9,steps:2,bow:0})
  },
  dungHeap(w,b,m) {
    const [X0,Z0]=m.half
    for (const x of signs) for (const z of signs) beam(w,'post.'+x+'.'+z,[x*X0,0,z*Z0],[x*X0,m.post-(z>0?.18:0),z*Z0],[.10,.10],{side:[1,0,0],color:tone(w,x+z*2+4,grey),key:x+z*2+4,cut:.010,rough:0})
    for (let j=0;j<3;j++) {
      const y=.09+j*.185
      for (const x of signs) board(w,'side.'+x+'.'+j,[x*(X0-.07),y,-Z0+.02],[x*(X0-.07),y,Z0-(j===2?.55:.02)],[.032,.17],x*3+j+20,{side:[1,0,0]})
      board(w,'back.'+j,[-X0+.05,y,-Z0+.07],[X0-.05,y,-Z0+.07],[.032,.17],j+30,{side:[0,0,1]})
    }
    // The heap slumps out of the open front. Litter and straw break its skin.
    const U=w.detail(72,40,18),V=w.detail(26,14,7),A=X0-.12,B=Z0-.10
    const f=(u,v)=>{
      const a=u*TAU,r=(1-v),sq=(Math.max(abs(cos(a)),abs(sin(a))))**-.62,x=A*r*cos(a)*sq*.80,z=B*r*sin(a)*sq*.80
      const h=m.heap*.86*limit((1-(x/A)**4*.30-(z>0?(z/B)**2*.95:(z/B)**4*.35)))*limit(v*2.6)**.8
      return [x,h*(.80+.34*noise(u,v,9,5,41)),z]
    }
    w.skin('heap','earth',dung[1],U,V,(u,v)=>{const n=noise(u,v,70,22,17),q=noise(u,v,25,9,29),p=f(u%1,v);return [p[0],Math.max(0,p[1]+.05*(n-.5)*limit(v*4)),p[2],u*8,v*4,.55+.55*n+.45*q]},{seam:true,poles:true,wear:0,dirt:0,reverse:true})
    for (let i=0;i<w.detail(900,260,0);i++) {
      const r=k=>rnd(w.seed,1200+i*6+k),u=r(0),v=mix(.10,.96,r(1)),p=f(u,v),a=TAU*r(2),l=mix(.05,.20,r(3)**2),y=p[1]+.02
      w.sweep('litter.'+i,'paper',[...straw,dung[3]][i%5],[[p[0],y-.02,p[2]],[p[0]+cos(a)*l*.5,y+.02*r(4),p[2]+sin(a)*l*.5],[p[0]+cos(a)*l,y-.03*r(5),p[2]+sin(a)*l]].map(([x,q,z])=>[Math.max(-A,Math.min(A,x)),Math.max(.004,q),Math.max(-B,Math.min(B,z))]),.003,{n:3,cap:false,wear:0,dirt:0})
    }
  },
  pigSty(w,b,m) {
    const H=m.half,[eb,ef]=m.eaves,zm=(m.back+m.front)/2,top=z=>mix(eb,ef,(z-m.back)/(m.front-m.back))
    const post=(id,x,z,h,k,o={})=>beam(w,id,[x,0,z],[x,h,z],[.09,.09],{side:[1,0,0],color:tone(w,k,oak),key:k,cut:.010,rough:0,...o})
    for (const s of signs) {
      post('rear.'+s,s*H,m.back,eb,s+3);post('front.'+s,s*H,m.front,ef,s+6);post('run.'+s,s*H,m.run,1.0,s+9);post('jamb.'+s,s*m.hole[0]/2,m.front,ef,s+12)
      for (let j=0;j<6;j++) { const y=.10+j*.19;if (y+.09<top(m.back)) board(w,'side.'+s+'.'+j,[s*(H+.02),y,m.back],[s*(H+.02),y,m.front],[.026,.18],s*7+j+20,{side:[1,0,0]});else board(w,'side.'+s+'.'+j,[s*(H+.02),y,mix(m.back,m.front,.42)],[s*(H+.02),y,m.front],[.026,.18],s*7+j+20,{side:[1,0,0]}) }
      for (let j=0;j<7;j++) { const y=.10+j*.19;if (y<ef-.08) board(w,'face.'+s+'.'+j,[s*m.hole[0]/2,y,m.front+.03],[s*H,y,m.front+.03],[.026,.18],s*8+j+40,{side:[0,0,1]}) }
      // Rails of the run, with a gate of the same bars at the front.
      for (let j=0;j<4;j++) pole(w,'rail.'+s+'.'+j,[s*(H+.03),.14+j*.235,m.front+.03],[s*(H+.03),.14+j*.235,m.run+.03],[.030,.026],{color:tone(w,s*4+j+60,oak),key:s*4+j+60,bow:.003,n:w.detail(9,7,5)})
    }
    for (let j=0;j<4;j++) pole(w,'gate.'+j,[-H-.03,.14+j*.235,m.run],[H+.03,.14+j*.235,m.run],[.028,.025],{color:tone(w,j+70,oak),key:j+70,bow:.002,n:w.detail(9,7,5)})
    for (let j=0;j<5;j++) board(w,'back.'+j,[-H,.10+j*.19,m.back-.03],[H,.10+j*.19,m.back-.03],[.026,.18],j+80,{side:[0,0,1]})
    board(w,'lintel',[-m.hole[0]/2,m.hole[1]+.09,m.front+.03],[m.hole[0]/2,m.hole[1]+.09,m.front+.03],[.026,.18],86,{side:[0,0,1]});board(w,'lintel.top',[-m.hole[0]/2,m.hole[1]+.28,m.front+.03],[m.hole[0]/2,m.hole[1]+.28,m.front+.03],[.026,.18],87,{side:[0,0,1]})
    // Thick straw on poles sheds the rain to the back.
    const U=w.detail(44,22,10),V=w.detail(20,10,10),z0=m.back-.12,z1=m.front+.16,roof=(z)=>mix(eb,ef,(z-m.back)/(m.front-m.back))
    for (let i=0;i<4;i++) { const x=(i-1.5)*.58;pole(w,'rafter.'+i,[x,roof(z0)+.02,z0+.04],[x,roof(z1)+.02,z1-.04],[.030,.027],{color:tone(w,i+90,oak),key:i+90,bow:0,n:7}) }
    const X1=H+.12,th=.16
    w.skin('thatch','hay',thatch[1],U,V,(u,v)=>{const q=rnd(w.seed,Math.round(u*U)*31+Math.round(v*V)*7),e=Math.min(u,1-u,v,1-v)*9,x=mix(X1,-X1,u),z=mix(z0,z1,v);return [x,roof(z)+.05+th*limit(e)**.5*(1-.10*q*limit(e)),z,u*5,v*4,.74+.42*q]},{wear:0,dirt:0})
    for (let i=0,n=w.detail(1200,640,180);i<n;i++) {
      const d=k=>rnd(w.seed,21000+i*6+k),x=mix(-X1+.05,X1-.05,(i*.6180340+.03*d(0))%1),z=mix(z0+.07,z1-.07,(i+d(1))/n),g=(ef-eb)/(m.front-m.back),q=Math.hypot(1,g),l=mix(.24,.46,d(2))*w.detail(1,1,1.3),e=Math.min(X1-abs(x),z-z0,z1-z)
      wisp(w,'straw.'+i,[x,roof(z)+.05+th*limit(e*4)**.5*.93,z],[0,1/q,-g/q],{color:thatch[i%5],length:l,width:l*mix(.34,.52,d(3)),angle:(d(4)-.5)*.5,lift:.012+.018*d(5),root:.02,shade:mix(.90,1.12,d(5)),key:i,sag:.05,bound:p=>[softClamp(p[0],-X1,X1,.04*l),Math.min(1.62,p[1]),softClamp(p[2],z0,z1,.04*l)]})
    }
    w.skin('thatch.under','paper',0x5f4e2c,4,4,(u,v)=>{const x=mix(-X1,X1,u),z=mix(z0,z1,v);return [x,roof(z)+.05,z,u*5,v*4,.6]},{normalOffset:sheetThickness,wear:0,dirt:0})
    // Trodden litter and a hollowed trough.
    w.skin('litter','earth',dung[1],w.detail(20,12,6),w.detail(24,14,6),(u,v)=>{const n=noise(u,v,18,20,9);return [mix(H-.05,-H+.05,u),.004+.045*n*limit(Math.min(u,1-u,v,1-v)*8),mix(m.back+.05,m.run-.05,v),u*5,v*8,.6+.6*n]},{wear:0,dirt:0})
    const t=[.52,m.run-.42],s=.40
    for (const q of signs) { board(w,'trough.side.'+q,[t[0]-s,.13,t[1]+q*.12],[t[0]+s,.13,t[1]+q*.12],[.035,.20],q+95,{side:[0,0,1]});board(w,'trough.end.'+q,[t[0]+q*(s-.02),.13,t[1]-.11],[t[0]+q*(s-.02),.13,t[1]+.11],[.035,.20],q+98,{side:[1,0,0]}) }
    board(w,'trough.floor',[t[0]-s+.02,.06,t[1]],[t[0]+s-.02,.06,t[1]],[.21,.03],101,{side:[0,0,1]})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](outdoor(b),b,plan.measures)
}
