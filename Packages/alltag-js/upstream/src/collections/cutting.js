import { circle, slot, paintOf } from '../geometry.js'
import { loft, blade, grind, flat, ribbon, clip, serrate, bolt, pin, turned,
  sat, smooth, bump, steel, brass, woods } from './cutting-parts.js'

// Finishes shared by the kit. Wear and grime are evaluated in the frame of
// the rig, which is the closed tool lying flat.
const forged={color:steel.forged,wear:.34,dirt:.3}
const plated={color:steel.plated,wear:.44,dirt:.2}
const keen={color:steel.ground,wear:(x,y,z,ny)=>sat(.3+.42*Math.abs(ny)),dirt:(x,y,z,ny)=>sat(.14+.2*Math.max(0,-ny))}
const held=(color,at,span)=>({color,wear:(x,y,z)=>sat(.16+.62*bump(z,at,span)),
  dirt:(x,y,z,ny)=>sat(.07+.3*Math.max(0,-ny))})
const sides=[[1,0],[-1,1]]

// Bypass vine shears: forged halves on separate layers, a volute spring of
// three telescoping coils between two seats and a swivel catch at the tails.
function secateurs(b,plan) {
  const m=plan.measures,zp=m.pivot[2],c=m.plane,z=d=>zp+d
  const names=['blade','hook']
  for (const [s,i] of sides) {
    const rig=b.rig=names[i],y0=s>0?c:c-.004
    // Each tang is forged out to a flat eye, so the bolt clamps two parallel faces.
    const line=[[0,0],[.0035,.01],[.011,.022],[.0165,.037],[.019,.064],[.019,.104],[.0175,m.tail]].map(([x,d])=>[s*x,z(d)])
    flat(b,'tang.'+rig,'steel',ribbon(line,.0055,b.detail(6,4,2)),y0,y0+.004,{...forged,bevel:.0006})
    b.rod('pivot.eye.'+rig,'steel',[0,y0,zp],[0,y0+.004,zp],.0075,{...forged,n:b.detail(20,12,8)})
    loft(b,'grip.'+rig,'wood',[[.0178,.046,.0075,.85],[.019,.064,.009,.975],[.0192,.084,.0095,1],
      [.019,.104,.0095,1],[.0181,.124,.0088,.95],[.0177,.132,.0075,.825]].map(([x,d,a,h])=>[s*x,c,z(d),a,h*c]),
      held(woods.elm,z(.092),.03))
    loft(b,'ferrule.'+rig,'steel',[[s*.0176,c,z(.043),.0079,.0072],[s*.0181,c,z(.05),.0084,.0076]],plated)
    b.box('stop.'+rig,'steel',[s*.0029,c,z(.022)],[.0052,.008,.005],{...forged,radius:.0012})
    // A lens-shaped seat fills the mouth of its end coil, so the spring can rock on it
    // while the handles turn. The wide coil sits on the blade handle.
    const mouth=[.0049,.003][i]
    b.ball('spring.seat.'+rig,'steel',[s*m.seat[0],c,z(m.seat[1])],[.0012,mouth,mouth],{...forged,n:b.detail(12,8,6)})
    b.rod('spring.stud.'+rig,'steel',[s*m.seat[0],c,z(m.seat[1])],[s*.0118,c,z(m.seat[1])],.0026,
      {...forged,n:b.detail(12,8,8)})
    if (!b.far) for (const [j,[x,d]] of [[.0191,.074],[.0187,.112]].entries()) {
      pin(b,'grip.pin.'+rig+'.'+j,'brass',[s*x,z(d)],0,2*c,.0018,{color:brass})
    }
  }
  b.rig='blade'
  blade(b,'blade.cut','steel',[[-.0125,.012,.0045],[-.014,0,.007],[-.0135,-.016,.0082],[-.0115,-.032,.0078],
    [-.008,-.048,.0058],[-.0042,-.06,.0034],[0,-m.reach,0]].map(([a,d,e])=>[a,z(d),e,z(d)]),
    grind.chisel(.5),{...keen,y:c+.0015,thick:.003})
  // The ears stand behind the grips; the pin is set well inwards, which keeps the catch short.
  b.box('catch.ear.blade','steel',[.00685,c,z(m.latch[1])+.00025],[.0107,.008,.0065],{...forged,radius:.001})
  if (!b.far) b.rod('catch.pin','steel',[.0042,c+.004,z(m.latch[1])],[.0042,c+.0072,z(m.latch[1])],.0014,{...plated,n:8})
  b.rig='hook'
  blade(b,'blade.hook','steel',[[.015,.012,-.004],[.017,0,-.005],[.018,-.012,-.001],[.0172,-.024,.003],
    [.0145,-.036,.004],[.01,-.048,.002],[.0052,-.056,-.0005],[.001,-.061,.001]].map(([a,d,e])=>[a,z(d),e,z(d)]),
    grind.blunt(.8),{...forged,y:c-.0015,thick:.003,wear:.4})
  bolt(b,'pivot',[0,zp],0,.0155,.0032)
  if (!b.far) b.rod('pivot.spacer','zinc',[0,.0035,zp],[0,c-.004,zp],.0046,{n:b.detail(16,10,6),color:0xa9a99c})
  b.box('catch.ear.hook','steel',[-.00785,c,z(m.latch[1])+.00025],[.0087,.008,.0065],{...forged,radius:.001})
  if (!b.far) b.rod('catch.rivet','steel',[m.latch[0],c+.004,z(m.latch[1])],[m.latch[0],c+.0068,z(m.latch[1])],
    .0016,{...plated,n:8})
  ;[.006,.005,.004].forEach((r,k)=>{
    b.rig='spring.'+k
    b.lathe('spring.coil.'+k,'steel',[[r-.0007,0],[r,0],[r,m.band],[r-.0007,m.band],[r-.0007,0]],
      {axis:[-1,0,0],at:[0,c,0],n:b.detail(20,12,8),color:steel.bright,wear:.3,dirt:.34})
  })
  b.rig='catch'
  const L=(u,v)=>[m.latch[0]+u,z(m.latch[1])+v]
  // The notch is wider than its pin, which leaves outwards as the catch swings clear.
  // The lever is too short to reach either grip on its quarter turn.
  flat(b,'catch.lever','steel',[L(-.003,-.003),L(.0155,-.003),L(.0168,0),L(.0155,.003),L(.013,.003),
    L(.013,-.002),L(.0083,-.002),L(.0083,.003),L(-.003,.003)],c+.004,c+.006,{...plated,bevel:.0003,wear:.55})
}

