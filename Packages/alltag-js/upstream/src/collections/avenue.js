import { paintOf } from '../geometry.js'
import { TAU, mix, path, rnd, curve } from '../skin.js'
import { beam } from '../craft.js'
import { dressed, placed, quads, lettering, measure, spun, slab, rod, wire, ring, flow } from '../still.js'
import { signs, swell, volute, girdle, relief, fielded, bricks, taper, figure, roman, spade } from './avenue-parts.js'
import { clockCase, lampFrame, kioskFrame } from './avenue-plans.js'
import { X, Y, Z } from '../math.js'

const {sin,cos,tan,PI,round,floor,max,min,hypot}=Math
const cast=0x3a4541,brass=0xb08a45,gilt=0xc09a4a,ink=0x211f1d,opal=0xe9e4d6

const ball=(w,r)=>path(w.detail(12,7,4),t=>[r*sin(PI*t),-r*cos(PI*t)])
/** One white dial with its track, hours and hands, facing +Z in the frame of the case. */
function dial(w,b,m,c,side) {
  const R=m.radius,z=c.face,near=w.lod==='near',far=w.lod==='far',lift=near?.0012:far?.005:.0025,n=w.detail(120,60,40),q=(r,a,k=1)=>[r*sin(a),r*cos(a),z+lift*k]
  w.skin(side+'.dial','china',0xf0ebdc,n,1,(u,v)=>{const a=u*TAU,r=mix(R*1.02,0,v);return [r*sin(a),r*cos(a),z,.5+.2*r*sin(a),.5+.2*r*cos(a),1]},{seam:true,reverse:true,wear:0,dirt:.02})
  const band=(r0,r1)=>path(n-1,k=>k).map((_,i)=>[q(r0,i*TAU/n),q(r0,(i+1)*TAU/n),q(r1,(i+1)*TAU/n),q(r1,i*TAU/n)])
  // Both edges of the minute track are fine rings, every fifth stroke is a block.
  const marks=far?band(R*.925,R*.955):[...band(R*.918,R*.924),...band(R*.966,R*.972)]
  if (!far) for (let i=0;i<60;i++) {const a=i*TAU/60,h=i%5?.0042:.0135;marks.push([q(R*.921,a-h),q(R*.921,a+h),q(R*.969,a+h*.95),q(R*.969,a-h*.95)])}
  if (near) marks.push(...band(R*.532,R*.536))
  for (let i=1;i<=12;i++) {
    const a=i*TAU/12
    if (far) {const h=i%3?.035:.055;marks.push([q(R*.63,a-h),q(R*.63,a+h),q(R*.87,a+h*.8),q(R*.87,a-h*.8)])}
    else if (m.numerals) marks.push(...figure(String(i),R*.225,(x,y)=>[R*.755*sin(a)+x,R*.755*cos(a)+y,z+lift],{n:near?28:8}))
    else {const H=R*.29;marks.push(...roman(i,(x,y)=>q(R*.60+y*H,a+x*H/(R*.755)),1.12))}
  }
  quads(w,side+'.marks','lacquer',ink,marks)
  const t=Math.min(.003,.002+.002*R)
  for (const [hand,L,stem,leaf,at,k] of [['Hour',.56*R,.017*R,.075*R,.30*R,34],['Minute',.90*R,.012*R,.044*R,.62*R,34]])
    b.plate(side+hand+'.hand','lacquer',spade(L,stem,leaf,at,w.detail(k,10,6)),t,{rig:side+hand,color:ink,bevel:.0006})
  // Moving parts are drawn in the frame of their own rig, not in the seat of the case.
  const {frame}=w;w.frame=null;w.rig=side+'Minute';spun(w,side+'.boss','brass',brass,[[.034*R,-.0135],[.034*R,.002],[.030*R,.005],[.018*R,.0065],[0,.0075]],{axis:'z',n:w.detail(28,16,10)});w.rig='fixed';w.frame=frame
}
function dialClock(w,b,m) {
  const c=clockCase(m),R=m.radius,o=c.rim,F=c.front,f=c.face,n=w.detail(112,64,40),iron={wear:.1,dirt:.04},e=o-R,wall=m.mount===0
  // Moulded ring from the wall or the middle of the drum round to the dial.
  const lip=[[o-.24*e,F-.42*(F-f)],...swell([o-.24*e,F-.42*(F-f)],[o-.42*e,F],.10*e,w.detail(6,3,1)).slice(1),[o-.56*e,F],[o-.58*e,F-.14*(F-f)],[o-.66*e,F-.14*(F-f)],...swell([o-.68*e,F-.22*(F-f)],[o-.90*e,f+.004],-.05*e,w.detail(6,3,1)),[o-.98*e,f+.003],[o-1.02*e,f-.004]]
  const flank=far=>far?[[o,f-.006]]:[[o-.05*e,f-.012],[o,f-.006],[o,f+.12*(F-f)],[o-.06*e,f+.20*(F-f)],[o-.10*e,f+.36*(F-f)]]
  const half=[...flank(w.lod==='far'),...lip],body=wall?[[0,0],[o*.985,0],[o*.985,.012],[o-.10*e,.018],[o-.12*e,f*.55],[o-.10*e,f-.020],...half]:[[o-.10*e,0],[o-.10*e,f-.018],...half]
  const seated=draw=>placed(w,c.centre,[0,m.mount===1?PI/2:0,0],draw)
  seated(()=>{
    spun(w,'rim.front','lacquer',cast,body,{axis:'z',n,...iron})
    spun(w,'bezel.front','brass',brass,[[R*1.012,f+.001],[R*1.012,f+.006],[R*1.002,f+.0075],[R*.990,f+.006],[R*.988,f-.001]],{axis:'z',n,wear:.05})
    dial(w,b,m,c,'front')
  })
  if (!wall) placed(w,c.centre,[0,(m.mount===1?PI/2:0)+PI,0],()=>{
    if (m.faces===2) {
      spun(w,'rim.rear','lacquer',cast,body,{axis:'z',n,...iron})
      spun(w,'bezel.rear','brass',brass,[[R*1.012,f+.001],[R*1.012,f+.006],[R*1.002,f+.0075],[R*.990,f+.006],[R*.988,f-.001]],{axis:'z',n,wear:.05})
      dial(w,b,m,c,'rear')
    } else {
      // A single dial closes at the back with a dished cover and a door for the works.
      spun(w,'cover','lacquer',cast,[[o-.10*e,0],[o-.10*e,f-.018],...flank(w.lod==='far'),[o-.24*e,f+.4*(F-f)],[o-.5*e,f+.5*(F-f)],[R*.80,F-.40*(F-f)],[R*.79,F],[R*.75,F],[R*.74,F-.45*(F-f)],[R*.10,F-.45*(F-f)],[R*.09,F-.1*(F-f)],[0,F-.05*(F-f)]],{axis:'z',n,...iron})
    }
  })
  const r=.013+.012*R,g={n:w.detail(16,9,6),...iron},[,yc,zc]=c.centre
  if (wall) {
    if (w.lod!=='far') for (let i=0;i<4;i++) {const a=(i+.5)*PI/2;spun(w,'screw.'+i,'brass',brass,[[.05*e+.004,F-.0005],[.05*e+.004,F+.0],[0,F+.0]].map(([p,z])=>[p,z-.0006]),{at:[(o-.49*e)*sin(a),yc+(o-.49*e)*cos(a),.0008],axis:'z',n:10})}
  } else if (m.mount===1) {
    // Wall plate, arm over the case, hanger strap and scrolls in the corner.
    const ya=c.arm,h=.05+.05*R,top=ya+c.cap,low=yc+.08*o,k=w.detail(10,5,3),e=.55*h
    // Straight sides with a shoulder and a round head at either end.
    const head=path(k,t=>[h*.72*cos(t*PI/2),e+h*.72*sin(t*PI/2)*.6]),q0=[[h,0],[h*.72,e*.30],...head.map(([x,y])=>[x,y-e*.45])],lift=max(...q0.map(p=>p[1]))
    const edge=[...q0.map(([x,y])=>[x,low+lift-y]).reverse(),...q0.map(([x,y])=>[x,top-lift+y])];b.plate('plate','lacquer',[...edge,...edge.map(([x,y])=>[-x,y]).reverse()].filter(([x,y],i,l)=>i===0||hypot(x-l[i-1][0],y-l[i-1][1])>1e-5),.016,{at:[0,0,.008],color:cast,bevel:.003})
    for (const [i,y] of [low+.17*o,ya-.36*o].entries()) if (w.lod!=='far') spun(w,'bolt.'+i,'lacquer',cast,[[.012,.015],[.012,.022],[.008,.027],[0,.028]],{at:[0,y,0],axis:'z',n:w.detail(6,6,5)})
    spun(w,'socket','lacquer',cast,[[r*2.4,.014],[r*2.4,.022],[r*1.7,.032],[r*1.35,.05],[r*1.6,.056],[r*1.6,.066],[r,.07]],{at:[0,ya,0],axis:'z',n:w.detail(24,14,8),...iron})
    const end=zc+r*4.2;rod(w,'arm','lacquer',cast,[0,ya,.03],[0,ya,end],r,g)
    spun(w,'arm.knob','lacquer',cast,[[r,end-.004],[r*1.35,end],[r*1.35,end+r*.4],[r*.8,end+r*.7],...path(w.detail(8,5,3),t=>[r*1.4*sin(mix(.6,PI,t)),end+r*1.9-r*1.4*cos(mix(.6,PI,t))])],{at:[0,ya,0],axis:'z',n:w.detail(24,14,8),...iron})
    spun(w,'strap','lacquer',cast,[[r*1.45,2*o-.012*R-.02*e],[r*2.2,2*o-.03*e],[r*2.2,2*o+.008],[r*1.3,2*o+.016],[r*1.2,ya-r*1.2]],{at:[0,0,zc],n:w.detail(24,14,8),...iron})
    rod(w,'collar','lacquer',cast,[0,ya,zc-r*1.7],[0,ya,zc+r*1.7],r*1.45,{...g,n:w.detail(24,14,8)})
    // The main scroll keeps clear of the case on its way to the arm.
    const S=.62*r,around=a=>[0,yc+(o+.022+S)*sin(a),zc-(o+.022+S)*cos(a)],reachA=t=>mix(.35,1.02,t)
    const steps=w.detail(26,14,7),curveIn=[[0,around(.35)[1]-.10*o,.012],...path(2,t=>around(reachA(t))),[0,ya-r*.7,around(1.02)[2]+.20*o]]
    wire(w,'scroll','lacquer',cast,curveIn,S,{steps,n:w.detail(10,6,4),...iron})
    const corner=around(.80),q=min(.42*(ya-corner[1]),.30*corner[2]+.02);if (q>.018) {
      const at=[0,ya-r*.8-q-S*.3,.020+q+S*.4]
      w.sweep('volute','lacquer',cast,volute(at,Z,Y,q,q*.20,PI*.5,-1.6,w.detail(44,22,10)),t=>mix(S*.95,S*.55,t),{n:w.detail(9,6,4),normal:X,...iron})
      spun(w,'volute.eye','lacquer',cast,ball(w,S*1.6),{at:volute(at,Z,Y,q,q*.20,PI*.5,-1.6,1)[1],axis:'x',crisp:false,n:w.detail(14,8,5)})
    }
  } else {
    const T=2*o+m.drop,s=2*o-.02*e
    spun(w,'saddle','lacquer',cast,[[r*3.0,s-.05*e-.004],[r*3.0,s+.010],[r*2.2,s+.018],[r*1.5,s+.034],[r*1.9,s+.042],[r*1.9,s+.050],[r,s+.058]],{at:[0,0,0],n:w.detail(28,16,8),...iron})
    rod(w,'tube','lacquer',cast,[0,s+.04,0],[0,T-.02,0],r,g)
    spun(w,'rose','lacquer',cast,[[r,T-.062],[r*1.6,T-.056],[r*1.7,T-.046],[r*1.5,T-.040],[r*2.6,T-.026],[r*4.2,T-.014],[r*4.4,T-.008],[r*4.4,T],[0,T]],{n:w.detail(32,18,10),...iron})
    // Two small volutes brace the tube on the shoulders of the case.
    const q=min(.17*R,.36*m.drop)
    for (const i of signs) {
      const a=.36,foot=[i*(o-.02*e)*sin(a),yc+(o-.02*e)*cos(a),0],at=[i*(r+q*.62),s+.060+q*1.0,0]
      wire(w,'brace.'+i,'lacquer',cast,[foot,[i*(r+q*1.45),mix(foot[1],at[1],.45),0],...volute(at,[i,0,0],Y,q*.62,q*.16,0,1.35,w.detail(12,9,6))],r*.42,{steps:w.detail(48,24,11),n:w.detail(9,6,4),normal:Z,...iron})
      if (w.lod!=='far') spun(w,'brace.foot.'+i,'lacquer',cast,[[r*.9,-.010],[r*.9,.002],[r*.5,.007],[r*.4,.012]],{at:[foot[0],foot[1]+.004,0],n:w.detail(14,8,5)})
    }
  }
}

