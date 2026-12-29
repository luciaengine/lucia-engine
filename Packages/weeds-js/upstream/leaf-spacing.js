import {Fn,If,attribute,vec2,vec3,sin,dot,max,min,smoothstep} from 'three/tsl'

const leafRange=1.4

// Use the site as a deterministic tie breaker when a row is evenly spaced.
const earlier=(a,b)=>b&&(a.x<b.x||a.x===b.x&&a.z<b.z)

// Use an integer key for nearby cells. A distant hash collision can only
// add a candidate to the squared-distance test.
const key=(x,z)=>(x<<16)+z|0

// Search occupied sites, including roots behind the camera. Never query
// terrain or density a second time. Only the two nearest crowns participate.
export function pairLeaves(slots,stride,reach,cx=0,cz=0,half=Infinity){
  const grid=new Map()
  for(const slot of slots){
    const a=slot.array
    if(slot.pairs?.length===slot.count*4)slot.pairs.fill(0)
    else slot.pairs=new Float32Array(slot.count*4)
    for(let i=0;i<slot.count;i++){
      const x=a[i*stride],y=a[i*stride+1],z=a[i*stride+2]
      const id=key(Math.floor(x/reach),Math.floor(z/reach))
      let bucket=grid.get(id)
      if(!bucket)grid.set(id,bucket=[])
      bucket.push({x,y,z})
    }
  }
  for(const {array:a,count,pairs} of slots)for(let i=0;i<count;i++){
    const x=a[i*stride],y=a[i*stride+1],z=a[i*stride+2],k=i*4
    // Outer sites only supply neighbours to the current camera tile.
    if(Math.abs(x-cx)>half+leafRange||Math.abs(z-cz)>half+leafRange)continue
    const ix=Math.floor(x/reach),iz=Math.floor(z/reach)
    let first=reach*reach,second=first,one,two
    for(let j=-1;j<=1;j++)for(let l=-1;l<=1;l++){
      const bucket=grid.get(key(ix+j,iz+l))
      if(!bucket)continue
      for(const b of bucket){
        const dx=b.x-x,dz=b.z-z,d=dx*dx+dz*dz
        if(d<.0001||d>second||Math.abs(b.y-y)>reach||d===second&&!earlier(b,two))continue
        if(d<first||d===first&&earlier(b,one)){
          second=first;two=one
          first=d;one=b
        }else{
          second=d;two=b
        }
      }
    }
    if(one){pairs[k]=(one.x-x)*.5;pairs[k+1]=(one.z-z)*.5}
    if(two){pairs[k+2]=(two.x-x)*.5;pairs[k+3]=(two.z-z)*.5}
  }
}

// A half-vector encodes both the direction and the midpoint. Trade forward
// travel for a sideways curl and a little droop. Both stems stay planted.
export function turnLeaves(point,root,range,eye,leaf,t,detail){
  const pair=attribute('leafPair','vec4')
  const limit=Math.min(leafRange,detail*.93)
  return Fn(()=>{
    const result=point.toVar()
    const near=range.max(eye.y.sub(root.y).mul(.96))
    If(near.lessThan(limit).and(leaf.greaterThan(0)),()=>{
      const fade=smoothstep(limit*.77,limit,near).oneMinus().mul(smoothstep(0,.29,t))
      const local=result.xz.sub(root.xz).toVar()
      let drop=0
      for(const h of [pair.xy,pair.zw]){
        const d2=dot(h,h)
        const midpoint=root.xz.add(h)
        // Opposite half-vectors give complementary space at the same
        // height. Alternating the share avoids a flat seam between crowns.
        const phase=result.y.mul(6.6).add(dot(midpoint,vec2(2.42,3.8)))
        const share=sin(phase).mul(dot(h,vec2(.36,.31))).div(max(.001,d2.sqrt())).add(1)
        const over=max(0,dot(local,h).div(max(.000001,d2)).sub(share.mul(.54)))
        const turn=over.div(over.add(share.mul(.39)))
        const bend=over.mul(turn).mul(turn.mul(.24).add(1)).mul(fade).toVar()
        local.addAssign(vec2(h.y.negate(),h.x).mul(.65).sub(h).mul(bend))
        drop=bend.mul(d2.sqrt()).add(drop)
      }
      const y=result.y.sub(min(max(0,result.y.sub(root.y)).mul(.68),drop.mul(.36)))
      result.assign(vec3(root.x.add(local.x),y,root.z.add(local.y)))
    })
    return result
  })()
}
