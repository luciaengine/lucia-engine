import { Box3, Data3DTexture, LinearFilter, RepeatWrapping, Vector3, Vector4 } from 'three'
import { clamp, mix, random } from './math.js'

// Bake a tile of overlapping turbulent lobes and its gradient. Sampling
// the gradient at the same moving coordinates as extinction keeps the
// small lit crowns attached to their own edges during a camera move.
export function relief(){
  const n=64,mask=n-1,texels=n**3
  const height=new Float32Array(texels),rand=random(0xe4f6)
  const id=(x,y,z)=>(x&mask)+n*((y&mask)+n*(z&mask))
  for(let k=0;k<3;k++){
    const a=5<<k,r=n/a
    const atlas=new Float32Array(texels)
    for(let i=0;i<a**3;i++){
      const u=(i%a+rand()*.84)*r,v=(Math.floor(i/a)%a+rand()*.84)*r,w=(Math.floor(i/(a*a))+rand()*.84)*r
      const radius=r*(.826+.263*rand()),s=1/(radius*radius)
      for(let z=Math.floor(w-radius);z<=w+radius;z++){
        const d=(z-w)**2
        for(let y=Math.floor(v-radius);y<=v+radius;y++){
          const side=d+(y-v)**2
          if(side*s>=1)continue
          for(let x=Math.floor(u-radius);x<=u+radius;x++){
            const t=1-(side+(x-u)**2)*s
            if(t<=0)continue
            const j=id(x,y,z),q=atlas[j]
            const m=Math.max(0,.137-Math.abs(q-t))
            atlas[j]=Math.max(q,t)+m*m*1.824
          }
        }
      }
    }
    const gain=[.598,.277,.125][k]
    for(let i=0;i<texels;i++)height[i]+=gain*atlas[i]
  }
  const bytes=new Uint8Array(texels*4)
  for(let z=0;z<n;z++)for(let y=0;y<n;y++)for(let x=0;x<n;x++){
    const i=id(x,y,z)
    const dx=height[id(x-1,y,z)]-height[id(x+1,y,z)]
    const dy=height[id(x,y-1,z)]-height[id(x,y+1,z)]
    const dz=height[id(x,y,z-1)]-height[id(x,y,z+1)]
    const gain=126/Math.sqrt(.0161+dx*dx+dy*dy+dz*dz)
    bytes[i*4]=clamp((height[i]-.674)*1.381+.5)*255
    bytes[i*4+1]=128+gain*dx
    bytes[i*4+2]=128+gain*dy
    bytes[i*4+3]=128+gain*dz
  }
  const texture=new Data3DTexture(bytes,n,n,n)
  texture.magFilter=texture.minFilter=LinearFilter
  texture.wrapS=texture.wrapT=texture.wrapR=RepeatWrapping
  texture.name='FireyJS • ash erosion'
  texture.needsUpdate=true
  return texture
}

