// Piecewise-linear height grid. Use the same diagonal as the host terrain mesh.
export function heightAt(grid,x,z) {
  if(!grid) return 0
  if(isPatch(grid)) return patchHeight(grid,x,z)
  const {origin,step,rows}=grid
  const u=Math.max(0,Math.min(rows[0].length-1,(x-origin[0])/step[0]))
  const v=Math.max(0,Math.min(rows.length-1,(z-origin[1])/step[1]))
  const a=Math.min(rows[0].length-2,Math.floor(u)), b=Math.min(rows.length-2,Math.floor(v))
  const s=u-a,t=v-b,L=rows[b],H=rows[b+1]
  return s+t<=1 ? L[a]*(1-s-t)+L[a+1]*s+H[a]*t :
    H[a+1]*(s+t-1)+L[a+1]*(1-t)+H[a]*(1-s)
}

// Coordinates are rotated so Y points across a cleft. At each projected
// intersection the constraint is wallY vs. shift + width * stoneY. Solving
// the two active constraints seats the stone on both walls, including cases
// where the contact lies strictly inside an edge of each triangle.
export function fitAcross(left,right,stone) {
  const constraints=up=>{
    const list=[]
    overlap(faces(stone,null),triangleIndex(faces(up?left:right,null)),(x,z,h,y)=>list.push({x,z,h,y}))
    if(!list.length)throw RangeError('Chock has no opposing wall')
    return list
  }
  const lower=constraints(true),upper=constraints(false)
  const limit=(points,scale,sign)=>{
    let best=-Infinity,active
    for(const p of points){
      const offset=sign*(p.h-p.y*scale)
      if(offset>best){best=offset;active=p}
    }
    return active
  }
  let scale=1
  for(let i=0;i<24;i++){
    const a=limit(lower,scale,1),b=limit(upper,scale,-1)
    const gap=b.h-a.h-scale*(b.y-a.y)
    if(Math.abs(gap)<1e-7&&scale>0)return {scale,shift:a.h-scale*a.y,left:a,right:b}
    scale=(b.h-a.h)/(b.y-a.y)
    if(!(scale>0&&Number.isFinite(scale)))break
  }
  throw RangeError('No room for a chock at this height')
}

// An indexed Y-up surface keeps the host's own triangles. It must have one
// height per XZ position. Points outside it or in a hole return NaN.
export const isPatch=grid=>!!grid?.indices
const patches=new WeakMap()

export function checkPatch(patch) {
  const {positions:p,indices:i}=patch??{}
  if(!p||!i||p.length<9||p.length%3||!i.length||i.length%3)throw RangeError('Invalid terrain patch')
  for(let k=0;k<p.length;k++)if(!Number.isFinite(p[k]))throw RangeError('Invalid terrain patch position')
  for(let k=0;k<i.length;k++)if(!(Number.isInteger(i[k])&&i[k]>=0&&i[k]<p.length/3))throw RangeError('Invalid terrain patch index')
}

function patchIndex(patch) {
  if(!patches.has(patch)) {
    const {positions:p,indices:i}=patch,list=[]
    for(let k=0;k<i.length;k+=3) {
      const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
      list.push(triangle(p[a],p[a+1],p[a+2],p[b],p[b+1],p[b+2],p[c],p[c+1],p[c+2]))
    }
    patches.set(patch,{index:triangleIndex(list),buffer:[],probe:new Array(13).fill(0)})
  }
  return patches.get(patch)
}

function patchHeight(patch,x,z) {
  const {index,buffer,probe}=patchIndex(patch)
  probe[9]=probe[10]=x;probe[11]=probe[12]=z
  for(const id of candidates(probe,index,buffer)) {
    const t=index.triangles[id]
    if(x<t[9]-1e-9||x>t[10]+1e-9||z<t[11]-1e-9||z>t[12]+1e-9)continue
    const y=sample(t,x,z)
    if(y!==undefined)return y
  }
  return NaN
}

