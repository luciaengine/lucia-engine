import { bend, circle, paintOf, signs } from '../geometry.js'
import { add, sub, mul, unit, sample } from '../math.js'
import { tau, lerp, atY, rect, sweep, bar, loop, arc, glide, screw, cane, weave, jitter } from './cafe-parts.js'
import { armchair, flapAngle } from './cafe-plans.js'

const palettes=[[0xe9e1c9,0x24406b],[0xeee5cf,0x9a2f2a],[0xe6dfc6,0x2f5d46]]
const steel=0x6f6c63,brassC=0xc29a52

// Bistro chair: drawn steel tube frame, two-colour plastic strip weave on the
// seat and a curved back band. The rear legs and crest are one bent tube.
function bistroChair(b,plan) {
  const m=plan.measures,h=m.seatHeight,r=m.tube,paint=paintOf(plan)
  const pal=palettes[Math.floor(sample(plan.seed,'bistro')*palettes.length)]
  const frame={color:paint,wear:(x,y)=>.22+.55*(y>m.backTop-.035)+.3*(y<.06),dirt:(x,y)=>y<.09?.55:.05}
  const yf=h-r-.002,steps=b.detail(6,4,2)
  bar(b,'seat.frame','paint',loop([[-.175,yf,-.165],[.175,yf,-.165],[.2,yf,.2],[-.2,yf,.2]],.025,steps),r,{closed:true,...frame})
  const hw=v=>lerp(.175,.2,(v+.165)/.365)
  const bump=(u,v)=>Math.max(0,Math.min(1,(1-Math.abs(u)/.19)*hw(v)/.022,(v+.165)/.022,(.2-v)/.022))
  weave(b,'seat.weave',(u,v)=>[u*hw(v)/.19,yf+.0105*bump(u,v),v],{u:[-.19,.19],v:[-.165,.2],pitch:.02,
    colors:[()=>pal[0],j=>j%4<2?pal[1]:pal[0]],wear:(x,y,z)=>z>.15?.7:.2,dirt:.08})
  const top=m.backTop-r
  const half=s=>[[s*.215,.016,m.rearFoot[1]],[s*.178,h-.035,-.178],[s*.17,.62,-.215],[s*.163,.79,-.25],[s*.11,top,-.272]]
  bar(b,'rear.frame','paint',[...half(-1),[0,top,-.281],...half(1).reverse()],r,{radius:.05,...frame})
  const bt=v=>(v-.615)/.16
  weave(b,'back.weave',(u,v)=>[u*lerp(.17,.161,bt(v))/.17,v,lerp(-.214,-.247,bt(v))-.045*(u/.17)**2],
    {u:[-.17,.17],v:[.615,.775],pitch:.02,colors:[j=>j%4<2?pal[1]:pal[0],()=>pal[0]],dirt:.05})
  for (const s of signs) {
    const foot=[s*m.frontFoot[0],.016,m.frontFoot[1]],knee=[s*.208,.22,.222],head=[s*.196,yf-.006,.196]
    bar(b,'leg.front.'+s,'paint',[foot,knee,head],r,{radius:.08,...frame})
    glide(b,'glide.front.'+s,foot[0],foot[2],.013,.02)
    glide(b,'glide.rear.'+s,s*m.rearFoot[0],m.rearFoot[1],.013,.02)
    const rear=half(s)
    b.rod('stretcher.side.'+s,'paint',atY(foot,knee,.16),atY(rear[0],rear[1],.16),.0065,frame)
    // Collars clamp each leg where it meets the seat ring; a rivet locks them.
    for (const [name,a,c] of [['front',head,knee],['rear',rear[1],rear[0]]]) {
      const d=unit(sub(a,c)),at=name==='front'?a:add(a,mul(d,-.004))
      b.rod('collar.'+name+'.'+s,'steel',add(at,mul(d,-.012)),add(at,mul(d,.006)),r+.0022,{color:steel,wear:.5})
      screw(b,'rivet.'+name+'.'+s,add(at,[s*(r+.0024),-.003,0]),[s,0,0],.0028)
    }
    // Welded corner gusset under the seat ring, toward the centre and rear.
    if (!b.far) b.plate('gusset.'+s,'steel',[[0,0],[-s*.045,0],[0,-.04]],.002,{at:[s*.168,yf-r-.001,.17],
      rot:[Math.PI/2,0,0],color:steel,dirt:.3})
  }
  b.rod('stretcher.rear','paint',atY(half(-1)[0],half(-1)[1],.2),atY(half(1)[0],half(1)[1],.2),.0065,frame)
}

// Bentwood café chair: steam-bent beech, one loop for rear legs and back,
// an inner back loop, a laminated seat rim with cane, a leg ring and arches.
function bentwoodChair(b,plan) {
  const m=plan.measures,h=m.seatHeight,r=m.member,zc=m.seatCentre,beech=0x7c4f2e
  const wood=o=>({color:beech,shade:()=>jitter(plan,'beech'),...o})
  const rim=arc([0,h-.015,zc],.19,0,tau,b.detail(48,28,16)).slice(0,-1)
  sweep(b,'seat.rim','wood',rim,rect(.028,.03,.007,b.detail(3,2,1)),{closed:true,
    side:(i,p)=>unit([p[0],0,p[2]-zc]),...wood({wear:(x,y,z)=>.2+.6*(z>zc+.12&&y>h-.008)})})
  cane(b,'seat.cane',circle(.178,b.detail(48,28,16)),.003,{at:[0,h-.006,zc],rot:[Math.PI/2,0,0],dirt:.12,
    wear:(x,y,z)=>z>.08?.45:.15})
  const top=m.backTop-r
  const outer=s=>[[s*m.rearFoot[0],.006,m.rearFoot[1]],[s*.163,.25,-.198],[s*.142,h-.015,zc-.1645],[s*.15,.64,-.215],[s*.155,.8,-.255],[s*.11,top,-.274]]
  bar(b,'back.outer','wood',[...outer(-1),[0,top,-.281],...outer(1).reverse()],r,{radius:.06,
    ...wood({wear:(x,y)=>y>m.backTop-.04?.75:.25,dirt:(x,y)=>y<.08?.45:.04})})
  const inner=s=>[[s*.09,h-.006,zc-.167],[s*.095,.66,-.212],[s*.085,.775,-.246]]
  bar(b,'back.inner','wood',[...inner(-1),[0,.8,-.256],...inner(1).reverse()],.011,{radius:.05,...wood({wear:.25})})
  for (const s of signs) {
    const foot=[s*m.frontFoot[0],.006,m.frontFoot[1]],head=[s*.134,h-.028,zc+.134]
    b.rod('leg.front.'+s,'wood',foot,head,r,{end:.0175,...wood({wear:.3,dirt:(x,y)=>y<.09?.5:.06})})
    glide(b,'glide.front.'+s,foot[0],foot[2],.015,.007,{slot:'steel',color:0x8b887c})
    glide(b,'glide.rear.'+s,s*m.rearFoot[0],m.rearFoot[1],.015,.007,{slot:'steel',color:0x8b887c})
    // Through-bolts fix the rear loop to the rim; screws hold the inner loop.
    b.rod('bolt.rim.'+s,'steel',[s*.118,h-.015,zc-.142],[s*.158,h-.015,zc-.18],.0035,{color:steel})
    screw(b,'bolt.head.'+s,[s*.157,h-.015,zc-.18],[s,0,-.9],.006)
    screw(b,'screw.inner.'+s,[s*.09,h-.035,zc-.167],[0,-1,0])
    const knee=atY(foot,head,.33)
    bar(b,'arch.'+s,'wood',[add(knee,[-s*.012,0,-.006]),[s*.165,.405,.04],[s*.186,h-.03,zc-.033]],.008,
      {radius:.07,...wood({wear:.2})})
    screw(b,'screw.arch.'+s,[s*.186,h-.031,zc-.033],[0,-1,0])
  }
  const ringC=[0,m.ringHeight,-.017]
  bar(b,'leg.ring','wood',arc(ringC,.223,0,tau,b.detail(40,24,12)).slice(0,-1),.009,{closed:true,
    ...wood({wear:(x,y,z)=>z>.1?.7:.2,dirt:.15})})
  for (const [i,p] of [[0,[.157,.17]],[1,[-.157,.17]],[2,[.163,-.203]],[3,[-.163,-.203]]]) {
    const d=unit([p[0]-ringC[0],0,p[1]-ringC[2]])
    screw(b,'screw.ring.'+i,add(ringC,mul(d,.214)),mul(d,-1),.0032)
  }
}

