import { clamp, sample, mul, add } from '../math.js'
import { bend, circle, signs, paintOf } from '../geometry.js'
import { rest, brace, braceGrip, braceBow, drill, blockBed } from './workshop-plans.js'
import { stage, smooth, roundRect, ticks, sweep, loft, facets, toothed } from './workshop-parts.js'

const X=[1,0,0],Y=[0,1,0],Z=[0,0,1]
const FLAT=[-Math.PI/2,0,0],SIDE=[0,Math.PI/2,0]
const wood={beech:0xc29359,hornbeam:0xcdb084,rosewood:0x6b3a22,pear:0xa86a43,box:0xd6b26c}
const metal={bright:0x9a9d98,dark:0x4f5354,brass:0xc49a4d,cast:0x55585a}
const INK=0x1d1b18

// --- Measuring and marking -------------------------------------------------

function foldingRule(b,plan) {
  const m=plan.measures,{length:L,width:W,thickness:t,gap:g,links:n}=m,P=t+g,J=L/2-m.joint,top=(n-1)*P
  const paint=sample(plan.seed,'rule')<.62?0xe0b53b:0xebe4d0
  const outline=roundRect(L,W,.0035,b.detail(4,2,1))
  for (let i=0;i<n;i++) {
    b.rig=i===n-1?'link':'fixed'
    // Free ends and the thumb area of the pack polish through the paint.
    b.plate('link.'+i,'paint',outline,t,{rot:FLAT,at:[0,i*P+t/2,0],color:paint,bevel:.0004,
      wear:(x,y,z)=>clamp(.1+.55*smooth(L/2-.018,L/2,Math.abs(x))+.3*smooth(W/2-.0015,W/2,Math.abs(z))+
        .3*Math.exp(-((x/.03)**2))*smooth(top-.002,top+t,y)),
      dirt:(x,y)=>clamp(.14+.42*(1-smooth(0,.005,y))+.22*smooth(L/2-.03,L/2,Math.abs(x)))})
  }
  b.rig='fixed'
  // Spring plates sit in the gap between links, one at every joint.
  for (let k=0;k<n-1;k++) {
    const x=k%2?-J:J
    b.rod('joint.plate.'+k,'brass',[x,k*P+t,0],[x,k*P+t+g*.9,0],.0062,{n:b.detail(20,12,8),color:metal.brass,wear:.4})
  }
  b.box('cap.0','brass',[-L/2+.0028,t/2,0],[.006,t,W+.0004],{radius:.0006,color:0xb58f47,wear:.7,dirt:.3})
  b.rig='link'
  b.ball('joint.rivet','brass',[J,top+t,0],[.0028,.00035,.0028],{n:b.detail(14,8,6),color:metal.brass,wear:.6})
  b.box('cap.link','brass',[-L/2+.0028,top+t/2+.00015,0],[.006,t+.0003,W+.0004],{radius:.0006,color:0xb58f47,wear:.75})
  ticks(b,'scale.link.front',{at:[-L/2+.0006,top+t,W/2],along:X,across:[0,0,-1],normal:Y,length:L-.0012})
  ticks(b,'scale.link.back',{at:[-L/2+.0006,top+t,-W/2],along:X,across:Z,normal:Y,length:L-.0012,scale:.8})
  b.rig='fixed'
  if (!b.far) ticks(b,'scale.under',{at:[L/2-.0006,(n-2)*P+t,W/2],along:[-1,0,0],across:[0,0,-1],normal:Y,length:L-.0012})
}

function spiritLevel(b,plan) {
  const m=plan.measures,{length:L,height:H,thickness:d,plate:pt}=m,hl=L/2-.002
  const [vx,vy,vr]=m.vial,[px,py]=m.plumb,[gx,gy]=m.grip
  const body=[[-hl,0],[hl,0],[hl,H],[.04,H],[.04,H-.017],[-.04,H-.017],[-.04,H],[-hl,H]]
  // No bevel: an extrude bevel widens the outline and would cut below the sole.
  b.plate('body','wood',body,d,{bevel:0,color:wood.pear,
    holes:[roundRect(.022,.05,.008,b.detail(4,2,1),px,py),roundRect(.1,.03,.013,b.detail(5,3,1),gx,gy)],
    wear:(x,y,z,ny)=>clamp(.08+.55*(1-smooth(.001,.006,y))+.45*Math.exp(-(((x-gx)/.06)**2+((y-gy)/.03)**2))+
      .18*smooth(H-.006,H,y)),
    dirt:(x,y)=>clamp(.1+.5*(1-smooth(0,.012,y))+.2*Math.exp(-(((x-gx)/.07)**2)))})
  b.plate('cap.plate','brass',roundRect(L-.004,d,.002,b.detail(3,1,1)),pt,{rot:FLAT,at:[0,H+pt/2,0],bevel:.0003,
    holes:[roundRect(.064,.009,.0042,b.detail(3,2,1),vx,0)],color:metal.brass,wear:(x)=>clamp(.4+.4*smooth(.15,.29,Math.abs(x)))})
  for (const s of signs) {
    b.box('shoe.'+s,'brass',[s*(L/2-.001),H/2,0],[.002,H,d],{radius:.0005,color:0xb08a45,wear:.55,dirt:.35})
    if (!b.far) for (const k of signs) {
      b.ball('shoe.screw.'+s+'.'+k,'brass',[s*L/2,H/2+k*.02,0],[.0004,.0021,.0021],{n:8,color:0x9e7b3c})
      b.ball('plate.screw.'+s+'.'+k,'brass',[s*(k>0?.27:.12),H+pt,0],[.0019,.0003,.0019],{n:8,color:0x9e7b3c})
    }
  }
  // Glass vials bedded in plaster; the bubble reads between two rings.
  const vial=(id,at,axis,bubble)=>{
    b.lathe(id+'.glass','window',[[0,-.028],[.0035,-.0278],[.0052,-.026],[vr,-.02],[vr,.02],[.0052,.026],[.0035,.0278],[0,.028]],
      {axis,at,n:b.detail(24,12,8)})
    b.lathe(id+'.spirit','water',[[0,-.024],[vr-.0009,-.0236],[vr-.0009,.0236],[0,.024]],{axis,at,n:b.detail(20,10,8),color:0xc7d35b})
    b.ball(id+'.bubble','glass',add(at,bubble),axis===X?[.0065,.0021,.0026]:[.0026,.0065,.0021],{n:b.detail(12,8,6),color:0xf2f4e4})
    for (const s of signs) b.ring(id+'.line.'+s,'paint',add(at,mul(axis,s*.0058)),vr+.00005,.0003,{axis,color:INK,sides:4,n:b.detail(20,12,8)})
  }
  vial('vial',[vx,vy,0],X,[0,.0024,0])
  vial('plumb',[px,py,0],Y,[0,.014,.0018])
  for (const s of signs) {
    b.box('bed.'+s,'clay',[vx+s*.034,H-.0105,0],[.012,.013,.02],{radius:.001,color:0xe6dfcd,dirt:.3})
    b.box('window.'+s,'window',[vx,H-.0088,s*(d/2-.0006)],[.079,.0162,.0012],{radius:.0004})
    b.plate('bezel.'+s,'brass',roundRect(.03,.058,.011,b.detail(4,2,1),0,0),.0008,
      {at:[px,py,s*(d/2+.0004)],holes:[roundRect(.022,.05,.008,b.detail(4,2,1))],color:metal.brass,wear:.45})
  }
  ticks(b,'scale',{at:[-.28,H-.0015,d/2],along:X,across:[0,-1,0],normal:Z,length:.56,
    skip:s=>Math.abs(s-.28)<.043||Math.abs(s-.28-px)<.017})
}

