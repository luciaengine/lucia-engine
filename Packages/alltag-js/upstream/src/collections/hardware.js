import { paintOf, signs } from '../geometry.js'
import { add, mul } from '../math.js'
import { sweep, dome, helix, clip, bump, smooth } from './hardware-parts.js'

const tau=Math.PI*2
const forged=0x3a3c38,bright=0xb3b5ac,ash=0xc9a36c,beech=0xc59c68,pin=0x7b7d75

// Black forged stock keeps its scale in the hollows. Ground faces are bright.
const black=(o={})=>({color:forged,wear:.24,dirt:.3,...o})
const ground=(o={})=>({color:bright,wear:.7,dirt:.06,...o})

// Timber haft from [z, half width, half thickness] rows. The eye end stands
// proud of the head. Sweat darkens the grip and the bench marks the butt.
function haft(b,m,rows,o={}) {
  const end=m.length
  sweep(b,'haft.wood','wood',rows.map(([z,a,h])=>[0,z,a,h,o.radius]),{dir:[0,1],round:!o.radius,grain:true,color:o.color??ash,
    wear:(x,y,z)=>clip(.1+.72*bump(z,m.grip,.055)+.2*smooth(end-.02,end,z)),
    dirt:(x,y,z)=>clip(.1+.46*bump(z,m.depth[1]+.012,.02)+.3*bump(z,m.grip,.07)+.3*smooth(end-.012,end,z))})
}
// Steel wedge driven across the end grain, half a millimetre proud.
function wedge(b,m,size,turn) {
  b.box('haft.wedge','steel',[0,0,size[2]/2-m.top-.0005],size,{rot:[0,0,turn],radius:.0003,color:pin,wear:.5,dirt:.2})
}
// Round poll turned about the head axis, ending in a crowned ground face.
function poll(b,neck,[fx,rf],steel) {
  const n=b.detail(32,16,8)
  b.lathe('head.poll','steel',[...neck,[rf,fx-.0034],[rf-.0017,fx-.0009],[0,fx-.0004]],{axis:[1,0,0],n,...steel})
  b.lathe('head.face','zinc',[[0,fx-.001],[rf-.0017,fx-.001],[rf-.0021,fx-.0005],[0,fx]],{axis:[1,0,0],n,...ground({wear:.86})})
}

function clawHammer(b,plan) {
  const m=plan.measures,[fx,rf]=m.face,c=m.cheek,wide=-m.restB[1]
  const steel=black({wear:(x,y,z)=>clip(.2+.6*smooth(-.05,m.peen[0],x)),dirt:(x,y,z)=>clip(.18+.4*bump(x,0,.022))})
  // Adze eye: the cheeks run down the haft for a longer bearing.
  sweep(b,'head.eye','steel',[[-.02,.004,.016,c-.001,.004],[-.012,.005,.0175,c,.004],
    [.012,.005,.0175,c,.004],[.02,.002,.0135,c-.001,.004]],{dir:[1,0],...steel})
  poll(b,[[0,.016],[.0105,.016],[.01,.026],[.0105,.036],[.0125,.046],[rf,.052]],m.face,steel)
  // Two prongs with an open nail slot, thinned to a lifting edge.
  const claw=[[-.016,0,.009,.0125,0],[-.03,-.002,.008,.0128,0],[-.046,.002,.0062,.013,.0008],
    [m.restB[0],m.restB[2],.0045,wide,.0022],[-.071,.027,.0028,.0128,.0034],[m.peen[0],m.peen[1],.0012,.0124,.0045]]
  for (const s of signs) sweep(b,'head.claw.'+s,'steel',
    claw.map(([x,z,a,out,gap])=>[x,z,a,(out-gap)/2,Math.min(.0015,a*.6),s*(out+gap)/2]),steel)
  haft(b,m,[[-m.top,m.eye[0],m.eye[1]],[.026,m.eye[0],m.eye[1]+.0005],[.06,.012,.0085],[.15,.014,.0098],
    [m.grip,.0165,.0108],[m.restC[2],m.haft[0],m.haft[1]],[m.length-.003,.015,.0095],[m.length,.01,.006]],{color:0xd0ad78})
  wedge(b,m,[.013,.0018,.003],.6)
}

