import { BufferGeometry, Float32BufferAttribute, CatmullRomCurve3, Vector3 } from 'three'
import { X, add, sub, mul, unit, sample, clamp, cross, dot } from '../math.js'
import { signs, bend, paintOf, profileGrid, circle } from '../geometry.js'

import { rim,cargoLevel } from './tray.js'
const tau=Math.PI*2
const iron=0x5c5142, ochre=0xc59133, edge=0x978266
// Tubular rail from the grip to the guard. Index 6 is replaced by the axle.
const RAIL=[[.265,.543,-.713],[.264,.536,-.676],[.218,.341,-.401],[.189,.296,-.274],
  [.151,.296,.203],[.108,.24,.425],[.088,.19,.56],[.082,.181,.702]]
const TUBE=.0175, SADDLE=.327
function stationsFor(near) {
  return near?[.058,.092,.17,.285,.4,.515,.63,.745,.86,.956,.988,1]:[.058,.45,.91,1]
}
// Rail centre at a given Z, read from the same centripetal spline as the tube.
// Between the legs and the fork the run dips and rises by a few millimetres.
let spline
function railAt(z) {
  spline??=new CatmullRomCurve3(RAIL.map(p=>new Vector3(...p)),false,'centripetal')
  let lo=0,hi=1
  for (let i=0;i<40;i++) {const m=(lo+hi)/2;if (spline.getPoint(m).z<z) lo=m;else hi=m}
  const c=spline.getPoint(lo),d=spline.getTangent(lo)
  return {x:c.x,y:c.y,z,yaw:Math.atan2(d.x,d.z),tangent:[d.x,d.y,d.z]}
}
// The two cross-bearers. Each packing is cut to its own rail height. The clamp
// strap is centred on the tube and has a fastener on either side of it.
let joints
function bearers() {
  return joints??=[-.181,.181].map(z=>{
    const c=railAt(z),top=c.y+TUBE
    return {...c,top,bed:top-.0025,ear:top-.004,inner:c.x-.0305,outer:c.x+.0305}
  })
}
// Height of the inner floor. It is level to 86 % of the base outline and
// rises two millimetres into the pressed fillet.
function floorAt(x,z) {
  const base=rim(Math.atan2(x,z-.006),0)
  return .336+.002*clamp((Math.hypot(x,z-.006)/Math.hypot(base[0],base[2]-.006)-.86)/.096)
}
function bowl(b,paint) {
  const n=b.detail(88,44,20)
  const row=fn=>Array.from({length:n},(_,i)=>fn(i*tau/n))
  const floor=(y,k)=>row(a=>{const [x,,z]=rim(a,0);return [x*k,y,.006+(z-.006)*k]})
  const stations=stationsFor(b.near)
  const shell=[floor(.332,0),floor(.332,.86),floor(.334,.964),floor(.334,.964),
    ...stations.map(t=>row(a=>rim(a,t))),
    ...stations.slice().reverse().map(t=>row(a=>rim(a,t,.0022))),
    floor(.338,.956),floor(.338,.956),floor(.336,.86),floor(.336,0)]
  // Develop both sides against one fixed mid-height circumference. Using the
  // changing length of each station as U shears paint into diagonal streaks.
  const sheet=profileGrid(shell)
  const {uv,position,normal}=sheet.attributes
  const mid=row(a=>rim(a,.53))
  const s=[0]
  for (let i=1;i<=n;i++) s.push(s[i-1]+Math.hypot(...sub(mid[i%n],mid[i-1])))
  const total=s.at(-1), repeats=Math.round(total/.49)
  for (let j=0;j<shell.length;j++) for (let k=0;k<=n;k++) {
    const index=j*(n+1)+k,inside=j>=shell.length/2
    const station=(inside?shell.length-1-j:j)-4
    if (station>=0) {
      const t=stations[station], a=tau*k/n
      uv.setXY(index,s[k]/total*repeats,t*.745+(inside?.275:0))
      if (station>0) {
        const du=sub(rim(a+.0001,t),rim(a-.0001,t))
        const dv=sub(rim(a,t+.0001),rim(a,t-.0001))
        const outward=unit(cross(unit(du),unit(dv)))
        normal.setXYZ(index,...mul(outward,inside?-1:1))
      }
    } else if (station===-1) {
      uv.setXY(index,s[k]/total*repeats,inside?.275:0)
    } else {
      uv.setXY(index,position.getX(index)*2,position.getZ(index)*2)
      normal.setXYZ(index,0,inside?1:-1,0)
    }
  }
  // Inner faces (ny > 0) are scoured by soil, stones and the shovel: the floor
  // most toward the nose it is tipped over, the lower front wall and the hem.
  // Outside, the bearers rub the underside and wheel spray dirties the front.
  b.add('tray.sheet','paint',sheet,{color:paint,
    wear:(x,y,z,ny)=>ny>.05
      ?clamp((.394-y)*11)*(.62+.38*clamp((z+.1)*2.6))+.5*clamp((z-.33)*9)*clamp((.57-y)*7)+clamp((y-.6)*10)
      :.45*clamp((.36-y)*22)+clamp((y-.6)*10),
    dirt:(x,y,z,ny)=>ny>.05?clamp((.41-y)*7)+.3*clamp((.36-y)*30)
      :clamp((.477-y)*5)*(.55+.45*clamp((z-.15)*3)),
    shade:(x,y)=>.85+.17*clamp((y-.335)*6)})
  const lip=row(a=>rim(a,1))
  b.tube('tray.hem','paint',lip,.008,{color:paint,closed:true,wear:.82,steps:n,sides:b.detail(10,6,4)})
  if (!b.far) {
    b.tube('tray.fold','steel',row(a=>add(rim(a,.985,-.002),[0,-.003,0])),.0024,
      {color:edge,closed:true,steps:n,sides:5})
    // Carriage-bolt heads sit over the inner bolt of each bearer clamp.
    if (b.plan.style.construction==='riveted') for (const s of signs) for (const [f,J] of bearers().entries()) {
      const x=s*J.inner
      b.ball('tray.rivet.'+s+'.'+(f?1:-1),'zinc',[x,floorAt(x,J.z)+.0002,J.z],[.009,.0038,.009],
        {color:0x9a9581,wear:.7})
    }
  }
  if (b.near) marks(b,n)
}

