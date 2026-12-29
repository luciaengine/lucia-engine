import {createVolumeNoise} from './landscaping-field.js'
import {elbeBed,sediment,stream} from './geology.js'

export const clamp=(v,a=0,b=1)=>Math.max(a,Math.min(b,v))
export const mix=(a,b,t)=>t===1?b:a+(b-a)*t
export function rise(a,b,x){
  const t=clamp((x-a)/(b-a))
  return t*t*(3-2*t)
}
const ridge=(x,r)=>1-rise(0,r,Math.abs(x))

// Local station frames depend on the immediate neighbours only. Interpolating
// the two cross sections gives an exact common cut, even on a sloping reach.
export function frames(stations) {
  if(!Array.isArray(stations)||stations.length<2)throw RangeError('A gorge needs at least two stations')
  const seen=new Set(),legs=[]
  const result=stations.map((s,i)=>{
    if(!s||typeof s.id!=='string'||!s.id.trim()||seen.has(s.id))throw RangeError('Missing or duplicate gorge station id')
    seen.add(s.id)
    const {id,center,width,left,right,fall,chock,recess}=s
    if(!Array.isArray(center)||center.length!==3||!center.every(v=>Number.isFinite(v)&&Math.abs(v)<1e5)
      ||![width,left,right].every(v=>Number.isFinite(v)&&v>=1.5&&v<=100))
      throw RangeError('Use local metre coordinates, widths and wall heights in [1.5, 100] at '+id)
    if([fall,recess].some(side=>side!==undefined&&side!=='left'&&side!=='right')||chock!==undefined&&typeof chock!=='boolean')
      throw RangeError('Expected a fall or recess side or a boolean chock at '+id)
    if((fall||chock||recess)&&i===stations.length-1)throw RangeError('An extra feature requires an outgoing span at '+id)
    const [x,y,z]=center
    if(i>0){
      const p=stations[i-1].center,dx=x-p[0],dz=z-p[2],d=Math.hypot(dx,dz)
      if(d<.75||Math.abs(y-p[1])>d*.75)throw RangeError('Stations too close or bed too steep at '+id)
      legs.push([-dz/d,dx/d,d])
    }
    return {id,x,y,z,width,left,right}
  })
  for(const [i,s] of result.entries()){
    const a=legs[i-1]??legs[i],b=legs[i]??a
    const x=a[0]+b[0],z=a[1]+b[1],d=Math.hypot(x,z)
    if(d<1e-4)throw RangeError('Gorge doubles back at '+s.id)
    s.nx=x/d;s.nz=z/d
    if(i===0)continue
    const p=result[i-1]
    // A non-positive Jacobian anywhere across the two outer rails would
    // fold the wall into itself. Its extrema are at the four corners.
    const turn=Math.abs(s.nx*p.nz-s.nz*p.nx)
    const span=a[2]*Math.min(a[0]*p.nx+a[1]*p.nz,a[0]*s.nx+a[1]*s.nz)
    if(span<=(Math.max(s.width,p.width)/2+2.6)*turn+.04)
      throw RangeError('Widen the bend or separate stations at '+s.id)
  }
  return result
}

export function cross(a,b,u) {
  return {x:mix(a.x,b.x,u),y:mix(a.y,b.y,u),z:mix(a.z,b.z,u),
    nx:mix(a.nx,b.nx,u),nz:mix(a.nz,b.nz,u),width:mix(a.width,b.width,u),
    left:mix(a.left,b.left,u),right:mix(a.right,b.right,u)}
}

export function point(c,d,h) {
  return [c.x+c.nx*d,c.y+h,c.z+c.nz*d]
}

// Each joint separates two gently tilted panels with independent retreats.
// The active boundary changes half a pitch away from the seam, where both
// branches evaluate the same panel. No discrete cell value reaches a vertex.
function plate(hash,u,y,pitch,key) {
  const i=Math.round(u/pitch),r=hash(i,key,93),phase=hash(i,key,45)
  const d=u-pitch*(i+.58*(r-.5))
  const span=1.77+4.4*hash(i,key,78)
  const z=y/span+phase
  const damage=.21+.79*rise(.51,.19,Math.abs(z-Math.round(z)))
  const w=Math.min(pitch*.19,.137+.173*hash(i,key,17))
  const notched=ridge(d,w*1.08)*damage
  const plane=k=>(hash(k,key,13)-.5)*1.15+(hash(k,key,29)-.5)*.51*(u/pitch-k-.5)
  const face=mix(plane(i-1),plane(i),rise(-w*.54,w*.74,d))
  // A secondary ridge may reach beyond the cell that owns its joint.
  // Fade it along the last tenth of the pitch before the next panel.
  return {face,notched,edge:d,weight:rise(.5,.4,Math.abs(u/pitch-i))}
}