function engineersHammer(b,plan) {
  const m=plan.measures,[fx,f]=m.face,c=m.cheek,px=m.peen[0]+.0022,pz=m.peen[1]
  const steel=black({wear:(x,y,z)=>clip(.2+.5*smooth(fx-.012,fx,x)+.5*smooth(-.045,px,x)),
    dirt:(x,y,z)=>clip(.18+.4*bump(x,0,.024))})
  // Square face, cheeks about the eye and a cross peen offset to the top.
  sweep(b,'head.forging','steel',[[px,pz,.0022,c-.0015,.002],[px+.006,pz,.004,c-.0008,.002],
    [-.03,-.001,.0105,c-.0002,.003],[-.018,0,f,c,.003],[.018,0,f,c,.003],[.03,0,f-.0005,c-.0005,.003],
    [.046,0,f,c,.003],[fx-.002,0,f,c,.003],[fx-.0005,0,f-.0012,c-.0012,.003]],{dir:[1,0],...steel})
  b.box('head.face','zinc',[fx-.0004,0,0],[.0008,2*f-.0028,2*f-.0028],{radius:.0003,...ground({wear:.86})})
  b.rod('head.peen','zinc',[px,.0025-c,pz],[px,c-.0025,pz],.0022,{n:b.detail(16,12,8),...ground()})
  haft(b,m,[[-m.top,m.eye[0],m.eye[1]],[c,m.eye[0],m.eye[1]],[.02,.0105,.0065],[.06,.0105,.008],[.14,.0125,.0095],
    [m.grip-.015,.015,.0108],[m.restC[2],m.haft[0],m.haft[1]],[m.length-.004,.015,.0098],[m.length,.0105,.0065]])
  // Lacquer band below the head in the shop colour.
  sweep(b,'haft.band','paint',[[0,.03,.0108,.0072],[0,.05,.0108,.0079]],{dir:[0,1],round:true,color:paintOf(plan),wear:.5,dirt:.2})
  wedge(b,m,[.011,.0016,.003],.5)
}

function woodenMallet(b,plan) {
  const m=plan.measures,[z0,z1]=m.depth,c=m.cheek,top=m.face[0]+m.rake,foot=m.face[0]-m.rake
  const struck=x=>smooth(foot-.022,foot,Math.abs(x))
  // Beech block with faces raked to the swing and a tapered through mortise.
  sweep(b,'head.block','wood',[[0,z0,top-.003,c-.003,.004],[0,z0+.003,top,c,.005],
    [0,z1-.003,foot,c,.005],[0,z1,foot-.003,c-.003,.004]],{dir:[0,1],color:beech,
    wear:(x,y,z)=>clip(.14+.72*struck(x)),dirt:(x,y,z,ny)=>clip(.1+.3*struck(x)+.22*Math.max(0,-ny))})
  // The haft widens upward, so every blow seats the head harder.
  haft(b,m,[[-m.top,m.eye[0]+.0005,m.eye[1]],[z0,m.eye[0],m.eye[1]],[z1,.0155,.0095],[.06,.015,.01],[.1,.015,.0105],
    [m.grip,.0165,.0115],[m.length-.013,m.haft[0],m.haft[1]],[m.length-.003,.015,.01],[m.length,.011,.007]],{radius:.004,color:0xb98f5c})
  b.rod('head.pin','steel',[0,.001-c,.02],[0,c+.0005,.02],.003,{n:b.detail(12,8,8),color:pin,wear:.45,dirt:.25})
}

function clubHammer(b,plan) {
  const m=plan.measures,[fx,f]=m.face,c=m.cheek,x1=fx-.0004
  const steel=black({wear:(x,y,z)=>clip(.2+.6*smooth(x1-.014,x1,Math.abs(x))),dirt:(x,y,z)=>clip(.2+.36*bump(x,0,.02))})
  sweep(b,'head.forging','steel',[[-x1,0,f-.0035,c-.0035,.006],[.005-x1,0,f,c,.006],
    [x1-.005,0,f,c,.006],[x1,0,f-.0035,c-.0035,.006]],{dir:[1,0],...steel})
  for (const s of signs) b.box('head.face.'+s,'zinc',[s*x1,0,0],[.0008,2*f-.012,2*f-.012],{radius:.002,...ground({wear:.86})})
  haft(b,m,[[-m.top,m.eye[0],m.eye[1]],[c,m.eye[0],m.eye[1]],[.03,.014,.0095],[.07,.0145,.0105],[.12,.016,.0118],
    [m.grip+.02,.0175,.0128],[m.length-.014,m.haft[0],m.haft[1]],[m.length-.004,.016,.011],[m.length,.011,.007]])
  // Dipped end in the shop colour, worn through where the palm closes.
  sweep(b,'haft.dip','paint',[[0,.172,.01751,.01294],[0,m.grip+.02,.0179,.0132],[0,m.length-.014,m.haft[0]+.0004,m.haft[1]+.0004],
    [0,m.length-.004,.0164,.0114],[0,m.length+.0004,.0114,.0074]],{dir:[0,1],round:true,color:paintOf(plan),
    wear:(x,y,z)=>clip(.35+.5*bump(z,m.length-.03,.03)),dirt:.2})
  b.ring('haft.wedge','steel',[0,0,-m.top-.0002],.0048,.0007,{axis:[0,0,1],n:b.detail(24,16,8),sides:b.detail(6,4,3),color:pin,wear:.5})
}

