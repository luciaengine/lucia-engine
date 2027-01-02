import {Matrix4} from 'three'
import {vec} from './stag-shape.js'

// Metres, +X forward, +Y up, -Z left. The poll is the origin of the
// skull, so the teeth, eye sockets and antler roots share a rigid frame.
export const poll=vec(.893,1.632,0),pitch=-.49
export const skull=new Matrix4().makeRotationZ(pitch).setPosition(poll)
export const face=(x,y,z=0)=>vec(x,y,z).applyMatrix4(skull)
export const eye=s=>face(.15,.021,.073*s)
export function eyeFrame(s) {
  const u=vec(.953,-.092,-.289*s).normalize()
  const n=vec(.29,.054,s*.953).projectOnPlane(u).normalize()
  return {u,v:vec().crossVectors(n,u).multiplyScalar(s),n}
}
export const ear=s=>face(.015,.039,.073*s)
export const earAxis=s=>vec(-.472,.514,.717*s).normalize()
export const chin=face(.092,-.069)
export const lip=face(.414,-.023)
export const dock=vec(-.658,1.158,0)

export const HEAD=11,JAW=12,EAR=13,EYE=15,LID=17,TAIL=21,LEG=23,WITHERS=43,THROAT=44,NAPE=53,IRIS=62,JOINTS=64
// Neck station where the skin of the cheek takes over from the neck.
export const COLLAR=6
// Dorsal and ventral edges with lateral radius in bind space, followed
// by the two edges at the water. Keep the uncompressed bind profile for
// the coat, the rigid skull attachments and the reach of the drinking pose.
export const neck=[
  [.457,1.305,.551,.671,.178, .457,1.305,.551,.671],
  [.487,1.32,.657,.731,.182, .578,1.278,.596,.663],
  [.529,1.392,.743,.819,.191, .701,1.194,.627,.647],
  [.573,1.471,.82,.955,.185, .807,1.065,.651,.625],
  [.616,1.552,.86,1.099,.17, .889,.932,.678,.571],
  [.659,1.626,.885,1.233,.15, .948,.783,.697,.512],
  [.714,1.679,.912,1.354,.121, .984,.652,.72,.455],
  [.778,1.699,.949,1.45,.099, .996,.553,.745,.403],
  [.837,1.708,.976,1.524,.076, .981,.462,.773,.366],
  [.91,1.682,.999,1.569,.044, .952,.374,.809,.342]
]

// In the alert carriage the throat fills out low over the brisket.
// Leave space for the angle of the jaw as the head turns across it.
export const alertPoll=vec(.966,1.514,0)
export const alertNeck=[
  neck[0],
  [.501,1.314,.701,.659,.189],
  [.555,1.356,.843,.681,.206],
  [.617,1.421,.889,.795,.213],
  [.674,1.483,.894,.918,.198],
  [.729,1.537,.916,1.038,.163],
  [.792,1.579,.948,1.156,.135],
  [.855,1.592,.992,1.271,.102],
  [.91,1.589,1.044,1.379,.077],
  [.983,1.564,1.072,1.451,.044]
]

// Shoulder or hip, elbow or stifle, carpus or hock, fetlock, hoof.
// The last two points distinguish the sloping pastern from the toe box.
export const legs=Array.from({length:4},(_,i)=>{
  const s=i%2?1:-1
  return i<2?
    [vec(.497,.949,s*.117),vec(.352,.699,s*.117),vec(.411,.389,s*.117),
      vec(.397,.125,s*.117),vec(.435,.044,s*.117)]:
    [vec(-.46,1.035,s*.127),vec(-.287,.733,s*.127),vec(-.557,.44,s*.127),
      vec(-.517,.125,s*.127),vec(-.478,.044,s*.127)]
})
