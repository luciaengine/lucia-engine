import { Vector3 } from 'three'
import { compile } from './mesh.js'

export const clamp = (n,lo,hi) => Math.min(hi,Math.max(lo,n))
export const stations = (a,b,count) => Array.from({length:count+1},(_,i)=>a+(b-a)*i/count)
export const signs = [-1,1]
export const xyz = ({x,y,z}) => ({x,y,z})
export const walnut=0x875332, cedar=0xb07846, ash=0xc99a60, iron=0x37443f, brass=0xb98d47
export const cord=0xb29867, granite=0x988b74, moss=0x356454, canvas=0xefd59e

// The two control points are a footprint axis. Y is always an absolute elevation.
// A path sample is never treated as another support of a fixed rectangular object.
export function workshop(kind,points,options,heightAt = ()=>0) {
  const a=points[0], b=points.at(-1), L=Math.hypot(b.x-a.x,b.z-a.z)
  if(L<.499999 || points.length!==2) throw new RangeError(kind+' needs two distinct endpoints on a straight axis.')
  const dx=(b.x-a.x)/L, dz=(b.z-a.z)/L, X=(a.x+b.x)/2, Z=(a.z+b.z)/2
  const rotate=([x,y,z])=>new Vector3(dx*x-dz*z,y,dz*x+dx*z)
  const world=p=>rotate(p).add(new Vector3(X,0,Z))
  const ground=(x,z)=>heightAt(X+x*dx-z*dz,Z+x*dz+z*dx)
  const low=options.detail==='low'
  const plan={anchors:points,closed:false,parts:[],footings:[],connectors:[],surfaces:[],axisLength:L}
  const objects=[], counts=new Map()
  function part(role,material,color,shape,attributes={}) {
    // Optional hardware in another role must not renumber the supports.
    const n=(counts.get(role)??0)+1
    counts.set(role,n)
    const member={id:role+'-'+n,role,material,...attributes}
    plan.parts.push(member)
    objects.push({member,color,shape})
    return member
  }
  function beam(role,a,b,height,depth,color=cedar,mat='wood',up=[0,1,0]) {
    const p=world(a), q=world(b)
    return part(role,mat,color,{type:'beam',p,q,height,depth,up:rotate(up)},
      {from:xyz(p),to:xyz(q),height,depth})
  }
  function box(role,[x,y,z],[length,h,d],col,mat) {
    return beam(role,[x-length/2,y,z],[x+length/2,y,z],h,d,col,mat)
  }
  function tube(role,path,r,color=iron,mat='metal',sides=low?5:10,endRadius=r,radial) {
    const centers=path.map(world)
    return part(role,mat,color,{type:'tube',centers,r,endRadius,sides,radial:radial&&rotate(radial)},{
      from:xyz(centers[0]),to:xyz(centers.at(-1)),radius:r,endRadius,
      ...(centers.length>2?{axis:centers.map(xyz)}:{})
    })
  }
  function spout(role,path,r,color,boreDiameter) {
    const member=tube(role,path,r,color,'metal',low?10:16)
    member.boreDiameter=boreDiameter
    return member
  }
  // Polygon faces have separate hard normals. Sheets have two independently lit sides.
  function sheet(role,faces,color,mat='fabric',twoSided=true) {
    return part(role,mat,color,{type:'sheet',faces:faces.map(face=>face.map(world)),twoSided})
  }
  function foot(x,z,embed=.08) {
    const y=ground(x,z)
    plan.footings.push({position:xyz(world([x,y,z])),embed})
    return y-embed
  }
  function post(role,x,z,top,size,color=cedar,embed=.12) {
    const y=foot(x,z,embed)
    if(y>=top-.02)throw new RangeError('The terrain rises above the support. Adjust the height or grade.')
    return beam(role,[x,y,z],[x,top,z],size,size,color,'wood',[1,0,0])
  }
  function connector(id,position,dir,width) {
    const slot={id,position:xyz(world(position)),direction:xyz(rotate(dir).normalize()),width}
    plan.connectors.push(slot)
    return slot
  }
  function surface(role,corners) {
    const s={role,points:corners.map(p=>xyz(world(p)))}
    plan.surfaces.push(s)
    return s
  }
  function rectangle(x,z,l,w) {
    return [[x-l/2,z-w/2],[x+l/2,z-w/2],[x+l/2,z+w/2],[x-l/2,z+w/2]]
  }
  // Rigid foundations are level. Sample edges as well as corners to cover a hump under a span.
  function levels(l,w,x=0,z=0) {
    const heights=[]
    for(const xx of stations(x-l/2,x+l/2,Math.max(2,Math.ceil(l/.45))))
      for(const zz of stations(z-w/2,z+w/2,Math.max(2,Math.ceil(w/.45))))heights.push(ground(xx,zz))
    return {base:Math.max(...heights),bottom:Math.min(...heights)}
  }
  function deck(role,x,y,z,l,w) {
    return surface(role,rectangle(x,z,l,w).map(([xx,zz])=>[xx,y,zz]))
  }
  return {L,low,plan,world,rotate,ground,beam,box,tube,spout,sheet,foot,post,connector,surface,rectangle,levels,deck,
    finish:()=>({plan,group:compile(kind,objects,options.seed??13)})}
}
