import { circle, paintOf, profileGrid, signs, slot } from '../geometry.js'
import { sample } from '../math.js'
import { TAU, sheet, strip, gear, perforation, fastener, bailPath, woodGrip, lugEar, halfStones, jitter, wire } from './preserve-parts.js'

const glassTint=0xb3c9c2, rubberOrange=0xc8612c

// Seeded fruit packed in offset rings, kept clear of the glass wall.
function packFruit(b,plan,id,{layers,y0,pitch,ring,r,count},color) {
  for (let j=0;j<layers;j++) {
    const turn=j*.52+jitter(plan,id+'-turn',j,.3)
    for (let i=0;i<=count;i++) {
      const a=turn+i*TAU/count,rr=i===count?0:ring
      const k=1+jitter(plan,id+'-size',j*20+i,.16)
      b.ball(id+'.'+j+'.'+i,'paint',[rr*Math.cos(a),y0+j*pitch+jitter(plan,id+'-y',j*20+i,.003),rr*Math.sin(a)],
        [r*k,r*k*.94,r*k],{n:b.detail(12,8,6),color:sample(plan.seed,id,j,i)<.5?color[0]:color[1],wear:.05})
    }
  }
}

export function preservingJar(b,plan) {
  const m=plan.measures,R=m.radius,rim=m.rim,mo=m.mouth,n=b.detail(64,36,16)
  b.rig='fixed'
  // Moulded glass: heavy heel, sealing flange and the lower lip that the clips grip.
  b.lathe('glass.body','window',[[0,0],[R*.68,0],[R*.82,.0015],[R*.92,.006],[R*.99,.016],[R,.03],[R,rim-.023],
    [R*.976,rim-.014],[R*.92,rim-.0075],[R*.916,rim-.005],[R*1.03,rim-.0042],[R*1.044,rim-.0025],[R*1.036,rim],
    [mo+.0015,rim],[mo+.0002,rim-.0008],[mo,rim-.0025],[mo+.0002,rim-.007],[R*.85,rim-.0125],[R*.924,rim-.02],
    [R*.93,.03],[R*.91,.016],[R*.84,.0085],[R*.68,.0055],[0,.0055]],
    {n,color:glassTint,wear:.08,dirt:(x,y)=>y<.012?.45:.04})
  if (!b.far) {
    for (const s of signs) b.rod('glass.seam.'+s,'window',[s*(R+.0003),.008,0],[s*(R+.0003),rim-.024,0],.0007,{n:5,color:glassTint})
    b.ring('glass.stipple','window',[0,.0006,0],R*.6,.0006,{n:b.detail(40,24,12),sides:4,color:0x93aaa3})
  }
  // Preserved cherries in syrup with a deliberate head space under the lid.
  const f=m.fill
  b.lathe('syrup','water',[[0,.0062],[R*.82,.0062],[R*.892,.009],[R*.906,.016],[R*.92,.03],[R*.92,f-.002],[R*.91,f],[0,f]],
    {n:b.detail(48,28,12),color:0x9c4a3a})
  packFruit(b,plan,'cherry',{layers:b.detail(5,5,3),y0:.017,pitch:.02,ring:.026,r:.0103,count:6},[0x5b1020,0x74191f])
  // Orange sealing ring on the flange with its pull tongue facing the user.
  b.lathe('seal.ring','rubber',[[mo+.0015,rim],[R*1.05,rim],[R*1.056,rim+.0012],[R*1.05,rim+.0025],[mo+.0015,rim+.0025],
    [mo+.0012,rim+.0012],[mo+.0015,rim]],{n:b.detail(48,28,12),color:rubberOrange,wear:.2})
  b.plate('seal.tongue','rubber',[[-.006,-R*1.02],[.006,-R*1.02],[.0055,-R*1.18],[.003,-R*1.245],[-.003,-R*1.245],[-.0055,-R*1.18]],.0024,
    {at:[0,rim+.00125,0],rot:[-Math.PI/2,0,0],color:rubberOrange,bevel:.0004})
  // Glass lid: locating plug inside the mouth, flat seat on the ring, low dome.
  b.lathe('glass.lid','window',[[0,rim-.0005],[mo-.0025,rim-.0005],[mo-.0015,rim+.0005],[mo-.0012,rim+.0025],
    [R*1.02,rim+.0025],[R*1.044,rim+.0035],[R*1.048,rim+.006],[R*1.02,rim+.0085],[R*.88,rim+.01],[R*.5,rim+.0135],[0,m.lidTop]],
    {n,color:glassTint,wear:.12})
  // Spring clips: strap over the lid edge, hooked under the flange lip.
  const clip=strip([[.0285,.1458],[.031,.1442],[.044,.1415],[.0505,.1402],[.0535,.1386],[m.clipX-.0004,.1356],
    [m.clipX-.0004,rim-.0054],[.0478,rim-.0054]],.0008)
  for (const s of signs) {
    b.plate('clip.'+s,'steel',clip,.01,{rot:[0,s<0?Math.PI:0,0],color:0x9a9c94,bevel:.0002,wear:.55,dirt:.12})
    if (!b.far) b.rod('clip.rib.'+s,'steel',[s*.034,.1446,0],[s*.049,.1418,0],.0009,{n:5,color:0x8c8d86})
  }
}