// Share of a convex footprint that lies above supplied triangles.
function patchCoverage(patch,footprint) {
  const size=poly=>{
    let a=0
    for(let k=0;k<poly.length;k++){const [x,z]=poly[k],[u,v]=poly[(k+1)%poly.length];a+=x*v-u*z}
    return Math.abs(a)/2
  }
  const total=size(footprint)
  if(!total)return 1
  let covered=0
  const xs=footprint.map(p=>p[0]),zs=footprint.map(p=>p[1])
  const x0=Math.min(...xs),x1=Math.max(...xs),z0=Math.min(...zs),z1=Math.max(...zs)
  for(const t of patchIndex(patch).index.triangles) {
    if(t[9]>x1||t[10]<x0||t[11]>z1||t[12]<z0)continue
    let poly=[[t[0],t[2]],[t[3],t[5]],[t[6],t[8]]]
    for(let k=0;k<footprint.length&&poly.length;k++) {
      const [a,b]=footprint[k],[c,d]=footprint[(k+1)%footprint.length],out=[]
      const side=([x,z])=>(c-a)*(z-b)-(d-b)*(x-a)
      for(let j=0;j<poly.length;j++) {
        const p=poly[j],q=poly[(j+1)%poly.length],s=side(p),r=side(q)
        if(s>=0)out.push(p)
        if(s>=0!==r>=0)out.push([p[0]+(q[0]-p[0])*s/(s-r),p[1]+(q[1]-p[1])*s/(s-r)])
      }
      poly=out
    }
    if(poly.length>2)covered+=size(poly)
  }
  return Math.min(1,covered/total)
}

export function hull(points) {
  const turn=([x,z],[a,b],[c,d])=>(a-x)*(d-z)-(b-z)*(c-x)
  const half=list=>{
    const out=[]
    for(const p of list) {
      while(out.length>=2 && turn(out.at(-2),out.at(-1),p)<=0) out.pop()
      out.push(p)
    }
    out.pop()
    return out
  }
  points=points.slice().sort((p,q)=>p[0]-q[0]||p[1]-q[1])
  return half(points).concat(half(points.reverse()))
}

// Evaluate the polygon and its outer apron directly in metres. Callers
// choose raster dimensions and can union overlapping masks with max().
export function sampleMask({footprint,contactFootprints,depth,apron},x,z) {
  if(contactFootprints){
    let depression=0,gravel=0
    for(const outline of contactFootprints){
      const mask=sampleMask({footprint:outline,depth,apron},x,z)
      depression=Math.max(depression,mask.depression)
      gravel=Math.max(gravel,mask.gravel)
    }
    return {depression,gravel}
  }
  let distance=Infinity,inside=true
  for(let i=0;i<footprint.length;i++) {
    const [a,b]=footprint[i],[c,d]=footprint[(i+1)%footprint.length]
    const u=c-a,v=d-b
    if(u*(z-b)<v*(x-a))inside=false
    const t=Math.max(0,Math.min(1,((x-a)*u+(z-b)*v)/(u*u+v*v||1)))
    distance=Math.min(distance,Math.hypot(x-a-u*t,z-b-v*t))
  }
  const fade=apron>0?Math.max(0,1-distance/apron):0
  return {depression:inside?depth*(1-fade*fade):0,gravel:fade}
}

// Triangles use one packed record: A xyz, B xyz, C xyz, projected AABB.
function triangle(ax,ay,az,bx,by,bz,cx,cy,cz) {
  return [ax,ay,az,bx,by,bz,cx,cy,cz,
    Math.min(ax,bx,cx),Math.max(ax,bx,cx),Math.min(az,bz,cz),Math.max(az,bz,cz)]
}

// Vertical intersection with a triangle, expressed in projected barycentrics.
function sample(t,x,z) {
  const u=t[3]-t[0],v=t[5]-t[2],s=t[6]-t[0],q=t[8]-t[2]
  const d=u*q-v*s
  if(Math.abs(d)<1e-14) return
  const b=((x-t[0])*q-(z-t[2])*s)/d,c=(u*(z-t[2])-v*(x-t[0]))/d
  if(b>=-1e-8 && c>=-1e-8 && b+c<=1+1e-8) return t[1]+b*(t[4]-t[1])+c*(t[7]-t[1])
}

