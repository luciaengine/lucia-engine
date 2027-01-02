import { Group, Mesh, InstancedMesh, Matrix4, BufferGeometry, Float32BufferAttribute, PlaneGeometry, CylinderGeometry } from 'three'
import { Builder, alignNormals } from './geometry.js'
import { createMaterials } from './materials.js'
import { checkPlan, describeObject, toMatrix } from './plan.js'
import { identity, checkFrame } from './math.js'

// The default bank lives exactly as long as its last user. Explicit palettes
// belong to the caller, including every texture or replacement passed in.
const defaults=new Map()
function acquire(materials,lod) {
  if (materials?.get) return {bank:materials,release(){}}
  const size=lod==='far'?0:lod==='mid'?128:256
  if (materials) {
    const bank=createMaterials({size,overrides:materials})
    return {bank,release:()=>bank.dispose()}
  }
  if (!defaults.has(size)) defaults.set(size,{bank:createMaterials({size}),count:0})
  const ref=defaults.get(size)
  ref.count++
  return {bank:ref.bank,release(){
    if (--ref.count===0) {
      ref.bank.dispose()
      defaults.delete(size)
    }
  }}
}

function waterMesh(n,mat,rig) {
  const g=new BufferGeometry()
  for (const [name,k] of [['position',3],['normal',3],['color',3],['uv',2],['wear',3]]) {
    g.setAttribute(name,new Float32BufferAttribute(new Float32Array((2*n+8)*k),k))
  }
  const index=[]
  for (let i=1;i<=n+2;i++) index.push(0,i,i+1)
  // The perimeter curls towards the tin wall. Reuse an annulus and update
  // its topology only as the base clips the waterline.
  g.setIndex(new Array((3*n+10)*3).fill(0))
  const mesh=new Mesh(g,mat)
  mesh.name=rig+'/water'
  mesh.userData={rig,slot:'water'}
  mesh.receiveShadow=true
  let lastLevel,lastLitres,lastX,lastY,lastZ
  function update({up,level,radius:r,taper,base,litres}) {
    // The rest of the vessel never changes, so an unmoved surface stays as built.
    if (level===lastLevel&&litres===lastLitres&&up[0]===lastX&&up[1]===lastY&&up[2]===lastZ) return
    lastLevel=level;lastLitres=litres;lastX=up[0];lastY=up[1];lastZ=up[2]
    mesh.visible=litres>1e-5
    if (!mesh.visible) {g.setDrawRange(0,0);return}
    const points=[]
    // Clip the circular section against the bottom at partial fill.
    function at(i) {
      const t=2*Math.PI*i/n,u=Math.sin(t),v=Math.cos(t)
      const horizontal=up[0]*u+up[2]*v
      const y=(level-r*horizontal)/(up[1]+taper*horizontal)
      return [u*(r+taper*y),y,v*(r+taper*y)]
    }
    let a=at(0)
    for (let i=1;i<=n;i++) {
      const b=at(i)
      if ((a[1]>=0)!==(b[1]>=0)) {
        const t=a[1]/(a[1]-b[1])
        points.push([a[0]+t*(b[0]-a[0]),0,a[2]+t*(b[2]-a[2])])
      }
      if (b[1]>=0) points.push(b)
      a=b
    }
    const {position,normal,color,uv,wear}=g.attributes
    const count=points.length
    if(count<3){mesh.visible=false;g.setDrawRange(0,0);return}
    const center=points.reduce((p,q)=>p.map((v,k)=>v+q[k]/count),[0,0,0])
    let indices=(count-2)*3
    g.index.array.set(index.slice(0,indices))
    for (let i=0;i<count;i++) {
      const [x,y,z]=points[i],j=i+count,next=(i+1)%count
      const rim=Math.max(0,Math.min(1,y/.008))
      position.setXYZ(i,x*.987+center[0]*.013,y*.987+center[1]*.013+base,z*.987+center[2]*.013)
      normal.setXYZ(i,...up)
      color.setXYZ(i,.043,.073,.064)
      uv.setXY(i,x,z);wear.setXYZ(i,0,0,1)
      position.setXYZ(j,x,y+base,z)
      const nx=up[0]-.48*rim*x/r,nz=up[2]-.48*rim*z/r
      const d=Math.hypot(nx,up[1],nz)
      normal.setXYZ(j,nx/d,up[1]/d,nz/d)
      color.setXYZ(j,.114,.174,.144)
      uv.setXY(j,x,z);wear.setXYZ(j,0,0,1)
      g.index.array.set([i,j,next,next,j,next+count],indices)
      indices+=6
    }
    g.index.needsUpdate=true
    for (const attr of Object.values(g.attributes)) attr.needsUpdate=true
    g.setDrawRange(0,indices)
    g.computeBoundingSphere()
    g.computeBoundingBox()
  }
  return {mesh,update}
}

