import { bend, signs, paintOf, profileGrid } from '../geometry.js'
import { add, mul, unit, clamp } from '../math.js'
import { sweep, turned, dish, rivet, grip, tee, shaft, smooth, mix } from './tillage-parts.js'

const X=[1,0,0],Z=[0,0,1],tau=Math.PI*2
// Working steel: bright and soiled towards the end that meets the ground at tip.
const work=(tip,span,color=0x666860)=>({color,
  wear:(x,y,z)=>clamp(.16+.66*(1-smooth(tip,tip+span,z))),
  dirt:(x,y,z)=>clamp(.12+.5*(1-smooth(tip,tip+span*1.6,z)))})
const dull={color:0x5d5f58,wear:.3,dirt:.36}

function handTrowel(b,m) {
  const [R,len]=m.grip,d=m.dish
  dish(b,'blade','steel',[[-.155,0,0,.004],[-.15,.012,d*.07,.003],[-.14,.021,d*.2,.0015],[-.12,.031,d*.43,0],
    [-.09,.038,d*.64,0],[-.06,.041,d*.86,0],[-.035,.04,d,0],[-.022,.034,d,.001],[-.012,.016,d*.57,.004]],
    {thick:.0018,...work(-.155,.09),edge:{wear:.8}})
  // Cranked tang, forge-welded to the blade and pinned in the ferrule.
  sweep(b,'neck','steel',bend([[0,.006,-.04],[0,.007,-.012],[0,R,.012],[0,R,m.gripZ+.004]],.02,b.detail(4,2,1)),
    u=>.0056-.001*u,{ref:X,n:b.detail(10,8,6),...dull})
  b.ball('neck.weld','steel',[0,.0052,-.038],[.0078,.0034,.013],{color:0x55574f,dirt:.4})
  grip(b,'grip',[0,R,m.gripZ],len,R)
}

function pottingScoop(b,m) {
  const [R,len]=m.grip,d=m.dish,n=b.detail(16,10,6)
  const zinc={color:0xa3a69f,wear:(x,y,z)=>clamp(.14+.42*(1-smooth(-.15,-.09,z))+.2*smooth(d*.7,d,y)),
    dirt:(x,y)=>clamp(.14+.46*(1-smooth(.002,.03,y)))}
  const {lo,hi}=dish(b,'bowl','zinc',[[-.15,0,0,.014],[-.146,.016,d*.04,.011],[-.135,.03,d*.12,.006],
    [-.11,.042,d*.32,.001],[-.08,.047,d*.6,0],[-.04,.048,d*.84,0],[0,.046,d,0]],
    {n,thick:.0016,f:u=>clamp((u-.2)/.8)**2,...zinc,edge:{wear:.7}})
  b.plate('bowl.end','zinc',lo.at(-1).map(([x,y])=>[x,y]),.0016,{at:[0,0,.0008],...zinc})
  // Wired edge around the open mouth keeps the thin sheet in shape.
  if (!b.far) sweep(b,'bowl.wire','zinc',[...hi.map(r=>r[0]).reverse(),...hi.map(r=>r[n]).slice(1)],.0017,
    {n:6,color:0xb3b5ab,wear:.6,dirt:.1})
  turned(b,'socket','zinc',[0,R,.0016],Z,[[0,.006],[0,.0155],[.0025,.0155],[.0025,.0118],
    [m.gripZ-.0046,.0108],[m.gripZ-.0046,.006]],{color:0x9a9d95,wear:.3,dirt:.3})
  if (!b.far) for (let i=0;i<3;i++) {
    const a=Math.PI/2+i*tau/3
    rivet(b,'socket.rivet.'+i,'zinc',[.0128*Math.cos(a),R+.0128*Math.sin(a),.0044],.0026,2)
  }
  grip(b,'grip',[0,R,m.gripZ],len,R,{ferrule:'zinc',ferruleColor:0xa9aba3})
}

