import { LatheGeometry, Vector2, Vector3, CatmullRomCurve3 } from 'three'
import { bend, circle, slot, paintOf } from '../geometry.js'
import { sample } from '../math.js'
import { tau, signs, frame, tone, ring, shell, loop, thread, peg, screwHead, wire } from './laundry-parts.js'
import { scissor } from './laundry-plans.js'

// Plates that rest on the ground are lifted by their near-LOD bevel, so the
// lowest vertex sits at y=0 at every level of detail.
const lift=(b,bevel)=>b.near?bevel:0

// Washboard lying on its back. Two stiles carry a mortised top board, a
// bottom rail and 22 rounded beech slats with open gaps between them.
function washBoard(b,plan) {
  const m=plan.measures,[sw,st]=m.stile,half=m.length/2,hx=m.width/2-sw/2,inner=m.width/2-sw
  const timber=tone(plan,'board',0xc49a63),bleached=tone(plan,'slats',0xd8bf96)
  const legDirt=(x,y,z)=>z>.17?.75:z>.1?.3:.08
  const up=lift(b,.0006)
  for (const s of signs) {
    // Side profile: a rounded head and chamfered feet that stand in the tub.
    b.plate('stile.'+s,'wood',[[-half,up],[half-.012,up],[half,.007],[half,.016],[half-.008,st],
      [-half+.008,st],[-half,st-.008]],sw,{at:[s*hx,0,0],rot:[0,-Math.PI/2,0],color:timber,bevel:.0006,
      wear:(x,y,z,ny)=>ny>.5&&z>-.2&&z<.19?.62:.28,dirt:legDirt})
  }
  // Top board between the stiles, with a hanging slot cut through it.
  b.plate('head.board','wood',[[-inner,.181],[inner,.181],[inner,.29],[inner-.012,.295],[-inner+.012,.295],[-inner,.29]],.018,
    {at:[0,.013,0],rot:[-Math.PI/2,0,0],holes:[slot(.064,.02,0,.262,b.detail(8,5,3))],
      color:timber,wear:(x,y,z,ny)=>z<-.25?.7:.3,dirt:.12})
  b.box('soap.ledge','wood',[0,.025,-.188],[2*inner-.02,.006,.012],{color:timber,radius:.0025,wear:.5,dirt:.4})
  b.box('foot.rail','wood',[0,.012,m.ribZone[1]+.032],[2*inner+.016,.016,.04],{color:timber,radius:.003,wear:.35,dirt:.55})
  // True slats: each rounded rib is tenoned 8 mm into both stiles.
  const n=Math.round((m.ribZone[1]-m.ribZone[0])/m.ribPitch)+1,arc=b.detail(6,3,2),rr=.006
  for (let i=0;i<n;i++) {
    const z=m.ribZone[0]+i*m.ribPitch,cy=m.ribTop-rr,pts=[[-(z+rr),.007],[-(z-rr),.007]]
    for (let k=0;k<=arc;k++) {
      const a=Math.PI*k/arc
      pts.push([-(z-rr*Math.cos(a)),cy+rr*Math.sin(a)])
    }
    b.plate('slat.'+i,'wood',pts,2*inner+.016,{rot:[0,Math.PI/2,0],color:i%3?bleached:tone(plan,'slat'+i,bleached,.05),bevel:.0004,
      wear:(x,y,z,ny)=>ny>.6?.85-Math.abs(x)*2.4:.2,dirt:(x,y,z,ny)=>ny<0?.5:.12})
  }
  // Hardwood pins through each mortise and tenon joint.
  if (!b.far) for (const s of signs) for (const z of [-.27,-.205,m.ribZone[1]+.032]) {
    b.rod('pin.'+s+'.'+z,'wood',[s*hx,st-.004,z],[s*hx,st+.0004,z],.0028,{color:0x6c4a2c,n:8})
  }
  // Rusting clout nails driven through the stile edges into the rail tenons.
  for (const s of signs) for (const z of [-.24,m.ribZone[1]+.032]) {
    screwHead(b,'nail.'+s+'.'+z,'steel',[s*(m.width/2+.0004),.012,z],[s,0,0],.0026,{slotted:false,color:0x5a4636,dirt:.5})
  }
}

// Oval galvanised tub. One continuous sheet shell with a wired roll rim.
function laundryTub(b,plan) {
  const m=plan.measures,[ra,rc]=m.rim,[ba,bc]=m.bottom,zinc=0xb4b7ae
  const y0=.028,y1=m.depth-.008,ta=ra-.004,tc=rc-.004
  const wall=y=>[ba+(ta-ba)*(y-y0)/(y1-y0),bc+(tc-bc)*(y-y0)/(y1-y0)]
  const t=.0009
  shell(b,'body.sheet','zinc',[[0,0,.016],[ba-.03,bc-.025,.016],[ba-.005,bc-.005,.0185],[ba,bc,y0],
    [...wall(.1),.1],[ta,tc,y1],[ra,rc,m.depth],[ra-t*2,rc-t*2,m.depth-.0005],[ta-t,tc-t,y1],[...wall(.1).map(v=>v-t),.1],
    [ba-t,bc-t,y0],[ba-.0055-t,bc-.0055-t,.0193],[ba-.031,bc-.026,m.floor],[0,0,m.floor]],
    {n:b.detail(72,40,18),color:zinc,wear:(x,y,z,ny)=>y>.25?.6:.25,dirt:(x,y,z,ny)=>y<.04?.6:.15})
  loop(b,'rim.roll','zinc',ra-.0005,rc-.0005,m.depth-.0012,.0055,{color:0xc3c5bb,wear:.75})
  for (const y of [.095,.185]) {
    const [a,c]=wall(y)
    loop(b,'bead.'+y,'zinc',a+.0004,c+.0004,y,.0028,{color:0xbdbfb6,wear:.45,points:40})
  }
  // Pressed foot bead and two stiffening rings under the floor.
  loop(b,'foot.bead','zinc',.27,.15,.0085,.0085,{color:0x9fa198,wear:.6,dirt:.8,sides:b.detail(12,8,4)})
  if (!b.far) for (const k of [.18,.09]) loop(b,'floor.rib.'+k,'zinc',k,k*.52,.0152,.0028,{color:0xa4a69d,dirt:.7,points:32})
  // Scum line where the wash water stood, inside the wall.
  if (b.near) { const [a,c]=wall(.168); loop(b,'scum.line','zinc',a-.0013,c-.0013,.168,.0007,{color:0x8e8a7a,sides:4,points:40}) }
  // Soldered back seam with its lap.
  const back=[wall(.03),wall(m.depth-.012)]
  b.tube('seam','zinc',[[0,.03,-back[0][1]-.0004],[0,m.depth-.012,-back[1][1]-.0004]],.0022,{color:0x9a9c92,steps:4,sides:b.detail(6,4,3),dirt:.3})
  for (const s of signs) {
    const [a]=wall(m.handleY),y=m.handleY
    for (const z of signs) {
      b.box('handle.ear.'+s+'.'+z,'zinc',[s*(a+.002),y,z*.045],[.004,.034,.024],{color:0xa9aba2,radius:.0015,
        rot:[0,0,s*-.27],wear:.4})
      screwHead(b,'handle.rivet.'+s+'.'+z,'zinc',[s*(a+.0045),y-.008,z*.045],[s,0,0],.0035,{slotted:false,color:0x93958c})
    }
    const loopPath=bend([[s*(a+.004),y+.006,-.045],[s*(m.handleReach-.012),y+.006,-.058],[s*m.handleReach,y+.006,-.035],
      [s*m.handleReach,y+.006,.035],[s*(m.handleReach-.012),y+.006,.058],[s*(a+.004),y+.006,.045]],.016,4)
    b.tube('handle.wire.'+s,'zinc',loopPath,.0045,{color:0x8f918a,steps:b.detail(40,22,12),sides:b.detail(8,6,4),wear:.6})
    b.lathe('handle.roll.'+s,'wood',[[0,-.03],[.0085,-.03],[.0105,-.026],[.011,0],[.0105,.026],[.0085,.03],[0,.03]],
      {at:[s*m.handleReach,y+.006,0],axis:[0,0,1],n:b.detail(16,10,6),color:tone(plan,'roll'+s,0x8d6640),wear:.85,dirt:.3})
  }
  if (plan.style.repaired&&!b.far) {
    // Soldered tin patch over a pinhole, tangent to the wall at 60°.
    const [a,c]=wall(.06),t0=Math.PI/3,nx=Math.cos(t0)/a,nz=Math.sin(t0)/c,d=Math.hypot(nx,nz)
    b.box('repair.patch','zinc',[a*Math.cos(t0)+.0006*nx/d,.06,c*Math.sin(t0)+.0006*nz/d],[.04,.034,.0012],
      {rot:[0,Math.atan2(nx,nz),0],color:0x8b8a80,radius:.0005,dirt:.4})
  }
}

