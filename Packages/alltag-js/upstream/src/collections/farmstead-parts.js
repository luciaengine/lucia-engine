import { add, sub, mul, cross, unit, dir, point, dot } from '../math.js'
import { TAU, mix, rnd, noise, path } from '../skin.js'
import { wobble, tone, iron, wisp } from '../craft.js'

// Timber, forged plate, chain and hay for the farmyard collection.
export const weathered=[0x87745d,0x7b6a55,0x927e66],ash=[0xbd9c6a,0xb39162,0xc7a878],elm=[0x7a5f43,0x6d543b,0x866a4b]
/** Oak that stood outdoors for years, between fresh and grey. */
export const oak=[0x84684a,0x765b40,0x8f7353]
export const straw=[0xcfb670,0x9a8045,0xdcc78a,0xb39650]
const {PI}=Math,lerp=(a,b,t)=>a.map((v,i)=>mix(v,b[i],t))

/**
 * Sawn board between two long edges, each [start,end]. The edges need not be
 * parallel, so tapered and mitred boards close their joints. The grain follows them.
 */
export function plank(w,id,[a,b],[d,c],th,{color=0x8d6c47,name='wood',cut=.003,rough=.0006,key=1,...o}={}) {
  const n=unit(cross(sub(b,a),sub(d,a))),L=Math.hypot(...sub(b,a)),off=rnd(w.seed,key+77),h=th/2
  const at=(k,s)=>{
    const p=lerp(a,b,s),q=lerp(d,c,s),W=Math.hypot(...sub(q,p)),u=W>1e-6?mul(sub(q,p),1/W):[0,0,0],e=Math.min(cut,W*.4,h*.8)
    const [x,y]=[[W,-h+e],[W,h-e],[W-e,h],[e,h],[0,h-e],[0,-h+e],[e,-h],[W-e,-h]][k%8]
    const r=rough*wobble(w.seed,key*31+k%8,s,2+k%3)*4*s*(1-s)
    return add(add(p,mul(u,x+(x>W/2?r:-r))),mul(n,y))
  }
  const W=Math.hypot(...sub(d,a)),run=[0]
  for (let i=1;i<=8;i++) run.push(run[i-1]+Math.hypot(...sub(at(i,0),at(i-1,0))))
  const steps=rough?w.detail(Math.min(6,1+Math.round(L*3)),2,1):1
  w.skin(id,name,color,15,steps,(_,s,i)=>{
    const k=(i>>1)+(i&1)
    return [...at(k,s),off+s*L/.28,off*3+run[k]/.28,.97+.05*wobble(w.seed,key+k,s,3)]
  },o)
  for (const s of [0,1]) w.skin(id+(s?'.end':'.start'),name,color,8,1,(_,r,i)=>{
    const m=mul(add(at(0,s),at(4,s)),.5),q=at(i%8,s)
    return [...lerp(m,q,r),off+r*Math.cos(i)*W/.56,r*Math.sin(i)*th/.28,.78+.1*r]
  },{centre:true,seam:true,reverse:s===1,...o})
}

/** Forged plate f(u,v) of the given thickness, closed all round. */
export function shell(w,id,name,color,nu,nv,f,th,{light=()=>1,...o}={}) {
  const e=1e-3,side=(u,v,k)=>{
    const U=[Math.max(0,u-e),Math.min(1,u+e)],V=[Math.max(0,v-e),Math.min(1,v+e)]
    const n=cross(sub(f(U[1],v),f(U[0],v)),sub(f(u,V[1]),f(u,V[0]))),l=Math.hypot(...n)
    return add(f(u,v),mul(n,l>1e-12?k*th/2/l:0))
  }
  const L=Math.hypot(...sub(f(1,.5),f(0,.5))),H=Math.hypot(...sub(f(.5,1),f(.5,0)))
  for (const k of [1,-1]) w.skin(id+(k>0?'.face':'.back'),name,color,nu,nv,(u,v)=>[...side(u,v,k),u*L/.28,v*H/.28,light(u,v)],{reverse:k<0,...o})
  const rim=[...path(nu,t=>[t,0]),...path(nv,t=>[1,t]).slice(1),...path(nu,t=>[1-t,1]).slice(1),...path(nv,t=>[0,1-t]).slice(1)]
  w.skin(id+'.rim',name,color,rim.length-1,1,(_,j,i)=>[...side(...rim[i],2*j-1),i*.1,j*th/.28,1.1],o)
}

/** Clenched nail or rivet heads at [x,y,z] points, only drawn close up. */
export function nails(w,b,id,points,r=.006,o={}) {
  if (w.lod==='near') points.forEach((p,i)=>b.ball(id+'.'+i,'steel',p,r,{n:7,color:iron,rig:w.rig,...o}))
}

