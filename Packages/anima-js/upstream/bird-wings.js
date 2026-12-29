import { BufferAttribute, BufferGeometry, Matrix4 } from 'three'
import { smooth } from './frame.js'
import { makeSkinGroup } from './skin.js'

const names=['armL','handL','armR','handR']

// The two flight panels overlap in the GLB to hide the rigid hinge at
// distance. Close up they need the same deformation at the same point,
// including the secondary feathers crossing the cut. Build this only
// when a nearby bird opens its wings. No per-frame vertex updates.
function join(rows,span) {
  const count=rows.reduce((n,p)=>n+p.geo.attributes.position.count,0)
  const triangles=rows.reduce((n,p)=>n+p.triangles,0)
  const g=new BufferGeometry()
  const rgb=['position','normal','color']
  for(const name of rgb)g.setAttribute(name,new BufferAttribute(new Float32Array(count*3),3))
  const id=new BufferAttribute(new Uint16Array(count*4),4)
  const weight=new BufferAttribute(new Float32Array(count*4),4)
  const index=new BufferAttribute(new Uint16Array(triangles*3),1)
  g.setAttribute('skinIndex',id).setAttribute('skinWeight',weight).setIndex(index)
  const pos=g.attributes.position
  let k=0,base=0
  for(let n=0;n<4;n++){
    const {geo,pivot,triangles}=rows[n],arm=n&2,wrist=rows[arm+1].pivot
    for(const name of rgb){
      const src=geo.attributes[name],dst=g.attributes[name]
      for(let j=0;j<src.count;j++)dst.setXYZ(base+j,src.getX(j),src.getY(j),src.getZ(j))
    }
    const size=geo.attributes.position.count
    for(let i=base;i<base+size;i++){
      const x=pos.getX(i)+pivot.x,y=pos.getY(i)+pivot.y,z=pos.getZ(i)+pivot.z
      pos.setXYZ(i,x,y,z)
      const width=.074*span+.32*Math.max(0,wrist.x-x)
      const u=smooth(-width,width,Math.abs(z)-Math.abs(wrist.z))
      id.setXY(i,arm,arm+1)
      weight.setXY(i,1-u,u)
    }
    for(let j=0;j<triangles*3;j++)index.array[k++]=base+(geo.index?geo.index.getX(j):j)
    base+=size
  }
  return {geo:g,mat:rows[0].mesh.material,part:'wings',triangles}
}

export function birdWings(parent,model,capacity,high,close) {
  const rows=names.map(name=>high.rows.find(r=>r.part===name))
  if(rows.some(r=>!r||r.mesh.material!==rows[0].mesh.material||!r.geo.attributes.normal||
    !r.geo.attributes.color||r.geo.attributes.uv||r.mesh.material.map)||
    rows.reduce((n,p)=>n+p.geo.attributes.position.count,0)>65534)return null
  const fine=close&&names.map(name=>close.rows.find(r=>r.part===name))
  if(fine&&fine.some((r,i)=>r?.geo!==rows[i].geo||r.mesh.material!==rows[i].mesh.material))return null
  for(const row of rows)row.wing=true
  if(fine)for(const row of fine)row.wing=true
  const bind=rows.map(({pivot:p})=>new Matrix4().makeTranslation(-p.x,-p.y,-p.z))
  const proxy={skin:names.map(()=>new Matrix4())}
  let group,part
  return {
    reset(){group?.reset()},
    place(pose){
      const t=pose.transforms
      if(!t?.armL||!t.handL||!t.armR||!t.handR)return false
      if(!group){
        part=join(rows,model.span)
        const skin={key:model.key+'/wing',span:model.span,anchors:{skin:4},parts:[part]}
        // Aim for two packets to leave room for the articulated legs.
        // The skin allocator also caps each packet at 65,534 vertices.
        group=makeSkinGroup(parent,skin,capacity,false,Math.max(4,Math.ceil(capacity/2)))
        group.reset()
      }
      proxy.position=pose.position
      proxy.up=pose.up
      proxy.forward=pose.forward
      proxy.bank=pose.bank
      proxy.pitch=pose.pitch
      proxy.scale=pose.scale
      proxy.aspect=pose.aspect
      for(let i=0;i<4;i++)proxy.skin[i].multiplyMatrices(t[names[i]],bind[i])
      group.place(proxy)
      return true
    },
    finish(stats){
      if(!group)return
      const used=group.finish()
      stats.triangles+=used.triangles
      stats.calls+=used.calls
      for(const row of group.parts)row.mesh.castShadow=rows[0].mesh.castShadow||!!fine?.[0].mesh.castShadow
    },
    dispose(){group?.dispose();part?.geo.dispose()}
  }
}