// Hedge shears: two straight blades on a through bolt, the upper one with a
// branch notch, rubber-faced stop pegs and turned beech grips on tangs.
function hedgeShears(b,plan) {
  const m=plan.measures,zp=m.pivot[2],c=m.plane,t=m.blade,z=d=>zp+d
  const [h0,h1]=m.handle,axis=d=>.035+(d-h0)*.006/(h1-h0)
  b.rig='rest'
  bolt(b,'pivot',[0,zp],m.bolt[0],m.bolt[1],.004)
  const names=['upper','lower']
  for (const [s,i] of sides) {
    const rig=b.rig=names[i],y0=s>0?c:c-.005
    const rows=[[-.024,.02,.006],[-.027,0,.004],[-.027,-.026,.003],[-.027,-.032,-.0005,1],[-.027,-.038,-.003,1],
      [-.0268,-.044,-.0005,1],[-.0266,-.05,.003],[-.022,-.12,.003],[-.017,-.2,.003],[-.012,-.235,.002],
      [m.tip[0]*-1,m.tip[1],m.tip[0]*-1]].filter(r=>s>0||!r[3])
    blade(b,'blade.'+rig,'steel',rows.map(([a,d,e])=>[s*a,z(d),s*e,z(d)]),
      s>0?grind.chisel(.72):grind.under(.72),{...keen,y:c+s*t/2,thick:t})
    // The shanks run on to a round eye each, which the bolt clamps between nut and head.
    flat(b,'shank.'+rig,'steel',ribbon([[0,0],[.004,.014],[.012,.03],[.022,.05],[.03,.075],[.0345,.098],[.0352,.112]]
      .map(([x,d])=>[s*x,z(d)]),.0075),y0,y0+.005,{...forged,bevel:.0008})
    b.rod('pivot.eye.'+rig,'steel',[0,y0,zp],[0,y0+.005,zp],.0095,{...forged,n:b.detail(20,12,8)})
    const at=d=>[s*axis(d),c,z(d)],part=d=>(d-h0)/(h1-h0)
    turned(b,'grip.'+rig,'wood',at(h0),at(h1),[[h0,.0118],[.118,.0128],[.14,.0145],[m.grip[1],c],[.23,c],
      [.255,.0142],[.268,.0135],[.28,.0155],[.288,.0142],[h1,.0115]].map(([d,r])=>[part(d),r]),
      held(woods.beech,z(.2),.05))
    turned(b,'ferrule.'+rig,'steel',at(.098),at(.121),[[0,.0132],[1,.0132]],plated)
    b.rod('stop.peg.'+rig,'steel',[s*.019,c,z(.062)],[s*.0055,c,z(.062)],.0045,{...forged,n:b.detail(12,8,8)})
    b.rod('stop.pad.'+rig,'rubber',[s*.0055,c,z(.062)],[s*.0004,c,z(.062)],.005,{n:b.detail(12,8,8),wear:.5,dirt:.3})
    if (!b.far) pin(b,'ferrule.pin.'+rig,'steel',[s*axis(.11),z(.11)],c-.0136,c+.0136,.002,{color:steel.bright})
  }
}