function trySquare(b,plan) {
  const m=plan.measures,[L,w,bt]=m.blade,[sw,st,sl]=m.stock,yb=st/2,z0=sl/2
  const grip=(x,y,z)=>Math.exp(-(((z)/.05)**2))
  b.plate('stock','wood',[[-.003,-z0],[-.003,z0],[-sw+.008,z0],[-sw,z0-.008],[-sw,-z0+.008],[-sw+.008,-z0]],st-.0004,
    {rot:FLAT,at:[0,yb,0],bevel:.0015,color:wood.rosewood,
      wear:(x,y,z,ny)=>clamp(.12+.5*grip(x,y,z)+.25*smooth(-.006,-.003,x)),dirt:(x,y)=>clamp(.12+.3*(1-smooth(0,.004,y)))})
  b.box('stock.face','brass',[-.0015,yb,0],[.003,st,sl],{radius:.0008,color:metal.brass,wear:.72,dirt:.18})
  b.plate('blade','steel',[[-m.tang,-z0],[L,-z0],[L,-z0+w],[-m.tang,-z0+w]],bt,{rot:FLAT,at:[0,yb,0],bevel:.0002,
    holes:[circle(.0032,b.detail(16,10,6),L-.013,-z0+w/2)],color:0x8f938f,
    wear:(x,y,z)=>clamp(.22+.5*smooth(z0-.003,z0,Math.abs(z))+.4*(1-smooth(0,.03,x))),dirt:(x)=>clamp(.15+.3*smooth(.18,.25,x))})
  for (const [i,z] of [[0,.05],[1,.0625],[2,.075]]) {
    b.rod('rivet.'+i,'brass',[-.02,.0002,z],[-.02,st,z],.0021,{n:b.detail(12,8,6),color:metal.brass})
    b.ball('rivet.head.'+i,'brass',[-.02,st,z],[.0025,.0005,.0025],{n:b.detail(10,6,5),color:0xd0a853,wear:.8})
  }
  if (b.near) b.plate('inlay','brass',[[0,-.007],[.0045,0],[0,.007],[-.0045,0]],.0004,
    {rot:FLAT,at:[-.022,st-.0001,-.03],color:0xc9a252,wear:.5})
  const top=yb+bt/2
  ticks(b,'scale.outer',{at:[.0004,top,z0],along:X,across:[0,0,-1],normal:Y,length:L-.001})
  ticks(b,'scale.inner',{at:[.0004,top,z0-w],along:X,across:Z,normal:Y,length:L-.02,scale:.8})
}

function markingGauge(b,plan) {
  const m=plan.measures,[L,s]=m.stem,[ft,fh,fw]=m.fence,face=m.pin-m.travel[0],fx=face-ft/2,y0=m.shoe
  b.box('stem','wood',[0,y0+s/2,0],[L,s,s],{radius:.0022,color:wood.beech,
    wear:(x,y,z)=>clamp(.12+.4*smooth(.03,.09,-x)+.2*smooth(s*.4,s*.5,Math.abs(z))),
    dirt:(x,y)=>clamp(.1+.3*(1-smooth(y0,y0+.004,y))+.25*Math.exp(-(((x-fx+.05)/.04)**2)))})
  b.rod('pin','steel',[m.pin,y0+s-.002,0],[m.pin,y0+s+.0034,0],.0011,{end:.0002,n:b.detail(10,6,4),color:0x5d605f,wear:.6,dirt:.3})
  ticks(b,'scale',{at:[m.pin,y0+s,s/2],along:[-1,0,0],across:[0,0,-1],normal:Y,length:.15,scale:.75})
  b.rig='fence'
  const fence=[[-fw/2,y0],[-.0112,y0],[-.0112,y0+s+.0004],[.0112,y0+s+.0004],[.0112,y0],[fw/2,y0],
    [fw/2,fh-.009],[fw/2-.009,fh],[-fw/2+.009,fh],[-fw/2,fh-.009]]
  b.plate('fence','wood',fence,ft,{rot:SIDE,at:[fx,0,0],bevel:.0006,color:0xa8743f,
    wear:(x,y,z,ny)=>clamp(.12+.4*smooth(fh-.012,fh,y)+.3*smooth(fw/2-.006,fw/2,Math.abs(z))),dirt:(x,y)=>clamp(.12+.3*(1-smooth(0,.01,y)))})
  b.box('fence.shoe','brass',[fx,y0/2,0],[ft,y0,fw],{radius:.0003,color:0xae8944,wear:.5,dirt:.45})
  for (const k of signs) b.box('fence.strip.'+k,'brass',[face-.0005,.025,k*.021],[.0012,.032,.005],{radius:.0004,color:metal.brass,wear:.75})
  b.rod('screw.shank','brass',[fx,y0+s+.0004,0],[fx,fh+.004,0],.003,{n:b.detail(12,8,6),color:0xb08b45})
  b.ring('screw.bush','brass',[fx,fh,0],.0055,.0012,{n:b.detail(18,10,8),color:0xa9853f})
  b.lathe('screw.head','brass',[[0,fh+.004],[.009,fh+.004],[.011,fh+.0055],[.011,fh+.0085],[.0085,fh+.012],[0,fh+.012]],
    {at:[fx,0,0],n:b.detail(28,14,8),color:metal.brass,wear:(x,y)=>clamp(.4+.5*smooth(fh+.007,fh+.012,y))})
}

// --- Boring ----------------------------------------------------------------

