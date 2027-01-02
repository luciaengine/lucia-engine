import {
  BufferAttribute,DataTexture,LinearFilter,LinearMipmapLinearFilter,
  MeshStandardMaterial,RepeatWrapping
} from 'three'
import {clamp,smooth,TAU} from './frame.js'
import {animalSpecies} from './animals.js'
import {hoofCoat} from './hoof-breeds.js'

// Close views only. One small, mip-filtered pair of tiles per coat family
// is shared by all breeds and instances. The colour and the normal come
// from the same fibres, traced in the direction of growth in bind space.
const {sin,cos,hypot,floor,max,min}=Math
const N=256,mask=N-1
const pool=new Map()
const pixel=(x,y)=>(x&mask)+N*(y&mask)
function tile(data,name) {
  const t=new DataTexture(data,N,N)
  t.name=name
  t.wrapS=t.wrapT=RepeatWrapping
  t.minFilter=LinearMipmapLinearFilter
  t.magFilter=LinearFilter
  t.generateMipmaps=true
  t.anisotropy=4
  t.needsUpdate=true
  return t
}

// Overlapping rows of contour feathers. A tile repeats every six rows.
// Each curved vane has a pale shaft, shallow barb ridges and a darker
// margin where the next row casts a narrow shadow.
function contour(field,hash) {
  const size=6,cell=size/N
  for(let y=0;y<N;y++)for(let x=0;x<N;x++){
    const u=x*cell,v=y*cell
    let row=floor(u),col,across,depth
    for(let i=0;i<2;i++,row--){
      const n=v+.5*(row&1)
      col=Math.round(n)
      across=n-col
      depth=u-row-1.6*across**2
      if(depth>=0)break
    }
    const mid=across+.032*sin(3.13*depth+row*TAU/size)
    const phase=TAU*(col+row*3)/size
    const width=Math.abs(mid),axis=smooth(.076,.004,width)
    const vane=sin(76*(depth+.81*width)+3.437*mid+sin(28*width+phase))
    const edge=smooth(.093,.004,depth)
    const dark=smooth(.182,.661,width)
    field[pixel(x,y)]=.402+.229*sin(phase)+.188*vane+.365*(hash()-.5)+
      .263*axis-.526*dark-.958*edge-.773*max(0,depth-.523)
  }
}

// The rhinarium has small islands of skin separated by fine channels.
// Pack height and slope into the spare red and alpha channels of the
// antler pair, leaving its green pigment and RGB normal intact.
function rhinarium(field,dye,normals,hash) {
  const size=8,cells=N/size
  const offsets=Float32Array.from({length:cells*cells*2},()=>.15+.7*hash())
  for(let y=0;y<N;y++)for(let x=0;x<N;x++){
    const u=x/size,v=y/size,i=floor(u),j=floor(v)
    let first=4,next=4
    for(let b=j-1;b<=j+1;b++)for(let a=i-1;a<=i+1;a++){
      const k=2*((a&(cells-1))+(b&(cells-1))*cells)
      const d=(u-a-offsets[k])**2+(v-b-offsets[k+1])**2
      if(d<first){next=first;first=d}
      else next=min(next,d)
    }
    field[pixel(x,y)]=.64*smooth(.007,.31,next-first)+.36*(1-first)+.073*(hash()-.5)
  }
  for(let y=0;y<N;y++)for(let x=0;x<N;x++){
    const i=pixel(x,y),j=4*i
    dye[j]=177+44*field[i]
    dye[j+3]=127.5+87*(field[pixel(x-1,y)]-field[pixel(x+1,y)])
    normals[j+3]=127.5+87*(field[pixel(x,y-1)]-field[pixel(x,y+1)])
  }
}

// A pair of tapering vessels and their branches. Both faces of the ear
// sample the same optical thickness in the guard normal's spare alpha.
function earVeins(normals) {
  function vessel(x0,y0,end,y1,bow,radius) {
    const path=t=>y0+(y1-y0)*t+sin(Math.PI*t)*(bow+.009*sin(18*t+x0*31))
    for(let x=Math.ceil(N*x0);x<N*end;x++){
      const t=(x/N-x0)/(end-x0),center=N*path(t),r=radius*(1-.67*t)
      const fade=smooth(1,.74,t)*smooth(0,.09,t)
      for(let y=floor(center)-4;y<=center+4;y++){
        const k=4*pixel(x,y)+3
        normals[k]=min(normals[k],255-127*fade*Math.exp(-(((y-center)/r)**2)))
      }
    }
    return (at,...branch)=>vessel(at,path((at-x0)/(end-x0)),...branch)
  }
  const tree=vessel(.167,.481,.922,.567,.065,2.52)
  tree(.36,.64,.817,-.016,1.81)
  tree(.512,.83,.773,.038,1.58)
  const fork=tree(.287,.888,.426,-.13,2.15)
  fork(.396,.601,.166,.019,1.77)
  fork(.548,.786,.233,-.016,1.33)
  tree(.586,.877,.504,-.068,1.44)
}

