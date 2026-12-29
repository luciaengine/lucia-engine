import {createRockNoise,clamp,mix} from './landscaping-field.js'
import {sediment,stream} from './geology.js'

// A local section runs along (ax,az). Relief moves only along (-az,ax).
// A toe, a crest and every intermediate line keep the same station coordinate.
// Thus even a projecting bed cannot fold through the next slice of the bank.
const types={
  loess:     {base:[.60,.407,.22],light:[.75,.562,.341],cover:.43},
  chalk:     {base:[.644,.609,.512],light:[.815,.775,.666],cover:.56},
  sandstone: {base:[.363,.161,.087],light:[.615,.38,.222],cover:.51},
  slate:     {base:[.072,.083,.093],light:[.195,.194,.177],cover:.31}
}
const earth=[.136,.069,.032],turf=[.119,.133,.046]
const sat=x=>clamp(x,0,1)
function smooth(a,b,v){
  const u=sat((v-a)/(b-a))
  return u*u*(3-2*u)
}
const blend=(a,b,t)=>[mix(a[0],b[0],t),mix(a[1],b[1],t),mix(a[2],b[2],t)]
const line=(d,r)=>Math.max(0,1-Math.abs(d)/r)**2
// Finite fractures form around irregularly spaced supports. A fault can
// die out in a single bed, break through several or split at the lip.
function parting(hash,u,v,pitch,width,key) {
  const centre=Math.floor(u/pitch)
  let r=0
  for(let i=centre-1;i<=centre+1;i++){
    const a=hash(i,key,0),b=hash(i,key,1),c=hash(i,key,2)
    const foot=(b-.47)*3.1,tip=foot+1.1+4.9*c
    const d=u-(i+.1+.8*a)*pitch-(a-.5)*.24*v
    const radius=width*(.56+.83*b)
    if(Math.abs(d)<radius){
      const crack=(1-smooth(.012,radius,Math.abs(d)))*
        smooth(foot-.21,foot+.26,v)*(1-smooth(tip-.28,tip+.39,v))
      r=Math.max(r,crack*(.47+.53*c))
    }
  }
  return r
}