function braceDrill(b,plan) {
  const m=plan.measures,{S}=brace(m),G=mul(S,m.sweep),at=x=>add([x,0,0],G),[span,bar]=braceBow
  const chrome={color:0xa4a8a6,wear:.25,dirt:.12}
  // Head rolls up about the bit point with the rest of the tool while turning.
  b.rig='lift'
  b.lathe('head.pad','wood',[[0,-.2165],[.017,-.216],[.027,-.2135],[.0325,-.209],[.034,-.2025],[.034,-.1995],
    [.031,-.1955],[.022,-.192],[.013,-.1905],[.011,-.188],[0,-.188]],{axis:X,color:0x7f4e2c,
    wear:(x)=>clamp(.25+.6*smooth(-.21,-.2165,x)),dirt:(x,y,z)=>clamp(.12+.25*smooth(.026,.034,Math.hypot(y,z)))})
  b.rod('head.cup','steel',[-.19,0,0],[-.177,0,0],.0105,{axis:X,n:b.detail(24,12,8),color:0x8c8f8c,dirt:.3})
  b.ring('head.ferrule','brass',[-.1895,0,0],.0112,.0012,{axis:X,n:b.detail(24,14,8),color:metal.brass,wear:.5})
  b.rig='crank'
  // Bow: one forged bar from the head spindle to the chuck shank.
  b.tube('bow','steel',bend([[-.18,0,0],[-.128,0,0],at(-span),at(span),[.128,0,0],[.152,0,0]],.028,b.detail(6,3,2)),bar,
    {...chrome,steps:b.detail(64,32,16),sides:b.detail(12,8,6),wear:(x,y,z)=>clamp(.15+.4*smooth(.08,.12,Math.hypot(y,z)))})
  b.lathe('grip.sleeve','wood',braceGrip.map(([x,f])=>[f*m.grip[1],x]),
    {axis:X,at:G,n:b.detail(32,16,12),color:0xb47d47,
      wear:(x)=>clamp(.3+.6*Math.exp(-((x/.03)**2))),dirt:(x)=>clamp(.12+.3*smooth(.03,.05,Math.abs(x)))})
  for (const s of signs) b.ring('grip.ferrule.'+s,'brass',at(s*.0505),.0074,.0012,{axis:X,n:b.detail(18,10,6),color:metal.brass,wear:.45})
  b.lathe('ratchet.collar','steel',[[.0058,.132],[.012,.132],[.0165,.135],[.0165,.147],[.012,.15],[.0058,.15]],
    {axis:X,...chrome,n:b.detail(32,16,8)})
  b.ring('ratchet.cam','steel',[.141,0,0],.0161,.0009,{axis:X,color:0x6e716f,n:b.detail(24,12,8),wear:.6})
  b.lathe('chuck.shell','steel',[[.006,.15],[.0185,.152],[.019,.165],[.0175,.205],[.015,.209],[.012,.212],[.006,.212]],
    {axis:X,...chrome,n:b.detail(40,20,12),wear:(x)=>clamp(.2+.4*smooth(.16,.2,x))})
  if (!b.far) for (let i=0;i<4;i++) {
    const x=.17+i*.008,r=.019-(x-.165)*.0375
    b.ring('chuck.knurl.'+i,'steel',[x,0,0],r-.0003,.0003,{axis:X,color:0x5f6261,n:b.detail(32,16,8),sides:4})
  }
  for (const s of signs) b.box('chuck.jaw.'+s,'steel',[.2135,s*.0026,0],[.004,.0028,.0062],{color:0x6a6c69,wear:.5})
  // Auger bit: shank, two flutes, lead screw and spurs.
  const bit={color:0x5e5b52,dirt:.35,wear:.2}
  b.rod('bit.shank','steel',[.211,0,0],[.252,0,0],.0042,{...bit,n:b.detail(12,8,6)})
  b.rod('bit.core','steel',[.25,0,0],[.322,0,0],.0022,{...bit,n:b.detail(10,6,4)})
  const per=b.detail(12,6,4),turns=4
  for (const k of [0,1]) {
    const path=Array.from({length:turns*per+1},(_,i)=>{
      const a=i/per*Math.PI*2+k*Math.PI
      return [.252+i/(turns*per)*.07,.004*Math.cos(a),.004*Math.sin(a)]
    })
    b.tube('bit.flute.'+k,'steel',path,.0021,{...bit,steps:turns*per*2,sides:b.detail(6,4,3),wear:(x)=>clamp(.2+.5*smooth(.3,.322,x))})
    b.box('bit.spur.'+k,'steel',[.3235,(k?1:-1)*.0042,0],[.004,.0024,.0012],{color:0xa09d92,wear:.9})
  }
  b.rod('bit.screw','steel',[.322,0,0],[.335,0,0],.0024,{end:.0002,color:0x8a877d,n:b.detail(10,6,4),wear:.8})
}

