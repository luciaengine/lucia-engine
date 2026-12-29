import { indexBounds } from './terrain/mesh.js'
import { distance } from './terrain/site.js'

const eps = 1e-8
const priority = ['connector','endpoint','crossing','segment']
const rank = (a,b,y) => priority.indexOf(a.type)-priority.indexOf(b.type)
  || a.distance-b.distance
  || (y===undefined ? b.position.y-a.position.y : Math.abs(a.position.y-y)-Math.abs(b.position.y-y))
  || (a.id<b.id?-1:a.id>b.id?1:0) || (a.segment??0)-(b.segment??0)
  || (a.otherId<b.otherId?-1:a.otherId>b.otherId?1:0) || (a.otherSegment??0)-(b.otherSegment??0)
const xz = (a,b) => Math.hypot(a.x-b.x,a.z-b.z)
const mix = (a,b,t) => ({x:a.x+(b.x-a.x)*t,y:a.y+(b.y-a.y)*t,z:a.z+(b.z-a.z)*t})

function point(p) {
  if (![p?.x,p?.y,p?.z].every(Number.isFinite)) throw new TypeError('Expected a finite XYZ position.')
  return {x:p.x,y:p.y,z:p.z}
}
function socket(c) {
  if (!c?.id || !Number.isFinite(c.width) || c.width<0) throw new TypeError('Invalid connector.')
  return {...c,position:point(c.position),direction:point(c.direction),...(c.road?{road:{...c.road}}:{}),
    ...(c.paving?{paving:{...c.paving}}:{}),
    ...(c.driveway?{driveway:{...c.driveway}}:{}),...(c.timberBridge?{timberBridge:{...c.timberBridge}}:{})}
}

// Only infer a path from explicit centre stations or an ordered run of
// boards. Joining arbitrary sockets could draw straight through a courtyard.
function centreline(source) {
  if (Array.isArray(source)) return source
  if (source.road) return source.road.sections.map(s=>s.center)
  if (source.stonePath) return source.stonePath.sections.map(s=>s.center)
  if (source.connectors?.length===2&&source.connectors.every(c=>c.paving))return source.connectors.map(c=>c.position)
  if (source.labyrinth) return source.labyrinth.route
  if (source.drain) return source.drain.sections.map(s=>s.invert)
  const crest=source.guides?.find(g=>g.id==='copingEdge')
  if (crest) return crest.points
  if (source.arch) return source.arch.deckLine
  if (source.timberBridge) return source.timberBridge.deckLine
  if (source.culvert) return source.culvert.deckLine
  const plates=source.surfaces
  if (!plates?.length || !plates.every(p=>p.role==='deck' && p.points?.length===4)) return
  const path=[]
  for (const {points:[a,b,c,d]} of plates) {
    const start=mix(a,d,.5)
    if (!path.length || xz(path.at(-1),start)>eps) path.push(start)
    path.push(mix(b,c,.5))
  }
  return path
}

function records(id,source) {
  const result=[]
  for (const c of source?.connectors??[]) {
    const connector=socket(c)
    result.push({id,type:'connector',a:connector.position,connector})
  }
  for (const [end,plane] of Object.entries(source?.endPlanes??{})) {
    if (plane) result.push({id,type:'endpoint',a:point(plane.axisPoint),end})
  }
  const route=source && centreline(source)
  let routes=route?[route]:[]
  if(source?.roundabout)routes=[source.roundabout.ring,...source.roundabout.approaches]
  if(source?.driveway)routes=['left','right'].map(key=>source.driveway.sections.map(row=>row[key]))
  if(source?.vault) {
    routes=source.vault.passages.map(p=>p.portals)
    const deck=source.connectors.filter(s=>s.id.startsWith('deck-'))
    if(deck.length===2)routes.push(deck.map(s=>s.position))
  }
  if(source?.plaza?.shape==='parterre'){
    const {center,pedestal,centerRadius,connectorRadius,radius}=source.plaza
    // Do not infer traversable chords across planting beds or a raised plinth.
    routes=source.connectors.filter(s=>s.id.startsWith('radial-')).map(({position:p})=>
      [pedestal?mix(center,p,centerRadius/(connectorRadius??radius)):center,p])
  }
  if(source?.junction){
    const {center,branchOrigin,branchCrown,branchTransition}=source.junction
    const [a,b,...sockets]=source.connectors
    const arms=source.junction.branches??[{origin:branchOrigin,crown:branchCrown,transition:branchTransition}]
    routes=[[a.position,b.position],...arms.map(({origin,crown,transition},i)=>
      [center,origin,crown,...(transition?[transition]:[]),sockets[i].position])]
  }
  if(source?.culvert)routes.push(source.culvert.sections.map(s=>s.invert))
  let index=0
  for (const route of routes) {
    if (route.length<2) throw new RangeError('A snap line needs at least two points.')
    const points=route.map(point)
    const closed=xz(points[0],points.at(-1))<eps
    if (!closed && !result.some(r=>r.type==='connector')) {
      result.push({id,type:'endpoint',a:points[0],end:'start'},
        {id,type:'endpoint',a:points.at(-1),end:'end'})
    }
    for (let i=1;i<points.length;i++) {
      const a=points[i-1], b=points[i], dx=b.x-a.x, dz=b.z-a.z
      const length=Math.hypot(dx,dz)
      if (length<eps || !Number.isFinite(length))
        throw new RangeError('A snap segment needs two distinct horizontal locations.')
      result.push({id,type:'segment',a,b,dx,dz,length,index:index++})
    }
  }
  if (!result.length) throw new TypeError('Supply measured connectors, end planes or a surveyed line.')
  return result
}