// The same joint field cuts a groove, darkens its floor and seeds seepage.
// Distances here and in the cap are metres, independent of the sampling tier.
function faceColumn(cfg,toe,crest,bend) {
  const {kind,rows,noise,ax,az,waterLevel,erosion,depth}=cfg
  const {fbm2,fbm3,worley2,hash3i}=noise
  const {base,light,cover}=types[kind]
  const u=toe[0]*ax+toe[2]*az,h=crest[1]-toe[1]
  const shoulders=fbm2(.36*u,6.17,4),drain=fbm2(1.11*u,27.14,3)
  const coverDepth=Math.min(.38*h,cover*(1+.58*shoulders+.52*drain))
  const profile=[]
  for(let j=0;j<=rows;j++){
    const t=j/rows,y=mix(toe[1],crest[1],t),up=y-toe[1],down=crest[1]-y
    const x=mix(toe[0],crest[0],t),z=mix(toe[2],crest[2],t)
    const swell=fbm2(u*.55,y*.65,3),grain=fbm2(u*4.8,y*5.4,3)
    const warp=fbm3(u*1.25,1.31*y,3.8,3),scar=fbm2(2.35*u+.29*warp,y*.88,3)
    const plane=u+.18*swell+.093*warp+.03*grain
    const lifted=fbm2(u*.83+13.4,y*1.52,3)
    const chip=fbm2(u*4.32+17.6,y*6.4,2)
    const root=down-coverDepth-.069*warp
    const soil=1-smooth(-.09,.12,root),moss=1-smooth(.012,.153+.095*drain,down)
    const stain=smooth(.03,.53,-drain-.4*scar)
    const wl=waterLevel==null?up-.09:y-waterLevel
    const wet=waterLevel==null?0:1-smooth(-.04,(kind==='loess'?.39:.18)+.32*stain,wl+.06*warp)
    let cut=0,offset=0,tone=.35,band=0
    if(kind==='loess'){
      // Deep vertical piping beneath interrupted turf. Runoff collects into
      // widening slots and a scalloped, saturated foot below the pale silt.
      const channel=plane+.085*y+.123*warp
      const slot=parting(hash3i,channel,y+.35*warp,1.82,.33,143)
      const chute=parting(hash3i,u+.03*y+.19*drain+.09*scar,y,.87,.17,76)
      const pipes=smooth(.03,.61,-scar+.25*grain)
      const slump=fbm2(.39*u-14.2,.36*y+.17*lifted,3)
      const hollow=smooth(.02,.53,-slump+.23*scar-.18*lifted)
      cut=sat(.71*slot+.34*chute+.31*pipes+.27*hollow)
      band=line(y-.37-.27*shoulders-.034*plane,.31)
      offset=.31*shoulders+.215*swell+.14*scar+.067*grain+.064*chip-.52*hollow
        -erosion*(.52*slot+.23*chute+.19*pipes+.27*line(wl-.04,.57)+.11*line(root,.36))
      tone=.46+.39*slump+.38*warp-.43*band-.46*stain
    }else if(kind==='chalk'){
      // Chalk flints sit on long low-angle seams. A full-height fracture
      // and the tide notch are independent of the depth of the soil cover.
      const strike=plane+.072*y+.31*shoulders
      const seam=y+.051*u+.079*swell+.014*grain
      const hinge=parting(hash3i,strike,y,2.77,.36,312)
      const flute=parting(hash3i,u-.076*y+.1*warp,y,.74,.15,92)
      const wedge=worley2(plane*.46+.33*y,.67*y+.19*warp)
      const lost=smooth(.19,.62,fbm2(u*.74,.89*y,2))*smooth(.01,.31,wedge.f2-wedge.f1)
      band=line(seam-2.1,.122)+line(seam-3.68,.105)+line(seam-1.54,.088)
      cut=sat(.88*hinge+.26*band+.27*flute+.43*lost)
      offset=.29*shoulders+.242*swell+.14*scar+.05*grain+.037*chip
        -erosion*(.87*hinge+.086*band+.175*flute+.46*line(wl-.06,.72)+.48*lost)
      tone=.58+.24*swell+.33*warp-.88*band-.48*stain
    }else if(kind==='sandstone'){
      // Thick resistant beds, erodible seams and two joint sets. The same
      // dipping sediment reference is used by the standalone red sandstone.
      const bed=sediment(x,y,z)+.054*warp
      const seam=bed+.082*lifted+.032*grain
      const sill=smooth(.75,.92,seam)-smooth(1.69,1.81,seam)
      const eave=smooth(2.26,2.44,seam)-smooth(3.88,4.24,seam)
      const breakLine=1-smooth(.013,.151,Math.abs(seam-1.85))
      const stepped=plane+.13*bed
      const joint=parting(hash3i,stepped,y,2.7,.38,104)
      const cross=parting(hash3i,plane-.51*bed,y,1.73,.218,34)
      const patch=fbm2(u*.53+1.8,y*.42,3)
      const factor=smooth(-.23,.56,patch+.31*swell+.041*grain)
      const lost=smooth(.09,.26,fbm2(stepped*.52,12.41,2)-.34*joint)*(.38*sill+.61*eave)
      band=breakLine*(.37+.63*factor)+line(seam-.69,.184)*factor+line(seam-3.19,.137)*(1-factor)
      cut=sat(.63*band+.87*joint+.38*cross+.36*lost)
      offset=.33*shoulders+.31*swell+.148*warp+.059*grain+.036*chip+.21*sill+.31*eave
        -erosion*(.34*band+.71*joint+.26*cross+.19*line(root-.09,.4)+.79*lost)
      tone=.26+.36*sill+.46*line(seam-3.05,.48)+.46*warp+.14*patch-.26*stain
    }else{
      // Oblique cleavage is cut by a sparse conjugate family. Keep the
      // continuous distance to a parting, never displace by a cell index.
      const dip=y*.79-u*.55+.131*swell+.026*warp
      const along=u*.82+y*.57
      const crack=parting(hash3i,dip+.043*grain,1.75+along*.32,.687,.22,29)
      const joint=parting(hash3i,along+warp*.13,y,2.38,.29,173)
      const sheets=fbm2(along*.28+24.3,dip*2.35,3)
      const breakage=worley2(.46*along+.15*grain,dip*1.12)
      const cell=breakage.f2-breakage.f1
      const vein=line(cell,.15)*smooth(-.41,.4,lifted)
      const broken=smooth(.03,.49,sheets+.48*scar)*smooth(.0,.32,cell)
      band=smooth(.07,.38,-sheets)
      cut=sat(.32*band+.81*joint+.48*vein+.59*crack)
      offset=.32*shoulders+.26*swell+.118*warp+.49*sheets+.052*grain+.024*chip
        +.36*broken-erosion*(.71*joint+.226*crack+.113*vein)
      tone=.32+.27*warp+.21*broken+.37*sheets-.27*stain
    }
    const rootShade=line(root,.21)*(.76+.3*warp)
    const envelope=smooth(0,.27,up)*smooth(0,.31,down)
    const lip=.117*line(down-.1,.21)-.126*erosion*rootShade
    // Positive curvature places the channel centre on the exposed side.
    const scour=waterLevel==null?0:erosion*(.08+.39*Math.max(0,bend))*line(wl-.07,.82)
    const relief=clamp((offset*(1-soil*.83)+lip-scour)*envelope,-.72*depth,.68*depth)
    const color=blend(blend(blend(base,light,sat(tone)),earth,soil),turf,moss)
    const shade=(1+.236*grain+.175*warp)*(1-.65*cut)*(1-.33*rootShade)*(1-.53*wet)
    profile.push([x-az*relief,y,z+ax*relief,...color.map(v=>v*shade),soil,wet,cut,moss,relief])
  }
  // Horizon angles in section space pick up contact under a projecting lip.
  for(let j=1;j<rows;j++){
    const v=profile[j]
    let above=-1,below=-1
    for(let k=1;k<=Math.min(rows,rows*.33);k*=2){
      if(j+k<=rows)above=Math.max(above,(profile[j+k][10]-v[10])*rows/(h*k))
      if(j>=k)below=Math.max(below,(profile[j-k][10]-v[10])*rows/(h*k))
    }
    const light=1-.48*sat((Math.atan(above)+Math.atan(below))*.56)
    for(let k=3;k<=5;k++)v[k]*=light
  }
  return profile
}