function handDrill(b,plan) {
  const m=plan.measures,{knob:rk}=drill(m),[xw,yw,rw]=m.wheel,[xk]=m.knob,paint=paintOf(plan)
  const c=m.crank*Math.SQRT1_2,crank=[xw-c,0,c]
  const cast={color:paint,wear:(x,y,z,ny)=>clamp(.12+.3*Math.max(0,ny)),dirt:.25}
  b.lathe('handle','wood',[[0,-.2395],[.0172,-.2395],[.0185,-.22],[.0195,-.205],[.021,-.175],[.0208,-.16],
    [.0198,-.135],[.0165,-.112],[.0135,-.1],[.012,-.097],[0,-.097]],{axis:X,color:0xa06a3e,
    wear:(x)=>clamp(.2+.5*Math.exp(-(((x+.17)/.035)**2))),dirt:(x,y,z)=>clamp(.15+.2*smooth(.12,.1,-x))})
  b.lathe('handle.cap','brass',[[0,-.2485],[.0155,-.248],[.0168,-.2455],[.0168,-.2395],[0,-.2395]],
    {axis:X,color:metal.brass,n:b.detail(28,14,8),wear:.55})
  b.lathe('handle.ferrule','brass',[[0,-.1],[.0125,-.1],[.0125,-.0925],[0,-.0925]],{axis:X,color:metal.brass,n:b.detail(24,12,8),wear:.4})
  b.box('frame.bar','paint',[-.0475,0,0],[.095,.013,.009],{...cast,radius:.002})
  b.box('frame.bridge','paint',[-.002,0,-.0078],[.008,.013,.0075],{...cast,radius:.0015})
  b.plate('frame.fork','paint',roundRect(.122,.013,.003,b.detail(3,1,1),.057,0),.006,{...cast,at:[0,0,-.014]})
  for (const x of [.011,.112]) b.box('frame.bearing.'+x,'paint',[x,0,-.0055],[.011,.014,.017],{...cast,radius:.002})
  b.rod('frame.stud','paint',[xw,.0065,0],[xw,yw,0],.0058,{...cast,n:b.detail(16,10,6)})
  b.rod('side.stud','steel',[xk,0,-.0045],[xk,0,-.031],.004,{color:0x77797a,n:b.detail(12,8,6)})
  b.lathe('side.knob','wood',[[.006,-.03],[.0095,-.033],[.012,-.045],[rk*.94,-.06],[rk,-.075],[rk*.97,-.09],
    [rk*.86,-.105],[rk*.6,-.113],[0,-.1155]],{axis:Z,at:[xk,0,0],n:b.detail(32,16,8),color:0xa06a3e,
    wear:(x,y,z)=>clamp(.2+.45*Math.exp(-(((z+.075)/.025)**2))),dirt:.15})
  b.ring('side.ferrule','brass',[xk,0,-.031],.0065,.0011,{axis:Z,n:b.detail(16,10,6),color:metal.brass})
  b.rig='wheel'
  const holes=Array.from({length:5},(_,i)=>circle(.009,b.detail(16,10,6),xw+.028*Math.cos(i*1.2566),-.028*Math.sin(i*1.2566)))
  b.plate('wheel','paint',circle(rw,b.detail(48,32,20),xw,0),.006,{...cast,rot:FLAT,at:[0,yw+.003,0],holes,
    wear:(x,y,z)=>clamp(.12+.5*smooth(rw-.006,rw,Math.hypot(x-xw,z))),dirt:.3})
  const teeth=b.detail(48,24,0)
  for (let i=0;i<teeth;i++) {
    const a=i/teeth*Math.PI*2
    b.box('wheel.tooth.'+i,'steel',[xw+.048*Math.cos(a),yw-.0012,.048*Math.sin(a)],[.008,.0025,.0028],
      {rot:[0,-a,0],color:0x55585a,dirt:.5,radius:0})
  }
  b.lathe('wheel.hub','steel',[[0,yw-.001],[.009,yw-.001],[.009,yw+.008],[.006,yw+.0095],[0,yw+.0095]],
    {at:[xw,0,0],n:b.detail(20,12,8),color:0x7d807f})
  b.box('crank.arm','paint',[xw-c/2,yw+.008,c/2],[m.crank+.012,.004,.009],{...cast,rot:[0,3*Math.PI/4,0],radius:.0015})
  b.rod('crank.pin','steel',[crank[0],yw+.006,crank[2]],[crank[0],yw+.012,crank[2]],.0035,{n:b.detail(12,8,6),color:0x7d807f})
  b.lathe('crank.knob','wood',[[.004,yw+.01],[.009,yw+.012],[.0115,yw+.022],[.012,yw+.034],[.0105,yw+.045],[.007,yw+.05],[0,yw+.051]],
    {at:[crank[0],0,crank[2]],n:b.detail(28,14,8),color:0xa06a3e,wear:(x,y)=>clamp(.25+.5*smooth(yw+.015,yw+.035,y)),dirt:.12})
  b.rig='spindle'
  b.rod('spindle','steel',[.004,0,0],[.118,0,0],.0042,{axis:X,n:b.detail(12,8,6),color:0x8a8d8b})
  b.rod('pinion','steel',[.019,0,0],[.029,0,0],.0092,{n:b.detail(24,12,8),color:0x6b6e6d,dirt:.45})
  if (!b.far) for (let i=0;i<12;i++) {
    const a=i/12*Math.PI*2
    b.box('pinion.tooth.'+i,'steel',[.024,.0098*Math.cos(a),.0098*Math.sin(a)],[.0095,.0026,.0022],{rot:[a,0,0],color:0x5e6160,dirt:.5,radius:0})
  }
  b.lathe('chuck','steel',[[.0045,.112],[.0125,.113],[.0155,.118],[.016,.125],[.016,.15],[.0165,.153],[.0165,.16],
    [.013,.1655],[.008,.1675],[.0035,.1675]],{axis:X,n:b.detail(40,20,12),color:0xa2a5a2,wear:.3,dirt:.15})
  if (!b.far) for (let i=0;i<4;i++) b.ring('chuck.knurl.'+i,'steel',[.127+i*.006,0,0],.0157,.0003,{axis:X,color:0x5f6261,sides:4,n:b.detail(32,16,8)})
  for (let i=0;i<3;i++) {
    const a=i*Math.PI*2/3
    b.box('chuck.jaw.'+i,'steel',[.169,.0022*Math.cos(a),.0022*Math.sin(a)],[.004,.0018,.0016],{rot:[a,0,0],color:0x6a6c69,wear:.5,radius:0})
  }
}

// --- Planes ----------------------------------------------------------------

// Outline given as [z,y] pairs, turned into a plate extruded across X.
const side=pts=>pts.map(([z,y])=>[-z,y])

