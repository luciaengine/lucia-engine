import { X, Y, add, sub, mul, unit, dot, clamp } from '../math.js'
import { signs, circle, bend, profileGrid } from '../geometry.js'

const tau=Math.PI*2
function strap(b,name,path) {
  const section=[[.002,0],[.002,.008],[.0005,.011],[-.001,.011],[-.002,.009],
    [-.002,-.009],[-.001,-.011],[.0005,-.011],[.002,-.008]]
  const rows=path.map((p,i)=>{
    const [dx,dy]=unit(sub(path[Math.min(path.length-1,i+1)],path[Math.max(0,i-1)]))
    return section.map(([r,z])=>add(p,[-dy*r,dx*r,z]))
  })
  b.add(name+'.loop','zinc',profileGrid(rows),{color:0xbcc0b7,wear:(x,y)=>y>.37?.62:.18})
  if (b.near) for (const side of signs) {
    b.tube(name+'.hem.'+side,'zinc',path.map(p=>add(p,[0,0,.0095*side])),.0017,
      {sides:5,steps:44,color:0xdfdbca,wear:.56})
  }
}
// Hands polish the zinc brighter and smoother where they close round a
// sleeve. Grime stays in the rolled ends and the creases.
function sleeve(b,name,pivot,axis,half,color,polish) {
  const age=b.plan.style.wear
  // Lathe vertices only sit on profile points, so the grip run carries
  // intermediate rings for the polish mask to vary over.
  const k=b.detail(4,2,1),run=half-.007
  const grip=Array.from({length:k-1},(_,i)=>[.0129,run*(2*(i+1)/k-1)])
  const profile=[[.0101,-half],[.0126,-half],[.0138,.002-half],[.0138,.005-half],
    [.0129,-run],...grip,[.0129,run],[.0138,half-.005],[.0138,half-.002],
    [.0126,half],[.0101,half],[.0101,-half]]
  b.lathe(name,'zinc',profile,{axis,at:pivot,color,n:b.detail(32,18,10),
    wear:(x,y,z)=>.35+.55*polish(x,y,z),dirt:(x,y,z)=>.3*(1-polish(x,y,z)),
    shade:(x,y,z)=>1+.16*age*polish(x,y,z)})
  if(b.near) for (const s of signs) for (let i=0;i<2;i++) {
    b.ring(name+'.crease.'+s+'.'+i,'zinc',add(pivot,mul(axis,(half-.012-i*.004)*s)),
      .01285,.00065,{axis,n:24,sides:4,color:0x9b9d91,dirt:.5})
  }
}
// Solder fillet round an ear plate. The flat back leaves the curved barrel
// toward the side edges, so the bead rides up with the gap and meets the
// plate's rounded edge. It stays 0.1 mm clear of the inner skin.
function fillet(b,name,side,y,h,w,r) {
  const at=([v,z])=>{
    const s=Math.sqrt(r*r-z*z),gap=r+.0002-s
    return [side*(s+Math.max(.0005,gap-.0005)),y+v,z]
  }
  const c=.003
  b.tube(name,'zinc',[[-h/2,c-w/2],[-h/2,w/2-c],[c-h/2,w/2],[h/2-c,w/2],[h/2,w/2-c],[h/2,c-w/2],
    [h/2-c,-w/2],[c-h/2,-w/2]].map(at),.0014,{closed:true,steps:16,sides:5,color:0x9d9884,dirt:.35})
}

