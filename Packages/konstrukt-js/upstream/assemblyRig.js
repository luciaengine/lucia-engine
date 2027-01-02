import { BufferAttribute, DynamicDrawUsage, Sphere } from 'three'
import { assemblyOrder } from './assemblyOrder.js'
import { markRigDynamic } from './rigGroup.js'

function checkProgress(value) {
  if(!Number.isFinite(value)||value<0||value>1)
    throw new RangeError('Assembly progress must be between 0 and 1.')
}

// The compilers append whole members to a material batch. Check the original
// partition before reordering any triangles. A shared vertex would bend a
// neighbouring member when we move one end of the joint.
function batchesFor({group,plan},steps) {
  const batches=new Map()
  for(const mesh of group.children) {
    const g=mesh.geometry
    if(!mesh.isMesh||(mesh.isInstancedMesh&&plan.kind!=='wireRun')||!mesh.material?.isMaterial||
      !g?.attributes.position||g.attributes.position.itemSize!==3||batches.has(mesh.name))
      throw new TypeError('Expected the original structure batches.')
    batches.set(mesh.name,{mesh,ranges:[],end:0,lastVertex:-1})
  }
  function add(batch,step,start,count) {
    if(!batch||!Number.isInteger(start)||!Number.isInteger(count)||count<=0||start*3!==batch.end)
      throw new TypeError('Invalid assembly triangle range.')
    const {geometry:g}=batch.mesh
    const index=g.index?.array, n=g.attributes.position.count
    const from=start*3, to=from+count*3
    if(to>(index?.length??n))throw new TypeError('Assembly range exceeds its batch.')
    let lo=from,hi=to-1
    if(index) {
      lo=n;hi=-1
      for(let i=from;i<to;i++){
        lo=Math.min(lo,index[i])
        hi=Math.max(hi,index[i])
      }
      if(lo<=batch.lastVertex||hi>=n)throw new TypeError('Invalid or overlapping assembly vertex ranges.')
    }
    batch.lastVertex=hi
    batch.end=to
    batch.ranges.push({step,from,to,lo,hi,offset:0})
  }
  if(plan.kind==='hedge'&&plan.parts.length===1) {
    // The hedge is one continuous crown. Its two foliage batches share the
    // same planting motion, including the individual leaves rooted on it.
    for(const batch of batches.values()){
      const g=batch.mesh.geometry
      add(batch,steps[0],0,(g.index?.count??g.attributes.position.count)/3)
    }
  } else {
    for(const [i,p] of plan.parts.entries()){
      // Single stone meshes carry a kind-specific name, e.g. wall-stone.
      const batch=batches.get(p.material)??(batches.size===1&&p.material==='stone'?batches.values().next().value:null)
      if(batch?.mesh.isInstancedMesh){
        if(p.instanceIndex!==batch.end++)throw new TypeError('Invalid assembly instance order.')
        batch.ranges.push({step:steps[i],index:p.instanceIndex})
        continue
      }
      add(batch,steps[i],p.triangleStart,p.triangleCount)
      if(p.cutCount)add(batches.get('endgrain'),steps[i],p.cutStart,p.cutCount)
    }
  }
  for(const {mesh,end} of batches.values()){
    const g=mesh.geometry
    if(end!==(mesh.isInstancedMesh?mesh.count:(g.index?.count??g.attributes.position.count)))
      throw new TypeError('Incomplete assembly triangle ranges for '+mesh.name+'.')
  }
  return batches
}

// A run's fittings share one geometry. Reveal a sorted prefix of transforms
// and restore the caller's instance indices at the last frame.
function instances({mesh,ranges},up) {
  const copy=mesh.clone(false), matrices=copy.instanceMatrix
  const rest=matrices.array.slice()
  matrices.setUsage(DynamicDrawUsage)
  ranges.sort((a,b)=>a.step.start-b.step.start)
  function set(t) {
    let count=0
    if(t===1){matrices.array.set(rest);count=ranges.length}
    else for(const {step:{start,duration,lift},index} of ranges){
      if(t<=start)break
      const shift=t>=start+duration?0:lift*(1-(t-start)/duration)**2
      const i=16*count++
      for(let j=0;j<16;j++)matrices.array[i+j]=rest[index*16+j]
      matrices.array[i+12]+=up.x*shift
      matrices.array[i+13]+=up.y*shift
      matrices.array[i+14]+=up.z*shift
    }
    copy.count=count
    copy.boundingBox=null
    if(copy.boundingSphere)copy.computeBoundingSphere() // refills the same sphere
    matrices.needsUpdate=true
  }
  return {copy,set}
}

