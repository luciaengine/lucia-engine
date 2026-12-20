// Adapted from GeoloJS, Max Liebscher 2026 (MIT), revision d38f4ffe. See THIRD_PARTY_NOTICES.md.
import {stream,createRockNoise,clamp,smax} from './noise.mjs'

// All tiers sample the same rays through a set of joint planes. A shared
// integer key welds the six charts and every coarser ray survives refinement.
function charts(n) {
  const keys=new Map(),rays=[],triangles=[]
  for(let axis=0;axis<3;axis++)for(const sign of [-1,1]) {
    const grid=[]
    for(let j=0;j<=n;j++)for(let i=0;i<=n;i++) {
      const q=[0,0,0]
      q[axis]=sign>0?n:0
      q[(axis+1)%3]=i
      q[(axis+2)%3]=j
      const key=q[0]+(n+1)*(q[1]+(n+1)*q[2])
      let index=keys.get(key)
      if(index===undefined){
        index=rays.length
        rays.push(q.map(t=>2*t/n-1))
        keys.set(key,index)
      }
      const m=grid.push(index)-1
      if(!i||!j)continue
      const a=grid[m-n-2],b=grid[m-n-1],c=grid[m],d=grid[m-1]
      const tri=(i+j)%2?[a,b,d,b,c,d]:[a,b,c,a,c,d]
      if(sign<0)tri.reverse()
      triangles.push(...tri)
    }
  }
  return {rays,indices:(rays.length > 65535 ? Uint32Array : Uint16Array).from(triangles)}
}

const cache=new Map()
function topology(n) {
  if(!cache.has(n))cache.set(n,charts(n))
  return cache.get(n)
}

const square=x=>x*x