function tackHammer(b,plan) {
  const m=plan.measures,[fx,rf]=m.face,c=m.cheek
  const steel=black({wear:(x,y,z)=>clip(.24+.5*smooth(fx-.012,fx,x)),dirt:.24})
  sweep(b,'head.eye','steel',[[-.048,0,.004,.004,.0012],[-.03,0,.0048,.0046,.0014],[-.012,0,.0075,c,.002],
    [.012,0,.0075,c,.002],[.016,0,.0056,.0052,.0016]],{dir:[1,0],...steel})
  poll(b,[[0,.012],[.0052,.012],[.0046,.03],[.0044,.044],[rf,.052]],m.face,steel)
  // Split tack claw.
  for (const s of signs) sweep(b,'head.claw.'+s,'steel',[[-.046,0,.004,.0019,.0006,s*.0029],
    [-.056,.001,.0033,.0017,.0005,s*.0028],[m.peen[0],m.peen[1],.0022,.0013,.0004,s*.0026]],steel)
  haft(b,m,[[-m.top,m.eye[0],m.eye[1]],[c+.0015,m.eye[0],m.eye[1]],[.012,.0066,.0052],[.085,.0078,.0062],[.15,.0105,.0082],
    [m.grip,.013,.0096],[m.restC[2],m.haft[0],m.haft[1]],[m.length-.006,.0125,.0088],[m.length,.008,.0055]])
  // Straps let into both sides of the slender neck, riveted through.
  const skin=z=>.0052+(z-.012)*.0137
  for (const s of signs) {
    sweep(b,'strap.'+s,'steel',[[0,.0072,.0042,.0006,.0003,s*.0052],[0,.012,.0042,.0006,.0003,s*(skin(.012)+.0002)],
      [0,.08,.004,.0006,.0003,s*(skin(.08)+.0002)],[0,.086,.0028,.0005,.0003,s*(skin(.08)+.0002)]],{dir:[0,1],...steel,wear:.4})
    if (!b.far) for (const z of [.022,.046,.07]) dome(b,'strap.rivet.'+s+'.'+z,'steel',[0,s*(skin(z)+.0008),z],.0016,.0003,[0,s,0],{color:pin})
  }
  wedge(b,m,[.006,.0012,.0025],.5)
}

function ballPeenHammer(b,plan) {
  const m=plan.measures,[fx,rf]=m.face,c=m.cheek,bx=m.peen[0],n=b.detail(32,16,8)
  const steel=black({wear:(x,y,z)=>clip(.2+.5*smooth(fx-.014,fx,x)),dirt:(x,y,z)=>clip(.18+.4*bump(x,0,.02))})
  sweep(b,'head.eye','steel',[[-.013,0,.0115,c-.0007,.0035],[-.009,0,.0125,c,.0035],
    [.009,0,.0125,c,.0035],[.013,0,.0115,c-.0007,.0035]],{dir:[1,0],...steel})
  poll(b,[[0,.01],[.0105,.01],[.0098,.02],[.0105,.028],[rf,.036]],m.face,steel)
  b.lathe('head.neck','steel',[[0,bx+.018],[.0087,bx+.018],[.0072,bx+.022],[.0078,bx+.028],[.01,bx+.037],[.01,-.01],[0,-.01]],
    {axis:[1,0,0],n,...steel})
  // Hardened ball for riveting and peening.
  b.lathe('head.ball','zinc',[[0,bx],[.0048,bx+.001],[.0085,bx+.004],[.0105,bx+.008],[.011,bx+.011],[.0104,bx+.0148],
    [.0086,bx+.0185],[0,bx+.0185]],{axis:[1,0,0],n,...ground()})
  haft(b,m,[[-m.top,m.eye[0],m.eye[1]],[c,m.eye[0],m.eye[1]],[.02,.0105,.0068],[.07,.0098,.0078],[.15,.0125,.0095],
    [m.grip,.0158,.0108],[m.restC[2],m.haft[0],m.haft[1]],[m.length-.004,.015,.0096],[m.length,.0105,.0064]],{color:0xd0ad78})
  wedge(b,m,[.012,.0016,.003],.55)
}

// Lap joint: each lever keeps one half leaf about the pivot. s=1 is the lever
// with its handle on +X and its leaf above the mid-plane, s=-1 its mirror
// below. Rows with zero height lie inside that leaf.
const sideOf=s=>s>0?'right':'left'
const lapped=(s,q)=>([x,z,a,h,r])=>h?[s*x,z,a,h,r]:[s*x,z,a,q,r,s*q]
const oily=R=>(x,y,z)=>clip(.12+.6*bump(Math.hypot(x,z),R,.0035))
function leaf(b,s,[R,T],o) {
  b.rod('joint.leaf.'+sideOf(s),o.slot,[0,0,0],[0,s*(T/2+.0002),0],R,{n:b.detail(32,20,12),...o,dirt:oily(R)})
}
// The rivet stands proud on both faces. Its lower head carries flat pliers.
function rivet(b,[R,T,proud]) {
  dome(b,'joint.rivet.top','steel',[0,T/2+.0002,0],R*.36,.0005,[0,1,0],{color:pin,dirt:.3})
  dome(b,'joint.rivet.foot','steel',[0,-T/2,0],R*.36,proud,[0,-1,0],{color:pin,wear:.6})
}

