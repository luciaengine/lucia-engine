import { bend, circle, signs } from '../geometry.js'
import { sample } from '../math.js'

const tau=Math.PI*2

export function mug(b,plan) {
  const m=plan.measures, enamel=0xe6e1d4
  b.rig='vessel'
  b.lathe('body.open','enamel',[[0,.009],[.034,.009],[.039,.012],[.043,.018],[.045,.027],
    [.046,.048],[.047,.082],[.048,.095],[.052,.098],[.054,.102],[.052,.106],
    [.046,.104],[.045,.096],[.044,.048],[.041,.026],[.036,.019],[.012,.018],[0,.018]],
    {color:enamel,n:b.detail(48,28,12),wear:.48,dirt:(x,y)=>y<.025?.48:.12})
  b.ring('rolled.lip','steel',[0,m.lip-.002,0],.0495,.0031,{color:0x9a9b91,n:b.detail(48,24,12),wear:.54})
  b.ring('foot.rim','steel',[0,.012,0],.037,.0026,{color:0x5c5b53,n:b.detail(40,20,10)})
  // The wire handle is attached through two rolled enamel ears.
  const handle=bend([[-.044,.083,0],[-.071,.086,0],[-.087,.076,0],[-.091,.055,0],
    [-.09,.033,0],[-.076,.021,0],[-.045,.024,0]],.008,4)
  b.tube('handle.loop','enamel',handle,.0065,{color:enamel,steps:b.detail(42,24,14),sides:b.detail(10,7,5),wear:.51,dirt:.08})
  for (const y of [.028,.082]) {
    b.ball('handle.ear.'+y,'enamel',[-.048,y,0],[.003,.009,.011],{color:enamel,n:10})
    b.ball('handle.pin.'+y,'steel',[-.052,y,0],[.0024,.0024,.0024],{color:0x777368,n:8})
  }
  if (!b.far) {
    b.ring('enamel.band','enamel',[0,.026,0],.0458,.0011,{color:0x315c59,wear:.57})
    const chips=b.detail(9,4,0)
    for (let i=0;i<chips;i++) {
      const a=tau*(i+sample(plan.seed,'mug-chip',i)*.32)/chips
      const y=.028+sample(plan.seed,'mug-chip-y',i)*.069
      const radius=.045+Math.max(0,Math.min(1,(y-.028)/.069))*.007
      const rx=.001+sample(plan.seed,'mug-chip-rx',i)*.0012
      const rz=.0007+sample(plan.seed,'mug-chip-rz',i)*.0007
      const outline=[[0,-rz],[-rx*.62,-rz*.58],[-rx,-rz*.12],[-rx*.66,rz*.62],[-.12*rx,rz],[rx*.76,rz*.55],[rx,-.1*rz],[rx*.55,-rz*.72]]
      b.plate('enamel.chip.'+i,'steel',outline,.0002,{at:[radius*Math.cos(a),y,radius*Math.sin(a)],
        rot:[0,Math.PI/2-a,0],color:i%4===0?0x976a50:0xa1a39a,bevel:0,wear:.34})
    }
  }
}

function basketRim(m,t,a) {
  const rx=m.bottom[0]*.5+(m.rim[0]-m.bottom[0])*.5*t
  const rz=m.bottom[1]*.5+(m.rim[1]-m.bottom[1])*.5*t
  const ripple=.0035*Math.sin(5*a+2.2*t)+.002*Math.sin(11*a-3*t)
  return [(rx+ripple)*Math.cos(a),.018+m.bodyHeight*t,(rz+ripple)*Math.sin(a)]
}

