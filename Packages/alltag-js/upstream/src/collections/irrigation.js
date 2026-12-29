import { X, Y, Z, add, sub, mul, unit } from '../math.js'
import { bend, signs, circle, paintOf } from '../geometry.js'
import { tau, smooth, tone, turn, knurl, hex, threads, barb, stub, clamp, pad, flat, oval, loft, ribbon, stud } from './irrigation-parts.js'

// Rig names, pivots and travels come from irrigation-plans.js. Moving parts are
// modelled in their rest pose and carried by the rig of the same name.
const back=[0,0,-1], down=[0,-1,0]
const brass={color:tone.brass,wear:.34,dirt:.14}
const bright={color:tone.bright,wear:.46,dirt:.06}
const dull={color:tone.dull,wear:.3,dirt:.22}
const zinc={color:tone.zinc,wear:.3,dirt:.2}
const steel={color:tone.steel,wear:.4,dirt:.2}
const legs=(r,first)=>[0,1,2].map(i=>{
  const a=first+i*tau/3, c=Math.cos(a), s=Math.sin(a)
  return {a,c,s,x:r*c,z:r*s}
})
const lacquer=(color,lo,hi)=>({color,wear:(x,y)=>Math.min(1,.16+.5*(1-smooth(lo,hi,y))),
  dirt:(x,y)=>.55*(1-smooth(lo,hi*1.3,y))})

function rotarySprinkler(b,m,plan) {
  const py=m.pivot[1], [,iy,iz]=m.inlet, paint=lacquer(paintOf(plan),.01,.05)
  turn(b,'riser.casting','brass',[0,0,0],Y,[[0,.034],[.016,.034],[.018,.038],[.018,.052],[.02,.056],[.02,.07],
    [.015,.076],[.011,.09],[.011,py-.03],[.014,py-.026],[.014,py-.012],[.0085,py-.012],[.0085,py-.001],[0,py-.001]],brass)
  turn(b,'riser.collar','steel',[0,0,0],Y,[[.018,.04],[.027,.04],[.027,.052],[.018,.052]],steel)
  for (const [i,f] of legs(m.padRadius,Math.PI/2).entries()) {
    pad(b,'pad.'+i,[f.x,0,f.z],.022,.007)
    b.tube('leg.'+i,'paint',bend([[.022*f.c,.046,.022*f.s],[.085*f.c,.046,.085*f.s],[f.x,.0125,f.z]],.03,b.detail(5,3,2)),.0055,
      {...paint,steps:b.detail(16,8,4),sides:b.detail(10,6,5)})
    stud(b,'leg.rivet.'+i,[f.x,.018,f.z],Y,.004)
  }
  // Side inlet between the rear legs: thread, swivel nut, barbed tail and a cut hose.
  turn(b,'inlet.boss','brass',[0,iy,0],back,[[.013,.012],[.013,-iz-.03],[.0125,-iz-.03],[.0125,-iz-.012],
    [.009,-iz-.012],[.009,.012]],brass)
  threads(b,'inlet.thread',[0,iy,iz+.028],back,.0128,3,.003)
  knurl(b,'inlet.nut',[0,iy,iz+.009],Z,.019,.018,{bore:.0125})
  if (!b.far) barb(b,'inlet.tail',[0,iy,iz],back,.0095,.03)
  stub(b,'hose',[[0,iy,iz-.004],[0,iy-.003,iz-.03],[0,iy*.62,iz-.075],[0,.022,iz-.115],
    [0,.014,iz-m.stub+.012],[0,.0135,iz-m.stub]])
  clamp(b,'hose.clamp',[0,iy-.001,iz-.016],back,.0122)
  b.ring('bearing.washer','brass',[0,py-.0005,0],.012,.0012,{...bright,n:b.detail(20,12,8),sides:4})

  b.rig='rotor'
  turn(b,'rotor.hub','brass',m.pivot,Y,[[.0095,0],[.0165,0],[.0175,.002],[.0175,.022],[.014,.027],[.006,.03],
    [.0045,.037],[0,.038]],bright)
  for (let i=0;i<m.arms;i++) {
    const a=i*tau/m.arms, c=Math.cos(a), s=Math.sin(a), y=py+.008
    // The elbow turns each jet against the direction of rotation.
    const aim=unit([-s*.82,.36,c*.82]), elbow=[m.arm*c,y,m.arm*s], neck=add(elbow,mul(aim,.018))
    b.tube('rotor.arm.'+i,'brass',bend([[.014*c,y,.014*s],elbow,neck],.014,b.detail(5,3,2)),.0045,
      {...brass,steps:b.detail(18,9,4),sides:b.detail(10,6,5)})
    turn(b,'rotor.nozzle.'+i,'brass',neck,aim,[[.0045,-.003],[.0062,-.001],[.0062,.005],[.0035,.011],[.0014,.012],
      [.0014,.007],[0,.007]],{...bright,n:b.detail(12,8,6)})
  }
}