// A stone is the intersection of two sets of leaning joints, the bedding
// and a handful of shorter cuts. Grain loss, bedding-plane retreat and
// tool strikes act on this envelope in the local coordinates of the block.
function fracture({kind,seed,id,rock,weathering,age,transport,toolMarks,size=[1,.6,.8]}) {
  const r=stream(seed,id,'piece-form'),f=stream(seed,id,'piece-fractures'),tools=stream(seed,id,'piece-tools')
  const noise=createRockNoise(Math.floor(r()*4294967295))
  const slab=kind==='slab'||kind==='capstone',standing=kind==='menhir'
  const bedded=slab||standing,washed=kind==='pebble',boulder=kind==='boulder'
  const granite=rock==='granite',karst=rock==='limestone',gohrisch=rock==='gohrisch'
  const yaw=(r()-.5)*(bedded?.38:1.04),c=Math.cos(yaw),s=Math.sin(yaw)
  const lean=(r()-.5)*.49,taper=standing?.24+r()*.13:(r()-.5)*.27
  const soft=clamp(.056+weathering*.31+age*.12+transport*.44+(granite?.14:0),.04,.98)
  const broken=kind==='chip'||kind==='talus'
  const bevel=broken||slab?.011+soft*.048:.026+soft*.157
  const roll=(r()-.5)*.26,pitch=(r()-.5)*.24
  const planes=[]
  for(const a of [-1,1]) {
    planes.push([a,taper+(f()-.5)*.13,a*lean])
    planes.push([(f()-.5)*.37,taper*.77+(f()-.5)*.21,a])
    planes.push(bedded?[0,a,0]:[a*roll,a,a*pitch])
    for(const b of [-1,1]) {
      const k=.48+f()*.29
      planes.push([a*k,(f()-.5)*(slab?.076:.23),b*((slab?1.09:1.18)+f()*.32-k)])
      const chamfer=bedded?.52+f()*.094:.58+f()*.16
      const width=slab?.32:1
      planes.push([a*chamfer,b*(1+(.12+f()*.24)*width-chamfer),width*.35*(f()-.5)])
      planes.push([width*.33*(f()-.5),b*(1+(.11+f()*.18)*width-chamfer),a*chamfer])
    }
  }
  // An isolated loss at one end interrupts otherwise parallel joint sets.
  const side=f()<.5?-1:1
  planes.push([side*(.57+f()*.32),standing?.7:.17+f()*.48,(f()-.5)*1.1])
  if(broken) {
    planes.push([side*.81,.82,.39],[-side*.91,-.44,-.85],[.12,.8+f()*.22,-.77])
  } else if(standing) {
    planes.push([side*.59,.93,.21],[-side*.36,.84,-.35])
  } else if(boulder) {
    planes.push([side*.48,.86,.37])
  } else if(slab) {
    planes.push([side*.81,-.15,.88],[-side*.79,.28,-.48])
  }
  const phase=f()*4,weatherScale=(1-.81*transport)*(washed?.22:1)
  const round=washed?.92:clamp(.48*transport+soft*(boulder?.84:broken?.035:.21)+(granite?.12:0),0,.87)
  const strokes=Array.from({length:6},(_,k)=>[k*.246-.63+.058*tools(),.33+tools()*.31,.07+tools()*.046])
  const scar=stream(seed,id,'spalls')
  // Two to six lenticular spalls on partly exposed arrises. Work on
  // radii so that a notch cannot make a second surface or an open edge.
  const scars=Array.from({length:slab?6:broken?4:2},(_,j)=>({
    axis:scar()<.48,sign:scar()<.5?-1:1,center:scar()*1.69-.845,
    level:(j%2?1:-1)*(.51+scar()*.41),width:.22+.51*scar(),
    height:(slab?.32:.23)+.4*scar(),slope:(scar()-.5)*.81,cut:.061+.17*scar()
  }))
  return ([x,y,z])=>{
    const u=c*x+s*z,w=-s*x+c*z
    let m=-4
    for(const [a,b,d] of planes)m=smax(m,a*u+b*y+d*w,bevel)
    const sphere=Math.hypot(x,y,z)
    m+=(sphere-m)*round
    let X=x/m,Y=y/m,Z=z/m
    const vertical=bedded?(standing?X:Y):Y+.17*X-.067*Z
    const sides=slab?clamp((Math.max(Math.abs(X),Math.abs(Z))-.38)*2,0,1):1
    const rough=noise.fbm3(X*2.7,Y*2.4,Z*2.9,3)
    const fracture=noise.fbm3(X*6.35,Y*6.83,Z*7.7,2)
    let retreat=(rough*(boulder?.116:slab?.041:.072)+fracture*(slab?.018:.04))*(.18+.82*sides)
    if(!granite&&!karst){
      const h=vertical+.066*X-.083*Z+rough*.06
      const groove=Math.max(0,1-Math.abs(Math.sin(5.2*h+phase))*3.5)
      retreat+=sides*groove*(.018+soft*.067)*(.97+rough)*(slab?.54:1)
      const softBed=1-Math.abs(h+.084*Math.sin(1.74*X+.83*Z)+.13*fracture-.34*side)*5.91
      retreat+=Math.max(0,softBed)*(.048+.084*soft)*sides
      if(gohrisch&&(kind==='field'||boulder||slab||kind==='capstone')) {
        const blockScale=clamp((Math.max(...size)-.48)/.7,0,1)
        const worn=weathering*blockScale*(1-.35*transport)
        const layer=8.4*(h+.024*Math.sin(1.7*X+.83*Z)+.018*fracture)+phase*.72
        const undercut=Math.max(0,1-Math.abs(Math.sin(layer))*3.6)
        const sideExposure=Math.pow(1-Math.min(.94,Math.abs(Y)),.7)
        retreat+=sides*sideExposure*undercut*(.009+.018*soft)*worn
      }
    }
    if(!washed&&!standing)for(const loss of scars){
      const along=(loss.axis?X:Z)-loss.center
      const across=(loss.axis?Z:X)*loss.sign
      if(across<.34||Math.abs(along)>loss.width)continue
      const t=Y-loss.level+loss.slope*along+.114*rough
      const amount=1-Math.abs(t)/loss.height-square(along/loss.width)
      if(amount>0)retreat+=loss.cut*amount*clamp((across-.34)*2.65,0,1)*(1-.55*soft)
    }
    if(slab) {
      // The arris spalls intermittently along the joint. A short lower
      // lip remains below a fresh, relatively planar broken face.
      const chip=Math.max(0,1-Math.abs(Y+.15+.13*X+rough*.25)*3.6)
      const patch=Math.max(0,noise.fbm3(4*X,Y*.71,3.8*Z,2)+.32)
      const loss=Math.max(0,1-square((side*X-.54)/.41)-square((Y-.74)/.67)-square((Z-.54)/.63))
      retreat+=sides*((granite?.024:.088)*chip*patch+.026*fracture+.176*loss)
    }
    if(karst)retreat+=Math.max(0,.35-noise.worley3(3*X,4*Y,3*Z).f1)*.27
    if(toolMarks&&Z>.36) {
      const a=standing?Y:X,b=standing?X:Y
      for(const [along,cross,radius] of strokes) {
        const d=square((a-along+(b-cross)*.15)/radius)+square((b-cross)/.32)
        retreat+=.107*Math.max(0,1-d)
      }
    }
    const scale=clamp(1-retreat*weatherScale,.68,1.31)
    return [X*scale,Y*scale,Z*scale]
  }
}

export function fragment(spec,segments,tier,size) {
  if(!Number.isInteger(segments)||segments<8||segments>128||segments%8)throw RangeError('segments must be a multiple of 8 from 8 to 128')
  const evaluate=fracture(spec)
  const coarse=topology(segments/4)
  const bounds=[0,0,0,0,0,0]
  for(const q of coarse.rays) {
    const v=evaluate(q)
    for(let k=0;k<3;k++){
      const index=k*2+(v[k]>0?1:0)
      bounds[index]=Math.max(bounds[index],Math.abs(v[k]))
    }
  }
  const {rays,indices}=topology(segments/(tier==='near'?1:tier==='mid'?2:4))
  const positions=new Float32Array(rays.length*3)
  for(let j=0;j<rays.length;j++) {
    const v=evaluate(rays[j])
    // Radii at the six supports are fixed by the coarse chart. Trim new
    // extrema along the same ray so refinements never fold across a seam.
    for(let k=0;k<3;k++)v[k]/=bounds[k*2+(v[k]>0?1:0)]
    const radius=Math.max(1,Math.abs(v[0]),Math.abs(v[1]),Math.abs(v[2]))
    for(let k=0;k<3;k++)positions[j*3+k]=v[k]*size[k]/(radius*2)
  }
  return {positions,indices:indices.slice(),rays}
}