function faces({positions:p,indices:i},up) {
  const result=[]
  for(let f=0;f<i.length;f+=3) {
    const a=3*i[f],b=3*i[f+1],c=3*i[f+2]
    const ax=p[a],ay=p[a+1],az=p[a+2],bx=p[b],by=p[b+1],bz=p[b+2],cx=p[c],cy=p[c+1],cz=p[c+2]
    const positive=((bz-az)*(cx-ax)-(bx-ax)*(cz-az))>0
    if(up===null||positive===up) result.push(triangle(ax,ay,az,bx,by,bz,cx,cy,cz))
  }
  return result
}

// Resolution and per-triangle coverage are capped; oversized faces use the
// overflow path so spatial indexing cannot grow with an outlier's footprint.
function triangleIndex(triangles) {
  const count=triangles.length
  if(count<64) return {triangles,bins:null,marks:null}
  let minX=Infinity,maxX=-Infinity,minZ=Infinity,maxZ=-Infinity
  for(const t of triangles) {
    minX=Math.min(minX,t[9]);maxX=Math.max(maxX,t[10])
    minZ=Math.min(minZ,t[11]);maxZ=Math.max(maxZ,t[12])
  }
  const spanX=Math.max(1e-9,maxX-minX),spanZ=Math.max(1e-9,maxZ-minZ)
  const resolution=Math.max(4,Math.min(128,Math.ceil(Math.sqrt(count))))
  let nx=Math.max(4,Math.min(128,Math.round(resolution*Math.sqrt(spanX/spanZ))))
  let nz=Math.max(4,Math.min(128,Math.round(resolution*Math.sqrt(spanZ/spanX))))
  if(nx*nz>16384) {
    const factor=Math.sqrt(16384/(nx*nz))
    nx=Math.max(4,Math.floor(nx*factor));nz=Math.max(4,Math.floor(nz*factor))
  }
  const cellX=spanX/nx,cellZ=spanZ/nz,bins=new Array(nx*nz),overflow=[]
  const ix=x=>Math.max(0,Math.min(nx-1,Math.floor((x-minX)/cellX)))
  const iz=z=>Math.max(0,Math.min(nz-1,Math.floor((z-minZ)/cellZ)))
  for(let id=0;id<count;id++) {
    const t=triangles[id],x0=ix(t[9]),x1=ix(t[10]),z0=iz(t[11]),z1=iz(t[12])
    if((x1-x0+1)*(z1-z0+1)>48) {overflow.push(id);continue}
    for(let x=x0;x<=x1;x++) for(let z=z0;z<=z1;z++) {
      const key=x*nz+z
      ;(bins[key]??=[]).push(id)
    }
  }
  if(overflow.length>count*.3) return {triangles,bins:null,marks:null}
  return {triangles,bins,overflow,minX,maxX,minZ,maxZ,nx,nz,cellX,cellZ,marks:new Uint32Array(count),stamp:0}
}

function candidates(t,index,out) {
  const list=index.triangles,n=list.length
  out.length=0
  if(!index.bins) {
    for(let i=0;i<n;i++) out.push(i)
    return out
  }
  if(t[10]<index.minX||t[9]>index.maxX||t[12]<index.minZ||t[11]>index.maxZ) return out
  let x0=Math.max(0,Math.min(index.nx-1,Math.floor((t[9]-index.minX)/index.cellX)))
  let x1=Math.max(0,Math.min(index.nx-1,Math.floor((t[10]-index.minX)/index.cellX)))
  let z0=Math.max(0,Math.min(index.nz-1,Math.floor((t[11]-index.minZ)/index.cellZ)))
  let z1=Math.max(0,Math.min(index.nz-1,Math.floor((t[12]-index.minZ)/index.cellZ)))
  if((x1-x0+1)*(z1-z0+1)>48) {
    for(let i=0;i<n;i++) out.push(i)
    return out
  }
  let stamp=++index.stamp
  if(stamp===0xffffffff) {index.marks.fill(0);index.stamp=stamp=1}
  const add=id=>{if(index.marks[id]!==stamp){index.marks[id]=stamp;out.push(id)}}
  for(let x=x0;x<=x1;x++) for(let z=z0;z<=z1;z++) {
    const bin=index.bins[x*index.nz+z]
    if(bin) for(const id of bin) add(id)
  }
  for(const id of index.overflow) add(id)
  if(out.length>n*.7) {
    out.length=0
    for(let i=0;i<n;i++) out.push(i)
    return out
  }
  out.sort((a,b)=>a-b)
  return out
}

