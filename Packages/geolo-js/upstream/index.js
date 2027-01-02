import {piece} from './piece.js'
import {jointTraces} from './banks.js'
import {bakeOcclusion} from './occlusion.js'
export {bakeOcclusion}
import {outcrop} from './outcrop.js'
import {finish,lithologies,stream} from './geology.js'
import {elbeTraces} from './gohrisch.js'
import {settle,fixedSurface,heightAt,hull,isPatch,checkPatch} from './contact.js'
import {formation} from './formations/index.js'
import {waterDistance} from './water.js'
export {formation,formations,processOf,columnWidth,tsingyCrest} from './formations/index.js'
export {waterDistance}
import {planSections,lining,excluded} from './plan.js'
export {piece,outcrop}
export * from './geology.js'
export {gravelData} from './gravel.js'
export {surfaceData,surfaceTypes} from './surfaces.js'
export {slateFace} from './slate.js'
export {laminaData} from './laminae.js'
export {sandstonePores} from './sandstone-pores.js'
export {visibleIndices} from './buried.js'
export {heightAt,isPatch,checkPatch,hull,sampleMask,settle,fixedSurface} from './contact.js'
export * from './plan.js'
export {auditMesh} from './landscaping-field.js'
export {createHeightfieldKernelAdapter} from './felden-kernels.js'
const tiers=['near','mid','far']

import {batch} from './batch.js'
export {batch}
export {gorge} from './gorge.js'
export {createGorgeQuery} from './gorge-query.js'
export {gorgeMorph,gorgeAnchors} from './gorge-morph.js'