// Long-handled bypass loppers: hooked anvil and curved blade forged with
// shanks, riveted sockets and robinia handles that swell into the grips.
function loppers(b,plan) {
  const m=plan.measures,zp=m.pivot[2],c=m.plane,z=d=>zp+d
  const [h0,h1]=m.handle,axis=d=>.027+(d-h0)*.007/(h1-h0)
  b.rig='rest'
  bolt(b,'pivot',[0,zp],m.bolt[0],m.bolt[1],.005)
  if (!b.far) b.rod('pivot.spacer','zinc',[0,m.bolt[0]+.0055,zp],[0,c-.006,zp],.0075,{n:b.detail(16,10,6),color:0xa9a99c})
  b.rig='blade'
  blade(b,'blade.cut','steel',[[-.018,.03,.008],[-.022,0,.011],[-.021,-.025,.013],[-.018,-.05,.0125],
    [-.012,-.075,.009],[-.006,-.092,.005],[0,-m.reach,0]].map(([a,d,e])=>[a,z(d),e,z(d)]),
    grind.chisel(.5),{...keen,y:c+.0025,thick:.005})
  b.rig='hook'
  blade(b,'blade.hook','steel',[[.022,.03,-.008],[.026,0,-.008],[.028,-.02,-.002],[.027,-.04,.005],
    [.023,-.06,.007],[.016,-.075,.004],[.008,-.086,-.001],[.002,-.092,.002]].map(([a,d,e])=>[a,z(d),e,z(d)]),
    grind.blunt(.82),{...forged,y:c-.003,thick:.006,wear:.42})
  const names=['blade','hook']
  for (const [s,i] of sides) {
    const rig=b.rig=names[i],y0=s>0?c:c-.006
    // Blade and anvil are forged with flat eyes, so the bolt does not bear on a bevel.
    flat(b,'shank.'+rig,'steel',ribbon([[0,0],[.004,.022],[.014,.045],[.022,.075],[.0262,.11],[.0275,.135]]
      .map(([x,d])=>[s*x,z(d)]),.009),y0,y0+.006,{...forged,bevel:.001})
    b.rod('pivot.eye.'+rig,'steel',[0,y0,zp],[0,y0+.006,zp],.0115,{...forged,n:b.detail(20,12,8)})
    const at=d=>[s*axis(d),c,z(d)],part=d=>(d-.15)/(h1-.15)
    turned(b,'socket.'+rig,'steel',at(.105),at(.168),[[0,.0105],[1,.0138]],forged)
    turned(b,'handle.'+rig,'wood',at(.15),at(h1),[[.15,.0118],[.17,.0122],[.3,.0128],[.42,.0135],[.47,.0155],
      [m.grip[1],c],[.55,c],[.565,.016],[.575,.0155],[h1,.013]].map(([d,r])=>[part(d),r]),
      held(woods.robinia,z(.52),.06))
    b.rod('stop.peg.'+rig,'steel',[s*.0145,c,z(.078)],[s*.005,c,z(.078)],.0055,{...forged,n:b.detail(12,8,8)})
    b.rod('stop.pad.'+rig,'rubber',[s*.005,c,z(.078)],[s*.0004,c,z(.078)],.006,{n:b.detail(12,8,8),wear:.5,dirt:.3})
    if (!b.far) for (const d of [.125,.15]) {
      pin(b,'socket.rivet.'+rig+'.'+d,'steel',[s*axis(d),z(d)],c-.0132,c+.0132,.0022,{color:steel.bright})
    }
  }
}

