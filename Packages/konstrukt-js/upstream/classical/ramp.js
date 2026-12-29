import { measures } from '../limits.js'
// Stairs that bend: sections and balustrades along any line in space.
import { Matrix4, Vector3 } from 'three'
import { vaseBaluster } from './orders.js'

const up = new Vector3(0, 1, 0)

/**
 * Upright section [[d, y], ...], closed, moved along points in space. d points to the right of the travel; the section is listed
 * so that it climbs on the side of greater d. It stays upright on a slope, as the string and the rail of a stair do.
 */
export function sweep(mesh, line, section, zone = 'stone', { crease = 35 } = {}) {
  const n = line.length
  if (n < 2 || section.length < 3) throw new RangeError('A sweep needs two points and a section with an area.')
  const rings = line.map((p, i) => {
    const right = new Vector3().subVectors(line[Math.min(n - 1, i + 1)], line[Math.max(0, i - 1)]).setY(0).normalize().cross(up)
    return section.map(([d, y]) => p.clone().addScaledVector(right, d).add(new Vector3(0, y, 0)))
  })
  mesh.loft(rings, zone, { closed: true, crease })
  mesh.polygon(rings[0], zone); mesh.polygon([...rings[n - 1]].reverse(), zone)
  return mesh
}

/** Balustrade of vase balusters whose foot follows points in space. The balusters stay upright and turn with the line. */
export function rampBalustrade(mesh, line, { height = .95, depth = .24, width = .16, pitch = width * 1.3, zone = 'stone', cap = zone, detail = 'full' } = {}) {
  measures({ pitch }, .001, 100000)
  const far = [0], w = depth / 2, H = height
  for (let i = 1; i < line.length; i++) far.push(far[i - 1] + Math.hypot(line[i].x - line[i - 1].x, line[i].z - line[i - 1].z))
  const length = far.at(-1), body = H - .2, count = Math.floor(length / pitch)
  if (!(pitch >= width && count >= 1)) throw new RangeError('The balustrade needs room for at least one baluster.')
  if (body < width * 1.5) throw new RangeError('The balustrade is too low for its balusters.')
  sweep(mesh, line, [[w, 0], [w, .1], [-w, .1], [-w, 0]], zone)
  sweep(mesh, line, [[w * .85, H - .17], [w, H - .13], [w, H - .06], [-w, H - .06], [-w, H - .13], [-w * .85, H - .17]], zone)
  sweep(mesh, line, [[w * .8, H - .06], [w * 1.1, H - .045], [w * 1.1, H - .02], [w * .6, H], [-w * .6, H], [-w * 1.1, H - .02], [-w * 1.1, H - .045], [-w * .8, H - .06]], cap)
  for (let i = 0, k = 1; i < count; i++) {
    const s = length * (i + .5) / count
    while (far[k] < s) k++
    const a = line[k - 1], b = line[k], p = a.clone().lerp(b, (s - far[k - 1]) / (far[k] - far[k - 1]))
    // foot and head sink into plinth and rail, so no wedges are needed on a slope
    vaseBaluster(mesh, new Matrix4().makeRotationY(-Math.atan2(b.z - a.z, b.x - a.x)).setPosition(p.x, p.y + .06, p.z), { height: body, width, zone, detail })
  }
}