function statsOf(meshes) {
  const s={drawCalls:0,triangles:0,vertices:0,bytes:0,buffers:0}
  for (const m of meshes) {
    const g=m.geometry
    if (m.visible&&m.count!==0) {
      s.drawCalls++
      s.triangles+=Math.min(g.drawRange.count,g.index.count)/3*(m.isInstancedMesh?m.count:1)
    }
    s.vertices+=g.attributes.position.count
    for (const attr of [...Object.values(g.attributes),g.index,m.instanceMatrix].filter(Boolean)) {
      s.bytes+=attr.array.byteLength
      s.buffers++
    }
  }
  return s
}

function panelGeometry({width,height,arcRadius:r,at,yaw=0}) {
  const arc=r?width/r:0
  const g=r?new CylinderGeometry(r,r,height,Math.ceil(24*arc),1,true,-arc/2,arc).translate(0,0,-r)
    :new PlaneGeometry(width,height)
  return g.rotateY(yaw).translate(...at)
}
function build(emit,plan,{lod='near',materials,graphics}={}) {
  checkPlan(plan)
  if (!['near','mid','far'].includes(lod)) throw new RangeError('Expected near, mid or far')
  const b=new Builder(plan,lod,materials?.debug)
  emit(b,plan)
  const {bank,release}=acquire(materials,lod)
  const group=new Group(), meshes=[], draws=[]
  group.name=plan.id
  let pose,disposed=false,liquid
  const dispose=()=>{
    if (disposed) return
    disposed=true
    group.removeFromParent()
    group.clear()
    for (const m of meshes) {
      m.geometry.dispose()
      if (m.isInstancedMesh) m.dispose()
    }
    meshes.length=draws.length=0
    liquid=null
    release()
  }
  function attach(mesh,rig) {
    mesh.matrixAutoUpdate=false
    group.add(mesh)
    meshes.push(mesh)
    draws.push({mesh,rig,update:b.bindings.get(rig)?.(mesh)})
  }
  function setState(patch) {
    if (disposed) throw new Error('Object is disposed')
    pose=describeObject(plan,{...pose?.state,...patch})
    for (const {mesh,rig,update} of draws) {
      const f=pose.rigs[rig]
      if (!f) throw new Error('Missing hinge '+rig+' on '+plan.kind)
      mesh.matrix.fromArray(toMatrix(f))
      mesh.matrixWorldNeedsUpdate=true
      if (update) {
        const {normal,position}=mesh.geometry.attributes
        const n=normal.version,p=position.version
        update(pose)
        if (mesh.visible&&(n!==normal.version||p!==position.version)) alignNormals(mesh.geometry,n===normal.version)
      }
      if (rig==='returns') {
        mesh.count=pose.state.bottles
        mesh.visible=mesh.count>0
        mesh.boundingSphere=null
        mesh.boundingBox=null
      }
    }
    if (liquid) liquid.update(pose.water)
    return pose
  }
  try {
    for (const {rig,slot,geometry} of b.compile()) {
      const mat=bank.get(slot)
      if (!mat?.isMaterial) {geometry.dispose();throw new TypeError('Expected a material for '+slot)}
      const mesh=rig==='returns'?new InstancedMesh(geometry,mat,plan.measures.capacity):new Mesh(geometry,mat)
      if (rig==='returns') {
        const {pitch,grid}=plan.measures
        for (let i=0;i<mesh.count;i++) mesh.setMatrixAt(i,new Matrix4().makeTranslation(
          (i%grid[0]-2)*pitch[0],.033,(Math.floor(i/grid[0])-1)*pitch[1]))
        mesh.instanceMatrix.needsUpdate=true
      }
      mesh.name=rig+'/'+slot
      mesh.receiveShadow=true
      // The shadow pass ignores opacity, so clear slots must not cast.
      mesh.castShadow=slot!=='window'&&slot!=='water'
      mesh.userData={slot,rig}
      attach(mesh,rig)
    }
    if (graphics) for (const panel of plan.measures.panels??[]) {
      const mat=graphics.get(plan,panel)
      if (!mat) continue
      const mesh=new Mesh(panelGeometry(panel),mat)
      mesh.name='graphic/'+panel.id
      mesh.receiveShadow=true
      attach(mesh,panel.rig??'fixed')
    }
    if (plan.kind==='wateringCan'||plan.kind==='bucket') {
      const rig=plan.kind==='bucket'?'fixed':'vessel'
      liquid=waterMesh(b.detail(72,36,16),bank.get('water'),rig)
      attach(liquid.mesh,rig)
    }
    b.batches.clear()
    b.bindings.clear()
    setState({})
    if (!liquid&&draws.every(d=>d.rig==='fixed'&&!d.update)) {
      group.userData.staticSubtree=true
      group.userData.staticShadow=true
    }
  } catch (e) {dispose();throw e}
  return {plan,group,lod,parts:b.parts,setState,dispose,
    get state(){return pose.state},
    get pose(){return pose},
    get anchors(){return pose.anchors},
    get contacts(){return pose.contacts},
    get surfaces(){return pose.surfaces},
    get collision(){return pose.collision},
    get spaces(){return pose.spaces},
    get stats(){return statsOf(meshes)},
    describe(frame=identity){return describeObject(plan,pose.state,frame)}}
}