function impactSprinkler(b,m,plan) {
  const hy=m.hub[1], p=m.pivot, py=p[1], [,iy,iz]=m.inlet, paint=lacquer(paintOf(plan),.02,.14)
  // Leg run, fall and length between the hinge bolt and the ball foot. The
  // clamp of each telescoping leg sits at the height of the spreader.
  const run=m.footRadius-.045, fall=hy-.031, lean=Math.hypot(run,fall), kc=(hy-.312)/fall
  const rs=.045+run*kc-.0125*lean/fall-.0047
  const cheek=[[.026,hy+.006],[.045,hy+.001],[.055,hy-.006],[.057,hy-.014],[.053,hy-.023],[.043,hy-.026],[.026,hy-.02]]
  for (const [i,f] of legs(m.footRadius,Math.PI/2).entries()) {
    const top=[.045*f.c,hy-.012,.045*f.s], foot=[f.x,.019,f.z], along=unit(sub(foot,top)), side=[-f.s,0,f.c]
    const out=[fall/lean*f.c,run/lean,fall/lean*f.s], mid=add(top,mul(sub(foot,top),kc))
    pad(b,'pad.'+i,foot,.03,.008,{n:b.detail(28,20,12)})
    b.ball('foot.ball.'+i,'steel',foot,.011,{...steel,dirt:.5,n:b.detail(12,8,6)})
    // Lacquered outer tube, zinc slide and a clamp whose thumbscrew sets the leg length.
    b.rod('leg.'+i,'paint',top,mid,.009,{...paint,n:b.detail(12,8,6)})
    b.rod('leg.slide.'+i,'zinc',mid,foot,.0065,{...zinc,dirt:(x,y)=>.2+.5*(1-smooth(.02,.16,y)),n:b.detail(10,8,6)})
    b.rod('leg.clamp.'+i,'zinc',add(mid,mul(along,-.013)),add(mid,mul(along,.013)),.0125,{...zinc,n:b.detail(12,8,6)})
    // The leg folds on a bolt between two cheeks cast on the hub.
    for (const s of signs) b.plate('hub.cheek.'+i+'.'+s,'zinc',cheek,.005,{...zinc,rot:[0,-f.a,0],at:mul(side,s*.0115),bevel:.001})
    if (b.far) continue
    b.rod('leg.screw.'+i,'steel',add(mid,mul(out,.011)),add(mid,mul(out,.023)),.003,{...steel,n:6})
    b.rod('leg.knob.'+i,'steel',add(mid,mul(out,.022)),add(mid,mul(out,.028)),.0075,{...steel,wear:.7,n:b.detail(8,6,6)})
    b.ring('leg.eye.'+i,'steel',[rs*f.c,.3,rs*f.s],.0042,.0013,{...steel,axis:side,n:b.detail(10,8,6),sides:4})
    b.rod('hub.bolt.'+i,'steel',add(top,mul(side,-.017)),add(top,mul(side,.019)),.0035,{...steel,n:6})
    hex(b,'hub.bolt.head.'+i,add(top,mul(side,-.016)),side,.0065,.004,{slot:'steel',color:tone.steel})
    b.box('hub.wing.'+i,'steel',add(top,mul(side,.0165)),[.02,.008,.004],{...steel,wear:.7,rot:[0,-f.a,0],radius:0})
  }
  // The wire spreader runs through an eye on every clamp, so the legs can
  // neither sink apart on soft ground nor fold in.
  b.ring('spreader','steel',[0,.3,0],rs,.0025,{...steel,n:b.detail(36,24,12),sides:b.detail(5,4,4)})
  turn(b,'hub.casting','zinc',[0,0,0],Y,[[0,hy-.03],[.02,hy-.03],[.03,hy-.022],[.03,hy+.004],[.027,hy+.008],[.027,hy+.014],
    [.019,hy+.02],[.0125,hy+.02]],{...zinc,n:b.detail(32,20,12)})
  b.rod('riser.pipe','zinc',[0,hy+.02,0],[0,py-.086,0],.0125,{...zinc,n:b.detail(16,12,8)})
  turn(b,'riser.socket','zinc',[0,0,0],Y,[[.0125,py-.09],[.017,py-.088],[.017,py-.081],[.0155,py-.08],[.0155,py-.06],
    [.012,py-.058]],zinc)
  // Brass bearing nipple: spanner hexagon, sleeve and the fibre washer the head turns on.
  hex(b,'bearing.hex',[0,py-.052,0],Y,.0175,.012)
  turn(b,'bearing.sleeve','brass',[0,0,0],Y,[[.0135,py-.046],[.0135,py-.009],[.0155,py-.008],[.0155,py-.0035],
    [.0105,py-.0035]],brass)
  turn(b,'bearing.washer','rubber',[0,0,0],Y,[[.0148,py-.0035],[.0148,py-.0003],[.0105,py-.0003]],
    {color:tone.seal,wear:.3,dirt:.3})
  if (!b.far) for (const s of signs) {
    // Two friction clips on the sleeve bound the watered sector. The trip lever
    // of the head, at +X when centred, meets one finger tab at each end of its arc.
    const y=py-.0155+s*.0035, a=-Math.PI/2+s*(Math.PI-m.sector/2-.21), e=[Math.sin(a),0,Math.cos(a)]
    b.ring('bearing.stop.'+s,'steel',[0,y,0],.0147,.0012,{...steel,n:b.detail(16,12,8),sides:4})
    b.box('bearing.tab.'+s,'steel',[.021*e[0],y,.021*e[2]],[.004,.004,.014],{...steel,rot:[0,a,0],radius:0})
    b.box('bearing.lip.'+s,'steel',[.0285*e[0],y+s*.003,.0285*e[2]],[.007,.01,.002],{...steel,wear:.7,rot:[0,a,0],radius:0})
  }
  // Short drop to a cast elbow whose hose thread points back between the rear legs.
  b.rod('inlet.drop','zinc',[0,iy,0],[0,hy-.03,0],.0125,{...zinc,n:b.detail(16,12,8)})
  b.ball('inlet.elbow','zinc',[0,iy,0],.0165,{...zinc,n:b.detail(12,10,8)})
  turn(b,'inlet.boss','brass',[0,iy,0],back,[[.0135,.01],[.0135,-iz-.02],[.0125,-iz-.019],[.0125,-iz],[.009,-iz],
    [.009,.02]],brass)
  hex(b,'inlet.hex',[0,iy,iz+.024],Z,.0175,.009)
  threads(b,'inlet.thread',[0,iy,iz+.014],back,.0128,3,.004)

  // Head: chamber on its journal, nozzle barrel with union and tip, rear plug
  // and the bridge that carries the arm pin above the chamber.
  b.rig='head'
  const aim=[0,Math.sin(m.pitch),-Math.cos(m.pitch)], body=add(p,[0,.03,0]), R=m.reach, rear=unit([0,.3,.954])
  const rise=q=>add(p,q)
  turn(b,'head.body','brass',p,Y,[[.0095,-.003],[.0095,0],[.0175,0],[.0175,.012],[.0135,.016],[.0135,.022],[.0165,.028],
    [.0165,.036],[.014,.046],[.0085,.052],[.0065,.056],[.0065,.072],[0,.072]],{...brass,n:b.detail(20,16,12)})
  turn(b,'head.nozzle','brass',body,aim,[[.0115,.006],[.0115,.036],[.0095,.042],[.0095,R-.026],[.0085,R-.014],
    [.0065,R-.002],[.0055,R],[.0032,R],[.0032,R-.012],[0,R-.012]],bright)
  hex(b,'head.nozzle.hex',add(body,mul(aim,R-.02)),aim,.0115,.012)
  turn(b,'head.plug','brass',body,rear,[[.0095,.006],[.0095,.021],[0,.021]],dull)
  hex(b,'head.plug.hex',add(body,mul(rear,.0235)),rear,.0105,.007)
  b.tube('head.bridge','brass',[[-.015,.02,0],[-.023,.04,0],[-.023,.094,0],[-.012,.113,0],[0,.117,0],[.012,.113,0],
    [.023,.094,0],[.023,.04,0],[.015,.02,0]].map(rise),.004,{...brass,steps:b.detail(20,12,8),sides:b.detail(6,5,4)})
  turn(b,'head.boss','brass',p,Y,[[.0035,.109],[.008,.109],[.008,.118],[.005,.121],[0,.121]],dull)
  // The nut under the bridge seats the spring and sets its tension.
  hex(b,'head.tension',rise([0,.1065,0]),Y,.008,.005)
  b.rod('head.pin','steel',rise([0,.072,0]),rise([0,.105,0]),.0035,{...steel,n:b.detail(8,6,6)})
  // Trip lever hanging from the shoulder into the path of the sector tabs.
  b.box('head.trip','steel',[.0205,py-.0075,0],[.006,.031,.005],{...steel,wear:.6,radius:.001})
  if (!b.far) {
    const coil=Array.from({length:33},(_,i)=>rise([.0072*Math.cos(i*tau/8),.088+i*.0005,.0072*Math.sin(i*tau/8)]))
    b.tube('head.spring','steel',coil,.0009,{steps:b.detail(40,28,28),sides:4,color:tone.pale,wear:.3})
  }

  // The weighted arm swings out of the jet around the head's own pin. At rest
  // its hammer lies against the bridge, which is the blow that turns the head.
  // The bar runs beside the jet and only the spoon and its vane reach into it.
  b.rig='arm'
  const ay=py+.08, spoon=add(body,mul(aim,R+.02))
  turn(b,'arm.hub','brass',[0,ay,0],Y,[[.0038,-.007],[.0105,-.007],[.011,-.005],[.011,.005],[.0105,.007],[.0038,.007]],bright)
  flat(b,'arm.bar','brass',[[.0055,.094],[.0055,-.045],[-.007,-.08],[-.008,-.108],[-.015,-.108],[-.0155,-.075],
    [-.0055,-.035],[-.0055,.094]],.006,ay,{color:tone.brass,wear:.4,dirt:.12,bevel:.001})
  b.box('arm.weight','brass',[0,ay,.072],[.022,.02,.04],{...dull,radius:.004})
  b.box('arm.hammer','brass',[.0145,ay,-.0085],[.013,.008,.009],{...bright,wear:.8,radius:0})
  b.box('arm.spoon','brass',[-.001,spoon[1],spoon[2]-.003],[.022,.028,.003],{...bright,rot:[.42,.3,0],radius:.001})
  b.box('arm.vane','brass',[-.0065,spoon[1]-.002,spoon[2]+.006],[.0025,.02,.02],{...brass,rot:[0,.3,0],radius:.0008})
}

function fanSprinkler(b,m,plan) {
  const py=m.pivot[1], [rx,rz]=m.runner, zr=rz-.04, zf=rz-.02, half=m.bar*.5, ry=.0135, top=py+.022
  for (const s of signs) for (const f of signs) b.box('pad.'+s+'.'+f,'rubber',[s*rx,.0035,f*zr],[.03,.007,.024],
    {color:tone.black,radius:.002,wear:.5,dirt:.7})
  // One bent tube forms both runners and the two arches that carry the bearings.
  const loop=[[-rx,ry,-zr],[-rx,ry,0],[-rx,ry,zr],[-rx*.92,.045,zf],[-rx*.5,py+.006,zf],[0,top,zf],[rx*.5,py+.006,zf],
    [rx*.92,.045,zf],[rx,ry,zr],[rx,ry,0],[rx,ry,-zr],[rx*.92,.045,-zf],[rx*.5,py+.006,-zf],[0,top,-zf],
    [-rx*.5,py+.006,-zf],[-rx*.92,.045,-zf]]
  b.tube('sled.frame','paint',loop,.0065,{...lacquer(paintOf(plan),.006,.04),closed:true,steps:b.detail(96,48,32),sides:b.detail(10,6,5)})
  for (const f of signs) {
    b.box('bracket.'+f,'zinc',[0,py+.004,f*.1735],[.028,.036,.003],{...zinc,radius:.004})
    b.box('housing.lug.'+f,'zinc',[f*.032,py+.006,-zf-.006],[.014,.012,.016],{...zinc,radius:.002})
  }
  // Water motor behind the rear arch with its range dial and hose inlet.
  turn(b,'housing.drum','zinc',[0,py,-.19],back,[[0,0],[.024,0],[.028,.004],[.028,.052],[.024,.058],[.0125,.06],
    [.0125,.066],[.009,.066],[.009,.05],[0,.05]],zinc)
  knurl(b,'housing.dial',[0,py,-.215],Z,.0295,.01,{bore:.027,count:36})
  knurl(b,'inlet.nut',[0,py,-.264],Z,.017,.016,{bore:.0125,count:24})
  barb(b,'inlet.tail',[0,py,-.272],back,.0095,.03)

  b.rig='bar'
  const arc=Array.from({length:9},(_,i)=>{
    const k=i/4-1
    return [0,py+m.arch*(1-k*k),k*half]
  })
  b.tube('bar.tube','brass',arc,.007,{...brass,steps:b.detail(32,16,8),sides:b.detail(12,8,6)})
  if (!b.far) for (let i=0;i<m.jets;i++) {
    const k=(i/(m.jets-1)*2-1)*.88, lean=k*.42, out=[0,Math.cos(lean),Math.sin(lean)]
    turn(b,'bar.jet.'+i,'brass',add([0,py+m.arch*(1-k*k),k*half],mul(out,.006)),out,
      [[.0032,0],[.0032,.003],[.002,.0065],[.0008,.0065],[.0008,.003],[0,.003]],{...bright,n:b.detail(8,6,6)})
  }
  b.rod('bar.trunnion.front','brass',[0,py,half-.004],[0,py,.182],.005,{...dull,n:b.detail(12,8,6)})
  b.rod('bar.trunnion.rear','brass',[0,py,-.192],[0,py,.004-half],.005,{...dull,n:b.detail(12,8,6)})
  knurl(b,'bar.cap',[0,py,.186],Z,.009,.008,{bore:.004,count:16})
  turn(b,'bar.crank','brass',[0,py,-.168],Z,[[.005,-.0015],[.014,-.0015],[.014,.0015],[.005,.0015]],dull)
  if (!b.far) b.rod('bar.crank.pin','steel',[.01,py,-.168],[.01,py,-.16],.002,{...steel,n:6})
}

