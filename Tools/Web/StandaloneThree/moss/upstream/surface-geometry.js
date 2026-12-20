// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See LICENSE.txt.
import {Color,MathUtils,Vector3,Matrix4} from 'three'
import {finite,positive,cellSeed,random} from './seed.js'
import {surfaceProfiles,types} from './surface-field.js'
import {plantTaxa} from './taxonomy.js'
import {surfaceTuft} from './surface-tuft.js'

const {smoothstep,clamp}=MathUtils
const profiles=Object.values(surfaceProfiles).map(p=>({...p,base:new Color(p.low),tip:new Color(p.high),straw:new Color(p.dry)}))
const V=()=>new Vector3()
const sat=x=>clamp(x,0,1)
const buff=(n,w=3)=>new Float32Array(n*w)

function pigment(n){
  return {color:buff(n),layer:buff(n,4)}
}
function coat(n,index,root,baseNormal,colors=pigment(n)){
  return {...colors,position:buff(n),normal:buff(n),root:root.subarray(0,n*3),
    baseNormal:baseNormal.subarray(0,n*3),index:new index.constructor(index.length),count:0}
}

// The height, colour and water film all sample the same living mat.
// Neither the support positions nor its original normals are displaced.
function stain(field,out){
  const {net,sites,damage,species}=field
  const {count,normal}=net
  const {pillow,tone}=sites
  const rgb=new Color()
  for(let i=0;i<count;i++){
    const j=i*4,t=species[i],p=profiles[t]
    const wet=field.moisture(i),moist=smoothstep(wet,p.thirst*.329,p.thirst+.283)
    const mass=field.mass(i)
    const full=smoothstep(mass,.061,.927)
    const soft=t<3,crust=t===3||t===4
    const dome=smoothstep(pillow[i],.22,.84)
    const tint=sat(.071+.331*tone[i]+.409*dome+.15*full+.054*normal[3*i+1])
    rgb.copy(p.base).lerp(p.tip,tint*tint).lerp(p.straw,(1-moist)*.864)
    const occlusion=(.6+.4*full)*(.759+.241*dome)*(1-.294*net.cavity[i])
    rgb.multiplyScalar(occlusion*(1-.234*wet)*(1-.439*damage[i])).toArray(out.color,i*3)
    out.layer[j]=mass;out.layer[j+1]=wet;out.layer[j+2]=crust?1:0;out.layer[j+3]=soft?1-.64*damage[i]:.22
  }
}

// The oriented area of a displaced triangle is affine in each of the
// three lifts separately. Check the corners of that interval once, then
// the same safe heights work for every brush, species and growth state.
function liftLimit(net,thickness){
  const {count,index,normal,position,cap}=net
  const limit=new Float32Array(count)
  const max=.055*thickness+.00079
  for(let i=0;i<count;i++)limit[i]=Math.min(cap[i],max)
  const a=V(),b=V(),c=V(),da=V(),db=V(),dc=V(),q=V(),s=V()
  const triple=(x,y)=>s.crossVectors(x,y).dot(q)
  function safe(linear,quad){
    const t=-.5*linear,d=t*t-.931*quad
    return d<=0?1:Math.max(1,(t+Math.sqrt(d))/.931)
  }
  for(let k=0;k<index.length;k+=3){
    const x=index[k],y=index[k+1],z=index[k+2]
    a.fromArray(position,3*x);b.fromArray(position,3*y);c.fromArray(position,3*z)
    b.sub(a);c.sub(a);q.crossVectors(b,c)
    const den=q.lengthSq()
    if(den<=1e-26)continue
    q.multiplyScalar(1/den)
    da.fromArray(normal,3*x).multiplyScalar(Math.min(max,cap[x]))
    db.fromArray(normal,3*y).multiplyScalar(Math.min(max,cap[y]))
    dc.fromArray(normal,3*z).multiplyScalar(Math.min(max,cap[z]))
    const u=triple(da,a.copy(b).sub(c)),v=triple(db,c),w=triple(b,dc)
    const ab=triple(da,db),bc=triple(db,dc),ca=triple(dc,da)
    const r=Math.max(1,-u/.931,-v/.931,-w/.931,safe(u+v,ab),safe(v+w,bc),safe(w+u,ca),safe(u+v+w,ab+bc+ca))
    if(r>1){
      limit[x]=Math.min(limit[x],Math.min(max,cap[x])/r)
      limit[y]=Math.min(limit[y],Math.min(max,cap[y])/r)
      limit[z]=Math.min(limit[z],Math.min(max,cap[z])/r)
    }
  }
  return limit
}

