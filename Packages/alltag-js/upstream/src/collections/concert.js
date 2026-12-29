import { Matrix4 } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, limit, smooth, curve } from '../skin.js'
import { crafted, beam, block, turned, tone, iron } from '../craft.js'

const {sin,cos,PI,sqrt,max,min,abs}=Math
const brass=0xb58f4a,copper=0xa8623c,black=0x17140f,ivory=0xe9e2cd,cast=0x23211f
const walnut=[0x5c4030,0x664834,0x523829],varnish=[0x8a4a22,0x7d3f1d,0x95532a]

/** Half width of a fiddle body from the lower end (0) to the shoulder (1), 1 at the lower bout. */
function waist(t) {
  const knots=[[0,.0],[.02,.42],[.06,.70],[.14,.93],[.24,1],[.34,.90],[.42,.70],[.50,.62],[.58,.65],[.66,.75],[.74,.78],[.82,.72],[.89,.52],[.95,.28],[1,.12]]
  let i=1;while(i<knots.length-1&&knots[i][0]<t)i++
  const K=j=>knots[max(0,min(knots.length-1,j))],slope=j=>(K(j+1)[1]-K(j-1)[1])/(K(j+1)[0]-K(j-1)[0])
  const [a,p]=K(i-1),[b,q]=K(i),h=b-a,s=limit((t-a)/h)
  if (i===1) return q*sqrt(s)
  const m0=slope(i-1)*h,m1=slope(i)*h
  return (2*s**3-3*s*s+1)*p+(s**3-2*s*s+s)*m0+(3*s*s-2*s**3)*q+(s**3-s*s)*m1
}
function fiddle(w,b,m) {
  const k=m.length/1.78,L=m.body,W=.342*k,D=.105*k,foot=.10*k,color=tone(w,2,varnish),nu=w.detail(28,14,8),nv=w.detail(64,34,16)
  // The instrument is drawn upright, then leans back over its lower end.
  w.frame=new Matrix4().makeRotationX(-m.lean).setPosition(0,foot,.075*k)
  const y=t=>t*L,o={wear:.18,dirt:.06}
  const plate=(id,s,c)=>w.skin(id,'wood',c,nu,nv,(u,v)=>{
    const q=2*u-1,h=waist(v)*W,arch=.026*k*(1-q*q)*sin(PI*min(1,max(0,v)))**.6
    return [q*h,y(v),s*(D+arch),q*h/.28,y(v)/.4,.82+.18*(1-abs(q)**5)]
  },{reverse:s<0,...o})
  plate('front',1,color);plate('back',-1,tone(w,3,varnish))
  for (const s of signs) w.skin('rib.'+s,'wood',tone(w,3,varnish),1,nv,(u,v)=>[s*waist(v)*W*.985,y(v),mix(-D,D,u),u,y(v)/.28,.9],{reverse:s>0,...o})
  for (const s of signs) {
    // Sound holes lie just above the arched front.
    const z=q=>D+.0265*k*(1-(q/.55)**2*.3)+.0008
    w.sweep('hole.'+s,'paint',0x120d09,curve([[.085,.60],[.10,.585],[.092,.56],[.112,.50],[.132,.44],[.122,.415],[.14,.40]].map(([x,t])=>[s*x*k,t*L*.98,z(t)-.003*k]),w.detail(20,12,6)),t=>[.0085*k*(.6+.8*sin(PI*t)),.0015],{n:w.detail(8,6,4),normal:[1,0,0]})
  }
  // Neck, fingerboard, scroll, tail piece, bridge and four strings.
  const top=m.length-foot,fb=.045*k
  w.sweep('neck','wood',color,[[0,L-.02,-.01*k],[0,L+.10*k,.0],[0,top-.24*k,-.006*k],[0,top-.18*k,-.012*k]],t=>[mix(.034,.024,t)*k,mix(.034,.020,t)*k],{n:w.detail(14,10,6),normal:[1,0,0],...o})
  const board=w.detail(8,5,3)
  w.skin('fingerboard','wood',0x1d1712,board,1,(u,v)=>{const q=2*u-1,h=mix(.050,.026,v)*k;return [q*h,mix(L*.70,top-.18*k,v),fb+mix(D-.02*k,.0,v)+.012*k*(1-q*q)+.012*k,u,v*4,1]},{wear:.05})
  w.skin('fingerboard.under','wood',0x1d1712,1,1,(u,v)=>{const q=1-2*u,h=mix(.050,.026,v)*k;return [q*h,mix(L*.70,top-.18*k,v),fb+mix(D-.02*k,.0,v)+.002*k,u,v*4,.7]},{wear:.05})
  w.sweep('pegbox','wood',color,[[0,top-.19*k,-.008*k],[0,top-.10*k,-.018*k],[0,top-.05*k,-.030*k]],[.026*k,.026*k],{n:w.detail(12,8,6),normal:[1,0,0],...o})
  w.sweep('scroll','wood',color,path(w.detail(34,18,9),t=>{const a=-.3+t*TAU*1.35,r=mix(.036,.006,t)*k;return [0,top-.036*k+r*cos(a),-.028*k+r*sin(a)]}),t=>[mix(.026,.034,t)*k,mix(.011,.007,t)*k],{n:w.detail(10,7,5),normal:[1,0,0],...o})
  for (let i=0;i<4;i++) {
    const s=i%2?1:-1,Y=top-(.17-.028*i)*k
    turned(w,'peg.'+i,'wood',0x201812,[[0,-.045*k],[.005*k,-.045*k],[.006*k,.032*k],[.017*k,.040*k],[.019*k,.056*k],[.010*k,.066*k],[0,.066*k]].map(([r,h])=>[r,h]),{at:[s*.02*k,Y,-.016*k],axis:'x',n:w.detail(12,8,6)})
    const x=(i-1.5)
    w.sweep('string.'+i,'steel',0x8c8a84,[[x*.013*k,L*.17,D+.045*k],[x*.027*k,L*.43,D+.112*k],[x*.010*k,top-.18*k,fb+.022*k]],.0016*k+.0004,{n:4,cap:false})
  }
  w.skin('bridge','wood',0xb98f5c,1,w.detail(8,5,3),(u,v)=>[mix(-1,1,u)*mix(.062,.040,v)*k,L*.43,D+mix(.020,.110,v)*k,u,v,1],{})
  w.skin('bridge.back','wood',0xb98f5c,1,w.detail(8,5,3),(u,v)=>[mix(1,-1,u)*mix(.062,.040,v)*k,L*.43+.007*k,D+mix(.020,.110,v)*k,u,v,.8],{})
  w.sweep('tail','wood',0x1d1712,[[0,L*.015,D+.004],[0,L*.06,D+.030*k],[0,L*.18,D+.044*k]],t=>[mix(.014,.034,t)*k,.007*k],{n:w.detail(10,8,5),normal:[1,0,0]})
  w.frame=null
  // Folding stand: two feet, a cradle and a back rest.
  const tube=(id,points,r=.0085)=>w.sweep(id,'steel',cast,points.map(p=>p.map(v=>v*k)),r*k**.5,{n:w.detail(10,7,5),wear:.3})
  for (const s of signs) {
    tube('stand.'+s,[[s*.26,.0075,.22],[s*.18,.05,.14],[s*.13,.095,.02],[s*.18,.05,-.12],[s*.26,.0075,-.18]])
    tube('cradle.'+s,[[s*.13,.095,.02],[s*.12,.10,.10],[s*.11,.115,.20],[s*.105,.16,.225]])
    tube('rest.'+s,[[s*.05,.095,-.04],[s*.05,.50,-.215],[s*.12,.70,-.255],[s*.20,.76,-.225]])
  }
  tube('cross',[[-.13,.095,.02],[0,.09,.0],[.13,.095,.02]]);tube('cross.back',[[-.05,.50,-.215],[.05,.50,-.215]])
  for (const s of signs) tube('strut.'+s,[[s*.13,.095,.02],[s*.05,.095,-.04]])
}
const emitters={
  doubleBass:fiddle,cello:fiddle,
  musicStand(w,b,m) {
    const o={n:w.detail(12,8,5),wear:.2}
    for (let i=0;i<3;i++) { const a=i*TAU/3,at=(r,y)=>[r*sin(a),y,r*cos(a)]; w.sweep('foot.'+i,'steel',cast,curve([at(.012,.13),at(.07,.12),at(.15,.055),at(.21,.012),at(.247,.005)],w.detail(16,9,5)),t=>[mix(.012,.010,t),mix(.014,.009,t)],o) }
    turned(w,'stem','steel',cast,[[0,.09],[.022,.10],[.024,.13],[.014,.16],[.011,.20],[.011,.70],[.017,.71],[.019,.75],[.013,.77],[.0085,.78],[.0085,m.pivot-.03],[.014,m.pivot-.02],[.014,m.pivot+.004],[0,m.pivot+.006]],{n:w.detail(20,14,8)})
    turned(w,'screw','brass',brass,[[0,0],[.005,0],[.005,.018],[.013,.020],[.013,.030],[0,.030]],{at:[.014,.73,0],axis:'x',n:w.detail(14,10,6)})
    w.rig='desk'
    const [X,Zd]=m.desk,c=tone(w,1,walnut)
    b.box('desk','wood',[0,.012,0],[X,.012,Zd],{rig:'desk',color:c,radius:.003})
    beam(w,'ledge',[-X/2,.026,Zd/2-.010],[X/2,.026,Zd/2-.010],[.018,.032],{color:c,rough:0,cut:.004})
    beam(w,'batten',[-.03,0,-.12],[-.03,0,.12],[.03,.014],{side:[1,0,0],color:c,rough:0});beam(w,'batten.2',[.03,0,-.12],[.03,0,.12],[.03,.014],{side:[1,0,0],color:c,rough:0})
    // Two open pages of a part.
    for (const s of signs) {
      w.skin('page.'+s,'paper',0xefe6cf,w.detail(8,4,2),1,(u,v)=>{const x=s*mix(.004,.225,s>0?u:1-u),q=abs(x)/.225;return [x,.0195+.010*sin(PI*q)*(1-q)+.001,mix(.125,-.155,v),u,v,1]},{})
      if (w.lod==='near') for (let i=0;i<8;i++) b.box('staff.'+s+'.'+i,'paint',[s*.122,.0222+.0040*sin(PI*.5),-.135+i*.032],[.17,.0006,.010],{rig:'desk',color:0x8d8675,radius:0})
    }
    w.rig='fixed'
  },
  conductorStand(w,b,m) {
    const D=m.deck,c=tone(w,2,walnut)
    block(w,'plinth','wood',c,[[0,.60,.52],[.03,.60,.52],[.035,.585,.505],[D-.035,.585,.505]],{cut:.004})
    b.box('deck','wood',[0,D-.0175,0],[1.24,.035,1.08],{color:tone(w,3,walnut),radius:.006})
    b.box('carpet','cloth',[0,D+.002,0],[1.06,.008,.92],{color:0x6d2a24,radius:.002})
    for (const s of signs) {
      turned(w,'post.'+s,'brass',brass,[[.030,D],[.030,D+.012],[.014,D+.024],[.012,D+.06],[.012,m.rail-.03],[.020,m.rail-.02],[.022,m.rail],[.016,m.rail+.016],[0,m.rail+.022]],{at:[s*.56,0,-.49],n:w.detail(20,14,8)})
      turned(w,'post.rear.'+s,'brass',brass,[[.030,D],[.030,D+.012],[.014,D+.024],[.012,D+.06],[.012,m.rail-.03],[.020,m.rail-.02],[.022,m.rail],[.016,m.rail+.016],[0,m.rail+.022]],{at:[s*.56,0,.30],n:w.detail(20,14,8)})
      for (const [i,y] of [.62,m.rail-.02].entries()) b.rod('rail.side.'+s+'.'+i,'brass',[s*.56,y,-.49],[s*.56,y,.30],.011,{color:brass})
    }
    for (const [i,y] of [.62,m.rail-.02].entries()) b.rod('rail.'+i,'brass',[-.56,y,-.49],[.56,y,-.49],.011,{color:brass})
    b.rod('desk.stem','brass',[0,D,-.42],[0,m.desk-.02,-.42],.014,{color:brass})
    turned(w,'desk.foot','brass',brass,[[.09,D+.006],[.09,D+.018],[.03,D+.03],[.018,D+.06]],{at:[0,0,-.42],n:w.detail(24,16,10)})
    beam(w,'desk',[0,m.desk+.085,-.545],[0,m.desk-.040,-.265],[.62,.018],{side:[1,0,0],color:tone(w,5,walnut),rough:0})
    beam(w,'desk.ledge',[-.31,m.desk-.024,-.262],[.31,m.desk-.024,-.262],[.022,.040],{color:tone(w,5,walnut),rough:0})
  },
  kettleDrum(w,b,m) {
    const n=w.detail(64,36,20),R=m.radius,H=m.head
    const bowl=path(w.detail(22,12,6),t=>{const a=t*PI/2;return [R*sin(a)**.92,H-.04-m.bowl*cos(a)]})
    turned(w,'kettle','brass',copper,bowl,{crisp:false,n,wear:.25,light:(u,r,y)=>.94+.06*sin(u*TAU*23+y*50)*(w.lod==='near'?1:0)})
    turned(w,'hoop','steel',iron,[[R+.002,H-.045],[R+.016,H-.045],[R+.016,H-.008],[R+.010,H-.002],[R-.004,H-.002],[R-.004,H-.012]],{n})
    turned(w,'head','paper',0xdccfae,[[R-.003,H-.004],[R*.6,H-.003],[0,H-.003]],{n,wear:0,dirt:0,light:(u,r)=>.93+.07*limit(1-abs(r/R-.72)*4)})
    for (let i=0;i<6;i++) {
      const a=(i+.5)*TAU/6,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      b.rod('screw.'+i,'steel',at(R+.026,H-.16),at(R+.026,H+.012),.006,{color:iron})
      beam(w,'lug.'+i,at(R-.02,H-.15),at(R+.034,H-.15),[.026,.018],{side:[0,1,0],name:'steel',color:cast,rough:0})
      beam(w,'clamp.'+i,at(R+.004,H-.020),at(R+.036,H-.020),[.022,.014],{side:[0,1,0],name:'steel',color:cast,rough:0})
      const q=[cos(a),0,-sin(a)],p=at(R+.026,H+.024);w.sweep('handle.'+i,'steel',cast,path(w.detail(12,8,6),t=>[p[0]+q[0]*.022*cos(t*TAU),p[1]+.014*sin(t*TAU),p[2]+q[2]*.022*cos(t*TAU)]),.0045,{closed:true,n:w.detail(8,6,4),normal:[sin(a),0,cos(a)]})
    }
    for (let i=0;i<3;i++) {
      const a=i*TAU/3,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      w.sweep('leg.'+i,'steel',cast,curve([at(R-.01,H-.13),at(.355,.52),at(.30,.36),at(.20,.24),at(.24,.10),at(.305,.004)],w.detail(24,14,8)),[.012,.009],{n:w.detail(10,8,5),normal:[cos(a),0,-sin(a)],wear:.3})
      b.rod('brace.'+i,'steel',at(0,.245),at(.205,.245),.007,{color:cast})
    }
    turned(w,'boss','steel',cast,[[0,.225],[.026,.225],[.030,.235],[.030,.255],[.026,.265],[0,.265]],{n:w.detail(20,14,8)})
  },
  concertHarp(w,b,m) {
    const gold=0xb8934c,c=tone(w,2,varnish),H=m.height,o={wear:.15}
    // Fluted column at -Z, sounding box at +Z, curved neck between them.
    block(w,'base','wood',c,[[0,.20,.29,0,-.21],[.03,.205,.295,0,-.21],[.06,.18,.275,0,-.21],[.13,.165,.265,0,-.21],[.15,.15,.25,0,-.225]],{cut:.02,...o})
    for (let i=0;i<7;i++) { const s=(i-3)/3;beam(w,'pedal.'+i,[s*.13,.055,-.02],[s*.16,.045,.10],[.018,.010],{name:'brass',color:brass,rough:0}) }
    turned(w,'column.foot','brass',gold,[[.062,.14],[.070,.16],[.060,.18],[.064,.21],[.046,.26],[.040,.28]],{at:[0,0,-.42],n:w.detail(28,18,10)})
    w.skin('column','brass',gold,w.detail(56,28,12),w.detail(6,3,1),(u,v)=>{const a=u*TAU,k=w.lod==='far'?0:.5-.5*cos(14*a),r=.036*(1-.12*k);return [r*sin(a),mix(.27,H-.20,v),-.42+r*cos(a),u,v*5,1-.25*k]},{seam:true})
    turned(w,'crown','brass',gold,[[.038,H-.21],[.050,H-.20],[.044,H-.18],[.052,H-.12],[.074,H-.04],[.078,H-.02],[.066,H-.012],[.020,H-.008],[0,H+.02]],{at:[0,0,-.42],n:w.detail(32,20,12),light:(u,r)=>r>.045?.86+.14*cos(u*TAU*12):1})
    // Half-round sounding box, wide at the foot.
    const A=[.14,-.04],B=[1.44,.40],n=w.detail(20,12,6),run=w.detail(12,6,3),dir=[(B[1]-A[1]),(B[0]-A[0])]
    const l=Math.hypot(...dir),ny=-dir[0]/l,nz=dir[1]/l // points away from the strings
    const at=(v,x,d)=>[x,mix(A[0],B[0],v)+ny*d,mix(A[1],B[1],v)+nz*d]
    const wide=v=>mix(.205,.060,v)
    w.skin('box','wood',c,n,run,(u,v)=>{const a=u*PI,q=wide(v);return [...at(v,-q*cos(a),q*.95*sin(a)),u*2,v*5,.85+.15*sin(a)]},{reverse:true,...o})
    w.skin('board','wood',0xc79f63,w.detail(6,4,2),run,(u,v)=>[...at(v,mix(-1,1,u)*wide(v),-.004),u*1.4,v*5,1],{...o})
    for (const v of [0,1]) w.skin('box.end.'+v,'wood',c,n,1,(u,k)=>{const a=u*PI,q=wide(v)*k;return [...at(v,-q*cos(a),q*.95*sin(a)),u,k,.8]},{reverse:v===0,centre:true})
    const neck=curve([[0,1.46,.405],[0,1.545,.36],[0,1.50,.18],[0,1.43,.0],[0,1.47,-.18],[0,1.63,-.34],[0,1.70,-.42]],w.detail(40,22,10))
    w.sweep('neck','wood',c,neck,t=>[.026,.050+.012*sin(PI*t)],{n:w.detail(14,10,6),normal:[1,0,0],...o})
    w.sweep('plate','brass',brass,neck.map(([x,y,z])=>[x-.028,y-.012,z]),[.003,.030],{n:w.detail(8,6,4),normal:[1,0,0]})
    const N=w.detail(m.strings,24,10)
    for (let i=0;i<N;i++) {
      const v=mix(.05,.95,i/(N-1)),low=at(v,0,-.006),q=neck[Math.round(mix(neck.length*.80,neck.length*.03,i/(N-1)))]
      b.rod('string.'+i,'steel',low,[-.031,q[1]-.02,q[2]],mix(.0015,.0007,i/(N-1)),{color:i%7===0?0xa83a2e:i%7===3?0x24304f:0xd8cfb8,n:4})
      if (w.lod==='near') b.rod('pin.'+i,'brass',[-.040,q[1]-.012,q[2]],[-.028,q[1]-.012,q[2]],.004,{color:brass,n:8})
    }
  },
  grandPiano(w,b,m) {
    const [y0,y1]=m.case,F=.78,T=-1.03,nz=w.detail(48,26,14),paint={wear:.05,dirt:.03}
    // Right edge of the case: straight at the keys, then the bent side to the narrow tail.
    const right=z=>{const t=limit((.30-z)/(.30-T));return z>.30?.745:mix(.745,-.18,smooth(0,.92,t))-(t>.90?.42*(1-sqrt(max(0,1-((t-.90)/.10)**2))):0)}
    const left=z=>{const t=limit((T+.12-z)/.12);return -.745+.10*(1-sqrt(max(0,1-t*t)))}
    const Zs=path(nz,t=>mix(F,T,t<.5?t:t)),row=(i,k)=>k?right(Zs[i]):left(Zs[i])
    const cap=(id,y,up,name='paint',color=black,inset=0,o=paint)=>w.skin(id,name,color,w.detail(8,5,3),nz,(u,v,i,j)=>[mix(row(j,0)+inset,row(j,1)-inset,u),y,Zs[j],u*3,Zs[j]*2,1],{reverse:!up,...o})
    const wall=(id,k,ya,yb,off,name='paint',color=black)=>w.skin(id,name,color,nz,1,(u,v,i,j)=>[row(i,k)+off,mix(ya,yb,v),Zs[i],Zs[i]*2,v,1],{reverse:!k,...paint})
    cap('bottom',y0+.03,false);wall('side.right',1,y0+.03,y1-.02,0);wall('side.left',0,y0+.03,y1-.02,0)
    w.skin('tail','paint',black,1,1,(u,v)=>[mix(right(T),left(T),u),mix(y0+.03,y1-.02,v),T,u,v,1],paint)
    // Rim, iron plate, sounding board and strings below the lid.
    cap('board',y1-.13,true,'wood',0xc49a5c,.02);wall('inner.right',1,y1-.02,y1-.13,-.03);wall('inner.left',0,y1-.02,y1-.13,.03)
    for (const k of [0,1]) w.sweep('rim.'+k,'paint',black,Zs.map((z,i)=>[row(i,k)+(k?-.015:.015),y1-.018,z]),[.016,.010],{n:w.detail(6,5,4),normal:[1,0,0],...paint})
    beam(w,'rim.tail',[left(T),y1-.018,T+.012],[right(T),y1-.018,T+.012],[.026,.020],{name:'paint',color:black,rough:0,...paint})
    for (let i=0;i<5;i++) { const x=mix(-.60,.60,i/4),z=T+.10+max(0,(x+.25))*1.02;beam(w,'plate.'+i,[x,y1-.085,.42],[mix(x,-.45,.35),y1-.085,min(.20,z)],[.034,.026],{name:'brass',color:0xb08b45,rough:0}) }
    beam(w,'plate.front',[-.70,y1-.090,.43],[.70,y1-.090,.43],[.10,.022],{side:[0,0,1],name:'brass',color:0xb08b45,rough:0})
    const N=w.detail(56,22,8);for (let i=0;i<N;i++) { const t=i/(N-1),x=mix(-.66,.66,t),end=mix(-.94,.22,t**.72);b.rod('string.'+i,'steel',[x,y1-.072,.40],[mix(x,-.40,.16*(1-t)),y1-.072,end],mix(.0018,.0008,t),{color:t<.3?0xa86a3c:0xb8b6ae,n:4}) }
    // Keys, cheeks, fall board and key slip.
    b.box('keybed','paint',[0,.665,.90],[1.49,.05,.30],{color:black,radius:.004})
    for (const s of signs) block(w,'cheek.'+s,'paint',black,[[.64,.060,.135,s*.685,.915],[.79,.060,.135,s*.685,.915],[.80,.055,.13,s*.685,.915]],{cut:.006,...paint})
    b.box('slip','paint',[0,.700,1.040],[1.26,.05,.020],{color:black,radius:.003});b.box('fall','paint',[0,.80,.79],[1.26,.16,.025],{color:black,radius:.004})
    b.box('felt','cloth',[0,.7365,.808],[1.235,.004,.008],{color:0x7c1f1f,radius:0})
    if (w.lod==='far') b.box('ivories','enamel',[0,.7135,.92],[1.235,.022,.225],{color:ivory,radius:0})
    else for (let i=0;i<52;i++) b.box('key.'+i,'enamel',[(i-25.5)*.02375,.7135,.92],[.0229,.022,.225],{color:ivory,radius:w.lod==='near'?.0012:0})
    for (let i=0;i<51;i++) if (w.lod!=='far'&&[0,2,3,5,6].includes((i+5)%7)) b.box('sharp.'+i,'paint',[(i-25)*.02375,.7295,.881],[.011,.013,.140],{color:black,radius:w.lod==='near'?.0015:0})
    // Music desk, turned legs and pedals.
    beam(w,'desk',[0,y1-.01,.50],[0,y1+.0,.32],[.72,.012],{side:[1,0,0],name:'paint',color:black,rough:0,...paint})
    for (const [i,[x,z]] of [[-.62,.62],[.62,.62],[-.38,-.80]].entries()) turned(w,'leg.'+i,'paint',black,[[.012,.0],[.030,.012],[.030,.045],[.018,.055],[.036,.075],[.040,.10],[.034,.12],[.050,.40],[.062,.50],[.050,.52],[.066,.535],[.070,.56],[.074,.57],[.074,.655]],{at:[x,0,i===2?-.98:z],n:w.detail(28,18,10),...paint})
    for (const s of signs) b.rod('lyre.'+s,'brass',[s*.05,.10,.42],[s*.075,.66,.42],.008,{color:brass})
    b.box('lyre.foot','paint',[0,.115,.44],[.24,.045,.10],{color:black,radius:.006});for (const s of signs) b.box('pedal.'+s,'brass',[s*.05,.098,.52],[.038,.010,.11],{color:brass,radius:.004})
    // The lid turns about the bass side; its own frame starts at the hinge.
    w.rig='lid'
    const lid=(id,y,up)=>w.skin(id,'paint',black,w.detail(8,5,3),nz,(u,v,i,j)=>[mix(row(j,0)-.006,row(j,1)+.006,u)+.745,y,Zs[j],u*3,Zs[j]*2,1],{reverse:!up,...paint})
    lid('lid.top',.028,true);lid('lid.under',.006,false)
    for (const k of [0,1]) w.skin('lid.edge.'+k,'paint',black,nz,1,(u,v,i)=>[row(i,k)+(k?.006:-.006)+.745,mix(.006,.028,v),Zs[i],Zs[i]*2,v,1],{reverse:!k,...paint})
    for (const [i,z] of [F,T].entries()) w.skin('lid.end.'+i,'paint',black,1,1,(u,v)=>[mix(left(z),right(z),u)+.745,mix(.006,.028,v),z,u,v,1],{reverse:i===1,...paint})
    w.rig='fixed'
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