function prepare(create,plan,options) {
  const model=create(plan,options)
  let users=1,closed=false
  const release=()=>{if (--users===0) model.dispose()}
  function instantiate(rows) {
    if (closed) throw new Error('Prepared object is disposed')
    if (!Array.isArray(rows)||!rows.length) throw new RangeError('Expected at least one instance')
    const ids=new Set()
    const base=rows.map(({id,matrix})=>{
      if (!id||typeof id!=='string'||ids.has(id)) throw new RangeError('Expected unique instance IDs')
      ids.add(id)
      const e=matrix?.elements??matrix
      if (!e||e.length!==16||e[3]||e[7]||e[11]||e[15]!==1) throw new RangeError('Expected a rigid matrix')
      checkFrame({x:Array.from(e.slice(0,3)),y:Array.from(e.slice(4,7)),z:Array.from(e.slice(8,11)),origin:Array.from(e.slice(12,15))})
      return new Matrix4().fromArray(e)
    })
    const group=new Group()
    for (const src of model.group.children) {
      if (!src.visible) continue
      const copies=src.isInstancedMesh?src.count:1
      const mesh=new InstancedMesh(src.geometry,src.material,base.length*copies)
      mesh.name=src.name
      mesh.receiveShadow=src.receiveShadow
      mesh.castShadow=src.castShadow
      mesh.userData={...src.userData,copies}
      const m=new Matrix4(),local=new Matrix4()
      for (let i=0;i<base.length;i++) for (let k=0;k<copies;k++) {
        m.multiplyMatrices(base[i],src.matrix)
        if (src.isInstancedMesh) {src.getMatrixAt(k,local);m.multiply(local)}
        mesh.setMatrixAt(i*copies+k,m)
      }
      mesh.instanceMatrix.needsUpdate=true
      group.add(mesh)
    }
    users++
    let disposed=false
    const keys=Array.from(ids)
    return {group,ids:keys,stats:statsOf(group.children),
      idAt(mesh,index){
        if (mesh?.parent!==group||!Number.isInteger(index)||index<0||index>=mesh.count) return undefined
        return keys[Math.floor(index/mesh.userData.copies)]
      },
      dispose(){
        if (disposed) return
        disposed=true
        group.removeFromParent()
        for (const m of group.children) m.dispose()
        group.clear()
        release()
      }}
  }
  return {plan,stats:model.stats,instantiate,dispose(){if (!closed) {closed=true;release()}}}
}

export function builders(emit) {
  const buildObject=(plan,options)=>build(emit,plan,options)
  return {buildObject,prepareObject:(plan,options)=>prepare(buildObject,plan,options)}
}
