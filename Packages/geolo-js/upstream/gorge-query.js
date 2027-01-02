// Index contiguous triangle runs without copying the section's mesh buffers.
// Recreate the query when a section is rebuilt or its positions are changed.
const RUN_TRIANGLES=64
const emptyBounds=()=>[Infinity,Infinity,Infinity,-Infinity,-Infinity,-Infinity]

function extend(bounds,x,y,z) {
  if(x<bounds[0])bounds[0]=x
  if(y<bounds[1])bounds[1]=y
  if(z<bounds[2])bounds[2]=z
  if(x>bounds[3])bounds[3]=x
  if(y>bounds[4])bounds[4]=y
  if(z>bounds[5])bounds[5]=z
}

function merge(a,b) {
  for(let k=0;k<3;k++) {
    a[k]=Math.min(a[k],b[k])
    a[k+3]=Math.max(a[k+3],b[k+3])
  }
}

function meshData(mesh) {
  const p=mesh?.positions,i=mesh?.indices
  if(!p||!i||!Number.isSafeInteger(p.length)||!Number.isSafeInteger(i.length)||
     p.length%3||i.length%3)throw RangeError('Expected indexed gorge mesh buffers')
  return {p,i}
}

function indexRange(mesh,part,start,count) {
  const {p,i}=mesh
  if(!Number.isSafeInteger(start)||!Number.isSafeInteger(count)||start<0||count<0||
     start%3||count%3||start+count>i.length)throw RangeError('Invalid gorge triangle range')
  const bounds=emptyBounds(),runs=[]
  const end=start+count
  for(let first=start;first<end;first+=RUN_TRIANGLES*3) {
    const last=Math.min(end,first+RUN_TRIANGLES*3),box=emptyBounds()
    for(let n=first;n<last;n++) {
      const v=i[n]
      if(!Number.isSafeInteger(v)||v<0||v>=p.length/3)throw RangeError('Invalid gorge vertex index')
      const x=p[3*v],y=p[3*v+1],z=p[3*v+2]
      if(!Number.isFinite(x)||!Number.isFinite(y)||!Number.isFinite(z))throw RangeError('Invalid gorge vertex position')
      extend(box,x,y,z)
    }
    merge(bounds,box)
    runs.push({first,last,box})
  }
  return {mesh,part,bounds,runs}
}

// Slab intersection with the current nearest distance as the upper bound.
function intersects(box,o,d,limit) {
  let low=0,high=limit
  for(let k=0;k<3;k++) {
    if(d[k]===0) {
      if(o[k]<box[k]||o[k]>box[k+3])return false
    }else {
      const a=(box[k]-o[k])/d[k],b=(box[k+3]-o[k])/d[k]
      low=Math.max(low,Math.min(a,b));high=Math.min(high,Math.max(a,b))
      if(low>high)return false
    }
  }
  return true
}

// Two-sided triangle intersection keeps the undersides of overhangs hittable.
// The returned normal follows the triangle winding, including from below.
function triangleHit(p,i,k,o,d,limit) {
  const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
  const ax=p[a],ay=p[a+1],az=p[a+2]
  const ux=p[b]-ax,uy=p[b+1]-ay,uz=p[b+2]-az
  const vx=p[c]-ax,vy=p[c+1]-ay,vz=p[c+2]-az
  const nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx
  const den=nx*d[0]+ny*d[1]+nz*d[2]
  const area=Math.hypot(nx,ny,nz)
  if(!area||Math.abs(den)<=area*1e-12)return -1
  const distance=(nx*(ax-o[0])+ny*(ay-o[1])+nz*(az-o[2]))/den
  if(distance<0||distance>limit)return -1
  const x=o[0]+distance*d[0],y=o[1]+distance*d[1],z=o[2]+distance*d[2]
  const wx=x-ax,wy=y-ay,wz=z-az
  // Project onto the dominant normal axis for stable barycentric coordinates.
  const xx=Math.abs(nx),yy=Math.abs(ny),zz=Math.abs(nz)
  let s,t,det
  if(xx>=yy&&xx>=zz) {
    det=nx;s=wy*vz-wz*vy;t=uy*wz-uz*wy
  }else if(yy>=zz) {
    det=ny;s=wz*vx-wx*vz;t=uz*wx-ux*wz
  }else {
    det=nz;s=wx*vy-wy*vx;t=ux*wy-uy*wx
  }
  const u=s/det,v=t/det,eps=1e-10
  if(u< -eps||v< -eps||u+v>1+eps)return -1
  return distance
}

function hitRecord(p,i,k,o,d,distance,part) {
  const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
  const ux=p[b]-p[a],uy=p[b+1]-p[a+1],uz=p[b+2]-p[a+2]
  const vx=p[c]-p[a],vy=p[c+1]-p[a+1],vz=p[c+2]-p[a+2]
  const nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx
  const area=Math.hypot(nx,ny,nz)
  return {distance,point:[o[0]+distance*d[0],o[1]+distance*d[1],o[2]+distance*d[2]],
    normal:[nx/area,ny/area,nz/area],part,triangle:k/3}
}

function vector(v,name) {
  if(!Array.isArray(v)||v.length!==3||!Number.isFinite(v[0])||!Number.isFinite(v[1])||!Number.isFinite(v[2]))throw RangeError(name+' must be a finite XYZ tuple')
}

/** Query the play-facing triangles and bed of one immutable gorge section.
 * The triangle number indexes the full rock or bed index buffer in triples.
 */
export function createGorgeQuery(section) {
  const rock=meshData(section?.rock),bed=meshData(section?.bed)
  if(!Array.isArray(section.rock.ranges))throw RangeError('Expected gorge rock ranges')
  const ranges=[]
  for(const r of section.rock.ranges) {
    if(!r||typeof r.id!=='string'||!Number.isSafeInteger(r.count)||r.count<0||r.count%3||
       !Number.isSafeInteger(r.visible)||r.visible<0||r.visible>r.count||
       r.start+r.count>rock.i.length)throw RangeError('Invalid gorge rock range')
    ranges.push(indexRange(rock,r.id,r.start,r.visible))
  }
  ranges.push(indexRange(bed,'bed',0,bed.i.length))
  const d=[0,0,0]
  return {
    raycast(origin,direction,maxDistance=Infinity) {
      vector(origin,'origin');vector(direction,'direction')
      if(!(typeof maxDistance==='number'&&maxDistance>=0))throw RangeError('maxDistance must be nonnegative')
      const scale=Math.max(Math.abs(direction[0]),Math.abs(direction[1]),Math.abs(direction[2]))
      if(!scale)throw RangeError('direction must be nonzero')
      for(let k=0;k<3;k++)d[k]=direction[k]/scale
      const length=Math.hypot(d[0],d[1],d[2])
      for(let k=0;k<3;k++)d[k]/=length
      let nearest=-1,nearestRange,limit=maxDistance
      for(const range of ranges) {
        const {mesh:{p,i},bounds,runs}=range
        if(!runs.length||!intersects(bounds,origin,d,limit))continue
        for(const {first,last,box} of runs) {
          if(!intersects(box,origin,d,limit))continue
          for(let k=first;k<last;k+=3) {
            const distance=triangleHit(p,i,k,origin,d,limit)
            if(distance>=0&&(nearest<0||distance<limit)) {
              nearest=k;nearestRange=range;limit=distance
            }
          }
        }
      }
      if(nearest<0)return null
      const {mesh:{p,i},part}=nearestRange
      return hitRecord(p,i,nearest,origin,d,limit,part)
    }
  }
}