// One-hand grass shears: the lever turns on a yoke above the blade bolt, its
// finger pin drives the slotted tail of the upper blade and a torsion spring
// on the hinge pin lifts the lever against a stop bar.
function grassShears(b,plan) {
  const m=plan.measures,zp=m.pivot[2],Q=m.hinge,t=m.blade,z=d=>zp+d
  const closed=Math.atan2(Q[2]-zp,m.drive),cs=Math.cos(closed),sn=Math.sin(closed)
  const arm=([u,v])=>[u*cs-v*sn,zp+u*sn+v*cs]
  const paint={color:paintOf(plan),wear:.4,dirt:(x,y)=>sat(.42*(1-smooth(.002,.03,y)))}
  const [g0,g1]=m.grip
  b.rig='fixed'
  blade(b,'blade.lower','steel',[[-.022,-.014,.006],[-.019,-.03,.005],[-.012,-.08,.0045],[-.005,-.115,.003],
    [-.001,-m.reach,-.001]].map(([a,d,e])=>[a,z(d),e,z(d)]),grind.under(.7),{...keen,y:t/2,thick:t})
  flat(b,'base.plate','steel',[[-.022,.014],[-.031,.014],[-.031,-.012],[-.022,-.014],[.022,-.014],[.031,-.012],
    [.031,.014],[.024,.03],[m.heel[0],m.heel[1]],[-m.heel[0],m.heel[1]],[-.024,.03]].map(([x,d])=>[x,z(d)]),0,t,
    {...forged,bevel:.0005,dirt:.5})
  bolt(b,'pivot',[0,zp],.0004,2*t+.0035,.0035,{nut:false})
  for (const s of [-1,1]) {
    b.box('yoke.cheek.'+s,'paint',[s*.029,(t+.057)/2,Q[2]+.004],[.002,.057-t,.024],{...paint,radius:.0008})
    b.ball('hinge.head.'+s,'steel',[s*.0315,Q[1],Q[2]],[.0018,.0045,.0045],{...plated,n:b.detail(12,8,6)})
  }
  b.rod('hinge.pin','steel',[-.031,Q[1],Q[2]],[.031,Q[1],Q[2]],.003,{...plated,n:b.detail(12,8,8)})
  // The raised lever strap meets this bar from below at the end of its travel.
  b.rod('yoke.stop','steel',[-.028,Q[1]+.0128,Q[2]+.0122],[.028,Q[1]+.0128,Q[2]+.0122],.002,{...plated,n:8})
  loft(b,'handle.strap','paint',[[0,t+.0015,z(.05),.007,.0015],[0,t+.0015,z(.068),.007,.0015],
    [0,g0-.0015,z(.098),.007,.0015],[0,g0,z(.112),.007,.0015]],{...paint,square:8})
  turned(b,'grip.lower','wood',[0,g0,z(.105)],[0,g0,z(.21)],[[0,.0105],[.08,.0125],[.3,.013],[.7,.013],[.92,.012],[1,.0095]],
    held(woods.birch,z(.16),.035))
  b.rod('grip.buffer','rubber',[0,g0+.0125,z(.118)],[0,g1-.012,z(.118)],.004,{n:8,wear:.5})
  if (!b.far) {
    for (const d of [.054,.064]) b.ball('strap.rivet.'+d,'steel',[0,t+.003,z(d)],[.003,.0012,.003],{...plated,n:8})
    for (let k=0;k<3;k++) b.ring('spring.coil.'+k,'steel',[-.0235+k*.0026,Q[1],Q[2]],.0065,.0011,
      {axis:[1,0,0],n:b.detail(20,12,8),sides:b.detail(6,4,4),color:steel.bright,wear:.3})
    // Both legs leave the coil tangentially: this one stands on the base plate.
    b.rod('spring.foot','steel',[-.0235,Q[1]+.00095,Q[2]+.00643],[-.0235,t+.0003,Q[2]+.012],.0011,{n:6,color:steel.bright})
  }
  b.rig='blade'
  blade(b,'blade.upper','steel',[[.009,.008,-.004],[.01,0,-.006],[.012,-.012,-.0055],[.019,-.03,-.005],
    [.012,-.08,-.0045],[.005,-.115,-.003],[.001,-m.reach,.001]].map(([a,d,e])=>[a,z(d),e,z(d)]),
    grind.chisel(.7),{...keen,y:t*1.5,thick:t})
  // The slot is wide enough for the drive pin, which leans back as the lever rises.
  flat(b,'blade.tail','steel',[[.004,-.0065],[.024,-.0065],[.0265,0],[.024,.0065],[.004,.0065]].map(arm),
    t+.0002,2*t-.0002,{...forged,bevel:.0002,holes:[slot(.011,.006,.01625,0,b.detail(6,4,3)).map(arm)]})
  b.rig='lever'
  b.rod('lever.hub','paint',[-.012,Q[1],Q[2]],[.024,Q[1],Q[2]],.006,{...paint,n:b.detail(16,12,8)})
  b.box('lever.finger','paint',[m.drive,Q[1]-m.finger/2,Q[2]],[.003,m.finger,.008],{...paint,radius:.001})
  b.rod('lever.pin','steel',[m.drive,t+.0004,Q[2]],[m.drive,Q[1]-m.finger+.001,Q[2]],.0022,{...plated,n:8})
  loft(b,'lever.strap','paint',[[0,Q[1]+.004,Q[2]+.004,.007,.0015],[0,Q[1]+.0075,Q[2]+.03,.007,.0015],
    [0,g1-.001,Q[2]+.075,.007,.0015],[0,g1,Q[2]+.1,.007,.0015]],{...paint,square:8})
  turned(b,'grip.upper','wood',[0,g1,Q[2]+.095],[0,g1,Q[2]+.215],[[0,.0095],[.08,.0115],[.3,.012],[.7,.012],[.92,.0112],[1,.009]],
    held(woods.birch,Q[2]+.155,.035))
  if (!b.far) {
    for (let k=0;k<2;k++) b.ring('spring.turn.'+k,'steel',[-.0157+k*.0026,Q[1],Q[2]],.0065,.0011,
      {axis:[1,0,0],n:b.detail(20,12,8),sides:b.detail(6,4,4),color:steel.bright,wear:.3})
    // The other leg passes beside the hub and lifts the strap from below, clear of the stop bar.
    b.rod('spring.arm','steel',[-.0131,Q[1]-.00605,Q[2]+.00238],[-.0131,Q[1]+.0048,Q[2]+.03],.0011,{n:6,color:steel.bright})
    b.rod('spring.hook','steel',[-.0131,Q[1]+.0048,Q[2]+.03],[-.005,Q[1]+.0048,Q[2]+.03],.0011,{n:6,color:steel.bright})
  }
}

