import { Matrix4 } from 'three'
import { TAU, mix, path, curve } from '../skin.js'
import { beam as hewn, block, turned, tone, iron } from '../craft.js'
import { signs } from '../geometry.js'

const {sin,cos,PI,min,max}=Math
export const hide=0x1d1916,brassTone=0xc99a4a,tan=0x6d4426

/** Beam whose first width is vertical when it runs along the carriage. */
export const beam=(w,id,a,b,size,o={})=>hewn(w,id,a,b,size,{...(Math.abs(b[2]-a[2])>Math.hypot(b[0]-a[0],b[1]-a[1])?{side:[0,1,0]}:{}),...o})

/** Painted coach wheel around X: felloes, tyre, dished tapering spokes, turned hub and a metal cap. */
export function coachWheel(w,id,[x,y,z],R,s,{spokes=12,paint,line,width=.044}) {
  const h=width/2,f=.062,at=[x,y,z],n=w.detail(72,40,22),loop=(r0,r1,q)=>[[r1,-q],[r1,q],[r0,q*.8],[r0,-q*.8],[r1,-q]]
  turned(w,id+'.felloe','lacquer',paint,loop(R-f,R-.012,h),{at,axis:'x',n,wear:.1,light:u=>Math.abs((u*spokes/2)%1-.5)>.487?.55:1})
  turned(w,id+'.tyre','steel',iron,[[R,-h],[R,h],[R-.013,h],[R-.013,-h],[R,-h]],{at,axis:'x',n,wear:.6,dirt:.5})
  if (w.lod==='near') turned(w,id+'.line','lacquer',line,[[R-.030,s*(h*.93)],[R-.030,s*(h*.93+.0015)],[R-.036,s*(h*.93+.0015)],[R-.036,s*(h*.93)]],{at,axis:'x',n,wear:0,reverse:s<0})
  const hub=[[0,-.115],[.040,-.115],[.052,-.10],[.050,-.07],[.074,-.045],[.080,0],[.074,.045],[.050,.07],[.052,.10],[.040,.115],[0,.115]]
  turned(w,id+'.hub','lacquer',paint,hub,{at,axis:'x',n:w.detail(28,16,9),wear:.1})
  turned(w,id+'.cap','brass',brassTone,s>0?[[.041,.110],[.043,.135],[.034,.142],[0,.142]]:[[0,-.142],[.034,-.142],[.043,-.135],[.041,-.110]],{at,axis:'x',n:w.detail(24,14,8)})
  for (const q of signs) turned(w,id+'.band.'+q,'steel',iron,[[.050,q*.080-.007],[.057,q*.080-.007],[.057,q*.080+.007],[.050,q*.080+.007]],{at,axis:'x',n:w.detail(24,14,8)})
  for (let i=0;i<spokes;i++) {
    const a=(i+.5)*TAU/spokes,p=(r,q)=>[x+q,y+r*cos(a),z+r*sin(a)]
    w.sweep(id+'.spoke.'+i,'lacquer',paint,[p(.066,-s*.030),p(R*.35,-s*.020),p(R-f+.008,0)],t=>[mix(.013,.011,t),mix(.024,.015,t)],{n:w.detail(10,6,4),normal:[1,0,0],cap:false,wear:.1})
    if (w.lod==='near') w.sweep(id+'.stripe.'+i,'lacquer',line,[p(.10,-s*.029+s*.0125),p(R*.35,-s*.020+s*.0125),p(R-f-.02,s*.0110)],[.0014,.0022],{n:4,normal:[1,0,0],cap:false,wear:0})
  }
}

/**
 * Closed carriage body. A plan quarter runs from the door post along the side,
 * round the corner and to the middle of the end. Side and end lean with height.
 */