// The maximum difference of two linear facets is at a vertex of their
// projected intersection. Edge crossings matter for a slab bridging two rocks.
function overlap(low,high,visit) {
  const tris=high.triangles,buffer=[]
  for(let ai=0;ai<low.length;ai++) {
    const a=low[ai],ids=candidates(a,high,buffer)
    for(const id of ids) {
      const b=tris[id]
      if(a[10]<b[9]||a[9]>b[10]||a[12]<b[11]||a[11]>b[12]) continue
      for(let k=0;k<9;k+=3) {
        const x=a[k],y=a[k+1],z=a[k+2],h=sample(b,x,z)
        if(h!==undefined) visit(x,z,h,y)
      }
      for(let k=0;k<9;k+=3) {
        const x=b[k],y=b[k+1],z=b[k+2],h=sample(a,x,z)
        if(h!==undefined) visit(x,z,y,h)
      }
      for(let i=0;i<3;i++) {
        const k=i*3,n=((i+1)%3)*3,x=a[k],y=a[k+1],z=a[k+2],dx=a[n]-x,dz=a[n+2]-z
        for(let j=0;j<3;j++) {
          const q=j*3,r=((j+1)%3)*3,u=b[q],v=b[q+1],w=b[q+2],du=b[r]-u,dw=b[r+2]-w
          const d=dx*dw-du*dz
          if(Math.abs(d)<1e-14) continue
          const t=((u-x)*dw-(w-z)*du)/d,s=((u-x)*dz-(w-z)*dx)/d
          if(t>0&&t<1&&s>0&&s<1) visit(x+dx*t,z+dz*t,v+s*(b[r+1]-v),y+t*(a[n+1]-y))
        }
      }
    }
  }
}

function terrainFaces(grid,x0,z0,x1,z1) {
  if(isPatch(grid))return patchIndex(grid).index.triangles.filter(t=>t[9]<=x1&&t[10]>=x0&&t[11]<=z1&&t[12]>=z0)
  const {origin:[ox,oz],step:[sx,sz],rows}=grid,columns=rows[0].length,list=[]
  const height=(i,j)=>rows[Math.max(0,Math.min(rows.length-1,j))][Math.max(0,Math.min(columns-1,i))]
  for(let i=Math.floor((x0-ox)/sx);i<=Math.floor((x1-ox)/sx);i++)
    for(let j=Math.floor((z0-oz)/sz);j<=Math.floor((z1-oz)/sz);j++) {
      const ax=ox+i*sx,az=oz+j*sz,bx=ax+sx,cz=az+sz
      const a=height(i,j),b=height(i+1,j),c=height(i,j+1),d=height(i+1,j+1)
      list.push(triangle(ax,a,az,ax,c,cz,bx,b,az),triangle(bx,b,az,ax,c,cz,bx,d,cz))
    }
  return list
}

