import { planObject, describeObject, familyOf, availableKinds } from './plan.js'
import { isTool } from './catalog.js'
import { X,Y,Z,O, add, sub, mul, dot, cross, unit, hinge, compose, identity, point, checkFrame,
  inverseDir, toMatrix, number, vector, sample, hash } from './math.js'

const flat=()=>0
const distance=(a,b)=>Math.hypot(a[0]-b[0],a[1]-b[1])
const xz=([x,,z])=>[x,z]
const rect=([l,b,r,t])=>[[l,b],[r,b],[r,t],[l,t]]
const polygon=area=>Array.isArray(area[0])?area:rect(area)
const sides=p=>p.map((a,i)=>[a,p[(i+1)%p.length]])
const orient=([x,y],[a,b],[u,v])=>(a-x)*(v-y)-(b-y)*(u-x)
function inside(p,poly) {
  let yes=false
  for (const [a,b] of sides(poly)) {
    if (Math.abs(orient(a,b,p))<1e-8&&distance(a,p)+distance(b,p)<distance(a,b)+1e-7) return true
    if ((a[1]>p[1])!==(b[1]>p[1])&&p[0]<(b[0]-a[0])*(p[1]-a[1])/(b[1]-a[1])+a[0]) yes=!yes
  }
  return yes
}
function crossing(a,b,c,d) {
  return orient(a,b,c)*orient(a,b,d)<-1e-12&&orient(c,d,a)*orient(c,d,b)<-1e-12
}
function crosses(p,q) {
  return sides(p).some(([a,b])=>sides(q).some(([c,d])=>crossing(a,b,c,d)))
}
function overlap(a,b) {
  return a.some(p=>inside(p,b))||b.some(p=>inside(p,a))||crosses(a,b)
}
function contains(area,p) {
  return p.every(v=>inside(v,area))&&!crosses(p,area)
}
function outline(box) {
  // Project all eight corners, including the rise of an articulated part.
  const right=unit(cross(box.up,box.direction)),axes=[right,box.up,box.direction]
  const pts=Array.from({length:8},(_,i)=>xz(axes.reduce((p,v,k)=>
    add(p,mul(v,(i&(1<<k)?1:-1)*box.size[k]/2)),box.position)))
  pts.sort((a,b)=>a[0]-b[0]||a[1]-b[1])
  const hull=ps=>{
    const h=[]
    for (const p of ps) {
      while (h.length>1&&orient(h.at(-2),h.at(-1),p)<=1e-10) h.pop()
      h.push(p)
    }
    h.pop()
    return h
  }
  return [...hull(pts),...hull(pts.reverse())]
}
function swing(door) {
  if (Array.isArray(door)) return polygon(door)
  const {hinge:[x,z],radius,from=0,to=Math.PI/2}=door
  const n=Math.max(4,Math.ceil(Math.abs(to-from)/.12))
  const r=radius/Math.cos((to-from)/(2*n))
  return [[x,z],...Array.from({length:n+1},(_,i)=>{
    const a=from+(to-from)*i/n
    return [x+r*Math.cos(a),z+r*Math.sin(a)]
  })]
}
function tangent(x,z,yaw,n,h) {
  const y=unit(n)
  const heading=[Math.sin(yaw),0,Math.cos(yaw)]
  const a=unit(cross(y,heading))
  return {x:a,y,z:cross(a,y),origin:[x,h,z]}
}
function ground(site,x,z,yaw,plan) {
  const height=site.heightAt??flat,h=height(x,z),d=.02
  let n=site.normalAt?.(x,z)??[height(x-d,z)-height(x+d,z),2*d,height(x,z-d)-height(x,z+d)]
  if (!Number.isFinite(h)||!n.every(Number.isFinite)||n[1]<=0) return null
  let f=tangent(x,z,yaw,n,h)
  const threshold=Math.cos((site.maxSlope??16)*Math.PI/180)
  // A normal without a survey describes a tangent plane through the local
  // origin height. Re-fitting it against a synthetic flat floor loses tilt.
  if (!site.heightAt) return f.y[1]>=threshold?f:null
  const contacts=describeObject(plan).contacts.filter(c=>c.active&&c.role==='ground')
  // Fit a least-squares plane through the actual footprint, including yaw.
  // Three non-collinear supports determine an exact plane on a smooth survey.
  for (let pass=0;pass<4;pass++) {
    const pts=contacts.map(c=>point(f,c.position)).map(([x,,z])=>[x,height(x,z),z])
    if (!pts.every(v=>Number.isFinite(v[1]))) return null
    if (pts.length<3) break
    const mean=mul(pts.reduce(add,O),1/pts.length)
    let xx=0,xz=0,zz=0,xy=0,zy=0
    for (const p of pts) {
      const [u,v,w]=sub(p,mean)
      xx+=u*u; xz+=u*w; zz+=w*w; xy+=u*v; zy+=w*v
    }
    const den=xx*zz-xz*xz
    if (den<1e-10) break
    const dx=(xy*zz-zy*xz)/den,dz=(zy*xx-xy*xz)/den
    f=tangent(x,z,yaw,[-dx,1,-dz],mean[1]+(x-mean[0])*dx+(z-mean[2])*dz)
  }
  const offsets=contacts.map(c=>point(f,c.position)).map(([u,v,w])=>height(u,w)-v)
  if (offsets.length) {
    const high=Math.max(...offsets)
    if (!Number.isFinite(high)||high-Math.min(...offsets)>(site.tolerance??.012)) return null
    f.origin[1]+=high
  }
  return f.y[1]>=threshold?f:null
}
function support(site,plan,c) {
  const fixture=c.socket?(site.sockets??[]).find(s=>s.id===c.socket):null
  if (fixture?.role==='hook'&&isTool(plan.kind)) {
    const eye=describeObject(plan).anchors.find(a=>a.id==='eye')
    const n=fixture.direction??Z
    const f=hinge(Y,Math.atan2(n[0],n[2]),eye.position,fixture.position)
    const floor=site.heightAt??flat
    if (describeObject(plan,{},f).contacts.some(k=>k.position[1]<floor(k.position[0],k.position[2])-.001)) return null
    return {f,fixture:fixture.id,mode:'hung'}
  }
  if (isTool(plan.kind)||plan.kind==='toolRack') {
    const wall=(site.walls??[]).find(w=>w.id===c.wall)
    if (!wall) return null
    const u=c.along??.5
    const [dx,dz]=[wall.b[0]-wall.a[0],wall.b[1]-wall.a[1]]
    const length=Math.hypot(dx,dz)
    if (Math.min(u,1-u)*length<plan.size[0]/2) return null
    const yaw=Math.atan2(-dz,dx),h=plan.size[1],r=plan.measures.shaftRadius
    if (plan.kind==='toolRack') {
      const level=c.height??1.62
      if (!Number.isFinite(level)||level<.1||level+h>wall.height) return null
      const x=wall.a[0]+u*dx,z=wall.a[1]+u*dz,y=(site.heightAt??flat)(x,z)+level
      if (!Number.isFinite(y)) return null
      return {f:hinge(Y,yaw,O,[x,y,z]),fixture:wall.id,mode:'mounted'}
    }
    const lean=-.15
    const home=compose(hinge(Y,yaw),hinge(X,lean))
    const wallPoint=[wall.a[0]+u*dx,0,wall.a[1]+u*dz]
    const f={...home,origin:sub(wallPoint,point(home,[0,h-.006,-r]))}
    const height=site.heightAt??flat
    const head=describeObject(plan,{},f).contacts[0].position
    f.origin[1]+=height(head[0],head[2])-head[1]
    if (f.origin[1]+h>height(wallPoint[0],wallPoint[2])+wall.height) return null
    return {f,fixture:wall.id,mode:'leaning'}
  }
  const [x,z]=c.at??[0,0]
  number(x,'candidate x')
  number(z,'candidate z')
  let yaw=number(c.yaw??0,'candidate yaw')
  if (['timetable','stopSign'].includes(plan.kind)) {
    if (!site.waiting) return null
    yaw=Math.atan2(site.waiting[0]-x,site.waiting[1]-z)
  }
  if (c.surface) {
    const top=site.surfaces?.find(t=>t.id===c.surface)
    if (!top) return null
    const normal=unit(top.normal??Y)
    if (normal[1]<Math.cos((site.maxSlope??16)*Math.PI/180)) return null
    const [u,y,w]=top.origin??[x,top.y,z]
    const level=y-((x-u)*normal[0]+(z-w)*normal[2])/normal[1]
    if (!Number.isFinite(level)) return null
    return {f:tangent(x,z,yaw,normal,level),fixture:top.id,mode:'resting',area:polygon(top.area)}
  }
  const f=ground(site,x,z,yaw,plan)
  return f?{f,mode:'ground'}:null
}
function candidates(site,item,plan,seed) {
  if (item.candidates) return item.candidates
  if (plan.kind==='toolRack') return (site.walls??[]).map(w=>({wall:w.id,along:.5}))
  if (isTool(plan.kind)) return [
    ...(site.sockets??[]).filter(s=>s.role==='hook').map(s=>({socket:s.id})),
    ...(site.walls??[]).flatMap(w=>[.5,.25,.75].map(along=>({wall:w.id,along})))
  ]
  const result=[]
  const sources=(site.sockets??[]).filter(s=>s.role==='water')
  if (plan.kind==='wateringCan') for (const s of sources) {
    const p=xz(s.position)
    for (let i=0;i<8;i++) {
      const a=i*Math.PI/4
      result.push({at:[p[0]+.54*Math.sin(a),p[1]+.54*Math.cos(a)],yaw:a})
    }
  }
  const areas=[...(site.areas??[]),...(site.shelters??[]).map(a=>({...a,role:'shelter'}))]
  if (!site.areas?.length&&site.bounds) areas.push({area:site.bounds})
  for(const s of site.surfaces??[]) {
    if (!['mug','bottle','gloves','basket','fruitCrate','scale','crate'].includes(plan.kind)) continue
    const points=polygon(s.area)
    const at=points.reduce((p,v)=>[p[0]+v[0]/points.length,p[1]+v[1]/points.length],[0,0])
    result.push({at,surface:s.id,priority:2})
  }
  const preference=item.prefer??(plan.kind==='wheelbarrow'?'shelter':'')
  for (const a of areas) {
    const poly=polygon(a.area),xx=poly.map(p=>p[0]),zz=poly.map(p=>p[1])
    const between=(v,k)=>Math.min(...v)+k*(Math.max(...v)-Math.min(...v))
    for (let i=0;i<14;i++) {
      const pick=k=>i===0?.5:sample(seed,a.id??'',i,k)
      result.push({at:[between(xx,pick(0)),between(zz,pick(1))],yaw:a.yaw??0,priority:a.role===preference?1:0,area:a.area})
    }
  }
  return result
}
function volume(pose) {
  return {occupied:pose.collision.map(outline),clearance:pose.spaces.map(outline)}
}
function intersects(a,b) {return a.some(p=>b.some(q=>overlap(p,q)))}
function blocked(shape,occupied,clearance) {
  return intersects(shape.occupied,occupied)||intersects(shape.clearance,occupied)||intersects(shape.occupied,clearance)
}
function envelope(site) {
  return ['occupied','doors','paths','lanes','sightlines','edges'].flatMap(key=>
    (site[key]??[]).map(area=>key==='doors'?swing(area):polygon(area)))
}

