import { TAU, mix, path } from '../skin.js'
import { dressed, placed, quads, spun, slab, loft, rod, wire, ring } from '../still.js'
import { lampFrame } from './lamplight-plans.js'
import { Y, Z } from '../math.js'

const {sin,cos,PI,min,max}=Math,signs=[-1,1]
const cast=0x2c3230,sheet=0x8b9190,opal=0xece6d6,brass=0xb08a45,granite=0xa79f90

const square=(h,r)=>[[r,h,r],[r,h,-r],[-r,h,-r],[-r,h,r]]
const around=draw=>{for (let k=0;k<4;k++) draw(k)}

function gasLantern(w,b,m) {
  const n=w.detail(32,16,8),far=w.lod==='far',T=m.height-m.head,o={wear:.14,dirt:(x,y)=>.06+.4*Math.exp(-y/.12)},plain={wear:.1,dirt:.05}
  // Octagonal stepped foot, fluted lower post, plain upper post.
  spun(w,'foot','lacquer',cast,[[.200,0],[.200,.10],[.172,.14],[.172,.50],[.182,.51],[.182,.54],[.130,.57],[.150,.63],[.140,.66],[.100,.70],[.086,.90]],{n:8,...o})
  const y1=min(2.1,T*.62),fl=w.detail(80,40,8)
  w.skin('flutes','lacquer',cast,fl,w.detail(8,4,1),(u,v)=>{
    const a=u*TAU,q=far?0:.5-.5*cos(10*a),e=min(1,min(v,1-v)/.05),r=mix(.074,.052,v)*(1-.11*q*e);return [r*sin(a),mix(.90,y1,v),r*cos(a),u*2,mix(.9,y1,v)/.28,1-.16*q*e]
  },{seam:true,...plain})
  spun(w,'foot.ring','lacquer',cast,[[.074,.885],[.092,.895],[.096,.910],[.090,.925],[.072,.935]],{n,...plain})
  spun(w,'post','lacquer',cast,[[.052,y1-.02],[.076,y1],[.080,y1+.035],[.076,y1+.07],[.050,y1+.10],[.040,T-.32],[.066,T-.27],[.070,T-.24],[.066,T-.21],[.036,T-.15],[.044,T-.02],[.070,T],[.070,T+.012],[0,T+.012]],{n,...plain})
  // Bar for the ladder of the lamplighter.
  const h=T-.36;rod(w,'bar','lacquer',cast,[-m.bar,h,0],[m.bar,h,0],.0125,{...plain,cap:false})
  spun(w,'bar.boss','lacquer',cast,[[.040,h-.045],[.054,h-.030],[.054,h+.030],[.040,h+.045]],{n,...plain})
  for (const s of signs) spun(w,'bar.end.'+s,'lacquer',cast,[[0,-.026],[.018,-.020],[.026,-.006],[.026,.006],[.018,.010],[.010,.010]].map(([r,y])=>[r,-y]).reverse().map(([r,y])=>[r,y*s]).sort((p,q)=>p[1]-q[1]),{at:[s*(m.bar-.016),h,0],axis:'x',n:w.detail(16,8,8),...plain})
  // Curved cradle that carries the four corners of the head.
  around(k=>wire(w,'cradle.'+k,'lacquer',cast,[[.03,T-.12,0],[.10,T-.10,0],[.150,T-.02,0],[.1556,T+.075,0]].map(([r,y])=>[r*cos(PI/4+k*PI/2),y,r*sin(PI/4+k*PI/2)]),.0095,{steps:w.detail(12,6,3),n:w.detail(8,6,4),...plain}))
  // Head: base frame, four leaning panes between bars, hipped roof with a vent and a ball.
  const y0=T+.10,y2=T+.58,r0=.112,r2=.190,lo=square(y0,r0),hi=square(y2,r2)
  slab(w,'head.base','lacquer',cast,[.124,.124],[T+.072,y0+.004],{r:.006,...plain})
  quads(w,'panes','window',0xc9d4cf,lo.map((p,i)=>[p,lo[(i+1)%4],hi[(i+1)%4],hi[i]]))
  lo.forEach((p,i)=>{
    const j=(i+1)%4;rod(w,'stile.'+i,'lacquer',cast,p,hi[i],.0105,plain);rod(w,'sill.'+i,'lacquer',cast,p,lo[j],.0095,plain);rod(w,'plate.'+i,'lacquer',cast,hi[i],hi[j],.012,plain)
  })
  loft(w,'roof','lacquer',cast,[[y2,.17,.17],[y2+.004,.230,.230],[y2+.018,.230,.230],[y2+.050,.176,.176],[y2+.185,.076,.076],[y2+.190,.094,.094],[y2+.215,.094,.094],[y2+.245,.060,.060],[y2+.310,.028,.028]],{k:1,...plain})
  spun(w,'finial','lacquer',cast,[[.020,m.height-.095],[.030,m.height-.085],[.014,m.height-.070],[.030,m.height-.045],[.033,m.height-.030],[.020,m.height-.008],[0,m.height]],{n:w.detail(20,10,8),...plain})
  if (far) return
  // Gas pipe with a cock and an upright mantle in its glass chimney.
  spun(w,'pipe','brass',brass,[[.012,T+.10],[.012,T+.20],[.024,T+.205],[.024,T+.222],[.010,T+.232],[.010,T+.262],[.026,T+.268],[.026,T+.282],[0,T+.284]],{n:w.detail(18,10,6),wear:.3})
  rod(w,'cock','brass',brass,[-.035,T+.165,0],[.035,T+.165,0],.005,{wear:.4})
  spun(w,'mantle','china',opal,[[.012,T+.285],[.017,T+.30],[.017,T+.345],[.011,T+.37],[0,T+.38]],{n:w.detail(16,9,6),wear:0,dirt:0})
  spun(w,'chimney','window',0xd6dedb,[[.026,T+.282],[.030,T+.31],[.024,T+.36],[.022,T+.47]],{n:w.detail(20,12,6),wear:0,dirt:0})
}