// Ladder-back rush chair: turned posts, pegged arched slats and a hand-wound
// rush seat whose four courses meet on the diagonals.
function rushChair(b,plan) {
  const m=plan.measures,h=m.seatHeight,pr=m.postRadius,oak=0x6e4a2b
  const wood=o=>({color:oak,shade:()=>jitter(plan,'oak'),...o})
  const [fx,fz]=m.front,[rx,rz]=m.rear
  const n=b.detail(28,16,8)
  for (const s of signs) {
    b.lathe('post.front.'+s,'wood',[[0,0],[pr-.002,0],[pr,.006],[pr,.13],[pr-.0025,.15],[pr+.0005,.165],[pr,h+.01],
      [pr+.002,h+.03],[pr,h+.05],[pr,h+.07],[pr+.0025,h+.078],[pr-.003,h+.092],[0,h+.098]],
      {n,at:[s*fx,0,fz],...wood({wear:(x,y)=>y>h+.06?.8:y<.06?.5:.25,dirt:(x,y)=>y<.07?.5:.05})})
    b.lathe('post.rear.'+s,'wood',[[0,0],[pr-.002,0],[pr,.006],[pr,h+.02],[0,h+.02]],
      {n,at:[s*rx,0,rz],...wood({dirt:(x,y)=>y<.07?.5:.05,wear:.25})})
    const L=Math.hypot(m.backTop-.035-(h+.02),m.rake)
    b.lathe('post.upper.'+s,'wood',[[0,0],[pr,0],[pr,L-.06],[pr-.0025,L-.045],[pr+.001,L-.025],[.012,L-.004],[0,L]],
      {n,at:[s*rx,h+.02,rz],axis:[0,m.backTop-.035-(h+.02),-m.rake],...wood({wear:(x,y)=>y>m.backTop-.12?.75:.25})})
    b.ball('finial.'+s,'wood',[s*rx,m.backTop-.02,rz-m.rake],[.017,.02,.017],wood({wear:.7}))
  }
  const upperZ=y=>rz-m.rake*(y-h-.02)/(m.backTop-.035-h-.02)
  const rail=(id,a,c,r=.013,o={})=>b.rod(id,'wood',a,c,r,wood(o))
  rail('rail.front',[-fx,h,fz],[fx,h,fz],.014,{wear:.6})
  rail('rail.rear',[-rx,h,rz],[rx,h,rz])
  for (const s of signs) rail('rail.side.'+s,[s*fx,h,fz],[s*rx,h,rz])
  // Rush courses: each ring wraps all four rails; the dome rises to the centre.
  const K=b.detail(14,8,4),cr=.0062*14/K
  const corners=[[-fx+.022,fz-.022],[fx-.022,fz-.022],[rx-.022,rz+.022],[-rx+.022,rz+.022]]
  const goal=[[-.004,.012],[.004,.012],[.004,-.012],[-.004,-.012]]
  for (let k=0;k<K;k++) {
    const t=k/K,y=h+.013+cr*.6+.013*Math.sin(Math.PI/2*t)
    const c=corners.map((p,i)=>[lerp(p[0],goal[i][0],t),y,lerp(p[1],goal[i][1],t)])
    for (let i=0;i<4;i++) b.rod('rush.'+k+'.'+i,'cloth',c[i],c[(i+1)%4],cr,{n:b.detail(7,5,4),
      color:k%3?0xb79a5a:0xa98c4e,shade:()=>.88+.2*sample(plan.seed,'rush',k,i),
      wear:i===0?.75:.25,dirt:i===0?.25:.1})
  }
  b.plate('rush.under','cloth',[[-fx+.02,fz-.02],[fx-.02,fz-.02],[rx-.02,rz+.02],[-rx+.02,rz+.02]],.008,
    {at:[0,h-.015,0],rot:[Math.PI/2,0,0],color:0x8e7543,dirt:.3})
  for (let j=0;j<m.slats;j++) {
    const y=.6+j*.125,z=upperZ(y),w=rx,pts=[]
    for (let i=0;i<=10;i++) {const x=-w+2*w*i/10; pts.push([x,-.026+.006*(1-(x/w)**2)])}
    for (let i=10;i>=0;i--) {const x=-w+2*w*i/10; pts.push([x,.026+(j===m.slats-1?.016:.01)*(1-(x/w)**2)])}
    b.plate('slat.'+j,'wood',pts,.011,{at:[0,y,z],rot:[-Math.atan2(m.rake,m.backTop-h),0,0],bevel:.0015,
      warp:(x,yy,zz)=>[x,yy,zz-.024*(1-(x/w)**2)],...wood({wear:(x,yy)=>yy>.84&&Math.abs(x)<.08?.7:.25})})
    if (!b.far) for (const s of signs) rail('peg.'+j+'.'+s,[s*rx,y,z+.012],[s*rx,y,z+pr+.0015],.0038,{color:0x56391f})
  }
  for (const [y,k] of [[.12,0],[.25,1]]) rail('stretcher.front.'+k,[-fx,y,fz],[fx,y,fz],.011,
    {wear:(x,yy)=>yy>y+.004?.95:.3,dirt:.3})
  for (const s of signs) for (const [y,k] of [[.1,0],[.22,1]]) rail('stretcher.side.'+s+'.'+k,[s*fx,y,fz],[s*rx,y,rz],.01)
  rail('stretcher.rear',[-rx,.16,rz],[rx,.16,rz],.01)
}

const canvases=[0x4d5f3c,0x2e3f5c,0x9c7a4b,0x7a2f2a]

