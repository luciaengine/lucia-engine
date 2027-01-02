import {  } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, limit, smooth, rnd, noise, curve, aboveFloor } from '../skin.js'
import { tone, stone, cord, hemp } from '../craft.js'
import { dressed, spun, loft, slab, pad, quads, lettering, rod, wire, ring, placed, script } from '../still.js'

const {sin,cos,abs,PI,exp,sqrt}=Math,iron=0x47464a,black=0x302f32,brass=0xb8934e
const quiet={wear:0,dirt:0},forged={wear:.25,dirt:.35}
/** Flat forging between two outlines a(t) and b(t) in X and Z, from y0 to y1 with eased edges. */
function forging(w,id,color,n,a,b,[y0,y1],o={}) {
  const e=.0016,k=8
  w.skin(id,'steel',color,n,k,(t,_,i,j)=>{
    const p=a(t),q=b(t),f=[0,1,1,1,1,0,0,0,0][j],h=[y0,y0,y0+e,y1-e,y1,y1,y1-e,y0+e,y0][j],g=[1,-1,0,0,-1,1,0,0,1][j]*e
    const d=[q[0]-p[0],q[1]-p[1]],L=Math.hypot(...d)||1,m=f?q:p
    return [m[0]+d[0]/L*g,h,m[1]+d[1]/L*g,m[0]/.28,m[1]/.28,1]
  },{...forged,...o})
  for (const s of [0,1]) w.skin(id+'.tip.'+s,'steel',color,1,1,(u,v)=>{const p=a(s),q=b(s);return [mix(p[0],q[0],u),mix(y0,y1,v),mix(p[1],q[1],u),u*.1,v*.1,.95]},{reverse:s===1,...forged,...o})
}

