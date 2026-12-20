// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See LICENSE.txt.
import {Box3,Matrix4,Vector3} from 'three'
import {finite,positive} from './seed.js'

const V=()=>new Vector3()
const key=(a,b)=>a<b?a*8388608+b:b*8388608+a
export function point3(v,label='point'){
  if(v?.isVector3)v=v.toArray()
  if(!v||v.length!==3)throw new TypeError(label+' needs three coordinates')
  return new Vector3(finite(v[0],label),finite(v[1],label),finite(v[2],label))
}

// Clip before refinement. A small study on one very large triangle must
// not spend its sample budget on the unselected part of the host.
function clipFace(a,b,c,bounds){
  let polygon=[a,b,c]
  for(const key of ['x','y','z'])for(const sign of [-1,1]){
    const edge=(sign<0?bounds.min:bounds.max)[key],out=[]
    let p=polygon.at(-1),d=(p[key]-edge)*sign
    for(const q of polygon){
      const e=(q[key]-edge)*sign
      if((d<0&&e>0)||(d>0&&e<0)){
        const cross=p.clone().lerp(q,d/(d-e))
        cross[key]=edge;out.push(cross)
      }
      if(e<=0)out.push(q)
      p=q;d=e
    }
    if(out.length<3)return []
    polygon=out
  }
  return polygon
}

// Join UV splits across edges. Point contacts, back-to-back sheets and
// disconnected islands keep independent growth graphs.
function source(geometry,matrix,limit,bounds){
  const pos=geometry?.attributes?.position,index=geometry?.index
  if(!pos||pos.itemSize!==3)throw new TypeError('Expected triangle geometry with positions')
  const count=index?.count??pos.count
  const {start=0,count:span=Infinity}=geometry.drawRange??{}
  const stop=Math.min(start+span,count)
  if(!Number.isInteger(start)||!Number.isInteger(stop)||start<0||stop<=start||start%3||stop%3)throw new RangeError('Expected complete triangles')
  if(bounds&&(!bounds.isBox3||bounds.isEmpty()||!Number.isFinite(bounds.min.lengthSq()+bounds.max.lengthSq())))throw new RangeError('bounds must be a non-empty Box3')
  const points=[],corner=[],parents=[],owners=[],coords=new Map(),edges=new Map()
  const a=V(),b=V(),c=V(),ab=V(),ac=V(),box=new Box3()
  function read(v,k){
    const i=index?index.getX(k):k
    if(!Number.isInteger(i)||i>=pos.count||i<0)throw new RangeError('Invalid surface index')
    v.fromBufferAttribute(pos,i).applyMatrix4(matrix)
    if(!Number.isFinite(v.lengthSq()))throw new RangeError('Invalid surface point')
  }
  function id(p){
    const k=Math.round(p.x*1e6)+','+Math.round(p.y*1e6)+','+Math.round(p.z*1e6)
    let i=coords.get(k)
    if(i===undefined){i=points.length;coords.set(k,i);points.push(p.clone())}
    return i
  }
  function root(i){
    while(parents[i]!==i){parents[i]=parents[parents[i]];i=parents[i]}
    return i
  }
  // Match only opposing edge directions, with compatible face normals.
  // An exporter can put both sides of paper-thin geometry at the same
  // coordinates. Welding their perimeter would let paint bleed through.
  const normals=[],pending=[]
  function pair(i,j){
    const x=corner[i],y=corner[j],code=key(x,y)
    let candidate=edges.get(code),prior
    while(candidate!==undefined){
      const m=candidate,n=m%3===2?m-2:m+1
      const u=i-i%3,v=m-m%3
      if(corner[m]===y&&corner[n]===x&&
        normals[u]*normals[v]+normals[u+1]*normals[v+1]+normals[u+2]*normals[v+2]>-.99999){
        parents[root(i)]=root(n);parents[root(j)]=root(m)
        if(prior!==undefined)pending[prior]=pending[m]
        else if(pending[m]===undefined)edges.delete(code)
        else edges.set(code,pending[m])
        return
      }
      prior=m;candidate=pending[m]
    }
    if(prior!==undefined)pending[i]=edges.get(code)
    edges.set(code,i)
  }
  function include(a,b,c,owner){
    const dir=ab.subVectors(b,a).cross(ac.subVectors(c,a))
    if(dir.lengthSq()<1e-22)return
    const x=id(a),y=id(b),z=id(c)
    if(x===y||x===z||y===z)return
    if(points.length>limit||owners.length>=4*limit)throw budget()
    const i=corner.length
    owners.push(owner)
    dir.normalize()
    normals.push(dir.x,dir.y,dir.z)
    corner.push(x,y,z);parents.push(i,i+1,i+2)
    pair(i,i+1);pair(i+1,i+2);pair(i+2,i)
  }
  for(let k=start;k<stop;k+=3){
    read(a,k);read(b,k+1);read(c,k+2)
    if(bounds){
      box.makeEmpty().expandByPoint(a).expandByPoint(b).expandByPoint(c)
      if(!box.intersectsBox(bounds))continue
      if(!bounds.containsBox(box)){
        const poly=clipFace(a,b,c,bounds)
        for(let i=2;i<poly.length;i++)include(poly[0],poly[i-1],poly[i],k/3)
        continue
      }
    }
    include(a,b,c,k/3)
  }
  if(!owners.length)throw new RangeError('No non-degenerate triangles in surface region')
  const vertices=[],ids=new Map()
  for(let i=0;i<corner.length;i++){
    const r=root(i)
    let j=ids.get(r)
    if(j===undefined){j=vertices.length;vertices.push(points[corner[i]]);ids.set(r,j)}
    corner[i]=j
  }
  if(vertices.length>limit)throw budget()
  return {vertices,faces:corner,owners}
}
const budget=()=>new RangeError('Surface sample budget exceeded. Increase spacing, select smaller bounds or use a coarser host.')

