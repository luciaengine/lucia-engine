import { Vector3 } from 'three'

const radians = degrees => degrees * Math.PI / 180
const vector = point => new Vector3(point.x, point.y, point.z)
const plain = point => ({ x: point.x, y: point.y, z: point.z })

function checkedAngle(value, name, maximum) {
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite ' + name + '.')
  if (value < 0 || value > maximum) throw new RangeError('Choose ' + name + ' between 0 and ' + maximum + '.')
  return value
}

function boundsOf(points, padding = 0) {
  const min = new Vector3(Infinity, Infinity, Infinity), max = new Vector3(-Infinity, -Infinity, -Infinity)
  for (const point of points) {
    min.min(point)
    max.max(point)
  }
  min.addScalar(-padding)
  max.addScalar(padding)
  return { min: plain(min), max: plain(max) }
}

function union(...boxes) {
  const min = new Vector3(Infinity, Infinity, Infinity), max = new Vector3(-Infinity, -Infinity, -Infinity)
  for (const box of boxes) {
    if (!box) continue
    min.min(vector(box.min))
    max.max(vector(box.max))
  }
  return { min: plain(min), max: plain(max) }
}

function cornersOf(bounds) {
  if (!bounds) return []
  const { min, max } = bounds
  return [
    new Vector3(min.x, min.y, min.z), new Vector3(max.x, min.y, min.z),
    new Vector3(min.x, max.y, min.z), new Vector3(max.x, max.y, min.z),
    new Vector3(min.x, min.y, max.z), new Vector3(max.x, min.y, max.z),
    new Vector3(min.x, max.y, max.z), new Vector3(max.x, max.y, max.z),
  ]
}

function rotate(point, pivot, axis, angle) {
  return point.clone().sub(pivot).applyAxisAngle(axis, radians(angle)).add(pivot)
}

function moved(points, joint, angle, turn) {
  if (!Array.isArray(points)) return points
  if (turn?.isMatrix4) return points.map(point => vector(point).applyMatrix4(turn))
  const pivot = vector(joint.pivot), axis = vector(joint.axis).normalize()
  return points.map(point => rotate(vector(point), pivot, axis, angle - joint.angle))
}

function panelCollider(points, thickness = .012) {
  if (!points?.length) return null
  let normal = vector(points[1]).sub(vector(points[0]))
    .cross(vector(points[2]).sub(vector(points[0])))
  if (normal.lengthSq() < 1e-12) normal = new Vector3(0, 1, 0)
  else normal.normalize()
  const half = thickness / 2
  const volume = points.flatMap(point => [
    vector(point).addScaledVector(normal, half), vector(point).addScaledVector(normal, -half),
  ])
  return boundsOf(volume, .003)
}

export function updateDoorClearance(door, angle=door?.angle??0) {
  if(!Number.isFinite(door?.width))throw new TypeError('Expected a measured greenhouse door.')
  const resolved=checkedAngle(angle,'doorAngle',95)
  const a=radians(resolved),width=door.width,span=door.leafWidth??width
  const overlap=(span-width)/2
  // The door fits over the clear opening. Project its latch stile, including
  // the depth of the section, back onto the width between the two jambs.
  const covered=(span-.01)*Math.max(0,Math.cos(a))+.0275*Math.sin(a)-overlap
  const leafProjection=Math.min(width,Math.max(0,covered))
  return {angle:resolved,openingWidth:width,leafProjection,clearWidth:width-leafProjection}
}

function doorClearance(door, angle, corners) {
  const samples = Math.max(1, Math.ceil(angle / 5))
  const swept = Array.from({ length: samples + 1 }, (_, index) => {
    const sampleAngle = angle * index / samples
    return (door.restCorners ?? corners).map(point => rotate(vector(point), vector(door.pivot), vector(door.axis), sampleAngle))
  })
  return {
    ...(door.clearance ?? {}),
    ...updateDoorClearance(door,angle),
    bounds: boundsOf(corners, .045),
    colliderBounds: boundsOf(corners, .045),
    sweptBounds: boundsOf(swept.flat(), .045),
    swingPath: swept.map(points => plain(points[1])),
  }
}