// Female hose thread seen from behind: flat washer and the dark waterway.
function seat(b,id,at,r,bore,depth) {
  turn(b,id+'.washer','rubber',at,back,[[r,0],[bore,0]],{color:tone.seal,wear:.3,dirt:.3})
  turn(b,id+'.bore','brass',at,back,[[bore,0],[bore,-depth],[0,-depth]],{color:tone.bore,dirt:.5})
}

function brassNozzle(b,m) {
  const c=m.axisY, o=[0,c,0], grip={color:tone.brass,wear:.7,dirt:.2}
  knurl(b,'nut',[0,c,m.inlet+.01],Z,.019,.02,{bore:.0125})
  seat(b,'nut',[0,c,m.inlet+.009],.0125,.0055,.02)
  if (b.near) threads(b,'nut.thread',[0,c,m.inlet+.002],Z,.0122,2,.003,{color:tone.dull})
  // The stem ends in the needle on which the turning barrel closes.
  turn(b,'stem','brass',o,Z,[[.011,m.inlet+.009],[.011,-.032],[.0085,-.03],[.0085,-.02],[.0095,-.008],[.0095,.03],
    [.0065,.034],[.004,.05],[.002,m.tip-.0025],[0,m.tip-.002]],brass)
  knurl(b,'stem.grip',[0,c,-.014],Z,.016,.012,{bore:.0085,count:24,wear:.7})
  threads(b,'stem.thread',[0,c,-.006],Z,.0097,3,.0025)
  b.rig='barrel'
  turn(b,'barrel.sleeve','brass',o,Z,[[.0105,-.004],[.0145,-.004],[.0155,-.002],[.0155,.016],[.0145,.018],[.0135,.03],
    [.0095,.048],[.008,m.tip-.003],[.0075,m.tip],[m.bore,m.tip],[m.bore,m.tip-.008],[.0085,.04],[.0105,.03],[.0105,-.004]],grip)
  knurl(b,'barrel.grip',[0,c,.008],Z,.019,.016,{bore:.0155,wear:.75})
  b.ring('barrel.bead','brass',[0,c,m.tip-.004],.0082,.0012,{...bright,axis:Z,n:b.detail(20,12,8),sides:b.detail(6,4,4)})
}

function hoseGun(b,m) {
  const c=m.axisY, [px,,pz]=m.pin, [bx,by,bz]=m.butt
  turn(b,'body.barrel','brass',[0,c,0],Z,[[.0045,-.03],[.011,-.03],[.014,-.026],[.014,.03],[.0125,.034],[.0095,.046],
    [.009,.075],[.006,.075]],{...brass,wear:(x,y,z)=>.3+.4*smooth(.0,.03,z),n:b.detail(24,16,12)})
  knurl(b,'nozzle.tip',[0,c,.083],Z,.012,.014,{bore:.006,count:20})
  turn(b,'nozzle.orifice','brass',[0,c,m.muzzle-.005],Z,[[.012,0],[.0095,.004],[.006,.005],[.003,.005],[.003,-.004],[0,-.004]],bright)
  hex(b,'body.gland',[0,c,-.033],Z,.0085,.006)
  // Moulded grip with finger scallops along the front, laid flat on its side.
  const palm=[[.008,.024],[.03,.02],[.04,.0245],[.05,.0195],[.06,.024],[.07,.019],[.08,.0235],[.09,.018],[.1,.0215],
    [.112,.014],[bx,0],[bx-.002,-.028],[.09,-.0285],[.06,-.027],[.03,-.0245],[.012,-.02],[.008,-.012]]
  flat(b,'grip.mould','rubber',palm,.026,.013,{color:tone.black,bevel:.003,
    wear:(x,y,z)=>Math.min(1,.3+.5*smooth(.0,.02,z)+.3*smooth(.02,.026,y)),dirt:(x,y)=>.2+.4*(1-smooth(0,.008,y))})
  b.box('grip.cap','brass',[bx+.001,by,-.008],[.006,.026,.04],{...dull,radius:.002})
  for (const i of [0,1]) stud(b,'grip.screw.'+i,[.032+i*.058,.026,-.003],Y,.003,{slot:'brass',color:tone.dull})
  knurl(b,'inlet.nut',[bx+.012,by,bz],X,.013,.016,{bore:.009,count:20})
  barb(b,'inlet.tail',[bx+.02,by,bz],X,.0085,.026)
  // Cheeks behind the valve chamber carry the lever pin above and below the lever.
  for (const s of signs) b.box('pin.cheek.'+s,'brass',[px-.003,c+s*.0065,pz+.006],[.014,.003,.022],{...dull,radius:.001})
  b.rod('pin','steel',[px,c-.009,pz],[px,c+.009,pz],.0025,{...steel,n:b.detail(8,6,6)})

  b.rig='stem'
  b.rod('stem.rod','steel',[0,c,-.026],[0,c,-.045],.003,{...steel,n:b.detail(8,6,6)})
  b.box('stem.yoke','brass',[0,c,-.042],[.008,.011,.006],{...dull,radius:.001})
  knurl(b,'stem.nut',[0,c,-.0485],Z,.006,.005,{bore:.003,count:12})

  // Palm lever: the short arm beyond the pin draws the valve stem back.
  b.rig='trigger'
  const end=[bx-.013,pz-.03]
  flat(b,'trigger.lever','brass',[[-.004,pz+.004],[px,pz+.005],[.06,pz-.0095],[end[0]-.001,end[1]+.0045],[end[0]+.005,end[1]+.004],
    [end[0]+.006,end[1]-.003],[end[0]-.001,end[1]-.0045],[.06,pz-.018],[px,pz-.005],[-.004,pz-.004]],.008,c,
    {color:tone.brass,bevel:.0015,wear:(x)=>.3+.5*smooth(.03,.09,x),dirt:.12})
}

function hoseSplitter(b,m,plan) {
  const c=m.axisY, o=[0,c,0], paint=paintOf(plan)
  knurl(b,'inlet.nut',[0,c,m.inlet+.01],Z,.019,.02,{bore:.0125})
  seat(b,'inlet',[0,c,m.inlet+.009],.0125,.0055,.02)
  turn(b,'trunk','brass',o,Z,[[.0105,m.inlet+.009],[.0105,-.036],[.012,-.034],[.012,-.002]],brass)
  b.ball('trunk.fork','brass',o,.0135,{...brass,n:b.detail(16,12,8)})
  for (const [name,s] of [['left',-1],['right',1]]) {
    const d=[s*Math.sin(m.branch),0,Math.cos(m.branch)], v=mul(d,m.valve), L=m.lever, e=m.outlet
    turn(b,'branch.'+name,'brass',o,d,[[.011,.006],[.011,e-.02],[.0145,e-.02],[.0145,e-.016],[.0125,e-.014],[.0125,e],
      [.0085,e],[.0085,e-.03]],brass)
    threads(b,'outlet.thread.'+name,add(o,mul(d,e-.011)),d,.0128,3,.0035)
    // The plug cock stands on its own bottom cap, which is the second and third foot.
    turn(b,'valve.'+name,'brass',[v[0],0,v[2]],Y,[[0,0],[.0085,0],[.0095,.001],[.0095,.006],[.012,.008],[.013,c-.008],
      [.013,c+.011],[.011,c+.014],[.0075,c+.015],[.0075,c+.02],[.004,c+.021],[.004,c+.027],[0,c+.027]],
      {...dull,dirt:(x,y)=>.2+.5*(1-smooth(0,.012,y))})
    b.rig=s<0?'tapLeft':'tapRight'
    turn(b,'lever.hub.'+name,'brass',[v[0],.0465,v[2]],Y,[[0,0],[.0075,0],[.0075,.007],[.005,.009],[0,.009]],bright)
    b.box('lever.'+name,'paint',[v[0]+d[0]*L*.45,.051,v[2]+d[2]*L*.45],[.012,.005,L+.008],
      {color:paint,rot:[0,s*m.branch,0],radius:.002,wear:.6,dirt:.1})
    b.box('lever.tab.'+name,'paint',[v[0]+d[0]*L,.053,v[2]+d[2]*L],[.014,.009,.007],
      {color:paint,rot:[0,s*m.branch,0],radius:.002,wear:.8,dirt:.1})
    b.rig='fixed'
  }
}

