import { BufferGeometry, Color, Float32BufferAttribute, Matrix4, Quaternion, Vector3 } from 'three'
import { offset } from './frame.js'

// Coxa centres and femur/tibia lengths in the local 39 mm Carabus frame.
// One closed tapered profile serves all 18 moving segments in a single draw.
const rows = [
  [0.00846, -0.00431, 0.00343, 0.0085, 0.00785, 0.00225],
  [0.00248, -0.00464, 0.00385, 0.0105, 0.0096, 0.00265],
  [-0.0052, -0.00468, 0.00364, 0.0099, 0.0090, 0.00235],
]
const yAxis = new Vector3(0, 1, 0)

// Keep each species' original spurs and toes. Rotate the hip-to-toe axis
// and extend it to its sampled contact, preserving the cross-section.
export function makeLimbTransform() {
  const rest = new Vector3(), dest = new Vector3(), delta = new Vector3()
  const rotate = new Quaternion(), stretch = new Matrix4()
  return function limb(out, body, hip, toe, target) {
    rest.fromArray(toe).sub(hip)
    delta.subVectors(target, body.position)
    dest.set(delta.dot(body.forward), delta.dot(body.up), delta.dot(body.across)).sub(hip)
    const a = rest.length(), b = dest.length()
    if (Math.min(a, b) < 1e-10) return out.makeTranslation(hip.x, hip.y, hip.z)
    rest.multiplyScalar(1 / a)
    dest.multiplyScalar(1 / b)
    const { x, y, z } = rest
    const d = b / a - 1
    stretch.set(
      1 + x * x * d, x * y * d, x * z * d, 0,
      x * y * d, 1 + y * y * d, y * z * d, 0,
      x * z * d, y * z * d, 1 + z * z * d, 0,
      0, 0, 0, 1)
    rotate.setFromUnitVectors(rest, dest)
    return out.makeRotationFromQuaternion(rotate).multiply(stretch).setPosition(hip)
  }
}

export function legGeometry(coarse, tint) {
  const rings = coarse ? [[0, 1], [0.76, 0.63]]
    : tint ? [[-0.045,0.72],[0.012,1],[0.26,0.96],[0.77,0.63],[0.93,0.68],[0.98,0.38]]
    : [[-0.045, 0.67], [0.01, 1], [0.14, 0.90], [0.29, 0.98], [0.7, 0.64], [0.88, 0.52], [0.94, 0.57], [0.98, 0.36]]
  const n = tint ? (coarse ? 4 : 7) : coarse ? 5 : 9
  const positions = [0, -0.084, 0], colors = tint ? tint.clone().multiplyScalar(0.61).toArray() : [0.02, 0.013, 0.008], indices = []
  for (const [j, [v, r]] of rings.entries()) {
    const color = new Color(v < 0.13 ? 0x44332a : v < 0.87 ? 0x2a2119 : 0x513428)
    if (tint) color.copy(tint).multiplyScalar(v < 0.13 ? 1.15 : v < 0.87 ? 0.92 : 1.07)
    for (let k = 0; k < n; k++) {
      const a = k * 2 * Math.PI / n
      positions.push(r * Math.cos(a), v, r * Math.sin(a))
      colors.push(color.r, color.g, color.b)
      const i = 1 + j * n + k, next = 1 + j * n + (k + 1) % n
      if (j === 0) indices.push(0, i, next)
      else indices.push(i - n, i, next, i - n, next, next - n)
    }
  }
  const end = positions.length / 3
  positions.push(0, 1, 0)
  if (tint) colors.push(tint.r*0.68,tint.g*0.68,tint.b*0.68)
  else colors.push(0.019, 0.011, 0.006)
  for (let k = 0; k < n; k++) indices.push(end - n + k, end, end - n + (k + 1) % n)
  const geometry = new BufferGeometry()
  geometry.setAttribute('position', new Float32BufferAttribute(positions, 3))
  geometry.setAttribute('color', new Float32BufferAttribute(colors, 3))
  geometry.setIndex(indices)
  geometry.computeVertexNormals()
  return geometry
}

// A closed tapered tube with its terminal vertex exactly on the flower
// plane. It folds towards the thorax in flight and is omitted at range.
export function probeGeometry(length) {
  const geometry=legGeometry(false,new Color(0x392119))
  const p=geometry.attributes.position
  for (let i=0;i<p.count;i++) {
    const t=p.getY(i)
    p.setXYZ(i,length*(0.175*Math.sin(Math.PI*t)+0.041*p.getX(i)),
      -length*t,-length*0.041*p.getZ(i))
  }
  geometry.computeVertexNormals()
  return geometry
}

