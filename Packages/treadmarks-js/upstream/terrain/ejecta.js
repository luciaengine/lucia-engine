import { BufferGeometry, DataTexture, Float32BufferAttribute, IcosahedronGeometry, LinearFilter, LinearMipmapLinearFilter, OctahedronGeometry, RepeatWrapping } from 'three'
import { clamp, grain, hash, smooth } from './profiles.js'
import { bedHeight, containing, sample, tile, seatImpact } from './soil.js'
import { instances } from './instances.js'
import { autumn, leafGeometry, leafSurface } from './leaves.js'

const colours = {
  snow: [0xe8f2ff, 0xf6faff, 0xe4f0ff, 0xd9e9ff, 0xf8fdff],
  mud: [0x624c39, 0x554331, 0x67503a, 0x5c4936, 0x69543e],
  earth: [0x97633b, 0x95754e, 0x6a4831, 0x684025],
  sand: [0xe9ba78, 0xe7be86, 0xb87e43, 0xd79c60],
  wetSand: [0xb08056, 0xd4a065, 0xaa703f, 0x977347],
  leaves: autumn, grass: [0xb99f42, 0x788031, 0x68751f, 0x667835],
}
const stride = 15
const park = -10000

function skin(seed, clay, snow) {
  const size = 128
  const pixels = new Uint8Array(size * size * 4)
  for (let j = 0, k = 0; j < size; j++) for (let i = 0; i < size; i++, k += 4) {
    const v = clay ? clamp(121 + 136 * grain(i * .067, j * .083, seed) +
      116 * grain(i * .24, j * .27, seed + 2) + hash(i, j, seed) * 105, 32, 255) :
      snow ? 192 + hash(i, j, seed) * 41 + hash(i >> 2, j >> 2, seed) * 21 :
      152 + hash(i, j, seed) * 67 + hash(i >> 2, j >> 2, seed) * 35
    pixels[k] = pixels[k + 1] = pixels[k + 2] = v
    pixels[k + 3] = 255
  }
  const map = new DataTexture(pixels, size, size)
  map.wrapS = map.wrapT = RepeatWrapping
  map.generateMipmaps = true
  map.magFilter = LinearFilter
  map.minFilter = LinearMipmapLinearFilter
  map.needsUpdate = true
  return map
}

function grains(seed) {
  // A drifting volume breaks into separate motes even in macro shots.
  // Every mote has a three-dimensional silhouette, never a camera-facing disc.
  const source = new OctahedronGeometry(1, 0), p = source.attributes.position
  const positions = []
  for (let j = 0; j < 11; j++) {
    const x = hash(j, 1, seed) * 2 - 1
    const y = hash(j, 2, seed) * 1.7 - .85
    const z = hash(j, 3, seed) * 2.4 - 1.2
    const radius = .064 + .149 * hash(j, 4, seed)
    for (let k = 0; k < p.count; k++) positions.push(x + radius * p.getX(k),
      y + radius * .77 * p.getY(k), z + radius * p.getZ(k))
  }
  source.dispose()
  const geo = new BufferGeometry()
  geo.setAttribute('position', new Float32BufferAttribute(positions, 3))
  geo.computeVertexNormals()
  return geo
}