// Jaw rows are [z, inner face, outer edge, half thickness] of the jaw on +X
// when closed. Handle and grip rows are sweep stations of the +X handle.
const flats={
  combinationPliers:{round:.0012,teeth:[-.035,-.0455,.0011,.0074,0],
    jaw:[[-.0125,.0002,.0125,.00525],[-.02,.0002,.0128,.00525],[-.0212,.001,.0126,.00525],[-.024,.0036,.0122,.00525],
      [-.027,.0045,.0116,.005],[-.03,.0036,.0108,.0048],[-.0328,.001,.01,.0047],[-.034,.0002,.0096,.0046],
      [-.041,.0002,.0072,.0043],[-.046,.0002,.0058,.0041],[-.0468,.0005,.005,.0036]],
    handle:[[.0045,.001,.004,0,.001],[.0062,.0103,.0042,0,.001],[.007,.0128,.0044,.0048,.0016],[.01,.03,.0042,.004,.0018],
      [.015,.055,.004,.0037,.0018],[.0192,.085,.0038,.0035,.0018],[.0212,.112,.0037,.0034,.0018],[.0216,.131,.0036,.0033,.0018]],
    grip:[[.012,.04,.0052,.0046,.003],[.015,.055,.0056,.005,.0034],[.0192,.085,.006,.0054,.0036],
      [.0216,.128,.0061,.0056,.0038],[.0217,.1335,.0048,.0044,.0034]]},
  sideCutters:{round:.0012,
    // Bevels on the upper side meet in the cutting line. The underside is flush.
    ring:s=>(a,h,k,r)=>{
      const e=Math.min(r,a*.6,h*.6)
      return [[a,-h],[a,.0004-h],[a-Math.min(.0045,a*1.2),h],[Math.min(e-a,a-Math.min(.0045,a*1.2)),h],[-a,h-e],[-a,e-h],[e-a,-h]].map(([u,v])=>[s*u,v])
    },
    jaw:[[-.011,0,.0118,.00475],[-.016,0,.0112,.00475],[-.021,0,.008,.00475],[-.024,0,.0052,.0045],[-.025,0,.003,.0038]],
    handle:[[.004,.001,.0038,0,.001],[.0055,.0088,.004,0,.001],[.0062,.011,.0042,.0044,.0016],[.0095,.03,.004,.0038,.0018],
      [.015,.058,.0038,.0036,.0018],[.0195,.09,.0037,.0034,.0018],[.0215,.115,.0036,.0033,.0018],[.0218,.132,.0035,.0032,.0018]],
    grip:[[.0118,.042,.005,.0044,.003],[.015,.058,.0054,.0048,.0032],[.0195,.09,.0058,.0052,.0034],
      [.0218,.13,.0059,.0051,.0036],[.0219,.135,.0046,.004,.003]]},
  needlePliers:{round:.001,teeth:[-.04,-.069,.0016,.005,16.5],
    // Half-round nose: flat inside, turned outside.
    ring:s=>(a,h,k)=>Array.from({length:2*k+3},(_,i)=>{
      const t=Math.PI/2+Math.PI*i/(2*k+2)
      return [s*(a+2*a*Math.cos(t)),h*Math.sin(t)]
    }),
    jaw:[[-.0107,.0002,.0085,.0045],[-.02,.0002,.0078,.0043],[-.035,.0002,.006,.0036],[-.05,.0002,.0042,.0028],
      [-.064,.0002,.0026,.002],[-.07,.0002,.0019,.0016],[-.0706,.0002,.0012,.001]],
    handle:[[.004,.001,.0036,0,.001],[.0052,.0085,.0038,0,.001],[.006,.0107,.004,.0042,.0016],[.009,.03,.0038,.0037,.0018],
      [.014,.058,.0037,.0035,.0018],[.0185,.09,.0036,.0033,.0018],[.0205,.112,.0035,.0032,.0018],[.0208,.127,.0034,.0031,.0018]],
    grip:[[.0112,.04,.0048,.0042,.003],[.014,.058,.0052,.0046,.0032],[.0185,.09,.0056,.0049,.0034],
      [.0208,.125,.0057,.0049,.0036],[.0209,.1295,.0044,.0038,.003]]}
}

function pliers(b,plan) {
  const m=plan.measures,shape=flats[plan.kind],[R,T]=m.joint,q=T/4,[gx,gy,gz]=m.grip
  const head=ground({color:0xa7a9a1,wear:(x,y,z)=>clip(.3+.5*smooth(-m.nose*.5,-m.nose,z)),dirt:oily(R)})
  for (const s of signs) {
    const name=sideOf(s)
    b.rig=name
    leaf(b,s,m.joint,{slot:'zinc',color:0xa7a9a1,wear:.4})
    // The jaw crosses the pivot: two rows inside the leaf, then full section.
    const first=shape.jaw[0]
    const rows=[[-.001,first[1],first[2]*.8,0],[-R-.0003,first[1],first[2]*.97,0],...shape.jaw]
    sweep(b,'jaw.'+name,'zinc',rows.map(([z,inner,outer,h])=>[-s*(inner+outer)/2,z,(outer-inner)/2,h||q,shape.round,h?0:s*q]),
      {dir:[0,-1],ring:shape.ring?.(s),...head})
    sweep(b,'handle.'+name,'steel',shape.handle.map(lapped(s,q)),black({wear:.3,dirt:oily(R)}))
    // Dipped sleeve, thickest where it bears on the bench, closed at the end.
    const grip=[...shape.grip.slice(0,3),[gx,gz,shape.grip[2][2]+.0002,-gy,.0038],...shape.grip.slice(3),
      [shape.grip.at(-1)[0],m.reach,.0026,.0023,.0017]]
    sweep(b,'grip.'+name,'rubber',grip.map(lapped(s,q)),{color:paintOf(plan),
      wear:(x,y,z)=>clip(.2+.55*bump(z,gz-.03,.035)),dirt:(x,y,z,ny)=>clip(.14+.3*Math.max(0,-ny)+.3*smooth(gz,m.reach,z))})
    if (shape.teeth&&b.near) {
      // Cross-cut gripping teeth, crest to crest when closed.
      const [from,to,step,tall,taper]=shape.teeth
      for (let i=0,z=from;z>to;z-=step,i++) b.box('jaw.tooth.'+name+'.'+i,'steel',[-s*.0001,0,z],
        [.0002,tall*(1+taper*(z-from)),step*.45],{radius:.00004,color:0x595b55,wear:.3,dirt:.4})
    }
    if (plan.kind==='combinationPliers') b.box('jaw.cutter.'+name,'zinc',[-s*.0016,0,-.0163],[.0028,T+.0002,.007],
      {radius:.0002,...ground({wear:.8})})
  }
  b.rig='left'
  rivet(b,m.joint)
}

