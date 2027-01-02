import {Vector2,Vector3,Vector4} from 'three'
import {finite,positive} from './seed.js'

// Uniform values are shared by all fields and cameras using the same controller.
// Keep the mutable slots out of the public interface.
const controllers=new WeakMap()
export function contactSlots(controller){
  const slots=controllers.get(controller)
  if(!slots)throw new TypeError('contacts must be created with createPlantContacts')
  return slots
}

// base = lower cap center and radius, path = tail-to-center vector and
// softened inverse length, shape = straight body length and trail length.
// wake = the longer way the plants still swing on, and how strongly. size = its radius.
function slot(){
  return {id:null,teleport:false,base:new Vector4(0,0,0,0),path:new Vector4(0,0,0,0),shape:new Vector2(),up:new Vector3(0,1,0),wake:new Vector4(0,0,0,0),size:new Vector2()}
}

function read(actor,target,single){
  const {x,y,z,radius=.3,height=1.7,normal,up,teleport=false}=actor
  const id=actor.id??(single?0:null)
  if(!(typeof id==='string'&&id.length)&&!Number.isSafeInteger(id))throw new TypeError('Each actor needs a string or integer id')
  finite(x,'actor.x');finite(y,'actor.y');finite(z,'actor.z')
  positive(radius,'actor.radius')
  if(finite(height,'actor.height')<radius*2)throw new RangeError('Actor height must be at least its diameter')
  // Both caps lie on this actor's world axis. At a slope, lift the
  // lower cap just far enough for its signed plane distance to be r.
  const axis=target.up
  if(up==null)axis.set(0,1,0)
  else{
    const ux=finite(up.x??up[0],'actor.up.x'),uy=finite(up.y??up[1],'actor.up.y')
    const uz=finite(up.z??up[2],'actor.up.z')
    const length=positive(Math.hypot(ux,uy,uz),'actor.up length')
    axis.set(ux/length,uy/length,uz/length)
  }
  let lift=radius
  if(normal!=null){
    const nx=finite(normal.x??normal[0],'actor.normal.x'),ny=finite(normal.y??normal[1],'actor.normal.y')
    const nz=finite(normal.z??normal[2],'actor.normal.z')
    const along=positive(nx*axis.x+ny*axis.y+nz*axis.z,'actor.normal dot up')
    lift*=Math.hypot(nx,ny,nz)/along
  }
  target.id=id
  target.base.set(finite(x+axis.x*lift,'actor centre'),finite(y+axis.y*lift,'actor centre'),
    finite(z+axis.z*lift,'actor centre'),radius)
  target.shape.x=height-2*radius
  target.teleport=teleport
}