// Monotone cubic Hermite derivatives in the projected station coordinate.
// Each interval uses just its endpoints and one neighbour on each side.
function tangent(a,b,c,k) {
  const d=(b[k]-a[k])/(b.s-a.s),e=(c[k]-b[k])/(c.s-b.s)
  return d*e>0?2*d*e/(d+e):0
}
function span(a,b,c,d,steps,cfg){
  const ds=c.s-b.s
  const curve=k=>{
    const v=b[k],w=c[k]
    const p=a?ds*tangent(a,b,c,k):w-v,q=d?ds*tangent(b,c,d,k):w-v
    return t=>mix(v,w,t*t*(3-2*t))+t*(1-t)*(p*(1-t)-q*t)
  }
  const front=curve('front'),bottom=curve('bottom'),back=curve('back'),height=curve('height')
  const angle=(a,b)=>Math.atan2(b.front-a.front,b.s-a.s)
  const k0=a?clamp((angle(b,c)-angle(a,b))*1.6,-1,1):0
  const k1=d?clamp((angle(c,d)-angle(b,c))*1.6,-1,1):0
  const {ax,az}=cfg
  const columns=[]
  for(let i=0;i<steps;i++){
    const t=i/steps,s=mix(b.s,c.s,t),v=front(t),w=back(t),y=bottom(t)
    const toe=[ax*s-az*v,y,az*s+ax*v]
    const freedom=smooth(0,.37,Math.min(t,1-t)*ds)
    const rim=w+freedom*.39*cfg.noise.fbm2(s*1.52,25,4)
    const crest=[ax*s-az*rim,y+height(t)+freedom*.24*cfg.noise.fbm2(s*1.21,6.52,4),az*s+ax*rim]
    const bend=mix(k0,k1,t*t*(3-2*t))
    columns.push({toe,crest,bend,face:faceColumn(cfg,toe,crest,bend)})
  }
  return columns
}