export function basket(b,plan) {
  const m=plan.measures
  b.rig='basket'
  // The floor is a reed lattice and a thin woven base, never a capped box.
  b.plate('woven.floor','wood',Array.from({length:b.detail(56,32,14)},(_,i)=>[
    m.bottom[0]*.49*Math.cos(tau*i/b.detail(56,32,14)),m.bottom[1]*.49*Math.sin(tau*i/b.detail(56,32,14))]),.012,
    {at:[0,.021,0],rot:[Math.PI/2,0,0],color:0xa8753f,bevel:0})
  for (let i=-3;i<=3;i++) {
    const z=i*.028
    b.rod('floor.warp.'+i,'wood',[-m.bottom[0]*.42,.029,z],[m.bottom[0]*.42,.029,z],.0032,
      {color:i%2?0xa5743d:0xb9844b,n:7})
    const x=i*.035
    const halfDepth=m.bottom[1]*.41
    b.rod('floor.weft.'+i,'wood',[x,.033,-halfDepth],[x,.033,halfDepth],.0032,{color:i%2?0xb9844b:0xa5743d,n:7})
  }
  const uprights=b.detail(32,22,12)
  for (let i=0;i<uprights;i++) {
    const angle=tau*i/uprights
    const points=[]
    for (let j=0;j<=9;j++) {
      const t=j/10*.90
      points.push(basketRim(m,t,angle))
    }
    b.tube('stake.'+i,'wood',points,.0038,{color:i%3===0?0xb3854f:0x966b3c,
      steps:b.detail(22,12,8),sides:b.detail(8,6,4),wear:.43,dirt:.11})
  }
  const courses=b.detail(32,24,16)
  for (let row=0;row<courses;row++) {
    const t=.045+row*(.84/(courses-1)), points=[]
    for (let i=0;i<64;i++) {
      const a=tau*i/64
      const p=basketRim(m,t,a),phase=Math.sin(a*uprights*.5+row*Math.PI)
      const out=.0035*phase
      const nx=Math.cos(a),nz=Math.sin(a)
      points.push([p[0]+nx*out,p[1],p[2]+nz*out])
    }
    b.tube('weave.course.'+row,'wood',points,.0027,{closed:true,color:row%2?0xa77845:0x88603a,
      steps:b.detail(64,36,20),sides:b.detail(7,5,4),wear:.46,dirt:.1})
  }
  for (const y of [.024,m.bodyHeight-.014]) {
    const points=Array.from({length:64},(_,i)=>basketRim(m,(y-.018)/m.bodyHeight,tau*i/64))
    b.tube('rim.band.'+y,'wood',points,.006,{closed:true,color:0x926438,
      steps:b.detail(64,36,20),sides:8,wear:.45})
  }
  // A steamed hazel handle arches above the open rim and locks into two ears.
  const rise=m.bodyHeight+m.handleRise
  const handle=bend([[-m.rim[0]*.47,m.bodyHeight-.005,0],[-m.rim[0]*.52,m.bodyHeight+.055,0],
    [-m.rim[0]*.46,m.bodyHeight+m.handleRise*.76,0],[0,rise,0],
    [m.rim[0]*.46,m.bodyHeight+m.handleRise*.76,0],[m.rim[0]*.52,m.bodyHeight+.055,0],
    [m.rim[0]*.47,m.bodyHeight-.005,0]],.022,5)
  b.tube('swing.handle','wood',handle,.011,{color:0x835b38,steps:b.detail(64,36,20),sides:b.detail(10,7,5),wear:.49,dirt:.1})
  for (const s of signs) {
    b.ball('handle.ear.'+s,'wood',[s*m.rim[0]*.46,m.bodyHeight-.006,0],[.011,.019,.016],{color:0x91663d,n:12})
    for (let i=0;i<3;i++) b.ring('handle.wrap.'+s+'.'+i,'cloth',
      [s*(m.rim[0]*.46+.001),m.bodyHeight+.012+i*.008,0],.012,.0013,
      {axis:[0,0,1],color:0xd7c39a,sides:5,n:12})
  }
}

