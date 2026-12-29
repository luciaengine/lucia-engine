import {auditMesh} from './landscaping-field.js'

// Endpoint quadrics for closed, consistently wound triangular surfaces.
// A corner is the outgoing half edge of exactly one face. The incident
// lists therefore also enumerate a vertex's neighbours, without a pair
// hash, reference objects, or searching a global edge heap.
const next=c=>c%3===2?c-2:c+1
const prev=c=>c%3===0?c+2:c-1

function protect(p,cut,ids,sparse) {
  const limits=[Infinity,-Infinity,Infinity,-Infinity,Infinity,-Infinity]
  const locked=new Uint8Array(p.length/3)
  for(let k=0;k<p.length;k+=3)for(let a=0;a<3;a++){
    limits[2*a]=Math.min(limits[2*a],p[k+a])
    limits[2*a+1]=Math.max(limits[2*a+1],p[k+a])
  }
  const pinned=new Uint8Array(6)
  for(let k=0;k<p.length;k+=3){
    if(cut&&!sparse&&Math.abs(p[k+2])<1e-6)locked[k/3]=2
    else for(let a=0;a<6;a++)if((!sparse||!pinned[a])&&p[k+(a>>1)]===limits[a]){
      locked[k/3]=1;pinned[a]=1
    }
  }
  if(ids!=null){
    if(!(ids instanceof Uint32Array))throw TypeError('Expected locked vertex IDs')
    for(const id of ids){
      if(id>=locked.length)throw RangeError('Locked vertex outside the mesh')
      // Do not collapse neighbours onto a fracture. That could turn an
      // exterior triangle into an extra triangle with three seam vertices.
      locked[id]=2
    }
  }
  return locked
}

function addPlane(q,k,x,y,z,w) {
  k*=6
  q[k]+=x*x*w;q[k+1]+=y*y*w;q[k+2]+=z*z*w
  q[k+3]+=2*x*y*w;q[k+4]+=2*y*z*w;q[k+5]+=2*z*x*w
}

// Interior points may move onto the section rim, never the reverse.
// The open side of a detached slice and the wall share this convention.
function sectionZones(p,i) {
  const zone=new Uint8Array(p.length/3)
  for(let k=0;k<zone.length;k++)if(Math.abs(p[k*3+2])<1e-6)zone[k]=1
  for(let k=0;k<i.length;k+=3) {
    if(zone[i[k]]&&zone[i[k+1]]&&zone[i[k+2]])continue
    for(let j=k;j<k+3;j++)if(zone[i[j]])zone[i[j]]=2
  }
  return zone
}

// Visit one ring at a time. Every incident plane contains its endpoint,
// so the homogeneous error of moving u to v uses only six coefficients.
function rank(p,i,count,locked,head,link,q,buckets,chain,targets,section,priority) {
  q.fill(0);head.fill(-1);buckets.fill(-1)
  for(let k=0;k<count;k+=3){
    const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
    const x=p[b]-p[a],y=p[b+1]-p[a+1],z=p[b+2]-p[a+2]
    const u=p[c]-p[a],v=p[c+1]-p[a+1],w=p[c+2]-p[a+2]
    const X=y*w-z*v,Y=z*u-x*w,Z=x*v-y*u
    const weight=.5/Math.sqrt(X*X+Y*Y+Z*Z+1e-28)
    for(let n=k;n<k+3;n++){
      const vertex=i[n]
      link[n]=head[vertex];head[vertex]=n
      addPlane(q,vertex,X,Y,Z,weight)
    }
  }
  // Linear buckets lose precision near the bottom of the cost range.
  // Sort positive IEEE-754 costs by exponent and four mantissa bits.
  const key=new Float32Array(1),bits=new Uint32Array(key.buffer)
  for(let a=0;a<head.length;a++) {
    if(locked[a]||head[a]===-1)continue
    let best=Infinity,dest=-1
    const s=a*6,A=a*3
    // On the game section, contract coplanar edges in their own plane.
    // Keep enough interior samples for the color and bedding attributes.
    const zone=section?section[a]:0
    const penalty=zone ? .00016 : priority ? .000011 : 1e-7
    for(let k=head[a];k!==-1;k=link[k]){
      const b=i[next(k)],B=b*3
      if(locked[b]===2)continue
      if(section&&(zone?section[b]<zone:section[b]!==0))continue
      const x=p[B]-p[A],y=p[B+1]-p[A+1],z=p[B+2]-p[A+2]
      const length2=x*x+y*y+z*z
      const cost=q[s]*x*x+q[s+1]*y*y+q[s+2]*z*z+
        q[s+3]*x*y+q[s+4]*y*z+q[s+5]*z*x+(priority?penalty+.0016*length2:penalty)*length2
      if(cost<best){best=cost;dest=b}
    }
    if(dest<0)continue
    targets[a]=dest
    key[0]=Math.max(0,priority?best*priority[a]:best)
    const bin=bits[0]>>>19
    chain[a]=buckets[bin];buckets[bin]=a
  }
}

