import { Color } from 'three'
import { add, mul } from '../math.js'
import { TAU, mix, smooth, rnd, path, noise } from '../skin.js'
import { crafted, pole, turned, tone, sheet, cord, oak, pine, iron, linen, wobble, cask, sack, cargo } from '../craft.js'
import { plank, cartWheel, linch, strap, ring, leather, hide } from './carting-parts.js'
import { harnessOf, ringAt, spineAt, caskLoad } from './carting-plans.js'

const {sin,cos,abs,min,max,PI}=Math,signs=[-1,1],near=w=>w.lod==='near',far=w=>w.lod==='far'
const dyes=[0x78685a,0x687069,0x74574c,0x6c6853],elm=[0x86725a,0x7a674f,0x927e63],brass=0x9a7c43

const emitters={
  canvasBooth(w,b,m) {
    const [px,pz]=m.posts,back=m.back,front=m.front,wood=k=>tone(w,k,[0x8d7353,0x7d664b,0x98805f])
    const slope=(front-back)/(2*pz),roof=z=>back+(z+pz)*slope
    for (const x of signs) for (const z of signs) pole(w,'post.'+x+'.'+z,[x*px,0,z*pz],[x*px,roof(z*pz)+.006,z*pz],[.034,.028],{color:wood(x+z*3+9),key:x+z*3+9,bow:.004,n:w.detail(8,5,3),steps:w.detail(6,2,1)})
    const rail=(id,p,q,key,r=.024)=>pole(w,id,p,q,[r,r*.9],{color:wood(key),key,bow:.003,n:w.detail(7,4,3),steps:w.detail(5,2,1)})
    for (const z of signs) rail('rail.'+z,[-px-.10,roof(z*pz),z*(pz+.045)],[px+.10,roof(z*pz)+.004,z*(pz+.045)],z+20)
    for (const x of signs) rail('rafter.'+x,[x*(px+.045),roof(-1)+.02,-1],[x*(px+.045),roof(1)+.02,1],x+24)
    if (!far(w)) {
      rail('rail.low',[-px-.08,.98,-pz-.04],[px+.08,.985,-pz-.04],28)
      for (const x of signs) {
        rail('brace.'+x,[x*(px-.03),1.62,pz+.03],[x*(px-.52),roof(pz)-.01,pz+.035],x+31,.016)
        rail('side.'+x,[x*(px+.045),1.0,-pz-.06],[x*(px+.045),1.015,pz+.06],x+34,.019)
      }
      if (near(w)) for (const x of signs) for (const z of signs) for (const [i,y] of [roof(z*pz),roof(z*pz)+.02].entries()) cord(w,'lash.'+x+'.'+z+'.'+i,
        path(10,t=>[x*px+.040*cos(t*TAU),y-.012+.018*sin(t*TAU+i),z*(pz+.022)+.062*sin(t*TAU)]),.006,{closed:true,n:4})
    }
    // One linen sheet over the rails, slack between them, ending in a short valance.
    const dyed=rnd(w.seed,5)<.4,cloth=new Color(dyed?dyes[Math.floor(rnd(w.seed,6)*4)]:linen).multiplyScalar(.92+.12*rnd(w.seed,7))
    const X=px+.12,Z0=-1.03,Z1=1.03,hang=.21,run=hang+(Z1-Z0)
    // One row of the sheet always lies on the fold above the valance.
    const rows=w.detail(24,12,5),row=w.detail(22,11,4)/rows,fold=(Z1-Z0)/run
    const unrolled=q=>q<row?q/row*fold:mix(fold,1,(q-row)/(1-row))
    const roofAt=(u,s)=>{
      const x=(2*u-1)*X,z=min(Z1,mix(Z0,Z1+hang,s)),drop=max(0,s*(run)-(Z1-Z0))
      const a=max(0,1-(x/px)**2),k=(z-Z0)/(Z1-Z0),side=sin(PI*min(1,max(0,(z+pz)/(2*pz))))
      const sag=.080*a*side+.008*wobble(w.seed,3,u,2)*side
      const y=roof(z)+.060-sag+.012*noise(u+2,k+2,7,9)*side*a
      return [x+.006*wobble(w.seed,8,s,3),y-drop,z+.012*sin(u*TAU*4+rnd(w.seed,9)*6)*drop/hang+(drop?.010:0)]
    }
    sheet(w,'roof',cloth,w.detail(26,12,5),rows,(u,v)=>roofAt(u,unrolled(1-v)),{size:[2*X,run],wear:0,dirt:.05,
      light:(u,v)=>.94+.10*noise(u*.9+3,v*.9+3,13,11)-(abs(u*3%1-.5)>.487?.10:0)-.05*(v<.03)})
    if (near(w)) for (const s of signs) for (let i=0;i<5;i++) {
      const z=mix(-.92,.92,i/4)
      cord(w,'tie.'+s+'.'+i,path(8,t=>[s*(px+.05)+.045*cos(t*TAU),roof(z)+.024+.045*sin(t*TAU),z]),.0035,{closed:true,n:3,lay:0})
    }
    // Counter boards on two trestles.
    const T=m.counter,cz=.52
    for (let i=0;i<3;i++) plank(w,'board.'+i,[-1.10-.012*rnd(w.seed,i+50),T-.014,cz+(i-1)*.198],[1.10+.012*rnd(w.seed,i+60),T-.014,cz+(i-1)*.198],[.193,.028],{color:tone(w,i+40,elm),wear:.35})
    for (const x of signs) {
      const c=x*m.trestle
      plank(w,'head.'+x,[c,T-.063,cz-.29],[c,T-.063,cz+.29],[.07,.07],{side:[1,0,0],color:wood(x+70)})
      for (const z of signs) for (const k of signs) plank(w,'leg.'+x+'.'+z+'.'+k,[c+k*.13,.012,cz+z*.27],[c+k*.015,T-.06,cz+z*.20],[.042,.036],{side:[1,0,0],color:wood(x+z*2+k*4+80)})
      if (!far(w)) for (const z of signs) plank(w,'tie.'+x+'.'+z,[c-.12,.27,cz+z*.262],[c+.12,.27,cz+z*.262],[.018,.045],{color:wood(z+x*2+90)})
    }
  },
  barrowWood(w,b,m) {
    const [gx,gy]=m.grip,R=m.radius,fall=(gy-R)/(gx-m.axle),y=x=>R+(x-m.axle)*fall,zs=x=>mix(.085,.29,(m.axle+.06-x)/(m.axle+.06-gx))
    cartWheel(w,'wheel',[m.axle,R,0],R,{spokes:8,width:.045,nave:.062,dish:0,key:4})
    for (const s of signs) {
      const at=(x,d=0)=>[x,y(x)+d,s*zs(x)]
      plank(w,'shaft.'+s,at(m.axle+.07),at(-.50),[.050,.062],{color:tone(w,s+5,oak)})
      pole(w,'grip.'+s,at(-.49,.002),at(gx,0),[.027,.019],{color:tone(w,s+5,oak),key:s+8,bow:.002,n:w.detail(9,5,4),steps:w.detail(4,2,1),wear:.55})
      // Leg with a raking brace.
      const lz=s*(zs(-.40)-.002)
      plank(w,'leg.'+s,[-.40,0,lz+s*.012],[-.385,y(-.385)+.20,lz+s*.034],[.050,.036],{side:[1,0,0],color:tone(w,s+12,oak)})
      plank(w,'brace.'+s,[-.392,.13,lz+s*.010],[-.12,y(-.12)-.02,s*(zs(-.12)-.004)],[.030,.024],{side:[1,0,0],color:tone(w,s+15,oak),ends:false})
    }
    turned(w,'axle','steel',iron,[[0,-.122],[.015,-.122],[.015,.122],[0,.122]],{at:[m.axle,R,0],axis:'z',n:w.detail(8,5,3)})
    // Tray on top of the shafts: floor, flared sides, a raked front and a low tail board.
    const lift=.045,F=x=>y(x)+lift,x0=-.44,x1=.32,boards=far(w)?1:4,half=x=>zs(x)+.030
    for (let i=0;i<boards;i++) {
      const p=mix(x0,x1,i/boards)+.002,q=mix(x0,x1,(i+1)/boards)-.002,c=(p+q)/2,k=half(q)-.002
      plank(w,'floor.'+i,[c,F(c),-k],[c,F(c),k],[q-p,.020],{side:[1,fall,0],color:tone(w,i+20,elm),wear:.4,ends:false})
    }
    for (const s of signs) for (const [i,[lo,hi]] of (near(w)?[[0,.108],[.112,.22]]:[[0,.22]]).entries()) {
      const v=(lo+hi)/2,out=.36
      plank(w,'side.'+s+'.'+i,[x0-.02,F(x0)+.004+v,s*(half(x0)-.004+v*out)],[x1+.42*v-.012,F(x1)+.004+v,s*(half(x1)-.004+v*out)],[hi-lo,.018],{side:[0,1,s*out],color:tone(w,s*3+i+30,elm),wear:.4})
    }
    const cross=(id,x,lean,h,key)=>{
      const k=h/2,c=x+lean*k,span=half(x)+k*.36-.006
      plank(w,id,[c,F(x)+k+.004,-span],[c,F(x)+k+.004,span],[h,.020],{side:[lean,1,0],color:tone(w,key,elm),wear:.4})
    }
    cross('front',x1,.42,.27,40)
    cross('tail',x0+.012,-.10,.13,41)
    if (near(w)) for (const s of signs) for (const x of [-.18,.10]) plank(w,'cleat.'+s+'.'+x,[x,F(x)-.01,s*(half(x)+.013)],[x,F(x)+.215,s*(half(x)+.013+.36*.215)],[.040,.018],{side:[1,0,0],color:tone(w,s+x*10+50,oak)})
  },
  handDray(w,b,m) {
    const [x0,x1]=m.bed,F=m.floor,W=m.width/2,R=m.radius
    w.rig='wheels'
    for (const s of signs) {
      cartWheel(w,'wheel.'+s,[0,R,s*m.track],R,{out:s,spokes:12,nave:.095,tip:.028,key:s*9+20})
      linch(w,'wheel.'+s,[0,R,s*m.track],s,.095)
    }
    w.rig='fixed'
    plank(w,'axle',[0,R,-m.track+.09],[0,R,m.track-.09],[.085,.075],{side:[1,0,0],color:tone(w,3,oak)})
    // The shafts are the side timbers of the bed and curve up to the hands.
    const line=x=>[x,F-.055+.30*smooth(x1-.05,m.grip+.2,x),mix(W-.035,.30,smooth(x1-.2,m.grip,x))]
    for (const s of signs) {
      const f=x=>{const p=line(x);return [p[0],p[1],s*p[2]]}
      plank(w,'sill.'+s,f(x0-.02),f(x1+.02),[.055,.070],{color:tone(w,s+6,oak)})
      w.sweep('shaft.'+s,'wood',tone(w,s+6,oak),path(w.detail(8,4,2),t=>f(mix(x1,m.grip,t))),t=>[mix(.034,.021,t),mix(.027,.021,t)],{n:w.detail(8,5,4),wear:.35})
      plank(w,'block.'+s,[-.13,R+.055,s*(W-.035)],[.13,R+.055,s*(W-.035)],[.055,.06],{color:tone(w,s+9,oak),ends:!far(w)})
    }
    const rung=(id,x,d=0,k=.02)=>{const p=line(x);plank(w,id,[x,p[1]+d,-p[2]-k],[x,p[1]+d,p[2]+k],[.042,.034],{side:[1,0,0],color:tone(w,x*10+11,oak)})}
    rung('bar.grip',m.grip-.24);if (!far(w)) {rung('bar.mid',m.prop);rung('bar.rear',x0+.05);rung('bar.front',x1-.05)}
    // Prop leg pinned under the shafts. Hitched, it swings up below the bed.
    w.rig='prop'
    for (const s of far(w)?[0]:signs) plank(w,'prop.'+s,[m.prop+.01,.012,s*.05],[m.prop,line(m.prop)[1]-.01,s*(s?.24:0)],[.045,.036],{side:[1,0,0],color:tone(w,s+14,oak)})
    if (!far(w)) plank(w,'prop.foot',[m.prop+.01,.022,-.12],[m.prop+.01,.022,.12],[.060,.044],{side:[1,0,0],color:tone(w,17,oak)})
    else plank(w,'prop.foot',[m.prop,0,0],[m.prop,.04,0],[.05,.05],{side:[1,0,0],color:tone(w,17,oak),ends:false})
    w.rig='fixed'
    const n=w.detail(7,3,1)
    for (let i=0;i<n;i++) {const p=mix(x0,x1,i/n)+.002,q=mix(x0,x1,(i+1)/n)-.002;plank(w,'floor.'+i,[(p+q)/2,F-.010,-W],[(p+q)/2,F-.010,W],[q-p,.020],{side:[1,0,0],color:tone(w,i+20,elm),wear:.35})}
    for (const s of signs) {
      const z=y=>s*(W-.012+.10*y)
      if (!far(w)) for (const x of [x0+.10,-.24,.24,x1-.10]) plank(w,'stake.'+s+'.'+x,[x,F-.08,z(-.08)+s*.018],[x,F+.27,z(.27)+s*.018],[.036,.026],{side:[1,0,0],color:tone(w,x*10+s+30,oak)})
      for (const [i,y] of (far(w)?[.15]:[.075,.215]).entries()) plank(w,'rail.'+s+'.'+i,[x0,F+y,z(y)],[x1,F+y,z(y)],[far(w)?.22:.105,.018],{side:[0,1,s*.1],color:tone(w,s*2+i+40,elm)})
    }
    for (const [id,x] of [['head',x1-.012],['tail',x0+.012]]) plank(w,id,[x,F+.095,-W+.02],[x,F+.095,W-.02],[.15,.018],{side:[0,1,0],color:tone(w,x+50,elm)})
    const at=(x,z,y,i)=>()=>sack(w,'sack.'+i,[x,F+y,z],[.20,.125,.145],i)
    const barrel=(x,i)=>()=>cask(w,'cask.'+i,[x,F+.185,0],.18,.50,{axis:'z',tone:tone(w,i+60,oak)})
    cargo(w,b,[barrel(-.51,1),barrel(-.14,2),at(.42,-.17,.125,0),at(.42,.17,.125,1),at(.40,.0,.335,2),()=>cask(w,'cask.3',[-.325,F+.50,0],.18,.50,{axis:'z',tone:tone(w,63,oak)})])
  },
  drayCart(w,b,m) {
    const F=m.floor,[x0,x1]=m.bed,W=m.width/2,[rear,front]=m.axles,[tr,tf]=m.track,[sx,sy]=m.splinter
    for (const [id,x,R,t,n] of [['rear',rear,m.rear,tr,12],['front',front,m.front,tf,10]]) {
      // The wheels are built around their axle, which the rig carries to its place.
      w.rig=id
      for (const s of signs) {
        cartWheel(w,id+'.wheel.'+s,[0,0,s*t],R,{out:s,spokes:n,width:.075,nave:.10,tip:.028,dish:id==='rear'?.03:0,key:s*9+R*100})
        linch(w,id+'.wheel.'+s,[0,0,s*t],s,.10)
      }
      w.rig=id==='front'?'steer':'fixed'
      plank(w,id+'.axle',[x,R,-t+.08],[x,R,t-.08],[.11,.10],{side:[1,0,0],color:tone(w,R*50,oak),ends:false})
    }
    w.rig='fixed'
    // Rear blocks under the sills; the front axle turns on a plate below the bed.
    const low=F-.15
    for (const s of signs) {
      plank(w,'sill.'+s,[x0,F-.09,s*.40],[x1,F-.09,s*.40],[.09,.12],{color:tone(w,s+5,oak)})
      plank(w,'rear.block.'+s,[rear-.20,(m.rear+.05+low)/2,s*.40],[rear+.20,(m.rear+.05+low)/2,s*.40],[.085,low-m.rear-.05+.01],{color:tone(w,s+8,oak)})
      plank(w,'edge.'+s,[x0-.01,F-.035,s*(W+.012)],[x1+.01,F-.035,s*(W+.012)],[.036,.115],{color:tone(w,s+11,oak)})
    }
    plank(w,'bolster',[front,low-.032,-.52],[front,low-.032,.52],[.13,.066],{side:[1,0,0],color:tone(w,14,oak)})
    turned(w,'king','steel',iron,[[.05,m.front+.04],[.05,low-.06]],{at:[front,0,0],n:w.detail(12,7,4)})
    if (!far(w)) turned(w,'plate','steel',iron,[[.05,low-.082],[.21,low-.082],[.21,low-.063],[.05,low-.063]],{at:[front,0,0],n:w.detail(20,10,5)})
    // Pole with its futchells and the splinter bar the swingletrees hook on. They
    // swing with the front axle.
    w.rig='steer'
    const p0=[front-.25,m.front+.075,0],along=x=>[x,mix(p0[1],.90,(x-p0[0])/(m.pole-p0[0]))-.03*sin(PI*(x-p0[0])/(m.pole-p0[0])),0]
    w.sweep('pole','wood',tone(w,17,oak),path(w.detail(10,5,3),t=>along(mix(p0[0],m.pole,t))),t=>mix(.052,.030,t),{n:w.detail(10,6,4),wear:.25})
    if (!far(w)) for (const s of signs) plank(w,'futchell.'+s,[front-.12,m.front+.085,s*.22],[sx-.03,sy-.015,s*.12],[.055,.065],{color:tone(w,s+19,oak)})
    plank(w,'splinter',[sx,sy,-m.spread-.10],[sx,sy,m.spread+.10],[.075,.070],{side:[1,0,0],color:tone(w,22,oak)})
    for (const s of signs) {
      ring(w,'eye.'+s,[sx+.052,sy,s*m.spread],.026,.008,[[1,0,0],[0,1,0]])
      if (!far(w)) plank(w,'strap.'+s,[sx,sy,s*(m.spread-.03)],[sx,sy,s*(m.spread+.03)],[.082,.077],{side:[1,0,0],name:'steel',color:iron})
    }
    if (!far(w)) {
      turned(w,'pole.cap','steel',iron,[[.034,-.10],[.036,.006],[0,.006]],{at:[m.pole,.90,0],axis:'x',n:w.detail(10,6,4)})
      ring(w,'pole.ring',[m.pole-.05,.855,0],.035,.007,[[1,0,0],[0,1,0]])
    }
    w.rig='fixed'
    const n=w.detail(6,3,1)
    for (let i=0;i<n;i++) {
      const c=((i+.5)/n*2-1)*(W-.006)
      plank(w,'floor.'+i,[x0-.012*rnd(w.seed,i),F-.017,c],[x1+.012*rnd(w.seed,i+9),F-.017,c],[2*(W-.006)/n-.006,.034],{color:tone(w,i+30,elm),wear:.4})
    }
    const stakes=near(w)?[-1.80,-.90,0,.90,1.80]:far(w)?[-1.80,1.80]:[-1.80,0,1.80]
    for (const s of signs) {
      const z=y=>s*(W+.010+.09*y)
      for (const x of stakes) {
        plank(w,'stake.'+s+'.'+x,[x,F-.11,z(0)+s*.034],[x,F+.68,z(.68)+s*.034],[.060,.044],{side:[1,0,0],color:tone(w,x*7+s+50,oak),taper:.86})
        if (near(w)) plank(w,'socket.'+s+'.'+x,[x,F-.085,z(0)+s*.036],[x,F-.035,z(0)+s*.036],[.082,.066],{side:[1,0,0],name:'steel',color:iron})
      }
      plank(w,'rave.'+s,[x0+.04,F+.60,z(.60)],[x1-.04,F+.60,z(.60)],[.085,.026],{side:[0,1,s*.09],color:tone(w,s+60,elm)})
      if (!far(w)) plank(w,'rail.'+s,[x0+.04,F+.30,z(.30)],[x1-.04,F+.30,z(.30)],[.070,.024],{side:[0,1,s*.09],color:tone(w,s+63,elm)})
    }
    plank(w,'head',[x1-.03,F+.16,-W+.03],[x1-.03,F+.16,W-.03],[.32,.028],{side:[0,1,0],color:tone(w,66,elm)})
    if (caskLoad(w.seed)) {
      const r=.27,row=i=>()=>cask(w,'cask.'+i,[-1.60+i*.555,F+r+.004,0],r,.86,{axis:'z',tone:tone(w,i+70,oak)})
      const over=i=>()=>cask(w,'cask.top.'+i,[-1.3225+i*.555,F+r+.470,0],r,.86,{axis:'z',tone:tone(w,i+80,oak)})
      cargo(w,b,[0,1,2,3,4,5].map(row).concat([1,2,3].map(over)))
    } else {
      const lay=(x,y,z,i)=>sack(w,'sack.'+i,[x,F+y,z],[.31,.15,.25],i)
      const row=(x,y,k)=>()=>{if (far(w)) sack(w,'sacks.'+k,[x,F+y,0],[.31,.15,.53],k);else for (const s of signs) lay(x,y,s*.27,k*2+(s>0))}
      cargo(w,b,[...path(5,(t,i)=>row(-1.58+i*.61,.15,i)),...path(4,(t,i)=>row(-1.27+i*.61,.40,i+6)),row(-.66,.65,11),row(-.05,.65,12)])
    }
  },
  draughtHarness(w,b,m) {
    w.floor=-Infinity
    const h=harnessOf(m),{body,tug,loop,bar}=h,{collar,girth,hip,seat}=body,skin=.010
    const c=k=>tone(w,k,leather),up=[...collar.up,0],fore=[up[1],-up[0],0]
    const N=w.detail(32,18,10),full=(r,d,n=N)=>path(n,t=>ringAt(r,signed(t*TAU),d))
    // Stuffed collar with a firmer rim in front, thickest where the load comes on.
    const fat=t=>{const a=abs(signed(t*TAU));return .036+.020*smooth(.5,2.2,a)-.010*smooth(2.4,3.1,a)}
    const facing=(r,a,d)=>ringAt(r,a,d)
    w.sweep('collar',hide,c(3),path(N,t=>facing(collar,signed(t*TAU),fat(t)+.006)),t=>[fat(t),fat(t)*1.15],{closed:true,normal:up,n:w.detail(12,7,4),wear:.2,
      light:(t,u)=>.92+.10*cos(u*TAU)})
    w.sweep('collar.rim',hide,c(4),path(N,t=>add(facing(collar,signed(t*TAU),fat(t)*1.45+.010),mul(fore,.042))),t=>fat(t)*.42,{closed:true,normal:up,n:w.detail(7,4,3)})
    // Hames follow the groove behind the rim and stand proud at the top.
    const wood=tone(w,6,[0x6d4a2e,0x7b5534])
    for (const s of signs) {
      const run=path(w.detail(12,7,4),t=>{
        const a=mix(.10,2.86,t),d=2*fat(a/TAU)+.012,p=facing(collar,s*a,d)
        const horn=.10*(1-smooth(0,.16,t))
        return add(p,add(mul(up,horn),mul(fore,-.004)))
      })
      w.sweep('hame.'+s,'wood',wood,run,t=>[.015+.006*sin(PI*t),.013+.008*sin(PI*t)],{normal:up,n:w.detail(7,5,3),wear:.4})
      if (far(w)) turned(w,'hame.knob.'+s,'brass',brass,[[0,-.021],[.02,0],[0,.021]],{at:run[0],n:4})
      else b.ball('hame.knob.'+s,'brass',run[0],.021,{color:brass})
      // Tug from the hame back to the loop under the pad.
      const pull=facing(collar,s*2.28,2*fat(2.28/TAU)+.02),T=[tug[0]-.05,tug[1]-.004,s*tug[2]]
      if (!far(w)) turned(w,'hame.plate.'+s,'steel',iron,[[0,-.012],[.030,-.012],[.024,.012],[0,.014]],{at:pull,axis:'z',n:w.detail(10,6,4)})
      strap(w,'tug.'+s,[pull,T,...path(w.detail(4,2,1),t=>[mix(tug[0]-.12,loop[0],t),mix(tug[1]-.014,loop[1],t),s*loop[2]])],.044,.012,{normal:[0,0,s],color:c(8)})
    }
    if (!far(w)) for (const [id,a] of [['top',.17],['base',2.82]]) strap(w,'hame.strap.'+id,path(w.detail(8,4,2),t=>{
      const k=id==='top'?mix(-a,a,t):mix(-a,-TAU+a,t)
      return add(facing(collar,signed(k+TAU),2*fat(abs(signed(k+TAU))/TAU)+.014),mul(up,id==='top'?.045:0))
    }),.024,.007,{normal:id==='top'?up:mul(up,-1),color:c(9)})
    // Pad over the back, girth below, and loops that carry the traces.
    const A=1.72,arc=(r,a0,a1,d,n)=>path(n,t=>ringAt(r,mix(a0,a1,t),d))
    strap(w,'pad',arc(girth,-A,A,skin+.012,w.detail(22,12,7)),.125,.028,{normal:[0,1,0].map((v,i)=>i===1?cos(A):i===2?-sin(A):0),color:c(12),n:w.detail(10,6,4)})
    if (!far(w)) strap(w,'pad.strap',arc(girth,-A-.08,A+.08,skin+.032,w.detail(22,12,7)),.045,.008,{normal:[0,cos(A+.08),-sin(A+.08)],color:c(13)})
    strap(w,'girth',arc(girth,A-.06,TAU-A+.06,skin+w.detail(0,.003,.010),w.detail(18,10,6)),.075,.009,{normal:[0,cos(A),sin(A)],color:c(14)})
    for (const s of signs) {
      if (!far(w)) strap(w,'loop.'+s,[ringAt(girth,s*1.45,skin+.034),[loop[0],loop[1]+.05,s*(loop[2]+.010)],[loop[0],loop[1]-.035,s*(loop[2]+.010)]],.040,.007,{normal:[0,0,s],color:c(15)})
      ring(w,'loop.ring.'+s,[loop[0],loop[1],s*loop[2]],.030,.006,[[1,0,0],[0,1,0]],{name:'brass',color:brass})
    }
    // Breeching round the quarters, held up by a hip strap and the back strap.
    const sy=seat.at[1],round=a=>{const p=ringAt({at:[0,0],up:[-1,0],ring:seat.ring},a,skin+w.detail(.008,.012,.022));return [seat.at[0]+p[0],sy,p[2]]}
    const flank=ringAt(hip,PI/2+.16,skin+.008)
    const half=path(w.detail(9,6,5),t=>round(mix(0,1.42,t))),side=s=>[[flank[0]+.02,sy,s*flank[2]],[mix(hip.at[0],loop[0],.55),mix(sy,loop[1],.5),s*(mix(flank[2],loop[2],.6))],[loop[0]-.03,loop[1]+.035,s*(loop[2]-.012)]]
    const seatRun=[...side(-1).reverse(),...half.slice().reverse().map(([x,y,z])=>[x,y,-z]),...half.slice(1),...side(1)]
    strap(w,'breeching',seatRun,.070,.012,{normal:[0,0,-1],color:c(17)})
    strap(w,'hip',arc(hip,-1.66,1.66,skin+w.detail(.004,.008,.012),w.detail(20,12,8)),.034,.008,{normal:[0,cos(1.66),-sin(1.66)],color:c(18)})
    const top=(x,d)=>[x,spineAt(body,x)+d,0]
    strap(w,'back.strap',path(w.detail(12,6,3),t=>top(mix(hip.at[0]-.01,.43,t),t>.60&&t<.75?.046:.010)),.036,.008,{normal:[0,1,0],color:c(19)})
    // Traces and swingletree turn as one about the loops.
    w.rig='traces'
    const L=m.trace
    for (const s of signs) {
      strap(w,'trace.'+s,[[-.012,0,s*loop[2]],[-L*.5,0,s*mix(loop[2],bar,.5)],[-L*.80,0,s*mix(loop[2],bar,.80)]],.044,.012,{normal:[0,0,s],color:c(8)})
      const from=[-L*.795,0,s*mix(loop[2],bar,.795)],to=[-L+.02,0,s*bar],links=w.detail(9,5,1)
      if (far(w)) w.sweep('chain.'+s,'steel',iron,[from,to],.008,{n:3,cap:false})
      else for (let i=0;i<links;i++) {
        const p=mix(0,1,i/links),q=(i+1.28)/links,d=[to[0]-from[0],0,to[2]-from[2]],mid=add(from,mul(d,(p+q)/2)),l=(q-p)*L*.195/2,flat=i%2
        w.sweep('link.'+s+'.'+i,'steel',iron,path(w.detail(8,4,4),t=>add(mid,[l*cos(t*TAU),flat?.013*sin(t*TAU):0,flat?0:.013*sin(t*TAU)])),.0042,{n:w.detail(4,3,3),closed:true})
      }
    }
    const R=m.rest,Z=bar+.045
    if (far(w)) plank(w,'swingletree',[-L,0,-Z],[-L,0,Z],[.045,.045],{side:[1,0,0],color:tone(w,30,oak)})
    else turned(w,'swingletree','wood',tone(w,30,oak),[[0,-Z],[.018,-Z],[.022,-Z+.05],[.030,0],[.022,Z-.05],[.018,Z],[0,Z]],{at:[-L,0,0],axis:'z',crisp:false,n:w.detail(12,8,4),wear:.3})
    turned(w,'swingletree.band','steel',iron,[[.026,-.028],[R,-.024],[R,.024],[.026,.028]],{at:[-L,0,0],axis:'z',n:w.detail(24,18,14)})
    if (!far(w)) for (const s of signs) turned(w,'swingletree.hook.'+s,'steel',iron,[[.018,-.012],[.027,-.010],[.027,.010],[.018,.012]],{at:[-L,0,s*bar],axis:'z',n:w.detail(12,7,4)})
    ring(w,'swingletree.eye',[-L-.042,.018,0],.022,.007,[[1,0,0],[0,0,1]],{keep:true})
    w.rig='fixed'
  },
}
const signed=a=>{const k=((a+PI)%TAU+TAU)%TAU-PI;return k}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