export function scale(b,plan) {
  const m=plan.measures,paint=0x6f7862,iron=0x555850
  b.rig='fixed'
  // Low two-piece housing, separated by a bright seam at the heel.
  b.box('case.plinth','steel',[0,.022,-.025],[.292,.044,.268],{color:0x625f55,radius:.009,wear:.55,dirt:.24})
  b.box('case.lower','paint',[0,.088,-.025],[.276,.118,.25],{color:paint,radius:.021,wear:.39,dirt:.22})
  b.box('case.shoulder','steel',[0,.153,-.025],[.254,.022,.231],{color:0x85867c,radius:.007,wear:.46,dirt:.1})
  b.box('service.panel','steel',[0,.092,.102],[.108,.052,.006],{color:0x95978b,radius:.002,wear:.51})
  b.rod('service.label.0','steel',[-.027,.1,.106],[.027,.1,.106],.0012,{color:0x55584f,n:5})
  b.rod('service.label.1','steel',[-.027,.087,.106],[.008,.087,.106],.0012,{color:0x55584f,n:5})
  for (const s of signs) for (const y of [-1,1]) b.ball('service.screw.'+s+'.'+y,'brass',
    [s*.044,.092+y*.017,.106],[.0024,.0024,.0012],{color:0x8c7953,n:8,wear:.54})
  for (let i=0;i<5;i++) {
    const y=.061+i*.012
    b.rod('vent.'+i,'steel',[.138,y,-.079],[.138,y,.029],.0018,{color:0x383c37,n:6,wear:.32})
  }
  // A small knurled zero-adjuster, mounted through the right-hand cheek.
  b.rig='fixed'
  b.lathe('zero.wheel','steel',[[0,-.006],[.009,-.006],[.011,-.004],[.011,.004],[.009,.006],[0,.006]],
    {at:[.148,.142,-.034],axis:[1,0,0],n:b.detail(24,16,10),color:0x777a72,wear:.55})
  b.rod('zero.axle','steel',[.141,.142,-.034],[.163,.142,-.034],.004,{color:0x8e8d82,n:8})
  if (!b.far) for (let i=0;i<12;i++) {
    const a=tau*i/12,y=.142+Math.sin(a)*.010,z=-.034+Math.cos(a)*.010
    b.rod('zero.knurl.'+i,'steel',[.155,y,z],[.161,y,z],.0012,{color:0xaaa99c,n:5,wear:.42})
  }
  for (const s of signs) {
    for (const f of signs) b.ball('foot.'+s+'.'+f,'rubber',[s*.114,.012,f*.09-.025],[.019,.012,.019],
      {color:0x302e29,n:12})
    b.rod('platform.support.'+s,'steel',[s*.092,.158,-.045],[s*.092,m.platformY-.005,-.045],.008,{color:0x77756b})
    b.rod('display.column.'+s,'steel',[s*.073,.157,-.139],[s*.073,m.dialCenter[1]-.085,-.139],.009,
      {color:0x7d8077,wear:.47})
    b.rod('display.brace.'+s,'steel',[s*.113,.208,-.139],[s*.052,m.dialCenter[1]-.092,-.139],.005,
      {color:0x85867b,wear:.45})
  }
  b.box('display.crossbar','steel',[0,m.dialCenter[1]-.088,-.139],[.165,.014,.025],{color:0x777a72,radius:.003,wear:.46})
  // Raised circular housing and chrome bezel make the readout clear above a
  // loaded tray while leaving the owner's canvas panel unobstructed.
  const [cx,cy,cz]=m.dialCenter
  b.plate('dial.backplate','paint',circle(m.dialRadius*1.14,b.detail(64,40,20)),.015,
    {at:[cx,cy,cz-.014],color:0x666d60,bevel:.002,wear:.42,dirt:.17})
  b.box('platform','steel',[0,m.platformY-.012,-.025],[.245,.024,.221],{color:0xaaa79a,radius:.008,wear:.49})
  b.plate('dial.face','paper',circle(m.dialRadius,b.detail(64,40,20)),.009,
    {at:m.dialCenter,color:0xe9e2d0,bevel:.001})
  const ticks=48
  for (let i=0;i<ticks;i++) {
    const a=tau*i/ticks,inner=i%4===0?.73:.83,outer=.90
    const p0=[cx+m.dialRadius*inner*Math.sin(a),cy+m.dialRadius*inner*Math.cos(a),cz+.006]
    const p1=[cx+m.dialRadius*outer*Math.sin(a),cy+m.dialRadius*outer*Math.cos(a),cz+.006]
    b.rod('dial.tick.'+i,'steel',p0,p1,i%4===0?.0015:.0009,{color:0x34362f,n:5})
  }
  const bezel=Array.from({length:64},(_,i)=>[cx+m.dialRadius*1.055*Math.sin(tau*i/64),cy+m.dialRadius*1.055*Math.cos(tau*i/64),cz+.002])
  b.tube('dial.bezel','steel',bezel,.004,{closed:true,color:0xb4b5ac,steps:b.detail(64,36,20),sides:8,wear:.31})
  const innerBezel=Array.from({length:64},(_,i)=>[cx+m.dialRadius*.97*Math.sin(tau*i/64),cy+m.dialRadius*.97*Math.cos(tau*i/64),cz+.002])
  b.tube('dial.inner.rim','steel',innerBezel,.0018,{closed:true,color:0x72746c,steps:b.detail(64,36,20),sides:6,wear:.48})
  b.rig='needle'
  b.rod('dial.needle','paint',[cx,cy,cz+.012],[cx,cy+m.needleLength,cz+.012],.0024,
    {end:.0015,color:0x9a3d2e,n:9})
  b.plate('dial.pointer','paint',[[-.006,m.needleLength-.011],[0,m.needleLength+.003],[.006,m.needleLength-.011]],.002,
    {at:[cx,cy,cz+.012],color:0x9a3d2e,bevel:0})
  b.rig='fixed'
  b.ball('dial.pivot','brass',[cx,cy,cz+.016],.006,{color:0xb38a4c,n:12})
  for (const s of signs) {
    b.rod('dial.mount.'+s,'steel',[s*.05,cy-.075,cz-.018],[s*.05,cy-.06,cz-.018],.006,{color:0x66655e})
  }
  // Load changes only the needle pose; the stamped dial and platform stay put.
}

