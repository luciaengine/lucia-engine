import {stream} from './branching.js'

// Both material paths compare directional shadows on the caster plane.
// Leave only a small depth tolerance for projection round-off, in metres.
export const shadowClearance=.002
export const canopyShadow=[.69,.75,.75]

export const viewTexels=248,viewSpan=1.24

// Distances start at the foot. A view from above can put the centre
// half a card closer. Budget for the first samples in the overlap.
export function farReach(camera,span,texels,orthoSpan=span){
  if(!camera.projectionMatrix)return 110
  const focal=540*Math.abs(camera.projectionMatrix.elements[5])
  if(camera.isOrthographicCamera)return focal*orthoSpan/texels>1.5?1e9:110
  const start=focal*span/(1.5*texels)+span*.5
  return Math.min(1e9,Math.max(110,Math.ceil(start/.88)))
}

// Upper half of an octahedron subdivided once. Each sample has an
// orthographic basis. Indices 0..7 circle the equator, 8..11 are on
// the upper edges and 12 looks down the positive Y axis.
export const views=Array.from({length:13},(_,i)=>{
  const az=i<8?i*Math.PI/4:(i-8)*Math.PI/2
  const el=i<8?0:i===12?Math.PI/2:Math.PI/4
  return {x:Math.sin(az),z:Math.cos(az),h:Math.sin(el),r:Math.cos(el)}
})

// L1 projection and barycentric weights in the containing triangle.
// Write directly into preallocated placement storage.
export function selectViews(x,y,z,out){
  y=Math.max(0,y)
  const q=(x>=0?z>=0?0:1:z<0?2:3),next=(q+1)%4
  const scale=2/(Math.abs(x)+y+Math.abs(z)||1)
  const u=Math.abs(q%2?x:z)*scale,v=Math.abs(q%2?z:x)*scale,h=y*scale
  const a=8+q,b=8+next,d=2*q+1
  if(h>=1){
    out[0]=12;out[1]=a;out[2]=b
    out[3]=h-1;out[4]=u;out[5]=v
  }else if(u>=1||v>=1){
    out[0]=u>=1?2*q:2*next;out[1]=d;out[2]=u>=1?a:b
    out[3]=Math.max(u,v)-1;out[4]=Math.min(u,v);out[5]=h
  }else{
    out[0]=d;out[1]=a;out[2]=b
    out[3]=1-h;out[4]=1-v;out[5]=1-u
  }
}

