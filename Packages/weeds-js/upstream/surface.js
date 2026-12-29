import {Vector3} from 'three'
import {cellSeed,finite,positive,unit} from './seed.js'

// One scratch record per generator. The visitor can fill it in place or
// return its own { height, normal }. Coordinates and normals are local.
export function surfaceReader(surfaceAt){
  if(surfaceAt==null)return null
  if(typeof surfaceAt!=='function')throw new TypeError('surfaceAt must be a function')
  const normal=new Vector3()
  const target={height:0,normal}
  const grade={height:0,sx:0,sz:0}
  return (x,z)=>{
    target.height=NaN
    target.normal=normal.set(NaN,NaN,NaN)
    const result=surfaceAt(x,z,target)??target
    const n=result.normal
    const ny=finite(n?.y??n?.[1],'surfaceAt normal.y')
    if(ny<=0)throw new RangeError('surfaceAt needs an upward normal')
    grade.height=finite(result.height,'surfaceAt height')
    const xNormal=finite(n?.x??n?.[0],'surfaceAt normal.x')
    const zNormal=finite(n?.z??n?.[2],'surfaceAt normal.z')
    grade.sx=finite(-xNormal/ny,'surfaceAt slope x')
    grade.sz=finite(-zNormal/ny,'surfaceAt slope z')
    return grade
  }
}

// Index local obstacle footprints once. The result can be spread directly
// into the options of a sown field. Very large discs stay in a fallback list
// instead of filling an unbounded number of cells.
export function createObstacleMask(discs,{clearance=0,reach=clearance,cellSize=1}={}){
  positive(cellSize,'cellSize')
  if(finite(clearance,'clearance')<0||finite(reach,'reach')<0)throw new RangeError('Margins must be nonnegative')
  const rows=new Map(),large=[]
  const cell=p=>Math.floor(p/cellSize)
  for(const {x,z,radius} of discs){
    finite(x,'obstacle.x');finite(z,'obstacle.z')
    if(finite(radius,'obstacle.radius')<0)throw new RangeError('Obstacle radius must be nonnegative')
    const r=radius+Math.max(clearance,reach)
    const disc={x,z,radius,core:(radius+clearance)**2,outer:r*r}
    const left=cell(x-r),right=cell(x+r),back=cell(z-r),front=cell(z+r)
    if(![left,right,back,front].every(Number.isSafeInteger)||(right-left+1)*(front-back+1)>512){
      large.push(disc)
      continue
    }
    for(let j=back;j<=front;j++){
      let row=rows.get(j)
      if(!row)rows.set(j,row=new Map())
      for(let i=left;i<=right;i++){
        let bucket=row.get(i)
        if(!bucket)row.set(i,bucket=[])
        bucket.push(disc)
      }
    }
  }
  function limit(list,x,z,taper){
    let scale=1
    for(let i=0;i<list.length;i++){
      const d=list[i],squared=(x-d.x)**2+(z-d.z)**2
      if(squared<d.core)return 0
      if(taper&&squared<d.outer)scale=Math.min(scale,(Math.sqrt(squared)-d.radius)/reach)
    }
    return scale
  }
  function sample(x,z,taper){
    const bucket=rows.get(cell(z))?.get(cell(x))
    const local=bucket?limit(bucket,x,z,taper):1
    return large.length&&local?Math.min(local,limit(large,x,z,taper)):local
  }
  return {densityAt:(x,z)=>sample(x,z,false),heightScaleAt:(x,z)=>sample(x,z,true)}
}

// Fixed placements keep their own harvest state. Copy the amounts so
// runtime edits never mutate the host's planting plan.
export function fruitAmounts(roots){
  return Float32Array.from(roots,root=>unit(root.fruit??1,'root.fruit'))
}

export function fitCanopy(roots,array,height){
  // A new height changes the crown clearance, not the distribution.
  // Read only the saved root limits; the terrain may be a worker result.
  for(let i=0;i<roots.length;i++){
    const r=roots[i]
    if(r.maxHeight!=null)array[12*i+3]=Math.min(r.scale??1,positive(r.maxHeight,'root.maxHeight')/height)
  }
}

// A fixed layout can be shared by the renderer and a baked stand. Horizontal
// coordinates identify each plant, even when the host reorders the array.
// Explicit y takes precedence for shelves, planters and water surfaces.
export function placedRoots(roots,options,variants,distance=0,submerged=false){
  if(!Array.isArray(roots))throw new TypeError('roots must be an array')
  const surface=surfaceReader(options.surfaceAt)
  const {heightAt,windExposureAt,seed=713}=options
  finite(seed,'seed')
  const array=new Float32Array(roots.length*12),families=new Uint8Array(roots.length)
  let sloped=!!surface
  for(const [i,root] of roots.entries()){
    const x=finite(root?.x,'root.x'),z=finite(root?.z,'root.z')
    const h=cellSeed(seed,Math.round(x*1000),Math.round(z*1000))
    const variant=root.variant??(h>>>0)%variants
    if(!Number.isInteger(variant)||variant<0||variant>=variants)throw new RangeError('Invalid root variant')
    const yaw=finite(root.yaw??0,'root.yaw')
    const scale=positive(root.scale??1,'root.scale')
    const vigor=unit(root.vigor??.5,'root.vigor')
    const wind=unit(windExposureAt?.(x,z)??1,'windExposureAt result')*(submerged?unit(root.exposure??1,'root.exposure'):1)
    const slope=submerged?root.slope:null
    if(slope)sloped=true
    const ground=root.y==null?surface?.(x,z):null
    const y=finite(root.y??ground?.height??(heightAt?heightAt(x,z):0),'root height')
    const variation=((h&65535)+.5)/65536
    families[i]=variant
    array.set([x,y,z,scale,Math.cos(yaw),Math.sin(yaw),vigor,variation,wind,distance,
      finite(slope?.[0]??ground?.sx??0,'root.slope x'),finite(slope?.[1]??ground?.sz??0,'root.slope z')],12*i)
  }
  return {array,families,count:roots.length,sloped}
}