function transplantingSpade(b,m) {
  const [w,L]=m.blade,z0=m.edgeZ,z1=z0+L
  dish(b,'blade','steel',[[z0,w*.47,0,.001],[z0+.005,w*.69,.001,.0005],[z0+.02,w*.78,.003,0],
    [z0+.14,w*.9,.006,0],[z1-.02,w,.008,0],[z1,w,.008,0]],{thick:.003,...work(z0,.16),edge:{wear:.86}})
  for (const s of signs) b.box('blade.tread.'+s,'steel',[s*w*.67,.0075,z1-.003],[w*.62,.009,.014],
    {radius:.0015,color:0x6c6d62,wear:(x,y,z,ny)=>clamp(.2+.5*Math.max(0,ny)),dirt:.2})
  // Solid socket with a front strap riveted down the blade.
  sweep(b,'socket.strap','steel',[[0,.0042,z0+.14],[0,.0048,z1-.1],[0,.0075,z1-.03]],
    [[.006,.0012],[.008,.0015],[.009,.003]],{flat:true,...dull})
  if (!b.far) for (const [i,z] of [[0,z0+.17],[1,z1-.09]]) rivet(b,'strap.rivet.'+i,'zinc',[0,.0062,z],.003,1)
  socketShaft(b,m,[0,.011,z1-.03],[0,.0225,z1+.15])
}

function handFork(b,m) {
  const [R,len]=m.grip,[w,h]=m.tine,p=m.tinePitch,opt=work(-.15,.07)
  // Flat lapped tines, bellied so that the backs bear on the ground.
  for (const i of [-1,0,1]) {
    const x=i*p
    sweep(b,'tine.'+i,'steel',[[x*.86,.006,-.045],[x,.0035,-.07],[x,h,-.1],[x,.004,-.13],[x,.008,-.15]],
      [[w*1.1,h*1.1],[w,h*1.05],[w*.9,h],[w*.72,h*.78],[w*.2,h*.33]],{flat:true,...opt})
  }
  sweep(b,'shoulder','steel',[[-p-.006,.006,-.043],[0,.0065,-.041],[p+.006,.006,-.043]],()=>[.0065,.0022],
    {flat:true,...dull})
  sweep(b,'neck','steel',bend([[0,.0065,-.043],[0,.008,-.02],[0,R,.008],[0,R,m.gripZ+.004]],.018,b.detail(4,2,1)),
    u=>.0052-.0006*u,{ref:X,n:b.detail(10,8,6),...dull})
  grip(b,'grip',[0,R,m.gripZ],len,R)
}

function daisyGrubber(b,m) {
  const [R,len]=m.grip,f=m.fulcrumZ,h=.0027,opt=work(-.18,.1)
  // One flat bar: a cranked fulcrum to lever against the turf, then a split tip.
  const path=bend([[0,R,m.gripZ+.004],[0,R,.004],[0,h,f+.006],[0,h,f-.006],[0,.016,f-.05],[0,.014,f-.075]],
    .02,b.detail(4,2,1))
  sweep(b,'shank','steel',path,u=>[.0045+.0045*smooth(.72,1,u),h],{flat:true,...opt})
  for (const s of signs) sweep(b,'prong.'+s,'steel',[[s*.0045,.014,f-.075],[s*.008,.0112,f-.1],[s*m.prong,.009,f-.12]],
    [[.0042,.0022],[.0034,.0016],[.001,.0005]],{flat:true,...opt,wear:.8})
  grip(b,'grip',[0,R,m.gripZ],len,R)
}

