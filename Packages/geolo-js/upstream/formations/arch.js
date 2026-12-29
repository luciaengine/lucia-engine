import {createRockNoise} from '../landscaping-field.js'
import {elbeBed,sediment,stream} from '../geology.js'
import {Shell,clamp,lerp,ramp} from './shell.js'

// Dimensionless sections, from the left root to the right. The sill at the
// Elbe gate, the long curved fin and the tilted coastal beds wear differently.
const profiles={
  gate:{
    rim:[[-.98,0],[-.96,.21],[-1,.27],[-.96,.51],[-.99,.64],[-.93,.75],[-.85,.78],[-.8,.93],[-.61,.98],[-.27,.91],
      [-.11,.94],[.17,.92],[.42,.98],[.53,1],[.73,.98],[.79,.82],[.96,.75],[.98,.59],[.88,.47],[.94,.26],[.97,0]],
    vault:[[-.46,0],[-.39,.18],[-.46,.33],[-.42,.445],[-.29,.49],[-.24,.55],[-.06,.55],[.13,.53],[.31,.53],
      [.39,.48],[.4,.36],[.48,.29],[.43,.2],[.39,0]]
  },
  bridge:{
    rim:[[-1,0],[-.94,.18],[-.9,.35],[-.78,.53],[-.73,.7],[-.59,.77],[-.47,.9],[-.26,.98],
      [-.03,1],[.22,.96],[.41,.93],[.57,.82],[.71,.77],[.78,.57],[.84,.49],[.89,.23],[1,0]],
    vault:[[-.51,0],[-.55,.18],[-.51,.39],[-.49,.47],[-.43,.59],[-.32,.68],[-.1,.75],[.14,.76],
      [.29,.71],[.42,.6],[.51,.53],[.6,.29],[.56,.14],[.5,0]]
  },
  seaArch:{
    rim:[[-.99,0],[-.9,.13],[-.93,.28],[-.89,.43],[-.8,.54],[-.64,.58],[-.46,.76],[-.22,.79],
      [.05,.87],[.26,.97],[.46,1],[.6,.95],[.67,.84],[.81,.81],[.91,.73],[.93,.46],[.89,.26],[.98,0]],
    vault:[[-.51,0],[-.49,.16],[-.39,.32],[-.35,.39],[-.19,.47],[-.12,.54],[.06,.61],[.16,.65],
      [.26,.63],[.28,.53],[.37,.43],[.38,.26],[.45,.17],[.4,0]]
  }
}

// Intersect a positive radial ray with a piecewise planar profile. Each
// slice occupies its own angular plane. The front and rear are height fields
// over disjoint depth ranges, joined by continuous outer and inner walls.
function radius(path,x,y){
  let [u,v]=path[0],prev=x*v-y*u
  for(let i=1;i<path.length;i++){
    const [a,b]=path[i],side=x*b-y*a
    if(side<=1e-8){
      const f=clamp(prev/(prev-side||1))
      return Math.hypot(lerp(u,a,f),lerp(v,b,f))
    }
    u=a;v=b;prev=side
  }
  return Math.hypot(u,v)
}

// Keep corners and selected extrema on every tier. Fill the largest
// remaining spans first. Mid subdivides far, so its vertex set contains
// every far sample even when two retained stations are close together.
function stations(end,required,level,bands){
  if(!level)return Array.from({length:end+1},(_,i)=>i)
  const keep=new Set(required)
  for(let i=0;i<=end;i+=end/bands)keep.add(i)
  for(let step=4;step>=1<<level;step/=2){
    const fixed=[...keep].sort((a,b)=>a-b)
    const runs=fixed.slice(1).map((b,j)=>({a:fixed[j],span:b-fixed[j],count:1}))
    for(let i=runs.length;i<end/step;i++){
      const gap=runs.reduce((a,b)=>a.span/a.count>=b.span/b.count?a:b)
      gap.count++
    }
    for(const {a,span,count} of runs)for(let j=1;j<count;j++)keep.add(a+Math.round(j*span/count))
  }
  return [...keep].sort((a,b)=>a-b)
}

