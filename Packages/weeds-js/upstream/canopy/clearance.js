// Change of direction in radians times radius / mean internode length.
// A thicker branch needs a longer run for the same turn. These are shape
// controls. Insertion angles of side branches are a separate measurement.
export const bendLimit={oak:.060,beech:.038,lime:.045,hornbeam:.045}
export const bendSpan=r=>Math.max(.7,Math.min(2.1,33*r))
export const lengthOf=(a,b)=>Math.sqrt((a.x-b.x)**2+(a.y-b.y)**2+(a.z-b.z)**2)
export const headingDot=(a,b,c,d)=>(b.x-a.x)*(d.x-c.x)+(b.y-a.y)*(d.y-c.y)+(b.z-a.z)*(d.z-c.z)

// Structural wood is a grid of overlapping, round-ended segments.
// Compare the whole shoot segment with the solid, including both ends.
// Looking only at bud positions misses a wire going right through a limb.
export const solidRadius=.020
const clamp=x=>Math.max(0,Math.min(1,x))
const cell=x=>Math.floor(x/.64)
const key=(x,y,z)=>(x*4096+y)*4096+z

function buckets(a,b,r,each){
  const x1=cell(Math.max(a.x,b.x)+r),y1=cell(Math.max(a.y,b.y)+r),z1=cell(Math.max(a.z,b.z)+r)
  for(let x=cell(Math.min(a.x,b.x)-r);x<=x1;x++)
    for(let y=cell(Math.min(a.y,b.y)-r);y<=y1;y++)
      for(let z=cell(Math.min(a.z,b.z)-r);z<=z1;z++)each(key(x,y,z))
}

export function solidWood(nodes,radius=solidRadius){
  const cells=new Map(),active=[0]
  for(let i=0;i<active.length;i++)for(const child of nodes[active[i]].kids)active.push(child)
  // Hold a structural fork as well as both ends of each solid segment.
  const fixed=new Uint8Array(nodes.length)
  for(let j=active.length-1;j>=0;j--){
    const i=active[j],n=nodes[i]
    if(fixed[i]||n.radius>=radius){
      fixed[i]=1
      if(n.parent>=0)fixed[n.parent]=1
    }
  }
  for(let j=0;j<active.length;j++){
    const i=active[j],a=nodes[i]
    for(const k of a.kids){
      const b=nodes[k]
      if(!fixed[k])continue
      const x=b.x-a.x,y=b.y-a.y,z=b.z-a.z
      const r=Math.max(b.radius,Math.min(a.radius,1.08*b.radius))+.004
      const piece={i,k,a,x,y,z,r,len:x*x+y*y+z*z,seen:-1}
      buckets(a,b,r,id=>{
        if(!cells.has(id))cells.set(id,[])
        cells.get(id).push(piece)
      })
    }
  }
  let stamp=0
  function nearby(a,b,r){
    const hits=[]
    stamp++
    buckets(a,b,r,k=>{
      const list=cells.get(k)
      if(list)for(const piece of list){
        if(piece.seen===stamp)continue
        piece.seen=stamp
        hits.push(piece)
      }
    })
    return hits
  }
  return {nearby,fixed}
}

// Closest points on two finite segments. Also covers a point query,
// parallel axes, and a degenerate segment at the end of a stub.
export function contact(a,b,v,r=0){
  const dx=b.x-a.x,dy=b.y-a.y,dz=b.z-a.z
  const x=a.x-v.a.x,y=a.y-v.a.y,z=a.z-v.a.z
  const A=dx*dx+dy*dy+dz*dz,B=dx*v.x+dy*v.y+dz*v.z,C=v.len
  const D=dx*x+dy*y+dz*z,E=v.x*x+v.y*y+v.z*z
  const det=A*C-B*B
  let t=det>1e-14?clamp((B*E-C*D)/det):0,u=C?(E+B*t)/C:0
  if(u<0||u>1||!C){
    u=clamp(u)
    t=A?clamp((B*u-D)/A):0
  }
  const X=x+t*dx-u*v.x,Y=y+t*dy-u*v.y,Z=z+t*dz-u*v.z
  const d2=X*X+Y*Y+Z*Z
  const limit=r+v.r
  if(d2>=limit*limit)return null
  return {x:X,y:Y,z:Z,t,d:Math.sqrt(d2),limit,v}
}

function separate(a,b,hit,free){
  const u=free?1-hit.t:0,v=hit.t
  let {x,y,z,d}=hit
  // At an exact crossing the shortest vector is zero. Push along
  // the normal of the two axes (any perpendicular for parallel axes).
  if(d<1e-8){
    const p=hit.v
    x=p.y*(b.z-a.z)-p.z*(b.y-a.y)
    y=p.z*(b.x-a.x)-p.x*(b.z-a.z)
    z=p.x*(b.y-a.y)-p.y*(b.x-a.x)
    d=Math.hypot(x,y,z)
    if(d<1e-8){
      x=-p.y;y=p.x;z=0;d=Math.hypot(x,y)
      if(!d){x=1;d=1}
    }
  }
  const step=Math.min(.075,(hit.limit+.002-hit.d)/(u*u+v*v||1))/d
  a.x+=x*u*step;a.y+=y*u*step;a.z+=z*u*step
  b.x+=x*v*step;b.y+=y*v*step;b.z+=z*v*step
}