function pincers(b,plan) {
  const m=plan.measures,[R,T]=m.joint,q=T/4,[gx,gy,gz]=m.grip,lip=m.lip,tall=-lip[1]
  // The jaws follow one circle from the joint round to the meeting lips.
  const middle=-.0165,radius=.0145
  const arc=[[8,.0042,0],[36,.0042,0],[50,.0046,.006],[75,.0046,.0075],[105,.0044,.0095],[135,.004,.0115],[160,.003,.0128]]
  const steel=black({wear:(x,y,z)=>clip(.22+.6*smooth(-.02,lip[2],z)+.3*bump(z,gz-.03,.04)),dirt:oily(R)})
  for (const s of signs) {
    const name=sideOf(s)
    b.rig=name
    leaf(b,s,m.joint,{slot:'steel',color:forged,wear:.3})
    const jaw=arc.map(([deg,a,h])=>{
      const t=deg*Math.PI/180
      return [-s*radius*Math.sin(t),middle+radius*Math.cos(t),a,h||q,Math.min(a,h||q)*.45,h?0:s*q]
    })
    jaw.push([2*s*lip[0],lip[2],.0016,tall,.0006],[0,lip[2],.0005,tall,.0003])
    sweep(b,'jaw.'+name,'steel',jaw,steel)
    b.box('jaw.edge.'+name,'zinc',[s*lip[0]*1.1,0,lip[2]],[.0022,2*tall-.002,.0016],{radius:.0002,...ground({wear:.85})})
    sweep(b,'handle.'+name,'steel',[[.004,.001,.0042,0,.001],[.0058,.0096,.0044,0,.001],[.0072,.015,.0048,.0052,.004],
      [.0105,.04,.0045,.0048,.0036],[.015,.08,.0042,.0046,.0034],[.018,.12,.004,.0045,.0032],[gx,.15,.004,.0046,.0032],
      [gx,gz,.0043,-gy,.0034],[gx,gz+.004,.003,.0035,.0026]].map(lapped(s,q)),steel)
    if (s>0) {
      // Tack lifter forged on one handle end.
      for (const f of signs) sweep(b,'handle.claw.'+f,'steel',[[gx+f*.0016,gz+.002,.0013,.0028,.0006],
        [gx+f*.0018,gz+.01,.0012,.002,.0005],[gx+f*.002,m.reach,.0008,.0011,.0004]],{dir:[0,1],...steel,wear:.5})
    } else b.ball('handle.knob','steel',[-gx,0,gz+.003],[.0052,-gy-.0002,.0052],{n:b.detail(16,12,8),...steel,wear:.5})
  }
  b.rig='left'
  rivet(b,m.joint)
}

const flat=[Math.PI/2,0,0]
// Flanged handle end with a real hanging eye, bearing on its lower face.
function eye(b,slot,at,hole,boss,half,o) {
  b.lathe('handle.eye',slot,[[hole,-half],[boss,-half],[boss,half],[hole,half],[hole,-half]],{at,n:b.detail(48,24,24),...o})
}

