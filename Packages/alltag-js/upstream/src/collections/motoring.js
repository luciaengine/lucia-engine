import { signs } from '../geometry.js'
import { TAU, mix, path, curve, rnd } from '../skin.js'
import { crafted, beam, block, turned, tone, oak, pine } from '../craft.js'
import { black, chrome, dark, track, hull, cabin, roadWheel, lamp } from './motoring-parts.js'

const {sin,cos,PI}=Math
const paints={
  prewar:[0x1b1c1e,0x24303a,0x4a1d1c,0x2e3a2c,0x6d6654,0x1b1c1e],
  lorry:[0x4c5a48,0x3d4c5c,0x6b3a28,0x6a6552],
  modern:[0xdfe1e0,0x9da3a6,0x4b5054,0x1c1e21,0x7f2320,0x2f4a68,0xdfe1e0],
  van:[0xe6e7e5,0xe6e7e5,0xb9bdbf,0x37506b],
  scooter:[0xd9d6c4,0x8fb0a4,0x9c2a22,0x232527,0x5c7f94],
}
const pick=(w,key)=>paints[key][Math.floor(rnd(w.seed,61)*paints[key].length)]
const plate=(b,id,[x,y,z],[p,q])=>b.box(id,'paper',[x,y,z],[p,q,.008],{color:0xe8e6da,radius:.003})
function axles(w,m,make) {
  for (const [i,id] of ['rear','front'].entries()) { w.rig=id;for (const s of signs) make('wheel.'+id+'.'+s,s,i) }
  w.rig='fixed'
}
const handle=(w,id,[x,y,z],s,l=.11,color=chrome)=>w.sweep(id,'steel',color,[[x-s*.01,y,z-l/2],[x+s*.026,y,z-l*.38],[x+s*.026,y,z+l*.38],[x-s*.01,y,z+l/2]],[.007,.011],{n:w.detail(8,5,4)})
const mirror=(w,id,[x,y,z],s,color,[h,v]=[.10,.07])=>{
  w.sweep(id+'.arm','rubber',black,[[x-s*.05,y-.05,z],[x+s*.05,y-.02,z]],.014,{n:6})
  block(w,id,'lacquer',color,[[y-v,h*.75,.035,x+s*.13,z],[y-v*.6,h,.05,x+s*.13,z],[y+v*.6,h,.05,x+s*.13,z],[y+v,h*.8,.035,x+s*.13,z]],{cut:.03,wear:.05})
  w.skin(id+'.glass','steel',0xaab4b8,1,1,(u,q)=>[x+s*.13+(2*u-1)*h*.8,y+(2*q-1)*v*.65,z-.052,u,q,1],{reverse:true,wear:0,dirt:0})
}
/** Open steering wheel with three spokes, tilted towards the driver. */
function helm(w,[x,y,z],r,tilt=.9) {
  if (w.lod==='far') return
  const p=(a,k)=>[x+k*cos(a),y+k*sin(a)*cos(tilt),z+k*sin(a)*sin(tilt)]
  w.sweep('helm','rubber',black,path(w.detail(28,16,8),t=>p(t*TAU,r)),.012,{closed:true,n:w.detail(7,5,4)})
  for (const a of [-PI/2,PI*.08,PI*.92]) w.sweep('helm.spoke.'+a.toFixed(1),'steel',dark,[p(0,0),p(a,r)],.008,{n:5})
}
/** Separate wing over a wheel that runs out into the running board. */
function wing(w,id,s,x,pts,half,color) {
  const line=curve(pts,w.detail(26,13,7)),n=w.detail(9,6,4)
  const bow=(u,down)=>{const a=2*u-1;return [a*half,-(1-Math.sqrt(Math.max(0,1-(a*.93)**2)))*half*.72-down]}
  for (const [k,d] of [['top',0],['under',.012]]) w.skin(id+'.'+k,k==='top'?'lacquer':'rubber',k==='top'?color:black,n,line.length-1,(u,v,i,j)=>{
    const p=line[j],a=line[Math.max(0,j-1)],b=line[Math.min(line.length-1,j+1)],L=Math.hypot(b[1]-a[1],b[2]-a[2]),N=[(a[2]-b[2])/L,(b[1]-a[1])/L],[q,h]=bow(u,d)
    return [x+q,p[1]+h*N[0],p[2]+h*N[1],u*2,v*6,1]
  },{reverse:k!=='top',wear:.06,dirt:.2})
  for (const u of [0,1]) w.sweep(id+'.edge.'+u,'lacquer',color,line.map((p,j)=>{const a=line[Math.max(0,j-1)],b=line[Math.min(line.length-1,j+1)],L=Math.hypot(b[1]-a[1],b[2]-a[2]),[q,h]=bow(u,.004);return [x+q,p[1]-h*(b[2]-a[2])/L,p[2]+h*(b[1]-a[1])/L]}),.008,{n:w.detail(6,4,3),wear:.06})
}
/** Upright radiator with a bright shell and thin bars. */
function radiator(w,b,z,[half,y0,y1],color) {
  const arc=(k,t)=>{const a=PI*t;return [-(half-k)*Math.sign(cos(a))*Math.abs(cos(a))**.5,y1-half*.55-k+(half*.55)*sin(a)**.6]}
  const N=w.detail(18,10,6),rim=k=>[[-(half-k),y0],...path(N,t=>arc(k,t)),[half-k,y0]]
  w.sweep('radiator.shell','steel',color,rim(.012).map(([x,y])=>[x,y,z]),[.022,.045],{n:w.detail(9,6,4),normal:[0,0,1],wear:.05})
  w.skin('radiator.core','rubber',0x121314,rim(0).length-1,1,(u,v,i)=>{const [x,y]=rim(.01)[i];return [x*v,mix(y0,y,v),z+.012,x,y,1]},{centre:true,wear:0})
  const bars=w.detail(17,9,0);for (let i=1;i<bars;i++) { const x=mix(-half,half,i/bars)*.94,q=Math.abs(x)/half;w.sweep('radiator.bar.'+i,'steel',color,[[x,y0+.01,z+.024],[x,y1-half*.55*(1-Math.sqrt(1-q**3.4))-.02,z+.024]],.0042,{n:4,cap:false}) }
}
const emitters={
  prewarSaloon(w,b,m) {
    const paint=pick(w,'prewar'),R=m.radius,[za,zb]=m.axles,low=.36
    const H=hull(w,{paint,tail:m.tail,nose:1.18,sill:low,edge:.36,tuck:.05,
      top:track([[m.tail,.66],[-1.30,.84],[-1.02,m.belt],[.42,m.belt],[.60,.90],[1.18,.865]]),
      half:track([[m.tail,.36],[-1.25,.48],[-.6,m.half],[.25,m.half],[.60,.42],[1.18,.245]]),
      waist:track([[m.tail,.54],[-1.1,.66],[.4,.70],[1.18,.68]])})
    const belt=m.belt-.012,roof=m.roof-.075,bulge=.035
    const {P}=cabin(w,b,{paint,belt,roof,foot:[-1.10,.44],crown:[-.72,.20],wide:[.495,.43],bays:[[0,.13,true],[.13,.40],[.40,1]],rear:'solid',post:.040,bulge,crownRise:.065,lining:0x6a5a44,
      seats:[[-.23,-.22,.22,.19],[.23,-.22,.22,.19],[0,-.80,.16,.38]]});helm(w,[-.23,m.belt+.03,.10],.18)
    for (const s of signs) {
      H.line('door.front.'+s,s,[[.36,.05],[.36,.62]]);H.line('door.rear.'+s,s,[[-.52,.05],[-.52,.62]]);H.line('door.sill.'+s,s,[[-.52,.05],[.36,.05]]);H.line('bonnet.'+s,s,[[.50,.72],[1.17,.72]]);H.line('bonnet.back.'+s,s,[[.50,.10],[.50,1]])
      const p=H.point(-.42,.40,s);handle(w,'handle.'+s,p,s)
      if (w.lod==='near') for (let i=0;i<9;i++) H.line('louvre.'+s+'.'+i,s,[[.66+i*.05,.16],[.68+i*.05,.42]],.006,0x0f1011)
      wing(w,'wing.front.'+s,s,s*m.track,[[0,.30,1.47],[0,.52,1.44],[0,.70,1.24],[0,.715,1.02],[0,.60,.76],[0,.36,.50],[0,.275,.34]],.115,paint)
      wing(w,'wing.rear.'+s,s,s*m.track,[[0,.275,-.52],[0,.40,-.62],[0,.62,-.78],[0,.71,-1.02],[0,.66,-1.26],[0,.48,-1.45],[0,.34,-1.51]],.115,paint)
      beam(w,'board.'+s,[s*m.track,.265,-.56],[s*m.track,.265,.38],[.20,.022],{side:[1,0,0],name:'rubber',color:black,rough:0})
      w.sweep('lamp.arm.'+s,'steel',dark,[[s*.27,.66,1.14],[s*.36,.70,1.19]],.012,{n:6});lamp(w,'lamp.'+s,[s*.385,.74,1.24],.088,{shell:paint,slot:'lacquer',depth:.17})
      lamp(w,'tail.lamp.'+s,[s*.50,.60,-1.47],.026,{d:-1,lens:0x8c1a14})
      for (const [k,z] of [['front',1.53],['rear',-1.60]]) w.sweep('bumper.iron.'+k+'.'+s,'steel',dark,[[s*.26,.40,z-Math.sign(z)*.25],[s*.28,.42,z]],.012,{n:6})
      w.sweep('wiper.'+s,'steel',dark,[[s*.12,m.belt+.03,.455],[s*.20,m.belt+.20,.405]],.005,{n:4})
    }
    // Small rear window in the painted back.
    // Pane and frame follow the slope and bulge of the panel behind them.
    const rear=(x,y,off)=>{
      const v=(y-belt)/(roof-belt),[half,,z]=P(1,0,v),q=x/half,h=(v+.04)/1.06
      return [x,y,z-bulge*.7*((1-q*q)*.6+.4*(1-(2*h-1)**2))-off]
    }
    w.skin('rear.pane','window',0x2c3432,w.detail(8,4,2),w.detail(4,2,1),(u,v)=>{const x=mix(-.21,.21,u),y=mix(1.095,1.245,v);return [...rear(x,y,.006),x,y,1]},{reverse:true,wear:0,dirt:0})
    const along=(a,c)=>path(w.detail(6,4,2),t=>rear(mix(a[0],c[0],t),mix(a[1],c[1],t),.008)),lo=[-.22,1.09],hi=[.22,1.25]
    w.sweep('rear.frame','rubber',black,[...along(lo,[hi[0],lo[1]]),...along([hi[0],lo[1]],hi).slice(1),...along(hi,[lo[0],hi[1]]).slice(1),...along([lo[0],hi[1]],lo).slice(1)],.010,{closed:true,n:5})
    radiator(w,b,1.20,[.235,.42,.885],chrome)
    for (const [k,z] of [['front',1.55],['rear',-1.62]]) w.sweep('bumper.'+k,'steel',chrome,curve([[-.62,.42,z-Math.sign(z)*.10],[-.40,.42,z],[.40,.42,z],[.62,.42,z-Math.sign(z)*.10]],w.detail(18,10,6)),[.034,.010],{n:w.detail(9,6,4),normal:[0,1,0]})
    w.sweep('mascot','steel',chrome,[[0,.885,1.19],[0,.92,1.20]],[.016,.03],{n:8});plate(b,'plate.front',[0,.45,1.60],[.30,.085]);plate(b,'plate.rear',[.32,.52,-1.52],[.24,.17])
    w.sweep('axle.front','steel',dark,[[-m.track,R,zb],[m.track,R,zb]],.025,{n:6});w.sweep('axle.rear','steel',dark,[[-m.track,R,za],[m.track,R,za]],.035,{n:6})
    w.frame=null;roadWheelUpright(w,'spare',[0,.62,-1.52],.29,paint)
    axles(w,m,(id,s)=>roadWheel(w,id,s*m.track,R,s,{width:.13,rim:.205,disc:paint===0x1b1c1e?0x8a2c22:paint}))
  },
  dropsideLorry(w,b,m) {
    const paint=pick(w,'lorry'),R=m.radius,[za,zb]=m.axles
    const H=hull(w,{paint,tail:.12,nose:2.20,sill:.74,edge:.30,tuck:.03,
      top:track([[.12,m.belt],[1.10,m.belt],[1.30,1.30],[2.20,1.25]]),half:track([[.12,m.half],[1.0,m.half],[1.32,.50],[2.20,.36]]),waist:track([[.12,1.12],[2.2,1.08]])})
    cabin(w,b,{paint,belt:m.belt-.012,roof:m.roof-.075,foot:[.15,1.14],crown:[.15,.98],wide:[.69,.66],bays:[[0,.30,true],[.30,1]],rear:'solid',post:.034,bulge:.02,crownRise:.04,lining:0x4a4034,seats:[[-.3,.42,.26,.24],[.3,.42,.26,.24]]});helm(w,[-.33,m.belt+.07,.86],.22,.7)
    for (const s of signs) {
      H.line('door.front.'+s,s,[[1.02,.04],[1.02,.66]]);H.line('door.rear.'+s,s,[[.36,.04],[.36,.66]]);H.line('door.sill.'+s,s,[[.36,.04],[1.02,.04]]);H.line('bonnet.'+s,s,[[1.24,.70],[2.19,.70]]);H.line('bonnet.back.'+s,s,[[1.24,.06],[1.24,1]])
      handle(w,'handle.'+s,H.point(.46,.44,s),s,.13)
      if (w.lod==='near') for (let i=0;i<12;i++) H.line('louvre.'+s+'.'+i,s,[[1.42+i*.055,.14],[1.42+i*.055,.42]],.007,0x0f1011)
      wing(w,'wing.'+s,s,s*(m.track-.02),[[0,.52,2.34],[0,.80,2.26],[0,.96,2.0],[0,.97,1.70],[0,.86,1.40],[0,.62,1.12],[0,.52,.98]],.16,black)
      beam(w,'step.'+s,[s*(m.track-.02),.52,.22],[s*(m.track-.02),.52,1.02],[.26,.03],{side:[1,0,0],name:'rubber',color:black,rough:0});for (const z of [.35,.9]) w.sweep('step.iron.'+s+'.'+z,'steel',dark,[[s*.40,.68,z],[s*.70,.50,z]],.016,{n:6})
      lamp(w,'lamp.'+s,[s*.60,1.06,2.28],.115,{shell:black,slot:'lacquer',depth:.18});w.sweep('lamp.arm.'+s,'steel',dark,[[s*.36,1.0,2.12],[s*.60,1.0,2.18]],.016,{n:6})
      beam(w,'frame.'+s,[s*.38,.68,m.tail+.08],[s*.38,.68,2.32],[.16,.06],{side:[0,1,0],name:'lacquer',color:black,rough:0})
      w.sweep('spring.front.'+s,'steel',dark,curve([[s*.46,.62,zb-.45],[s*.46,.46,zb],[s*.46,.62,zb+.45]],w.detail(14,8,4)),[.03,.035],{n:w.detail(6,4,4)});w.sweep('spring.rear.'+s,'steel',dark,curve([[s*.46,.66,za-.6],[s*.46,.47,za],[s*.46,.66,za+.6]],w.detail(14,8,4)),[.045,.035],{n:w.detail(6,4,4)})
      lamp(w,'tail.lamp.'+s,[s*.72,.78,m.tail-.02],.04,{d:-1,lens:0x8c1a14})
      w.sweep('mirror.arm.'+s,'steel',dark,[[s*.70,1.42,1.10],[s*.92,1.62,1.14]],.009,{n:6});turned(w,'mirror.'+s,'steel',chrome,[[0,-.012],[.085,-.010],[.085,0],[0,.002]],{at:[s*.94,1.68,1.14],axis:'z',n:w.detail(18,10,6)})
    }
    radiator(w,b,2.22,[.36,.74,1.28],chrome)
    w.sweep('bumper','steel',dark,[[-.92,.56,2.52],[.92,.56,2.52]],[.075,.02],{n:w.detail(8,6,4),normal:[0,1,0]});for (const s of signs) w.sweep('bumper.iron.'+s,'steel',dark,[[s*.38,.62,2.28],[s*.38,.56,2.51]],.02,{n:6})
    // Timber bed on bearers, drop sides with irons, a taller board behind the cab.
    const y=m.bed,z0=m.tail,z1=.02,x=.99
    for (let i=0;i<6;i++) beam(w,'bearer.'+i,[-.94,.85,mix(z0+.12,z1-.12,i/5)],[.94,.85,mix(z0+.12,z1-.12,i/5)],[.09,.15],{color:tone(w,i,oak),key:i})
    const planks=w.detail(9,9,3);for (let i=0;i<planks;i++) { const q=mix(-x+x/planks,x-x/planks,i/(planks-1));beam(w,'plank.'+i,[q,y-.045,z0],[q,y-.045,z1],[2*x/planks-.008,.045],{side:[1,0,0],color:tone(w,i+9,pine),key:i+9}) }
    for (let j=0;j<3;j++) { const h=y+.075+j*.142;for (const s of signs) beam(w,'side.'+s+'.'+j,[s*x,h,z0],[s*x,h,z1],[.136,.028],{side:[0,1,0],color:paint,name:'paint',key:j*2+s+30});beam(w,'gate.'+j,[-x+.02,h,z0-.015],[x-.02,h,z0-.015],[.136,.028],{side:[0,1,0],color:paint,name:'paint',key:j+40}) }
    for (let j=0;j<6;j++) beam(w,'head.'+j,[-x+.02,y+.075+j*.142,z1+.015],[x-.02,y+.075+j*.142,z1+.015],[.136,.03],{side:[0,1,0],color:paint,name:'paint',key:j+50})
    for (const s of signs) { for (let i=0;i<4;i++) { const z=mix(z0+.10,z1-.10,i/3);w.sweep('side.iron.'+s+'.'+i,'steel',dark,[[s*(x+.018),y-.05,z],[s*(x+.018),y+.43,z]],[.022,.006],{n:6,normal:[0,0,1]}) }w.sweep('gate.iron.'+s,'steel',dark,[[s*.55,y-.05,z0-.034],[s*.55,y+.43,z0-.034]],[.022,.006],{n:6,normal:[1,0,0]});for (const q of [.12,.80]) w.sweep('head.iron.'+s+'.'+q,'steel',dark,[[s*q,y-.05,z1+.036],[s*q,y+.86,z1+.036]],[.022,.006],{n:6,normal:[1,0,0]}) }
    turned(w,'tank','lacquer',black,[[0,-.38],[.17,-.36],[.18,-.32],[.18,.32],[.17,.36],[0,.38]],{at:[.60,.58,-.42],axis:'z',n:w.detail(20,12,8)});plate(b,'plate.front',[0,.70,2.545],[.42,.11]);plate(b,'plate.rear',[-.35,.74,m.tail-.03],[.34,.22])
    for (const z of m.axles) w.sweep('axle.'+z,'steel',dark,[[-m.track,R,z],[m.track,R,z]],.045,{n:w.detail(8,6,4)});turned(w,'differential','steel',dark,[[0,-.16],[.13,-.10],[.16,0],[.13,.10],[0,.16]],{at:[0,R,za],axis:'x',crisp:false,n:w.detail(16,10,6)})
    axles(w,m,(id,s,i)=>{roadWheel(w,id,s*(m.track-(i?0:-.06)),R,s,{width:.19,rim:.26,disc:0x7c2f22,cap:dark});if (!i) roadWheel(w,id+'.twin',s*(m.track-.155),R,-s,{width:.19,rim:.26,disc:0x7c2f22,cap:dark})})
  },
  compactCar(w,b,m) { modern(w,b,m,{paint:pick(w,'modern'),
    top:[[m.tail,.80],[-1.92,.92],[-1.74,m.belt+.03],[.80,m.belt],[1.24,.89],[1.76,.77],[m.nose,.60]],half:[[m.tail,.66],[-1.84,.78],[-1.3,m.half],[1.25,m.half],[1.75,.76],[m.nose,.55]],waist:[[m.tail,.60],[-1.6,.70],[.6,.70],[1.58,.69],[1.77,.60],[m.nose,.48]],
    house:{foot:[-1.88,1.04],crown:[-1.48,.22],wide:[.755,.575],bays:[[0,.12,true],[.12,.48],[.48,1]],post:.040,bulge:.07},doors:[-1.0,-.12,.84],
    seats:[[-.36,-.12,.30],[.36,-.12,.30],[-.36,-1.0,.24],[.36,-1.0,.24]],helm:[-.36,m.belt+.03,.46]}) },
  deliveryVan(w,b,m) { modern(w,b,m,{paint:pick(w,'van'),van:true,
    top:[[m.tail,1.22],[-2.4,m.belt],[1.50,m.belt],[2.0,1.17],[2.4,1.05],[m.nose,.86]],half:[[m.tail,.95],[-2.4,m.half],[1.9,m.half],[2.35,.90],[m.nose,.70]],waist:[[m.tail,.86],[1.8,.84],[m.nose,.60]],
    house:{foot:[m.tail+.04,1.98],crown:[m.tail+.10,1.16],wide:[.945,.835],bays:[[0,.755,true],[.755,1]],rear:'solid',post:.05,bulge:.05},doors:[-.42,.82,1.68],
    seats:[[-.48,.92,.42,.24],[.48,.92,.42,.24]],helm:[-.48,m.belt+.06,1.42]}) },
  motorScooter(w,b,m) {
    const paint=pick(w,'scooter'),R=m.radius,[za,zb]=m.axles,o={wear:.05,dirt:.1},n=w.detail(20,12,7)
    // Rear body and side cowls as lofts along the frame, then the floor, the leg shield and the steering head.
    const loft=(id,rows,cx=0,color=paint)=>w.skin(id,'lacquer',color,n,w.detail(18,10,5),(u,v)=>{
      const a=u*TAU,z=mix(rows[0][0],rows.at(-1)[0],v),f=k=>track(rows.map(r=>[r[0],r[k]]))(z),e=t=>Math.sign(t)*Math.abs(t)**.75
      return [cx+f(1)*e(cos(a)),f(2)+f(3)*e(sin(a)),z,z/.28,u*3,1]
    },{seam:true,poles:true,...o})
    loft('body',[[-.90,.01,.56,.01],[-.82,.09,.56,.10],[-.5,.13,.57,.17],[-.15,.12,.52,.20],[-.02,.02,.44,.16]])
    for (const s of signs) loft('cowl.'+s,[[-.88,.005,.43,.01],[-.76,.07,.42,.11],[-.5,.105,.41,.155],[-.22,.07,.40,.12],[-.10,.005,.38,.01]],s*.135)
    beam(w,'floor',[0,.275,-.16],[0,.275,.36],[.38,.035],{side:[1,0,0],name:'lacquer',color:paint,rough:0,cut:.012});for (let i=0;i<4;i++) beam(w,'strip.'+i,[-.13+i*.087,.297,-.14],[-.13+i*.087,.297,.34],[.022,.012],{side:[1,0,0],name:'rubber',color:black,rough:0})
    for (const [k,d] of [['front',0],['back',-.012]]) w.skin('shield.'+k,'lacquer',paint,w.detail(14,8,4),w.detail(14,8,4),(u,v)=>{const a=2*u-1,h=mix(.19,.27,sin(PI*Math.min(1,v*1.1))**.7)*(v>.85?mix(1,.55,(v-.85)/.15):1);return [a*h,mix(.28,.88,v),mix(.36,.44,v)+.0-.10*a*a*(1-.3*v)+(v<.15?-.05*(1-v/.15):0)+d,u*2,v*2,1]},{reverse:k==='back',...o})
    w.sweep('column','lacquer',paint,[[0,.40,.52],[0,.92,.40]],[.055,.05],{n:w.detail(12,8,5),...o});w.sweep('fork','steel',chrome,[[.065,R,zb],[.065,.32,.60],[.02,.44,.52]],.018,{n:w.detail(9,6,4)})
    loft('head',[[.31,.005,.955,.005],[.34,.10,.955,.045],[.42,.13,.955,.06],[.50,.085,.945,.075],[.53,.07,.94,.07]]);lamp(w,'lamp',[0,.94,.53],.068,{flat:true})
    for (const s of signs) {
      w.sweep('bar.'+s,'steel',chrome,[[s*.10,.96,.42],[s*.22,.975,.42]],.012,{n:w.detail(8,6,4)});w.sweep('grip.'+s,'rubber',black,[[s*.20,.975,.42],[s*.335,.98,.42]],.017,{n:w.detail(10,6,4)});w.sweep('lever.'+s,'steel',chrome,[[s*.16,.965,.45],[s*.30,.965,.485]],.006,{n:5})
      w.sweep('mirror.arm.'+s,'steel',chrome,curve([[s*.17,.97,.42],[s*.22,1.04,.43],[s*.27,1.06,.42]],w.detail(8,4,2)),.005,{n:5});turned(w,'mirror.'+s,'steel',chrome,[[0,-.012],[.045,-.010],[.047,0],[0,.002]],{at:[s*.285,1.05,.42],axis:'z',n:w.detail(16,10,6)})
      w.sweep('stand.'+s,'steel',dark,[[s*.09,.27,-.12],[s*.16,.008,-.22]],.012,{n:6});w.sweep('stand.foot.'+s,'steel',dark,[[s*.13,.012,-.22],[s*.19,.012,-.22]],.012,{n:6})
    }
    wing(w,'mudguard',1,0,[[0,.30,.86],[0,.42,.78],[0,.465,.62],[0,.42,.47],[0,.30,.40]],.085,paint)
    w.skin('seat','cloth',0x241f1c,n,w.detail(18,10,5),(u,v)=>{const a=u*TAU,k=Math.max(0,sin(PI*v))**.35,e=t=>Math.sign(t)*Math.abs(t)**.6;return [mix(.13,.09,v)*k*e(cos(a)),m.seat-.045-.012*sin(PI*2*v)+.05*k*e(sin(a)),mix(-.72,.06,v),u*3,v*3,1]},{seam:true,poles:true,...o})
    w.sweep('grab','steel',chrome,curve([[-.12,.74,-.58],[-.10,.79,-.80],[.10,.79,-.80],[.12,.74,-.58]],w.detail(16,9,5)),.009,{n:w.detail(7,5,4)});lamp(w,'tail.lamp',[0,.62,-.885],.036,{d:-1,lens:0x9a1c15});plate(b,'plate',[0,.47,-.905],[.17,.13])
    w.sweep('silencer','steel',dark,[[.12,.20,-.30],[.15,.19,-.45],[.15,.19,-.78]],[.035,.035],{n:w.detail(10,6,4)});w.sweep('swing.arm','steel',dark,[[.08,.30,-.20],[.085,R,za]],[.045,.02],{n:w.detail(8,6,4),normal:[0,1,0]})
    for (const [i,id] of ['rear','front'].entries()) { w.rig=id;for (const s of signs) roadWheel(w,'wheel.'+id+'.'+s,s*.001,R,s,{width:.095,rim:.125,disc:0xb9bcbb}) }
    w.rig='fixed'
  },
}
/** Spare wheel with its face to the rear. */
function roadWheelUpright(w,id,at,R,color) {
  const n=w.detail(36,20,12),f=l=>l.map(([r,q])=>[r,-q]).reverse()
  turned(w,id+'.tyre','rubber',0x1d1d1e,[[R*.66,-.05],[R*.9,-.062],[R,-.03],[R,.03],[R*.9,.062]],{at,axis:'z',crisp:false,n});turned(w,id+'.disc','lacquer',color,f([[R*.68,.045],[R*.55,.03],[R*.4,.05],[0,.06]]),{at,axis:'z',crisp:false,n});turned(w,id+'.cap','steel',chrome,f([[R*.28,.05],[R*.24,.075],[0,.085]]),{at,axis:'z',crisp:false,n})
}
/** Unit body of the present: hull with wheel arches, glass house, trim that follows the skin. */
function modern(w,b,m,{paint,top,half,waist,house,doors,seats,helm:wheelAt,van}) {
  const R=m.radius,arch=R+.065,sill=van?.30:.24,H=hull(w,{paint,tail:m.tail,nose:m.nose,sill,axles:m.axles,arch,radius:R,top:track(top),half:track(half),waist:track(waist),edge:van?.26:.40,tuck:van?.04:.08})
  cabin(w,b,{paint,belt:m.belt-.014,roof:m.roof-.085,...house,crownRise:.065,glass:0x232b2b,lining:0x34363a,seats});helm(w,wheelAt,.185,.95)
  const [d0,d1,d2]=doors,strip=(id,s,pts,r,color=black)=>H.line(id,s,pts,r,color)
  for (const s of signs) {
    for (const [i,z] of doors.entries()) H.line('door.'+s+'.'+i,s,[[z,.06],[z-(i===0&&!van?.10:0),.35],[z-(i===0&&!van?.16:0),.70]]);H.line('door.sill.'+s,s,[[d0,.06],[d2,.06]]);H.line('bonnet.'+s,s,[[van?2.02:1.08,.76],[van?2.48:1.86,.74]])
    for (const [i,z] of [d0+.12,d1+.12].entries()) handle(w,'handle.'+s+'.'+i,H.point(z,.42,s),s,.17,van?black:paint)
    strip('sill.'+s,s,[[m.axles[0]+arch+.02,.015],[m.axles[1]-arch-.02,.015]],.026);if (van) { strip('rub.'+s,s,[[m.axles[0]+arch+.05,.20],[m.axles[1]-arch-.05,.20]],.035);H.line('rail.'+s,s,[[m.tail+.15,.62],[d0-.05,.62]],.012) }
    mirror(w,'mirror.'+s,[s*(house.wide[0]+.01),m.belt+(van?.16:.07),mix(house.foot[1],house.crown[1],.22)-.03],s,van?black:paint,van?[.085,.15]:undefined)
    // Lamps sit on the rounded corners of the skin.
    const lampSkin=(id,z0,z1,q0,q1,color,slot='enamel',lift=1.012)=>w.skin(id+'.'+s,slot,color,w.detail(10,6,3),w.detail(8,5,3),(u,v)=>{const p=H.point(mix(z0,z1,u),mix(q0,q1,v),s),e=Math.min(1,8*Math.min(u,1-u,v,1-v)),k=1+(lift-1)*e;return [p[0]*k,p[1]+.004*e,p[2]+Math.sign(p[2])*.004*e,u,v,.65+.35*Math.abs(2*((u*3)%1)-1)]},{reverse:s>0,wear:0,dirt:.05})
    lampSkin('head.lamp',m.nose-(van?.42:.36),m.nose-.012,.40,.66,0x97a2a6);lampSkin('tail.lamp',m.tail+.01,m.tail+(van?.10:.16),van?.36:.42,van?.70:.72,0x8e1712)
    w.sweep('wiper.'+s,'rubber',black,[[s*.12-.2,m.belt+.02,house.foot[1]+.055],[s*.12+.24,m.belt+.055,house.foot[1]+.028]],.007,{n:4})
  }
  // Grille, lower intake and bumper bars across the nose and tail.
  const front=(id,y,hx,hy,color=black,slot='rubber')=>block(w,id,slot,color,[[y-hy,hx*.9,.02,0,m.nose-.006],[y,hx,.024,0,m.nose-.004],[y+hy,hx*.94,.02,0,m.nose-.010]],{cut:.012,wear:0})
  front('grille',van?.72:.50,van?.52:.36,van?.07:.035);front('intake',van?.42:.33,van?.60:.42,van?.09:.05);b.box('badge','steel',[0,van?.72:.50,m.nose+.022],[.075,.045,.01],{color:chrome,radius:.004})
  if (van) { block(w,'bumper.rear','rubber',black,[[.30,.93,.05,0,m.tail-.01],[.36,.97,.06,0,m.tail-.01],[.50,.97,.05,0,m.tail-.01]],{cut:.03});w.sweep('rear.split','rubber',0x0c0d0e,[[0,.52,m.tail-.004],[0,m.belt,m.tail-.004],[0,m.belt+.02,m.tail+.0],[0,m.roof-.12,m.tail+.055]],.006,{n:4}) }
  else w.sweep('hatch','rubber',0x0c0d0e,[[-.52,.56,m.tail-.003],[.52,.56,m.tail-.003]],.005,{n:4})
  plate(b,'plate.front',[0,van?.56:.415,m.nose+.022],[.36,.11]);plate(b,'plate.rear',[van?.45:0,.67,m.tail-.008],[.44,.10])
  axles(w,m,(id,s)=>roadWheel(w,id,s*m.track,R,s,{width:van?.21:.18,rim:van?.215:.20,spokes:van?0:7,disc:van?0x8f9496:0xb4b8ba,cap:van?dark:chrome}))
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