// Clamp-on wringer. Two cast side frames, maple rollers, long-tooth gears,
// a leaf spring under the pressure screw and two thumbscrew rim clamps.
function gearOutline(teeth,root,tip,phase) {
  const P=tau/teeth,pts=[]
  for (let k=0;k<teeth;k++) {
    const c=phase+k*P
    for (const [a,r] of [[-.3,root],[-.12,tip],[.12,tip],[.3,root]]) {
      const t=c+a*P
      pts.push([-(r*Math.cos(t)),r*Math.sin(t)])
    }
  }
  return pts
}
function wringer(b,plan) {
  const m=plan.measures,[r,len]=m.roller,ay=m.bottomAxis[1],fx=m.frameX,seat=m.seat
  const iron=paintOf(plan),dark=0x34362f,maple=tone(plan,'maple',0xd6c19b)
  const topY=ay+2*r+m.gap
  const castWear=(x,y,z,ny)=>ny>.6?.55:.3
  const slotPts=[]
  for (let i=0;i<=b.detail(8,5,3);i++) { const a=Math.PI*i/b.detail(8,5,3);slotPts.push([.012*Math.cos(a),.332+.012*Math.sin(a)]) }
  for (let i=0;i<=b.detail(8,5,3);i++) { const a=Math.PI+Math.PI*i/b.detail(8,5,3);slotPts.push([.012*Math.cos(a),.188+.012*Math.sin(a)]) }
  b.rig='fixed'
  for (const s of signs) {
    const x=s*fx
    b.plate('frame.'+s,'paint',[[-.05,seat],[.05,seat],[.05,seat+.01],[.032,seat+.03],[.026,.16],[.03,.176],[.03,.382],
      [.02,.398],[-.02,.398],[-.03,.382],[-.03,.176],[-.026,.16],[-.032,seat+.03],[-.05,seat+.01]],.016,
      {at:[x,0,0],rot:[0,-Math.PI/2,0],holes:[slotPts],color:iron,wear:castWear,dirt:(x,y)=>y<.12?.6:.2})
    // Bracket cast with the frame: seat plate, two jaws and spreading toes.
    b.box('seat.'+s,'paint',[x,seat-.005,0],[.05,.01,.1],{color:iron,radius:.002,wear:.4})
    for (const e of signs) {
      b.box('jaw.'+s+'.'+e,'paint',[x,seat/2,e*.021],[.04,seat-.01,.008],{color:iron,radius:.0015,dirt:.5})
      b.box('toe.'+s+'.'+e,'paint',[x,.004,e*.0335],[.04,.008,.033],{color:iron,radius:.0015,dirt:.8,wear:.6})
    }
    b.lathe('clamp.boss.'+s,'paint',[[0,.017],[.009,.017],[.0095,.02],[.009,.031],[0,.031]],
      {at:[x,m.clampY,0],axis:[0,0,1],n:b.detail(16,10,6),color:iron})
    // Fixed bottom bearing block, brass, a sliding fit in the slot.
    b.box('bearing.bottom.'+s,'brass',[x,ay,0],[.022,.04,.024],{color:0xa88a52,radius:.002,wear:.5,dirt:.3})
    // Square-head bolts tie the crossbar to the frame heads.
    b.box('bolt.'+s,'steel',[x,.431,0],[.012,.006,.012],{color:dark,radius:.001})
  }
  b.box('crossbar','wood',[0,.413,0],[.47,.03,.05],{color:tone(plan,'bar',0x9a7247),radius:.004,wear:(x,y,z,ny)=>ny>.5?.55:.25,dirt:.2})
  b.lathe('screw.nut','brass',[[.0075,.428],[.013,.428],[.013,.44],[.011,.445],[.0075,.445],[.0075,.428]],{n:b.detail(6,6,6),color:0xa0844f,wear:.5})
  // Drain board under the nip returns water to the tub side (-Z).
  b.box('drain.board','zinc',[0,.1325,-.01],[.412,.004,.116],{rot:[-.308,0,0],color:0xaeb1a8,radius:.0012,dirt:.35})
  b.box('drain.lip','zinc',[0,.152,.045],[.412,.012,.004],{rot:[-.308,0,0],color:0xa5a89f,radius:.001})

  // Bottom roller, shaft, gear and crank turn together.
  const roller=(id,y,rig,turnPhase)=>{
    b.rig=rig
    b.lathe(id+'.body','wood',[[0,-len/2],[r-.004,-len/2],[r-.0005,-len/2+.0025],[r,-len/2+.006],[r,len/2-.006],
      [r-.0005,len/2-.0025],[r-.004,len/2],[0,len/2]],{at:[0,y,0],axis:[1,0,0],n:b.detail(40,24,12),color:maple,
      wear:(x)=>.5+.3*Math.cos(x*8),dirt:(x)=>Math.abs(x)>.15?.45:.2})
    for (const s of signs) b.ring(id+'.ferrule.'+s,'steel',[s*(len/2-.006),y,0],r+.0004,.0016,{axis:[1,0,0],n:b.detail(40,24,12),color:0x6f706a})
    if (!b.far) for (let k=0;k<6;k++) {
      // Grain checks give the turning rollers a visible rotation.
      const a=turnPhase+k*tau/6
      b.rod(id+'.check.'+k,'wood',[-len/2+.02,y+r*Math.sin(a)*.999,r*Math.cos(a)*.999],[len/2-.04-k*.02,y+r*Math.sin(a)*.999,r*Math.cos(a)*.999],
        .0006,{color:0x9c8a6a,n:4})
    }
  }
  roller('roller.bottom',ay,'bottomRoller',.2)
  b.rod('shaft.bottom','steel',[-fx-.03,ay,0],[fx+.048,ay,0],.008,{color:0x5d5f59,wear:.45})
  b.plate('gear.bottom','steel',gearOutline(14,.027,.044,Math.PI/2),.01,{at:[-fx-.017,ay,0],rot:[0,Math.PI/2,0],color:dark,wear:.5})
  b.lathe('gear.bottom.nut','steel',[[0,-.0045],[.0085,-.0045],[.0085,.0045],[0,.0045]],{at:[-fx-.026,ay,0],axis:[1,0,0],n:6,color:dark})
  b.lathe('crank.collar','steel',[[.0085,-.005],[.012,-.005],[.012,.005],[.0085,.005],[.0085,-.005]],{at:[fx+.015,ay,0],axis:[1,0,0],n:b.detail(16,10,6),color:dark})
  // Local +x of the arm plate maps to +Y, so the handle stands above the shaft at rest.
  b.plate('crank.arm','steel',[[-.016,-.012],[-.016,.012],[.006,.013],[m.crankArm,.009],[m.crankArm+.01,0],[m.crankArm,-.009],[.006,-.013]],.008,
    {at:[fx+.03,ay,0],rot:[0,Math.PI/2,Math.PI/2],color:dark,wear:.45})
  b.box('crank.boss','steel',[fx+.03,ay,0],[.014,.022,.022],{color:dark,radius:.003})
  screwHead(b,'crank.pin','steel',[fx+.035,ay,0],[1,0,0],.006,{color:0x77786f})
  b.rod('handle.pin','steel',[fx+.03,ay+m.crankArm,0],[.362,ay+m.crankArm,0],.004,{color:0x77786f})
  b.lathe('handle.grip','wood',[[.0048,-.046],[.0095,-.046],[.0125,-.036],[.013,-.01],[.0115,.018],[.0125,.036],[.0095,.046],[.0048,.046]],
    {at:[.311,ay+m.crankArm,0],axis:[1,0,0],n:b.detail(18,12,6),color:tone(plan,'crank',0x7b5634),wear:.95,dirt:.35})
  b.ball('handle.cap','steel',[.364,ay+m.crankArm,0],[.004,.007,.007],{color:0x77786f,n:8})

  roller('roller.top',topY,'topRoller',1.1)
  b.rod('shaft.top','steel',[-fx-.03,topY,0],[fx+.012,topY,0],.008,{color:0x5d5f59})
  b.plate('gear.top','steel',gearOutline(14,.027,.044,-Math.PI/2+Math.PI/14),.01,{at:[-fx-.017,topY,0],rot:[0,Math.PI/2,0],color:dark,wear:.5})
  b.lathe('gear.top.nut','steel',[[0,-.0045],[.0085,-.0045],[.0085,.0045],[0,.0045]],{at:[-fx-.026,topY,0],axis:[1,0,0],n:6,color:dark})

  // Sliding top bearings and the arched leaf spring ride down together.
  b.rig='pressBlock'
  for (const s of signs) b.box('bearing.top.'+s,'brass',[s*fx,topY,0],[.022,.04,.024],{color:0xa88a52,radius:.002,wear:.5})
  const leaf=[],k=b.detail(16,8,4),y0=topY+.02
  for (let i=0;i<=k;i++) { const x=-fx-.006+(2*fx+.012)*i/k;leaf.push([x,y0+.01*(1-(x/(fx+.006))**2)]) }
  for (let i=k;i>=0;i--) { const x=-fx-.006+(2*fx+.012)*i/k;leaf.push([x,y0+.005+.01*(1-(x/(fx+.006))**2)]) }
  b.plate('spring.leaf','steel',leaf,.016,{color:0x4b4d48,bevel:.0006,wear:.35})

  // Pressure screw: thread from the leaf to the T-bar handle.
  b.rig='screw'
  const tip=y0+.015
  b.rod('screw.core','steel',[0,tip,0],[0,.474,0],.0055,{color:0x6a6b64})
  b.ball('screw.tip','steel',[0,tip+.001,0],[.0065,.003,.0065],{color:0x6a6b64,n:8})
  thread(b,'screw.thread','steel',[0,tip+.012,0],[0,1,0],.12,.0058,m.screwPitch,{color:0x7d7e76,wire:.0011})
  b.rod('screw.tbar','steel',[-.05,.474,0],[.05,.474,0],.0055,{color:0x5d5f59,wear:.6})
  for (const s of signs) b.ball('screw.knob.'+s,'steel',[s*.052,.474,0],.007,{color:0x5d5f59,n:10,wear:.8})

  // Rim clamps: thumbscrew, threaded shank and a swivel pad facing -Z.
  for (const s of signs) {
    b.rig='clamp.'+s
    const x=s*fx,y=m.clampY
    b.lathe('clamp.pad.'+s,'steel',[[0,.012],[.0085,.012],[.009,.0135],[.005,.016],[0,.016]],{at:[x,y,0],axis:[0,0,1],n:b.detail(14,8,6),color:dark})
    b.rod('clamp.shank.'+s,'steel',[x,y,.016],[x,y,.068],.004,{color:0x6a6b64,n:b.detail(10,8,6)})
    thread(b,'clamp.thread.'+s,'steel',[x,y,.018],[0,0,1],.04,.0042,m.clampPitch,{color:0x7d7e76,wire:.0008})
    b.plate('clamp.wing.'+s,'steel',[[-.02,.004],[-.022,.012],[-.016,.014],[-.006,.005],[.006,.005],[.016,.014],[.022,.012],[.02,.004],[.006,-.006],[-.006,-.006]],.006,
      {at:[x,y,.073],color:0x55574f,wear:.65})
  }
  b.rig='fixed'
}