// Curved pull saw: a tapered plate with raked, alternately set teeth in the
// kerf of a beech pistol grip, held by three brass saw nuts.
function pruningSaw(b,plan) {
  const m=plan.measures,[fx,,fz]=m.front,T=m.thick,c=T/2,L=m.length,t=m.blade
  const P=([x,d])=>[fx+x,fz+d]
  const mid=s=>.004-.03*s*s,half=s=>.0205-.0095*s
  const back=s=>[mid(s)+half(s),-L*s],root=s=>[mid(s)-half(s),-L*s]
  const N=b.detail(60,30,0),span=.915
  b.rig='rest'
  flat(b,'handle','wood',[[.0255,0],[.027,.02],[.027,.05],[.02,.075],[.012,.1],[.006,.125],[0,.14],[-.012,.146],
    [-.026,.142],[-.034,.13],[-.03,.115],[-.022,.1],[-.016,.07],[-.018,.045],[-.026,.03],[-.03,.015],[-.024,0]].map(P),
    0,T,{...held(woods.pear,fz+.09,.04),bevel:.002})
  const spine=Array.from({length:12},(_,i)=>back(.985*i/11))
  const base=N?Array.from({length:N+1},(_,i)=>root(.955-span*i/N)):[root(.955),root(.04)]
  const outline=[[.019,.072],...spine,[-.026,-L],root(.985),...(N?serrate(base,.005,1,.75):base),root(0),[-.012,.072]]
  // Alternate tips are bent out of the plate to clear the kerf.
  const set=(x,y,w)=>{
    const s=(fz-y)/L
    if (s<.03||s>.96||x>fx+mid(s)-half(s)-.002) return [x,y,w]
    return [x,y,w+(Math.round((.955-s)*N/span)%2?.00025:-.00025)]
  }
  const gum=(x,y,z)=>sat(.1+.5*smooth(.012,0,x-fx-mid((fz-z)/L)+half((fz-z)/L)))
  flat(b,'blade','steel',outline.map(P),c-t/2,c+t/2,{...keen,bevel:.0002,dirt:gum,
    holes:[circle(.004,b.detail(16,10,6),fx-.018,fz-.307)],warp:b.near?set:undefined})
  for (const [i,p] of [[.006,.02],[-.006,.043],[.007,.062]].entries()) {
    const [x,w]=P(p)
    b.rod('sawnut.'+i,'brass',[x,-.0003,w],[x,T+.0003,w],.0058,{n:b.detail(16,10,8),color:brass,wear:.5})
    if (b.near) b.box('sawnut.slot.'+i,'steel',[x,T+.0003,w],[.0085,.0003,.0011],{color:steel.dark,radius:0,rot:[0,i*.9,0]})
  }
}

// Folding saw: two beech cheeks on a spine strip leave an open kerf for the
// blade, which turns on a countersunk screw clamped by a wing nut.
function foldingSaw(b,plan) {
  const m=plan.measures,[px,,pz]=m.pivot,k=m.cheek,high=2*k+m.slot,c=high/2,t=m.blade
  const P=([x,d])=>[px+x,pz+d]
  // The belly side is the broader one: it carries the weight of the open blade.
  const cheek=[[.014,-.012],[.017,.02],[.019,.08],[.018,.14],[.014,.172],[.006,m.butt],[-.006,m.butt],[-.016,.168],
    [-.0215,.13],[-.0195,.08],[-.021,.03],[-.018,-.008],[-.011,-.018],[.004,-.019],[.011,-.016]].map(P)
  const bore=r=>b.far?[]:[circle(r,b.detail(16,10,6),px,pz)]
  const wood=held(woods.maple,pz+.09,.05)
  b.rig='fixed'
  flat(b,'cheek.lower','wood',cheek,0,k,{...wood,bevel:.0015,holes:bore(.0064)})
  flat(b,'cheek.upper','wood',cheek,k+m.slot,high,{...wood,bevel:.0015,holes:bore(.0036)})
  // The spine ends short of the pivot; its front is the stop of the open blade.
  flat(b,'spine','wood',[[.0095,.014],[.0095,.166],[-.0163,.166],[-.016,.168],[-.006,m.butt],[.006,m.butt],
    [.014,.172],[.018,.14],[.019,.08],[.017,.02],[.0166,.014]].map(P),k,k+m.slot,{color:woods.oak,bevel:0,wear:.3,dirt:.3})
  // The slotted head sits below the face of the lower cheek, so the handle lies flat.
  if (!b.far) b.lathe('bolt.head','steel',[[0,.0005],[.006,.0005],[.006,.0012],[.003,.0042],[0,.0042]],
    {...plated,at:[px,0,pz],n:b.detail(16,10,6)})
  if (b.near) b.box('bolt.slot','steel',[px,.0005,pz],[.0105,.0004,.0012],{color:steel.dark,radius:0,rot:[0,.6,0]})
  b.rod('bolt.shank','steel',[px,.004,pz],[px,high+.008,pz],.003,{...plated,n:b.detail(10,8,6)})
  b.rod('bolt.washer','zinc',[px,high,pz],[px,high+.0012,pz],.0075,{n:b.detail(16,10,6),color:0xa9a99c})
  b.rod('bolt.nut','steel',[px,high+.0012,pz],[px,high+.0055,pz],.0048,{...plated,n:6})
  const H=m.wing-high-.0012
  b.plate('bolt.wing','steel',[[-.012,H],[-.012,.5*H],[-.004,0],[.004,0],[.012,.5*H],[.012,H],[.007,H],[.003,.4*H],
    [-.003,.4*H],[-.007,H]],.0022,{...plated,at:[px,high+.0012,pz],bevel:.0003})
  b.rig='blade'
  const N=b.detail(40,20,0)
  const base=N?Array.from({length:N+1},(_,i)=>[-.004,-.156+.14*i/N]):[[-.004,-.156],[-.004,-.016]]
  flat(b,'blade','steel',[[.013,.01],[.0125,-.06],[.0105,-.13],[.008,-.155],[.004,-m.reach],[-.002,-.162],
    ...(N?serrate(base,.004,1,.7):base),[-.01,-.008],[-.012,.004],[-.006,.012],[.008,.013]].map(P),c-t/2,c+t/2,
    {...keen,bevel:.0002,holes:b.far?[]:[circle(.0032,b.detail(12,8,6),px,pz)]})
}