function wheel(b,id,center,radius,travel,steer=0) {
  b.rig=travel
  const x=center[0],y=center[1],z=center[2]
  b.lathe(id+'.tyre','rubber',[[radius*.53,-.027],[radius*.74,-.034],[radius*.92,-.03],
    [radius,-.021],[radius*1.025,-.009],[radius*1.025,.009],[radius,.021],
    [radius*.92,.03],[radius*.74,.034],[radius*.53,.027],[radius*.53,-.027]],
    {at:center,axis:[1,0,0],n:b.detail(40,24,12),color:0x2f2e2a,wear:.66,dirt:.46})
  b.lathe(id+'.hub','steel',[[0,-.041],[radius*.30,-.041],[radius*.34,-.037],
    [radius*.34,.037],[radius*.30,.041],[0,.041]],
    {at:center,axis:[1,0,0],n:b.detail(32,18,10),color:0x77776e,wear:.37})
  if (b.far) return
  for (const s of signs) {
    b.ring(id+'.rim.'+s,'steel',[x+s*.031,y,z],radius*.66,.0024,{axis:[1,0,0],color:0xaaa18b,n:32,sides:5})
    b.ball(id+'.cap.'+s,'brass',[x+s*.043,y,z],[.006,.015,.015],{color:0x8c7853,n:12})
  }
  for (let i=0;i<b.detail(20,10,5);i++) {
    const a=tau*i/b.detail(20,10,5),rr=radius*.963
    const start=[x-.027,y+rr*Math.cos(a),z+rr*Math.sin(a)]
    const end=[x+.027,y+rr*Math.cos(a),z+rr*Math.sin(a)]
    b.rod(id+'.tread.'+i,'rubber',start,end,.0017,{color:0x44413b,n:5})
  }
  void steer
}

