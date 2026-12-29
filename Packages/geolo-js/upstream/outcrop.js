import { stream } from './geology.js';
import {makeBanks} from './banks.js'
import {facePriority,gohrischField,weatherLattice} from './gohrisch.js'
import {weatherEdges} from './weather-edges.js'
import {reduceWall} from './reduction.js'
import {decimate} from './decimate.js'
import {breakField,fracturePartition} from './detach.js'
import {
  auditMesh,
  clamp,
  collapseSlivers,
  createRockNoise,
  marchingTetrahedra,
  polygonSdf,
  smin,
  smax,
  taubinSmooth
} from './landscaping-field.js';

const smoothstep = (a, b, value) => {
  const t = clamp((value - a) / Math.max(1e-8, b - a), 0, 1);
  return t * t * (3 - 2 * t);
};

const OUTLINE = [
  [-6.0, -1.62], [-5.65, -1.96], [-4.72, -2.03], [-3.42, -1.88],
  [-2.18, -2.01], [-0.78, -1.83], [0.66, -2.02], [2.08, -1.88],
  [3.4, -1.97], [4.78, -1.79], [5.68, -1.91], [6.02, -1.46],
  [5.88, -0.82], [6.0, -0.12], [5.56, 0.52], [4.82, 0.91],
  [3.78, 0.78], [2.52, 1.02], [1.36, 0.78], [0.18, 1.16],
  [-1.18, 0.83], [-2.48, 1.04], [-3.82, 0.75], [-5.04, 0.91],
  [-5.75, 0.47], [-6.0, 0.12]
].map(([x, z]) => ({ x, z }));

const LODS = {
  near: { cell: 0.096, targetTriangles: 0, smoothIterations: 1 },
  mid: { cell: 0.144, targetTriangles: 63000, smoothIterations: 1 },
  far: { cell: 0.224, targetTriangles: 0, smoothIterations: 1 }
};

// Woolsack weathering rounds joint intersections first. Keep broad
// nearly planar faces on the individual corestones and join their roots
// in the less exposed interior. Each stack has its own joint heights.
function createOutcropField(rock,seed,cut,noise,formation) {
  if(rock==='gohrisch')return gohrischField(seed,noise,formation)
  // Weathering works on the uncut body and saws the section afterwards.
  if(rock==='sandstone')return makeBanks(rock,seed,noise,false,formation)
  if(rock!=='granite')return makeBanks(rock,seed,noise,cut,formation)
  const form=stream(seed,'granite','corestones'),fracture=stream(seed,'granite','joints')
  const stacks=[
    [-5.03,1.21,[-.62,.76,1.43]],
    [-2.69,1.52,[-.62,1.04,2.54,3.31]],
    [-.12,1.41,[-.62,1.82,2.69]],
    [2.24,1.57,[-.62,.91,2.85,3.95]],
    [4.98,1.17,[-.62,1.61,2.29]]
  ]
  const blocks=[]
  for(const [x,span,beds] of stacks) {
    const edges=beds.map((y,j)=>j?y+(fracture()-.5)*.49:y)
    const lean=(fracture()-.5)*.21,bank=(form()-.5)*.66
    for(let i=1;i<edges.length;i++){
      const lo=edges[i-1],hi=edges[i],angle=(fracture()-.5)*.52
      const crown=i===edges.length-1
      blocks.push({
        x:x+lean*lo+(form()-.5)*.48,z:-.46+bank+(form()-.5)*.59-(crown?.17:0),
        c:Math.cos(angle),s:Math.sin(angle),y:(lo+hi)*.5,
        rx:span+form()*.24-(crown?.27:.07),rz:1.68+form()*.3-(crown?.29:0),
        ry:(hi-lo)*.5+.091,pitch:-.137+(fracture()-.5)*.166,roll:(fracture()-.5)*.18,
        radius:.49+form()*.6
      })
    }
  }
  return {
    column(x,z) {
      const relief=noise.fbm2(x*.74,z*.81,3),near=[]
      for(const b of blocks) {
        const u=(x-b.x)*b.c+(z-b.z)*b.s,v=(z-b.z)*b.c-(x-b.x)*b.s
        // A diagonal cross joint truncates one shoulder. The inner part
        // of a block stays massive while its exposed corners round off.
        const side=Math.abs(u)-b.rx,front=Math.abs(v)-b.rz
        const plane=.82*u*Math.sign(b.s||1)+.57*v-b.rx*.94-b.rz*.16
        const flank=smax(smax(side,front,b.radius),plane,.19)
        if(flank>.73)continue
        near.push({flank:flank+relief*.19,center:b.y+b.pitch*u+b.roll*v+relief*.078,
          half:b.ry,radius:Math.min(b.ry*1.07,b.radius*(.83+.14*relief))})
      }
      return {footprint:polygonSdf(OUTLINE,x,z)+.24*relief,near}
    },
    sample(x,y,z,column) {
      let d=Math.max(column.footprint,y-.43)
      for(const b of column.near) {
        const vertical=Math.abs(y-b.center)-b.half
        d=smin(d,smax(b.flank,vertical,b.radius),.069)
      }
      d=smax(d,-.52-y,.054)
      if(Math.abs(d)<.62) {
        const broad=noise.fbm3(x*.85,y*.88,z*.82,3)
        const fine=noise.fbm3(x*3.18,y*3.46,z*3.14,2)
        // Crowns and joint margins lose more material than the base.
        const exposed=smoothstep(-.4,.74,y)
        d+=(.194*broad+.071*fine+.028)*(1-smoothstep(.35,.62,Math.abs(d)))*exposed
      }
      return cut?Math.max(d,-z):d
    }
  }
}