function tapKey(b,m) {
  const c=m.axisY, rear=-m.shaft*.5, front=m.shaft*.5, L=m.shaft, q=m.socket/Math.SQRT2
  const iron={color:tone.iron,wear:.5,dirt:.25}
  b.rod('bar','steel',[-m.handle*.5+.003,c,rear],[m.handle*.5-.003,c,rear],.0055,{...iron,n:b.detail(16,12,8)})
  b.ball('bar.eye','steel',[0,c,rear],[.012,.011,.011],iron)
  for (const s of signs) {
    const at=[s*.018,c,rear], out=[s,0,0], span=m.handle*.5-.021
    // Turned grips, polished where the palms bear on them.
    turn(b,'grip.'+s,'wood',at,out,[[.006,0],[.0115,0],[.013,.004],[.014,span*.4],[.014,span*.62],[.0125,span*.93],
      [.011,span],[.006,span]],{color:tone.wood,n:b.detail(24,16,12),wear:(x)=>.3+.6*smooth(.02,.05,Math.abs(x)),dirt:.2})
    turn(b,'grip.ferrule.'+s,'brass',at,out,[[.0118,0],[.0128,0],[.0128,.006],[.0118,.006]],dull)
    b.rod('grip.cap.'+s,'steel',[s*(m.handle*.5-.003),c,rear],[s*m.handle*.5,c,rear],.007,{...iron,n:b.detail(12,8,8)})
  }
  turn(b,'shaft','steel',[0,c,rear],Z,[[.007,.008],[.007,L-.047],[.0075,L-.04],[.012,L-.03],[.014,L-.025],[.014,L-.001]],
    {...iron,n:b.detail(24,16,12),wear:(x,y,z)=>.3+.5*smooth(front-.03,front,z)})
  // Square socket for the spindle of a standpipe tap, open to its full depth.
  b.plate('socket.face','steel',circle(.014,b.detail(24,16,12)),.0016,{holes:[[[q,0],[0,q],[-q,0],[0,-q]]],
    at:[0,c,front-.0008],color:tone.steel,wear:.8,bevel:.0003})
  turn(b,'socket.well','steel',[0,c,front-m.depth],Z,[[q,m.depth-.001],[q,0],[0,0]],{n:4,color:tone.bore,dirt:.6})
  const y=.0035
  b.tube('thong','cloth',[[.015,c+.0085,rear],[.015,c,rear-.009],[.016,y,rear-.02],[.022,y,rear-.045],[.008,y,rear-.066],
    [-.004,y,rear-.05],[.008,y,rear-.022],[.015,.004,rear-.004],[.015,c,rear+.009]],.0025,
    {closed:true,steps:b.detail(45,27,18),sides:b.detail(6,5,4),color:tone.leather,wear:.5,dirt:.5})
}

function wateringLance(b,m,plan) {
  const c=m.axisY, v=m.valve, [g0,g1]=m.grip, R=m.rose, rr=m.roseRadius
  const aim=[Math.sin(m.neck),0,Math.cos(m.neck)], root=sub(R,mul(aim,.035)), paint=paintOf(plan)
  knurl(b,'inlet.nut',[0,c,m.inlet+.009],Z,.017,.018,{bore:.0125,count:24})
  seat(b,'inlet',[0,c,m.inlet+.008],.0125,.0055,.02)
  turn(b,'handle.tang','brass',[0,c,0],Z,[[.0105,m.inlet+.008],[.0105,g0-.002],[.013,g0]],dull)
  // Turned ash grip, darkest and smoothest where the hand closes round it.
  turn(b,'handle.grip','wood',[0,c,0],Z,[[.012,g0],[.0155,g0+.004],[.017,g0+.03],[.0155,g0+.06],[.0165,g1-.025],
    [.0175,g1-.01],[.014,g1-.002],[.012,g1]],{color:tone.wood,n:b.detail(24,16,12),
    wear:(x,y,z)=>.25+.6*(1-smooth(.02,.06,Math.abs(z-(g0+g1)*.5))),dirt:.25})
  turn(b,'handle.ferrule','brass',[0,c,0],Z,[[.0122,g1-.002],[.0135,g1-.002],[.0135,g1+.009],[.0122,g1+.009]],dull)
  b.rod('pipe.stem','brass',[0,c,g1],[0,c,v[2]+.05],.0075,{...brass,n:b.detail(16,12,8)})
  // Plug cock in front of the grip. Its bottom cap is the foot under the handle.
  turn(b,'valve.body','brass',[v[0],0,v[2]],Y,[[0,0],[.008,0],[.009,.001],[.009,.007],[.012,.009],[.015,c-.012],
    [.016,c-.004],[.016,c+.004],[.015,c+.012],[.011,c+.015],[.0075,c+.016],[.0075,c+.021],[.004,c+.022],[.004,c+.027],
    [0,c+.027]],{...brass,dirt:(x,y)=>.15+.5*(1-smooth(0,.012,y))})
  // Rubber drip guard: water running back down the tube falls here, not on the hand.
  turn(b,'guard','rubber',[0,c,v[2]+.035],Z,[[.0075,-.002],[.025,-.002],[rr,-.0008],[rr,.0008],[.025,.002],[.0075,.002]],
    {color:tone.black,n:b.detail(32,24,16),wear:.4,dirt:.5})
  b.rod('tube','brass',[0,c,v[2]+.05],[0,c,.352],.006,{...brass,n:b.detail(16,12,8),dirt:.1})
  b.tube('tube.neck','brass',bend([[0,c,.35],[0,c,.395],root],.03,b.detail(6,4,2)),.006,
    {...brass,steps:b.detail(16,8,4),sides:b.detail(12,8,6)})
  turn(b,'rose.funnel','brass',root,aim,[[.0075,0],[.0085,.004],[.0085,.01],[.024,.03],[.0265,.034],[rr,.035],[.0255,.035],
    [.0255,.0335],[.0225,.03],[.007,.01],[.007,0]],{...brass,n:b.detail(48,32,16),wear:(x,y)=>.3+.5*(1-smooth(0,.008,y))})
  const holes=[]
  if (b.near) {
    holes.push(circle(.0011,6))
    for (const [n,r] of [[6,.007],[12,.014],[18,.0205]]) for (let i=0;i<n;i++) {
      holes.push(circle(.0011,6,r*Math.cos(i*tau/n+r*40),r*Math.sin(i*tau/n+r*40)))
    }
  }
  b.plate('rose.face','brass',circle(.0255,b.detail(48,32,16)),.0012,{holes,at:sub(R,mul(aim,.0008)),rot:[0,m.neck,0],
    color:tone.bright,wear:.4,bevel:0})

  b.rig='lever'
  turn(b,'lever.hub','brass',[v[0],c+.0235,v[2]],Y,[[0,0],[.007,0],[.007,.006],[.0045,.008],[0,.008]],bright)
  b.box('lever.arm','paint',[v[0],.055,v[2]-.036],[.011,.005,.07],{color:paint,radius:.002,wear:.55,dirt:.1})
  b.box('lever.pad','paint',[v[0],.057,v[2]-.068],[.016,.008,.012],{color:paint,radius:.003,wear:.85,dirt:.1})
}