function benchPlane(b,plan) {
  const m=plan.measures,{length:L,width:W,height:H,sole:t,mouth:zm,bed:a}=m,[iw,it]=m.iron
  const B=(s,k)=>[0,s*Math.sin(a)+k*Math.cos(a),zm-s*Math.cos(a)+k*Math.sin(a)],s0=m.edge[0]/Math.sin(a)
  const beech={color:wood.beech,
    wear:(x,y,z,ny)=>clamp(.08+.45*smooth(H-.006,H,y)*Math.exp(-(((z+.085)/.04)**2))+.2*smooth(W/2-.004,W/2,Math.abs(x))),
    dirt:(x,y)=>clamp(.1+.2*(1-smooth(t,t+.01,y)))}
  b.plate('sole','wood',roundRect(W,L,.003,b.detail(3,1,1)),t,{rot:FLAT,at:[0,t/2,0],bevel:.001,color:wood.hornbeam,
    holes:[roundRect(.05,.0085,.0008,b.detail(2,1,1),0,-(zm+.00175))],
    wear:(x,y,z)=>clamp(.25+.55*(1-smooth(0,.002,y))+.2*smooth(.08,.12,Math.abs(z))),dirt:(x,y)=>clamp(.2+.5*(1-smooth(0,.003,y)))})
  for (const s of signs) b.plate('cheek.'+s,'wood',side([[-L/2,t],[L/2,t],[L/2,.05],[L/2-.012,H],[-L/2+.012,H],[-L/2,.05]]),.008,
    {...beech,rot:SIDE,at:[s*(W/2-.004),0,0],bevel:.0012})
  b.plate('core.rear','wood',side([[-L/2,t],[zm-t,t],[zm-H,H],[-L/2+.012,H],[-L/2,.05]]),W-.016,{...beech,rot:SIDE,bevel:0})
  b.plate('core.front','wood',side([[zm+.012,t],[L/2,t],[L/2,.05],[L/2-.012,H],[zm+.0401,H]]),W-.016,{...beech,rot:SIDE,bevel:0})
  b.plate('horn','wood',side([[.078,H],[.108,H],[.106,.08],[.098,.1],[.096,.118],[.1,.13],[.092,.138],[.08,.136],
    [.076,.122],[.078,.1],[.074,.08]]),.026,{rot:SIDE,bevel:.003,color:0xb98a52,
    wear:(x,y)=>clamp(.15+.6*smooth(.11,.135,y)),dirt:(x,y)=>clamp(.1+.2*(1-smooth(H,H+.02,y)))})
  b.box('horn.wedge','wood',[0,H+.001,.093],[.004,.002,.022],{color:0x6c4528,radius:.0005})
  b.rod('strike','steel',[0,H-.004,-.104],[0,H+.006,-.104],.0065,{end:.0055,n:b.detail(20,12,8),color:0x4f5251,wear:.55})
  // Forked wedge straddles the cap-iron screw; its head carries the hammer marks.
  const wedge=(s1,s2)=>side([B(s1,.0047),B(s2,.0047),B(s2+.004,.0047+.012),B(s2,.0047+.0035+.016*s2/.115),
    B(s1,.0047+.0035+.016*s1/.115)].map(p=>[p[2],p[1]]))
  const wedgeLook={color:0xb58653,wear:(x,y)=>clamp(.15+.5*smooth(.09,.115,y)),dirt:.1}
  for (const s of signs) b.plate('wedge.prong.'+s,'wood',wedge(.03,.09),.0155,{...wedgeLook,rot:SIDE,at:[s*.01575,0,0],bevel:.0008})
  b.plate('wedge.head','wood',wedge(.09,.112),.047,{...wedgeLook,rot:SIDE,bevel:.0012})
  b.rig='iron'
  const steel={color:0x5d605f,dirt:.3,wear:(x,y)=>clamp(.15+.6*(1-smooth(0,.01,y)))}
  b.box('iron','steel',B(s0+.085,it/2),[iw,it,.17],{...steel,rot:[a,0,0],radius:.0008})
  b.box('iron.edge','zinc',B(s0+.004,it+.0001),[iw-.001,.0003,.008],{rot:[a,0,0],color:0xc6c3b8,wear:.85,radius:0})
  b.box('capIron','steel',B(s0+.047,it+.001),[iw-.002,.002,.09],{...steel,rot:[a,0,0],radius:.0006})
  b.rod('capIron.lip','steel',add(B(s0+.0025,it+.0012),[-iw/2+.002,0,0]),add(B(s0+.0025,it+.0012),[iw/2-.002,0,0]),.0012,{color:0x6b6e6c,n:8})
  const n=[0,Math.cos(a),Math.sin(a)]
  b.rod('capIron.screw','steel',B(s0+.075,it+.002),B(s0+.075,it+.0055),.0058,{color:0x7a7c79,n:b.detail(20,12,6),wear:.5})
  if (!b.far) b.box('capIron.slot','steel',add(B(s0+.075,it+.0056),mul(n,.0001)),[.0085,.0006,.0012],{rot:[a,0,0],color:0x333535,radius:0})
}

function blockPlane(b,plan) {
  const m=plan.measures,{length:L,width:W,sole:t,mouth:zm,bed:a}=m,[g0,g1]=m.gap
  const B=(s,k)=>blockBed(m,s,k),s0=m.edge[0]/Math.sin(a),rot=[a,0,0],lt=.0552-zm-g1,paint=paintOf(plan)
  const cast={color:paint,wear:(x,y,z,ny)=>clamp(.12+.5*smooth(.026,.034,y)+.3*smooth(W/2-.0015,W/2,Math.abs(x))),dirt:.2}
  b.plate('sole','steel',roundRect(W,L,.004,b.detail(3,1,1)),t,{rot:FLAT,at:[0,t/2,0],bevel:.0006,color:0x7d807e,
    holes:[roundRect(.0372,.0587-zm,.0008,b.detail(2,1,1),0,-(zm-.0035+.0552)/2)],
    wear:(x,y)=>clamp(.3+.6*(1-smooth(0,.0015,y))),dirt:(x,y)=>clamp(.15+.5*(1-smooth(0,.002,y)))})
  const sideOutline=side([[-L/2,t],[L/2,t],[L/2,.016],[.06,.022],[.03,.029],[-.01,.034],[-.05,.034],[-.072,.029],[-L/2,.02]])
  for (const s of signs) b.plate('side.'+s,'paint',sideOutline,.004,{...cast,rot:SIDE,at:[s*(W/2-.002),0,0],bevel:.0008})
  const ramp=Math.tan(a)
  b.plate('bed','paint',side([[zm-t/ramp,t],[-.062,t],[-.062,(zm+.062)*ramp]]),W-.008,{...cast,rot:SIDE,bevel:0})
  b.box('bridge','paint',[0,.0085,.067],[W-.008,.007,.018],{...cast,radius:.0015})
  const pin=B(.078,.005)
  b.rod('crossPin','steel',[-W/2+.004,pin[1],pin[2]],[W/2-.004,pin[1],pin[2]],.0022,{color:0x8d908e})
  b.box('leverCap','zinc',B(.06,.0058),[.04,.0045,.062],{rot,radius:.0018,color:0xb9bab2,
    wear:(x,y)=>clamp(.25+.55*smooth(.02,.03,y)),dirt:.12})
  b.lathe('leverCap.screw','brass',[[0,-.0025],[.0062,-.0025],[.0066,0],[.0062,.0025],[0,.0028]],
    {axis:[0,Math.cos(a),Math.sin(a)],at:B(.045,.0105),n:b.detail(24,12,8),color:metal.brass,wear:.6})
  b.lathe('knob','brass',[[0,.015],[.008,.015],[.0095,.02],[.0095,.03],[.008,.035],[0,.036]],
    {at:[0,0,.066],n:b.detail(28,14,8),color:metal.brass,wear:(x,y)=>clamp(.3+.5*smooth(.028,.036,y))})
  b.rig='toe'
  b.box('toe','steel',[0,t/2,zm+g0+lt/2],[.0368,t,lt],{color:0x7d807e,radius:.0006,
    wear:(x,y)=>clamp(.3+.6*(1-smooth(0,.0015,y))),dirt:.3})
  b.rod('toe.stud','steel',[0,t,zm+g0+lt-.002],[0,.0125,zm+g0+lt-.002],.0024,{color:0x6c6f6d,n:b.detail(12,8,6)})
  // Eccentric lever: the slotted arm drives the toe stud, the tab takes the thumb.
  b.rig='lever'
  b.plate('lever.arm','paint',roundRect(.011,.026,.0045,b.detail(3,2,1),0,.008),.003,{...cast,rot:FLAT,at:[0,.0135,.066],bevel:.0005})
  b.plate('lever.tab','paint',roundRect(.026,.008,.0035,b.detail(3,2,1),.013,0),.003,{...cast,rot:FLAT,at:[0,.0135,.066],bevel:.0005,
    wear:(x)=>clamp(.2+.6*smooth(.01,.024,x))})
  b.rod('lever.cam','steel',[0,.012,.066],[0,.015,.066],.0062,{color:0x6c6f6d,n:b.detail(16,10,6)})
  b.rig='iron'
  b.box('iron','steel',B(s0+.05,.0015),[.036,.003,.1],{rot,radius:.0006,color:0x5f6261,dirt:.25})
  b.box('iron.bevel','zinc',B(s0+.004,.0031),[.0355,.0004,.008],{rot,color:0xc8c5ba,wear:.85,radius:0})
  b.rig='adjuster'
  const up=[0,Math.sin(a),-Math.cos(a)]
  b.rod('adjuster.screw','steel',B(.07,.007),B(.106,.007),.0025,{color:0x7d807e,n:b.detail(12,8,6)})
  b.lathe('adjuster.wheel','brass',[[0,-.002],[.0075,-.002],[.008,-.0012],[.008,.0012],[.0075,.002],[0,.002]],
    {axis:up,at:B(.1,.007),n:b.detail(28,14,8),color:metal.brass,wear:.6})
}

