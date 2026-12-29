import { Vector3 } from 'three'
import { preparePath } from '../stone/path.js'
import { assembler, hash, random, swatch } from './solid.js'
import { dryStone, stoneCells } from './masonry.js'
import { rowAt, point, verifyRoute } from '../paths/strip.js'
import { crossing, spatialIndex } from '../terrain/mesh.js'

const flags=[0xafa68f,0x927c66,0xb7af9c,0x9b9383,0xafa28d,0xcac1ab]
const pebbles=[0x817564,0x968675,0x796c57,0x9c9885,0xa69677,0x827960]
const xyz=({x,y,z})=>({x,y,z})
const mix=(a,b,t)=>a+(b-a)*t
const turn=(p,a,b)=>(a.x-p.x)*(b.z-p.z)-(a.z-p.z)*(b.x-p.x)

function settings(o){
  const profile=o.profile??'flags', wet=profile==='rill'
  if(!['flags','coursed','cobbles','earth','rill'].includes(profile))
    throw new RangeError('Choose flags, coursed, cobbles, earth or rill for the bed.')
  const walls=o.walls??(wet?'both':'none')
  if(!['none','left','right','both'].includes(walls)||wet&&walls!=='both')
    throw new RangeError('Choose a wall side. A rill needs both banks.')
  const read=(key,d,a,b)=>{
    const v=o[key]===undefined?d:o[key]
    if(!Number.isFinite(v)||v<a||v>b)throw new RangeError('Choose '+key+' between '+a+' and '+b+' m.')
    return v
  }
  const height=read('wallHeight',.64,.35,1.8)
  const wallWidth=read('wallWidth',.36,.3,.85)
  const width=read('width',1.45,.65,4)
  const stoneSize=read('stoneSize',wet?.32:.54,.19,.9)
  const gap=read('gap',.014,.004,.05)
  const depth=wet?read('waterDepth',.135,0,Math.min(.6,height-.18)):0
  return {profile,wet,depth,walls,width,height,wallWidth,stoneSize,gap,
    headroom:read('headroom',1.9,0,12),seed:o.seed??17,detail:o.detail??'full'}
}

// The crossfall belongs to the bedding course. Adjacent stones and the
// walk mesh evaluate that same section. A rill has a level cross-section.
function survey(path,f,ground){
  const n=Math.ceil(path.length/.18), half=f.width/2
  const rows=Array.from({length:n+1},(_,i)=>{
    const row=rowAt(path,path.length*i/n)
    const soil=x=>{const p=point(row,x,0);return ground(p.x,p.z)}
    const a=soil(-half),b=soil(half)
    const tilt=f.wet?0:(b-a)/f.width
    if(Math.abs(tilt)>.48)throw new RangeError('The path needs a shallower crossfall.')
    const across=2*Math.ceil(half/.16)
    let low=Infinity,high=-Infinity
    for(let k=0;k<=across;k++){
      const x=mix(-half,half,k/across), y=soil(x)-tilt*x
      low=Math.min(low,y);high=Math.max(high,y)
    }
    const y=high+.022
    return {...row,tilt,y,low}
  })
  verifyRoute(rows,half+(f.walls==='none'?0:f.wallWidth+.03))
  for(let i=1;i<=n;i++)if(Math.abs(rows[i].y-rows[i-1].y)>.6*path.length/n)
    throw new RangeError('The stone path runs over a sharp ledge. Use steps or split the run.')
  const rim=(row,x)=>point(row,x,row.y+x*row.tilt)
  function at(s,x){
    const t=Math.max(0,Math.min(n,s*n/path.length))
    const i=Math.min(n-1,Math.floor(t))
    return rim(rows[i],x).lerp(rim(rows[i+1],x),t-i)
  }
  return {rows,at,rim}
}