export function bailJar(b,plan) {
  const m=plan.measures,R=m.radius,rim=m.rim,mo=m.mouth,n=b.detail(64,36,16)
  const [,hy,hz]=m.hinge,[,ly,lz]=m.latch,latchTop=ly+.0283
  b.rig='fixed'
  b.lathe('glass.body','window',[[0,0],[R*.69,0],[R*.86,.002],[R*.965,.009],[R,.022],[R,.085],[R*.974,.098],[R*.897,.11],
    [R*.8,.12],[m.neck+.0015,.128],[m.neck,.134],[m.neck+.0005,.1365],[m.neck-.0002,.1375],[m.neck-.001,ly],[m.neck-.0002,.1405],
    [m.neck+.001,.142],[m.neck+.0015,.15],[R*.784,.152],[R*.797,.1545],[R*.79,rim],[mo+.001,rim],[mo,rim-.001],[mo,rim-.004],
    [mo+.0035,rim-.01],[mo+.0035,.134],[mo+.0055,.126],[R*.75,.119],[R*.845,.11],[R*.922,.098],[R*.94,.085],[R*.94,.022],
    [R*.897,.0105],[R*.776,.0065],[0,.0055]],{n,color:glassTint,wear:.08,dirt:(x,y)=>y<.012?.45:.04})
  if (!b.far) for (const s of signs) b.rod('glass.seam.'+s,'window',[s*(R+.0003),.01,0],[s*(R+.0003),.084,0],.0007,{n:5,color:glassTint})
  // Brine and gherkins standing in a ring around a central one.
  b.lathe('brine','water',[[0,.006],[R*.76,.006],[R*.88,.0105],[R*.93,.022],[R*.93,.085],[R*.914,.098],[R*.84,.11],[.0442,m.fill],[0,m.fill]],
    {n:b.detail(48,28,12),color:0x9fa36a})
  for (let i=0;i<8;i++) {
    const a=i*TAU/7+jitter(plan,'gherkin',i,.2),rr=i===7?0:.036,len=.062+jitter(plan,'gherkin-l',i,.012)
    const x=rr*Math.cos(a),z=rr*Math.sin(a),lean=i===7?0:.004
    const lo=[x,.0145,z],hi=[x+lean*Math.cos(a),.0145+len,z+lean*Math.sin(a)],r=.0082+jitter(plan,'gherkin-r',i,.0012)
    const color=i%3?0x4c5a26:0x5d6a2e
    b.rod('gherkin.'+i,'paint',lo,hi,r,{end:r*.92,n:b.detail(12,8,6),color,wear:.04})
    b.ball('gherkin.'+i+'.lower','paint',lo,r,{n:b.detail(10,7,5),color})
    b.ball('gherkin.'+i+'.upper','paint',hi,r*.92,{n:b.detail(10,7,5),color})
  }
  if (!b.far) for (let i=0;i<9;i++) b.ball('peppercorn.'+i,'earth',[.03*Math.cos(i*2.4),.012+i*.009,.03*Math.sin(i*2.4)],.0022,{n:6,color:0x3a2a1c})
  // Neck wire: a ring in the moulded groove, back hinge yoke and two front eyes.
  b.ring('neck.wire','steel',[0,ly,0],m.neck-.001+.0013,.0013,{n:b.detail(48,24,12),sides:b.detail(6,5,4),color:0x8d8e86,wear:.3})
  for (const s of signs) {
    wire(b,'hinge.yoke.'+s,[[s*.008,ly,-(m.neck+.0003)],[s*.008,.15,-.0475],[s*.008,hy,hz]],.0011,{color:0x8d8e86})
    b.ring('latch.eye.'+s,'steel',[s*.0095,ly,lz],.0018,.0007,{axis:[1,0,0],n:b.detail(14,9,6),sides:4,color:0x8d8e86})
    b.rod('latch.eye.stem.'+s,'steel',[s*.0095,ly,Math.sqrt((m.neck+.0003)**2-.0095**2)],[s*.0095,ly,lz-.0018],.0009,{n:5,color:0x8d8e86})
  }
  b.rod('hinge.pin','steel',[-.0095,hy,hz],[.0095,hy,hz],.001,{n:6,color:0x9a9b93})
  // Lid assembly, carried by the lid rig: glass, seal, wire frame and front tab.
  b.rig='lid'
  b.lathe('seal.ring','rubber',[[mo+.001,rim],[R*.797,rim],[R*.802,rim+.0015],[R*.797,rim+.003],[mo+.001,rim+.003],[mo+.0007,rim+.0015],[mo+.001,rim]],
    {n:b.detail(48,28,12),color:rubberOrange,wear:.2})
  b.lathe('glass.lid','window',[[0,rim-.0005],[mo-.0015,rim-.0005],[mo-.0005,rim+.001],[mo,rim+.003],[R*.802,rim+.003],[R*.824,rim+.004],
    [R*.828,rim+.0065],[R*.807,rim+.0085],[R*.69,rim+.0095],[R*.52,rim+.0105],[R*.26,rim+.012],[0,m.lidTop]],{n,color:glassTint,wear:.12})
  b.ring('lid.wire','steel',[0,.167,0],.037,.0011,{n:b.detail(40,24,12),sides:b.detail(6,5,4),color:0x8d8e86,wear:.35})
  for (const x of [-.0035,.0035]) {
    b.ring('lid.eye.'+x,'steel',[x,hy,hz],.0022,.0008,{axis:[1,0,0],n:b.detail(14,9,6),sides:4,color:0x8d8e86})
    wire(b,'lid.strap.'+x,[[x,hy+.0022,hz+.0012],[x,.1668,-.044],[x,.1672,-.036]],.0009,{color:0x8d8e86,rig:'lid'})
  }
  wire(b,'lid.tab',[[-.006,.1667,.036],[-.006,.1658,.046],[-.006,.1655,.0495],[.006,.1655,.0495],[.006,.1658,.046],[.006,.1667,.036]],.0009,
    {color:0x8d8e86,rig:'lid',bend:.002})
  // Front latch: U-wire through the neck eyes, crossbar over the tab, pressed thumb plate.
  b.rig='latch'
  wire(b,'latch.bail',[[-.0075,ly,lz],[-.0118,ly,lz],[-.0118,latchTop,lz+.002],[.0118,latchTop,lz+.002],[.0118,ly,lz],[.0075,ly,lz]],.0011,
    {color:0x9a9b93,rig:'latch',bend:.003,wear:.5})
  b.plate('latch.thumb','steel',[[-.007,-(lz+.002)],[.007,-(lz+.002)],[.0065,-(lz+.008)],[.004,-(lz+.0095)],[-.004,-(lz+.0095)],[-.0065,-(lz+.008)]],.0012,
    {at:[0,latchTop+.0005,0],rot:[-Math.PI/2,0,0],color:0x9a9b93,bevel:.0003,wear:.7})
  b.rig='fixed'
}

export function stonewareCrock(b,plan) {
  const m=plan.measures,R=m.radius,n=b.detail(64,36,16),g=m.glaze
  const cream=0xd9caa5,brown=0x6b3f22
  b.rig='fixed'
  b.lathe('foot.raw','clay',[[0,.006],[.07,.006],[.074,.003],[m.foot-.006,0],[m.foot,0],[m.foot+.003,.004]],{n,color:0xb98c62,dirt:.5})
  b.lathe('body.dipped','clay',[[m.foot+.003,.004],[.094,.015],[.105,.04],[.114,.075],[R,.115],[R-.0002,g]],
    {n,color:cream,wear:.18,dirt:(x,y)=>y<.03?.5:.12})
  b.lathe('body.glazed','clay',[[R-.0002,g],[R-.001,.15],[.111,.185],[.1,.215],[.09,.236],[.087,.245],[.0885,.252],[.092,.256],
    [.093,.261],[.091,m.lip],[.084,m.lip],[.082,m.lip-.002],[m.mouth,.252],[m.mouth,m.seat],[.077,m.seat],[.0765,m.seat-.003],
    [.077,.236],[.0845,.218],[.0965,.19],[.104,.155],[.106,.115],[.102,.075],[.093,.04],[.083,.02],[.07,.013],[0,.012]],
    {n,color:brown,wear:(x,y)=>y>m.lip-.004?.7:.15,dirt:.08})
  // The dipped glaze ends in a wavering runny edge.
  const k=b.detail(96,48,24)
  b.tube('glaze.edge','clay',Array.from({length:k},(_,i)=>{
    const a=i*TAU/k,drip=Math.max(0,Math.sin(13*a+1.3))**6*.008
    const y=g+.0035*Math.sin(7*a+.4)-drip,r=y<.115?R+.0008:R+.0006-(y-.115)*.04
    return [r*Math.cos(a),y,r*Math.sin(a)]
  }),.0016,{closed:true,steps:k,sides:b.detail(6,4,3),color:brown})
  if (!b.far) for (const y of [.172,.178]) b.ring('groove.'+y,'clay',[0,y,0],.1125,.0008,{n:b.detail(64,32,16),sides:4,color:0x4d2c18})
  for (const s of signs) {
    const h=m.handleY,x0=.097,reach=m.handleReach
    b.tube('handle.'+s,'clay',[[s*x0,h+.009,-.033],[s*.122,h+.006,-.03],[s*(reach-.002),h+.001,-.014],[s*reach,h,0],
      [s*(reach-.002),h+.001,.014],[s*.122,h+.006,.03],[s*x0,h+.009,.033]],.0075,
      {steps:b.detail(24,14,8),sides:b.detail(10,7,5),color:brown,wear:.55})
    for (const z of signs) b.ball('handle.join.'+s+'.'+z,'clay',[s*.1,h+.009,z*.033],[.011,.012,.011],{n:b.detail(10,7,5),color:brown})
  }
  // Loose lid inside the deep lip, resting on the inner seat ledge.
  b.lathe('lid','clay',[[0,m.seat+.006],[.07,m.seat+.006],[.072,m.seat+.003],[.0745,m.seat],[m.mouth-.0012,m.seat],
    [m.mouth-.0008,m.seat+.002],[m.mouth-.0012,m.seat+.0075],[.078,m.seat+.01],[.06,m.seat+.016],[.035,m.seat+.021],
    [.02,m.seat+.024],[.016,m.seat+.028],[.017,m.seat+.034],[.021,m.seat+.039],[.02,m.lidTop-.002],[.012,m.lidTop-.0005],[0,m.lidTop]],
    {n:b.detail(56,32,14),color:brown,wear:(x,y)=>y>m.lidTop-.008?.75:.2})
}