// Re-read all incident faces after earlier contractions. For a closed
// surface the two endpoints may share exactly the two opposite vertices.
// Reject inverted or flattened faces, and the last edge of a tetrahedron.
function legal(a,b,p,i,head,link,gone,marks,tag,guard) {
  let nb=0,na=0,opposite=0,shared=0
  for(let k=head[b];k!==-1;k=link[k]){
    if(gone[(k/3)|0])continue
    marks[i[next(k)]]=tag
    nb++
  }
  const A=3*a,B=3*b
  for(let k=head[a];k!==-1;k=link[k]){
    if(gone[(k/3)|0])continue
    na++
    const c=i[next(k)],d=i[prev(k)]
    if(marks[c]===tag&&++shared>2)return false
    if(c===b||d===b){opposite++;continue}
    const C=3*c,D=3*d
    const x=p[D]-p[C],y=p[D+1]-p[C+1],z=p[D+2]-p[C+2]
    const u=p[A]-p[C],v=p[A+1]-p[C+1],w=p[A+2]-p[C+2]
    const X=p[B]-p[C],Y=p[B+1]-p[C+1],Z=p[B+2]-p[C+2]
    const ox=y*w-z*v,oy=z*u-x*w,oz=x*v-y*u
    const nx=y*Z-z*Y,ny=z*X-x*Z,nz=x*Y-y*X
    const before=ox*ox+oy*oy+oz*oz,after=nx*nx+ny*ny+nz*nz
    const dot=nx*ox+ny*oy+nz*oz
    if(after<Math.max(1e-14,before*1e-5)||dot<=0||dot*dot<(guard ? .314 : .0225)*before*after)return false
    if(guard){
      // Avoid drawing a long, narrow strip across the back of a recess.
      // Use the area relative to the longest edge, in any orientation.
      const side=Math.max(x*x+y*y+z*z,X*X+Y*Y+Z*Z,(X-x)**2+(Y-y)**2+(Z-z)**2)
      if(after<.0019*side*side)return false
    }
  }
  return shared===2&&opposite===2&&na+nb>6
}

// A pair of valid faces can still fold together like the two sides of
// a blade. Test the new dihedrals on the surviving fan before committing
// a contraction. Ranking has finished, so use its plane array as scratch.
function fitsFan(a,b,p,i,head,link,gone,marks,tag,q) {
  const B=3*b
  for(let pass=0;pass<2;pass++)for(let k=head[pass?b:a];k!==-1;k=link[k]){
    if(gone[(k/3)|0])continue
    const c=i[next(k)],d=i[prev(k)]
    if(c===a||d===a||c===b||d===b)continue
    const C=3*c,D=3*d
    const x=p[C]-p[B],y=p[C+1]-p[B+1],z=p[C+2]-p[B+2]
    const u=p[D]-p[B],v=p[D+1]-p[B+1],w=p[D+2]-p[B+2]
    const X=y*w-z*v,Y=z*u-x*w,Z=x*v-y*u
    const area=X*X+Y*Y+Z*Z
    for(let side=0;side<2;side++) {
      const id=side?d:c,t=id*6
      if(marks[id]===tag) {
        const dot=X*q[t]+Y*q[t+1]+Z*q[t+2]
        if(dot<0&&dot*dot>.36*area*q[t+3])return false
      }else if(!pass) {
        marks[id]=tag
        q[t]=X;q[t+1]=Y;q[t+2]=Z;q[t+3]=area
      }
    }
  }
  return true
}