// --- Edge tools ------------------------------------------------------------

// Flat chisel section: flat back at yb, chamfered top edges.
const flat=(w,t,yb)=>{
  const c=Math.min(.0022,w*.11)
  return [[-w/2,yb,0],[w/2,yb,0],[w/2,yb+t*.4,0],[w/2-c,yb+t,0],[-w/2+c,yb+t,0],[-w/2,yb+t*.4,0]]
}
const at=(sec,z)=>sec.map(([x,y])=>[x,y,z])

function woodChisel(b,plan) {
  const m=plan.measures,[w,,t]=m.blade,yb=-t/2,tip=m.tip
  facets(b,'handle','wood',[[0,-.1335],[.0128,-.1335],[.0142,-.132],[.0158,-.127],[.0165,-.105],[.0148,-.08],
    [.0134,-.055],[.0122,-.035],[.0118,-.03],[0,-.03]],8,{axis:Z,color:wood.hornbeam,
    wear:(x,y,z)=>clamp(.15+.55*Math.exp(-(((z+.07)/.03)**2))),dirt:(x,y,z)=>clamp(.12+.35*smooth(-.115,-.133,z))})
  b.ring('hoop','steel',[0,0,-.1315],.0132,.0011,{axis:Z,n:b.detail(24,12,8),color:0x55585a,wear:.6,dirt:.3})
  b.lathe('ferrule','steel',[[0,-.031],[.0112,-.031],[.0102,-.012],[0,-.012]],{axis:Z,n:b.detail(24,12,8),color:0x6d706e,dirt:.25})
  b.lathe('bolster','steel',[[0,-.012],[.009,-.012],[.009,-.006],[.0065,-.003],[0,-.003]],{axis:Z,n:b.detail(24,12,8),color:0x5d605f})
  // Neck flares into the blade; the last 11 mm are the 25° bevel.
  const rows=[at(flat(.008,.006,-.003),-.004),at(flat(.012,.0058,yb),.006),at(flat(w-.0004,t,yb),.016),
    at(flat(w-.0002,.0048,yb),.06),at(flat(w,.004,yb),tip-.011),at(flat(w,.0021,yb),tip-.0055),at(flat(w,.0002,yb),tip)]
  loft(b,'blade','steel',rows,{color:0x6c6f6e,
    wear:(x,y,z,ny)=>clamp(.15+.75*smooth(tip-.013,tip-.009,z)*Math.max(0,ny)+.35*smooth(tip-.003,tip,z)),
    dirt:(x,y,z)=>clamp(.12+.3*(1-smooth(.01,.05,z)))})
}

function gouge(b,plan) {
  const m=plan.measures,[w,,t]=m.blade,R=m.sweep,yc=R+t-.0045,tip=m.tip,k=b.detail(8,5,3)
  facets(b,'handle','wood',[[0,-.135],[.008,-.1345],[.012,-.132],[.0148,-.127],[.016,-.112],[.017,-.095],
    [.0155,-.07],[.0145,-.05],[.0135,-.036],[0,-.035]],6,{axis:Z,color:wood.box,
    wear:(x,y,z)=>clamp(.15+.55*Math.exp(-(((z+.065)/.03)**2))+.3*smooth(-.125,-.135,z)),dirt:.18})
  b.lathe('ferrule','brass',[[0,-.036],[.011,-.036],[.011,-.022],[0,-.022]],{axis:Z,n:b.detail(24,12,8),color:metal.brass,wear:.45})
  b.lathe('bolster','steel',[[0,-.022],[.0085,-.022],[.008,-.016],[.0055,-.012],[0,-.012]],{axis:Z,n:b.detail(24,12,8),color:0x5d605f})
  b.rod('shank','steel',[0,0,-.012],[0,-.0005,.016],.0045,{end:.0038,n:b.detail(16,10,6),color:0x5d605f})
  // Out-cannel gouge: the outer arc is ground away toward the edge.
  const section=(z,half,f)=>{
    const ro=R+t*f,row=[]
    for (let i=0;i<=k;i++) {const a=-Math.PI/2-half+2*half*i/k;row.push([ro*Math.cos(a),yc+ro*Math.sin(a),z])}
    for (let i=0;i<=k;i++) {const a=-Math.PI/2+half-2*half*i/k;row.push([R*Math.cos(a),yc+R*Math.sin(a),z])}
    return row
  }
  const half=v=>Math.asin(v/2/(R+t))
  loft(b,'blade','steel',[section(.012,half(.014),1),section(.05,half(.019),1),section(.1,half(w-.0005),1),
    section(tip-.012,half(w),1),section(tip-.006,half(w),.5),section(tip,half(w),.06)],{color:0x686b6a,
    wear:(x,y,z,ny)=>clamp(.12+.75*smooth(tip-.013,tip-.008,z)*Math.max(0,-ny)+.3*smooth(tip-.003,tip,z)+.2*Math.max(0,ny)),
    dirt:(x,y,z)=>clamp(.12+.3*(1-smooth(.015,.06,z)))})
}

// --- Saws ------------------------------------------------------------------