function latticeLamp(w,b,m) {
  const f=lampFrame(m),{half:B,waist:W}=f,far=w.lod==='far',near=w.lod==='near',o={wear:.12,dirt:.07},n=w.detail(28,16,8),bar=w.detail(6,4,4),[b0,b1]=f.box
  const beam=(id,points,r,p={})=>w.sweep(id,'lacquer',cast,points,r,{n:bar,cap:!far,...o,...p})
  loft(w,'plinth','clay',granite,[[0,B+.10,B+.10,.10],[.05,B+.10,B+.10,.10],[.06,B+.06,B+.06,.10],[m.plinth-.05,B+.05,B+.05,.10],[m.plinth-.015,B+.03,B+.03,.09],[m.plinth,B,B,.08]],{k:1})
  // Foot: a riveted box, a bell that draws in to the waist, a panelled chest.
  const lean=h=>h<=b1?B:h>=f.bell?W:B-(B-W)*sin(PI/2*((h-b1)/(f.bell-b1))**.8),rise=path(w.detail(10,6,4),t=>mix(b1,f.bell,t))
  loft(w,'foot','lacquer',cast,[[b0,B,B,.01],[b1,B,B,.01],...rise.map(h=>[h+.001,lean(h)-.02,lean(h)-.02,.01]),[f.chest,W-.02,W-.02,.01]],{k:1,...o})
  for (const [i,h] of [b0+.04,b0+.27,b1-.24,b1-.03].entries()) slab(w,'foot.rail.'+i,'lacquer',cast,[B+.035,B+.035],[h-.025,h+.025],{r:.012,ease:.006,...o})
  for (const [i,h] of [f.bell+.02,f.bell+.24].entries()) slab(w,'waist.rail.'+i,'lacquer',cast,[W+.025,W+.025],[h-.02,h+.02],{r:.01,ease:.006,...o})
  const studs=[]
  around(k=>placed(w,[0,0,0],[0,k*PI/2,0],()=>{
    const z=h=>lean(h)-(h>b1?.02:0),line=[b0,b1,...rise.slice(1),f.chest]
    // Angle irons on the corners, one leg on each face.
    for (const s of signs) {
      const at=(h,u,d)=>[s*(z(h)+.028-u),h,z(h)+d],rows=[[0,.028],[.12,.028],[.12,0]]
      w.skin('angle.'+k+'.'+s,'lacquer',cast,3,line.length-1,(_,v,i,j)=>{const q=[[0,.028],[.12,.028],[.12,.028],[.12,0]][i],p=at(line[j],...q);return [...p,(i>1?.148:q[0])/.28,line[j]/.28,1]},{reverse:s>0,...o})
      if (near) for (let h=b0+.09;h<f.chest-.04;h+=.17) studs.push([k,at(h,.062,.028)])
    }
    if (far) return
    // Dentils below the bell, an arch on it and two pointed panels on the chest.
    for (let i=0;i<9;i++) placed(w,[-B+.21+i*.0875,0,B],[0,0,0],()=>slab(w,'dentil.'+k+'.'+i,'lacquer',cast,[.028,.020],[b1-.18,b1-.075],{r:.003,ease:.003,...o}))
    beam('arch.'+k,path(w.detail(18,10,5),t=>{const a=PI*t,h=b1+.08+.74*sin(a);return [.36*cos(a),h,z(h)+.012]}),.017)
    for (const s of signs) {
      const x=s*.13,y0=f.bell+.32,y1=f.chest-.12,d=W+.006,c=.075
      w.skin('panel.'+k+'.'+s,'lacquer',cast,5,1,(_,v,i)=>{const p=[[-c,y0],[c,y0],[c,y1-.10],[0,y1],[-c,y1-.10],[-c,y0]][i],q=[x,(y0+y1)/2];return [mix(q[0],x+p[0],v),mix(q[1],p[1],v),d,p[0]/.28,p[1]/.28,1]},{centre:true,reverse:true,...o})
      beam('panel.rim.'+k+'.'+s,[[x-c,y0,d],[x+c,y0,d],[x+c,y1-.10,d],[x,y1,d],[x-c,y1-.10,d],[x-c,y0,d]],.009,{normal:Z,closed:true})
    }
  }))
  studs.forEach(([k,p],i)=>placed(w,[0,0,0],[0,k*PI/2,0],()=>spun(w,'rivet.'+i,'lacquer',cast,[[.018,0],[.015,.009],[0,.014]],{at:p,axis:'z',n:6,...o})))
  loft(w,'collar','lacquer',cast,[[f.chest-.02,W,W,.01],[f.chest,W+.09,W+.09,.02],[f.chest+.06,W+.09,W+.09,.02],[f.chest+.09,W+.04,W+.04,.02],[f.neck-.08,.25,.25,.02],[f.neck-.05,.27,.27,.02],[f.neck,.27,.27,.02]],{k:1,...o})
  // Pole and mast.
  const [a0,a1]=f.arm,[c0,c1]=f.cage,H=m.height,band=h=>[[.17,h-.03],[.205,h-.02],[.205,h+.05],[.17,h+.06]],taper=h=>mix(.085,.030,(h-c1-.2)/(H-c1-.35))
  spun(w,'pole','lacquer',cast,[[.17,f.neck-.01],...band(f.ring),[.17,a0-.02],[.24,a0],[.24,a1],[.16,a1+.04],[.145,f.stay-.03],[.21,f.stay],[.21,f.stay+.06],[.17,f.stay+.09],[.17,f.stay+.14],[.21,f.stay+.17],[.12,c0-.02],[.10,c0+.02],[.10,c1-.02],[.18,c1],[.18,c1+.08],[.085,c1+.16]],{n,...o})
  spun(w,'mast','lacquer',cast,[[.085,c1+.15],[taper(H-.17),H-.17],[.055,H-.13],[.055,H-.06],[0,H]],{n:w.detail(16,10,6),...o})
  // Four legs of light lattice, one below each arm.
  const reach=m.reach,leg=h=>h<f.ring?.30+.20*((h-f.neck)/(f.ring-f.neck))**1.6:.50+(reach-.75)*((h-f.ring)/(a0-f.ring))**1.15
  around(k=>placed(w,[0,0,0],[0,PI/4+k*PI/2,0],()=>{
    const id=s=>s+'.'+k,hs=path(w.detail(18,10,6),t=>mix(f.neck-.03,a0,t)),L=n=>path(n-1,(_,i)=>i),rungs=w.detail(28,14,7)
    for (const e of signs) beam(id('leg')+'.'+e,hs.map(h=>[leg(max(h,f.neck)),h,e*.07]),.021)
    beam(id('leg.inner'),hs.map(h=>[leg(max(h,f.neck))-.13,h,0]),.021)
    for (const i of L(rungs)) {
      const h=f.neck+.08+i*(a0-f.neck-.12)/rungs,x=leg(h)
      beam(id('rung')+'.'+i,[[x,h,-.07],[x,h,.07]],.010)
      if (!far) beam(id('lace')+'.'+i,[[x,h,0],[x-.13,h+(i%2?.08:-.06),0]],.010)
      if (h<f.ring-.1&&near) beam(id('tie')+'.'+i,[[x-.13,h,0],[.16,h-.1,0]],.009)
    }
    for (const h of [f.ring-.28,f.ring]) beam(id('strut')+'.'+h.toFixed(2),[[.15,h,0],[leg(h),h,0]],.022)
    // Arm: two pairs of rails with diamonds between the posts.
    for (const e of signs) for (const h of f.arm) beam(id('rail')+'.'+e+'.'+(h===a0?'low':'high'),[[.15,h,e*.06],[reach-.13,h,e*.06]],.023)
    const cells=w.detail(6,6,3),step=(reach-.5)/cells
    for (const i of L(cells+1)) {
      const x=.30+i*step;for (const e of signs) beam(id('post')+'.'+i+'.'+e,[[x,a0,e*.06],[x,a1,e*.06]],.012)
      if (i<cells&&!far) spun(w,id('diamond')+'.'+i,'lacquer',cast,[[0,(a0+a1)/2-.14],[.06,(a0+a1)/2],[0,(a0+a1)/2+.14]],{at:[x+step/2,0,0],n:4,...o})
    }
    // Winding triangle in the angle between leg and arm, stay with a fine grid above.
    const tri=[[leg(a0-.05)-.02,a0-.05],[.62,a0-.05],[leg(a0-.68)-.02,a0-.68]],mid=[0,1].map(i=>(tri[0][i]+tri[1][i]+tri[2][i])/3)
    if (!far) beam(id('spiral'),L(9).map(i=>{const p=tri[i%3];return [mix(p[0],mid[0],i*.095),mix(p[1],mid[1],i*.095),0]}),.014,{normal:Z})
    const R=reach*.62,S=f.stay;beam(id('stay'),[[.14,S-.02,0],[R,a1,0]],.018)
    if (!far) for (const i of [1,2,3,4,5]) {
      const x=mix(.15,R,i/6),y=mix(a1,S-.02,i/6);beam(id('stay.post')+'.'+i,[[x,a1,0],[x,mix(S-.02,a1,i/6),0]],.009);beam(id('stay.rail')+'.'+i,[[.13,y,0],[mix(R,.15,i/6),y,0]],.009)
    }
    // Lamp: a turned case through the arm, a zinc hood, a flat reflector and an opal bulb. A counterweight ends the arm.
    const at=[reach,0,0],q={at,n:w.detail(28,16,8),...o}
    spun(w,id('case'),'lacquer',cast,[[.10,a0-.44],[.13,a0-.42],[.15,a0-.38],[.15,a0-.10],[.175,a0-.08],[.175,a0],[.155,a0+.02],[.155,a1+.30],[.185,a1+.32],[.185,a1+.37],[.15,a1+.39],[.15,a1+.52]],q)
    spun(w,id('hood'),'zinc',sheet,[[.15,a1+.50],[.23,a1+.50],[.23,a1+.54],[.12,a1+.78],[.03,a1+.92],[0,a1+.94]],q)
    spun(w,id('reflector'),'zinc',sheet,[[.09,a0-.44],[.33,a0-.525],[.35,a0-.525],[.34,a0-.50],[.12,a0-.40]],{...q,n:w.detail(36,20,8)})
    spun(w,id('bulb'),'china',opal,[[0,a0-.70],[.08,a0-.67],[.115,a0-.58],[.10,a0-.48],[.09,a0-.42]],{...q,wear:0,dirt:0})
    beam(id('weight.arm'),[[reach+.13,a1-.04,0],[reach+.36,a1-.04,0]],.026);if (!far) beam(id('weight.brace'),[[reach+.15,a0,0],[reach+.24,a0+.10,0],[reach+.30,a1-.06,0]],.014)
  }))
  // Weights are seated without turning the skin, so the outline is the same in every level.
  around(k=>{const a=PI/4+k*PI/2,r=reach+.42;spun(w,'weight.'+k,'lacquer',cast,[[0,a1-.16],[.05,a1-.13],[.10,a1-.04],[.05,a1+.05],[0,a1+.11]],{at:[r*sin(a),0,r*cos(a)],n:8,...o})})
  // Wire cage on top of the pole.
  const bulge=t=>.11+.33*sin(PI*min(1,.06+t*.94))**.7
  for (let i=0;i<8;i++) {const a=i*PI/4;beam('cage.'+i,path(w.detail(14,8,5),t=>[bulge(t)*sin(a),mix(f.stay+.13,c1+.02,t),bulge(t)*cos(a)]),.018)}
  for (const [i,t] of [.42,.60].entries()) ring(w,'cage.ring.'+i,'lacquer',cast,[0,mix(c0,c1,t),0],bulge(t),.020,{n:w.detail(40,24,12),sides:bar,...o})
}