// Sprung wooden peg lying on its lower leg. The upper leg pivots on the coil.
function clothesPeg(b,plan) {
  const m=plan.measures
  peg(b,'peg',frame(),{topRig:'jaw',baseRig:'fixed',leg:m.leg,length:m.length,width:m.width,pivot:m.pivot[0],plan})
}

// Galvanised wire peg basket: welded mesh, swing bail with a formed S-hook,
// three loose pegs on the floor and three clipped to the front rim.
function pegBasket(b,plan) {
  const m=plan.measures,[w,h,d]=m.basket,a=w/2,c=d/2,zinc=0xa9aca3,wr=.0016
  const corner=8
  b.rig='fixed'
  loop(b,'frame.bottom','zinc',a,c,.0022,.0022,{p:corner,color:0x9c9e96,dirt:.6,sides:b.detail(8,8,4)})
  loop(b,'frame.rim','zinc',a,c,h,.0028,{p:corner,color:0xb5b7ae,wear:.7})
  for (const y of [.045,.09]) loop(b,'ring.'+y,'zinc',a,c,y,wr,{p:corner,color:zinc,points:40})
  const r=.008
  for (let i=0;i<10;i++) {
    const x=-.108+i*.024,z=c+.0032,yf=.0022+.0022+wr
    b.tube('cross.z.'+i,'zinc',wire([[x,h,-z],[x,yf,-z],[x,yf,z],[x,h,z]],r,b.detail(4,3,2)),wr,
      {color:i%2?zinc:0xb1b3aa,steps:b.detail(28,14,8),sides:b.detail(6,4,3),dirt:(x,y)=>y<.02?.6:.15})
  }
  for (const z of [-.054,-.018,.018,.054]) {
    const x=a+.0032,yf=.0022+.0022+2*wr+wr
    b.tube('cross.x.'+z,'zinc',wire([[-x,h,z],[-x,yf,z],[x,yf,z],[x,h,z]],r,b.detail(4,3,2)),wr,
      {color:zinc,steps:b.detail(28,14,8),sides:b.detail(6,4,3),dirt:(x,y)=>y<.02?.6:.15})
  }
  for (const s of signs) {
    b.ring('ear.'+s,'zinc',[s*.1245,h,0],.004,.0014,{axis:[1,0,0],n:b.detail(16,10,6),sides:b.detail(6,4,3),color:0x9c9e96})
    if (!b.far) b.ball('ear.weld.'+s,'zinc',[s*.1225,h,0],[.002,.0035,.003],{color:0x8f918a,n:8})
  }
  // Loose pegs lie on the X floor wires, clear of each other and the walls.
  const floor=.0022+.0022+3*wr+wr
  // Each lies across the floor wires at z=±0.018 and ±0.054.
  for (const [i,x,z,psi] of [[0,-.07,-.02,.25],[1,0,.036,.05],[2,.07,-.025,-.2]]) {
    peg(b,'loose.'+i,frame([x,floor,z],[Math.cos(psi),0,-Math.sin(psi)],[0,1,0]),{topRig:'fixed',baseRig:'fixed',plan})
  }
  // Clipped pegs: grip notches straddle the front rim wire between uprights.
  for (let i=0;i<m.pegs;i++) {
    const x=(i-(m.pegs-1)/2)*.072
    peg(b,'clipped.'+i,frame([x,h+.02,c+.0065],[1,0,0],[0,0,-1]),{topRig:'fixed',baseRig:'fixed',plan,color:0xc2a77d})
  }
  // Bail: ends pass through the ears, the arch carries an S-hook for the line.
  b.rig='bail'
  const px=.131,arch=[]
  for (let i=0;i<=8;i++) {
    const t=Math.PI*i/8
    arch.push([-px*Math.cos(t),h+.04+(m.bailRise-.04)*Math.sin(t)**.85,0])
  }
  b.tube('bail.wire','zinc',bend([[-.1235,h,0],[-px,h,0],...arch,[px,h,0],[.1235,h,0]],.006,3),.0025,
    {color:0x9fa199,steps:b.detail(64,36,18),sides:b.detail(8,6,4),wear:(x,y)=>y>h+.1?.85:.4})
  const y1=h+m.bailRise+.014,hook=[[0,h+m.bailRise-.004,0],[0,y1,0]]
  for (let i=1;i<=b.detail(10,6,4);i++) {
    const f=Math.PI*i/b.detail(10,6,4)
    hook.push([0,y1+.012*Math.sin(f),-.012+.012*Math.cos(f)])
  }
  hook.push([0,y1-.01,-.024])
  b.tube('bail.hook','zinc',hook,.0025,{color:0x95978f,steps:b.detail(28,16,8),sides:b.detail(8,6,4),wear:.8})
  if (!b.far) for (let i=0;i<4;i++) b.ring('bail.wrap.'+i,'zinc',[(i-1.5)*.0045,h+m.bailRise,0],.0042,.0011,
    {axis:[1,0,0],color:0x8f918a,n:b.detail(12,8,6),sides:4})
  b.rig='fixed'
}

