import { X, Y, Z } from '../math.js'
import { tubMeasures, tubPose } from '../cooperage-plans.js'

// Coopered vessels that stand outside a house or an orangery. Fronts face +Z.
const signs=[-1,1]
export const specs = {
  // Tub for a small tree, carried by two iron rings on a pair of poles.
  treeTub: {family:'garden',size:[.776,.64,.728],measures:{...tubMeasures}},
  // Upright cask without its upper head on two bearers, with a wooden spigot.
  rainBarrel: {family:'garden',size:[.72,1.11,.795],state:{fill:.8},
    measures:{base:.15,height:.96,bilge:.36,head:.305,wall:.024,floor:.04,tap:.13,capacity:285}},
}
/** Outer radius of the barrel at a height above its foot. */
export const swell=(m,y)=>m.head+(m.bilge-m.head)*(1-(2*y/m.height-1)**2)
const poses = {
  treeTub:tubPose,
  rainBarrel(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    rigs.water=rigs.fixed
    const top=m.base+m.height
    for (const x of signs) for (const z of signs) contact('bearer.'+x+'.'+z,[x*.2,0,z*.32],'fixed',.05)
    result.level=m.base+m.floor+state.fill*(m.height-m.floor-.05)
    result.litres=state.fill*m.capacity
    // A downpipe ends above this point, a can stands below the spigot.
    anchor('inlet','fill',[0,top,-.12],'fixed',Y,Z)
    anchor('spigot','outlet',[0,m.base+m.tap-.03,.41],'fixed',[0,-1,0],Z)
    anchor('rim','hand',[0,top,m.head-.012],'fixed',Y,X)
    surface('rim',[0,top,0],[2*m.head,2*m.head])
    for (const x of signs) box('bearer.'+x,[x*.2,m.base/2,0],[.12,m.base,.76])
    box('cask',[0,m.base+m.height/2,0],[2*m.bilge,m.height,2*m.bilge])
    box('spigot',[0,m.base+m.tap,.38],[.10,.10,.12])
    access(.7,1.2)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown orangery object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
