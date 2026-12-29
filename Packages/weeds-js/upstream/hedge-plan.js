import {finite,positive,cellSeed} from './seed.js'
import {namedProfiles} from './taxonomy.js'
import {surfaceReader} from './surface.js'

export const hedgeProfiles=namedProfiles({
  boxHedge:Object.freeze({label:'Box hedge',height:.54,width:.51,green:0x426326,tips:0x88aa42,
    shade:0x1e391b,detail:3.1,mid:7.8,standAt:14,evergreen:true}),
  yewHedge:Object.freeze({label:'Yew hedge',height:1.55,width:.76,green:0x215136,tips:0x67934a,
    shade:0x102e21,detail:3.7,mid:9.4,standAt:18,evergreen:true,tile:.67}),
  // Deciduous, but clipped hornbeam keeps its dry leaves through the winter.
  hornbeamHedge:Object.freeze({label:'Hornbeam hedge',height:1.4,width:.85,green:0x47641f,tips:0x8dab45,
    shade:0x2b3418,detail:4.2,mid:12,standAt:24,looseness:.5,tile:.7,turn:.86})
})

export function fringeDepth({species,width,height,stem=0}){
  return Math.min(species==='yewHedge'?.038:species==='hornbeamHedge'?.074:.032,(height-stem)*.097,width*.115)
}

const tau=Math.PI*2
// Slow swells of an unevenly cut hedge. They only take growth away, so the
// nominal width and height still bound the plant. Depends on place alone,
// which keeps neighbouring spans and detail tiers together.
export function hedgeSwell(plan,x,z,side){
  if(!plan.looseness)return 1
  const p=plan.seed*.7+plan.variant*1.9+side*2.6
  const wave=.5+.23*Math.sin(x*tau/2.3+z*tau/3.1+p)+.17*Math.sin(z*tau/1.7-x*tau/1.9+p*1.7)+.1*Math.sin((x+z)*tau/.83+p*2.3)
  return 1-plan.looseness*(side?.34:.24)*wave
}

const epsilon=1e-6
const p=(x,z)=>({x,z})
const add=(a,b,t)=>p(a.x+t*b.x,a.z+t*b.z)
const length=(a,b)=>Math.hypot(a.x-b.x,a.z-b.z)
const cross=(a,b)=>a.x*b.z-a.z*b.x
const left=a=>p(-a.z,a.x)
const delta=(a,b)=>p(b.x-a.x,b.z-a.z)

function point(q){
  if(!Array.isArray(q)||q.length!==2)throw new TypeError('Hedge points must be [x, z] in meters')
  return p(finite(q[0],'path.x'),finite(q[1],'path.z'))
}

function terrain(options){
  const read=surfaceReader(options.surfaceAt),at=options.heightAt
  if(at!=null&&typeof at!=='function')throw new TypeError('heightAt must be a function')
  if(!read&&!at)return ()=>0
  const samples=new Map()
  return (x,z)=>{
    const key=x.toFixed(7)+','+z.toFixed(7)
    if(!samples.has(key))samples.set(key,read?read(x,z).height:finite(at(x,z),'heightAt result'))
    return samples.get(key)
  }
}

function legsFor(points,closed,gaps){
  const lines=[]
  for(let i=0;i<points.length-(closed?0:1);i++){
    const a=points[i],b=points[(i+1)%points.length],size=length(a,b)
    if(size<epsilon)throw new RangeError('Hedge segment has zero length')
    const axis=p((b.x-a.x)/size,(b.z-a.z)/size)
    lines.push({a,b,size,axis,n:left(axis),cuts:[]})
  }
  for(const gap of gaps){
    const {segment,from,to}=gap??{}
    const line=lines[segment]
    if(!Number.isInteger(segment)||!line||finite(from,'gap.from')<0||
       finite(to,'gap.to')>line.size+epsilon||to-from<epsilon)throw new RangeError('Invalid hedge gap')
    line.cuts.push([from,Math.min(to,line.size)])
  }
  for(const line of lines){
    line.cuts.sort((a,b)=>a[0]-b[0])
    let start=0
    line.runs=[]
    for(const [from,to] of line.cuts){
      if(from-start>epsilon)line.runs.push([start,from])
      start=Math.max(start,to)
    }
    if(line.size-start>epsilon)line.runs.push([start,line.size])
  }
  return lines
}