// Facet-true point and normal on the near skin. Marks are laid on the very
// triangles that are drawn, so they neither float off a corner nor sink into it.
function skin(n,inside) {
  const stations=stationsFor(true),inset=inside?.0022:0,step=tau/n
  const lerp=(p,q,u)=>add(p,mul(sub(q,p),u))
  return (a,t)=>{
    a=(a%tau+tau)%tau
    t=clamp(t,stations[0],1)
    const k=Math.min(n-1,Math.floor(a/step)),u=a/step-k
    const i=Math.max(1,stations.findIndex(s=>s>=t))
    const t0=stations[i-1],t1=stations[i],v=(t-t0)/(t1-t0)
    const P00=rim(k*step,t0,inset),P10=rim((k+1)*step,t0,inset)
    const P01=rim(k*step,t1,inset),P11=rim((k+1)*step,t1,inset)
    let p,ea,et
    // profileGrid splits each quad along the diagonal opposite its first vertex.
    if (!inside) {
      if (u+v<=1) {p=add(lerp(P00,P10,u),mul(sub(P01,P00),v));ea=sub(P10,P00);et=sub(P01,P00)}
      else {p=add(lerp(P11,P01,1-u),mul(sub(P10,P11),1-v));ea=sub(P11,P01);et=sub(P11,P10)}
    } else if (v>=u) {p=add(lerp(P00,P01,v),mul(sub(P11,P01),u));ea=sub(P11,P01);et=sub(P01,P00)}
    else {p=add(lerp(P00,P10,u),mul(sub(P11,P10),v));ea=sub(P10,P00);et=sub(P11,P10)}
    return {p,normal:mul(unit(cross(ea,et)),inside?-1:1)}
  }
}
// Metric offsets (along the circumference, up the wall) to die coordinates.
function metric(a,t,inset) {
  const pa=mul(sub(rim(a+1e-4,t,inset),rim(a-1e-4,t,inset)),5e3)
  const pt=mul(sub(rim(a,t+1e-4,inset),rim(a,t-1e-4,inset)),5e3)
  const eu=unit(pa),ev=cross(unit(cross(pa,pt)),eu)
  const m00=dot(pa,eu),m01=dot(pt,eu),m10=dot(pa,ev),m11=dot(pt,ev),det=m00*m11-m01*m10
  return (x,y)=>[(m11*x-m01*y)/det,(m00*y-m10*x)/det]
}