function makeGrid(cell, cut, form, rock) {
  const min = form==='alcove'?[-2.76,-.85,-2.24]:rock==='gohrisch'?[-3.89,-.85,-1.93]:
    form==='shelf'?[-3.9,-.85,-1.23]:form==='pillar'?[-2.15,-.85,-1.51]:[-7.3,-1.02,-2.94]
  const max = form==='alcove'?[2.76,5.02,2.43]:rock==='gohrisch'?[3.89,3.04,2.31]:
    form==='shelf'?[3.9,2.78,1.91]:form==='pillar'?[2.15,5.08,2.24]:[7.3,5.08,2.54]
  const nx = Math.ceil((max[0] - min[0]) / cell) + 3;
  const ny = Math.ceil((max[1] - min[1]) / cell) + 3;
  const nz = cut ? Math.ceil(max[2] / cell) + 3 : Math.ceil((max[2] - min[2]) / cell) + 3;
  const originX = min[0] - cell;
  const originY = min[1] - cell;
  const originZ = cut ? -1.5 * cell : min[2] - cell;
  return { nx, ny, nz, originX, originY, originZ, cell };
}

// Narrow fractures can isolate a few samples at the crest. Only the connected
// bedrock remains in the wall. Fallen pieces are planned independently.
function bedrock(indices,count) {
  const parent=new Int32Array(count)
  for(let k=0;k<count;k++)parent[k]=k
  const size=new Int32Array(count).fill(1)
  function root(i){
    while(i!==parent[i]){parent[i]=parent[parent[i]];i=parent[i]}
    return i
  }
  function join(a,b) {
    a=root(a);b=root(b)
    if(a===b)return
    if(size[b]>size[a])[a,b]=[b,a]
    parent[b]=a;size[a]+=size[b]
  }
  for(let f=0;f<indices.length;f+=3) {
    join(indices[f],indices[f+1]);join(indices[f],indices[f+2])
  }
  let main=0
  for(let i=1;i<count;i++)if(size[i]>size[main])main=i
  if(size[main]===count)return indices
  for(let k=0;k<count;k++)parent[k]=root(k)
  const active=[]
  for(let k=0;k<indices.length;k+=3)if(parent[indices[k]]===main)active.push(indices[k],indices[k+1],indices[k+2])
  return active
}