function synthesize(mode) {
  const feather=mode==='feather'
  const bone=mode==='antler'
  const guard=mode==='guard'
  const fleece=mode==='fleece',hide=mode==='hide',silk=mode==='short'
  const field=new Float32Array(N*N)
  const dye=new Uint8ClampedArray(4*N*N),normals=new Uint8ClampedArray(4*N*N)
  let seed=68432
  const hash=()=>((seed=Math.imul(seed,1664525)+1013904223>>>0)/4294967296)
  function put(x,y,h) {
    const i=floor(x),j=floor(y),a=x-i,b=y-j
    field[pixel(i,j)]+=h*(1-a)*(1-b)
    field[pixel(i+1,j)]+=h*a*(1-b)
    field[pixel(i,j+1)]+=h*(1-a)*b
    field[pixel(i+1,j+1)]+=h*a*b
  }
  if(feather)contour(field,hash)
  else if(bone){
    // Long grooves of mineralised bone, interrupted by rough, raised
    // pearls. Integer periods keep the small tile continuous at the seam.
    for(let y=0;y<N;y++)for(let x=0;x<N;x++){
      const u=TAU*x/N,v=TAU*y/N
      const ridge=sin(17*v+.86*sin(u*3+v*5)+.57*sin(7*u+v))
      const groove=max(0,sin(11*v+.56*sin(2*u-v)+.23*sin(5*u+4*v)))**5
      field[pixel(x,y)]=.49*ridge+.24*sin(33*v+2*ridge+sin(2*u))+1.23*(hash()-.5)+.22-1.42*groove
    }
    for(let j=0;j<390;j++){
      const x=N*hash(),y=N*hash(),r=1+3.1*hash()
      for(let i=-5;i<=5;i++)for(let k=-4;k<=4;k++){
        put(x+i,y+k,1.28*max(0,1-(.63*i*i+1.6*k*k)/(r*r)))
      }
    }
  }
  else for(let i=0;i<field.length;i++)field[i]=(hash()-.5)*(hide?.679:.18)
  // Soft bundles under the individual guard hairs. Adjacent fibres
  // share an arc and the shadow from the bundle lying over them.
  if(guard)for(let i=0;i<514;i++){
    const x=N*hash(),y=N*hash(),phase=TAU*hash()
    const length=23+48*hash(),width=2+5.73*hash(),light=.81*(hash()-.485)
    const slope=.19*sin(2*TAU*x/N+1.3*sin(4*TAU*y/N))+.21*(hash()-.5)
    for(let j=0;j<length;j++){
      const t=j/length,w=width*(1-.79*t*t)
      const center=y+slope*j+1.87*sin(phase+2.81*t)
      for(let k=-w;k<w;k++){
        const q=k/w
        put(x+j,center+k,sin(3.14159*t)*(1-q*q)*(light+.47*q))
      }
    }
  }
  for(let i=0;i<(feather||bone?0:hide?2350:fleece?6108:11426);i++){
    const x=N*hash(),y=N*hash(),a=hash()*TAU
    const light=hash()**1.7-.386
    if(hide){
      put(x,y,-.436)
      if(i%17)continue
    }
    const length=fleece?27:hide?8:silk?17:guard?33:25
    const n=floor(length*(.51+.721*hash()))
    const flow=.151*sin(TAU*2*x/N+1.31*sin(TAU*4*y/N))+.159*cos(a)
    for(let j=0;j<n;j++){
      const u=j/n,phase=a+u*(fleece?7.62:2.79)
      const curve=fleece?3.07*sin(phase):.874*sin(phase)
      put(x+j+(fleece?4.03*cos(phase):0),y+flow*j+curve,light*(.74+.379*sin(u*3.14159)))
    }
  }
  // The cut ends of locks use the alpha channel. Warp a periodic comb
  // of fibres, with an independent life span for each neighbouring hair.
  const tips=guard?Float32Array.from({length:N},()=>hash()):null
  const ramp=new Uint8Array(64*4)
  for(let i=0;i<N*N;i++){
    const x=i%N,y=floor(i/N),j=4*i
    const nx=field[pixel(x-1,y)]-field[pixel(x+1,y)]
    const ny=field[pixel(x,y-1)]-field[pixel(x,y+1)]
    const grain=field[i]
    // A very small neutral region is reserved for the cornea and lip.
    const soft=feather?1:smooth(2,7,hypot(min(x,N-x),min(y,N-y)))
    const strength=soft*(feather?.749:fleece?.937:hide?.451:guard?.739:.582)
    const v=1/hypot(strength*nx,strength*ny,1)
    const tone=211+soft*grain*(feather?61:hide?19:silk?36:fleece?57:guard?56:47)
    dye[j]=tone+.676*grain
    dye[j+1]=tone
    dye[j+2]=tone-2.813*grain
    if(guard){
      const u=x*TAU/N,v=y*TAU/N
      const h=y+1.6*sin(u*2+sin(5*v))+.67*sin(4*u-7*v)
      const f=h-floor(h)
      const tip=tips[floor(h)&mask]*(1-f)+tips[(floor(h)+1)&mask]*f
      dye[j+3]=255*(.5+(tip-.5)*1.33+.13*sin(37*v+2*u)+.064*grain)
    }else dye[j+3]=255
    normals[j]=127.5+127.5*nx*v*strength
    normals[j+1]=127.5+127.5*ny*v*strength
    normals[j+2]=127.5+127.5*v
    normals[j+3]=255
    if(i<64){
      const n=Math.round(255*i/63)
      ramp[j]=ramp[j+1]=ramp[j+2]=n
      ramp[j+3]=255
    }
  }
  if(guard)earVeins(normals)
  if(bone)rhinarium(field,dye,normals,hash)
  const roughness=new DataTexture(ramp,64,1)
  roughness.name='Skin response'
  roughness.minFilter=roughness.magFilter=LinearFilter
  roughness.channel=1
  roughness.needsUpdate=true
  return {users:0,roughness,map:tile(new Uint8Array(dye.buffer),mode+' pigment'),
    normal:tile(new Uint8Array(normals.buffer),mode+' fibre normals')}
}