// Only edges above the same metric threshold can split. A shared midpoint
// cache keeps both sides of every cut conforming, even on a two-triangle wall.
function subdivide(vertices,faces,spacing,limit,parents){
  const cache=new Map(),out=[],starts=new Uint32Array(faces.length/3+1),threshold=spacing*spacing
  function visit(i,j,k,depth){
    const a=vertices[i],b=vertices[j],c=vertices[k]
    const ab=a.distanceToSquared(b),bc=b.distanceToSquared(c),ca=c.distanceToSquared(a)
    if(Math.max(ab,bc,ca)<=threshold){
      out.push(i,j,k)
      if(out.length>limit*12)throw budget()
      return
    }
    if(depth>56)throw budget()
    if(bc>ab&&bc>=ca)[i,j,k]=[j,k,i]
    else if(ca>ab&&ca>bc)[i,j,k]=[k,i,j]
    const code=key(i,j)
    let m=cache.get(code)
    if(m===undefined){
      m=vertices.length
      if(m>=limit)throw budget()
      vertices.push(vertices[i].clone().lerp(vertices[j],.5));cache.set(code,m)
      parents?.push(i,j)
    }
    visit(i,m,k,depth+1);visit(m,j,k,depth+1)
  }
  for(let j=0;j<faces.length;j+=3){
    visit(faces[j],faces[j+1],faces[j+2],0)
    starts[j/3+1]=out.length
  }
  return {index:Uint32Array.from(out),starts}
}

// Very short edges on scan meshes amplify a small normal difference
// into a fold on the outside of a cushion. Relax the mounting directions
// locally, then limit lift where neighbouring normals converge.
function mounting(count,normal,position,offset,adjacent,length,spacing){
  const directions=normal.slice(),sum=V(),tmp=V()
  const cap=new Float32Array(count).fill(Infinity)
  const reach=Math.min(.042,spacing)
  for(let pass=0;pass<2;pass++){
    for(let i=0;i<count;i++){
      const n=tmp.fromArray(normal,3*i)
      sum.copy(n).multiplyScalar(2)
      for(let k=offset[i];k<offset[i+1];k++){
        const j=3*adjacent[k],w=Math.min(8,reach/length[k])
        if(normal[j]*n.x+normal[j+1]*n.y+normal[j+2]*n.z<-.24)continue
        sum.x+=w*normal[j];sum.y+=w*normal[j+1];sum.z+=w*normal[j+2]
      }
      sum.normalize().toArray(directions,3*i)
    }
    normal.set(directions)
  }
  for(let i=0;i<count;i++){
    const a=3*i
    for(let k=offset[i];k<offset[i+1];k++){
      const j=adjacent[k],b=3*j
      if(j<=i)continue
      const closing=(normal[a]-normal[b])*(position[b]-position[a])+
        (normal[a+1]-normal[b+1])*(position[b+1]-position[a+1])+
        (normal[a+2]-normal[b+2])*(position[b+2]-position[a+2])
      if(closing<=0)continue
      const h=.68*length[k]*length[k]/closing
      cap[i]=Math.min(cap[i],h);cap[j]=Math.min(cap[j],h)
    }
  }
  return cap
}

