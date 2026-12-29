import { workshop } from './frame.js'
import { markRigDynamic } from '../rigGroup.js'

// The wall is a polygonal loft, including in the low mesh. Interpolate the
// actual rings and orient the water in the same frame as the stave seams.
const thickness=.004, overlap=.0022
const tint=0x456567
function surface(barrel,fill,center,points){
  const {base,height,innerRadii,sides,axis}=barrel
  const t=fill*(innerRadii.length-1),i=Math.floor(t)
  const radius=innerRadii[i]+(innerRadii[i+1]-innerRadii[i])*(t-i)
  center.y=base.y+height*fill
  for(let j=0;j<sides;j++){
    const a=2*Math.PI*j/sides,x=Math.cos(a)*radius,z=Math.sin(a)*radius
    const p=points[j]
    p.x=base.x+axis.x*x-axis.z*z
    p.y=center.y
    p.z=base.z+axis.z*x+axis.x*z
  }
  return radius+overlap
}
const polygon=n=>Array.from({length:n},()=>({x:0,y:0,z:0}))

export function barrelWater(f,barrel){
  f.plan.barrel=barrel
  const {base,fill,sides}=barrel
  if(fill<=.06)return
  const center=barrel.waterCenter={...base},points=f.plan.waterline=polygon(sides)
  const radius=surface(barrel,fill,center,points)
  f.tube('water',[[0,center.y-thickness,0],[0,center.y,0]],radius,tint,'water',sides,radius,[1,0,0])
}

/** A local-space view sharing the fixed meshes. Only the water transform
 * changes. It also works when the source was built empty. */
export function createRainBarrelRig(model){
  const {plan,group:source}=model??{},barrel=plan?.barrel
  if(plan?.kind!=='rainBarrel'||!source?.isGroup||!barrel||
    ![14,28].includes(barrel.sides)||!Array.isArray(barrel.innerRadii)||
    ![4,9].includes(barrel.innerRadii.length)||!Number.isFinite(barrel.fill)||
    barrel.fill<0||barrel.fill>.94||!barrel.axis||!barrel.base)
    throw new TypeError('Use a rain barrel built with buildStructure.')
  const {sides,base,axis}=barrel
  const group=source.clone(false)
  const original=source.children.find(m=>m.name==='water')
  const template=workshop('water',[{x:-.5,z:0},{x:.5,z:0}],{})
  template.tube('water',[[0,-thickness,0],[0,0,0]],1,tint,'water',sides,1,[axis.x,0,axis.z])
  const [water]=template.finish().group.children
  const geometry=water.geometry,ownedMaterial=original?null:water.material
  if(original){
    water.material.dispose()
    water.material=original.material
    water.layers.mask=original.layers.mask
    water.castShadow=original.castShadow
    water.receiveShadow=original.receiveShadow
    water.renderOrder=original.renderOrder
  }
  for(const child of source.children)if(child!==original)group.add(child.clone(false))
  group.add(water)
  markRigDynamic(group)
  const center={...base},points=polygon(sides),empty=[]
  let fill,disposed=false
  function setFill(value){
    if(disposed)throw new Error('The rain barrel rig has been disposed.')
    if(!Number.isFinite(value)||value<0||value>.94)throw new RangeError('Fill must be between 0 and 0.94.')
    if(value===fill)return
    fill=value
    water.visible=fill>.06
    if(!water.visible)return
    const radius=surface(barrel,fill,center,points)
    water.scale.set(radius,1,radius)
    water.position.copy(center)
  }
  function dispose(){
    if(disposed)return
    disposed=true
    group.removeFromParent()
    geometry.dispose()
    ownedMaterial?.dispose()
  }
  setFill(barrel.fill)
  return {group,get fill(){return fill},get waterCenter(){return water.visible?center:null},
    get waterline(){return water.visible?points:empty},setFill,dispose}
}