export function legWriter() {
  const hip = new Vector3(), knee = new Vector3(), ankle = new Vector3(), reach = new Vector3()
  const pole = new Vector3(), delta = new Vector3(), scale = new Vector3()
  const rot = new Quaternion(), m = new Matrix4()
  function segment(part, a, b, radius, inverse) {
    const length = delta.subVectors(b, a).length()
    if (length < 1e-10) throw new RangeError('Degenerate leg segment')
    rot.setFromUnitVectors(yAxis, delta.multiplyScalar(1 / length))
    scale.set(radius, length, radius)
    m.compose(a, rot, scale).premultiply(inverse)
    part.mesh.setMatrixAt(part.mesh.count++, m)
  }
  return function write(part, body, feet, inverse) {
    for (let i = 0; i < 6; i++) {
      const [x, y, z, thigh, shin, toe] = rows[i >> 1]
      const side = i % 2 ? 1 : -1
      const foot = feet[i]
      offset(hip, body, x, y, side * z)
      // The tarsal tip, not the centre of a proxy sphere, is the contact.
      delta.subVectors(hip, foot.position).projectOnPlane(foot.up).normalize()
      ankle.copy(foot.position).addScaledVector(delta, toe).addScaledVector(foot.up, 0.00094)
      const distance = reach.subVectors(ankle, hip).length()
      if (!(distance > 1e-8)) throw new RangeError('Foot at hip')
      reach.multiplyScalar(1 / distance)
      // Extend only past the reachable envelope, keeping the toe planted.
      const extension = Math.max(1, distance / (thigh + shin - 0.00022))
      const along = (distance ** 2 + extension ** 2 * (thigh ** 2 - shin ** 2)) / (2 * distance)
      const bend = Math.sqrt(Math.max(0, (thigh * extension) ** 2 - along ** 2))
      pole.copy(body.up).addScaledVector(body.across, side * 0.29)
        .addScaledVector(body.forward, (1 - (i >> 1)) * 0.21).projectOnPlane(reach).normalize()
      knee.copy(hip).addScaledVector(reach, along).addScaledVector(pole, bend)
      segment(part, hip, knee, 0.00106, inverse)
      segment(part, knee, ankle, 0.00072, inverse)
      segment(part, ankle, foot.position, 0.00049, inverse)
    }
  }
}

// Field rigs keep the source knee pole and measured segment lengths. Work
// in the body frame so metre-scale world coordinates never reach a joint.
export function fieldLegWriter(model) {
  const axis = new Vector3(), pole = new Vector3(), toe = new Vector3()
  const ankle = new Vector3(), knee = new Vector3(), delta = new Vector3(), footAxis = new Vector3()
  const dir = new Vector3(), right = new Vector3(), normal = new Vector3(), matrix = new Matrix4()
  const legs = model.joints.map((j,i)=>{
    const hip = model.parts.find(p=>p.limb===i).pivot
    const end = new Vector3().fromArray(model.feet[i])
    const bend = new Vector3().fromArray(j.knee), joint = new Vector3().fromArray(j.ankle)
    const upper = bend.distanceTo(hip), lower = bend.distanceTo(joint)
    axis.subVectors(joint,hip).normalize()
    const preferred = bend.clone().sub(hip).projectOnPlane(axis)
    if (preferred.lengthSq()<1e-14) preferred.set(0,1,Math.sign(hip.z)*0.4)
    return {hip,bend,joint,end,upper,lower,preferred:preferred.normalize(),
      offset:joint.clone().sub(end),tarsus:joint.distanceTo(end),radius:j.radius,girth:j.girth}
  })
  function segment(mesh,basis,a,b,r) {
    dir.subVectors(b,a)
    // Build an orthogonal cross-section without a quaternion or per-leg
    // allocation. The longitudinal column already carries the segment length.
    if (Math.abs(dir.y)>Math.abs(dir.z)) right.set(dir.y,-dir.x,0)
    else right.set(dir.z,0,-dir.x)
    right.setLength(r)
    normal.crossVectors(right,dir).setLength(r)
    matrix.makeBasis(right,dir,normal).setPosition(a).premultiply(basis)
    mesh.setMatrixAt(mesh.count++,matrix)
  }
  return function write(part,body,feet,basis) {
    for (let i=0;i<legs.length;i++) {
      const {hip,bend,joint,end,upper,lower,preferred,offset,tarsus,radius,girth}=legs[i]
      if (feet) {
        const f=feet[i]
        delta.subVectors(f.position,body.position)
        toe.set(delta.dot(body.forward),delta.dot(body.up),delta.dot(body.across))
        normal.set(f.up.dot(body.forward),f.up.dot(body.up),f.up.dot(body.across))
        ankle.copy(toe).add(offset).addScaledVector(normal,offset.y).addScaledVector(yAxis,-offset.y)
        const reach=(upper+lower)*0.997
        if (ankle.distanceToSquared(hip)>reach*reach) {
          // Roll over the last foot joint first, without moving the toe.
          const gap=footAxis.subVectors(hip,toe).length()
          if (gap>1e-10) {
            footAxis.multiplyScalar(1/gap)
            const projection=Math.min(tarsus,(gap*gap+tarsus*tarsus-reach*reach)/(2*gap))
            pole.subVectors(ankle,toe).projectOnPlane(footAxis).normalize()
            ankle.copy(toe).addScaledVector(footAxis,projection)
              .addScaledVector(pole,Math.sqrt(Math.max(0,tarsus*tarsus-projection*projection)))
          }
        }
        const d=axis.subVectors(ankle,hip).length()
        if (!(d>1e-10)) throw new RangeError('Degenerate leg target')
        axis.multiplyScalar(1/d)
        // Preserve a small bend at the reach limit. Extension is confined
        // to the affected leg when terrain exceeds its natural envelope.
        const extension=Math.max(1,d/reach)
        const along=(d*d+(upper*upper-lower*lower)*extension*extension)/(2*d)
        const height=Math.sqrt(Math.max(0,upper*upper*extension*extension-along*along))
        pole.copy(preferred).projectOnPlane(axis).normalize()
        knee.copy(hip).addScaledVector(axis,along).addScaledVector(pole,height)
      } else {
        toe.copy(end)
        ankle.copy(joint)
        knee.copy(bend)
      }
      segment(part.mesh,basis,hip,knee,radius*girth)
      segment(part.mesh,basis,knee,ankle,radius*0.79)
      segment(part.mesh,basis,ankle,toe,radius*0.50)
    }
  }
}