function layer({mesh,ranges},up) {
  if(mesh.isInstancedMesh)return instances({mesh,ranges},up)
  const copy=mesh.clone(false)
  const source=mesh.geometry, rest=up?source.attributes.position.array.slice():source.attributes.position.array
  const g=copy.geometry=source.clone()
  const position=g.attributes.position
  position.setUsage(DynamicDrawUsage)
  const index=source.index?.array
  if(!index){
    const Index=position.count>=65535?Uint32Array:Uint16Array
    g.setIndex(new BufferAttribute(new Index(position.count),1))
  }
  // Sorting only the index lets drawRange reveal a prefix of whole members.
  // The original vertex slots keep every UV, colour and hard normal intact.
  let end=0,low=0,high=0
  ranges.sort((a,b)=>a.step.start-b.step.start)
  for(const r of ranges) {
    end+=r.to-r.from
    r.end=end
    low=Math.min(low,r.step.lift)
    high=Math.max(high,r.step.lift)
  }
  if(!g.boundingBox)g.computeBoundingBox()
  const {min,max}=g.boundingBox
  const bottom=min.clone(), top=max.clone()
  let finished
  // Restore source draw order at the endpoint too. Coplanar seams can
  // otherwise change a few pixels when swapping back to the static mesh.
  function order(complete){
    if(finished===complete)return
    finished=complete
    const dst=g.index.array
    if(complete){
      if(index)dst.set(index)
      else for(let i=0;i<dst.length;i++)dst[i]=i
    }else for(const r of ranges){
      const start=r.end-(r.to-r.from)
      if(index)dst.set(index.subarray(r.from,r.to),start)
      else for(let j=r.from;j<r.to;j++)dst[start+j-r.from]=j
    }
    g.index.needsUpdate=true
    min.copy(bottom);max.copy(top)
    if(!complete)for(const axis of ['x','y','z']){
      const n=up?up[axis]:Number(axis==='y')
      min[axis]+=Math.min(low*n,high*n);max[axis]+=Math.max(low*n,high*n)
    }
    g.boundingSphere=g.boundingBox.getBoundingSphere(g.boundingSphere??new Sphere())
  }

  function set(t) {
    order(t===1)
    let count=0, min=position.count, max=-1
    for(const r of ranges) {
      const {start,duration,lift}=r.step
      if(t>start)count=r.end
      const offset=t<=start||t>=start+duration?0:lift*(1-(t-start)/duration)**2
      if(offset===r.offset)continue
      r.offset=offset
      if(up)for(let j=r.lo*3;j<=r.hi*3;j+=3){
        position.array[j]=rest[j]+up.x*offset
        position.array[j+1]=rest[j+1]+up.y*offset
        position.array[j+2]=rest[j+2]+up.z*offset
      }
      else for(let j=r.lo*3+1;j<=r.hi*3+1;j+=3)position.array[j]=rest[j]+offset
      min=Math.min(min,r.lo)
      max=Math.max(max,r.hi)
    }
    g.setDrawRange(0,count)
    if(max<0)return
    // A host can seek several times before rendering. Keep any earlier dirty
    // span pending until Three.js uploads the buffer.
    const pending=position.updateRanges[0]
    if(pending){
      min=Math.min(min,pending.start/3)
      max=Math.max(max,(pending.start+pending.count)/3-1)
      position.clearUpdateRanges()
    }
    position.addUpdateRange(min*3,(max-min+1)*3)
    position.needsUpdate=true
  }
  return {copy,set}
}

/** An independent, reversible view of a build. The host owns the clock and
 * the scene. The source continues to own materials and the finished plan. */
export function createAssemblyRig(model,options={}) {
  if(!model?.group?.isGroup||!model.group.children.length||!model.bounds?.isBox3||
    !Array.isArray(model.plan?.parts)||!model.plan.parts.length||!Array.isArray(model.plan.anchors))
    throw new TypeError('Use a structure returned by buildStructure.')
  if(!options||typeof options!=='object'||Array.isArray(options)||
    (options.lift!==undefined&&!Number.isFinite(options.lift))||
    (options.timing!==undefined&&typeof options.timing!=='function'))
    throw new TypeError('Expected assembly options with finite lift and an optional timing function.')
  const initial=options.progress===undefined?0:options.progress
  checkProgress(initial)
  const steps=assemblyOrder(model,options)
  const batches=batchesFor(model,steps)
  const group=model.group.clone(false)
  const layers=Array.from(batches.values(),b=>layer(b,model.plan.kind==='wireRun'?model.plan.up:null))
  for(const {copy} of layers)group.add(copy)
  markRigDynamic(group)
  const ends=steps.map(s=>s.start+s.duration).sort((a,b)=>a-b)
  let progress,placed=0,disposed=false
  function setProgress(value) {
    if(disposed)throw new Error('The assembly rig has been disposed.')
    checkProgress(value)
    if(value===progress)return
    for(const l of layers)l.set(value)
    while(placed<ends.length&&ends[placed]<=value)placed++
    while(placed>0&&ends[placed-1]>value)placed--
    progress=value
  }
  function dispose() {
    if(disposed)return
    disposed=true
    group.removeFromParent()
    for(const {copy} of layers)if(copy.isInstancedMesh)copy.dispose();else copy.geometry.dispose()
  }
  setProgress(initial)
  return {group,steps,total:steps.length,get progress(){return progress},get placed(){return placed},setProgress,dispose}
}