// A named group is a default request list, never a relaxation of clearance
// or placement rules. Explicit requests always win, including an empty list.
function requests(site,group) {
  const market=site.areas?.some(a=>a.role==='market')||site.surfaces?.some(s=>s.role==='counter')
  const theme=group==='auto'?(site.waiting?'stop':market?'market':'yard'):group
  const sets={yard:['wateringCan','wheelbarrow','spade','rake','crate','foldingChair'],
    market:['fruitCrate','scale','basket','milkCan','chalkboard','stool'],
    stop:['stopSign','timetable','bikeRack','wireBin','newsBox']}
  if (!Object.hasOwn(sets,theme)) throw new RangeError('Unknown placement group')
  return sets[theme].map(kind=>({id:theme+'/'+kind,kind}))
}

export function placeSet(site,{items,group='auto',seed=1981,density=1,preserve=[],style,wear}={}) {
  if (typeof site.id!=='string'||!site.id) throw new TypeError('Site needs a stable id')
  number(density,'density',0,1)
  if (!Number.isInteger(seed)||seed<0||seed>4294967295) throw new RangeError('Invalid seed: expected an integer in [0, 4294967295]')
  const vertical=unit(vector(site.up??Y,'site up'))
  const frame=checkFrame(site.frame??identity)
  const placed=[],rejected=[],taken=new Set(),occupied=envelope(site),clearance=[]
  function accept(row) {
    if (taken.has(row.id)) throw new RangeError('Duplicate placement '+row.id)
    occupied.push(...row.occupied)
    clearance.push(...row.clearance)
    taken.add(row.id)
    placed.push(row)
  }
  for (const row of preserve) {
    if (row.siteId!==site.id) continue
    const f=checkFrame(row.local)
    accept({...row,...volume(describeObject(row.plan,{},f)),matrix:toMatrix(compose(frame,f))})
  }
  const requested=new Set()
  for (const item of items??requests(site,group)) {
    const id=item.id,kind=item.kind
    if (!id||typeof id!=='string'||requested.has(id)) throw new RangeError('Expected unique request ids')
    requested.add(id)
    if (taken.has(id)) continue
    const reject=reason=>rejected.push({id,kind,reason})
    const key=hash(seed,site.id,id)
    if (sample(key,'density')>=density) {reject('density');continue}
    if (!familyOf(kind)||!availableKinds(item.options?.style??style).includes(kind)) {reject('unavailable');continue}
    const plan=planObject(kind,{style,wear,...item.options,seed:key,id})
    if ((kind==='timetable'||kind==='stopSign')&&!site.waiting) {reject('no-waiting-area');continue}
    const water=(site.sockets??[]).filter(s=>s.role==='water')
    if (kind==='wateringCan'&&!water.length) {reject('no-water');continue}
    const choices=candidates(site,item,plan,key)
    const needsSupport=isTool(kind)||kind==='toolRack'
    let reason=needsSupport?'no-support':'no-area',best=null
    for (let i=0;i<choices.length;i++) {
      const c=choices[i],s=support(site,plan,c)
      if (!s) {reason=needsSupport?'no-support':'unsuitable-ground';continue}
      const {f}=s
      const up=inverseDir(f,vertical)
      if (up[1]<.5) {reason='unsuitable-ground';continue}
      const adjusted={...plan,state:{...plan.state,up}}
      if (s.fixture&&needsSupport) adjusted.attachment={mode:s.mode,fixture:s.fixture}
      const pose=describeObject(adjusted,{},f)
      const shape=volume(pose)
      const all=[...shape.occupied,...shape.clearance]
      if (site.bounds&&!all.every(poly=>contains(polygon(site.bounds),poly))) {reason='outside';continue}
      const area=s.area??(c.area&&polygon(c.area))
      if (area&&!shape.occupied.every(poly=>contains(area,poly))) {reason='outside';continue}
      const mouth=kind==='wateringCan'?pose.anchors.find(a=>a.role==='fill').position:null
      const reach=mouth?Math.min(...water.map(w=>Math.hypot(...sub(w.position,mouth)))):0
      if (reach>(item.reach??1.5)) {reason='out-of-reach';continue}
      if (blocked(shape,occupied,clearance)) {reason='blocked';continue}
      const score=(c.priority??0)*10-reach+sample(key,i,'rank')*.19
      if (!best||score>best.score) best={score,row:{id,siteId:site.id,plan:adjusted,local:f,
        matrix:toMatrix(compose(frame,f)),mode:s.mode,...(s.fixture?{fixture:s.fixture}:{}),...shape}}
    }
    if (best) accept(best.row)
    else reject(reason)
  }
  return {placed,rejected}
}

export function movePlacement(row,local,frame=identity,up=Y) {
  checkFrame(local)
  checkFrame(frame)
  const plan={...row.plan,state:{...row.plan.state,up:inverseDir(local,unit(vector(up,'up')))}}
  delete plan.attachment
  const {fixture,...rest}=row
  return {...rest,plan,mode:'manual',local,matrix:toMatrix(compose(frame,local)),...volume(describeObject(plan,{},local))}
}