// A few large concave shelters merge at the weaker layer. Eccentric mouths
// and small neighbouring hollows break the arch, especially near its foot.
function hollows(hash,s,h,warp) {
  let cavity=0
  const a=Math.round(s/1.76)
  for(let i=a-1;i<=a+1;i++){
    const strength=hash(i,52,81)
    if(strength<.26)continue
    const x=(s-i*1.76-.86*(hash(i,8,2)-.5))
    const y=h-.55-.82*hash(i,18,40)
    const u=(x+.12*y)/(.44+.89*hash(i,65,41))
    const v=(y-.21*x)/(.43+.55*hash(i,91,16))
    const d=Math.sqrt(u*u+v*v)+.19*warp
    const cut=1-rise(.47,1.08,d)
    const smaller=ridge(Math.hypot((u-.92)*1.89,(v+.31)*1.74)+.13*warp,1)
    cavity=Math.max(cavity,(cut*(.98-.48*d)+.46*smaller)*strength)
  }
  return cavity
}

// Unequal faults across massive limestone. Interpolate two planes only
// close to their common break. Vary damage along strike, so a joint can
// open at the foot and disappear into the wall above it.
function fault(hash,u,v,pitch,key) {
  const x=u/pitch,k=Math.round(x)
  const d=(x-k-.54*(hash(k,key,27)-.5))*pitch
  const gap=.224+.217*hash(k,key,13)
  const run=v/(2.7+hash(k,key,20)*4.8)+hash(k,key,40)
  const open=rise(.43,.11,Math.abs(run-Math.round(run)))
  const face=i=>1.29*(hash(i,key,51)-.5)+(hash(i,key,3)-.5)*.81*(x-i-.5)
  const t=rise(-gap,gap*.69,d)
  const notch=ridge(d,gap*1.35)*(.09+.91*open)
  return {plane:mix(face(k-1),face(k),t),notch}
}

// A dry passage is carved by overlapping sweeps. Each scoop has a
// different height, lean and radius. Its centre slides sideways as the
// stream cuts down. The cubic shoulder goes to zero before a neighbour
// drops out of the three-cell window.
function sweeps(hash,u,h,key) {
  const pitch=3.63,index=Math.round(u/pitch)
  let depth=0,stain=0
  for(let i=index-1;i<=index+1;i++){
    const x=u-pitch*(i+.64*(hash(i,key,0)-.5))
    const y=h-.52-3.6*hash(i,key,1)
    const v=y/(2.58+hash(i,key,2)*3.94)
    const radius=1.22+1.47*hash(i,key,3)
    const axis=x+(hash(i,key,4)-.5)*1.38*Math.sin(v*2.8)+.28*Math.sin(v*4.86+.8)
    const d=axis/radius
    const lobe=rise(1,0,d*d+v*v)
    const lip=rise(1,0,((axis+.81*radius)/(1.46*radius))**2+(v+.19)**2)
    const fade=rise(1.5,1.05,Math.abs(u/pitch-i))
    depth+=((.56+hash(i,key,5)*.82)*lobe-.53*lip)*fade
    stain+=lobe*fade*(.46+.47*hash(i,key,6))
  }
  return {depth,stain}
}

// Soft stops retain the model's clearance bounds without clipping a
// deeply eroded alcove to a flat surface.
function relief(d) {
  if(d<-.56)return -.83+.27/(1+(-.56-d)/.27)
  if(d>1.17)return 1.53-.36/(1+(d-1.17)/.36)
  return d
}