// Willow hamper, stake-and-strand, with a domed lid on withy hinge loops.
function wickerHamper(b,plan) {
  const m=plan.measures,H=m.height,p=5,[bA,bC]=m.bottom.map(v=>v/2),[rA,rC]=m.rim.map(v=>v/2)
  const yb=.028,yt=H-.012
  const at=(t,th)=>{
    const a=bA+(rA-bA)*t,c=bC+(rC-bC)*t,co=Math.cos(th),si=Math.sin(th)
    return [a*Math.sign(co)*Math.abs(co)**(2/p),yb+(yt-yb)*t,c*Math.sign(si)*Math.abs(si)**(2/p)]
  }
  const willow=tone(plan,'willow',0xb48a55),buff=tone(plan,'buff',0xc49c66)
  b.rig='fixed'
  loop(b,'foot.track','wood',bA-.008,bC-.008,.009,.009,{p,color:0x8a6539,dirt:.8,wear:.6,sides:b.detail(12,8,4),points:64})
  b.plate('base.slath','wood',ring(bA-.004,bC-.004,0,b.detail(48,32,16),p).map(([x,,z])=>[x,-z]),.01,
    {at:[0,.023,0],rot:[-Math.PI/2,0,0],color:0x9a7346,bevel:0,dirt:.4})
  if (!b.far) for (let i=-6;i<=6;i++) b.rod('base.rod.'+i,'wood',[-(bA-.03),.03,i*.022],[bA-.03,.03,i*.022],.0035,{color:i%2?willow:buff,n:6})
  const stakes=b.detail(48,32,18)
  for (let i=0;i<stakes;i++) {
    const th=tau*(i+.5)/stakes,pts=[[...at(0,th)].map((v,k)=>k===1?.022:v*.96)]
    for (let j=0;j<=8;j++) pts.push(at(j/8,th))
    b.tube('stake.'+i,'wood',pts,.0042,{color:0x8e6a3f,steps:b.detail(18,10,6),sides:b.detail(6,5,4),dirt:.2})
  }
  // Strand radius is capped so the silhouette holds across LODs; coarser
  // levels back the sparser courses with a thin woven liner.
  const N=b.detail(40,28,16),pitch=(yt-yb)/N,rr=Math.min(pitch*.52,.0075),pts=b.detail(96,56,28)
  if (!b.near) shell(b,'liner','wood',[[bA-.002,bC-.002,yb],[rA-.002,rC-.002,yt],[rA-.004,rC-.004,yt],[bA-.004,bC-.004,yb],[bA-.002,bC-.002,yb]],
    {p,n:pts,color:0x8a6539,dirt:.3})
  for (let k=0;k<N;k++) {
    const t=(k+.5)/N,path=[]
    for (let i=0;i<pts;i++) {
      const th=tau*i/pts,q=at(t,th),n=Math.hypot(q[0],q[2]),o=rr*.55*Math.sin(th*stakes/2+k*Math.PI)
      path.push([q[0]+o*q[0]/n,q[1],q[2]+o*q[2]/n])
    }
    b.tube('strand.'+k,'wood',path,rr,{closed:true,color:k%5===2?buff:tone(plan,'strand'+k%3,willow,.05),
      steps:pts,sides:b.detail(6,5,4),wear:(x,y,z,ny)=>.35,dirt:(x,y)=>y<.08?.55:.15})
  }
  // Two-strand rope border on the body and on the lid.
  const rope=(id,a,c,y,rig)=>{
    const n=b.detail(160,96,48)
    for (const ph of [0,Math.PI]) {
      const path=[]
      for (let i=0;i<n;i++) {
        const th=tau*i/n,q=ring(a,c,y,1,p,th)[0],len=Math.hypot(q[0],q[2]),tw=th*48+ph
        path.push([q[0]+.005*Math.cos(tw)*q[0]/len,y+.005*Math.sin(tw),q[2]+.005*Math.cos(tw)*q[2]/len])
      }
      b.tube(id+'.'+(ph?1:0),'wood',path,.0058,{rig,closed:true,steps:n,sides:b.detail(6,5,4),color:0x9b7445,wear:.6})
    }
  }
  rope('rim.border',rA,rC,H-.006,'fixed')
  // Side handles: three twisted rods sprung into the weave.
  for (const s of signs) for (let k=0;k<3;k++) {
    const path=[]
    for (let i=0;i<=12;i++) {
      const u=i/12,z=-.075+.15*u,lift=Math.sin(Math.PI*u),tw=u*tau*1.5+k*tau/3
      path.push([s*(rA-.002+.036*lift+.004*Math.cos(tw)),H-.13+.07*lift+.004*Math.sin(tw),z])
    }
    b.tube('handle.'+s+'.'+k,'wood',path,.0045,{color:0x8a6236,steps:b.detail(24,14,8),sides:b.detail(6,5,4),wear:.9,dirt:.3})
  }
  for (const s of signs) for (const e of signs) b.ring('handle.bind.'+s+'.'+e,'wood',[s*(rA+.001),H-.128,e*.074],.009,.0028,
    {axis:[0,0,1],color:0x7d5a33,n:b.detail(14,8,6),sides:4})
  // Withy hinge loops at the back bind the lid border to the body border.
  for (const x of [-.15,.15]) b.ring('hinge.loop.'+x,'wood',[x,H+.003,-rC-.004],.011,.003,
    {axis:[1,0,0],color:0x7d5a33,n:b.detail(16,10,6),sides:b.detail(6,4,4)})
  b.rod('toggle','wood',[0,H-.03,rC-.004],[0,H-.03,rC+.03],.005,{color:0x6f4d2c,n:b.detail(10,8,6),wear:.7})
  b.ball('toggle.head','wood',[0,H-.03,rC+.031],[.0065,.0065,.004],{color:0x6f4d2c,n:8})

  b.rig='lid'
  const la=rA+.008,lc=rC+.008,rise=m.lidRise
  const sn=(u,v)=>Math.min(1,(Math.abs(u/la)**p+Math.abs(v/lc)**p)**(1/p))
  const dome=(u,v)=>rise*(1-sn(u,v)**2)
  b.plate('lid.board','wood',ring(la,lc,0,b.detail(64,40,20),p).map(([x,,z])=>[x,-z]),.01,
    {rot:[-Math.PI/2,0,0],at:[0,H+.009,0],color:0x8f6a40,bevel:.001,warp:(u,v,w)=>[u,v,w+dome(u,v)]})
  const rows=b.detail(29,20,10),lp=2*(lc-.02)/rows
  for (let j=0;j<rows;j++) {
    const z=-(lc-.02)+lp*(j+.5),xa=la*Math.max(.2,1-Math.abs(z/lc)**p)**(1/p)-.012,path=[]
    for (let i=0;i<=16;i++) {
      const x=-xa+2*xa*i/16
      path.push([x,H+.014+dome(x,-z)+Math.min(lp*.18,.0024)*Math.sin(i*Math.PI/2+j*Math.PI),z])
    }
    b.tube('lid.strand.'+j,'wood',path,Math.min(lp*.55,.0072),{color:j%4===1?buff:willow,steps:b.detail(24,14,8),sides:b.detail(6,5,4),
      wear:(x,y,z,ny)=>ny>.5?.5:.2})
  }
  rope('lid.border',la-.004,lc-.004,H+.012,'lid')
  b.ring('lid.loop','wood',[0,H-.03,rC+.014],.012,.0025,{axis:[0,0,1],color:0x7d5a33,n:b.detail(18,10,6),sides:b.detail(6,4,4),wear:.8})
  b.tube('lid.loop.tie','wood',[[0,H-.018,rC+.014],[0,H+.004,rC+.014],[0,H+.012,rC+.006]],.003,{color:0x7d5a33,steps:6,sides:4})
  b.rig='fixed'
}

// Three-leaf clotheshorse. Butt hinges on opposite faces let the leaves fold
// into a zigzag: the left leaf folds forward, the right one back.
function airerPanel(b,plan,id,rig,x0,x1) {
  const m=plan.measures,[sw,sz]=m.stile,[,h]=m.panel,pine=tone(plan,id,0xc8a06a)
  b.rig=rig
  const lo=Math.min(x0,x1),hi=Math.max(x0,x1),cx=(lo+hi)/2
  for (const x of [lo+sw/2,hi-sw/2]) b.box(id+'.stile.'+x.toFixed(3),'wood',[x,h/2,0],[sw,h,sz],
    {color:pine,radius:.003,wear:(x,y)=>y>h-.1?.6:.3,dirt:(x,y)=>y<.08?.7:.12})
  b.box(id+'.rail.top','wood',[cx,h-.016,0],[hi-lo-2*sw+.02,.03,sz-.002],{color:pine,radius:.006,wear:(x,y,z,ny)=>ny>.5?.8:.4})
  b.box(id+'.rail.foot','wood',[cx,.1,0],[hi-lo-2*sw+.02,.04,sz-.006],{color:pine,radius:.003,dirt:.3})
  for (let i=0;i<m.bars;i++) b.rod(id+'.bar.'+i,'wood',[lo+sw/2,m.firstBar+i*m.barPitch,0],[hi-sw/2,m.firstBar+i*m.barPitch,0],.008,
    {color:tone(plan,id+i,0xd2ae78,.05),n:b.detail(12,8,6),wear:(x,y,z,ny)=>ny>.4?.7:.25})
  if (!b.far) for (const x of [lo+sw/2,hi-sw/2]) for (const y of [.1,h-.016]) for (const z of signs) {
    b.rod(id+'.dowel.'+x.toFixed(3)+'.'+y+'.'+z,'wood',[x,y,z*(sz/2-.0015)],[x,y,z*(sz/2+.0003)],.004,{color:0x8f6a3e,n:8})
  }
}
function airerHinge(b,id,x,z,y,dir) {
  // dir: -1 for the left joint (leaves on the front faces), +1 for the right.
  const face=Math.sign(z)*(Math.abs(z)-.0015),f=Math.sign(z)
  b.rig='fixed'
  b.box(id+'.leaf.fixed','steel',[x-dir*.0105,y,face+f*.00075],[.019,.06,.0015],{color:0x6a6b63,radius:.0005})
  b.rod(id+'.knuckle','steel',[x,y-.03,z],[x,y+.03,z],.0032,{color:0x777870,n:b.detail(12,8,6)})
  for (const k of signs) screwHead(b,id+'.screw.fixed.'+k,'steel',[x-dir*.012,y+k*.018,face+f*.0015],[0,0,f],.0032)
  b.rig=dir<0?'leftPanel':'rightPanel'
  b.box(id+'.leaf.moving','steel',[x+dir*.0105,y,face+f*.00075],[.019,.06,.0015],{color:0x6a6b63,radius:.0005})
  for (const k of signs) screwHead(b,id+'.screw.moving.'+k,'steel',[x+dir*.012,y+k*.018,face+f*.0015],[0,0,f],.0032)
}
function collapsibleAirer(b,plan) {
  const m=plan.measures,[w,h]=m.panel,gap=.003,off=m.stile[1]/2+.0015
  airerPanel(b,plan,'centre','fixed',-w/2,w/2)
  airerPanel(b,plan,'left','leftPanel',-w/2-gap,-w/2-gap-w)
  airerPanel(b,plan,'right','rightPanel',w/2+gap,w/2+gap+w)
  for (const y of [.22,h-.2]) {
    airerHinge(b,'hinge.left.'+y,-w/2,off,y,-1)
    airerHinge(b,'hinge.right.'+y,w/2,-off,y,1)
  }
  b.rig='fixed'
}