function profile(model) {
  const {key,span}=model
  if(key==='harbour-seal')return {kind:'short',strength:.21,roughness:.46,longhair:false,tileSize:.133}
  const kind=animalSpecies[key]?.motion==='hoof'?hoofCoat(model):key.startsWith('siamese-')?'short':'fur'
  const longhair=key.startsWith('persian-')||key.startsWith('norwegian-')
  const tileSize=longhair?.079:kind==='fleece'?.187:kind==='short'?.222:kind==='hide'?.164:.153
  const roughness=kind==='fleece'?.933:kind==='short'?.661:kind==='hide'?.721:.808
  const strength=longhair?.364:kind==='fleece'?.594:kind==='short'?.47:kind==='hide'?.394:.582
  return {kind,strength,roughness,longhair,tileSize:min(tileSize,span*.282)}
}

function release(key,set) {
  if(--set.users)return
  pool.delete(key)
  set.map.dispose()
  set.normal.dispose()
  set.detailNormal?.dispose()
  set.roughness.dispose()
}

// Choose a non-grazing projection per triangle instead of stretching
// one planar map across the brisket and muzzle. Split only vertices
// shared by different projections. Keep the opaque coat in one draw.
export function splitCharts(geo,project) {
  const src=geo.index.array,count=geo.attributes.position.count
  const used=new Uint8Array(count),index=new Uint32Array(src.length)
  const extra=[],split=new Map()
  function include(i,axis) {
    if(!used[i])used[i]=axis
    if(used[i]===axis)return i
    const key=i*8+axis
    let j=split.get(key)
    if(j==null){
      j=count+extra.length
      extra.push(i)
      split.set(key,j)
    }
    return j
  }
  for(let i=0;i<src.length;i+=3) {
    const a=src[i],b=src[i+1],c=src[i+2]
    const axis=project(a,b,c)
    index[i]=include(a,axis)
    index[i+1]=include(b,axis)
    index[i+2]=include(c,axis)
  }
  const total=count+extra.length,which=new Uint8Array(total)
  which.set(used)
  for(const [key,i] of split)which[i]=key%8
  if(extra.length){
    for(const [key,attr] of Object.entries(geo.attributes)){
      const n=attr.itemSize,src=attr.array
      const array=new src.constructor(total*n)
      array.set(src)
      for(let j=0;j<extra.length;j++)for(let k=0;k<n;k++)array[(j+count)*n+k]=src[extra[j]*n+k]
      geo.setAttribute(key,new BufferAttribute(array,n,attr.normalized))
    }
    geo.setIndex(new BufferAttribute(total<65536?new Uint16Array(index):index,1))
  }
  return {extra,which}
}

