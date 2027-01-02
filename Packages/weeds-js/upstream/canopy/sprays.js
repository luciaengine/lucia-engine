import {shootDetail,twigRatio} from './buds.js'
import {solidWood,contact} from './clearance.js'
import {variantCount,shootPoint} from './shoots.js'

export function crownInterior(n,height){
  const outside=Math.max(Math.hypot(n.x,n.z)/(.52*height),n.y/height)
  const edge=Math.max(0,Math.min(1,(outside-.63)/.32))
  return 1-edge*edge*(3-2*edge)
}
export const exposureOf=n=>Math.max(0,Math.min(1,(n.light-.07)/.65))

function turn(q,yaw,pitch){
  const s=Math.sin(yaw/2),c=Math.cos(yaw/2),u=Math.sin(pitch/2),v=Math.cos(pitch/2)
  const [a,b,d,e]=q
  const x=a*v+e*u,y=b*v+d*u,z=d*v-b*u,w=e*v-a*u
  return [c*x+s*z,c*y+s*w,c*z-s*x,c*w-s*y]
}

function point(p,a,i,q,cut,scale,base){
  p.x=a[i];p.y=a[i+1];p.z=a[i+2]
  shootPoint(p,cut)
  const x=q[0],y=q[1],z=q[2],w=q[3]
  const dx=2*(y*p.z-z*p.y),dy=2*(z*p.x-x*p.z),dz=2*(x*p.y-y*p.x)
  p.x=base.x+scale*(p.x+w*dx+y*dz-z*dy)
  p.y=base.y+scale*(p.y+w*dy+z*dx-x*dz)
  p.z=base.z+scale*(p.z+w*dz+x*dy-y*dx)
}

export function shootsClear(axes,base,q,scale,cut,near,pad=0){
  if(!near.length)return true
  const a={},b={}
  for(let i=0;i<axes.length;i+=12){
    point(a,axes,i,q,cut,scale,base)
    point(b,axes,i+4,q,cut,scale,base)
    for(const v of near){
      if(contact(a,b,v,axes[i+3]*scale+pad))return false
    }
  }
  return true
}

// The flat draw joins several bud intervals with a chord. Check that
// chord too. A clear curved twig can still have a chord inside a limb.
const templates=new Map()
export function shootFrames(kind){
  if(templates.has(kind))return templates.get(kind)
  const frames=Array.from({length:variantCount+1},(_,v)=>{
    const {axes:fine,twigs=[]}=shootDetail(kind,v)
    const axes=new Float32Array(fine.length+twigs.length*12)
    axes.set(fine)
    const ratio=twigRatio(kind,v)
    twigs.forEach(({p,d,w},j)=>{
      w*=ratio
      axes.set([...p,w,...p.map((x,k)=>x+1.03*d[k]),w],fine.length+12*j)
    })
    let reach=0,drift=0
    for(let i=0;i<axes.length;i+=12)for(const j of [i,i+4]){
      const x=axes[j],y=axes[j+1],z=axes[j+2],end=shootPoint({x,y,z},1)
      reach=Math.max(reach,Math.hypot(x,y,z),Math.hypot(end.x,end.y,end.z))
      drift=Math.max(drift,Math.hypot(x-end.x,y-end.y,z-end.z))
    }
    return {axes,reach:reach+.004,drift,chords:twigs.length}
  })
  templates.set(kind,frames)
  return frames
}
export function solidsNear(wood,p,r){
  return wood.nearby(p,p,r).filter(v=>contact(p,p,v,r))
}

// Check each segment. Try a turn in the spray plane first to preserve
// the leaf tilt, then look for an opening a little higher or lower.
function fit(wood,template,base,q,scale,cut){
  const {reach,axes}=template,near=solidsNear(wood,base,reach*scale)
  const clear=(q,c)=>shootsClear(axes,base,q,scale,c,near)
  if(clear(q,cut))return q
  for(const pitch of [0,.38,-.4,.85,-.9])for(const yaw of [0,.28,-.28,.6,-.6,1,-1,1.51,-1.51,2,-2,2.65,-2.65,Math.PI]){
    if(!(yaw||pitch))continue
    const t=turn(q,yaw,pitch)
    if(clear(t,cut))return t.reduce((s,x,i)=>s+x*q[i],0)<0?t.map(x=>-x):t
  }
  return null
}