// One host step per simulation tick. No trail textures, readbacks or per-blade state.
export function createPlantContacts({capacity=1,recovery=.13,maxTrail=1.05,teleportDistance=1.65,swing=1.5,maxWake=3.4}={}){
  if(!Number.isInteger(capacity)||capacity<1||capacity>4)throw new RangeError('Contact capacity must be 1 to 4')
  if(finite(recovery,'recovery')<0||finite(maxTrail,'maxTrail')<0)throw new RangeError('Invalid contact trail')
  positive(teleportDistance,'teleportDistance')
  if(finite(swing,'swing')<0||finite(maxWake,'maxWake')<0)throw new RangeError('Invalid contact swing')
  const slots=Array.from({length:capacity},slot),next=Array.from({length:capacity},slot),gone=Array.from({length:capacity},slot)
  let count=0,left=0
  const put=(s,a)=>{s.base.copy(a.base);s.path.copy(a.path);s.shape.copy(a.shape);s.up.copy(a.up);s.wake.copy(a.wake);s.size.copy(a.size)}
  function advance(seconds,actors){
    if(finite(seconds,'seconds')<0)throw new RangeError('seconds must be nonnegative')
    if(!Array.isArray(actors))throw new TypeError('actors must be an array')
    const n=actors.length
    if(n>capacity)throw new RangeError('More actors than contact capacity')
    // Validate before publishing anything. The ordering is independent of host enumeration.
    for(let i=0;i<n;i++){
      const target=next[i]
      read(actors[i],target,capacity===1)
      let j=i
      for(;j>0;j--){
        const id=next[j-1].id
        if(id===target.id)throw new RangeError('Duplicate contact id')
        if(typeof id===typeof target.id?id<target.id:typeof id==='number')break
      }
      for(let k=i;k>j;k--)next[k]=next[k-1]
      next[j]=target
    }
    const k=recovery?seconds/recovery:0
    const weight=k?-Math.expm1(-k):0
    for(let i=0;i<n;i++){
      const a=next[i],p=a.base
      let previous
      for(let j=0;j<count;j++)if(slots[j].id===a.id){previous=slots[j];break}
      let tx=0,ty=0,tz=0
      if(previous&&!a.teleport&&seconds<=.16&&maxTrail>0){
        const from=previous.base,old=previous.path
        const dx=p.x-from.x,dy=p.y-from.y,dz=p.z-from.z
        const step=Math.hypot(dx,dy,dz)
        if(step<1e-7&&seconds===0){
          tx=old.x;ty=old.y;tz=old.z
        }else if(step<=teleportDistance&&seconds>0){
          // Analytic lag for a linearly moving target. Preserve the last full
          // step on starts or sharp turns to keep the corner covered.
          const keep=recovery?1-weight:0,carry=k?weight/k:1
          tx=old.x*keep+dx*carry
          ty=old.y*keep+dy*carry
          tz=old.z*keep+dz*carry
          let length=Math.hypot(tx,ty,tz)
          if(step>.001){
            const along=(tx*dx+ty*dy+tz*dz)/step
            if(along<step){
              tx=dx;ty=dy;tz=dz;length=step
            }else if(along<.98*length){
              // Shorten bends gradually so a rounded turn or the crest
              // of a jump never discards the whole trail in one tick.
              const blend=Math.max(0,(along/length-.78)*5)
              const f=blend*blend*(3-2*blend)
              tx=dx+(tx-dx)*f;ty=dy+(ty-dy)*f;tz=dz+(tz-dz)*f
              length=Math.hypot(tx,ty,tz)
            }
          }
          if(length>maxTrail){
            const f=Math.max(maxTrail,step)/length
            tx*=f;ty*=f;tz*=f
          }
        }
      }
      const d2=tx*tx+ty*ty+tz*tz
      const length=d2<4e-6?0:Math.sqrt(d2)
      if(length)a.path.set(tx,ty,tz,Math.min(5,1/length))
      else a.path.set(0,0,0,0)
      a.shape.y=length
      // Plants swing on for a while after the body has gone. That way is
      // longer than the trail, and shrinks once the body stands still.
      const w=a.wake;w.set(0,0,0,0);a.size.set(p.w,0)
      if(previous&&!a.teleport&&seconds<=.16&&swing>0){
        const from=previous.base,old=previous.wake,dx=p.x-from.x,dy=p.y-from.y,dz=p.z-from.z
        if(Math.hypot(dx,dy,dz)<=teleportDistance){
          const keep=Math.exp(-seconds/swing),carry=seconds?(1-keep)*swing/seconds:0
          w.set(old.x*keep+dx*carry,old.y*keep+dy*carry,old.z*keep+dz*carry,0)
          let l=Math.hypot(w.x,w.y,w.z)
          if(l>maxWake){const f=maxWake/l;w.x*=f;w.y*=f;w.z*=f;l=maxWake}
          const s=Math.min(1,l/.3);w.w=l<.004?0:s*s*(3-2*s)
        }
      }
    }
    // What a vanished body bent still has to swing back.
    let kept=0
    if(seconds>0&&seconds<=.16){
      for(let i=0;i<count+left&&n+kept<capacity;i++){
        const s=slots[i];let known=false
        for(let j=0;j<n;j++)if(s.id!==null&&next[j].id===s.id)known=true
        if(known||!s.wake.w)continue
        const g=gone[kept];put(g,s)
        g.base.w=0;g.path.set(0,0,0,0);g.shape.y=0
        const keep=Math.exp(-seconds*3/Math.max(.05,swing));g.wake.w*=keep
        if(g.wake.w>.01)kept++
      }
    }
    for(let i=0;i<n;i++){
      const a=next[i],s=slots[i]
      s.id=a.id
      put(s,a)
    }
    for(let i=n;i<capacity;i++){
      const s=slots[i];s.id=null
      if(i<n+kept)put(s,gone[i-n])
      else{s.base.w=0;s.wake.w=0}
    }
    count=n;left=kept
    return controller
  }
  function sample(index,out={}){
    if(!Number.isInteger(index)||index<0||index>=count)throw new RangeError('No such contact')
    const {id,base:p,path,shape,up}=slots[index]
    const axis=out.up??(out.up=[0,0,0])
    if(axis.isVector3)axis.copy(up)
    else up.toArray(axis)
    out.id=id;out.x=p.x-up.x*p.w;out.y=p.y-up.y*p.w;out.z=p.z-up.z*p.w
    out.radius=p.w;out.height=shape.x+2*p.w
    out.fromX=out.x-path.x;out.fromY=out.y-path.y;out.fromZ=out.z-path.z
    return out
  }
  const controller=Object.freeze({capacity,get count(){return count},advance,sample,clear:()=>advance(0,[])})
  controllers.set(controller,slots)
  return controller
}