// A bounded search for support in each axis. Only the outer rail can
// supply the highest or widest point. Only the two faces can set depth.
// Skip whole slices that cannot improve the current bound. No dense
// triangle buffer or normal field is needed to choose coarse vertices.
function anchors(slices,m){
  const found=[]
  for(const [axis,sign] of [[0,-1],[0,1],[1,1],[2,1],[2,-1]]){
    const limit=s=>axis===2?s.depthLimit(sign):sign*s.xyzLimit[axis]
    const order=slices.slice().sort((a,b)=>limit(b)-limit(a))
    let far=-Infinity,at
    for(const slice of order){
      if(limit(slice)<far)break
      const first=axis!==2?2*m:sign===1?m+1:3*m+1
      const last=axis!==2?3*m:first+m-2
      for(let j=first;j<=last;j++){
        const vertex=slice.point(j,far)
        if(!vertex)continue
        const d=sign*vertex.xyz[axis]
        if(d>far){far=d;at=[slice.index,j]}
      }
    }
    found.push(at)
  }
  return found
}

const groove=(v,w)=>1-ramp(.09*w,w,Math.abs(v))
export function arch({seed,id,level,form,size:[width,height,depth],root,erosion}){
  const half=width*.5,profile=profiles[form],gate=form==='gate',sea=form==='seaArch'
  const shape=stream(seed,id,'arch/profile'),breaks=stream(seed,id,'arch/joints')
  const {fbm2,fbm3,worley2}=createRockNoise(Math.floor(shape()*4294967296))
  const strike=shape()*3.1,lean=shape()-.5,tilt=(shape()-.5)*.11
  const faults=Array.from({length:7},(_,i)=>[(i+.16+.68*breaks())/7*2-1,
    (breaks()-.5)*.36,(breaks()-.5)*.45,.076+.163*breaks(),.45+.53*breaks(),breaks()])
  const bulk=(x,y,z)=>fbm3(.53*x,.55*y,.63*z,3)
  const sample=(x,y,z,mass=bulk(x,y,z))=>{
    const frost=fbm3(2.81*x,3.55*y,3.17*z,3)
    const plane=(sea?y-.41*x+.18*z:gate?elbeBed(x,y,z):sediment(x,y,z))+.046*mass+.012*frost
    const lens=fbm3(.6*x+7.13,plane*(gate?2.36:1.55),z*.63,3)
    const bedding=gate?Math.max(groove(plane-1.09,.24),groove(plane-height*.64,.21),.81*groove(plane-height*.82,.127)):
      sea?groove(Math.sin(plane*2.08+strike),.31):groove(plane-height*.69,.23)
    const q=worley2((x+.48*z)*.53+mass*.19,plane*(gate?1.18:.78)+.07*frost)
    const seam=groove(q.f2-q.f1,.112)
    let cut=0
    for(const [u,a,b,w,f,e] of faults){
      const gap=x-u*half+a*(y-height*.54)+b*z+.11*mass+.034*frost
      if(Math.abs(gap)<w){
        const exposure=ramp(e*.41-.19,e*.41+.14,y/height)+.51*seam
        cut=Math.max(cut,groove(gap,w)*f*clamp(exposure))
      }
    }
    const notch=sea?groove(y-.59-.16*mass,.68):0
    const lost=ramp(-.11,.18,lens-.27*mass)*(.46+.54*ramp(.04,.31,q.f2-q.f1))
    const parting=clamp(.82*cut+.31*bedding+.32*seam+.38*notch)
    const weather=erosion*(.52*cut+.18*bedding+.12*seam+.31*notch+.19*lost)
    const shape=.45*mass+.12*frost+.21*lens-weather
    const exposed=.52*mass+.46*lens+.24*frost
    const tone=clamp((1+.32*exposed)*(1-.59*parting),.28,1.56)
    const c=gate?[tone*(1+.19*lost),tone*(1+.057*lost),tone*(1-.09*lost)]:
      sea?[tone*1.14,tone*1.11,tone*1.08]:[tone*1.28,tone*.83,tone*.66]
    return {shape,c}
  }
  const shell=new Shell(),rings=[]
  const n=128,m=24
  const scale=Math.min(1,half/4,height/4,depth/2.5)
  function slice(i){
    const a=i*Math.PI/n,rx=-Math.cos(a),ry=i===n?0:Math.sin(a)
    const inner=radius(profile.vault,rx,ry),outer=radius(profile.rim,rx,ry)
    const sizeNoise=fbm2(2.03*a,strike,3),shelter=fbm2(2.47*a,strike+4.9,3)
    const wear=(erosion-.55)*.17
    const rim=outer+.076*sizeNoise+.032*ry*lean-.17*wear
    const vault=inner+wear+.061*shelter+tilt*rx*ry
    const radiusScale=Math.hypot(half*rx,height*ry)
    const spine=depth*(.076*Math.sin(a*3+strike)+lean*.15*rx+.047*sizeNoise)
    const shoulder=clamp(.96+.29*sizeNoise-(gate?.13:sea?.19:.39)*ry*ry,.46,1.13)
    const d=depth*.31*shoulder
    const base=ramp(0,.27,ry)
    const position=(r,z)=>[half*rx*r,height*ry*r-root*(1-ramp(0,.27,ry*r)),z]
    function sides(v){
      const z=spine+d*v
      const score=r=>sample(...position(r,z))
      const under=score(vault),crown=score(rim)
      const rounding=Math.abs(v)**3*.092
      const delta=(shape,lo,hi)=>clamp(shape*scale/radiusScale,lo,hi)
      const inside=vault+base*(rounding*.64-delta(under.shape,-.068,.057))
      const outside=rim+base*(delta(crown.shape,-.072,.061)-rounding*.55)
      const middle=(inside+outside)/2
      return {z,inside:Math.min(inside,middle-.072),outside:Math.max(outside,middle+.072),under,crown}
    }
    const cache=[],rails=[]
    const rail=j=>rails[j]??=sides(2*j/m-1)
    function point(k,limit=-Infinity){
      if(cache[k])return cache[k]
      // Inner wall, front, exterior, back. Each face has a separate
      // history of fracture and exposure to daylight.
      if(k<=m||k>=2*m&&k<=3*m){
        const innerWall=k<=m,e=rail(innerWall?k:3*m-k)
        return cache[k]={xyz:position(innerWall?e.inside:e.outside,e.z),c:(innerWall?e.under:e.crown).c}
      }
      const sign=k<2*m?1:-1,edge=rail(sign===1?m:0)
      const t=k%m/m,r=lerp(edge.inside,edge.outside,sign===1?t:1-t)
      const lip=ramp(0,.23,Math.min(t,1-t))**.45
      // Test cheap bounds before the fine fields. Frost and lens are
      // bounded by one, and erosion can only remove material.
      if(sign*edge.z+depth*lip*.28<limit)return
      const z=edge.z+sign*depth*.14*shoulder*lip
      const q=position(r,z),mass=bulk(...q)
      if(limit!==-Infinity){
        const upper=.15*shoulder+base*scale*(.45*mass+.12+.21)/depth
        if(sign*edge.z+depth*lip*Math.max(.022,upper)<limit)return
      }
      const field=sample(...q,mass)
      const push=clamp(.15*shoulder+base*scale*field.shape/depth,.022,.28)
      return cache[k]={xyz:position(r,edge.z+sign*depth*lip*push),c:field.c}
    }
    // Bound the two radial displacements, including the minimum
    // thickness guard, before evaluating any of the surface noise.
    const maxOutside=rim+base*.061,maxInside=vault+base*(.092*.64+.068)
    const cap=Math.max(maxOutside,(maxOutside+maxInside)/2+.072)
    return {index:i,point,xyzLimit:position(cap,0),depthLimit:sign=>spine*sign+d+depth*.28}
  }
  const slices=level?Array.from({length:n+1},(_,i)=>slice(i)):null
  const extrema=level?anchors(slices,m):[]
  const angles=stations(n,extrema.map(e=>e[0]),level,16)
  const contour=stations(4*m,extrema.map(e=>e[1]),level,8).slice(0,-1)
  shell.body(()=>{
    for(const i of angles){
      const station=slices?.[i]??slice(i)
      rings.push(contour.map(k=>{
        const {xyz,c}=station.point(k)
        return shell.vertex(xyz,c)
      }))
    }
    shell.loft(rings)
    for(const row of [rings[0],rings.at(-1)]){
      const p=shell.positions,a=row[contour.indexOf(m/2)],b=row[contour.indexOf(5*m/2)]
      const coord=k=>(p[3*a+k]+p[3*b+k])*.5
      shell.fan(row,shell.vertex([coord(0),-root,coord(2)]),row===rings.at(-1))
    }
  })
  // Each collider includes both bounding rings. A convex hull over the
  // complete solid would occupy the tunnel. Keep sixteen prisms at all tiers.
  const length=rings[0].length
  shell.collisionBands=Array.from({length:16},(_,i)=>{
    const from=angles.indexOf(i*n/16),to=angles.indexOf((i+1)*n/16)
    return {vertex:from*length,vertices:(to-from+1)*length}
  })
  return shell
}