export function compile(input={}) {
  const {lod='near',seed=42,rock='sandstone',terrain,pieces=[],exclude=[],cellSize=Infinity,
    metresPerPixel=0,sections=[],revision=0}=input
  if(!Number.isFinite(seed))throw RangeError('seed must be finite')
  if(!Number.isSafeInteger(revision))throw RangeError('revision must be a safe integer')
  if(!Number.isFinite(metresPerPixel)||metresPerPixel<0)throw RangeError('metresPerPixel must be finite and nonnegative')
  if(!['near','mid','far'].includes(lod))throw RangeError('lod must be near, mid or far')
  if(typeof cellSize!=='number'||!(cellSize>0))throw RangeError('cellSize must be a positive number or Infinity')
  for(const grid of new Set([terrain,...sections.map(s=>s.terrain)])) {
    if(!grid)continue
    if(isPatch(grid)){checkPatch(grid);continue}
    const {origin,step,rows}=grid
    if(origin?.length!==2||!origin.every(Number.isFinite)||step?.length!==2||!step.every(x=>Number.isFinite(x)&&x>0)||
      !rows||rows.length<2||rows[0].length<2||!rows.every(r=>r.length===rows[0].length&&r.every(Number.isFinite))) throw RangeError('Invalid height grid')
  }
  const groups=new Map(),placed=new Map(),objects=[],fines=[],seen=new Set()
  const plan=sections.length?[...pieces,...planSections(input).pieces]:pieces
  const cliff=input.cliff?{seed,rock,id:'cliff',...input.cliff,lod}:null
  const release=cliff?.detach
  const wall=release?outcrop(cliff):null
  const detached=release?{id:cliff.id+'/slab',...release,kind:'slab',rock:cliff.rock}:null
  const sectionTerrains=new Map()
  const sectionLinings=[]
  for(const section of sections) {
    if(section.lining)sectionLinings.push({...section.lining,id:section.id+'/lining',rock:section.lining.rock??section.rock??rock})
    if(section.terrain)sectionTerrains.set(section.id,section.terrain)
  }
  const localTerrain=id=>id.includes('/')?sectionTerrains.get(id.slice(0,id.lastIndexOf('/')))??terrain:terrain
  const required=new Set(plan.flatMap(p=>p.restOn??[]))
  function add(raw,info,spec) {
    const material=spec.rock??rock
    const key=[Math.floor((spec.x??0)/cellSize),Math.floor((spec.z??0)/cellSize),material].join(',')
    // A uniform pigment matches loose debris to its parent formation.
    if(spec.pigment&&!raw.pigment)raw.pigment=Float32Array.from(raw.positions,(_,k)=>spec.pigment[k%3])
    const part={...finish(raw,material,info.tint),id:info.id}
    if(input.occlusion) {
      part.age=spec.kind==='pebble'||spec.kind==='chip'?0:Math.min(1,Math.max(0,spec.age??.86))
      part.fresh=raw.fresh??raw.detached?.wallSeam
    }
    placed.set(info.id,part)
    objects.push({...info,material,cell:key})
    if(!groups.has(key)) groups.set(key,[])
    groups.get(key).push(part)
  }
  // Formations stand in bedrock by default. Concretions and tufa lie loose, and the
  // contact solver seats them like any other stone.
  for(const spec of input.formations??[]) {
    const {id,x=0,z=0,yaw=0,embed=0}=spec
    if(typeof id!=='string'||!id||seen.has(id))throw Error('Missing or duplicate formation id '+id)
    if(![x,z,yaw,embed,spec.tilt??0,spec.roll??0].every(Number.isFinite))throw RangeError('Invalid transform for '+id)
    seen.add(id)
    const raw=formation({...spec,seed:spec.seed??seed,lod:tiers[Math.max(tiers.indexOf(lod),tiers.indexOf(spec.detailCap))]})
    const p=raw.positions
    let info
    if(spec.loose??(raw.kind==='concretion'||raw.kind==='tufa'))info=settle(raw,{...spec,kind:'formation'},terrain,(spec.restOn??[]).map(k=>{
      if(!placed.has(k))throw Error('Missing earlier support '+k)
      return placed.get(k)
    }))
    else {
      const c=Math.cos(yaw),s=Math.sin(yaw),y=heightAt(terrain,x,z)-embed
      if(!Number.isFinite(y))throw RangeError('No terrain below '+id)
      for(let j=0;j<p.length;j+=3) {
        const a=p[j],b=p[j+2]
        p[j]=x+c*a-s*b;p[j+1]+=y;p[j+2]=z+s*a+c*b
      }
      info=fixedSurface(raw,{...spec,id},terrain)
    }
    // Report the peak in world coordinates after placement and rotation.
    let highest=0
    for(let k=3;k<p.length;k+=3)if(p[k+1]>p[highest+1])highest=k
    info.peak=[p[highest],p[highest+1],p[highest+2]]
    // One convex prism per column, tower, blade or arch band keeps passages open.
    const colliders=(raw.collisionBands??raw.parts).map(part=>{
      const points=[];let bottom=Infinity,top=-Infinity
      for(let j=part.vertex;j<part.vertex+part.vertices;j++) {
        points.push([p[3*j],p[3*j+2]])
        bottom=Math.min(bottom,p[3*j+1]);top=Math.max(top,p[3*j+1])
      }
      return {footprint:hull(points),bottom,top}
    })
    add(raw,{...info,audit:raw.audit,colliders},{...spec,rock:raw.rock})
  }
  // Whatever rests on an excluded support leaves with it.
  const cleared=new Set()
  for(const spec of detached?[detached,...plan]:plan) {
    const {id,size=[1,.6,.8],x=0,z=0,restOn=[]}=spec
    if(typeof id!=='string'||!id||seen.has(id)) throw Error('Missing or duplicate stone id '+id)
    if(![x,z,spec.tilt??0,spec.roll??0,spec.yaw??0,spec.embed??0].every(Number.isFinite)) throw RangeError('Invalid transform for '+id)
    seen.add(id)
    if(size.length!==3||!size.every(d=>Number.isFinite(d)&&d>0)) throw RangeError('Invalid size for '+id)
    const material=spec.rock??rock
    const split=spec===detached?wall.detached:null
    const span=split?split.bounds.max.map((v,k)=>v-split.bounds.min[k]):size
    if(restOn.some(k=>cleared.has(k))||excluded(x,z,.51*Math.hypot(...span),exclude)) {
      cleared.add(id)
      continue
    }
    if(Math.max(...size)<metresPerPixel&&!restOn.length&&!required.has(id)) {
      fines.push({id,x,z,material,diameter:size[0],area:Math.PI*size[0]*size[2]/4,color:lithologies[material].color})
      continue
    }
    const parents=restOn.map(k=>{
      if(!placed.has(k)) throw Error('Missing earlier support '+k)
      return placed.get(k)
    })
    // Explicit caps let background gravel use a lighter mesh than the wall.
    const detail=tiers[Math.max(tiers.indexOf(lod),tiers.indexOf(spec.detailCap))]
    let raw
    if(split) {
      // Recenter only the positions used for placement. Keep an exact
      // untransformed copy of the stone, including every fracture vertex.
      const positions=split.positions.slice()
      const center=split.bounds.min.map((v,k)=>v+.5*span[k])
      for(let j=0;j<positions.length;j++)positions[j]-=center[j%3]
      raw={positions,indices:split.indices,rockPositions:split.positions,fresh:split.seam}
    }else raw=piece({...spec,rock:material,seed:spec.seed??seed,lod:detail})
    // Keep bedding anchored to the point of origin before the fragment
    // is moved, tilted, transported or stood upright.
    if(!split&&spec.source!==undefined) {
      if(!Array.isArray(spec.source)||spec.source.length!==3||!spec.source.every(Number.isFinite))throw RangeError('Invalid source for '+id)
      const [x0,y0,z0]=spec.source
      const p=raw.positions,q=raw.rockPositions=new Float32Array(p.length)
      const standing=spec.kind==='menhir'
      for(let j=0;j<p.length;j+=3) {
        q[j]=x0+(standing?p[j+1]:p[j])
        q[j+1]=y0+(standing?-p[j]:p[j+1])
        q[j+2]=z0+p[j+2]
      }
    }
    const info=settle(raw,spec,localTerrain(id),parents)
    if(split)info.audit=split.audit
    info.tint=split?1:(.86+.28*stream(seed,id,'patina')())*(spec.kind==='pebble'?.74:1)
    add(raw,info,spec)
  }
  for(const spec of [...(input.linings??[]),...sectionLinings]) {
    if(typeof spec.id!=='string'||!spec.id||seen.has(spec.id)) throw Error('Invalid lining id')
    seen.add(spec.id)
    const raw=lining({seed,...spec})
    add(raw,fixedSurface(raw,spec,localTerrain(spec.id)),spec)
  }
  if(cliff) {
    const spec=cliff
    if(seen.has(spec.id)) throw Error('Duplicate cliff id')
    const raw=wall??outcrop(spec)
    const info=fixedSurface(raw,spec,terrain)
    add(raw,{...info,audit:raw.audit,cellSize:raw.cellSize,peak:raw.peak},spec)
  }
  const cells=Array.from(groups,([key,parts])=>({key,material:parts[0].material,...batch(parts)}))
  let bytes=0,triangles=0
  for(const c of cells) {
    if(input.joints&&['sandstone','gohrisch','limestone'].includes(c.material)) {
      const s=cliff?.seed??seed
      const traces=c.material==='gohrisch'?elbeTraces:jointTraces
      c.joints=traces(c.rockPositions??c.positions,Number.isFinite(s)?Math.trunc(s):42,cliff?.form)
      bytes+=c.joints.byteLength
    }
    if(input.occlusion) {
      c.visibility=bakeOcclusion(c,input.occlusion)
      c.exposure=new Uint8Array(c.visibility.length)
      const parts=groups.get(c.key)
      for(const [j,range] of c.ranges.entries()) {
        const end=range.vertex+range.vertices
        c.exposure.fill(Math.round(255*parts[j].age),range.vertex,end)
        if(parts[j].fresh)for(const vertex of parts[j].fresh)c.exposure[range.vertex+vertex]=0
        if(input.cliff?.cut&&range.id===(input.cliff.id??'cliff')) {
          for(let k=range.vertex;k<end;k++)if(Math.abs(c.positions[3*k+2])<1e-6)c.exposure[k]=0
        }
      }
      bytes+=c.visibility.byteLength+c.exposure.byteLength
    }
    if(input.water) {
      c.waterDistance=waterDistance(c.positions,input.water)
      bytes+=c.waterDistance.byteLength
    }
    triangles+=c.indices.length/3
    bytes+=c.indices.byteLength+c.positions.byteLength+c.normals.byteLength+c.colors.byteLength+(c.rockPositions?.byteLength??0)
  }
  return {revision,lod,cells,objects,fines,metrics:{bytes,triangles,drawCalls:cells.length}}
}

