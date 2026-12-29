import { Euler, Quaternion, Vector3 } from 'three'
import { clamp, smooth } from './frame.js'
const {sqrt,max,abs,acos,sin,cos,atan2}=Math

// Round the corner between two constraints without changing the linear
// part of either curve. In particular a resting foot stays exactly still.
export function greater(a,b,width) {
  const x=max(0,width-abs(a-b))
  return max(a,b)+(x?x*x/(4*width):0)
}
const edge=.894,edgeAngle=acos(edge),slope=1/(edgeAngle*sqrt(1-edge*edge))
function cone(x) {
  if(x>edge)return edgeAngle/(1+slope*(x-edge))
  if(x< -edge)return Math.PI-edgeAngle/(1-slope*(x+edge))
  return acos(x)
}

// Palette entries always map bind space directly into posed animal space.
// End points remain coincident even at a folded elbow or a raised hock.
export function solver(matrices) {
  const euler=new Euler(),q=new Quaternion()
  const ref=new Vector3(),rot=new Vector3(),to=new Vector3(),from=new Vector3()
  const unit=new Vector3(1,1,1),stretch=new Vector3()
  function apply(id,anchor,target,scale=unit) {
    rot.copy(anchor).multiply(scale).applyQuaternion(q)
    ref.copy(target).sub(rot)
    return matrices[id].compose(ref,q,scale)
  }
  function delta(id,anchor,target,x=0,y=0,z=0,scale=unit) {
    q.setFromEuler(euler.set(x,y,z,'YXZ'))
    return apply(id,anchor,target,scale)
  }
  function segment(id,a,b,A,B) {
    from.subVectors(b,a)
    to.subVectors(B,A)
    const length=max(1e-6,to.length())/from.length()
    q.setFromUnitVectors(from.normalize(),to.normalize())
    return apply(id,a,A,stretch.setScalar(length))
  }
  // Stretch along the shaft only. Retargeted marker tracks can move
  // a joint a few millimetres without inflating the radius of its limb.
  const shift=new Vector3()
  function shaft(id,a,b,A,B) {
    from.subVectors(b,a)
    to.subVectors(B,A)
    const stretch=max(.000001,to.length())/from.length()-1
    q.setFromUnitVectors(from.normalize(),to.normalize())
    const m=matrices[id].makeRotationFromQuaternion(q),e=m.elements
    for(let i=0;i<3;i++){
      const d=stretch*from.getComponent(i)
      e[i*4]+=d*to.x
      e[i*4+1]+=d*to.y
      e[i*4+2]+=d*to.z
    }
    return m.setPosition(shift.copy(a).applyMatrix4(m).negate().add(A))
  }
  const axis=new Vector3(),pole=new Vector3()
  function elbow(a,b,c,A,C,B,front,side,rest,washing,sagittal=false,gather=0,marker=null,influence=0) {
    const ab=b.distanceTo(a),bc=c.distanceTo(b)
    axis.subVectors(C,A)
    const d=max(0.00001,axis.length())
    axis.divideScalar(d)
    const extension=clamp(d,Math.abs(ab-bc)+0.0001,ab+bc-0.0003)
    const along=(ab*ab-bc*bc+extension*extension)/(2*extension)
    const rise=sqrt(max(0,ab*ab-along*along))
    // At rest the folded knee points slightly away from the ribs.
    pole.set(front?-1:1,front?-0.12:-0.29,side*(0.058+0.32*rest)).projectOnPlane(axis).normalize()
    // A long rabbit hock can sweep through horizontal. Use the fixed
    // left/right bend side through that crossing, even when fully folded.
    if(sagittal) pole.set(front?axis.y:-axis.y,front?-axis.x:axis.x,side*.098)
      .projectOnPlane(axis).normalize()
    // Closing a pair of feeding hands moves the elbows around the
    // flanks. Keep the two pole directions on opposite sides of the chest.
    if(gather) pole.lerp(ref.set(.16,-.76,side*1.14),gather).projectOnPlane(axis).normalize()
    if(marker&&influence){
      // Project a knee/elbow marker onto the bend plane. Reject the
      // mirrored solution when the marker passes through the limb axis.
      ref.subVectors(marker,A).projectOnPlane(axis)
      ref.multiplyScalar(1/sqrt(ref.lengthSq()+.103*ab*ab))
      const w=.5*influence*(1+pole.dot(ref))
      pole.lerp(ref,w).normalize()
    }
    if(washing) pole.set(-0.6,-1,0.21).projectOnPlane(axis).normalize()
    B.copy(A).addScaledVector(axis,along*d/extension).addScaledVector(pole,rise)
  }
  // A perfectly straight two-link chain has a singular velocity at
  // full extension. Let the pastern extend first, then move the joint
  // inside the scapula or hip. The three bone lengths remain fixed.
  function extend(A,C,D,reach,shin) {
    const extended=A.distanceTo(C)/reach
    if(extended<=.873)return
    axis.subVectors(A,D).setLength(shin).add(D)
    C.lerp(axis,.896*smooth(.873,1.116,extended)).sub(D).setLength(shin).add(D)
    const ratio=A.distanceTo(C)/reach
    if(ratio>.911){
      const soft=.911+.077*(1-Math.exp(-((ratio-.911)/.077)))
      A.lerp(C,1-soft/ratio)
    }
  }
  // A lagomorph's long heel sweeps back below its hip as the paw comes
  // forward. Keep the ankle on the caudal arc of a circle about the pad.
  // Intersect that circle with the knee's reach limits by the cosine rule.
  // This avoids either folding through the hip or interpolating through a
  // zero-length direction on take-off. The pad is never repositioned.
  function hock(a,b,c,d,A,C,D,tilt,load=0) {
    const ab=b.distanceTo(a),bc=c.distanceTo(b),reach=ab+bc
    const x=A.x-D.x,y=A.y-D.y,z=c.z-d.z,dz=A.z-D.z-z
    const g2=x*x+y*y,r2=(d.x-c.x)**2+(d.y-c.y)**2
    const r=sqrt(r2),k=g2+r2+dz*dz,m=max(1e-10,2*sqrt(g2*r2))
    const folded=max(abs(ab-bc)+.239*reach,.839*bc)
    const fold=folded+load*(abs(ab-bc)+.079*reach-folded)
    const phi=atan2(x,y)
    const back=cone((k-(.944*reach)**2)/m)
    const minCosine=(k-fold**2)/m
    const front=cone(minCosine)-load*greater(0,minCosine-1,.12)*.534
    const sweep=-greater(-back,-greater(front,phi-tilt,.398-.248*load),.463)
    const angle=greater(-1.447,phi-sweep,.213)
    C.set(r*sin(angle),r*cos(angle),z).add(D)
    const ratio=A.distanceTo(C)/reach
    // A little pelvic travel handles the end of the range where the
    // arcs no longer intersect. Match both position and velocity.
    if(ratio>.922)A.lerp(C,1-(.922+.062*(1-Math.exp(-((ratio-.922)/.062))))/ratio)
  }
  return {delta,segment,elbow,shaft,extend,hock}
}