export function coachBody(w,b,m,{paint,upper=hide,top=upper,line,lining,seats,roofRise=.075}) {
  const D=m.door,F=m.floor,B=m.belt,H=m.roof,r=.085,g=.022
  // Lower panels tuck in towards the floor like a boat.
  const k=y=>y>=B?1:1-.62*((B-y)/(B-F))**2.1
  const W=y=>m.width*(y>=B?1+.02*(y-B)/(H-B):1-.17*((B-y)/(B-F))**2),L=y=>max(D+r+.02,m.half*(y>=B?1+.02*(y-B)/(H-B):mix(.60,1,k(y))))
  const point=(y,s,inset=0)=>{
    const wx=W(y)-inset,l=L(y)-inset,q=max(.01,r-inset)
    if (s<=1) return [wx,mix(D,l-q,s)]
    if (s<=2) { const a=(s-1)*PI/2;return [wx-q+q*cos(a),l-q+q*sin(a)] }
    return [mix(wx-q,0,s-2),l]
  }
  const stops=(a,b)=>{
    const c=[a],n=w.detail(7,4,2)
    if (a<1) c.push(1)
    if (b>1) for (let i=1;i<=n;i++) { const s=1+i/n;if (s>a&&s<b) c.push(s) }
    if (c.at(-1)!==b) c.push(b)
    return c
  }
  const panel=(id,name,color,[sx,sz],y0,y1,s0,s1,{inset=0,inner=false,n=1,...o}={})=>{
    const list=stops(s0,s1),flip=sx*sz<0
    w.skin(id,name,color,list.length-1,n,(_,v,i)=>{
      const y=mix(y0,y1,v),[x,z]=point(y,list[i],inset),up=inner&&y<B?.03*(B-y)/(B-F):0
      return [sx*x,y+up,sz*z,(x+z)/.28,y/.28,1]
    },{reverse:flip===inner,wear:.05,dirt:(x,y)=>.10+.35*max(0,1-(y-F)/.5),...o})
  }
  const rail=(id,name,color,y,radius,inset=0,s0=0)=>{
    for (const sx of signs) for (const sz of signs) {
      const list=stops(s0,3)
      w.sweep(id+'.'+sx+'.'+sz,name,color,list.map(s=>{const [x,z]=point(y,s,inset);return [sx*x,y,sz*z]}),radius,{n:w.detail(8,6,4),normal:[0,1,0],cap:s0===0,wear:.1})
    }
  }
  const n=w.detail(12,6,3),win=[B+.10,H-.20]
  for (const sx of signs) for (const sz of signs) {
    const id=sx+'.'+sz
    panel('panel.low.'+id,'lacquer',paint,[sx,sz],F,B,0,3,{n})
    panel('panel.low.in.'+id,'cloth',lining,[sx,sz],F+.03,B,0,3,{n,inset:g+.012,inner:true})
    panel('panel.high.'+id,'lacquer',upper,[sx,sz],B,H,0,2)
    panel('panel.high.in.'+id,'cloth',lining,[sx,sz],B,H,0,2,{inset:g,inner:true})
    // The end facing the horses is glazed, the rear end closed.
    for (const [part,a,c] of sz>0?[['sill',B,win[0]],['head',win[1],H]]:[['back',B,H]]) {
      panel('end.'+part+'.'+id,'lacquer',upper,[sx,sz],a,c,2,3)
      panel('end.in.'+part+'.'+id,'cloth',lining,[sx,sz],a,c,2,3,{inset:g,inner:true})
    }
    // Door post, closing the wall thickness.
    w.skin('post.'+id,'lacquer',upper,1,n,(u,v)=>{const y=mix(F,H,v),x=W(y)-g*u;return [sx*x,y,sz*D,u*.1,y/.28,.8]},{reverse:sx*sz<0})
  }
  // Front window: post, frame and two panes.
  const zf=L(1.6),xw=W(1.6)-r
  beam(w,'front.post',[0,win[0],zf-.012],[0,win[1],zf-.012],[.050,.030],{name:'lacquer',color:upper,side:[1,0,0],rough:0})
  for (const s of signs) {
    b.box('front.pane.'+s,'window',[s*xw/2,(win[0]+win[1])/2,zf-.012],[xw-.03,win[1]-win[0],.004],{radius:0})
    for (const [i,y] of win.entries()) b.box('front.frame.'+s+'.'+i,'lacquer',[s*xw/2,y,zf-.012],[xw,.026,.032],{color:tan,radius:.003})
    b.box('front.side.'+s,'lacquer',[s*(xw-.012),(win[0]+win[1])/2,zf-.012],[.026,win[1]-win[0],.032],{color:tan,radius:.003})
  }
  // Floor and roof close the plan outline.
  const outline=[]
  for (const [sx,sz,back] of [[1,1,0],[-1,1,1],[-1,-1,0],[1,-1,1]]) { const l=stops(0,3);(back?l.reverse():l).forEach(s=>outline.push([sx,sz,s])) }
  const lid=(id,name,color,y,inset,rise,down,rows=1)=>w.skin(id,name,color,outline.length,rows,(_,v,i)=>{
    const [sx,sz,s]=outline[i%outline.length],[x,z]=point(y,s,inset)
    return [sx*x*v,y+rise*(1-v**3),sz*z*v,x*v/.28,z*v/.28,1]
  },{centre:true,seam:true,reverse:down,wear:.05,dirt:.1})
  lid('floor','lacquer',upper,F,0,0,true);lid('floor.top','cloth',lining,F+.03,.09,0,false)
  lid('roof','lacquer',top,H+.012,-.022,roofRise,false,w.detail(6,3,1));lid('ceiling','cloth',lining,H-.01,g,.03,true)
  rail('cornice','lacquer',upper,H,.022,-.010);rail('cornice.line','brass',line,H-.026,.006,-.004)
  for (const sx of signs) {
    beam(w,'cornice.door.'+sx,[sx*(W(H)+.010),H,-D],[sx*(W(H)+.010),H,D],[.044,.044],{name:'lacquer',color:upper,rough:0,cut:.012})
    b.box('lintel.'+sx,'lacquer',[sx*(W(H)-.012),H-.045,0],[.030,.09,2*D],{color:upper,radius:.002})
    beam(w,'sill.'+sx,[sx*(W(F)-.018),F+.022,-D],[sx*(W(F)-.018),F+.022,D],[.036,.044],{name:'lacquer',color:paint,rough:0})
  }
  rail('belt','lacquer',upper,B,.013,-.004);rail('belt.line','brass',line,B-.019,.0045,-.003);rail('waist.line','lacquer',line,B-.17,.0035,-.001)
  rail('rocker','lacquer',upper,F+.012,.018,-.002)
  // Doors with a drop glass. Only the +X door moves.
  for (const sx of signs) {
    const y0=F+.05,y1=H-.095,o=[sx*(m.width+.004),y0,D],moving=sx>0,id='door.'+sx,e=.004,Dz=D-e
    if (moving) { w.rig='door';w.frame=new Matrix4().makeTranslation(-o[0],-o[1],-o[2]) }
    const face=(tag,name,color,a,c,z0,z1,off,inner)=>w.skin(id+'.'+tag,name,color,1,n,(u,v)=>{
      const y=mix(a,c,v),z=mix(z0,z1,u);return [sx*(W(y)+off),y,z,z/.28,y/.28,1]
    },{reverse:(sx>0)!==!!inner,wear:.05,dirt:(x,y)=>.10+.35*max(0,1-(y-F)/.5)})
    face('low','lacquer',paint,y0,B,-Dz,Dz,.003);face('low.in','cloth',lining,y0,B,-Dz,Dz,-g,true)
    face('mid','lacquer',upper,B,win[0],-Dz,Dz,.003);face('mid.in','cloth',lining,B,win[0],-Dz,Dz,-g,true)
    face('head','lacquer',upper,win[1],y1,-Dz,Dz,.003);face('head.in','cloth',lining,win[1],y1,-Dz,Dz,-g,true)
    for (const q of signs) {
      beam(w,id+'.stile.'+q,[sx*(W(B)-.010),win[0],q*(Dz-.022)],[sx*(W(y1)-.010),win[1],q*(Dz-.022)],[.044,.026],{side:[0,0,1],name:'lacquer',color:upper,rough:0})
      w.sweep(id+'.edge.'+q,'lacquer',upper,path(n,t=>{const y=mix(y0,y1,t);return [sx*(W(y)-.009),y,q*Dz]}),[.014,.003],{n:w.detail(8,6,4),normal:[1,0,0]})
    }
    beam(w,id+'.belt',[sx*(m.width+.006),B,-Dz],[sx*(m.width+.006),B,Dz],[.026,.024],{name:'lacquer',color:upper,rough:0,cut:.008})
    beam(w,id+'.belt.line',[sx*(m.width+.006),B-.019,-Dz],[sx*(m.width+.006),B-.019,Dz],[.009,.008],{name:'brass',color:line,rough:0,cut:.002})
    beam(w,id+'.waist.line',[sx*(W(B-.17)+.004),B-.17,-Dz],[sx*(W(B-.17)+.004),B-.17,Dz],[.006,.004],{name:'lacquer',color:line,rough:0,cut:.001})
    for (const [i,y] of win.entries()) beam(w,id+'.frame.'+i,[sx*(m.width-.004),y,-Dz+.044],[sx*(m.width-.004),y,Dz-.044],[.024,.022],{name:'lacquer',color:tan,rough:0,side:[0,1,0]})
    w.skin(id+'.pane','window',0x9fadab,1,1,(u,v)=>[sx*(m.width-.006),mix(win[0],win[1],v),mix(-Dz+.044,Dz-.044,u),u,v,1],{reverse:sx>0,wear:0,dirt:0})
    // Painted arms: a shield on the lower panel.
    if (w.lod!=='far') for (const [i,[q,c]] of [[1,line],[.86,0x7a1f22]].entries()) w.sweep(id+'.arms.'+i,'lacquer',c,path(8,t=>{const y=B-.36+.13*t;return [sx*(W(y)+.004+i*.0006),y,0]}),t=>[.0012,.052*q*sin(PI*min(.5,.06+t*.60))],{n:w.detail(12,8,4),normal:[1,0,0],wear:0,dirt:0})
    turned(w,id+'.handle','brass',brassTone,[[.013,0],[.013,.004],[.006,.007],[.006,.026],[.011,.030],[.011,.036],[0,.040]],{at:[0,0,0],axis:'x',n:w.detail(16,10,6),...handle(w,sx,m,B)})
    w.frame=null;w.rig='fixed'
  }
  for (const [i,[z,face]] of seats.entries()) {
    const at=F+.02,X=W(B)-.05
    block(w,'seat.base.'+i,'cloth',lining,[[at,X-.12,.06,0,z+face*.10],[at+.10,X-.06,.12,0,z+face*.06],[at+.24,X-.02,.20,0,z]],{cut:.01})
    block(w,'seat.pad.'+i,'cloth',0x7d6a4c,[[at+.24,X-.02,.215,0,z],[at+.27,X,.23,0,z],[at+.34,X,.23,0,z],[at+.38,X-.03,.20,0,z]],{cut:.03})
    const zb=z-face*.23
    for (let j=0;j<(w.lod==='far'?1:6);j++) { const q=w.lod==='far'?X:X/6;block(w,'seat.back.'+i+'.'+j,'cloth',0x7d6a4c,[[at+.36,q-.008,.035,w.lod==='far'?0:-X+q*(2*j+1),zb],[at+.42,q-.002,.055,w.lod==='far'?0:-X+q*(2*j+1),zb],[at+.88,q-.002,.045,w.lod==='far'?0:-X+q*(2*j+1),zb-face*.01],[at+.94,q-.012,.02,w.lod==='far'?0:-X+q*(2*j+1),zb-face*.02]],{cut:.02}) }
  }
  return {W,L}
}
// The knob sits on the closing edge of the door.
const handle=(w,sx,m,B)=>({at:[sx*(m.width+.006),B-.075,-m.door+.055],...(sx<0?{reverse:true}:{})})