function handCultivator(b,m) {
  const [R,len]=m.grip,steps=b.detail(5,3,1)
  const opt={color:0x5b5d56,wear:(x,y)=>clamp(.2+.7*(1-smooth(0,.03,y))),dirt:(x,y)=>clamp(.14+.56*(1-smooth(0,.035,y)))}
  // Three claws drawn out square on edge and hooked down to a point.
  const claw=(id,pts)=>sweep(b,id,'steel',bend(pts,.03,steps),u=>.0052*(1-u**2.6),{ref:X,n:4,facet:true,...opt})
  claw('tine.0',[[0,R,-.004],[0,.026,-.04],[0,.04,-.085],[0,.042,-.115],[0,.03,-.137],[0,0,m.tipZ[1]]])
  for (const s of signs) claw('tine.'+s,[[s*.006,R,-.004],[s*.02,.024,-.035],[s*.034,.036,-.07],
    [s*.038,.038,-.095],[s*m.splay,.027,-.115],[s*m.splay,0,m.tipZ[0]]])
  turned(b,'boss','steel',[0,R,-.014],Z,[[0,0],[0,.0085],[.006,.0095],[.03,.0085],[.034,.007]],dull)
  grip(b,'grip',[0,R,m.gripZ],len,R)
}

function stirrupHoe(b,m) {
  const {pin,arm,strap,rake,span,butt,shaftRadius:r}=m
  const d=[0,-Math.sin(rake),-Math.cos(rake)],w=[0,-Math.cos(rake),Math.sin(rake)]
  const along=t=>mix(pin,butt,t)
  b.rig='shaft'
  sweep(b,'yoke.tongue','steel',[along(-.005),along(.032)],()=>[.011,.003],{flat:true,...dull})
  sweep(b,'socket','steel',[along(.025),along(.07),along(.13)],[.0095,.0166,.0184],
    {n:b.detail(16,10,6),color:0x62665e,wear:.3,dirt:.3})
  // The pivot barrel is fixed to the tongue. The strap eyes ride on its ends.
  b.rod('yoke.barrel','steel',[-span-.006,pin[1],pin[2]],[span+.006,pin[1],pin[2]],.006,{n:8,color:0x55574f,wear:.4,dirt:.3})
  if (!b.far) {
    const p=along(.105)
    rivet(b,'socket.rivet','zinc',[0,p[1]+.0178,p[2]],.0034,1)
    for (const s of signs) rivet(b,'yoke.cap.'+s,'zinc',[s*(span+.006),pin[1],pin[2]],.0076,0)
  }
  shaft(b,'shaft',along(.078),butt,r)
  b.rig='stirrup'
  const at=(x,s)=>[x,pin[1]+s*d[1],pin[2]+s*d[2]]
  const reach=(y,z)=>(y-pin[1])*d[1]+(z-pin[2])*d[2]
  sweep(b,'stirrup.strap','steel',bend([at(-span,.009),at(-span,arm),at(span,arm),at(span,.009)],.014,b.detail(5,3,2)),
    ()=>[strap[1],strap[0]],{flat:true,ref:w,color:0x6a6c63,
      wear:(x,y,z)=>clamp(.2+.72*smooth(arm*.62,arm,reach(y,z))),
      dirt:(x,y,z)=>clamp(.12+.5*smooth(arm*.3,arm,reach(y,z)))})
  for (const s of signs) b.ring('stirrup.eye.'+s,'steel',[s*span,pin[1],pin[2]],.0082,.0024,
    {axis:X,n:b.detail(16,12,8),color:0x5d5f58,wear:.5})
}