function extract(field, grid, smoothIterations,peak,cut,release,weathered) {
  const { nx, ny, nz, originX, originY, originZ, cell } = grid;
  const values = new Float32Array(nx * ny * nz);
  const partition=release?fracturePartition(new Float32Array(values.length)):null
  const columns = new Array(nx * nz);
  for (let z = 0; z < nz; z += 1) {
    for (let x = 0; x < nx; x += 1) {
      columns[x + nx * z] = field.column(originX + x * cell, originZ + z * cell);
    }
  }
  let index = 0;
  for (let z = 0; z < nz; z += 1) {
    const worldZ = originZ + z * cell;
    for (let y = 0; y < ny; y += 1) {
      const worldY = originY + y * cell;
      for (let x = 0; x < nx; x += 1) {
        const worldX=originX + x * cell
        if(partition)partition.field[index]=release(worldX,worldY,worldZ)
        values[index++] = field.sample(
          worldX,
          worldY,
          worldZ,
          columns[x + nx * z]
        );
      }
    }
  }

  if(field.rounded||weathered)weatherLattice(values,grid,cut,!field.rounded)
  const raw = marchingTetrahedra({ ...grid, values, partition });
  raw.indices=bedrock(raw.indices,raw.positions.length/3)
  if(partition&&!partition.loose.length)throw RangeError('Fracture misses the sampled rock')
  // A section can intersect several fingers of the same slab. Keep all
  // exposed islands on the section so the refitted cut has no missing area.
  const loose=partition?(cut?partition.loose:bedrock(partition.loose,raw.positions.length/3)):null
  const surfaces=loose?raw.indices.concat(loose):raw.indices
  const smoothed = field.rounded&&!cut?taubinSmooth(raw.positions,surfaces,1,.43,-.241):
    taubinSmooth(raw.positions,surfaces,smoothIterations);
  const cleanedIndices = collapseSlivers(smoothed, raw.indices);
  const initial = { positions: smoothed, indices: cleanedIndices };
  let chosen = initial;
  let initialAudit = auditMesh(chosen.positions, chosen.indices);

  if (initialAudit.boundaryEdges !== 0 || initialAudit.windingConflicts !== 0
    || initialAudit.degenerateTriangles !== 0 || initialAudit.signedVolume <= 0) {
    const unsmoothed = { positions: raw.positions, indices: collapseSlivers(raw.positions, raw.indices) };
    const unsmoothedAudit = auditMesh(unsmoothed.positions, unsmoothed.indices);
    if (unsmoothedAudit.boundaryEdges === 0 && unsmoothedAudit.windingConflicts === 0
      && unsmoothedAudit.degenerateTriangles === 0 && unsmoothedAudit.signedVolume > 0) {
      chosen = unsmoothed;
      initialAudit = unsmoothedAudit;
    }
  }

  const used = new Int32Array(chosen.positions.length / 3).fill(-1);
  const compact = [];
  const compactIndices = new Uint32Array(chosen.indices.length);
  let next = 0;
  for (let i = 0; i < chosen.indices.length; i += 1) {
    const old = chosen.indices[i];
    if (used[old] === -1) {
      used[old] = next++;
      compact.push(chosen.positions[old * 3], chosen.positions[old * 3 + 1], chosen.positions[old * 3 + 2]);
    }
    compactIndices[i] = used[old];
  }
  const positions = Float32Array.from(compact);
  if(field.dress&&!loose)field.dress(positions)
  registerCrest(positions,peak,cut,field.rounded)
  let detached
  if(loose) {
    const remap=new Map(),vertices=[],seam=[],wallSeam=[]
    const indices=Uint32Array.from(collapseSlivers(chosen.positions,loose),old=>{
      if(remap.has(old))return remap.get(old)
      const id=remap.size,wall=used[old]
      remap.set(old,id)
      if(wall>=0){seam.push(id);wallSeam.push(wall)}
      const e=wall>=0?positions:chosen.positions,j=3*(wall>=0?wall:old)
      vertices.push(e[j],e[j+1],e[j+2])
      return id
    })
    if(!seam.length||seam.length===remap.size)throw RangeError('Fracture must intersect an exposed face')
    const p=Float32Array.from(vertices)
    detached={positions:p,indices,seam:Uint32Array.from(seam),wallSeam:Uint32Array.from(wallSeam),bounds:boundsOf(p)}
  }
  return {
    positions,
    indices: compactIndices,
    ...(detached?{detached}:{}),
    reductionAccepted:false,
    initialTriangles: initialAudit.triangles
  };
}

