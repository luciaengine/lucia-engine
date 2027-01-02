import {BufferAttribute,BufferGeometry,Color,Triangle,Vector3} from 'three'
import {carryCoatMaps} from './coat-maps.js'

// Optional tack for the equids. Every strap is fitted to the model at load
// time by slicing its coat, so one recipe suits a pony and a heavy horse.
// The straps join the coat geometry and follow the same joints: no extra
// draws, no work per frame.
const {abs,atan2,cos,hypot,max,min,PI,sin}=Math,TAU=2*PI
export const harnessKeys=Object.freeze(['horse','grey-horse','draft-horse','pony','donkey','haflinger','friesian','mule'])
export const harnessSets=Object.freeze({
  halter:Object.freeze(['halter']),
  bridle:Object.freeze(['bridle']),
  shafts:Object.freeze(['bridle','collar','saddle','breeching','traces','reins']),
  pole:Object.freeze(['bridle','collar','girth','traces','reins']),
})
const trunk=new Set([0,1,2,3,14,15,16,17]),front=new Set([2,3,14,15]),rear=new Set([0,1,16,17]),skull=new Set([4,9,13])
// The body with its legs: traces pass outside the thighs.
const flank=new Set(Array.from({length:34},(_,i)=>i).filter(i=>!skull.has(i)))
const fixed=id=>[{id,w:1}],v=(x=0,y=0,z=0)=>new Vector3(x,y,z)

/** Convex outline of 2D points, counterclockwise. */
function hull(points) {
  points.sort((a,b)=>a[0]-b[0]||a[1]-b[1])
  const turn=(a,b,c)=>(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])
  const half=list=>{
    const out=[]
    for(const p of list) {
      while(out.length>1&&turn(out.at(-2),out.at(-1),p)<=0) out.pop()
      out.push(p)
    }
    out.pop()
    return out
  }
  return [...half(points),...half([...points].reverse())]
}

