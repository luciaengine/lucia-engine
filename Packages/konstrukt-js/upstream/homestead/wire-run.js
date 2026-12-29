import {
  Box3, BoxGeometry, BufferAttribute, BufferGeometry, CylinderGeometry, DynamicDrawUsage,
  Group, InstancedMesh, LatheGeometry, Matrix4, Mesh, MeshStandardMaterial, Sphere, Vector2, Vector3
} from 'three'
import { bounds, frames, link, move, PIN, position, SAMPLES, settings, vec, xyz } from './spans.js'

const cube=new Box3(new Vector3(-.5,-.5,-.5),new Vector3(.5,.5,.5))
const forward=(p,q)=>q.clone().sub(p).normalize()

function support(frame,o) {
  const {id,mount,base,across,face,axis,rise}=frame
  const center=move(base,axis,rise), arm=move(center,axis,-PIN-.035)
  const members=[], box=new Box3()
  function place(role,material,p,x,y,size,tag=role) {
    const z=x.clone().cross(y).normalize()
    const matrix=new Matrix4().makeBasis(y.clone().cross(z),y,z).scale(new Vector3(...size)).setPosition(p)
    const extent=cube.clone().applyMatrix4(matrix).expandByScalar(.00003)
    box.union(extent)
    members.push({matrix,part:{id:id+':'+tag,role,material,bounds:bounds(extent)}})
  }
  function bar(role,p,q,w,d,suffix) {
    const y=forward(p,q), x=Math.abs(y.dot(across))>.98?axis:across
    place(role,'metal',p.clone().lerp(q,.5),x,y,[w,p.distanceTo(q),d],suffix)
  }
  const span=(o.strands-1)*o.spacing
  if(mount!=='socket') {
    if(mount==='pole'){
      const foot=move(base,axis,-.48),head=move(arm,axis,-.035)
      place('pole','wood',foot.clone().lerp(head,.5),across,axis,[.18,foot.distanceTo(head),.18])
      place('saddle','metal',move(head,axis,-.047),across,axis,[.169,.092,.169])
    } else {
      place('mount-plate','metal',move(base,face,.012),Math.abs(across.dot(face))>.96?axis:across,
        face,[.21,.024,.18])
      const foot=move(base,face,.012), head=move(arm,axis,-.025)
      bar('riser',foot,head,.052,.054)
      if(mount==='roof')for(const s of [-1,1]){
        const edge=face.clone().cross(across).normalize()
        const side=axis.clone().cross(across).normalize()
        bar('bracket',move(foot,edge,s*.072),move(move(foot,axis,.18),side,s*.021),.028,.022,'brace'+s)
      }
    }
    place('crossarm','metal',arm,across,axis,[Math.max(.24,span+.16),.07,.08])
    if(span>.48 && mount==='pole')for(const s of [-1,1])
      bar('bracket',move(move(arm,axis,-.38),across,s*.045),
        move(move(arm,across,s*span*.4),axis,-.027),.038,.033,'brace'+s)
  }
  const attachments=Array.from({length:o.strands},(_,strand)=>{
    const p=move(center,across,strand*o.spacing-span/2), stem=move(p,axis,-PIN)
    place('insulator','insulator',move(stem,axis,.07),across,axis,[.084,.14,.084],'seat'+strand)
    return {id:id+':'+strand,supportId:id,strand,position:xyz(p),mountPoint:xyz(stem),direction:xyz(axis)}
  })
  return {members,record:{id,mount,position:xyz(base),normal:xyz(face),across:xyz(across),
    center:xyz(center),attachments,bounds:bounds(box)}}
}

function survey(anchors,options) {
  const o=settings(anchors,options)
  const layout=frames(anchors,o)
  const pieces=layout.map(s=>support(s,o))
  const supports=pieces.map(p=>p.record)
  const spans=supports.slice(1).map((right,i)=>link(supports[i],right,o,i))
  return {o,layout,pieces,plan:{up:xyz(o.up),supports,spans,
    attachments:supports.flatMap(s=>s.attachments),guides:spans.flatMap(s=>s.guides)}}
}

export function planWireRun(anchors,options={}) {
  return survey(anchors,options).plan
}