export function preservingPan(b,plan) {
  const m=plan.measures,R=m.radius,rim=m.rim,n=b.detail(72,40,18),alu=0xc4c5bd
  const wall=y=>m.base+(R-.005-m.base)*(y-.012)/(rim-.004-.012)
  b.rig='fixed'
  // Thick impact-bonded base disc under a spun, flared body.
  b.lathe('base.disc','steel',[[0,0],[m.base-.016,0],[m.base-.012,.0008],[m.base-.01,.004],[0,.004]],
    {n,color:0x8f8f88,wear:.4,dirt:(x,y)=>y<.002?.85:.4})
  b.lathe('body','steel',sheet([[0,.004],[m.base-.012,.004],[m.base-.004,.006],[m.base,.012],[R-.005,rim-.004],[R-.002,rim]],.0016),
    {n,color:alu,wear:.38,dirt:(x,y,z,ny)=>y<.03?.55:ny>.5?.25:.12})
  b.ring('rim.roll','steel',[0,rim+.0005,0],R-.0005,.0032,{n,sides:b.detail(8,6,4),color:0xd2d3cb,wear:.6})
  if (!b.far) {
    b.ring('base.step','steel',[0,.0008,0],m.base-.03,.0007,{n:b.detail(56,30,14),sides:4,color:0x77776f})
    // Set jam has left a dark tide line on the inside wall.
    b.ring('jam.tide','paint',[0,.05,0],wall(.05)-.0019,.0011,{n:b.detail(64,32,16),sides:4,color:0x5a1a1a})
  }
  // Pinched pouring lip worked out of the front rim.
  b.plate('pour.lip','steel',[[-.05,-.006],[.05,-.006],[.05,0],[.03,.012],[.012,.03],[0,.036],[-.012,.03],[-.03,.012],[-.05,0]],.0016,
    {bevel:.0003,color:alu,wear:.55,warp:(x,y,z)=>[x,rim-.002+3*x*x+.1*y+z,Math.sqrt((R-.004)**2-x*x)+y]})
  for (const s of signs) lugEar(b,plan,'lug.'+s,s,[s*(m.bailWidth-.006),m.bailY,0],s*wall(m.bailY))
  // Galvanised bail with a turned grip; the hoop ends hook through the lug eyes.
  b.rig='bail'
  wire(b,'bail.hoop',bailPath(m.bailWidth,m.bailY,m.bailRise).map(([x,y,z],i,a)=>i===0||i===a.length-1?[x*(m.bailWidth-.009)/(m.bailWidth-.012),y,z]:[x,y,z]),
    .0025,{slot:'zinc',color:0xa9aca3,rig:'bail',bend:.01,wear:.5})
  woodGrip(b,'bail.grip',[0,m.bailY+m.bailRise,0],[1,0,0],.09,.011,{rig:'bail'})
  for (const s of signs) b.ring('bail.ferrule.'+s,'steel',[s*.046,m.bailY+m.bailRise-.0005,0],.0085,.0016,
    {axis:[1,0,0],n:b.detail(18,10,6),sides:4,color:0x8c8d86,rig:'bail'})
  b.rig='fixed'
}

export function cabbageCutter(b,plan) {
  const m=plan.measures,top=m.batten+m.board,half=m.length/2,w=m.width/2,[,z0,z1]=m.window,inner=m.window[0]/2
  const beech=0xc29a66,worn=0xa47a4a
  const stain=(x,y,z)=>Math.abs(z-(z0+z1)/2)<.12?.45:.12
  b.rig='fixed'
  for (const s of signs) b.box('batten.'+s,'wood',[0,m.batten/2,s*m.length*.42],[m.width,m.batten,.04],{color:worn,radius:.003,dirt:.4})
  // The bed is framed around a real cutting window; local plate +y is world -z.
  const bed={at:[0,m.batten+m.board/2,0],rot:[-Math.PI/2,0,0],bevel:.0015,color:beech,wear:.42,dirt:stain}
  b.plate('bed.front','wood',[[-w,-z1],[w,-z1],[w,-half],[-w,-half]],m.board,bed)
  b.plate('bed.back','wood',[[-w,-z0],[-w,half],[w,half],[w,-z0]],m.board,{...bed,holes:[circle(.008,b.detail(16,10,6),0,half-.013)]})
  for (const s of signs) b.plate('bed.strip.'+s,'wood',[[s*inner,-z0],[s*w,-z0],[s*w,-z1],[s*inner,-z1]].map(([x,y])=>[x,y]),m.board,bed)
  for (const s of signs) b.box('rail.'+s,'wood',[s*(w-m.rail[0]/2),top+m.rail[1]/2,0],[m.rail[0],m.rail[1],m.length],
    {color:0xb58a55,radius:.003,wear:(x,y)=>y>top+m.rail[1]-.004?.6:.3})
  for (const s of signs) b.box('stop.'+s,'wood',[0,top+.006,s*(half-.035)],[m.width-2*m.rail[0],.012,.016],{color:worn,radius:.002})
  // Three skewed blades let into rebates, flush with the bed; only the edges stand proud.
  const skew=Math.tan(.21),zc=(z0+z1)/2
  for (let i=0;i<3;i++) {
    const c=zc+(i-1)*.024,e=.075
    b.plate('blade.'+i,'steel',[[-e,-(c-skew*e-.009)],[e,-(c+skew*e-.009)],[e,-(c+skew*e+.009)],[-e,-(c-skew*e+.009)]],.0012,
      {at:[0,top-.0006,0],rot:[-Math.PI/2,0,0],bevel:.0002,color:0x9fa29c,wear:.3,dirt:.25})
    const edge=.06
    b.rod('blade.edge.'+i,'steel',[-edge,top+.0004,c-skew*edge-.009],[edge,top+.0004,c+skew*edge-.009],.0008,{n:5,color:0xd8dad3,wear:.1})
    for (const s of signs) b.lathe('blade.screw.'+i+'.'+s,'steel',[[0,0],[.0028,0],[.0026,.0004],[0,.0004]],
      {at:[s*.07,top+.0001,c+s*skew*.07],n:b.detail(10,7,5),color:0x8b8a80})
  }
  if (!b.far) for (const s of signs) for (const x of signs) b.lathe('bed.screw.'+s+'.'+x,'steel',[[0,0],[.003,0],[.0028,.0004],[0,.0004]],
    {at:[x*.04,top+.0001,s*m.length*.42],n:b.detail(10,7,5),color:0x77766c,dirt:.4})
  // Open-bottomed carriage riding between the rails on the side strips.
  b.rig='carriage'
  const [bw,bh,bd]=m.box,y=top+.0005+bh/2,z=m.start,t=.01
  const edgeWear=(x,yy)=>yy>top+bh-.006?.75:.3
  for (const s of signs) b.box('carriage.side.'+s,'wood',[s*(bw/2-t/2),y,z],[t,bh,bd],{color:beech,radius:.002,wear:edgeWear,rig:'carriage'})
  for (const s of signs) b.box('carriage.end.'+s,'wood',[0,y,z+s*(bd/2-t/2)],[bw-2*t,bh,t],{color:worn,radius:.002,wear:edgeWear,rig:'carriage'})
  if (!b.far) for (const s of signs) for (const e of signs) for (const k of [.3,.75]) {
    b.ball('carriage.nail.'+s+'.'+e+'.'+k,'steel',[s*bw/2,top+bh*k,z+e*(bd/2-t/2)],[.0012,.0014,.0014],{n:6,color:0x55534c,rig:'carriage'})
  }
  b.lathe('carriage.knob','wood',[[0,0],[.009,0],[.011,.006],[.008,.013],[.012,.021],[.01,.025],[0,.026]],
    {at:[0,top+bh*.68,z+bd/2],axis:[0,0,1],n:b.detail(18,12,7),color:0x8a6238,wear:.7,rig:'carriage'})
  b.rig='fixed'
}

function wicker(t,m) {
  const r=m.base+(m.radius-m.base)*t**.85+.01*Math.sin(Math.PI*t)
  return [r,.02+(m.height-.02)*t]
}