// A continuous closed section keeps its walls and underside attached
// even when most of the fragment sits below the bank.
function fracture(seed, snow, worn) {
  const pos = [], uv = [], colours = [], faces = []
  function point(x, y, z, value) {
    pos.push(x, y, z)
    uv.push(x * .29 + .17 * y + .49, z * .32 + .15 * y + .5)
    const light = snow ? .191 + .633 * value : value
    colours.push(light * (snow ? .932 : 1), light, light * (snow ? 1.098 : 1))
    return pos.length / 3 - 1
  }
  // A split cap has two cut planes and a chipped perimeter. Preserve
  // a narrow bevel at the top so that it catches a strip of light even
  // when the buried edge runs across a steep bank.
  function slab() {
    const rim = [[1,.13],[.93,.36],[.74,.44],[.68,.67],[.13,.77],[-.18,.74],
      [-.67,.51],[-.81,.24],[-.99,.17],[-.91,-.22],[-.53,-.66],[-.39,-.63],
      [.026,-.73],[.45,-.58],[.72,-.51],[.89,-.27]]
    const base = point(.047, -.89, -.03, .48), cap = point(-.111, .858, .115, 1.067)
    for (let i = 0; i < rim.length; i++) {
      const [x, z] = rim[i]
      const side = hash(i, 2, seed), cut = hash(i, 7, seed)
      const h = .831 + .167 * x - .209 * z - .24 * Math.max(0, .28 - x) + .18 * (cut - .5)
      const k = point(x * .78 - .078, -.61, z * .86, .51)
      const next = i === rim.length - 1 ? base + 2 : k + 5
      point(x - .046 * z, Math.min(h - .298, -.074 + .411 * side), z + .091 * x, .71 + .21 * side)
      point(.94 * x + .082 * z, h - .144, .94 * z - .064 * x, .77 + .17 * cut)
      const taper = .63 + .256 * side
      point(x * taper, h, z * taper, .94 + .151 * cut)
      point(.43 * x - .065, .4 * h + .448 + .113 * side, .39 * z + .061, .917 + .165 * side)
      for (let j = 0; j < 4; j++) {
        const a = k + j, b = next + j
        faces.push(a, a + 1, b, b, a + 1, b + 1)
      }
      faces.push(cap, next + 4, k + 4, base, k, next)
    }
  }
  // Lay a granular, tilted crust over an irregular plan. Rows span
  // the entire surface, avoiding facets converging on a common apex.
  function crust() {
    const w = worn ? 8 : 9, rows = worn ? 6 : 7
    const base = worn ? point(.119, -.926, -.117, .82) : point(0, -.81, 0, .73)
    const rim = []
    for (let j = 0; j < rows; j++) for (let i = 0; i < w; i++) {
      const u = 2 * i / (w - 1) - 1, v = 2 * j / (rows - 1) - 1
      const x = u * (.936 - .164 * v * v + .068 * v) + .13 * v + .136 * (hash(i, j, seed) - .5)
      const z = v * (.683 - .127 * u * u + .064 * u) - .17 * u + .143 * (hash(j, i, seed + 9) - .5)
      const edge = Math.abs(u) === 1 || Math.abs(v) === 1
      const grit = hash(i, j, seed + 67) - .5
      const cut = .731 + .203 * u - .124 * v + .171 * grit - (edge ? .158 : 0)
      // Wear takes the exposed corners first. One face tears below the
      // crust, leaving a notch between two grains that remain attached.
      const wear = worn ? .12 * (u * u + v * v) + .21 * (u * v) ** 2 : 0
      const notch = worn ? Math.max(0, 1 - 4.1 * (u - .53) ** 2 - 3.2 * (v + .89) ** 2) : 0
      // A torn face has a step through the bonded core. Smaller grains
      // break away unevenly either side of the step.
      const split = worn ? smooth(-.16, .08, u + .55 * v - .11 * grit) : 0
      const loss = worn ? .36 * notch + (edge ? .29 * grit : 0) : 0
      const k = point(x * (1 - .59 * wear - loss), cut - .44 * wear - .19 * notch +
        (worn ? .35 * grit - .26 * split + .077 : 0),
        z * (1 - .53 * wear - loss), .971 + (worn ? .25 : .1) * grit - .11 * split)
      if (i && j) faces.push(k - w - 1, k - 1, k - w, k - w, k - 1, k)
    }
    for (let i = 0; i < w; i++) rim.push(1 + i)
    for (let j = 1; j < rows; j++) rim.push((j + 1) * w)
    for (let i = w - 2; i >= 0; i--) rim.push(1 + (rows - 1) * w + i)
    for (let j = rows - 2; j > 0; j--) rim.push(1 + j * w)
    let top = rim
    for (let j = 0; j < 3; j++) {
      const bottom = []
      for (let i = 0; i < rim.length; i++) {
        const k = rim[i] * 3, grit = hash(i, j, seed + 91)
        const r = worn ? (j === 0 ? .98 : j === 1 ? .79 : .359) + .399 * grit :
          j === 0 ? .962 + .176 * grit : j === 1 ? .941 + .145 * grit : .898
        const y = j === 0 ? pos[k + 1] - .182 : j === 1 ? -.092 - .16 * grit :
          worn ? -.36 - .421 * grit + .08 * (i % 3 - 1) : -.661
        bottom.push(point(pos[k] * r, y, pos[k + 2] * r, .913 - j * .119))
      }
      for (let i = 0; i < rim.length; i++) {
        const n = (i + 1) % rim.length
        faces.push(bottom[i], top[i], bottom[n], bottom[n], top[i], top[n])
        if (j === 2) faces.push(base, bottom[i], bottom[n])
      }
      top = bottom
    }
    if (worn) {
      // Weld clusters of freshly torn grains to both sides of the break.
      // Anchor every nucleus inside its parent face, including on the
      // underside that becomes visible as the fragment turns over.
      const grain = (id, r, n) => {
        const k = 3 * id, x = pos[k] * .981, y = pos[k + 1] * .971, z = pos[k + 2] * .981
        const low = point(x - .22 * r, y - .78 * r, z, .78), high = point(x + .31 * r, y + r, z, 1)
        for (let i = 0; i < n; i++) {
          const a = i * 2 * Math.PI / n + id, size = r * (.77 + hash(i, low, seed) * .49)
          const b = point(x + size * Math.cos(a), y + (hash(low, i, seed) - .5) * r * .64,
            z + size * Math.sin(a), .92)
          const next = i + 1 === n ? low + 2 : b + 1
          faces.push(low, b, next, high, next, b)
        }
      }
      const flank = w * rows + 1
      for (const i of [1, 7, 10, 15, 20]) {
        grain(rim[i], .174 + .061 * hash(i, 2, seed), 5)
        grain(rim[i + 1], .113, 4)
        grain(flank + i, .124, 4)
      }
      grain(3 * w + 4, .17, 5)
      grain(flank + rim.length + 5, .221, 5)
      grain(flank + rim.length * 2 + 20, .151, 5)
    }
  }
  if (snow) crust()
  else slab()
  const geo = new BufferGeometry()
  geo.setAttribute('position', new Float32BufferAttribute(pos, 3))
  geo.setAttribute('uv', new Float32BufferAttribute(uv, 2))
  geo.setAttribute('color', new Float32BufferAttribute(colours, 3))
  geo.setIndex(faces)
  geo.computeVertexNormals()
  // Project each face along its strongest normal component. A clod's
  // cut sides need the same texel density as its horizontal surface.
  if (snow) return geo
  const rock = geo.toNonIndexed()
  geo.dispose()
  const { position: p, uv: chart, normal: n } = rock.attributes
  const edge = rock.attributes.normal.clone()
  rock.computeVertexNormals()
  for (let i = 0; i < p.count; i += 3) {
    const x = Math.abs(n.getX(i)), y = Math.abs(n.getY(i)), z = Math.abs(n.getZ(i))
    const side = x > y && x > z, top = y > z && !side
    for (let k = i; k < i + 3; k++) {
      chart.setXY(k, .44 + .379 * (side ? p.getZ(k) : p.getX(k)), .59 + .379 * (top ? p.getZ(k) : p.getY(k)))
      const a = edge.getX(k) + .26 * n.getX(k), b = edge.getY(k) + .26 * n.getY(k), c = edge.getZ(k) + .26 * n.getZ(k)
      const inv = 1 / Math.hypot(a, b, c)
      n.setXYZ(k, a * inv, b * inv, c * inv)
    }
  }
  return rock
}