// Vine billhook: a broad double-ground blade, drawn out thin to a hooked beak,
// on a tang through ferrule and turned handle, peened over a steel end cap.
function billhook(b,plan) {
  const m=plan.measures,[fx,,fz]=m.ferrule,c=m.plane,t=m.blade,G=m.grip
  const at=d=>[fx,c,fz+d]
  b.rig='rest'
  blade(b,'blade','steel',[[.016,0,-.012,0],[.022,-.03,-.024,-.02],[.026,-.08,-.03,-.07],[.027,-.13,-.031,-.12],
    [.024,-.175,-.034,-.158],[.014,-.212,-.04,-.185],[.006,-.227,-.047,-.2],[-.026,-.236,-.054,-.206],
    [-.046,-.226,-.06,-.207,.75],[-.066,-.21,-.066,-.21,.3]].map(([a,p,e,q,thin=1])=>[fx+a,fz+p,fx+e,fz+q,t*thin]),grind.vee(.68),
    {color:steel.forged,y:c,thick:t,wear:(x,y,z,ny)=>sat(.2+.75*(1-Math.abs(ny))),
      dirt:(x,y,z,ny)=>sat(.2+.25*Math.max(0,-ny))})
  // The shoulder of the blade stands against the front of the ferrule.
  turned(b,'ferrule','steel',at(0),at(.022),[[0,.0125],[1,.0125]],plated)
  turned(b,'handle','wood',at(.004),at(G),[[.004,.012],[.022,.0128],[.04,.015],[.07,c],[.095,c],[.118,.0145],
    [.128,.0165],[.133,.0155],[G,.012]].map(([d,r])=>[(d-.004)/(G-.004),r]),held(woods.hornbeam,fz+.082,.035))
  b.rod('cap','steel',at(G),at(G+.002),.008,{...plated,n:b.detail(16,12,8)})
  b.ball('cap.peen','steel',at(G+.002),[.003,.003,.0009],{...forged,n:b.detail(10,8,6)})
}

// Slip-joint folding knife: bolsters and hardwood scales pinned over brass
// liners, a back spring along the open blade well and a ground blade that
// turns on the bolster pin. The spring front is the stop of the open tang.
function folder(b,plan,o) {
  const m=plan.measures,[px,,pz]=m.pivot,P=([x,d])=>[px+x,pz+d]
  const y1=m.scale,y2=y1+m.liner,y3=y2+m.gap,y4=y3+m.liner,y5=y4+m.scale,c=y5/2
  const hilt=o.hilt.map(P),pins=o.pins.map(P),front=pz+.012
  const body=o.cap?clip(clip(hilt,front,1),pz+o.cap,-1):clip(hilt,front,1)
  const drill=(r,points)=>b.far?[]:points.map(([x,w])=>circle(r,b.detail(10,6,6),x,w))
  const wood=held(o.wood,pz+.05,.03)
  b.rig='fixed'
  for (const [id,lo,hi] of [['lower',0,y1],['upper',y4,y5]]) {
    flat(b,'bolster.'+id,'steel',clip(hilt,front,-1),lo,hi,{...plated,bevel:.0007,holes:drill(.0017,[[px,pz]])})
    flat(b,'scale.'+id,'wood',body,lo,hi,{...wood,bevel:.0009,holes:drill(.0013,pins)})
    if (o.cap) flat(b,'cap.'+id,o.capSlot,clip(hilt,pz+o.cap,1),lo,hi,{color:o.capColor,bevel:.0007,wear:.5,dirt:.15})
  }
  flat(b,'liner.lower','brass',hilt,y1,y2,{color:brass,bevel:0,wear:.4,dirt:.2})
  flat(b,'liner.upper','brass',hilt,y3,y4,{color:brass,bevel:0,wear:.4,dirt:.2})
  flat(b,'spring','steel',o.spring.map(P),y2,y3,{...plated,bevel:0,wear:.5})
  if (!b.far) {
    // Peened flush with both scales.
    pins.forEach(([x,w],i)=>pin(b,'pin.'+i,'brass',[x,w],0,y5,.00125,{color:brass}))
    pin(b,'pivot.pin','steel',[px,pz],0,y5,.00165,{color:steel.bright})
  }
  b.rig='blade'
  // The fifth entry of a station thins the blade towards its point.
  blade(b,'blade','steel',o.blade.map(([a,p,e,q,thin=1])=>[px+a,pz+p,px+e,pz+q,m.blade*thin]),o.grind,{...keen,y:c})
  if (b.near) b.box('blade.nick','steel',[px+o.nick[0],c+m.blade/2,pz+o.nick[1]],[.0009,.0003,.011],
    {color:steel.dark,radius:0})
  b.rig='fixed'
  o.extra?.(P,{pz,y2,y3,y5})
}