function hullFlat(points) {
  const n=points.length>>1,order=Array.from({length:n},(_,i)=>i)
  order.sort((a,b)=>points[a*2]-points[b*2]||points[a*2+1]-points[b*2+1]||a-b)
  const turn=(a,b,c)=>(points[b*2]-points[a*2])*(points[c*2+1]-points[a*2+1])-
    (points[b*2+1]-points[a*2+1])*(points[c*2]-points[a*2])
  const half=list=>{
    const out=[]
    for(const p of list){while(out.length>=2&&turn(out.at(-2),out.at(-1),p)<=0)out.pop();out.push(p)}
    out.pop();return out
  }
  const ids=half(order).concat(half(order.slice().reverse()))
  return ids.map(i=>[points[i*2],points[i*2+1]])
}

function parentSurfaces(parents) {
  return parents.map(parent=>({id:parent.id,surface:triangleIndex(faces(parent,true))}))
}

function sweptTerrainBounds(p,spec,limit) {
  const {x=0,z=0,yaw=0}=spec,c=Math.cos(yaw),s=Math.sin(yaw)
  let x0=Infinity,z0=Infinity,x1=-Infinity,z1=-Infinity
  for(let j=0;j<p.length;j+=3) {
    const px=p[j],py=p[j+1],pz=p[j+2]
    const angles=[-limit,limit]
    const root=Math.atan2(-py,px)
    for(let k=-1;k<=1;k++) {const angle=root+k*Math.PI;if(angle>-limit&&angle<limit)angles.push(angle)}
    for(const angle of angles) {
      const a=px*Math.cos(angle)-py*Math.sin(angle),X=x+c*a-s*pz,Z=z+s*a+c*pz
      x0=Math.min(x0,X);x1=Math.max(x1,X);z0=Math.min(z0,Z);z1=Math.max(z1,Z)
    }
  }
  return [x0,z0,x1,z1]
}

function settlePose(geometry,spec,grid,parents,context,trial=false) {
  const {positions:p,indices}=geometry,{x=0,z=0,yaw=0,tilt=0,embed=0}=spec
  for(const [name,value] of [['x',x],['z',z],['embed',embed]])
    if(!Number.isFinite(value)||!Number.isFinite(Math.fround(value)))throw RangeError(name+' must fit within the finite Float32 range')
  const c=Math.cos(yaw),s=Math.sin(yaw),u=Math.cos(tilt),v=Math.sin(tilt)
  const points=trial?null:new Float64Array(p.length/3*2)
  let vertex=0,x0=Infinity,z0=Infinity,x1=-Infinity,z1=-Infinity,bottom=Infinity,top=-Infinity
  let best=-Infinity,contacts=[],contactBuckets=new Map()
  const lifts=trial?new Map():null
  function test(base,X,Z,h,y) {
    const gap=h-y
    // No terrain below this vertex. The remaining contacts decide.
    if(gap!==gap)return
    if(trial) {
      if(gap>(lifts.get(base)??-Infinity))lifts.set(base,gap)
      return
    }
    if(gap>best+1e-6) {
      contacts=[];contactBuckets.clear()
    }
    best=Math.max(best,gap)
    if(gap<best-1e-6) return
    let rows=contactBuckets.get(base)
    if(!rows) contactBuckets.set(base,rows=new Map())
    const ix=Math.floor(X/1e-6),iz=Math.floor(Z/1e-6)
    for(let dx=-1;dx<=1;dx++)for(let dz=-1;dz<=1;dz++) {
      const bucket=rows.get(`${ix+dx},${iz+dz}`)
      if(bucket) for(const id of bucket) {
        const q=contacts[id]
        if(Math.hypot(q.x-X,q.z-Z)<1e-6)return
      }
    }
    const id=contacts.length,key=`${ix},${iz}`,bucket=rows.get(key)
    if(bucket)bucket.push(id);else rows.set(key,[id])
    contacts.push({base,x:X,y:h,z:Z})
  }
  for(let j=0;j<p.length;j+=3,vertex++) {
    const a=p[j]*u-p[j+1]*v,b=p[j+1]*u+p[j]*v,d=p[j+2]
    const X=p[j]=x+c*a-s*d,Z=p[j+2]=z+s*a+c*d
    p[j+1]=b
    x0=Math.min(x0,X);x1=Math.max(x1,X);z0=Math.min(z0,Z);z1=Math.max(z1,Z)
    bottom=Math.min(bottom,b);top=Math.max(top,b)
    if(points){points[vertex*2]=X;points[vertex*2+1]=Z}
    test(null,X,Z,heightAt(grid,X,Z)-embed,b)
  }
  if(grid||parents.length) {
    const underside=faces(geometry,false)
    if(grid) {
      const surface=context.terrain??(context.terrain=triangleIndex(terrainFaces(grid,x0,z0,x1,z1)))
      overlap(underside,surface,(X,Z,h,y)=>test(null,X,Z,h-embed,y))
    }
    for(const parent of context.parents) overlap(underside,parent.surface,(X,Z,h,y)=>test(parent.id,X,Z,h,y))
  }
  if(trial) return lifts
  if(best===-Infinity)throw RangeError('No terrain below '+spec.id)
  for(let j=1;j<p.length;j+=3)p[j]+=best
  const footprint=hullFlat(points)
  return {...(isPatch(grid)?{coverage:patchCoverage(grid,footprint)}:{}),id:spec.id,footprint,bottom:bottom+best,top:top+best,supports:contacts,tilt,
    collision:{min:[x0,bottom+best,z0],max:[x1,top+best,z1]},growth:growthFaces(p,indices,grid),
    ...(spec.mask?{mask:{footprint,depth:embed,apron:spec.apron??.12}}:{})}
}