export function wateringCan(b,plan) {
  b.rig='vessel'
  const {radius:r,base,lip:h,outlet}=plan.measures
  const age=plan.style.wear
  const zinc={color:0xb3b6aa,dirt:(x,y,z)=>{
    const toe=.63*Math.max(0,1-y/.058)
    const run=.21*Math.max(0,1-Math.abs(x+.031)/.037)*Math.max(0,1-y/.244)
    return Math.min(1,.058+toe+run+(z<-.114?.14:0))
  }}
  // Hard water leaves a chalky line inside at the usual eight litre fill.
  const lime=(x,y,z)=>Math.hypot(x,z)<r-.0005?1+.2*age*clamp(1-Math.abs(y-.193)/.006):1
  const wall=[[0,.01],[r-.006,.01],[r-.003,.005],[r,.003],[r+.001,.008],[r+.001,.018],
    [r,.021],[r,.064],[r+.0014,.067],[r+.0014,.07],[r,.073],[r,.225],
    [r+.0014,.228],[r+.0014,.232],[r,.235],[r,h-.009],[r+.001,h-.002],
    [r+.001,h],[r-.001,h],[r-.001,h-.012],
    ...(b.near?[[r-.001,.199],[r-.001,.193],[r-.001,.187]]:[]),
    [r-.001,base+.003],[r-.004,base],[0,base]]
  b.lathe('shell.sheet','zinc',wall,{...zinc,shade:lime,n:b.detail(72,40,20)})
  b.ring('shell.beading','zinc',[0,h-.001,0],r,.0036,{color:0xd9d8c6,wear:.46})
  // The foot ring takes the scraping. It is bright at the front edge, where the
  // can is tipped to drain, and grimy at the heel.
  b.ring('shell.foot','steel',[0,.004,0],r+.001,.004,{color:0x7d7f71,
    dirt:x=>.77-.42*clamp(x/r),wear:x=>.25+.4*clamp(x/r),shade:x=>1+.3*age*clamp(x/r)**2})
  if (!b.far) {
    if(b.near) {
      // The lap is on the back of the sheet. Two uneven solder fillets
      // meet the heel, where condensate sits after watering.
      b.box('shell.lap','zinc',[.0046,.149,-.1212],[.0126,.259,.0012],{color:0xa1a094,radius:.0004,dirt:.32})
      b.rod('shell.solder','zinc',[.011,.019,-r],[.011,h-.006,-r],.0011,{n:6,color:0x9d9884,dirt:.31})
      // Peened rivet tails inside the barrel sit on burrs centred on each rivet.
      for(const s of signs) for(const [j,y] of [.069,.249].entries()) {
        b.ring('handle.washer.'+s+'.'+j,'zinc',[-(r-.0012),y,s*.013],.0042,.001,
          {axis:X,n:10,sides:4,color:0xa9997d})
      }
      // A pressed bead stiffens the bottom disc inside the folded foot.
      b.ring('shell.bottom-bead','zinc',[0,.0094,0],.084,.0016,{n:48,sides:4,color:0xa3a598,dirt:.6})
      for (const y of [.069,.249]) fillet(b,'handle.ear-solder.'+y,-1,y,.035,.038,r)
      for (const s of signs) fillet(b,'bail.ear-solder.'+s,s,.259,.052,.033,r)
    }
    b.rod('shell.joint','zinc',[0,.015,-r],[0,h,-r],.0023,{color:0x85887e,n:8})
    for (const y of [.0685,.23]) b.ring('shell.rib.'+y,'zinc',[0,y,0],r+.001,.0019,{color:0xd7d8cb})
  }
  // The bail and the rear grip use folded strip stock. Each end butts onto an
  // ear plate that is soldered and riveted to the outside of the barrel.
  const path=bend([[-.128,.246,0],[-.135,.405,0],[.135,.405,0],[.128,.246,0]],.069,8)
  strap(b,'bail',path)
  sleeve(b,'bail.handle',[0,.405,0],X,.064,0xd0cec0,x=>clamp(1-Math.abs(x)/.05))
  strap(b,'handle',bend([[-.1258,.25,0],[-.21,.258,0],[-.21,.065,0],[-.1258,.069,0]],.046,8))
  sleeve(b,'handle.bar',[-.21,.164,0],Y,.052,0xc7c5b7,(x,y)=>clamp(1-Math.abs(y-.164)/.04))
  if (!b.far) {
    for(const y of [.069,.249]) {
      b.box('handle.ear.'+y,'zinc',[-(r+.0027),y,0],[.005,.035,.038],{color:0x999d91,radius:.002})
      for(const s of signs) b.rod('handle.eye.'+y+'.'+s,'steel',[-(r-.0012),y,.013*s],
        [-(r+.0077),y,.013*s],.0035,{color:0x847d6b,n:8})
    }
    // Solder fillet round the spout joint, kept wholly outside the barrel.
    const contour=circle(.043,28).map(([v,z])=>[Math.sqrt(r*r-z*z)+.0024,.073+v*1.24,z])
    b.tube('spout.saddle','zinc',contour,.0026,{closed:true,steps:36,sides:6,color:0xa7a798,dirt:.32})
  }
  for (const s of signs) {
    b.box('bail.strap.'+s,'zinc',[s*(r+.0027),.259,0],[.005,.052,.033],{color:0x9ea094})
    if (plan.style.construction==='welded') {
      // Fillet welds run along both edges of the strap on the ear.
      for (const z of [-.016,.016]) b.rod('ear.seam.'+s+'.'+z,'steel',[s*(r+.0055),.234,z*.72],
        [s*(r+.0055),.283,z*.72],.0018,{n:6})
    } else {
      for (const z of [-.01,.01]) b.ball('bail.rivet.'+s+'.'+z,'steel',[s*(r+.0094),.247,z*.65],
        [.0016,.0028,.0028],{n:8})
    }
  }
  const root=[.093,.052,0],axis=unit([.8,.6,0])
  const throat=sub(outlet,mul(axis,.054)), tubeAxis=unit(sub(throat,root)), L=Math.hypot(...sub(throat,root))
  // Rings of the rolled cone. The base is cut along its line of contact with
  // the barrel, so no stub of spout shows inside the open can.
  const e1=[-tubeAxis[1],tubeAxis[0],0],N=b.detail(32,18,10)
  const offset=(rad,f)=>add(mul(e1,rad*Math.cos(f)),[0,0,rad*Math.sin(f)])
  const ring=(s,rad)=>Array.from({length:N},(_,i)=>add(add(root,mul(tubeAxis,s)),offset(rad,tau*i/N)))
  const cut=(rad,barrel)=>Array.from({length:N},(_,i)=>{
    const o=offset(rad,tau*i/N),s=(Math.sqrt(barrel*barrel-o[2]**2)-root[0]-o[0])/tubeAxis[0]
    return add(add(root,mul(tubeAxis,s)),o)
  })
  const cone=s=>s<.049?.033:.033-.019*(s-.049)/(L-.07)
  b.add('spout.taper','zinc',profileGrid([cut(.0335,r+.0004),ring(.075,cone(.075)),ring(L-.021,.014),
    ring(L,.014),ring(L,.0125),ring(L-.021,.0125),ring(.075,cone(.075)-.002),cut(.0315,r-.0005)]),zinc)
  b.ring('spout.solder','steel',add(root,mul(tubeAxis,.075)),cone(.075)+.0004,.0022,{axis:tubeAxis,color:0x929689})
  if (b.near) {
    // The cone is rolled from flat sheet. Its soldered seam runs underneath.
    const under=(s,rad)=>add(add(root,mul(tubeAxis,s)),mul(e1,-rad-.0004))
    b.rod('spout.seam','zinc',under(.08,cone(.08)),under(L-.024,.014),.0011,{n:6,color:0x9d9884,dirt:.4})
  }
  // The stay leaves its ear horizontally and is soldered to the outside of the band.
  const tie=add(root,mul(tubeAxis,.225)),ear=[r+.0052,.205,0]
  const reach=sub(ear,tie),foot=unit(sub(reach,mul(tubeAxis,dot(reach,tubeAxis))))
  const grip=add(tie,mul(foot,.0254))
  b.rod('spout.tie','zinc',ear,grip,.0042,zinc)
  b.ring('spout.clamp','zinc',tie,.0233,.0021,{axis:tubeAxis,color:0xd8d7c8})
  b.box('spout.ear','steel',[r+.0027,.205,0],[.005,.023,.024],{color:0x928e7d,radius:.002})
  if (!b.far) b.ball('spout.tie-solder','zinc',grip,.0048,{n:8,color:0x9d9884})
  // Lime crusts the lower lip of the rose face, where the last drops hang.
  b.lathe('rose.funnel','brass',[[.016,-.065],[.017,-.057],[.017,-.046],[.042,-.018],[.047,-.01],
    [.048,0],[.045,0],[.045,-.009],[.04,-.015],[.014,-.044],[.014,-.065]],{axis,at:outlet,n:b.detail(44,24,12),color:0xa7814d,
    shade:(x,y,z)=>{
      const q=sub([x,y,z],outlet)
      return 1+.24*age*clamp((dot(q,axis)+.012)/.012)*clamp(-dot(q,[-.6,.8,0])/.04)
    }})
  if(!b.far){
    b.rod('rose.socket','brass',sub(outlet,mul(axis,.071)),sub(outlet,mul(axis,.051)),.0179,
      {n:12,open:true,axis,color:0xa88845})
    // Water stands in the thread. The turn next to the seal has gone greenest.
    for(let i=0;i<3;i++) b.ring('rose.thread.'+i,'brass',sub(outlet,mul(axis,.052+i*.006)),
      .0174,.00145,{axis,color:[0xc9aa62,0xa9a36a,0x96a070][i],n:24,sides:5,dirt:.2+.2*i})
    b.ring('rose.seal','rubber',sub(outlet,mul(axis,.071)),.0153,.0019,{axis,color:0x3c3020})
    // Seen through the open mouth, the spout inlet is a dark port in the
    // barrel, ringed with solder. Its ellipse follows the cut cone.
    const rc=r-.0015,cy=.073,ry=.0395,rz=.03,M=b.detail(24,16,8)
    const port=(k,f)=>{const t=Math.asin(k*rz*Math.cos(f)/rc);return [rc*Math.cos(t),cy+k*ry*Math.sin(f),rc*Math.sin(t)]}
    b.add('spout.inlet','zinc',profileGrid([0,.55,.85,1].map(k=>Array.from({length:M},(_,i)=>port(k,tau*i/M))),true),
      {color:0x7d7f74,shade:(x,y,z)=>.2+.62*clamp((Math.hypot((y-cy)/ry,z/rz)-.6)/.4)})
    if (b.near) b.tube('spout.inlet-rim','zinc',Array.from({length:12},(_,i)=>port(1.04,tau*i/12)),.0012,
      {closed:true,steps:28,sides:4,color:0x9d9884,dirt:.4})
  }
  const holes=[]
  if (b.near) {
    holes.push(circle(.0017,7))
    for (let row=1;row<=4;row++) for (let i=0;i<row*6;i++) {
      const t=2*Math.PI*i/(row*6)+row*.24
      holes.push(circle(.00155,6,.0094*row*Math.cos(t),.0094*row*Math.sin(t)))
    }
  }
  b.plate('rose.disc','brass',circle(.046,b.detail(48,24,12)),.0016,
    {holes,at:outlet,rot:[0,Math.PI/2,Math.atan2(.6,.8),'ZXY'],color:0xdab270,bevel:0,wear:.37})
  b.ring('rose.hem','brass',outlet,.046,.0026,{axis,color:0xc2985b})
  if (b.near) b.rod('rose.recess','steel',sub(outlet,mul(axis,.012)),sub(outlet,mul(axis,.011)),.039,
    {color:0x231e14,n:24})
}
