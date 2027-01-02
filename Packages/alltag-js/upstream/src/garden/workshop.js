import { X, Y, Z, add, sub, mul, unit } from '../math.js'
import { bend, signs, paintOf } from '../geometry.js'

const smooth=(a,b,x)=>{
  const t=Math.max(0,Math.min(1,(x-a)/(b-a)))
  return t*t*(3-2*t)
}

function bucket(b,{pivot}) {
  const zinc={color:0x9b9f9a,
    wear:(x,y,z,ny)=>Math.min(1,.08+.5*(1-smooth(.006,.04,y))+.32*smooth(.276,.292,y)),
    dirt:(x,y)=>Math.min(1,.08+.62*(1-smooth(.012,.065,y)))}
  b.lathe('body.sheet','zinc',[[0,.009],[.111,.009],[.113,.004],[.116,.007],[.117,.035],
    [.118,.04],[.139,.213],[.141,.22],[.148,.286],[.149,.292],[.146,.293],[.145,.289],
    [.113,.014],[.109,.011],[0,.011]],zinc)
  b.rod('body.floor','zinc',[0,.012,0],[0,.014,0],.108,{n:b.detail(36,20,10),color:0x989b94,wear:.34,dirt:.28})
  b.tube('body.seam','zinc',[[0,.03,-.118],[0,.105,-.128],[0,.205,-.141],[0,.282,-.149]],.0012,
    {steps:b.detail(18,10,6),color:0x868a83,wear:.2,dirt:.12})
  b.ring('body.foot','steel',[0,.004,0],.114,.004,{color:0x837965,dirt:.77,wear:.62})
  b.ring('body.lip','zinc',[0,.292,0],.148,.004,{color:0xb8b8ac,wear:.8})
  for (const [r,y] of [[.118,.04],[.141,.217]]) b.ring('body.beading.'+y,'zinc',[0,y,0],r,.0026,{...zinc,wear:.42})
  for (const s of signs) {
    b.box('handle.ear.'+s,'zinc',[s*.143,.244,0],[.008,.056,.048],{...zinc,rot:[0,0,-s*.122],radius:.002})
    b.rod('handle.pin.'+s,'steel',[s*.133,.247,0],[s*.159,.247,0],.007,{color:0x7a7768,wear:.4})
    b.ring('handle.eye.'+s,'steel',[s*.154,.247,0],.01,.0034,{axis:X,rig:'handle'})
    if (!b.far) for (const j of signs) b.ball('ear.rivet.'+s+'.'+j,'zinc',[s*.148,.232,j*.014],.0042,{n:8})
  }
  b.rig='handle'
  const arc=Array.from({length:21},(_,i)=>{
    const a=Math.PI*i/20
    return [.154*Math.cos(a),pivot[1]+.169*Math.sin(a),0]
  })
  b.tube('bail.wire','steel',arc,.0037,{steps:b.detail(36,20,12),color:0x989685,
    wear:(x,y)=>Math.min(1,.12+.5*smooth(.34,.42,y)),dirt:.08})
  b.lathe('bail.grip','wood',[[.004,-.056],[.012,-.056],[.014,-.051],[.013,.051],[.012,.056],[.004,.056]],
    {axis:X,at:[0,.424,0],n:b.detail(22,12,8),wear:(x)=>Math.min(1,.28+.56*(1-Math.abs(x)/.056)),
      dirt:.09,color:0xb38754})
}
function coupling(b,id,p,axis) {
  b.lathe(id+'.fitting','brass',[[.012,-.041],[.014,-.041],[.014,-.021],[.016,-.021],
    [.017,-.008],[.013,-.006],[.013,.004],[.009,.004],[.009,-.026]],{axis,at:p,n:b.detail(24,12,8),color:0xb49051})
  b.rod(id+'.hex','brass',add(p,mul(axis,-.023)),add(p,mul(axis,-.014)),.019,{n:6,color:0x9c773d})
  if (!b.far) b.ring(id+'.seal','rubber',add(p,mul(axis,-.002)),.013,.0016,{axis,n:16})
  b.ring(id+'.strain','rubber',add(p,mul(axis,-.008)),.0108,.0022,
    {axis,n:b.detail(20,12,8),sides:5,wear:.3})
}
function hose(b,{path,radius}) {
  const points=path.length>2?bend(path,.14,b.detail(5,3,2)):path
  const ground=(x,y,z,ny)=>{
    const low=1-smooth(radius*.8,radius*2.35,y)
    return Math.min(1,low*Math.max(0,Math.min(1,(-ny-.18)/.72)))
  }
  b.tube('hose.skin','rubber',points,radius,{color:0x37603c,
    steps:Math.min(4096,Math.max(8,points.length*b.detail(4,2,1))),
    wear:(x,y,z,ny)=>.84*ground(x,y,z,ny),dirt:(x,y,z,ny)=>.76*ground(x,y,z,ny)})
  coupling(b,'inlet',path[0],unit(sub(path[0],path[1])))
  coupling(b,'outlet',path.at(-1),unit(sub(path.at(-1),path.at(-2))))
}
function reel(b,m,paint) {
  const {pivot}=m
  const tube={color:paint,
    wear:(x,y,z,ny)=>Math.min(1,.1+.58*(1-smooth(.008,.075,y))+.12*Math.max(0,ny)),
    dirt:(x,y)=>Math.min(1,.44*(1-smooth(.01,.09,y)))}
  for (const s of signs) {
    const f=s*.194
    b.tube('base.loop.'+s,'paint',bend([[f,.279,0],[f,.014,.196],[f,.014,-.199],[f,.279,0]],.04),.012,{...tube,steps:32})
    for (const j of signs) b.rod('base.foot.'+s+'.'+j,'rubber',[f,.014,j*.152],[f,.014,j*.19],.014,
      {n:12,wear:.5,dirt:.62})
    b.rod('frame.back.'+s,'paint',[f,.248,0],[f,.531,-.135],.012,{...tube,wear:.18})
    b.rod('axle.bush.'+s,'zinc',[s*.143,.279,0],[s*.218,.279,0],.026,{wear:.28,dirt:.2})
    b.ring('drum.rim.'+s,'paint',[s*.153,.279,0],m.radius,.009,{axis:X,...tube,rig:'drum'})
    for (let j=0;j<6;j++) {
      const t=j*Math.PI/3
      b.rod('drum.spoke.'+s+'.'+j,'paint',[s*.153,.279,0],[s*.153,.279+m.radius*Math.cos(t),m.radius*Math.sin(t)],.0078,
        {...tube,rig:'drum',wear:.22})
    }
  }
  b.rod('frame.handle','paint',[-.2,.531,-.135],[.2,.531,-.135],.013,
    {...tube,wear:(x)=>Math.min(1,.12+.34*(1-Math.abs(x)/.2)),dirt:.06})
  const grip=Array.from({length:7},(_,i)=>[-.115+i*.23/6,.531,-.135])
  b.tube('frame.grip','rubber',grip,.017,{steps:24,
    wear:(x)=>Math.min(1,.34+.46*(1-Math.abs(x)/.115)),dirt:.08})
  coupling(b,'outlet',[-.237,.279,0],[-1,0,0])
  b.rod('outlet.spindle','zinc',[-.234,.279,0],[-.145,.279,0],.013,
    {n:b.detail(16,10,6),wear:.26,dirt:.12})
  b.ring('outlet.bearing','steel',[-.153,.279,0],.023,.003,{axis:X,color:0x88877b,wear:.42})
  b.rig='drum'
  b.rod('drum.core','zinc',[-.147,.279,0],[.147,.279,0],.118,{n:b.detail(36,20,10),wear:.24,dirt:.18})
  const rounds=11
  const coil=Array.from({length:rounds*16+1},(_,i)=>{
    const a=i/16*Math.PI*2
    return [-.134+i/16*.02435,.279+.134*Math.cos(a),.134*Math.sin(a)]
  })
  b.tube('drum.hose','rubber',coil,.0122,{steps:b.detail(36,20,11)*rounds,sides:b.detail(10,6,4),color:0x3e613d,
    wear:(x,y,z)=>Math.min(1,.12+.42*(Math.hypot(y-pivot[1],z)-.126)/.014),
    dirt:(x,y)=>Math.min(1,.12+.28*(1-smooth(.13,.25,y)))})
  b.rod('crank.bar','paint',[.214,.279,0],[.214,.396,0],.01,{...tube,wear:.38})
  const crankGrip=Array.from({length:5},(_,i)=>[.207+i*.1/4,.396,0])
  b.tube('crank.handle','wood',crankGrip,.016,{steps:16,
    wear:(x)=>Math.min(1,.32+.44*(1-Math.abs(x-.257)/.05)),dirt:.1})
}
function ladder(b,m) {
  const {length:L}=m
  for (const [rig,x] of [['stairs',.232],['prop',.187]]) {
    const foldSign=rig==='stairs'?1:-1
    b.rig=rig
    for (const s of signs) {
      b.box('string.'+rig+'.'+s,'wood',[s*x,-L*.5,0],[.039,L,.051],{color:0xab783d,radius:.005,
        wear:(px,y,z)=>Math.min(1,.08+.48*(1-smooth(-L+.04,-L+.19,y))),
        dirt:(px,y)=>Math.min(1,.58*(1-smooth(-L+.025,-L+.18,y)))})
      b.rig=rig+'Foot.'+s
      b.box('boot.sole.'+rig+'.'+s,'rubber',[0,-.009,0],[.054,.018,.082],
        {radius:.005,wear:.58,dirt:.66})
      b.rig=rig
      b.box('boot.sleeve.'+rig+'.'+s,'rubber',[s*x,-L+.025,0],[.047,.05,.058],
        {color:0x292925,radius:.006,wear:.32,dirt:.58})
      for (const face of signs) {
        b.box('cheek.'+rig+'.'+s+'.'+face,'steel',[s*x,-.026,face*.028],[.058,.112,.004],
          {color:0x706955,radius:.003,wear:.34,dirt:.16})
        if (!b.far) b.rod('cheek.pin.'+rig+'.'+s+'.'+face,
          'zinc',[s*x,-.061,face*.029],[s*x,-.061,face*.035],.0042,{n:8,wear:.35})
      }
    }
    if (rig==='stairs') {
      b.box('cap.top','wood',[0,-.014,0],[.51,.028,.13],{rot:[m.angle,0,0],color:0xb98a53,
        radius:.004,wear:(px,y,z,ny)=>Math.min(1,.14+.32*Math.max(0,ny)),dirt:.08})
      for (let i=1;i<=5;i++) {
        const y=-i*.262
        b.box('tread.'+i,'wood',[0,y,0],[.443,.025,.084],{rot:[m.angle,0,0],color:0xbe8e56,
          radius:.003,wear:(px,py,pz,ny)=>Math.min(1,.12+.42*Math.max(0,ny)+
            .28*Math.exp(-((px/.075)**2))*Math.max(0,ny)),
          dirt:(px,py,pz)=>Math.min(1,.18+.18*(1-smooth(.25,.55,Math.abs(px))))})
        if (!b.far) for (const s of signs) b.rod('tread.pin.'+i+'.'+s,'steel',
          [s*.211,y,0],[s*.255,y,0],.0053,{n:8,wear:.35})
      }
    } else for (const i of [1,3,5]) {
      const y=-i*.262
      b.rod('tie.'+i,'wood',[-x,y,0],[x,y,0],.011,{wear:.22,dirt:.14})
      if (!b.far) for (const s of signs) for (const face of signs) {
        b.ball('tie.pin.'+i+'.'+s+'.'+face,'zinc',[s*x,y,face*.028],.0042,{n:8,wear:.35})
      }
    }
  }
  b.rig='stairs'
  b.rod('hinge.axle','steel',[-.27,0,0],[.27,0,0],.01,{n:12,wear:.42})
}
function rack(b,m) {
  const centers=Array.from({length:m.count},(_,i)=>(i-1)*m.spacing)
  const touch=x=>Math.max(0,...centers.map(c=>Math.exp(-(((x-c)/.052)**2))))
  b.box('cleat','wood',[0,.052,.025],[1.24,.104,.05],{color:0x86603a,
    wear:(x,y,z,ny)=>Math.min(1,.08+.4*touch(x)+.16*Math.max(0,ny)),
    dirt:(x,y)=>Math.min(1,.12+.24*touch(x))})
  for (const s of signs) {
    b.rod('washer.'+s,'zinc',[s*.558,.05,.049],[s*.558,.05,.053],.017,{n:b.detail(24,12,8),dirt:.38})
    b.rod('lag.'+s,'steel',[s*.558,.05,.002],[s*.558,.05,.058],.008,{n:6,wear:.28})
    if (!b.far) b.rod('lag.slot.'+s,'zinc',[s*.558-.003,.05,.058],[s*.558+.003,.05,.058],.0012,{n:6})
  }
  for (const s of signs) {
    b.rod('cleat.bead.'+s,'wood',[-.617,.052+s*.041,.049],[.617,.052+s*.041,.049],.003,
      {n:b.detail(10,6,4),color:0x674428,wear:.47})
  }
  for (let j=0;j<m.count;j++) {
    const x=(j-1)*m.spacing
    b.box('cleat.rub.'+j,'wood',[x,.052,.0504],[.056,.054,.001],
      {color:0xa78354,radius:.006,wear:.52,dirt:.16})
    b.box('hook.plate.'+j,'steel',[x,.055,.053],[.052,.05,.006],{color:0x77796f,radius:.003,wear:.38})
    if (!b.far) for (const s of signs) b.ball('hook.screw.'+j+'.'+s,'zinc',
      [x+s*.017,.055,.056],.0045,{n:8,wear:.3})
    b.rod('hook.socket.'+j,'steel',[x,.055,.056],[x,.055,.079],.010,{n:b.detail(16,10,6),wear:.42})
    b.rod('hook.brace.'+j,'steel',[x,.034,.056],[x,.054,.107],.004,{n:8})
    const path=[[x,.055,.057],[x,.055,.132],[x,.055,.145],[x,.075,.153],[x,.087,.148],[x,.087,.128]]
    b.tube('hook.'+j,'steel',bend(path,.016),.0055,{color:0x64675f,wear:(px,y,z)=>
      Math.min(1,.18+.35*smooth(.08,.14,z)+.16*smooth(.06,.085,y)),dirt:.12})
    b.rod('hook.grip.'+j,'rubber',[x,.055,.078],[x,.055,.132],.0078,{color:0x382e28,wear:.53})
    if (!b.far) for (const z of [.082,.126]) b.rod('grip.rib.'+j+'.'+z,'rubber',
      [x,.055,z],[x,.055,z+.003],.0086,{n:10,color:0x261f1b,wear:.52})
    b.ball('hook.end.'+j,'steel',[x,.087,.128],.0058,{wear:.38})
  }
}
export function equipment(b,plan) {
  const emit={bucket,hose,hoseReel:reel,stepLadder:ladder,toolRack:rack}[plan.kind]
  if (!emit) throw new RangeError('Unknown workshop object '+plan.kind)
  emit(b,plan.measures,paintOf(plan))
}