function boundsOf(positions) {
  const min = [Infinity, Infinity, Infinity];
  const max = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < positions.length; i += 3) {
    for (let axis = 0; axis < 3; axis += 1) {
      min[axis] = Math.min(min[axis], positions[i + axis]);
      max[axis] = Math.max(max[axis], positions[i + axis]);
    }
  }
  return { min, max };
}

// The crest is a property of the geological plan. Search the same vertical
// columns at every tier, then register the closest crown vertex to the peak.
// Most columns require just one evaluation after a high summit has been found.
function summit(field,cut) {
  let peak=[0,1.1,0]
  for(let ix=0;ix<=52;ix++)for(let iz=0;iz<=19;iz++){
    const x=-7.3+ix*.28,z=-2.94+iz*.28
    if(cut&&z<.12)continue
    const column=field.column(x,z)
    if(column.footprint>1.3) continue
    let high=5.1
    for(let y=4.96;y>peak[1]-.14;y-=.14){
      if(field.sample(x,y,z,column)>0){high=y;continue}
      let low=y
      for(let j=0;j<12;j++){
        const m=(low+high)*.5
        if(field.sample(x,m,z,column)>0)high=m
        else low=m
      }
      if(low>peak[1])peak=[x,low,z]
      break
    }
  }
  return peak
}

function registerCrest(p,[x,y,z],cut,rounded=false) {
  let k=0,best=Infinity,top=-Infinity
  for(let i=0;i<p.length;i+=3) {
    const d=(p[i]-x)**2+(p[i+1]-y)**2+(p[i+2]-z)**2
    // At a section an actual high point can sit between the cut and
    // the first survey column. Anchor that extremum to the plan, so
    // moving the summit never folds a strip of vertices into one plane.
    const higher=rounded&&cut
      ? p[i+1]>top||(p[i+1]===top&&d<best)
      : d<best&&(!cut||p[i+2]>.025)
    if(higher){k=i;best=d}
    top=Math.max(top,p[i+1])
  }
  const X=p[k],Y=p[k+1],Z=p[k+2]
  const radius=Math.max(.56,Math.sqrt(best)*3.5)
  // Preserve the base and cut. A smooth falloff avoids moving distant
  // fractures. A monotone vertical compression bounds rival local maxima.
  const correction=top-Y
  for(let i=0;i<p.length;i+=3){
    const t=Math.hypot(p[i]-X,p[i+1]-Y,p[i+2]-Z)
    const w=1-smoothstep(0,radius,t)
    const cap=smoothstep(top-Math.max(.8,correction*4,rounded?Math.abs(y-top)*3:0),top,p[i+1])
    p[i]+=(x-X)*w
    if(!cut||p[i+2]>.0001) {
      const falloff=rounded?clamp(p[i+2]/Math.max(Z,1e-8),0,1):smoothstep(0,Z,p[i+2])
      p[i+2]+=(z-Z)*w*(cut?falloff:1)
    }
    p[i+1]+=(y-top)*cap+(top-Y)*w
    if(p[i+1]>y&&i!==k)p[i+1]=y-.0001*(1-w)
  }
  p[k]=x;p[k+1]=y;p[k+2]=z
}

// Pin the outline of the exposed fracture. A vertex inside the patch
// has only shared faces, so its collapse is valid on the opposite side
// with the reverse winding. The whole rim remains at source coordinates.
function breakRim(mesh) {
  const {indices:i,detached:slab}=mesh
  const zone=new Uint8Array(mesh.positions.length/3)
  for(const id of slab.wallSeam)zone[id]=1
  const border=new Set()
  for(let k=0;k<i.length;k+=3) {
    const n=zone[i[k]]+zone[i[k+1]]+zone[i[k+2]]
    if(n===0||n===3)continue
    for(let j=k;j<k+3;j++)if(zone[i[j]])border.add(i[j])
  }
  return Uint32Array.from(border)
}