/**
 * Perch, axles, wheels, C-springs and braces of a four-wheeled carriage. With m.strap
 * there are two perches, m.perch from the middle, and the body lies on two long straps.
 */
export function underCarriage(w,b,m,{paint,line,rim}) {
  const [R,Q]=m.radii,[za,zb]=m.axles,T=m.track,o={wear:.12,dirt:.35,rough:0},n=w.detail(10,7,4)
  for (const [i,id] of ['rear','front'].entries()) {
    const r=m.radii[i],z=m.axles[i]
    w.rig=i?'steer':'fixed'
    beam(w,id+'.axle',[-T+.05,r,z],[T-.05,r,z],[.060,.066],{name:'lacquer',color:paint,cut:.01,...o})
    w.rig=id
    for (const s of signs) coachWheel(w,id+'.wheel.'+s,[s*T,0,0],r,s,{spokes:i?10:14,paint:rim,line})
    w.rig='fixed'
  }
  const bed=.66
  for (const s of signs) beam(w,'rear.stay.'+s,[s*.40,R,za],[s*.40,R+.16,za],[.05,.06],{name:'lacquer',color:paint,...o})
  beam(w,'rear.bed',[-.52,R+.12,za],[.52,R+.12,za],[.075,.085],{name:'lacquer',color:paint,cut:.012,...o})
  // Turntable over the smaller front wheels.
  w.rig='steer'
  beam(w,'front.bed',[-.50,bed,zb],[.50,bed,zb],[.075,.085],{name:'lacquer',color:paint,cut:.012,...o})
  turned(w,'fifth.wheel','steel',iron,[[.25,bed-.062],[.29,bed-.062],[.29,bed-.046],[.25,bed-.046],[.25,bed-.062]],{at:[0,0,zb],n:w.detail(44,26,14)})
  for (const s of signs) beam(w,'front.block.'+s,[s*.40,Q,zb],[s*.40,bed-.03,zb],[.05,.06],{name:'lacquer',color:paint,...o})
  w.rig='fixed'
  beam(w,'front.upper',[-.50,R+.12,zb],[.50,R+.12,zb],[.075,.085],{name:'lacquer',color:paint,cut:.012,...o})
  const perch=(id,x)=>w.sweep(id,'lacquer',paint,curve([[x,R+.08,za],[x,.665,za*.6],[x,.645,0],[x,.665,zb*.6],[x,R+.08,zb]],w.detail(24,12,5)),[.040,.030],{n,wear:.1,dirt:.4})
  if (m.strap) { for (const s of signs) perch('perch.'+s,s*m.perch);strapping(w,b,m,paint) }
  else {
  perch('perch',0)
  for (const s of signs) w.sweep('wing.'+s,'steel',iron,curve([[s*.38,R+.10,za],[s*.24,.70,za*.62],[0,.655,za*.12]],w.detail(12,6,3)),.014,{n,dirt:.4})
  // C-springs in leaves, with a leather brace round each.
  for (const [i,[z,d]] of [[za,-1],[zb,1]].entries()) for (const s of signs) {
    const x=s*.46,at=t=>[[0,R+.15],[.10,R+.20],[.185,R+.36],[.17,R+.56],[.05,R+.66],[-.045,R+.62]].map(([p,y])=>[x,y+t*(.02),z+d*(p+t*.045)])
    for (let j=0;j<w.detail(4,2,1);j++) {
      const c=curve(at(-j*.24),w.detail(28,14,7)).slice(0,Math.ceil(w.detail(29,15,8)*(1-j*.17)))
      w.sweep('spring.'+i+'.'+s+'.'+j,'steel',0x34332f,c,[.0052,.024],{n:w.detail(8,6,4),normal:[0,1,0],wear:.2})
    }
    const top=[x,R+.645,z-d*.045],low=[x,m.floor+.06,d*(m.half*.60+.02)]
    w.sweep('brace.'+i+'.'+s,'rubber',0x2c1d14,[[x,R+.665,z+d*.05],top,[x,mix(top[1],low[1],.55),mix(top[2],low[2],.45)],low],[.006,.022],{n:w.detail(8,6,4),normal:[0,0,1]})
    b.box('buckle.'+i+'.'+s,'brass',[x,mix(top[1],low[1],.55),mix(top[2],low[2],.45)],[.058,.044,.022],{color:brassTone,radius:.003})
    beam(w,'loop.'+i+'.'+s,[x,m.floor+.05,d*(m.half*.40)],[x,m.floor+.06,d*(m.half*.60+.04)],[.045,.022],{name:'steel',color:iron,...o})
  }
  }
  // Futchells, splinter bar and pole swing with the front axle.
  w.rig='steer'
  const [zs,xs]=m.bar
  for (const s of signs) beam(w,'futchell.'+s,[s*.16,.62,zb-.42],[s*.10,.72,zs],[.045,.05],{name:'lacquer',color:paint,...o})
  beam(w,'splinter',[-xs,.74,zs],[xs,.74,zs],[.055,.06],{name:'lacquer',color:paint,cut:.014,...o})
  for (const s of signs) for (const q of [.12,1]) turned(w,'roller.'+s+'.'+q,'steel',iron,[[.020,.768],[.030,.775],[.018,.785],[.018,.805],[.030,.815],[0,.82]],{at:[s*(xs*q-(q===1?.03:0)),0,zs],n:w.detail(16,10,6)})
  w.sweep('pole','lacquer',paint,curve([[0,.70,zs-.40],[0,.735,zs],[0,.80,mix(zs,m.pole,.4)],[0,.96,m.pole]],w.detail(16,8,4)),t=>mix(.036,.024,t),{n,wear:.12,dirt:.2})
  turned(w,'pole.head','steel',iron,[[.026,m.pole-.07],[.030,m.pole-.06],[.030,m.pole-.01],[.020,m.pole]],{at:[0,.956,0],axis:'z',n:w.detail(16,10,6)})
  for (const s of signs) w.sweep('pole.ring.'+s,'steel',iron,path(w.detail(16,10,6),t=>[s*.035+s*.022*(1-cos(t*TAU)),.945+.024*sin(t*TAU),m.pole-.035]),.004,{n:w.detail(7,5,4),closed:true,normal:[0,0,1]})
  w.rig='fixed'
}