export function pickingBasket(b,plan) {
  const m=plan.measures,rods=b.detail(28,20,12),rows=b.detail(22,16,10),steps=b.detail(64,36,20)
  b.rig='fixed'
  // Ground rings keep a multiple of four sides so their lowest vertex meets y=0.
  b.ring('foot.hoop','wood',[0,.009,0],m.base*.95,.009,{n:steps,sides:b.detail(8,8,4),color:0x7f5a33,dirt:.6,wear:.5})
  b.plate('floor','wood',circle(m.base,b.detail(48,28,14)),.008,{at:[0,.016,0],rot:[-Math.PI/2,0,0],color:0x9a6f40,bevel:.001,dirt:.3})
  for (let i=0;i<8;i++) {
    const a=i*Math.PI/8
    b.rod('floor.spoke.'+i,'wood',[-Math.cos(a)*m.base*.94,.0207,-Math.sin(a)*m.base*.94],[Math.cos(a)*m.base*.94,.0207,Math.sin(a)*m.base*.94],
      .0026,{n:b.detail(7,5,4),color:i%2?0xa77845:0x8c6239})
  }
  for (let i=0;i<rods;i++) {
    const a=i*TAU/rods
    b.tube('stake.'+i,'wood',Array.from({length:9},(_,j)=>{const [r,y]=wicker(j/8*.97,m);return [r*Math.cos(a),y,r*Math.sin(a)]}),.0034,
      {steps:b.detail(22,12,8),sides:b.detail(6,5,4),color:i%3?0x8f663a:0xa57a47,wear:.4})
  }
  for (let row=0;row<rows;row++) {
    const t=.03+row*.9/(rows-1),[r,y]=wicker(t,m)
    b.tube('weave.'+row,'wood',Array.from({length:64},(_,i)=>{
      const a=i*TAU/64,out=.003*Math.sin(a*rods/2+row*Math.PI)
      return [(r+out)*Math.cos(a),y,(r+out)*Math.sin(a)]
    }),.0029,{closed:true,steps,sides:b.detail(6,5,4),color:row%2?0xa77845:0x8b6138,wear:.42,dirt:.12})
  }
  // Rolled border, bound with a spiral wrap.
  b.ring('border','wood',[0,m.height,0],m.radius+.002,.008,{n:steps,sides:b.detail(8,6,4),color:0x8a6036,wear:.55})
  if (!b.far) {
    const k=b.detail(240,120,0)
    b.tube('border.wrap','wood',Array.from({length:k},(_,i)=>{
      const a=i*TAU/k,w=a*36,rr=m.radius+.002+.0085*Math.cos(w)
      return [rr*Math.cos(a),m.height+.0085*Math.sin(w),rr*Math.sin(a)]
    }),.0022,{closed:true,steps:k,sides:4,color:0x6f4b2a,wear:.6})
  }
  // Wire staples woven into the wall carry the bail eyes.
  const [wr]=wicker((m.bailY-.02)/(m.height-.02),m)
  for (const s of signs) {
    const x=s*(m.bailWidth-.006)
    b.ring('ear.eye.'+s,'zinc',[x,m.bailY,0],.0042,.0014,{axis:[1,0,0],n:b.detail(16,10,6),sides:4,color:0x9b9e95})
    for (const z of signs) b.rod('ear.staple.'+s+'.'+z,'zinc',[x,m.bailY-.004,0],[s*(wr-.002),m.bailY-.012,z*.007],.0013,{n:5,color:0x9b9e95})
  }
  b.rig='bail'
  const top=m.bailY+m.bailRise
  wire(b,'bail.hoop',bailPath(m.bailWidth,m.bailY,m.bailRise).map(([x,y,z],i,a)=>i===0||i===a.length-1?[x*(m.bailWidth-.009)/(m.bailWidth-.012),y,z]:[x,y,z]),
    .0028,{slot:'zinc',color:0x9fa29a,rig:'bail',bend:.01,wear:.45})
  for (const s of signs) woodGrip(b,'bail.grip.'+s,[s*.033,top,0],[1,0,0],.042,.012,{rig:'bail'})
  // Picking hook for a ladder rung or branch, looped round the bare wire between the grips.
  b.ring('hook.eye','steel',[0,top,0],.0047,.0016,{axis:[1,0,0],n:b.detail(16,10,6),sides:4,color:0x6c6d66,rig:'bail'})
  wire(b,'hook',[[0,top+.0047,0],[0,top+.035,0],[0,top+.053,.008],[0,top+.055,.022],[0,top+.045,.031],[0,top+.035,.029]],.0025,
    {color:0x6c6d66,rig:'bail',bend:.008,wear:.6})
  b.rig='fixed'
}

const saltGlaze=0x8b8578, stoneBrown=0x5a4330, cobalt=0x3c5378

export function fermenter(b,plan) {
  const m=plan.measures,R=m.radius,[c0,c1]=m.channel,cy=m.channelY,n=b.detail(72,40,18)
  b.rig='fixed'
  b.lathe('foot.raw','clay',[[0,.008],[.12,.008],[.126,.004],[.13,0],[.137,0],[.141,.005]],{n,color:0xa8875f,dirt:.55})
  b.lathe('body.outer','clay',[[.141,.005],[.146,.03],[R,.08],[R,.24],[R-.002,.27],[R-.004,.29],[R-.003,.3],[R,.31],[R+.001,m.lip-.005],[R-.001,m.lip]],
    {n,color:saltGlaze,wear:(x,y)=>y>m.lip-.004?.7:.2,dirt:(x,y)=>y<.04?.5:.15})
  // Water channel between the outer wall and the inner collar, then the glazed interior.
  b.lathe('body.inner','clay',[[R-.001,m.lip],[c1,m.lip-.002],[c1,.31],[c1-.002,cy],[c0+.0025,cy],[c0+.0005,cy+.003],[c0,.325],
    [c0-.0015,.33],[.116,.33],[.115,.325],[.114,.3],[.118,.29],[.128,.27],[.136,.24],[.137,.08],[.133,.035],[.124,.022],[0,.02]],
    {n,color:stoneBrown,dirt:(x,y,z)=>y<cy+.01&&Math.hypot(x,z)>.11?.5:.2})
  b.lathe('seal.water','water',[[c0+.0004,cy+.0003],[c1-.0004,cy+.0003],[c1-.0004,m.water],[c0+.0004,m.water],[c0+.0004,cy+.0003]],
    {n:b.detail(56,32,14),color:0x6d8c84})
  for (const y of [.2,.21]) b.ring('band.'+y,'clay',[0,y,0],R+.0003,.0012,{n,sides:4,color:cobalt})
  if (!b.far) {
    const k=b.detail(160,80,0)
    b.tube('band.wave','clay',Array.from({length:k},(_,i)=>{
      const a=i*TAU/k
      return [(R+.0004)*Math.cos(a),.225+.005*Math.sin(a*12),(R+.0004)*Math.sin(a)]
    }),.0011,{closed:true,steps:k,sides:4,color:cobalt})
  }
  for (const s of signs) {
    const r=m.handleReach
    b.plate('handle.'+s,'clay',[[.142,-.045],[.16,-.044],[.17,-.035],[r,-.016],[r,.016],[.17,.035],[.16,.044],[.142,.045]].map(([x,y])=>[s*x,y]),.018,
      {at:[0,m.handleY+.009,0],rot:[-Math.PI/2,0,0],bevel:.003,color:saltGlaze,wear:.6})
  }
  // Fermenting cabbage under the split weight stones.
  b.lathe('kraut','cloth',[[0,.183],[.134,.183],[.134,.186],[.12,.19],[.06,.194],[0,.196]],{n:b.detail(48,28,12),color:0xcfc89a})
  halfStones(b,'stone',.118,.02,.005,.016,.01,[0,.1935,0],{color:saltGlaze,wear:.3})
  // Inverted lid: its skirt stands in the water seal; lifted by the turned knob.
  b.rig='lid'
  b.lathe('lid','clay',[[0,.346],[.1,.341],[.124,.337],[.1295,.334],[.1295,.31],[.1325,.3085],[.1355,.31],[.1355,.336],[.136,.342],
    [.13,.35],[.1,.358],[.05,.363],[.03,.365],[.025,.37],[.027,.38],[.032,.386],[.03,.391],[.02,.393],[0,m.lidTop]],
    {n:b.detail(64,36,16),color:saltGlaze,wear:(x,y)=>y>.385?.8:.2,dirt:(x,y)=>y<.33?.4:.1})
  b.rig='fixed'
}

export function pickleWeight(b,plan) {
  const m=plan.measures,bevel=b.near?.0024:0
  b.rig='fixed'
  halfStones(b,'stone',m.radius,m.thickness,m.gap,m.hole,m.notch,[0,0,0],{color:saltGlaze,wear:.45,dirt:(x,y)=>y<.004?.6:.15})
  for (const s of signs) {
    const z=s*m.gap*.5,k=b.detail(48,28,12)
    // Glaze pooled around the lift hole.
    const lip=Array.from({length:k/2+1},(_,i)=>{
      const a=i*2*Math.PI/k,r=m.hole+.004
      return [r*Math.cos(a),m.thickness-.0008,z+s*r*Math.sin(a)]
    })
    b.tube('lip.'+s,'clay',lip,.0015,{steps:k/2,sides:6,color:0x866342,wear:.7})
    // Pressed arc follows the rim. Leave the gripping notch clear.
    for (const side of signs) {
      const arc=Array.from({length:k/2+1},(_,i)=>{
        const a=.1+i*2/k*1.25,r=m.radius-.014
        return [side*r*Math.cos(a),m.thickness-.0008,z+s*r*Math.sin(a)]
      })
      b.tube('rib.'+s+'.'+side,'clay',arc,.0016,{steps:k/2,sides:6,color:0x987754,wear:.56})
    }
    // Unglazed contact ridge left by stacking the stones in the kiln.
    b.tube('foot.'+s,'clay',Array.from({length:k+1},(_,i)=>{
      const a=.12+i*(Math.PI-.24)/k,r=m.radius-.019
      return [r*Math.cos(a),.0008,z+s*r*Math.sin(a)]
    }),.0012,{steps:k,sides:5,color:0x855937,dirt:.31})
    // Brine has left a pale salt line round the upper edge and a crust on top.
    b.tube('brine.line.'+s,'earth',Array.from({length:k+1},(_,i)=>{
      const a=.25+i*(Math.PI-.5)/k
      const d=Math.abs(a-Math.PI/2),w=m.notch/m.radius
      const r=m.radius+bevel-(d<w?m.notch*.5*Math.cos(d/w*Math.PI/2):0)
      return [r*Math.cos(a),m.thickness*(.62+.04*Math.sin(6*a)),z+s*r*Math.sin(a)]
    }),.0007,{steps:k,sides:4,color:0xd8d2c2})
    if (!b.far) for (let i=0;i<9;i++) {
      const a= .35+i*.30+jitter(plan,'crust',i+(s>0?5:0),.2),r=m.radius*(.45+.3*sample(plan.seed,'crust-r',i,s))
      b.ball('salt.crust.'+s+'.'+i,'earth',[r*Math.cos(a),m.thickness,z+s*r*Math.sin(a)],[.001+.0025*sample(plan.seed,'salt',i,s),.0005,.0015],
        {n:6,rot:[0,a,0],color:0xe1dccd})
    }
  }
}

