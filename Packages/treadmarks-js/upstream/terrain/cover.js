import { BufferGeometry, DoubleSide, Float32BufferAttribute } from 'three'
import { clamp, hash, profile, smooth } from './profiles.js'
import { bedHeight, containing, tile } from './soil.js'
import { instances } from './instances.js'
import { leafColours, leafGeometry, leafStages, species } from './leaves.js'
import { folds } from './folds.js'

// A tussock has a short shared crown, an erect centre and long outer
// blades that bow past the horizontal. The whole crown can be laid over.
function blades() {
  const pos = [], colour = [], triangles = []
  for (let b = 0; b < 11; b++) {
    const angle = b * 2.4 + hash(64, b, 41), x = Math.sin(angle), z = Math.cos(angle)
    const outer = Math.sqrt((b + .1) / 11)
    const length = (.51 + .67 * hash(56, b, 41)) * (1.05 - .22 * outer)
    const curve = outer * (.83 + 1.67 * hash(93, b, 88))
    const lean = outer * .33, roll = hash(22, b, 91) - .5, tint = .65 + .52 * hash(69, b, 58)
    for (let j = 0; j < 6; j++) {
      const t = j / 5, a = lean + t * curve
      const r = .108 * outer + length * (Math.cos(lean) - Math.cos(a)) / curve
      const y = length * (Math.sin(a) - Math.sin(lean)) / curve
      const w = .019 * (1.02 - t ** 1.7), drift = .152 * roll * t * t
      const k = pos.length / 3, h = roll * w * (1 + t)
      pos.push(r * x + (drift + w) * z, y + h, r * z - (drift + w) * x,
        r * x + (drift - w) * z, y - h, r * z - (drift - w) * x)
      const c = (.124 + t * 1.09) * tint
      colour.push(c, c, .76 * c, c * .84, c * .91, c * .61)
      if (j < 5) triangles.push(k, k + 1, k + 2, k + 1, k + 3, k + 2)
    }
  }
  const geo = new BufferGeometry()
  geo.name = 'Tussock'
  geo.setAttribute('position', new Float32BufferAttribute(pos, 3))
  geo.setAttribute('color', new Float32BufferAttribute(colour, 3))
  geo.setIndex(triangles)
  geo.computeVertexNormals()
  return geo
}

const tuftColours = [0x9b9b48, 0x82943c, 0x637b32, 0xb5a644, 0x98a555, 0x687a27]
const spacing = .2
const stride = 16

// Approximate the solid angle blocked by each nearby blade. Accumulate
// in integer units so that lifting and replacing a leaf is exactly
// reversible. Only the fine grids need individual contact occlusion.
function shelter(bed, count) {
  const grids = bed.levels.filter(g => g.step <= .012)
  if (!grids.length) return null
  const last = new Float64Array(count * 4)
  let bytes = last.byteLength
  for (const g of grids) {
    g.shade = new Int32Array(g.base.length)
    bytes += g.shade.byteLength
  }
  function shade(x, z, angle, amount, length, width) {
    const sn = Math.sin(angle), cs = Math.cos(angle)
    const a = length * .582, b = width + .004
    const radius = Math.max(a, b)
    for (let level = 0; level < grids.length; level++) {
      const g = grids[level], step = g.step
      const x0 = Math.max(0, Math.ceil((x - radius - g.x) / step))
      const x1 = Math.min(g.n, Math.floor((x + radius - g.x) / step))
      const z0 = Math.max(0, Math.ceil((z - radius - g.z) / step))
      const z1 = Math.min(g.m, Math.floor((z + radius - g.z) / step))
      if (x1 < x0 || z1 < z0) continue
      g.schedule.mesh = true
      for (let j = z0; j <= z1; j++) for (let i = x0; i <= x1; i++) {
        const dx = g.x + i * step - x, dz = g.z + j * step - z
        const u = (dx * sn + dz * cs) / a, v = (dx * cs - dz * sn) / b
        const d = 1 - u * u - v * v
        if (d <= 0) continue
        g.shade[j * g.w + i] += Math.trunc(amount * d)
        const tileId = Math.floor(j / tile) * g.tiles + Math.floor(i / tile)
        g.dirty[tileId] = 1
        g.bounds[tileId] = 0x7700
      }
    }
  }
  function place(id, kind, x, z, angle, length, breadth, lift, tier) {
    const k = id * 4, amount = Math.round((178 - tier * 24) * smooth(.019, 0, lift))
    if (last[k] === x && last[k + 1] === z && last[k + 2] === angle && last[k + 3] === amount) return
    const width = breadth * (kind === 3 ? .144 : kind === 2 ? .346 : .302)
    if (last[k + 3]) shade(last[k], last[k + 1], last[k + 2], -last[k + 3], length, width)
    if (amount) shade(x, z, angle, amount, length, width)
    last[k] = x
    last[k + 1] = z
    last[k + 2] = angle
    last[k + 3] = amount
  }
  function clear() {
    last.fill(0)
    for (let i = 0; i < grids.length; i++) grids[i].shade.fill(0)
  }
  return { place, clear, bytes }
}