function seedDibber(b,m) {
  const R=m.radius,o=[0,R,m.tipZ],s=m.shoe,L=m.teeZ-m.tipZ,[tw,tr]=m.tee
  turned(b,'shoe','steel',o,Z,[[0,0],[.006,.004],[s-.002,.0128],[s,.0128],[s,.006]],{color:0x6b6d64,
    wear:(x,y,z)=>clamp(.3+.6*(1-smooth(m.tipZ,m.tipZ+s,z))),
    dirt:(x,y,z)=>clamp(.2+.5*(1-smooth(m.tipZ,m.tipZ+s*1.4,z)))})
  turned(b,'body','wood',o,Z,[[s,.006],[s,.0122],[.12,.0155],[m.bellyZ-m.tipZ,R],[.21,.0165],[.24,.013],
    [.262,.0115],[L-.008,.0115]],{color:0xb58652,wear:(x,y,z)=>clamp(.14+.5*smooth(0,.1,z)),
    dirt:(x,y,z)=>clamp(.12+.5*(1-smooth(-.1,0,z)))})
  // Scorched depth marks every 20 mm above the steel shoe.
  if (!b.far) [[.08,.0132],[.1,.0144],[.12,.0155]].forEach(([at,rr],i)=>b.ring('body.mark.'+i,'wood',
    [0,R,m.tipZ+at],rr+.0002,.0007,{axis:Z,color:0x4a3423,sides:4,n:b.detail(24,12,8),dirt:.3}))
  tee(b,'tee',[0,tr,m.teeZ],tw,tr)
  if (!b.far) b.rod('tee.peg','wood',[0,tr,m.teeZ+tr-.003],[0,tr,m.teeZ+tr+.0006],.004,{n:8,color:0x8a6234,wear:.4})
}

// Half of the tapered cutter with real wall thickness and a ground edge.
// Ring centres follow the radius, so the underside lies along the ground.
function halfShell(b,id,m,a0,a1,o) {
  const [r0,r1,len]=m.cone,z0=m.edgeZ,t=m.wall,n=b.detail(20,12,6)
  const nominal=z=>r0+(r1-r0)*(z-z0)/len
  const row=(z,r)=>Array.from({length:n+1},(_,i)=>{
    const a=a0+(a1-a0)*i/n
    return [r*Math.cos(a),nominal(z)+r*Math.sin(a),z]
  })
  const zs=[z0,z0+.006,z0+len*.5,z0+len]
  const outer=zs.map((z,k)=>row(z,nominal(z)-(k?0:t-.0003))),inner=zs.map(z=>row(z,nominal(z)-t))
  b.add(id+'.outer','steel',profileGrid(outer,false,false),o)
  b.add(id+'.inner','steel',profileGrid(inner,true,false),{...o,wear:.12,dirt:.7})
  for (const i of [0,n]) b.add(id+'.seam.'+(i?1:0),'steel',profileGrid([outer.map(q=>q[i]),inner.map(q=>q[i])],i===n,false),o)
  b.add(id+'.rim','steel',profileGrid([outer.at(-1),inner.at(-1)],false,false),o)
  b.add(id+'.edge','zinc',profileGrid([outer[0],inner[0]],true,false),{...o,color:0xc3b7a0,wear:.95,dirt:.2})
}

