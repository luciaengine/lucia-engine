import {stream} from './geology.js'
import {heightAt} from './contact.js'


const distance=([x,z],[a,b])=>Math.hypot(x-a,z-b)
export function inside(x,z,polygon) {
  let yes=false
  for(let i=0,j=polygon.length-1;i<polygon.length;j=i++) {
    const [a,b]=polygon[i],[c,d]=polygon[j]
    if((b>z)!==(d>z) && x<(c-a)*(z-b)/(d-b)+a) yes=!yes
  }
  return yes
}
function edgeDistance(x,z,poly) {
  let best=Infinity
  for(let j=0;j<poly.length;j++) {
    const [a,b]=poly[j],[c,d]=poly[(j+1)%poly.length]
    const u=c-a,v=d-b
    const t=Math.max(0,Math.min(1,((x-a)*u+(z-b)*v)/(u*u+v*v||1)))
    best=Math.min(best,Math.hypot(x-a-u*t,z-b-v*t))
  }
  return best
}
export const excluded=(x,z,r,zones)=>zones.some(poly=>inside(x,z,poly)||edgeDistance(x,z,poly)<=r)

function lineSampler(line) {
  const edges=[]
  let length=0
  for(let j=1;j<line.length;j++) {
    const a=line[j-1],b=line[j],d=distance(a,b)
    if(d>0) edges.push({a,b,d,start:length,end:length+=d})
  }
  if(!length) throw RangeError('Section needs at least two distinct points')
  return {length,point(t,offset) {
    const m=t*length,{a,b,d,start}=edges.find(e=>e.end>=m)??edges.at(-1)
    const u=(b[0]-a[0])/d,v=(b[1]-a[1])/d
    return [a[0]+u*(m-start)-v*offset,a[1]+v*(m-start)+u*offset,Math.atan2(v,u)]
  }}
}

export function scatter(section,world) {
  return distribute(section,world??{})
}

function distribute(section,world={},proposal) {
  if(!section||typeof section!=='object')throw RangeError('scatter requires a section object')
  const {seed=42,rock='sandstone',exclude=[]}=world??{}
  const {id,line,area,width=1,kind='field',diameter=[.27,.62],settings={}}=section
  if(typeof id!=='string'||!id||!!line===!!area) throw RangeError('section needs an id and exactly one line or area')
  if(!(width>0&&Number.isFinite(width)&&diameter[0]>0&&diameter[1]>=diameter[0]&&Number.isFinite(diameter[1]))) throw RangeError('Invalid width or diameter')
  if(area&&area.length<3)throw RangeError('A scatter area needs at least three points')
  if(!(line??area).every(p=>p.length===2&&p.every(Number.isFinite))) throw TypeError('Invalid XZ point')
  const path=line&&lineSampler(line)
  const xs=area?.map(p=>p[0]),zs=area?.map(p=>p[1])
  const [x0,z0,w,h]=area?[Math.min(...xs),Math.min(...zs),Math.max(...xs)-Math.min(...xs),Math.max(...zs)-Math.min(...zs)]:[]
  const count=section.count??Math.ceil((path?path.length*width:w*h)/(diameter[1]**2))
  if(!Number.isSafeInteger(count)||count<0||count>10000)throw RangeError('count must be a safe integer from 0 to 10000 per section')
  const result=[]
  const buckets=new Map(),cell=diameter[1]*1.6
  for(let j=0;j<count;j++) {
    const key=id+'/'+j,rand=stream(seed,key,'scatter'),dim=stream(seed,key,'size')
    const d=diameter[0]+dim()*(diameter[1]-diameter[0])
    const size=[d,d*((kind==='slab'?.17:.38)+dim()*.27),d*(.54+dim()*.42)]
    const radius=.51*Math.hypot(...size)
    if(path&&radius>width*.5)continue
    for(let n=0;n<28;n++) {
      const t=(j+.12+.76*rand())/count
      const [x,z,yaw]=path?path.point(t,(rand()-.5)*Math.max(0,width-2*radius)):
        proposal?proposal(rand,radius):[x0+w*rand(),z0+h*rand(),0]
      if(area&&(!inside(x,z,area)||edgeDistance(x,z,area)<radius)) continue
      if(excluded(x,z,radius,exclude)) continue
      const u=Math.floor(x/cell),v=Math.floor(z/cell)
      if(!Number.isSafeInteger(u)||!Number.isSafeInteger(v)||Math.abs(u)>Number.MAX_SAFE_INTEGER-2||Math.abs(v)>Number.MAX_SAFE_INTEGER-2)throw RangeError('section coordinates and width must fit safe spatial buckets')
      let blocked=false
      for(let a=u-1;a<=u+1&&!blocked;a++)for(let b=v-1;b<=v+1&&!blocked;b++)
        blocked=buckets.get(a+','+b)?.some(q=>(q.x-x)**2+(q.z-z)**2<(radius+q.radius)**2)??false
      if(blocked)continue
      const bucket=u+','+v
      if(!buckets.has(bucket))buckets.set(bucket,[])
      buckets.get(bucket).push({x,z,radius})
      result.push({embed:size[1]*(.08+.16*rand()),...settings,id:key,x,z,yaw:yaw+(rand()-.5)*2.5,size,kind,rock:section.rock??rock})
      break
    }
  }
  return result
}