// Solid smoothing iron on its cast trivet. A riveted turned grip keeps the
// hand off the iron heated on the stove top.
function ironOutline(n,len,wid) {
  const pts=[],half=len/2
  for (let i=0;i<=n;i++) {
    const u=i/n,z=-half+.008+u*(len-.008)
    const flare=z<-.025?1:Math.cos(Math.min(1,(z+.025)/(half+.025))*Math.PI/2)**.75
    pts.push([wid/2*flare,z])
  }
  const heel=[]
  for (let i=1;i<b6(n);i++) {
    const a=-Math.PI/2*i/b6(n)
    heel.push([wid/2-.008+.008*Math.cos(a),-half+.008+.008*Math.sin(a)])
  }
  const right=[...heel.reverse(),...pts]
  return [...right,...right.slice(0,-1).reverse().map(([x,z])=>[-x,z])]
}
const b6=n=>Math.max(2,Math.round(n/6))
function flatIron(b,plan) {
  const m=plan.measures,[sw,sl]=m.sole,base=m.trivetY,iron=0x323330,n=b.detail(36,20,10)
  const sole=ironOutline(n,sl,sw).map(([x,z])=>[x,-z])
  // Trivet: open cast plate on three legs, with a handling tab at the heel.
  const tri=ironOutline(b.detail(24,14,8),.17,.105).map(([x,z])=>[x,-z])
  b.plate('trivet.plate','steel',[...tri],.006,{at:[0,base-.0035,0],rot:[-Math.PI/2,0,0],bevel:.0004,color:0x2b2c29,
    holes:[circle(.014,b.detail(18,10,6),0,-.02),circle(.011,b.detail(14,8,6),0,.01),circle(.009,b.detail(14,8,6),-.026,.035),
      circle(.009,b.detail(14,8,6),.026,.035)],wear:.3,dirt:.4})
  b.plate('trivet.tab','steel',[[-.012,.085],[.012,.085],[.009,.108],[-.009,.108]],.005,
    {at:[0,base-.0035,0],rot:[-Math.PI/2,0,0],holes:[circle(.0045,b.detail(12,8,6),0,.098)],color:0x2b2c29,bevel:.0004})
  for (const [i,[x,z]] of [[0,[0,.072]],[1,[-.036,-.058]],[2,[.036,-.058]]]) {
    b.lathe('trivet.leg.'+i,'steel',[[0,0],[.0058,0],[.006,.002],[.0042,base-.006],[0,base-.006]],
      {at:[x,0,z],n:b.detail(12,8,6),color:0x2b2c29,dirt:.5})
  }
  // Body: one tapered casting, polished on the sole, rust at the edges.
  const d=m.body
  b.plate('iron.body','steel',sole,d,{at:[0,base+d/2+.0005,0],rot:[-Math.PI/2,0,0],bevel:.0025,color:iron,
    // Clamp the height fraction: unbevelled LODs put the sole a float32 ulp
    // below -d/2, and a negative base under a fractional power is NaN.
    warp:(u,v,w)=>{const t=Math.min(1,Math.max(0,(w+d/2)/d)),k=1-.2*t**1.6;return [u*k,v*k+.006*t,w]},
    wear:(x,y,z,ny)=>ny<-.5?.95:ny>.5?.3:.55,dirt:(x,y,z,ny)=>ny<-.5?.05:.35})
  // Cast posts, riveted grip rod and the turned beech grip.
  const g=m.gripY
  b.tube('post.front','steel',[[0,base+d-.004,.04],[0,base+d+.018,.041],[0,g-.008,.038],[0,g,.034]],.0058,
    {color:iron,steps:b.detail(12,8,4),sides:b.detail(10,8,6),wear:.4})
  b.tube('post.rear','steel',[[0,base+d-.004,-.05],[0,base+d+.02,-.054],[0,g-.008,-.05],[0,g,-.046]],.0058,
    {color:iron,steps:b.detail(12,8,4),sides:b.detail(10,8,6),wear:.4})
  b.rod('grip.rod','steel',[0,g,-.05],[0,g,.038],.0035,{color:0x6e6f68})
  for (const z of [-.05,.038]) b.ball('grip.rivet.'+z,'steel',[0,g,z],.0052,{color:0x4b4c47,n:b.detail(10,8,6)})
  b.lathe('grip','wood',[[.0036,-.043],[.0095,-.043],[.0118,-.036],[.0128,-.012],[.0124,.006],[.0128,.022],[.0112,.033],[.0036,.033]],
    {at:[0,g,0],axis:[0,0,1],n:b.detail(20,12,8),color:tone(plan,'grip',0x5d3d25),wear:.95,dirt:.25})
}

// Double-sided sleeve board: a padded cantilever on one shaped heel post.
function boardOutline(n,len,heel,nose) {
  const pts=[],half=len/2
  for (let i=0;i<=n;i++) {
    const a=-Math.PI/2+Math.PI*i/n
    pts.push([-half+nose/2-nose/2*Math.cos(a),nose/2*Math.sin(a)])
  }
  for (let i=0;i<=n/2;i++) {
    const a=Math.PI/2-Math.PI/2*i/(n/2)
    pts.push([half-.012+.012*Math.cos(a),heel/2-.012+.012*Math.sin(a)])
  }
  // Mirror the heel corner; the straight lower side closes back to the nose.
  return [...pts,...pts.slice(n+1).reverse().map(([x,z])=>[x,-z])]
}
function sleeveBoard(b,plan) {
  const m=plan.measures,[bl,bw]=m.base,beech=tone(plan,'beech',0xc49563),H=m.height
  const boardY=H-.028,padY=H-.012
  for (const s of signs) for (const e of signs) {
    b.rod('felt.'+s+'.'+e,'cloth',[s*(bl/2-.03),0,e*(bw/2-.03)],[s*(bl/2-.03),.0042,e*(bw/2-.03)],.011,{color:0x4b4a45,n:b.detail(14,10,6),dirt:.4})
  }
  b.box('base','wood',[0,.0132,0],[bl,.018,bw],{color:beech,radius:.004,wear:(x,y,z,ny)=>ny>.5?.35:.5,dirt:.15})
  for (const z of signs) screwHead(b,'base.screw.'+z,'steel',[m.heelX,.0038,z*.016],[0,-1,0],.004)
  b.plate('heel.post','wood',[[m.heelX-.035,.0222],[m.heelX+.035,.0222],[m.heelX+.035,boardY-.008],[m.heelX-.05,boardY-.008],
    [m.heelX-.042,boardY-.022],[m.heelX-.03,.07],[m.heelX-.04,.04]],.056,{color:tone(plan,'post',0xb98a58),wear:.55,dirt:.15})
  const n=b.detail(16,10,6),outline=boardOutline(n,m.length,m.heel,m.nose)
  b.plate('board','wood',outline.map(([x,z])=>[x,-z]),.016,{at:[0,boardY,0],rot:[-Math.PI/2,0,0],color:beech,bevel:.0012})
  // Felt pad under a drill cover that wraps the edge and laces underneath.
  const padOutline=boardOutline(n,m.length+.004,m.heel+.004,m.nose+.004)
  b.plate('pad','cloth',padOutline.map(([x,z])=>[x,-z]),.014,{at:[0,padY,0],rot:[-Math.PI/2,0,0],bevel:.0035,
    color:0xe2d9c4,warp:(u,v,w)=>[u,v,w+(w>0?.0025*(1-Math.min(1,Math.abs(v)/(m.heel*.5))**2):0)],
    wear:(x,y,z,ny)=>ny>.5?.5:.2,dirt:(x,y,z,ny)=>ny>.5&&x<-.1?.45:.15})
  const hem=padOutline.map(([x,z])=>[x*.985,boardY-.009,z*.9])
  b.tube('cover.hem','cloth',hem,.0032,{closed:true,steps:b.detail(64,36,18),sides:b.detail(6,5,4),color:0xd3c9b3,dirt:.3})
  if (!b.far) {
    const lace=[],k=9
    for (let i=0;i<=k;i++) {
      const x=-m.length/2+.04+(m.length-.12)*i/k,half=(m.nose+(m.heel-m.nose)*i/k)*.42
      lace.push([x,boardY-.012,(i%2?1:-1)*half])
    }
    b.tube('cover.lace','cloth',lace,.0014,{steps:b.detail(36,20,10),sides:4,color:0x8b8170})
  }
}

