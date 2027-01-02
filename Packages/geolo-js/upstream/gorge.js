import {batch} from './batch.js'
import {field,frames,clamp,rise} from './gorge-field.js'
import {heightAt} from './contact.js'
import {wall} from './gorge-wall.js'
import {channel} from './gorge-bed.js'
import {land,lodge,debris} from './gorge-debris.js'

const tiers={near:4,mid:2,far:1}
const tier=value=>typeof value==='string'&&Object.hasOwn(tiers,value)
const byte=v=>Math.round(255*clamp(v))

function surface(m,id,material) {
  const positions=Float32Array.from(m.p),indices=Uint16Array.from(m.tri)
  const normals=new Float32Array(positions.length)
  const front=m.front??indices.length,visible=m.visible??indices.length
  // At shared cuts the closing facets are never allowed to rotate a face
  // normal. Process hidden faces separately, then install common derivatives.
  for(let f=0;f<indices.length;f+=3) {
    const a=3*indices[f],b=3*indices[f+1],c=3*indices[f+2],p=positions
    const u=p[b]-p[a],v=p[b+1]-p[a+1],w=p[b+2]-p[a+2]
    const x=p[c]-p[a],y=p[c+1]-p[a+1],z=p[c+2]-p[a+2]
    const l=v*z-w*y,k=w*x-u*z,r=u*y-v*x
    // Angle weighting prevents long, thin zipper triangles from turning
    // a smooth bend into a fan of grooves at a change of resolution.
    const length=Math.sqrt(l*l+k*k+r*r)
    if(!length)continue
    const dot=u*x+v*y+w*z
    const A=Math.atan2(length,dot),B=Math.atan2(length,u*u+v*v+w*w-dot)
    const scale=(f>=visible?.025:1)/length
    for(const n of [a,b,c]) {
      const weight=(n===a?A:n===b?B:Math.PI-A-B)*scale
      normals[n]+=l*weight;normals[n+1]+=k*weight;normals[n+2]+=r*weight
    }
  }
  for(let i=0;i<normals.length;i+=3){
    const len=Math.hypot(normals[i],normals[i+1],normals[i+2])||1
    normals[i]/=len;normals[i+1]/=len;normals[i+2]/=len
  }
  for(let i=0;i<m.overrides.length;i+=4){
    const k=3*m.overrides[i]
    for(let j=0;j<3;j++)normals[k+j]=m.overrides[i+1+j]
  }
  return {id,material,positions,indices,front,visible,normals,grid:m.grid,colors:Float32Array.from(m.rgb),
    masks:Uint8Array.from(m.mask,byte),visibility:Float32Array.from(m.ao),exposure:Uint8Array.from(m.age,byte)}
}

// Reuse a seated piece without holding two copies in the cache. batch()
// copies vertex slices into the new buffer. Only the indices need rebasing.
function seated({rock,placements},i) {
  const {start,count,vertex,vertices,id,material}=rock.ranges[i+2]
  const slice=(a,n)=>a.subarray(vertex*n,(vertex+vertices)*n)
  const part={id,material,indices:rock.indices.subarray(start,start+count).map(v=>v-vertex),
    positions:slice(rock.positions,3),colors:slice(rock.colors,3),normals:slice(rock.normals,3)}
  if(id==='fall'){
    part.rockPositions=slice(rock.rockPositions,3)
    part.visibility=slice(rock.visibility,1)
    part.exposure=slice(rock.exposure,1)
    part.masks=slice(rock.masks,4)
  }
  return {part,placement:placements[i]}
}

// A shared vertex can round outside either adjacent bed in Float32.
// Interpolate along the common edge instead of selecting a triangle on
// just one side of it. Both sections then get the same contact shade.
function stationFloor(p,width,last,x,z) {
  const start=last?p.length-3*width:0,end=start+3*(width-1)
  const along=Math.abs(p[end]-p[start])>Math.abs(p[end+2]-p[start+2])?0:2
  const value=along?z:x
  for(let i=start;i<end;i+=3){
    const u=p[i+along],v=p[i+along+3],t=(value-u)/(v-u)
    if(t>=0&&t<=1)return p[i+1]+(p[i+4]-p[i+1])*t
  }
  return NaN
}