// Director's armchair. Each side frame is a rigid rig; the seat rails lift out
// of their cradles as the X braces close, and the canvas halves fold inward.
function foldingArmchair(b,plan) {
  const m=plan.measures,k=armchair(m,0),teak=0x7d532f,cloth=canvases[Math.floor(sample(plan.seed,'canvas')*4)]
  const wood=o=>({color:teak,radius:.005,shade:()=>jitter(plan,'teak'),...o})
  const pin={color:brassC,wear:.4}
  for (const s of signs) {
    b.rig='side.'+s
    for (const f of signs) {
      const z=f*m.legZ,top=f>0?m.armHeight-.011:m.backTop
      b.box((f>0?'leg.front.':'post.back.')+s,'wood',[0,(.012+top)/2,z],[.034,top-.012,.034],
        wood({wear:(x,y)=>y>m.backTop-.03?.7:.25,dirt:(x,y)=>y<.08?.5:.06}))
      glide(b,'glide.'+s+'.'+f,0,z,.016,.012)
      b.box('cradle.'+s+'.'+f,'wood',[-s*.036,m.seatHeight-.026,z],[.04,.024,.03],wood({}))
      if (!b.far) for (const c of signs) b.box('cradle.cheek.'+s+'.'+f+'.'+c,'wood',[-s*.036+c*.0185,m.seatHeight-.009,z],
        [.006,.012,.03],wood({radius:.002}))
      // Lower brace lug and pin on the stretcher.
      const zb=f*(m.braceZ+(s>0?.007:-.007))
      b.box('lug.'+s+'.'+f,'steel',[-s*.03,m.braceLow,zb+f*.009],[.036,.026,.004],{color:steel,radius:.0015,wear:.3})
      b.rod('pin.low.'+s+'.'+f,'brass',[-s*.036,m.braceLow,zb-f*.008],[-s*.036,m.braceLow,zb+f*.012],.004,pin)
      b.ring('eye.low.'+s+'.'+f,'steel',[-s*.036,m.braceLow,zb],.013,.0035,{rot:[Math.PI/2,0,0],color:steel})
    }
    b.box('stretcher.'+s,'wood',[0,m.braceLow,0],[.026,.03,2*m.legZ],wood({wear:.4}))
    b.box('arm.'+s,'wood',[s*.004,m.armHeight,.01],[.05,.022,.5],wood({radius:.008,
      wear:(x,y,z)=>z>.12&&y>m.armHeight?.9:.3,dirt:.1}))
    for (const f of signs) screw(b,'arm.screw.'+s+'.'+f,[0,m.armHeight+.011,f*m.legZ],[0,1,0],.0045,{slot:'brass',color:brassC})
    b.box('sleeve.'+s,'cloth',[0,.73,-m.legZ],[.039,.26,.039],{color:cloth,radius:.003,dirt:.15})
    b.rig='rail.'+s
    b.rod('rail.'+s,'wood',[0,0,-.24],[0,0,.24],.014,wood({}))
    b.rod('sleeve.seat.'+s,'cloth',[0,0,-m.canvas[0]/2],[0,0,m.canvas[0]/2],.0168,{color:cloth,dirt:.12,wear:.3})
    for (const f of signs) b.ring('eye.top.'+s+'.'+f,'steel',[0,0,f*(m.braceZ+(s<0?.007:-.007))],.0175,.0035,
      {rot:[Math.PI/2,0,0],color:steel})
    b.rig='seat.'+s
    b.box('canvas.seat.'+s,'cloth',[-s*k.p0/2,0,0],[k.p0,.0025,m.canvas[0]],{color:cloth,radius:0,
      wear:(x,y,z)=>z>.1?.55:.2,dirt:.12})
    if (b.near) for (const f of signs) b.box('hem.seat.'+s+'.'+f,'cloth',[-s*k.p0/2,0,f*(m.canvas[0]/2-.008)],
      [k.p0,.0035,.004],{color:0x3a362c})
    b.rig='back.'+s
    b.box('canvas.back.'+s,'cloth',[-s*m.openHalf/2,.73,0],[m.openHalf,m.canvas[1],.0025],{color:cloth,radius:0,dirt:.1})
    if (b.near) for (const f of signs) b.box('hem.back.'+s+'.'+f,'cloth',[-s*m.openHalf/2,.73+f*(m.canvas[1]/2-.008),0],
      [m.openHalf,.004,.0035],{color:0x3a362c})
  }
  for (const [plane,f] of [['front',1],['back',-1]]) for (const which of ['a','b']) {
    b.rig='brace.'+plane+'.'+which
    b.box('brace.'+plane+'.'+which,'wood',[0,0,0],[k.L-.07,.03,.012],wood({radius:.004}))
    for (const e of signs) b.box('strap.'+plane+'.'+which+'.'+e,'steel',[e*(k.L/2-.031),0,0],[.03,.018,.0135],
      {color:steel,radius:.002})
    if (which==='a') {
      b.rod('pivot.'+plane,'brass',[0,0,-f*.022],[0,0,f*.008],.004,pin)
      screw(b,'pivot.head.'+plane,[0,0,f*.009],[0,0,f],.007,{slot:'brass',color:brassC})
    }
  }
  b.rig='fixed'
}

// Deckchair after the seaside pattern: leg frame, back frame, notched rest and
// a striped sling. All frames come from deckchair() in the plan module.
function canvasDeckchair(b,plan) {
  const m=plan.measures,rf=m.footRadius,beech=0xae8251
  const wood=o=>({color:beech,radius:.005,shade:()=>jitter(plan,'deck'),...o})
  const stripes=[canvases[Math.floor(sample(plan.seed,'deck')*4)],0xe7dcc2]
  const sleeve=(id,y,half)=>{
    b.rod(id+'.bar','wood',[-half-.012,y,0],[half+.012,y,0],.015,wood({wear:.45}))
    b.rod(id+'.sleeve','cloth',[-m.slingWidth/2,y,0],[m.slingWidth/2,y,0],.0185,{color:stripes[0],dirt:.15})
    if (b.near) for (let i=0;i<5;i++) b.ball(id+'.tack.'+i,'brass',[(i-2)*.08,y-.0185,0],[.003,.0016,.003],
      {axis:[0,-1,0],color:brassC})
  }
  b.rig='legs'
  for (const s of signs) {
    b.box('legs.rail.'+s,'wood',[s*m.legHalf,(.014+m.railG)/2,0],[.022,m.railG-.014,.038],
      wood({wear:(x,y)=>y>m.kneeAt-.06?.65:.25,dirt:(x,y)=>y<.08?.55:.06}))
    b.rod('pivot.bolt.'+s,'steel',[s*.199,m.pivotG,0],[s*.271,m.pivotG,0],.005,{color:steel})
    b.rod('pivot.washer.'+s,'steel',[s*.2215,m.pivotG,0],[s*.2235,m.pivotG,0],.012,{color:steel})
    screw(b,'pivot.nut.'+s,[s*.272,m.pivotG,0],[s,0,0],.008)
    b.rod('rest.bolt.'+s,'steel',[s*.221,m.restHinge,0],[s*.27,m.restHinge,0],.0045,{color:steel})
    screw(b,'rest.head.'+s,[s*.271,m.restHinge,0],[s,0,0],.007)
  }
  b.rod('legs.foot','wood',[-m.legHalf-.012,0,0],[m.legHalf+.012,0,0],rf,{n:24,...wood({dirt:.5})})
  sleeve('knee',m.kneeAt,m.legHalf)
  b.rig='back'
  for (const s of signs) {
    b.box('back.rail.'+s,'wood',[s*m.backHalf,(.014+m.railH)/2,0],[.022,m.railH-.014,.038],
      wood({wear:(x,y)=>y>m.headAt-.05||Math.abs(y-m.pivotH)<.06?.6:.25,dirt:(x,y)=>y<.08?.55:.06}))
    // Ratchet teeth: the strut peg drops between them against the rail face.
    const ys=Array.from({length:m.notches},(_,i)=>m.pivotH+lerp(m.notch[0],m.notch[1],i/(m.notches-1)))
    const edges=[ys[0]-.04,...ys.flatMap(y=>[y-.0065,y+.0065]),ys.at(-1)+.04]
    for (let j=0;j<edges.length;j+=2) b.box('rack.'+s+'.'+j/2,'wood',[s*m.backHalf,(edges[j]+edges[j+1])/2,-.0265],
      [.022,edges[j+1]-edges[j],.015],wood({radius:.003,color:0x9c7244,wear:.5}))
  }
  b.rod('back.foot','wood',[-m.backHalf-.012,0,0],[m.backHalf+.012,0,0],rf,{n:24,...wood({dirt:.5})})
  sleeve('head',m.headAt,m.backHalf)
  b.rig='rest'
  for (const s of signs) {
    b.box('rest.arm.'+s,'wood',[s*m.strutHalf,m.strut/2,0],[.018,m.strut+.03,.03],wood({}))
    b.rod('rest.peg.'+s,'steel',[s*.203,m.strut,0],[s*.2415,m.strut,0],.006,{color:steel,wear:.6})
  }
  b.rod('rest.bar','wood',[-m.strutHalf-.009,.06,0],[m.strutHalf+.009,.06,0],.011,wood({}))
  for (const [rig,len] of [['slingSeat',m.sling[0]],['slingBack',m.sling[1]]]) {
    b.rig=rig
    const w=m.slingWidth/7
    for (let i=0;i<7;i++) b.box(rig+'.stripe.'+i,'cloth',[(i-3)*w,len/2,0],[w-.0003,len,.0025],
      {color:stripes[i%2],radius:0,wear:(x,y)=>rig==='slingSeat'&&y>len-.12?.5:.15,dirt:rig==='slingSeat'?.2:.08})
    if (b.near) b.box(rig+'.hem','cloth',[0,.03,0],[m.slingWidth,.03,.004],{color:stripes[0]})
  }
  b.rig='fixed'
}