/** Rows of split shingles between an eave and a ridge line, both [y,z], along X. */
export function shingles(w,id,[x0,x1],eave,ridge,rows,cols,{tones=weathered,th=.012}={}) {
  const up=unit([0,ridge[0]-eave[0],ridge[1]-eave[1]]),n=up[2]>0?[0,up[2],-up[1]]:[0,-up[2],up[1]]
  const L=Math.hypot(ridge[0]-eave[0],ridge[1]-eave[1]),step=L/rows,W=(x1-x0)/cols
  for (let j=0;j<rows;j++) for (let i=0;i<cols;i++) {
    const k=j*41+i,s=(j%2?.0:.5)*W*.5,a=Math.max(x0,x0+i*W+s-(i?0:W)),e=i===cols-1?x1:x0+(i+1)*W+s
    const lo=j*step-(j?.018*rnd(w.seed,k+5):0),hi=Math.min(L,lo+step*1.45),q=x=>[
      add([x,eave[0],eave[1]],add(mul(up,lo),mul(n,th*1.55+.003*rnd(w.seed,k)))),add([x,eave[0],eave[1]],add(mul(up,hi),mul(n,th*.5)))]
    plank(w,id+'.'+j+'.'+i,q(a+.002),q(e-.002),th,{color:tone(w,k+300,tones),key:k+300,cut:.0025,rough:0,wear:.3})
  }
}

/**
 * Chain that hangs in its own rig. frames(state) returns one rigid frame per
 * link, with the link along its local Y. The links are placed again on every pose.
 */
export function chain(w,b,rig,id,frames,{link=.05,wire=.0045,key='fixed',scale=()=>1,color=iron}={}) {
  const before=w.rig,list=frames(w.plan.state),n=w.detail(12,8,6),sides=w.detail(6,4,3)
  w.rig=rig
  const ring=k=>path(n,t=>{const a=t*TAU;return [k*.27*link*Math.cos(a),k*(.5*link-wire)*Math.sin(a),0]})
  list.forEach((f,i)=>w.sweep(id+'.'+i,'steel',color,ring(scale(i)).map(p=>point(f,p)),wire,{closed:true,n:sides,normal:f.z,wear:.45,dirt:.1}))
  w.rig=before
  if (rig==='fixed') return
  const inverse=(f,p)=>{const q=sub(p,f.origin);return [dot(f.x,q),dot(f.y,q),dot(f.z,q)]}
  b.bindings.set(rig,mesh=>{
    const g=mesh.geometry,{position:p,normal:m}=g.attributes,size=p.count/list.length,read=(a,i)=>[a.getX(i),a.getY(i),a.getZ(i)]
    const rest=Array.from({length:p.count},(_,i)=>{
      const f=list[Math.floor(i/size)]
      return [inverse(f,read(p,i)),inverse({...f,origin:[0,0,0]},read(m,i))]
    })
    let last=w.plan.state[key]
    return ({state})=>{
      if (state[key]===last) return
      last=state[key]
      const now=frames(state)
      rest.forEach(([q,v],i)=>{
        const f=now[Math.floor(i/size)]
        p.setXYZ(i,...point(f,q));m.setXYZ(i,...dir(f,v))
      })
      p.needsUpdate=m.needsUpdate=true
      g.computeBoundingBox();g.computeBoundingSphere()
    }
  })
}
/** One frame per link at equal steps along points, alternately turned a quarter. */
export function links(points,count) {
  const run=[0]
  for (let i=1;i<points.length;i++) run.push(run[i-1]+Math.hypot(...sub(points[i],points[i-1])))
  const at=s=>{
    let i=1
    while (i<run.length-1&&run[i]<s) i++
    return lerp(points[i-1],points[i],(s-run[i-1])/(run[i]-run[i-1]))
  }
  const L=run.at(-1)
  return Array.from({length:count},(_,i)=>{
    const s=(i+.5)/count*L,h=L/count*.45,y=unit(sub(at(s+h),at(s-h))),r=Math.abs(y[1])<.95?[0,1,0]:[0,0,1]
    const x=unit(cross(r,y)),z=cross(x,y),k=i%2?Math.SQRT1_2:-Math.SQRT1_2
    // Neighbouring links stand at right angles, both leaning off the ground.
    const u=add(mul(x,Math.SQRT1_2),mul(z,k))
    return {x:u,y,z:cross(u,y),origin:at(s)}
  })
}

/**
 * Loose hay or dung over a closed surface f(u,v). Uneven tufts shade the mass
 * and single stalks break up its outline. Hay also carries wisps: tufts of thin
 * stalks that hang down the slope and overlap. fibre lays the hay tile, as its
 * repeats round and along the heap, fringe adds [count,v] tufts along its edge.
 */