function controls(stations,axis){
  if(!Array.isArray(stations)||stations.length<2||stations.length>2048)
    throw RangeError('Expected 2 to 2048 cliff stations')
  const validPoint=p=>Array.isArray(p)&&p.length===3&&[...p].every(v=>Number.isFinite(v)&&Math.abs(v)<10000)
  const ids=new Set()
  for(const p of stations){
    if(!p||typeof p.id!=='string'||!p.id||ids.has(p.id)||!validPoint(p.toe)||!validPoint(p.crest))
      throw RangeError('Cliff stations need distinct IDs and local XYZ pairs')
    ids.add(p.id)
  }
  const first=stations[0].toe,last=stations.at(-1).toe
  let dir=axis
  if(dir===undefined){
    const dx=last[0]-first[0],dz=last[2]-first[2]
    dir=[dx,dz]
    // A transverse setback gives the section normal, even if a bend ends
    // further out than it started. Vertical stations use the endpoint chord.
    for(const {toe,crest} of stations){
      const x=toe[2]-crest[2],z=crest[0]-toe[0]
      if(Math.hypot(x,z)<1e-5)continue
      dir=x*dx+z*dz<0?[-x,-z]:[x,z]
      break
    }
  }
  if(!Array.isArray(dir)||dir.length!==2||![...dir].every(Number.isFinite))throw RangeError('Expected a horizontal axis')
  const size=Math.hypot(...dir)
  if(!(size>1e-6&&Number.isFinite(size)))throw RangeError('Cliff axis must have length')
  const ax=dir[0]/size,az=dir[1]/size
  const along=p=>ax*p[0]+az*p[2],out=p=>ax*p[2]-az*p[0]
  let previous=-Infinity
  const points=stations.map(({id,toe,crest})=>{
    const s=along(toe),height=crest[1]-toe[1]
    if(Math.abs(along(crest)-s)>1e-5)throw RangeError('Align the toe and crest across the cliff axis')
    if(s-previous<.08||height<.4||height>30)throw RangeError('Order stations along the axis with at least 8 cm spacing and 0.4 to 30 m rise')
    previous=s
    return {id,s,front:out(toe),back:out(crest),bottom:toe[1],height}
  })
  return {points,ax,az}
}

// Each interval stores the left edge only. The next interval owns the exact
// shared column, including normals. Rebuild the inexpensive index strip once.
export function cliffLine(options={},cache=new Map()){
  if(!options||typeof options!=='object'||!(cache instanceof Map))throw RangeError('Expected cliff options and a station cache')
  const {id='bank',stations,axis,kind='loess',seed=42,depth=2.4,erosion=.7,waterLevel=null,lod='near'}=options
  if(typeof id!=='string'||!id||typeof kind!=='string'||!Object.hasOwn(types,kind)||!Number.isFinite(seed)||
    !Number.isFinite(depth)||depth<.15||depth>30||!Number.isFinite(erosion)||erosion<0||erosion>1||
    (waterLevel!==null&&!Number.isFinite(waterLevel))||!['near','mid','far'].includes(lod))
    throw RangeError('Invalid cliff line options')
  const {points,ax,az}=controls(stations,axis)
  const quality={near:4,mid:2,far:1}[lod],rows=12*quality
  const cfg={kind,ax,az,depth,erosion,waterLevel,rows,noise:createRockNoise(stream(seed,id,'strata')()*4294967296)}
  const data=new Map(),columns=[],sections=[],changed=[]
  for(let i=0;i<points.length-1;i++){
    const a=points[i-1],b=points[i],c=points[i+1],d=points[i+2]
    const steps=quality*Math.ceil(Math.hypot(c.s-b.s,Math.max(Math.abs(c.front-b.front),Math.abs(c.back-b.back)))/.395)
    if((columns.length+steps+1)*(rows+8)>480000)throw RangeError('Split this long cliff into smaller runs')
    const key=b.id,signature=JSON.stringify([id,kind,ax,az,depth,erosion,waterLevel,seed,lod,a,b,c,d])
    let chunk=cache.get(key)
    if(chunk?.signature!==signature){
      chunk={signature,columns:span(a,b,c,d,steps,cfg)}
      changed.push(key)
    }
    data.set(key,chunk)
    sections.push({id:key,first:columns.length,steps})
    for(const column of chunk.columns)columns.push(column)
  }
  const {toe,crest}=stations.at(-1)
  columns.push({toe,crest,bend:0,face:faceColumn(cfg,toe,crest,0)})
  const result=shell(columns,cfg)
  const removed=[...cache.keys()].filter(k=>!data.has(k))
  for(const key of removed)cache.delete(key)
  for(const [key,value] of data)cache.set(key,value)
  return {id,kind,lod,seed,depth,waterLevel,rows,sections,changed,removed,...result}
}