// Local contact occlusion is linear in integer units. Replacing a particle
// can remove its exact footprint without rebuilding other clod shadows.
function contactShade(g, x, z, r, sign) {
  if (!g?.clodShade || r < .19 * g.step) return
  const spread = g.snow ? r * 1.31 + g.step * .38 : r * 1.81 + g.step * .59
  const scale = (g.snow ? 39 : 153) * Math.min(1, r / g.step)
  const x0 = Math.max(0, Math.ceil((x - spread - g.x) / g.step))
  const x1 = Math.min(g.n, Math.floor((x + spread - g.x) / g.step))
  const z0 = Math.max(0, Math.ceil((z - spread - g.z) / g.step))
  const z1 = Math.min(g.m, Math.floor((z + spread - g.z) / g.step))
  for (let j = z0; j <= z1; j++) for (let i = x0; i <= x1; i++) {
    const u = (g.x + g.step * i - x) / spread, v = (g.z + g.step * j - z) / spread
    const f = 1 - u * u - v * v
    if (f <= 0) continue
    const amount = Math.trunc(scale * f * f)
    if (!amount) continue
    g.clodShade[j * g.w + i] += sign * amount
    g.schedule.mesh = true
    const t = (j >> 3) * g.tiles + (i >> 3)
    if (g.pack) {
      // A settled chip changes the raw support sample even after the
      // relief material has saturated its occlusion. Keep these edits
      // through flush without widening them to a height/normal halo.
      const prev = g.dirty[t] ? g.bounds[t] : 0x0077, a = i & 7, b = j & 7
      g.bounds[t] = Math.min(prev & 15, a) | Math.min(prev >> 4 & 15, b) << 4 |
        Math.max(prev >> 8 & 15, a) << 8 | Math.max(prev >> 12, b) << 12
      g.dirty[t] |= 2
    } else {
      g.dirty[t] = 1
      g.bounds[t] = 0x7700
    }
  }
}

function rubble(seed, spray) {
  const geo = new IcosahedronGeometry(1, 1)
  const pos = geo.attributes.position
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i), y = pos.getY(i), z = pos.getZ(i)
    const r = spray ? .72 - .29 * y : .81 + hash(Math.round(x * 51), Math.round(y * 29 + z * 47), seed) * .4
    pos.setXYZ(i, x * r - y * .127, y * r, z * r + x * .161)
  }
  geo.computeVertexNormals()
  if (!spray) {
    const normals = geo.attributes.normal
    for (let i = 0; i < pos.count; i++) {
      const x = normals.getX(i) + pos.getX(i) * 2.45
      const y = normals.getY(i) + pos.getY(i) * 2.45
      const z = normals.getZ(i) + pos.getZ(i) * 2.45
      const r = Math.sqrt(x * x + y * y + z * z)
      normals.setXYZ(i, x / r, y / r, z / r)
    }
  }
  return geo
}

function touchHeight(g, x, z) {
  return bedHeight(g, x, z, true)
}