// Bentwood rocker: flat-bottomed runners on one arc, scrolled tips, a looped
// back and cane panels. Everything rolls on the 'rocker' rig.
function rockingChair(b,plan) {
  const m=plan.measures,R=m.arcRadius,h=m.seatHeight,r=.0135,beech=0x6a4126
  const wood=o=>({color:beech,shade:()=>jitter(plan,'rocker'),...o})
  b.rig='rocker'
  const A=Math.asin(m.runnerHalf/R),N=2*b.detail(16,9,5),Rc=R-.012
  const runnerTop=z=>R-Math.sqrt((R-.024)**2-z*z)
  const rake=(y,z0)=>z0-.21*(y-h)/(m.backTop-r-h)
  for (const s of signs) {
    const x=s*m.runnerX
    const path=Array.from({length:N+1},(_,i)=>{const a=lerp(-A,A,i/N); return [x,R-Rc*Math.cos(a),Rc*Math.sin(a)]})
    sweep(b,'runner.'+s,'wood',path,rect(.032,.024,.006,b.detail(3,2,1)),{side:[1,0,0],
      ...wood({wear:(xx,y)=>y<.004?.8:.3,dirt:(xx,y)=>y<.01?.7:.1})})
    // Scrolled tips continue the runner tangent and curl inward.
    for (const e of signs) {
      const tip=path[e>0?N:0],nz=-e*Math.sin(A),ny=Math.cos(A),rc=.028,c=[x,tip[1]+rc*ny,tip[2]+rc*nz]
      const pts=Array.from({length:b.detail(14,8,5)+1},(_,i)=>{
        const t=i/b.detail(14,8,5),f=A+t*1.6*Math.PI,rr=rc*(1-.55*t)
        return [x,c[1]-rr*Math.cos(f),c[2]+e*rr*Math.sin(f)]
      })
      sweep(b,'runner.scroll.'+s+'.'+e,'wood',pts,circle(.0105,b.detail(12,8,5)),wood({wear:.5}))
    }
    const arm=[[x,runnerTop(.24)-.004,.24],[s*.235,h-.01,.225],[s*.245,.58,.2],[s*.25,.645,.12],[s*.25,.645,-.06],[s*.24,.61,-.226]]
    bar(b,'arm.'+s,'wood',arm,r,{radius:.06,...wood({wear:(xx,y,z)=>y>.64&&z>-.02?.9:.3})})
    bar(b,'arm.scroll.'+s,'wood',[[s*.236,h,.05],[s*.242,h+.03,.11],[s*.246,.585,.12],[s*.249,.633,.05]],.009,{radius:.04,...wood({})})
    screw(b,'bolt.arm.'+s,[s*.25,.61,-.226],[s,0,0],.006)
    screw(b,'bolt.seat.'+s,[s*.249,h-.015,.225],[s,0,0],.006)
    b.rod('stretcher.'+(s>0?'front':'rear'),'wood',[-m.runnerX,runnerTop(s*.2)+.008,s*.2],[m.runnerX,runnerTop(s*.2)+.008,s*.2],.012,
      wood({wear:s>0?.7:.3,dirt:.2}))
  }
  const top=m.backTop-r
  const post=s=>[[s*.235,runnerTop(-.25)-.004,-.25],[s*.235,h,-.175],[s*.225,.8,rake(.8,-.175)],[s*.2,top-.02,-.37],[s*.12,top,-.383]]
  bar(b,'back.loop','wood',[...post(-1),[0,top,-.385],...post(1).reverse()],r,{radius:.07,
    ...wood({wear:(xx,y)=>y>top-.02?.8:.3})})
  const seat=loop([[-.205,h-.015,-.16],[.205,h-.015,-.16],[.225,h-.015,.22],[-.225,h-.015,.22]],.04,b.detail(6,4,2))
  sweep(b,'seat.frame','wood',seat,rect(.03,.026,.006,b.detail(3,2,1)),{closed:true,side:[0,1,0],
    ...wood({wear:(xx,y,z)=>z>.18?.75:.3})})
  const inner=loop([[-.19,0,-.145],[.19,0,-.145],[.21,0,.205],[-.21,0,.205]],.03,b.detail(6,4,2)).map(p=>[p[0],p[2]])
  cane(b,'seat.cane',inner,.003,{at:[0,h-.006,0],rot:[Math.PI/2,0,0],dirt:.12,wear:(xx,y,z)=>z>.1?.5:.15})
  // Back panel: a bent inner frame on spacers carries the cane.
  const tilt=Math.atan2(.21,m.backTop-r-h),yb=.56,yt=.94
  const panel=[[-.185,yb,rake(yb,-.175)],[.185,yb,rake(yb,-.175)],[.185,yt,rake(yt,-.175)],[-.185,yt,rake(yt,-.175)]]
  bar(b,'back.frame','wood',loop(panel,.03,b.detail(6,4,2)),.009,{closed:true,...wood({})})
  for (const s of signs) for (const y of [.62,.88]) {
    b.rod('back.spacer.'+s+'.'+y,'wood',[s*.185,y,rake(y,-.175)],[s*(y>.8?.218:.232),y,rake(y,-.175)],.006,wood({}))
    screw(b,'back.screw.'+s+'.'+y,[s*(y>.8?.218:.232),y,rake(y,-.175)+.012],[0,0,1],.004)
  }
  const ym=(yb+yt)/2
  const edge=Array.from({length:9},(_,i)=>-.18+.045*i)
  cane(b,'back.cane',[...edge.map(x=>[x,-.2]),...edge.reverse().map(x=>[x,.2])],.003,{at:[0,ym,rake(ym,-.175)],
    rot:[-tilt,0,0],warp:(x,y,z)=>[x,y,z-.018*(1-(x/.18)**2)],dirt:.08})
  b.rod('stretcher.seat','wood',[-.215,h-.03,-.02],[.215,h-.03,-.02],.01,wood({}))
}