function bulbPlanter(b,m) {
  const [,r1,len]=m.cone,[R,gl]=m.grip,[py,pz]=[m.pivot[1],m.pivot[2]],[ly,lz0]=m.lever
  const leverY=z=>ly+(z-lz0)*Math.tan(m.open),steps=b.detail(4,2,1),gap=.012
  const skin={color:0x6c6f67,wear:(x,y,z)=>clamp(.18+.6*(1-smooth(m.edgeZ,m.edgeZ+.05,z))),
    dirt:(x,y,z)=>clamp(.14+.5*(1-smooth(m.edgeZ,m.edgeZ+.09,z)))}
  halfShell(b,'cutter',m,Math.PI+gap,tau-gap,skin)
  sweep(b,'handle.strap','steel',bend([[0,.0016,m.edgeZ+len-.002],[0,.0016,.012],[0,R,.034],[0,R,m.gripZ+.004]],.012,steps),
    ()=>[.009,.0016],{flat:true,...dull})
  grip(b,'handle',[0,R,m.gripZ],gl,R)
  for (const s of signs) {
    b.box('ear.fixed.'+s,'steel',[s*.0368,py-.002,pz-.005],[.0016,.012,.024],{radius:.0006,...dull})
    b.rod('pivot.pin.'+s,'steel',[s*.0355,py,pz],[s*.0402,py,pz],.0028,{n:8,color:0x55574f,wear:.5})
    if (!b.far) rivet(b,'pivot.head.'+s,'zinc',[s*.0402,py,pz],.0042,0)
  }
  if (b.near) {
    // Torsion spring on the right-hand rivet holds the jaw shut.
    const coil=Array.from({length:37},(_,i)=>[.041+.0055*i/36,py+.0058*Math.cos(i*tau/12),pz+.0058*Math.sin(i*tau/12)])
    b.tube('spring.coil','steel',coil,.0007,{steps:72,sides:4,color:0x8d8f86,wear:.3})
    b.rod('spring.leg.fixed','steel',coil[0],[.041,.014,.004],.0007,{n:4,color:0x8d8f86})
  }
  b.rig='jaw'
  halfShell(b,'jaw',m,gap,Math.PI-gap,skin)
  for (const s of signs) b.box('ear.jaw.'+s,'steel',[s*.0386,py+.002,pz-.005],[.0016,.012,.024],{radius:.0006,...dull})
  const top=2*r1-.0006
  sweep(b,'lever.strap','steel',bend([[0,top,pz-.026],[0,top,pz-.006],[0,ly,lz0],[0,leverY(.04),.04]],.008,steps),
    ()=>[.008,.0014],{flat:true,...dull})
  if (!b.far) for (const [i,z] of [[0,pz-.022],[1,pz-.014]]) rivet(b,'lever.rivet.'+i,'zinc',[0,top+.0014,z],.003,1)
  if (b.near) b.rod('spring.leg.jaw','steel',[.0465,py+.0058,pz],[.0465,py+.016,pz-.012],.0007,{n:4,color:0x8d8f86})
  const u=[0,Math.sin(m.open),Math.cos(m.open)],zc=.036+.058*u[2]
  turned(b,'lever.grip','wood',[0,leverY(.036),.036],u,[[0,0],[0,.0072],[.004,.0085],[.03,.0105],[.062,.012],
    [.088,.011],[.097,.0085],[.1,.0045],[.1,0]],{color:0xb8884f,
    wear:(x,y,z)=>clamp(.16+.7*Math.exp(-(((z-zc)/.03)**2))),dirt:.14})
}

function gardenClaw(b,m,paint) {
  const p=m.pitch,g=m.gripRadius,a=[0,Math.sin(p),-Math.cos(p)],e2=[0,Math.cos(p),Math.sin(p)]
  const C=[0,g,m.barZ],H=add(C,mul(a,m.shaftLength)),[bw,br]=m.bar,h=bw*.5
  const coat={color:paint,wear:.3,dirt:.16}
  sweep(b,'bar','paint',[[-h,g,m.barZ],[h,g,m.barZ]],br,coat)
  barGrips(b,h,g,m.barZ,br)
  b.ball('bar.weld','paint',C,[.017,.0135,.017],{...coat,wear:.2})
  sweep(b,'shaft','paint',[C,mix(C,H,.5),H],br,{...coat,
    dirt:(x,y,z)=>clamp(.12+.5*(1-smooth(H[2],H[2]+.25,z)))})
  turned(b,'hub','steel',H,a,[[-.03,br+.0015],[-.03,.02],[-.012,.03],[0,.03],[.006,.02],[.006,0]],dull)
  // Four square tines wound about a seventh of a turn, so twisting the bar bores in.
  // They flare late, which keeps the two lowest points as the only ground contact.
  const k=b.detail(7,5,3),tipZ=H[2]+a[2]*m.reach
  for (let i=0;i<4;i++) {
    const tip=Math.PI/4+i*Math.PI/2
    const path=Array.from({length:k},(_,j)=>{
      const t=j/(k-1),phi=tip-m.twist*(1-t),rad=.024+(m.tineRadius-.024)*t**2.2
      return add(H,add(mul(a,-.004+(m.reach+.004)*t),add(mul(X,rad*Math.cos(phi)),mul(e2,rad*Math.sin(phi)))))
    })
    sweep(b,'tine.'+i,'steel',path,t=>.0048*(1-t**3),{flat:true,ref:X,color:0x5b5d56,
      wear:(x,y,z)=>clamp(.2+.7*(1-smooth(tipZ,tipZ+.1,z))),dirt:(x,y,z)=>clamp(.16+.5*(1-smooth(tipZ,tipZ+.14,z)))})
  }
}

