import { Color } from 'three'
import { secondsOffset } from './toilette-plans.js'
import { signs, circle } from '../geometry.js'
import { TAU, mix, path, limit, smooth, rnd, noise, curve } from '../skin.js'
import { tone, sheet } from '../craft.js'
import { flow, dressed, spun, loft, slab, pad, band, pleat, quads, lettering, wire, ring, placed, crispCuts } from '../still.js'

const {sin,cos,abs,PI,hypot,exp,sqrt}=Math,brass=0xb8934e,gold=0xc9a14c,silver=0xc4c3bb,steel=0x9a9c98,ink=0x1e1f22,ebony=0x1d1917
const quiet={wear:0,dirt:0}

// Roman capitals with flat serifs, upright on the enamel. Allow the
// watchmaker's four strokes at four and room for the register above six.
function hours(w,y) {
  const marks=[],width={I:.30,V:.77,X:.72},h=.00368
  for (const [i,text] of ['XII','I','II','III','IIII','V','VI','VII','VIII','IX','X','XI'].entries()) {
    const a=TAU*i/12,r=i===6?.01658:text.length===4?.01540:.01604
    const cx=r*sin(a),cz=-r*cos(a)
    let start=-([...text].reduce((x,c)=>x+width[c]+.075,0)-.075)/2
    const at=(u,v)=>[cx+(start+u)*h,y,cz+(.5-v)*h]
    const stroke=(x,X,d,t=0,T=1)=>marks.push([at(x-d/2,t),at(x+d/2,t),at(X+d/2,T),at(X-d/2,T)])
    for (const c of text) {
      const W=width[c]
      if (c==='I') {
        stroke(.15,.15,.117)
        stroke(.15,.15,W,0,.063)
        stroke(.15,.15,W,.937,1)
      } else {
        const left=c==='X'?W-.12:W/2,right=c==='X'?.12:W/2
        stroke(left,.118,.145)
        stroke(right,W-.118,.072)
        for (const x of [.12,W-.12]) {
          stroke(x,x,.24,.937,1)
          if (c==='X') stroke(x,x,.24,0,.063)
        }
      }
      start+=W+.075
    }
  }
  quads(w,'numerals','paint',ink,marks)
}

function watchFace(w,b,R,T) {
  const y=T-.0026,z=secondsOffset,r=.00462,blue=0x143969
  const ticks=(id,centre,height,radius,long,short,width)=>{
    const marks=[]
    for (let i=0;i<60;i++) {
      const a=i/60*TAU,d=width*(i%5?.5:1),start=radius-(i%5?short:long)
      const point=(x,r)=>[r*sin(a)+x*cos(a),height,centre-r*cos(a)+x*sin(a)]
      marks.push([point(-d,start),point(d,start),point(d,radius),point(-d,radius)])
    }
    quads(w,id,'paint',ink,marks)
  }
  // Recess the small dial. Its spindle and hand stay below the hour arbor.
  const cuts=w.detail(64,32,16)
  b.plate('dial','enamel',circle(R-.0032,w.detail(112,56,28)),.00036,
    {holes:[circle(r,cuts,0,-z)],bevel:0,rot:[-PI/2,0,0],at:[0,y-.00018,0],color:0xf9f6ec,uvRepeat:.009,offset:false})
  spun(w,'seconds.dial','china',0xe8e5d8,[[r,-.00024],[r,-.00019],[0,-.00019]],{at:[0,y,z],n:cuts,...quiet})
  if (w.lod!=='far') {
    hours(w,y+.000035)
    ticks('minute.track',0,y+.000037,.02051,.00129,.00073,.000218)
    ticks('seconds.track',z,y-.000154,.00424,.00074,.00037,.000106)
    for (const [id,centre,rad,height] of [['rail',0,.02088,y],['seconds.rim',z,r,y-.00001]]) {
      ring(w,id,'brass',0xb18a42,[0,height,centre],rad,.000081,{n:w.detail(112,56,24),sides:6,...quiet})
    }
  }
  const hand=(id,shape,depth,holes=[])=>b.plate(id+'.hand','steel',shape,depth,
    {rig:id,holes,rot:[-PI/2,0,0],color:blue,bevel:depth*.15,shade:x=>x>0?1.32:.92})
  // A pierced hour hand, a long lance and a needle with a short counterweight.
  hand('hour',[[-.00055,-.003],[.00055,-.003],[.00038,.0059],[.00187,.0084],[0,.01285],
    [-.00187,.0084],[-.00038,.0059]],.00022,[circle(.00088,w.detail(28,16,8),0,.0084)])
  hand('minute',[[-.00036,-.004],[.00036,-.004],[.0003,.0127],[.00089,.0152],[0,.01976],
    [-.00089,.0152],[-.0003,.0127]],.00022)
  hand('seconds',[[-.00029,-.00165],[.00029,-.00165],[.00012,0],[.000044,.00413],[-.000044,.00413],[-.00012,0]],.00009)
  spun(w,'seconds.pin','brass',gold,[[.00039,-.00021],[.00039,.000137],[0,.000185]],{at:[0,y,z],n:w.detail(20,12,7),...quiet})
  spun(w,'arbor','brass',gold,[[.0011,T-.0027],[.0011,T-.001],[0,T-.0008]],{n:w.detail(24,12,7)})
  // A 0.22 mm curved crystal, sealed just inside the rolled bezel.
  const glass=path(w.detail(12,6,3),t=>[.02232*t,T+.00077-.00152*t*t])
  spun(w,'crystal','window',0xdce9ef,[...glass.map(([r,y])=>[r,y-.00022]),...glass.reverse()],
    {n:w.detail(96,48,20),...quiet})
}

/** Half width of a sole of length L, t from heel to toe. */
const last=curve([[.10,.0290,0],[.28,.0315,0],[.45,.029,0],[.62,.0385,0],[.74,.0425,0],[.85,.0385,0]],50)
const footline=(L,t)=>{
  if (t<.10) return .0290*sqrt(limit(1-((.10-t)/.10)**2))
  if (t>.85) return .0385*sqrt(limit(1-((t-.85)/.15)**2.2))
  const i=Math.max(1,last.findIndex(p=>p[0]>=t))
  return mix(last[i-1][1],last[i][1],limit((t-last[i-1][0])/(last[i][0]-last[i-1][0])))
}
const bend=t=>.007*sin(PI*limit((t-.15)/.85))-.004*limit((t-.6)/.4)
/** Flat sole or heel between two heights, following the footline from t0 to t1. */
function sole(w,id,name,color,s,x,[z0,L],[t0,t1],y0,y1,grow,o={}) {
  const n=w.detail(26,14,8),pts=[]
  for (const side of [1,-1]) for (let i=0;i<=n;i++) {
    const f=side>0?i/n:1-i/n,t=mix(t0,t1,.5-.5*cos(PI*f)),W=footline(L,t)
    pts.push([x+s*bend(t)*1+side*(W+grow*(W>0?1:0)),z0-grow+(L+2*grow)*t,t])
  }
  const N=pts.length,wall=[y0,y1]
  w.skin(id,name,color,N,1,(_,v,i)=>{const [a,b,t]=pts[i%N];return [a,mix(y0(t),y1(t),v),b,i*.05,v*.05,1]},{seam:true,...o,reverse:true})
  for (const e of [0,1]) w.skin(id+(e?'.top':'.base'),name,color,n,1,(u,v,i)=>{const [a,b,t]=v?pts[i]:pts[N-1-i];return [a,wall[e](t),b,a/.28,b/.28,.9]},{reverse:!e,...o})
}