// Footrest stool: the rubber-matted top pivots on front hinges; a prop rides
// in a slotted guide rail to hold any angle up to 25 degrees.
function footStool(b,plan) {
  const m=plan.measures,[tx,tz]=m.legTop,[fx,fz]=m.legFoot,py=m.pivot[0],pz=m.pivot[1],beech=0x9a6b3f
  const wood=o=>({color:beech,radius:.003,shade:()=>jitter(plan,'stool'),...o})
  b.rig='fixed'
  for (const s of signs) for (const f of signs) {
    b.rod('leg.'+s+'.'+f,'wood',[s*fx,.012,f*fz],[s*tx,py-.008,f*tz],.016,{end:.019,...wood({dirt:(x,y)=>y<.06?.5:.06})})
    glide(b,'glide.'+s+'.'+f,s*fx,f*fz,.017,.014)
  }
  for (const f of signs) b.box('apron.'+(f>0?'front':'back'),'wood',[0,py-.0305,f*tz],[2*tx,.045,.02],wood({wear:.3}))
  for (const s of signs) b.box('apron.side.'+s,'wood',[s*tx,py-.0305,0],[.02,.045,2*tz],wood({}))
  for (const s of signs) {
    b.box('guide.cheek.'+s,'wood',[s*.011,m.railY,0],[.008,.02,2*tz-.02],wood({radius:.002}))
    if (b.near) b.box('guide.slot.'+s,'steel',[s*.0152,m.railY,0],[.0006,.006,.17],{color:0x2c2822})
    b.rod('hinge.knuckle.'+s,'steel',[s*.095,py,pz],[s*.145,py,pz],.0045,{color:steel,wear:.4})
    b.box('hinge.leaf.fixed.'+s,'steel',[s*.12,py-.014,tz+.0105],[.05,.026,.0015],{color:steel,radius:0})
    for (const k of signs) screw(b,'hinge.screw.'+s+'.'+k,[s*.12+k*.015,py-.016,tz+.012],[0,0,1],.0028)
  }
  b.rig='top'
  b.box('top.board','wood',[0,py+m.board/2,0],[m.top[0],m.board,m.top[1]],wood({radius:.004,wear:.35}))
  b.box('top.mat','rubber',[0,py+m.board+.002,0],[m.top[0]-.02,.004,m.top[1]-.02],{color:0x2d2b27,radius:.0015,
    wear:(x,y,z)=>.3+.5*(Math.abs(z+.02)<.08&&Math.abs(x)<.12),dirt:.35})
  if (!b.far) for (let i=0;i<10;i++) b.box('top.rib.'+i,'rubber',[0,py+m.board+.0045,(i-4.5)*.026],[m.top[0]-.04,.002,.007],
    {color:0x262420,radius:0,dirt:.4})
  b.box('top.grip','wood',[0,py-.009,-m.top[1]/2+.012],[.18,.018,.022],wood({wear:.8,color:0x8a5d35}))
  for (const s of signs) b.box('hinge.leaf.top.'+s,'steel',[s*.12,py-.001,pz-.02],[.05,.0015,.034],{color:steel,radius:0})
  b.box('prop.bracket','steel',[0,py-.006,pz-m.propAt],[.04,.012,.026],{color:steel,radius:.002})
  b.rod('prop.pin.top','steel',[-.022,py-.01,pz-m.propAt],[.022,py-.01,pz-m.propAt],.0035,{color:steel})
  b.rig='prop'
  b.box('prop.bar','wood',[0,m.prop/2,0],[.012,m.prop+.012,.018],wood({}))
  b.rod('prop.pin.foot','steel',[-.0165,m.prop,0],[.0165,m.prop,0],.004,{color:steel,wear:.6})
  b.rig='fixed'
}

// Child's high chair: splayed legs for a wide footprint, spindle back and a
// tray on pivoting arms that swings up over the backrest onto a stop.
function childHighChair(b,plan) {
  const m=plan.measures,h=m.seatHeight,maple=0xb7864e,[fx,fz,rz]=m.feet,ah=m.armHeight
  const [py,pz]=m.trayPivot
  const wood=o=>({color:maple,radius:.003,shade:()=>jitter(plan,'high'),...o})
  const corners={'front':[.18,.14,fz],'rear':[.18,-.14,rz]}
  const legs={}
  for (const [name,[cx,cz,z]] of Object.entries(corners)) for (const s of signs) {
    const foot=[s*fx,.014,z],head=[s*cx,h-.025,cz]
    legs[name+s]=[foot,head]
    b.rod('leg.'+name+'.'+s,'wood',foot,head,.016,{end:.019,...wood({dirt:(x,y)=>y<.08?.5:.06})})
    glide(b,'glide.'+name+'.'+s,s*fx,z,.018,.018)
  }
  const at=(k,y)=>atY(...legs[k],y)
  for (const y of [.14,.3]) {
    b.rod('stretcher.front.'+y,'wood',at('front-1',y),at('front1',y),.011,wood({wear:y>.2?.8:.3}))
    b.rod('stretcher.rear.'+y,'wood',at('rear-1',y),at('rear1',y),.011,wood({}))
    for (const s of signs) b.rod('stretcher.side.'+s+'.'+y,'wood',at('front'+s,y),at('rear'+s,y),.01,wood({}))
  }
  const fr=at('front1',.3)
  b.box('footrest','wood',[0,.318,fr[2]-.02],[2*fr[0]+.02,.016,.075],wood({wear:.85,dirt:.4}))
  b.box('seat','wood',[0,h-.0125,0],[.38,.025,.32],wood({radius:.006,wear:(x,y,z)=>z>.1?.6:.3}))
  for (const f of signs) b.box('apron.'+f,'wood',[0,h-.045,f*.14],[.34,.04,.02],wood({}))
  for (const s of signs) {
    b.rod('stile.'+s,'wood',[s*.16,h-.02,-.135],[s*.16,m.backTop-.01,-.19],.014,wood({wear:.35}))
    b.rod('arm.post.'+s,'wood',[s*.165,h,.11],[s*.165,ah-.01,.12],.012,wood({}))
    b.box('arm.'+s,'wood',[s*.18,ah,-.01],[.035,.02,.33],wood({radius:.005,wear:(x,y,z)=>z>.08?.8:.3}))
    b.rod('tray.bolt.'+s,'steel',[s*.162,py,pz],[s*.224,py,pz],.005,{color:steel})
    screw(b,'tray.bolt.head.'+s,[s*.225,py,pz],[s,0,0],.008)
  }
  for (let i=0;i<4;i++) {
    const x=(i-1.5)*.06
    b.rod('spindle.'+i,'wood',[x,h-.004,-.132],[x,.92,-.184],.008,{end:.0065,...wood({})})
  }
  b.plate('crest','wood',Array.from({length:22},(_,i)=>i<11?[-.18+.036*i,-.03+.008*Math.sin(Math.PI*i/10)]:
    [.18-.036*(i-11),.035+.012*Math.sin(Math.PI*(i-11)/10)]),.018,{at:[0,.95,-.188],rot:[-.12,0,0],bevel:.002,
    warp:(x,y,z)=>[x,y,z-.02*(1-(x/.18)**2)],...wood({wear:(x,y)=>y>.97?.8:.3})})
  // Rubber stops on the stile fronts take the parked tray's rear edge.
  for (const s of signs) b.box('tray.stop.'+s,'rubber',[s*.16,.965,-.167],[.024,.02,.014],{color:0x333029,radius:.003})
  b.rig='tray'
  for (const s of signs) {
    b.box('tray.arm.'+s,'paint',[s*m.trayArmX,py,.065],[.012,.028,.35],{color:paintOf(plan),radius:.004,wear:.4})
    b.box('tray.riser.'+s,'paint',[s*m.trayArmX,.822,.2],[.012,.026,.04],{color:paintOf(plan),radius:.003})
  }
  const board=[[-.23,.335],[.23,.335],[.23,.085],[.13,.085]]
  for (let i=1;i<10;i++) {const t=i/10; board.push([.13-.26*t,.085+.05*Math.sin(Math.PI*t)])}
  board.push([-.13,.085],[-.23,.085])
  b.plate('tray.board','wood',board,.012,{at:[0,.84,0],rot:[Math.PI/2,0,0],bevel:.002,
    ...wood({color:0xcda06a,wear:(x,y,z)=>y>.84?.45:.2,dirt:.35})})
  b.box('tray.lip.front','wood',[0,.856,.33],[.46,.02,.01],wood({}))
  for (const s of signs) b.box('tray.lip.'+s,'wood',[s*.225,.856,.21],[.01,.02,.25],wood({}))
  b.ring('tray.cup','wood',[.15,.847,.27],.034,.004,wood({color:0x9c6f3e}))
  b.rig='fixed'
}