/** Two straps from posts on the front bed below the body to a winch at the rear, where they are drawn tight. */
function strapping(w,b,m,paint) {
  const [R]=m.radii,[za,zb]=m.axles,x=m.strap,y=R+.36,o={name:'lacquer',color:paint,rough:0,wear:.12,dirt:.3},n=w.detail(14,8,5)
  for (const [i,z] of [za,zb].entries()) {
    const d=i?-1:1
    for (const s of signs) {
      w.sweep('horn.'+i+'.'+s,'lacquer',paint,curve([[s*.44,R+.12,z],[s*.44,R+.24,z-d*.045],[s*.44,y,z],[s*.44,y+.09,z+d*.02]],w.detail(12,7,4)),t=>[mix(.036,.026,t),mix(.044,.030,t)],{n,normal:[1,0,0],wear:.12})
      turned(w,'horn.cap.'+i+'.'+s,'brass',brassTone,[[.012,y+.085],[.030,y+.095],[.034,y+.120],[.020,y+.145],[0,y+.150]],{at:[s*.44,0,z+d*.02],n:w.detail(16,10,6)})
    }
    turned(w,'winch.'+i,'wood',0x6b4c30,[[0,-.47],[.030,-.47],[.030,.47],[0,.47]],{at:[0,y,z],axis:'x',n:w.detail(16,10,6)})
  }
  for (const s of signs) turned(w,'ratchet.'+s,'steel',iron,[[.030,s*.475-.008],[.060,s*.475-.008],[.060,s*.475+.008],[.030,s*.475+.008]],{at:[0,y,za],axis:'x',n:w.detail(18,12,8)})
  // The body rests where the straps run level.
  const e=m.half*.62,low=m.floor-.014
  for (const s of signs) {
    const line=[[s*x,y+.034,za-.012],[s*x,y+.030,za+.030],[s*x,mix(low,y,.45),mix(-e,za,.62)],[s*x,low+.010,-e],[s*x,low,-e*.8],[s*x,low,e*.8],[s*x,low+.010,e],[s*x,mix(low,y,.45),mix(e,zb,.62)],[s*x,y+.030,zb-.030],[s*x,y+.034,zb+.012]]
    w.sweep('strap.'+s,'rubber',0x2c1d14,curve(line,w.detail(40,22,10)),[.009,.042],{n:w.detail(8,6,4),normal:[0,1,0]})
    for (const d of signs) beam(w,'cradle.'+s+'.'+d,[s*x-.07,m.floor-.002,d*e*.86],[s*x+.07,m.floor-.002,d*e*.86],[.050,.022],{side:[0,0,1],name:'steel',color:iron,rough:0})
  }
}