// Zip unequal rails at the end returns. The concealed back only needs
// two vertices per interior station, whereas the end caps follow every bed.
function shell(columns,{rows,ax,az,depth,noise}){
  const n=columns.length,front=rows+1
  const p=[],rgb=[],masks=[],tri=[]
  const crest=new Float32Array(3*n),toe=new Float32Array(3*n),bend=new Float32Array(n)
  const min=[Infinity,Infinity,Infinity],max=min.map(x=>-x)
  function vertex(x,y,z,r,g,b,soil,wet,cut,green){
    const i=p.length/3
    p.push(x,y,z)
    rgb.push(r,g,b)
    masks.push(Math.round(255*soil),Math.round(255*wet),Math.round(255*cut),Math.round(255*green))
    return i
  }
  function strip(a,b){
    let i=0,j=0
    while(i<a.length-1||j<b.length-1){
      if(j===b.length-1||i<a.length-1&&(i+1)*(b.length-1)<(j+1)*(a.length-1)){
        tri.push(a[i],b[j],a[i+1]);i++
      }else{
        tri.push(a[i],b[j],b[j+1]);j++
      }
    }
  }
  // Dense face first, in column-major order, for collision and sampling.
  for(const [i,c] of columns.entries()){
    crest.set(c.crest,3*i);toe.set(c.toe,3*i);bend[i]=c.bend
    for(const v of c.face)vertex(...v)
  }
  let prev
  for(const [i,c] of columns.entries()){
    const end=i===0||i===n-1
    const face=Array.from({length:front},(_,j)=>i*front+j)
    const back=[],top=[face.at(-1)]
    const q=end?rows:1
    for(let j=0;j<=q;j++){
      const index=j*rows/q,t=j/q
      const x=mix(c.toe[0],c.crest[0],t)+az*depth
      const y=mix(c.toe[1],c.crest[1],t)
      const z=mix(c.toe[2],c.crest[2],t)-ax*depth
      const value=c.face[index]
      back.push(vertex(x,y,z,...value.slice(3,10)))
    }
    const [x,y,z]=c.crest
    if(!end)for(const d of [.06,.26,.59,.85]){
      const u=x+az*d*depth,v=z-ax*d*depth
      const fold=noise.fbm2(u*1.61,v*1.61,3)
      const shade=.91+.58*fold
      top.push(vertex(u,y+.064*fold+.055*Math.sin(d*Math.PI),v,...turf.map(a=>a*shade),1,0,0,1))
    }
    top.push(back.at(-1))
    if(prev){
      strip(prev.face,face)
      strip(prev.top,top)
      strip(back,prev.back)
      strip([prev.back[0],prev.face[0]],[back[0],face[0]])
    }
    if(i===0)strip(back,face)
    if(i===n-1)strip(face,back)
    prev={face,back,top}
  }
  const positions=new Float32Array(p),indices=p.length/3>65535?new Uint32Array(tri):new Uint16Array(tri)
  const normals=new Float32Array(p.length)
  for(let f=0;f<indices.length;f+=3){
    const a=indices[f]*3,b=indices[f+1]*3,c=indices[f+2]*3
    const u=positions[b]-positions[a],v=positions[b+1]-positions[a+1],w=positions[b+2]-positions[a+2]
    const x=positions[c]-positions[a],y=positions[c+1]-positions[a+1],z=positions[c+2]-positions[a+2]
    const nx=v*z-w*y,ny=w*x-u*z,nz=u*y-v*x
    const length=Math.hypot(nx,ny,nz)
    if(!(length>1e-7))throw RangeError('Degenerate cliff. Use local metric coordinates and a gentler path')
    for(const offset of [a,b,c]){
      normals[offset]+=nx/length;normals[offset+1]+=ny/length;normals[offset+2]+=nz/length
    }
  }
  for(let i=0;i<positions.length;i+=3){
    const d=Math.hypot(normals[i],normals[i+1],normals[i+2])
    if(!(d>0))throw RangeError('Invalid cliff normal')
    for(let j=0;j<3;j++){
      min[j]=Math.min(min[j],positions[i+j]);max[j]=Math.max(max[j],positions[i+j])
      normals[i+j]/=d
    }
  }
  return {positions,normals,indices,colors:new Float32Array(rgb),masks:new Uint8Array(masks),
    toe,crest,bend,bounds:{min,max},triangles:tri.length/3}
}
