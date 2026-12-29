import * as T from 'three/webgpu'
import {getHopPlan} from './hop-plan.js'
import {createCrop,cropProfiles} from './crops.js'
import {positive,finite} from './seed.js'

// A low-poly capped post and its lines share one instanced draw. Endpoints
// are the same local metre coordinates exposed to renderer-free consumers.
export function createHopYard(options={}){
  const {distance=22,extent=18,height=cropProfiles.hops.height,heightScaleAt}=options
  if(options.roots!=null)throw new RangeError('Use createCrop for individual hop bines')
  if(heightScaleAt!=null&&typeof heightScaleAt!=='function')throw new TypeError('heightScaleAt must be a function')
  // Cover the complete outer ring of planting tiles and half an 8 m
  // streaming step. The cords are already in row-major order.
  const layoutAt=(x,z,height)=>getHopPlan({...options,height,window:{x,z,radius:distance+11}})
  let plan=layoutAt(0,0,height)
  function scaleAt(x,z){
    const scale=heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1
    const {cords,posts,rowSpacing,pitch,height}=plan
    if(!cords.length)return Math.min(1,scale)
    const row=Math.floor(x/rowSpacing),index=Math.floor(z/pitch)
    const span=posts.at(-1).index-posts[0].index
    const line=cords[(row-cords[0].row)*span+index-cords[0].index]
    if(!line||line.row!==row||line.index!==index)return Math.min(1,scale)
    // A convex slope can lift a crown above the grade between two posts.
    const available=line.tie[1]-line.foot[1]-.025
    return Math.min(1,available/height,scale)
  }
  const stand=createCrop({...options,species:'hops',trainingLines:true,
    jitter:options.jitter??.6,clearance:cropProfiles.hops.rootGap,heightVariation:0,heightScaleAt:scaleAt})
  const {group}=stand
  group.name='Hop yard'
  const material=new T.MeshStandardMaterial({roughness:.89})
  const geo=new T.CylinderGeometry(.935,1,1,5,1)
  const a=new T.Vector3(),v=new T.Vector3(),s=new T.Vector3()
  const y=new T.Vector3(0,1,0),q=new T.Quaternion(),m=new T.Matrix4(),color=new T.Color()
  let ax=0,az=0,frame,disposed=false
  function member(start,end,radius,tint){
    a.fromArray(start)
    v.fromArray(end).sub(a)
    const length=v.length()
    s.set(radius,length,radius)
    a.addScaledVector(v,.5)
    q.setFromUnitVectors(y,v.normalize())
    frame.setMatrixAt(frame.count,m.compose(a,q,s))
    frame.setColorAt(frame.count++,color.setHex(tint))
  }
  function rebuild(next){
    plan=next
    const capacity=plan.posts.length+plan.wires.length+plan.cords.length
    if(!frame||capacity>frame.instanceMatrix.count){
      if(frame){frame.removeFromParent();frame.dispose()}
      frame=new T.InstancedMesh(geo,material,Math.max(1,Math.ceil(capacity*1.14)))
      frame.name='Hop posts, load wires and strings'
      frame.castShadow=!!options.castShadow
      frame.receiveShadow=options.receiveShadow??true
      group.add(frame)
    }
    frame.count=0
    for(const {foot,top} of plan.posts)member(foot,top,.078,0x806244)
    for(const {start,end} of plan.wires)member(start,end,.014,0x504a3b)
    for(const {foot,tie} of plan.cords)member(foot,tie,.006,0x998365)
    frame.visible=frame.count>0
    if(frame.visible){
      frame.instanceMatrix.needsUpdate=frame.instanceColor.needsUpdate=true
      frame.computeBoundingSphere()
    }
  }
  rebuild(plan)
  const eye=new T.Vector3()
  return {...stand,
    get plan(){return plan},
    setHeight(meters){
      if(disposed||meters===plan.height)return
      rebuild(layoutAt(ax,az,positive(meters,'height')))
      stand.setHeight(meters)
    },
    update(camera,...args){
      if(disposed)return
      if(extent>distance){
        group.worldToLocal(camera.getWorldPosition(eye))
        const x=Math.round(eye.x/8)*8,z=Math.round(eye.z/8)*8
        if(x!==ax||z!==az){
          rebuild(layoutAt(x,z,plan.height))
          ax=x;az=z
        }
      }
      stand.update(camera,...args)
    },
    dispose(){
      if(disposed)return
      disposed=true
      frame.removeFromParent();frame.dispose();geo.dispose();material.dispose()
      stand.dispose()
    }}
}