export function honeyPot(b,plan) {
  const m=plan.measures,n=b.detail(56,32,14),glaze=0x8a5a2b,mo=m.mouth
  b.rig='fixed'
  b.lathe('foot.raw','clay',[[0,.004],[.03,.004],[.035,.0015],[.038,0],[.043,0],[.046,.004]],{n,color:0xb48a63,dirt:.5})
  b.lathe('pot','clay',[[.046,.004],[.052,.015],[.057,.035],[m.radius,.05],[.055,.068],[.049,.08],[.0445,.088],[.0445,.094],[.046,.096],
    [.0455,m.lip],[mo+.0005,m.lip],[mo,.096],[mo,.09],[.036,m.seat],[.0355,.087],[.038,.08],[.0465,.068],[.05,.05],[.049,.035],[.045,.017],
    [.035,.01],[0,.009]],{n,color:glaze,wear:(x,y)=>y>m.lip-.003?.65:.15,dirt:.12})
  if (!b.far) for (const [y,r] of [[.03,.0558],[.04,.0574],[.06,.0569]]) b.ring('throw.rib.'+y,'clay',[0,y,0],r,.0009,{n,sides:4,color:0x74481f})
  b.lathe('honey','water',[[0,.0095],[.034,.0095],[.044,.016],[.0485,.035],[.0495,.05],[.046,.066],[.0455,m.fill],[0,m.fill]],{n:b.detail(40,24,12),color:0xc98b25})
  // Lid notched at +X for the dipper; locating flange inside the lip.
  const notch=(r,cut)=>{
    const a0=Math.asin(.006/r),k=b.detail(48,28,12),out=[]
    for (let i=0;i<=k;i++) {const a=a0+i*(TAU-2*a0)/k;out.push([r*Math.cos(a),r*Math.sin(a)])}
    if (cut) {
      const a1=Math.asin(.006/cut)
      for (let i=k;i>=0;i--) {const a=a1+i*(TAU-2*a1)/k;out.push([cut*Math.cos(a),cut*Math.sin(a)])}
    } else out.push([.026,-.006],[.026,.006])
    return out
  }
  b.plate('lid.cap','clay',notch(.047),.005,{at:[0,m.lip+.0025,0],rot:[-Math.PI/2,0,0],bevel:.0012,color:glaze,wear:.35})
  b.plate('lid.flange','clay',notch(mo-.001,.033),.008,{at:[0,m.lip-.004,0],rot:[-Math.PI/2,0,0],bevel:.0008,color:glaze})
  b.lathe('lid.knob','clay',[[0,m.lip+.005],[.008,m.lip+.005],[.006,m.lip+.009],[.009,m.lip+.013],[.008,m.lidTop-.0005],[0,m.lidTop]],
    {n:b.detail(24,14,8),color:glaze,wear:.7})
  // Turned wooden dipper resting in the honey, handle out through the notch.
  const d=[Math.sin(m.dipperTilt),Math.cos(m.dipperTilt),0],H=m.dipperBase,at=k=>H.map((v,i)=>v+d[i]*k)
  const head=[[0,-.022],[.006,-.022],[.0095,-.019]]
  for (let i=0;i<5;i++) head.push([.0125,-.016+i*.0075],[.0085,-.0125+i*.0075])
  head.push([.0125,.0215],[.006,.024],[.0038,.026],[0,.026])
  b.lathe('dipper.head','wood',head,{at:H,axis:d,n:b.detail(20,12,7),color:0xb48a55,dirt:.3})
  b.rod('dipper.handle','wood',at(.026),at(m.dipperLength-.006),.0036,{end:.0042,n:b.detail(12,8,6),color:0xa77c4b,wear:.55})
  b.ball('dipper.end','wood',at(m.dipperLength-.005),.0055,{n:b.detail(12,8,6),color:0x9a7043,wear:.7})
}

export function flourTin(b,plan) {
  const m=plan.measures,R=m.radius,[,hy,hz]=m.hinge,n=b.detail(64,36,16),cream=0xeee3c8,finish=paintOf(plan)
  b.rig='fixed'
  b.ring('bottom.seam','steel',[0,.0035,0],R-.0005,.0035,{n,sides:b.detail(8,8,4),color:0x8d8b82,wear:.7,dirt:.6})
  b.lathe('body','enamel',sheet([[0,.006],[R-.002,.006],[R,.008],[R,m.body],[R-.002,m.body+.002],[m.collar,m.body+.004],[m.collar,m.rim]],.0006,false),
    {n,color:cream,wear:(x,y)=>y>.06&&y<.12?.25:.4,dirt:(x,y)=>y<.02?.5:.1})
  b.ring('rim.bead','steel',[0,m.rim,0],m.collar-.0003,.0012,{n,sides:4,color:0xa9a9a0})
  b.lathe('band','paint',[[R+.0002,.07],[R+.0002,.11]],{n,color:finish,wear:.5})
  for (const y of [.03,.15]) b.ring('stripe.'+y,'paint',[0,y,0],R+.0002,.0009,{n,sides:4,color:finish})
  b.rod('side.seam','enamel',[-(R+.0004),.009,0],[-(R+.0004),m.body-.001,0],.0009,{n:5,color:0xe2d6b8})
  // Back hinge: riveted strap, two fixed knuckles and a through pin.
  b.plate('hinge.strap','steel',strip([[R+.0004,.15],[R+.0004,m.body],[R+.0026,.18],[-hz-.001,hy-.0035]],.0008),.03,
    {rot:[0,Math.PI/2,0],bevel:.0002,color:0xb1b0a6,wear:.4})
  for (const x of [-.008,.008]) fastener(b,plan,'strap.'+x,[x,.158,-(R+.0011)],[0,0,-1],.0022)
  for (const s of signs) b.rod('hinge.knuckle.'+s,'steel',[s*.0075,hy,hz],[s*.017,hy,hz],.0028,{n:b.detail(12,8,6),color:0xb1b0a6})
  b.rod('hinge.pin','steel',[-.0185,hy,hz],[.0185,hy,hz],.0011,{n:6,color:0x8a8980})
  for (const s of signs) b.ball('hinge.pin.head.'+s,'steel',[s*.0186,hy,hz],[.0008,.0018,.0018],{n:8,color:0x8a8980})
  // Flour with a half-buried tin scoop.
  b.lathe('flour','paper',[[0,m.flour-.004],[R-.0012,m.flour-.004],[R-.0012,m.flour-.001],[.06,m.flour+.001],[.03,m.flour+.004],[0,m.flour+.006]],
    {n:b.detail(40,24,12),color:0xf1ece0})
  b.lathe('scoop','steel',sheet([[0,0],[.021,0],[.022,.001],[.022,.05]],.0005),{at:[-.03,m.flour,.01],axis:[1,0,0],n:b.detail(28,16,8),color:0xc3c4bd,wear:.3})
  b.rod('scoop.handle','steel',[-.031,m.flour+.012,.01],[-.07,m.flour+.018,.01],.003,{n:b.detail(8,6,4),color:0xb3b4ad,wear:.5})
  // Lid: deep skirt over the beaded collar, front lift tab and the moving knuckle.
  b.rig='lid'
  b.lathe('lid','enamel',sheet([[R+.0015,.178],[R+.0015,m.lidTop-.003],[R-.001,m.lidTop],[0,m.lidTop]],.0006,false),
    {n,color:cream,wear:(x,y,z)=>z>R*.7?.7:.3})
  b.ring('lid.bead','steel',[0,.1785,0],R+.0013,.0011,{n,sides:4,color:0xa9a9a0})
  b.ring('lid.stripe','paint',[0,.188,0],R+.0017,.0009,{n,sides:4,color:finish})
  if (!b.far) for (const r of [.05,.062]) b.ring('lid.rib.'+r,'enamel',[0,m.lidTop+.0001,0],r,.0006,{n,sides:4,color:0xe6dabd})
  b.plate('lid.tab','steel',[[-.012,-(R+.001)],[.012,-(R+.001)],[.009,-(R+.009)],[-.009,-(R+.009)]],.0007,
    {at:[0,.1795,0],rot:[-Math.PI/2,0,0],bevel:.0002,color:0xb1b0a6,wear:.85})
  b.plate('lid.strap','steel',strip([[R+.0019,.198],[R+.0019,.189],[-hz-.0028,hy+.0008]],.0008),.013,
    {rot:[0,Math.PI/2,0],bevel:.0002,color:0xb1b0a6,wear:.4})
  b.rod('lid.knuckle','steel',[-.007,hy,hz],[.007,hy,hz],.0028,{n:b.detail(12,8,6),color:0xb1b0a6})
  fastener(b,plan,'lid.strap',[0,.194,-(R+.0027)],[0,0,-1],.002)
  b.rig='fixed'
}