function soilSieve(b,m) {
  const {radius:R,height:H,band,meshY:y,pitch,wire}=m,inner=R-.0055
  const beech={color:0xc09a62,wear:(px,py,pz,ny)=>clamp(.14+.5*smooth(H-.012,H,py)+.1*Math.max(0,ny)),
    dirt:(px,py)=>clamp(.12+.45*(1-smooth(0,.04,py)))}
  // Bent beech hoop above the mesh, a base hoop below it and a nailed band around both.
  b.lathe('hoop','wood',[[inner,y+.001],[R,y+.001],[R,H],[inner,H],[inner,y+.001]],beech)
  b.lathe('hoop.base','wood',[[inner,0],[R,0],[R,y-.0029],[inner,y-.0029],[inner,0]],{...beech,color:0xa98554})
  b.lathe('band','wood',[[R+.0005,0],[R+.0055,0],[R+.0055,band],[R+.0005,band],[R+.0005,0]],{...beech,color:0xb08a55})
  b.box('hoop.lap','wood',[0,(y+.002+H)*.5,R+.0012],[.07,H-y-.004,.003],{radius:.001,...beech,color:0xb48d58})
  const count=Math.floor((R-.012)/pitch),sides=b.detail(5,4,3),rw=R-.001
  const steel={n:sides,color:0x7d7f76,wear:.3,dirt:.42}
  // Individual lapped wires leave true square openings.
  for (let i=-count;i<=count;i++) {
    const x=i*pitch,c=Math.sqrt(rw*rw-x*x)
    b.rod('mesh.warp.'+(i+count),'steel',[x,y,-c],[x,y,c],wire,steel)
    b.rod('mesh.weft.'+(i+count),'steel',[-c,y-2*wire,x],[c,y-2*wire,x],wire,steel)
  }
  if (!b.far) {
    for (let k=0;k<8;k++) {
      const a=k*Math.PI/4+.2
      b.ball('band.nail.'+k,'steel',[(R+.0055)*Math.cos(a),band*.62,(R+.0055)*Math.sin(a)],.002,{n:6,color:0x5c5a50,wear:.4})
    }
    for (const s of [-1,0,1]) b.ball('hoop.nail.'+(s+1),'steel',[s*.024,H*.6,R+.0027],.0018,{n:6,color:0x5c5a50,wear:.4})
    const crumbs=[[.05,.03],[-.08,.06],[.02,-.09],[-.04,-.02],[.11,-.05],[-.12,-.08]]
    crumbs.forEach(([x,z],i)=>b.ball('soil.'+i,'earth',[x,y+wire+.003,z],[.006+.001*(i%3),.0034,.005+.001*(i%2)],
      {n:b.detail(8,6,4),dirt:.5}))
  }
}

// Tapered steel socket riveted through an ash shaft that ends in a cross grip.
function socketShaft(b,m,s0,s1) {
  sweep(b,'socket','steel',[s0,mix(s0,s1,.35),mix(s0,s1,.8),s1],[.008,.0125,.0182,.0192],
    {n:b.detail(16,10,6),color:0x62665e,wear:.3,dirt:.4})
  if (!b.far) for (const [i,t,rr] of [[0,.5,.0146],[1,.88,.0188]]) {
    const p=mix(s0,s1,t)
    rivet(b,'socket.rivet.'+i,'zinc',[0,p[1]+rr,p[2]],.0034,1)
  }
  const end=[0,m.tee[1],m.teeZ]
  shaft(b,'shaft',mix(s0,s1,.8),end,m.shaftRadius)
  tee(b,'tee',end,m.tee[0],m.tee[1])
}

