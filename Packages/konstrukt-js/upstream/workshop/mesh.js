import { Box3, BufferGeometry, Color, Float32BufferAttribute, Group, Mesh, MeshStandardMaterial, Vector3 } from 'three'
import { outletSection } from '../outlet.js'

function batch() {
  const pos=[],normal=[],uv=[],color=[],index=[]
  let tint,bounds
  function vertex(p,n,u,v) {
    pos.push(p.x,p.y,p.z)
    normal.push(n.x,n.y,n.z)
    uv.push(u,v)
    color.push(tint.r,tint.g,tint.b)
    bounds.expandByPoint(p)
    return pos.length/3-1
  }
  function face(points,reverse=false) {
    const [a,b,c]=points
    const u=b.clone().sub(a).normalize()
    const n=u.clone().cross(c.clone().sub(a)).normalize()
    const v=n.clone().cross(u)
    if(reverse)n.negate()
    const first=pos.length/3
    for(const p of points) {
      const d=p.clone().sub(a)
      vertex(p,n,u.dot(d),v.dot(d))
    }
    for(let i=2;i<points.length;i++){
      if(reverse) index.push(first,first+i,first+i-1)
      else index.push(first,first+i-1,first+i)
    }
  }
  function beam({p,q,height,depth,up}) {
    const a=q.clone().sub(p).normalize()
    if(Math.abs(a.dot(up))>.99999) up=Math.abs(a.x)<.75?new Vector3(1,0,0):new Vector3(0,0,1)
    const z=a.clone().cross(up).normalize()
    const y=z.clone().cross(a).multiplyScalar(height/2)
    z.multiplyScalar(depth/2)
    const cap=o=>[[-1,-1],[1,-1],[1,1],[-1,1]].map(([i,j])=>o.clone().addScaledVector(y,i).addScaledVector(z,j))
    const A=cap(p), B=cap(q)
    face(A,true);face(B)
    for(let i=0;i<4;i++) {
      const j=(i+1)%4
      face([A[j],B[j],B[i],A[i]])
    }
  }
  function mouth(outer,center,forward,r,boreDiameter,run) {
    const n=outer.length
    const {lip,back}=outletSection(outer,center,forward,r,boreDiameter,run)
    for(let i=0;i<n;i++){
      const j=(i+1)%n
      face([outer[i],outer[j],lip[j],lip[i]])
    }
    // Keep inside, edge and outside normals separate in one metal batch.
    const metal=tint
    tint=metal.clone().multiplyScalar(.14)
    for(let i=0;i<n;i++){
      const j=(i+1)%n
      face([lip[i],lip[j],back[j],back[i]])
    }
    tint.multiplyScalar(.12)
    face(back)
    tint=metal
  }
  // Transport the first section to the next tangent without making it roll at verticals.
  function tube({centers,r,endRadius,sides,radial},boreDiameter) {
    const distance=[0]
    for(let i=1;i<centers.length;i++)distance.push(distance.at(-1)+centers[i].distanceTo(centers[i-1]))
    const length=distance.at(-1),slope=(endRadius-r)/length
    let u=radial?.clone(),prev
    for(const [i,p] of centers.entries()) {
      const forward=(centers[i+1]??p).clone().sub(centers[i-1]??p).normalize()
      if(!u)u=Math.abs(forward.y)<.8?new Vector3(0,1,0):new Vector3(1,0,0)
      u.addScaledVector(forward,-u.dot(forward)).normalize()
      const v=forward.clone().cross(u)
      const ring=[],base=pos.length/3
      for(let j=0;j<=sides;j++) {
        const a=j%sides*2*Math.PI/sides
        const d=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
        const point=p.clone().addScaledVector(d,r+slope*distance[i])
        vertex(point,d.addScaledVector(forward,-slope).normalize(),distance[i],j*2*Math.PI*r/sides)
        if(j<sides)ring.push(point)
        if(i && j)index.push(prev+j-1,prev+j,base+j-1,prev+j,base+j,base+j-1)
      }
      if(i===0)face(ring,true)
      else if(i===centers.length-1){
        if(boreDiameter)mouth(ring,p,forward,endRadius,boreDiameter,distance[i]-distance[i-1])
        else face(ring)
      }
      prev=base
    }
  }
  function append({member,shape},c) {
    tint=c; bounds=new Box3()
    member.triangleStart=index.length/3
    if(shape.type==='tube')tube(shape,member.boreDiameter)
    else if(shape.type==='beam')beam(shape)
    else for(const points of shape.faces){
      face(points)
      if(shape.twoSided) face(points,true)
    }
    member.triangleCount=index.length/3-member.triangleStart
    if(bounds.isEmpty()) throw new RangeError('No surface for '+member.id)
    member.bounds={min:{...bounds.min},max:{...bounds.max}}
  }
  function finish(material,origin) {
    if(origin)for(let i=0;i<pos.length;i+=3) {
      pos[i]-=origin.x
      pos[i+1]-=origin.y
      pos[i+2]-=origin.z
    }
    const g=new BufferGeometry()
    for(const [key,data,size] of [['position',pos,3],['normal',normal,3],['color',color,3],['uv',uv,2]])
      g.setAttribute(key,new Float32BufferAttribute(data,size))
    g.setIndex(index)
    g.computeBoundingBox();g.computeBoundingSphere()
    const metal=material==='metal'
    const m=new MeshStandardMaterial({vertexColors:true,metalness:metal?.5:0,roughness:metal?.42:.89})
    m.name=material
    const mesh=new Mesh(g,m)
    if(origin)mesh.position.copy(origin)
    mesh.name=material
    mesh.castShadow=mesh.receiveShadow=true
    return mesh
  }
  return {append,finish}
}

export function compile(kind,objects,seed) {
  const group=new Group(), materials=new Map()
  group.name=kind
  for(const item of objects){
    const key=item.member.material
    if(!materials.has(key))materials.set(key,batch())
    seed=(Math.imul(seed,1664525)+1013904223)>>>0
    const variation=key==='wood'||key==='stone'?.88+.22*seed/4294967296:1
    materials.get(key).append(item,new Color(item.color).multiplyScalar(variation))
  }
  // Millimetre-scale bevels and suspension points lose precision in
  // Float32 far from the origin. Use one offset for fixed and moving parts.
  let origin
  if(['pool','estateFence','gardenPortal','arborGate','yardFence','rainBarrel','playFrame'].includes(kind)) {
    const {min,max}=objects[0].member.bounds
    const center=new Vector3().lerpVectors(min,max,.5)
    if(Math.max(Math.abs(center.x),Math.abs(center.y),Math.abs(center.z))>=1000)origin=center
  }
  for(const [key,writer] of materials)group.add(writer.finish(key,origin))
  return group
}