export function handcart(b,plan) {
  const m=plan.measures,wood=0x9c7042,iron=0x51544e
  const wheelY=m.wheelCenterY
  b.rig='travel'
  // The open slatted bed is carried by a welded perimeter with visible joinery.
  for (let i=0;i<6;i++) {
    const x=(i-2.5)*.092
    b.box('bed.floor.'+i,'wood',[x,.199,0],[.087,.018,m.bed[2]-.045],{color:i%2?wood:0x8e6942,radius:.002,wear:.48,dirt:.13})
  }
  for (const s of signs) {
    b.rod('chassis.long.'+s,'steel',[s*.30,.173,-.43],[s*.30,.173,.43],.018,{color:iron,wear:.55,dirt:.17})
    b.rod('side.post.front.'+s,'steel',[s*.28,.20,.34],[s*.28,.48,.34],.012,{color:iron,wear:.49,dirt:.16})
    b.rod('side.post.rear.'+s,'steel',[s*.28,.20,-.34],[s*.28,.48,-.34],.012,{color:iron,wear:.49,dirt:.16})
    b.rod('side.top.'+s,'steel',[s*.28,.46,-.36],[s*.28,.46,.36],.012,{color:iron,wear:.51,dirt:.14})
    for (let y=0;y<3;y++) b.rod('side.slat.'+s+'.'+y,'wood',[-.28,.254+y*.072,s*.359],[.28,.254+y*.072,s*.359],.011,
      {color:y===1?0xaa7b49:wood,wear:.43,dirt:.1})
  }
  for (const z of [-.35,.35]) b.rod('end.top.'+z,'steel',[-.28,.46,z],[.28,.46,z],.012,{color:iron,wear:.52,dirt:.14})
  for (const z of [-.35,.35]) for (let y=0;y<2;y++) b.rod('end.slat.'+z+'.'+y,'wood',[-.27,.25+y*.09,z],[.27,.25+y*.09,z],.011,
    {color:wood,wear:.45,dirt:.12})
  if (!b.far) for (const s of signs) for (const z of signs) b.ball('bed.corner.rivet.'+s+'.'+z,'steel',
    [s*.281,.46,z*.35],[.006,.006,.003],{color:0x89887e,n:10,wear:.57})

  b.rig='travel'
  for (const s of signs) {
    const rear=[s*m.wheelTrack*.5,wheelY,m.rearZ]
    b.rod('rear.axle.'+s,'steel',[s*.22,wheelY,m.rearZ],[s*.34,wheelY,m.rearZ],.014,{color:iron})
    wheel(b,'rear.wheel.'+s,rear,m.wheelRadius,'rearWheel.'+s)
  }
  b.rig='frontSteer'
  b.rod('steer.pivot','steel',[-.055,wheelY,m.frontZ],[.055,wheelY,m.frontZ],.022,{color:iron})
  b.ball('steer.kingpin','steel',[0,wheelY,m.frontZ],.027,{color:0x8b877b,n:14})
  b.rod('front.axle','steel',[-m.wheelTrack*.5,wheelY,m.frontZ],[m.wheelTrack*.5,wheelY,m.frontZ],.016,{color:iron})
  for (const s of signs) {
    const center=[s*m.wheelTrack*.5,wheelY,m.frontZ]
    wheel(b,'front.wheel.'+s,center,m.wheelRadius,'frontWheel.'+s)
    b.rig='frontSteer'
    b.rod('steer.arm.'+s,'steel',[s*.05,wheelY,m.frontZ],[s*.28,wheelY,m.frontZ],.009,{color:iron})
    const railA=[s*.22,.19,m.frontZ],railB=[s*.15,m.handleY,m.handleZ]
    b.rod('handle.rail.'+s,'steel',railA,railB,.012,{color:iron})
    b.lathe('handle.grip.'+s,'rubber',[[.012,-.071],[.015,-.069],[.016,-.063],[.016,.063],[.014,.069],[.012,.071]],
      {at:[s*.15,m.handleY,m.handleZ],axis:[1,0,0],n:b.detail(24,12,8),color:0x34332d,wear:.56})
  }
  b.rig='frontSteer'
  b.rod('handle.crossbar','steel',[-.15,m.handleY,m.handleZ],[.15,m.handleY,m.handleZ],.013,{color:iron})
  for (const s of signs) b.ring('steer.washer.'+s,'steel',[s*.045,.176,m.frontZ],.027,.003,{axis:[1,0,0],color:0x8f8a7d,n:18,sides:5})
}