// Wooden ironing board on a scissor stand. Frame A pivots under the square
// end, frame B rides a flanged rail, both cross on one bolt at mid-length.
function ironingBoard(b,plan) {
  const m=plan.measures,k=scissor(m,0),top=k.top,[tl,tw]=m.top,[outer,inner]=m.frames
  const under=top+.016,nose=m.nose,end=nose+tl,beech=tone(plan,'board',0xc9a06b),legWood=tone(plan,'legs',0xb88d5a)
  const hw=x=>x>-.1?tw/2:tw/2*Math.max(0,1-((-.1-x)/(-.1-nose))**2.2)**.5
  const outline=(grow)=>{
    const n=b.detail(28,16,8),side=[]
    for (let i=0;i<=n;i++) { const x=nose+(-.1-nose)*(1-Math.cos(Math.PI/2*i/n));side.push([x,hw(x)+grow]) }
    side.push([end-.02,tw/2+grow],[end+grow,tw/2-.02+grow*.5])
    const lower=side.slice().reverse().map(([x,z])=>[x,-z])
    return [[nose-grow,0],...side.slice(1),...lower.slice(0,-1)]
  }
  b.rig='board'
  b.plate('board','wood',outline(0).map(([x,z])=>[x,-z]),.016,{at:[0,under+.008,0],rot:[-Math.PI/2,0,0],color:beech,bevel:.0012,
    wear:.3,dirt:(x,y,z,ny)=>ny<0?.3:.1})
  b.plate('pad','cloth',outline(.004).map(([x,z])=>[x,-z]),.012,{at:[0,under+.022,0],rot:[-Math.PI/2,0,0],bevel:.004,
    color:0xe4ddcc,wear:(x,y,z,ny)=>ny>.5&&x>-.3&&x<.3?.6:.2,dirt:(x,y,z,ny)=>ny>.5&&Math.abs(z)<.1?.35:.15})
  // Scorch where the iron is set down by habit, just ahead of the rest.
  if (!b.far) b.plate('pad.scorch','cloth',circle(.03,b.detail(18,10,6)).map(([x,z])=>[x*1.6+.42,z]),.0006,
    {at:[0,under+.0285,0],rot:[-Math.PI/2,0,0],color:0xb59a6c,bevel:0})
  const hem=outline(-.006).map(([x,z])=>[x,under-.003,z])
  b.tube('cover.hem','cloth',hem,.003,{closed:true,steps:b.detail(96,48,20),sides:b.detail(6,5,4),color:0xd3c9b3,dirt:.25})
  if (!b.far) {
    const lace=[],n=16
    for (let i=0;i<=n;i++) { const x=nose+.07+(end-.12-nose)*i/n;lace.push([x,under-.005,(i%2?1:-1)*(hw(x)-.012)]) }
    b.tube('cover.lace','cloth',lace,.0013,{steps:b.detail(64,32,16),sides:4,color:0x8b8170})
  }
  b.box('cleat.nose','wood',[nose+.2,under-.008,0],[.04,.016,hw(nose+.2)*2-.03],{color:legWood,radius:.003})
  // Pivot brackets and rod for frame A, just outside its stiles. The screw
  // tabs turn outwards so the rounded leg heads clear them through the fold.
  for (const s of signs) {
    b.box('bracket.'+s,'steel',[m.pivotX,(top-.014+under)/2,s*(outer/2+.016)],[.044,under-top+.014,.004],{color:0x55574f,radius:.001})
    b.box('bracket.tab.'+s,'steel',[m.pivotX,under-.0015,s*(outer/2+.023)],[.044,.003,.012],{color:0x55574f,radius:.0008})
    for (const x of [-.014,.014]) screwHead(b,'bracket.screw.'+s+'.'+x,'steel',[m.pivotX+x,under-.003,s*(outer/2+.024)],[0,-1,0],.0026)
  }
  b.rod('pivot.rod','steel',[m.pivotX,top,-outer/2-.022],[m.pivotX,top,outer/2+.022],.0055,{color:0x66675f})
  // Flanged rails: frame B's cross rod rolls under the flange, notched at four heights.
  const r0=nose+.04,r1=-.2
  for (const s of signs) {
    b.box('rail.web.'+s,'steel',[(r0+r1)/2,(top+.0075+under)/2,s*.1],[r1-r0,under-top-.0075,.003],{color:0x5d5f58,radius:.0008})
    b.box('rail.flange.'+s,'steel',[(r0+r1)/2,top+.0085,s*.1],[r1-r0,.002,.024],{color:0x5d5f58,radius:.0006})
    if (!b.far) for (const a of [m.open,.8,.72,.64]) {
      const x=m.pivotX-m.leg*Math.cos(a)
      // Pressed dimples above the flange mark the four working heights.
      b.box('rail.notch.'+s+'.'+a,'steel',[x,top+.0102,s*.1],[.012,.0015,.016],{color:0x4a4c46,radius:0})
    }
  }
  // Heel rest: asbestos-cement plate on a bent wire frame.
  b.box('rest.plate','clay',[end+.07,under+.012,0],[.13,.006,.17],{color:0x9a9a92,radius:.003,dirt:.5,wear:.4})
  b.tube('rest.wire','steel',bend([[end-.05,under-.002,-.07],[end+.14,under+.008,-.07],[end+.14,under+.008,.07],[end-.05,under-.002,.07]],.02,3),.003,
    {color:0x66675f,steps:b.detail(36,20,10),sides:b.detail(8,6,4)})

  // Legs: rectangular beech members, rubber ball feet, rungs and cross bolt.
  const legFrame=(rig,id,from,to,half,rungAt)=>{
    b.rig=rig
    // Members stop at the pivot centre with a rounded head of 15 mm radius,
    // which stays below the board underside at every fold angle.
    const d=[to[0]-from[0],to[1]-from[1]],len=Math.hypot(...d),ang=Math.atan2(d[1],d[0]),u=[d[0]/len,d[1]/len]
    const ext=len-.006,c=[from[0]+u[0]*(.006+ext/2),from[1]+u[1]*(.006+ext/2)]
    for (const s of signs) {
      b.box(id+'.leg.'+s,'wood',[c[0],c[1],s*half],[ext,.03,.022],{rot:[0,0,ang],color:legWood,radius:.004,
        wear:(x,y)=>y>.6?.45:.3,dirt:(x,y)=>y<.12?.7:.15})
      b.rod(id+'.head.'+s,'wood',[to[0],to[1],s*half-.011],[to[0],to[1],s*half+.011],.015,{color:legWood,n:b.detail(16,10,8),wear:.4})
      b.ball(id+'.foot.'+s,'rubber',[from[0],from[1],s*half],[.016,.016,.014],{color:0x2c2b28,n:b.detail(14,10,8),dirt:.6})
    }
    const p=[from[0]+d[0]/len*rungAt,from[1]+d[1]/len*rungAt]
    b.rod(id+'.rung','wood',[p[0],p[1],-half],[p[0],p[1],half],.009,{color:legWood,n:b.detail(12,8,6),wear:.5})
  }
  const footA=[m.pivotX-k.reach,m.foot],footB=[m.pivotX,m.foot]
  legFrame('legA','a',footA,[m.pivotX,top],outer/2,.16)
  legFrame('legB','b',footB,[m.pivotX-k.reach,top],inner/2,.12)
  b.rig='legB'
  b.rod('b.rider','steel',[m.pivotX-k.reach,top,-inner/2-.018],[m.pivotX-k.reach,top,inner/2+.018],.0065,{color:0x66675f})
  for (const s of signs) b.ring('b.washer.'+s,'steel',[m.pivotX-k.reach,top,s*(inner/2+.014)],.0085,.0015,{axis:[0,0,1],n:b.detail(14,8,6),sides:4})
  b.rig='legA'
  const mid=[m.pivotX-k.reach/2,m.foot+m.leg*Math.sin(m.open)/2]
  b.rod('cross.bolt','steel',[mid[0],mid[1],-outer/2-.02],[mid[0],mid[1],outer/2+.02],.004,{color:0x66675f})
  for (const s of signs) {
    b.lathe('cross.nut.'+s,'steel',[[.004,-.004],[.009,-.004],[.009,.004],[.004,.004],[.004,-.004]],{at:[mid[0],mid[1],s*(outer/2+.0155)],axis:[0,0,1],n:6,color:0x55574f})
  }
  b.rig='fixed'
}

// Enamel soap dish with a perforated zinc grid and a worn bar of curd soap.
function soapDish(b,plan) {
  const m=plan.measures,[rA,rC]=m.rim,[bA,bC]=m.base,d=m.depth,enamel=0xe9e4d6
  shell(b,'dish','enamel',[[0,0,.004],[bA-.006,bC-.006,.004],[bA-.003,bC-.003,0],[bA,bC,0],[bA+.006,bC+.006,.006],
    [rA-.01,rC-.01,d-.006],[rA-.002,rC-.002,d-.0012],[rA,rC,d],[rA-.0025,rC-.0025,d-.0004],[rA-.0115,rC-.0115,d-.0065],
    [bA+.0045,bC+.0045,.0075],[bA-.002,bC-.002,.006],[0,0,.006]],{n:b.detail(48,28,14),color:enamel,wear:(x,y)=>y>d-.003||y<.002?.7:.25,
    dirt:(x,y,z,ny)=>y<.012&&ny>0?.55:.12})
  loop(b,'dish.lip','steel',rA-.0008,rC-.0008,d-.0006,.0012,{color:0x3b4a52,points:40,wear:.6})
  b.plate('grid','zinc',ring(bA-.006,bC-.004,0,b.detail(40,24,12)).map(([x,,z])=>[x,-z]),.0015,{at:[0,m.insert-.00075,0],rot:[-Math.PI/2,0,0],
    holes:Array.from({length:7},(_,i)=>slot(.04-Math.abs(i-3)*.007,.0035,0,(i-3)*.0075,b.detail(4,3,2))),color:0xa8aaa2,bevel:.0002,dirt:.6})
  for (const s of signs) for (const e of signs) b.ball('grid.dimple.'+s+'.'+e,'zinc',[s*.03,.0077,e*.017],[.003,.0018,.003],{color:0xa0a29a,n:8})
  b.box('soap','clay',[0,m.insert+m.soap[1]/2,0],m.soap,{radius:.009,color:0xd6c992,wear:.5,dirt:(x,y,z,ny)=>ny<0?.6:.15})
  if (!b.far) {
    for (let i=0;i<b.detail(6,3,0);i++) {
      const a=tau*(i+sample(plan.seed,'chip',i)*.4)/6,x=(rA-.001)*Math.cos(a),z=(rC-.001)*Math.sin(a)
      b.ball('chip.'+i,'steel',[x,d-.0015,z],[.0022,.0012,.0018],{color:0x3d3e3a,n:6})
    }
  }
}