function raise(field,out,height,thickness,cap){
  const {net,sites,species}=field
  const {count,adjacent,offset,length,normal,position}=net
  const {layer}=out
  const temp=out.normal
  for(let i=0;i<count;i++){
    const j=i*4,p=profiles[species[i]],full=smoothstep(layer[j],.061,.927)
    const moist=smoothstep(layer[j+1],p.thirst*.329,p.thirst+.283)
    const dome=smoothstep(sites.pillow[i],.22,.84)
    const h=thickness*p.height*(.21+1.093*dome)*(.56+.44*moist)*full*(1-.84*field.damage[i])
    temp[i]=Math.min(cap[i],h+.00079)
  }
  // Soften the height discontinuity at colony borders on small triangles.
  for(let i=0;i<count;i++){
    let sum=2*temp[i],weight=2
    for(let k=offset[i];k<offset[i+1];k++){
      const d=length[k]
      if(d<.024){
        const w=Math.min(9,.024/d-1)
        sum+=w*temp[adjacent[k]];weight+=w
      }
    }
    const a=i*3,h=height[i]=Math.min(cap[i],sum/weight)
    out.position[a]=position[a]+normal[a]*h
    out.position[a+1]=position[a+1]+normal[a+1]*h
    out.position[a+2]=position[a+2]+normal[a+2]*h
  }
  for(let i=0;i<count;i++){
    const a=3*i,start=offset[i],end=offset[i+1]
    let nx=normal[a],ny=normal[a+1],nz=normal[a+2],x=0,y=0,z=0
    const px=position[a],py=position[a+1],pz=position[a+2]
    for(let k=start;k<end;k++){
      const other=adjacent[k],b=3*other,l=length[k]
      const f=clamp((height[other]-height[i])/Math.max(.00005,l*l),-93,93)
      x+=(position[b]-px)*f;y+=(position[b+1]-py)*f;z+=(position[b+2]-pz)*f
    }
    const d=nx*x+ny*y+nz*z,w=1.86/Math.max(1,end-start)
    nx-=(x-d*nx)*w;ny-=(y-d*ny)*w;nz-=(z-d*nz)*w
    const l=1/Math.sqrt(nx*nx+ny*ny+nz*nz)
    out.normal[a]=nx*l;out.normal[a+1]=ny*l;out.normal[a+2]=nz*l
  }
}

function trim(o,index){
  const m=o.layer
  // Pack bare triangles at the back for full-surface field inspection.
  let size=0,end=index.length
  for(let i=0;i<index.length;i+=3){
    const a=index[i],b=index[i+1],c=index[i+2]
    const blank=Math.max(m[4*a],m[4*b],m[4*c])<.047
    const t=blank?(end-=3):size
    if(!blank)size+=3
    o.index[t]=a;o.index[t+1]=b;o.index[t+2]=c
  }
  o.count=size
}