// A caller owns the cache. Section IDs, not station numbers along the whole
// route, determine random streams and invalidation boundaries.
export function planSections(input,cache=new Map()) {
  if(!input||typeof input!=='object')throw RangeError('planSections requires an input object')
  if(!Array.isArray(input.sections??[]))throw RangeError('sections must be an array')
  if(!(cache instanceof Map))throw RangeError('cache must be a Map')
  const {seed=42,rock='sandstone',exclude=[],sections=[]}=input
  const active=new Set(),changed=[],removed=[],pieces=[]
  for(const section of sections) {
    if(!section||typeof section!=='object')throw RangeError('sections must contain section objects')
    const {id}=section
    if(active.has(id)) throw Error('Duplicate section '+id)
    active.add(id)
    const points=section.line??section.area
    const radius=(section.width??1)+(section.diameter?.[1]??.62)
    const relevant=exclude.filter(poly=>[0,1].every(k=>{
      const path=points.map(p=>p[k]),zone=poly.map(p=>p[k])
      return Math.max(...path)+radius>=Math.min(...zone)&&Math.max(...zone)+radius>=Math.min(...path)
    }))
    const signature=JSON.stringify([section,seed,rock,relevant])
    if(cache.get(id)?.signature!==signature) {
      cache.set(id,{signature,pieces:scatter(section,{seed,rock,exclude})})
      changed.push(id)
    }
    pieces.push(...cache.get(id).pieces)
  }
  for(const id of cache.keys()) if(!active.has(id)) {cache.delete(id);removed.push(id)}
  return {pieces,changed,removed}
}