function buildIndex(sources) {
  const items=Array.from(sources.values()).flat()
  const bounds=new Float64Array(items.length*4)
  for(const [i,{a,b=a}] of items.entries()) {
    bounds[i*4]=Math.min(a.x,b.x)
    bounds[i*4+1]=Math.min(a.z,b.z)
    bounds[i*4+2]=Math.max(a.x,b.x)
    bounds[i*4+3]=Math.max(a.z,b.z)
  }
  return {items,query:indexBounds(bounds)}
}

function intersect(p,q,tolerance) {
  const det=p.dx*q.dz-p.dz*q.dx
  if (Math.abs(det)<1e-10*p.length*q.length) return
  const dx=q.a.x-p.a.x, dz=q.a.z-p.a.z
  const t=(dx*q.dz-dz*q.dx)/det, u=(dx*p.dz-dz*p.dx)/det
  if (t<-eps || t>1+eps || u<-eps || u>1+eps) return
  const a=mix(p.a,p.b,t), b=mix(q.a,q.b,u)
  if (Math.abs(a.y-b.y)>tolerance+eps) return
  return mix(a,b,.5)
}

/** A snapshot of local, Y-up survey geometry. Rebuild only after edits.
 * A projected intersection is eligible only when its two elevations agree. */
export function createSnapIndex({crossingTolerance=.02}={}) {
  distance(crossingTolerance,'crossingTolerance')
  const sources=new Map()
  let tree
  function add(id,source) {
    if (typeof id!=='string' || !id || sources.has(id))
      throw new TypeError('Use a unique non-empty snap source ID.')
    sources.set(id,records(id,source))
    tree=null
  }
  function nearest(target,{radius=.25,heightTolerance=.15,exclude,types=priority}={}) {
    if (![target?.x,target?.z].every(Number.isFinite) || (target.y!==undefined && !Number.isFinite(target.y)))
      throw new TypeError('Use finite x, z and optional y coordinates.')
    distance(radius,'radius')
    distance(heightTolerance,'heightTolerance')
    if (!Array.isArray(types) || !types.every(t=>priority.includes(t)))
      throw new TypeError('Select connector, endpoint, crossing or segment targets.')
    tree??=buildIndex(sources)
    const {x,y,z}=target, reach=radius+eps
    let best=null
    const lines=[]
    const take=(item,type,position,extra)=>{
      const d=xz(position,target), dy=y===undefined?0:Math.abs(position.y-y)
      if (d>reach || dy>heightTolerance+eps) return
      const hit={type,id:item.id,position,distance:d,...extra}
      if (!best || rank(hit,best,y)<0) best=hit
    }
    tree.query(x-reach,z-reach,x+reach,z+reach,i=>{
      const r=tree.items[i]
      if (r.id===exclude) return
      if (r.type==='segment') {
        if (best?.type==='connector'||best?.type==='endpoint') return
        if (!types.includes('segment') && !types.includes('crossing')) return
        if (y!==undefined && (Math.min(r.a.y,r.b.y)>y+heightTolerance+crossingTolerance+eps
            || Math.max(r.a.y,r.b.y)<y-heightTolerance-crossingTolerance-eps)) return
        const t=Math.max(0,Math.min(1,((x-r.a.x)*r.dx+(z-r.a.z)*r.dz)/(r.length*r.length)))
        const p=mix(r.a,r.b,t)
        if (xz(target,p)>reach) return
        if (types.includes('segment')) take(r,'segment',p,{segment:r.index,t})
        if (types.includes('crossing')) lines.push(r)
      } else if (types.includes(r.type)) {
        take(r,r.type,r.a,r.connector?{connector:r.connector}:{end:r.end})
      }
    })
    // Only test segments near the cursor. A crossing never mutates the
    // routes and never introduces a junction between stacked floors.
    if (best?.type==='connector'||best?.type==='endpoint') lines.length=0
    for (let i=0;i<lines.length;i++) for (let j=i+1;j<lines.length;j++) {
      const a=lines[i], b=lines[j]
      if (a.id===b.id) continue
      const [p,q]=a.id<b.id?[a,b]:[b,a]
      const position=intersect(p,q,crossingTolerance)
      if (position) take(p,'crossing',position,{otherId:q.id,segment:p.index,otherSegment:q.index})
    }
    if (!best) return null
    best.position={...best.position}
    if (best.connector) best.connector=socket(best.connector)
    return best
  }
  return {add,nearest,remove(id){tree=null;return sources.delete(id)},clear(){tree=null;sources.clear()}}
}