export function settle(geometry,spec,grid,parents=[]) {
  if(!geometry||!geometry.positions||!spec||typeof spec!=='object')throw RangeError('settle requires geometry.positions and a stone spec')
  const {positions:p}=geometry
  for(const [name,value] of [['yaw',spec.yaw??0],['tilt',spec.tilt??0],['roll',spec.roll??0]])
    if(!Number.isFinite(value))throw RangeError(name+' must be finite')
  // Roll in the local cross-slope plane before fitting the long-axis
  // incline. Repeating the tilt search must not apply the roll twice.
  if(spec.roll) {
    const c=Math.cos(spec.roll),s=Math.sin(spec.roll)
    for(let i=0;i<p.length;i+=3) {
      const y=p[i+1],z=p[i+2]
      p[i+1]=c*y-s*z
      p[i+2]=s*y+c*z
    }
  }
  const context={parents:parentSurfaces(parents)}
  const fallen=parents.length===1&&spec.kind==='slab'
  if((fallen||parents.length===2&&spec.kind==='capstone')&&spec.tilt===undefined) {
    // A fallen slab can bridge the edge of a previous fall and the terrain.
    // Equate independent minimum lifts so neither surface is penetrated.
    const limit=fallen?1.06:.48
    const original=p.slice(),bounds=sweptTerrainBounds(original,spec,limit)
    if(grid) context.terrain=triangleIndex(terrainFaces(grid,...bounds))
    const evaluate=angle=>{
      p.set(original)
      const lifts=settlePose(geometry,{...spec,tilt:angle},grid,parents,context,true)
      const a=lifts.get(parents[0].id),b=lifts.get(fallen?null:parents[1].id)
      if(a===undefined||b===undefined||lifts.get(null)>Math.max(a,b)+1e-6)return NaN
      return a-b
    }
    let angle=0,lo=0,a=evaluate(0)
    if(Math.abs(a)>5e-7)for(const hi0 of [-.48,.48,-limit*.75,limit*.75,-limit,limit]) {
      let hi=hi0,b=evaluate(hi)
      if(!(a*b<=0))continue
      // Safeguarded secant search converges quickly on planar contacts.
      for(let j=0;j<28;j++){
        const weight=j<6?Math.max(.025,Math.min(.975,a/(a-b))):.5
        const t=lo+(hi-lo)*weight,d=evaluate(t)
        if(!Number.isFinite(d))break
        if(Math.abs(d)<6e-7){angle=t;break}
        if(a*d>0){lo=t;a=d}else{hi=t;b=d}
      }
      break
    }
    p.set(original)
    return settlePose(geometry,{...spec,tilt:angle},grid,parents,context)
  }
  return settlePose(geometry,spec,grid,parents,context)
}