export function talusFan(fan,world) {
  if(!fan||typeof fan!=='object')throw RangeError('talusFan requires a fan object')
  const {id,origin,length,width,yaw=0,...rest}=fan
  if(!Array.isArray(origin)||origin.length!==2||!origin.every(Number.isFinite))throw RangeError('origin must be a finite XZ pair')
  if(typeof id!=='string'||!id)throw RangeError('id must be a non-empty string')
  if(!Number.isFinite(yaw))throw RangeError('yaw must be finite')
  if(!(Number.isFinite(length)&&Number.isFinite(width)&&length>0&&width>0))throw RangeError('Invalid fan extent')
  const [x,z]=origin
  const c=Math.cos(yaw),s=Math.sin(yaw)
  const area=[[-.12,0],[.12,0],[.5,.85],[.18,1],[-.3,.96],[-.5,.7]].map(([u,v])=>
    [x+c*u*width-s*v*length,z+s*u*width+c*v*length])
  const section={kind:'talus',...rest,id,area},grid=rest.terrain??world?.terrain
  if(!grid)return scatter(section,world)
  const level=(u,v)=>heightAt(grid,x+c*u-s*v,z+s*u+c*v)
  // Integrate a bounded runout in the fan's transverse / downslope frame.
  // Head is kinetic energy per unit weight in metres. A rise and rolling
  // friction spend it, a drop restores it. Cross-slope bends the trajectory.
  return distribute(section,world,(rand,radius)=>{
    const step=length/20,probe=Math.max(radius,step*.5)
    const end=Math.min(length-radius,length*(.68+.29*rand()))
    let u=(rand()-.5)*.15*width,v=radius
    let bearing=(rand()-.5)*width/length
    let head=length*(.046+.31*rand()**1.25)+radius*.37,h=level(u,v)
    for(let i=0;i<20&&head>0&&v<end;i++) {
      const grade=(level(u+probe,v)-level(u-probe,v))/(2*probe)
      bearing-=Math.max(-.1,Math.min(.1,grade*step/(head*2+step)))
      const dv=Math.min(step,end-v),du=bearing*dv
      const next=level(u+du,v+dv),loss=.44*Math.hypot(du,dv)+next-h
      const f=loss>head?head/loss:1
      u+=du*f
      v+=dv*f
      head-=loss
      h=next
    }
    return [x+c*u-s*v,z+s*u+c*v,yaw-Math.atan(bearing)]
  })
}

// A lining follows the supplied toe and crest (XYZ). No road profile is inferred.
// The caller orders stations so that the exposed side is the left of the toe.
export function lining(options={}) {
  if(!options||typeof options!=='object')throw RangeError('lining requires an options object')
  const {id,stations,depth=.24,seed=42}=options
  if(!Array.isArray(stations)||stations.length<2)throw RangeError('stations must contain at least two profiles')
  if(!stations.every(s=>s&&Array.isArray(s.toe)&&s.toe.length===3&&s.toe.every(Number.isFinite)&&Array.isArray(s.crest)&&s.crest.length===3&&s.crest.every(Number.isFinite)))throw RangeError('each station needs finite toe and crest XYZ points')
  if(!(depth>0)||!Number.isFinite(depth)||!Number.isFinite(Math.fround(depth))) throw RangeError('depth must be positive and fit within the finite Float32 range')
  if(!Number.isFinite(seed))throw RangeError('seed must be finite')
  const p=[],i=[],bands=8,N=2*(bands+1)
  const quad=(a,b,c,d)=>i.push(a,b,d,b,c,d)
  for(let j=0;j<stations.length;j++) {
    const {toe,crest}=stations[j],a=stations[Math.max(0,j-1)].toe,b=stations[Math.min(j+1,stations.length-1)].toe
    const angle=Math.atan2(b[2]-a[2],b[0]-a[0]),nx=-Math.sin(angle),nz=Math.cos(angle)
    const rand=stream(seed,id+'/'+(stations[j].id??j),'relief')
    for(let k=0;k<N;k++) {
      const front=k<=bands,t=(front?k:N-1-k)/bands
      const r=front?depth*(.12+.22*rand()+.14*Math.sin(t*19)):-depth
      p.push(toe[0]+(crest[0]-toe[0])*t+nx*r,toe[1]+(crest[1]-toe[1])*t,toe[2]+(crest[2]-toe[2])*t+nz*r)
      const u=j*N+k,v=j*N+(k+1)%N
      if(j) quad(u-N,u,v,v-N)
    }
  }
  const end=(stations.length-1)*N
  for(let k=0;k<bands;k++){
    quad(k,k+1,N-2-k,N-1-k)
    quad(end+k,end+N-1-k,end+N-2-k,end+k+1)
  }
  return {positions:new Float32Array(p),indices:new Uint32Array(i)}
}