export function breadBox(b,plan) {
  const m=plan.measures,W=m.width/2,D=m.depth/2,y0=m.feet,[,py,pz]=m.pivot,A=m.arc,Rl=m.lidRadius,top=m.height,t=.0009
  const finish=paintOf(plan),cream=0xe9dfc6,arcSteps=b.detail(24,14,8)
  const paint={color:finish,wear:.3,dirt:(x,y)=>y<.03?.45:.1}
  b.rig='fixed'
  for (const s of signs) for (const f of signs) b.ball('foot.'+s+'.'+f,'rubber',[s*(W-.03),y0/2,f*(D-.03)],[.012,y0/2,.012],
    {n:b.detail(12,8,6),color:0x2e2c28})
  // Side panels: flat back and top, quarter-round front matching the lid.
  const side=[[D,y0],[-D,y0],[-D,py]]
  for (let i=0;i<=arcSteps;i++) {const a=Math.PI/2-i*Math.PI/2/arcSteps;side.push([-(pz+A*Math.sin(a)),py+A*Math.cos(a)])}
  side.push([D,top])
  for (const s of signs) b.plate('side.'+s,'paint',side,t,{at:[s*(W-t/2),0,0],rot:[0,Math.PI/2,0],bevel:.0002,...paint})
  b.plate('bottom','paint',[[-W,-D],[W,-D],[W,D],[-W,D]],t,{at:[0,y0+t/2,0],rot:[-Math.PI/2,0,0],bevel:.0002,...paint})
  b.plate('top','paint',[[-W,D],[W,D],[W,-pz],[-W,-pz]],t,{at:[0,top-t/2,0],rot:[-Math.PI/2,0,0],bevel:.0002,...paint})
  b.plate('apron','paint',[[-W,y0],[W,y0],[W,py-.002],[-W,py-.002]],t,{at:[0,0,D-t/2],bevel:.0002,...paint,wear:.45})
  // Ventilated back panel keeps the crust from sweating.
  const vents=b.far?[]:Array.from({length:18},(_,i)=>circle(.003,b.detail(10,8,0),-.12+(i%9)*.03,top-.03-Math.floor(i/9)*.012))
  b.plate('back','paint',[[-W,y0],[W,y0],[W,top],[-W,top]],t,{at:[0,0,-D+t/2],bevel:.0002,holes:vents,...paint})
  b.rod('apron.bead','paint',[-W,py-.002,D-.0012],[W,py-.002,D-.0012],.002,{n:b.detail(10,7,5),...paint,wear:.7})
  for (const s of signs) {
    b.rod('seam.bottom.'+s,'paint',[s*(W-.0012),y0+.0012,-D],[s*(W-.0012),y0+.0012,D],.0012,{n:b.detail(6,5,4),...paint})
    b.rod('seam.back.'+s,'paint',[s*(W-.0012),y0,-D+.0012],[s*(W-.0012),top,-D+.0012],.0012,{n:b.detail(6,5,4),...paint})
    b.rod('seam.top.'+s,'paint',[s*(W-.0012),top-.0012,-D],[s*(W-.0012),top-.0012,pz],.0012,{n:b.detail(6,5,4),...paint})
    b.ring('pivot.washer.'+s,'steel',[s*(W+.0012),py,pz],.0055,.0012,{axis:[1,0,0],n:b.detail(16,10,6),sides:4,color:0xa5a69e})
    fastener(b,plan,'pivot.'+s,[s*(W+.0014),py,pz],[s,0,0],.0042)
  }
  // A crusty loaf on the floor and a few crumbs.
  b.ball('loaf','clay',[0,y0+t+.055,-.03],[.09,.055,.075],{n:b.detail(28,16,10),color:0x8a5a2e,
    shade:(x,y)=>y>y0+.08?.82:1,dirt:.2})
  for (let i=0;i<3;i++) b.tube('loaf.slash.'+i,'clay',[[-.05,y0+.1,-.06+i*.03],[0,y0+.112,-.052+i*.03],[.05,y0+.1,-.044+i*.03]],.004,
    {steps:b.detail(12,6,3),sides:b.detail(6,4,3),color:0xc7975a})
  if (!b.far) for (let i=0;i<7;i++) b.ball('crumb.'+i,'clay',[jitter(plan,'crumb-x',i,.3),y0+t+.0015,.06+jitter(plan,'crumb-z',i,.08)],
    [.003,.0015,.0025],{n:6,color:0x9a6a38})
  // Roll-over lid: a cylindrical shell with quarter-disc cheeks pivoting inside the side panels.
  b.rig='lid'
  const xs=W-.0035,k=b.detail(32,18,10),rows=[]
  for (const x of [-xs,xs]) {
    const row=[]
    for (let i=0;i<=k;i++) {const a=i*Math.PI/2/k;row.push([x,py+Rl*Math.cos(a),pz+Rl*Math.sin(a)])}
    for (let i=k;i>=0;i--) {const a=i*Math.PI/2/k;row.push([x,py+(Rl-.0008)*Math.cos(a),pz+(Rl-.0008)*Math.sin(a)])}
    rows.push(row)
  }
  b.add('lid.shell','enamel',profileGrid(rows),{color:cream,wear:(x,y,z)=>z>pz+Rl*.85?.75:.3,dirt:.08})
  const cheek=[[-pz,py]]
  for (let i=0;i<=k;i++) {const a=i*Math.PI/2/k;cheek.push([-(pz+(Rl-.001)*Math.sin(a)),py+(Rl-.001)*Math.cos(a)])}
  for (const s of signs) b.plate('lid.cheek.'+s,'enamel',cheek,.0008,{at:[s*xs,0,0],rot:[0,Math.PI/2,0],bevel:.0002,color:cream})
  for (const s of signs) {
    b.rod('pull.post.'+s,'steel',[s*.05,py+.007,pz+Rl-.001],[s*.05,py+.007,pz+Rl+.011],.0025,{n:b.detail(10,6,4),color:0xc9cac4})
    b.ball('pull.end.'+s,'steel',[s*.05,py+.007,pz+Rl+.011],.0042,{n:b.detail(10,7,5),color:0xc9cac4})
  }
  b.rod('pull.bar','steel',[-.05,py+.007,pz+Rl+.011],[.05,py+.007,pz+Rl+.011],.004,{n:b.detail(14,8,6),color:0xc9cac4,wear:.85})
  b.rig='fixed'
}