// Butler's tray stand: two scissor frames on brass pivots, round floor rails
// and two webbing straps whose halves hang slack once the frames close.
function foldingTrayStand(b,plan) {
  const m=plan.measures,l=m.half,rf=m.footRadius,walnut=0x6d4a2c,c=l*Math.sin(m.openAngle)
  const wood=o=>({color:walnut,radius:.004,shade:()=>jitter(plan,'tray'),...o})
  const webbing=[0x7b5a3a,0xd9c9a3]
  for (const [rig,x] of [['outer',m.outerX],['inner',m.innerX]]) {
    b.rig=rig
    for (const s of signs) b.box(rig+'.leg.'+s,'wood',[s*x,.004,0],[.022,2*l-.008,.034],
      wood({wear:(xx,y)=>y>l-.06?.6:.25,dirt:(xx,y)=>y<.08-l?.5:.06}))
    b.rod(rig+'.floor','wood',[-x-.012,-l,0],[x+.012,-l,0],rf,{n:24,...wood({dirt:.55})})
    b.rod(rig+'.top','wood',[-x-.012,l,0],[x+.012,l,0],.013,wood({wear:.55}))
    for (const s of signs) {
      b.ball(rig+'.cap.'+s,'brass',[s*(x+.013),l,0],[.004,.012,.012],{color:brassC})
      b.rod(rig+'.sleeve.'+s,'cloth',[s*m.strapX-m.strapWidth/2-.001,l,0],[s*m.strapX+m.strapWidth/2+.001,l,0],.0155,
        {color:webbing[0],dirt:.15})
      if (rig==='outer') {
        b.rod('pivot.'+s,'brass',[s*.206,0,0],[s*.266,0,0],.005,{color:brassC})
        screw(b,'pivot.head.'+s,[s*.262,0,0],[s,0,0],.009,{slot:'brass',color:brassC})
      }
    }
  }
  for (const [rig,dir] of [['strap.rear',1],['strap.front',-1]]) {
    b.rig=rig
    for (const s of signs) {
      b.box(rig+'.'+s,'cloth',[s*m.strapX,0,dir*c/2],[m.strapWidth,.003,c],{color:webbing[0],radius:0,
        wear:.35,dirt:.12})
      if (!b.far) for (const k of signs) b.box(rig+'.'+s+'.stripe.'+k,'cloth',[s*m.strapX+k*.012,.0017,dir*c/2],
        [.006,.0006,c],{color:webbing[1],radius:0})
    }
  }
  b.rig='fixed'
}

// Café table with a tip-up stone top: cast three-foot base, column head with
// two lugs, and steel cleats bedded under the slab carrying the tilt pin.
function cafeTable(b,plan) {
  const m=plan.measures,[py,pz]=m.pivot,R=m.topRadius,cast=0x262624,yb=m.height-m.topThickness
  const iron=o=>({color:cast,wear:.35,...o})
  b.rig='fixed'
  b.lathe('column','paint',[[0,.125],[.042,.125],[.05,.135],[.052,.158],[.044,.182],[.032,.198],[.026,.215],
    [.024,.235],[.021,.26],[.019,.45],[.0185,.56],[.02,.6],[.024,.62],[.028,.633],[.024,.642],[.03,.65],
    [.05,.656],[.05,.664],[0,.664]],{n:b.detail(32,20,12),...iron({dirt:(x,y)=>y<.2?.35:.05})})
  for (let i=0;i<3;i++) {
    const a=-Math.PI/2+i*tau/3,c=Math.cos(a),s=Math.sin(a)
    const pts=[[.02,.165],[.06,.15],[.12,.095],[.19,.048],[.235,.027],[m.footRadius,.024],[m.footRadius+.018,.034]]
      .map(([p,y])=>[p*c,y,p*s])
    sweep(b,'leg.'+i,'paint',bend(pts,.05,b.detail(6,4,2)),rect(.022,.03,.006,b.detail(3,2,1)),
      {side:[-s,0,c],...iron({dirt:(x,y)=>y<.06?.6:.15})})
    glide(b,'foot.'+i,m.footRadius*c,m.footRadius*s,.02,.012,{slot:'steel',color:0x55534c})
  }
  for (const s of signs) {
    const lug=[[-.03,.657],[.03,.657]]
    for (let i=0;i<=8;i++) {const a=-Math.PI/3+i*Math.PI*1.25/8; lug.push([pz+.012*Math.cos(a),py+.012*Math.sin(a)])}
    lug.push([-.03,.668])
    b.plate('lug.'+s,'paint',lug,.006,{at:[s*.082,0,0],rot:[0,-Math.PI/2,0],bevel:.001,...iron({})})
  }
  b.rod('tilt.pin','steel',[-.092,py,pz],[.092,py,pz],.0045,{color:steel})
  for (const s of signs) screw(b,'tilt.pin.head.'+s,[s*.092,py,pz],[s,0,0],.007)
  // Spring latch: the bolt enters the catch plate of the level top.
  b.box('latch.housing','steel',[0,.672,-.042],[.026,.014,.03],{color:steel,radius:.002})
  b.rod('latch.bolt','steel',[0,.672,-.05],[0,yb-.002,-.05],.0038,{color:0x9a978c,wear:.6})
  b.rod('latch.stem','steel',[0,.666,-.042],[0,.666,-.068],.0025,{color:steel})
  b.ball('latch.knob','paint',[0,.666,-.072],.0085,{color:0x1d1c1a,wear:.7})
  b.rig='top'
  b.lathe('top.slab','enamel',[[0,yb],[R-.006,yb],[R-.001,yb+.004],[R,yb+.011],[R-.001,yb+.018],[R-.006,yb+.022],[0,yb+.022]],
    {color:0xe3ddd0,shade:()=>jitter(plan,'marble'),wear:(x,y,z)=>Math.hypot(x,z)>R-.01?.7:.15,dirt:(x,y)=>y<yb+.003?.3:.06})
  for (const s of signs) {
    b.box('cleat.web.'+s,'steel',[s*.07,yb-.01,0],[.006,.02,.36],{color:steel,radius:.001,dirt:.2})
    b.box('cleat.flange.'+s,'steel',[s*.061,yb-.002,0],[.02,.004,.36],{color:steel,radius:.001})
    if (!b.far) for (const f of signs) b.box('bedding.'+s+'.'+f,'clay',[s*.061,yb-.0002,f*.12],[.03,.0012,.05],
      {color:0x9b968a,radius:0})
  }
  b.plate('catch','steel',[[-.016,-.016],[.016,-.016],[.016,.016],[-.016,.016]],.004,
    {at:[0,yb-.002,-.05],rot:[Math.PI/2,0,0],holes:[circle(.0045,8)],color:steel})
  b.rig='fixed'
}

