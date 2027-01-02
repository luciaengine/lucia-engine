import {BufferAttribute,InstancedBufferAttribute,InstancedBufferGeometry,InstancedInterleavedBuffer,InterleavedBufferAttribute,Sphere,Vector3} from 'three/webgpu'

import {variantCount} from './shoots.js'
import {shootDetail,organ} from './buds.js'

// A small reusable tube. Instance attributes are two xyz/radius pairs,
// wind weights and a reference to the same placement used by the leaves.
export const tubeSides=5

// The first pair carries the negative run length. Share one fade over
// every internode from the fork to the last socket.
export function twigWeight(parts,i,end,eye,scale,tall){
  let nearest=Infinity
  for(let k=i;k<end;k+=12){
    const x=(parts[k]+parts[k+4])*.5,y=(parts[k+1]+parts[k+5])*.5,z=(parts[k+2]+parts[k+6])*.5
    nearest=Math.min(nearest,(eye.x-x)**2+((eye.y-y)*tall)**2+(eye.z-z)**2)
  }
  if(nearest*scale**2>=4.8**2)return 0
  const t=Math.min(1,(4.8-Math.sqrt(nearest)*scale)/1.3)
  return t*t*(3-2*t)
}
// Reserve the limited lateral draw for the nearest visible buds, easing
// to zero before a crowded view exchanges one shoot for another.
export function nearbySpurs(parts,row,eye,frustum,gust,cap=48){
  if(!parts||cap<=0)return []
  const {scale,tall,cos,sin,root}=row,list=[],sphere=new Sphere()
  for(let i=0;i<parts.length;i+=12){
    const x=parts[i],z=parts[i+2]
    sphere.center.set((x*cos+z*sin)*scale,parts[i+1]*tall*scale,(z*cos-x*sin)*scale).add(root)
    const d=eye.distanceTo(sphere.center)
    if(d>=4.2)continue
    sphere.radius=(row.loose??0)+row.bounds.wind*gust+(.48+.05*gust)*scale*Math.max(1,tall)*parts[i+3]
    if(frustum.intersectsSphere(sphere))list.push({i,d})
  }
  list.sort((a,b)=>a.d-b.d)
  const far=list[cap]?.d??4.2
  if(list.length>cap)list.length=cap
  for(const a of list){
    const w=Math.min(1,(far-a.d)/Math.max(.001,.26*far))
    a.weight=w*w*(3-2*w)
  }
  return list
}
export function twigBatch(make,material,sprung=false){
  const g=new InstancedBufferGeometry(),p=[],index=[],n=tubeSides
  for(let i=0;i<n;i++){
    const a=2*Math.PI*i/n,x=Math.cos(a),z=Math.sin(a),j=2*i,k=2*((i+1)%n)
    p.push(x,0,z,x,1,z);index.push(j,j+1,k,k,j+1,k+1)
  }
  g.setAttribute('position',new BufferAttribute(new Float32Array(p),3))
  g.setIndex(new BufferAttribute(new Uint16Array(index),1))
  // 29,376 ten-triangle tubes plus 48 × 4 × 32 lateral leaf triangles.
  const capacity=29376,stride=18,array=new Float32Array(stride*capacity),data=new InstancedInterleavedBuffer(array,stride)
  for(const [i,name] of ['baseEnd','tipEnd','growth','link'].entries())
    g.setAttribute(name,new InterleavedBufferAttribute(data,4,i*4))
  g.setAttribute('socket',new InterleavedBufferAttribute(data,2,16))
  const joints=sprung?new InstancedBufferAttribute(new Float32Array(2*capacity),2):null
  if(joints)g.setAttribute('joint',joints)
  const mesh=make(g,material,false),sphere=new Sphere(),local=new Vector3()
  g.instanceCount=0;mesh.visible=false
  const templates=new Map()
  let used=0
  function put(parts,i,slot,amount,packet=-1,h=0,socket=0,cut=0,from=0,to=from){
    if(joints)joints.setXY(used,from,to)
    const j=stride*used++
    for(let k=0;k<12;k++)array[j+k]=parts[i+k]
    array[j+12]=slot;array[j+13]=packet;array[j+14]=amount;array[j+15]=h
    array[j+16]=socket;array[j+17]=cut
  }
  return {
    mesh,
    spray(kind,v,slot,packet,axis,stalk,bud,socket=0,cut=0,limb=0){
      if(!templates.has(kind))templates.set(kind,[])
      const t=templates.get(kind)[v]??=shootDetail(kind,v)
      const add=(parts,w)=>{
        if(!w)return
        let leaf=0
        for(let i=0;i<parts.length;i+=12){
          const h=parts[i+11]===organ.stalk?t.numbers[leaf++]:0
          put(parts,i,slot,w,packet,h,socket,cut,limb)
        }
      }
      add(t.axes,axis);add(t.stalks,stalk);add(t.buds,bud)
      return t.extension*stalk
    },
    laterals(parts,row,slot,eye,frustum,kind,leaves,table,gust,limbs=null){
      for(const {i,d,weight} of nearbySpurs(parts,row,eye,frustum,gust,leaves.cap-leaves.count)){
        const k=leaves.count++,target=table.image.data
        target.set(parts.subarray(i,i+12),k*12)
        // Fade at the fitted position. Shrinking a curved shoot towards
        // its root can sweep a bud or a twig through an adjacent branch.
        const bud=weight*Math.min(1,Math.max(0,2.1-d))
        const extra=this.spray(kind,variantCount,slot,-k-1,weight,weight,bud,0,0,limbs?.[i/12]??0)
        leaves.joint?.setX(k,limbs?.[i/12]??0)
        leaves.link.setXYZW(k,slot,-k-1,weight,extra)
      }
    },
    wood(parts,row,slot,eye,frustum,gust,remaining,limbs=null){
      if(!parts)return
      const {scale,tall,cos,sin,root}=row
      local.copy(eye).sub(root).divideScalar(scale)
      local.set(local.x*cos-local.z*sin,local.y/tall,local.z*cos+local.x*sin)
      for(let i=0;i<parts.length;){
        const n=Math.max(1,-parts[i+11]),end=i+12*n
        if(used+n>capacity-remaining*54)break
        const weight=twigWeight(parts,i,end,local,scale,tall)
        if(weight)for(let k=i;k<end;k+=12){
          const x=(parts[k]+parts[k+4])*.5,y=(parts[k+1]+parts[k+5])*.5,z=(parts[k+2]+parts[k+6])*.5
          sphere.center.set((x*cos+z*sin)*scale,y*tall*scale,(z*cos-x*sin)*scale).add(root)
          sphere.radius=(row.loose??0)+row.bounds.wind*gust+scale*(.05+Math.hypot(x-parts[k],(y-parts[k+1])*tall,z-parts[k+2]))
          if(frustum.intersectsSphere(sphere))put(parts,k,slot,weight,-1,0,0,0,limbs?.[k/6]??0,limbs?.[k/6+1]??0)
        }
        i=end
      }
    },
    finish(){
      const n=used
      if(n){
        data.clearUpdateRanges();data.addUpdateRange(0,stride*n)
        data.needsUpdate=true
        if(joints){joints.clearUpdateRanges();joints.addUpdateRange(0,2*n);joints.needsUpdate=true}
      }
      used=0
      return n
    },
    warm(slot){
      array.fill(0,0,stride);array[5]=.01;array[12]=slot;array[13]=-1
      data.clearUpdateRanges();data.needsUpdate=true
    }
  }
}