function tailor(model,geo,coarse) {
  const {position:p,skinIndex:ids,skinWeight:weights}=geo.attributes
  const pos=[],nor=[],col=[],bone=[],blend=[],index=[]
  const main=new Uint8Array(p.count)
  for(let i=0;i<p.count;i++) {
    let k=0
    for(let j=1;j<4;j++) if(weights.getComponent(i,j)>weights.getComponent(i,k)) k=j
    main[i]=ids.getComponent(i,k)
  }
  const corner=i=>geo.index?geo.index.getX(i):i
  const triangles=(geo.index?.count??p.count)/3
  // Plain copies: a strap asks for the whole coat many times over.
  const xyz=new Float64Array(3*p.count),corners=new Uint32Array(3*triangles)
  for(let i=0;i<p.count;i++) {xyz[3*i]=p.getX(i);xyz[3*i+1]=p.getY(i);xyz[3*i+2]=p.getZ(i)}
  for(let i=0;i<corners.length;i++) corners[i]=corner(i)
  const areas=new Map()
  /** Vertices and whole triangles that belong to a set of bones. */
  function partOf(bones) {
    let a=areas.get(bones)
    if(!a) {
      const held=Uint8Array.from(main,b=>bones.has(b)?1:0),faces=[],points=[]
      for(let i=0;i<held.length;i++) if(held[i]) points.push(i)
      for(let i=0;i<corners.length;i+=3) if(held[corners[i]]&&held[corners[i+1]]&&held[corners[i+2]]) faces.push(corners[i],corners[i+1],corners[i+2])
      areas.set(bones,a={faces:Uint32Array.from(faces),points:Uint32Array.from(points)})
    }
    return a
  }

  /** Outline of the coat in a plane, seen along its normal. Null if the plane misses it. */
  function slice(origin,normal,bones) {
    const side=abs(normal.y)>.9?v(1,0,0):v(0,1,0)
    const up=side.addScaledVector(normal,-side.dot(normal)).normalize(),right=up.clone().cross(normal)
    const {faces}=partOf(bones),d=[0,0,0],at=[[0,0,0],[0,0,0],[0,0,0]],points=[]
    for(let t=0;t<faces.length;t+=3) {
      for(let j=0;j<3;j++) {
        const k=3*faces[t+j],q=at[j]
        q[0]=xyz[k]-origin.x;q[1]=xyz[k+1]-origin.y;q[2]=xyz[k+2]-origin.z
        d[j]=q[0]*normal.x+q[1]*normal.y+q[2]*normal.z
      }
      if(d[0]>0&&d[1]>0&&d[2]>0||d[0]<0&&d[1]<0&&d[2]<0) continue
      for(let j=0;j<3;j++) {
        const k=(j+1)%3
        if(d[j]*d[k]>=0) continue
        const a=at[j],b=at[k],u=d[j]/(d[j]-d[k]),x=a[0]+(b[0]-a[0])*u,y=a[1]+(b[1]-a[1])*u,z=a[2]+(b[2]-a[2])*u
        points.push([x*right.x+y*right.y+z*right.z,x*up.x+y*up.y+z*up.z])
      }
    }
    if(points.length<3) return null
    const line=hull(points)
    let x0=Infinity,x1=-Infinity,y0=Infinity,y1=-Infinity
    for(const [x,y] of line) {x0=min(x0,x);x1=max(x1,x);y0=min(y0,y);y1=max(y1,y)}
    return {origin,up,right,line,middle:[(x0+x1)/2,(y0+y1)/2]}
  }
  /** Distance from a point of the plane to the outline. Angle 0 points right, a quarter turn up. */
  function reach({line},[x,y],angle) {
    const c=cos(angle),s=sin(angle)
    let far=0
    for(let i=0;i<line.length;i++) {
      const a=line[i],b=line[(i+1)%line.length],ex=b[0]-a[0],ey=b[1]-a[1],det=ex*s-ey*c
      if(abs(det)<1e-12) continue
      const t=(ex*(a[1]-y)-ey*(a[0]-x))/det,u=(c*(a[1]-y)-s*(a[0]-x))/det
      if(u>=-1e-6&&u<=1+1e-6) far=max(far,t)
    }
    return far
  }
  const place=(s,c,angle,r)=>s.origin.clone().addScaledVector(s.right,c[0]+r*cos(angle)).addScaledVector(s.up,c[1]+r*sin(angle))

  /** Four strongest joints of a weighted list, normalized. */
  function strongest(list) {
    const sums=new Map()
    for(const {id,w} of list) if(w>0) sums.set(id,(sums.get(id)??0)+w)
    const top=[...sums].sort((a,b)=>b[1]-a[1]).slice(0,4),total=top.reduce((n,e)=>n+e[1],0)
    return top.map(([id,w])=>({id,w:w/total}))
  }
  const influences=(i,share=1)=>[0,1,2,3].map(j=>({id:ids.getComponent(i,j),w:share*weights.getComponent(i,j)}))
  const face=new Triangle(),touch=v(),shares=v()
  /** Joints of the coat next to a point. The distant coat has long triangles, so blend across the nearest one. */
  function joint(at,bones) {
    let best=-1,d=Infinity
    if(coarse) {
      let list=null
      const {faces}=partOf(bones)
      for(let i=0;i<faces.length;i+=3) {
        const c=[faces[i],faces[i+1],faces[i+2]]
        face.setFromAttributeAndIndices(p,...c)
        const e=face.closestPointToPoint(at,touch).distanceToSquared(at)
        if(e>=d||!face.getBarycoord(touch,shares)) continue
        d=e
        list=c.flatMap((k,j)=>influences(k,shares.getComponent(j)))
      }
      if(list) return strongest(list)
    }
    for(const i of partOf(bones).points) {
      const e=(xyz[3*i]-at.x)**2+(xyz[3*i+1]-at.y)**2+(xyz[3*i+2]-at.z)**2
      if(e<d) {d=e;best=i}
    }
    return strongest(influences(best))
  }
  function vertex(q,n,colour,source) {
    pos.push(q.x,q.y,q.z);nor.push(n.x,n.y,n.z);col.push(colour.r,colour.g,colour.b)
    for(let j=0;j<4;j++) {
      bone.push(source[j]?.id??0)
      blend.push(source[j]?.w??0)
    }
    return pos.length/3-1
  }
  /** Skin over rows of points. Each face across the strap keeps its own normals. rows[i][j] runs along i and across j. */
  function weave(rows,colour,sources,closed=false) {
    const n=rows.length,across=rows[0].length,e=v(),f=v()
    for(let j=0;j<across-1;j++) {
      const first=pos.length/3
      for(let i=0;i<n;i++) {
        const back=closed?(i+n-1)%n:max(0,i-1),next=closed?(i+1)%n:min(n-1,i+1)
        e.copy(rows[next][j]).add(rows[next][j+1]).sub(rows[back][j]).sub(rows[back][j+1])
        f.copy(rows[i][j+1]).sub(rows[i][j]).cross(e).normalize()
        for(const k of [j,j+1]) vertex(rows[i][k],f,colour,sources[i]??sources[0])
      }
      for(let i=0;i<(closed?n:n-1);i++) {
        const a=first+2*i,b=first+2*((i+1)%n)
        index.push(a,a+1,b,b,a+1,b+1)
      }
    }
  }

  /** Strap round the body in a plane, whole or from one angle to another. */
  function band({at,normal,width,thick=coarse?.016:.006,bones,colour,from=0,to=TAU,n=coarse?20:44,round=0,base,rigid,name}) {
    const closed=to-from>TAU-1e-6,edges=[-1,0,1].map(e=>slice(at.clone().addScaledVector(normal,e*width/2),normal,bones))
    const middle=edges[1]
    if(!middle) throw new RangeError('No coat below '+name)
    for(const i of [0,2]) edges[i]??={...middle,origin:at.clone().addScaledVector(normal,(i-1)*width/2)}
    const centre=middle.middle,rows=[],sources=[]
    // Even steps along the outline, not in angle: a head is much longer than wide.
    const fine=Array.from({length:181},(_,i)=>{const a=from+(to-from)*i/180;return {a,q:place(middle,centre,a,reach(middle,centre,a)),s:0}})
    for(let i=1;i<fine.length;i++) fine[i].s=fine[i-1].s+fine[i].q.distanceTo(fine[i-1].q)
    const count=closed?n:n+1
    for(let i=0,k=1;i<count;i++) {
      const s=fine.at(-1).s*i/n
      while(k<180&&fine[k].s<s) k++
      const a0=fine[k-1],a1=fine[k],a=a0.a+(a1.a-a0.a)*min(1,(s-a0.s)/(a1.s-a0.s||1))
      const r=base?[0,0,0].fill(base(a)):edges.map(e=>reach(e,centre,a)),low=max(...r),put=(e,h)=>place(edges[e+1],centre,a,h)
      // A padded collar bulges, a strap is flat with cut edges.
      if(round) rows.push(Array.from({length:coarse?5:9},(_,j)=>{
        const b=PI*j/(coarse?4:8)
        return place(middle,centre,a,low-.006+round*sin(b)).addScaledVector(normal,-cos(b)*width/2)
      }))
      else rows.push([put(-1,r[0]-.004),put(-1,r[0]+thick),put(0,max(r[1],(r[0]+r[2])/2)+thick*1.15),put(1,r[2]+thick),put(1,r[2]-.004)])
      sources.push(rigid||joint(place(middle,centre,a,r[1]),bones))
    }
    weave(rows,colour,sources,closed)
    const under=a=>max(...edges.map(e=>reach(e,centre,a)))
    return {under,reach:a=>reach(middle,centre,a),point:(a,lift=0)=>place(middle,centre,a,reach(middle,centre,a)+lift)}
  }

  /** Strap pulled tight between points. It runs straight and lies on the coat where the body is in its way. */
  function taut({points,width,thick=.005,bones,over=bones,colour,n=coarse?6:16,flat=false,pin=0,gap=pin?.014:thick*1.4}) {
    const rows=[],sources=[],q=v(),x=v(1,0,0),lifted=[]
    let contact=0
    for(let j=0;j<points.length-1;j++) for(let i=j?1:0;i<=n;i++) {
      q.lerpVectors(points[j],points[j+1],i/n)
      const s=slice(v(q.x,0,0),x,over)
      if(s) {
        const dy=q.y-s.middle[1],dz=q.dot(s.right)-s.middle[0],a=atan2(dy,dz),r=reach(s,s.middle,a)+gap
        if(hypot(dy,dz)<r) {
          q.copy(place(s,s.middle,a,r))
          if(lifted.length>1) contact||=lifted.length
        }
      }
      lifted.push(q.clone())
    }
    lifted.forEach((q,i)=>{
      const along=lifted[min(i+1,lifted.length-1)].clone().sub(lifted[max(i-1,0)]).normalize(),z=q.z<0?-1:1
      const out=flat?v(0,1,0):v(0,.12,z),wide=out.clone().cross(along).normalize(),lift=along.cross(wide).normalize()
      if(lift.dot(out)<0) lift.negate()
      const put=(w,h)=>q.clone().addScaledVector(wide,w*width/2).addScaledVector(lift,h*thick)
      rows.push([put(-1,-1),put(-1,1),put(1,1),put(1,-1),put(-1,-1)])
      // A pinned strap swings freely from its joint to the first contact.
      const w=pin?max(0,1-i/(contact||lifted.length-1)):0
      sources.push(strongest([{id:pin,w},...joint(q,bones).map(e=>({id:e.id,w:e.w*(1-w)}))]))
    })
    weave(rows,colour,sources)
  }
  /** Round bar or cord between two points. */
  function rod(a,b,r,colour,source,sag=0) {
    const along=b.clone().sub(a).normalize(),up=v(0,1,0).addScaledVector(along,-along.y).normalize(),side=along.clone().cross(up)
    const n=coarse?4:sag?14:8,m=coarse?4:8,rows=[]
    for(let i=0;i<=n;i++) {
      const u=i/n,q=a.clone().lerp(b,u),thick=r*(sag?1:.72+.28*sin(PI*u))
      q.y-=sag*4*u*(1-u)
      rows.push(Array.from({length:m+1},(_,j)=>q.clone().addScaledVector(up,thick*cos(TAU*j/m)).addScaledVector(side,thick*sin(TAU*j/m))))
    }
    weave(rows,colour,rows.map((_,i)=>typeof source==='function'?source(i/n):source))
  }
  /** Small metal ring or loop. */
  function ring(at,normal,radius,wire,colour,source,stretch=1) {
    const side=abs(normal.y)>.9?v(1,0,0):v(0,1,0),up=side.addScaledVector(normal,-side.dot(normal)).normalize(),right=up.clone().cross(normal)
    const n=coarse?6:16,m=coarse?3:6,rows=[]
    for(let i=0;i<n;i++) {
      const a=TAU*i/n,out=right.clone().multiplyScalar(cos(a)).addScaledVector(up,sin(a)*stretch)
      rows.push(Array.from({length:m+1},(_,j)=>at.clone().addScaledVector(out,radius-wire*cos(TAU*j/m)).addScaledVector(normal,wire*sin(TAU*j/m))))
    }
    weave(rows,colour,[source],true)
  }
  /** Stiff plate with a leather edge, both sides visible. */
  function plate(corners,out,colour,source) {
    for(const s of [1,-1]) {
      const a=corners.map(q=>q.clone().addScaledVector(out,s*.004)),n=out.clone().multiplyScalar(s),first=a.map(q=>vertex(q,n,colour,source))[0]
      for(let i=1;i<a.length-1;i++) s*out.z>0===area(corners)>0?index.push(first,first+i,first+i+1):index.push(first,first+i+1,first+i)
    }
  }
  const area=c=>c.reduce((s,q,i)=>{const r=c[(i+1)%c.length];return s+q.x*r.y-r.x*q.y},0)
  return {band,taut,rod,ring,plate,joint,slice,reach,done(part,roughness) {
    const count=p.count,mass=count+pos.length/3,out=new BufferGeometry()
    const join=(source,extra,Type)=>{
      const data=new Type(mass*source.itemSize)
      for(let i=0;i<count;i++) for(let j=0;j<source.itemSize;j++) data[i*source.itemSize+j]=source.getComponent(i,j)
      data.set(extra,count*source.itemSize)
      return new BufferAttribute(data,source.itemSize)
    }
    out.setAttribute('position',join(p,pos,Float32Array)).setAttribute('normal',join(geo.attributes.normal,nor,Float32Array))
      .setAttribute('color',join(geo.attributes.color,col,Float32Array))
      .setAttribute('skinIndex',join(ids,bone,Uint16Array)).setAttribute('skinWeight',join(weights,blend,Float32Array))
    const faces=new (mass>65535?Uint32Array:Uint16Array)(3*triangles+index.length)
    for(let i=0;i<3*triangles;i++) faces[i]=corners[i]
    index.forEach((k,i)=>{faces[3*triangles+i]=k+count})
    out.setIndex(new BufferAttribute(faces,1))
    carryCoatMaps(out,geo,mass,roughness)
    out.computeBoundingSphere()
    return {...part,geo:out,triangles:faces.length/3}
  }}
}