// Without rotation, every endpoint travels in a straight line. The
// mid-pose capsule expanded by half the maximum travel covers the swept
// segment. Refine the bound twice only where that capsule hits wood.
// A spray that had to turn stays in its clear pose until the individual
// blades are exchanged for the card. Do not rotate it through a limb.
export function clearReturn(wood,frame,a,q,scale,cut,p,j){
  const x=a.x-p[j],y=a.y-p[j+1],z=a.z-p[j+2]
  const travel=Math.hypot(x,y,z)+frame.drift*cut*scale
  const clear=(mid,half)=>{
    const m={x:p[j]+x*mid,y:p[j+1]+y*mid,z:p[j+2]+z*mid}
    const pad=travel*half+.00001,near=solidsNear(wood,m,frame.reach*scale+pad)
    if(shootsClear(frame.axes,m,q,scale,cut*mid,near,pad))return true
    const h=half*.5
    return half>.125&&clear(mid-h,h)&&clear(mid+h,h)
  }
  return clear(.5,.5)
}

// The sorted, distant packet table may already be on the main thread.
// Read the local unsorted packet through its growth index. Only the fine
// wood owns the close position, shortening, rotation and wind weight.
export const socketSize=10
export function fitSprays(nodes,kind,wood,source,binding,chosen,along,height){
  const solid=solidWood(nodes),frames=shootFrames(kind)
  const out=wood.sockets=new Float32Array(binding.length*socketSize)
  for(let i=0;i<binding.length;i++){
    const k=binding[i],n=nodes[chosen[k][0]],p=nodes[n.parent],j=12*k
    const start=n.kids.length?along[k]:Math.min(1,along[k]/n.cut)
    let cut=n.sprout?0:crownInterior(n,height)*(.14+.48*(1-exposureOf(n)))
    const q=source.subarray(j+4,j+8),frame=frames[source[j+8]],scale=source[j+3]
    // A second flush can be partway inside the parent limb. Find the
    // first clear bud along the same support. Keep the end flush at 1.
    const a={}
    let aim,u
    for(let k=0;k<=12;k++){
      u=start+(1-start)*k/12
      a.x=p.x+u*(n.x-p.x);a.y=p.y+u*(n.y-p.y);a.z=p.z+u*(n.z-p.z)
      aim=fit(solid,frame,a,q,scale,cut)
      if(aim||u===1)break
    }
    if(!aim){
      cut=Math.max(cut,.76)
      aim=fit(solid,frame,a,q,scale,cut)
    }
    const offset=i*socketSize
    out.set([a.x,a.y,a.z,cut],offset)
    out.set(aim??q,offset+4)
    out[offset+8]=p.flex+u*(n.flex-p.flex)
    out[offset+9]=aim!==q||!clearReturn(solid,frame,a,q,scale,cut,source,j)?1:0
  }
  // Suppress a lateral bud buried in a collar. Keep all living tips.
  const spurs=wood.spurs
  let used=0
  for(let j=0;j<spurs.length;j+=12){
    const base={x:spurs[j],y:spurs[j+1],z:spurs[j+2]}
    const q=fit(solid,frames[variantCount],base,spurs.subarray(j+4,j+8),spurs[j+3],0)
    if(!q)continue
    spurs.copyWithin(used,j,j+12)
    spurs.set(q,used+4)
    used+=12
  }
  wood.spurs=spurs.subarray(0,used)
}

// Return unobstructed sprays to the original pose before the first blade
// changes to its picture, even with a short or budget-limited range.
export function fitAmount(distance,near,hold=false){
  if(hold)return distance<near?1:0
  const end=Math.min(4.8,near*.72)
  if(distance>=end)return 0
  const w=Math.min(1,(end-distance)/(.19*end))
  return w*w*(3-2*w)
}

// One weight on each spray keeps the bud, blade, and stalk coincident as
// the detailed branch is exchanged for the original crown.
export function placeSpray(p,i,s,amount,to,k){
  const a=12*i,b=socketSize*i
  for(let j=0;j<12;j++)to[k+j]=p[a+j]
  for(let j=0;j<3;j++)to[k+j]+=amount*(s[b+j]-p[a+j])
  to[k+10]+=amount*(s[b+8]-p[a+10])
  let norm=0
  for(let j=4;j<8;j++){
    const v=p[a+j]+amount*(s[b+j]-p[a+j])
    to[k+j]=v;norm+=v*v
  }
  const f=1/Math.sqrt(norm)
  for(let j=4;j<8;j++)to[k+j]*=f
  return amount*s[b+3]
}
