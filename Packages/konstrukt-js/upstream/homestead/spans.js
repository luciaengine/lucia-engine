import { Box3, Vector3 } from 'three'

export const xyz=({x,y,z})=>({x,y,z})
export const vec=p=>new Vector3(p.x,p.y,p.z)
export const move=(p,axis,d)=>p.clone().addScaledVector(axis,d)
export const bounds=box=>({min:xyz(box.min),max:xyz(box.max)})
export const SAMPLES=24
export const PIN=.12

function scalar(n,lo,hi,name) {
  if(!Number.isFinite(n)||n<lo||n>hi)throw new RangeError('Choose '+name+' between '+lo+' and '+hi+'.')
  return n
}
export function position(p) {
  if(![p?.x,p?.y,p?.z].every(n=>Number.isFinite(n)&&Math.abs(n)<=1e5))
    throw new TypeError('Expected a finite 3D position in local metres within 100 km of the origin.')
  return vec(p)
}
function unit(p) {
  const v=position(p)
  if(v.lengthSq()<1e-12)throw new RangeError('Supply a nonzero direction.')
  return v.normalize()
}
function flat(v,up) {
  const d=move(v,up,-v.dot(up))
  if(d.lengthSq()<1e-8)throw new RangeError('Use distinct horizontal bearings for adjacent anchors.')
  return d.normalize()
}
export function settings(anchors,options) {
  if(!Array.isArray(anchors)||anchors.length<2||anchors.length>128)
    throw new RangeError('Supply 2 to 128 ordered wire anchors.')
  if(!options||typeof options!=='object'||Array.isArray(options))throw new TypeError('Expected wire options.')
  const {detail='full',strands=1,spacing=.21,sag=.28,wireDiameter=.014}=options
  if(!['low','full'].includes(detail)||!Number.isInteger(strands))throw new RangeError('Choose a detail level and a whole strand count.')
  scalar(strands,1,8,'strands')
  scalar(spacing,.105,.65,'strand spacing')
  scalar(wireDiameter,.004,.032,'wire diameter')
  const sags=Array.isArray(sag)?Array.from(sag):Array(anchors.length-1).fill(sag)
  if(sags.length!==anchors.length-1)throw new RangeError('Supply one sag per span.')
  for(const s of sags)scalar(s,0,10,'sag')
  const up=unit(options.up===undefined?{x:0,y:1,z:0}:options.up)
  return {detail,strands,spacing,sags,radius:wireDiameter/2,up}
}

// Freeze each arm's orientation on the first survey. Moving a distant anchor
// must never twist an existing insulator or exchange the strands at a bend.
export function frames(anchors,o) {
  const ids=new Set(), up=o.up
  const p=Array.from(anchors,a=>position(a?.position))
  return anchors.map(({id,mount,normal,height,across},i)=>{
    if(typeof id!=='string'||!id||id.length>100||/[:~]/.test(id)||ids.has(id))
      throw new TypeError('Use distinct anchor IDs without a tilde or colon.')
    ids.add(id)
    if(!['wall','pole','roof','socket'].includes(mount))throw new RangeError('Choose a wall, roof, pole or socket mount.')
    const face=mount==='pole'?up.clone():unit(normal)
    if(mount==='roof'&&face.dot(up)<.25)throw new RangeError('The roof normal must face upwards.')
    if(mount==='wall'&&Math.abs(face.dot(up))>.85)throw new RangeError('Use a wall normal facing out of the facade.')
    const axis=mount==='pole'||mount==='roof'?up.clone():face.clone()
    const forward=new Vector3()
    if(i>0)forward.add(flat(p[i].clone().sub(p[i-1]),up))
    if(i+1<p.length)forward.add(flat(p[i+1].clone().sub(p[i]),up))
    if(forward.lengthSq()<.001)throw new RangeError('Split a wire run that doubles back.')
    const cross=forward.normalize().cross(up)
    let x=axis.clone().cross(up)
    if(x.lengthSq()<1e-8)x.copy(cross)
    if(x.dot(cross)<0)x.negate()
    if(across!==undefined)x=unit(across)
    x=flat(x,axis)
    const rise=mount==='pole'?scalar(height??5,1,20,'pole height'):
      mount==='roof'?scalar(height??.78,.44,3,'roof bracket height'):mount==='wall'?.29:0
    return {id,mount,base:p[i],axis,face,across:x,rise}
  })
}

function sample(a,b,sag,up,radius,id,spanId,strand) {
  const start=vec(a.position), delta=vec(b.position).sub(start)
  const dy=delta.dot(up), length=move(delta,up,-dy).length()
  if(length<.35 || length>200)throw new RangeError('Keep horizontal wire spans between 0.35 and 200 metres.')
  if(sag>length*.45)throw new RangeError('Reduce sag for this short span.')
  const at=t=>move(move(start,delta,t),up,-4*sag*t*(1-t))
  const low=sag===0?(dy<0?1:0):Math.max(0,Math.min(1,.5-dy/(8*sag)))
  const box=new Box3().expandByPoint(start).expandByPoint(vec(b.position))
  // Extrema in an arbitrary host frame can lie between centreline samples.
  if(sag)for(const k of ['x','y','z'])if(Math.abs(up[k])>1e-10){
    const t=.5-delta[k]/(8*sag*up[k])
    if(t>0 && t<1)box.expandByPoint(at(t))
  }
  const times=Array.from({length:SAMPLES+1},(_,i)=>i/SAMPLES)
  // Keep the true midspan sag and, where it is distinct, the analytic
  // low point in the sweep. Avoid sub-millimetre rings at the two seats.
  let slot=Math.max(1,Math.min(SAMPLES-1,Math.round(low*SAMPLES)))
  if(slot===SAMPLES/2)slot+=low<.5?-1:1
  if(Math.min(low-times[slot-1],times[slot+1]-low)*length>.001)times[slot]=low
  const points=times.map(t=>xyz(at(t)))
  points[0]=a.position;points[SAMPLES]=b.position
  return {id,spanId,strand,startId:a.id,endId:b.id,points,sag,radius,
    lowest:low===0?a.position:low===1?b.position:xyz(at(low)),bounds:bounds(box.expandByScalar(radius+.00003))}
}

export function link(left,right,o,index) {
  const id=left.id+'~'+right.id,box=new Box3()
  let lowest
  const guides=left.attachments.map((a,i)=>{
    const g=sample(a,right.attachments[i],o.sags[index],o.up,o.radius,id+':'+i,id,i)
    box.union(g.bounds)
    if(!lowest||o.up.dot(g.lowest)<o.up.dot(lowest))lowest=g.lowest
    return g
  })
  return {id,startId:left.id,endId:right.id,guides,bounds:bounds(box),lowest}
}