// Reject crossings in the actual planted runs, allowing a path to pass
// through a deliberately unplanted gap. Adjacent spans share a station.
function checkRuns(lines,closed){
  const runs=lines.flatMap(({a,axis,runs},i)=>runs.map(([lo,hi])=>({
    i,start:add(a,axis,lo),end:add(a,axis,hi),axis,size:hi-lo
  })))
  runs.sort((a,b)=>Math.min(a.start.x,a.end.x)-Math.min(b.start.x,b.end.x))
  for(let j=0;j<runs.length;j++){
    const a=runs[j],end=Math.max(a.start.x,a.end.x)
    for(let k=j+1;k<runs.length;k++){
      const b=runs[k],gap=Math.abs(b.i-a.i)
      if(Math.min(b.start.x,b.end.x)>end+epsilon)break
      if(gap<=1||closed&&gap===lines.length-1)continue
      const d=delta(a.start,b.start),den=cross(a.axis,b.axis)
      if(Math.abs(den)<1e-9){
        if(Math.abs(cross(a.axis,d))>epsilon)continue
        const u=d.x*a.axis.x+d.z*a.axis.z
        const v=u+b.size*(a.axis.x*b.axis.x+a.axis.z*b.axis.z)
        if(Math.max(u,v)<-epsilon||Math.min(u,v)>a.size+epsilon)continue
      }else{
        const s=cross(d,b.axis)/den,t=cross(d,a.axis)/den
        if(s< -epsilon||s>a.size+epsilon||t< -epsilon||t>b.size+epsilon)continue
      }
      throw new RangeError('Hedge path crosses itself')
    }
  }
}

function corner(a,b,requested,halfWidth){
  if(!a||!b||!a.runs.length||!b.runs.length)return null
  const last=a.runs.at(-1),first=b.runs[0]
  if(a.size-last[1]>epsilon||first[0]>epsilon)return null
  const dot=a.axis.x*b.axis.x+a.axis.z*b.axis.z
  const angle=Math.atan2(cross(a.axis,b.axis),dot)
  if(dot<-.9995)throw new RangeError('Hedge path doubles back')
  const tangent=Math.tan(Math.abs(angle)*.5)
  const room=.485*Math.min(a.size-last[0],first[1])
  if(tangent*halfWidth>room)throw new RangeError('Hedge is too wide for this return')
  const radius=tangent<1e-5?0:Math.min(requested,room/tangent)
  if(radius<halfWidth*1.065){
    const normal=p((a.n.x+b.n.x)/(1+dot),(a.n.z+b.n.z)/(1+dot))
    return {trim:0,enter:a.b,exit:a.b,inward:normal,outward:normal}
  }
  const trim=tangent*radius,enter=add(a.b,a.axis,-trim),exit=add(a.b,b.axis,trim)
  const signed=radius*Math.sign(angle)
  return {trim,enter,exit,inward:a.n,outward:b.n,angle,radius,center:add(enter,a.n,signed),signed}
}

function signature(span,plan){
  const {kind,startCap,endCap,sections}=span
  let hash=cellSeed(plan.seed,plan.variant,kind==='bend'?3:1)
  const include=x=>{hash=cellSeed(hash,Math.round(x*1e6),Math.trunc(x))}
  for(const k of sections){
    for(const v of [k.x,k.z,k.nx,k.nz,k.left,k.base,k.right])include(v)
  }
  const form=[plan.species,plan.shape,plan.width,plan.height,+startCap,+endCap,hash>>>0]
  if(plan.stem)form.push(plan.stem)
  if(plan.looseness)form.push('loose',plan.looseness)
  return form.join(':')
}