// Straight chisel-ground blade, walnut scales and a nickel shield.
const graftingKnife=(b,plan)=>folder(b,plan,{wood:woods.walnut,grind:grind.chisel(.45),nick:[.0045,-.03],
  hilt:[[.0085,-.006],[.0095,.02],[.0105,.06],[.011,.09],[.009,.098],[.003,.1005],[-.004,.1005],[-.0095,.097],
    [-.011,.088],[-.0105,.06],[-.0095,.02],[-.0085,-.006],[-.005,-.0095],[.005,-.0095]],
  spring:[[.0089,.006],[.0095,.02],[.0105,.06],[.011,.09],[.009,.098],[.003,.1005],[-.004,.1005],[-.0095,.097],
    [-.011,.088],[-.0108,.084],[.0078,.084],[.0074,.06],[.007,.02],[.0066,.006]],
  pins:[[.0079,.03],[.0086,.068],[0,.092]],
  blade:[[.0076,.0055,-.006,.0055],[.0072,-.008,-.0062,-.008],[.0073,-.012,-.0064,-.012],[.007,-.035,-.0064,-.035],
    [.0045,-.052,-.0064,-.052,.85],[-.001,-.06,-.0064,-.0605,.6],[-.0066,-.064,-.0066,-.064,.4]],
  extra:(P,{y5})=>{
    if (b.far) return
    const [x,w]=P([.001,.05])
    flat(b,'shield','zinc',circle(1,b.detail(16,10,6)).map(([u,v])=>[x+.002*u,w+.0045*v]),y5-.0004,y5+.00015,
      {color:0xc9c8bb,bevel:0,wear:.6})
  }})

// Upswept budding blade, cherry scales, brass end caps and a bark lifter.
const buddingKnife=(b,plan)=>folder(b,plan,{wood:woods.cherry,grind:grind.vee(.4),nick:[.0042,-.027],
  cap:.079,capSlot:'brass',capColor:brass,
  hilt:[[.0075,-.006],[.009,.02],[.0098,.05],[.009,.08],[.007,.089],[-.007,.089],[-.009,.08],[-.0102,.05],
    [-.009,.02],[-.0075,-.006],[-.0045,-.009],[.0045,-.009]],
  spring:[[.0079,.006],[.009,.02],[.0098,.05],[.009,.08],[.007,.089],[-.007,.089],[-.009,.08],[-.0088,.076],
    [.0066,.076],[.0072,.05],[.0068,.02],[.0062,.006]],
  pins:[[.0076,.03],[.0078,.062]],
  blade:[[.0066,.0055,-.0054,.0055],[.0064,-.008,-.0056,-.008],[.0066,-.012,-.006,-.012],[.0068,-.03,-.006,-.03],
    [.0066,-.042,-.0048,-.0435,.9],[.0058,-.05,-.002,-.0525,.75],[.0042,-.0555,.0008,-.0565,.55],
    [.003,-.058,.003,-.058,.4]],
  extra:(P,{pz,y2,y3})=>flat(b,'lifter','brass',[[-.005,.085],[.005,.085],[.0055,.1],[.004,.109],[0,.113],
    [-.004,.109],[-.0055,.1]].map(P),y2,y3,{color:brass,bevel:.0004,wear:.6,
    warp:(x,y,w)=>[x,y,w*(1-.7*smooth(pz+.092,pz+.113,y))]})})

// Hawkbill pruning blade in a curved plum handle with a steel beak cap.
const pruningKnife=(b,plan)=>folder(b,plan,{wood:woods.plum,grind:grind.vee(.5),nick:[.005,-.03],
  cap:.1,capSlot:'steel',capColor:steel.plated,
  hilt:[[.0095,-.007],[.0118,.013],[.0122,.035],[.0125,.055],[.0138,.07],[.0142,.08],[.0125,.095],[.007,.11],
    [-.001,.118],[-.009,.12],[-.015,.115],[-.0165,.105],[-.013,.088],[-.0108,.06],[-.0112,.03],[-.0102,.005],
    [-.009,-.007],[-.0055,-.0105],[.0055,-.0105]],
  spring:[[.0103,.006],[.0118,.013],[.0122,.035],[.0125,.055],[.0138,.07],[.0142,.08],[.0125,.095],[.007,.11],
    [-.001,.118],[-.009,.12],[-.015,.115],[-.0165,.105],[-.013,.088],[-.0128,.084],[.0112,.084],[.0112,.07],
    [.0097,.055],[.0094,.035],[.009,.013],[.0076,.006]],
  pins:[[.0104,.03],[.0113,.06],[-.002,.094]],
  blade:[[.0079,.0055,-.0068,.0055],[.008,-.009,-.007,-.009],[.0081,-.014,-.0082,-.013],[.0078,-.035,-.0074,-.032],
    [.0056,-.054,-.007,-.047,.9],[.0012,-.066,-.0078,-.058,.75],[-.0042,-.0725,-.0092,-.0655,.55],
    [-.0108,-.0725,-.0108,-.0725,.4]]})