function adjustableSpanner(b,plan) {
  const m=plan.measures,[th,hand]=m.thick,[wx,wz,wr]=m.worm,[reach,boss]=m.handle,hf=hand/2,skin=.0035
  // Head coordinates. The handle leaves along D at the cant angle.
  const D=[-Math.sin(m.cant),Math.cos(m.cant)]
  const along=(t,w=0)=>[m.stem[0]+D[0]*t+D[1]*w,m.stem[1]+D[1]*t-D[0]*w]
  const run=(x,z)=>(x-m.stem[0])*D[0]+(z-m.stem[1])*D[1]
  const steel={color:0x7f827b,wear:(x,y,z)=>clip(.24+.4*smooth(0,-.03,z)+.4*bump(run(x,z),.13,.05)),
    dirt:(x,y,z)=>clip(.14+.4*bump(z,wz,.012)*bump(x,wx,.02))}
  const lower=[[.0385,.018],[.037,.03],[.03,.04],[m.restB[0],m.restB[2]],[m.restA[0],m.restA[2]],[-.014,.036],
    [-.016,.024],[-.015,.01],[-.0135,-.004],[-.013,-.02],[-.01,-.029],[-.004,-.0315]]
  const cheek=[[0,-.03],[0,0],[.0365,0],[.0385,.004],...lower]
  const window=[[.007,.012],[.025,.012],[.025,.026],[.007,.026]]
  if (b.far) b.plate('head.body','steel',cheek,th,{holes:[window],rot:flat,...steel})
  else {
    // Two cheeks over a core. The core leaves the slide channel and the
    // worm window open, so the keel of the moving jaw has a real track.
    for (const s of signs) b.plate('head.cheek.'+s,'steel',cheek,skin,{holes:[window],at:[0,s*(th-skin)/2,0],rot:flat,bevel:.0003,...steel})
    b.plate('head.core','steel',[[0,-.03],[0,-.002],[-.0105,-.002],[-.0105,.0131],[.007,.0131],[.007,.026],[.025,.026],
      [.025,.0131],[.0385,.0131],...lower],th-2*skin,{rot:flat,bevel:0,...steel,color:0x666963})
  }
  sweep(b,'handle.web','steel',[.01,.026,.09,.15,reach-.008].map((t,i)=>[...along(t),[.0115,.0115,.0095,.0095,.011][i],.0016,.0006]),{dir:D,...steel,dirt:.3})
  // The flanges run on beside the eye and dip below its faces there.
  const rim=[[.01,.0125,0],[.026,.0125,0],[.09,.0105,0],[.15,.0105,0],[reach-.008,.012,.0003],[reach-.002,.0118,.0004]]
  for (const f of signs) sweep(b,'handle.flange.'+f,'steel',rim.map(([t,half,sink])=>
    [...along(t,f*(half-.0022)),.0022,hf-sink,.0012]),{dir:D,...steel})
  const [cx,cz]=along(reach)
  eye(b,'steel',[cx,0,cz],m.hole,boss,hf,steel)
  b.rod('worm.pin','steel',[wx+.0085,0,wz],[.0381,0,wz],.0019,{n:8,color:pin})
  dome(b,'worm.pin.head','steel',[.0381,0,wz],.0028,.0007,[1,0,0],{color:pin})

  b.rig='jaw'
  b.plate('jaw.finger','steel',[[0,-.027],[.0045,-m.jaw[1]],[.009,-.0255],[m.jaw[0],-.016],[m.jaw[0],-.0006],[0,-.0006]],
    th-.002,{rot:flat,bevel:.0003,...steel})
  b.plate('jaw.keel','steel',[[-.0095,-.0006],[.034,-.0006],[.034,.012],[-.0095,.012]],th-2*skin-.0006,{rot:flat,bevel:0,...steel,color:0x666963})
  // Rack teeth, half a pitch out of step with the worm crests they mesh with.
  if (b.near) for (let i=0;i<10;i++) b.box('jaw.rack.'+i,'steel',[-.008375+i*m.pitch,0,.0124],[.0018,.005,.001],
    {radius:.0001,color:0x5b5e58,wear:.4,dirt:.4})

  // Worm on its pin. The helix makes every turn of the thumb visible.
  b.rig='worm'
  b.rod('worm.core','zinc',[wx-.0085,0,wz],[wx+.0085,0,wz],b.far?wr*.92:wr*.7,{n:b.detail(16,12,8),color:0x8d9088,wear:.5,dirt:.4})
  if (!b.far) b.tube('worm.thread','zinc',helix([wx-.0075,0,wz],[1,0,0],[0,1,0],[0,0,1],wr-.001,.015,m.pitch,b.detail(10,8,6)),.001,
    {steps:b.detail(72,36,12),sides:b.detail(6,4,3),color:0xa3a59c,wear:.7,dirt:.3})
}