function hoseCoupling(b,m) {
  const c=m.axisY, o=[0,c,0], end=m.stub
  // Male half: threaded nose, hexagon for the spanner, barbed tail in a cut hose.
  turn(b,'male.nose','brass',o,back,[[.008,0],[.0122,0],[.0122,.012],[.011,.012],[.011,.03]],brass)
  turn(b,'male.bore','brass',o,back,[[0,.02],[.008,.02],[.008,0]],{color:tone.bore,dirt:.5})
  threads(b,'male.thread',[0,c,-.0015],back,.0124,4,.003)
  hex(b,'male.hex',[0,c,-.017],Z,.0175,.01)
  if (!b.far) barb(b,'male.tail',[0,c,-.03],back,.0095,.03)
  stub(b,'hose.back',[[0,c,-.034],[0,c-.001,-.06],[0,.016,-.1],[0,.0135,-.13],[0,.0135,-end]])
  clamp(b,'clamp.back',[0,c,-.045],back,.0122)

  b.rig='tail'
  turn(b,'tail.flange','brass',o,Z,[[.008,.0005],[.014,.0005],[.014,.004],[.0095,.004],[.0095,.02],[.011,.022],[.011,.03]],brass)
  turn(b,'tail.bore','brass',o,Z,[[0,.02],[.008,.02],[.008,.0005]],{color:tone.bore,dirt:.5})
  turn(b,'tail.washer','rubber',[0,c,.0004],back,[[.0135,0],[.0085,0]],{color:tone.seal,wear:.3})
  if (!b.far) barb(b,'tail.barb',[0,c,.03],Z,.0095,.03)
  stub(b,'hose.front',[[0,c,.034],[0,c-.001,.06],[0,.016,.1],[0,.0135,.13],[0,.0135,end]])
  clamp(b,'clamp.front',[0,c,.045],Z,.0122)

  // Swivel nut: its lip behind the flange draws the tail onto the washer.
  b.rig='nut'
  knurl(b,'nut',[0,c,-.0015],Z,.021,.019,{bore:.0128,count:32,wear:.7})
  turn(b,'nut.lip','brass',o,Z,[[.0128,.008],[.0098,.008]],dull)
}

function footValve(b,m) {
  const r=m.base, [,py,pz]=m.pin, top=m.tail, bars=b.detail(20,12,8)
  const grime=(x,y)=>Math.min(1,.2+.6*(1-smooth(0,.07,y)))
  turn(b,'strainer.foot','zinc',[0,0,0],Y,[[.03,0],[r,0],[r,.006],[r-.003,.008],[.03,.008],[.03,0]],{...zinc,dirt:grime,wear:.5})
  const holes=[]
  if (b.near) for (const [n,q] of [[1,0],[6,.01],[12,.02]]) for (let i=0;i<n;i++) {
    holes.push(circle(.0026,6,q*Math.cos(i*tau/n),q*Math.sin(i*tau/n)))
  }
  flat(b,'strainer.floor','zinc',circle(.031,b.detail(24,16,12)),.0016,.0045,{holes,color:tone.zinc,dirt:.6,bevel:0})
  // Open cage of wires between the foot ring and the body flange.
  for (let i=0;i<bars;i++) {
    const a=(i+.5)*tau/bars, x=(r-.0025)*Math.cos(a), z=(r-.0025)*Math.sin(a)
    b.rod('strainer.bar.'+i,'zinc',[x,.006,z],[x,m.seat-.006,z],.0016,{...zinc,n:b.detail(6,4,4),dirt:grime})
  }
  b.ring('strainer.band','zinc',[0,.042,0],r-.0025,.002,{...zinc,dirt:grime,n:b.detail(40,24,12),sides:b.detail(6,4,4)})
  turn(b,'body.bell','brass',[0,0,0],Y,[[.03,m.seat-.008],[r+.002,m.seat-.008],[r+.002,m.seat-.002],[r-.001,m.seat],
    [r-.003,m.seat+.008],[.036,.125],[.03,.15],[.024,.158],[.024,.181],[.016,.181]],{...brass,dirt:.3})
  turn(b,'body.port','brass',[0,0,0],Y,[[0,m.seat-.0065],[.03,m.seat-.0065]],{color:tone.bore,dirt:.6})
  hex(b,'body.hex',[0,.188,0],Y,.027,.015)
  barb(b,'tail',[0,.195,0],Y,.016,top-.195,{bore:.011})
  turn(b,'body.throat','brass',[0,0,0],Y,[[.011,.196],[.011,.112],[.026,.1]],{color:tone.bore,dirt:.5})
  if (!b.far) for (let i=0;i<6;i++) {
    const a=(i+.5)*tau/6
    stud(b,'body.bolt.'+i,[(r-.0015)*Math.cos(a),m.seat-.002,(r-.0015)*Math.sin(a)],Y,.0035)
  }
  b.box('body.boss','brass',[0,py,pz-.008],[.034,.022,.02],{...dull,radius:.004})
  b.box('body.stop','brass',[.014,py-.0108,pz+.008],[.006,.006,.008],{...dull,radius:.001})

  // Guide and stop nut hang below the seat and rise with the disc.
  b.rig='poppet'
  b.rod('poppet.stem','steel',[0,.03,0],[0,m.seat,0],.004,{...steel,n:b.detail(10,8,6)})
  hex(b,'poppet.nut',[0,.033,0],Y,.008,.006,{slot:'steel',color:tone.steel})
  for (let i=0;i<3;i++) b.box('poppet.guide.'+i,'brass',[0,.056,0],[.052,.012,.003],{...dull,rot:[0,i*Math.PI/3,0],radius:.001})
  b.rod('poppet.disc','rubber',[0,m.seat+.001,0],[0,m.seat+.007,0],.027,{color:tone.seal,n:b.detail(16,12,8)})

  b.rig='lever'
  const droop=m.throw*.5, f=[Math.cos(droop),-Math.sin(droop)], w=[Math.sin(droop),Math.cos(droop)]
  const q=(t,k)=>[pz+f[0]*t+w[0]*k,py+f[1]*t+w[1]*k], A=m.arm, eye=q(A,0)
  b.rod('lever.shaft','steel',[-.02,py,pz],[.018,py,pz],.004,{...steel,n:b.detail(10,8,6)})
  b.plate('lever.arm','brass',[q(-.008,.005),q(-.008,-.005),q(A-.004,-.0045),q(A+.004,-.006),q(A+.008,0),q(A+.004,.006),
    q(A-.004,.0045)],.004,{holes:[circle(.0028,b.detail(10,8,6),eye[0],eye[1])],rot:[0,-Math.PI/2,0],at:[.014,0,0],
    color:tone.brass,wear:(x,y,z)=>.3+.5*smooth(pz+.03,pz+A,z),dirt:.15})
  b.ring('lever.ring','steel',[.014,eye[1]-.0065,eye[0]],.007,.0012,{...steel,axis:Z,n:b.detail(20,12,8),sides:b.detail(6,4,4)})
}

function wellBucket(b,m) {
  const rb=m.radius, rt=m.topRadius, h=m.lip, [,py]=m.pivot, R=m.bailRadius, wall=.016
  const at=y=>rb+(rt-rb)*y/h
  const oak={color:0x8f6a40,
    wear:(x,y,z)=>Math.min(1,.2+.5*smooth(h-.03,h,y)+.3*(1-smooth(0,.02,y))),
    // The inside stays dark from standing water, the chime from wet ground.
    dirt:(x,y,z)=>Math.hypot(x,z)<at(y)-wall*.6&&y>m.base-.002?.6:Math.min(1,.15+.5*(1-smooth(0,.06,y)))}
  turn(b,'staves','wood',[0,0,0],Y,[[0,m.base-.012],[rb-wall,m.base-.012],[rb-wall,0],[rb,0],[rt,h],[rt-wall,h],
    [at(m.base)-wall,m.base],[0,m.base]],{...oak,n:b.detail(48,32,16)})
  if (!b.far) for (let i=0;i<m.staves;i++) {
    const a=(i+.5)*tau/m.staves, c=Math.cos(a), s=Math.sin(a)
    b.rod('stave.joint.'+i,'wood',[at(.004)*c,.004,at(.004)*s],[at(h-.002)*c,h-.002,at(h-.002)*s],.0011,{n:3,color:0x4d3824,dirt:.5})
  }
  const iron={color:tone.iron,wear:.45,dirt:.3}
  for (const y of [.06,.235]) {
    turn(b,'hoop.'+y,'steel',[0,0,0],Y,[[at(y-.011)+.0002,y-.011],[at(y-.011)+.0028,y-.011],[at(y+.011)+.0028,y+.011],
      [at(y+.011)+.0002,y+.011]],{...iron,n:b.detail(48,32,16)})
    for (const k of signs) stud(b,'hoop.rivet.'+y+'.'+k,[k*.012,y,-at(y)-.0026],back,.0035,{color:tone.iron})
  }
  for (const s of signs) {
    // Two staves run on above the rim as ears for the bail.
    b.plate('ear.'+s,'wood',[[-.025,h-.012],[.025,h-.012],[.025,py+.008],[.016,py+.02],[0,py+.024],[-.016,py+.02],[-.025,py+.008]],
      wall,{holes:[circle(.0065,b.detail(12,8,6),0,py)],rot:[0,-Math.PI/2,0],at:[s*(rt-wall*.5),0,0],color:0x8f6a40,wear:.5,dirt:.2})
    if (!b.far) b.ring('ear.eye.'+s,'steel',[s*(rt+.0006),py,0],.0085,.0018,{...iron,axis:X,n:b.detail(16,10,8),sides:4})
  }

  b.rig='bail'
  const arc=Array.from({length:21},(_,i)=>[R*Math.cos(i*Math.PI/20),py+R*Math.sin(i*Math.PI/20),0])
  b.tube('bail.wire','steel',arc,.004,{steps:b.detail(40,20,10),sides:b.detail(8,6,5),color:tone.iron,
    wear:(x,y)=>Math.min(1,.2+.6*smooth(py+R*.8,py+R,y)),dirt:.2})
  for (const s of signs) {
    b.rod('bail.hook.'+s,'steel',[s*R,py,0],[s*(rt-.022),py,0],.004,{...iron,n:b.detail(8,6,5)})
    b.ball('bail.peen.'+s,'steel',[s*(rt-.022),py,0],.006,{...iron,n:b.detail(10,8,6)})
  }
  b.ring('bail.eye','steel',[0,py+R+.009,0],.007,.003,{...iron,axis:Z,n:b.detail(16,12,8),sides:b.detail(6,5,4)})
  b.ring('bail.swivel','steel',[0,py+R+.021,0],.012,.003,{...iron,axis:X,n:b.detail(20,12,8),sides:b.detail(6,5,4)})
}