// Use marks follow the work: knocks at the nose, the shoulders and the hem
// outside; scours along the dumping line on the floor and the inner nose;
// shovel nicks at the rear and side rims. Shapes are in metres, so nothing
// stretches around the corners. Each mark has one shade and a fixed lift.
function marks(b,n) {
  const {seed,style:{wear:age}}=b.plan
  if (!age) return
  const rand=(c,i,k)=>sample(seed,'tray-mark',c,i,k)
  const layer=()=>({p:[],n:[],i:[],s:[]})
  const layers={'tray.paint-loss':layer(),'tray.rust':layer(),'tray.scour':layer()}
  const outer=skin(n,false),inner=skin(n,true)
  function emit(id,at,normal,ring,flip,shade) {
    const L=layers[id],first=L.p.length/3
    L.p.push(...at);L.n.push(...normal);L.s.push(shade)
    for (const [p,q] of ring) {L.p.push(...p);L.n.push(...q);L.s.push(shade)}
    // A long curved scratch is a strip. A fan from the centre can
    // cross the edge of the bend. Paint chips have a radial outline.
    if (ring.length===6) {
      for (const [a,b,c] of [[1,2,6],[2,3,6],[3,5,6],[3,4,5]]) {
        L.i.push(first+a,first+(flip?c:b),first+(flip?b:c))
      }
      return
    }
    for (let j=0;j<ring.length;j++) {
      const a=first+1+j,c=first+1+(j+1)%ring.length
      if (flip) L.i.push(first,c,a)
      else L.i.push(first,a,c)
    }
  }
  function wall(id,inside,a,t,shape,lift,shade) {
    const at=inside?inner:outer,to=metric(a,t,inside?.0022:0),c=at(a,t)
    const ring=shape.map(([x,y])=>{
      const [da,dt]=to(x,y),q=at(a+da,t+dt)
      return [add(q.p,mul(q.normal,lift)),q.normal]
    })
    emit(id,add(c.p,mul(c.normal,lift)),c.normal,ring,inside,shade)
  }
  function floor(id,x,z,shape,angle,lift,shade) {
    const c=Math.cos(angle),s=Math.sin(angle),y=.336+lift
    emit(id,[x,y,z],[0,1,0],shape.map(([u,v])=>[[x+u*c-v*s,y,z+u*s+v*c],[0,1,0]]),true,shade)
  }
  const chip=(c,i,r)=>Array.from({length:7},(_,j)=>{
    const w=tau*j/7,f=.55+.6*rand(c,i,j+8)
    return [Math.cos(w)*r*f*1.25,Math.sin(w)*r*f*.85]
  })
  const turn=(shape,angle)=>shape.map(([u,v])=>[u*Math.cos(angle)-v*Math.sin(angle),u*Math.sin(angle)+v*Math.cos(angle)])
  const scour=(l,w,bow)=>[[-l/2,0],[-l/6,-w/2],[l/6,-w*.4],[l/2,0],[l/6,w*.35],[-l/6,w/2]]
    .map(([u,v])=>[u,v+bow*(1-(2*u/l)**2)])
  const shade=(c,i)=>.78+.34*rand(c,i,0)
  // Exterior knocks: hem band at the nose, the lower shoulders and the flanks.
  // Larger chips expose a rusted core inside a ring of red-oxide primer.
  const zones=[[220*.55,i=>(rand(0,i,1)<.7?(rand(0,i,2)-.5)*2.4:rand(0,i,2)*tau),i=>.925+.035*rand(0,i,3)],
    [220*.3,i=>(rand(1,i,2)-.5)*3.4,i=>.07+.2*rand(1,i,3)**2],
    [220*.15,i=>rand(2,i,2)*tau,i=>.3+.55*rand(2,i,3)]]
  zones.forEach(([count,angle,height],c)=>{
    for (let i=0;i<Math.round(count*age);i++) {
      const a=angle(i),t=height(i),r=.0016+.0052*rand(c,i,4)**3,lift=.0012+.00002*(i%12)
      const shape=turn(chip(c,i,r),(rand(c,i,5)-.5)*.8)
      wall('tray.paint-loss',false,a,t,shape,lift,shade(c,i))
      if (r>.0034) wall('tray.rust',false,a,t,shape.map(([x,y])=>[x*.45,y*.45]),lift+.0003,shade(c+3,i))
    }
  })
  // Floor scours run with the load toward the nose. Older ones have rusted.
  for (let i=0;i<Math.round(86*age);i++) {
    const x=(rand(6,i,1)-.5)*.3,z=-.21+.45*rand(6,i,2)**.7
    const l=.02+.09*rand(6,i,3),w=.0012+.0026*rand(6,i,4),angle=Math.PI/2+(rand(6,i,7)-.5)*.35
    const dx=Math.cos(angle)*l/2,dz=Math.sin(angle)*l/2
    // Both ends stay on the level floor, short of the rising fillet.
    if (floorAt(x+dx,z+dz)>.336||floorAt(x-dx,z-dz)>.336) continue
    floor(rand(6,i,5)<.55*age?'tray.rust':'tray.scour',x,z,scour(l,w,(rand(6,i,6)-.5)*.004),
      angle,.0005+.00002*(i%12),shade(6,i))
  }
  // Tipping drags soil up the inner nose; the scours follow the wall slope.
  for (let i=0;i<Math.round(36*age);i++) {
    const shape=turn(scour(.015+.045*rand(7,i,3),.0012+.002*rand(7,i,4),(rand(7,i,6)-.5)*.003),
      Math.PI/2+(rand(7,i,7)-.5)*.3)
    wall('tray.scour',true,(rand(7,i,1)-.5)*1.1,.08+.55*rand(7,i,2),shape,.0006+.00002*(i%12),shade(7,i))
  }
  // Shovel strikes at the inner rim on the sides and the tail.
  for (let i=0;i<Math.round(46*age);i++) {
    const a=(rand(8,i,1)<.5?1:-1)*(1.1+1.9*rand(8,i,2)),t=.9+.072*rand(8,i,3)
    const r=.0012+.0034*rand(8,i,4)**2,lift=.0006+.00002*(i%12)
    const shape=turn(chip(8,i,r),Math.PI/2+(rand(8,i,5)-.5)*.6)
    wall('tray.paint-loss',true,a,t,shape,lift,shade(8,i))
    if (r>.0024) wall('tray.scour',true,a,t,shape.map(([x,y])=>[x*.5,y*.5]),lift+.0003,shade(9,i))
  }
  const colors={'tray.paint-loss':0x8a5a3c,'tray.rust':0x5a3b27,'tray.scour':0x8d897c}
  for (const [id,L] of Object.entries(layers)) {
    if (!L.i.length) continue
    const g=new BufferGeometry()
    g.setAttribute('position',new Float32BufferAttribute(L.p,3))
    g.setAttribute('normal',new Float32BufferAttribute(L.n,3))
    g.setIndex(L.i)
    // The builder visits vertices in order, so each mark keeps a single shade.
    let q=0
    b.add(id,id==='tray.scour'?'steel':'rubber',g,{color:colors[id],shade:()=>L.s[q++]})
  }
}
// Clamp strap: its flat ears bear on the packing and the band wraps under the
// tube, so the rail is gripped from below instead of hanging on one bolt.
function yoke(J,s) {
  const cx=s*J.x,R=TUBE+.0015,y=J.ear,w=.015
  const path=[[cx-.043,y],[cx-.021,y],[cx-R,y-.002],[cx-R,J.y],
    ...Array.from({length:7},(_,k)=>{const a=Math.PI*(k+1)/8;return [cx-R*Math.cos(a),J.y-R*Math.sin(a)]}),
    [cx+R,J.y],[cx+R,y-.002],[cx+.021,y],[cx+.043,y]]
  const rows=path.map((q,i)=>{
    const [dx,dy]=unit([...sub(path[Math.min(path.length-1,i+1)],path[Math.max(0,i-1)]),0])
    return [[-.0015,-w],[.0015,-w],[.0015,w],[-.0015,w]].map(([h,z])=>[q[0]-dy*h,q[1]+dx*h,J.z+z])
  })
  const cap=q=>Array(4).fill([q[0],q[1],J.z])
  return profileGrid([cap(path[0]),...rows,cap(path.at(-1))])
}