function arcLamp(w,b,m) {
  const f=lampFrame(m),k=f.k,o={wear:.14,dirt:(x,y)=>.08+.4*Math.exp(-y/.10)},n=w.detail(48,28,14),far=w.lod==='far',H=f.spring,B=f.base
  // Square plinth, round pedestal with a door, moulded shoulder.
  slab(w,'plinth','lacquer',cast,[B,B],[0,.075*k],{r:.02,ease:.006,...o})
  slab(w,'plinth.step','lacquer',cast,[B*.88,B*.88],[.075*k,.12*k],{r:.03,ease:.010,...o})
  const P=.158*k,y=v=>v*k
  spun(w,'pedestal','lacquer',cast,[[.235*k,y(.12)],[.235*k,y(.15)],...swell([.228*k,y(.16)],[.180*k,y(.225)],.012*k,w.detail(6,3,1)),[.180*k,y(.24)],[P,y(.255)],[P,y(.98)],[.178*k,y(.995)],[.186*k,y(1.015)],[.178*k,y(1.035)],[.168*k,y(1.04)],...swell([.168*k,y(1.05)],[.108*k,y(1.21)],-.018*k,w.detail(8,4,1)),[.108*k,y(1.225)],[.122*k,y(1.24)],[.122*k,y(1.265)],[.100*k,y(1.28)]],{n,...o})
  if (!far) {
    // Curved plates follow the pedestal, the door carries hinges and a knob.
    const plate=(id,a0,half,y0,y1,t)=>{
      const s=w.detail(10,5,1),rows=[[0,0],[0,t],[.006,t],[.012,t*.45]]
      const at=(u,v,[d,h])=>{const a=a0+(half-d/P)*(2*u-1),r=P+h;return [r*sin(a),mix(y0+d,y1-d,v),r*cos(a),r*a/.28,mix(y0,y1,v)/.28,1]}
      w.skin(id,'lacquer',cast,s,1,(u,v)=>at(u,v,rows[3]),o)
      for (const e of [0,1]) {w.skin(id+'.side.'+e,'lacquer',cast,1,3,(_,v,i,j)=>at(e,e?i:1-i,rows[j]),o);w.skin(id+'.edge.'+e,'lacquer',cast,s,3,(u,_,i,j)=>at(e?1-u:u,e,rows[j]),o)}
    }
    plate('door',0,.62,y(.33),y(.90),.012);for (const i of [1,2,3]) plate('panel.'+i,i*PI/2,.52,y(.33),y(.90),.008)
    spun(w,'door.knob','brass',brass,[[.006,0],[.006,.014],[.014,.020],[.016,.027],[.010,.034],[0,.036]],{at:[P*sin(.42),y(.62),P*cos(.42)+.008],axis:'z',n:w.detail(18,10,6),wear:.4})
    for (const h of [.42,.81]) rod(w,'hinge.'+h,'lacquer',cast,[(P+.012)*sin(-.63),y(h)-.03,(P+.012)*cos(.63)],[(P+.012)*sin(-.63),y(h)+.03,(P+.012)*cos(.63)],.009,o)
  }
  // Fluted foot of the mast, then a plain tube that thins in three drawn lengths.
  const y0=y(1.27),y1=min(y(2.75),H*.42),fl=w.detail(96,48,16),r0=.092*k,r1=.078*k
  w.skin('flutes','lacquer',cast,fl,w.detail(8,4,1),(u,v)=>{
    const a=u*TAU,q=far?0:.5-.5*cos(12*a),s=min(1,min(v,1-v)/.05),r=mix(r0,r1,v)*(1-.10*q*s);return [r*sin(a),mix(y0,y1,v),r*cos(a),u*2,mix(y0,y1,v)/.28,1-.16*q*s]
  },{seam:true,wear:.1,dirt:.06})
  const band=(id,h,r,s=1)=>spun(w,id,'lacquer',cast,[[r*.98,h-.055*s],[r*1.18,h-.045*s],[r*1.18,h-.032*s],[r*1.30,h-.018*s],[r*1.36,h],[r*1.30,h+.018*s],[r*1.12,h+.030*s],[r*1.12,h+.044*s],[r*.96,h+.056*s]],{n:w.detail(36,20,10),wear:.1,dirt:.05})
  band('collar.low',y1,r1,1.3*k)
  const tube=f.tube,r2=.046*k,rad=h=>mix(r1*.98,r2,(h-y1)/(H-y1)),joints=[mix(y1,H,.38),mix(y1,H,.72)]
  spun(w,'mast','lacquer',cast,[[rad(y1),y1],...joints.flatMap(h=>[[rad(h)+.003*k,h-.002],[rad(h)-.003*k,h+.002]]),[r2,H]],{n:w.detail(32,18,10),wear:.1,dirt:.04})
  joints.forEach((h,i)=>band('collar.'+i,h,rad(h),.8*k))
  band('collar.top',H-.02,r2,1.5*k)
  // Crook: half an ellipse from the mast over to the lamp, stiffened by a scroll inside it.
  const E=m.reach,rise=f.rise,arc=t=>[E/2*(1-cos(PI*t)),H+rise*sin(PI*t),0],s0=w.detail(44,24,12)
  for (let i=0;i<m.arms;i++) placed(w,[0,0,0],[0,i*PI,0],()=>{
    const id=q=>q+'.'+i,hang=H-.05,tc=.024*k
    w.sweep(id('crook'),'lacquer',cast,[...path(s0,arc),[E,hang,0]],t=>mix(r2*.94,tube*.72,min(1,t*1.4)),{n:w.detail(18,10,6),normal:Z,wear:.1,dirt:.04})
    const c=[E*.485,H+rise*.17,0],R0=rise*.83-tube*.75-.017*k,S=.017*k,ex=min(.42*E/R0,1.0)
    // The scroll leaves the mast low down, rises along the crook, touches its crown and curls in.
    const spiral=path(w.detail(60,36,26),t=>{const a=PI-TAU*1.62*t,q=R0*(1-.80*max(0,(t-.155)/.845)**.9);return [c[0]+ex*q*cos(a),c[1]+q*sin(a),0]})
    const root=[r2*.7,H-rise*.95,0],lead=curve([root,[spiral[0][0]*.55+.01,H-rise*.45,0],spiral[0],spiral[1]],w.detail(12,7,3)).slice(0,-1)
    taper(w,id('scroll'),'lacquer',cast,[...lead,...spiral.slice(1)],S,S*.62,{n:w.detail(12,7,4),wear:.1,dirt:.04})
    const eye=spiral.at(-1);spun(w,id('scroll.eye'),'lacquer',cast,ball(w,S*1.9),{at:eye,axis:'z',n:w.detail(20,12,6)})
    // A ring fills the gap between the scroll and the falling end of the crook.
    if (!far) {const p=spiral[round(.325*(spiral.length-1))],t=1-Math.asin(min(1,max(0,(p[1]-H)/rise)))/PI,q=arc(t),gap=q[0]-p[0]-tube*.72-S*.8;if (gap>.03) ring(w,id('scroll.ring'),'lacquer',cast,[p[0]+S*.8+gap/2,p[1],0],gap/2+.004,.0075*k,{axis:'z',n:w.detail(28,16,8)})}
    // Clips bind scroll and crook at the crown.
    const lo=c[1]+R0-S*1.25,hi=H+rise+tube*.80;w.sweep(id('clip'),'lacquer',cast,[[c[0]-.016*k,(lo+hi)/2,0],[c[0]+.016*k,(lo+hi)/2,0]],[(hi-lo)/2,tube*.92],{n:w.detail(18,10,6),normal:Y,wear:.1})
    placed(w,[E,hang,0],[0,0,0],()=>lantern(w,b,id,f,hang,k,i))
  })
  if (m.arms===2) spun(w,'spire','lacquer',cast,[[r2*1.7,H-.02],[r2*1.75,H+.05],[r2*1.5,H+.09],[r2*.9,H+.14],[r2*1.15,H+.17],[r2*1.15,H+.19],[r2*.6,H+.22],[r2*.35,H+rise*.72],[r2*.8,H+rise*.76],[r2*.7,H+rise*.82],[0,H+rise*.95]],{n:w.detail(24,14,8),wear:.1})
}
/** Arc lamp hung at the origin: porcelain insulator, works in a sheet case, hood, opal globe and ash pan. */
function lantern(w,b,id,f,hang,k,i) {
  const g=f.globe,c=f.axis-hang,far=w.lod==='far',n=w.detail(44,28,16),sheet=0x343b38,o={wear:.08,dirt:.05},T=c+g*.80
  spun(w,id('socket'),'lacquer',cast,[[.012,.02],[.034*k,.014],[.036*k,-.004],[.030*k,-.016],[0,-.018]],{n:w.detail(20,12,7),reverse:true,...o})
  if (!far) {ring(w,id('shackle'),'lacquer',cast,[0,-.036,0],.020,.0052,{axis:'z',n:w.detail(20,10,6)});spun(w,id('insulator'),'china',0x6b4a36,flow([[.010,-.050],[.032,-.062],[.026,-.078],[.036,-.092],[.026,-.108],[.010,-.116]].reverse(),w.detail(18,9,4)),{n:w.detail(22,12,6)})}
  else rod(w,id('shackle'),'lacquer',cast,[0,-.01,0],[0,-.13,0],.02,{n:5})
  // Works case with a vented cap; the hood sheds rain over the neck of the globe.
  spun(w,id('works'),'lacquer',sheet,[[.255,T+.004],[.262,T+.004],[.262,T+.014],...swell([.258,T+.018],[.100,T+.100],-.022,w.detail(8,4,2)),[.092,T+.104],[.092,T+.120],[.080,T+.124],[.080,-.262],[.092,-.258],[.092,-.246],[.084,-.240],[.084,-.216],[.106,-.212],[.106,-.204],...swell([.100,-.200],[.030,-.140],.012,w.detail(6,3,1)),[.022,-.134],[.022,-.118],[0,-.112]],{n,...o})
  spun(w,id('hood.under'),'china',opal,[[.110,T+.035],[.250,T+.0035]],{n,wear:0,dirt:.04})
  if (w.lod==='near') bricks(w,id('vents'),'lacquer',0x0e100f,path(11,t=>t).slice(0,-1).flatMap((_,j)=>{const a=j*TAU/11;return [[.0835*sin(a)-.004,-.236,.0835*cos(a)-.004,.0835*sin(a)+.004,-.220,.0835*cos(a)+.004]]}))
  if (!far) for (const s of signs) {rod(w,id('stay.'+s),'lacquer',cast,[s*.086,T+.11,0],[s*.086,-.25,0],.006,{n:w.detail(8,5,3),...o});}
  // Globe with open neck held by a brass gallery. The lit skin lies just over the milky one.
  const m0=w.detail(26,14,9),neck=PI-.62,skinAt=(q,e)=>[(g+e)*sin(q),c-(g+e)*cos(q)]
  spun(w,id('globe'),'china',opal,path(m0,t=>skinAt(mix(.12,neck,t),0)),{n,wear:0,dirt:.02,light:(u,r,y)=>.90+.10*(y-c+g)/(2*g)})
  spun(w,id('gallery'),'brass',brass,[[.126,T-.004],[.134,T-.004],[.136,T+.010],[.130,T+.026],[.110,T+.042]],{n,wear:.1})
  spun(w,id('pan'),'brass',brass,[[0,c-g-.052],[.007,c-g-.048],[.010,c-g-.038],[.006,c-g-.028],[.016,c-g-.020],[.030,c-g-.008],[.033,c-g+.003],[.030,c-g+.008]],{n:w.detail(24,14,8),wear:.1})
  const rig='lit.'+i;w.rig=rig
  const lit=w.detail(26,14,9),nn=n;w.skin(id('glow'),'glow',0xffe9c4,nn,lit,(u,v)=>{const [r,y]=skinAt(mix(.12,neck,v),w.detail(.0015,.004,.008)),a=u*TAU;return [r*sin(a),y,r*cos(a),u,v,1]},{seam:true,wear:0,dirt:0})
  w.rig='fixed'
  b.bindings.set(rig,mesh=>{const all=mesh.geometry.index.count;return ({state})=>{const rows=round(state.light*lit);mesh.visible=rows>0;mesh.geometry.setDrawRange(0,rows*all/lit);mesh.castShadow=false}})
}