// Spray lance standing in its holders: ferrule crimped on the hose end, grip,
// squeeze valve, union, tube and angled nozzle. `side` points away from the tank.
function lance(b,id,[x,y,z],length,side) {
  const top=y+length, vy=y+.116
  turn(b,id+'.ferrule','brass',[x,y,z],Y,[[.0075,-.006],[.0098,-.004],[.0098,.009],[.0085,.012]],dull)
  turn(b,id+'.grip','wood',[x,y,z],Y,[[.0085,.009],[.012,.013],[.014,.034],[.0125,.08],[.0115,.097],[.0095,.1]],
    {color:tone.wood,n:b.detail(16,12,8),wear:(px,py)=>.3+.5*(1-smooth(.02,.05,Math.abs(py-y-.055))),dirt:.2})
  // Valve body with its plunger stem across. The lever hangs from a pin on the
  // body and bears on the stem when the hand closes it against the grip.
  turn(b,id+'.valve','brass',[x,y,z],Y,[[.0105,.098],[.0105,.105],[.0085,.107],[.0085,.126],[.0065,.128],[.0045,.128]],brass)
  b.rod(id+'.stem','brass',[x-side*.007,vy,z],[x+side*.0128,vy,z],.0068,{...dull,n:b.detail(10,8,6)})
  b.box(id+'.lug','brass',[x+side*.011,y+.124,z],[.009,.006,.005],{...dull,radius:0})
  if (!b.far) b.rod(id+'.pin','steel',[x+side*.0138,y+.124,z-.007],[x+side*.0138,y+.124,z+.007],.0018,{...steel,n:6})
  b.box(id+'.lever','brass',[x+side*.0165,y+.083,z],[.003,.086,.009],{...bright,wear:.7,rot:[0,0,side*.07],radius:.001})
  hex(b,id+'.union',[x,y+.132,z],Y,.0085,.008)
  b.rod(id+'.tube','brass',[x,y+.128,z],[x,top+.004,z],.0045,{...brass,n:b.detail(12,8,6)})
  const neck=[x+side*.018,top+.03,z], aim=unit([side*.6,.8,0])
  b.tube(id+'.neck','brass',[[x,top,z],[x,top+.018,z],neck],.0045,{...brass,steps:b.detail(8,6,3),sides:b.detail(8,6,5)})
  turn(b,id+'.nozzle','brass',neck,aim,[[.0045,0],[.0075,.003],[.0075,.011],[.004,.015],[.0012,.015],[.0012,.01],[0,.01]],
    {...bright,n:b.detail(12,8,6)})
}
// Holders on the tank wall: a stirrup ring that takes the shoulder of the
// ferrule, with the hose passing through it, and spring clips round the tube.
function clips(b,id,x,z,wall,heights,foot) {
  const reach=Math.abs(x-wall), to=Math.sign(x-wall)
  for (const y of heights) {
    b.box(id+'.'+y,'zinc',[(x+wall)*.5,y,z],[reach+.01,.011,.02],{...zinc,radius:.002})
    b.ring(id+'.spring.'+y,'zinc',[x,y,z],.0065,.0018,{color:tone.pale,wear:.5,n:b.detail(16,10,8),sides:4})
  }
  b.box(id+'.rest.arm','zinc',[wall+to*(reach-.0105)*.5,foot,z],[reach-.0025,.004,.014],{...zinc,radius:0})
  b.ring(id+'.rest','zinc',[x,foot,z],.0105,.002,{...zinc,wear:.5,n:b.detail(12,8,8),sides:4})
}