// One ceramic profile per run. Its grooved head surrounds the wire seat,
// including the two ends of a run between existing wall sockets.
function head(sides) {
  const profile=[[.04,-.5],[.32,-.5],[.35,-.42],[.22,-.38],[.22,-.28],[.50,-.26],
    [.49,-.18],[.25,-.08],[.25,.04],[.46,.06],[.44,.15],[.27,.23],[.25,.38],[.36,.41],[.31,.5],[.04,.5]]
  return new LatheGeometry(profile.map(p=>new Vector2(...p)),sides)
}

function fixtures(pieces,group,low,origin) {
  const batches=new Map()
  for(const s of pieces)for(const item of s.members){
    const key=item.part.material
    if(!batches.has(key))batches.set(key,[])
    const batch=batches.get(key)
    item.part.instanceIndex=batch.length
    batch.push(item)
  }
  for(const [key,items] of batches) {
    const metal=key==='metal', timber=key==='wood'
    const geometry=metal?new BoxGeometry():timber?new CylinderGeometry(.37,.5,1,low?7:14):head(low?6:14)
    const material=new MeshStandardMaterial({name:key,color:metal?0x46534f:timber?0x96653d:0xc2d5c9,
      roughness:metal?.5:timber?.86:.26,metalness:metal?.6:0})
    const mesh=new InstancedMesh(geometry,material,items.length)
    mesh.instanceMatrix.setUsage(DynamicDrawUsage)
    mesh.name=key
    mesh.castShadow=mesh.receiveShadow=true
    mesh.position.copy(origin)
    items.forEach(({matrix},i)=>mesh.setMatrixAt(i,relative(matrix,origin)))
    group.add(mesh)
  }
}

function relative(matrix,origin) {
  return matrix.clone().setPosition(new Vector3().setFromMatrixPosition(matrix).sub(origin))
}

function mark(attribute,start,count) {
  const first=attribute.updateRanges[0]
  if(first) {
    const end=Math.max(start+count,first.start+first.count)
    start=Math.min(start,first.start);count=end-start
    attribute.clearUpdateRanges()
  }
  attribute.addUpdateRange(start,count)
  attribute.needsUpdate=true
}

// One indexed wire batch. A span occupies a fixed contiguous range so moving
// one anchor never re-tessellates or re-uploads a distant span.
function cables(plan,group,low,origin) {
  const sides=low?4:8, rings=SAMPLES+1, verts=rings*sides, tris=SAMPLES*sides*2
  const count=plan.guides.length*verts, pos=new BufferAttribute(new Float32Array(count*3),3)
  const normal=new BufferAttribute(new Float32Array(count*3),3), uv=new BufferAttribute(new Float32Array(count*2),2)
  const Index=count>65535?Uint32Array:Uint16Array
  const idx=new Index(tris*plan.guides.length*3)
  const geometry=new BufferGeometry()
  for(const [key,attr] of Object.entries({position:pos,normal,uv}))geometry.setAttribute(key,attr.setUsage(DynamicDrawUsage))
  let cursor=0
  for(let i=0;i<plan.guides.length;i++)for(let r=0;r<SAMPLES;r++)for(let j=0;j<sides;j++){
    const a=verts*i+sides*r+j,b=verts*i+sides*r+(j+1)%sides
    idx.set([a,b,a+sides,b,b+sides,a+sides],cursor);cursor+=6
  }
  geometry.setIndex(new BufferAttribute(idx,1))
  const mesh=new Mesh(geometry,new MeshStandardMaterial({name:'wire',color:0x303636,roughness:.48,metalness:.45}))
  mesh.name='wire';mesh.castShadow=mesh.receiveShadow=true
  mesh.position.copy(origin);group.add(mesh)
  const up=vec(plan.up)
  const radial=new Vector3(),point=new Vector3()
  function write(g,i,update) {
    const delta=vec(g.points.at(-1)).sub(g.points[0]),across=delta.clone().cross(up).normalize()
    const along=up.clone().cross(across),run=delta.dot(along)
    let length=0
    for(let k=0;k<rings;k++) {
      const p=g.points[k],t=point.copy(p).sub(g.points[0]).dot(along)/run
      const tangent=move(delta,up,-4*g.sag*(1-2*t)).normalize(), v=tangent.cross(across)
      if(k)length+=point.copy(p).distanceTo(g.points[k-1])
      for(let j=0;j<sides;j++) {
        const angle=j*2*Math.PI/sides,h=i*verts+k*sides+j
        radial.copy(across).multiplyScalar(Math.cos(angle)).addScaledVector(v,Math.sin(angle))
        point.copy(p).sub(origin).addScaledVector(radial,g.radius)
        pos.setXYZ(h,point.x,point.y,point.z);normal.setXYZ(h,radial.x,radial.y,radial.z)
        uv.setXY(h,length,angle*g.radius)
      }
    }
    if(update)for(const attr of [pos,normal,uv])mark(attr,i*verts*attr.itemSize,verts*attr.itemSize)
    return {id:g.id,role:'wire',material:'wire',bounds:g.bounds,from:g.points[0],to:g.points.at(-1),
      triangleStart:i*tris,triangleCount:tris}
  }
  return {parts:plan.guides.map((g,i)=>write(g,i,false)),write,geometry}
}