const emitters={
  stokerShovel(w,b,m) {
    const ash=tone(w,1,[0xa07c4c,0x8d6a3f]),nx=w.detail(26,14,7),nz=w.detail(24,14,8),steel=0x5d5e61
    // Pressed scoop: flat floor, raised flanks and a high round heel.
    const at=(u,v,k)=>{
      const q=2*v-1,x=mix(.215,m.tip,u),round=sqrt(limit(1-((1-limit(u/.34))**2.4))),half=mix(.046,.138,round)*(1-.05*u)
      const rise=.074*abs(q)**3.2*(1-u*.80)+.052*(1-smooth(0,.30,u))
      return [x+(abs(q)<.999?0:0),.0004+rise+k*.0022,q*half]
    }
    for (const k of [0,1]) w.skin('blade.'+k,'steel',steel,nx,nz,(u,v)=>{const [x,y,z]=at(u,v,k);return [x,y,z,x/.28,z/.28,k?.92+.2*smooth(.5,1,u):.75]},{reverse:!!k,wear:(x)=>.2+.6*smooth(.44,.56,x),dirt:(x,y)=>.35})
    const edge=(id,f,rev)=>w.skin(id,'steel',steel,id==='blade.lip'||id==='blade.heel'?nz:nx,1,(t,k)=>[...at(...f(t),k),t,k*.02,1],{reverse:rev,...forged})
    edge('blade.lip',t=>[1,t],true);edge('blade.left',t=>[t,0],true);edge('blade.right',t=>[t,1],false);edge('blade.heel',t=>[0,t],false)
    // Socket with two straps, ash shaft and turned T-handle.
    const shaft=curve([[.198,.0755,0],[.16,.084,0],[.0,.098,0],[-.20,.088,0],[-.42,.054,0],[-.566,.022,0]],w.detail(34,18,9))
    w.sweep('socket','steel',steel,curve([[.275,.0125,0],[.250,.040,0],[.215,.069,0],[.16,.084,0],[.04,.097,0]],w.detail(18,10,6)),t=>[mix(.0050,.0198,smooth(.05,.42,t)),mix(.032,.0198,smooth(.05,.42,t))],{normal:[0,1,0],n:w.detail(16,10,6),...forged})
    w.sweep('shaft','wood',ash,shaft,t=>m.shaft-.0015*sin(PI*t),{n:w.detail(16,10,6),wear:.35,dirt:.35})
    for (const x of w.lod==='far'?[]:[.07,.13]) rod(w,'rivet.'+x,'steel',0x7b7c7e,[x,.093-(x>.1?.004:0),-.0208],[x,.093-(x>.1?.004:0),.0208],.0042,{n:w.detail(9,6,4)})
    w.sweep('grip','wood',ash,path(w.detail(16,8,4),t=>[-.572,.0185,mix(-.062,.062,t)]),t=>.0185*(.84+.16*sin(PI*t)-.30*limit((abs(2*t-1)-.88)/.12)),{n:w.detail(16,10,7),wear:.35,dirt:.3})
    for (const s of w.lod==='far'?[]:signs) ring(w,'ferrule.'+s,'steel',steel,[-.548,.0265,0],.0162,.0018,{axis:'x',n:w.detail(20,12,7),sides:5,...forged})
  },
  sliceBar(w,b,m) {
    const L=m.length/2,r=m.radius,n=w.detail(14,9,6),y=r+.0004
    // Forged eye, round bar and a drawn-out chisel end that is scaled by the fire.
    const line=[[-L+.095,y,0],[-L+.30,y,0],[0,y,0],[L-.30,y,0]],heat=(t,a)=>1
    w.sweep('bar','steel',iron,line,r,{n,...forged,light:heat})
    w.sweep('neck','steel',0x524a45,curve([[L-.31,y,0],[L-.20,y*.95,0],[L-.10,.0070,0],[L,.0040,0]],w.detail(16,9,5)),t=>[mix(r,.0034,smooth(0,.9,t)),mix(r,.052,smooth(.05,.75,t))],{normal:[0,1,0],n:w.detail(18,12,8),wear:.35,dirt:.2})
    const eye=path(w.detail(34,18,10),t=>{const a=mix(.20,TAU-.05,t);return [-L+.050+.0385*cos(a),y,.0385*1.0*sin(a)]})
    w.sweep('eye','steel',iron,[[-L+.112,y,0],...eye],t=>r*(1-.12*t),{n,normal:[0,1,0],...forged})
  },
  fireRake(w,b,m) {
    const L=m.length/2,r=m.radius,n=w.detail(14,9,6),y0=r+.0004,Y1=.074,at=x=>mix(y0,Y1,limit((x+L)/(2*L)))
    w.sweep('bar','steel',iron,[[-L+.095,at(-L+.095),0],[0,at(0),0],[L-.012,at(L-.012),0]],r,{n,...forged})
    const eye=path(w.detail(34,18,10),t=>{const a=mix(.20,TAU-.05,t);return [-L+.050+.0385*cos(a),y0+.0008,.0385*sin(a)]})
    w.sweep('eye','steel',iron,[[-L+.112,at(-L+.112),0],...eye],t=>r*(1-.12*t),{n,normal:[0,1,0],...forged})
    // Cross head with five blunt tines.
    loft(w,'head','steel',0x544b45,[[.052,.0085,.140,.003,L-.013],[.055,.0100,.142,.003,L-.013],[.098,.0100,.142,.003,L-.013],[.101,.0085,.140,.003,L-.013]],{...forged})
    for (let i=0;i<5;i++) {const z=mix(-.124,.124,i/4);w.sweep('tine.'+i,'steel',0x544b45,[[L-.013,.058,z],[L-.013,.030,z],[L-.013,.0004,z]],t=>[mix(.0092,.0060,t),mix(.0125,.0085,t)],{normal:[1,0,0],n:w.detail(12,8,5),...forged})}
    spun(w,'boss','steel',iron,[[r,-.062],[.0195,-.050],[.0205,-.022]],{axis:'x',at:[L,Y1,0],n:w.detail(18,12,7),...forged})
    pad(w,'peen','steel',0x6a6664,[L-.001,Y1,0],[.0055,.0125,.0125],{edge:1,n:w.detail(14,9,6),...forged})
  },
  coalBarrow(w,b,m) {
    const paint=tone(w,1,[0x3a3b3d,0x40423f]),[,ay,az]=m.axle,n=w.detail(12,8,5),f=m.floor,o={wear:.35,dirt:.45},at=q=>q.map(([x,y,z])=>[x,y-ay,z-az])
    // Spoked iron wheel stays on the ground while the body turns on its axle.
    spun(w,'tyre','steel',iron,[[ay-.012,-.021],[ay-.0015,-.022],[ay,-.018],[ay,.018],[ay-.0015,.022],[ay-.012,.021],[ay-.012,-.021]],{axis:'x',at:[0,ay,az],n:w.detail(56,30,16),...o})
    spun(w,'hub','steel',iron,[[.012,-.040],[.026,-.040],[.030,-.034],[.030,.034],[.026,.040],[.012,.040]],{axis:'x',at:[0,ay,az],n:w.detail(24,14,8),...o})
    const k=w.detail(8,8,6);for (let i=0;i<k;i++) {const a=i/k*TAU,s=i%2?1:-1;w.sweep('spoke.'+i,'steel',iron,[[s*.018,ay+.026*cos(a),az+.026*sin(a)],[s*.006,ay+(ay-.010)*cos(a),az+(ay-.010)*sin(a)]],.0072,{n:w.detail(8,6,4),...o})}
    w.rig='body'
    // Riveted tray with a rolled rim, wider and further forward at the top.
    const row=(y,g)=>{const t=(y-f)/.235;return [y-ay,mix(.200,.315,t)-g,mix(.240,.420,t)-g,mix(.045,.075,t),0,mix(.02,.105,t)-az]},T=f+.235,g=.0035
    loft(w,'tray','steel',paint,[row(f,0),row(f+.11,0),row(T,0),row(T,g),row(f+.11,g),row(f+g,g)],{k:w.detail(7,4,2),light:([x,y,z])=>.94+.05*noise(limit(x+.5),limit(z+az),17,13,w.seed),...o})
    const rim=row(T,-.001),rimLine=[[1,1],[-1,1],[-1,-1],[1,-1]].flatMap(([sx,sz],c)=>path(w.detail(6,3,2),t=>{const a=(c+t)*PI/2,q=rim[3];return [sx*(rim[1]-q)+q*cos(a),rim[0],rim[5]+sz*(rim[2]-q)+q*sin(a)]}))
    w.sweep('rim','steel',paint,rimLine,.0085,{closed:true,normal:[0,1,0],n:w.detail(9,6,4),...o})
    if (w.lod==='near') for (const s of signs) for (let i=0;i<9;i++) for (const y of [f+.030,f+.195]) {const r=row(y,0),z=mix(-.80,.80,i/8)*(r[2]-r[3]);pad(w,'rivet.'+s+'.'+i+'.'+y,'steel',paint,[s*(r[1]+.0005),r[0],r[5]+z],[.0035,.0065,.0065],{edge:1,n:9,...o})}
    // Tubular frame: handles run forward under the tray to the axle.
    for (const s of signs) {
      const c=curve(at([[s*.062,ay,az],[s*.075,.215,.50],[s*.175,.300,.26],[s*.205,.309,.05],[s*.212,.309,-.18],[s*.226,.375,-.38],[s*.248,.510,-.62],[s*.250,.520,-.79]]),w.detail(46,24,13))
      w.sweep('frame.'+s,'steel',paint,c,.0155,{n,...o})
      w.sweep('grip.'+s,'wood',0x5b4330,at([[s*.2495,.519,-.655],[s*.250,.5203,-.72],[s*.250,.5203,-.795]]),t=>.0205-.0025*sin(PI*t),{n:w.detail(14,9,6),wear:.3,dirt:.3})
      // Bent leg with a flattened shoe and a stay.
      w.sweep('leg.'+s,'steel',paint,curve(at([[s*.206,.306,.02],[s*.206,.20,-.10],[s*.202,.060,-.215],[s*.200,.010,-.250],[s*.200,.0075,-.300]]),w.detail(22,12,7)),t=>[mix(.0135,.0068,smooth(.75,.95,t)),mix(.0135,.022,smooth(.75,.95,t))],{normal:[0,1,0],n,...o})
      rod(w,'stay.'+s,'steel',paint,...at([[s*.204,.13,-.158],[s*.211,.309,-.24]]),.0085,{n:w.detail(9,6,4),...o})
    }
    rod(w,'axle','steel',iron,[-.082,0,0],[.082,0,0],.0115,{n,...o})
    rod(w,'crossbar','steel',paint,...at([[-.201,.13,-.158],[.201,.13,-.158]]),.0085,{n:w.detail(9,6,4),...o})
    rod(w,'crossbar.front','steel',paint,...at([[-.14,.272,.34],[.14,.272,.34]]),.0100,{n:w.detail(9,6,4),...o})
    // Heaped coal, flattened and drawn in as the load falls.
    w.rig='coal'
    const top=.485-ay,cz=.085-az,X=.262,Z=.355,h=(x,z)=>top+.115*(1-x*x)*(1-z*z)+.022*sin(x*5+w.seed)*cos(z*4)
    w.skin('heap','earth',0x1b1a1c,w.detail(30,18,10),w.detail(36,20,12),(u,v,i,j)=>{const x=2*u-1,z=2*v-1,e=i&&j&&i<w.detail(30,18,10)&&j<w.detail(36,20,12)?1:0;return [x*X,h(x,z)+e*.020*(rnd(w.seed,i*61+j)-.5),cz+z*Z,x,z,.6+.5*rnd(w.seed,i*37+j)]},{reverse:true,...quiet})
    const count=w.detail(170,70,24)
    for (let i=0;i<count;i++) {
      const x=(2*rnd(w.seed,i*5)-1)*.93,z=(2*rnd(w.seed,i*5+1)-1)*.94,s=mix(.016,.038,rnd(w.seed,i*5+2)**1.6)*(w.lod==='far'?1.35:1)
      stone(w,'lump.'+i,[x*X,h(x,z)+s*.25,cz+z*Z],[s*1.25,s*.78,s],{color:[0x141315,0x1b1a1d,0x100f11][i%3],name:'clay',key:i+20,turn:rnd(w.seed,i*5+3)*TAU,rough:.38,edge:.6,n:w.detail(8,6,5),dirt:0,wear:0,compressible:true})
    }
    w.rig='fixed'
    b.bindings.set('coal',mesh=>{
      const p=mesh.geometry.attributes.position,rest=p.array.slice(),y0=f+.006-ay
      const q=mesh.geometry.attributes.normal,n0=q.array.slice()
      let last
      return ({state:{load}})=>{
        if (load===last) return
        last=load
        const k=mix(.70,1,load)
        for (let i=0;i<p.count;i++) load?p.setXYZ(i,rest[3*i]*k,y0+(rest[3*i+1]-y0)*load,mix(.02-az,cz,load)+(rest[3*i+2]-cz)*k):p.setXYZ(i,0,y0-.003,.02-az)
        // A flattened heap turns its faces upwards: normals take the inverse scale.
        if (load) for (let i=0;i<p.count;i++) {
          const x=n0[3*i]/k,y=n0[3*i+1]/load,z=n0[3*i+2]/k,l=Math.hypot(x,y,z)||1
          q.setXYZ(i,x/l,y/l,z/l)
        }
        p.needsUpdate=q.needsUpdate=true
        mesh.geometry.computeBoundingSphere();mesh.geometry.computeBoundingBox()
      }
    })
  },
  oilCan(w,b,m) {
    const R=m.radius,metal=tone(w,1,[0xb8934e,0xa88a52]),n=w.detail(44,24,13),o={wear:.18,dirt:.22}
    spun(w,'body','brass',metal,[[R-.004,.0045],[R-.0015,.0004],[R,.0016],[R+.0005,.006],[R-.001,.010],[R-.001,.046],[R-.006,.054],[.036,.078],[.021,.104],[.0165,.118],[.0165,.121]],{n,...o})
    for (const y of [.013,.043]) ring(w,'seam.'+y,'brass',metal,[0,y,0],R-.0008,.0013,{n,sides:w.detail(6,5,4),...o})
    spun(w,'collar','brass',metal,[[.0160,.119],[.0205,.120],[.0205,.133],[.0180,.136],[.0110,.138],[.0085,.144]],{n:w.detail(36,20,11),light:(u,r,y)=>y>.121&&y<.132?.82+.18*cos(u*TAU*22):1,...o})
    // Long spout, soldered in two lengths.
    const spout=curve([[0,.138,0],[0,.180,.003],[0,.222,.026],[0,.262,.082],[0,.298,.156],[0,.326,.232]],w.detail(34,18,9))
    w.sweep('spout','brass',metal,spout,t=>mix(.0078,.0026,t),{n:w.detail(14,9,6),...o})
    const j=spout[Math.round((spout.length-1)*.45)]
    pad(w,'joint','brass',metal,j,[.0072,.0072,.0072],{edge:1,n:w.detail(14,9,6),...o})
    w.sweep('nozzle','brass',0x8d6f38,[spout.at(-1),[0,.3278,.2368]],.0034,{n:w.detail(12,8,5)})
    // Strap handle at the back.
    wire(w,'handle','brass',metal,[[0,.092,-.024],[0,.116,-.040],[0,.112,-.066],[0,.078,-.080],[0,.044,-.074],[0,.030,-.0545]],t=>[.0014,.0080],{normal:[0,.3,-1],steps:w.detail(26,14,8),n:w.detail(8,6,4),...o})
    w.rig='bottom'
    spun(w,'diaphragm','brass',metal,[[0,.0008],[.012,.0008],[.024,.0024],[.034,.0016],[.044,.0030],[R-.004,.0038]],{n,...o})
    w.rig='fixed'
  },
  cottonWaste(w,b,m) {
    const [X,H,Z]=m.size,yarns=[0xcfc7b4,0xbdb5a3,0xdcd6c8,0xa59e90,0xc7bfad,0x8f6a62,0xd3ccbc,0x6f7788,0xb3ab9b,0xc4b48a]
    // One lumpy body; every thread follows its surface and only the ends stand off.
    const body=(g,e,k,width=0)=>{
      const u=((g/TAU)%1+1)%1,q=cos(e)**.75,r=k*(1+.30*noise(u,limit(e/PI+.5),7,4,w.seed)+.16*noise(u,limit(e/PI+.5),17,9,w.seed+1))
      const s=a=>Math.sign(a)*Math.min(abs(a),1.06),y=H*.42+H*.46*r*sin(e)
      return [X*.44*s(r*q*sin(g)),width?aboveFloor(y,width,2*width):Math.max(.0012,y),Z*.44*s(r*q*cos(g))]
    }
    w.skin('core','cloth',0xaaa291,w.detail(48,28,14),w.detail(26,15,8),(u,v)=>[...body(u*TAU,(v-.5)*PI,w.lod==='far'?1.06:.97),u*3,v*2,.55+.35*v+.35*noise(u,v,40,24,w.seed+2)],{seam:true,poles:true,...quiet})
    const count=w.detail(230,80,30),steps=w.detail(26,14,7),wd=w.lod==='near'?.0011:w.lod==='mid'?.0024:.0034
    for (let i=0;i<count;i++) {
      const r=k=>rnd(w.seed,i*23+k)
      let g=r(0)*TAU,e=mix(-.9,1.5,r(1)),h=r(2)*TAU
      const loose=w.lod==='far'?0:r(3)>.82?.12:.02
      const ends=w.lod==='far'?.09:0,pts=path(12,(t,j)=>{h+=(r(j%14+4)-.5)*2.6;g+=.20*cos(h)/Math.max(.35,cos(e));e=Math.min(1.45,Math.max(-1.1,e+.18*sin(h)));return body(g,e,1+ends+.012*r(j+12)+loose*(abs(2*t-1)**4),wd)})
      // Round tight turns in the yarn before sweeping its section.
      let yarn=curve(pts,steps)
      for (let pass=0;pass<2;pass++) yarn=yarn.map((p,j)=>j===0||j===steps?p:
        p.map((v,k)=>.5*v+.25*(yarn[j-1][k]+yarn[j+1][k])))
      w.sweep('thread.'+i,'cloth',yarns[w.lod==='far'?i%3:i%yarns.length],yarn,wd,{n:3,rest:true,light:t=>.80+.25*sin(t*9+i),...quiet})
    }
  },
  openSpanner(w,b,m) {
    const L=m.length/2,steel=tone(w,1,[0x6d6e70,0x5f6062]),n=w.detail(44,24,14),h=[.0005,.0215]
    const head=(id,cx,cz,turn,J,R)=>{
      const c=cos(turn),s=sin(turn),put=([x,z])=>[cx+x*c-z*s,cz+x*s+z*c],H=J/2,open=Math.asin(H/R)+.12,deep=-R*.30
      // Outer edge runs round the back, inner edge follows the parallel jaws.
      const inner=[[R*cos(open),-H],[deep+H*.5,-H],[deep,-H*.55],[deep,H*.55],[deep+H*.5,H],[R*cos(open),H]],run=[0]
      for (let i=1;i<inner.length;i++) run.push(run[i-1]+Math.hypot(inner[i][0]-inner[i-1][0],inner[i][1]-inner[i-1][1]))
      const along=t=>{const d=t*run.at(-1);let i=1;while(i<inner.length-1&&run[i]<d)i++;const f=(d-run[i-1])/(run[i]-run[i-1]);return put([mix(inner[i-1][0],inner[i][0],f),mix(inner[i-1][1],inner[i][1],f)])}
      const outer=t=>{const a=-open-t*(TAU-2*open),q=R*(1+.10*exp(-(((abs(a+PI))/.8)**2)));return put([q*cos(a),q*sin(a)])}
      forging(w,id,steel,n,along,outer,h)
    }
    const a=L-.052,c=-L+.044
    head('jaw.large',a,.004,.26,m.jaw,.052);head('jaw.small',c,-.004,PI+.26,m.small,.042)
    // Waisted I-section shank with raised edges and a plain size mark.
    const x0=c+.030,x1=a-.040,wd=x=>{const t=(x-x0)/(x1-x0);return mix(.0165,.0205,t)+.012*exp(-t/.05)+.014*exp(-(1-t)/.05)}
    const rows=w.detail(30,16,8),prof=[[-1,.0035],[-1,.0175],[-.86,.0190],[-.66,.0190],[-.58,.0150],[.58,.0150],[.66,.0190],[.86,.0190],[1,.0175],[1,.0035],[.86,.0020],[.66,.0020],[.58,.0055],[-.58,.0055],[-.66,.0020],[-.86,.0020],[-1,.0035]]
    w.skin('shank','steel',steel,rows,prof.length-1,(u,_,i,j)=>{const x=mix(x0,x1,.5-.5*cos(PI*u)),[q,y]=prof[j];return [x,y+.0012*(x-x0)*0,q*wd(x),x/.28,q*.1,j>3&&j<6?.84:1]},{reverse:true,...forged})
    if (w.lod==='near') quads(w,'mark','steel',0xa1a2a2,lettering('46-36',.0120,{at:[.0,.01525,.0055],weight:.14}))
  },
  teaCan(w,b,m) {
    const R=m.radius,H=m.height,tin=tone(w,1,[0xa7aaa8,0x9b9f9e]),n=w.detail(48,26,14),o={wear:.2,dirt:.3}
    spun(w,'can','zinc',tin,[[R-.004,.003],[R-.002,0],[R,.001],[R,.008],[R-.001,.010],[R-.001,H-.030],[R-.004,H-.022],[R-.0135,H-.014],[R-.0135,H],[R-.0145,H+.0005],[R-.0155,H],[R-.0155,H-.014],[R-.005,H-.030],[R-.0035,.012],[0,.010]],{n,...o})
    spun(w,'tea','enamel',0x3a1c0c,[[R-.0032,H-.052],[0,H-.052]],{n,...quiet})
    for (const y of [.030,H-.036]) ring(w,'swage.'+y,'zinc',tin,[0,y,0],R-.0012,.0014,{n,sides:w.detail(6,5,4),...o})
    w.sweep('side.seam','zinc',tin,[[0,.010,-R+.0004],[0,H-.030,-R+.0004]],[.0010,.0030],{normal:[0,0,1],n:5,...o})
    for (const s of signs) {
      loft(w,'lug.'+s,'zinc',tin,[[m.pivot-.020,.0020,.0095,.001,s*(R-.0005)],[m.pivot+.010,.0020,.0060,.001,s*(R-.0005)]],o)
      ring(w,'eye.'+s,'steel',0x6d6f70,[s*(R+.0042),m.pivot,0],.0042,.0012,{axis:'z',n:w.detail(16,10,6),sides:4})
    }
    w.rig='bail'
    wire(w,'bail','steel',0x77797a,[[-R-.0045,0,0],[-R-.0060,.030,0],[-R*.86,.078,0],[-R*.45,.108,0],[0,m.rise,0],[R*.45,.108,0],[R*.86,.078,0],[R+.0060,.030,0],[R+.0045,0,0]],.0016,{steps:w.detail(38,20,11),n:w.detail(7,5,4),...o})
    w.sweep('grip','wood',0x6b4a2c,[[-.027,m.rise-.0030,0],[0,m.rise-.0005,0],[.027,m.rise-.0030,0]],t=>.0068+.0012*sin(PI*t),{n:w.detail(14,9,6),wear:.3})
    // Lid and cup in one. Its mouth looks down while it closes the can.
    w.rig='lid'
    const r=R-.0118
    spun(w,'cup','zinc',tin,[[r,0],[r+.0012,.0008],[r+.0012,.0030],[r,.0040],[r-.0015,.048],[r-.0055,.0515],[0,.0505]],{n,...o})
    spun(w,'cup.in','zinc',tin,[[0,.0490],[r-.0065,.0495],[r-.0028,.0465],[r-.0012,.004],[r,0]],{n,...o,light:()=>.78})
    wire(w,'cup.handle','zinc',tin,[[0,.041,r-.002],[0,.043,r+.012],[0,.028,r+.0175],[0,.012,r+.012],[0,.010,r-.001]],t=>[.0010,.0050],{normal:[0,.2,1],steps:w.detail(20,11,7),n:w.detail(7,5,4),...o})
    w.rig='fixed'
  },
  logBoard(w,b,m) {
    const [X,Z]=m.half,wood=tone(w,1,[0x7a5532,0x8b6640]),paper=0xe6dec8,top=m.top
    slab(w,'board','wood',wood,[X,Z],[0,.0060],{r:.010,ease:.0012,wear:.25,dirt:.25})
    // A few ruled sheets, slightly out of true.
    for (let i=0;i<w.detail(5,3,1);i++) placed(w,[.001*(rnd(w.seed,i)-.5)*4,0,0],[0,.012*(rnd(w.seed,i+5)-.5)*(i<w.detail(4,2,0)?1:0),0],()=>slab(w,'sheet.'+i,'paper',[0xe2d9c2,0xdcd2ba][i%2],[.098,.142],[.0060+i*.0022/w.detail(5,3,1),.0060+(i+1)*.0022/w.detail(5,3,1)],{r:.0005,ease:0,at:[0,.012],...quiet}))
    const form=(y,key,id)=>{
      const L=(x0,z0,x1,z1,h=.00022)=>abs(z1-z0)<1e-6?[[x0,y,z0+h],[x1,y,z0+h],[x1,y,z0-h],[x0,y,z0-h]]:[[x0-h,y,z1],[x0+h,y,z1],[x0+h,y,z0],[x0-h,y,z0]],hh=w.lod==='near'?.00022:.0005,rows=w.detail(18,9,5),z0=-.078,z1=.142,out=[],cols=[-.088,-.060,-.026,.006,.036,.088]
      for (let i=0;i<=rows;i++) out.push(L(-.088,mix(z0,z1,i/rows),.088,mix(z0,z1,i/rows),hh))
      for (const x of cols) for (let i=0;i<rows;i++) out.push(L(x,mix(z0,z1,i/rows),x,mix(z0,z1,(i+1)/rows),hh))
      if (w.lod==='near') out.push(...lettering('ENGINE ROOM LOG',.0072,{at:[0,y,-.093],weight:.14,gap:1.8}))
      quads(w,id+'.rules','paper',0x4c5560,out)
      if (w.lod==='far') return
      const pen=[]
      for (let i=1;i<rows*.75;i++) for (let c=0;c<5;c++) {
        const z=mix(z0,z1,(i+1)/rows)-.0028,x=cols[c]+.004
        if (w.lod==='near'&&c<4) pen.push(...lettering(String(Math.floor(10+rnd(w.seed,key+i*7+c)*(c===1?200:89))),.0058,{at:[x,y+.0001,z],align:0,slope:.18,weight:.11}))
        else if (c===4) pen.push(...script(w,key+i*3,[.044,.0085],.0085,(px,py)=>[x+px,y+.0001,z-.0075-py],{pen:.0004,short:.5+.5*rnd(w.seed,key+i)}))
      }
      quads(w,id+'.entries','paper',0x33363f,pen)
    }
    form(top+.0002,40,'page')
    // Loose top sheet, bent over the clip by the state.
    w.rig='sheet'
    const z0=m.hinge,n=w.detail(26,14,8),ZZ=.152
    w.skin('leaf','paper',paper,2,n,(u,v)=>[mix(-.0975,.0975,u),.0007,mix(0,ZZ-z0,v),u*.7,v,1],{reverse:true,...quiet})
    // The page below was drawn in board coordinates, so shift this one to the hinge.
    placed(w,[0,0,-z0],[0,0,0],()=>form(.0017,200,'leaf'))
    w.rig='fixed'
    b.bindings.set('sheet',mesh=>{
      const p=mesh.geometry.attributes.position,q=mesh.geometry.attributes.normal,rest=p.array.slice(),n0=q.array.slice(),N=56,D=ZZ-z0
      // y, z and tilt at each station along the sheet. The first stays zero.
      const line=new Float64Array(3*(N+1))
      let last
      return ({state:{sheet:t}})=>{
        if (t===last) return
        last=t
        // Walk along the bent sheet once, then look every vertex up.
        const e=t*t*(3-2*t)
        for (let i=1;i<=N;i++) {
          const s=(i-.5)/N,g=PI*e*(1-exp(-s*D/mix(.10,.022,e)))+.5*sin(PI*e)*s
          line[3*i]=line[3*i-3]+sin(g)*D/N;line[3*i+1]=line[3*i-2]+cos(g)*D/N;line[3*i+2]=g
        }
        for (let i=0;i<=N;i++) line[3*i]=mix(line[3*i],-top+.0012,smooth(.55,1,t)*smooth(.24,.62,i/N))
        for (let i=0;i<p.count;i++) {
          const f=limit(rest[3*i+2]/D)*N,j=Math.min(N-1,Math.floor(f)),k=f-j,A=3*j,B=A+3,g=mix(line[A+2],line[B+2],k),h=rest[3*i+1]
          p.setXYZ(i,rest[3*i],mix(line[A],line[B],k)+h*cos(g)+(t>.6&&cos(g)<0?.0012:0),mix(line[A+1],line[B+1],k)-h*sin(g))
          q.setXYZ(i,n0[3*i],n0[3*i+1]*cos(g)+n0[3*i+2]*sin(g),n0[3*i+2]*cos(g)-n0[3*i+1]*sin(g))
        }
        p.needsUpdate=q.needsUpdate=true
        mesh.geometry.computeBoundingSphere();mesh.geometry.computeBoundingBox()
      }
    })
    // Sprung clip with its roll and two rivets.
    slab(w,'clip','steel',0x77797b,[.052,.0125],[.0092,.0106],{at:[0,-.1435],r:.004,ease:.0003,...forged})
    w.sweep('clip.roll','steel',0x77797b,[[-.046,.0135,-.151],[.046,.0135,-.151]],.0055,{n:w.detail(16,10,6),wear:.2,dirt:.1})
    w.sweep('clip.thumb','steel',0x77797b,curve([[0,.0165,-.150],[0,.0215,-.157],[0,.0245,-.168]],w.detail(8,5,3)),[.0009,.026],{normal:[0,1,0],n:w.detail(8,6,4),wear:.2,dirt:.1})
    for (const s of signs) pad(w,'clip.rivet.'+s,'brass',brass,[s*.040,.0106,-.139],[.0034,.0016,.0034],{edge:1,n:w.detail(12,8,5),...quiet})
    // Pencil on a string.
    const c=tone(w,6,[0x7c2f2c,0x2f4a3c,0xb08a3a]),y=.0128,px=.1045
    w.sweep('pencil','paint',c,[[px,y,-.030],[px-.002,y,.100]],.0036,{n:6,...quiet})
    w.sweep('pencil.wood','wood',0xd2ad78,[[px-.002,y,.100],[px-.0023,y-.0006,.113]],t=>mix(.0036,.0010,t),{n:w.detail(10,7,6),...quiet})
    w.sweep('pencil.lead','paint',0x2b2b2e,[[px-.0023,y-.0006,.113],[px-.0024,y-.0008,.117]],t=>mix(.0010,.0002,t),{n:6,...quiet})
    const st=curve([[px,y+.0025,-.024],[px+.006,.0085,-.050],[px-.006,.0072,-.085],[px+.004,.0072,-.115],[.060,.0078,-.150],[.049,.0135,-.151]],w.detail(26,14,8))
    cord(w,'string',st,.0010,{color:hemp,lay:.006,n:w.detail(6,5,4),...quiet})
    for (const z of [-.026,-.022]) ring(w,'string.turn.'+z,'cloth',hemp,[px,y,z],.0040,.0008,{axis:'z',n:w.detail(14,8,6),sides:4,...quiet})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