// Rattan carpet beater: one cane bent into a pretzel, a parallel strand
// lashed at the neck and a cane-wrapped grip. Crossings weave over and under.
function resample(points,n) {
  const acc=[0]
  for (let i=1;i<points.length;i++) acc.push(acc[i-1]+Math.hypot(points[i][0]-points[i-1][0],points[i][1]-points[i-1][1]))
  const total=acc.at(-1),out=[]
  for (let i=0,j=0;i<n;i++) {
    const s=total*i/(n-1)
    while (j<acc.length-2&&acc[j+1]<s) j++
    const t=(s-acc[j])/Math.max(1e-9,acc[j+1]-acc[j])
    out.push([points[j][0]+(points[j+1][0]-points[j][0])*t,points[j][1]+(points[j+1][1]-points[j][1])*t,i/(n-1)])
  }
  return out
}
function carpetBeater(b,plan) {
  const m=plan.measures,r=m.cane,gR=m.gripRadius,[g0,g1]=m.grip,cane=tone(plan,'cane',0xd6b57a)
  const P=[[-.0055,g1],[-.0055,g0],[-.0055,.07],[-.018,.012],[-.055,-.035],[-.1,-.05],[-.128,-.09],[-.125,-.14],[-.095,-.172],
    [-.05,-.17],[0,-.2],[.05,-.23],[.08,-.27],[.085,-.32],[.055,-.362],[0,m.apex],[-.055,-.362],[-.085,-.32],[-.08,-.27],[-.05,-.23],
    [0,-.2],[.05,-.17],[.095,-.172],[.125,-.14],[.128,-.09],[.1,-.05],[.055,-.035],[.018,.012],[.0055,.07],[.0055,g0],[.0055,g1]]
  // The spline passes through every bending point, so the apex, lobes and
  // grip ends sit exactly where the plan places its contacts.
  const smooth=new CatmullRomCurve3(P.map(([x,z])=>new Vector3(x,0,z)),false,'centripetal').getSpacedPoints(600).map(v=>[v.x,v.z])
  // Path data stay dense (about 2.5 mm) at every level so the tube spline
  // cannot sag between samples. LOD only changes the number of tube rings.
  const main=resample(smooth,700)
  // The reinforcing strand runs alongside the head only, offset to one side.
  const head=main.filter(p=>p[1]<-.004),strand=head.map((p,i)=>{
    const a=head[Math.max(0,i-1)],c=head[Math.min(head.length-1,i+1)],tx=c[0]-a[0],tz=c[1]-a[1],l=Math.hypot(tx,tz)
    return [p[0]+tz/l*.0095,p[1]-tx/l*.0095,p[2]]
  })
  const curves=[main,strand],full=.5*r,thr=4.5*r
  const base=z=>{const t=Math.min(1,Math.max(0,(z-.02)/.14));return r+(gR-r)*t*t*(3-2*t)}
  // Crossings exist only in the head. The second pass rides over the first:
  // full lift of one cane diameter over the crossing, easing out on a cos²
  // ramp that has zero slope at both ends, so the cane settles back onto
  // the floor without the spline undershooting. Points at a similar curve
  // parameter are neighbours or the parallel strand, never a crossing.
  const lifted=curves.map(curve=>curve.map(([x,z,f])=>{
    if (z>-.004) return [x,base(z),z]
    let lift=0
    if (f>=.5) for (const other of curves) for (const [qx,qz,qf] of other) {
      if (qf>=.5||f-qf<.12||Math.abs(qx-x)>thr||Math.abs(qz-z)>thr) continue
      const t=(Math.hypot(qx-x,qz-z)-full)/(thr-full)
      if (t<1) lift=Math.max(lift,2*r*(t<=0?1:Math.cos(Math.PI/2*t)**2))
    }
    return [x,base(z)+lift,z]
  }))
  // Eight sides at every level keep a vertex within 0.35 mm of the floor.
  const rings=b.detail(520,160,90)
  b.tube('cane.main','wood',lifted[0],r,{color:cane,steps:rings,sides:8,
    wear:(x,y,z,ny)=>ny>.5?.55:.3,dirt:.2})
  b.tube('cane.strand','wood',lifted[1].map(([x,y,z])=>[x,y-.08*r,z]),r*.92,{color:tone(plan,'strand',cane,.06),
    steps:Math.round(rings*lifted[1].length/lifted[0].length),sides:8,wear:.35,dirt:.2})
  // Lashings bind the strand ends to the cane just inside the neck.
  for (const [id,p] of [['lash.left',lifted[1][0]],['lash.right',lifted[1].at(-1)]]) {
    const sx=Math.sign(p[0])
    for (let k=0;k<3;k++) b.tube(id+'.'+k,'wood',[[p[0]+sx*.016,.0016,p[2]+.004+k*.004],[p[0],r*2+.0016,p[2]+.004+k*.004],
      [p[0]-sx*.016,.0016,p[2]+.004+k*.004]],.0016,{color:0xb18a52,steps:b.detail(8,6,4),sides:4})
  }
  // Grip: packed core, spiral cane wrap and a binding where the canes enter.
  const mid=(g0+g1)/2
  b.lathe('grip.core','wood',[[0,-(g1-g0)/2],[gR-.004,-(g1-g0)/2],[gR-.0038,(g1-g0)/2],[0,(g1-g0)/2]],
    {at:[0,gR,mid],axis:[0,0,1],n:b.detail(16,10,6),color:0x9b7647})
  thread(b,'grip.wrap','wood',[0,gR,g0],[0,0,1],g1-g0,gR-.0021,.0058,{wire:.0021,color:tone(plan,'wrap',0xbf9256),wear:.9,dirt:.35})
  for (const z of [.125,.135,.145]) b.ring('neck.bind.'+z,'wood',[0,base(z),z],.0105,.0017,{axis:[0,0,1],n:b.detail(18,10,6),sides:4,color:0xb18a52})
  b.ring('eye','cloth',[0,gR,g1+.012],.0095,.0025,{axis:[1,0,0],n:b.detail(18,10,6),sides:b.detail(6,4,4),color:0x5a3b24,wear:.6})
}

// Clothes brush lying on its bristles: tufts in a beech stock under a veneer back.
function clothBrush(b,plan) {
  const m=plan.measures,[w,l]=m.back,bh=m.bristle,beech=tone(plan,'beech',0xb8834d)
  const outline=(g)=>ring(w/2+g,l/2+g,0,b.detail(48,28,14),4).map(([x,,z])=>[x*(1-.1*Math.cos(Math.PI*z/l)**2),-z])
  b.plate('stock','wood',outline(0),m.stock,{at:[0,bh+m.stock/2,0],rot:[-Math.PI/2,0,0],bevel:.0015,color:beech,
    wear:(x,y,z,ny)=>ny<0?.1:.4,dirt:(x,y,z,ny)=>ny<0?.4:.1})
  b.plate('veneer','wood',outline(-.0015),.004,{at:[0,bh+m.stock+.002,0],rot:[-Math.PI/2,0,0],bevel:.0012,
    color:tone(plan,'veneer',0x6e4426),wear:(x,y,z)=>.9-Math.abs(z)*6,dirt:.1})
  const [cols,rows]=m.tufts,sx=.0115,sz=(l-.03)/(rows-1)
  for (let i=0;i<cols;i++) for (let j=0;j<rows;j++) {
    // Tips are level so the brush stands on all four corners; use shows as
    // lint grey in the leading rows rather than as a rocking stance.
    const x=(i-(cols-1)/2)*sx,z=(j-(rows-1)/2)*sz
    b.rod('tuft.'+i+'.'+j,'cloth',[x,0,z],[x,bh+.003,z],.0042,{end:.003,n:b.detail(8,6,4),
      color:j<3?0x5b544b:(i+j)%5?0x2f2822:0x4a4036,wear:.3,dirt:j<3?.55:.25})
  }
  b.ring('loop','cloth',[0,bh+m.stock*.5,-l/2-.006],.008,.002,{axis:[1,0,0],n:b.detail(16,10,6),sides:4,color:0x5a3b24})
}