export function heap(w,id,f,[nu,nv],stalks,{color=0xb59a56,tones=straw,name='cloth',rough=.05,length=[.06,.16],calm=()=>1,bound=p=>p,wisps=0,wisp:size=[.24,.44],fibre,fringe,...o}={}) {
  const e=.004,normal=(u,v)=>{
    const n=cross(sub(f((u+e)%1,v),f((u-e+1)%1,v)),sub(f(u,Math.min(1,v+e)),f(u,Math.max(0,v-e)))),l=Math.hypot(...n)
    return l>1e-12?mul(n,1/l):[0,1,0]
  }
  const lumps=(u,v)=>.75*noise(u,v,14,11,31)+.6*noise(u,v,38,30,57)+.35*noise(u,v,90,70,91)
  w.skin(id,name,color,nu,nv,(u,v)=>{
    const g=lumps(u%1,v)*calm(u,v),p=bound(add(f(u,v),mul(normal(u%1,v),rough*g)))
    return fibre?[...p,u*fibre[0],v*fibre[1],.92+.55*g]:[...p,u*7,v*9,.80+.75*g+.42*noise(u%1,v,130,37,17)]
  },{seam:true,poles:true,dirt:0,wear:0,...o})
  for (let i=0,edge=fringe?.[0]??0;i<wisps+edge;i++) {
    // Even cover: golden steps round the heap, jittered heights.
    const d=k=>rnd(w.seed,52000+i*7+k),u=(i*.6180340+.03*d(0))%1,v=i<wisps?mix(.05,.93,(i+d(1))/wisps):fringe[1]+.05*d(1),n=normal(u,v),p=add(f(u,v),mul(n,rough*lumps(u,v)*calm(u,v)))
    const l=mix(...size,d(3))
    wisp(w,id+'.wisp.'+i,p,n,{color:tones[i%tones.length],length:l,width:l*mix(.34,.56,d(4)),angle:(d(2)+d(1)-1)*1.1,lift:rough*(.35+.6*d(6)),root:rough,shade:mix(.80,1.14,d(5)),key:i,bound})
  }
  for (let i=0;i<stalks;i++) {
    const d=k=>rnd(w.seed,1800+i*7+k),u=d(0),v=mix(.06,.94,d(1)),n=normal(u,v),p=f(u,v)
    const t=unit(cross(n,Math.abs(n[1])<.9?[0,1,0]:[1,0,0])),s=cross(n,t),a=fibre?-PI/2+(d(2)+d(6)-1)*1.5:TAU*d(2),l=mix(...length,d(3)**2)
    const go=add(mul(t,Math.cos(a)),mul(s,Math.sin(a))),q=(k,h)=>{const r=add(p,add(mul(go,l*k),mul(n,h)));return bound([r[0],r[1]-.25*l*k*k,r[2]])}
    w.sweep(id+'.stalk.'+i,name,tones[i%tones.length],[q(0,-.006),q(.55,.012+rough*.45*d(4)),q(1,rough*(d(5)-.2))],fibre?w.detail(.0014,.0021,.003):.0024,{n:3,cap:false,dirt:0,wear:0,compressible:w.rig!=='fixed'})
  }
}
/**
 * computeVertexNormals splits the seams and poles a skin had welded. Vertices
 * that share place and normal in the built shape are joined again after it.
 */
export function welder(geometry) {
  const {position:p,normal:n}=geometry.attributes,first=new Map(),rows=new Map()
  for (let i=0;i<p.count;i++) {
    const key=[p.getX(i),p.getY(i),p.getZ(i),n.getX(i),n.getY(i),n.getZ(i)].join()
    if (!first.has(key)) first.set(key,i)
    else {
      const j=first.get(key)
      if (!rows.has(j)) rows.set(j,[j])
      rows.get(j).push(i)
    }
  }
  const groups=[...rows.values()]
  return ()=>{
    for (const row of groups) {
      let x=0,y=0,z=0
      for (const i of row) {x+=n.getX(i);y+=n.getY(i);z+=n.getZ(i)}
      const l=Math.hypot(x,y,z)
      if (l<1e-6) continue
      for (const i of row) n.setXYZ(i,x/l,y/l,z/l)
    }
  }
}
/** Rewrites a rig from its full shape with map(point,t) as one control moves. */
export function reshape(b,rig,key,map) {
  b.bindings.set(rig,mesh=>{
    const g=mesh.geometry,p=g.attributes.position,rest=p.array.slice(),weld=welder(g)
    let last=null
    return ({state})=>{
      mesh.visible=state[key]>0
      if (!mesh.visible||state[key]===last) return
      last=state[key]
      for (let i=0;i<rest.length;i+=3) p.array.set(map([rest[i],rest[i+1],rest[i+2]],last),i)
      p.needsUpdate=true
      if (mesh.userData.slot!=='wisp') {g.computeVertexNormals();weld()}
      g.computeBoundingBox();g.computeBoundingSphere()
    }
  })
}