function pipeWrench(b,plan) {
  const m=plan.measures,[xs,sw,st]=m.shank,[nz,nl,nr]=m.nut,[hx,hy,hd]=m.heel,[bz,boss,hh]=m.handle,g=m.gap
  const paint={color:paintOf(plan),wear:(x,y,z,ny)=>clip(.26+.45*bump(z,.17,.06)+.2*Math.abs(ny)),
    dirt:(x,y,z)=>clip(.18+.35*bump(z,.03,.03))}
  const steel=black({wear:.36,dirt:.34})
  // Heel jaw on the head of an I-section handle.
  b.box('heel.jaw','steel',[m.restB[0]-hx/2,0,hd/2],[hx,hy,hd],{radius:.0008,...steel})
  sweep(b,'handle.neck','paint',[[.008,hd,.016,.0095,.002],[.008,.03,.016,.0095,.002],[.004,.046,.0125,.0075,.002],
    [0,.07,.0105,hh,.002],[0,.076,.0105,hh,.002]],{dir:[0,1],...paint})
  // The flanges dip below the faces of the eye where they run into it.
  const rows=[[.076,.0105,0],[.15,.0095,0],[bz-.006,.0115,.0004]]
  sweep(b,'handle.web','paint',rows.map(([z,w])=>[0,z,w-.002,.0022,.0008]),{dir:[0,1],...paint,dirt:.36})
  for (const f of signs) sweep(b,'handle.flange.'+f,'paint',rows.map(([z,w,sink])=>[f*(w-.0028),z,.0028,hh-sink,.0015]),{dir:[0,1],...paint})
  eye(b,'paint',[0,0,bz],m.hole,boss,hh,paint)
  // Housing: two rails and two cross-members. The shank runs through both
  // cross-members and the nut turns in the window between them.
  for (const [i,x] of [-.03825,-.00975].entries()) b.box('frame.rail.'+i,'paint',[x,0,.028],[.0035,.021,.048],{radius:.001,...paint})
  for (const [i,z] of [.01,.046].entries()) {
    if (b.near) for (const f of signs) {
      b.box('frame.skin.'+i+'.'+f,'paint',[xs,f*.00925,z],[.025,.0025,.012],{radius:.0006,...paint})
      b.box('frame.cheek.'+i+'.'+f,'paint',[xs+f*.00975,0,z],[.0055,.016,.012],{radius:.0004,...paint})
    } else b.box('frame.bar.'+i,'paint',[xs,0,z],[.025,.021,.012],paint)
  }
  // Ears of the frame lap over the handle head and carry the pivot rivet.
  for (const f of signs) {
    b.box('frame.ear.'+f,'paint',[-.005,f*.0101,.023],[.012,.0012,.014],{radius:.0004,...paint})
    dome(b,'frame.pivot.'+f,'steel',[-.004,f*.0107,.023],.0028,.0008,[0,f,0],{color:pin})
  }

  b.rig='nut'
  const body=nr-.0006,ridges=b.detail(24,12,0)
  b.lathe('nut.ring','steel',[[.0098,0],[body,0],[body,nl],[.0098,nl],[.0098,0]],{axis:[0,0,1],at:[xs,0,nz],n:b.detail(24,12,8),...steel,wear:.5})
  // Knurling. One ridge points down in the rest position and carries the tool.
  for (let i=0;i<ridges;i++) {
    const a=tau*i/ridges-Math.PI/2,x=xs+body*Math.cos(a),y=body*Math.sin(a)
    b.rod('nut.knurl.'+i,'steel',[x,y,nz+.0015],[x,y,nz+nl-.0015],.0006,{n:4,color:0x55574f,wear:.6,dirt:.3})
  }

  // Hook jaw: toothed head, flat shank with its thread on both narrow sides.
  b.rig='hook'
  b.plate('hook.jaw','steel',[[-.03,.0096],[-.03,-.012],[-.025,-.017],[.02,-.017],[.026,-.011],[.026,0],[-.006,0],
    [-.013,.004],[-.018,.0096]].map(([x,z])=>[x,z-g]),.021,{rot:flat,bevel:.0004,...steel})
  // Long enough to stay in both cross-members at the full opening.
  b.box('hook.shank','steel',[xs,0,.042],[sw,st,.1],{radius:.0012,...steel})
  const turns=b.detail(20,10,0)
  for (let i=0;i<turns;i++) for (const f of signs) {
    const z=.006+i*.078/turns
    b.rod('hook.thread.'+f+'.'+i,'steel',[xs+f*sw/2,.0005-st/2,z],[xs+f*sw/2,st/2-.0005,z],.0009,{n:4,color:0x62645d,wear:.4,dirt:.4})
  }
  const teeth=b.detail(10,5,0)
  for (let i=0;i<teeth;i++) {
    const x=-.003+i*.026/(teeth-1)
    b.rod('hook.tooth.'+i,'zinc',[x,-.0098,-g],[x,.0098,-g],.0011,{n:4,...ground()})
    b.rod('heel.tooth.'+i,'zinc',[x,-.0102,0],[x,.0102,0],.0011,{n:4,rig:'rest',...ground()})
  }
}