// First allow the smaller branches to dodge scaffolds. Then hold those
// branches still and fit the twigs to them. Relax only affected axes, with
// both neighbours sharing the correction so they can bend round a limb.
export function avoidWood(nodes,kind,axes){
  const owner=new Array(nodes.length)
  for(const {line} of axes)for(let k=1;k<line.length;k++)owner[line[k]]=line
  const lines=axes.map(b=>b.line)
  for(const radius of [.032,solidRadius]){
    const wood=solidWood(nodes,radius),todo=new Set()
    const free=i=>!wood.fixed[i]&&!nodes[i].dead&&nodes[i].order>0
    const mark=i=>{
      todo.add(owner[i])
      for(const k of nodes[i].kids)todo.add(owner[k])
    }
    for(let round=0;round<160;round++){
      let changed=false
      for(const line of round?todo:lines)for(let j=1;j<line.length;j++){
        const i=line[j],b=nodes[i],a=nodes[b.parent],r=b.radius
        if(!free(i)||b.sprout)continue
        // Trimming can change which of two daughters is the continuation.
        if(!round&&j>1){
          const p=nodes[line[j-2]],u=lengthOf(p,a),v=lengthOf(a,b)
          const limit=Math.min(.59,(u+v)*.5*bendLimit[kind]/a.radius)
          if(headingDot(p,a,a,b)<Math.cos(limit+.0006)*u*v)todo.add(line)
        }
        // Share the detour along the daughter. Do not trade a clear
        // path into the fork for a very long straight next internode.
        if(!b.ahead){
          const l=lengthOf(a,b)
          if(l>.46){
            const t=1-.45/l
            b.x+=(a.x-b.x)*t;b.y+=(a.y-b.y)*t;b.z+=(a.z-b.z)*t
            mark(i)
            changed=true
          }
        }
        for(const v of wood.nearby(a,b,r)){
          let hit=contact(a,b,v,r)
          if(!hit)continue
          if(!free(b.parent)&&contact(a,a,v,r)){
            // A branch starts inside its own collar and must emerge.
            hit=contact(b,b,v,r)
            if(!hit)continue
            hit.t=1
          }
          separate(a,b,hit,free(b.parent))
          if(free(b.parent))mark(b.parent)
          mark(i)
          changed=true
        }
      }
      for(const line of todo){
        for(let i=1;i<line.length-1;i++){
          const a=nodes[line[i-1]],b=nodes[line[i]],c=nodes[line[i+1]]
          if(!b.order||b.dead||!free(line[i+1]))continue
          const u=lengthOf(a,b),v=lengthOf(b,c)
          if(u*v<1e-10)continue
          const limit=Math.min(.59,(u+v)*.5*bendLimit[kind]/b.radius)
          const cosine=headingDot(a,b,b,c)/(u*v)
          if(cosine>=Math.cos(limit+.0006))continue
          const strength=1.18*(1-limit/Math.acos(Math.max(-1,cosine)))
          const x=strength*((a.x+c.x)*.5-b.x),y=strength*((a.y+c.y)*.5-b.y),z=strength*((a.z+c.z)*.5-b.z)
          const shift=(j,s)=>{
            const n=nodes[line[j]]
            n.x+=x*s;n.y+=y*s;n.z+=z*s
            mark(line[j])
          }
          if(free(line[i])){
            shift(i,.61)
            if(free(line[i-1]))shift(i-1,-.3)
            shift(i+1,-.5)
          }else shift(i+1,-1.7)
          changed=true
        }
        // Open a tight return by adjusting the exit tangent, leaving
        // the middle of the detour clear of the obstacle.
        for(let i=1;i<line.length-1;i++){
          const a=nodes[line[i-1]],b=nodes[line[i]]
          if(!b.order||b.dead||b.sprout)continue
          const u=lengthOf(a,b)
          let arc=u
          for(let j=i+1;j<line.length;j++){
            const c=nodes[line[j-1]],d=nodes[line[j]],v=lengthOf(c,d)
            arc+=v
            if(arc>bendSpan(b.radius)||d.dead)break
            if(!free(line[j])||arc<=1.24*lengthOf(a,d)&&headingDot(a,b,c,d)>=-.375*u*v)continue
            d.x+=(b.x-a.x-(d.x-c.x))*.085
            d.y+=(b.y-a.y-(d.y-c.y))*.085
            d.z+=(b.z-a.z-(d.z-c.z))*.085
            mark(line[j])
            changed=true
            break
          }
        }
      }
      if(!changed)break
    }
  }
}