export function field(seed,material){
  const noise=createVolumeNoise((stream(seed,'gorge','mass')()*4294967296)>>>0)
  const {fbm2,fbm3,value3:n}=noise
  const hash=createVolumeNoise(stream(seed,'gorge','fracture')()*1e8).hash3i
  const alpine=material==='limestone',dry=material==='sandstone'
  const shift=stream(seed,'gorge','bedding')()*.68

  function face(c,side,t) {
    const sign=side==='left'?-1:1,half=c.width*.5
    const x=c.x+c.nx*half*sign,z=c.z+c.nz*half*sign
    const crown=c[side],s=x*.59-z*.81,b=x*.81+z*.59
    const shoulder=fbm2(x*.39+25,z*.39,3)
    const tower=fbm2(x*.24+62,z*.24-13,2)
    const top=crown+Math.min(crown*.19,1.8)*(.84*shoulder+.54*tower)
    // Spend more rows at eye level and below the waterline than at the rim.
    const lift=clamp(1-5/top,.2,.79)
    const level=(top+.46)*t*(1-lift*(1-t))-.46
    const h=level-(alpine?.46:.18)*rise(.38,-.46,level)
    const y=c.y+h
    const a=fbm3(x*.92,y*.75,z*.92,3)
    const w=fbm3(x*2.7+6,y*2.35,z*2.7,2)
    const fleck=n(x*6.2,y*5.7,z*6.2)-.5
    const low=fbm3(x*.34-7,y*.23,z*.34,2)
    const bed=alpine?y-.44*x+.23*z+1.15*Math.sin(z*.17+.16*x)
      :dry?sediment(x,y,z)+.19*Math.sin(.43*s+.49*y):elbeBed(x,y,z)
    const stratum=bed+.047*a+shift+.016*w
    const warp=.102*a+.036*w+.139*low
    const vein=n(.56*x+40,.21*y,.56*z)
    const flow=rise(.32,.75,vein+.17*w)
    const toe=rise(2.4,.28,h)
    let cut,ledge,joint,depth,blush,oxide
    if(alpine) {
      // The broad bedding and two independent fault sets keep their dip
      // across the river. Flow rounds the lower few metres only.
      const dip=fault(hash,stratum+.17*low+.053*a,s,2.92,16)
      const block=fault(hash,s+.51*y+.61*low+warp,b+.74*y,3.83,11)
      const cross=fault(hash,b-.94*y-.26*low+.68*warp,s,4.52,12)
      const shelf=rise(.38,.84,vein+.46*low)
      joint=Math.max(block.notch,cross.notch*.76)
      ledge=dip.notch
      const bowl=n(.236*x+37,.388*y+.7,.314*z+18)
      const rolled=rise(3+.74*low,.18,h)
      const lip=h-.33-.62*shoulder-.19*a-.37*tower
      const polish=ridge(lip,.86+.53*bowl)
      cut=polish*(.26+.73*rise(.16,.76,bowl+.26*low))+.48*shelf*ridge(lip-1.54-.37*low,.82)
      const wedge=Math.max(block.plane*.91+.23*low,cross.plane*.83-.15-.17*dip.plane)
      const broken=1.03*wedge+.93*dip.plane+.41*ledge+.32*joint
      const face=.56*tower+.36*low+.124*a+.068*w-.32
      depth=face+broken*(1-.42*rolled)+.61*(bowl-.5)*rolled+cut-.12*rise(2,7,h)
      blush=rise(-.24,.56,low+.25*a+.34*rolled-.42*dip.plane)
      oxide=.24*ledge+.26*shelf
    }else if(dry){
      // Low frequency bulges survive reduction. Long, arcuate hollows
      // enclose the wash, with rare splits that open above the scour zone.
      const along=-.92*z+.39*x,sideKey=sign<0?62:93
      const swing=.94*(n(x*.19+2,y*.28-.71,z*.19+9)-.5)+.13*low
      const scour=sweeps(hash,along+.26*y+swing,h+.23*low,sideKey)
      const rub=n(x*.28-5,y*.41+.137*s,z*.23+21)
      const rock=plate(hash,s+.29*swing-.16*y+.24*low,y,4.82,32)
      const crest=rise(.91,4.84,h+.83*low)
      joint=rock.notched*crest
      const course=stratum+.51*Math.sin(.387*s-.21*y)+.51*low
      ledge=.34*ridge(course-2.67,.43)+.55*ridge(course-5.31,.32)
      const lip=h-.63-.71*low-.34*tower-.37*shoulder
      cut=(.16+.42*rub)*ridge(lip,.92+.43*rub)+.49*scour.stain
      const body=1.02*(rub-.5)+.61*low+.81*tower-.18
      depth=body+.94*scour.depth+cut-.19*scour.stain+.043*a+.011*w
        +crest*(.41*rock.face+.147*joint+.096*ledge)
      const buried=.34*tower+.23*low+.21*scour.depth-.18
      depth=mix(buried,depth,rise(-.11,1.31,h))
      blush=rise(.24,.81,rub-.22*low+.26*shoulder+.25*toe)
      oxide=rise(.16,.72,vein-.28*scour.stain+.38*low)
    }else{
      const major=plate(hash,s+.068*y+warp,y,2.44,1)
      const minor=plate(hash,b-.12*y+.73*warp,y,1.75,2)
      joint=Math.max(major.notched,minor.notched*.81)
      const panels=.69*major.face+.42*minor.face
      // Elbe clusters. Wide rounded cheeks, a hard double bench and lenses
      // of soft sandstone that merge into a scalloped, washed-out foot.
      const k=stratum+.063*Math.sin(2.11*stratum)+.12*low
      const slice=plate(hash,k,s,1.38,4)
      const band=rise(-.61,.34,low+.43*shoulder)
      ledge=slice.notched+.44*ridge(slice.edge-.256,.108)*band*slice.weight
      const porous=fbm3(x*1.28+11,stratum*1.79,z*1.28,2)
      const chamber=h<2.8?hollows(hash,s+.27*b,h,a+.56*w):0
      const pocket=rise(.18,.58,porous+.22*flow+.21*w)
      const seam=ridge(h-.88-.24*a-.37*tower,.71)
      cut=.24*seam*(.4+flow)+.39*pocket*(.43+.64*seam)+.16*toe+1.07*chamber
      const nose=rise(.48,.16,Math.abs(slice.edge+.34))*rise(.1,.65,1-vein)*slice.weight
      depth=.69*tower+.51*low+.17*a+.069*w+.76*panels+.35*slice.face
        +.21*ledge+.35*joint+cut-.17*nose-.23
      blush=clamp(.71*ridge(slice.edge+.22,.22)*slice.weight+.38*toe+.18+.38*low+.32*chamber)
      oxide=clamp(.54*ledge+.34*joint)*(.45+.51*flow)
    }
    // A broad roll-off at the crest removes the thin lip of a cut heightfield.
    const rim=rise(.892,1,t)
    const offset=relief(depth+(dry?.009:alpine?.038:.057)*fleck+.42*rim)*Math.min(1,c.width*.31)
    const d=half+offset
    const wet=dry?0:clamp(.85*rise(.82,.1,h)+.59*flow+.12*cut)
    const growth=dry?0:clamp(.64*rim+.42*flow+.3*joint+.22*w+.17*ledge-.11)
    const light=dry?clamp(1-.27*joint-.16*cut-.12*ledge+.07*a+.034*w,.52,1.12)
      :clamp(1-(alpine?.23:.39)*joint-.24*cut-.175*ledge+.16*a+.091*w,.33,1.15)
    const stain=clamp(.16+.51*flow+.28*wet+.19*w)
    const rgb=alpine?[.142+.149*blush-.063*stain+.093*oxide,.16+.123*blush-.044*stain+.036*oxide,.157+.108*blush-.03*stain]
      :dry?[.38+.14*blush+.038*oxide,.092+.09*blush-.024*oxide,.044+.043*blush-.017*oxide]
      :[.112+.167*blush+.088*oxide-.076*stain,.112+.151*blush+.02*oxide-.064*stain,.103+.147*blush-.023*oxide-.053*stain]
    // Diffuse sky is more restricted at the base of a deep slit. Keep
    // the profile broad so the exposure does not trace individual rows.
    const sky=rise(.14,1.04,(h+1.24)/(c.width*1.36))
    const shade=dry?.69+.41*sky:alpine?.83+.24*sky:.92+.11*sky
    return {p:point(c,sign*d,h),d,h,rgb:rgb.map(v=>v*light*shade),
      mask:[rim,wet,joint,growth],ao:clamp(light-.09*wet,.28,1)}
  }

  // A low group of linked shelters and a second generation of smaller pits
  // follow one softer bed. The axes below are metres, measured from the
  // local floor. The shoulders blend into the same wall on both sides.
  function recess(sample,c,sign,s,fade){
    const {h}=sample
    if(h>4.1||Math.abs(s)>3.4)return
    const a=fbm2(s*1.41+4,h*2.17,3),w=fbm2(s*5.7,h*6.2,2)
    const v=h+.058*a+.032*w+.064*s
    const u=s+.117*a+.039*w
    if(dry){
      const port=rise(3.24,.84,Math.abs(s))*rise(4.09,1.76,h)*fade
      const axis=s+.59*Math.sin(h*1.36+.44*s)-.47*h
      const relief=.85*ridge(axis,1.54)-.39*ridge(axis+1.7,1.6)+.28*ridge(h-.61+.37*Math.sin(s),.88)
      sample.d=mix(sample.d,c.width*.5+relief+.043*a,port*.78)
      sample.p=point(c,sign*sample.d,h)
      sample.ao*=1-port*.16*ridge(axis,1.54)
      return
    }
    if(alpine){
      // A limestone chute deepens towards a swirl at the water line.
      const bend=u+.31*Math.sin(v*1.31)-.34*v+.19
      const port=(1-rise(1.18,2.88,Math.abs(s)))*(1-rise(2.07,4.04,h))*fade
      const groove=ridge(v-.68+.23*Math.sin(.94*u+.25*v),.92)
      const pit=1-rise(.38,1.27,Math.hypot((bend+.57)*1.13,(v-.33)*1.44))
      const scour=.95*pit+.27*groove
      const flutes=ridge(bend-.47,.53)+.6*ridge(bend+1.33,.49)
      const retreat=.038+.32*flutes+scour+.081*a+.043*w
      sample.d=mix(sample.d,c.width*.5+retreat,port*.74)
      sample.p=point(c,sign*sample.d,h)
      sample.ao*=1-port*.31*scour
      return
    }
    const niche=(x,y,r,k,lean)=>{
      const X=(u-x+(v-y)*lean)/r,Y=(v-y)/k
      const d=Math.hypot(X,Y)+.081*w
      return 1-rise(.52,1.08,d)
    }
    // Two members of the same soft bench. A bank of small, rounded
    // chambers on one side grades into a broader blind arch on the other.
    const porch=sign<0
    const cut=porch?Math.max(
      niche(.32,1.04,.94,.87,.17),.79*niche(-.71,.89,.53,.61,-.16),
      .86*niche(-.235,1.48,.46,.39,-.27),.74*niche(1.24,.8,.41,.62,.31),
      .86*niche(-1.16,1.96,.29,.26,.18),.56*niche(-.5,2.14,.28,.227,-.25),
      .49*niche(.09,2.11,.224,.182,.3),.73*niche(.99,1.94,.39,.255,.13)):
      Math.max(.94*niche(.31,1.16,.63,.54,.07),.74*niche(-1.32,.93,.47,.39,-.15),
      .43*niche(-.51,1.02,.37,.31,.16),.52*niche(1.45,1.13,.33,.32,.16))
    const port=(1-rise(1.32,2.86,Math.abs(s)))*(1-rise(2.59,3.98,h))*fade
    const toe=rise(.85,.18,v)
    const course=v+.044*Math.sin(u*2.7)+.032*a
    const lip=ridge(course-1.82,.48)*(1-rise(1.37,2.07,Math.abs(s)))
    const seam=ridge(course-1.585,.171)+.63*ridge(course-2.067,.135)
    const split=ridge(u-.79+.062*v,.186)+.75*ridge(u+.77-.095*v,.194)
    const layers=.29*seam+.39*split*rise(.61,1.26,h)
    const retreat=(.66+.48*cut)*cut+.29*ridge(v-1.01,1.18)-.415*lip
      +layers*(porch?.5:1)+.09*a+.046*w-.26*toe
    sample.d=mix(sample.d,c.width*.5+retreat,port)
    sample.p=point(c,sign*sample.d,h)
    sample.ao*=1-port*clamp(.35*cut+.31*seam+.21*split,0,.62)
    sample.mask[2]=Math.max(sample.mask[2],port*Math.max(cut*.41,.75*seam,.94*split))
    sample.mask[3]=Math.max(sample.mask[3],port*rise(2.26,3.04,v)*.62)
    const pale=clamp(.17+.71*toe+.64*lip+.31*a+.21*w)
    const rind=clamp(.051+.49*cut+.39*seam+.32*ridge(v-1.36,.37)+.264*a-.105*w)
    const rust=clamp(.68*split+.42*ridge(course-.74,.156))*(1-.41*cut)
    for(let k=0;k<3;k++){
      const bleach=[.336,.307,.251],iron=[.279,.123,.052]
      const raw=mix(mix(sample.rgb[k],bleach[k],pale),iron[k],rust)
      sample.rgb[k]=mix(sample.rgb[k],raw*(1-rind*.72),port)
    }
  }

  return {face,recess,noise,dry,alpine}
}