function deskLamp(w,b,m) {
  const n=w.detail(72,32,14),H=m.height,x=m.width/2,z=m.depth/2-.004,rim=H-.222,pivot=H-.129,o={wear:.16,dirt:.04},tin=0x2d5241
  spun(w,'foot','lacquer',cast,[[0,0],[.082,0],[.085,.004],[.085,.012],[.078,.018],[.040,.026],[.022,.040],[.012,.060],[.0085,.060]],{n,...o})
  const fork=rim-.065
  spun(w,'stem','brass',brass,[[.014,.055],[.014,.067],[.011,.071],[.011,fork-.026],
    [.018,fork-.018],[.021,fork],[.016,fork+.014],[0,fork+.018]],{n:w.detail(32,16,8),wear:.31})
  ring(w,'foot.bead','brass',brass,[0,.018,0],.077,.0021,{n,...o})
  // Banker's lamp. A rolled barrel with a porcelain lining and two pivot cheeks.
  const span=x-.034,arc=w.detail(40,20,10)
  const shell=(a,r)=>[pivot+.125*r*cos(a),z*r*sin(a)]
  for (const inside of [false,true]) {
    const radius=inside?1-.005/z:1,material=inside?'china':'lacquer',color=inside?opal:tin
    w.skin('barrel.'+inside,material,color,arc,1,(u,v)=>{
      const [y,d]=shell((u-.5)*PI,radius)
      return [span*(2*v-1),y,d,u,v,1]
    },{reverse:inside,...o})
    for (const s of signs) {
      const d=s*z*radius
      w.skin('apron.'+s+'.'+inside,material,color,1,1,(u,v)=>
        [span*(2*u-1),mix(rim,pivot,v),d,u,v,1],{reverse:(s<0)!==inside,...o})
    }
  }
  for (const s of signs) {
    const X=s*span
    w.sweep('welt.'+s,'brass',brass,[[X,rim,-z],...path(arc,t=>[X,...shell((t-.5)*PI,1)]),[X,rim,z]],.004,{n:w.detail(8,6,4)})
    rod(w,'joint.'+s,'brass',brass,[X,pivot,-z],[X,pivot,z],.0045)
    slab(w,'cheek.'+s,'lacquer',tin,[.004,z],[rim,pivot],{at:[X,0],r:.003,...o})
    w.skin('lining.'+s,'china',opal,arc,1,(u,v)=>[X-s*.004,...shell((u-.5)*PI,v*(1-.005/z)),u,v,1],
      {centre:true,reverse:s<0,...o})
    w.skin('end.'+s,'lacquer',tin,arc,1,(u,v)=>[X,...shell((u-.5)*PI,v),u,v,1],{centre:true,reverse:s>0,...o})
    w.skin('return.'+s,'brass',brass,1,1,(u,v)=>[span*(2*u-1),rim,s*(z-.005*v),u,v,1],{reverse:s>0})
    rod(w,'lip.'+s,'brass',brass,[-span,rim,s*(z-.003)],[span,rim,s*(z-.003)],.005,{wear:.36})
    const arm=x-.017
    wire(w,'yoke.'+s,'brass',brass,[[0,fork,0],[s*arm*.72,fork,0],[s*arm,fork+.036,0],[s*arm,pivot,0]],.008,{wear:.31})
    rod(w,'axle.'+s,'brass',brass,[s*(span-.028),pivot,0],[s*x,pivot,0],.013)
    rod(w,'pivot.'+s,'lacquer',cast,[s*(x-.027),pivot,0],[s*(x-.006),pivot,0],.026)
    ring(w,'washer.'+s,'brass',brass,[s*(x-.006),pivot,0],.021,.0025,{axis:'x',n:w.detail(22,12,8)})
    // Opposed bayonet holders and opal bulbs.
    placed(w,[s*(span-.004),pivot,0],[0,0,s*PI/2],()=>{
      const L=span*.87
      spun(w,'socket.'+s,'china',opal,[[.026,0],[.03,.01],[.03,.048],[.018,.048]],{n:n/2})
      spun(w,'bulb.'+s,'china',opal,[[.018,.047],[.028,L*.68],[.029,L*.84],[.02,L*.96],[0,L]],{n:n/2})
    })
  }
  // Thumb switch on the weighted base.
  spun(w,'switch','brass',brass,[[.014,.018],[.014,.028],[.011,.031],[0,.031]],{at:[0,0,.056],n:w.detail(24,12,8)})
  spun(w,'button','lacquer',cast,[[.008,.03],[.008,.038],[.006,.04],[0,.04]],{at:[0,0,.056],n:w.detail(20,10,6)})
  ring(w,'stem.collar','brass',brass,[0,fork-.026,0],.012,.002,{n:w.detail(24,16,8)})
  const pull=span-.021
  w.sweep('chain','brass',brass,path(w.detail(36,16,6),t=>[pull,mix(pivot,rim-.078,t),.016]),(t,i)=>i%2?.0024:.0012,{n:5})
  spun(w,'pull','brass',brass,[[0,rim-.098],[.008,rim-.095],[.006,rim-.08],[0,rim-.076]],{at:[pull,0,.016],n:w.detail(16,10,6)})
}
const emitters={gasLantern,latticeLamp,deskLamp}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
