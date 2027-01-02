import { crossing, spatialIndex } from './mesh.js'
import { distance, panels, readSite } from './site.js'

// Surfaces also describe planting beds, water, ladders and clear zones.
// Only horizontal travel surfaces participate in a downward floor query.
const floors = new Set(['deck','court-floor','upper-landing','tread','step','landing','balance','stump','slab','greenhouse-floor','shelter-floor','tree-grate',
  'ramp-slab','stepping-stone','coping','floor','ledge','sand','carriageway','gutter','kerb','shoulder','sidewalk',
  'drain-rim','drain-cover','gravel-fill','channel-floor','crosswalk','island','island-kerb','crossing-transition'])

function triangulate(surfaces) {
  const values = [], triangles = [], tags = []
  for (const {role, id, points, below=0} of surfaces) {
    distance(below,'below')
    if (!Array.isArray(points) || points.length < 3)
      throw new TypeError('Expected a walk polygon with at least three corners.')
    const offset = values.length / 3
    for (const p of points) {
      if (![p?.x,p?.y,p?.z].every(n=>Number.isFinite(n) && Number.isFinite(Math.fround(n))))
        throw new TypeError('Use finite walking surface coordinates.')
      values.push(p.x,p.y,p.z)
    }
    const a=points[0]
    for (let i=2;i<points.length;i++) {
      const b=points[i-1], c=points[i]
      const up=(b.z-a.z)*(c.x-a.x)-(b.x-a.x)*(c.z-a.z)
      if (Math.abs(up) < 1e-12) continue
      const k=offset+i
      triangles.push(offset, up>0?k-1:k, up>0?k:k-1)
      tags.push({role, partId:id??null, below})
    }
  }
  if (!triangles.length) throw new RangeError('This plan has no walkable faces.')
  // Use doubles for CPU queries so a shared landing stays closed even far
  // from the local origin. Physics engines can consume the compact buffers.
  const positions = new Float64Array(values), indices = new Uint32Array(triangles)
  return { query:spatialIndex(positions,indices), tags, positions, indices }
}

function collider(plan) {
  if (!Array.isArray(plan?.surfaces)) throw new TypeError('Expected a plan or placement with walking surfaces.')
  const surfaces=Array.from(panels(plan.surfaces)).filter(s=>floors.has(s.role))
  const crossing=plan.arch??plan.culvert??plan.vault??plan.ruinBridge
  const soffit=crossing?.soffit
  const ceiling=soffit ? triangulate(soffit.map(points=>({points}))).query : null
  // The channel bed is also a floor. Only the upper slab should mask a
  // culvert opening, including its projecting lintel beyond the lane.
  const road=plan.vault?.cover??plan.culvert?.cover??(ceiling && crossing.paving===false && crossing.deckPanels)
  const cover=road ? triangulate(road).query : null
  if(cover && !surfaces.length)
    return {positions:new Float32Array(0),indices:new Uint32Array(0),ceiling,cover}
  const floor=triangulate(surfaces)
  return {...floor,positions:new Float32Array(floor.positions),ceiling,cover:cover??floor.query}
}

// Evaluate the opening after choosing the floor. A host-supplied road
// above the arch must win regardless of the order of registrations.
function clearanceAt({cover,ceiling},point,floorY,eps) {
  const {x,z}=point
  let beneath=false
  cover(x-eps,z-eps,x+eps,z+eps,(a,b,c)=>{
    const y=crossing(a,b,c,point,false,eps)
    if(y!==null&&y>floorY+1e-7)beneath=true
  })
  if(!beneath)return Infinity
  let bottom=Infinity
  ceiling(x-eps,z-eps,x+eps,z+eps,(a,b,c)=>{
    const y=crossing(a,b,c,point,false,eps)
    if(y!==null)bottom=Math.min(bottom,y)
  })
  // Under the road, outside the barrel, the abutments are solid.
  return bottom===Infinity?floorY:bottom
}