// Integrate each fine vertex's area once. Reverse the midpoint splits
// to move those weights to the coarse mesh, even on irregular scans.
function filter(net,fine,far,temp){
  const {coarseIndex,baseCount,parents,count,area,normal,position}=net
  const {color,layer}=far
  function collapse(){
    for(let i=count-1;i>=baseCount;i--){
      const k=(i-baseCount)*2,w=temp[i]*.5
      temp[parents[k]]+=w;temp[parents[k+1]]+=w
    }
  }
  temp.set(area)
  collapse()
  // Temporarily store total area in the output position buffer.
  far.position.set(temp.subarray(0,baseCount))
  for(let i=0;i<count;i++)temp[i]=area[i]*fine.layer[4*i]
  collapse()
  for(let i=0;i<baseCount;i++){
    layer[4*i]=temp[i]/Math.max(1e-14,far.position[i])
    far.position[i]=1/Math.max(1e-14,temp[i])
  }
  for(let c=0;c<6;c++){
    const isColor=c<3,src=isColor?fine.color:fine.layer,dst=isColor?color:layer
    const width=isColor?3:4,offset=isColor?c:c-2
    for(let i=0;i<count;i++)temp[i]=area[i]*fine.layer[4*i]*src[i*width+offset]
    collapse()
    for(let i=0;i<baseCount;i++){
      const j=i*width+offset
      dst[j]=layer[4*i]>0?temp[i]*far.position[i]:src[j]
    }
  }
  for(let j=0;j<baseCount*3;j++){
    far.position[j]=position[j]+normal[j]*.00169
    far.normal[j]=normal[j]
  }
  trim(far,coarseIndex)
}

// Emit a bounded set of repeatable barycentric anchors. Stratification
// by area makes detail density independent of the host's tessellation.
function anchors(net,seed,count){
  const {index,position}=net
  const weights=new Float64Array(index.length/3)
  const v=V(),a=V(),b=V()
  let area=0
  for(let i=0;i<index.length;i+=3){
    v.fromArray(position,index[i]*3)
    a.fromArray(position,index[i+1]*3).sub(v);b.fromArray(position,index[i+2]*3).sub(v)
    area+=a.cross(b).length()
    weights[i/3]=area
  }
  const slots=new Uint32Array(count),bary=buff(count,2)
  let t=0
  for(let i=0;i<count;i++){
    const rng=random(cellSeed(seed,i,6741)),f=(i+rng())*area/count
    while(t<weights.length-1&&weights[t]<f)t++
    const u=Math.sqrt(rng()),v=rng()
    slots[i]=3*t;bary[i*2]=u*(1-v);bary[i*2+1]=u*v
  }
  return {slots,bary,ids:new Int8Array(count),counts:new Uint32Array(types.length)}
}
function populate(field,fine,sites,batches,thickness){
  const {slots,bary}=sites,{seed,species,damage}=field,{index}=field.net
  const {layer,position,normal,color}=fine
  const p=V(),up=V(),side=V(),z=V(),m=new Matrix4()
  const {counts,ids}=sites
  counts.fill(0)
  ids.fill(-1)
  for(let i=0;i<slots.length;i++){
    const t=slots[i],a=index[t],b=index[t+1],c=index[t+2]
    const y=bary[2*i],d=bary[2*i+1],x=1-y-d
    const u=x*layer[a*4],v=y*layer[b*4],w=d*layer[c*4]
    const amount=(u+v+w)*(1-x*damage[a]-y*damage[b]-d*damage[c])
    const threshold=.082+.429*(cellSeed(seed,i,608)>>>0)/4294967296
    if(amount<threshold)continue
    const id=species[u>v&&u>w?a:v>w?b:c]
    ids[i]=id;counts[id]++
  }
  for(let j=0;j<counts.length;j++){
    const n=counts[j],batch=batches[j]
    batch.count=0
    if(n>0&&!batch.template)batch.template=surfaceTuft(types[j])
    if(n>batch.capacity){
      batch.capacity=2**Math.ceil(Math.log2(Math.max(8,n)))
      batch.matrix=buff(batch.capacity,16);batch.color=buff(batch.capacity)
    }
  }
  const sample=(v,arr,i,w)=>v.set(arr[i]*w,arr[i+1]*w,arr[i+2]*w)
  const tmp=V()
  for(let i=0;i<slots.length;i++){
    const id=ids[i]
    if(id===-1)continue
    const batch=batches[id],j=batch.count++
    const t=slots[i],a=index[t],b=index[t+1],c=index[t+2]
    const y=bary[i*2],d=bary[i*2+1],x=1-y-d
    const mass=(x*layer[a*4]+y*layer[b*4]+d*layer[c*4])*(1-x*damage[a]-y*damage[b]-d*damage[c])
    const threshold=.082+.429*(cellSeed(seed,i,608)>>>0)/4294967296
    const age=smoothstep(mass,threshold,threshold+.29)
    const rng=random(cellSeed(seed,i,7051)),yaw=rng()*Math.PI*2
    const scale=(.68+.712*rng())*Math.sqrt(age)
    sample(p,position,3*a,x).add(sample(tmp,position,3*b,y)).add(sample(tmp,position,3*c,d))
    sample(up,normal,3*a,x).add(sample(tmp,normal,3*b,y)).add(sample(tmp,normal,3*c,d)).normalize()
    if(up.lengthSq()<.5)up.fromArray(normal,3*a)
    side.set(1,0,0)
    if(Math.abs(up.x)>.86)side.set(0,0,1)
    side.cross(up).normalize().applyAxisAngle(up,yaw)
    z.crossVectors(side,up)
    const lift=.917+.206*rng()
    side.multiplyScalar(scale);z.multiplyScalar(scale)
    up.multiplyScalar(scale*thickness*lift)
    m.makeBasis(side,up,z).setPosition(p).toArray(batch.matrix,j*16)
    const vary=(.754+.526*rng())*(id<3?1.187:1.04)
    for(let k=0;k<3;k++){
      batch.color[j*3+k]=vary*(color[3*a+k]*x+color[3*b+k]*y+color[3*c+k]*d)
    }
  }
}