function copingSaw(b,plan) {
  const m=plan.measures,[fw,fh]=m.frame,th=m.throat,pitch=b.detail(.0017,.0034,0)
  const blued={color:0x3d4246,wear:(x,y,z)=>clamp(.12+.45*smooth(th-.03,th,z)*smooth(.03,.07,Math.abs(x))),dirt:.22}
  sweep(b,'frame','steel',bend([[.088,0,-.006],[.088,0,th],[-.088,0,th],[-.088,0,-.006]],.022,b.detail(6,3,2)),fw,fh,blued)
  b.rod('spigot.front','steel',[.0815,0,0],[.0935,0,0],.0022,{color:0x8a8d8b,n:b.detail(12,8,6)})
  b.lathe('spigot.knob','steel',[[0,.0915],[.005,.0915],[.0058,.094],[.0058,.1],[.004,.102],[0,.1025]],
    {axis:X,n:b.detail(20,12,8),color:0x8a8d8b,wear:.45})
  b.rig='blade'
  b.plate('blade','steel',toothed(m.blade-.003,.003,pitch,.0009),.0005,{rot:[Math.PI/2,0,0],at:[0,0,-.0015],bevel:0,
    color:0x6a6e70,wear:(x,y,z)=>clamp(.2+.5*(1-smooth(-.0015,-.0005,z))),dirt:.1})
  for (const s of signs) b.rod('blade.pin.'+s,'steel',[s*.0805,-.0022,0],[s*.0805,.0022,0],.0007,{n:6,color:0x8a8d8b})
  b.rod('spigot.rear','steel',[-.0815,0,0],[-.0955,0,0],.0022,{color:0x8a8d8b,n:b.detail(12,8,6)})
  b.rig='handle'
  b.lathe('handle','wood',[[0,-.2055],[.011,-.205],[.0145,-.2],[.016,-.175],[.016,-.16],[.0145,-.13],[.0115,-.108],
    [.0095,-.1],[0,-.1]],{axis:X,color:0xb8824e,
    wear:(x)=>clamp(.2+.55*Math.exp(-(((x+.165)/.03)**2))),dirt:(x)=>clamp(.12+.25*smooth(-.19,-.205,x))})
  b.lathe('handle.ferrule','brass',[[0,-.1005],[.0098,-.1005],[.0098,-.0925],[0,-.0925]],{axis:X,n:b.detail(24,12,8),color:metal.brass,wear:.5})
}

function hacksaw(b,plan) {
  const m=plan.measures,[fw,fh]=m.frame,g=m.grip/2,pitch=b.detail(.00106,.0021,0)
  const frame={color:paintOf(plan),wear:(x,y,z,ny)=>clamp(.12+.35*smooth(m.bow-.01,m.bow,z)+.2*Math.max(0,ny)),dirt:.25}
  sweep(b,'frame','paint',bend([[-.165,0,-.012],[-.165,0,m.bow],[.165,0,m.bow],[.165,0,-.012]],.02,b.detail(6,3,2)),fw,fh,frame)
  b.plate('grip','wood',[[-.17,.07],[-.16,.03],[-.163,-.02],[-.172,-.06],[-.19,-.085],[-.225,-.092],[-.236,-.072],
    [-.222,-.03],[-.216,0],[-.212,.04],[-.205,.075],[-.19,.09],[-.172,.088]],m.grip,{rot:[Math.PI/2,0,0],bevel:.003,
    color:0x8a5a32,wear:(x,y,z)=>clamp(.15+.5*Math.exp(-(((z+.02)/.04)**2))*smooth(.006,.013,Math.abs(y))),dirt:.15})
  for (const [x,z] of [[-.18,.05],[-.19,-.02]]) b.rod('grip.bolt.'+z,'brass',[x,-g+.0002,z],[x,g-.0002,z],.0035,{n:b.detail(14,8,6),color:metal.brass,wear:.6})
  b.plate('blade','steel',toothed(m.blade+.012,.0125,pitch,.0007),.0006,{rot:[Math.PI/2,0,0],at:[0,0,-.0125],bevel:0,
    holes:[circle(.002,b.detail(12,8,6),-.15,.00625),circle(.002,b.detail(12,8,6),.15,.00625)],color:0x52606c,
    wear:(x,y,z)=>clamp(.2+.6*(1-smooth(-.0125,-.0115,z))),dirt:.15})
  b.rod('holder.rear','steel',[-.172,0,-.006],[-.147,0,-.006],.003,{color:0x8a8d8b,n:b.detail(12,8,6)})
  b.rod('holder.rear.pin','steel',[-.15,-.0025,-.006],[-.15,.0025,-.006],.0015,{n:8,color:0x8a8d8b})
  b.rig='holder'
  b.rod('holder.front','steel',[.147,0,-.006],[.19,0,-.006],.003,{color:0x8a8d8b,n:b.detail(12,8,6)})
  b.rod('holder.front.pin','steel',[.15,-.0025,-.006],[.15,.0025,-.006],.0015,{n:8,color:0x8a8d8b})
  b.rig='nut'
  b.lathe('nut','steel',[[.0032,.171],[.008,.171],[.0095,.173],[.0095,.184],[.008,.186],[.0032,.186]],
    {axis:X,at:[0,0,-.006],n:b.detail(28,16,12),color:0x7f8280,wear:.5})
  if (!b.far) for (let i=0;i<3;i++) b.ring('nut.knurl.'+i,'steel',[.1755+i*.0025,0,-.006],.0092,.0003,{axis:X,sides:4,n:b.detail(28,16,8),color:0x5b5e5d})
}

// --- Clamps ----------------------------------------------------------------

// Malleable-iron jaw: a web plate with a flange swept round its edge.
function jaw(b,id,outline,cast) {
  b.plate(id+'.web','paint',outline,.008,{...cast,rot:[Math.PI/2,0,0],at:[0,.016,0],bevel:.0006})
  const loop=outline.map(([x,z])=>[x,.016,z]),mid=mul(add(loop[0],loop[1]),.5)
  sweep(b,id+'.flange','paint',bend([mid,...loop.slice(1),loop[0],mid],.004,b.detail(3,2,1)),.005,.032,cast)
}