function bed(site){
  const {plan,rows,rim,f,member}=site, half=f.width/2
  const tint=f.profile==='earth'?[0x917456,0x92785d]:f.wet?[0x615548]:[0x73634f]
  const depth=Math.max(.098,...rows.map(r=>r.y-r.low+.05))
  for(let i=1;i<rows.length;i++){
    const a=rows[i-1],b=rows[i]
    const corners=[rim(a,-half),rim(a,half),rim(b,half),rim(b,-half)]
    const bottom=corners.map(p=>p.clone().setY(p.y-depth))
    const batch=member('bedding',{stationStart:a.s,stationEnd:b.s},swatch(tint,f.seed,.89))
    batch.quad(...corners)
    batch.quad(...bottom.slice().reverse(),.62)
    for(let j=0;j<4;j++){
      if(j===0&&(i!==1||plan.closed)||j===2&&(i!==rows.length-1||plan.closed))continue
      const k=(j+1)%4
      batch.quad(corners[k],corners[j],bottom[j],bottom[k],.82)
    }
    plan.surfaces.push({id:batch.part.id,role:f.wet?'channel-floor':'slab',points:corners.map(xyz),below:depth})
  }
}

// Cut each footprint back from a shared bisector. Rounded corners and
// sloping shoulders are inside that footprint even on the inside bend.
function pavingStone(site,polygon,key){
  const {at,plan,member,f}=site, rng=random(key)
  const raw=polygon.map(p=>at(p.s,p.y))
  const center=raw.reduce((p,q)=>p.add(q),new Vector3()).divideScalar(raw.length)
  const edge=Math.min(...raw.map(p=>p.distanceTo(center)))
  const round=f.wet||f.profile==='cobbles'
  const high=f.wet?.055+rng()*.106:round?.046+rng()*.024:.043+rng()*.009
  const retreat=Math.min(.32,f.gap*.5/Math.max(.01,edge))
  const rim=[]
  for(const [i,p] of raw.entries()){
    const a=raw[(i+raw.length-1)%raw.length],b=raw[(i+1)%raw.length]
    const clip=round?.26+.1*rng():.035+.08*rng()
    const cut=p.clone().lerp(center,retreat)
    if(turn(center,p,b)<1e-10)throw new RangeError('Stones fold into the turn. Use a smaller stone size or a wider bend.')
    if(f.detail==='low'&&!round)rim.push(cut)
    else rim.push(cut.clone().lerp(a.clone().lerp(center,retreat),clip),cut.lerp(b.clone().lerp(center,retreat),clip))
  }
  const crown=center.clone().setY(center.y+high)
  const start=Math.min(...polygon.map(p=>p.s)),end=Math.max(...polygon.map(p=>p.s))
  const b=member(round?'cobble':'flagstone',{stationStart:start,stationEnd:end,center:xyz(crown)},
    swatch(round?pebbles:flags,key))
  const base=rim.map(p=>p.clone().setY(p.y-.027))
  const shoulder=rim.map(p=>p.clone().setY(p.y+high*(round?.37:.76)))
  const top=rim.map(p=>{
    const v=p.clone().lerp(center,round?.28+rng()*.13:.048+.032*rng())
    return v.setY(v.y+high*(round?.84:.995))
  })
  for(const [i,p] of top.entries()){
    const j=(i+1)%top.length
    b.tri(crown,top[j],p)
    b.quad(p,top[j],shoulder[j],shoulder[i],.88)
    b.quad(shoulder[i],shoulder[j],base[j],base[i],.7)
    if(i>0&&j!==0)b.tri(base[0],base[i],base[j],.52)
    const floor=points=>plan.surfaces.push({id:b.part.id,role:f.wet?'channel-floor':'slab',
      points:points.map(xyz),below:high+.027})
    floor([crown,top[j],p])
    floor([p,top[j],shoulder[j],shoulder[i]])
  }
}

function pave(site){
  const {plan,f}=site, half=f.width/2
  if(f.profile==='earth')return
  if(f.profile==='coursed'){
    const n=Math.max(1,Math.round(plan.length/f.stoneSize))
    const m=Math.max(1,Math.round(f.width/f.stoneSize))
    const vertex=(i,j)=>{
      const r=random(hash(f.seed+i*773+j*379))
      return {s:plan.length*(i+(i&&i<n?.16*(r()-.5):0))/n,
        y:f.width*((j+(j&&j<m?.34*(r()-.5):0))/m-.5)}
    }
    for(let i=0;i<n;i++)for(let j=0;j<m;j++)pavingStone(site,[
      vertex(i,j),vertex(i+1,j),vertex(i+1,j+1),vertex(i,j+1)
    ],hash(f.seed+i*1471+j*11))
    return
  }
  stoneCells(0,plan.length,-half,half,f.stoneSize,f.seed,(polygon,key)=>pavingStone(site,polygon,key))
}