/** A local, Y-up point probe. Use a physics controller for horizontal sweeps.
 * Pass the current feet elevation to walk below a bridge instead of spawning on it. */
export function createWalkSurface(terrain, {stepHeight=.32, bodyHeight=1.8, swimDepth=1.05}={}) {
  const site=readSite(terrain), tiles=new Map(), arches=new Map()
  distance(stepHeight,'stepHeight')
  distance(bodyHeight,'bodyHeight')
  distance(swimDepth,'swimDepth')
  function register(id, plan) {
    // Validate and triangulate first. A failed pose must leave the previous
    // floor and its overhead clearance intact, in the same sampling order.
    const entry=collider(plan)
    tiles.set(id,entry)
    if(entry.ceiling)arches.set(id,entry)
    else arches.delete(id)
    return {positions:entry.positions, indices:entry.indices}
  }
  function add(id, plan) {
    if (typeof id!=='string' || !id || tiles.has(id))
      throw new TypeError('Provide a unique non-empty string id for each walk surface.')
    return register(id, plan)
  }
  function replace(id, plan) {
    if (!tiles.has(id)) throw new RangeError('Replace an existing walk surface id.')
    return register(id, plan)
  }
  function sample(x,z,feetY) {
    if (![x,z].every(Number.isFinite) || (feetY!==undefined && !Number.isFinite(feetY)))
      throw new TypeError('Use finite x, z and feetY for a floor query.')
    const reach=feetY===undefined? Infinity : feetY+stepHeight+1e-7
    const point={x,z}, layers=[]
    let groundY=site.soil(x,z), role='ground', source='terrain'
    for (const mesh of site.meshes) {
      const hits=mesh.hitsAt(x,z)
      layers.push(hits)
      for (const h of hits) {
        if (!h.inside && h.normal.y>0 && h.y<=Math.min(reach,site.ceiling??Infinity) && h.y>groundY) {
          groundY=h.y
          role='rock'
          source='mesh'
        }
      }
    }
    let floorY=groundY, overhead=Infinity, id=null, partId=null
    // At an oblique socket the exact midpoint can round a few ulps outside
    // both adjacent polygons. Keep these edges closed, never widen rock rays.
    const eps=1e-8
    for (const [key,{query,tags,ceiling}] of tiles) {
      if(!query)continue
      query(x-eps,z-eps,x+eps,z+eps,(a,b,c,i)=>{
        const y=crossing(a,b,c,point,false,eps)
        if (y===null) return
        if (y>reach) {
          if(!ceiling)overhead=Math.min(overhead,y-tags[i].below)
        } else if (y>=floorY-1e-7 && (id===null || y>floorY)) {
          floorY=y
          source='structure'
          role=tags[i].role
          partId=tags[i].partId
          id=key
        }
      })
    }
    for (const arch of arches.values()) overhead=Math.min(overhead,clearanceAt(arch,point,floorY,eps))
    // A downward-facing hit is a roof. An upward first hit above our feet
    // means the point is already inside a solid, e.g. stepping into a cliff.
    for (const hits of layers) {
      if (hits.findLast(h=>h.y<=floorY+1e-7)?.inside) overhead=floorY
      const next=hits.find(h=>h.y>floorY+1e-7)
      if (next) overhead=Math.min(overhead,next.normal.y>0 ? floorY : next.y)
    }
    const waterY=site.water?.(x,z)??null
    const depth=waterY===null ? 0 : Math.max(0,waterY-floorY)
    const mode=depth<=1e-6?'walk':depth>=swimDepth?'swim':'wade'
    const headroom=Math.max(0,overhead-floorY)
    const blocked=floorY>reach || headroom<bodyHeight+Math.max(0,depth-swimDepth)-1e-7
    return {id, partId, role, source, floorY, groundY, waterY, depth, headroom, blocked, mode}
  }
  return {add, replace, remove(id){arches.delete(id);return tiles.delete(id)},
    clear(){arches.clear();tiles.clear()}, sample}
}