export class Corridor {
  plans=new Map()
  batches=new Map()
  signatures=new Map()
  update(input) {
    const revision=input?.revision===undefined?0:input.revision
    if(!Number.isSafeInteger(revision))throw RangeError('revision must be a safe integer')
    const plans=new Map(this.plans)
    const {changed,removed}=planSections(input,plans)
    const affected=new Set(changed)
    const staged=new Map(),signatures=new Map()
    // Include a one-cell interpolation halo. A height change on the other
    // side of the site must not invalidate an unrelated section.
    for(const section of input.sections??[]) {
      const {id}=section,terrain=section.terrain??input.terrain
      const signature=JSON.stringify([input.lod,input.cellSize,input.metresPerPixel,input.occlusion,input.joints,input.water,localSamples(section,terrain)])
      signatures.set(id,signature)
      if(!affected.has(id)&&this.signatures.get(id)===signature) {
        const previous=this.batches.get(id)
        if(previous.revision!==revision)staged.set(id,{...previous,revision})
        continue
      }
      if(!affected.has(id))changed.push(id)
      const linings=section.lining?[{...section.lining,id:id+'/lining',rock:section.lining.rock??section.rock??input.rock}]:[]
      staged.set(id,compile({...input,terrain,sections:[],pieces:plans.get(id).pieces,formations:[],cliff:null,linings}))
    }
    // Publish only after every replacement compiled successfully.
    this.plans=plans
    this.signatures=signatures
    for(const id of removed)this.batches.delete(id)
    for(const [id,batch] of staged)this.batches.set(id,batch)
    return {changed,removed,batches:this.batches}
  }
}