export function jamFunnel(b,plan) {
  const m=plan.measures,mo=m.mouth,th=m.throat,nk=m.neck,h=m.height,n=b.detail(56,32,14)
  const white=0xf0ece0,blue=0x2d4b7a,[ir,iy,top]=m.insert
  const cone=y=>th+(mo-th)*(y-nk)/(h-.003-nk)
  b.rig='fixed'
  b.lathe('funnel','enamel',sheet([[th,0],[th,nk],[mo,h-.003],[mo+.002,h]],.0008),{n,color:white,wear:.3,dirt:(x,y)=>y<.02?.4:.08})
  b.ring('rim','enamel',[0,h-.0005,0],mo+.0015,.0022,{n,sides:b.detail(8,6,4),color:blue,wear:.6})
  b.ring('spout.edge','enamel',[0,.0012,0],th+.0004,.0012,{n:b.detail(40,24,12),sides:4,color:blue,wear:.7})
  b.ring('throat.seam','enamel',[0,nk,0],th+.0002,.0008,{n:b.detail(40,24,12),sides:4,color:blue})
  // Hanging ear with a punched hole, riveted at the cone.
  b.plate('ear','enamel',[[mo*.88,-.009],[m.handleReach-.009,-.009],[m.handleReach-.002,-.006],[m.handleReach,0],
    [m.handleReach-.002,.006],[m.handleReach-.009,.009],[mo*.88,.009]],.0012,
    {at:[0,.078,0],rot:[-Math.PI/2,0,0],bevel:.0003,holes:[circle(.0045,b.detail(16,10,6),m.handleReach-.012,0)],color:white,wear:.55})
  b.ring('ear.edge','enamel',[m.handleReach-.012,.078,0],.0047,.0004,{n:b.detail(16,10,6),sides:4,color:blue})
  for (const z of signs) fastener(b,plan,'ear.'+z,[cone(.075)+.0012,.075,z*.005],[1,-.55,0],.0022)
  if (!b.far) for (let i=0;i<4;i++) {
    const a=TAU*(i+sample(plan.seed,'funnel-chip',i)*.4)/4,y=.006+sample(plan.seed,'funnel-chip-y',i)*.024
    b.plate('chip.'+i,'steel',[[0,-.0012],[-.0016,-.0006],[-.0012,.001],[.0004,.0014],[.0017,.0002]],.0002,
      {at:[(th+.0001)*Math.cos(a),y,(th+.0001)*Math.sin(a)],rot:[0,Math.PI/2-a,0],color:0x3a3a36,bevel:0})
  }
  // Nested strainer: perforated cone whose wire rim rests on the funnel wall.
  const rimR=cone(top)-.0022
  b.lathe('insert','steel',sheet([[ir,iy],[rimR-.0005,top]],.0006),{n:b.detail(48,28,12),color:0xb9bab3,wear:.35})
  b.ring('insert.rim','steel',[0,top+.0008,0],rimR,.0012,{n:b.detail(48,28,12),sides:b.detail(6,4,4),color:0xc6c7c0})
  b.plate('insert.sieve','steel',circle(ir+.0005,b.detail(32,20,10)),.0006,{at:[0,iy-.0002,0],rot:[-Math.PI/2,0,0],bevel:0,
    holes:b.far?[]:perforation(ir-.001,b.detail(.0045,.006,0),.0011,b.detail(6,5,0)),color:0xa8a9a2,dirt:.3})
  wire(b,'insert.bail',[[-(rimR-.002),top+.001,0],[-.03,top+.011,0],[.03,top+.011,0],[rimR-.002,top+.001,0]],.0011,{bend:.012,color:0xb0b1aa})
}

function roundRect(w,h,r,k) {
  const out=[]
  for (const [x,y,a0] of [[w/2-r,h/2-r,0],[-w/2+r,h/2-r,Math.PI/2],[-w/2+r,-h/2+r,Math.PI],[w/2-r,-h/2+r,1.5*Math.PI]]) {
    for (let i=0;i<=k;i++) {const a=a0+i*Math.PI/2/k;out.push([x+r*Math.cos(a),y+r*Math.sin(a)])}
  }
  return out
}

// Flat sheet between two points in the YZ plane, spanning X; local +w lies on the upper face.
function ramp(b,id,slot,[z0,y0],[z1,y1],halfWidth,t,o={}) {
  const L=Math.hypot(z1-z0,y1-y0),dz=(z1-z0)/L,dy=(y1-y0)/L,nz=-dy,ny=dz
  const up=ny<0?-1:1
  b.plate(id,slot,[[-halfWidth,0],[halfWidth,0],[halfWidth,L],[-halfWidth,L]],t,{bevel:.0003,...o,
    warp:(x,v,w)=>[x,y0+dy*v+up*ny*w,z0+dz*v+up*nz*w]})
}

export function peaSheller(b,plan) {
  const m=plan.measures,[bx,bz]=m.base,by=m.baseY,cx=m.cheekX,uy=m.upper[1],ly=m.lower[1],r=m.roller,half=m.rollerLength/2
  const iron=paintOf(plan),steel=0x8e8f88,rubber=0xa8432c
  b.rig='fixed'
  for (const s of signs) for (const f of signs) b.box('foot.'+s+'.'+f,'paint',[s*(bx/2-.013),.003,f*(bz/2-.01)],[.022,.006,.018],
    {color:iron,radius:.002,dirt:.5})
  b.plate('base','paint',roundRect(bx,bz,.012,b.detail(4,2,1)),by-.006,{at:[0,(.006+by)/2,0],rot:[-Math.PI/2,0,0],bevel:.0015,
    holes:signs.map(s=>circle(.004,b.detail(14,10,6),s*.066,0)),color:iron,wear:.35,dirt:.3})
  // Cast cheeks carry both shafts; their front edges also hold the feed tray.
  const cheek=[[.045,by],[.03,by+.022],[.03,.084],[.08,.112],[.08,.13],[.03,.146],[.012,.15],[-.012,.15],[-.026,.142],[-.03,.12],
    [-.03,by+.022],[-.045,by]].map(([z,y])=>[-z,y])
  for (const s of signs) {
    b.plate('cheek.'+s,'paint',cheek,.008,{at:[s*cx,0,0],rot:[0,Math.PI/2,0],bevel:.0012,color:iron,wear:.3,dirt:.2,
      holes:[circle(.0048,b.detail(16,10,6),0,uy),circle(.0048,b.detail(16,10,6),0,ly)]})
    for (const y of [uy,ly]) b.ring('bearing.'+s+'.'+y,'paint',[s*(cx+.006),y,0],.0065,.002,{axis:[1,0,0],n:b.detail(20,12,8),sides:4,color:iron})
    for (const z of signs) b.lathe('cheek.bolt.'+s+'.'+z,'steel',[[0,0],[.0045,0],[.0045,.003],[0,.003]],
      {at:[s*(cx+.0085),by,z*.037],n:6,color:steel})
  }
  // Feed tray from the user's side down to the roller nip, and the pea chute beneath.
  const A=[.077,.1185],B=[.024,.0905]
  ramp(b,'tray','steel',B,A,cx-.0045,.0012,{color:0xb2b3ac,wear:.5,dirt:.2})
  b.rod('tray.edge','steel',[-(cx-.0045),A[1]+.0012,A[0]],[cx-.0045,A[1]+.0012,A[0]],.002,{n:b.detail(10,6,4),color:0xb2b3ac,wear:.7})
  ramp(b,'chute','steel',[.006,.045],[.07,.028],.045,.0012,{color:0xa5a69f,dirt:.3})
  for (const s of signs) b.rod('chute.tab.'+s,'steel',[s*.045,.04,.02],[s*(cx-.004),.04,.02],.0018,{n:5,color:0xa5a69f})
  b.rod('stripper','steel',[-(cx-.004),ly+.008,-.023],[cx-.004,ly+.008,-.023],.003,{n:b.detail(10,6,4),color:steel})
  // Two pods waiting on the tray, shelled peas lying in the chute.
  const along=([z0,y0],[z1,y1],v,lift)=>{
    const L=Math.hypot(z1-z0,y1-y0),dz=(z1-z0)/L,dy=(y1-y0)/L,up=dz<0?-1:1
    return [y0+dy*v+up*dz*lift,z0+dz*v-up*dy*lift]
  }
  for (const [i,x] of [[0,-.02],[1,.018]]) {
    const pts=[.012,.03,.048].map((v,k)=>{const [y,z]=along(B,A,v,.0062);return [x+(k===1?.004:0),y,z]})
    b.tube('pod.'+i,'paint',pts,.0055,{steps:b.detail(12,6,4),sides:b.detail(8,6,4),color:0x5d7a2e})
  }
  for (let i=0;i<5;i++) {
    const [y,z]=along([.006,.045],[.07,.028],.012+i*.011,.0042)
    b.ball('pea.'+i,'paint',[jitter(plan,'pea',i,.05),y,z],.0035,{n:b.detail(8,6,4),color:0x7d9a3a})
  }
  const roller=(id,y)=>{
    b.lathe(id,'rubber',[[0,-half],[r*.82,-half],[r,-half+.003],[r,half-.003],[r*.82,half],[0,half]],
      {at:[0,y,0],axis:[1,0,0],n:b.detail(32,18,10),color:rubber,wear:.25,dirt:.3})
    if (!b.far) for (let i=0;i<7;i++) b.ring(id+'.groove.'+i,'rubber',[-half+.014+i*.012,y,0],r-.0006,.0008,
      {axis:[1,0,0],n:b.detail(32,18,0),sides:4,color:0x6e2a1c})
  }
  // Upper shaft: crank, roller and driving gear share one rig.
  b.rig='crank'
  b.rod('shaft.upper','steel',[m.gearX-.0075,uy,0],[m.crankX+.004,uy,0],.0045,{n:b.detail(12,8,6),color:steel})
  roller('roller.upper',uy)
  b.plate('gear.upper','steel',gear(m.gear,m.teeth,.004,-Math.PI/2),.006,{at:[m.gearX,uy,0],rot:[0,Math.PI/2,0],bevel:.0004,color:0x6f706a,wear:.4})
  b.lathe('gear.upper.hub','steel',[[0,-.0025],[.007,-.0025],[.007,.0025],[0,.0025]],{at:[m.gearX-.0055,uy,0],axis:[1,0,0],n:b.detail(16,10,6),color:0x6f706a})
  b.plate('crank.arm','steel',slot(m.crank+.016,.014).map(([a,c])=>[c,uy-m.crank/2+a]),.005,
    {at:[m.crankX,0,0],rot:[0,Math.PI/2,0],bevel:.0005,color:0x5f605a,wear:.45})
  b.lathe('crank.nut','steel',[[0,0],[.0065,0],[.0065,.005],[0,.005]],{at:[m.crankX+.0025,uy,0],axis:[1,0,0],n:6,color:steel})
  b.rod('crank.spindle','steel',[m.crankX+.0025,uy-m.crank,0],[m.crankX+.0375,uy-m.crank,0],.0025,{n:b.detail(8,6,4),color:steel})
  woodGrip(b,'crank.knob',[m.crankX+.022,uy-m.crank,0],[1,0,0],.03,.0085,{rig:'crank'})
  // Lower shaft, driven in the opposite sense by the meshing gear.
  b.rig='roller'
  b.rod('shaft.lower','steel',[m.gearX-.0075,ly,0],[cx+.008,ly,0],.0045,{n:b.detail(12,8,6),color:steel})
  roller('roller.lower',ly)
  b.plate('gear.lower','steel',gear(m.gear,m.teeth,.004,Math.PI/2+Math.PI/m.teeth),.006,{at:[m.gearX,ly,0],rot:[0,Math.PI/2,0],bevel:.0004,color:0x6f706a,wear:.4})
  b.lathe('gear.lower.hub','steel',[[0,-.0025],[.007,-.0025],[.007,.0025],[0,.0025]],{at:[m.gearX-.0055,ly,0],axis:[1,0,0],n:b.detail(16,10,6),color:0x6f706a})
  b.rig='fixed'
}