function fieldSprayer(b,m,plan) {
  const [a,c]=m.tank, e=m.section, n=b.detail(48,28,16), [px,py,pz]=m.pivot, zq=pz-m.crank, [lx,ly]=m.lance
  const paint=lacquer(paintOf(plan),.0,.05), ring=(y,k=1,grow=0)=>oval(a+grow,c+grow,y,n,e,k)
  // Lacquered sheet skirt with a pressed bead, riveted under the tank and open
  // below, carrying the brass clear of wet ground.
  loft(b,'skirt','paint',[ring(0,1.012,-.004),ring(.008,1,-.004),ring(.026,1,-.004),ring(.031,1,-.0015),ring(.036,1,-.004),
    ring(m.skirt+.004,1,-.004)],paint)
  if (!b.far) {
    loft(b,'skirt.inside','paint',[ring(.001,1,-.0055),ring(m.skirt,1,-.0055)],{...paint,inside:true})
    for (const [i,q] of oval(a-.004,c-.004,.054,8,e).entries()) stud(b,'skirt.rivet.'+i,q,
      [Math.sign(q[0])*Math.abs(q[0]/a)**(e-1)/a,0,Math.sign(q[2])*Math.abs(q[2]/c)**(e-1)/c],.003)
  }
  // Pressed brass shell: two rolled beads stiffen the wall and the band between
  // them is drawn in slightly. Polished by the wearer's back and on the proud
  // beads, dulled low down by spray and soil.
  const bead=y=>Math.max(0,1-Math.abs(y-.118)/.008,1-Math.abs(y-.4)/.008)
  const sheet={color:tone.brass,
    wear:(x,y,z)=>Math.min(1,.2+.5*smooth(c*.6,c,z)*smooth(.1,.2,y)+.3*smooth(m.shoulder,m.top,y)+.3*bead(y)),
    dirt:(x,y)=>Math.min(1,.12+.5*(1-smooth(m.skirt,m.skirt+.08,y)))}
  loft(b,'tank','brass',[ring(.05,.02),ring(.052,.6),ring(.058,.93),ring(.066),ring(.112),ring(.118,1,.003),ring(.124),
    ring(.136,1,-.002),ring(.382,1,-.002),ring(.394),ring(.4,1,.003),ring(.406),ring(m.shoulder),ring(m.shoulder+.03,.965),
    ring(m.top-.015,.87),ring(m.top-.005,.7),ring(m.top,.02)],sheet)
  if (!b.far) b.rod('tank.seam','brass',[0,.07,.001-c],[0,m.shoulder-.01,.001-c],.0016,{...dull,n:4})
  // Drain plug in the tank floor, reached from below inside the skirt.
  hex(b,'tank.drain',[.07,.047,0],Y,.011,.01)
  // Filler closure: screw lid on a soldered neck, sealed by a rubber ring, with
  // grip ribs round the rim, a bow to lift it by and a vent screw.
  const lid=[-.04,m.top,0], around=b.detail(32,20,12)
  turn(b,'lid.neck','brass',lid,Y,[[.04,-.006],[.045,-.004],[.045,.011]],{...brass,n:around})
  turn(b,'lid.seal','rubber',lid,Y,[[.047,.011],[.047,.014],[.03,.014]],{color:tone.seal,wear:.3,dirt:.3,n:around})
  turn(b,'lid.rim','brass',lid,Y,[[.03,.014],[.0505,.014],[.052,.0155],[.052,.0255],[.0505,.027],[.03,.031],[0,.032]],
    {...brass,wear:.55,n:around})
  if (!b.far) for (let i=0;i<8;i++) {
    const t=(i+.5)*tau/8
    b.box('lid.rib.'+i,'brass',add(lid,[.0525*Math.sin(t),.0205,.0525*Math.cos(t)]),[.007,.011,.004],
      {...dull,wear:.8,rot:[0,t,0],radius:0})
  }
  b.tube('lid.bow','brass',[[-.07,m.top+.03,0],[-.06,m.top+.047,0],[-.04,m.top+.051,0],[-.02,m.top+.047,0],[-.01,m.top+.03,0]],.003,
    {...bright,wear:.7,steps:b.detail(12,8,4),sides:b.detail(6,5,4)})
  b.rod('lid.vent','brass',add(lid,[.022,.03,.02]),add(lid,[.022,.038,.02]),.005,{...bright,n:b.detail(8,6,6)})
  // Harness side: padded back rest, a carrying bar in two soldered lugs and
  // leather straps looped and riveted round the bar above. Below, each strap
  // turns round a D-ring held by a staple at the foot of the tank.
  b.box('pad','cloth',[0,.28,c+.008],[.2,.24,.016],{color:0x8c7a5a,radius:.006,
    wear:(x,y)=>.3+.5*(1-smooth(.03,.09,Math.abs(y-.28))),dirt:.3})
  b.rod('strap.bar','steel',[-.1,.455,c+.006],[.1,.455,c+.006],.004,{...steel,n:b.detail(8,6,6)})
  for (const s of signs) {
    ribbon(b,'strap.'+s,'cloth',[[s*.06,.455,c+.006],[s*.07,.44,c+.032],[s*.085,.3,c+.042],[s*.09,.14,c+.03],[s*.09,.104,c+.004]],
      X,.034,.004,{color:tone.leather,wear:(x,y)=>.3+.5*smooth(.25,.4,y),dirt:.3})
    b.box('strap.loop.'+s,'cloth',[s*.06,.453,c+.007],[.036,.02,.016],{color:tone.leather,wear:.5,dirt:.3,radius:.004})
    stud(b,'strap.rivet.'+s,[s*.06,.449,c+.015],Z,.003)
    b.box('strap.lug.'+s,'brass',[s*.1,.455,c-.003],[.012,.016,.028],{...dull,radius:.002})
    b.box('strap.buckle.'+s,'steel',[s*.0881,.2,c+.0345],[.044,.026,.011],{...steel,wear:.6,radius:.002})
    b.box('strap.tip.'+s,'cloth',[s*.09,.101,c+.002],[.036,.014,.01],{color:tone.leather,wear:.5,dirt:.4,radius:.003})
    b.ring('strap.ring.'+s,'steel',[s*.09,.086,c],.014,.0022,{...steel,wear:.6,axis:Z,n:b.detail(16,10,8),sides:4})
    b.box('strap.staple.'+s,'brass',[s*.09,.072,c-.003],[.014,.012,.012],{...dull,radius:0})
  }
  // Service side: lever bracket let into the tank wall, pump barrel in two
  // banded saddles with its gland below, air dome and delivery pipe above.
  b.box('pump.bracket','brass',[px-.031,py,pz],[.046,.03,.03],{...dull,radius:.003})
  b.rod('pump.pin','steel',[px-.03,py,pz],[px+.01,py,pz],.005,{...steel,n:b.detail(10,8,6)})
  turn(b,'pump.barrel','brass',[px,0,zq],Y,[[.006,.232],[.011,.232],[.012,.24],[.018,.242],[.018,.455],[.014,.462],[.014,.47],
    [.02,.474],[.02,.5],[.012,.512],[0,.514]],{...brass,n:b.detail(24,16,12)})
  hex(b,'pump.gland',[px,.229,zq],Y,.0095,.008)
  for (const y of [.27,.43]) {
    b.box('pump.clamp.'+y,'brass',[px-.023,y,zq],[.016,.012,.03],{...dull,radius:.002})
    b.ring('pump.band.'+y,'brass',[px,y,zq],.0188,.002,{...dull,n:b.detail(16,12,8),sides:4})
  }
  b.tube('pump.delivery','brass',[[px-.016,.487,zq],[px-.032,.5,zq],[px-.057,.492,zq]],.005,
    {...brass,steps:b.detail(8,6,3),sides:b.detail(6,6,5)})
  // Lance on the other side, fed through a clamped hose from the plug cock at the back.
  lance(b,'lance',m.lance,.5,-1)
  clips(b,'lance.clip',lx,0,-a,[.25,.42],ly-.006)
  turn(b,'outlet.cock','brass',[-.1,.085,-c+.01],back,[[.009,0],[.009,.015],[.011,.015],[.011,.021],[.0075,.023],[.0075,.033]],brass)
  b.rod('outlet.stem','brass',[-.1,.094,-c-.008],[-.1,.106,-c-.008],.004,{...dull,n:6})
  b.box('outlet.key','brass',[-.1,.108,-c-.008],[.004,.006,.024],{...bright,wear:.8,radius:0})
  clamp(b,'hose.clamp',[-.1,.084,-c-.025],back,.0088)
  b.tube('hose','rubber',[[-.1,.085,-c-.02],[-.105,.07,-c-.05],[-.15,.045,-c-.06],[-.2,.035,-c-.02],[-.215,.03,-.05],[-.2,.04,-.01],
    [lx,.07,0],[lx,.084,0]],.008,{color:tone.black,steps:b.detail(36,21,14),sides:b.detail(8,6,5),wear:.3,dirt:.4})

  b.rig='lever'
  const g=m.grip, u=unit([.03,.14,.2]), g0=sub(g,mul(u,.055))
  b.tube('lever.bar','paint',bend([[px,py,zq],[px,py,pz],[px,.16,.2],g0],.03,b.detail(5,3,2)),.006,
    {color:paintOf(plan),wear:.45,dirt:.15,steps:b.detail(30,14,6),sides:b.detail(8,6,5)})
  turn(b,'lever.boss','steel',[px-.007,py,pz],X,[[.005,0],[.012,0],[.012,.014],[.005,.014]],steel)
  b.rod('lever.crankpin','steel',[px-.008,py,zq],[px+.014,py,zq],.004,{...steel,n:b.detail(8,6,6)})
  turn(b,'lever.grip','wood',g0,u,[[.0065,0],[.0135,0],[.016,.01],[.017,.05],[.0155,.095],[.014,.108],[.008,.11],[0,.11]],
    {color:tone.wood,wear:.75,dirt:.25})

  b.rig='link'
  b.box('link.rod','steel',[px+.011,py+m.rod*.5,zq],[.004,m.rod+.016,.014],{...steel,radius:.002})

  b.rig='plunger'
  b.rod('plunger.rod','steel',[px,py+m.rod,zq],[px,py+m.rod+.18,zq],.005,{color:tone.pale,wear:.5,n:b.detail(10,8,6)})
  b.box('plunger.crosshead','brass',[px,py+m.rod+.006,zq],[.012,.016,.014],{...dull,radius:.002})
  b.rod('plunger.pin','steel',[px-.006,py+m.rod,zq],[px+.014,py+m.rod,zq],.0035,{...steel,n:b.detail(8,6,6)})
}