// One point stands for both sides, two points are taken as they are: first the side of -Z, then that of +Z.
const paired=q=>Array.isArray(q?.[0])
const ending=(q,s)=>paired(q)?new Vector3(...q[s<0?0:1]):new Vector3(q[0],q[1],s*abs(q[2]))
const isPoint=q=>q?.length===3&&q.every(Number.isFinite)

function dress(lod,wear,o) {
  const m=lod.anchors,H=m.height,part=lod.parts[0],coarse=lod.lod===1,t=tailor(lod,part.geo,coarse)
  const point=a=>v().fromArray(a),leather=new Color(o.leather),metal=new Color(o.metal),pad=new Color(o.pad)
  const head=point(m.head),nose=point(m.nose),face=nose.clone().sub(head).normalize(),brow=v(-face.y,face.x,0),X=v(1,0,0),Y=v(0,1,0)
  const length=nose.distanceTo(head),along=(a,b)=>head.clone().addScaledVector(face,a*length).addScaledVector(brow,b*length)
  const has=name=>wear.includes(name),strap=o=>t.band({colour:leather,...o})
  const shoulder=point(m.legs[1][0]),hip=point(m.hips),bit=along(.80,-.17)
  const neckTop=v(m.neck[0]-.012*H,m.neck[1]+.17*H,0),chestLow=v(shoulder.x+.085*H,shoulder.y+.035*H,0)
  const saddleX=m.chest[0]-.27*H,traceY=shoulder.y+.025*H
  if(has('bridle')||has('halter')) {
    strap({name:'noseband',at:along(.62,0),normal:face,width:.020*H,bones:skull})
    // Crown and cheek pieces lie in one leaning plane from the poll to the corner of the mouth.
    const poll=v(head.x-.012*H,head.y+.05*H,0),lean=bit.clone().sub(poll).normalize(),across=v(-lean.y,lean.x,0)
    const at=poll.clone().lerp(bit,.5),cut=t.slice(at,across,skull),low=(has('bridle')?bit:along(.60,-.1)).sub(at).dot(cut.up)-cut.middle[1]
    const end=atan2(low,t.reach(cut,cut.middle,0)*.9)
    const cheeks=strap({name:'cheek pieces',at,normal:across,width:.015*H,bones:skull,from:end,to:PI-end})
strap({name:'throat lash',at:v(head.x-.016*H,m.jaw[1],0),normal:v(1,-.12,0).normalize(),width:.012*H,bones:skull})
    if(has('bridle')) {
      strap({name:'browband',at:along(.16,0),normal:face,width:.017*H,bones:skull,from:-.05*PI,to:1.05*PI})
      for(const s of [1,-1]) {
        const ring=cheeks.point(end,.006)
        if(s>0) bit.set(ring.x,ring.y,abs(ring.z)).addScaledVector(face,.018*H)
        t.ring(v(bit.x,bit.y,s*bit.z),v(0,0,1),.021*H,.0030*H,metal,fixed(4))
        if(o.blinkers) {
          const e=point(m.eyes[s<0?0:1]),c=(a,b,out)=>e.clone().addScaledVector(face,a*H).addScaledVector(brow,b*H).add(v(0,0,s*(out*H)))
          t.plate([c(-.040,-.030,.014),c(.038,-.036,.022),c(.046,0,.034),c(.030,.036,.034),c(-.036,.036,.018)],v(-.3*face.x,-.3*face.y,s).normalize(),leather,fixed(4))
        }
      }
    }
  }
  if(!bit.z) bit.z=.045*H
  if(has('collar')) {
    const run=chestLow.clone().sub(neckTop).normalize()
    const c={name:'collar',at:neckTop.clone().lerp(chestLow,.5),normal:v(-run.y,run.x,0),bones:front,rigid:fixed(2)}
    const fit=strap({...c,colour:pad,width:.072*H,round:.034*H,n:coarse?14:40})
    // Metal hames rest in the groove of the pad and rise above it.
    strap({...c,base:fit.under,colour:metal,width:.016*H,thick:.039*H,from:-.27*PI,to:.43*PI,n:coarse?8:22})
    strap({...c,base:fit.under,colour:metal,width:.016*H,thick:.039*H,from:.57*PI,to:1.27*PI,n:coarse?8:22})
    if(!coarse) for(const a of [.42,.58]) t.ring(fit.point(a*PI,fit.under(a*PI)-fit.reach(a*PI)+.050*H),c.normal,.013*H,.004*H,metal,fixed(2))
  }
  if(has('saddle')||has('girth')) {
    const at=v(saddleX,hip.y,0)
    strap({name:'girth',at,normal:X,width:.030*H,bones:trunk})
    if(has('saddle')) {
      const fit=strap({name:'saddle pad',at,normal:X,width:.075*H,thick:.016*H,bones:trunk,colour:pad,from:.17*PI,to:.83*PI,n:coarse?8:22})
      for(const a of [.41,.59]) t.ring(fit.point(a*PI,.030*H),X,.014*H,.003*H,metal,t.joint(fit.point(a*PI),trunk))
      // Loops that carry the shafts.
      for(const s of [-1,1]) t.ring(v(saddleX,traceY,0).setZ(s*(abs(fit.point(s<0?PI:0).z)+.035*H)),X,.030*H,.006*H,leather,t.joint(fit.point(s<0?PI:0),trunk),1.25)
    }
  }
  if(has('breeching')) {
    const y=hip.y-.055*H
    // In a level plane, angle 0 looks across the body and the quarter turn forwards.
    strap({name:'breeching',at:v(hip.x,y,0),normal:Y,width:.034*H,bones:rear,from:PI,to:TAU,n:coarse?12:36})
    strap({name:'loin strap',at:v(hip.x+.02*H,hip.y,0),normal:X,width:.018*H,bones:rear,from:-.1*PI,to:1.1*PI,n:coarse?10:28})
    t.taut({points:[v(saddleX,hip.y+.5*H,0),v(m.tail[0]+.03*H,m.tail[1]+.02*H,0)].map((q,i)=>i?q:v(saddleX-.03*H,m.tail[1]-.02*H,0)),width:.018*H,bones:trunk,colour:leather,flat:true,n:coarse?6:20})
    for(const s of [-1,1]) t.taut({points:[v(hip.x+.12*H,y,s*.17*H),v(saddleX-.02*H,traceY+.012*H,s*.2*H)],width:.018*H,bones:trunk,colour:leather,n:coarse?3:10})
  }
  if(has('traces')) for(const s of [-1,1]) {
    // From the hames at the height of the shoulder, through the loop, to the vehicle.
    const y=traceY+.085*H,u=(neckTop.y-y)/(neckTop.y-chestLow.y),end=o.traceEnd?ending(o.traceEnd,s):v(m.tail[0]-.12*H,traceY-.06*H,s*.21*H)
    t.taut({points:[v(neckTop.x+(chestLow.x-neckTop.x)*u-.012*H,y,s*.185*H),v(saddleX,traceY-.02*H,s*.2*H),end],width:.022*H,bones:trunk,over:flank,colour:leather})
  }
  if(has('reins')) for(const s of [-1,1]) {
    const terret=v(saddleX,m.tail[1]+.10*H,s*.055*H),end=o.reinEnd?ending(o.reinEnd,s):v(m.tail[0]-.2*H,m.tail[1]+.22*H,s*.05*H)
    t.taut({pin:4,points:[v(bit.x-.018*H,bit.y,s*bit.z),v(m.neck[0]+.08*H,m.neck[1]+.12*H,s*.13*H),terret],width:.013*H,thick:.0025,bones:front,colour:leather})
    // It lies over the croup, also where it runs down to a low or distant hold.
    t.taut({points:[terret,end],width:.013*H,thick:.0025,bones:trunk,over:flank,gap:.012,n:coarse?8:28,colour:leather})
  }
  if(o.traceEnd&&o.swingletree) {
    // The traces hook on just inside its tips, a ring in the middle takes the hook of the vehicle.
    const a=ending(o.traceEnd,-1),b=ending(o.traceEnd,1),mid=a.clone().lerp(b,.5),over=b.clone().sub(a).setLength(.04*H),held=t.joint(mid,trunk)
    t.rod(a.sub(over),b.add(over),.020*H,new Color(o.wood),held)
    t.ring(mid.add(v(-.03*H,0,0)),Y,.020*H,.0045*H,metal,held)
  }
  if(o.poleEnd) {
    // From the foot of the collar to the tip of the pole. It slackens when the head of the pole comes closer.
    const from=v(chestLow.x+.055*H,chestLow.y+.02*H,0),to=point(o.poleEnd),tail=t.joint(v(chestLow.x-.05*H,chestLow.y,0),trunk),head=fixed(2)
    t.rod(from,to,.008*H,leather,u=>u<.5?head:tail,.025*H)
    if(!coarse) t.ring(to,X,.022*H,.004*H,metal,tail)
  }
  const dressed=t.done(part,o.roughness)
  return {...lod,parts:[dressed,...lod.parts.slice(1)],radius:max(lod.radius,dressed.geo.boundingSphere.center.length()+dressed.geo.boundingSphere.radius)}
}