export function decimate(positions,indices,targetTriangles,{locked:ids,cut=false,sparse=false,priority}={}) {
  if(!positions||positions.length%3||!indices||indices.length%3)throw TypeError('Expected indexed triangles')
  if(!Number.isSafeInteger(targetTriangles)||targetTriangles<0)throw RangeError('Invalid triangle target')
  const p=positions instanceof Float32Array?positions:Float32Array.from(positions)
  const n=p.length/3,locked=protect(p,cut,ids,sparse)
  const i=Uint32Array.from(indices),remap=new Int32Array(n)
  for(let k=0;k<i.length;k++)if(i[k]>=n||indices[k]!==i[k])throw RangeError('Invalid vertex index')
  for(let k=0;k<n;k++)remap[k]=k
  if(!targetTriangles||i.length<=3*targetTriangles)return {positions:p.slice(),indices:i,remap}
  const link=new Int32Array(i.length),head=new Int32Array(n)
  const q=new Float64Array(6*n),marks=new Uint32Array(n),gone=new Uint8Array(i.length/3)
  const touched=new Uint8Array(n),buckets=new Int32Array(4096)
  const targets=new Int32Array(n),chain=new Int32Array(n)
  const section=cut&&sparse?sectionZones(p,i):null
  let count=i.length,tag=0
  for(let round=0;round<(priority?32:20)&&count>3*targetTriangles;round++){
    touched.fill(0);gone.fill(0,0,count/3)
    rank(p,i,count,locked,head,link,q,buckets,chain,targets,section,priority)
    let accepted=0
    // Re-rank before spending a whole sweep on expensive, exposed edges.
    // With no priority field the original endpoint schedule is unchanged.
    const remaining=Math.ceil((count-3*targetTriangles)/6)
    const limit=priority?Math.min(remaining,Math.max(16,Math.floor(count*.049))):remaining
    const guard=priority&&count<3*24000
    for(let slot=0;slot<buckets.length&&accepted<limit;slot++) {
      for(let a=buckets[slot];a!==-1&&accepted<limit;a=chain[a]){
        const b=targets[a]
        if(touched[a]||touched[b]||!legal(a,b,p,i,head,link,gone,marks,++tag,guard))continue
        if(guard&&!fitsFan(a,b,p,i,head,link,gone,marks,++tag,q))continue
        // Disjoint endpoints make the corner lists of untouched vertices
        // valid for the rest of the sweep, including adjacent triangles.
        for(let k=head[a];k!==-1;k=link[k]){
          if(i[next(k)]===b||i[prev(k)]===b)gone[(k/3)|0]=1
          i[k]=b
        }
        remap[a]=b;touched[a]=touched[b]=1
        accepted++
      }
    }
    if(!accepted)break
    let write=0
    for(let k=0;k<count;k+=3)if(!gone[k/3]){i[write++]=i[k];i[write++]=i[k+1];i[write++]=i[k+2]}
    count=write
  }
  head.fill(-1)
  let used=0
  for(let k=0;k<count;k++)if(head[i[k]]<0)head[i[k]]=used++
  const compact=new Float32Array(used*3)
  for(let k=0;k<n;k++)if(head[k]>=0){
    const j=3*head[k]
    compact[j]=p[3*k];compact[j+1]=p[3*k+1];compact[j+2]=p[3*k+2]
  }
  for(let k=0;k<count;k++)i[k]=head[i[k]]
  const output=i.slice(0,count)
  const audit=auditMesh(compact,output)
  if(audit.boundaryEdges||audit.degenerateTriangles||audit.windingConflicts||audit.signedVolume<=0){
    for(let k=0;k<n;k++)remap[k]=k
    return {positions:p.slice(),indices:Uint32Array.from(indices),remap}
  }
  // Resolve the original IDs before writing compact IDs into the map.
  for(let k=0;k<n;k++){
    let v=k
    while(remap[v]!==v)v=remap[v]
    remap[k]=v
  }
  for(let k=0;k<n;k++)remap[k]=head[remap[k]]
  return {positions:compact,indices:output,remap}
}
