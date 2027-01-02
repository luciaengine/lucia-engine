import { signs } from '../geometry.js'
import { TAU, mix, path, limit } from '../skin.js'
import { crafted, beam, block, turned, tone, oak } from '../craft.js'

const {sin,cos,abs,PI,sqrt,max}=Math,brass=0xb58f4a,black=0x1b1d1e,iron=0x34332f,cream=0xe0d5b4,china=0xf0ebdc
const slats=[0xb08548,0xa57a40,0xbb9155]

export function emit(b,plan) {
  const w=crafted(b),m=plan.measures,X=m.half,C=m.saloon,E=m.ends,F=m.floor,T=m.eaves
  const paint=tone(w,3,[0x2c4a38,0x6a2a22,0x27405a]),flat={rough:0,wear:.08}
  const bar=(id,points,r,color=brass,name='brass')=>w.sweep(id,name,color,points,r,{n:w.detail(8,6,4),wear:.2})
  const put=(id,name,color,x0,y0,z0,x1,y1,z1,radius=.003)=>b.box(id,name,[(x0+x1)/2,(y0+y1)/2,(z0+z1)/2],[abs(x1-x0),abs(y1-y0),abs(z1-z0)],{color,radius})

  // Running gear: disc wheels with four openings, axles, plate frames, springs.
  for (const [i,z] of m.axles.entries()) {
    w.rig='axle'+i
    b.rod('axle.'+i,'steel',[-.60,0,0],[.60,0,0],.05,{color:iron,rig:w.rig})
    for (const s of signs) {
      const R=m.radius,at=[s*m.gauge,0,0],n=w.detail(44,28,16),p=[[.05,-.035],[.09,-.035],[.10,-.015],[R-.07,-.012],[R-.06,-.05],[R,-.05],[R-.002,.035],[R-.06,.04],[R-.07,.012],[.10,.015],[.09,.075],[0,.075]]
      turned(w,'wheel.'+i+'.'+s,'steel',0x4b4843,s>0?p:p.map(([r,y])=>[r,-y]).reverse(),{at,axis:'x',n,wear:.3})
      if (w.lod!=='far') for (let k=0;k<4;k++) {const a=k*PI/2+.4;turned(w,'hole.'+i+'.'+s+'.'+k,'steel',0x161514,s>0?[[.055,.0135],[0,.0135]]:[[0,-.0135],[.055,-.0135]],{at:[s*m.gauge,.21*sin(a),.21*cos(a)],axis:'x',n:w.detail(14,8,6),wear:0})}
    }
    w.rig='fixed'
  }
  for (const s of signs) {
    const x=s*.72
    beam(w,'truck.'+s,[x,.60,-1.75],[x,.60,1.75],[.14,.05],{side:[0,1,0],name:'steel',color:iron,...flat})
    for (const [i,z] of m.axles.entries()) {
      block(w,'box.'+i+'.'+s,'steel',iron,[[.28,.055,.11,x,z],[.30,.075,.13,x,z],[.50,.075,.13,x,z],[.53,.05,.10,x,z]],{cut:.02})
      for (let k=0;k<w.detail(5,3,1);k++) {const L=.46-k*.075;w.sweep('leaf.'+i+'.'+s+'.'+k,'steel',0x3f3d39,path(w.detail(8,4,2),t=>[x,.70+.045*(2*t-1)**2*(L/.46)**2-k*.014,z+L*(2*t-1)]),[.006,.036],{n:4})}
    }
    // Guard board between the wheels.
    beam(w,'guard.'+s,[s*.93,.31,-1.6],[s*.93,.31,1.6],[.16,.025],{side:[0,1,0],color:tone(w,s+9,oak),key:s+9})
    for (const z of [-1.3,0,1.3]) bar('guard.stay.'+s+'.'+z,[[s*.90,.33,z],[s*.88,.55,z],[s*.80,.74,z]],.012,iron,'steel')
    beam(w,'sill.'+s,[s*.88,.72,-3.95],[s*.88,.72,3.95],[.11,.07],{side:[0,1,0],name:'steel',color:black,...flat})
  }
  if (m.motor&&w.lod!=='far') for (const s of signs) block(w,'motor.'+s,'steel',iron,[[.20,.24,.20,0,s*.52],[.26,.32,.27,0,s*.52],[.58,.32,.27,0,s*.52],[.64,.22,.20,0,s*.52]],{cut:.05})
  put('floor','wood',tone(w,20,oak),-.93,F-.05,-3.1,.93,F,3.1)
  if (w.lod==='near') for (let i=0;i<12;i++) beam(w,'lath.'+i,[(i-5.5)*.072,F+.004,-C+.06],[(i-5.5)*.072,F+.004,C-.06],[.03,.010],{side:[1,0,0],color:tone(w,i+22,oak),key:i+22,cut:.002})

  // Saloon: panelled below, posts and panes above, matchboard lining.
  const n=m.windows,p=2*C/n
  for (const s of signs) {
    const x=s*(X-.03),lining=tone(w,40,slats)
    put('panel.'+s,'lacquer',paint,x-.02,F-.02,-C,x+.02,1.50,C); put('lining.'+s,'wood',lining,x-s*.022,F,-C+.02,x-s*.032,1.50,C-.02)
    put('frieze.'+s,'lacquer',paint,x-.02,2.42,-C,x+.02,T+.02,C); put('lining.top.'+s,'wood',lining,x-s*.022,2.42,-C+.02,x-s*.032,T+.02,C-.02)
    for (const [y,h,c] of [[F+.02,.05,black],[1.50,.045,paint],[2.43,.03,paint]]) beam(w,'rail.'+s+'.'+y,[x+s*.018,y,-C],[x+s*.018,y,C],[h,.03],{side:[0,1,0],name:'lacquer',color:c,cut:.008,...flat})
    for (let i=0;i<=n;i++) beam(w,'post.'+s+'.'+i,[x,1.50,-C+i*p],[x,2.44,-C+i*p],[i%n?.075:.10,.05],{name:'lacquer',color:paint,cut:.010,...flat})
    for (let i=0;i<n;i++) {
      const z0=-C+i*p+.045,z1=z0+p-.09
      put('pane.'+s+'.'+i,'window',0xaebcbb,x-.003,1.52,z0,x+.003,2.42,z1,0)
      for (const [id,a,c] of [['low',[x,1.545,z0],[x,1.545,z1]],['bar',[x,2.17,z0],[x,2.17,z1]]]) beam(w,'sash.'+id+'.'+s+'.'+i,a,c,[.03,.026],{side:[0,1,0],color:tone(w,41,slats),key:41,cut:.004})
      // Painted lines frame each panel.
      if (w.lod!=='far') {const q=x+s*.0215,y0=F+.13,y1=1.42;for (const [k,a,c] of [[0,[q,y0,z0],[q,y0,z1]],[1,[q,y1,z0],[q,y1,z1]],[2,[q,y0,z0],[q,y1,z0]],[3,[q,y0,z1],[q,y1,z1]]]) beam(w,'line.'+s+'.'+i+'.'+k,a,c,[.009,.003],{side:k<2?[0,1,0]:[0,0,1],name:'lacquer',color:0xc9a55a,rough:0,cut:0,wear:0})}
    }
    // Long bench of slats with a curved back.
    const rows=[[.46,.445],[.53,.44],[.60,.437],[.67,.437],[.74,.44],[.81,.445],[.865,.53],[.885,.60],[.90,.67],[.91,.74]]
    for (const [i,[u,h]] of rows.entries()) beam(w,'slat.'+s+'.'+i,[s*u,F+h,-C+.08],[s*u,F+h,C-.08],[.052,.016],{side:i<6?[1,0,0]:[-.2*s,1,0],color:tone(w,i+50,slats),key:i+50,cut:.005})
    put('bench.front.'+s,'wood',lining,s*.47,F,-C+.08,s*.49,F+.43,C-.08)
    // Hand rail with leather straps.
    bar('hold.'+s,[[s*.42,2.40,-C+.02],[s*.42,2.40,C-.02]],.013)
    if (w.lod!=='far') for (let i=0;i<9;i++) {const z=(i-4)*.56;w.sweep('strap.'+s+'.'+i,'cloth',0x4a3020,[[s*.42,2.42,z-.012],[s*.42,2.27,z-.012],[s*.42,2.16,z-.045],[s*.42,2.12,z],[s*.42,2.16,z+.045],[s*.42,2.27,z+.012],[s*.42,2.42,z+.012]],[.010,.003],{n:4,normal:[1,0,0]})}
  }
  // End walls with a sliding door left open.
  for (const e of signs) {
    const z=e*C,o={name:'lacquer',color:paint,...flat}
    for (const s of signs) {
      put('end.'+e+'.'+s,'lacquer',paint,s*.34,F,z-.02,s*(X-.02),1.50,z+.02)
      put('end.pane.'+e+'.'+s,'window',0xaebcbb,s*.36,1.50,z-.003,s*(X-.06),2.36,z+.003,0)
      beam(w,'jamb.'+e+'.'+s,[s*.34,F,z],[s*.34,2.38,z],[.05,.05],{side:[1,0,0],...o})
    }
    beam(w,'lintel.'+e,[-X+.03,2.46,z],[X-.03,2.46,z],[.20,.045],{side:[0,1,0],...o}); beam(w,'end.rail.'+e,[.34,1.50,z],[X-.03,1.50,z],[.05,.05],{side:[0,1,0],...o}); beam(w,'end.rail.b'+e,[-X+.03,1.50,z],[-.34,1.50,z],[.05,.05],{side:[0,1,0],...o})
    put('door.'+e,'wood',tone(w,60,slats),.36,F+.01,z-e*.05,.94,1.52,z-e*.075); put('door.pane.'+e,'window',0xaebcbb,.42,1.56,z-e*.060,.88,2.28,z-e*.066,0)
    for (const [k,a,c] of [[0,[.38,1.5],[.38,2.34]],[1,[.92,1.5],[.92,2.34]],[2,[.36,2.31],[.94,2.31]]]) beam(w,'door.stile.'+e+'.'+k,[...a,z-e*.063],[...c,z-e*.063],[.05,.026],{side:k<2?[1,0,0]:[0,1,0],color:tone(w,60,slats),key:60+k})
  }

  // Open platforms with a round apron, posts, steps, gates and brake.
  const plan2=t=>{const a=PI*t,c=cos(a),s=sin(a);return [.93*Math.sign(c)*abs(c)**.62,C+.42+(E-C-.42)*s**.62]}
  for (const e of signs) {
    const N=w.detail(36,22,12),at=(u,y,d=0)=>{const [x,z]=plan2(u);return [x*(1+d/.93),y,e*(z+d*limit((z-C-.42)*4))]}
    for (const [id,color,d,flip] of [['apron',paint,0,false],['apron.in',tone(w,40,slats),-.025,true]]) w.skin(id+'.'+e,id==='apron'?'lacquer':'wood',color,N,w.detail(4,2,1),(u,v)=>{const y=mix(F-.12,m.apron,v),q=at(u,y,d);return [...q,u*3/.28,y/.28,1]},{reverse:(e>0)!==flip,wear:.10})
    w.sweep('apron.rail.'+e,'wood',tone(w,62,oak),path(N,u=>at(u,m.apron+.012,-.012)),[.018,.034],{n:w.detail(8,6,4),normal:[0,1,0]})
    w.sweep('apron.foot.'+e,'steel',black,path(N,u=>at(u,F-.10,.012)),[.05,.016],{n:6,normal:[0,1,0]})
    if (w.lod!=='far') w.sweep('apron.line.'+e,'lacquer',0xc9a55a,path(N,u=>at(u,1.46,.002)),[.005,.003],{n:4,normal:[0,1,0],wear:0})
    const rim=path(N,u=>at(u,F)),floor=[[.93,F,e*C],...rim,[-.93,F,e*C],[.93,F,e*C]],nf=floor.length-1
    for (const [id,y,up] of [['deck',F,true],['deck.under',F-.05,false]]) w.skin(id+'.'+e,'wood',tone(w,21,oak),nf,1,(u,v,i)=>{const q=floor[i];return [q[0]*v,y,mix(e*(C+.5),q[2],v),q[0]*v/.28,q[2]*v/.28,1]},{centre:true,reverse:(e>0)!==up})
    // Four posts carry the canopy.
    for (const u of [.13,.36,.64,.87]) {const q=at(u,m.apron,-.03);bar('pillar.'+e+'.'+u,[q,[q[0],T+.06,q[2]]],.021,black,'steel')}
    for (const s of signs) {
      put('step.'+e+'.'+s,'wood',tone(w,64,oak),s*.80,.395,e*(C+.10),s*1.08,.42,e*(C+.60))
      for (const z of [C+.13,C+.57]) bar('step.stay.'+e+'.'+s+'.'+z,[[s*1.04,.39,e*z],[s*.90,.40,e*z],[s*.88,.72,e*z]],.012,iron,'steel')
      bar('grab.'+e+'.'+s,[[s*(X-.02),.98,e*(C+.03)],[s*(X+.02),1.0,e*(C+.055)],[s*(X+.02),1.95,e*(C+.055)],[s*(X-.02),1.97,e*(C+.03)]],.013)
      bar('grab.outer.'+e+'.'+s,[[s*.93,F,e*(C+.68)],[s*.93,T+.04,e*(C+.68)]],.014)
    }
    // Lattice gate on the off side.
    for (const y of [.98,1.52]) bar('gate.'+e+'.'+y,[[-e*.93,y,e*(C+.05)],[-e*.93,y,e*(C+.67)]],.012,iron,'steel')
    if (w.lod!=='far') for (let i=0;i<5;i++) bar('gate.bar.'+e+'.'+i,[[-e*.93,.98,e*(C+.11+i*.125)],[-e*.93,1.52,e*(C+.11+i*.125)]],.007,iron,'steel')
    // Brake column with a swan-neck crank, bumper with coupling.
    turned(w,'brake.'+e,'steel',black,[[.06,F],[.05,F+.03],[.026,F+.05],[.026,1.76],[.035,1.77],[.035,1.80],[0,1.81]],{at:[e*.36,0,e*3.66],n:w.detail(14,10,6)})
    bar('brake.arm.'+e,[[e*.36,1.80,e*3.66],[e*.30,1.84,e*3.60],[e*.14,1.84,e*3.56]],.012); turned(w,'brake.grip.'+e,'wood',0x3a2416,[[0,1.83],[.016,1.835],[.022,1.90],[.016,1.96],[0,1.965]],{at:[e*.14,0,e*3.56],n:w.detail(12,8,6)})
    w.sweep('bumper.'+e,'steel',black,path(w.detail(12,8,4),t=>[mix(-.78,.78,t),.56,e*(E+.10-.20*(2*t-1)**2)]),[.075,.03],{n:6,normal:[0,1,0]})
    turned(w,'buffer.'+e,'steel',iron,e>0?[[.05,E+.08],[.05,E+.16],[.13,E+.17],[.13,E+.2],[0,E+.215]]:[[0,-E-.215],[.13,-E-.2],[.13,-E-.17],[.05,-E-.16],[.05,-E-.08]],{at:[0,.56,0],axis:'z',n:w.detail(24,16,10)})
    // Life guard under the platform.
    for (let i=0;i<w.detail(4,3,1);i++) beam(w,'catcher.'+e+'.'+i,[-.72,.13+i*.075,e*(3.42+i*.05)],[.72,.13+i*.075,e*(3.42+i*.05)],[.045,.02],{side:[0,1,0],color:tone(w,70+i,oak),key:70+i})
    for (const s of signs) bar('catcher.stay.'+e+'.'+s,[[s*.6,.12,e*3.41],[s*.6,.72,e*3.62]],.012,iron,'steel')
    if (m.motor) {
      // Controller with brass crank, one large lamp low on the apron.
      block(w,'controller.'+e,'steel',black,[[F,.17,.12,-e*.34,e*3.72],[1.70,.17,.12,-e*.34,e*3.72],[1.77,.15,.10,-e*.34,e*3.72]],{cut:.05})
      turned(w,'controller.hub.'+e,'brass',brass,[[.045,1.77],[.045,1.80],[.02,1.83],[0,1.835]],{at:[-e*.34,0,e*3.72],n:w.detail(16,10,6)}); bar('controller.arm.'+e,[[-e*.34,1.82,e*3.72],[-e*.22,1.83,e*3.64]],.013); bar('controller.grip.'+e,[[-e*.22,1.82,e*3.64],[-e*.22,1.92,e*3.64]],.017,0x3a2416,'wood')
      const front=(id,name,color,x,y,rows)=>turned(w,id+'.'+e,name,color,e>0?rows:rows.map(([r,z])=>[r,-z]).reverse(),{at:[x,y,0],axis:'z',n:w.detail(28,18,10),wear:.1})
      front('lamp.case','brass',brass,e*.30,1.13,[[.10,E-.16],[.13,E],[.145,E+.02],[.145,E+.045],[.125,E+.05]]); front('lamp.glass','lacquer',0xf6f1dc,e*.30,1.13,[[.126,E+.035],[.08,E+.055],[0,E+.062]])
      // Route disc and blank destination board above the canopy.
      front('disc','lacquer',china,-e*.34,T+.42,[[0,E-.35],[.19,E-.35],[.19,E-.33],[0,E-.33]]); front('disc.rim','steel',black,-e*.34,T+.42,[[.185,E-.36],[.205,E-.36],[.205,E-.32],[.185,E-.32]])
      bar('disc.stay.'+e,[[-e*.34,T+.10,e*(E-.36)],[-e*.34,T+.30,e*(E-.36)]],.012,black,'steel')
      put('board.'+e,'lacquer',china,(e>0?-.06:-.72),T+.32,e*(E-.35),e>0?.72:.06,T+.52,e*(E-.33)); for (const x of [-.5,.5]) bar('board.stay.'+e+'.'+x,[[x,T+.12,e*(E-.36)],[x,T+.36,e*(E-.36)]],.010,black,'steel')
    }
  }

  // Curved lower roof that runs out over the platforms, clerestory with small lights and sloping ends.
  const hw=z=>{const q=max(0,abs(z)-3.0)/1.15;return 1.13*sqrt(max(0,1-q**3.2))*.999+.02},nz=w.detail(48,30,18),nx=w.detail(18,12,8)
  const zs=path(nz,t=>4.15*sin((t-.5)*PI)),sky=(x,z)=>T+.03+.25*(1-(x/1.15)**2)*(1-.55*limit((abs(z)-3.0)/1.15)**2)
  for (const [id,color,d,flip] of [['roof',0xb9b3a0,0,false],['ceiling',cream,-.03,true]]) w.skin(id,id==='roof'?'cloth':'lacquer',color,nx,nz,(u,v,i,j)=>{const z=zs[j],x=mix(-1,1,u)*hw(z);return [x,sky(x,z)+d,z,x/.28,z/.28,1]},{reverse:!flip,wear:.05,dirt:.08})
  w.sweep('gutter','lacquer',cream,[...zs.map(z=>[hw(z),sky(hw(z),z)-.015,z]),...[...zs].reverse().map(z=>[-hw(z),sky(hw(z),z)-.015,z]),[hw(zs[0]),sky(hw(zs[0]),zs[0])-.015,zs[0]]],[.024,.012],{n:w.detail(8,6,4),normal:[0,1,0],wear:.05})
  const c0=.56,L=2.95,y0=T+.225,y1=T+.44
  for (const s of signs) {
    put('clerestory.'+s,'lacquer',paint,s*(c0-.01),y0,-L,s*(c0+.01),y1,L); const k=11
    for (let i=0;i<k;i++) {const z=(i-(k-1)/2)*.52;put('light.'+s+'.'+i,'lacquer',0x75868a,s*(c0+.010),y0+.06,z-.20,s*(c0+.016),y1-.035,z+.20,0)}
  }
  for (const e of signs) w.skin('clerestory.end.'+e,'lacquer',paint,8,1,(u,v)=>{const x=mix(-c0,c0,u);return [x,mix(y0-.005,y1,v),e*(mix(L+.42,L,v)-(x/c0)**2*.10),x/.28,v,1]},{reverse:e<0})
  w.skin('clerestory.roof','cloth',0xaaa592,w.detail(12,8,6),w.detail(14,8,6),(u,v)=>{const x=mix(-1,1,u),z=mix(-1,1,v),r=limit((abs(z)-.86)/.14);return [x*.66*(1-.25*r*r),y1+.005+.10*(1-x*x)*(1-.4*r)-.055*r,z*(L+.30),x*2,z*10,1]},{reverse:true,wear:.05,dirt:.08})
  w.skin('clerestory.under','lacquer',cream,2,1,(u,v)=>[mix(-.64,.64,u),y1+.002,mix(-2.72,2.72,v),u*4,v*20,1],{reverse:true})
  for (const x of [-.24,.24]) beam(w,'walkway.'+x,[x,m.roof-.022,-1.9],[x,m.roof-.022,1.9],[.16,.022],{side:[1,0,0],color:tone(w,80,oak),key:80})
  if (w.lod!=='far') for (const z of [-1.5,0,1.5]) turned(w,'saloon.lamp.'+z,'lacquer',0xf6f1dc,[[0,T+.03],[.05,T+.05],[.07,T+.10],[.05,T+.16],[.03,T+.18],[.03,T+.20]],{at:[0,0,z],n:w.detail(16,10,6),crisp:false,wear:0,dirt:0})

  if (m.motor) {
    const h=m.mast
    turned(w,'mast','steel',black,[[.16,m.roof-.05],[.16,m.roof+.02],[.07,m.roof+.05],[.06,h+.03],[0,h+.04]],{n:w.detail(20,14,8)})
    w.rig='pole'
    for (const s of signs) bar('spring.'+s,[[s*.06,-.02,.34],[s*.05,.0,-.40]],.026,0x55524b,'steel')
    w.sweep('pole','steel',0x2a2b2a,[[0,0,.05],[0,.012,-m.length*.5],[0,0,-m.length]],t=>mix(.026,.014,t),{n:w.detail(10,7,5)})
    turned(w,'trolley','brass',brass,[[0,-.028],[.05,-.028],[.05,-.018],[.034,0],[.05,.018],[.05,.028],[0,.028]],{at:[0,.0,-m.length],axis:'x',n:w.detail(20,12,8)})
    w.rig='fixed'
  }
}