function edgingIron(b,m) {
  const [w,dep]=m.blade,z=m.topZ,n=b.detail(24,14,8)
  // Half-moon blade lying flat, its ground arc pointing away from the handle.
  const outline=Array.from({length:n+1},(_,i)=>[-w*Math.cos(Math.PI*i/n),dep*Math.sin(Math.PI*i/n)])
  b.plate('blade','steel',outline,.003,{rot:[-Math.PI/2,0,0],at:[0,.0015,z],...work(z-dep,.07)})
  b.box('blade.tread','steel',[0,.008,z+.0015],[w*1.72,.016,.003],{radius:.001,color:0x6c6d62,
    wear:(x,y,pz,ny)=>clamp(.2+.5*smooth(.01,.016,y)),dirt:.2})
  sweep(b,'socket.strap','steel',[[0,.0045,z-.075],[0,.0048,z-.03],[0,.008,z]],
    [[.008,.0015],[.011,.0018],[.012,.004]],{flat:true,...dull})
  if (!b.far) for (const [i,pz] of [[0,z-.062],[1,z-.028]]) rivet(b,'strap.rivet.'+i,'zinc',[0,.0064,pz],.003,1)
  socketShaft(b,m,[0,.012,z],[0,.022,z+.14])
}

// Moulded sleeves on both ends of a steel cross bar of half width h.
function barGrips(b,h,g,z,br) {
  for (const s of signs) turned(b,'grip.'+s,'rubber',[s*(h+.002),g,z],[-s,0,0],
    [[0,0],[0,.0145],[.004,g],[.094,g],[.1,.0138],[.1,br]],
    {wear:x=>clamp(.3+.5*Math.exp(-(((Math.abs(x)-h+.05)/.03)**2))),dirt:.2})
}

function lawnAerator(b,m,paint) {
  const [ro,ri,len]=m.tine,[bw,bh,bd]=m.bar,[hw,hr]=m.handle,g=m.gripRadius,back=m.barZ+bd*.5
  const coat={color:paint,wear:.3,dirt:.2}
  // Hollow coring tines pass through the tread bar and eject the plugs behind it.
  for (let i=0;i<4;i++) turned(b,'tine.'+i,'steel',[(i-1.5)*m.tinePitch,ro,m.tipZ],Z,
    [[0,ri+.0004],[.014,ro],[len,ro],[len,ri],[0,ri],[0,ri+.0004]],{n:b.detail(16,12,8),color:0x696b63,
      wear:(x,y,z)=>clamp(.2+.7*(1-smooth(m.tipZ,m.tipZ+.08,z))),
      dirt:(x,y,z)=>clamp(.16+.56*(1-smooth(m.tipZ,m.tipZ+.12,z)))})
  b.box('tread','paint',[0,bh*.5,m.barZ],[bw,bh,bd],{radius:.002,...coat,
    wear:(x,y,z)=>clamp(.2+.5*smooth(back-.006,back,z)),dirt:(x,y)=>clamp(.2+.4*(1-smooth(0,bh,y)))})
  if (b.near) [-.125,-.07,.07,.125].forEach((x,i)=>b.box('tread.rib.'+i,'steel',[x,bh*.5,back+.0008],
    [.004,bh*.8,.0016],{radius:.0005,color:0x77796f,wear:.6}))
  for (const s of signs) sweep(b,'brace.'+s,'paint',[[s*.1,.008,back],[s*.012,.0125,m.barZ+.13]],()=>[.007,.0015],
    {flat:true,...coat})
  sweep(b,'shaft','paint',[[0,.0128,back-.004],[0,g,m.handleZ]],hr,{...coat,
    dirt:(x,y,z)=>clamp(.12+.4*(1-smooth(back,back+.25,z)))})
  sweep(b,'handle.bar','paint',[[-hw*.5,g,m.handleZ],[hw*.5,g,m.handleZ]],hr,coat)
  b.ball('handle.weld','paint',[0,g,m.handleZ],[.017,.0135,.017],{...coat,wear:.2})
  barGrips(b,hw*.5,g,m.handleZ,hr)
}

