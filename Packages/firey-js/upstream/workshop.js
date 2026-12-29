import {
  BoxGeometry, Color, CylinderGeometry, DataTexture,
  DoubleSide, Group, InstancedMesh, LatheGeometry, LinearFilter, LinearMipmapLinearFilter,
  Mesh, MeshBasicMaterial, MeshStandardMaterial, Object3D, RepeatWrapping, SphereGeometry,
  SRGBColorSpace, TextureLoader, TorusGeometry, TubeGeometry, CatmullRomCurve3, Vector2, Vector3
} from 'three'
import { clamp, periodic, random, smooth } from './math.js'

// A kit owns its geometry, maps and materials even when the host re-parents a part.
export function workshop(seed = 6138) {
  const rand = random(seed), resources = new Set(), cache = new Map()
  const object = new Group()
  const own = resource => {resources.add(resource); return resource}
  const share = (key,fn) => {
    if (!cache.has(key)) cache.set(key,fn())
    return cache.get(key)
  }
  function group(parent=object, x=0,y=0,z=0) {
    const g = new Group()
    g.position.set(x,y,z)
    parent.add(g)
    return g
  }
  function surface(color, roughness=.66, metalness=0, extras={}) {
    return own(new MeshStandardMaterial({color,roughness,metalness,...extras}))
  }
  function unlit(color, extras={}) { return own(new MeshBasicMaterial({color,...extras})) }
  function mesh(parent,g,m,x=0,y=0,z=0,name='') {
    const part = new Mesh(own(g),m)
    part.position.set(x,y,z)
    part.name = name
    parent.add(part)
    return part
  }
  function box(parent,m,x,y,z,w,h,d) {
    const g = share('cube',()=>own(new BoxGeometry()))
    const part = mesh(parent,g,m,x,y,z)
    part.scale.set(w,h,d)
    return part
  }
  function cylinder(parent,m,x,y,z,rt,rb,h,n=32,open=false) {
    const g = share(['tube',rt,rb,h,n,open].join(),()=>own(new CylinderGeometry(rt,rb,h,n,1,open)))
    return mesh(parent,g,m,x,y,z)
  }
  function sphere(parent,m,x,y,z,w,h=w,d=w,n=24) {
    const g = share('sphere'+n,()=>own(new SphereGeometry(1,n,Math.max(6,n/2|0))))
    const part = mesh(parent,g,m,x,y,z)
    part.scale.set(w,h,d)
    return part
  }
  function ring(parent,m,x,y,z,r,wire,n=48) {
    const g = share(['ring',r,wire,n].join(),()=>own(new TorusGeometry(r,wire,8,n)))
    const part = mesh(parent,g,m,x,y,z)
    part.rotation.x = -Math.PI/2
    return part
  }
  function lathe(parent,m,profile,x=0,y=0,z=0,n=64) {
    const points = profile.map(([a,b])=>new Vector2(a,b))
    return mesh(parent,new LatheGeometry(points,n),m,x,y,z)
  }
  function rod(parent,m,from,to,r1,r2=r1,n=12) {
    const a = new Vector3(...from), b = new Vector3(...to)
    const mid = a.clone().lerp(b,.5)
    const part = cylinder(parent,m,mid.x,mid.y,mid.z,r2,r1,a.distanceTo(b),n)
    part.quaternion.setFromUnitVectors(new Vector3(0,1,0),b.sub(a).normalize())
    return part
  }
  function tube(parent,m,points,r,n=32,sides=8) {
    const path = new CatmullRomCurve3(points.map(p=>new Vector3(...p)))
    return mesh(parent,new TubeGeometry(path,n,r,sides,false),m)
  }
  function instances(parent,g,m,count,place) {
    if(!m?.isMaterial||!Number.isInteger(count)||count<0||typeof place!=='function'){
      throw new TypeError('An instance batch requires a material, count and placement function')
    }
    const part = own(new InstancedMesh(own(g),m,count))
    const o = new Object3D(), tint = new Color()
    for (let i=0;i<count;i++) {
      tint.set(0xffffff)
      o.position.setScalar(0)
      o.rotation.set(0,0,0)
      o.scale.setScalar(1)
      place(o,i,tint)
      o.updateMatrix()
      part.setMatrixAt(i,o.matrix)
      part.setColorAt(i,tint)
    }
    parent.add(part)
    return part
  }
  function map(data,w,h,srgb=false) {
    const t = own(new DataTexture(data,w,h))
    t.generateMipmaps=true
    t.minFilter=LinearMipmapLinearFilter
    t.magFilter=LinearFilter
    t.wrapS=t.wrapT=RepeatWrapping
    if (srgb) t.colorSpace=SRGBColorSpace
    t.needsUpdate=true
    return t
  }
  function dispose() {
    object.removeFromParent()
    for (const resource of resources) resource.dispose()
    resources.clear()
    cache.clear()
  }
  return { object, rand, seed, own, share, group, surface, unlit, mesh, box, cylinder, sphere, ring, lathe, rod, tube, instances, map, dispose }
}