const emitters={
  spectacles(w,b,m) {
    const wireC=tone(w,1,[0x9a9c98,0xc2a05a,0x6e7072]),R=m.lens,cx=m.centre,[hx,hy,hz]=m.hinge,o={...quiet},n=w.detail(6,5,3)
    const rake=.10,at=(x,y)=>[x,y*cos(rake),.0045-(y-0)*sin(rake)]
    for (const s of signs) {
      const c=[s*cx,R+.0010]
      w.sweep('rim.'+s,'steel',wireC,path(w.detail(40,22,12),t=>{const a=t*TAU;return at(c[0]+R*1.06*cos(a),c[1]+R*sin(a))}),.0010,{closed:true,n,normal:[0,sin(rake),cos(rake)],...o})
      for (const e of [1,-1]) w.skin('lens.'+s+'.'+e,'window',0xdfe6e4,w.detail(30,18,10),w.detail(4,2,1),(u,v)=>{const a=u*TAU,p=at(c[0]+R*1.05*v*cos(a),c[1]+R*.99*v*sin(a));return [p[0],p[1],p[2]+e*.0005+.0013*(1-v*v),u,v,1]},{seam:true,centre:true,reverse:e>0,...o})
      w.sweep('lug.'+s,'steel',wireC,[at(s*(cx+R*1.05),R*1.42),[s*(hx-.001),hy,.0005],[s*hx,hy,hz]],[.0016,.0010],{n,...o})
      spun(w,'screw.'+s,'steel',0x6a6c6a,[[0,-.0028],[.0013,-.0026],[.0013,.0026],[0,.0028]],{at:[s*hx,hy,hz],n:w.detail(10,7,5)})
      // Sprung side that curls behind the ear.
      w.rig=s>0?'right':'left'
      w.sweep('side.'+s,'steel',wireC,curve([[0,0,0],[0,.0003,-.05],[0,-.0010,-.098],[0,-.0085,-.121],[0,-.0215,-.1325],[0,-.0338,-.1370]],w.detail(30,15,8)),t=>[mix(.0015,.0010,t)+.0006*smooth(.93,1,t),.0009+.0006*smooth(.93,1,t)],{n,normal:[0,1,0],...o})
      w.rig='fixed'
    }
    // Saddle bridge.
    const j=cx-R*1.02
    w.sweep('bridge','steel',wireC,curve([at(-j,R*1.18),[-j*.62,R*1.55,.0035],[0,R*1.66,.0050],[j*.62,R*1.55,.0035],at(j,R*1.18)],w.detail(18,10,5)),[.0011,.0015],{n,...o})
  },
  pocketWatch(w,b,m) {
    const metal=tone(w,1,[gold,silver]),R=m.radius,T=m.top,n=w.detail(88,30,16),shine={wear:.12,dirt:.05}
    spun(w,'case','brass',metal,[[0,.0002],[.010,.0004],[R*.72,.0015],[R*.93,.0042],[R,.0064],[R+.0006,.0080],[R,.0096],[R-.0012,T-.0008],[R-.0030,T-.0006],[R-.0032,T-.0026]],{n,...shine})
    watchFace(w,b,R,T)
    ring(w,'bezel','brass',metal,[0,T-.0009,0],R-.0024,.0010,{n,...shine})
    // Winding crown and bow at twelve.
    spun(w,'pendant','brass',metal,[[.0034,R-.001],[.0030,R+.0030],[.0042,R+.0032],[.0044,R+.0070],[.0030,R+.0078],[0,R+.0080]].map(([r,z])=>[r,-z]).reverse(),{axis:'z',at:[0,.0072,0],n:w.detail(20,12,7),light:u=>.85+.15*cos(u*TAU*18),...shine})
    w.sweep('bow','brass',metal,path(w.detail(26,14,8),t=>{const a=mix(-.55,PI+.55,t);return [.0070*cos(a),.0072,-(R+.0070+.0066*sin(a))]}),.0011,{n:w.detail(7,5,4),...shine})
    for (const s of signs) b.rod('bow.pin.'+s,'brass',[s*.0038,.0072,-R-.0036],[s*.0062,.0072,-R-.0036],.00075,{color:metal,n:b.detail(12,7,5)})
    w.rig='lid'
    spun(w,'lid','brass',metal,[[R-.0004,0],[R+.0004,.0005],[R-.0016,.0018],[R*.72,.0032],[0,.0042]],{at:[-m.hinge,0,0],n,...shine})
    spun(w,'lid.in','brass',metal,[[0,.0034],[R*.7,.0024],[R-.0014,.0008],[R-.0004,0]],{at:[-m.hinge,0,0],n,...shine})
    if (w.lod==='near') for (const r of [.4,.44,.8]) {
      const height=r<=.72 ? .0042-.001*r/.72 : .0032-.0014*(R*r-R*.72)/(R-.0016-R*.72)
      ring(w,'lid.line.'+r,'brass',0x7d6530,[-m.hinge,height,0],R*r,.00022,{n,sides:6,...quiet})
    }
    w.rig='fixed'
    b.rod('hinge','brass',[m.hinge,T-.0004,-.004],[m.hinge,T-.0004,.004],.0011,{color:metal,n:b.detail(18,8,5)})
    // Curb chain with a bar, laid in an easy curve.
    const chainY=.00153
    const line=curve([[.002,chainY,-R-.0135],[.022,chainY,-.050],[.052,chainY,-.034],[.060,chainY,-.004],[.075,chainY,.024],[.098,chainY,.032]],w.detail(84,40,18))
    // Swivel through the bow and the first flat link on the table.
    w.sweep('swivel','brass',metal,path(w.detail(28,16,8),t=>[.002,.0049+.0040*cos(t*TAU),-.039+.0019*sin(t*TAU)]),.00048,{closed:true,n:6,...quiet})
    if (w.lod==='far') w.sweep('chain','brass',metal,line,.0016,{n:4,...quiet})
    else for (let i=0;i<line.length-1;i++) {
      const a=line[i],c=line[i+1],d=[c[0]-a[0],0,c[2]-a[2]],L=hypot(...d),t=d.map(v=>v/L),side=[-t[2],0,t[0]],f=i%2?.45:-.45,k=w.lod==='near'?9:6
      w.sweep('link.'+i,'brass',metal,path(k,q=>{const g=q*TAU,u=cos(g)*L*.92,v=sin(g)*.0014;return [(a[0]+c[0])/2+t[0]*u+side[0]*v*cos(f*2),chainY+v*sin(f*2)*.9,(a[2]+c[2])/2+t[2]*u+side[2]*v*cos(f*2)]}),.00046,{closed:true,n:4,normal:[side[0]*sin(f*2)*-1,cos(f*2),side[2]*sin(f*2)*-1],...quiet})
    }
    w.sweep('bar','brass',metal,[[.0955,.002,.0215],[.0985,.002,.0320],[.1015,.002,.0425]],t=>.0011+.0007*(abs(2*t-1)>.85),{n:w.detail(12,6,4),...shine})
  },
  brushSet(w,b,m) {
    const back=tone(w,1,[0x2a1d18,0x3a251a]),n=w.detail(40,22,12),lac={wear:.12,dirt:.06}
    // One outline for brush and mirror: an oval head that flows into a waisted handle.
    const outline=(R,Q,L)=>{
      const head=path(Math.round(n*.45),t=>{const a=t*2.25;return [R*sin(a),-Q*cos(a)]}),[hx,hz]=head.at(-1),end=Q*1.32+L
      return [...head,...curve([[hx,hz,0],[.0118,Q*1.08,0],[.0095,Q*1.40,0],[.0122,Q*1.32+L*.62,0],[.0112,end-.0095,0]],Math.round(n*.4)).slice(1).map(([x,z])=>[x,z]),...path(4,t=>[.0112*cos(t*PI/2),end-.0095+.0095*sin(t*PI/2)]).slice(1)]
    }
    const body=(id,x0,y0,h,line,dome,color=back)=>{
      const N=line.length-1
      for (const s of signs) w.skin(id+'.edge.'+s,'wood',color,N,w.detail(4,3,1),(u,v,i)=>{const [x,z]=line[i],k=sqrt(limit(1-(2*v-1)**2));return [x0+s*(x+.0022*k*limit(x/.004)),y0+h*v,z,z/.28,v*.1,1]},{reverse:s>0,...lac})
      for (const [e,y] of [[1,y0+h],[0,y0]]) w.skin(id+(e?'.back':'.under'),'wood',color,N,w.detail(8,4,2),(u,v,i)=>{const [x,z]=line[i],q=2*v-1;return [x0+x*q,y+(e?dome*(1-q*q)*limit(x/.03):0),z,z/.28,x*q/.28,1]},{reverse:e===0,...lac})
    }
    const Rb=.0285,Qb=.060,bl=outline(Rb,Qb,.105)
    // Brush on its back, bristles upwards.
    placed(w,[-.20,.0352,-.040],[0,0,PI],()=>{
      const head=t=>{const i=bl.findIndex(p=>p[1]>=t);return i<1?0:bl[i][0]}
      body('brush',-.10,.0195,.0095,bl,.0055)
      // Bristle tufts in rows, trimmed level; the brush stands on them.
      if (w.lod==='far') pad(w,'bristle','cloth',0xd9ceb0,[-.10,.0105,-.003],[Rb*.82,.0105,Qb*.84],{edge:.9,flat:.3,n:10,...quiet})
      else {
        const g=w.lod==='near'?.0056:.0085
        for (let i=-6;i<=6;i++) for (let j=-12;j<=12;j++) {
          const x=(i+(j&1)/2)*g,z=j*g*.87;if (abs(z+.002)>Qb*.86||abs(x)>head(z)*.86) continue
          const k=i*40+j+700,dx=.0012*(rnd(w.seed,k)-.5)+x*.07,dz=.0012*(rnd(w.seed,k+1)-.5)+z*.05
          w.sweep('tuft.'+i+'.'+j,'cloth',0xcdbf9c,[[-.10+x,.0198,z],[-.10+x+dx,.0003,z+dz]],t=>g*mix(.26,.44,t),{n:w.detail(5,4,3),cap:true,...quiet,light:t=>.62+.40*t})
        }
      }
    })
    const Rm=.050,Qm=.056,ml=outline(Rm,Qm,.110)
    placed(w,[0,.0006,-.050],[0,0,0],()=>{
      body('mirror',.055,.0010,.0092,ml,0)
      for (const s of signs) pad(w,'mirror.foot.'+s,'wood',back,[.055+s*.03,.0008,-.02],[.004,.0008,.004],{edge:1,n:8,...quiet})
      spun(w,'mirror.bead','wood',back,[[Rm*.86,.0098],[Rm*.87,.0118],[Rm*.81,.0122],[Rm*.79,.0106]].map(([r,y])=>[r,y]),{at:[.055,0,-.003],squash:Qm/Rm*.965,n:w.detail(56,30,16),...lac})
      w.skin('mirror.glass','brass',0xcfd8d8,w.detail(56,30,16),w.detail(4,2,1),(u,v)=>{const a=u*TAU;return [.055+Rm*.80*v*sin(a),.0108,-.003+Qm*.775*v*cos(a),v*sin(a)*.3,v*cos(a)*.3,1]},{seam:true,centre:true,reverse:true,...quiet})
    })
    // Horn comb with a coarse and a fine half.
    const horn=tone(w,4,[0x6a4a26,0x2c211b,0x8a6532]),z0=-.050,L=.165,cx=.143
    placed(w,[0,0,.028],[0,.09,0],()=>{
      w.sweep('comb.spine','wood',horn,path(w.detail(10,5,2),t=>[cx+.0135,.0029,z0+L*t-.03]),t=>[.0028*(.6+.4*sqrt(limit(1-(2*t-1)**6))),.0058],{normal:[0,1,0],n:w.detail(10,7,5),...lac})
      for (const e of [0,1]) w.sweep('comb.end.'+e,'wood',horn,[[cx+.013,.0027,z0-.028+(L-.004)*e],[cx-.0155,.0022,z0-.028+(L-.004)*e]],[.0022,.0024],{n:w.detail(6,5,4),...lac})
      if (w.lod==='far') slab(w,'comb.teeth','wood',horn,[.0135,L/2-.002],[.0012,.0030],{at:[cx-.002,z0+L/2-.03],...lac})
      else {
        const p=w.lod==='near'?1:2.2
        for (let z=z0+.0045,i=0;z<z0+L-.004;i++) {const fine=z>z0+L/2,g=(fine?.0019:.0031)*p;w.sweep('comb.tooth.'+i,'wood',horn,[[cx+.011,.0027,z-.03],[cx-.0150,.0017,z-.03]],t=>[.0016*(1-.45*t),g*.30*(1-.35*t)],{n:4,...quiet});z+=g}
      }
    })
  },
  shavingSet(w,b,m) {
    const [mx,,mz]=m.mug,china=0xefe9da,rim=tone(w,1,[0x7c2f34,0x2f4670,0x3c5c48]),n=w.detail(48,26,14),glaze={wear:.03,dirt:.05}
    placed(w,[mx,0,mz],[0,0,0],()=>{
      spun(w,'mug','china',china,[[0,.002],[.030,.002],[.031,0],[.034,0],[.0355,.004],[.0385,.020],[.0375,.045],[.0385,.070],[.0415,.084],[.0408,.0855],[.0392,.084],[.0360,.069],[.0350,.045],[.0355,.022],[.032,.012],[0,.011]],{n,...glaze})
      for (const [y,r] of [[.080,.0409],[.0765,.0401]]) ring(w,'mug.line.'+y,'paint',rim,[0,y,0],r-.0001,y===.080?.0008:.0004,{n,sides:4,...quiet})
      wire(w,'mug.handle','china',china,[[-.0365,.070,0],[-.052,.072,0],[-.060,.055,0],[-.054,.034,0],[-.0365,.024,0]],t=>[.0052,.0034],{normal:[0,0,1],steps:w.detail(22,12,7),...glaze})
      // Soap cake worn hollow, with lather left on it.
      spun(w,'soap','clay',0xe9dfc4,[[.0330,.030],[.0330,.043],[.030,.0455],[.016,.0435],[0,.0420]],{n:w.detail(36,20,10),...quiet})
      pad(w,'lather','cloth',0xf7f5ee,[.006,.0445,.004],[.020,.0052,.017],{edge:.95,n:w.detail(28,14,8),shape:([x,y,z],u,v)=>[x*(1+.35*noise(u,v,9,5,w.seed)),y*(1+.9*noise(u,v,13,7,w.seed)),z*(1+.35*noise(u,v,9,5,w.seed))],...quiet})
    })
    // Badger brush on its foot.
    const wood=tone(w,2,[0xe6dcc0,0x2a1d17,0x6b2f22]),bx=.075,bz=-.04
    spun(w,'brush.handle','wood',wood,flow([[0,0],[.0150,0],[.0168,.003],[.0160,.010],[.0095,.019],[.0100,.026],[.0140,.034],[.0152,.043],[.0140,.048]],w.detail(26,14,8)),{at:[bx,0,bz],n:w.detail(30,18,10),...glaze})
    spun(w,'brush.ring','brass',silver,[[.0138,.0465],[.0150,.047],[.0150,.052],[.0138,.0525]],{at:[bx,0,bz],n:w.detail(30,18,10)})
    w.skin('brush.hair','cloth',0xcdbfa0,w.detail(60,28,12),w.detail(12,7,4),(u,v)=>{
      const a=u*TAU,t=v<.75?v/.75:1,r=v<.75?mix(.0130,.0215,sin(t*PI/2)):.0215*sqrt(limit(1-((v-.75)/.25)**2)),q=1+.05*sin(a*30+7*sin(a*5))*(v>.1?1:0)
      return [bx+r*q*sin(a),mix(.051,.092,t)+(v>=.75?.0165*sin((v-.75)/.25*PI/2):0),bz+r*q*cos(a),u,v,t<.55?.75:t<.8?.42:1.05]
    },{seam:true,poles:true,...quiet})
    // Cut-throat razor lying on its scales.
    const [px,py,pz]=m.pivot,scale=tone(w,3,[0x1b1817,0xe3d6b4,0x5c2f22]),end=px-.152
    for (const s of signs) w.sweep('scale.'+s,'wood',scale,curve([[px+.006,py+s*.0042,pz],[px-.030,py+s*.0046,pz+.001],[px-.090,py+s*.0046,pz+.0025],[end,py+s*.0040,pz-.001]],w.detail(20,10,5)),t=>[.0018,.0085*sqrt(limit(1-(2*t-1)**10*.92))+.0008*sin(t*PI)],{normal:[0,1,0],n:w.detail(12,8,5),...glaze})
    for (const x of [px,end+.006]) b.rod('pin.'+x,'brass',[x,py-.0066,pz],[x,py+.0066,pz],.0014,{color:brass,n:b.detail(10,7,5)})
    b.box('scale.spacer','brass',[end+.012,py,pz],[.010,.0062,.012],{color:brass,radius:.001})
    spun(w,'razor.foot','wood',scale,[[0,0],[.0035,0],[.0035,py-.005]],{at:[end+.018,0,pz],n:w.detail(10,7,5)})
    spun(w,'razor.foot.2','wood',scale,[[0,0],[.0035,0],[.0035,py-.005]],{at:[px-.008,0,pz],n:w.detail(10,7,5)})
    w.rig='blade'
    // Closed it points at -X between the scales. The edge faces +Z when shut.
    const y=0
    w.sweep('razor.tang','steel',0xb9bbb5,curve([[.026,y,.0055],[.018,y,.0022],[.006,y,0],[-.018,y,.0002],[-.030,y,.0005]],w.detail(14,8,4)),t=>[mix(.0012,.0024,limit(t*2.5)),mix(.0030,.0042,t)],{n:w.detail(10,7,5),normal:[0,1,0],wear:.05,dirt:.05})
    const blade=[[-.030,-.004],[-.034,-.0078],[-.140,-.0078],[-.142,-.004],[-.142,.010],[-.036,.010],[-.031,.004]]
    for (const s of signs) w.skin('razor.blade.'+s,'steel',0xc9cbc6,w.detail(10,5,2),w.detail(6,4,2),(u,v)=>{const x=mix(-.0315,-.142,u),z=mix(-.0078,.0100,v),h=mix(.0024,.0001,v**.55);return [x,y+s*h,z,u,v,s>0?1:.9]},{reverse:s<0,wear:.05,dirt:.04})
    w.skin('razor.end','steel',0xc9cbc6,1,w.detail(6,4,2),(u,v)=>[-.142,y+mix(-1,1,u)*mix(.0024,.0001,v**.55),mix(-.0078,.0100,v),u,v,.9],{reverse:true})
    w.skin('razor.spine','steel',0xc9cbc6,1,1,(u,v)=>[mix(-.0315,-.142,u),y+mix(-.0024,.0024,v),-.0078,u,v,1])
    w.skin('razor.shoulder','steel',0xc9cbc6,1,w.detail(6,4,2),(u,v)=>[-.0315,y+mix(-1,1,u)*mix(.0024,.0001,v**.55),mix(-.0078,.0100,v),u,v,.9],{reverse:false})
    w.rig='fixed'
  },
  tobaccoPipe(w,b,m) {
    const briar=tone(w,1,[0x6a3318,0x7a4222,0x4c2413]),z=-.018,n=w.detail(56,24,12),o={wear:.1,dirt:.08,light:(u,r,y)=>.90+.10*sin(u*TAU*3+y*300)}
    // The bowl rests on its foot, tipped slightly back.
    spun(w,'heel','wood',briar,[[0,0],[.005,0],[.006,.0007],[.007,.0022]],{at:[-.049,0,z],n,...o})
    placed(w,[-.052,.0215,z],[0,0,.10],()=>{
      spun(w,'bowl','wood',briar,flow([[0,-.0210],[.0090,-.0195],[.0165,-.0110],[.0188,.0010],[.0180,.0140],[.0165,.0240]],w.detail(20,11,6)),{n,...o})
      spun(w,'bowl.rim','wood',briar,[[.0165,.0240],[.0158,.0252],[.0118,.0252],[.0108,.0240]],{n,...o,light:()=>.6})
      spun(w,'bowl.in','wood',0x1c1512,[[.0108,.0240],[.0102,.0150],[0,.0150]],{n,...quiet})
      pad(w,'tobacco','earth',0x4a3018,[0,.0185,0],[.0104,.0035,.0104],{edge:1,n:w.detail(28,14,7),shape:([x,y,q],u,v)=>[x,y+Math.max(0,y)*.72*noise(u,v,14,8,w.seed),q],...quiet})
    })
    wire(w,'shank','wood',briar,[[-.043,.0130,z],[-.028,.0150,z],[-.004,.0205,z]],t=>mix(.0105,.0074,t),{steps:w.detail(16,7,4),n:w.detail(32,14,6),wear:.1,dirt:.06})
    placed(w,[-.007,.0198,z],[0,0,.24],()=>spun(w,'band','brass',silver,
      [[.0072,0],[.0080,0],[.0082,.0004],[.0082,.0012],[.0079,.0015],[.0079,.0052],[.0082,.0055],[.0082,.0063],[.0078,.0067],[.0068,.0067]],{axis:'x',n}))
    wire(w,'stem','rubber',0x161414,[[-.001,.0213,z],[.022,.0245,z],[.046,.0195,z],[.066,.0065,z],[.077,.0029,z]],t=>[mix(.0070,.0021,smooth(0,.85,t)),mix(.0070,.0068,t)],{steps:w.detail(32,16,8),n:w.detail(24,12,6),normal:[0,1,0],...quiet})
    pad(w,'mouthpiece','rubber',0x161414,[.077,.0029,z],[.0028,.0029,.0071],{edge:.43,n:w.detail(24,12,8),...quiet})
    // Match box, half open, and one burnt match.
    placed(w,[.035,0,.045],[0,-.22,0],()=>{
      const c=tone(w,3,[0x9c3a2c,0x2f4a66,0x8a6a2c]),X=.0275,Z=.0185
      // One folded sleeve, with an inner floor for the drawer and end grain
      // visible around the opening. The printing faces out on both sides.
      placed(w,[0,.0085,0],[0,0,-PI/2],()=>{
        const outer=x=>[x,.0085,Z,.00085],inner=x=>[x,.0073,Z-.0012,.00045]
        loft(w,'sleeve','paper',c,[outer(-X),outer(X),inner(X),inner(-X),outer(-X)],{caps:[false,false],k:w.detail(3,2,1),...quiet})
      })
      for (const s of signs) quads(w,'strike.'+s,'earth',0x4c342a,[[[-X+.001,.0035,s*(Z+.00008)],[X-.001,.0035,s*(Z+.00008)],[X-.001,.0135,s*(Z+.00008)],[-X+.001,.0135,s*(Z+.00008)]]].map(q=>s>0?q:q.reverse()))
      loft(w,'drawer','paper',0xd9c79e,[[.0012,X,Z-.0014,.0005,.016],[.0150,X,Z-.0014,.0005,.016],[.0150,X-.0008,Z-.0022,.0004,.016],[.0060,X-.0008,Z-.0022,.0004,.016]],{caps:[true,true],...quiet})
      if (w.lod!=='far') {
        const y=.017065,q=(x,a,X1,Z1)=>[[x,y,Z1],[X1,y,Z1],[X1,y,a],[x,y,a]]
        const print=[q(-X+.003,-Z+.003,X-.003,-Z+.0042),q(-X+.003,Z-.0042,X-.003,Z-.003),
          ...lettering('MATCHES',.0074,{at:[0,y,.004],weight:.18})]
        for (const z of [-.009,.009]) {
          for (const s of signs) print.push(q(.018*s-.005,z-.00036,.018*s+.005,z+.00036))
          for (let i=-1;i<=1;i++) {
            const x=i*.006
            print.push([[x-.002,y,z],[x,y,z+.002],[x+.002,y,z],[x,y,z-.002]])
          }
        }
        quads(w,'sleeve.label','paper',0xf3da9f,print)
        const count=w.detail(9,5,0)
        for (let i=0;i<count;i++) {
          const zz=mix(-Z+.004,Z-.004,i/(count-1)),x=X+.0105+.002*rnd(w.seed,i+20)
          w.sweep('match.'+i,'wood',0xd8bd8a,[[x-.042,.007,zz],[x-.001,.00745,zz]],.001,{n:4,...quiet})
          pad(w,'match.head.'+i,'paint',0x8c2a24,[x,.0074,zz],[.0021,.0014,.0014],{edge:1,n:w.detail(10,6,5),...quiet})
        }
      }
    })
    if (w.lod!=='far') {
      w.sweep('burnt','wood',0xcdb07c,[[-.040,.001,.050],[-.012,.001,.036]],.0010,{n:4,...quiet})
      w.sweep('charred','wood',0x211710,[[-.012,.001,.036],[-.004,.0018,.031],[.001,.0040,.029]],t=>.001+.0002*t,{n:6,...quiet})
      pad(w,'ash','earth',0x4c4542,[.001,.004,.029],[.0016,.0014,.0013],{edge:.8,n:7,...quiet})
    }
  },
  bowlerHat(w,b,m) {
    const felt=tone(w,1,[0x1f1f22,0x2b241f,0x26282c]),n=w.detail(64,34,18),o={wear:.04,dirt:.08}
    // Oval in plan, long axis along Z. The brim dips fore and aft and curls at the sides.
    const oval=(r,y,a,k=0)=>{const x=r*.905*sin(a),z=r*1.07*cos(a),t=limit((r-.092)/.048);return [x,y+k*t*(.018*sin(a)**2-.0035+.0035*sin(a)**2),z]}
    const crown=flow([[.0905,.012],[.0935,.035],[.0935,.070],[.086,.100],[.062,.122],[.030,.1295],[0,.1305]],w.detail(24,13,7))
    const at=(row,k)=>(u,v,i,j)=>{const [r,y]=row[j];return [...oval(r,y,u*TAU,k),u*2,v,1]}
    w.skin('crown','felt',felt,n,crown.length-1,at(crown,0),{seam:true,poles:true,...o})
    const inner=crown.map(([r,y])=>[Math.max(0,r-.0025),y-.0030]).reverse()
    w.skin('crown.in','felt',0x4a3a35,n,inner.length-1,at(inner,0),{seam:true,...quiet})
    const edge=[[.0880,.0040],[.0905,.0045],[.112,.0030],[.128,.0035],[.1355,.0072],[.1380,.0120],[.1368,.0128],[.1335,.0098],[.127,.0068],[.112,.0062],[.0945,.0085],[.0905,.0130]]
    const fine=w.lod==='far'?[0,2,3,4,5,7,8,9,10,11].map(i=>edge[i]):edge
    // curl raises the sides of the brim
    w.skin('brim','felt',felt,n,fine.length-1,(u,v,i,j)=>{const [r,y]=fine[j],a=u*TAU,p=oval(r,y,a,1);return [p[0],Math.max(0,p[1]),p[2],u*2,v*.3,1]},{seam:true,...o})
    const bind=path(n,t=>{const p=oval(.1377,.0122,t*TAU,1);return p})
    w.sweep('brim.binding','felt',0x121214,bind,[.0032,.0017],{closed:true,n:w.detail(7,5,4),...quiet})
    // Grosgrain band and a flat bow on the left.
    const ribbon=[[.0915,.0105],[.0948,.0110],[.0958,.0300],[.0945,.0310]]
    w.skin('ribbon','felt',0x131316,n,3,(u,v,i,j)=>[...oval(...ribbon[j],u*TAU),u*2,v*.1,.92+.1*(j%2)],{seam:true,...quiet})
    placed(w,[-.0885,.0205,0],[0,-PI/2,0],()=>{for (const s of signs) pad(w,'bow.'+s,'felt',0x151518,[s*.0150,0,0],[.0155,.0092,.0032],{edge:.45,n:w.detail(14,9,6),shape:([x,y,z])=>[x,y*(.72+.28*s*x/.0155),z],...quiet});pad(w,'bow.knot','felt',0x101013,[0,0,.0012],[.0042,.0085,.0034],{edge:.4,n:w.detail(10,7,5),...quiet})})
    // Sweatband inside.
    const band2=[[.0885,.004],[.0905,.030]]
    w.skin('sweatband','paint',0x7a5232,n,1,(u,v,i,j)=>[...oval(band2[1-j][0]-.0015,band2[1-j][1],u*TAU),u,v,1],{seam:true,...quiet})
  },
  ladiesHat(w,b,m) {
    const straw=tone(w,1,[0xd8bf8a,0xe3d2a8,0x3a2f2c,0xb98f5c]),n=w.detail(84,44,22),silk=tone(w,2,[0x5a2f45,0x2f4a4a,0x31406a,0x7a2f35]),o={wear:.05,dirt:.08},B=m.brim
    const wave=(a,k)=>k*(.0005+.013*(1-cos(2*a))+.007*(1+sin(3*a+w.seed))*sin(a)**2)
    // Plaited straw: each round of plait shows as a fine step.
    const shape=(t)=>{ // t 0 at the brim edge, 1 at the crown centre
      if (t<.52) {const q=t/.52;return [mix(B,.098,q),mix(0,.014,q**1.5),(1-q)**1.2]}
      if (t<.78) {const q=(t-.52)/.26;return [.098-.004*q+.007*sin(PI*q),mix(.014,.088,q),0]}
      const q=(t-.78)/.22;return [.094*cos(q*PI/2),.088+.017*sin(q*PI/2),0]
    }
    const rows=w.detail(64,28,12),plait=w.lod==='near'?.0016:0
    const point=(u,t,d,j=0)=>{const a=u*TAU,[r,y,k]=shape(t),q=t<.52;return [r*1.0*sin(a),y+wave(a,k)+(q||t>.78?d+plait*(j%2):0),r*.97*cos(a)-(q?0:d*0),0]}
    w.skin('straw','cloth',straw,n,rows,(u,v,i,j)=>{const p=point(u,v,.0022,j),a=u*TAU,q=v>.52&&v<.78?plait*(j%2):0;return [p[0]+q*sin(a),p[1],p[2]+q*cos(a),u*9,v*2.2,(j%2?1:.86)*(w.lod==='near'?.97+.05*sin(a*90+j):1)]},{seam:true,poles:false,centre:false,...o})
    w.skin('straw.in','cloth',straw,n,w.detail(26,14,8),(u,v)=>{const [x,y,z]=point(u,v,0),k=v>.5?.975:1;return [x*k,Math.max(0,y-(v>.78?.002:0)),z*k,u*9,v*2.2,.78]},{seam:true,reverse:true,...quiet})
    w.sweep('edge','cloth',silk,path(n,t=>{const p=point(t,0,.0011);return p.slice(0,3)}),[.0028,.0022],{closed:true,n:w.detail(7,5,4),...quiet})
    // Draped silk around the crown and a large loose bow at the side.
    w.skin('drape','felt',silk,n,w.detail(12,7,4),(u,v)=>{const a=u*TAU,q=sin(PI*v),f=.0045*sin(v*PI*5+1.2*sin(a*2)+a);return [(.0990+.013*q+f*q)*sin(a),.012+.046*v+.006*sin(a+2),(.0965+.013*q+f*q)*cos(a),u*2.5,v*.3,.86+.22*sin(v*PI*5+1.2*sin(a*2)+a)]},{seam:true,...quiet})
    const A=.75,side=[.112*sin(A),.045,.110*cos(A)]
    placed(w,side,[-.35,A,0],()=>{
      for (const [i,[g,L,W]] of [[.12,.100,.058],[PI-.10,.098,.060],[.62,.072,.044],[PI-.60,.070,.044]].entries()) sheet(w,'bow.'+i,silk,w.detail(10,6,3),w.detail(18,10,5),(u,v)=>{
        const q=u-.5,a=v*PI*1.02,r=L*Math.max(0,sin(a))**.9*.5+L*.5*sin(a*.5)*sin(a),wd=W*(.22+.78*sin(PI*Math.min(1,v*1.0))**.7)
        const h=.030*(1-cos(a))*.62+.006*cos(q*TAU*1.6)
        return [r*cos(g)-q*wd*sin(g),r*sin(g)+q*wd*cos(g),h]
      },{size:[.05,.2],name:'felt',light:u=>.80+.28*cos((u-.5)*TAU*1.6)**2,...quiet})
      pad(w,'bow.knot','cloth',silk,[0,0,.016],[.013,.018,.011],{edge:.8,n:w.detail(14,9,6),shape:([x,y,z])=>[x*(1+.2*sin(y*500)),y,z],...quiet})
    })
    if (!b.far) {
      pad(w,'bow.brooch','brass',0xb38c52,[.095,.055,.103],[.012,.013,.008],{edge:1})
      pad(w,'bow.pearl','china',0xf3e6c7,[.1,.056,.108],[.007,.007,.007],{edge:1})
    }
    // Two ostrich plumes sweep back over the crown.
    const plume=tone(w,3,[0xe8e0d0,0x4a3a44,0x8a97a0,0x2b2726])
    for (const [i,line] of [[[.070,.045,.085],[.052,.112,.052],[-.010,.126,.010],[-.082,.104,-.045],[-.140,.052,-.080],[-.168,.040,-.090]],[[.088,.045,.068],[.092,.105,.010],[.058,.118,-.065],[-.005,.082,-.130],[-.050,.046,-.165],[-.075,.044,-.175]]].entries()) {
      const mid=curve(line,w.detail(46,20,9)),N=mid.length-1
      w.sweep('quill.'+i,'cloth',0xd8cdb8,mid,t=>.0016*(1-.6*t),{n:4,...quiet})
      for (const s of signs) sheet(w,'vane.'+i+'.'+s,plume,N,w.detail(7,4,2),(u,v)=>{
        const k=Math.min(N,Math.round(u*N)),p=mid[k],q=mid[Math.min(N,k+1)],r=mid[Math.max(0,k-1)],t=[q[0]-r[0],q[1]-r[1],q[2]-r[2]],L=hypot(...t),h=hypot(t[0],t[2])||1
        const sd=[-t[2]/h*s,0,t[0]/h*s],width=.047*sin(PI*limit(u*.90+.08))**.6*(1+.34*(w.lod==='near'?rnd(w.seed,k*3+i*200+(s>0?90:0))-.5:0)),d=v*width
        return [p[0]+sd[0]*d-t[0]/L*v*.010,p[1]-d*d*17-.005*v*(k%2)+.004*sin(v*2.4),p[2]+sd[2]*d-t[2]/L*v*.010]
      },{size:[.3,.05],reverse:s>0,light:(u,v)=>.74+.32*v+.16*(Math.round(u*N)%2?1:-1)*v,...quiet})
    }
    // A pinned cluster of small silk roses.
    if (w.lod!=='far') for (let i=0;i<5;i++) {
      const a=1.35+i*.17,r=.112+.012*(i%2),c=[r*sin(a),.036+.013*(i%3),r*cos(a)],col=tone(w,i+9,[0xb5525c,0xd08a86,0xe6c9b4])
      placed(w,c,[.2,a,0],()=>{for (let k=0;k<3;k++) w.skin('rose.'+i+'.'+k,'cloth',col,w.detail(20,12,6),3,(u,v)=>{const g=u*TAU+k,rr=(.0050+.0042*k)*(.55+.55*v)*(1+.12*sin(g*(3+k))),h=.004+.011*v-.0022*k*v;return [rr*cos(g),rr*sin(g),h,u,v,.70+.12*k+.18*v]},{seam:true,...quiet})})
    }
  },
  lacedBoots(w,b,m) {
    const hide=tone(w,1,[0x1c1a1a,0x3a2418,0x231d1b]),o={wear:(x,y,z)=>.12+.4*exp(-Math.max(0,y-.012)/.02),dirt:(x,y)=>.1+.6*exp(-y/.022)},z0=-.138,L=.278
    for (const s of signs) {
      const x=s*m.gap,k=s>0?'.right':'.left'
      const spring=t=>.004*smooth(.72,1,t)**1.5,heel=t=>0
      sole(w,'heel'+k,'paint',0x171310,s,x,[z0,L],[0,.27],()=>0,()=>.020,0,{...o})
      sole(w,'sole'+k,'paint',0x231a13,s,x,[z0,L],[0,1],t=>.020*(1-smooth(.26,.46,t))+spring(t),t=>.0265-.0195*smooth(.26,.46,t)+.0045*smooth(.4,.5,t)+spring(t),.0035,{...o})
      const top=t=>.0265-.0195*smooth(.26,.46,t)+.0045*smooth(.4,.5,t)+spring(t)
      // Upper: vamp sections from the toe back, rising into the shaft.
      const nu=w.detail(40,24,12),nv=w.detail(34,18,9),H=m.ankle
      const crest=curve([[1,.030,0],[.93,.046,0],[.80,.056,0],[.66,.072,0],[.54,.098,0],[.475,.125,0],[.455,.16,0],[.465,H-.004,0]],nv).map(p=>[p[0],p[1]])
      const rear=curve([[1,.012,0],[.80,.012,0],[.55,.016,0],[.25,.022,0],[.02,.028,0],[-.012,.060,0],[.030,.110,0],[.030,.150,0],[.005,H+.004,0]],nv).map(p=>[p[0],p[1]])
      const ring2=(u,j)=>{ // closed section between crest and rear line
        const [ct,cy]=crest[j],[rt,ry]=rear[j],a=u*TAU,q=.5+.5*cos(a),f=j/nv
        const t=mix(rt,ct,q),y=mix(ry,cy,q),low=y<.085
        const wide=low?footline(L,limit(t))*.985:0,sh=mix(.030,.036,smooth(.10,H,y))*sin(PI*limit(q*1.0))**.0
        const W=mix(Math.max(wide,.004),sh,smooth(.035,.10,y))
        return [x+s*bend(limit(t))+W*Math.sign(sin(a))*abs(sin(a))**.62*(f<.05?.72+f*5.6:1),Math.max(top(limit(t))-.001,y),z0+L*t]
      }
      w.skin('upper'+k,'paint',hide,nu,nv,(u,v,i,j)=>{const p=ring2(u,j),c=j/nv,crease=w.lod==='near'?.0016*sin(c*60)*exp(-(((c-.40)/.10)**2)):0;return [p[0],p[1]+crease*(p[1]>.04?1:0),p[2],u*.8,c*1.1,.95+.06*sin(c*44)*exp(-(((c-.40)/.12)**2))]},{seam:true,centre:false,poles:true,reverse:false,...o})
      // Dark lining and topband.
      w.skin('lining'+k,'cloth',0x6b5a48,nu,3,(u,v)=>{const p=ring2(u,nv),c=[x,0,z0+L*.235],k2=mix(1,.86,v)*(v?.97:1);return [c[0]+(p[0]-c[0])*k2,p[1]-.055*v,c[2]+(p[2]-c[2])*k2,u,v,mix(.9,.4,v)]},{seam:true,...quiet})
      w.sweep('topband'+k,'paint',0x120f0e,path(nu,t=>ring2(t,nv)),[.0014,.0030],{closed:true,normal:[1,0,0],n:w.detail(6,5,4),...quiet})
      w.skin('welt'+k,'paint',0x3a2b1f,w.detail(50,28,14),1,(u,v)=>{const g=u*TAU,t=.5-.5*cos(g),W=footline(L,t),sd=Math.sign(sin(g));return [x+s*bend(t)+sd*(W+mix(-.002,.0030,v)),top(t)+.0004+.0012*(1-v),z0+L*t,u*2,v*.02,1]},{seam:true,reverse:false,...quiet})
      if (w.lod==='far') continue
      // Tongue slit, eyelets and crossed laces following the crest.
      const row=w.detail(8,6,0),from=.46,at=(f,d,l=0)=>{const j=mix(from*nv,nv*.97,f),j0=Math.floor(j),q=ring2(d,j0),r=ring2(d,Math.min(nv,j0+1)),p=q.map((v,i)=>mix(v,r[i],j-j0)),n=[0,.45,.9];return p.map((v,i)=>v+n[i]*l)}
      w.sweep('slit'+k,'paint',0x0d0b0b,path(12,t=>at(t,0,.0010)),[.0010,.0045],{normal:[0,.5,.87],n:5,...quiet})
      for (let i=0;i<row;i++) {
        const f=i/(row-1),d=.075
        for (const q of signs) {
          const e=at(f,((q*d)+1)%1,.0014),u2=at(Math.min(1,(i+1)/(row-1)),((-q*d)+1)%1,.0014),mid=at((i+.5)/(row-1),0,.0042)
          pad(w,'eyelet'+k+'.'+i+'.'+q,'brass',i>row-4?0x55524c:0x7a6a42,e,[.0025,.0025,.0018],{edge:1,n:w.detail(8,6,4),...quiet})
          if (i<row-1) w.sweep('lace'+k+'.'+i+'.'+q,'cloth',0x1a1716,[e,mid,u2],[.0010,.0019],{n:5,normal:[0,.45,.9],...quiet})
        }
      }
      const c=at(1,0,.004)
      for (const q of signs) {
        wire(w,'bow'+k+'.'+q,'cloth',0x1a1716,[c,[c[0]+q*.018,c[1]+.004,c[2]+.007],[c[0]+q*.034,c[1]-.012,c[2]+.006],[c[0]+q*.020,c[1]-.018,c[2]+.009],[c[0]+q*.003,c[1]-.002,c[2]+.004]],[.0010,.0018],{steps:w.detail(18,9,5),n:5,...quiet})
        wire(w,'lace.end'+k+'.'+q,'cloth',0x1a1716,[c,[c[0]+q*.010,c[1]-.020,c[2]+.010],[c[0]+q*.016,c[1]-.052,c[2]+.014]],[.0010,.0016],{steps:8,n:5,...quiet})
      }
      w.sweep('loop'+k,'cloth',0x4a3b2c,[ring2(.5,nv),[x,H+.010,z0+L*.005-.003],[x,H-.012,z0-.004]],[.0010,.0055],{normal:[0,0,1],n:6,...quiet})
    }
  },
  slippers(w,b,m) {
    const velvet=tone(w,1,[0x5c2430,0x27405a,0x34503c,0x5a4326]),trim=tone(w,2,[0xc09a52,0x2a2320]),z0=-.130,L=.262
    for (const s of signs) {
      const x=s*m.gap,k=s>0?'.right':'.left'
      sole(w,'sole'+k,'paint',0x3b2a1d,s,x,[z0,L],[0,1],t=>.0005+.004*smooth(.75,1,t)**2,t=>.0075+.004*smooth(.75,1,t)**2,.0015,{wear:.2,dirt:(px,y)=>.4})
      sole(w,'insole'+k,'cloth',0xcdbb98,s,x,[z0,L],[0,1],t=>.0075+.004*smooth(.75,1,t)**2,t=>.0105+.004*smooth(.75,1,t)**2,-.001,quiet)
      const nu=w.detail(24,14,8),nv=w.detail(22,12,7),lift=t=>.0085+.004*smooth(.75,1,t)**2
      // Domed vamp over the toes, open behind.
      const at=(u,v)=>{const q=2*u-1,throat=.50+.115*(1-q*q)*-.0+.10*(1-abs(q)**2.2),t=mix(throat,1,v),W=footline(L,t)+.0015,h=.058*sqrt(limit(1-smooth(.35,1.0,t)**1.7))*(1-abs(q)**2.6);return [x+s*bend(t)+q*W,lift(t)+h,z0+L*t]}
      w.skin('vamp'+k,'felt',velvet,nu,nv,(u,v)=>[...at(u,v),u*.4,v*.5,.88+.12*sin(u*PI)],{reverse:true,...quiet})
      w.skin('vamp.in'+k,'cloth',0xb79f78,nu,w.detail(6,4,2),(u,v)=>{const p=at(u,v*.6),q=2*u-1;return [p[0]-q*.0018,Math.max(lift(.6),p[1]-.0022),p[2],u,v,mix(.9,.35,v)]},{...quiet})
      w.sweep('throat'+k,'cloth',trim,path(nu,t=>at(t,0)),[.0026,.0022],{normal:[0,1,0],n:w.detail(7,5,4),...quiet})
      // Low quarter around the heel.
      const back=(u,v)=>{const g=mix(-1,1,u),t=.52*(abs(g)**1.7),W=(footline(L,t)+.0015)*1.0,h=mix(.034,.014,abs(g)**2);return [x+s*bend(t)+Math.sign(g)*(abs(g)<.02?0:W)*(1-.04*v),lift(t)+h*v,z0+L*t-.0010+.004*v*(1-abs(g))]}
      const n=w.detail(30,18,10)
      for (const e of [0,1]) w.skin((e?'quarter.in':'quarter')+k,'felt',e?0xb79f78:velvet,n,3,(u,v)=>{const p=back(u,v);return [p[0]+(e?(x-p[0])*.05:0),p[1],p[2]+(e?.0016*(1-abs(2*u-1)):0),u*.8,v*.1,e?.8:1]},{reverse:!e,...quiet})
      w.sweep('quarter.edge'+k,'cloth',trim,path(n,t=>back(t,1)),[.0022,.0018],{normal:[0,1,0],n:w.detail(6,5,4),...quiet})
      if (w.lod==='near') { // Chain-stitched spray on the vamp.
        const p=(a,c)=>{const q=at(.5+a,c);return [q[0],q[1]+.0008,q[2]]}
        wire(w,'spray'+k,'cloth',trim,[p(-.02,.16),p(.03,.32),p(-.02,.50),p(.02,.66)],.0008,{n:4,steps:14,...quiet})
        for (let i=0;i<6;i++) {const v=.20+i*.075,q=i%2?1:-1;wire(w,'spray.leaf'+k+'.'+i,'cloth',trim,[p(0,v),p(q*.06,v+.05),p(q*.11,v+.045),p(q*.07,v+.01),p(0,v)],.0007,{n:4,steps:9,...quiet})}
      }
    }
  },
  foldedBlanket(w,b,m) {
    const wool=new Color(tone(w,1,[0xcfc4ac,0x8f9298,0xb9a27a,0x8a3f38])),stripe=new Color(tone(w,2,[0x2f4468,0x6b2f2c,0x3a3a38])),layers=m.layers,p=.0182,t=.0168,X=.187,nz=w.detail(18,9,4)
    const k=w.detail(6,4,2),line=pleat(X,t/2,p,layers,k),fine=[line[0]]
    for (let i=1;i<line.length;i++) {const a=line[i-1],c=line[i],L=hypot(c[0]-a[0],c[1]-a[1]),n=L>.05?w.detail(8,4,2):1;for (let j=1;j<=n;j++) fine.push([mix(a[0],c[0],j/n),mix(a[1],c[1],j/n)])}
    // Stripes run across the ends of the cloth, so they show as bars on every fold.
    const bars=[.042,.046,.055,.080,.092,.100],q=.26,cuts=w.lod==='far'?crispCuts([0,.055/(2*q),.100/(2*q),1-.100/(2*q),1-.055/(2*q),1]):crispCuts([0,...bars.map(v=>v/(2*q)),...path(4,f=>mix(.24,.76,f)),...[...bars].reverse().map(v=>1-v/(2*q)),1])
    const isBar=z=>{const d=q-abs(z);return d>.042&&d<.046||d>.055&&d<.080||d>.092&&d<.100}
    band(w,'blanket','cloth',wool.getHex(),fine,t,[-q,q],{cuts,nz,wear:0,dirt:.06,light:(s,v,e)=>(e===0?.80:.95)+.03*sin(s*300),
      warp:([x,y,z])=>{const h=y/(layers*p);return [z*(1+.012*sin(y*140+1)),Math.max(0,y+.0032*h*sin(x*13+z*9+w.seed)+.0020*h*sin(z*31)),-x*(1+.010*sin(y*210+z*4))]},
      own:w.lod==='far'?(s,z,e,i,j)=>j===2||j===3||j===6||j===7?wool.clone().lerp(stripe,.72):wool:(s,z,e,i,j)=>isBar(z+(j===undefined?0:(j%2?-1:1)*.0006))?stripe:wool})
    if (w.lod==='near') { // Blanket stitch along the open edge.
      const y=layers*p-.004,list=[]
      for (let i=0;i<44;i++) {const x=mix(-.245,.245,i/43);list.push([[x-.0008,y+.0050,.176],[x+.0008,y+.0050,.176],[x+.0008,y+.0050,.168],[x-.0008,y+.0050,.168]])}
      quads(w,'stitch','cloth',stripe.getHex(),layers%2?list:list.map(q2=>q2.map(([x,h,z])=>[x,h,-z]).reverse()))
    }
  },
  foldedTowels(w,b,m) {
    const white=new Color(0xe9e4d6),bar=new Color(tone(w,1,[0x9a3b34,0x2f4a74,0x3f6650])),p=.0088,t=.0080,k=w.detail(5,3,1)
    for (let i=0;i<m.towels;i++) {
      const y0=i*.0380,X=.119-.002*i,q=.182-.004*i,line=pleat(X,t/2,p,4,k),fine=[line[0]]
      for (let a=1;a<line.length;a++) {const c=line[a-1],d=line[a],n=hypot(d[0]-c[0],d[1]-c[1])>.04?w.detail(6,3,1):1;for (let j=1;j<=n;j++) fine.push([mix(c[0],d[0],j/n),mix(c[1],d[1],j/n)])}
      const e0=[.030,.038,.044,.058,.064,.072],cuts=w.lod==='far'?crispCuts([0,.030/(2*q),.072/(2*q),1-.072/(2*q),1-.030/(2*q),1]):crispCuts([0,...e0.map(v=>v/(2*q)),...path(3,f=>mix(.25,.75,f)),...[...e0].reverse().map(v=>1-v/(2*q)),1])
      const isBar=z=>{const d=q-abs(z);return d>.030&&d<.038||d>.044&&d<.058||d>.064&&d<.072}
      const turn=.05*(rnd(w.seed,i+5)-.5),c=cos(turn),s0=sin(turn),h0=i*31+w.seed
      band(w,'towel.'+i,'cloth',white.getHex(),fine,t,[-q,q],{cuts,nz:w.detail(10,6,2),...quiet,light:(s,v,e)=>e===0?.84:.96+.03*sin(s*500),
        warp:([x,y,z])=>{const h=(y0+y),f=(y+y0)/m.top,a=z*(1+.010*sin(y*300+i)),d=-x*(1+.012*sin(y*260+z*6+i));return [a*c+d*s0,Math.max(0,h+.0022*f*sin(x*17+z*11+h0)),-a*s0+d*c]},
        own:w.lod==='far'?(s,z,e,a,j)=>j===2||j===3||j===6||j===7?white.clone().lerp(bar,.7):white:(s,z,e,a,j)=>isBar(z+(j===undefined?0:(j%2?-1:1)*.0004))?bar:white})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