/** Square carriage lamp on a bracket. */
export function carriageLamp(w,b,id,[x,y,z],s,wall) {
  b.box(id+'.case','brass',[x,y-.085,z],[.105,.030,.105],{color:hide,radius:.004})
  for (const p of signs) for (const q of signs) b.box(id+'.post.'+p+'.'+q,'brass',[x+p*.046,y,z+q*.046],[.012,.15,.012],{color:brassTone,radius:.002})
  b.box(id+'.pane','window',[x,y,z],[.084,.142,.084],{radius:0,color:0xe8dcc0})
  turned(w,id+'.candle','paper',0xefe3c4,[[.010,y-.07],[.010,y-.005],[0,y]],{at:[x,0,z],n:w.detail(12,8,5),wear:0,dirt:0})
  block(w,id+'.hood','brass',hide,[[y+.075,.056,.056,x,z],[y+.090,.058,.058,x,z],[y+.120,.030,.030,x,z],[y+.150,.026,.026,x,z],[y+.160,.034,.034,x,z],[y+.170,.010,.010,x,z]],{cut:.004})
  turned(w,id+'.tail','brass',brassTone,[[.010,y-.24],[.016,y-.23],[.016,y-.13],[.030,y-.10]],{at:[x,0,z],n:w.detail(16,10,6)})
  w.sweep(id+'.bracket','steel',iron,[[wall,y-.10,z],[mix(wall,x,.5),y-.135,z],[x,y-.15,z]],.009,{n:w.detail(8,6,4)})
}