// Wood-fired wash boiler: riveted jacket over a firebrick hearth and a 60 L
// copper kettle, hinged lid, firing door with draught disc, drain tap and flue.
function washBoiler(b,plan) {
  const m=plan.measures,r=m.radius,h=m.height,paint=paintOf(plan),cast=0x2e2f2c,copper=0xb4703f
  const [dw,dh]=m.door,dy=m.doorY,gap=Math.asin(dw/2/r),soot=(x,y,z)=>z>.2&&y<.34?.8:y>h-.05?.4:.15
  const band=(y0,y1)=>[[r-.0012,y0],[r,y0],[r,y1],[r-.0012,y1],[r-.0012,y0]]
  b.rig='fixed'
  b.lathe('jacket.lower','paint',band(m.feet,dy-dh/2-.01).map(([x,y])=>[x,y]),{color:paint,wear:.35,dirt:.5})
  const open=new LatheGeometry(band(dy-dh/2-.01,dy+dh/2+.01).map(p=>new Vector2(...p)),b.detail(56,32,14),gap,tau-2*gap)
  b.add('jacket.firing','paint',open,{color:paint,wear:.4,dirt:soot})
  b.lathe('jacket.upper','paint',band(dy+dh/2+.01,h),{color:paint,wear:(x,y)=>y>h-.04?.6:.3,dirt:soot})
  b.ring('jacket.roll','steel',[0,h,0],r+.001,.006,{color:0x4b4d48,wear:.6})
  b.ring('jacket.foot.ring','steel',[0,m.feet+.004,0],r+.001,.006,{color:0x3d3f3b,dirt:.6})
  b.lathe('ash.floor','steel',[[0,m.feet+.002],[r-.002,m.feet+.002],[r-.002,m.feet+.006],[0,m.feet+.006]],{color:0x3a3b38,dirt:.9,n:b.detail(32,20,10)})
  // Seam at the back: a rivet line, or a bead on welded stock.
  if (plan.style.construction==='riveted') {
    if (!b.far) for (let i=0;i<14;i++) screwHead(b,'seam.rivet.'+i,'steel',[0,m.feet+.03+i*.05,-r-.001],[0,0,-1],.0035,{slotted:false,color:0x4b4d48})
  } else b.rod('seam.weld','steel',[0,m.feet+.01,-r-.0008],[0,h-.01,-r-.0008],.0022,{color:0x4b4d48,n:6})
  for (const [i,a] of [[0,Math.PI/6],[1,5*Math.PI/6],[2,3*Math.PI/2]]) {
    const x=r*.86*Math.cos(a),z=r*.86*Math.sin(a)
    b.lathe('foot.'+i,'steel',[[0,0],[.022,0],[.024,.004],[.019,.03],[.026,m.feet],[.03,m.feet+.012],[0,m.feet+.012]],
      {at:[x,0,z],n:b.detail(16,10,6),color:cast,dirt:.7})
  }
  // Hearth: firebrick lining, grate and the cast mouth around the opening.
  b.lathe('hearth.lining','clay',[[r-.03,.34],[r-.03,m.feet+.006]],{color:0x8f5a3f,dirt:.9,n:b.detail(40,24,12)})
  for (let i=-4;i<=4;i++) b.rod('grate.'+i,'steel',[i*.028,.125,-.2],[i*.028,.125,.2],.0055,{color:0x262624,n:b.detail(8,6,4),dirt:1})
  b.rod('grate.bearer.front','steel',[-.15,.115,.18],[.15,.115,.18],.006,{color:0x262624})
  b.rod('grate.bearer.back','steel',[-.15,.115,-.18],[.15,.115,-.18],.006,{color:0x262624})
  const fz=.282
  b.plate('door.frame','steel',[[-dw/2-.04,dy-dh/2-.04],[dw/2+.04,dy-dh/2-.04],[dw/2+.04,dy+dh/2+.04],[-dw/2-.04,dy+dh/2+.04]],.01,
    {at:[0,0,fz],holes:[[[-dw/2,dy-dh/2],[dw/2,dy-dh/2],[dw/2,dy+dh/2],[-dw/2,dy+dh/2]]],color:cast,bevel:.0015,dirt:.7,wear:.4})
  const cheek=r-Math.sqrt(r*r-(dw/2+.04)**2)
  for (const s of signs) {
    b.box('frame.cheek.'+s,'steel',[s*(dw/2+.035),dy,fz-.005-cheek/2-.004],[.01,dh+.08,cheek+.008],{color:cast,radius:.001})
    b.box('mouth.side.'+s,'steel',[s*(dw/2+.002),dy,(fz+r-.03)/2-.004],[.004,dh,fz-r+.03],{color:0x262624,radius:0,dirt:1})
    b.box('mouth.'+(s>0?'top':'sill'),'steel',[0,dy+s*(dh/2+.002),(fz+r-.03)/2-.004],[dw,.004,fz-r+.03],{color:0x262624,radius:0,dirt:1})
  }
  for (const s of signs) b.box('frame.cap.'+s,'steel',[0,dy+s*(dh/2+.035),fz-.005-cheek/2-.004],[dw+.08,.01,cheek+.008],{color:cast,radius:.001})
  // Fixed hinge knuckles on the frame, left of the opening.
  const hx=-dw/2-.015,hz=r+.017
  for (const s of signs) {
    b.rod('door.pin.'+s,'steel',[hx,dy+s*.045-.012,hz],[hx,dy+s*.045+.012,hz],.005,{color:cast})
    b.box('door.lug.'+s,'steel',[hx+.006,dy+s*.045,fz+.007],[.014,.024,.008],{color:cast,radius:.001})
  }
  // Kettle: copper shell with a flange on the rolled rim, open to the lid.
  b.lathe('kettle','brass',[[0,.36],[.2,.36],[.235,.375],[.245,.42],[.245,.795],[.287,.8035],[.287,.8075],[.2425,.7995],
    [.2425,.42],[.2325,.3775],[.2,.3625],[0,.3625]],{color:copper,n:b.detail(56,32,14),wear:(x,y)=>y>.79?.7:.3,
    dirt:(x,y,z,ny)=>y<.5&&ny>0?.7:y<.6?.4:.15})
  // Drain tap through the jacket at the kettle floor.
  // The tap pipe is sweated into the kettle wall and passes the jacket.
  b.lathe('tap.body','brass',[[0,0],[.009,0],[.009,.04],[.012,.045],[.011,.06],[.009,.07],[0,.07]],
    {at:[.07,.4,.236],axis:[0,0,1],n:b.detail(14,10,6),color:0xb08d4f,wear:.6})
  b.rod('tap.spout','brass',[.07,.4,.3],[.07,.352,r+.034],.0065,{color:0xb08d4f,n:b.detail(12,8,6),dirt:.4})
  b.rod('tap.key','brass',[.07,.4,.29],[.07,.43,.29],.004,{color:0xa07f45})
  b.rod('tap.tee','brass',[.055,.432,.29],[.085,.432,.29],.0045,{color:0xa07f45,wear:.8})
  // Flue spigot and side handles.
  b.lathe('flue','steel',[[m.flue[1],0],[m.flue[1],.135],[m.flue[1]-.004,.135],[m.flue[1]-.004,0]],
    {at:[0,m.flue[0],-r+.01],axis:[0,0,-1],n:b.detail(28,18,10),color:0x3a3b37,dirt:.8})
  b.ring('flue.collar','steel',[0,m.flue[0],-r-.004],m.flue[1]+.004,.005,{axis:[0,0,1],color:cast})
  for (const s of signs) {
    const path=bend([[s*r,.6,-.05],[s*(r+.045),.6,-.04],[s*(r+.045),.64,-.03],[s*(r+.045),.64,.03],[s*(r+.045),.6,.04],[s*r,.6,.05]],.012,3)
    b.tube('handle.'+s,'steel',path,.0065,{color:0x45473f,steps:b.detail(36,20,10),sides:b.detail(8,6,4),wear:.7})
  }
  // Lid hinge lugs behind the rim; the pin is the lid axis.
  const lz=-r-.022,ly=h+.012
  for (const x of [-.08,.08]) b.box('lid.lug.fixed.'+x,'steel',[x,ly-.012,lz+.018],[.016,.026,.032],{color:cast,radius:.001})
  b.rod('lid.pin','steel',[-.1,ly,lz],[.1,ly,lz],.0035,{color:0x5d5f58})

  b.rig='lid'
  // Profile runs out along the underside first so the domed top faces up.
  b.lathe('lid.dome','zinc',[[0,.856],[.1,.851],[.2,.831],[.268,.812],[.289,.8075],[.293,.8025],[.296,.8025],[.292,.8085],
    [.27,.815],[.2,.835],[.1,.855],[0,.86]],{color:0xaeb0a7,n:b.detail(56,32,14),wear:(x,y)=>y>.85?.6:.3,dirt:.3})
  for (const x of [-.04,.04]) b.box('lid.lug.'+x,'steel',[x,ly,lz+.008],[.014,.012,.03],{color:cast,radius:.001})
  b.ring('lid.pin.eye','steel',[0,ly,lz],.006,.0025,{axis:[1,0,0],color:cast,n:b.detail(12,8,6),sides:4})
  for (const s of signs) b.tube('lid.stirrup.'+s,'steel',[[s*.05,.857,0],[s*.05,.875,0],[s*.045,.885,0]],.003,{color:0x5d5f58,steps:6,sides:b.detail(6,4,4)})
  b.lathe('lid.grip','wood',[[0,-.048],[.009,-.048],[.012,-.04],[.012,.04],[.009,.048],[0,.048]],{at:[0,.885,0],axis:[1,0,0],
    n:b.detail(16,10,6),color:tone(plan,'lid',0x5d3d25),wear:.9})

  b.rig='door'
  b.box('door.plate','steel',[0,dy,fz+.015],[dw+.024,dh+.024,.01],{color:cast,radius:.003,wear:.35,dirt:.7})
  b.lathe('door.draught','steel',[[0,0],[.032,0],[.033,.003],[0,.004]],{at:[0,dy+.012,fz+.02],axis:[0,0,1],n:b.detail(24,14,8),color:0x3d3e3a,wear:.5})
  if (!b.far) for (let i=0;i<4;i++) {
    const a=i*tau/4+.4
    b.rod('door.vane.'+i,'steel',[.006*Math.cos(a),dy+.012+.006*Math.sin(a),fz+.0245],[.026*Math.cos(a),dy+.012+.026*Math.sin(a),fz+.0245],.003,{color:0x1f1f1d,n:4})
  }
  for (const s of signs) {
    b.lathe('door.knuckle.'+s,'steel',[[0,-.012],[.0065,-.012],[.0065,.012],[0,.012]],{at:[hx,dy+s*.045+s*.025,hz],n:b.detail(10,8,6),color:cast})
    b.box('door.strap.'+s,'steel',[hx+.04,dy+s*.07,fz+.0215],[.08,.012,.003],{color:cast,radius:.001})
  }
  b.rod('door.latch.boss','steel',[dw/2-.02,dy,fz+.02],[dw/2-.02,dy,fz+.032],.006,{color:cast})
  b.rod('door.latch.lever','steel',[dw/2-.02,dy+.004,fz+.032],[dw/2-.02,dy-.045,fz+.036],.004,{color:0x4b4d48})
  b.lathe('door.latch.grip','wood',[[0,0],[.007,0],[.0085,.015],[.006,.03],[0,.03]],{at:[dw/2-.02,dy-.043,fz+.036],axis:[0,-1,0],
    n:b.detail(12,8,6),color:0x5d3d25,wear:.9})
  b.rig='fixed'
}

const emitters={washBoard,laundryTub,wringer,clothesPeg,pegBasket,wickerHamper,collapsibleAirer,flatIron,sleeveBoard,
  ironingBoard,soapDish,carpetBeater,clothBrush,washBoiler}
export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown laundry object '+plan.kind)
  b.rig='fixed'
  make(b,plan)
  b.rig='fixed'
}
