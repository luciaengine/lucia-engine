// Stable world-space sampling for vegetation on indexed metric surfaces.
// Only upward-facing triangles participate, so closed shells do not seed their undersides.
const MAX_VISITS=8_000_000,MAX_SITES=250_000

function hash(x,z,seed) {
  let h=Math.imul(x,0x9e3779b1)^Math.imul(z,0x85ebca77)^seed
  h=Math.imul(h^(h>>>16),0x7feb352d)
  h=Math.imul(h^(h>>>15),0x846ca68b)
  return ((h^(h>>>16))>>>0)/4294967296
}

export function growthSites(shape,{seed=42,spacing=.22,minUp=.52,minY=-Infinity,
  maxY=Infinity,waterLevel=null,triangles}={}) {
  const {positions:p,indices:i,masks:m}=shape??{}
  if(!p||!i||!Number.isSafeInteger(p.length)||!Number.isSafeInteger(i.length)||
    p.length%3||i.length%3||(m!=null&&(!(m instanceof Uint8Array)||m.length!==p.length/3*4))||
    !Number.isSafeInteger(seed)||!Number.isFinite(spacing)||spacing<=0||
    !Number.isFinite(minUp)||minUp<0||minUp>1||
    !(Number.isFinite(minY)||minY===-Infinity)||!(Number.isFinite(maxY)||maxY===Infinity)||minY>maxY||
    (waterLevel!==null&&!Number.isFinite(waterLevel))||
    (triangles!=null&&!Array.isArray(triangles)&&!(triangles instanceof Uint16Array)&&!(triangles instanceof Uint32Array)))
    throw RangeError('Invalid growth surface or sampling options')

  const count=i.length/3,selected=triangles??null
  if(count>2_000_000||(selected&&selected.length>2_000_000))throw RangeError('Split this growth surface into smaller runs')
  const salt=(seed|0)^Math.imul(Math.trunc(seed/4294967296),0x9e3779b1)
  const sites=new Map()
  let visits=0
  for(let n=0;n<(selected?selected.length:count);n++) {
    const f=selected?selected[n]:n
    if(!Number.isSafeInteger(f)||f<0||f>=count)throw RangeError('Invalid growth triangle')
    const a=i[3*f],b=i[3*f+1],c=i[3*f+2]
    if(![a,b,c].every(v=>Number.isSafeInteger(v)&&v>=0&&v<p.length/3))throw RangeError('Invalid growth index')
    const ax=p[3*a],ay=p[3*a+1],az=p[3*a+2]
    const ux=p[3*b]-ax,uy=p[3*b+1]-ay,uz=p[3*b+2]-az
    const vx=p[3*c]-ax,vy=p[3*c+1]-ay,vz=p[3*c+2]-az
    if(![ax,ay,az,ux,uy,uz,vx,vy,vz].every(Number.isFinite))throw RangeError('Invalid growth position')
    const nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx
    const length=Math.hypot(nx,ny,nz)
    if(!Number.isFinite(length))throw RangeError('Invalid growth triangle')
    if(!(length>0)||ny<=0||ny/length<minUp)continue
    const det=-ny
    const x0=Math.floor(Math.min(ax,ax+ux,ax+vx)/spacing)
    const x1=Math.floor(Math.max(ax,ax+ux,ax+vx)/spacing)
    const z0=Math.floor(Math.min(az,az+uz,az+vz)/spacing)
    const z1=Math.floor(Math.max(az,az+uz,az+vz)/spacing)
    if(![x0,x1,z0,z1].every(v=>Number.isSafeInteger(v)&&Math.abs(v)<2**30))
      throw RangeError('Growth coordinates exceed the sampling range')
    visits+=(x1-x0+1)*(z1-z0+1)
    if(visits>MAX_VISITS)throw RangeError('Split this growth surface or increase spacing')
    const normal=[nx/length,ny/length,nz/length]
    for(let ix=x0;ix<=x1;ix++)for(let iz=z0;iz<=z1;iz++) {
      // Jitter stays inside its cell and is independent of triangulation.
      const x=(ix+.1+.8*hash(ix,iz,salt))*spacing
      const z=(iz+.1+.8*hash(ix,iz,salt^0x68bc21eb))*spacing
      const dx=x-ax,dz=z-az
      const v=(dx*vz-dz*vx)/det,w=(ux*dz-uz*dx)/det,u=1-v-w
      if(u< -1e-10||v< -1e-10||w< -1e-10)continue
      const y=ay+v*uy+w*vy
      if(y<minY||y>maxY||(waterLevel!==null&&y<waterLevel))continue
      const key=`${ix},${iz}`,old=sites.get(key)
      if(old&&(old.y>y+1e-10||(Math.abs(old.y-y)<=1e-10&&old.face<=f)))continue
      const mask=k=>m?Math.max(0,Math.min(1,(u*m[4*a+k]+v*m[4*b+k]+w*m[4*c+k])/255)):0
      sites.set(key,{key,x,y,z,normal:[...normal],soil:mask(0),wet:mask(1),fracture:mask(2),cover:mask(3),face:f,ix,iz})
      if(sites.size>MAX_SITES)throw RangeError('Split this growth surface or increase spacing')
    }
  }
  return [...sites.values()].sort((a,b)=>a.ix-b.ix||a.iz-b.iz)
    .map(({face,ix,iz,...site})=>site)
}