export function buildWireRun(anchors,options={}) {
  const {o,layout,pieces,plan}=survey(anchors,options)
  const group=new Group(),low=o.detail==='low',origin=layout[0].base.clone().round()
  group.name='wireRun'
  fixtures(pieces,group,low,origin)
  const wires=cables(plan,group,low,origin), box=new Box3()
  Object.assign(plan,{kind:'wireRun',closed:false,anchors:plan.supports.map(s=>s.position),
    parts:[...pieces.flatMap(s=>s.members.map(m=>m.part)),...wires.parts]})
  const stats={triangles:0,vertices:0,batches:group.children.length,members:plan.parts.length,pathLength:0}
  for(const mesh of group.children) {
    stats.triangles+=mesh.geometry.index.count/3*(mesh.count??1)
    stats.vertices+=mesh.geometry.attributes.position.count*(mesh.count??1)
  }
  function refresh() {
    box.makeEmpty()
    stats.pathLength=0
    for(const s of plan.spans)box.union(s.bounds)
    wires.geometry.boundingBox=box.clone().translate(origin.clone().negate())
    wires.geometry.boundingSphere=wires.geometry.boundingBox.getBoundingSphere(new Sphere())
    for(const s of plan.supports)box.union(s.bounds)
    for(let i=1;i<layout.length;i++)stats.pathLength+=vec(plan.supports[i-1].center).distanceTo(plan.supports[i].center)
  }
  refresh()
  let disposed=false
  function moveAnchor(id,p) {
    if(disposed)throw new Error('This run has been disposed.')
    const i=layout.findIndex(s=>s.id===id)
    if(i<0)throw new RangeError('Unknown wire anchor.')
    const base=position(p)
    if(base.equals(layout[i].base))return []
    const frame={...layout[i],base},next=support(frame,o)
    const before=plan.supports[i-1],after=plan.supports[i+1],changed=[]
    // Validate all affected links before touching either the plan or GPU buffers.
    if(before)changed.push([i-1,link(before,next.record,o,i-1)])
    if(after)changed.push([i,link(next.record,after,o,i)])
    layout[i]=frame
    plan.anchors[i]=next.record.position;plan.supports[i]=next.record
    plan.attachments.splice(i*o.strands,o.strands,...next.record.attachments)
    for(const [k,item] of next.members.entries()){
      const {part}=pieces[i].members[k],mesh=group.getObjectByName(part.material)
      part.bounds=item.part.bounds
      mesh.setMatrixAt(part.instanceIndex,relative(item.matrix,origin))
      mark(mesh.instanceMatrix,part.instanceIndex*16,16)
      mesh.boundingBox=mesh.boundingSphere=null
    }
    for(const [j,span] of changed){
      plan.spans[j]=span
      for(const [k,g] of span.guides.entries()){
        const h=j*o.strands+k
        plan.guides[h]=g
        Object.assign(wires.parts[h],wires.write(g,h,true))
      }
    }
    refresh()
    return changed.map(([,s])=>s.id)
  }
  function dispose() {
    if(disposed)return
    disposed=true;group.removeFromParent()
    for(const mesh of group.children) {
      if(mesh.isInstancedMesh)mesh.dispose()
      mesh.geometry.dispose();mesh.material.dispose()
    }
  }
  return {group,plan,stats,bounds:box,moveAnchor,dispose}
}