function growthFaces(p,indices,grid) {
  const growth=[]
  for(let k=0;k<indices.length;k+=3) {
    const a=3*indices[k],b=3*indices[k+1],d=3*indices[k+2]
    const dx=p[b]-p[a],dy=p[b+1]-p[a+1],dz=p[b+2]-p[a+2]
    const ex=p[d]-p[a],ey=p[d+1]-p[a+1],ez=p[d+2]-p[a+2]
    const ny=dz*ex-dx*ez
    if(ny>.68*Math.hypot(dy*ez-dz*ey,ny,dx*ey-dy*ex) &&
       [a,b,d].every(j=>p[j+1]>heightAt(grid,p[j],p[j+2]))) growth.push(k/3)
  }
  return growth
}

// Fixed bedrock is already in place. Sample intersections with the ground
// on rock edges rather than dropping the whole mass like a loose piece.
export function fixedSurface(geometry,spec,grid) {
  if(!geometry||!geometry.positions||!geometry.indices||!spec||typeof spec!=='object')throw RangeError('fixedSurface requires positions, indices and a surface spec')
  const {positions:p,indices}=geometry
  const min=[Infinity,Infinity,Infinity],max=[-Infinity,-Infinity,-Infinity]
  const points=[],supports=[],sectors=new Set(),offset=new Float32Array(p.length/3)
  // The spanning plan is still useful for broad-phase queries. Only the
  // two roots of an arch should stamp the ground beneath it. Split by
  // pre-placement coordinates so yaw cannot merge the two contacts.
  // A broad hull can fill a karst passage or put a mark directly under
  // a hanging column. Keep one hull per body that crosses the ground.
  const parts=!geometry.collisionBands&&geometry.parts?.length?geometry.parts:null
  const feet=geometry.collisionBands?[[],[]]:parts?parts.map(()=>[]):null
  let part=0
  for(let j=0;j<p.length;j+=3) {
    for(let k=0;k<3;k++){
      min[k]=Math.min(min[k],p[j+k])
      max[k]=Math.max(max[k],p[j+k])
    }
    offset[j/3]=p[j+1]-heightAt(grid,p[j],p[j+2])
    points.push([p[j],p[j+2]])
  }
  for(let k=0;k<indices.length;k++){
    const a=indices[k],b=indices[k%3===2?k-2:k+1]
    if(!(offset[a]<=0&&offset[b]>0))continue
    const key=Math.floor(p[3*a]*2)+','+Math.floor(p[3*a+2]*2)
    if(!feet&&sectors.has(key))continue
    const sample=(axis,t)=>p[3*a+axis]*(1-t)+p[3*b+axis]*t
    let l=0,h=1
    for(let n=0;n<20;n++){
      const t=(l+h)*.5
      if(sample(1,t)>heightAt(grid,sample(0,t),sample(2,t)))h=t
      else l=t
    }
    const x=sample(0,h),z=sample(2,h)
    if(parts){
      while(part+1<parts.length&&parts[part+1].start<=k)part++
      feet[part].push([x,z])
    }else if(feet)feet[geometry.rockPositions[3*a]<0?0:1].push([x,z])
    if(sectors.has(key))continue
    sectors.add(key)
    supports.push({base:null,x,y:sample(1,h),z})
  }
  const footprint=hull(points)
  const contact=feet?{contactFootprints:feet.filter(points=>points.length>=3).map(hull).filter(poly=>poly.length>=3)}:{}
  return {...contact,...(isPatch(grid)?{coverage:patchCoverage(grid,footprint)}:{}),id:spec.id,footprint,supports,collision:{min,max},bottom:min[1],top:max[1],
    growth:growthFaces(p,indices,grid),
    ...(spec.mask?{mask:{footprint,...contact,depth:spec.embed??.1,apron:spec.apron??.35}}:{})}
}