function handVice(b,plan) {
  const m=plan.measures,[hy,hz]=m.hinge,[zs,sr,top]=m.screw,[width,z0,z1]=m.jaw,[zr,ls,gauge]=m.spring,[rw,slit]=m.washer
  const w=width/2,g=m.gap/2,back=-m.restC[1],lc=(back+g)/2,lh=(back-g)/2,y0=m.seatY,blued=0x4d5963
  // Jaw blocks stop 0.3 mm short of the closing plane for the ground faces.
  const half=(-m.restA[1]-.0003)/2,mid=half+.0003
  const steel=black({wear:(x,y,z)=>clip(.24+.4*smooth(z1+.01,z0,z)+.3*bump(z,.005,.02)),dirt:(x,y,z)=>clip(.2+.4*bump(z,hz,.012))})
  const jaw=s=>[[0,z0,w-.0005,half-.0007,.0015,s*(mid+.0003)],[0,z0+.0015,w,half,.0015,s*mid],[0,z1,w,half,.0015,s*mid]]
  const face=s=>[[0,s*.00015,(z0+z1)/2],[width-.004,.0003,z1-z0-.003],{radius:.0001,...ground()}]
  // Fixed leg, lying on its back, with the outer hinge knuckles.
  sweep(b,'leg.fixed','steel',[...jaw(-1),[0,z1+.005,.01,lh,.0015,-lc],[0,-.03,.008,lh,.0015,-lc],[0,.03,.008,lh,.0015,-lc],
    [0,.036,.008,lh-.0005,.0012,.0005-lc]],{dir:[0,1],...steel})
  b.box('jaw.face.fixed','zinc',...face(-1))
  for (const f of signs) {
    b.box('hinge.lug.'+f,'steel',[f*.0056,-.0022,hz-.0022],[.0048,.0066,.0095],{radius:.001,...steel})
    b.rod('hinge.knuckle.'+f,'steel',[f*.0032,hy,hz],[f*.008,hy,hz],.0052,{n:b.detail(16,12,8),...steel})
    dome(b,'hinge.peen.'+f,'zinc',[f*.0086,hy,hz],.003,.0006,[f,0,0],{color:pin})
  }
  b.rod('hinge.pin','zinc',[-.0086,hy,hz],[.0086,hy,hz],.0022,{n:b.detail(12,8,8),color:pin,wear:.4})
  // Screw riveted into the fixed leg. It passes between the rails above.
  b.rod('screw.stem','steel',[0,.001-back,zs],[0,top,zs],sr,{n:b.detail(12,8,8),color:pin,wear:.3,dirt:.3})
  b.box('screw.collar','steel',[0,.0006-g,zs],[.008,.0012,.008],{radius:.0003,...steel})
  // Right-hand thread at its true pitch, drawn at twice the pitch further off.
  if (!b.far) {
    const lead=m.pitch*b.detail(1,2,2),run=top-.007
    b.tube('screw.thread','steel',helix([0,.005,zs],[0,1,0],[0,0,1],[1,0,0],sr,run,lead,8),.0004,
      {steps:Math.round(run/lead*b.detail(8,6,6)),sides:b.detail(5,3,3),color:0x8b8d85,wear:.4,dirt:.4})
  }
  b.box('spring.foot','zinc',[0,gauge/2-g,zr+.0045],[.012,gauge,.009],{radius:.0002,color:blued,wear:.3,dirt:.3})
  dome(b,'spring.rivet','steel',[0,gauge-g,zr+.006],.002,.0006,[0,1,0],{color:pin})

  // Leaf spring. Its upper face meets the rails of the swinging leg.
  const lean=Math.asin((m.gap-gauge)/ls),dir=[0,Math.sin(lean),-Math.cos(lean)],up=[0,Math.cos(lean),Math.sin(lean)]
  b.box('spring.leaf','zinc',add(add([0,gauge-g,zr],mul(dir,ls/2)),mul(up,-gauge/2)),[.014,gauge,ls],
    {rot:[lean,0,0],radius:.0002,rig:'spring',color:blued,wear:.35,dirt:.2})

  // Swinging leg: jaw block, two rails around the screw, bridge and tongue.
  b.rig='jaw'
  sweep(b,'leg.moving','steel',[...jaw(1),[0,z1+.004,.009,lh,.0015,lc]],{dir:[0,1],...steel})
  for (const f of signs) sweep(b,'leg.rail.'+f,'steel',[[f*(slit+.002),z1+.002,.002,lh,.0008,lc],[f*(slit+.002),.03,.002,lh,.0008,lc]],{dir:[0,1],...steel})
  b.box('leg.bridge','steel',[0,lc,.028],[.016,2*lh,.008],{radius:.001,...steel})
  b.box('hinge.tongue','steel',[0,.003,hz-.0045],[.0056,.007,.009],{radius:.001,...steel})
  b.rod('hinge.barrel','steel',[-.0028,hy,hz],[.0028,hy,hz],.0052,{n:b.detail(16,12,8),...steel})
  b.box('jaw.face.moving','zinc',...face(1))

  // Wing nut on a domed washer that spans the slot and bears on both rails.
  b.rig='nut'
  b.lathe('nut.washer','steel',[[sr+.0004,y0],[rw,y0],[rw-.0006,y0+.002],[sr+.0004,y0+.0026],[sr+.0004,y0]],
    {at:[0,0,zs],n:b.detail(16,12,8),color:pin,wear:.4,dirt:.3})
  b.rod('nut.hub','steel',[0,y0+.0026,zs],[0,y0+.0096,zs],.0052,{n:b.detail(12,8,6),...steel,wear:.5})
  b.plate('nut.wings','steel',[[-.019,.004],[-.0185,.012],[-.014,.0145],[-.009,.011],[-.005,.007],[.005,.007],[.009,.011],
    [.014,.0145],[.0185,.012],[.019,.004],[.012,.0015],[.005,0],[-.005,0],[-.012,.0015]].map(([x,y])=>[x,y+y0+.0026]),
    .0032,{at:[0,0,zs],bevel:.0006,...steel,wear:.6})
}

const emitters={clawHammer,engineersHammer,woodenMallet,clubHammer,tackHammer,ballPeenHammer,
  pincers,combinationPliers:pliers,sideCutters:pliers,needlePliers:pliers,adjustableSpanner,pipeWrench,handVice}

// Forged hand tools of a village repair kit, each built in its own tool frame
// and laid on the bench by the rest rig of the plan.
export function emit(b,plan) {
  const run=emitters[plan.kind]
  if (!run) throw new RangeError('Unknown hardware object '+plan.kind)
  b.rig='rest'
  run(b,plan)
}