export function surfaceBuffers(field,{maxTufts=4096,detailDensity=2080,thickness=1}={}){
  if(!Number.isInteger(maxTufts)||maxTufts<0||maxTufts>100000)throw new RangeError('Invalid tuft budget')
  if(finite(detailDensity,'detailDensity')<0)throw new RangeError('Negative detail density')
  positive(thickness,'thickness')
  const net=field.net
  const {count,index,coarseIndex,baseCount,position,normal}=net
  let colors,fine,far,sites,batches,heights,weights,limits
  let baseVersion=-1,fineVersion=-1,farVersion=-1,detailVersion=-1
  const n=Math.min(maxTufts,Math.ceil(net.surfaceArea*detailDensity))
  return function buffers(lod){
    if(!['near','mid','far'].includes(lod))throw new RangeError('Invalid surface detail level')
    if(baseVersion!==field.revision){
      colors??=pigment(count)
      stain(field,colors);baseVersion=field.revision
    }
    if(lod!=='far'&&fineVersion!==baseVersion){
      fine??=coat(count,index,position,normal,colors)
      heights??=buff(count,1)
      limits??=liftLimit(net,thickness)
      raise(field,fine,heights,thickness,limits)
      trim(fine,index);fineVersion=baseVersion
    }
    if(lod==='far'&&farVersion!==baseVersion){
      far??=coat(baseCount,coarseIndex,position,normal)
      weights??=buff(count,1)
      filter(net,colors,far,weights);farVersion=baseVersion
    }
    if(n&&lod==='near'&&detailVersion!==baseVersion){
      sites??=anchors(net,field.seed,n)
      batches??=types.map(species=>({species,count:0,capacity:0}))
      populate(field,fine,sites,batches,thickness)
      detailVersion=baseVersion
    }
    return {coat:lod==='far'?far:fine,tufts:lod==='near'&&n?batches:[]}
  }
}

export function getSurfaceData(field,options={}){
  const lod=options.lod??'mid'
  const {coat,tufts}=surfaceBuffers(field,options)(lod)
  const {index,count,root,baseNormal,...attributes}=coat
  return {lod,index:index.slice(0,count),attributes:{...attributes,root:root.slice(),baseNormal:baseNormal.slice()},
    components:{position:3,normal:3,root:3,baseNormal:3,color:3,layer:4},
    tufts:tufts.filter(b=>b.count).map(({species,count,template,matrix,color})=>
      ({species,...plantTaxa[species],count,template,matrix:matrix.slice(0,count*16),color:color.slice(0,count*3)}))}
}