// Hafted tools. The head is lofted from poll to bit through stations
// [x toe, z toe, x heel, z heel, thickness, bow of the edge]; haft stations
// are [x, z, across, through]. The haft passes through the eye and is wedged.
// The full-thickness cheek reaches past the balance point of the head, so
// the tool lies on that flat and on the swell of the haft.
function hafted(b,plan,o) {
  const m=plan.measures,[ex,,ez]=m.eye,c=m.plane,bit=ex+o.head.at(-1)[0],poll=ex+o.head[0][0],gz=m.grip[2]
  b.rig='rest'
  blade(b,'head',o.slot??'steel',o.head.map(([a,p,e,q,t,bow=0])=>[ex+a,ez+p,ex+e,ez+q,t,bow]),grind.slab,
    {color:o.color,y:c,forward:[-1,0],wear:x=>sat(.22+.7*smooth(bit+.03,bit+.004,x)+.5*smooth(poll-.006,poll,x)),
      dirt:(x,y,z,ny)=>sat(.16+.3*Math.max(0,-ny))})
  loft(b,'haft','wood',o.haft.map(([x,d,a,h])=>[ex+x,c,ez+d,a,h]),{color:o.wood,
    wear:(x,y,z)=>sat(.14+.55*bump(z,gz,.08)+.3*bump(z,ez+.12,.05)),
    dirt:(x,y,z,ny)=>sat(.1+.3*bump(z,ez+.05,.04)+.25*Math.max(0,-ny))})
  o.extra?.(ex,ez,c)
}

// Felling axe with a flared bit on a curved ash haft.
const axe=(b,plan)=>hafted(b,plan,{color:steel.forged,wood:woods.ash,
  head:[[.046,-.026,.046,.027,.026],[.042,-.028,.042,.029,.03],[.02,-.029,.02,.03,.034],[-.04,-.03,-.04,.033,.034],
    [-.07,-.034,-.07,.039,.025,.002],[-.104,-.043,-.104,.051,.012,.006],[-.121,-.05,-.119,.061,.0048,.01],
    [-.128,-.054,-.126,.066,0,.011]],
  haft:[[0,-.031,.0165,.01],[0,.031,.017,.0105],[.002,.06,.0165,.0118],[.008,.15,.016,.0115],[.01,.25,.0155,.0115],
    [.004,.4,.0155,.0115],[-.004,.55,.0165,.012],[-.012,.64,.019,.013],[-.019,.675,.0225,.0145],[-.022,.695,.0235,.015],
    [-.023,.705,.02,.013]],
  extra:(ex,ez,c)=>{
    if (!b.far) b.box('wedge','steel',[ex,c,ez-.0312],[.024,.0026,.0012],{color:steel.bright,radius:0,rot:[0,0,.35]})
  }})

// Bearded hatchet with a square poll for driving vineyard stakes.
const hatchet=(b,plan)=>hafted(b,plan,{color:steel.plated,wood:woods.hickory,
  head:[[.036,-.021,.036,.021,.022],[.032,-.023,.032,.023,.026],[.016,-.024,.016,.024,.028],
    [-.034,-.024,-.034,.027,.028],[-.056,-.0255,-.056,.04,.02,.001],[-.078,-.0275,-.077,.062,.0105,.003],
    [-.094,-.029,-.092,.078,.0045,.005],[-.104,-.03,-.101,.086,0,.006]],
  // The knob is as thick as the head, so cheek and knob lie in one plane.
  haft:[[0,-.026,.0135,.008],[0,.025,.014,.0085],[.001,.05,.0135,.01],[.004,.15,.013,.0105],[-.004,.26,.014,.011],
    [-.008,.31,.017,.012],[-.012,.335,.0195,.0128],[-.016,.35,.0205,.014],[-.017,.357,.017,.011]],
  extra:(ex,ez,c)=>{
    if (!b.far) b.ring('wedge','steel',[ex,c,ez-.0262],.0045,.0008,{axis:[0,0,1],n:b.detail(16,10,8),sides:4,color:steel.bright})
  }})

// Splitting maul: enamelled wedge head with a sledge poll, straight oak
// haft and a riveted steel collar against overstrikes.
const splittingMaul=(b,plan)=>hafted(b,plan,{slot:'paint',color:paintOf(plan),wood:woods.oak,
  head:[[.058,-.024,.058,.024,.046],[.052,-.027,.052,.027,.052],[.024,-.028,.024,.028,.056],
    [-.03,-.028,-.03,.028,.056],[-.06,-.03,-.06,.03,.044,.001],[-.092,-.033,-.092,.033,.024,.002],
    [-.113,-.035,-.113,.035,.008,.003],[-.12,-.036,-.12,.036,0,.004]],
  haft:[[0,-.03,.0185,.0115],[0,.028,.019,.012],[0,.12,.0185,.014],[0,.2,.0175,.0145],[0,.5,.017,.0145],
    [0,.74,.0175,.015],[0,.8,.0195,.0165],[0,.82,.0205,.017],[0,.832,.0175,.0145]],
  extra:(ex,ez,c)=>{
    loft(b,'collar','steel',[[ex,c,ez+.028,.0205,.016],[ex,c,ez+.115,.0205,.016]],forged)
    if (b.far) return
    for (const d of [.05,.095]) pin(b,'collar.rivet.'+d,'steel',[ex,ez+d],c-.0162,c+.0162,.0025,{color:steel.bright})
    b.box('wedge','steel',[ex,c,ez-.0302],[.028,.003,.0012],{color:steel.bright,radius:0})
  }})

const tools={secateurs,hedgeShears,loppers,grassShears,pruningSaw,foldingSaw,billhook,
  graftingKnife,buddingKnife,pruningKnife,axe,hatchet,splittingMaul}

// Emits one tool of the pruning kit into the builder supplied by the host.
export function emit(b,plan) {
  if (!Object.hasOwn(tools,plan.kind)) throw new RangeError('Unknown cutting tool '+plan.kind)
  tools[plan.kind](b,plan)
}