/**
 * Return the requested greenhouse door pose without mutating its plan data.
 * `turn` maps the built pose to the requested angle; without it the same
 * hinge transform is computed from the current and target angles.
 */
export function doorPose(door, angle, turn) {
  if (!door || typeof door !== 'object') throw new TypeError('Expected a greenhouse door plan.')
  const resolved = checkedAngle(angle, 'doorAngle', 95)
  if (!door.corners || !door.pivot || !door.axis) return { ...door, angle: resolved }
  const corners = moved(door.corners, door, resolved, turn)
  const glazingCorners = moved(door.glazingCorners, door, resolved, turn)
  const obstruction = door.obstruction ? {
    ...door.obstruction,
    bounds: glazingCorners ? boundsOf(glazingCorners) : door.obstruction.bounds,
    colliderBounds: glazingCorners ? panelCollider(glazingCorners) : door.obstruction.colliderBounds,
  } : null
  const clearance = doorClearance(door, resolved, corners)
  keepCollider(clearance, door, resolved, turn)
  return {
    ...door,
    angle: resolved,
    corners: corners.map(plain),
    glazingCorners: glazingCorners?.map(plain) ?? door.glazingCorners,
    obstruction,
    clearance,
  }
}

// The built box covers parts beyond the corners. It is kept with its angle, so that
// a chain of poses turns that box and not the box round the box of the pose before.
function keepCollider(clearance, joint, angle, turn) {
  const colliderBounds = joint.clearance?.colliderBounds
  const built = joint.clearance?.builtCollider ?? (colliderBounds && { bounds: colliderBounds, angle: joint.angle })
  if (!built) return
  clearance.builtCollider = built
  clearance.colliderBounds = union(clearance.colliderBounds,
    // A given `turn` starts at the pose of `joint`; from the built pose only the hinge itself is known.
    boundsOf(moved(cornersOf(built.bounds), { ...joint, angle: built.angle }, angle, built.angle === joint.angle ? turn : undefined)))
}

function ventClearance(vent, angle, corners) {
  const rest = (vent.restCorners ?? corners).map(vector)
  const hingeCenter = points => points[0].clone().add(points[1]).multiplyScalar(.5)
  const freeCenter = points => points[2].clone().add(points[3]).multiplyScalar(.5)
  const horizontalSpan = points => {
    const hinge = hingeCenter(points), free = freeCenter(points)
    return Math.hypot(free.x - hinge.x, free.z - hinge.z)
  }
  const height = Math.max(corners[2].y - rest[2].y, corners[3].y - rest[3].y)
  return {
    ...(vent.clearance ?? {}),
    angle,
    height: Math.max(0, height),
    horizontalInset: Math.max(0, horizontalSpan(rest) - horizontalSpan(corners)),
    bounds: boundsOf(corners, .018),
    colliderBounds: boundsOf(corners, .018),
  }
}

/** Return the requested greenhouse roof vent pose without changing the source plan. */
export function ventPose(vent, angle, turn) {
  if (!vent || typeof vent !== 'object') throw new TypeError('Expected a greenhouse vent plan.')
  const resolved = checkedAngle(angle, 'ventAngle', 45)
  if (!vent.corners || !vent.pivot || !vent.axis) return { ...vent, angle: resolved }
  const corners = moved(vent.corners, vent, resolved, turn)
  const glazingCorners = moved(vent.glazingCorners, vent, resolved, turn)
  const obstruction = vent.obstruction ? {
    ...vent.obstruction,
    bounds: glazingCorners ? boundsOf(glazingCorners) : vent.obstruction.bounds,
    colliderBounds: glazingCorners ? panelCollider(glazingCorners) : vent.obstruction.colliderBounds,
  } : null
  const clearance = ventClearance(vent, resolved, corners)
  keepCollider(clearance, vent, resolved, turn)
  return {
    ...vent,
    angle: resolved,
    corners: corners.map(plain),
    glazingCorners: glazingCorners?.map(plain) ?? vent.glazingCorners,
    obstruction,
    clearance,
  }
}