const versions=new WeakMap()
let version=0
function patchVersion({positions,indices}) {
  return [positions,indices].map(a=>{
    if(!versions.has(a))versions.set(a,++version)
    return versions.get(a)
  })
}

function localSamples(section,grid) {
  if(!grid)return null
  // Patches are replaced as a whole. New arrays signal a terrain edit.
  if(isPatch(grid))return patchVersion(grid)
  const {origin,step,rows}=grid
  const points=[...(section.area??section.line)]
  for(const s of section.lining?.stations??[]) points.push([s.toe[0],s.toe[2]],[s.crest[0],s.crest[2]])
  const extent=(section.width??1)+(section.diameter?.[1]??.62)+(section.lining?.depth??.24)
  const [[x0,x1],[z0,z1]]=[0,1].map(k=>{
    const values=points.map(p=>p[k])
    const end=(k===0?rows[0].length:rows.length)-1
    const bound=v=>Math.max(0,Math.min(end,v))
    return [bound(Math.floor((Math.min(...values)-extent-origin[k])/step[k])),
      bound(Math.ceil((Math.max(...values)+extent-origin[k])/step[k]))]
  })
  return [origin,step,x0,z0,rows.slice(z0,z1+1).map(row=>row.slice(x0,x1+1))]
}
export {soilProfile} from './soil.js'
export {growthSites} from './growth-sites.js'
export {fractureData} from './fracture-data.js'
export {cliffLine} from './cliff-line.js'