function charts(geo,cx,cy,angle,inv,scale,tip,longhair,furred) {
  const {position:p,normal:n,skinIndex:ids}=geo.attributes
  const ca=cos(angle),sa=sin(angle)
  const {extra,which}=splitCharts(geo,(a,b,c)=>{
    let x=n.getX(a)+n.getX(b)+n.getX(c)
    let y=n.getY(a)+n.getY(b)+n.getY(c)
    const z=Math.abs(n.getZ(a)+n.getZ(b)+n.getZ(c))
    const dx=p.getX(a)+p.getX(b)+p.getX(c)-3*cx
    const dy=p.getY(a)+p.getY(b)+p.getY(c)-3*cy
    const head=(dx*ca+dy*sa)*inv>.052&&Math.abs(dy*ca-dx*sa)*inv<.377
    if(head){const u=x*ca+y*sa;y=y*ca-x*sa;x=u}
    const plane=z>=Math.abs(x)&&z>=Math.abs(y)?1:Math.abs(y)>Math.abs(x)?2:3
    // On the sides of long-haired legs, run the grain down to the
    // wrist. Split only at the chart boundary, never within a triangle.
    const j=ids.getX(a)
    const leg=longhair&&j>=18&&j<34&&(j-18)%4!==3
    return leg&&plane===1?7:(head?3:0)+plane
  })
  const count=p.count,total=which.length
  const uv=new BufferAttribute(new Float32Array(total*2),2)
  for(let j=0;j<total;j++) {
    const i=j<count?j:extra[j-count],axis=which[j]
    const head=axis>3&&axis<7,plane=head?axis-3:axis
    const bone=ids.getX(i)
    const smoothPatch=bone===7||bone===8||bone===9||bone===4&&p.getX(i)>tip&&
      (!furred||geo.attributes.uv1.getX(i)<.46)
    const s=scale*(smoothPatch?.0001:axis>3?1.713:1)
    let x=(p.getX(i)-cx)*s,y=(p.getY(i)-cy)*s
    if(head){const u=x*ca+y*sa;y=y*ca-x*sa;x=u}
    const z=p.getZ(i)*s
    const u=axis===7?-y:plane===3?y:x,v=axis===7?x:plane===1?y:z
    const warp=.048*sin(u*3.86+v*.697)+.036*cos(u*1.41+1.331*v)
    uv.setXY(j,u+.017*sin(4.79*v),v+warp-(axis===1?.213:.017)*u)
  }
  geo.setAttribute(geo.hasAttribute('uv')?'uv2':'uv',uv)
}