function fragments(bed, group, capacity, light) {
  const { kind, seed } = bed
  const leaf = kind === 'leaves' && !light
  const spray = light && !!bed.soil.water && bed.wetness > .04
  const powder = light && !spray
  const snow = kind === 'snow'
  const external = bed.pack?.clumpMaterial
  const clod = !light && (snow || kind === 'mud')
  const stain = clod && !snow && bed.wetness > 0
  // A borrowed snow material supplies its own reflectance. An instance
  // colour multiplies that reflectance even if vertex colours are disabled.
  const palette = external ? null : spray ? kind === 'mud' ? [0x957664, 0x7d6554, 0x6d5544] : [0xd1d7de, 0x948977, 0xa39e91] : colours[kind]
  const geometry = leaf ? leafGeometry(1) : powder ? grains(seed) : clod ? fracture(seed, snow, !!bed.pack) : rubble(seed, spray)
  const surface = leaf ? leafSurface(seed) : {
    roughness: spray ? .14 : kind === 'mud' ? .693 : .86,
    transparent: light, opacity: spray ? .52 : light ? .226 : 1, depthWrite: !light,
  }
  if (!light && !leaf && !external) {
    surface.vertexColors = clod
    surface.map = surface.bumpMap = skin(seed, clod && !snow, snow)
    if (snow) surface.emissive = 0x162136
    surface.bumpScale = snow ? .000284 : clod ? .00113 : .00048
  }
  const slots = instances(group, geometry, external ?? new bed.InstanceMaterial(surface), capacity, palette, seed,
    spray ? 'Spray' : powder ? 'Suspended grains' : leaf ? 'Lifted leaves' : 'Rim fragments',
    stain, !clod ? 1 : snow ? .184 : .451, !!external)
  const state = new Float64Array(stride * capacity)
  const active = new Uint8Array(capacity)
  // Preserve a sparse sample of older planted marks under sustained
  // wheel traffic without reserving any slots in a vehicle-only scene.
  const held = clod && kind === 'mud' && capacity >= 32 ? new Uint8Array(capacity) : null
  let shadowBytes = held?.byteLength ?? 0
  if (clod) for (const g of bed.levels) if (g.step <= .012) {
    g.clodShade = new Int32Array(g.base.length)
    shadowBytes += g.clodShade.byteLength
  }
  function shadow(k, sign) {
    const x = state[k], z = state[k + 2]
    contactShade(containing(bed, x, z), x, z, state[k + 6], sign)
  }
  let next = 0, used = 0, hole = 0, sequence = seed * 31 + (light ? 411 : 119)
  function random() {
    sequence = (Math.imul(sequence, 1664525) + 1013904223) >>> 0
    return sequence / 4294967296
  }
  function emit(s, x, z, lip, force, bedded = 0, plate = 0) {
    const g = containing(bed, x, z)
    if (!g) return
    // Most ejected mass travels a short distance in aggregates. Use a
    // long, sparse upper tail for coherent pieces from the moving crest.
    const plough = bed.pack && s.type === 'sledge' && s.distance > 0 && s.distance < .36
    const size = !bedded && plough ? random() : 0
    const radius = plate || bedded || (plough ? Math.min(.032, .00019 + .0013 * size ** 2 +
      .0053 * size ** 5 + .0256 * size ** 256) * Math.min(1, .52 + 6 * bed.sink) : leaf ? .039 + random() * .047 :
      light ? .00082 + random() ** 2 * (spray ? .0021 : .0092) :
      (.00055 + random() ** 3.8 * (snow ? .0069 : kind === 'mud' ? (s.rolling ? .0094 : .0056) : .0046)) *
        (kind === 'sand' ? .14 : 1) * (lip < 0 ? .65 : 1))
    const side = (z - s.az) * s.dx - (x - s.ax) * s.dz < 0 ? -1 : 1
    const throwOut = side * (.24 + random()) * force * (light ? 1.41 : .67)
    const backwards = (.35 + random() + .49 * s.slip) * force * (s.rolling ? 1.28 : .54)
    // Recycle dead slots first. Keep colours and matrices of surviving
    // fragments in place, and evict in ring order only at capacity.
    while (hole < used && active[hole]) hole++
    let i
    if (hole < used) i = hole++
    else if (used < capacity) i = used++
    else {
      // Every third slot is always available to the next wheel.
      if (held && s.rolling) while (held[next]) next = (next + 1) % capacity
      i = next
      next = (next + 1) % capacity
    }
    if (held) held[i] = !s.rolling && (i % 3 === 1 || i % 3 === 2 && bedded && !lip) ? 1 : 0
    const off = i * stride
    if (clod && active[i] === 2) shadow(off, -1)
    const fly = !bedded && (plate > 0 || light || leaf || bed.pack && s.rolling && force > .28 || random() < (clod ? .096 + .427 * clamp(force) : .18 + .44 * clamp(force)))
    active[i] = fly ? 1 : 2
    state[off] = x
    state[off + 1] = (fly ? touchHeight(g, x, z) + radius * 1.47 : seated(g, x, z, radius))
    state[off + 2] = z
    state[off + 3] = -s.dx * backwards - s.dz * throwOut
    state[off + 4] = (.57 + random() * 1.64) * force * (light ? 1.27 : .88)
    state[off + 5] = -s.dz * backwards + s.dx * throwOut
    state[off + 6] = clod && snow && s.type === 'boot' && side !== s.side ? radius * .33 : radius
    state[off + 7] = leaf ? .79 + .4 * random() : clod ? (snow ? .793 : .58) + random() * (snow ? .675 : 1.18) : .61 + random() * .9
    state[off + 8] = spray ? 2.93 : snow && !light ? .467 + random() * .295 : clod ? .493 + random() * .63 : .53 + random() * .78
    state[off + 9] = (random() - .5) * 1.17
    state[off + 10] = random() * 6.28
    state[off + 11] = (random() - .5) * 1.02
    state[off + 12] = (random() - .5) * 27
    if (plate) {
      // The leading edge tips up, turns sideways and loses the runner's
      // momentum as the patch clears its support. Reuse an ordinary
      // ejecta slot so the same fall, fracture and burial rules apply.
      const outward = bed.pack.crest.side
      const forward = Math.min(1.43, s.speed * (.27 + .21 * size))
      const roll = outward * (.36 + .44 * size) * Math.min(1, s.speed)
      state[off + 1] -= radius * 1.41
      state[off + 3] = s.dx * forward - s.dz * roll
      state[off + 4] = Math.min(1, s.speed * .51) * (.12 + .247 * size)
      state[off + 5] = s.dz * forward + s.dx * roll
      state[off + 7] = .97 + .57 * size
      state[off + 8] = .26 + .21 * size
      state[off + 9] = -.17 + .53 * size
      state[off + 10] = Math.atan2(-s.dx, -s.dz) + state[off + 10] * .61
      state[off + 11] = outward * (.37 + .31 * size)
      state[off + 12] = outward * (8.3 + 6.7 * size)
    } else if (bed.pack && fly && s.type === 'sledge') {
      // Coarse pieces carry more horizontal momentum. Fine chips decouple
      // quickly from the nose, spinning across the low, dense wake.
      const bulk = clamp(radius / .0062)
      const carry = (.57 + .39 * bulk) * force
      const slide = .89 * throwOut * (1.42 - .41 * bulk)
      state[off + 3] += s.dx * carry - s.dz * slide
      state[off + 5] += s.dz * carry + s.dx * slide
      state[off + 4] *= 1.38 - .27 * bulk
      // Large aggregates peel off the bank instead of appearing above
      // it. They roll forward and out, below the finer spray.
      const slab = clamp((radius - .005) / .021)
      state[off + 1] -= slab * radius * 1.51
      state[off + 3] += slab * (s.dx - s.dz * side) * .46
      state[off + 4] *= 1 - .47 * slab
      state[off + 5] += slab * (s.dz + s.dx * side) * .46
      state[off + 6] *= 1.04
      state[off + 7] = .33 + .82 * state[off + 7]
      state[off + 8] *= 1.26 - .49 * slab
      state[off + 12] += (state[off + 12] < 0 ? -1 : 1) * (16.4 - 9.2 * bulk)
    }
    state[off + 13] = bed.pack && !fly ? bed.pack.snowfall : 0
    state[off + 14] = .25 + random() * (powder ? .66 : .31)
    slots.lift?.(i, 0)
    if (stain && fly) slots.stain(i, 1 - .39 * bed.wetness)
    if (!fly && clod) {
      state[off + 1] = seated(g, x, z, state[off + 6])
      align(g, off)
      shadow(off, 1)
    }
    if (fly && !light && kind === 'mud' && s.type === 'tyre' && bed.wetness > .16 &&
      radius > .002 && (lip < 0 || state[off + 14] > .47)) {
      // Sticky lumps stay rooted as the lug lifts, stretching until the
      // strand tears. Reuse the age and lifetime of this solid for the hold.
      state[off + 1] -= radius * 1.16
      state[off + 9] = state[off + 11] = 0
      state[off + 14] = .024 + bed.wetness * .045 / (1 + Math.abs(s.slip))
      state[off + 13] = -state[off + 14]
    }
    draw(i, 1)
    return off
  }

  function shed(g, i, j, u, v, drop, label, heel) {
    // One representative plate and its chips follow the failing columns.
    // These are tracers. The column exchange owns their entire volume.
    const x = g.x + i * g.step, z = g.z + j * g.step
    const radius = Math.min(drop * .31, (.0021 + .0036 * (label % 11) / 10) * (heel ? 1.87 : 1))
    const duration = Math.sqrt(2 * drop / 9.81)
    let parent
    for (let piece = 0; piece < 5; piece++) {
      const joined = piece === 1 || piece === 2
      const r = piece ? radius * ((joined ? .32 : .11) + random() * .31) : radius
      const k = emit(bed.shape, x, z, drop, 0, r)
      shadow(k, -1)
      active[k / stride] = 1
      state[k + 1] = touchHeight(g, x, z) + r * .19
      const speed = (.88 + random() * .34) * g.step / duration
      state[k + 3] = (u - i) * speed + (random() - .5) * .17
      state[k + 4] = .033 + .079 * random()
      state[k + 5] = (v - j) * speed + (random() - .5) * .17
      state[k + 6] = r
      state[k + 12] *= 1.26
      if (!piece) parent = k
      else if (joined) {
        // Fracture satellites leave together, then gravity and contact
        // with the bank separate them from the larger remnant.
        const side = piece === 1 ? -1 : 1
        state[k] += side * radius * .59
        state[k + 1] = state[parent + 1] + r * .34
        state[k + 2] += side * radius * .32
        state[k + 3] = state[parent + 3] + side * .009
        state[k + 4] = state[parent + 4] + .006
        state[k + 5] = state[parent + 5] - side * .012
      }
      // The former burial reference now measures time since detachment.
      state[k + 13] = 0
      state[k + 14] = -1
      draw(k / stride, 1)
    }
  }

  function seated(g, x, z, radius) {
    // Dense clay rests on the bed even when pore water rises above it.
    if (clod) {
      // Embed flat shards more deeply where the bank rolls away under
      // their overhang. A steep cut cannot hold a plate on its side.
      const base = bedHeight(g, x, z), seat = radius * (snow ? .169 : .21)
      if (radius < .62 * g.step) return base - seat
      const h = Math.max(.77 * radius, g.step)
      const l = bedHeight(g, x - h, z), r = bedHeight(g, x + h, z)
      const a = bedHeight(g, x, z - h), b = bedHeight(g, x, z + h)
      const convex = clamp(base - .25 * (l + r + a + b), 0, .35 * radius)
      const slope = Math.hypot(l - r, a - b) / (2 * h)
      return base - seat - (snow ? .49 : .61) * convex - (snow ? .341 : .421) * radius * clamp(slope - .53)
    }
    return touchHeight(g, x, z) + radius * (leaf ? .09 : -.045)
  }

  // Fit a settled plate to the actual lip in its own yaw frame.
  function align(g, k) {
    const x = state[k], z = state[k + 2], yaw = state[k + 10]
    // Clay trapped inside a cut stays damp. Fragments on the dry
    // shoulder keep the lighter colour of the crust they came from.
    if (stain) slots.stain(k / stride, 1 - .65 * bed.wetness * clamp(-sample(g, g.offset, x, z) / (.63 * bed.sink)))
    const h = snow ? Math.max(g.step, .662 * state[k + 6]) : g.step
    const dx = bedHeight(g, x - h, z) - bedHeight(g, x + h, z)
    const dz = bedHeight(g, x, z - h) - bedHeight(g, x, z + h)
    const sn = Math.sin(yaw), cs = Math.cos(yaw)
    const u = cs * dx - sn * dz, v = sn * dx + cs * dz
    state[k + 9] = Math.atan2(v, 2 * h)
    state[k + 11] = -Math.atan2(u, Math.sqrt(4 * h * h + v * v))
  }

  function slides(g, k, x, z, base) {
    const h = Math.max(state[k + 6], g.step)
    const dx = bedHeight(g, x - h, z) - bedHeight(g, x + h, z)
    const dz = bedHeight(g, x, z - h) - bedHeight(g, x, z + h)
    const gradient = Math.sqrt(dx * dx + dz * dz)
    if (gradient < 1.74 * h) return false
    // Redirect a chip down a steep face. Keep its tangential speed
    // even if gravity brings it back into contact at the next step.
    const speed = clamp(-.41 * state[k + 4], .102, .36)
    state[k + 3] = speed * dx / gradient
    state[k + 4] = Math.max(-.51, -speed * gradient / (2 * h))
    state[k + 5] = speed * dz / gradient
    state[k + 1] = base + .13 * state[k + 6]
    return true
  }

  function draw(i, scale, stretch = 1) {
    const k = i * stride, r = state[k + 6] * scale
    slots.pose(i, state[k], state[k + 1], state[k + 2],
      state[k + 9], state[k + 10], state[k + 11], r * state[k + 7], r * state[k + 8] * stretch, r)
  }
  function hide(i) {
    if (clod && active[i] === 2) shadow(i * stride, -1)
    active[i] = 0
    hole = Math.min(hole, i)
    slots.lift?.(i, 0)
    slots.pose(i, group.position.x, park, group.position.z, 0, 0, 0, .0001, .0001, .0001)
  }
  // Use only free slots. An impact must not evict another flying
  // aggregate, and a daughter chip cannot fracture recursively.
  let born = 0
  function crumble(k, g, x, z, base, initial) {
    const r = state[k + 6], speed = -state[k + 4]
    if (r < .0034 || speed < .29 || state[k + 14] < 0) return false
    const dent = seatImpact(bed, g, x, z, r, speed)
    const n = r > .011 ? 5 : 2
    for (let j = 0; j < n; j++) {
      while (hole < used && active[hole]) hole++
      if (hole === capacity) break
      const i = hole++, child = i * stride
      used = Math.max(used, i + 1)
      // A reused, as-yet unvisited slot must not age twice in this tick.
      active[i] = child > k && i < initial ? 3 : 1
      born++
      state.copyWithin(child, k, k + stride)
      const yaw = j * 2.4 + state[k + 10], a = Math.cos(yaw), b = Math.sin(yaw)
      const portion = .14 + .26 * hash(j, k, seed)
      state[child] = x + a * .41 * r
      state[child + 1] = base + .39 * r
      state[child + 2] = z + b * .41 * r
      state[child + 3] = .34 * state[k + 3] + .23 * speed * a
      state[child + 4] = speed * (.31 - .33 * portion)
      state[child + 5] = .34 * state[k + 5] + .23 * speed * b
      state[child + 6] *= portion
      state[child + 12] *= -.81 - portion
      state[child + 13] = 0
      state[child + 14] = -2
      slots.lift?.(i, 0)
      draw(i, 1)
    }
    state[k + 6] *= .68
    state[k + 8] *= .89
    return dent
  }
  function step(dt) {
    const resistance = Math.exp(-dt * (powder ? 4.9 : leaf ? 2.6 : spray ? 1.45 : .54))
    const gravity = powder ? 1.72 : leaf ? 5.3 : 9.81
    born = 0
    let airborne = 0, settled = 0
    const initial = used
    for (let i = 0; i < initial; i++) {
      if (!active[i]) continue
      if (active[i] === 3) { active[i] = 1; continue }
      const k = i * stride
      let x = state[k], y = state[k + 1], z = state[k + 2]
      if (active[i] === 2) {
        const g = containing(bed, x, z)
        if (!g) { hide(i); continue }
        const t = Math.floor((z - g.z) / (tile * g.step)) * g.tiles + Math.floor((x - g.x) / (tile * g.step))
        const burial = bed.pack ? bed.pack.snowfall - state[k + 13] : 0
        if (burial > 1.24 * state[k + 6]) { hide(i); continue }
        if (!g.recent[t] && !(burial && bed.pack?.accumulation)) { settled++; continue }
        const base = touchHeight(g, x, z)
        if (base < y - state[k + 6] - .005) {
          if (!bed.pack) { hide(i); continue }
          // A released slab takes the grains resting on it down in free fall.
          shadow(k, -1)
          active[i] = 1
          state[k + 3] = state[k + 4] = state[k + 5] = state[k + 13] = 0
          airborne++
          continue
        }
        settled++
        const rest = seated(g, x, z, state[k + 6]) - burial
        if (Math.abs(rest - y) > .0001) {
          state[k + 1] = rest
          if (clod) align(g, k)
          draw(i, 1)
        }
        continue
      }
      const age = state[k + 13] += dt
      if (age < 0) {
        const g = containing(bed, x, z)
        if (!g) { hide(i); continue }
        const pull = 1 + (2.4 + bed.wetness) * (1 + age / state[k + 14])
        state[k + 1] = touchHeight(g, x, z) + state[k + 6] * state[k + 8] * (pull - .58)
        draw(i, 1, pull)
        bed.stats.sticking++
        continue
      }
      state[k + 3] *= resistance
      state[k + 4] = state[k + 4] * resistance - gravity * dt
      state[k + 5] *= resistance
      x = state[k] += state[k + 3] * dt
      y = state[k + 1] += state[k + 4] * dt
      z = state[k + 2] += state[k + 5] * dt
      const g = containing(bed, x, z)
      if (!g || light && age > state[k + 14]) { hide(i); continue }
      const base = touchHeight(g, x, z)
      // Publish clearance above both the local bank and the uncut
      // surface. A chip still in a trench has no exposed air gap.
      slots.lift?.(i, y - Math.max(base, sample(g, g.base, x, z)))
      if (y <= base + (leaf ? .09 : -.045) * state[k + 6] && state[k + 4] < 0) {
        // Outside a raised bank most thrown clay merges with the soil.
        if (bed.pack && slides(g, k, x, z, base)) {
          // A chip trapped across the two sides of a narrow tread groove
          // breaks apart and joins the already deposited fine material.
          if (age > .71) { hide(i); continue }
          draw(i, 1)
          airborne++
          continue
        }
        const shed = snow && state[k + 14] < 0
        const landed = bed.pack && crumble(k, g, x, z, base, initial)
        if (light || !landed && !leaf && random() < (shed ? .37 : clod && sample(g, g.offset, x, z) < .00064 ? .952 : .24)) {
          hide(i)
          continue
        }
        active[i] = 2
        if (bed.pack) state[k + 13] = bed.pack.snowfall
        slots.lift?.(i, 0)
        state[k + 1] = seated(g, x, z, state[k + 6])
        state[k + 9] *= leaf ? .047 : .23
        state[k + 11] *= leaf ? .047 : .3
        if (clod) { align(g, k); shadow(k, 1) }
        draw(i, 1)
        settled++
      } else {
        const spin = state[k + 12] * dt
        if (spray) {
          state[k + 9] = Math.atan2(state[k + 5], state[k + 4])
          state[k + 10] = 0
          state[k + 11] = -Math.atan2(state[k + 3], Math.abs(state[k + 4]) + .02)
        } else {
          state[k + 9] += spin
          state[k + 10] += spin * .67
          state[k + 11] -= spin * .83
        }
        draw(i, light ? Math.max(.001, 1 - (age / state[k + 14]) ** 2) : 1)
        airborne++
      }
    }
    // A fully spent spray or powder plume submits zero triangles.
    while (used && !active[used - 1]) used--
    hole = Math.min(hole, used)
    slots.trim(used)
    bed.stats.airborne += airborne + born
    bed.stats.settled += settled
    if (bed.pack) bed.pack.settled = settled
  }
  return {
    refit(rebase) {
      if (rebase) for (let i = 0; i < used; i++) if (active[i])
        slots.move(i, state[i * stride], state[i * stride + 2])
      if (!clod) return
      for (let l = 0; l < bed.levels.length; l++) bed.levels[l].clodShade?.fill(0)
      for (let i = 0; i < used; i++) if (active[i] === 2) shadow(i * stride, 1)
    },
    reset() {
      active.fill(0)
      held?.fill(0)
      if (clod) for (let l = 0; l < bed.levels.length; l++) bed.levels[l].clodShade?.fill(0)
      next = used = hole = 0
      slots.trim(0)
      sequence = seed * 31 + (light ? 411 : 119)
    },
    step, emit, shed, flush: slots.flush, bytes: shadowBytes + state.byteLength + active.byteLength + slots.bytes + (surface.map?.image.data.byteLength ?? 0),
    dispose() { surface.map?.dispose(); slots.dispose(!external) },
  }
}