const cream=0xd9cfb4,floorboards=0x8a6f4c,inside=0xb39a72
function newsKiosk(w,b,m) {
  const f=kioskFrame(m),{n,a,wall:A,half:h,eave:V,head:H,transom:T}=f,C=m.counter,near=w.lod==='near',far=w.lod==='far',paint=paintOf(b.plan),dark=0x3a2f28,F=.12,o={wear:.12,dirt:.06}
  const facet=(i,draw)=>placed(w,[0,0,0],[0,f.yaw(i),0],draw),each=draw=>{for (let i=0;i<n;i++) facet(i,()=>draw(i))}
  const bar=(id,p,q,size,side,key,color=paint,e={})=>beam(w,id,p,q,size,{side,name:'lacquer',color,key,rough:0,cut:far?0:.004,...o,...e})
  const front=i=>i===0||i===1||i===n-1,flat=(id,name,color,list)=>quads(w,id,name,color,list)
  each(i=>{
    const id=q=>q+'.'+i,door=i===f.door,open=i===0
    // Granite step, painted plinth and floor.
    girdle(w,id('step'),'clay',0x8f8d87,[[A*.4,0],[A+.075,0],[A+.080,.008],[A+.080,.085],[A+.070,.095],[A-.05,.095]],a,{wear:.1,dirt:.2})
    girdle(w,id('plinth'),'lacquer',dark,[[A-.045,.095],[A+.030,.095],[A+.030,.225],...swell([A+.026,.235],[A+.006,.262],-.006,w.detail(5,2,1)),[A-.03,.262]],a,o)
    flat(id('floor'),'wood',floorboards,[[[-(A-.05)*tan(a),F,A-.05],[(A-.05)*tan(a),F,A-.05],[0,F,0],[0,F,0]]])
    // Corner posts turn with the half angle, so both neighbours meet them squarely.
    placed(w,[0,0,0],[0,a,0],()=>{
      bar(id('post'),[0,.20,f.R-.052],[0,V-.05,f.R-.052],[.100,.100],X,i+3,paint,{cut:.012})
      if (!far) {const z=f.R+.001;relief(w,id('post.cap'),'lacquer',cream,[-.040,H+.055,.040,V-.12],[[0,z-.004],[0,z+.012],[.008,z+.016]],o);relief(w,id('post.foot'),'lacquer',dark,[-.043,.262,.043,.42],[[0,z-.004],[0,z+.010],[.008,z+.014]],o)
        relief(w,id('post.fillet'),'lacquer',cream,[-.018,.50,.018,H-.10],[[0,z-.004],[0,z+.003],[.004,z+.006]],o)}
    })
    // Dado or door: frame with fielded panels outside, boards inside.
    const lo=.24,hi=door?C-.02:C-.055,z=A,mid=2*h>.62
    const frame=(k,x0,x1,y0,y1,s=.075,d=.045)=>{
      for (const e of signs) bar(id(k+'.stile.'+e),[e<0?x0+s/2:x1-s/2,y0,z-d/2],[e<0?x0+s/2:x1-s/2,y1,z-d/2],[s,d],X,i*9+e+20)
      for (const [e,y] of [[0,y0+s*.6],[1,y1-s*.5]]) bar(id(k+'.rail.'+e),[x0+s,y,z-d/2],[x1-s,y,z-d/2],[e?s:s*1.2,d],Y,i*9+e+24)
      return [x0+s,y0+s*1.2,x1-s,y1-s]
    }
    const boards=(k,x0,x1,y0,y1)=>flat(id(k),'wood',inside,[[[x1,y0,z-.0452],[x0,y0,z-.0452],[x0,y1,z-.0452],[x1,y1,z-.0452]]])
    if (!door) {
      const [x0,y0,x1,y1]=frame('dado',-h-.012,h+.012,lo,hi);boards('dado.back',-h-.01,h+.01,F,hi)
      const cols=mid?2:1,W=(x1-x0-(cols-1)*.07)/cols
      for (let c=0;c<cols;c++) {const x=x0+c*(W+.07);relief(w,id('panel.'+c),'lacquer',paint,[x,y0,x+W,y1],fielded(z),o)}
      if (mid) bar(id('dado.mid'),[0,y0,z-.0225],[0,y1,z-.0225],[.072,.045],X,i*9+27)
    }
    // Glazing: sash with a transom, upper lights in small panes.
    const y0=door?0:C-.03,sz=A-.030,sash=(k,p,q,s=.032,d=.034)=>bar(id(k),[p[0],p[1],sz],[q[0],q[1],sz],[s,d],p[0]===q[0]?X:Y,i*9+31,paint)
    const pane=(k,x0,y0,x1,y1,zz=sz)=>w.skin(id(k),'window',0x9fadab,1,1,(u,v)=>[mix(x0,x1,u),mix(y0,y1,v),zz,u,v,1],{wear:0,dirt:0})
    if (!door) for (const e of signs) sash('jamb.'+e,[e*(h-.011),C],[e*(h-.011),H],.086)
    sash('transom',[-h,T],[h,T],.046,.042);sash('head',[-h,H-.014],[h,H-.014],.036)
    pane('light',-h,T,h,H)
    const cells=max(2,round(2*h/.20));if (!far) {for (let c=1;c<cells;c++) sash('light.bar.'+c,[-h+c*2*h/cells,T+.02],[-h+c*2*h/cells,H-.03],.016,.022);sash('light.cross',[-h+.02,(T+H)/2],[h-.02,(T+H)/2],.016,.022)}
    if (!open&&!door) {
      pane('pane',-h,C,h,T);sash('foot',[-h,C+.017],[h,C+.017],.040)
      const p=mid?2:1;for (let c=1;c<=p;c++) sash('mullion.'+c,[-h+c*2*h/(p+1),C+.04],[-h+c*2*h/(p+1),T-.02],.024)
    }
    if (door) {
      // Door leaf in its frame, set back a little, with strap hinges and a lever.
      const x0=-h+.022,x1=h-.022,g=.105,yd=.13,lock=C+.02
      for (const e of signs) bar(id('door.jamb.'+e),[e*(h+.004),.10,A-.028],[e*(h+.004),T,A-.028],[.044,.075],X,i*9+40)
      const zd=A-.030,D=.040,leaf=(k,p,q,s)=>bar(id('door.'+k),[p[0],p[1],zd],[q[0],q[1],zd],[s,D],p[0]===q[0]?X:Y,i*9+44)
      for (const e of signs) leaf('stile.'+e,[e<0?x0+g/2:x1-g/2,yd],[e<0?x0+g/2:x1-g/2,T-.026],g)
      leaf('kick',[x0+g,yd+.10],[x1-g,yd+.10],.20);leaf('lock',[x0+g,lock],[x1-g,lock],.13);leaf('top',[x0+g,T-.075],[x1-g,T-.075],.098)
      relief(w,id('door.panel'),'lacquer',paint,[x0+g,yd+.20,x1-g,lock-.065],fielded(zd+D/2),o);flat(id('door.back'),'wood',inside,[[[x1-g,yd+.2,zd-.012],[x0+g,yd+.2,zd-.012],[x0+g,lock-.06,zd-.012],[x1-g,lock-.06,zd-.012]]])
      pane('door.pane',x0+g,lock+.06,x1-g,T-.12,zd);if (!far) leaf('bar',[0,lock+.065],[0,T-.124],.022)
      bricks(w,id('sill'),'clay',0x8f8d87,[[-h-.02,.09,A-.06,h+.02,.128,A+.05]])
      if (!far) {
        const lx=x1-g/2,lz=zd+D/2;relief(w,id('escutcheon'),'brass',brass,[lx-.017,lock-.075,lx+.017,lock+.075],[[0,lz-.001],[0,lz+.002],[.003,lz+.004]],{wear:.2})
        w.sweep(id('lever'),'brass',brass,[[lx,lock+.03,lz+.002],[lx,lock+.03,lz+.034],[lx-.012,lock+.03,lz+.042],[lx-.095,lock+.028,lz+.042]],.0075,{n:w.detail(10,6,4),wear:.4})
        for (const y of [.42,1.05,T-.22]) rod(w,id('door.hinge.'+y.toFixed(2)),'brass',brass,[x0-.003,y-.04,lz+.002],[x0-.003,y+.04,lz+.002],.007,{n:w.detail(10,6,4)})
      }
    }
    // Counter ledge round the three hatches on small brackets, a sill elsewhere.
    if (front(i)) {
      const q=A+.235;girdle(w,id('counter'),'wood',0x7a5636,[[A-.30,C-.042],[q-.022,C-.042],...swell([q-.018,C-.040],[q,C-.020],.004,w.detail(4,2,1)),[q,C-.008],[q-.006,C],[A-.30,C]],a,{ends:[i===n-1,i===1],base:A-.30,wear:.4,dirt:.04})
      if (!far) for (const e of mid?[-.62,.62]:[0]) {
        const x=e*h,s=[[A,C-.043],[A,C-.30],[A+.022,C-.30],...swell([A+.026,C-.285],[A+.185,C-.085],-.035,w.detail(9,4,1)),[A+.195,C-.070],[A+.195,C-.043]]
        const hub=[A+.02,C-.06],L=[]
        s.slice(1).forEach(([z,y],j)=>{const [pz,py]=s[j];for (const k of signs) {const t=[[x+k*.02,hub[1],hub[0]],[x+k*.02,py,pz],[x+k*.02,y,z]];L.push(k<0?[t[0],t[1],t[2],t[2]]:[t[0],t[2],t[1],t[1]])}
          L.push([[x-.02,py,pz],[x+.02,py,pz],[x+.02,y,z],[x-.02,y,z]])});flat(id('bracket.'+e),'lacquer',paint,L.filter(q=>hypot(q[1][1]-q[2][1],q[1][2]-q[2][2])>1e-6))
      }
    } else if (!door) girdle(w,id('sill'),'lacquer',cream,[[A-.06,C-.055],[A+.012,C-.055],...swell([A+.014,C-.045],[A+.040,C-.024],-.006,w.detail(4,2,1)),[A+.046,C-.020],[A+.046,C-.006],[A-.06,C+.004]],a,{ends:[i===2||i===f.door+1,i===n-2||i===f.door-1],base:A-.06,...o})
    // Architrave, frieze with a blank board, bed mould and boarded soffit.
    const E=A+f.over
    girdle(w,id('architrave'),'lacquer',cream,[[A-.045,H-.005],[A+.006,H-.005],[A+.006,H+.018],[A+.016,H+.020],[A+.016,H+.038],[A+.024,H+.044],[A+.024,H+.052],[A-.002,H+.054]],a,o)
    girdle(w,id('frieze'),'lacquer',paint,[[A-.002,H+.050],[A-.002,V-.070]],a,o);girdle(w,id('frieze.back'),'wood',inside,[[A-.046,H-.01],[A-.046,V-.04]],a,{reverse:true,wear:.05,dirt:0})
    girdle(w,id('bed'),'lacquer',cream,[[A-.004,V-.085],[A+.012,V-.085],...swell([A+.014,V-.075],[A+.060,V-.030],-.012,w.detail(6,3,1)),[A+.066,V-.030],[A+.066,V-.016]],a,o)
    girdle(w,id('soffit'),'lacquer',cream,[[A-.10,V-.016],[E-.012,V-.016]],a,{wear:.05,dirt:.02})
    flat(id('ceiling'),'lacquer',cream,[[[(A-.03)*tan(a),V-.04,A-.03],[-(A-.03)*tan(a),V-.04,A-.03],[0,V-.04,0],[0,V-.04,0]]])
    const bw=h-.045,by=(H+.052+V-.085)/2,bh=(V-.085-H-.052)/2-.018,zf=A-.002
    relief(w,id('board.frame'),'lacquer',cream,[-bw,by-bh,bw,by+bh],[[0,zf-.001],[0,zf+.014],[.004,zf+.018],[.012,zf+.018],[.016,zf+.008]],{fill:false,...o})
    relief(w,id('board'),'china',0x2b3a40,[-bw+.014,by-bh+.014,bw-.014,by+bh-.014],[[0,zf+.0085],[.001,zf+.0088]],{wear:0,dirt:.02})
    if (m.words&&!far) {
      const word=open?'ERFRISCHUNGEN':i===1?'TABAK':i===n-1?'ZEITUNGEN':door?'':i%2?'ZEITSCHRIFTEN':'LIMONADE',room=2*bw-.11
      if (word) {const s=min(bh*.92,bh*.92*room/measure(word,bh*.92));flat(id('word'),'lacquer',0xd8b668,lettering(word,s,{map:(x,y)=>[x,by-s/2+y,zf+(near?.0100:.0115)],weight:.17}))}
    } else if (!m.words&&!far) {
      // The unlettered fascia carries a gilt lozenge with tapered rules.
      const end=bw-.044,r=min(bh*.62,end*.34),mark=[],P=(x,y)=>[x,by+y,zf+.00894]
      for (const s of signs) {
        mark.push([P(s*r*1.6,0),P(0,s*r),P(0,s*r*.70),P(s*r*1.10,0)],
          [P(-s*r*1.6,0),P(0,s*r),P(0,s*r*.70),P(-s*r*1.10,0)].reverse())
        mark.push([P(s*r*2,-s*.008),P(s*end,-s*.003),P(s*end,s*.003),P(s*r*2,s*.008)])
      }
      mark.push([P(0,-r*.34),P(r*.50,0),P(0,r*.34),P(-r*.50,0)])
      flat(id('gilding'),'lacquer',0xdfb865,mark)
    }
    // Eaves gutter over a scalloped sheet valance.
    girdle(w,id('eaves'),'zinc',0x59645f,[[E-.030,V-.018],[E-.006,V-.018],[E-.004,V-.006],...swell([E-.006,V-.006],[E,V+.034],.008,w.detail(6,3,1)).slice(1,-1),[E,V+.036],[E-.010,V+.040],[E-.030,V+.030]],a,{wear:.1,dirt:.04})
    const zv=E-.020,W=zv*tan(a),count=round(2*W/.092),cols=count*w.detail(10,6,2),drop=t=>V-.060-.034*Math.abs(sin(PI*t*count))**.7
    for (const s of signs) w.skin(id('valance.'+s),'lacquer',cream,cols,1,(u,v)=>{const x=mix(-W,W,u);return [x,mix(drop(u),V-.014,v),zv+s*.0015,x/.28,v*.3,1]},{reverse:s<0,wear:.05,dirt:.03})
    if (near) for (let c=0;c<count;c++) {const x=-W+(c+.5)*2*W/count,y=V-.062,r=.010;flat(id('drill.'+c),'lacquer',0x2a2622,signs.map(s=>path(3,t=>t).map((_,j)=>{const g=j*PI/2;return [x+s*r*cos(g),y+r*sin(g),zv+s*.0022]})))}
  })
  roof(w,m,f)
  shutters(w,m,f,paint,bar,o)
  if (m.stock) stock(w,m,f)
}
/** Sheet-metal roof between tent and bell, with standing seams, a drum and a gilt finial. */
function roof(w,m,f) {
  const {n,a}=f,E=f.wall+f.over-.018,y0=f.eave+.032,rise=f.neck-y0,N=.105,k=m.roof,far=w.lod==='far',zinc=0x74807a,steps=w.detail(26,12,6)
  // The bell flares over the eaves, climbs steeply and rounds off below the neck.
  const bell=curve([[1,0,0],[.86,.065,0],[.72,.17,0],[.62,.31,0],[.555,.46,0],[.47,.62,0],[.335,.775,0],[.18,.89,0],[N/E,1,0]],steps),line=bell.map(([r,y])=>[mix(mix(1,N/E,y),r,k)*E,y0+rise*y])
  const run=[0];for (let i=1;i<line.length;i++) run.push(run[i-1]+hypot(line[i][0]-line[i-1][0],line[i][1]-line[i-1][1]))
  for (let i=0;i<n;i++) placed(w,[0,0,0],[0,f.yaw(i),0],()=>{
    w.skin('roof.'+i,'zinc',zinc,1,line.length-1,(u,_,p,j)=>{const [z,y]=line[j],x=(2*u-1)*z*tan(a);return [x,y,z,x/.28+i*.4,run[j]/.28,1]},{wear:.12,dirt:.05})
    if (far) return
    const seams=max(1,round(2*E*tan(a)/.42)-1),s=w.lod==='near'?1:2
    for (let q=1;q<=seams;q++) {const t=2*q/(seams+1)-1,pts=line.filter((p,j)=>j%s===0&&p[0]>.26);w.sweep('seam.'+i+'.'+q,'zinc',zinc,pts.map(([z,y])=>[t*z*tan(a),y+.004,z]),[.0045,.012],{n:w.detail(6,4,3),normal:X,wear:.2,dirt:.05})}
  })
  for (let i=0;i<n;i++) placed(w,[0,0,0],[0,f.yaw(i)+a,0],()=>w.sweep('hip.'+i,'zinc',0x68736d,line.map(([z,y])=>[0,y+.003,z/cos(a)]),t=>mix(.017,.012,t),{n:w.detail(9,6,3),normal:X,wear:.2,dirt:.05}))
  const y=f.neck,T=m.height,s=T-y,g=w.detail(36,20,10),R=N/cos(a)
  spun(w,'neck','zinc',zinc,[[R*.9,y-.03],[R+.030,y-.012],[R+.034,y+.004],[R+.018,y+.016],[R*.80,y+.022],[R*.72,y+s*.18],[R*.92,y+s*.20],[R*.96,y+s*.235],[R*.70,y+s*.26],[R*.30,y+s*.34],[.012,y+s*.42]],{n:g,wear:.1})
  spun(w,'finial','brass',gilt,[...path(w.detail(12,7,4),t=>{const q=mix(.35,PI-.25,t),r=.115*s;return [r*sin(q),y+s*.50-r*cos(q)]}),[.020,y+s*.63],[.030,y+s*.65],[.012,y+s*.68],[.007,y+s*.86],[0,T]],{n:g,wear:.1})
}
/** Three panelled flaps on the transom with sliding brass stays. */
function shutters(w,m,f,paint,bar,o) {
  const h=f.half-.021,L=f.flap,D=.026,far=w.lod==='far'
  for (const i of [-1,0,1]) {
    const id=q=>q+'.flap.'+i,s=.085,z=D/2
    placed(w,[0,0,0],[0,f.yaw(i),0],()=>{for (const e of signs) {
      const x=e*(f.half-.013),lo=f.transom-.42*L-.52*L-.02;rod(w,id('rail.'+e),'brass',brass,[x,lo,f.hinge-.020],[x,f.transom-.02,f.hinge-.020],.0045,{n:w.detail(8,5,3)})}})
    w.rig='flap.'+i
    for (const e of signs) bar(id('stile.'+e),[e*(h-s/2),-L,z],[e*(h-s/2),-.004,z],[s,D],X,i+60+e)
    const cols=2*h>.62?2:1,W=(2*h-s*(cols+1))/cols
    for (const [k,y,q] of [['top',-.004-s/2,s],['foot',-L+.055,.11]]) bar(id(k),[-h+s,y,z],[h-s,y,z],[q,D],Y,i+70)
    if (cols===2) bar(id('muntin'),[0,-L+.11,z],[0,-.004-s,z],[s,D],X,i+74)
    for (let c=0;c<cols;c++) {
      const x=-h+s+c*(W+s),y0=-L+.11,y1=-.004-s;relief(w,id('panel.'+c),'lacquer',paint,[x,y0,x+W,y1],fielded(D).map(([d,z])=>[d,D-(D-z)*.62]),o)
      relief(w,id('back.'+c),'lacquer',cream,[-x-W,y0,-x,y1].map(v=>v),[[-.005,.004],[0,.0006],[.004,.0055],[.010,.0055]],{back:true,...o})
    }
    if (!far) {
      for (const e of signs) {bricks(w,id('strap.'+e),'steel',0x33312d,[[e*h*.62-.016,-.21,D,e*h*.62+.016,-.012,D+.003]]);rod(w,id('knuckle.'+e),'steel',0x33312d,[e*h*.62-.03,-.002,D*.55],[e*h*.62+.03,-.002,D*.55],.009,{n:w.detail(10,6,4)})}
      w.sweep(id('pull'),'brass',brass,[[-.05,-L+.055,D],[-.045,-L+.055,D+.020],[-.02,-L+.055,D+.027],[.02,-L+.055,D+.027],[.045,-L+.055,D+.020],[.05,-L+.055,D]],.005,{n:w.detail(9,6,4),wear:.4})
      for (const e of signs) rod(w,id('pin.'+e),'brass',brass,[e*(h-.004),-.42*L,-.010+.012],[e*(h+.020),-.42*L,-.010],.005,{n:w.detail(8,5,3)})
    }
    w.rig='stay.'+i
    for (const e of signs) {const x=e*(f.half-.013);rod(w,id('stay.'+e),'brass',brass,[x,0,0],[x,-.52*L,0],.0055,{n:w.detail(8,5,3)});if (!far) rod(w,id('slide.'+e),'brass',brass,[x-.009,-.52*L,-.002],[x+.009,-.52*L,-.002],.011,{n:w.detail(12,7,4)})}
    w.rig='fixed'
  }
}
const covers=[0x8f3f34,0x35495a,0xab8a48,0x55614a,0xd3c4a2,0x67424f,0x96603f,0x3d5551]
/** Papers behind the side hatches, bottles and boxes on shelves beside the door, a set counter in front. */
function stock(w,m,f) {
  const h=f.half,C=m.counter,A=f.wall,far=w.lod==='far',near=w.lod==='near',R=k=>rnd(w.seed,k+500),pick=(k,l)=>l[floor(R(k)*l.length)]
  const facet=(i,draw)=>placed(w,[0,0,0],[0,f.yaw(i),0],draw)
  for (const i of [-1,1]) facet(i,()=>{
    // Illustrated papers lean on a raked board, three rows deep.
    const tall=f.transom-C-.06,rows=3,cols=max(1,floor((2*h-.06)/.215)),H=tall/rows-.022,W=min(.19,H*.76),tilt=.16
    placed(w,[0,C+.004,A-.075],[-tilt,0,0],()=>{
      bricks(w,'rack.'+i,'wood',0x6d4d31,[[-h+.03,0,-.016,h-.03,tall,-.006],...path(rows,(_,r)=>r).slice(0,rows).map(r=>[-h+.03,r*tall/rows,-.006,h-.03,r*tall/rows+.010,.020])])
      const word=['ECHO','JOURNAL','REVUE','GLOBUS','PANORAMA','MERKUR']
      for (let r=0;r<rows;r++) for (let c=0;c<cols;c++) {
        const k=(i+2)*100+r*10+c,x=(c-(cols-1)/2)*(2*h-.06)/cols,y=r*tall/rows+.011,q=(a,b,A,B,l=1)=>[[x+a*W,y+b*H,.006+l*.0008],[x+A*W,y+b*H,.006+l*.0008],[x+A*W,y+B*H,.006+l*.0008],[x+a*W,y+B*H,.006+l*.0008]],id=s=>s+'.'+i+'.'+r+'.'+c
        bricks(w,id('paper'),'paper',0xd8ccb2,[[x-W/2,y,-.004,x+W/2,y+H,.006]]);quads(w,id('cover'),'paper',pick(k,covers),[q(-.5,0,.5,1)])
        if (far) continue
        quads(w,id('mount'),'paper',0xe6dcc2,[q(-.42,.07,.42,.72,2)]);quads(w,id('scene'),'paper',pick(k+7,[0x7d8f8a,0xa58a66,0x8c7a6a]),[q(-.38,.32,.38,.69,3)]);quads(w,id('ground'),'paper',pick(k+9,[0x4e4a3a,0x5d4636]),[q(-.38,.10,.38,.32,3),q(-.22,.32,-.02,.52,4),q(.08,.32,.26,.60,4)])
        if (near) {const t=pick(k+3,word),s=min(.026,.026*W*.84/measure(t,.026));quads(w,id('title'),'paper',0xeee4c8,lettering(t,s,{map:(a,b)=>[x+a,y+H*.86-s/2+b,.0076],weight:.19}))}
      }
    })
  })
  const bottle=(id,at,r,H,color)=>{
    spun(w,id,'glass',color,[[0,0],[r*.94,0],[r,.006],[r,H*.56],...flow([[r*.97,H*.60],[r*.62,H*.70],[r*.36,H*.78],[r*.33,H*.93]],w.detail(8,4,2)),[r*.42,H*.94],[r*.42,H*.98],[r*.30,H]],{at,n:w.detail(18,10,6),wear:0,dirt:0})
    if (!far) spun(w,id+'.label','paper',0xe4d8b8,[[r+.0006,H*.16],[r+.0006,H*.44]],{at,n:w.detail(18,10,6),wear:0,dirt:0})
    spun(w,id+'.cap','brass',pick(at[0]*991|0,[0xa8352a,0xb99a52,0x33383a]),[[r*.46,H*.95],[r*.46,H*1.01],[0,H*1.02]],{at,n:w.detail(12,8,5),wear:0})
  }
  for (const i of [f.door-1,f.door+1]) {
    if (i%f.n===1||i%f.n===f.n-1) continue
    facet(i,()=>{
      // Shelves stand free behind the window, so both the seller and the street see the goods.
      const z=A-.20,ys=[C-.04,mix(C,f.transom,.40),mix(C,f.transom,.80)]
      for (const e of signs) bricks(w,'shelf.side.'+i+'.'+e,'wood',0x7a5c3c,[[min(e*(h-.05),e*(h-.068)),.12,z-.10,max(e*(h-.05),e*(h-.068)),f.transom+.02,z+.10]])
      ys.forEach((y,r)=>{
        bricks(w,'shelf.'+i+'.'+r,'wood',0x86683f,[[-h+.068,y-.018,z-.10,h-.068,y,z+.10]])
        let x=-h+.115,k=(i+3)*60+r*20
        while (x<h-.12) {
          const kind=R(k);k++
          if (kind<.62) {const q=.030+.008*R(k+3);bottle('bottle.'+i+'.'+r+'.'+k,[x,y,z+(R(k+5)-.5)*.05],q,.22+.05*R(r+i*7),pick(r*5+i,[0x2c4a2e,0x5a3a1c,0x8fa59a]));x+=.092}
          else {const W=.11,H=.07+.06*R(k+2),c=pick(k+4,covers);if (x+W>h-.075) break;bricks(w,'carton.'+i+'.'+r+'.'+k,'paper',c,[[x-.035,y,z-.07,x-.035+W,y+H,z+.06]]);if (!far) quads(w,'carton.label.'+i+'.'+r+'.'+k,'paper',0xe8dcbc,signs.map(s=>{const zz=s>0?z+.0608:z-.0708,x0=x-.035+W*.15,x1=x-.035+W*.85;return s>0?[[x0,y+H*.25,zz],[x1,y+H*.25,zz],[x1,y+H*.75,zz],[x0,y+H*.75,zz]]:[[x1,y+H*.25,zz],[x0,y+H*.25,zz],[x0,y+H*.75,zz],[x1,y+H*.75,zz]]}));x+=W+.052}
        }
      })
    })
  }
  facet(0,()=>{
    // Folded papers, a jar of sweets and a tray with glasses just inside the hatch.
    const z=A-.155,x0=-h+.17;for (let k=0;k<7;k++) bricks(w,'fold.'+k,'paper',k%2?0xdcd2ba:0xe6dcc6,[[x0-.115+(R(k)-.5)*.008,C+k*.007,z-.10+(R(k+9)-.5)*.008,x0+.115+(R(k)-.5)*.008,C+(k+.9)*.007,z+.10+(R(k+9)-.5)*.008]])
    if (!far) quads(w,'fold.print','paper',0x4c4740,(()=>{const y=C+7*.007,q=(a,b,A,B)=>[[x0+a,y,z+b],[x0+A,y,z+b],[x0+A,y,z+B],[x0+a,y,z+B]];return [q(-.09,-.060,.09,-.0785),...path(8,(_,r)=>r).flatMap(r=>[-.09,-.028,.034].map(x=>q(x,-.036+r*.014,x+.054,-.043+r*.014)))]})())
    const jar=[max(.02,h-.36),C,z];spun(w,'jar.fill','clay',0xb7543a,[[0,.004],[.050,.004],[.054,.012],[.054,.105],[.030,.118],[0,.122]],{at:jar,n:w.detail(24,14,8),wear:0,dirt:0});spun(w,'jar','window',0xb8c8c4,[[0,.001],[.054,.001],[.060,.008],[.060,.150],[.050,.165],[.050,.176]],{at:jar,n:w.detail(28,16,8),wear:0,dirt:0});spun(w,'jar.lid','brass',brass,[[.053,.172],[.055,.176],[.055,.188],[.020,.196],[.010,.200],[.012,.212],[0,.216]],{at:jar,n:w.detail(28,16,8)})
    const tray=[h-.15,C,z];spun(w,'tray','brass',brass,[[0,.001],[.108,.001],[.120,.012],[.122,.012],[.110,.003],[0,.003]],{at:tray,n:w.detail(40,22,10),wear:.2});for (let k=0;k<4;k++) {const g=k*PI/2+.5,p=[tray[0]+.060*sin(g),C+.003,z+.060*cos(g)];spun(w,'tumbler.'+k,'window',0xb8c8c4,[[0,.002],[.026,.002],[.031,.095],[.029,.095],[.024,.010],[0,.010]],{at:p,n:w.detail(20,12,6),wear:0,dirt:0})}
  })
}
const emitters={dialClock,arcLamp,newsKiosk}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