// A single, low frequency optical field. All lobes add to it before the
// sunlight sweep. Overlapping puffs therefore have one shadow, one edge
// and one integration order from every camera. Fine erosion lives on GPU.
export function ashField(track,width,quality){
  const reach=width*4.6
  const box=new Box3().setFromPoints(track.nodes),a=new Vector3()
  const extent=box.getSize(a)
  const fixed=Math.max(extent.x,extent.y,extent.z)<=reach
  if(!fixed)box.setFromCenterAndSize(track.nodes[0],a.setScalar(reach*.74))
  box.min.addScaledVector(a.set(-1.51,-.521,-1.51),width)
  box.max.addScaledVector(a.set(1.51,2.13,1.51),width)
  const origin=box.min,size=box.getSize(new Vector3())
  const scale=new Vector4(size.x/width,size.y/width,size.z/width,0)
  const front=new Vector4(),motion=new Vector4()
  const precision=quality==='preview'?7:quality==='balanced'?11:15
  const n=Math.ceil(scale.x*precision)
  const h=Math.ceil(scale.y*precision)
  const d=Math.ceil(scale.z*precision)
  const plane=n*h,count=plane*d
  const stepX=size.x/n,stepY=size.y/h,stepZ=size.z/d
  const extinction=stepY/width*5.45
  const detail=relief()
  const bytes=new Uint8Array(count*4)
  const texture=new Data3DTexture(bytes,n,h,d)
  texture.magFilter=texture.minFilter=LinearFilter
  texture.name='FireyJS • ash density, light, basal heat, suspension'
  texture.needsUpdate=true
  const layer=new Float32Array(n*d)
  const shift=new Vector3()
  function begin(point,travel,time){
    if(!fixed){
      // Long paths use a bounded, cell-aligned window behind the head.
      track.at(Math.max(0,travel-reach*.237),shift)
      origin.set(Math.floor((shift.x-size.x*.5)/stepX)*stepX,
        Math.floor((shift.y-size.y*.361)/stepY)*stepY,
        Math.floor((shift.z-size.z*.5)/stepZ)*stepZ)
    }
    front.set((point.x-origin.x)/width,(point.y-origin.y)/width,(point.z-origin.z)/width,travel/width)
    motion.set(origin.x/width,origin.y/width,origin.z/width,time)
    bytes.fill(0)
  }
  function lobe(x,y,z,rx,ry,rz,gain,basal,tx,tz,tilt=0){
    if(gain<=.002)return
    const radius=Math.max(rx,rz)
    const ix=(x-origin.x)/stepX-.5,iy=(y-origin.y)/stepY-.5,iz=(z-origin.z)/stepZ-.5
    const dy=(ry+Math.abs(tilt)*rz)/stepY
    const i0=Math.max(1,Math.floor(ix-radius/stepX)),i1=Math.min(n-2,Math.ceil(ix+radius/stepX))
    const y0=Math.max(1,Math.floor(iy-dy)),y1=Math.min(h-2,Math.ceil(iy+dy))
    const z0=Math.max(1,Math.floor(iz-radius/stepZ)),z1=Math.min(d-2,Math.ceil(iz+radius/stepZ))
    const inv=stepY/ry
    for(let k=z0;k<=z1;k++){
      const dz=(k-iz)*stepZ
      for(let i=i0;i<=i1;i++){
        const dx=(i-ix)*stepX
        const cross=(tz*dx-tx*dz)/rx
        const along=tx*dx+tz*dz
        const remaining=1-cross*cross-(along/rz)**2
        if(remaining<=0)continue
        const row=iy+along*tilt/stepY
        const start=(k*plane+i)*4
        for(let j=y0;j<=y1;j++){
          const v=(j-row)*inv
          const density=remaining-v*v
          if(density<=0)continue
          const at=start+4*j*n
          const value=Math.min(255,255*density*gain)
          const old=bytes[at]
          // Soft union on density. A little material collects at a join.
          const f=Math.max(0,1-Math.abs(value-old)/52)
          bytes[at]=Math.min(255,Math.max(value,old)+f*f*Math.min(value,old,13))
          const heat=basal*value*clamp(.65-v*1.19)
          bytes[at+2]=Math.max(bytes[at+2],heat)
          bytes[at+3]=Math.max(bytes[at+3],value*(1-basal))
        }
      }
    }
  }
  // Light comes from high on the far left. Sweep from the top, taking
  // a fractional horizontal step for each level. The shallow return
  // from the sky preserves the unlit body instead of washing it white.
  function illuminate(){
    layer.fill(1)
    for(let j=h-1;j>=0;j--){
      for(let k=d-1;k>=0;k--){
        let p=(k*plane+j*n+n-1)*4
        for(let i=n-1;i>=0;i--,p-=4){
          const l=k*n+i
          const across=i===0?1:layer[l-1]
          const back=k===0?1:layer[l-n]
          const direct=.166*layer[l]+.587*across+.247*back
          const mass=bytes[p]*(extinction/255)
          const exit=direct/(1+mass*(1+.537*mass))
          bytes[p+1]=Math.round(255*mix(direct,exit,.371))
          layer[l]=exit
        }
      }
    }
    texture.needsUpdate=true
  }
  function shadowAt(x,y,z){
    const u=(x-origin.x)/stepX-.5,w=(z-origin.z)/stepZ-.5
    if(u<0||u>=n-1||w<0||w>=d-1)return 0
    const i=Math.floor(u),k=Math.floor(w),v=clamp((y-origin.y)/stepY-.5,0,h-1.001)
    const j=Math.floor(v),a=u-i,b=w-k
    const p=(k*plane+j*n+i)*4+1,q=p+4*plane
    const l=p+4*n,m=q+4*n
    const top=mix(mix(bytes[p],bytes[p+4],a),mix(bytes[q],bytes[q+4],a),b)
    const bottom=mix(mix(bytes[l],bytes[l+4],a),mix(bytes[m],bytes[m+4],a),b)
    return 1-mix(top,bottom,v-j)/255
  }
  return {texture,detail,origin,size,begin,lobe,illuminate,shadowAt,
    uniforms:{fySpan:scale,fyHead:front,fyOffset:motion},dispose(){texture.dispose();detail.dispose()}}
}