function chassis(b,m,paint) {
  const enamel={color:ochre,wear:(x,y,z)=>.23+.46*clamp((-z-.41)*6),dirt:(x,y)=>clamp((.14-y)*6)}
  const ax=m.axle,seed=b.plan.seed,riveted=b.plan.style.construction==='riveted'
  // Nuts are tightened one at a time. A hexagon repeats every 60 degrees.
  const spin=(...k)=>sample(seed,'spin',...k)*Math.PI/3
  const hex={n:6,color:0x8a7f6a,wear:.5}
  for (const s of signs) {
    const p=(x,y,z)=>[x*s,y,z],grip=p(...m.grip),foot=p(...m.feet)
    const rail=RAIL.map(([x,y,z],i)=>i===6?p(x,ax[1],ax[2]):p(x,y,z))
    b.tube('frame.rail.'+s,'paint',rail,TUBE,{...enamel,steps:b.detail(50,27,17)})
    const axis=unit(sub(grip,rail[1]))
    const gripColor=b.plan.style.repaired&&s>0?0x876441:0x302e28
    const sleeve=b.plan.style.repaired&&s>0?'wood':'rubber'
    b.lathe('frame.grip.'+s,sleeve,[[.016,-.079],[.022,-.079],[.024,-.075],[.024,-.068],
      [.021,-.064],[.021,.061],[.024,.066],[.024,.074],[.022,.079],[0,.079]],
      {at:grip,axis,color:gripColor,n:b.detail(24,12,8),wear:.51})
    // Palm and finger pressure flatten the middle ribs first.
    if (b.near) for (let i=-5;i<=5;i++) {
      b.ring('grip.rib.'+s+'.'+i,sleeve,add(grip,mul(axis,i*.011)),.0209,.00075,
        {color:gripColor,axis,n:20,sides:4,wear:.3+.5*clamp(1-Math.abs(i+1)/4)})
    }
    const leg=bend([p(.205,.325,-.37),p(.231,.015,-.399),p(.219,.015,-.258),p(.165,.295,.042)],.083)
    b.tube('frame.skid.'+s,'paint',leg,.013,{...enamel,steps:b.detail(52,30,18)})
    b.box('frame.sole.'+s,'steel',add(foot,[0,.004,0]),[.034,.008,.083],{color:iron,radius:.003,wear:.77})
    const bearing=rim(.56*s,.645)
    const normal=unit([s*.092,-.661,.75])
    const anchor=add(bearing,mul(normal,.016))
    // The front stay is flattened at its foot and shares the upper fork bolt.
    const low=p(.1125,.246,.4945),lean=Math.atan2(anchor[2]-low[2],anchor[1]-low[1])
    b.rod('frame.prop.'+s,'paint',low,anchor,.0114,enamel)
    b.box('frame.prop-tab.'+s,'paint',p(.1065,.226,.4963),[.003,.036,.026],{...enamel,rot:[lean,0,0],radius:.001})
    b.rod('frame.gusset.'+s,'steel',add(bearing,mul(normal,.0005)),anchor,.021,{color:iron,end:.014})
    if (riveted) {
      b.rod('frame.boss.'+s,'steel',anchor,add(anchor,mul(normal,.007)),.012,{color:edge,n:6})
      b.ball('tray.front-rivet.'+s,'zinc',add(bearing,mul(normal,-.0017)),[.009,.006,.009],{color:edge,n:10})
    } else {
      b.ring('gusset.weld.'+s,'steel',add(bearing,mul(normal,.001)),.021,.0029,{axis:normal,color:iron})
    }
    b.rod('frame.socket.'+s,'steel',p(.063,.19,.56),p(.108,.19,.56),.028,{color:iron})
    b.rod('frame.nut.'+s,'zinc',p(.113,.19,.56),p(.124,.19,.56),.015,
      {n:6,color:0x918777,dirt:.24,rot:[spin('axle',s),0,0]})
    if (!b.far) {
      // The drop-out is steel plate. Its two fixings reach the tubular rail,
      // and the unthreaded shoulder passes through a clearance hole.
      const lug=[[-.049,-.004],[-.046,-.024],[-.022,-.032],[.019,-.032],[.039,-.013],
        [.086,.024],[.079,.054],[.053,.052],[-.032,.023]]
      b.plate('fork.plate.'+s,'paint',lug,.006,{at:p(.102,.19,.56),rot:[0,Math.PI/2,0],
        holes:[circle(.012,16)],bevel:.0012,color:ochre,wear:.53})
      // Each fixing: hex head inside the rail, washer and nut outside. The upper
      // one also clamps the stay foot, so its washer sits further out.
      for (const [j,[y,z]] of [[.218,.497],[.188,.594]].entries()) {
        const head=railAt(z).x-TUBE,out=j?.1069:.1099
        b.rod('fork.bolt.'+s+'.'+j,'zinc',p(head-.001,y,z),p(out+.0095,y,z),.0042,{n:8,color:0x958366,wear:.68})
        b.rod('fork.head.'+s+'.'+j,'zinc',p(head-.0055,y,z),p(head+.0005,y,z),.0072,{...hex,rot:[spin('fork',s,j),0,0]})
        b.ring('fork.washer.'+s+'.'+j,'steel',p(out,y,z),.0076,.0019,{axis:X,n:12,sides:4,color:iron})
        b.rod('fork.nut.'+s+'.'+j,'zinc',p(out+.0019,y,z),p(out+.0079,y,z),.0072,{...hex,rot:[spin('fork',s,j,1),0,0]})
      }
      b.rod('fork.thrust.'+s,'steel',p(.108,.19,.56),p(.113,.19,.56),.019,{n:18,color:edge})
      b.rod('fork.bush.'+s,'zinc',p(.058,.19,.56),p(.064,.19,.56),.021,{n:18,color:0x817864})
      // Rear leg bolt: round shank across the rail, head outboard, nut inboard.
      const back=railAt(-.373),half=Math.sqrt(TUBE**2-(back.y-.321)**2)
      b.rod('leg.clamp.'+s,'steel',p(back.x-half-.0075,.321,-.373),p(back.x+half+.004,.321,-.373),.0048,{n:8,color:iron})
      b.rod('leg.head.'+s,'zinc',p(back.x+half,.321,-.373),p(back.x+half+.006,.321,-.373),.0085,{...hex,rot:[spin('leg',s),0,0]})
      b.rod('leg.nut.'+s,'zinc',p(back.x-half-.006,.321,-.373),p(back.x-half,.321,-.373),.0085,{...hex,rot:[spin('leg',s,1),0,0]})
      const rest=p(.207,.321,-.373)
      b.ring('leg.seam.'+s,'paint',rest,.0133,.002,{axis:[.18,.68,-.712],n:12,sides:5,...enamel})
      // The leg's front end is let into the rail, brazed round where it
      // emerges and pinned across the tube.
      const fr=railAt(.042),into=leg.at(-1),dir=unit(sub(into,leg.at(-2)))
      const ex=into[0]-s*fr.x,ey=into[1]-fr.y,A=dir[0]**2+dir[1]**2,B=-(ex*dir[0]+ey*dir[1])
      const lam=(-B+Math.sqrt(B*B-A*(ex*ex+ey*ey-TUBE**2)))/A
      b.ring('leg.braze.'+s,'paint',sub(into,mul(dir,lam)),.0142,.0018,{axis:dir,n:14,sides:4,...enamel})
      const pin=fr.y-.004,w=Math.sqrt(TUBE**2-.004**2)
      b.rod('leg.pin.'+s,'steel',p(fr.x-w-.0075,pin,.04),p(fr.x+w+.003,pin,.04),.0042,{n:8,color:iron})
      b.rod('leg.pin-head.'+s,'zinc',p(fr.x+w,pin,.04),p(fr.x+w+.0055,pin,.04),.0075,{...hex,rot:[spin('pin',s),0,0]})
      b.rod('leg.pin-nut.'+s,'zinc',p(fr.x-w-.0055,pin,.04),p(fr.x-w,pin,.04),.0075,{...hex,rot:[spin('pin',s,1),0,0]})
      // The leg brace runs from a clip on the rear upright to a flattened tab
      // held under the rear clamp by the outer screw.
      const [J]=bearers(),yu=J.ear-.0015
      const top=p(.205,.325,-.37),toe=p(.231,.015,-.399)
      // The brace passes through a slot in the tab and stops in the packing.
      const lower=add(top,mul(sub(toe,top),(.325-.112)/.31)),upper=[s*J.outer,yu+.0031,J.z-.026]
      const brace=unit(sub(upper,lower))
      b.rod('frame.cross-tie.'+s,'paint',add(lower,mul(brace,.0165)),upper,.008,enamel)
      b.box('frame.tie-tab.'+s,'paint',[s*(J.outer+.0035),yu-.00125,J.z-.0155],[.023,.0025,.053],{...enamel,radius:.001})
      b.ring('frame.tie-clip.'+s,'steel',lower,.0146,.0016,{axis:unit(sub(top,toe)),n:16,sides:4,color:iron,dirt:.4})
      b.ball('frame.tie-rivet.'+s,'zinc',add(lower,mul(brace,.0162)),.0045,{n:8,color:0x8a7f6a})
      // Stack at each bearer, top down: tray floor, saddle web, packing (wood,
      // or a welded steel spacer), rail, clamp strap, washers and nuts. The
      // inner carriage bolt passes the floor; the outer screw holds the strap.
      for (const [j,J] of bearers().entries()) {
        const cx=s*J.x,yu=J.ear-.0015,drop=j?0:.0025,bx=s*J.inner,ox=s*J.outer
        b.add('tray.yoke.'+s+'.'+j,'steel',yoke(J,s),{color:0x736552,dirt:.64,wear:.3})
        b.rod('tray.bolt.'+s+'.'+j,'steel',[bx,riveted?floorAt(bx,J.z):SADDLE-.004,J.z],[bx,yu-.0125,J.z],.0048,{color:iron,n:8})
        b.ring('tray.washer.'+s+'.'+j,'zinc',[bx,yu-.0008,J.z],.0085,.0008,{n:12,sides:4,color:0xa8a28f})
        b.rod('tray.lock.'+s+'.'+j,'steel',[bx,yu-.0016,J.z],[bx,yu-.0096,J.z],.0082,
          {n:6,color:0x827259,wear:.6,rot:[0,spin('lock',s,j),0]})
        b.ring('tray.lag-washer.'+s+'.'+j,'zinc',[ox,yu-drop-.0008,J.z],.0085,.0008,{n:12,sides:4,color:0xa8a28f})
        b.rod('tray.lag.'+s+'.'+j,'steel',[ox,yu-drop-.0016,J.z],[ox,yu-drop-.0071,J.z],.0082,
          {n:6,color:0x827259,wear:.6,rot:[0,spin('lag',s,j),0]})
        const mid=(SADDLE+J.bed)/2,h=SADDLE-J.bed
        if (riveted) {
          b.box('tray.bearing.'+s+'.'+j,'wood',[cx,mid,J.z],[.088,h,.12],
            {color:0x81613e,dirt:.5,wear:.3,radius:.0025,rot:[0,s*J.yaw,0]})
        } else {
          b.box('tray.channel.'+s+'.'+j,'steel',[cx,mid,J.z],[.074,h,.078],{color:0x756f5b,radius:.0015,rot:[0,s*J.yaw,0]})
          const lo=Math.abs(cx)-.035,hi=Math.min(Math.abs(cx)+.035,.197)
          for (const e of signs) b.rod('tray.weld.'+s+'.'+j+'.'+e,'steel',[s*lo,SADDLE+.0012,J.z+e*.0202],
            [s*hi,SADDLE+.0012,J.z+e*.0202],.0022,{color:0x6a5950,n:6})
        }
      }
    }
  }
  b.tube('frame.guard','paint',[[-.082,.181,.696],[-.074,.179,.769],[-.05,.179,.789],[0,.179,.794],
    [.05,.179,.789],[.074,.179,.769],[.082,.181,.696]],.0175,{...enamel,steps:b.detail(38,18,10)})
  // The axle bolt sits off-centre: flush on one side, the last threads showing on the other.
  b.rod('frame.axle','steel',[-.1232,.19,.56],[.1281,.19,.56],.0096,{color:iron})
  if (b.near) for (let i=0;i<2;i++) b.ring('axle.thread.'+i,'steel',[.1252+i*.0017,.19,.56],.0094,.0005,
    {axis:X,n:16,sides:3,color:0x6e6558})
  // Pressed cross-bearers under the floor: a thin web against the sheet, and
  // flanges stiffening the free span. The packings follow the rail's yaw, so
  // the flange ends run 3 mm into their faces and no gap opens on either side.
  for (const J of bearers()) {
    const id=J.z<0?-.181:.181,reach=(riveted?.044:.037)-.003
    b.box('tray.saddle.'+id,'paint',[0,SADDLE+.0025,J.z],[.398,.005,.038],{color:paint,radius:.0012,wear:.3,dirt:.5})
    if (!b.far) for (const f of signs) b.box('tray.flange.'+id+'.'+f,'paint',[0,SADDLE-.006,J.z+f*.0178],
      [2*(J.x-reach),.012,.0024],{color:paint,radius:0,dirt:.5})
    // Riveted webs show snap heads below. They are countersunk inside so the
    // shovel slides over the floor.
    if (b.near&&riveted) for (const i of signs) b.ball('saddle.rivet.'+id+'.'+i,'zinc',[i*.075,SADDLE-.0004,J.z],
      [.0045,.0016,.0045],{n:8,color:0x8f8a78})
  }
}
function wheel(b,m,paint) {
  b.rig='wheel'
  const axis=X,at=m.axle,N=b.detail(72,40,20),seed=b.plan.seed,age=b.plan.style.wear
  // At the near level the carcass crown sits 1.2 mm lower, so the moulded lugs
  // stand clear of it instead of fighting it. The lug tops keep the 190 mm
  // rolling radius.
  const c=b.near?.0012:0
  const tyre=[[.108,-.028],[.114,-.035],[.139,-.047],[.158,-.048],[.173-c*.7,-.042],[.185-c,-.029],
    [.189-c,-.02],[.19-c,0],[.189-c,.02],[.185-c,.029],[.173-c*.7,.042],[.158,.048],[.139,.047],[.114,.035],[.108,.028],[.108,-.028]]
  b.lathe('wheel.tyre','rubber',tyre,{at,axis,n:N,color:0x262625,
    dirt:(x,y,z)=>clamp((Math.hypot(y-at[1],z-at[2])-.15)*8)})
  b.lathe('wheel.dish','paint',[[.018,-.042],[.033,-.04],[.053,-.021],[.079,-.014],[.092,-.018],[.101,-.035],
    [.114,-.035],[.114,.035],[.101,.035],[.092,.018],[.079,.014],[.053,.021],[.033,.04],[.018,.042],[.018,-.042]],
    {at,axis,n:N,color:paint,wear:.56,dirt:.46,projectFace:true})
  b.rod('wheel.hub','steel',[-.059,.19,.56],[.059,.19,.56],.023,{color:iron})
  if (b.far) return
  for (const s of signs) {
    b.ring('hub.seal.'+s,'rubber',add(at,[s*.055,0,0]),.0225,.0029,{axis,color:0x242724,n:24})
    b.ring('hub.rolled.'+s,'paint',add(at,[s*.032,0,0]),.041,.0031,{axis,color:paint,wear:.66})
    // The two rim halves are bolted together: domed heads on one face and
    // nuts with a stub of thread on the valve face, each nut as it was
    // tightened. The valve stem passes midway between two bolts.
    if (b.near) for(let j=0;j<5;j++) {
      const t=j*tau/5+.9425
      const center=add(at,[s*.018,.067*Math.sin(t),.067*Math.cos(t)])
      if (s>0) {
        b.rod('hub.press.'+s+'.'+j,'zinc',add(center,[-.003,0,0]),add(center,[.004,0,0]),.006,
          {color:0x857a63,n:6,wear:.68,rot:[sample(seed,'hub',j)*Math.PI/3,0,0]})
        b.rod('hub.stud.'+j,'steel',add(center,[.004,0,0]),add(center,[.0068,0,0]),.0028,{n:8,color:0x6f675a})
      } else {
        b.ball('hub.press.'+s+'.'+j,'zinc',add(center,[-.0005,0,0]),[.0032,.0058,.0058],{color:0x857a63,n:10,wear:.68})
      }
      b.ring('hub.washer.'+s+'.'+j,'paint',center,.0078,.0018,{axis,n:12,sides:5,color:paint})
    }
    b.ring('wheel.bead.'+s,'steel',add(at,[s*.035,0,0]),.107,.0038,{axis,color:edge})
    b.ring('wheel.casting.'+s,'rubber',add(at,[s*.0474,0,0]),.15,.00145,{axis,color:0x33312c})
    b.ring('wheel.rim.'+s,'paint',add(at,[s*.019,0,0]),.087,.0023,{axis,color:paint,wear:.8})
  }
  const stem=unit([1,.205,0])
  for(const s of signs) if(b.near) {
    b.ring('tyre.sidebead.'+s,'rubber',add(at,[s*.0423,0,0]),.171,.0014,{axis,n:72,sides:4,color:0x403d35})
  }
  b.rod('wheel.valve','rubber',add(at,[.015,.071,0]),add(at,[.049,.078,0]),.005)
  b.rod('wheel.valve.nut','brass',add(at,[.017,.0715,0]),add(at,[.022,.0725,0]),.007,{n:6})
  if (b.near) for(let i=0;i<4;i++) b.ring('valve.knurl.'+i,'rubber',add(add(at,[.041,.076,0]),mul(stem,.002*i)),
    .0049,.0006,{axis:stem,n:12,sides:4,color:0x3e3a32})
  if (b.near) {
    // The mould staggers three pitch lengths so the tread does not hum on
    // paving. The crown lugs wear lower and paler than the shoulders.
    const sequence=[1,1.09,.91,1,.91,1.09,1.09,.91,1,1,.91,1.09,1]
    const pitch=Array.from({length:52},(_,j)=>sequence[j%13]),sum=pitch.reduce((a,v)=>a+v,0)
    const rows=[[.003,.19025,0],[.018,.1896,.024],[.032,.183,.041],[.043,.171,.061]]
    let a=0
    for (let j=0;j<52;j++) {
      const k=pitch[j]*52/sum
      for (const s of signs) {
        const row=(x,r,q)=>[x*s,at[1]+r*Math.cos(a+q),at[2]+r*Math.sin(a+q)]
        const sections=rows.map(([x,r,q])=>{
          const top=r-.0007*age*clamp(1-x/.04)
          return [row(x,top-.0028,q),row(x,top,q+.006*k),row(x,top,q+.067*k),row(x,top-.0028,q+.071*k)]
        })
        // Both lug ends are closed by a fan from the middle of the buried base.
        // Doubled end rows give zero-area strips, which the builder drops, so
        // the end faces stay flat-shaded.
        const end=e=>Array(4).fill(mul(add(e[0],e[3]),.5)),[first,last]=[sections[0],sections.at(-1)]
        const g=profileGrid([end(first),first,...sections,last,end(last)],s<0,false)
        b.add('wheel.tread.'+s+'.'+j,'rubber',g,{color:0x353330,dirt:.3,
          wear:x=>.2+.6*clamp(1-Math.abs(x-at[0])/.034)})
      }
      a+=pitch[j]*tau/sum
    }
  }
}
function load(b) {
  b.rig='cargo'
  const n=b.detail(88,44,20),seed=b.plan.seed,rings=b.detail(16,8,5)
  const full=cargoLevel(b.plan.measures.capacity)
  const stations=stationsFor(b.near)
  // Match the exact corner fillet and the linear spans of this LOD.
  function inside(a,h) {
    const y=.336+h,top=rim(a,1),t=h/(top[1]-.336)
    const i=stations.findIndex(k=>k>=t)
    const hi=rim(a,stations[i],.00175)
    const base=rim(a,0)
    const lo=i?rim(a,stations[i-1],.00175):[.957*base[0],.338,.006+(base[2]-.006)*.957]
    return add(lo,mul(sub(hi,lo),(y-lo[1])/(hi[1]-lo[1])))
  }
  // Evaluate the loose earth in metre coordinates. Angular noise would
  // collapse to a pinched rosette at the centre of a radial mesh.
  const phase=sample(seed,'earth')*tau
  const field=(x,z)=>Math.sin(17*x+phase)*Math.cos(22*z-7*x)
    +.54*Math.sin(44*z+28*x-phase)*Math.cos(38*x-phase)
    +.24*Math.sin(91*x+79*z+phase)*Math.cos(73*z-22*x)
  function positionAt(level,a,k,noise=0) {
    const [x,y,z]=inside(a,.003+level.depth)
    const center=.006+level.depth*.224
    const lobe=1-k*k
    const u=x*k,v=center+(z-center)*k
    const bumps=field(u,v)*.064+noise
    return [u,y+(level.heap+bumps*level.depth)*lobe,v]
  }
  const ringsAt=(level,j,i)=>positionAt(level,i*tau/n,j/rings)
  const shape=Array.from({length:rings+1},(_,j)=>Array.from({length:n},(_,i)=>ringsAt(full,j,i)))
  const earth=profileGrid(shape,true)
  const {uv,position}=earth.attributes
  for (let i=0;i<position.count;i++) uv.setXY(i,position.getX(i)*3,position.getZ(i)*3)
  b.add('load.earth','earth',earth,{color:0x543721,shade:(x,y,z)=>.9+.15*field(x,z)})
  const bits=[]
  for(let i=0;i<b.detail(131,27,0);i++) {
    const a=sample(seed,i,'angle')*tau,k=Math.sqrt(sample(seed,i,'distance'))*.88
    const noise=-.014*sample(seed,i,'rise')
    const at=positionAt(full,a,k,noise),v=sample(seed,i,'size')
    const r=.003+.015*v**3
    const first=b.batches.get('cargo/earth').p.length/3
    b.ball('load.clod.'+i,'earth',at,[r,r*(.5+.45*k),r*1.24],
      {color:[0x49301e,0x684524,0x725031,0x382718][i%4],n:6,rot:[.68*v,a,0]})
    bits.push({a,k,noise,at,first,end:b.batches.get('cargo/earth').p.length/3})
  }
  // Update existing positions only when the quantity changes. Rolling and
  // lifting are rigid transforms, even for a loaded barrow.
  b.bindings.set('cargo',mesh=>{
    const g=mesh.geometry,p=g.attributes.position
    const start=(n+1)*(rings+1)
    const rest=p.array.slice(start*3)
    let previous=full.litres
    return ({cargo})=>{
      mesh.visible=cargo.litres>0
      if(!mesh.visible||previous===cargo.litres)return
      previous=cargo.litres
      for(let j=0;j<=rings;j++) for(let i=0;i<=n;i++) {
        p.setXYZ(j*(n+1)+i,...ringsAt(cargo,j,i%n))
      }
      const scale=Math.min(1,cargo.depth/.052)
      for(const {a,k,noise,at,first,end} of bits) {
        const center=positionAt(cargo,a,k,noise)
        for(let i=first;i<end;i++) for(let axis=0;axis<3;axis++) {
          p.array[i*3+axis]=center[axis]+(rest[(i-start)*3+axis]-at[axis])*scale
        }
      }
      p.needsUpdate=true
      g.computeVertexNormals()
      g.computeBoundingSphere()
      g.computeBoundingBox()
    }
  })
}
export function wheelbarrow(b,plan) {
  b.rig='frame'
  const paint=paintOf(plan)
  bowl(b,paint)
  chassis(b,plan.measures,paint)
  wheel(b,plan.measures,paint)
  load(b)
}