function banks(site){
  const {f,ground,plan,path,member}=site
  for(const sign of [-1,1]){
    const side=sign<0?'left':'right'
    if(f.walls!=='both'&&f.walls!==side)continue
    const center=sign*((f.width+f.wallWidth)/2+.008)
    const at=(s,t=0)=>path.at(s,center+t)
    const wall={...plan,kind:'dryStone',width:f.wallWidth,height:f.height,seed:hash(f.seed+sign*241)}
    dryStone({plan:wall,at,ground:p=>ground(p.x,p.z),
      member:(role,data,color)=>member(role,{...data,side},color)},{coping:true,batter:.12})
  }
}

export function buildStonePath(kind,points,o={},heightAt=()=>0,site){
  const f=settings(o)
  const width=f.width+(f.walls==='none'?0:2*(f.wallWidth+.008))
  const path=preparePath(points,width)
  const {length,closed,anchors}=path
  const {at,rim,rows}=survey(path,f,heightAt)
  const sections=rows.map(r=>({station:r.s,left:xyz(rim(r,-f.width/2)),right:xyz(rim(r,f.width/2)),
    center:xyz(rim(r,0)),across:xyz(r.across)}))
  const plan={kind,length,closed,anchors,width,parts:[],connectors:[],surfaces:[],seed:f.seed,detail:f.detail,
    stonePath:{profile:f.profile,width:f.width,wallWidth:f.wallWidth,wallHeight:f.height,walls:f.walls,
      waterDepth:f.depth,sections}}
  const builder=assembler(plan,at(0,0),true)
  const work={plan,f,ground:heightAt,path,at,rows,rim,member:builder.member}
  bed(work)
  for(const mesh of site?.meshes??[])for(const surface of plan.surfaces)
    if(mesh.lift(surface.points,{above:f.headroom})>0)throw new RangeError('A ledge obstructs the stone path.')
  pave(work)
  banks(work)
  if(!closed)for(const sign of [-1,1]){
    const {across,center}=sections.at(sign<0?0:-1)
    plan.connectors.push({id:sign<0?'start':'end',position:{...center},
      direction:{x:sign*across.z,y:0,z:-sign*across.x},width:f.width})
  }
  return builder.finish()
}

// A surveyed water ribbon, not a flow solver. Both the query and the
// host renderer consume the same triangle diagonal and the same heights.
export function createRillWater(source,depth=source?.stonePath?.waterDepth){
  const s=source?.stonePath
  if(s?.profile!=='rill')throw new TypeError('Provide a rill plan or its placement.')
  if(s.up&&Math.abs(s.up.y-1)>1e-9)throw new RangeError('Keep the installed rill upright.')
  if(!Number.isFinite(depth)||depth<0||depth>Math.min(.6,s.wallHeight-.18))
    throw new RangeError('Keep the water inside the stone banks.')
  const points=[],triangles=[]
  if(depth>0)for(const [i,row] of s.sections.entries()){
    for(const p of [row.left,row.right])points.push(p.x,p.y+depth,p.z)
    const a=i*2
    if(i)triangles.push(a-2,a-1,a+1,a-2,a+1,a)
  }
  const positions=new Float64Array(points), indices=new Uint32Array(triangles)
  const query=depth>0?spatialIndex(positions,indices):null
  function waterAt(x,z){
    if(!Number.isFinite(x)||!Number.isFinite(z))throw new TypeError('Provide finite rill coordinates.')
    let y=null
    query?.(x-1e-8,z-1e-8,x+1e-8,z+1e-8,(a,b,c)=>{ y=crossing(a,b,c,{x,z},false,1e-8)??y })
    return y
  }
  return {positions,indices,waterAt,depth}
}
