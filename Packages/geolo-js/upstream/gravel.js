import {piece} from './piece.js'
import {lithologies,stream} from './geology.js'

// Bake a periodic bed of crushed stone in XZ. Each stamp projects a real
// fragment, maintaining angular faces and leaving sand between pieces.
// Heights are measured in texels so the slopes do not depend on resolution.
export function gravelData(fines,{seed=42,rock=fines[0]?.material??'sandstone',resolution=256,tile=1}={}) {
  if(!(Number.isSafeInteger(resolution)&&resolution>=2&&resolution<=2048&&tile>0&&Number.isFinite(tile)))throw RangeError('resolution must be an integer from 2 to 2048 and tile must be positive finite')
  if(!Object.hasOwn(lithologies,rock))throw RangeError('Unknown rock')
  const n=resolution,count=n*n
  const samples=fines.filter(f=>f.material===rock).map(f=>f.diameter)
  if(!samples.length)samples.push(.035)
  if(!samples.every(d=>Number.isFinite(d)&&d>0))throw RangeError('Expected positive grain sizes')
  const pitch=samples.reduce((s,d)=>s+d,0)*n/(samples.length*tile)
  const base=lithologies[rock].color
  const heights=new Float32Array(count),albedo=new Uint8Array(count*4),normals=new Uint8Array(count*4)
  const random=stream(seed,rock,'gravel')
  const texture=stream(seed,rock,'grit')
  const prototypes=Array.from({length:18},(_,k)=>{
    const size=[1,.43+.28*random(),.47+.49*random()]
    return piece({seed,id:'crushed/'+k,rock,kind:'chip',size,lod:'far',weathering:.03,age:0})
  })
  const scaled=new Float32Array(Math.max(...prototypes.map(t=>t.positions.length)))
  const byte=v=>Math.min(255,Math.max(0,Math.round(v*255)))
  const pigment=(index,value,bleach)=>{
    const k=4*index
    albedo[k]=byte(base[0]*value)
    albedo[k+1]=byte(base[1]*value*(1+.47*bleach))
    albedo[k+2]=byte(base[2]*value*(1+.66*bleach))
    albedo[k+3]=255
  }
  for(let k=0;k<count;k++){
    const t=texture()
    heights[k]=.26*t
    pigment(k,.34+.32*t,.55)
  }
  function stamp(shape,size){
    const {positions:p,indices:i}=shape
    const x=random()*n,z=random()*n,theta=random()*Math.PI*2
    const c=Math.cos(theta)*size,s=Math.sin(theta)*size
    const tilt=(random()-.5)*.49,sink=.046+random()*.14
    const value=.51+.66*random(),bleach=rock==='sandstone'||rock==='gohrisch'?random()**3:.06*random()
    for(let k=0;k<p.length;k+=3){
      scaled[k]=x+c*p[k]-s*p[k+2]
      scaled[k+1]=(p[k+1]+tilt*p[k]-sink)*size
      scaled[k+2]=z+s*p[k]+c*p[k+2]
    }
    for(let k=0;k<i.length;k+=3) {
      const a=3*i[k],b=3*i[k+1],d=3*i[k+2]
      const x0=scaled[a],z0=scaled[a+2],h0=scaled[a+1]
      const ux=scaled[b]-x0,uz=scaled[b+2]-z0,uy=scaled[b+1]-h0
      const vx=scaled[d]-x0,vz=scaled[d+2]-z0,vy=scaled[d+1]-h0
      const det=ux*vz-uz*vx
      if(det>=-1e-8)continue
      const xmin=Math.ceil(Math.min(x0,scaled[b],scaled[d])-.5),xmax=Math.floor(Math.max(x0,scaled[b],scaled[d])-.5)
      const zmin=Math.ceil(Math.min(z0,scaled[b+2],scaled[d+2])-.5),zmax=Math.floor(Math.max(z0,scaled[b+2],scaled[d+2])-.5)
      for(let row=zmin;row<=zmax;row++)for(let col=xmin;col<=xmax;col++) {
        const dx=col+.5-x0,dz=row+.5-z0
        const u=(dx*vz-dz*vx)/det,v=(dz*ux-dx*uz)/det
        if(u<0||v<0||u+v>1)continue
        const h=h0+u*uy+v*vy,m=((row+n)%n)*n+(col+n)%n
        if(h<=heights[m])continue
        heights[m]=h
        pigment(m,value,bleach)
      }
    }
  }
  // Fine, medium and coarse fractions share the caller's size distribution.
  for(const [factor,coverage] of [[.18,1.3],[.44,.82],[1,.77]]) {
    const mean=Math.max(2.6,Math.min(n*.64,pitch*factor))
    const stones=Math.ceil(count*coverage/(mean*mean))
    for(let j=0;j<stones;j++){
      const d=samples[Math.floor(random()*samples.length)]*n/tile
      const scale=Math.min(n*.66,Math.max(2.1,d*factor)*(.82+.53*random()))
      stamp(prototypes[Math.floor(random()*prototypes.length)],scale)
    }
  }
  for(let y=0;y<n;y++)for(let x=0;x<n;x++){
    const m=x+n*y,k=m*4
    const a=heights[y*n+(x+n-1)%n],b=heights[y*n+(x+1)%n]
    const c=heights[((y+n-1)%n)*n+x],d=heights[((y+1)%n)*n+x]
    const u=(a-b)*.47,v=(c-d)*.47,t=1/Math.sqrt(1+u*u+v*v)
    normals[k]=byte(.5+.5*u*t);normals[k+1]=byte(.5+.5*v*t)
    normals[k+2]=byte(.5+.5*t);normals[k+3]=255
    const dark=Math.min(.48,Math.max(0,(a+b+c+d-4*heights[m])*.079))
    const shade=(1-dark)*(.83+.33*texture())
    for(let axis=0;axis<3;axis++)albedo[k+axis]=Math.min(255,Math.round(albedo[k+axis]*shade))
  }
  return {albedo,normals,resolution,tile,rock}
}