/**
 * Returns a copy of an equid that wears tack. The original stays as it is, the material is shared.
 * Apply addCloseDetail first if both are wanted. Release it with disposeHarness.
 */
export function addHarness(model,{set='shafts',leather=0x241a14,metal=0xa8823c,pad=0x15110f,wood=0x7a5c3a,blinkers=true,traceEnd,reinEnd,poleEnd,swingletree=false}={}) {
  if(!model?.parts||!harnessKeys.includes(model.key)) throw new TypeError('Expected a horse, pony, donkey or mule')
  if(typeof set==='string'?!Object.hasOwn(harnessSets,set):!Array.isArray(set)) throw new RangeError('Unknown harness: '+set)
  const wear=typeof set==='string'?harnessSets[set]:set,known=new Set(Object.values(harnessSets).flat())
  for(const name of wear) if(!known.has(name)) throw new RangeError('Unknown harness part: '+name)
  for(const q of [traceEnd,reinEnd]) if(q!=null&&!isPoint(q)&&!(q.length===2&&q.every(isPoint))) throw new RangeError('Expected [x, y, z] in metres, or two of them')
  if(poleEnd!=null&&!isPoint(poleEnd)) throw new RangeError('Expected poleEnd as [x, y, z] in metres')
  if(poleEnd!=null&&!wear.includes('collar')) throw new RangeError('poleEnd needs a collar')
  if(swingletree&&!(traceEnd&&wear.includes('traces'))) throw new RangeError('A swingletree needs traces and traceEnd')
  if(model.parts[0].geo.attributes.uv) throw new TypeError('Textured models cannot wear a harness yet')
  const o={leather,metal,pad,wood,blinkers,traceEnd,reinEnd,poleEnd,swingletree,roughness:model.parts[0].mat.roughness??1},out=dress(model,wear,o)
  if(model.distant) out.distant=dress(model.distant,wear,o)
  if(model.close) out.close=dress(model.close,wear,o)
  return out
}

/** Releases the geometry of one harnessed copy. The coat it was made from and the shared material stay. */
export function disposeHarness(model) {
  for(const lod of [model,model.distant,model.close]) lod?.parts[0].geo.dispose()
}