function refitPatch(slab,wall,target,cut,reach) {
  const {positions:p,indices:i,seam,wallSeam}=slab
  const mapped=new Int32Array(p.length/3).fill(-1)
  const used=new Map(),vertices=[],faces=[]
  const left=[],right=[]
  for(let k=0;k<seam.length;k++){
    const v=wall.remap[wallSeam[k]]
    if(v<0)return null
    if(!used.has(v)){
      const id=vertices.length/3
      used.set(v,id)
      left.push(id);right.push(v)
      vertices.push(wall.positions[3*v],wall.positions[3*v+1],wall.positions[3*v+2])
    }
    mapped[seam[k]]=used.get(v)
  }
  for(let j=0;j<mapped.length;j++)if(mapped[j]===-1){
    mapped[j]=vertices.length/3
    vertices.push(p[3*j],p[3*j+1],p[3*j+2])
  }
  for(let k=0;k<i.length;k+=3){
    const a=mapped[i[k]],b=mapped[i[k+1]],c=mapped[i[k+2]]
    if(a!==b&&a!==c&&b!==c)faces.push(a,b,c)
  }
  const locked=Uint32Array.from(left)
  const fall=decimate(Float32Array.from(vertices),Uint32Array.from(faces),target,{locked,sparse:true,cut})
  if(reach)weatherEdges(fall,reach,cut,boundsOf(fall.positions),Array.from(locked,v=>fall.remap[v]))
  const audit=auditMesh(fall.positions,fall.indices)
  if(audit.boundaryEdges||audit.windingConflicts||audit.degenerateTriangles||audit.signedVolume<=0)return null
  return {positions:fall.positions,indices:fall.indices,bounds:boundsOf(fall.positions),audit,
    seam:locked.map(v=>fall.remap[v]),wallSeam:Uint32Array.from(right)}
}