// Preserve a continuous UV field through the moving skeleton. Run the
// grain along the cheek and down the shoulder, then along the ribs.
// A second, compact field encodes per-vertex roughness, avoiding an
// additional material group (and draw) for each pair of eyes or feet.
export function groom(part,model,hoof,options={}) {
  const geo=part.geo,{position:p,skinIndex:id,skinWeight:w,normal:n}=geo.attributes
  const m=model.anchors,seal=model.key==='harbour-seal'
  const {kind,strength,roughness,longhair,tileSize}=profile(model)
  const furred=!geo.attributes.uv&&animalSpecies[model.key]?.motion==='bound'
  const scale=1/(options.tileSize??(furred?min(tileSize,model.span*.132):tileSize))
  const inv=1/model.span
  const uv1=new BufferAttribute(new Uint16Array(p.count*2),2,true)
  const angle=m.skullTilt??0
  const cx=(m.head?.[0]??0),cy=(m.head?.[1]??0)
  const eyeDistance=m.eyes&&m.eyes[0]?m.eyes[0][0]-cx:0
  const tip=!hoof&&m.nose?m.nose[0]-max(.0006,eyeDistance*.139):Infinity
  for(let i=0;i<p.count;i++){
    const bone=id.getX(i)
    const x=p.getX(i),y=p.getY(i)
    const lid=bone===7||bone===8
    const hoofWall=hoof&&bone>=21&&bone<34&&(bone-21)%4===0
    const horn=hoof&&bone===12
    const nose=hoof&&(bone===13||bone===4&&id.getY(i)===13&&w.getY(i)>.51)
    const mouth=!seal&&bone===9
    const glint=lid?smooth(.21,.89,w.getX(i)):0
    const gloss=clamp(roughness-.081*max(0,n.getY(i))+.049*sin(x*scale*3.18+y*scale*.923),seal?.32:.49,.957)
    let r=lid?gloss*(1-glint)+.169*glint:mouth?.357:nose?.404:horn?.68:hoofWall?.46:gloss
    if(bone===4&&x>tip) {
      const centre=m.nose
      const gap=(y-centre[1])**2+p.getZ(i)**2
      // Keep short fur on the convex pads on both sides of the nose.
      if(gap<eyeDistance*eyeDistance*(furred?.12:.067))r=.421
    }
    uv1.setXY(i,(.5+63*r)/64,.5)
  }
  geo.setAttribute('uv1',uv1)
  charts(geo,cx,cy,angle,inv,scale,tip,longhair,furred)
  return finish(part,kind,options,furred?.413:strength)
}

export function plume(part,model,options) {
  const neck=part.part==='neck',back=part.part==='mantle'
  const {width,head,neck:base}=model.anchors
  const p=part.geo.attributes.position,n=part.geo.attributes.normal
  const uv=new BufferAttribute(new Float32Array(p.count*2),2)
  const uv1=new BufferAttribute(new Uint16Array(p.count*2),2,true)
  const scale=1/(options.tileSize??min(.188,width[1]*(neck?1.202:back?2.451:1.856)))
  const dx=neck?head[0]-base[0]:0,dy=neck?head[1]-base[1]:0
  const length=max(.00001,hypot(dx,dy))
  const a=neck?dx/length:back?.944:.814,b=neck?dy/length:back?.33:.581
  const radius=width[0]*(neck?.483:1)
  for(let i=0;i<p.count;i++){
    const x=p.getX(i),y=p.getY(i),z=Math.abs(p.getZ(i))
    const down=y*a-x*b
    const wrap=Math.atan2(down,max(z,.138*radius))*radius
    const sweep=neck?1:back?.043:.531
    const u=(x*a+y*b)*scale,v=(down+(wrap-down)*sweep)*scale
    uv.setXY(i,u+.036*sin(v*4.183),v+.026*sin(7.31*u+v*.93))
    const gloss=(back?.689:.748)-.074*max(0,n.getY(i))
    uv1.setXY(i,(.5+63*gloss)/64,.5)
  }
  part.geo.setAttribute('uv',uv)
  part.geo.setAttribute('uv1',uv1)
  return finish(part,'feather',options,back?.317:.43)
}

// A custom node material can own the same mip-filtered fibres as the
// standard close level. A tile lives until its last material is disposed.
export function coatTiles(kind,material) {
  let set=pool.get(kind)
  if(!set){set=synthesize(kind);pool.set(kind,set)}
  set.users++
  material.addEventListener('dispose',function unbind(){
    material.removeEventListener('dispose',unbind)
    release(kind,set)
  })
  return set
}

function finish(part,kind,options,strength) {
  const mat=new MeshStandardMaterial({
    name:kind+' coat',vertexColors:true,side:part.mat.side,metalness:0,roughness:1
  })
  const set=coatTiles(kind,mat)
  // Preserve the artist's unique UV islands for pigment. Only the small
  // shared surface normal field needs its own tiled projection.
  const source=part.mat.map
  if(source&&!set.detailNormal){
    set.detailNormal=set.normal.clone()
    set.detailNormal.channel=2
  }
  const normal=source?set.detailNormal:set.normal
  mat.map=source??set.map
  mat.normalMap=normal
  mat.roughnessMap=set.roughness
  if(source)mat.color.copy(part.mat.color)
  else mat.color.setScalar(255/211)
  mat.normalScale.setScalar(options.normalStrength??strength)
  if(options.inspect==='normals'){mat.map=normal;mat.vertexColors=false}
  if(options.inspect==='roughness'){mat.map=set.roughness;mat.vertexColors=false}
  return {...part,mat}
}