function assemble(cfg,previous) {
  const {a,lod,material,fall,scree,chock}=cfg
  const channelData=previous??channel(cfg)
  const line=channelData.line,bed=previous?.bed??surface(channelData.m,'bed',material)
  // The bed never moves, so its source coordinates are its positions.
  bed.rockPositions=bed.positions
  const parts=[],placements=[]
  let detached,fracture
  for(const side of ['left','right']){
    const {m,breakage}=wall(cfg,side)
    parts.push(surface(m,side,material))
    if(breakage)detached=breakage
  }
  if(detached&&previous?.fracture){
    const {part,placement}=seated(previous,0)
    parts.push(part);placements.push(placement)
  }else if(detached){
    const slab=surface(detached.slab,'fall',material)
    placements.push(land(slab,cfg,bed))
    // Recompute normals from the seated coordinates.
    detached.slab.p=slab.positions
    slab.normals=surface(detached.slab,'fall',material).normals
    // The detached skin lands in the shade of its own overhang. Its
    // old sky visibility on the wall overexposes the fresh, upturned rim.
    const shelter=material==='limestone'?.65:material==='sandstone'?.71:.88
    for(let i=0;i<slab.visibility.length;i++)slab.visibility[i]*=shelter
    parts.push(slab)
  }
  if(chock) {
    const {part,placement}=lodge(cfg,parts)
    parts.push(part);placements.push(placement)
  }
  const placed=[]
  for(let i=0;i<scree;i++) {
    const {part,placement}=previous?seated(previous,previous.placements.length-scree+i):debris(cfg,bed,i,placed)
    parts.push(part);placements.push(placement)
  }
  const rock={...batch(parts),material,key:a.id}
  // Source coordinates are ordinary world coordinates on intact walls.
  rock.rockPositions??=rock.positions
  const count=rock.positions.length/3
  rock.masks=new Uint8Array(count*4)
  rock.visibility=new Float32Array(count).fill(.84)
  rock.exposure=new Uint8Array(count).fill(216)
  for(const [i,range] of rock.ranges.entries()){
    const part=parts[i]
    if(part.grid)range.grid=part.grid
    range.visible=part.visible??range.count
    range.front=part.front??range.count
    if(part.masks)rock.masks.set(part.masks,4*range.vertex)
    if(part.visibility)rock.visibility.set(part.visibility,range.vertex)
    if(part.exposure)rock.exposure.set(part.exposure,range.vertex)
  }
  // Use the seating triangles on both sides of the contact line.
  // Min, rather than a second multiply, also keeps a reused block's
  // visibility identical to a cold build.
  const ceiling=Math.max(cfg.a.y,cfg.b.y)+1.08,columns=bed.positions.length*4/(3*line.length)
  for(const {vertex,vertices,grid} of rock.ranges){
    const width=grid?grid.rows+1:0
    const last=grid?vertex+width+(grid.columns.length-2)*grid.levels.length:0
    for(let v=vertex;v<vertex+vertices;v++){
      const i=3*v,p=rock.positions
      if(p[i+1]>ceiling)continue
      const edge=grid&&(v<vertex+width||v>=last&&v<last+width)
      const floor=edge?stationFloor(bed.positions,columns,v>=last,p[i],p[i+2]):heightAt(bed,p[i],p[i+2])
      if(!Number.isFinite(floor))continue
      const gap=p[i+1]-floor
      const lift=.12+.59*rise(-.027,.124,gap)+.29*rise(.076,.48,gap)
      rock.visibility[v]=Math.min(rock.visibility[v],lift)
    }
  }
  if(detached){
    const start=rock.ranges.find(r=>r.id===fall).vertex,block=rock.ranges[2].vertex
    fracture={side:fall,pairs:Uint32Array.from(detached.pairs,(v,k)=>v+(k%2?block:start))}
  }
  return {id:a.id,lod,rock,bed,line,placements,...(fracture?{fracture}:{})}
}

/** Build only requested intervals. The caller owns the cache and old results. */
export function gorge(options,cache=new Map()) {
  if(!options||typeof options!=='object'||!(cache instanceof Map))throw RangeError('Expected gorge options and a Map')
  const {stations,seed=42,material='gohrisch',lod='near',levels={},active,scree=0,rockfall=true}=options
  if(!Number.isFinite(seed)||!tier(lod)||!['gohrisch','limestone','sandstone'].includes(material))
    throw RangeError('Invalid gorge seed, material or tier')
  if(typeof rockfall!=='boolean')throw RangeError('Expected boolean rockfall')
  if(!Number.isInteger(scree)||scree<0||scree>96)throw RangeError('Expected 0 to 96 scree pieces per reach')
  const controls=frames(stations)
  const ids=new Set(controls.slice(0,-1).map(s=>s.id))
  if(!levels||typeof levels!=='object'||Array.isArray(levels)||
    Object.entries(levels).some(([key,value])=>!ids.has(key)||!tier(value)))throw RangeError('Unknown gorge interval or tier')
  if(active!==undefined&&(!Array.isArray(active)||active.some(id=>!ids.has(id))||new Set(active).size!==active.length))
    throw RangeError('Expected distinct active interval IDs')
  const selected=active?new Set(active):ids
  const next=new Map(),changed=[],removed=[],sections=[]
  let geology
  for(let i=0;i<controls.length-1;i++){
    const a=controls[i],b=controls[i+1],{id}=a
    if(!selected.has(id))continue
    const {fall,chock,recess}=stations[i]
    const level=Object.hasOwn(levels,id)?levels[id]:lod
    const layout=JSON.stringify([seed,material,a,b,fall,chock,recess,scree])
    const signature=layout+level+(fall&&rockfall?'!':'')
    let entry=cache.get(id)
    if(entry?.signature!==signature){
      geology??=field(seed,material)
      const rows=material==='limestone'?72:48
      const section=assemble({a,b,seed,material,fall,chock,recess,scree,rockfall,field:geology,lod:level,rows,
        w:12*tiers[level]},entry?.layout===layout?entry.section:null)
      entry={signature,layout,section}
      changed.push(id)
    }
    next.set(id,entry)
    sections.push(entry.section)
  }
  // An invalid edit must leave every previously published section usable.
  for(const id of cache.keys())if(!next.has(id))removed.push(id)
  for(const id of removed)cache.delete(id)
  for(const id of changed)cache.set(id,next.get(id))
  const buffers=new Set()
  let triangles=0,bytes=0
  for(const s of sections){
    triangles+=(s.rock.indices.length+s.bed.indices.length)/3
    for(const item of [s.rock,s.bed,s.fracture??{},s])for(const value of Object.values(item)) {
      if(!ArrayBuffer.isView(value)||buffers.has(value.buffer))continue
      buffers.add(value.buffer);bytes+=value.buffer.byteLength
    }
  }
  return {sections,changed,removed,metrics:{triangles,bytes,drawCalls:sections.length*2}}
}