export function milkCan(b,plan) {
  const m=plan.measures,zinc=0xb9bcb0
  b.rig='can'
  const body=[[0,.012],[m.radius*.72,.012],[m.radius*.92,.016],[m.radius,.027],
    [m.radius,.14],[m.radius*.98,.25],[m.radius*.89,.35],[m.radius*.73,.445],
    [m.radius*.63,.49],[m.radius*.635,.54],[m.radius*.68,.557],[m.radius*.70,.57],
    [m.radius*.70,.585],[m.radius*.67,.592],[m.radius*.61,.592],[m.radius*.60,.578],
    [m.radius*.58,.55],[m.radius*.55,.50],[m.radius*.68,.45],[m.radius*.82,.34],
    [m.radius*.91,.24],[m.radius*.92,.045],[m.radius*.78,.025],[0,.025]]
    b.lathe('body.sheet','zinc',body,{color:0xadafa4,n:b.detail(72,40,20),wear:.48,
      dirt:(x,y)=>y<.06?.54:y>.47?.18:.12})
  for (const y of [.035,.245,.475,.594]) b.ring('body.beading.'+y,'zinc',[0,y,0],
    y<.1?m.radius*.97:y<.3?m.radius*.982:y<.5?m.radius*.67:m.radius*.68,.0032,
    {color:0xd5d4c8,n:b.detail(64,34,18),wear:.45})
  b.ring('body.foot','steel',[0,.015,0],m.radius*.96,.005,{color:0x77786f,n:b.detail(56,28,14),wear:.68})
  if (!b.far) {
    const seam=body.slice(3,13)
    for (let i=1;i<seam.length;i++) {
      const pair=seam.slice(i-1,i+1).map(([r,y])=>[0,y,-r])
      b.rod('body.seam.'+i,'zinc',...pair,.0018,{color:0x8d9085,n:7})
    }
    for (const y of [.122,.385]) b.ring('body.roll.'+y,'zinc',[0,y,0],m.radius*(y>.3?.833:1),.0014,{color:0x9c9f94})
  }
  // A separate stamped lid sits over the rolled mouth; the handle remains clear.
  b.lathe('lid','steel',[[0,.592],[m.radius*.63,.592],[m.radius*.72,.595],
    [m.radius*.76,.601],[m.radius*.72,.607],[m.radius*.62,.607],[0,.604]],
    {color:0xa5a79c,n:b.detail(48,24,12),wear:.61})
  b.rod('lid.stem','steel',[0,.602,0],[0,.617,0],.008,{color:0x77786f})
  b.ball('lid.knob','steel',[0,.624,0],[.017,.017,.017],{color:0x77786f,n:14})
  for (const s of signs) {
    const handle=bend([[s*m.radius*.82,m.handleY-.043,0],[s*m.radius*1.15,m.handleY-.039,0],
      [s*m.radius*1.34,m.handleY-.015,0],[s*m.radius*1.34,m.handleY+.026,0],
      [s*m.radius*1.14,m.handleY+.044,0],[s*m.radius*.82,m.handleY+.039,0]],.012,4)
    b.tube('side.handle.'+s,'steel',handle,.0065,{color:0x8d9086,steps:b.detail(40,22,12),sides:8,wear:.47})
    for (const y of [m.handleY-.039,m.handleY+.039]) {
      b.rod('handle.socket.'+s+'.'+y,'steel',[s*m.radius*(y>.48?.625:.73),y,0],[s*m.radius*.82,y,0],.011,{color:0x858579})
      b.ball('handle.boss.'+s+'.'+y,'steel',[s*m.radius*.82,y,0],[.014,.014,.014],{color:0x898a81,n:12})
      b.ball('handle.rivet.'+s+'.'+y,'steel',[s*m.radius*.85,y,0],[.003,.003,.003],{color:0x62645c,n:8})
    }
  }
  b.ring('lid.hem','steel',[0,.6,0],m.radius*.74,.0022,{color:0x77786f,n:48,sides:6})
}