// Plans use local XZ meters. Gap offsets are measured on the source
// segment, before fillets. A station owns the two real ground contacts.
export function getHedgePlan(options={}){
  const {species='boxHedge',shape='hedge',seed=0,variant=0,gaps=[]}=options
  if(!Object.hasOwn(hedgeProfiles,species))throw new RangeError('Unknown hedge species')
  const profile=hedgeProfiles[species]
  if(!['hedge','ball','cone'].includes(shape))throw new RangeError('Unknown topiary shape')
  if(!Number.isSafeInteger(seed)||!Number.isInteger(variant)||variant<0||variant>2)throw new RangeError('Invalid hedge seed or variant')
  const free=shape!=='hedge'
  const width=positive(options.width??(free?.78:profile.width),'width'),half=width*.5
  const stem=finite(options.stem??0,'stem')
  if(stem<0||stem&&!free)throw new RangeError('stem needs a ball or cone and must be nonnegative')
  const height=positive(options.height??(free?stem+width*(shape==='ball'?1:1.76):profile.height),'height')
  if(height-stem<width*.25)throw new RangeError('Leave room for the crown above the stem')
  const looseness=free?0:finite(options.looseness??profile.looseness??0,'looseness')
  if(looseness<0||looseness>1)throw new RangeError('looseness must be between 0 and 1')
  const radius=finite(options.cornerRadius??width*.84,'cornerRadius')
  if(radius<0)throw new RangeError('cornerRadius must be nonnegative')
  if(!Array.isArray(gaps))throw new TypeError('gaps must be an array')
  const grade=terrain(options)
  const spans=[],plan={species,shape,width,height,stem,seed,variant,closed:false,spans,length:0}
  if(looseness)plan.looseness=looseness
  const station=(q,n,s)=>{
    const {x,z}=q,nx=n.x,nz=n.z
    return {x,z,nx,nz,s,base:grade(x,z),left:grade(x+nx*half,z+nz*half),right:grade(x-nx*half,z-nz*half)}
  }
  const append=(kind,segment,sections,startCap=false,endCap=false)=>{
    const length=sections.at(-1).s
    const span={kind,segment,index:spans.length,length,sections,startCap,endCap}
    span.key=signature(span,plan)
    const min=[Infinity,Infinity,Infinity],max=[-Infinity,-Infinity,-Infinity]
    // The longest mid-tier spray can reach past a shared station.
    const pad=free?half:3.1*fringeDepth(plan)
    for(const k of sections){
      const dx=free?pad:pad+half*Math.abs(k.nx),dz=free?pad:pad+half*Math.abs(k.nz)
      min[0]=Math.min(min[0],k.x-dx);max[0]=Math.max(max[0],k.x+dx)
      min[2]=Math.min(min[2],k.z-dz);max[2]=Math.max(max[2],k.z+dz)
      min[1]=Math.min(min[1],k.left,k.right,k.base)
      max[1]=Math.max(max[1],k.base+height,k.left,k.right)
    }
    span.bounds={min,max}
    spans.push(span)
    plan.length+=length
  }
  if(free){
    if(options.path||gaps.length||options.closed)throw new RangeError('Use center instead of a path for topiary')
    append(shape,0,[station(point(options.center??[0,0]),p(0,0),0)])
    return plan
  }
  const path=options.path??[[-1.15,0],[1.15,0]]
  if(!Array.isArray(path)||path.length<2)throw new TypeError('path needs at least two [x, z] points')
  const points=path.map(point)
  const repeated=length(points[0],points.at(-1))<epsilon
  if(repeated)points.pop()
  const closed=plan.closed=repeated||!!options.closed
  if(points.length<(closed?3:2))throw new RangeError('Not enough points for a hedge')
  const lines=legsFor(points,closed,gaps)
  checkRuns(lines,closed)
  const corners=lines.map((a,i)=>corner(a,lines[i+1]??(closed?lines[0]:null),radius,half))
  for(const [i,line] of lines.entries()){
    const prev=i?corners[i-1]:closed?corners.at(-1):null,next=corners[i]
    for(const [lo,hi] of line.runs){
      const a=lo<epsilon?prev:null,b=line.size-hi<epsilon?next:null
      const start=a?.exit??add(line.a,line.axis,lo),end=b?.enter??add(line.a,line.axis,hi)
      const size=length(start,end),n=Math.max(2,Math.ceil(size/.105))
      if(n>16384)throw new RangeError('Split long hedge runs')
      const sections=[]
      for(let j=0;j<=n;j++){
        const s=size*j/n
        const pos=j===0?start:j===n?end:add(start,line.axis,s)
        const begin=a?.outward??line.n,finish=b?.inward??line.n
        const normal=j===0?begin:j===n?finish:add(begin,delta(begin,finish),j/n)
        sections.push(station(pos,normal,s))
      }
      append('run',i,sections,!a,!b)
    }
    if(!next?.angle)continue
    const {angle,enter,exit,center,inward,outward,radius:r,signed}=next
    const n=Math.max(2,Math.ceil(Math.abs(angle)*Math.max(7,(r+half)/.105)))
    if(n>16384)throw new RangeError('Split long hedge bends')
    const sections=[]
    for(let j=0;j<=n;j++){
      const t=angle*j/n,c=Math.cos(t),s=Math.sin(t)
      const dir=j===0?inward:j===n?outward:p(c*inward.x-s*inward.z,s*inward.x+c*inward.z)
      const pos=j===0?enter:j===n?exit:add(center,dir,-signed)
      sections.push(station(pos,dir,Math.abs(t)*r))
    }
    append('bend',i,sections)
  }
  return plan
}