// Serving trolley: lacquered brass tube frame, a zinc pan with a bottle rack,
// a galleried top tray and two spoked wheels. Lifting the handle rocks the
// body about the axle until the glides leave the floor.
function drinksTrolley(b,plan) {
  const m=plan.measures,fh=m.frameHalf,[ay,az]=m.axle,lz=m.legZ,[hy,hz]=m.handle,[t0,t1]=m.tiers
  const tube={color:brassC,wear:(x,y)=>y>hy-.02?.8:.3,dirt:(x,y)=>y<.08?.4:.05}
  b.rig='body'
  bar(b,'frame.handle','brass',[[-fh,.016,lz],[-fh,.76,lz],[-fh,hy,lz+.04],[-.15,hy,hz],[.15,hy,hz],[fh,hy,lz+.04],[fh,.76,lz],[fh,.016,lz]],
    .011,{radius:.035,...tube})
  b.rod('grip','rubber',[-.12,hy,hz],[.12,hy,hz],.0145,{color:0x2a2622,wear:.85,dirt:.3})
  for (const s of signs) {
    glide(b,'glide.'+s,s*fh,lz,.014,.02)
    bar(b,'frame.post.'+s,'brass',[[s*fh,ay,az],[s*fh,.66,az]],.011,tube)
    b.ball('finial.'+s,'brass',[s*fh,.668,az],.015,{color:brassC,wear:.6})
    b.box('axle.bracket.'+s,'steel',[s*(fh+.012),ay,az],[.006,.05,.045],{color:steel,radius:.002})
    for (const y of [t0,t1]) b.rod('rail.'+s+'.'+y,'brass',[s*fh,y,az],[s*fh,y,lz],.009,tube)
  }
  for (const y of [t0,t1]) for (const z of [az,lz]) b.rod('cross.'+y+'.'+z,'brass',[-fh,y,z],[fh,y,z],.009,tube)
  const fl=t0+.0105
  b.box('pan.floor','zinc',[0,fl,0],[.4,.003,.56],{color:0xa9aca3,dirt:.35})
  for (const f of signs) {
    b.box('pan.rim.'+f,'zinc',[0,fl+.015,f*.28],[.4,.03,.003],{color:0xa9aca3})
    b.box('pan.end.'+f,'zinc',[f*.2,fl+.015,0],[.003,.03,.56],{color:0xa9aca3})
  }
  const holes=[0,1,2,3].map(i=>circle(.045,b.detail(24,14,8),(i%2-.5)*.2,(Math.floor(i/2)-.5)*.2-.04))
  b.plate('rack','wood',[[-.195,-.275],[.195,-.275],[.195,.275],[-.195,.275]],.012,
    {at:[0,.26,0],rot:[Math.PI/2,0,0],holes,color:0x7a4e2c,bevel:.0015,wear:.35})
  for (const s of signs) for (const f of signs) b.rod('rack.post.'+s+'.'+f,'brass',[s*.18,fl+.0015,f*.26],[s*.18,.254,f*.26],.006,tube)
  b.box('tray.floor','wood',[0,t1+.002,0],[.4,.012,.56],{color:0x7a4e2c,radius:.003,wear:.3,dirt:.15})
  const gy=t1+.04
  for (const s of signs) for (const z of [-.27,0,.27]) b.rod('gallery.post.'+s+'.'+z,'brass',[s*.19,t1+.008,z],[s*.19,gy,z],.004,tube)
  for (const s of signs) b.rod('gallery.side.'+s,'brass',[s*.19,gy,-.275],[s*.19,gy,.275],.005,tube)
  for (const f of signs) b.rod('gallery.end.'+f,'brass',[-.195,gy,f*.27],[.195,gy,f*.27],.005,tube)
  b.rig='fixed'
  b.rod('axle','steel',[-m.track-.012,ay,az],[m.track+.012,ay,az],.006,{color:steel})
  const spokes=b.detail(8,6,4)
  for (const s of signs) {
    const x=s*m.track
    b.ring('tyre.'+s,'rubber',[x,ay,az],m.wheelRadius-.009,.009,{rot:[0,0,Math.PI/2],color:0x22211e,dirt:.5,wear:.4})
    b.ring('rim.'+s,'steel',[x,ay,az],m.wheelRadius-.021,.004,{rot:[0,0,Math.PI/2],color:0x8f8c82})
    b.rod('hub.'+s,'brass',[x-.015,ay,az],[x+.015,ay,az],.016,{color:brassC})
    b.ball('hub.cap.'+s,'brass',[x+s*.016,ay,az],[.006,.012,.012],{color:brassC,wear:.6})
    for (let i=0;i<spokes;i++) {
      const a=i*tau/spokes,c=Math.cos(a),d=Math.sin(a)
      b.rod('spoke.'+s+'.'+i,'steel',[x,ay+.014*c,az+.014*d],[x,ay+.077*c,az+.077*d],.0025,{color:0x8f8c82,n:6})
    }
  }
}

// Push-button ashtray: pressing the knob drives two rocker fingers onto the
// hinged flaps, which tip their outer edges down into the weighted bowl.
function cigarAshtray(b,plan) {
  const m=plan.measures,R=m.radius,y0=m.flapY+.00125,chrome=0xc8cbc5,n=b.detail(48,32,24)
  b.rig='fixed'
  b.rod('felt','cloth',[0,0,0],[0,.002,0],.066,{n:b.detail(40,24,12),color:0x2d3b2c,dirt:.4})
  b.lathe('bowl','steel',[[0,.002],[.066,.002],[.071,.005],[.076,.014],[.082,.034],[.0855,.05],[.0855,.056],
    [.083,.058],[.0805,.056],[.079,.034],[.072,.016],[.063,.01],[0,.01]],{n,color:chrome,wear:.3,
    dirt:(x,y)=>y<.02?.45:.08})
  if (!b.far) b.lathe('ash','earth',[[0,.01],[.05,.01],[.045,.0125],[.02,.0135],[0,.013]],{n:b.detail(24,12,8),color:0x77736b})
  const rests=[0,1,2].map(i=>Math.PI/2+i*tau/3),rim=[]
  for (let i=0;i<n;i++) {
    const a=i*tau/n,d=Math.min(...rests.map(r=>Math.abs(Math.atan2(Math.sin(a-r),Math.cos(a-r)))))
    const rr=d<.13?R-.013:R
    rim.push([rr*Math.cos(a),rr*Math.sin(a)])
  }
  b.plate('rim','steel',rim,.006,{at:[0,m.rim-.003,0],rot:[Math.PI/2,0,0],holes:[circle(m.opening,n)],
    color:chrome,bevel:.0012,wear:.45,dirt:(x,y,z)=>Math.hypot(x,z)<.075?.6:.15})
  b.rod('sleeve','steel',[0,.01,0],[0,.044,0],.0065,{color:chrome})
  for (const s of signs) for (const e of signs) {
    b.rod('pin.'+s+'.'+e,'steel',[s*m.hingeX,m.flapY,e*.02],[s*m.hingeX,m.flapY,e*.064],.0018,{color:steel,n:8})
  }
  for (const s of signs) {
    b.rig='flap.'+s
    const a0=Math.acos((m.hingeX+.0015)/.0625),base=s>0?0:Math.PI
    const flap=Array.from({length:b.detail(20,12,8)+1},(_,i)=>{const a=base-a0+2*a0*i/b.detail(20,12,8); return [.0625*Math.cos(a),.0625*Math.sin(a)]})
    b.plate('flap.'+s,'brass',flap,.0025,{at:[0,m.flapY,0],rot:[Math.PI/2,0,0],color:brassC,wear:.35,
      dirt:(x,y)=>y>m.flapY?.55:.2})
    for (const e of signs) b.rod('flap.knuckle.'+s+'.'+e,'brass',[s*m.hingeX,m.flapY,e*.024],[s*m.hingeX,m.flapY,e*.034],.003,
      {color:brassC,n:8})
  }
  b.rig='plunger'
  b.rod('plunger.rod','steel',[0,.046,0],[0,.098,0],.0035,{color:chrome})
  // Each finger's underside runs parallel to the fully opened flap, so only
  // its pad at x = collar touches the flap over the whole stroke.
  const k=Math.tan(flapAngle(m,1)),fr=.0022,lift=fr*Math.sqrt(1+k*k)
  for (const s of signs) {
    b.rod('finger.'+s,'steel',[s*.0035,y0+lift+k*(m.collar-.0035),0],[s*m.collar,y0+lift,0],fr,{color:chrome,n:8})
    b.ball('finger.pad.'+s,'steel',[s*m.collar,y0+fr,0],fr,{color:chrome,n:8})
  }
  b.ball('knob','brass',[0,.099,0],[.016,.013,.016],{color:brassC,wear:.8})
  b.ring('knob.collar','brass',[0,.088,0],.007,.0022,{color:brassC})
  b.rig='fixed'
}