// Bake colour, coverage, view-space normal and linear depth. Each
// elevation has a four-texel guard band on all sides.
export function projector(size,colour,geometry,stride,ox,oy,scatter=0){
  const depth=new Float32Array(1024*1024).fill(-Infinity)
  const bins=512,hits=new Uint16Array(depth.length)
  const s=viewTexels/size
  function project(p,r,c,opacity=1,centre,normal){
    const y=p.y-size*.5,alpha=Math.round(255*Math.min(1,Math.max(0,opacity)))
    const dx=centre?p.x-centre.x:p.x,dz=centre?p.z-centre.z:p.z
    const dy=centre?p.y-centre.y+.36:.08
    for(let i=0;i<13;i++){
      const v=views[i],along=p.x*v.x+p.z*v.z
      const x=(p.x*v.z-p.z*v.x)*s+128
      const t=(y*v.r-along*v.h)*s+128
      const z=along*v.r+y*v.h
      const a=(i%4)*256,b=(i>>2)*256
      if(x<4||x>252||t<4||t>252)continue
      let nx=0,ny=0
      if(normal){
        nx=normal.x*v.z-normal.z*v.x
        ny=normal.y*v.r-(normal.x*v.x+normal.z*v.z)*v.h
      }
      if(centre||!normal){
        nx=nx*.91+(dx*v.z-dz*v.x)*.74+(x-128)/120
        ny=ny*.91+dy*v.r-(dx*v.x+dz*v.z)*v.h+.33+(t-150)/160
        const inv=1/Math.hypot(nx,ny,.66)
        nx*=inv;ny*=inv
      }
      for(let j=Math.ceil(t-r);j<=t+r;j++)for(let k=Math.ceil(x-r);k<=x+r;k++){
        if((k-x)**2+(j-t)**2>r*r||k<2||k>253||j<2||j>253)continue
        const local=(b+j)*1024+a+k
        // A foreground blade must not punch a hole through a supporting limb.
        if(centre)hits[local]=Math.min(bins,hits[local]+1)
        else if(normal||scatter&&r>=1)hits[local]=bins
        if(depth[local]>=z)continue
        depth[local]=z
        const o=((oy+b+j)*stride+ox+a+k)*4
        colour[o]=Math.min(255,c.r*255);colour[o+1]=Math.min(255,c.g*255)
        colour[o+2]=Math.min(255,c.b*255);colour[o+3]=alpha
        geometry[o]=128+126*nx;geometry[o+1]=128+126*ny
        geometry[o+2]=Math.max(1,Math.min(255,128+z*s))
        // A nonzero alpha marks valid depth. The upper half also
        // distinguishes foliage from wood for transmission and shading.
        geometry[o+3]=centre?255:128
      }
    }
  }
  // Preserve the integrated coverage of each view while consolidating
  // gaps between shoots. Uniform partial alpha looks like white dust
  // when the elevation is magnified. Keep opaque wood out of this pass.
  function distribute(){
    const histogram=new Uint32Array(13*bins),total=new Float64Array(13)
    const rank=new Uint16Array(hits.length),random=scatter?stream(219):null
    for(let k=0;k<hits.length;k++){
      if(!hits[k])continue
      const x=k%1024,y=k>>10,view=(y>>8)*4+(x>>8)
      const alpha=colour[((oy+y)*stride+ox+x)*4+3]
      if(alpha===255)continue
      const local=hits[k]*3+hits[k-1]+hits[k+1]+hits[k-1024]+hits[k+1024]
      // In tall crowns many more blades land on a single texel. Vary
      // rank within a cluster to retain small gaps at the same total area.
      const bin=hits[k]>=bins?bins-1:Math.min(bins-1,random?Math.ceil(local*(1-scatter*random())):local)
      rank[k]=bin;histogram[view*bins+bin]++
      total[view]+=Math.max(0,Math.min(1,(alpha/255-.12)/.76))
    }
    const alpha=new Uint8Array(histogram.length)
    for(let j=histogram.length-1;j>=0;j--){
      if(!histogram[j])continue
      const view=Math.floor(j/bins)
      const fraction=Math.min(1,Math.max(0,total[view]/histogram[j]))
      alpha[j]=Math.round(255*fraction)
      total[view]-=histogram[j]
    }
    for(let k=0;k<rank.length;k++){
      if(!rank[k])continue
      const x=k%1024,y=k>>10,view=(y>>8)*4+(x>>8)
      colour[((oy+y)*stride+ox+x)*4+3]=alpha[view*bins+rank[k]]
    }
  }
  function finish(){
    distribute()
    for(let k=0;k<depth.length;k++){
      if(!Number.isFinite(depth[k]))continue
      const x=k%1024,y=k>>10
      let occlusion=0
      for(const d of [3,9,3*1024,9*1024])for(let sign=-1;sign<=1;sign+=2){
        const j=k+sign*d
        if((j>>18)!==(k>>18)||((j>>8)&3)!==((k>>8)&3)||!Number.isFinite(depth[j]))continue
        occlusion+=Math.min(1,Math.max(-1,(depth[j]-depth[k])*1.5))
      }
      const o=((oy+y)*stride+ox+x)*4
      for(let channel=0;channel<3;channel++)
        colour[o+channel]=Math.min(255,colour[o+channel]*(1-.086*occlusion))
    }
  }
  return {project,finish}
}
