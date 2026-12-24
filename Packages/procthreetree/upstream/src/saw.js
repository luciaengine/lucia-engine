import { Vector3 } from 'three'

const { ceil, floor, hypot, max, min } = Math
const up = new Vector3(0, 1, 0)
// Slanted cuts face the opening view of the Studio.
const facing = new Vector3(0.3, 0, 1).normalize()

// Saws stems through at one height and takes away all that stood above. A limb
// is a grid of rings, so a stem can end at any of them: the rings below the cut
// stay in place and the last few slide down their own columns onto the plane.
// Detail levels, wind and exports then read a cut stem like any other limb.
//
// stems      limbs to cut where they cross the height
// everything cut every limb that crosses it, as on a shrub
// clear      take the side branches below the cut away as well
// landing    the end of each prop root that stands in the ground
// stubs      first of the dead stubs, which stay on a cleared trunk
// reach      share of the trunk's axis that its rings cover
export function saw(tree, { height, lean, stems, everything, clear, landing, stubs, reach }) {
  const { wood, grids, branches, tipCaps, tipPending, skin, joints, blades, placements } = tree
  const count = grids.length / 3
  const first = new Uint32Array(count + 1)
  for (let id = 0; id < count; id++)
    first[id + 1] = first[id] + (grids[3 * id] + 1) * (grids[3 * id + 1] + 1)
  // One record per vertex for the values that are kept apart from the mesh.
  const size = first[count]
  const chart = new Float32Array(3 * size),
    charted = new Uint8Array(size),
    young = new Float32Array(size)
  for (let i = 0; i < joints.length; i += 4) {
    charted[joints[i]] = 1
    for (let k = 0; k < 3; k++) chart[3 * joints[i] + k] = joints[i + 1 + k]
  }
  for (let i = 0; i < size; i++) young[i] = skin[i] ?? 0
  const { pos } = wood
  const fields = [[pos, 3], [wood.nor, 3], [wood.tint, 3], [wood.uv, 2], [chart, 3], [young, 1], [charted, 1]]

  const point = new Vector3()
  function centre(id, row, out = new Vector3()) {
    const cols = grids[3 * id + 1]
    out.set(0, 0, 0)
    for (let s = 0, i = 3 * (first[id] + row * (cols + 1)); s < cols; s++, i += 3)
      out.set(out.x + pos[i], out.y + pos[i + 1], out.z + pos[i + 2])
    return out.divideScalar(cols)
  }
  function girth(id, row, { x, y, z }) {
    const cols = grids[3 * id + 1]
    let sum = 0
    for (let s = 0, i = 3 * (first[id] + row * (cols + 1)); s < cols; s++, i += 3)
      sum += hypot(pos[i] - x, pos[i + 1] - y, pos[i + 2] - z)
    return sum / cols
  }
  const above = ({ centre: c, normal: n }, x, y, z) => n.x * (x - c.x) + n.y * (y - c.y) + n.z * (z - c.z)

  // Neighbouring stems are not cut at exactly the same level.
  const levelOf = (id) => height + (id && min(0.02, 0.04 * height) * (((id * 0.618034) % 1) - 0.5))
  const last = new Int32Array(count).fill(-1),
    cuts = new Map(),
    turned = new Set()
  // Girth of the trunk before its last rings move.
  const whole = Array.from({ length: grids[0] + 1 }, (_, row) => girth(0, row, centre(0, row)))
  for (let id = 0; id < count; id++) {
    const host = branches[3 * id],
      role = landing.get(id)
    if (role || host < 0) {
      // Roots stay. Stilts and pillars end at the cut, like the stem they carry.
      last[id] = grids[3 * id]
      if (role === 'down' && centre(id, 0).y > height) turn(id)
      if (!role) lower(id)
      else if (role !== 'up') section(id)
      continue
    }
    if (id && (last[host] < 0 || emerges(id, host))) continue
    const stem = !id || stems.has(id) || (host === 0 && grids[3 * id + 2] === 1 && leads(id))
    if (clear && !stem && id < stubs) continue
    last[id] = grids[3 * id]
    if (stem || everything) section(id)
  }

  // Hanging stilts are cut free of the stem. Turn the grid of one round, so that
  // it rises from the ground like the others.
  function turn(id) {
    for (const [array, n] of fields)
      for (let i = first[id], j = first[id + 1] - 1; i < j; i++, j--)
        for (let k = 0; k < n; k++) {
          const kept = array[i * n + k]
          array[i * n + k] = array[j * n + k]
          array[j * n + k] = kept
        }
    turned.add(id)
  }

  // Suckers from the foot of the trunk and steep, stout forks count as stems.
  function leads(id) {
    const rows = grids[3 * id], extra = branches[3 * id + 2]
    const foot = centre(id, extra), tip = centre(id, rows)
    if (foot.y < 0.05 * tree.height) return true
    const row = min(grids[0], Math.round((branches[3 * id + 1] / reach) * grids[0]))
    const ring = min(rows, extra + ceil(0.3 * (rows - extra)))
    return tip.y - foot.y > 0.72 * tip.distanceTo(foot) &&
      girth(id, ring, centre(id, ring)) > 0.4 * whole[row]
  }

  // Does a branch leave its stem above the cut, or come out through it? Follow
  // it to the surface of the stem.
  function emerges(id, host) {
    const cut = cuts.get(host)
    if (!cut) return false
    if (ringOf(host, branches[3 * id + 1]) > cut.high) return true
    for (let row = 0; row <= grids[3 * id]; row++) {
      const { x, y, z } = centre(id, row, point)
      const radius = girth(id, row, point)
      if (above(cut, x, y, z) + radius > 0) return true
      point.sub(cut.centre)
      if (point.addScaledVector(cut.axis, -point.dot(cut.axis)).length() > 1.05 * cut.radius + radius) break
    }
    return false
  }

  // The crest of a root may stand higher than a very low cut.
  function lower(id) {
    const cut = cuts.get(0)
    if (!cut) return
    const { centre: c, normal: n, radius } = cut
    for (let i = 3 * first[id]; i < 3 * first[id + 1]; i += 3) {
      const x = pos[i] - c.x, z = pos[i + 2] - c.z
      const plane = max(0.35 * height, c.y - (n.x * x + n.z * z) / n.y)
      pos[i + 1] = min(pos[i + 1], plane - 0.004 + max(0, hypot(x, z) - 1.2 * radius))
    }
  }

  // Find where every column of a limb meets the plane, then end the grid there.
  function section(id) {
    const rows = grids[3 * id], stride = grids[3 * id + 1] + 1, start = first[id], level = levelOf(id)
    let row = 1
    while (row <= rows && centre(id, row, point).y <= level) row++
    if (row > rows) return
    const from = centre(id, row - 1), to = centre(id, row)
    const axis = to.clone().sub(from).normalize()
    const cut = { axis, normal: new Vector3(), centre: from.clone().lerp(to, max(0, level - from.y) / (to.y - from.y)) }
    const towards = facing.clone().applyAxisAngle(up, id && ((id * 0.381966) % 1) - 0.5)
    cut.radius = girth(id, row, to)
    const side = (r, s) => {
      const i = 3 * (start + r * stride + s)
      return above(cut, pos[i], pos[i + 1], pos[i + 2])
    }
    const ends = new Float64Array(stride)
    let low, high
    // A slant that runs into the ground or past the end of a stem is eased.
    for (let tilt = lean, fits = false; !fits; tilt = tilt > 0.02 ? tilt * 0.75 : 0) {
      cut.normal.copy(towards).multiplyScalar(tilt).add(up).normalize()
      // Saw a sprawling stem across rather than lengthwise.
      while (cut.normal.dot(axis) < 0.55) cut.normal.addScaledVector(axis, 0.2).normalize()
      fits = true
      for (let s = 0; s < stride; s++) {
        // Walk down or up the column to the first ring on the other side.
        const step = side(row, s) > 0 ? -1 : 1
        let r = row, f = side(r, s), g = f
        while (r + step >= 0 && r + step <= rows && (g = side(r + step, s)) > 0 === step < 0) {
          f = g
          r += step
        }
        const met = g > 0 === step > 0
        ends[s] = met ? r + (step * f) / (f - g) : r
        fits &&= met
      }
      fits ||= !tilt
    }
    low = high = ends[0]
    for (const end of ends) (low = min(low, end)), (high = max(high, end))
    const base = max(0, min(rows - 1, floor(low) - ceil((high - low) / 2)))
    const top = max(base + 1, ceil(high))
    for (const [array, n] of fields) {
      const old = array.slice((start + base * stride) * n, (start + (top + 1) * stride) * n)
      for (let r = 1; r <= top - base; r++)
        for (let s = 0; s < stride; s++) {
          const f = (r * (ends[s] - base)) / (top - base),
            k = min(top - base - 1, floor(f))
          const a = (k * stride + s) * n, b = a + stride * n
          const to = (start + (base + r) * stride + s) * n
          for (let i = 0; i < n; i++) array[to + i] = old[a + i] + (old[b + i] - old[a + i]) * (f - k)
        }
    }
    for (let i = start + (base + 1) * stride; i < start + (top + 1) * stride; i++) {
      point.fromArray(wood.nor, 3 * i).normalize().toArray(wood.nor, 3 * i)
      if (i < start + top * stride) continue
      point.fromArray(pos, 3 * i)
      point.addScaledVector(cut.normal, -above(cut, point.x, point.y, point.z)).toArray(pos, 3 * i)
    }
    last[id] = top
    centre(id, top, cut.centre)
    cuts.set(id, Object.assign(cut, { base, top, high, mean: ends.reduce((a, b) => a + b) / stride }))
  }

  // Ring of the grown limb at which a link was made.
  function ringOf(id, t) {
    const rows = grids[3 * id], extra = branches[3 * id + 2]
    const row = extra + (t / (id ? 1 : reach)) * (rows - extra)
    return turned.has(id) ? rows - row : row
  }
  // Where that link sits on the limb now.
  function along(id, t) {
    const cut = cuts.get(id)
    if (!cut && !turned.has(id)) return t
    let row = ringOf(id, t)
    if (cut && row > cut.base) row = cut.base + ((row - cut.base) * (cut.top - cut.base)) / max(1e-6, cut.mean - cut.base)
    const collar = collarOf(id)
    return max(0, min(1, (row - collar) / (last[id] - collar)))
  }
  const collarOf = (id) => (turned.has(id) || branches[3 * id + 2] >= last[id] ? 0 : branches[3 * id + 2])

  // Close the gaps. New places never lie behind the old ones.
  const ids = new Int32Array(count).fill(-1),
    place = new Int32Array(size).fill(-1)
  let limbs = 0, vertices = 0
  for (let id = 0; id < count; id++) {
    if (last[id] < 0) continue
    ids[id] = limbs++
    const end = first[id] + (last[id] + 1) * (grids[3 * id + 1] + 1)
    for (let i = first[id]; i < end; i++) place[i] = vertices++
  }
  for (const [array, n] of fields)
    for (let i = 0; i < size; i++)
      if (place[i] >= 0 && place[i] < i) for (let k = 0; k < n; k++) array[place[i] * n + k] = array[i * n + k]
  // Fans that are still to be drawn hold their place in the index, and the
  // roots its first part.
  const { idx } = wood, corners = 3 * wood.triangles
  const marks = tipPending.filter((tip) => tip.indexStart != null).map((tip) => [tip, 'indexStart'])
  if (tree.roots) marks.push([tree.roots, 'indexCount'])
  const moved = new Map(marks.map(([item, key]) => [item[key], 0]))
  let next = 0
  for (let i = 0; i <= corners; i += 3) {
    if (moved.has(i)) moved.set(i, next)
    if (i === corners) break
    const a = place[idx[i]], b = place[idx[i + 1]], c = place[idx[i + 2]]
    if (a < 0 || b < 0 || c < 0) continue
    idx[next++] = a
    idx[next++] = b
    idx[next++] = c
  }
  for (const [item, key] of marks) item[key] = moved.get(item[key])
  wood.count = vertices
  wood.triangles = next / 3
  joints.length = 0
  skin.length = vertices
  for (let i = 0; i < vertices; i++) {
    skin[i] = young[i]
    if (charted[i]) joints.push(i, chart[3 * i], chart[3 * i + 1], chart[3 * i + 2])
  }

  // Leaves go with their twig, or with the top of a cut stem.
  const leaf = new Vector3()
  const leaves = Uint8Array.from({ length: blades.length / 2 }, (_, i) => {
    const id = blades[2 * i], cut = cuts.get(id)
    if (clear || last[id] < 0) return 0
    if (!cut) return 1
    // An arching stem comes down again beyond the cut.
    placements.at(i, leaf)
    return +(ringOf(id, blades[2 * i + 1]) <= cut.high && above(cut, leaf.x, leaf.y, leaf.z) <= 0)
  })
  for (let i = 0; i < blades.length; i += 2) {
    blades[i + 1] = along(blades[i], blades[i + 1])
    blades[i] = ids[blades[i]]
  }

  // Every cut end gets a face. They must follow the order of the limbs.
  const pending = new Map(tipPending.map((tip) => [tip.id, tip]))
  const ends = [], starts = [], shape = [], links = [], caps = []
  tipPending.length = 0
  for (let id = 0, start = 0; id < count; id++) {
    const rows = last[id], host = branches[3 * id], cut = cuts.get(id)
    if (rows < 0) continue
    const [, cols, level] = grids.slice(3 * id, 3 * id + 3)
    const rim = start + rows * (cols + 1)
    if (cut) {
      const { normal, centre: center, radius } = cut
      const tipU = new Vector3(1, 0, 0).addScaledVector(normal, -normal.x).normalize()
      const face = { id: ids[id], rim, sides: cols, tipDir: normal, tipU, tipV: normal.clone().cross(tipU), center }
      tipPending.push(Object.assign(face, { phase: 0, tileHeight: 1, cut: id ? 'limb' : 'trunk' }))
      ends.push({ id: ids[id], start, rows, cols, collar: collarOf(id), centre: center, normal, radius })
    } else if (pending.has(id)) tipPending.push(Object.assign(pending.get(id), { id: ids[id], rim }))
    const free = turned.has(id) || host < 0
    starts.push(start)
    shape.push(rows, cols, level)
    links.push(free ? -1 : ids[host], free ? 0 : along(host, branches[3 * id + 1]), collarOf(id))
    caps.push(cut ? 2 : (tipCaps[id] ?? 0))
    start += (rows + 1) * (cols + 1)
  }
  const trunk = cuts.get(0)
  const left = trunk ? (reach * trunk.mean) / grids[0] : reach
  replace(grids, shape)
  replace(branches, links)
  replace(tipCaps, caps)
  // Rings and axis of a limb in its new place, without the collar.
  function limb(id, path) {
    const extra = branches[3 * id + 2], cols = grids[3 * id + 1], rows = grids[3 * id] - extra
    return { start: starts[id] + extra * (cols + 1), rows, segments: rows, sides: cols, cols, path: path.slice(0, rows + 1) }
  }
  return { ids, leaves, ends, limb, reach: left }
}
function replace(list, values) {
  list.length = 0
  for (const value of values) list.push(value)
}

// Keeps some of the leaves and closes the gaps in the lists that follow them.
// Returns the new place of each leaf, or -1.
export function pickLeaves({ foliage, blades, placements }, keep) {
  const count = blades.length / 2
  const places = new Int32Array(count).fill(-1)
  const vertices = foliage.count / count, corners = (3 * foliage.triangles) / count
  let next = 0
  for (let i = 0; i < count; i++) {
    if (!keep(i)) continue
    if (next < i) {
      for (const [key, n] of [['pos', 3], ['nor', 3], ['tint', 3], ['uv', 2]])
        foliage[key].copyWithin(next * vertices * n, i * vertices * n, (i + 1) * vertices * n)
      for (let k = 0; k < corners; k++) foliage.idx[next * corners + k] = foliage.idx[i * corners + k] - (i - next) * vertices
      blades[2 * next] = blades[2 * i]
      blades[2 * next + 1] = blades[2 * i + 1]
    }
    places[i] = next++
  }
  if (count) {
    foliage.count = next * vertices
    foliage.triangles = (next * corners) / 3
  }
  blades.length = 2 * next
  placements.pick(places)
  return places
}