function gardenRoller(b,m,paint) {
  const {radius:R,width:W,axle,gripZ,gripRadius:g}=m,h=W*.5,[,ay,az]=axle
  const coat={color:paint,wear:.3,dirt:.2},from=(y,z)=>Math.hypot(y-ay,z-az)
  b.rig='drum'
  // Closed drum with dished ends. The filler plug and seam show the rotation.
  turned(b,'drum.shell','steel',[0,ay,az],X,[[-h+.03,0],[-h+.03,R-.015],[-h,R-.015],[-h,R-.004],[-h+.004,R],
    [h-.004,R],[h,R-.004],[h,R-.015],[h-.03,R-.015],[h-.03,0]],{n:b.detail(48,24,12),color:0x6f6a5e,
    wear:(x,y,z)=>clamp(.22+.5*smooth(R*.9,R,from(y,z))),
    dirt:(x,y,z)=>clamp(.16+.42*smooth(R*.8,R,from(y,z))*(.6+.4*Math.sin(x*37)))})
  b.box('drum.seam','steel',[0,ay+R-.0003,az],[W-.012,.0016,.012],{radius:.0005,color:0x5f5b51,wear:.5})
  b.rod('drum.plug','brass',[-h+.03,ay+R*.6,az],[-h+.022,ay+R*.6,az],.012,{n:b.detail(12,8,6),wear:.4,dirt:.3})
  b.rod('drum.shaft','steel',[-.268,ay,az],[.268,ay,az],.011,{n:8,color:0x55574f,wear:.4,dirt:.3})
  for (const s of signs) {
    turned(b,'drum.hub.'+s,'steel',[s*(h-.03),ay,az],[s,0,0],[[0,.045],[.006,.045],[.012,.028],[.02,.028],[.02,.011]],
      {n:b.detail(24,12,8),...dull})
    b.rod('drum.nut.'+s,'zinc',[s*.265,ay,az],[s*.275,ay,az],.016,{n:6,wear:.4,dirt:.3})
  }
  b.rig='frame'
  const ax=.252,gx=.2
  sweep(b,'frame.tube','paint',bend([[-ax,ay,az],[-gx,g,gripZ],[gx,g,gripZ],[ax,ay,az]],.05,b.detail(5,3,2)),.0125,
    {...coat,dirt:(x,y)=>clamp(.14+.3*(1-smooth(0,.06,y)))})
  turned(b,'frame.grip','rubber',[-.11,g,gripZ],X,[[0,.0125],[0,g-.002],[.004,g],[.216,g],[.22,g-.002],[.22,.0125]],
    {wear:x=>clamp(.3+.5*Math.exp(-(((Math.abs(x)-.06)/.04)**2))),dirt:.3})
  for (const s of signs) turned(b,'frame.bearing.'+s,'steel',[s*.24,ay,az],[s,0,0],
    [[0,.0118],[0,.021],[.024,.021],[.024,.0118],[0,.0118]],{n:b.detail(24,12,8),...dull})
  // Scraper bar braces the arms and clears the drum by four millimetres.
  const t=.19/Math.hypot(ax-gx,ay-g,gripZ-az),sx=ax+(gx-ax)*t,sy=ay+(g-ay)*t,sz=az+(gripZ-az)*t
  sweep(b,'frame.scraper','steel',[[-sx,sy,sz],[sx,sy,sz]],()=>[.0015,.016],
    {flat:true,ref:unit([0,ay-sy,az-sz]),color:0x64665e,wear:.5,dirt:.5})
}

const emitters={handTrowel,pottingScoop,transplantingSpade,handFork,daisyGrubber,handCultivator,stirrupHoe,
  seedDibber,bulbPlanter,gardenClaw,soilSieve,edgingIron,lawnAerator,gardenRoller}

export function emit(b,plan) {
  const make=emitters[plan.kind]
  if (!make) throw new RangeError('Unknown tillage object '+plan.kind)
  make(b,plan.measures,paintOf(plan))
}
