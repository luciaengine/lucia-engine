// Geometry-side contract. Keep Three's node system out of ordinary builders.
export const roomKinds = ['medieval', 'renaissance', 'baroque', '19th-century', 'workshop', 'modern']
export const instanceStep = 0x9e3779

export function checkedRooms(rooms) {
  if (rooms != null && !rooms.isRoomMaterial) throw new TypeError('Pass a room material as rooms.')
  return rooms
}

export function roomKind(kind) {
  const index = roomKinds.indexOf(kind)
  if (index < 0) throw new RangeError('Choose a room kind from ' + roomKinds.join(', ') + '.')
  return index
}

// Use an assembly-local address, independent of triangulation, UV offsets and
// order of construction. All 24 bits survive transport in a float attribute.
function address(x, y, z) {
  return (Math.imul(Math.round(x * 1000), 73856093) ^ Math.imul(Math.round(y * 1000), 19349663) ^
    Math.imul(Math.round(z * 1000), 83492791)) & 0xffffff
}

// Take the address at the wall face. Opening a casement or setting its glass
// deeper in the reveal must not swap the occupants' belongings.
export function paneTag(opening, centre, open = false) {
  const id = opening.roomId ?? address(...centre)
  if (!Number.isInteger(id) || id < 0 || id > 0xffffff) throw new RangeError('Choose a roomId from 0 to 16777215.')
  const kind = opening.roomKind == null ? 0 : roomKind(opening.roomKind) + 1
  return [id, open ? -1 - kind : kind]
}

// Attach one window rectangle to the existing vertices, including clipped
// arches. xy is 0..1 from bottom left, z the address, w the optional kind.
// A negative w indicates an open casement with no glass across the opening.
export function markPane(batch, positions, start, left, right, height, [id, kind]) {
  const [x, y, z] = left, dx = right[0] - x, dz = right[2] - z, width2 = dx * dx + dz * dz
  const data = batch.roomPane ??= []
  for (let i = start; i < positions.length; i += 3) {
    const u = ((positions[i] - x) * dx + (positions[i + 2] - z) * dz) / width2
    const v = (positions[i + 1] - y - u * (right[1] - y)) / height
    data.push(u, v, id, kind)
  }
}

export function glazedFace(mesh, frame, o, line, zone, d, rooms, open = false) {
  if (!checkedRooms(rooms)) return mesh.face(frame, line, zone, { d })
  const tag = paneTag(o, frame.at(o.s, o.y).toArray(), open)
  // Use the borrowed material as the batch key. Unrelated glass (a painted
  // window or a door fanlight) can keep the original string zone.
  const batch = mesh.zone(rooms), start = batch.position.length
  batch.roomZone ??= zone
  mesh.face(frame, line, rooms, { d })
  const corner = side => frame.at(o.s + side * o.w / 2, o.y, d).toArray()
  markPane(batch, batch.position, start, corner(-1), corner(1), o.h, tag)
}