function compressionSprayer(b,m,plan) {
  const r=m.radius, sh=m.shoulder, top=m.top, [lx,ly]=m.lance, color=paintOf(plan), web=0x6c6a4f
  // Bare on the foot ring, the proud beads and the shoulder, scuffed where the sling rides.
  const bead=y=>Math.max(0,1-Math.abs(y-.03)/.006,1-Math.abs(y-sh)/.006)
  const paint={color,wear:(x,y)=>Math.min(1,.14+.5*(1-smooth(0,.03,y))+.3*smooth(sh,top,y)+.3*bead(y)+
      .25*smooth(r*.75,r,x)*smooth(.08,.12,y)*(1-smooth(.28,.32,y))),
    dirt:(x,y)=>Math.min(1,.1+.6*(1-smooth(0,.05,y)))}
  // One pressed shell: foot ring round a dished floor, two rolled beads and a stepped shoulder.
  turn(b,'tank','paint',[0,0,0],Y,[[0,.014],[r-.013,.01],[r-.007,0],[r,0],[r,.006],[r-.0015,.012],[r-.0015,.025],
    [r+.002,.03],[r-.0015,.035],[r-.0015,sh-.005],[r+.002,sh],[r-.0015,sh+.005],[r-.006,sh+.022],[r-.022,sh+.042],
    [r-.045,top-.006],[.034,top],[.026,top]],{...paint,n:b.detail(48,28,16)})
  if (!b.far) b.rod('tank.seam','paint',[0,.02,.001-r],[0,sh,.001-r],.0012,{color,n:4,dirt:.3})
  // Screw-in pump head, the only closure: two wings unscrew it from its rubber
  // seal and the whole pump lifts out to fill the pot.
  turn(b,'head.neck','brass',[0,top,0],Y,[[.026,-.003],[.029,0],[.029,.005],[.012,.005]],brass)
  turn(b,'head.seal','rubber',[0,top,0],Y,[[.031,.005],[.031,.008],[.012,.008]],{color:tone.seal,wear:.3,dirt:.3,n:b.detail(24,16,12)})
  turn(b,'head.cap','brass',[0,top,0],Y,[[.012,.008],[.0325,.008],[.034,.0095],[.034,.0205],[.0325,.022],[.014,.024]],
    {...brass,wear:.6,n:b.detail(32,20,12)})
  for (const s of signs) b.box('head.wing.'+s,'brass',[0,top+.015,s*.04],[.012,.012,.02],{...dull,wear:.8,radius:.003})
  turn(b,'head.gland','brass',[0,top,0],Y,[[.014,.024],[.012,.032],[.0075,.038],[.0045,.04]],{...bright,n:b.detail(24,16,12)})
  turn(b,'relief','brass',[.045,sh+.045,.03],Y,[[0,0],[.008,0],[.008,.012],[.006,.014],[.006,.02],[.009,.021],[.009,.025],[0,.026]],dull)
  if (!b.far) b.ring('relief.pull','steel',[.045,sh+.077,.03],.006,.001,{...steel,axis:X,n:12,sides:4})
  // Service side: outlet elbow on the shoulder with its spanner hexagon and a clamped hose.
  const out=unit([0,.5,-.87]), port=[0,sh+.04,-.05]
  turn(b,'outlet.elbow','brass',port,out,[[.008,0],[.008,.02],[.007,.02],[.007,.028]],brass)
  hex(b,'outlet.hex',add(port,mul(out,.015)),out,.0115,.006)
  clamp(b,'hose.clamp',add(port,mul(out,.03)),out,.0078)
  b.tube('hose','rubber',[[0,sh+.052,-.07],[0,sh+.045,-.1],[-.02,.3,-.118],[-.075,.13,-.115],[-.125,.045,-.06],[-.128,.04,-.015],
    [lx,.052,0],[lx,.064,0]],.007,{color:tone.black,steps:b.detail(36,21,14),sides:b.detail(8,6,5),wear:.3,dirt:.4})
  lance(b,'lance',m.lance,.475,-1)
  clips(b,'lance.clip',lx,0,-r,[.215,.33],ly-.006)
  // Webbing sling on the far side. Each end is folded round a wire loop that a
  // riveted tab holds flat against the shell, and one slide sets the length.
  for (const [y,k] of [[.33,-1],[.07,1]]) {
    b.ring('strap.ring.'+y,'steel',[r+.0035,y,0],.016,.0018,{...steel,wear:.6,axis:X,n:b.detail(16,10,8),sides:4})
    b.box('strap.tab.'+y,'paint',[r+.002,y-k*.016,0],[.007,.014,.018],{color,wear:.5,dirt:.2,radius:.002})
    stud(b,'strap.rivet.'+y,[r+.0055,y-k*.019,0],X,.003)
    b.box('strap.fold.'+y,'cloth',[r+.007,y+k*.022,0],[.008,.02,.03],{color:web,wear:.5,dirt:.35,radius:.003})
  }
  ribbon(b,'strap','cloth',[[r+.007,.31,0],[r+.03,.29,0],[r+.036,.2,0],[r+.03,.11,0],[r+.007,.09,0]],Z,.028,.003,
    {color:web,wear:.4,dirt:.35})
  b.box('strap.slide','steel',[r+.032,.14,0],[.006,.022,.034],{...steel,wear:.6,radius:.002})

  b.rig='plunger'
  b.rod('plunger.rod','steel',[0,.2,0],[0,m.handleY,0],.004,{color:tone.pale,wear:.5,n:b.detail(10,8,6)})
  b.box('plunger.lug','steel',[0,top+.044,0],[.016,.004,.004],{...steel,radius:.001})
  turn(b,'plunger.tee','brass',[0,m.handleY-.022,0],Y,[[.0045,0],[.008,0],[.008,.014],[.0045,.014]],dull)
  turn(b,'plunger.handle','wood',[-.062,m.handleY,0],X,[[0,0],[.012,0],[.015,.006],[.017,.03],[.0155,.062],[.017,.094],
    [.015,.118],[.012,.124],[0,.124]],{color:tone.wood,n:b.detail(24,16,12),wear:(x)=>.4+.5*smooth(.02,.05,Math.abs(x)),dirt:.2})
}

function dripCan(b,m,plan) {
  const r=m.radius, lip=m.lip, base=m.base, floor=base-.008, [,cy,cz]=m.cock, tip=m.tip, color=paintOf(plan)
  const paint=lacquer(color,.008,.07)
  // Lacquered stand: hoop, three splayed legs on low pads and a lower brace.
  turn(b,'stand.hoop','paint',[0,0,0],Y,[[r-.006,floor-.012],[r+.002,floor-.012],[r+.002,floor],[r-.006,floor],
    [r-.006,floor-.012]],{...paint,n:b.detail(48,28,16)})
  for (const [i,f] of legs(m.standRadius,-Math.PI/2).entries()) {
    const head=[(r-.002)*f.c,floor-.006,(r-.002)*f.s], foot=[f.x,.012,f.z]
    pad(b,'pad.'+i,foot,.02,.006)
    b.ball('stand.foot.'+i,'steel',foot,.007,{...steel,dirt:.5,n:b.detail(12,8,6)})
    b.rod('stand.leg.'+i,'paint',head,foot,.006,{...paint,n:b.detail(12,8,6)})
    stud(b,'stand.rivet.'+i,[(r+.002)*f.c,floor-.006,(r+.002)*f.s],[f.c,0,f.s],.0035)
  }
  const k=(floor-.066)/(floor-.018)
  b.ring('stand.brace','paint',[0,.06,0],r-.002+(m.standRadius-r+.002)*k-.009,.003,{...paint,n:b.detail(40,20,12),sides:b.detail(6,4,4)})
  // Open zinc vessel with a real floor, rolled rim and soldered seam.
  const sheet={color:tone.zinc,wear:(x,y)=>Math.min(1,.15+.5*smooth(lip-.02,lip,y)),
    dirt:(x,y,z)=>Math.min(1,.1+.5*(1-smooth(floor,floor+.06,y))+(z<-r*.95?.2:0))}
  turn(b,'vessel','zinc',[0,0,0],Y,[[0,floor+.003],[r-.005,floor+.003],[r-.003,floor],[r,floor],[r+.001,floor+.006],
    [r,floor+.012],[r,lip-.008],[r+.0015,lip-.002],[r+.0015,lip],[r-.001,lip],[r-.001,lip-.01],[r-.001,base+.003],
    [r-.004,base],[0,base]],{...sheet,n:b.detail(56,32,16)})
  b.ring('vessel.rim','zinc',[0,lip-.001,0],r+.0005,.0032,{color:tone.pale,wear:.5,n:b.detail(56,32,16),sides:b.detail(8,5,4)})
  if (!b.far) {
    for (const y of [.2,.3]) b.ring('vessel.bead.'+y,'zinc',[0,y,0],r+.0008,.0018,{color:tone.pale,n:b.detail(56,32,16),sides:4})
    b.rod('vessel.seam','zinc',[.012,floor+.012,-r],[.012,lip-.008,-r],.0012,{n:4,color:0x9d9884,dirt:.3})
  }
  ribbon(b,'handle','zinc',[[0,.31,-r],[0,.315,-r-.03],[0,.25,-r-.036],[0,.19,-r-.03],[0,.195,-r]],X,.022,.0025,
    {color:tone.zinc,wear:(x,y)=>.3+.5*(1-smooth(.02,.05,Math.abs(y-.25))),dirt:.15})
  for (const y of [.31,.195]) for (const s of signs) stud(b,'handle.rivet.'+y+'.'+s,[s*.006,y,-r-.001],back,.003,{slot:'zinc',color:tone.pale})
  // Drip cock at the foot of the wall: boss, tapered plug, spigot and a thin down pipe.
  turn(b,'cock.boss','brass',[0,cy,r-.002],Z,[[.011,0],[.011,.006],[.008,.008],[.008,cz-r-.004]],brass)
  turn(b,'cock.plug','brass',[0,0,cz],Y,[[0,cy-.016],[.007,cy-.016],[.0085,cy-.013],[.0105,cy-.008],[.0105,cy+.008],
    [.0085,cy+.012],[.0055,cy+.014],[.0055,cy+.022],[0,cy+.022]],dull)
  turn(b,'cock.spigot','brass',[0,cy,cz+.008],Z,[[.0065,0],[.0065,.012],[.0045,.016]],brass)
  b.tube('cock.pipe','brass',[[0,cy,cz+.02],[0,cy-.002,cz+.034],[0,cy-.017,tip[2]-.001],[0,tip[1]+.025,tip[2]],[0,tip[1]+.006,tip[2]]],.003,
    {...brass,steps:b.detail(20,10,5),sides:b.detail(8,6,5)})
  turn(b,'cock.tip','brass',[0,tip[1]+.008,tip[2]],down,[[.003,0],[.0038,.002],[.0025,.008],[.0012,.008],[.0012,.004],[0,.004]],
    {...bright,n:b.detail(12,8,6)})

  b.rig='key'
  turn(b,'key.stem','brass',[0,cy+.022,cz],Y,[[0,0],[.004,0],[.004,.008],[0,.008]],dull)
  b.box('key.wing','brass',[0,cy+.034,cz],[.04,.012,.004],{...bright,radius:.002,wear:.8})
}

const emitters={rotarySprinkler,impactSprinkler,fanSprinkler,brassNozzle,hoseGun,hoseSplitter,tapKey,wateringLance,
  hoseCoupling,footValve,wellBucket,fieldSprayer,compressionSprayer,dripCan}

export function emit(b,plan) {
  if (!Object.hasOwn(emitters,plan.kind)) throw new RangeError('Unknown irrigation object '+plan.kind)
  emitters[plan.kind](b,plan.measures,plan)
  b.rig='fixed'
}