export function fruitMill(b,plan) {
  const m=plan.measures,R=m.radius,rim=m.rim,sy=m.sieveY,sr=m.sieveRadius,n=b.detail(64,36,16),tin=0xc0c1ba
  b.rig='fixed'
  b.lathe('bowl','steel',sheet([[sr+.0005,sy-.006],[sr+.001,sy],[.08,.06],[R-.003,rim-.004],[R-.001,rim]],.0007),
    {n,color:tin,wear:.35,dirt:(x,y,z,ny)=>y<.07?.5:.15})
  b.ring('rim.roll','steel',[0,rim,0],R-.0005,.0025,{n,sides:b.detail(8,6,4),color:0xd0d1ca,wear:.55})
  b.ring('sieve.seat','steel',[0,sy-.0012,0],sr-.0003,.0009,{n,sides:4,color:0x9a9b94})
  b.plate('sieve','steel',circle(sr-.0003,b.detail(56,32,14)),.0008,{at:[0,sy,0],rot:[-Math.PI/2,0,0],bevel:0,
    holes:b.far?[]:perforation(sr-.004,b.detail(.009,.012,0),.0022,6),color:0x9d9e97,dirt:.45})
  // Three strap legs riveted flat against the bowl, then splayed to the feet.
  const leg=strip([[.0895,.085],[.0869,.077],[.0875,.062],[.0893,.035],[m.legRadius,.009]],.0025)
  for (const [i,deg] of [30,150,270].entries()) {
    const a=deg*Math.PI/180,c=Math.cos(a),s=Math.sin(a)
    b.plate('leg.'+i,'steel',leg,.012,{rot:[0,-a,0],bevel:.0003,color:0xa9aaa3,dirt:.35})
    b.ball('leg.foot.'+i,'rubber',[m.legRadius*c,.004,m.legRadius*s],[.006,.004,.006],{n:b.detail(10,7,5),color:0x2f2d29})
    fastener(b,plan,'leg.'+i,[.0896*c,.081,.0896*s],[c,0,s],.0024)
  }
  // Bridge across the hopper with a bearing boss for the spindle.
  b.plate('bridge','steel',strip([[-(R-.006),rim-.008],[-(R-.012),rim+.006],[-.03,rim+.014],[.03,rim+.014],[R-.012,rim+.006],[R-.006,rim-.008]],.003),.016,
    {bevel:.0004,color:0xaeafa8,wear:.4})
  for (const s of signs) fastener(b,plan,'bridge.'+s,[s*(R-.0075),rim-.006,0],[-s,0,0],.0024)
  b.lathe('bridge.boss','steel',[[.0045,rim+.0115],[.009,rim+.0115],[.0095,rim+.0185],[.0045,rim+.0185],[.0045,rim+.0115]],{n:b.detail(20,12,8),color:0x9a9b94})
  // Long handle with a wooden grip, and the resting hook opposite.
  b.plate('handle','steel',strip([[-(R-.0035),rim-.012],[-(R+.012),rim-.006],[-.15,rim+.002],[m.handle+.06,rim+.006],[m.handle+.004,rim+.006]],.004),.018,
    {bevel:.0005,color:0xaeafa8,wear:.45})
  woodGrip(b,'handle.grip',[m.handle+.045,rim+.006,0],[1,0,0],.08,.012)
  for (const z of signs) fastener(b,plan,'handle.'+z,[-(R-.0014),rim-.0115,z*.005],[-1,0,0],.0024)
  b.plate('ear','steel',strip([[R-.0035,rim-.012],[R+.012,rim-.008],[m.ear-.006,rim-.008],[m.ear,rim-.016],[m.ear,rim-.034]],.0035),.016,
    {bevel:.0004,color:0xaeafa8,wear:.5})
  fastener(b,plan,'ear',[R-.0014,rim-.0115,0],[1,0,0],.0024)
  // Rotor: spindle, sprung scraper blade, wiper, crank arm and upright knob.
  b.rig='rotor'
  const [s0,s1]=m.spindle
  b.rod('spindle','steel',[0,s0-.0025,0],[0,s1+.004,0],.0042,{n:b.detail(12,8,6),color:0x8f908a})
  b.lathe('blade.hub','steel',[[.0042,sy+.0006],[.008,sy+.0006],[.008,.058],[.0042,.058],[.0042,sy+.0006]],{n:b.detail(16,10,6),color:0x8f908a})
  const tilt=Math.tan(.44)
  b.plate('blade','steel',[[.006,-.012],[.07,-.008],[.0715,0],[.07,.008],[.006,.012]],.0012,{bevel:.0002,color:0xb7b8b1,wear:.6,
    warp:(x,y,z)=>[x,sy+.0015+(y+.012)*tilt+z,y*.91]})
  b.rod('wiper','steel',[-.01,sy+.002,0],[-.07,sy+.002,0],.0015,{n:b.detail(8,6,4),color:0xb7b8b1})
  if (!b.far) {
    const k=b.detail(120,60,0),y0=.06,y1=rim+.011
    b.tube('spring','steel',Array.from({length:k+1},(_,i)=>{const a=i/k*5*TAU;return [.0085*Math.cos(a),y0+(y1-y0)*i/k,.0085*Math.sin(a)]}),
      .0009,{steps:k,sides:4,color:0x7c7d77})
  }
  b.plate('crank.arm','steel',slot(m.crank+.016,.016,m.crank/2,0),.005,{at:[0,m.knob[0]-.0025,0],rot:[-Math.PI/2,0,0],bevel:.0005,color:0x9fa099,wear:.45})
  b.lathe('crank.nut','steel',[[0,0],[.006,0],[.006,.006],[0,.006]],{at:[0,m.knob[0],0],n:6,color:0x8f908a})
  woodGrip(b,'crank.knob',[m.crank,(m.knob[0]+m.knob[1])/2,0],[0,1,0],m.knob[1]-m.knob[0],.011,{rig:'rotor'})
  b.rig='fixed'
}

const emitters={preservingJar,bailJar,stonewareCrock,preservingPan,cabbageCutter,pickingBasket,fermenter,pickleWeight,
  honeyPot,flourTin,breadBox,jamFunnel,peaSheller,fruitMill}

export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown preserving object '+plan.kind)
  b.rig='fixed'
  make(b,plan)
  b.rig='fixed'
}