export function sampleSurface({geometry,spacing=.05,maxVertices=131072,matrix=new Matrix4(),bounds}){
  positive(spacing,'spacing')
  if(!Number.isInteger(maxVertices)||maxVertices<3||maxVertices>1000000)throw new RangeError('Invalid surface vertex budget')
  if(!matrix?.isMatrix4||!Number.isFinite(matrix.determinant())||matrix.determinant()===0)throw new RangeError('Invalid surface matrix')
  const {vertices,faces,owners}=source(geometry,matrix,maxVertices,bounds)
  if(matrix.determinant()<0)for(let k=0;k<faces.length;k+=3)[faces[k],faces[k+1]]=[faces[k+1],faces[k]]
  const coarse=subdivide(vertices,faces,spacing*3.47,maxVertices)
  const baseCount=vertices.length,parents=[]
  const {index,starts}=subdivide(vertices,coarse.index,spacing,maxVertices,parents)
  const count=vertices.length,position=new Float32Array(count*3),normal=new Float32Array(count*3)
  const area=new Float32Array(count),cavity=new Float32Array(count)
  const links=Array.from({length:count},()=>[]),range=new Map(),box=new Box3()
  for(let i=0;i<owners.length;i++){
    const face=owners[i],end=starts[coarse.starts[i+1]/3]
    if(i&&owners[i-1]===face)range.get(face)[1]=end
    else range.set(face,[starts[coarse.starts[i]/3],end])
  }
  const q=V(),u=V(),delta=V(),total=new Float64Array(count*3)
  function join(i,j){
    if(!links[i].includes(j)){links[i].push(j);links[j].push(i)}
  }
  function add(i,a){
    total[i*3]+=q.x;total[i*3+1]+=q.y;total[i*3+2]+=q.z
    area[i]+=a
  }
  let surfaceArea=0
  for(let t=0;t<index.length;t+=3){
    const i=index[t],j=index[t+1],k=index[t+2]
    q.subVectors(vertices[j],vertices[i]).cross(u.subVectors(vertices[k],vertices[i]))
    const a=q.length()/6
    surfaceArea+=a*3
    add(i,a);add(j,a);add(k,a)
    join(i,j);join(j,k);join(k,i)
  }
  const offset=new Uint32Array(count+1)
  for(let i=0;i<count;i++)offset[i+1]=offset[i]+links[i].length
  const adjacent=new Uint32Array(offset[count]),length=new Float32Array(offset[count])
  for(let i=0;i<count;i++){
    const p=vertices[i]
    p.toArray(position,i*3);box.expandByPoint(p)
    const n=q.fromArray(total,i*3).normalize()
    if(n.lengthSq()<.5)n.set(0,1,0)
    n.toArray(normal,i*3)
    let mean=0
    for(let j=0;j<links[i].length;j++){
      const b=links[i][j],k=offset[i]+j
      delta.subVectors(vertices[b],p)
      adjacent[k]=b;length[k]=delta.length()
      mean+=n.dot(delta)/Math.max(1e-9,length[k])
    }
    cavity[i]=Math.max(0,Math.min(1,mean*3.2/links[i].length))
  }
  const cap=mounting(count,normal,position,offset,adjacent,length,spacing)
  return {position,normal,cap,cavity,area,index,coarseIndex:coarse.index,baseCount,parents:Uint32Array.from(parents),offset,adjacent,length,range,
    spacing,count,surfaceArea,bounds:box,matrix:matrix.clone()}
}