export function createEjecta(bed, group, capacity) {
  bed.ejecta = new Float64Array(144 * 3)
  const solids = fragments(bed, group, capacity, false)
  const fine = bed.pack ? null : fragments(bed, group, Math.ceil(capacity / 2), true)
  let remaining = 512
  const released = bed.pack ? new Uint32Array(256) : null
  if (released) bed.pack.shed = (g, i, j, u, v, drop, label, heel) => {
    if (g.step > .008 || remaining < 5 || capacity < 32) return
    const tick = bed.pack.tick
    if (released[label] && tick - released[label] < 16) return
    released[label] = tick
    solids.shed(g, i, j, u, v, drop, label, heel)
    remaining -= 5
  }
  // Cracks open just behind the sidewall. Probe both shoulders in
  // world space, then group large fragments with a few smaller chips
  // on the raised, fractured parts of the measured bank.
  function shoulder(s) {
    if (!bed.emitter?.peds || s.tread !== 'truck' || s.distance < .0001 || capacity < 32) return
    const sites = Math.min(24, Math.ceil(s.distance / .047))
    const step = s.distance / sites
    for (let i = 0; i < sites && remaining; i++) {
      const along = (i + .5) * step - .64 * s.half
      const x = s.ax + s.dx * along, z = s.az + s.dz * along
      const salt = hash(Math.floor(x * 151), Math.floor(z * 151), bed.seed) * 65536 | 0
      for (let side = -1; side <= 1; side += 2) {
        if (hash(i, side, salt) > step * 24) continue
        let peak = .004, centre = 0, split = 0
        for (let q = 1.032; q < 1.87; q += .061) {
          const u = s.r * side * q, px = x - s.dz * u, pz = z + s.dx * u
          const g = containing(bed, px, pz)
          if (!g?.peds) continue
          const h = sample(g, g.offset, px, pz)
          if (h <= peak) continue
          centre = u
          peak = h
          split = Math.abs(sample(g, g.peds, px, pz)) / 127
        }
        if (!centre || hash(51, side, salt) > .584 + 1.39 * split) continue
        const r = Math.min(.76 * peak, .0034 + .018 * hash(8, side, salt) ** 1.56)
        const pieces = 5 + Math.floor(6 * hash(7, side, salt))
        for (let j = 0; j < pieces && remaining; j++) {
          const u = centre + r * (2.47 * hash(j, side + 5, salt) - 1.3) * side
          const v = r * (hash(j, side + 9, salt) - .5) * (j ? 3.8 : 1)
          solids.emit(s, x - s.dz * u + s.dx * v, z + s.dx * u + s.dz * v, peak, 0,
            j ? r * (.115 + .412 * hash(j, side + 13, salt)) : r)
          remaining--
        }
      }
    }
  }
  // Probe the displaced bank instead of scattering pieces around a
  // nominal outline. Small satellites share the parent fracture site.
  function bank(s) {
    if (!bed.emitter || bed.emitter.step > .009 || capacity < 32 || s.phase < .999 ||
      s.type !== 'boot' || !(s.clay || s.snow)) return
    const salt = hash(Math.floor(s.x * 91), Math.floor(s.z * 91), bed.seed) * 65536 | 0
    if (s.clay) {
      // Small pieces torn off on release fall back into the cut. Inset
      // their centres so they remain bedded even as the banks relax.
      const close = bed.emitter.step < .0017
      for (let i = 0; i < (close ? 23 : 14) && remaining; i++) {
        const u = (i & 1 ? -1 : 1) * (.21 + .43 * hash(i, 2, salt)) * s.r
        const v = (hash(i, 3, salt) - .5) * 1.61 * s.half
        const x = s.x - s.dz * u + s.dx * v, z = s.z + s.dx * u + s.dz * v
        const g = containing(bed, x, z)
        if (!g || sample(g, g.offset, x, z) > -.005) continue
        const radius = .00115 + .0026 * hash(i, 4, salt) ** 2
        solids.emit(s, x, z, 0, 0, radius)
        remaining--
        if (close && remaining && radius > .0017) {
          const a = hash(i, 8, salt) * Math.PI * 2
          solids.emit(s, x + Math.sin(a) * radius, z + Math.cos(a) * radius, 0, 0, radius * .48)
          remaining--
        }
      }
    }
    const count = Math.min(capacity >> 2, s.snow ? 39 : 29)
    for (let i = 0; i < count && remaining; i++) {
      const t = (i + hash(i, 17, salt)) * 2 * Math.PI / count
      const u = Math.cos(t) * s.r, v = Math.sin(t) * s.half
      if (s.snow && u * s.side < 0) continue
      const ax = s.dx * v - s.dz * u, az = s.dz * v + s.dx * u
      let peak = .00062, at = 0
      for (let f = .69; f < 1.57; f += .035) {
        const x = s.x + ax * f, z = s.z + az * f
        const g = containing(bed, x, z)
        if (!g) continue
        const h = sample(g, g.offset, x, z)
        if (h > peak) { peak = h; at = f }
      }
      if (!at) continue
      const x = s.x + ax * at, z = s.z + az * at
      const size = hash(i, 31, salt)
      const r = Math.min(peak * 1.45, s.snow && bed.pack ? .00142 + .0047 * size ** 1.6 : s.snow ? .0019 + .0061 * size ** 1.77 : (.22 + .78 * size ** 2) * .0053)
      const pieces = 2 + Math.floor((s.snow ? 7 : 4) * hash(i, 9, salt))
      for (let j = 0; j < pieces && remaining; j++) {
        const a = hash(i, j, salt) * Math.PI * 2
        const d = j ? r * (.84 + (s.snow ? .881 : 1.45) * hash(i, 44 + j, salt)) : 0
        solids.emit(s, x + Math.sin(a) * d, z + Math.cos(a) * d, peak, 0,
          j ? r * (.13 + (s.snow ? .311 : .47) * hash(i, 21 + j, salt)) : r)
        remaining--
      }
    }
  }
  return {
    bytes: solids.bytes + (fine?.bytes ?? 0) + bed.ejecta.byteLength + (released?.byteLength ?? 0),
    stamp() {
      const s = bed.shape, samples = bed.ejecta, crest = bed.pack?.crest
      const impulse = Math.min(2.4, (.26 + .24 * s.impact + .12 * s.speed + .54 * Math.abs(s.slip)) * s.load)
      const spacing = bed.kind === 'leaves' ? 16 : bed.kind === 'grass' ? 7 : 1
      for (let i = 0; i < bed.hits && remaining > 0; i += spacing) {
        const k = i * 3
        if (!i && crest?.radius) solids.emit(s, crest.x, crest.z, crest.height, impulse, 0, crest.radius)
        else solids.emit(s, samples[k], samples[k + 1], samples[k + 2], impulse)
        if (i % 3 !== 2 && bed.kind !== 'leaves') fine?.emit(s, samples[k], samples[k + 1], samples[k + 2], impulse)
        remaining--
      }
      if (remaining && s.clay && s.type === 'tyre') shoulder(s)
      else if (remaining) bank(s)
    },
    update(seconds) {
      remaining = 512
      solids.step(seconds)
      fine?.step(seconds)
    },
    flush() { return solids.flush() + (fine?.flush() ?? 0) },
    refit(rebase) { solids.refit(rebase); fine?.refit(rebase) },
    reset() { solids.reset(); fine?.reset(); released?.fill(0); remaining = 512 },
    dispose() { solids.dispose(); fine?.dispose() },
  }
}