export function pixels(size, paint) {
  const data = new Uint8Array(size*size*4)
  const c=[0,0,0,255]
  for (let i=0; i<size*size; i++) {
    paint((i%size+.5)/size,((i/size|0)+.5)/size,c)
    for(let k=0;k<4;k++) data[i*4+k] = clamp(c[k],0,255)
  }
  return data
}

export function stipple(kit) {
  return kit.share('stipple',()=>{
    const noise = periodic(128,kit.seed+27), rand=random(9751)
    const image=pixels(256,(u,v,c)=>{
      const grain = .34*noise(u*8,v*8)+.31*noise(u*32,v*32)+.2*noise(u*128,v*128)+.15*rand()
      c[0]=c[1]=c[2]=grain*255
    })
    return kit.map(image,256,256)
  })
}
// Raw, neutral steel is a carrier for the chosen alloy tint. It stays
// fully rough at fractional coverage, unlike multiplying roughness by the
// very darkest pits. The scene and its hardware can share this one map.
export async function prepareMetal(kit){
  if(typeof document==='undefined'||kit.steel)return
  const map=kit.own(await new TextureLoader().loadAsync(new URL('./steel.webp',import.meta.url).href))
  map.wrapS=map.wrapT=RepeatWrapping
  map.anisotropy=4
  kit.steel=map
}
export function metal(kit, color=0x594b40, roughness=.48, metalness=.76, scale=.00045) {
  return kit.share(['iron',color,roughness,metalness,scale].join(),()=> {
    if(kit.steel){
      const m=kit.surface(color,roughness,metalness,{
        map:kit.steel,bumpMap:kit.steel,bumpScale:scale*1.14,side:DoubleSide
      })
      m.color.multiplyScalar(3.12)
      return m
    }
    const grain = stipple(kit)
    return kit.surface(color,Math.min(1,roughness*1.72),metalness,{
      roughnessMap:grain, bumpMap:grain, bumpScale:scale,side:DoubleSide
    })
  })
}

// Pitch wets a coarse tow in patches. The fibres expose small windows
// of glowing material along torn seams, mostly near the open crown.
export function towMaps(kit) {
  const n=384, noise=periodic(128,kit.seed+61), rand=random(37)
  const charred=new Uint8Array(n*n*4), fire=new Uint8Array(n*n*4), relief=new Uint8Array(n*n*4)
  for(let i=0;i<n*n;i++){
    const u=(i%n+.5)/n,v=((i/n|0)+.5)/n
    const a=noise(u*8,v*4), b=noise(u*32,v*14), speck=noise(u*128,v*78)
    const row=(v+.17*u+.08*a+.021*b)*6.85
    const strand=noise(64*u,81*v+9*a)+(rand()-.5)*.24
    const web=.5+.5*Math.cos(2*Math.PI*row)
    const fibre=.54*strand+.28*speck+.18*web
    const tear=smooth(.391,.811,.42*a+.31*b+.37*speck+.14*web)
    const heat=smooth(.09,.922,v+.45*a+.071*b-.303)
    const split=smooth(.69,.901,.54*b+.26*strand+.31*web)
    const gray=(.37+fibre*.84)*(.43+.61*web)*(36+b*27+tear*42)
    const hot=heat*(.008+.139*tear+.62*split+.443*smooth(.601,.833,a*.62+fibre*.53))
    const k=4*i
    charred[k]=gray*1.1;charred[k+1]=gray*.874;charred[k+2]=gray*.716
    fire[k]=clamp(hot)*249;fire[k+1]=clamp(hot*hot)*124;fire[k+2]=clamp(hot**3)*15
    relief[k]=relief[k+1]=relief[k+2]=clamp(.24*web+.17*strand+.24*fibre+.34*speck)*255
    charred[k+3]=fire[k+3]=relief[k+3]=255
  }
  return {map:kit.map(charred,n,n,true),bumpMap:kit.map(relief,n,n),emissiveMap:kit.map(fire,n,n)}
}