// Folding menu holder: two framed and glazed leaves on a brass pin set in a
// weighted cast foot. Felt glides under the free corners carry each leaf.
function menuHolder(b,plan) {
  const m=plan.measures,[lw,lh]=m.leaf,g=m.leafGap,oak=0x5e3d22
  const outline=Array.from({length:16},(_,i)=>[.036*Math.cos(i*tau/16),.03*Math.sin(i*tau/16)])
  b.rig='fixed'
  b.plate('foot.felt','cloth',outline,.0015,{at:[0,.00075,0],rot:[Math.PI/2,0,0],color:0x334030})
  b.plate('foot','zinc',outline,.008,{at:[0,.0055,0],rot:[Math.PI/2,0,0],color:0x7d7f78,bevel:.0015,wear:.4,dirt:.25})
  b.rod('pin','brass',[0,.0095,0],[0,lh+.018,0],.003,{color:brassC})
  b.ball('pin.finial','brass',[0,lh+.02,0],.006,{color:brassC,wear:.8})
  for (const [leaf,s] of [['a',1],['b',-1]]) {
    b.rig='leaf.'+leaf
    const frame=o=>({color:oak,radius:.0015,shade:()=>jitter(plan,'menu',leaf),...o})
    const y0=.012,cz=lw/2+.008
    b.box('stile.inner.'+leaf,'wood',[s*g,y0+lh/2,.012],[.008,lh,.012],frame({}))
    b.box('stile.outer.'+leaf,'wood',[s*g,y0+lh/2,lw+.002],[.008,lh,.012],frame({wear:.6}))
    b.box('rail.top.'+leaf,'wood',[s*g,y0+lh-.006,cz],[.008,.012,lw-.01],frame({wear:.5}))
    b.box('rail.bottom.'+leaf,'wood',[s*g,y0+.006,cz],[.008,.012,lw-.01],frame({dirt:.3}))
    for (const k of signs) b.box('glazing.'+leaf+'.'+k,'window',[s*g+k*.0028,y0+lh/2,cz],[.0008,lh-.022,lw-.012],{radius:0})
    b.box('card.'+leaf,'paper',[s*g,y0+lh/2,cz],[.0006,lh-.026,lw-.016],{color:0xf2e6c9,radius:0,dirt:.1})
    b.rod('glide.'+leaf,'cloth',[s*g,0,lw],[s*g,y0,lw],.005,{color:0x334030,n:b.detail(12,8,6)})
    const knuckles=s>0?[[.03,.07],[.15,.19]]:[[.09,.13],[.21,.25]]
    for (const [a,c] of knuckles) {
      b.rod('knuckle.'+leaf+'.'+a,'brass',[0,a,0],[0,c,0],.0055,{color:brassC})
      b.box('knuckle.tab.'+leaf+'.'+a,'brass',[s*.003,(a+c)/2,.0065],[.005,c-a,.008],{color:brassC,radius:0})
    }
  }
  b.rig='fixed'
}

// Floor wine cooler: three-legged stand with a conical ring seat, a rolled-rim
// steel bucket with stiffening beads, drop ring handles and a charge of ice.
function iceBucket(b,plan) {
  const m=plan.measures,[rb,rt,h]=m.bucket,y0=m.bucketBase,[ly,lx]=m.lug,paint=paintOf(plan)
  const rod={color:paint,wear:.35,dirt:(x,y)=>y<.1?.5:.08}
  b.rig='fixed'
  for (let i=0;i<3;i++) {
    const a=Math.PI/6+i*tau/3,c=Math.cos(a),s=Math.sin(a)
    const leg=[[.2,.012],[.198,.06],[.18,.2],[.15,.36],[.128,.5],[.121,.545]].map(([p,y])=>[p*c,y,p*s])
    bar(b,'leg.'+i,'paint',leg,.006,{radius:.08,...rod})
    glide(b,'foot.'+i,m.footRadius*c,m.footRadius*s,.011,.014)
  }
  b.ring('ring.seat','paint',[0,m.ringY,0],m.ringRadius,.005,rod)
  b.ring('ring.brace','paint',[0,.2,0],.18,.004,rod)
  const wall=y=>rb+(rt-rb)*y/h
  b.lathe('bucket','steel',[[0,0],[rb-.004,0],[rb,.004],[rt,h-.006],[rt+.003,h-.004],[rt+.004,h],[rt+.002,h+.003],
    [rt-.001,h+.002],[rt-.002,h-.004],[rb-.002,.006],[0,.006]],{at:[0,y0,0],color:0xbfc2bc,wear:.3,
    dirt:(x,y)=>y<y0+.02?.4:.06})
  for (const y of [.06,.13]) b.ring('bead.'+y,'steel',[0,y0+y,0],wall(y)+.0005,.0025,{color:0xbfc2bc})
  for (const s of signs) {
    // The handle's top wire runs through the lug eye; that wire is the pivot.
    b.box('lug.'+s,'brass',[s*(wall(ly)+.0045),y0+ly,0],[.009,.02,.016],{color:brassC,radius:.003,wear:.4})
    b.ring('lug.eye.'+s,'brass',[s*lx,y0+ly,0],.0062,.0018,{rot:[Math.PI/2,0,0],color:brassC})
    b.rig='handle.'+s
    b.ring('handle.'+s,'brass',[0,-.022,0],.022,.004,{rot:[0,0,Math.PI/2],color:brassC,wear:.7})
    b.rig='fixed'
  }
  const cubes=b.detail(16,9,4)
  for (let i=0;i<cubes;i++) {
    const a=sample(plan.seed,'ice',i)*tau,d=.075*Math.sqrt(sample(plan.seed,'ice.r',i)),y=.17+.03*sample(plan.seed,'ice.y',i)
    b.box('ice.'+i,'glass',[d*Math.cos(a),y0+y,d*Math.sin(a)],[.026,.024,.028],{radius:.004,color:0xd7e4e6,
      rot:[sample(plan.seed,'ice.a',i)*1.2,a,sample(plan.seed,'ice.b',i)*1.2]})
  }
}

const emitters={bistroChair,bentwoodChair,foldingArmchair,canvasDeckchair,rushChair,rockingChair,footStool,
  childHighChair,foldingTrayStand,cafeTable,drinksTrolley,cigarAshtray,menuHolder,iceBucket}

export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown cafe object '+plan.kind)
  b.rig='fixed'
  make(b,plan)
  b.rig='fixed'
}