function * layer(bed, group, options, count, leaf, flights) {
  const { centre = [0, 0], size = [4, 5], density, recovery = 7 } = options
  const seed = bed.seed + (leaf ? 23 : 109)
  const width = Math.ceil(size[0] / spacing), rows = Math.ceil(size[1] / spacing)
  const x0 = centre[0] - size[0] * .5, z0 = centre[1] - size[1] * .5
  const data = new Float64Array(count * stride)
  const heads = new Int32Array(width * rows).fill(-1), next = new Int32Array(count)
  const active = new Uint8Array(count)
  const order = new Uint16Array(count)
  // Blades carried off by a rolling body. The slot stays reserved for them.
  const away = leaf ? new Uint8Array(count) : null
  let used = 0, flying = 0, landed = 0, moving = false
  // Keep the large fresh blades apart in each of three shallow strata.
  // Projected overlaps across strata are deliberate. Old, darker blades
  // sit closest to the duff and transmit less light than dry upper ones.
  function reach(sn, cs, length, breadth, dx, dz) {
    const along = (dx * sn + dz * cs) * length * .485
    const across = (dx * cs - dz * sn) * breadth * .269
    return Math.sqrt(along * along + across * across)
  }
  function overlap(k, length, breadth, sn, cs, dx, dz) {
    const d = Math.max(.000001, Math.sqrt(dx * dx + dz * dz))
    const other = data[k + 5], a = data[k + 4]
    return (reach(sn, cs, length, breadth, dx, dz) +
      reach(Math.sin(a), Math.cos(a), other, other * data[k + 6], dx, dz)) / d - d
  }
  function crowded(x, z, col, row, height, length, widthScale, angle) {
    const sn = Math.sin(angle), cs = Math.cos(angle)
    for (let b = Math.max(0, row - 1); b <= Math.min(row + 1, rows - 1); b++)
      for (let a = Math.max(0, col - 1); a <= Math.min(col + 1, width - 1); a++)
        for (let j = heads[b * width + a]; j >= 0; j = next[j]) {
          const k = j * stride, dx = data[k] - x, dz = data[k + 1] - z
          const span = data[k + 5] + length, d2 = dx * dx + dz * dz
          if (d2 < span * span * .011) return true
          if (height === data[k + 14] && d2 < .25 * span * span &&
            overlap(k, length, length * widthScale, sn, cs, dx, dz) > .003) return true
        }
    return false
  }
  for (let attempt = 0; attempt < count * 8 && used < count; attempt++) {
    if (attempt % 200 === 199) yield
    const x = x0 + hash(attempt, 17, seed) * size[0]
    const z = z0 + hash(attempt, 39, seed) * size[1]
    if (density && hash(attempt, 164, seed) >= density(x, z, leaf ? 'leaves' : 'grass')) continue
    const g = containing(bed, x, z)
    if (!g) continue
    const col = Math.floor((x - x0) / spacing), row = Math.floor((z - z0) / spacing)
    const tier = Math.floor(hash(attempt, 384, seed) * 3)
    const length = (leaf ? .033 : .041) + hash(attempt, 6, seed) * (leaf ? .058 : .106)
    const yaw = hash(used, 14, seed) * Math.PI * 2
    const widthScale = leaf ? .68 + hash(used, 91, seed) * .51 : .87 + hash(used, 91, seed) * .31
    if (leaf && crowded(x, z, col, row, tier, length, widthScale, yaw)) continue
    const i = used++, k = i * stride, bin = row * width + col
    next[i] = heads[bin]
    heads[bin] = i
    data[k] = data[k + 2] = x
    data[k + 1] = data[k + 3] = z
    data[k + 4] = yaw
    data[k + 5] = length
    data[k + 6] = widthScale
    data[k + 7] = .027 + (leaf ? .129 : .33) * hash(i, 18, seed)
    data[k + 13] = hash(i, 169, seed)
    data[k + 14] = tier
    active[i] = 1
  }
  // Evaluate the host density before allocating any drawing resources.
  const surface = leaf ? yield * leafStages(seed) : { side: DoubleSide, vertexColors: true, roughness: .8 }
  const kinds = leaf ? Math.min(count, species.length) : 1
  const first = [], second = []
  for (let k = 0; k < kinds; k++) {
    const suffix = k ? ' ' + species[k] : ''
    const palette = leaf ? leafColours[k] : tuftColours
    const seats = Math.ceil((count - k) / kinds)
    first.push(instances(group, leaf ? leafGeometry(k, -1) : blades(), new bed.InstanceMaterial(surface),
      seats, palette, seed + 17 * k, leaf ? 'Leaf left' + suffix : 'Grass', leaf))
    if (leaf) second.push(instances(group, leafGeometry(k, 1), new bed.InstanceMaterial(surface),
      seats, palette, seed + 17 * k, 'Leaf right' + suffix, true))
  }
  const bent = leaf && bed.cell <= .012 ? folds(bed, group, count, first[0].mesh.geometry, surface) : null
  const pools = first.concat(second)
  const shade = leaf ? shelter(bed, count) : null
  // A local scuff should occupy contiguous upload ranges.
  for (let bin = 0, slot = 0; bin < heads.length; bin++)
    for (let i = heads[bin]; i >= 0; i = next[i]) order[i] = slot++

  // A blade can come down anywhere in the bed. Keep the original places.
  const home = leaf ? data.slice() : null
  const firstHeads = leaf ? heads.slice() : null, firstNext = leaf ? next.slice() : null
  let moved = false

  // Only an overlapping lower blade can prop another one up. .24 m covers
  // the largest pair plus the travel allowed from the original spatial bin.
  function pile(x, z, tier, length, breadth, sn, cs) {
    if (!tier) return 0
    const left = Math.max(0, Math.floor((x - x0 - .24) / spacing))
    const right = Math.min(width - 1, Math.floor((x - x0 + .24) / spacing))
    const start = Math.max(0, Math.floor((z - z0 - .24) / spacing))
    const end = Math.min(rows - 1, Math.floor((z - z0 + .24) / spacing))
    let lower = 0, middle = 0
    for (let row = start; row <= end; row++) for (let col = left; col <= right; col++) {
      for (let j = heads[row * width + col]; j >= 0; j = next[j]) {
        const k = j * stride
        if (data[k + 14] >= tier || data[k + 12] > 0 || away?.[j]) continue
        const dx = data[k + 2] - x, dz = data[k + 3] - z, span = .5 * (data[k + 5] + length)
        if (dx * dx + dz * dz >= span * span) continue
        const depth = overlap(k, length, breadth, sn, cs, dx, dz)
        const support = smooth(-.002, .008, depth) * (.00105 + .031 * data[k + 5]) * (1 - .86 * data[k + 8])
        if (data[k + 14]) middle = Math.max(middle, support)
        else lower = Math.max(lower, support)
      }
    }
    return lower + middle
  }

  function touched(g, x, z, length) {
    // At macro resolution the stem and opposite edge can be several tiles
    // away from the centre. Refit when a bank moves under either end.
    const r = length * .73, side = tile * g.step
    const left = Math.max(0, Math.floor((x - r - g.x) / side))
    const right = Math.min(g.tiles - 1, Math.floor((x + r - g.x) / side))
    const start = Math.max(0, Math.floor((z - r - g.z) / side))
    const end = Math.min(g.rows - 1, Math.floor((z + r - g.z) / side))
    for (let j = start; j <= end; j++) for (let i = left; i <= right; i++)
      if (g.recent[j * g.tiles + i]) return true
    return false
  }

  function affect() {
    const s = bed.shape
    const roll = leaf && s.dragged
    // Leaves cannot travel farther than 14 cm from their initial bin.
    const extra = s.r + s.half + .19
    const left = Math.max(0, Math.floor((Math.min(s.ax, s.x) - extra - x0) / spacing))
    const right = Math.min(width - 1, Math.floor((Math.max(s.ax, s.x) + extra - x0) / spacing))
    const start = Math.max(0, Math.floor((Math.min(s.az, s.z) - extra - z0) / spacing))
    const end = Math.min(rows - 1, Math.floor((Math.max(s.az, s.z) + extra - z0) / spacing))
    for (let row = start; row <= end; row++) for (let col = left; col <= right; col++) {
      for (let i = heads[row * width + col]; i >= 0; i = next[i]) {
        const k = i * stride
        if (leaf && (data[k + 12] > 0 || away[i])) continue
        const x = data[k + 2] - s.ax, z = data[k + 3] - s.az
        const u = z * s.dx - x * s.dz, v = x * s.dx + z * s.dz
        if (Math.abs(u) > s.r + .058 || v < -s.half - .062 || v > s.distance + s.half + .062) continue
        profile(s, u, v, 0, .003)
        const load = smooth(-.033, .018, s.border) * clamp(s.relief * s.weight * (roll ? 2.49 : 1.57))
        if (load < .012) continue
        const slide = Math.abs(s.slip)
        const sign = u < 0 ? -1 : 1
        // Material under the centre is pinned. The two flanks of a
        // rolling body act like wedges, catching the upper blades first.
        const shoulder = roll ? smooth(.073, .81, Math.abs(u) / s.r) : 0
        const along = .012 + .06 * slide + .017 * s.run + .028 * shoulder
        const sweep = sign * (.04 + .36 * s.r) * (1 - .5 * load + .61 * shoulder)
        const dx = s.dx * along - s.dz * sweep, dz = s.dz * along + s.dx * sweep
        if (leaf) {
          // A few blades catch the air at the shoulder. Keep their original
          // slots, colour, curl and both halves through lift and landing.
          const seed = data[k + 13]
          const previous = data[k + 8], tier = data[k + 14]
          const lift = (.4 + .25 * s.speed + .49 * slide + .51 * shoulder) * (1 - load) * load
          if (flying < flights && !data[k + 15] && lift > .115 && seed > .62 && tier > 0) {
            if (data[k + 12] < 0) landed--
            flying++
            data[k + 10] = (dx - s.dx * .04) * 2.6
            data[k + 11] = (dz - s.dz * .04) * 2.6
            data[k + 12] = .00001
          }
          // A rolling sole applies only the new load at each tick. Otherwise
          // a slow heel strike would repeatedly bulldoze the whole leaf pile.
          const impulse = Math.max(0, load - previous) + slide * .084 * load
          const shift = roll ? tier === 0 ? .135 : .272 + shoulder * (1.34 + seed) :
            tier === 0 ? .234 : 1.036 + seed * .862
          const a = data[k + 2] - data[k] + dx * shift * impulse
          const b = data[k + 3] - data[k + 1] + dz * shift * impulse
          const scale = .14 / Math.max(.14, Math.sqrt(a * a + b * b))
          const px = data[k] + a * scale, pz = data[k + 1] + b * scale
          if (containing(bed, px, pz)) {
            data[k + 2] = px
            data[k + 3] = pz
          }
          data[k + 4] += sign * impulse * (.92 + .65 * slide + shoulder * (1.45 + seed))
          data[k + 8] = Math.max(data[k + 8], load)
          const peak = data[k + 8]
          data[k + 9] = peak * (1 - peak) * (.86 + shoulder * 1.52)
          if (peak > .61 && seed < (roll ? .15 : .32) + .18 * slide && !data[k + 15])
            data[k + 15] = sign * (.091 + .30 * seed)
        } else {
          data[k + 8] = Math.max(data[k + 8], Math.sqrt(load))
          data[k + 9] = recovery * (.144 + .28 * load)
          // Shortest rotation from the resting azimuth. Unwind it as
          // the blade rises so the final recovery frame cannot snap.
          const turn = Math.atan2(dx, dz) - data[k + 4]
          data[k + 10] = Math.atan2(Math.sin(turn), Math.cos(turn))
          if (s.type === 'tyre') data[k + 11] = Math.max(data[k + 11], clamp(load * (slide - .26) * 1.49))
        }
        active[i] = 1
      }
    }
  }

  // How a blade lies at a place: on the soil, on lower blades, along the slope.
  const laid = { y: 0, tilt: 0, roll: 0, fold: 0, thin: 0, flat: 0, pileHeight: 0, near: 0, far: 0, l: 0, r: 0 }
  const shadeOf = (tier, load) => (.467 + .321 * tier) * (1 - .736 * smooth(.036, .788, load))
  function rest(g, k, x, z, angle, load, tier, out) {
    const length = data[k + 5], breadth = length * data[k + 6], base = bedHeight(g, x, z)
    const a = .421 * length, b = .217 * breadth, sn = Math.sin(angle), cs = Math.cos(angle)
    const near = at(g, x - sn * a, z - cs * a), far = at(g, x + sn * a, z + cs * a)
    const l = at(g, x - cs * b, z + sn * b), r = at(g, x + cs * b, z - sn * b)
    const contact = Math.max(0, .5 * (near + far) - base, .5 * (l + r) - base)
    out.flat = smooth(.2, .95, load)
    out.fold = data[k + 7] * (1 - load) + data[k + 9]
    out.tilt = clamp(Math.atan2(near - far, 2 * a), -.5, .5)
    out.roll = clamp(Math.atan2(r - l, 2 * b), -.39, .39)
    out.pileHeight = pile(x, z, tier, length, breadth, sn, cs)
    out.y = base + Math.min(.005, contact) + .00063 + out.pileHeight * (1 - out.flat * .86)
    out.thin = length * (.41 + .89 * data[k + 13]) * (1 - .8 * out.flat)
    out.near = near
    out.far = far
    out.l = l
    out.r = r
    return out
  }

  function unlink(i) {
    const k = i * stride
    const bin = Math.floor((data[k + 1] - z0) / spacing) * width + Math.floor((data[k] - x0) / spacing)
    if (heads[bin] === i) { heads[bin] = next[i]; return }
    let j = heads[bin]
    while (next[j] !== i) j = next[j]
    next[j] = next[i]
  }
  // Visit every intact blade whose centre the contact passed in this
  // tick, once. A visitor that returns true takes the blade off the bed.
  const blade = { id: 0, kind: 0, x: 0, y: 0, z: 0, yaw: 0, length: 0, breadth: 0, thin: 0, fold: 0, load: 0, tone: 1, r: 1, g: 1, b: 1 }
  function sweep(ax, az, x, z, breadth, visit) {
    const vx = x - ax, vz = z - az, d = Math.sqrt(vx * vx + vz * vz)
    if (!(d > 0)) return 0
    const dx = vx / d, dz = vz / d, half = breadth * .5, extra = half + .16
    const left = Math.max(0, Math.floor((Math.min(ax, x) - extra - x0) / spacing))
    const right = Math.min(width - 1, Math.floor((Math.max(ax, x) + extra - x0) / spacing))
    const start = Math.max(0, Math.floor((Math.min(az, z) - extra - z0) / spacing))
    const end = Math.min(rows - 1, Math.floor((Math.max(az, z) + extra - z0) / spacing))
    let taken = 0
    for (let row = start; row <= end; row++) for (let col = left; col <= right; col++) {
      for (let i = heads[row * width + col]; i >= 0;) {
        const following = next[i], k = i * stride
        const px = data[k + 2] - ax, pz = data[k + 3] - az
        const v = px * dx + pz * dz, u = pz * dx - px * dz
        if (!away[i] && v > 0 && v <= d && Math.abs(u) <= half && !data[k + 15] && data[k + 12] <= 0) {
          const g = containing(bed, data[k + 2], data[k + 3])
          if (g) {
            describe(g, i)
            if (visit(blade)) { take(i); taken++ }
          }
        }
        i = following
      }
    }
    return taken
  }
  function describe(g, i) {
    const k = i * stride, slot = order[i], index = Math.floor(slot / kinds), { mesh } = first[slot % kinds]
    const { y, thin, fold } = rest(g, k, data[k + 2], data[k + 3], data[k + 4], data[k + 8], data[k + 14], laid)
    const rgb = mesh.instanceColor.array, tone = Math.max(1 / 255, Math.min(1, shadeOf(data[k + 14], data[k + 8])))
    blade.id = i
    blade.kind = slot % kinds
    blade.x = data[k + 2]
    blade.y = y
    blade.z = data[k + 3]
    blade.yaw = data[k + 4]
    blade.length = data[k + 5]
    blade.breadth = data[k + 5] * data[k + 6]
    blade.thin = thin
    blade.fold = fold
    blade.load = data[k + 8]
    blade.tone = tone
    // The published colour still has the tone of the last update.
    const value = Math.max(1, first[slot % kinds].shade[index]) / 255
    blade.r = rgb[index * 3] / value
    blade.g = rgb[index * 3 + 1] / value
    blade.b = rgb[index * 3 + 2] / value
  }
  function take(i) {
    const k = i * stride, slot = order[i], kind = slot % kinds, index = Math.floor(slot / kinds)
    const x = data[k + 2], z = data[k + 3]
    if (data[k + 12] < 0) { landed--; data[k + 12] = 0 }
    away[i] = 1
    moved = true
    shade?.place(i, kind, x, z, data[k + 4], data[k + 5], data[k + 5] * data[k + 6], 1, data[k + 14])
    bent?.claim(slot, false)
    first[kind].pose(index, x, 0, z, 0, 0, 0, 1, 1, 1, true)
    second[kind].pose(index, x, 0, z, 0, 0, 0, 1, 1, 1, true)
  }
  const inside = (x, z) => x >= x0 && z >= z0 && x < x0 + width * spacing && z < z0 + rows * spacing && containing(bed, x, z)
  // The pose a carried blade will have once it lies here on top of the rest.
  function preview(i, x, z, yaw, load, out) {
    const k = i * stride, g = inside(x, z)
    if (!g) return null
    const spring = data[k + 9]
    data[k + 9] = load * .3
    rest(g, k, x, z, yaw, load, 2, laid)
    data[k + 9] = spring
    out.y = laid.y
    out.tilt = laid.tilt
    out.roll = laid.roll
    out.fold = laid.fold
    out.thin = laid.thin
    out.tone = Math.min(1, shadeOf(2, load))
    return out
  }
  function lay(i, x, z, yaw, load) {
    if (!away[i] || !inside(x, z)) return false
    const k = i * stride
    unlink(i)
    data[k] = data[k + 2] = x
    data[k + 1] = data[k + 3] = z
    data[k + 4] = yaw
    data[k + 8] = load
    data[k + 9] = load * .3
    data[k + 10] = data[k + 11] = data[k + 12] = 0
    data[k + 14] = 2
    const bin = Math.floor((z - z0) / spacing) * width + Math.floor((x - x0) / spacing)
    next[i] = heads[bin]
    heads[bin] = i
    away[i] = 0
    active[i] = 1
    return true
  }
  function giveBack(i) {
    const k = i * stride
    return lay(i, home[k], home[k + 1], home[k + 4], 0)
  }

  function update(seconds, countMotion = true, from = 0, to = used) {
    moving = false
    const rise = Math.exp(-3.1 * seconds / recovery)
    let pressed = 0, torn = 0
    for (let i = from; i < Math.min(to, used); i++) {
      if (away?.[i]) continue
      const k = i * stride
      let x = data[k + 2], z = data[k + 3], lift = 0, twist = 0
      if (leaf && data[k + 12] > 0) {
        const seed = data[k + 13]
        const phase = Math.min(1, data[k + 12] + seconds / (.31 + (seed - .62) * .63))
        const dt = seconds * (1 - phase)
        const a = x - data[k] + data[k + 10] * dt
        const b = z - data[k + 1] + data[k + 11] * dt
        const scale = .14 / Math.max(.14, Math.sqrt(a * a + b * b))
        const px = data[k] + a * scale, pz = data[k + 1] + b * scale
        if (containing(bed, px, pz)) {
          x = data[k + 2] = px
          z = data[k + 3] = pz
        }
        // The airborne blade flutters and loses forward speed through drag.
        const arc = 4 * phase * (1 - phase)
        lift = arc * (.028 + .132 * (seed - .62))
        twist = arc * Math.sin(phase * 12 + seed * 31)
        data[k + 4] += (.79 - seed) * 49 * dt
        data[k + 8] = .28
        data[k + 9] = .043 + .24 * arc
        data[k + 12] = phase
        if (phase === 1) {
          flying--
          landed++
          data[k + 12] = -1
        }
      }
      const g = containing(bed, x, z)
      if (!g) continue
      const t = Math.floor((z - g.z) / (tile * g.step)) * g.tiles + Math.floor((x - g.x) / (tile * g.step))
      if (data[k + 8] > .01) pressed++
      if (leaf ? data[k + 15] !== 0 : data[k + 11] > .25) torn++
      if (!active[i] && !g.recent[t] && !(leaf && g.step <= .012 && touched(g, x, z, data[k + 5]))) continue
      const base = bedHeight(g, x, z)
      const angle = data[k + 4], length = data[k + 5], slot = order[i]
      const widthScale = length * data[k + 6], bend = data[k + 7]
      let load = data[k + 8]
      if (leaf) {
        const tier = data[k + 14], split = data[k + 15]
        rest(g, k, x, z, angle, load, tier, laid)
        const { flat, fold, roll, thin, pileHeight, near, far, l, r } = laid
        const y = laid.y + lift, tilt = laid.tilt + twist, sn = Math.sin(angle), cs = Math.cos(angle)
        const gap = split * length * .53, tone = shadeOf(tier, load)
        const kind = slot % kinds, index = Math.floor(slot / kinds)
        shade?.place(i, kind, x, z, angle, length, widthScale, lift, tier)
        const left = first[kind], right = second[kind]
        left.stain(index, tone)
        right.stain(index, tone * (split ? .64 : 1))
        const rim = Math.max(Math.abs(near + far - 2 * base), Math.abs(l + r - 2 * base),
          base - near, base - far, base - l, base - r) > .0058
        const n = bent?.claim(slot, g.step <= .012 && !lift && data[k + 12] <= 0 && (load > .08 || rim)) ?? -1
        const wing = left.pose(index, x, y, z, tilt, angle, roll - fold, widthScale, thin, length, n >= 0)
        const other = right.pose(index, x + cs * Math.abs(gap) + sn * gap, y, z - sn * Math.abs(gap) + cs * gap,
          tilt, angle + split, roll + fold, widthScale * (split ? .79 : 1), thin, length * (split ? .81 : 1), n >= 0)
        if (n >= 0) bent.shape(n, index, left.mesh, right.mesh, wing, other, flat, pileHeight)
        active[i] = data[k + 12] > 0 ? 1 : 0
      } else {
        const intact = 1 - .908 * data[k + 11]
        const tilt = bend + (1.52 - bend) * load
        const yaw = angle + data[k + 10] * smooth(0, .34, load)
        first[0].pose(slot, x, base - .001, z, tilt, yaw, 0, widthScale * .75, length * intact,
          widthScale * (.831 - .69 * load))
        data[k + 9] = Math.max(0, data[k + 9] - seconds)
        if (!data[k + 9]) load *= rise
        data[k + 8] = load < .003 ? 0 : load
        active[i] = load > 0 ? 1 : 0
        if (load > 0) moving = true
      }
    }
    if (leaf) {
      bed.stats.foldedLeaves = pressed
      bed.stats.brokenLeaves = torn
      if (countMotion) {
        bed.stats.airborne += flying
        bed.stats.settled += landed
      }
    } else {
      bed.stats.bentGrass = pressed
      bed.stats.tornGrass = torn
    }
  }
  function at(g, x, z) {
    return bedHeight(containing(bed, x, z) ?? g, x, z)
  }
  return {
    affect, update, sweep, preview, lay, giveBack,
    get active() { return moving || flying > 0 },
    refit() { shade?.clear(); active.fill(1); update(0, false) },
    flush() {
      let total = bent?.flush() ?? 0
      for (let i = 0; i < pools.length; i++) total += pools[i].flush()
      return total
    },
    reset() {
      flying = landed = 0
      bent?.reset()
      shade?.clear()
      if (moved) {
        data.set(home)
        heads.set(firstHeads)
        next.set(firstNext)
        away.fill(0)
        moved = false
      }
      for (let i = 0; i < used; i++) {
        const k = i * stride
        data[k + 2] = data[k]
        data[k + 3] = data[k + 1]
        data[k + 4] = hash(i, 14, seed) * Math.PI * 2
        data.fill(0, k + 8, k + 13)
        data[k + 15] = 0
      }
      active.fill(1)
    },
    bytes: pools.reduce((bytes, p) => bytes + p.bytes, 0) + (bent?.bytes ?? 0) + (surface.map?.image.data.byteLength ?? 0) +
      (shade?.bytes ?? 0) + (leaf ? 2 : 1) * (heads.byteLength + next.byteLength + data.byteLength) + (away?.byteLength ?? 0) + active.byteLength + order.byteLength,
    dispose() {
      for (const pool of pools) pool.dispose()
      bent?.dispose()
      surface.map?.dispose()
    },
  }
}

export function * createCover(bed, group, options, flights) {
  const leaves = options.leaves ? yield * layer(bed, group, options, options.leaves, true, flights) : null
  let grass, built = false
  try {
    grass = options.grass ? yield * layer(bed, group, options, options.grass, false) : null
    // Lay every blade down once.
    for (const [cover, count] of [[leaves, options.leaves], [grass, options.grass]]) {
      for (let i = 0; cover && i < count; i += 200) { yield; cover.update(0, true, i, i + 200) }
    }
    built = true
  } finally { if (!built) { leaves?.dispose(); grass?.dispose() } }
  return {
    leaves,
    get active() { return !!(leaves?.active || grass?.active) },
    refit(rebase) { leaves?.refit(); if (rebase) grass?.refit() },
    stamp() { leaves?.affect(); grass?.affect() },
    reset() { leaves?.reset(); grass?.reset() },
    update(seconds) { leaves?.update(seconds); grass?.update(seconds) },
    flush() { return (leaves?.flush() ?? 0) + (grass?.flush() ?? 0) },
    bytes: (leaves?.bytes ?? 0) + (grass?.bytes ?? 0),
    dispose() { leaves?.dispose(); grass?.dispose() },
  }
}