export function outcrop({ rock = 'sandstone', seed = 42, lod = 'near', cut = false, form='wall', targetTriangles,detach,reduction='quadric',profile='full' } = {}) {
  if(targetTriangles!==undefined&&(!Number.isSafeInteger(targetTriangles)||targetTriangles<0))throw RangeError('Invalid triangle target')
  if(reduction!=='quadric'&&reduction!=='midpoint')throw RangeError('Unknown reduction method')
  if(profile!=='full'&&profile!=='game')throw RangeError('Unknown outcrop profile')
  if (!['sandstone','gohrisch','granite','limestone'].includes(rock)) throw new RangeError(`Unsupported outcrop rock: ${rock}`);
  if (!Object.hasOwn(LODS, lod)) throw new RangeError(`Unsupported outcrop LOD: ${lod}`);
  const elbe=rock==='gohrisch'
  if(form!=='wall'&&!(elbe&&form==='alcove')&&!(rock==='sandstone'&&['shelf','pillar'].includes(form)))
    throw RangeError('Unsupported outcrop form for '+rock)
  const normalizedSeed = Number.isFinite(Number(seed)) ? Math.trunc(Number(seed)) : 42;
  const tier = LODS[lod];
  const game=profile==='game'
  // Reuse a single physical sampling lattice across game tiers. Only the
  // reduction budget changes when the camera moves.
  const cell=elbe?(game?.078:tier.cell*.595):(game?.158:tier.cell)*(form==='shelf'?.64:form==='pillar'?.75:1)
  const noise = createRockNoise(normalizedSeed * 977 + 13);
  const field = createOutcropField(rock, normalizedSeed, cut === true, noise,form);
  const isCut = cut === true;
  const peak=summit(field,isCut)
  const release=detach?breakField(detach,noise):null
  let mesh
  // Quantization can collapse an otherwise valid sliver. Audit the final
  // Float32 buffers and resample the same field on a shifted lattice if needed.
  for(const shift of [0,.071,-.19,.33]) {
    const grid=makeGrid(cell,isCut,form,rock)
    grid.originX+=shift*cell
    grid.originY-=shift*cell*.59
    mesh=extract(field,grid,isCut?0:tier.smoothIterations,peak,isCut,release,rock==='sandstone')
    // Both audits refer to their own final, compact Float32 vertex domain.
    // Keep metadata attached to each body even when one side is simplified.
    mesh.audit=auditMesh(mesh.positions,mesh.indices)
    const slab=mesh.detached
    if(slab)slab.audit=auditMesh(slab.positions,slab.indices)
    const valid=q=>!q.boundaryEdges&&!q.degenerateTriangles&&!q.windingConflicts&&q.signedVolume>0
    if(valid(mesh.audit)&&(!slab||valid(slab.audit)))break
    mesh=null
  }
  if(!mesh)throw new Error('Outcrop topology audit failed for '+rock+' seed '+normalizedSeed+' '+lod)
  const level=lod==='near'?0:lod==='mid'?1:2
  // A cut with a removable slab has two rims. Reserve room for both at
  // distance so their fixed vertices cannot crowd out the cliff outline.
  const limits=form==='alcove'?[8960,3584,1216]:elbe?[7040,2816,960]:
    form==='wall'?[12288,4608,isCut&&detach?2304:1536]:[6912,2688,896]
  targetTriangles??=game?limits[level]:isCut?0:tier.targetTriangles
  // Apply the budget after the common crest
  // and section are fixed. A failed candidate leaves the audited mesh intact.
  if(targetTriangles>0&&mesh.audit.triangles>targetTriangles) {
    const paired=game&&mesh.detached&&reduction==='quadric'
    const reduced=reduction==='quadric'?
      decimate(mesh.positions,mesh.indices,targetTriangles,{cut:isCut,sparse:game,locked:paired?breakRim(mesh):mesh.detached?.wallSeam,
        priority:elbe?facePriority(mesh.positions):null}):
      reduceWall(mesh.positions,mesh.indices,targetTriangles,{cut:isCut,locked:mesh.detached?.bounds})
    if(reduced.indices.length<mesh.indices.length) {
      const slab=mesh.detached
      // Large distant triangles lose more volume per move. Shorten the
      // reach so the outline does not shrink between tiers.
      const reach=elbe?cell:cell*[1,.9,isCut?0:.2][level]
      if(elbe&&!slab||rock==='sandstone'&&(!slab||reduced.remap))
        weatherEdges(reduced,reach,isCut,boundsOf(reduced.positions),slab?Array.from(slab.wallSeam,v=>reduced.remap[v]).filter(v=>v>=0):[])
      const audit=auditMesh(reduced.positions,reduced.indices)
      if(!audit.boundaryEdges&&!audit.degenerateTriangles&&!audit.windingConflicts&&audit.signedVolume>0) {
        let accept=true
        if(paired){
          const fitted=refitPatch(slab,reduced,[780,420,210][level],isCut,rock==='sandstone'?reach:0)
          if(fitted)mesh.detached=fitted
          else accept=false
        }else if(slab&&reduced.remap) {
          slab.wallSeam=slab.wallSeam.map(id=>{
            if(reduced.remap[id]<0)throw Error('Missing fracture vertex after reduction')
            return reduced.remap[id]
          })
        }else if(slab) {
          // Locked vertices keep their exact positions but compaction
          // changes the index domain. Refresh the pair correspondence.
          const paired=new Map(),p=reduced.positions
          const {min,max}=slab.bounds
          for(let k=0;k<p.length;k+=3) {
            if(p[k]<min[0]||p[k]>max[0]||p[k+1]<min[1]||p[k+1]>max[1]||p[k+2]<min[2]||p[k+2]>max[2])continue
            paired.set(p.subarray(k,k+3).join(','),k/3)
          }
          slab.wallSeam=slab.seam.map(id=>{
            const key=slab.positions.subarray(id*3,id*3+3).join(',')
            if(!paired.has(key))throw Error('Missing fracture vertex after reduction')
            return paired.get(key)
          })
        }
        if(accept)mesh={...mesh,positions:reduced.positions,indices:reduced.indices,audit,reductionAccepted:true}
      }
    }
  }
  return {
    ...mesh,
    peak:peak.map(Math.fround),
    rock,
    seed: normalizedSeed,
    lod,
    cut: isCut,
    form,profile,cellSize:cell,
    bounds: boundsOf(mesh.positions),
    triangles: mesh.indices.length / 3
  };
}