function barClamp(b,plan) {
  const m=plan.measures,[bl,bw,bt]=m.bar,s0=m.slide[0],th=m.throat,paint=paintOf(plan)
  const glue=(x,y,z)=>Math.exp(-(((z-th)/.02)**2))
  const cast={color:paint,wear:(x,y,z,ny)=>clamp(.12+.3*smooth(.028,.032,y)+.3*glue(x,y,z)),dirt:(x,y,z)=>clamp(.15+.35*glue(x,y,z))}
  b.box('rail','steel',[bl/2-.012,.016,0],[bl,bt,bw],{radius:.0008,color:0x7b7e7c,
    wear:(x,y,z)=>clamp(.2+.45*smooth(.02,.2,x)*smooth(.008,.011,Math.abs(z))),dirt:.25})
  if (b.near) for (let i=0;i<56;i++) for (const s of signs) {
    b.box('rail.serration.'+i+'.'+s,'steel',[.045+i*.005,.016,s*.0111],[.0012,bt+.0002,.0008],{color:0x5d605f,radius:0})
  }
  b.rod('rail.stop','steel',[bl-.019,.0105,0],[bl-.019,.0215,0],.003,{color:0x6b6e6c,n:b.detail(12,8,6)})
  jaw(b,'fixedJaw',[[-.016,-.017],[.02,-.017],[.02,.135],[.006,.138],[-.004,.13],[-.012,.09],[-.016,.03]],cast)
  b.box('fixedJaw.pad','steel',[m.face-.0015,.016,th],[.003,.026,.03],{radius:.0006,color:0x6f7270,wear:.5,dirt:.4})
  b.rod('fixedJaw.rivet','steel',[-.006,.0005,0],[-.006,.0315,0],.0025,{color:0x6b6e6c,n:b.detail(12,8,6)})
  b.rig='jaw'
  jaw(b,'jaw',[[s0-.013,-.017],[s0+.013,-.017],[s0+.016,.03],[s0+.016,.095],[s0+.013,.135],[s0-.013,.135],[s0-.013,.03]],cast)
  b.lathe('jaw.boss','paint',[[.0062,s0-.013],[.011,s0-.013],[.0115,s0-.01],[.0115,s0+.013],[.011,s0+.016],[.0062,s0+.016]],
    {...cast,axis:X,at:[0,.016,th],n:b.detail(28,14,8)})
  b.rig='spindle'
  b.rod('spindle','steel',[s0-.016,.016,th],[s0+.056,.016,th],.0058,{color:0x8b8e8c,n:b.detail(16,10,6),dirt:.3})
  if (!b.far) {
    const per=b.detail(10,6,0),turns=8
    b.tube('spindle.thread','steel',Array.from({length:turns*per+1},(_,i)=>{
      const a=i/per*Math.PI*2
      return [s0+.016+i/(turns*per)*.032,.016+.0058*Math.cos(a),th+.0058*Math.sin(a)]
    }),.0008,{steps:turns*per*2,sides:4,color:0x6c6f6d,dirt:.4})
  }
  b.lathe('handle','wood',[[0,s0+.05],[.009,s0+.05],[.0105,s0+.056],[.0135,s0+.075],[.0155,s0+.1],[.0152,s0+.12],
    [.012,s0+.135],[.006,s0+.14],[0,s0+.1405]],{axis:X,at:[0,.016,th],color:0xa66f3f,
    wear:(x)=>clamp(.2+.55*Math.exp(-(((x-s0-.105)/.025)**2))),dirt:.15})
  b.ring('handle.ferrule','steel',[s0+.051,.016,th],.0092,.0012,{axis:X,n:b.detail(20,12,8),color:0x77797a})
  b.rig='pad'
  b.lathe('pad','steel',[[0,s0-.0195],[.012,s0-.0195],[.0125,s0-.017],[.009,s0-.0145],[.006,s0-.013],[0,s0-.013]],
    {axis:X,at:[0,.016,th],n:b.detail(24,12,8),color:0x6f7270,wear:.4,dirt:.45})
}

function screwClamp(b,plan) {
  const m=plan.measures,[L,h,d]=m.jaw,[x1,x2]=m.spindles,g0=m.gap[0]
  const beech=inner=>({color:wood.beech,
    wear:(x,y,z)=>clamp(.12+.5*smooth(.09,.125,x)+.2*smooth(.003,0,Math.abs(z-inner))),
    dirt:(x,y,z)=>clamp(.1+.45*smooth(.006,0,Math.abs(z-inner))*smooth(-.04,.06,x))})
  b.plate('jaw.back','wood',[[-L/2,-d],[.06,-d],[L/2,-.012],[L/2,0],[-L/2,0]],h,{...beech(0),rot:[Math.PI/2,0,0],at:[0,h/2,0],bevel:.002})
  b.rod('nut.back','steel',[x2,h-.002,-d/2],[x2,h+.0005,-d/2],.0065,{n:b.detail(16,10,6),color:0x6b6e6c,wear:.4})
  b.rig='jaw'
  b.plate('jaw.front','wood',[[-L/2,g0],[L/2,g0],[L/2,g0+.012],[.06,g0+d],[-L/2,g0+d]],h,{...beech(g0),rot:[Math.PI/2,0,0],at:[0,h/2,0],bevel:.002})
  b.rod('nut.front','steel',[x1,h-.002,g0+d/2],[x1,h+.0005,g0+d/2],.0065,{n:b.detail(16,10,6),color:0x6b6e6c,wear:.4})
  b.ring('collar.front','steel',[x2,h/2,g0+d+.0008],.009,.0012,{axis:Z,n:b.detail(18,10,6),color:0x77797a})
  b.rig='fixed'
  b.ring('collar.back','steel',[x1,h/2,-d-.0008],.009,.0012,{axis:Z,n:b.detail(18,10,6),color:0x77797a})
  // Handle profile from the jaw outward; lathe profiles must run toward +Z.
  const base=[[0,.001],[.008,.0015],[.013,.006],[.0165,.021],[.0175,.041],[.016,.066],[.012,.086],[.0105,.096],[.0105,.1],[0,.1]]
  const handle=(start,dir)=>dir>0?base.map(([r,s])=>[r,start+s]):base.slice().reverse().map(([r,s])=>[r,start-s])
  for (const [rig,x,from,to,start,dir] of [['spindleA',x1,-d-.004,.205,-d-.002,-1],['spindleB',x2,-.2,g0+d+.004,g0+d+.002,1]]) {
    b.rig=rig
    b.rod(rig+'.rod','steel',[x,h/2,from],[x,h/2,to],.0055,{color:0x84878a,n:b.detail(16,10,6),dirt:.25})
    if (b.near) {
      const per=8,len=dir<0?to-0:-from-.05,turns=Math.floor(len/m.pitch),z0=dir<0?0:from
      b.tube(rig+'.thread','steel',Array.from({length:turns*per+1},(_,i)=>{
        const a=i/per*Math.PI*2
        return [x+.0055*Math.cos(a),h/2+.0055*Math.sin(a),z0+i/(turns*per)*turns*m.pitch]
      }),.0007,{steps:turns*per*2,sides:3,color:0x666a6c,dirt:.4})
    }
    b.lathe(rig+'.handle','wood',handle(start,dir),{axis:Z,at:[x,h/2,0],color:0xa66f3f,n:b.detail(28,14,8),
      wear:(px,py,z)=>clamp(.2+.55*Math.exp(-(((z-start-dir*.045)/.025)**2))),dirt:.12})
  }
}

export function emit(b,plan) {
  const make={foldingRule,spiritLevel,trySquare,markingGauge,braceDrill,handDrill,benchPlane,blockPlane,
    woodChisel,gouge,copingSaw,hacksaw,barClamp,screwClamp}[plan.kind]
  if (!make) throw new RangeError('Unknown workshop object '+plan.kind)
  const p=stage(b,rest(plan))
  make(p,plan)
  p.flush()
  b.rig='fixed'
}
