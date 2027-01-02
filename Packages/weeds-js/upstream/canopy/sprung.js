import {DataTexture,FloatType,Matrix4,NearestFilter,RedFormat,Vector3} from 'three'
import {growLimbs,bindLimbs,createLimbMotion} from '../limbs.js'
import {limbNodes,bodyNodes} from '../limbs-node.js'
import {slots,leafSlots} from './shoots.js'

// Eight leaves per kind of shoot that lie far apart stand for all of it.
function outline(data,variant){
  const list=[],o=variant*slots*12
  for(let i=0;i<leafSlots;i++){
    const k=o+12*i,l=.5*data[k+8]
    if(!(l>0))continue
    const [x,y,z,w]=data.subarray(k+4,k+8)
    list.push([data[k]+l*2*(x*y-w*z),data[k+1]+l*(1-2*(x*x+z*z)),data[k+2]+l*2*(y*z+w*x)])
  }
  const out=[list.reduce((a,b)=>b[1]>a[1]?b:a)]
  while(out.length<8&&out.length<list.length)out.push(list.reduce((a,b)=>gap(b,out)>gap(a,out)?b:a))
  return out
}
const gap=(p,list)=>Math.min(...list.map(q=>(p[0]-q[0])**2+(p[1]-q[1])**2+(p[2]-q[2])**2))

/** The limbs of a grown tree. Runs in the worker, next to the growth. */
export function rigTree(nodes,packets,count,shoots,{reach,solid}){
  const shapes=new Map(),list=[]
  for(let i=0;i<count;i++){
    const p=packets.subarray(12*i,12*i+12),[x,y,z,w]=p.subarray(4,8)
    if(!shapes.has(p[8]))shapes.set(p[8],outline(shoots.data,p[8]))
    list.push({at:[p[0],p[1],p[2]],points:p[1]>reach+2?[[p[0],p[1],p[2]]]:shapes.get(p[8]).map(([a,b,c])=>{
      const u=2*(y*c-z*b),v=2*(z*a-x*c),t=2*(x*b-y*a)
      return [p[0]+p[3]*(a+w*u+y*t-z*v),p[1]+p[3]*(b+w*v+z*u-x*t),p[2]+p[3]*(c+w*t+x*v-y*u)]
    })})
  }
  return growLimbs(nodes,{reach,solid,shoots:list})
}
/** Name the limb of every vertex, twig and side shoot of one level of wood. */
export function limbWood(rig,wood){
  if(!rig)return wood
  const pairs=points=>{
    const out=new Float32Array(points.length/6)
    bindLimbs(rig,points,{stride:12}).forEach((v,i)=>{out[2*i]=v})
    bindLimbs(rig,points,{stride:12,offset:4}).forEach((v,i)=>{out[2*i+1]=v})
    return out
  }
  wood.limb=bindLimbs(rig,wood.position)
  // Grass, soil and fallen leaves never hang on a limb.
  if(wood.graft)for(let i=0;i<wood.limb.length;i++)if(wood.graft[3*i+2]<-.5)wood.limb[i]=0
  if(wood.twigs)wood.twigLimbs=pairs(wood.twigs)
  if(wood.spurs)wood.spurLimbs=bindLimbs(rig,wood.spurs,{stride:12})
  return wood
}

/** Connects the bodies, the motion and the tables of one stand of trees. */
export function createSprung({trees,contacts,rows,packetCount,active=4,recovery}){
  const motion=createLimbMotion(trees.map(t=>t.limbs),{capacity:active,bodies:contacts.capacity,recovery})
  const limbs=limbNodes(motion),bodies=bodyNodes(contacts.capacity)
  const table=(width,height)=>{
    const t=new DataTexture(new Float32Array(width*height),width,height,RedFormat,FloatType)
    t.minFilter=t.magFilter=NearestFilter;t.generateMipmaps=false;t.needsUpdate=true
    return t
  }
  const firsts=table(1,rows),packets=table(512,trees.length*packetCount/512)
  firsts.image.data.fill(-1)
  trees.forEach((t,i)=>t.limbs&&packets.image.data.set(t.limbs.shootLimb,i*packetCount))
  const plants=[],sample=Array.from({length:contacts.capacity},()=>({})),pose=new Matrix4(),inverse=new Matrix4(),lastGroup=new Matrix4().makeScale(0,0,0)
  const foot=new Vector3(),axis=new Vector3()
  let last=null
  return {nodes:{...limbs,bodies,rows:firsts,packets},state:motion.state,
    plant(row){
      const p={rig:trees[row.tree].limbs??null,inverse:new Float64Array(16),slot:-1,held:-1,row}
      row.plant=p;if(p.rig)plants.push(p)
    },
    update(seconds,world){
      if(!lastGroup.equals(world)){
        lastGroup.copy(world);inverse.copy(world).invert()
        for(const p of plants)pose.multiplyMatrices(world,p.row.bounds.pose).invert().toArray(p.inverse)
      }
      const n=contacts.count
      bodies.clear(n)
      const scale=inverse.getMaxScaleOnAxis()
      for(let i=0;i<n;i++){
        const s=contacts.sample(i,sample[i]),r=s.radius
        foot.set(s.x+s.up[0]*r,s.y+s.up[1]*r,s.z+s.up[2]*r).applyMatrix4(inverse)
        axis.fromArray(s.up).transformDirection(inverse)
        bodies.set(i,foot.x,foot.y,foot.z,axis.x,axis.y,axis.z,(s.height-2*r)*scale,r*scale)
      }
      const dt=last===null?0:Math.max(0,seconds-last);last=seconds
      if(motion.update(dt,sample,plants,n))limbs.upload()
      let changed=false
      for(const p of plants)if(p.held!==p.slot){p.held=p.slot;p.row.loose=p.slot<0?0:.7;changed=true}
      return changed
    },
    write(at,row){firsts.image.data[at]=row.plant.slot<0?-1:motion.slots[row.plant.slot].first},
    upload(){firsts.needsUpdate=true},
    dispose(){limbs.dispose();firsts.dispose();packets.dispose()}}
}
