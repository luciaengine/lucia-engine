import { bury, flake, loadLip, releaseLip, snowPack } from './snow.js'
import { connected, poolScratch, settlePools } from './pools.js'
import { coverage, refine, refreshRims, restrict } from './volume.js'
import { clamp, fracturePlane, grain, hash, prepare, profile, shapeState, smooth } from './profiles.js'
import { complete } from './stages.js'

// Metres of sink at unit load, pore collapse, spread of the ejecta,
// maximum stable gradient, plastic mobility and available pore water.
export const soils = {
  snow:    { sink: .096, pores: .69, spread: .063, slope: 3.75, mobility: .078, water: 0 },
  mud:     { sink: .062, pores: .23, spread: .082, slope: .42, mobility: .021, water: .405 },
  wetSand: { sink: .045, pores: .31, spread: .056, slope: .95, mobility: .073, water: .093 },
  sand:    { sink: .032, pores: .18, spread: .058, slope: .625, mobility: .224, water: 0 },
  earth:   { sink: .024, pores: .42, spread: .045, slope: 1.64, mobility: .069, water: 0 },
  grass:   { sink: .022, pores: .64, spread: .043, slope: 1.25, mobility: .054, water: 0 },
  leaves:  { sink: .021, pores: .71, spread: .048, slope: 1.19, mobility: .073, water: 0 },
}
export const tile = 8
export const tileArea = tile * tile
const flat = () => 0
const mix = (a, b, t) => a + (b - a) * t

export function sample(grid, field, x, z) {
  const { n, m, w, step } = grid
  const u = clamp((x - grid.x) / step, 0, n), v = clamp((z - grid.z) / step, 0, m)
  const i = Math.min(n - 1, Math.floor(u)), j = Math.min(m - 1, Math.floor(v)), k = j * w + i
  return mix(mix(field[k], field[k + 1], u - i), mix(field[k + w], field[k + w + 1], u - i), v - j)
}

function * createLevel(bed, step, coarse, cx, cz, n, m) {
  const w = n + 1, count = w * (m + 1), tiles = n / tile + 1, rows = m / tile + 1
  const field = () => new Float32Array(count)
  // Snowfall advances by nanometres per tick. Carry the slowly changing
  // columns and their ledger in double precision until GPU publication.
  const weathered = bed.pack ? () => new Float64Array(count) : field
  const pools = bed.kind === 'mud' && bed.wetness && bed.soil.water && step <= .018
  const g = {
    n, m, w, tiles, rows, step, coarse, schedule: bed.schedule, x: cx - n * step * .5, z: cz - m * step * .5,
    base: field(), offset: weathered(), compression: field(), pressure: weathered(),
    weights: field(), area: field(), parentIndex: 0, parentX: 0, parentZ: 0,
    rimLeft: n, rimRight: -1, rimStart: m, rimEnd: -1,
    hiddenX: 0, hiddenZ: 0, hiddenRight: -1, hiddenBottom: -1,
    i0: 0, i1: 0, j0: 0, j1: 0, raster: false, sum: 0, entrained: 0,
    peds: bed.kind === 'mud' && step <= .018 ? new Int8Array(count) : null,
    crust: field(), damage: weathered(), liquid: bed.soil.water && bed.wetness ? field() : null,
    basin: pools ? new Uint8Array(tiles * rows) : null, fringe: pools ? new Uint8Array(count) : null,
    pendingPools: false,
    retained: bed.release && bed.soil.water && bed.wetness ? field() : null,
    awake: new Uint16Array(tiles * rows), dirty: new Uint8Array(tiles * rows), recent: new Uint8Array(tiles * rows),
    bounds: new Uint16Array(tiles * rows),
    di: 0, dj: 0, ringX: 0, ringZ: 0, covered: false, joins: true,
    start: 0, top: null, cursor: -1, granular: bed.kind === 'sand', snow: bed.kind === 'snow',
    wideFilter: bed.kind === 'snow' || bed.kind === 'mud' || bed.kind === 'sand' || bed.kind === 'leaves',
  }
  if (bed.pack) {
    g.pack = bed.pack
    g.fabric = new Uint8Array(count)
    g.split = new Uint32Array(count)
    g.imported = weathered()
    g.age = new Uint8Array(tiles * rows)
    g.bond = 0
    g.trail = new Uint8Array(tiles * rows)
    g.lastFall = new Float64Array(tiles * rows)
    g.upX = g.upZ = 0
  }
  for (let j = 0; j <= m; j += 2) {
    regenerate(bed, g, 0, -1, 0, -1, j, Math.min(m, j + 1))
    yield
  }
  g.dirty.fill(1)
  g.bounds.fill(0x7700)
  g.recent.fill(1)
  return g
}

function initialise(bed, g, shiftX, shiftZ) {
  const { n, m, w, base, offset, compression, pressure, crust, damage, liquid, top } = g
  const left = Math.max(0, -shiftX), right = Math.min(n, n - shiftX)
  const first = Math.max(0, -shiftZ), last = Math.min(m, m - shiftZ)
  if (left <= right && first <= last) {
    // All overlap rows share one linear offset. Copy their bounding span
    // once per channel. The exposed strips (including row wraps) below are
    // regenerated from the surface recipe and conservative parent groups.
    const dest = first * w + left, delta = shiftZ * w + shiftX
    const start = dest + delta, end = last * w + right + 1 + delta
    base.copyWithin(dest, start, end)
    crust.copyWithin(dest, start, end)
    g.peds?.copyWithin(dest, start, end)
    if (g.pack) {
      g.fabric.copyWithin(dest, start, end)
      g.split.copyWithin(dest, start, end)
      g.imported.copyWithin(dest, start, end)
    }
    offset.copyWithin(dest, start, end)
    pressure.copyWithin(dest, start, end)
    compression.copyWithin(dest, start, end)
    damage.copyWithin(dest, start, end)
    liquid?.copyWithin(dest, start, end)
    g.fringe?.copyWithin(dest, start, end)
    g.retained?.copyWithin(dest, start, end)
    top?.copyWithin(dest, start, end)
  }
  regenerate(bed, g, left, right, first, last, 0, m)
}

// Rows j0 to j1 from the surface recipe, except for the copied overlap.
function regenerate(bed, g, left, right, first, last, j0, j1) {
  const { n, w, step, base, crust } = g
  for (let j = j0; j <= j1; j++) {
    const overlap = j >= first && j <= last && left <= right
    for (let i = 0; i <= n; i++) {
      if (overlap && i === left) { i = right; continue }
      const k = j * w + i
      const x = g.x + i * step, z = g.z + j * step
      if (g.fringe) g.fringe[k] = 0
      const surface = grain(x * 29, z * 29, bed.seed)
      const fine = grain(x * 117, z * 117, bed.seed + 11)
      const grit = hash(Math.round(x / step), Math.round(z / step), bed.seed + 51) - .5
      crust[k] = .74 * surface + .38 * fine + .19 * grit
      if (g.pack) {
        g.fabric[k] = flake(x, z, bed.seed, surface)
        g.split[k] = 0
      }
      if (g.peds) g.peds[k] = fracturePlane(x, z, bed.seed, surface + .36 * fine)
      base[k] = bed.height(x, z, step) + bed.detail * (.0028 * surface * clamp(.021 / step) +
        .00151 * fine * clamp(.006 / step) + .00082 * grit * clamp(.003 / step))
    }
  }
}

// Scrolling moves the logical origin by whole tiles. Keep the physical
// vertex blocks of the overlap, including any writes awaiting a flush.
function scroll(g) {
  const { tiles, rows, dirty, bounds, recent, awake, n, m } = g
  const dx = g.di / tile, dz = g.dj / tile
  g.ringX = ((g.ringX + dx) % tiles + tiles) % tiles
  g.ringZ = ((g.ringZ + dz) % rows + rows) % rows
  for (let j = dz < 0 ? rows - 1 : 0; j >= 0 && j < rows; j += dz < 0 ? -1 : 1) {
    for (let i = dx < 0 ? tiles - 1 : 0; i >= 0 && i < tiles; i += dx < 0 ? -1 : 1) {
      const t = j * tiles + i, old = t + dz * tiles + dx
      if (i + dx < 0 || j + dz < 0 || i + dx >= tiles || j + dz >= rows) {
        dirty[t] = recent[t] = awake[t] = 0
        if (g.basin) g.basin[t] = 0
        if (g.pack) g.trail[t] = g.age[t] = 0
      } else {
        if (g.basin) g.basin[t] = g.basin[old]
        if (g.pack) {
          g.age[t] = g.age[old]
          g.trail[t] = g.trail[old]
          g.lastFall[t] = g.lastFall[old]
        }
        dirty[t] = dirty[old]
        bounds[t] = bounds[old]
        recent[t] = recent[old]
        awake[t] = awake[old]
      }
    }
  }
  // Rebuild both the entering strip and the former seam now in the interior.
  if (dx) {
    markTiles(g, 0, Math.min(n, tile + Math.max(0, -g.di)), 0, m, 0)
    markTiles(g, Math.max(0, n - tile - Math.max(0, g.di)), n, 0, m, 0)
  }
  if (dz) {
    markTiles(g, 0, n, 0, Math.min(m, tile + Math.max(0, -g.dj)), 0)
    markTiles(g, 0, n, Math.max(0, m - tile - Math.max(0, g.dj)), m, 0)
  }
}

export function focusBed(bed, x, z) {
  if (!Number.isFinite(x + z)) throw RangeError('Expected finite focus coordinates')
  const levels = bed.levels
  let moved = false
  for (let i = levels.length - 2; i >= 0; i--) {
    const g = levels[i], p = g.coarse
    const px = p.x + p.di * p.step, pz = p.z + p.dj * p.step
    const snap = p.step * tile
    const a = clamp(Math.round((x - g.n * g.step * .5 - px) / snap), 1, (p.n - g.n / 3) / tile - 1)
    const b = clamp(Math.round((z - g.m * g.step * .5 - pz) / snap), 1, (p.m - g.m / 3) / tile - 1)
    g.di = Math.round((px + a * snap - g.x) / snap) * 3 * tile
    g.dj = Math.round((pz + b * snap - g.z) / snap) * 3 * tile
    if (g.di || g.dj) moved = true
  }
  if (!moved) return false
  for (let i = 0; i < levels.length - 1; i++) {
    const g = levels[i]
    if (!(g.di || g.dj)) continue
    restrict(g, markTiles, bed.rest)
    g.x += g.di * g.step
    g.z += g.dj * g.step
    g.joins = g.coarse.joins = true
    if (i) levels[i - 1].joins = true
  }
  coverage(levels)
  for (let i = levels.length - 2; i >= 0; i--) {
    const g = levels[i]
    if (!(g.di || g.dj)) continue
    initialise(bed, g, g.di, g.dj)
    scroll(g)
    refine(g, markTiles, bed.rest)
    // All four cached strips can have a different fine owner after a scroll.
    g.rimLeft = g.rimStart = 0
    g.rimRight = g.n
    g.rimEnd = g.m
  }
  refreshRims(levels, markTiles)
  bed.reindex = true
  return true
}

function markTiles(g, i0, i1, j0, j1, rest) {
  g.schedule.mesh = true
  if (rest) g.schedule.active = true
  if (g.coarse && (i0 <= 13 || j0 <= 13 || i1 >= g.n - 13 || j1 >= g.m - 13)) {
    g.rimLeft = Math.min(g.rimLeft, i0)
    g.rimRight = Math.max(g.rimRight, i1)
    g.rimStart = Math.min(g.rimStart, j0)
    g.rimEnd = Math.max(g.rimEnd, j1)
  }
  const x = Math.max(0, Math.floor((i0 - 2) / tile)), z = Math.max(0, Math.floor((j0 - 2) / tile))
  const end = Math.min(g.tiles - 1, Math.floor((i1 + 2) / tile)), last = Math.min(g.rows - 1, Math.floor((j1 + 2) / tile))
  for (let j = z; j <= last; j++) for (let i = x; i <= end; i++) {
    const k = j * g.tiles + i
    // Two nibbles per axis encode the dirty rectangle within this 8x8 tile.
    const prev = g.dirty[k] ? g.bounds[k] : 0x0077
    const l = Math.min(prev & 15, Math.max(0, i0 - 2 - i * tile))
    const b = Math.min((prev >> 4) & 15, Math.max(0, j0 - 2 - j * tile))
    const r = Math.max((prev >> 8) & 15, Math.min(7, i1 + 2 - i * tile))
    const t = Math.max(prev >> 12, Math.min(7, j1 + 2 - j * tile))
    g.bounds[k] = l | b << 4 | r << 8 | t << 12
    g.dirty[k] |= 1
    g.recent[k] = 1
    if (rest && g.awake[k] < rest) g.awake[k] = rest
    if (rest && g.pack) {
      if (!g.trail[k]) g.lastFall[k] = g.pack.snowfall
      if (rest > 2 || !g.trail[k]) g.age[k] = 0
      g.trail[k] = 1
    }
    if (rest && g.basin) { g.basin[k] |= 1; g.pendingPools = true }
  }
}

function pressLevel(bed, g, s) {
  const { soil, stats } = bed
  g.raster = false
  const { weights, area } = g
  const { offset, pressure, compression, damage, liquid, crust, step, n, m, w } = g
  const loose = Math.abs(s.slip)
  const pressedClay = s.clay && s.type === 'boot', crusted = s.snow && s.type === 'boot'
  const spread = Math.max((pressedClay ? .098 : crusted && bed.pack ? .078 : soil.spread) * (1 + .26 * loose), 1.82 * step,
    s.type === 'tyre' ? s.r * (1.24 + .62 * (1 - soil.pores)) : s.clay && s.type === 'body' ? s.r * .85 : 0)
  const snow = bed.kind === 'snow', litter = bed.kind === 'leaves'
  const clayRoll = s.clay && s.type === 'tyre'
  const cohesive = clayRoll || s.clay && s.type === 'body'
  const blur = Math.max(cohesive ? Math.min(.012, s.r * .134) : pressedClay ? .0022 : crusted && g.pack ? .0061 : litter ? .0048 : s.granular ? .0067 : s.type === 'barefoot' ? .0038 : .0053, step * .652)
  const wall = cohesive ? Math.min(.013, s.r * .16) : pressedClay ? .0045 : litter ? .0041 : snow ? .006 : bed.kind === 'sand' ? .0067 : .008
  const margin = spread + blur + wall
  const rollingClay = clayRoll && s.tread === 'truck'
  // A moving runner sweeps the bank ahead of its curved nose. A long
  // authored sweep still spreads the bulk along both rails.
  const runner = g.pack && s.type === 'sledge' && s.distance > 0 ?
    smooth(.08, 1.48, s.speed) * smooth(.36, .088, s.distance) * smooth(0, .64, s.load) : 0
  const length = runner ? s.half + margin : s.rolling ? s.half + (rollingClay ? .089 : 0) + (blur + wall) * Math.max(1, s.half / s.r) :
    s.half + Math.abs(s.slide) + margin
  const half = s.r + margin
  const ax = Math.abs(s.dz) * half + Math.abs(s.dx) * length
  const az = Math.abs(s.dx) * half + Math.abs(s.dz) * length
  const i0 = Math.max(0, Math.ceil((Math.min(s.x, s.ax) - ax - g.x) / step))
  const i1 = Math.min(n, Math.floor((Math.max(s.x, s.ax) + ax - g.x) / step))
  const j0 = Math.max(0, Math.ceil((Math.min(s.z, s.az) - az - g.z) / step))
  const j1 = Math.min(m, Math.floor((Math.max(s.z, s.az) + az - g.z) / step))
  if (i0 > i1 || j0 > j1 || i0 >= g.hiddenX && i1 <= g.hiddenRight && j0 >= g.hiddenZ && j1 <= g.hiddenBottom) return false
  g.raster = true
  g.i0 = i0
  g.i1 = i1
  g.j0 = j0
  g.j1 = j1
  const depth = bed.sink * s.depthScale
  const dune = g.granular && s.type === 'barefoot'
  const phase = dune ? hash(Math.floor(s.x * 17), Math.floor(s.z * 17), bed.seed) : 0
  const lobes = 13 + Math.floor(phase * 9)
  const shear = s.rolling ? clamp(loose * .94 + Math.abs(s.steer) * .68) :
    clamp(Math.abs(s.slide) * 11) * smooth(.48, 1, s.phase)
  const dragX = Math.abs(s.dx) > .42 ? Math.sign(s.dx) : 0
  const dragZ = Math.abs(s.dz) > .42 ? Math.sign(s.dz) : 0
  const drag = dragZ * w + dragX
  const rake = s.steer * .53 + s.side * .05
  const churn = loose * .48 + Math.abs(s.steer) * .27
  const reach = runner ? Math.min(s.r, .029) : 0
  const forward = 1 - .834 * runner
  const bond = runner ? smooth(0, .47, g.pack.cohesion) : 0
  let sum = 0, moved = 0, carried = 0, changed = false
  let shearLeft = n, shearRight = 0, shearStart = m, shearEnd = 0
  let left = n, right = 0, start = m, end = 0
  for (let j = j0; j <= j1; j++) {
    const z = g.z + j * step - s.az
    for (let i = i0, k = j * w + i; i <= i1; i++, k++) {
      const x = g.x + i * step - s.ax, across = z * s.dx - x * s.dz
      const along = x * s.dx + z * s.dz
      weights[k] = 0
      if (!area[k] || Math.abs(across) > s.r * 1.25 + margin ||
        along < -s.half - margin - Math.abs(s.slide) || along > s.distance + s.half + margin + Math.abs(s.slide)) continue
      const grit = crust[k]
      // Wall failure acts on a cohesive piece, not on independent grains
      // from the lip to the floor. Keep the high frequencies on the rim.
      const fault = (snow || bed.kind === 'mud') && i && i < n && j && j < m ?
        .28 * grit + .18 * (crust[k - 1] + crust[k + 1] + crust[k - w] + crust[k + w]) : grit
      profile(s, across, along, crusted ? fault * .69 : grit, blur)
      const slab = g.peds ? g.peds[k] / 127 : 0
      const tear = clayRoll ? .0024 * slab * smooth(.7, 1, Math.abs(across) / s.r) : 0
      let d = s.border + tear + fault * wall *
        (s.type === 'barefoot' ? .59 : crusted ? (g.pack ? .083 : .247) : snow ? .73 : pressedClay ? 1.73 : cohesive ? .31 : 1.36)
      // A broken slab settles farther into the cut than its intact neighbour.
      // Keep that collapse in the volume solve, including the sheared edge.
      const broken = crusted ? smooth(-.12, .53, across * s.side / s.r) : 0
      const wx = g.x + i * step, wz = g.z + j * step
      const plate = crusted ? grain(wx * 21 - wz * 17, wx * 13 + wz * 27, bed.seed + 8) : 0
      const spall = crusted && g.pack ? .0073 + .0034 * broken + plate * .0049 : crusted ? .005 + smooth(-.28, .29, plate + .154 * fault) * (.004 + .011 * broken) :
        snow ? smooth(-.27, .23, fault) * .009 : 0
      const inner = s.type === 'barefoot' ? blur + .001 : blur + wall * .92 + spall
      if (crusted && d > -blur - spall && d < inner) {
        // Sample along the newly exposed depth. Projecting the crust
        // down the wall would extrude the same flutes from top to bottom.
        const h = depth * smooth(-blur - .55 * spall, inner, d)
        const grains = grain(wx * 116 + 73 * h, wz * 129 - 111 * h, bed.seed + 714)
        d += grains * (g.pack ? .00053 : .00087) * clamp(.0026 / step)
        if (g.pack) {
          // A piece breaking away can widen the top of a cut without
          // extruding its outline vertically down the whole pressed face.
          const ledge = grain(wx * 47 + h * 42, wz * 53 - h * 31, bed.seed + 45)
          d += smooth(.017, .001, h) * broken * (.0037 * plate + .0021 * ledge)
          d += .0013 * ledge * smooth(.002, .013, h)
        }
      }
      const heel = litter && s.type === 'boot' ? .087 * s.slot : 0
      const cushion = crusted && g.pack ? .072 * s.slot : 0
      const pad = litter && s.dragged ? .12 + .88 * smooth(-.009, s.r * .93, d) : 1
      const force = smooth(-blur - .55 * spall, inner, d) * Math.max(0, s.relief - heel + cushion) * s.weight * pad
      let dirty = false
      if (force > .001) {
        // Plough the previously loaded lip into the older tread. A skid
        // trades height with the trailing neighbour before the next cut.
        if (shear > .042 && pressure[k] > .13 && i > 0 && i < n && j > 0 && j < m &&
          area[k] === 1 && area[k - drag] === 1) {
          const smear = (offset[k] - offset[k - drag]) * .33 * shear * clamp(force)
          if (Math.abs(smear) > .000002) {
            offset[k] -= smear
            offset[k - drag] += smear
            shearLeft = Math.min(shearLeft, i - dragX)
            shearRight = Math.max(shearRight, i - dragX)
            shearStart = Math.min(shearStart, j - dragZ)
            shearEnd = Math.max(shearEnd, j - dragZ)
            dirty = true
          }
        }
        const tearing = rollingClay ? .192 * fault * shear : s.clay ? .29 * grit * shear : 0
        const p = Math.min(1.63, force * (1 - (snow ? .115 * fault : pressedClay ? .076 * fault : rollingClay ? .072 * fault : grit * .16) - tearing))
        // At the feathered edge only a fraction of the existing bank
        // is under load. Erasing it at the very first positive pressure
        // would cut a one-column cliff across a travelling bow.
        const support = cohesive && offset[k] > 0 ? offset[k] * smooth(inner, -blur, d) : 0
        const target = support - depth * p
        const loss = offset[k] - target
        if (loss > .000001) {
          // A second pass over an earlier berm cannot compact its voids twice.
          const buried = g.pack ? Math.max(0, g.imported[k]) * soil.pores : 0
          const pore = Math.min(loss * soil.pores, Math.max(0, -target * soil.pores + buried - compression[k]))
          compression[k] += pore
          if (runner && offset[k] > 0) carried += Math.min(offset[k], loss - pore) * area[k]
          offset[k] = target
          if (g.pack) g.split[k] = 0
          if (liquid) {
            // A fast rolling load expresses most of the water immediately.
            // A planted load leaves more in the pores to seep out later.
            const water = pore * soil.water * bed.wetness
            const held = g.retained ? water * (s.rolling ? .19 : .91) : 0
            liquid[k] += water - held
            if (held) g.retained[k] += held
          }
          moved += (loss - pore) * area[k]
          dirty = true
        }
        const stress = clamp(force * (.87 + churn))
        const scar = clamp(stress * (churn + .16 + Math.max(0, -grit) * .66))
        if (stress > pressure[k] + .0001 || scar > damage[k] + .0001) {
          pressure[k] = Math.max(pressure[k], stress)
          damage[k] = Math.max(damage[k], scar)
          dirty = true
        }
      }
      // Broad, nonuniform banks instead of an outline around the stamp.
      // In cohesive soil some material extrudes into the channels between lugs.
      const out = (-d - blur * .42 - .65 * spall) / spread
      let pile = 0
      if (out > 0 && out < 1) {
        const a = 1 - out
        const lateral = s.lateral > 0 ? 1 : -1
        pile = out * a * (.32 + .68 * a * a) * s.shoulder * (1 + rake * lateral) *
          (dune ? .85 + .48 * grit : clamp(.74 + 1.87 * grit, .07, 1.82))
        if (cohesive) {
          // A wet shoulder yields as a continuous roll. Give its crest
          // and both feet zero slope. Fracture can nick the lip but cannot
          // multiply its height twice at the same grain boundary.
          const lip = smooth(0, .207, out) * smooth(.96, .18, out)
          const split = smooth(.02, .23, out) * smooth(.59, .25, out)
          const yielding = .17 - .108 * bed.wetness
          const fold = 1 + yielding * (slab * split + .63 * fault)
          pile = lip * fold * .192 * s.shoulder * (1 + rake * lateral)
          // Under a loaded tread the clay also squeezes out along the edge
          // itself. The slabs carry this narrow bead to uneven heights.
          if (rollingClay) pile += .06 * smooth(0, .045, out) * smooth(.2, .07, out) *
            s.shoulder * clamp(.85 + .5 * slab + .4 * fault, .2, 1.6)
        } else if (pressedClay) {
          // A short split in a stretched lip. Keep a softer displaced
          // apron beneath the break and move the surplus to its sides.
          const seam = g.peds ? smooth(-.51, -.087, g.peds[k] / 127) : smooth(.014, .116, Math.abs(fault - .029))
          const ridge = smooth(.39, .041, out) * (.22 + .78 * seam)
          pile = out * a * (.536 + 1.28 * ridge) * s.shoulder *
            clamp(.952 + 1.16 * fault + .23 * grit, .42, 1.39) * (1 + rake * lateral)
        } else if (crusted) {
          const shard = smooth(-.137, .116, plate + .173 * fault)
          const block = broken ? fracturePlane(wx * 3.22, wz * 3.41, bed.seed + 11, 1.32 * fault, true) / 127 : 0
          // The top crust breaks in place. The continuous powder apron
          // beneath each plane also supports the small loose fragments.
          const cap = (.596 + 1.41 * shard) * (1 + .429 * block)
          pile = out * a * (.49 + .54 * a) * s.shoulder *
            (.429 + .213 * fault + broken * cap) * (1 + rake * lateral)
        } else if (dune) {
          // Small breaches in the lip open into wider fans downslope.
          // Vary the receiving weights, keeping the displaced mass fixed.
          const angle = Math.atan2(along / s.half, across / s.r)
          const finger = (angle / (2 * Math.PI) + .5) * lobes + .24 * grit + phase
          const band = Math.round(finger)
          const id = (band + lobes) % lobes
          const gap = hash(id, phase * 1711, bed.seed)
          const width = .154 + (.184 + .14 * gap) * out
          const fan = smooth(width, .018, Math.abs(finger - band + (gap - .5) * .32))
          const gx = (i < n ? g.base[k + 1] : g.base[k]) - (i ? g.base[k - 1] : g.base[k])
          const gz = (j < m ? g.base[k + w] : g.base[k]) - (j ? g.base[k - w] : g.base[k])
          const grade = (gx * x + gz * z) / (2 * step * Math.max(.02, Math.sqrt(x * x + z * z)))
          pile *= (.779 + (.32 + .93 * out) * fan) * clamp(1 - 1.57 * grade, .36, 1.68)
        }
      } else if (s.slot > 0 && bed.kind === 'mud') pile = (rollingClay ? .0095 : pressedClay ? .0051 : .009) * s.slot * (.65 + grit)
      let bow = 0
      if (runner) pile *= forward
      if (runner && Math.abs(across) < 2.87 * s.r) {
        const u = Math.abs(across) / s.r, lead = along - s.distance
        // The middle meets the upturned tip first. The shoulder spills
        // backwards in two arcs, with the old crest feeding the next one.
        const ahead = lead - s.half - reach * (1.67 - .42 * u - .44 * u * u + .17 * fault)
        const width = reach * (1.14 + .26 * u) + step
        // A bonded patch can travel with the tip until its unsupported
        // face rolls away. Opposite shoulders inherit different faults.
        const patch = g.fabric[k] / 255
        const head = smooth(2.78, .65, u) * runner
        const pickup = runner * smooth(2.87, .99, u)
        const old = (ahead + s.distance) / (1.155 * width)
        if (pickup && old > -1 && old < 1 && offset[k] > 0 && area[k]) {
          const push = offset[k] * pickup * (1 - old ** 4) * clamp(s.distance / width * 2.97)
          offset[k] -= push
          moved += push * area[k]
          carried += push * area[k]
          dirty = true
        }
        // Each bonded patch rides up as a unit until it shears off.
        // Shift its lip along the contact line, then reduce support
        // across the joint. The receiving weights are normalised below.
        const spill = smooth(.67, 1.49, u)
        // A cell straddling a fault is supported by both sides. Blend
        // their lift over one column, leaving the full tilt in the core.
        const support = i && i < n && j && j < m ?
          (g.fabric[k - 1] + g.fabric[k + 1] + g.fabric[k - w] + g.fabric[k + w]) / 1020 : patch
        const fold = (.52 * patch + .48 * support - .5) * bond
        const rise = ahead / width - fold * (.93 - .58 * spill)
        const ridge = Math.max(0, 1 - rise * rise)
        bow = head * ridge * ridge * smooth(.002, .016, -d)
        if (bow) {
          const label = g.fabric[k]
          const acrossJoint = i > 0 && i < n && (g.fabric[k + 1] !== label || g.fabric[k - 1] !== label)
          const alongJoint = j > 0 && j < m && (g.fabric[k + w] !== label || g.fabric[k - w] !== label)
          const joint = acrossJoint || alongJoint ? bond * .334 : 0
          const fracture = smooth(.023, .059, offset[k]) * (.64 + .36 * patch)
          const flank = fault + Math.sign(across) * s.steer
          pile += bow * (3.17 + .53 * fault + .16 * grit) *
            (1 - fold * (.79 + .34 * spill)) * (1 - joint) * (1 + .76 * spill - .61 * fracture) * (1 + flank * .19)
        }
      }
      if (pile > 0) {
        if (g.pack) {
          const label = g.fabric[k] / 255
          // A fractured plate has a supported top. Limit the prominence
          // of a single high column before normalising the receiving mass.
          pile *= 1 + (.62 - 1.18 * label) * g.pack.cohesion
          if (crusted) pile /= 1 + 3.73 * pile
          else if (bow) pile /= 1 + .205 * pile
        }
        const fill = 1 + Math.max(0, offset[k]) / ((cohesive ? .79 : .31 + 2.74 * bow) * depth)
        pile /= fill * fill * fill
        weights[k] = pile
        sum += pile * area[k]
      }
      if (dirty || pile > 0) {
        changed ||= dirty
        left = Math.min(left, i)
        right = Math.max(right, i)
        start = Math.min(start, j)
        end = Math.max(end, j)
      }
    }
  }
  g.i0 = left
  g.i1 = right
  g.j0 = start
  g.j1 = end
  // A shear edits the preceding column too. It is already inside the
  // awake halo but its filtered normals may extend one vertex beyond it.
  // Leave both the relaxation budget and the deposit weights untouched.
  if (shearLeft <= shearRight && (shearLeft < left || shearRight > right || shearStart < start || shearEnd > end))
    markTiles(g, shearLeft, shearRight, shearStart, shearEnd, 0)
  g.raster = changed || sum > 0
  // Carried snow can shed some fresh chips. Never count the whole
  // travelling crest as newly entrained powder on every substep.
  g.entrained = (moved - .87 * carried) * step * step
  g.sum = sum
  bed.moved += moved * step * step
  bed.entrained += g.entrained
  bed.receivers += sum * step * step
  stats.pressedCells += (i1 - i0 + 1) * (j1 - j0 + 1)
  return changed
}

// Between truck lugs the rubber lifts a narrow rib. The squeezed liquid
// can escape along either side of the groove before slow gravity flow
// resumes. Only transfer to open columns inside the current dirty bounds.
function drainRib(g, k, row, dx, dz, load) {
  const { base, offset, liquid, area, i0, i1, j0, j1, w } = g
  if (area[k] !== 1 || offset[k] >= 0 || liquid[k] < .00012) return
  const col = k % w
  const level = base[k] + offset[k] + liquid[k]
  const available = (liquid[k] - .00009) * Math.min(.97, .87 * load)
  let furthest = 0, drop = .001
  for (let side = -1; side <= 1; side += 2) {
    const i = col + side * dx, j = row + side * dz
    if (i < i0 || i > i1 || j < j0 || j > j1) continue
    const q = j * w + i
    if (area[q] !== 1 || offset[q] >= offset[k]) continue
    const head = level - (base[q] + offset[q] + liquid[q])
    if (head > drop) { drop = head; furthest = q }
  }
  if (!furthest) return
  const flow = Math.min(.44 * drop, available)
  liquid[k] -= flow
  liquid[furthest] += flow
}

function deposit(bed, g, s, amount) {
  const { weights, area, offset, w, step, i0, i1, j0, j1 } = g
  const seeds = bed.ejecta
  const reach = s.clay && s.type === 'tyre' && s.tread === 'truck' && g.liquid ?
    Math.min(s.pitch * .364, s.half * .59) / step : 0
  const dx = Math.round(reach * s.dx), dz = Math.round(reach * s.dz)
  const density = Math.min(1, bed.cell / step * 1.35) ** 2
  // A quiet distributed preload expresses pore water without throwing
  // a ring of airborne particles from the perimeter of the depression.
  const staticLoad = s.type === 'body' && !s.speed && !s.impact && !s.distance
  const samples = seeds && !staticLoad && g === bed.emitter ? Math.min(seeds.length / 3,
    Math.ceil(g.entrained * density * (s.rolling ? bed.pack ? 194000 : 35000 : 304000))) : 0
  const interval = samples ? g.sum / samples : Infinity
  let pick = interval * .47, accumulated = 0
  if (amount > 0) for (let j = j0; j <= j1; j++) {
    for (let k = j * w + i0, last = j * w + i1; k <= last; k++) {
      if (!weights[k]) continue
      offset[k] += weights[k] * amount
      if (g.pack) loadLip(g, k, j, s, g.pack)
      if (reach >= 1.5) drainRib(g, k, j, dx, dz, s.load)
      if (samples) {
        accumulated += weights[k] * area[k]
        if (accumulated > pick && bed.hits < samples) {
          const m = 3 * bed.hits++
          seeds[m] = g.x + (k % w) * step
          seeds[m + 1] = g.z + j * step
          seeds[m + 2] = offset[k]
          pick += interval
        }
      }
    }
  }
  markTiles(g, i0, i1, j0, j1, bed.rest)
}

// A returning chip packs its own shallow seat. It is a tracer of a
// previous deposit, so only the newly displaced surface participates.
// Do not mint a second clod volume or recursively fire another impulse.
export function seatImpact(bed, g, x, z, radius, speed) {
  if (!g.pack || radius < .72 * g.step || speed < .29) return false
  const reach = 1.12 * radius + .54 * g.step
  const u = (x - g.x) / g.step, v = (z - g.z) / g.step, span = reach / g.step
  const left = Math.max(0, Math.ceil(u - span)), right = Math.min(g.n, Math.floor(u + span))
  const start = Math.max(0, Math.ceil(v - span)), end = Math.min(g.m, Math.floor(v + span))
  const depth = Math.min(.0056, radius * (.085 + .117 * clamp(speed * .81)))
  let cut = 0, rim = 0
  for (let j = start; j <= end; j++) for (let i = left; i <= right; i++) {
    const k = j * g.w + i
    g.weights[k] = 0
    if (!g.area[k]) continue
    const d = ((u - i) ** 2 + (v - j) ** 2) / (span * span)
    if (d >= 1) continue
    if (d < .5) {
      const dh = depth * (1 - 2 * d) ** 2 * (1 - .86 * g.pressure[k])
      g.offset[k] -= dh
      g.weights[k] = -dh
      cut += dh * g.area[k]
      g.pressure[k] = Math.max(g.pressure[k], .29 * dh / depth)
    } else {
      const w = 1 - 16 * (d - .75) ** 2
      g.weights[k] = w
      rim += w * g.area[k]
    }
  }
  if (!cut) return false
  const bank = Math.min(.26 * cut, .27 * depth * rim), fraction = 1 - bank / cut
  for (let j = start; j <= end; j++) for (let i = left; i <= right; i++) {
    const k = j * g.w + i, w = g.weights[k]
    if (w < 0) g.compression[k] -= w * fraction
    else if (w > 0) g.offset[k] += w * bank / rim
  }
  markTiles(g, left, right, start, end, 2)
  refreshRims(bed.levels, markTiles)
  bed.cached = false
  return true
}

function containOverflow(g, volume, rest) {
  // A stamp can enclose an entire very small bed. Use the closed perimeter
  // instead of losing the displaced volume or dividing by a vanishing weight.
  const amount = volume / ((g.n + g.m - 1) * g.step * g.step)
  for (let i = 0; i <= g.n; i++) {
    g.offset[i] += amount
    g.offset[g.m * g.w + i] += amount
  }
  for (let j = 1; j < g.m; j++) {
    g.offset[j * g.w] += amount
    g.offset[j * g.w + g.n] += amount
  }
  markTiles(g, 0, g.n, 0, g.m, rest)
}

export function stampBed(bed, mark, phased = false) {
  const s = bed.shape
  if (!prepare(s, mark)) return false
  s.granular = bed.kind === 'sand' && s.type === 'barefoot'
  s.clay = bed.kind === 'mud'
  s.snow = bed.kind === 'snow'
  // A partial stamp also has an unloaded forefoot. The stream tells
  // us when phase one is toe-off instead of a complete impression.
  s.striding = !!bed.pack && s.type === 'boot' && !s.run && (s.phase < 1 || phased === true)
  bed.hits = bed.moved = bed.entrained = bed.receivers = 0
  if (bed.ejecta) bed.emitter = containing(bed, s.x, s.z)
  let hit = false
  const levels = bed.levels
  for (let i = levels.length - 1; i >= 0; i--) hit = pressLevel(bed, levels[i], s) || hit
  if (!hit) return false
  const amount = bed.receivers ? bed.moved / bed.receivers : 0
  for (let i = 0; i < levels.length; i++) if (levels[i].raster) deposit(bed, levels[i], s, amount)
  const overflow = bed.moved - amount * bed.receivers
  if (overflow > 1e-12) containOverflow(levels[levels.length - 1], overflow, bed.rest)
  refreshRims(levels, markTiles)
  return true
}

// Pairwise finite-volume transfers. A difference below the local friction
// cone cannot move the soil. Water moves according to the free-surface head.
function exchange(g, i, j, threshold, mobility) {
  const { offset, base, liquid, area } = g
  if (!offset[i] && !offset[j] && (!liquid || !liquid[i] && !liquid[j])) return 0
  const a = area[i], b = area[j], span = Math.min(a, b)
  if (!span) return 0
  if (g.granular) {
    // Compressed pads hold a steeper inner face. Loose banks still
    // collapse at the configured repose angle.
    const packed = Math.min(g.pressure[i], g.pressure[j])
    threshold *= 1 + .59 * packed
  }
  else if (g.basin && g.pressure[i] > .17 && g.pressure[j] > .17) {
    // The compressed clay can support short steep cut faces even when
    // the loose material above them has already slumped.
    const packed = smooth(.17, .41, Math.min(g.pressure[i], g.pressure[j]))
    threshold *= 1 + 2.45 * packed
    mobility *= 1 - .68 * packed
  }
  else if (g.pack) {
    const donor = base[i] + offset[i] > base[j] + offset[j] ? i : j
    const packed = clamp(g.pressure[donor] * 1.36)
    const crust = g.fabric[donor] / 255
    // A coherent cap can bridge the opening until its support fails.
    // The compressed layer still holds a much steeper cut than its debris.
    const intact = offset[donor] <= 0 ? 1 : .16 + .84 * crust * crust
    const holding = g.split[donor] ? 1 : 0
    const strength = Math.max(holding, packed, g.pack.cohesion * intact * (1 - .5 * g.damage[donor]))
    threshold *= .142 + 1.31 * strength + g.bond
    mobility *= 2.43 - 1.87 * strength
  }
  else if (g.snow && g.pressure[i] > .24 && g.pressure[j] > .24) {
    // Narrow ridges trapped under a sole crumble more readily than the
    // intact outside crust. Keep the transfer conservative.
    const crushed = smooth(.24, .59, Math.min(g.pressure[i], g.pressure[j]))
    threshold *= 1 - .42 * crushed
    mobility *= 1 + .68 * crushed
  }
  const natural = base[i] - base[j]
  threshold = Math.max(threshold, Math.abs(natural))
  const dh = natural + offset[i] - offset[j]
  let movement = 0
  if (Math.abs(dh) > threshold) {
    const q = (dh - Math.sign(dh) * threshold) * mobility * span
    if (Math.abs(q) > (g.pack ? .000022 : .0000004)) {
      offset[i] -= q / a
      offset[j] += q / b
      movement = Math.abs(q)
    }
  }
  if (g.pack?.speed && Math.abs(dh) > .0001) {
    // Surface transport down the wind-facing gradient of a bank. This
    // removes exactly the amount the receiving half column gains.
    const dx = j - i === 1
    const along = (dx ? g.pack.windX : g.pack.windZ) * Math.sign(dh)
    const lip = dh > 0 ? offset[i] : offset[j]
    if (along > 0 && lip > .00004) {
      const q = Math.sign(dh) * Math.min(lip, Math.abs(dh) * .065) * span * clamp(along / 7)
      if (Math.abs(q) > .0000004) {
        offset[i] -= q / a
        offset[j] += q / b
        movement += Math.abs(q)
      }
    }
  }
  if (liquid && (liquid[i] || liquid[j]) && !(g.basin && connected(g, i) && connected(g, j))) {
    // Inside a basin the projection owns the head. Across its shoreline
    // use that same filtered floor or a high dry cell can be flooded and
    // drained again at every tick without changing a single sample.
    const slope = g.basin ? vertexHeight(g, i % g.w, Math.floor(i / g.w), false) -
      vertexHeight(g, j % g.w, Math.floor(j / g.w), false) : dh
    const flow = clamp((slope + liquid[i] - liquid[j]) * .24 * span, -liquid[j] * b, liquid[i] * a)
    if (Math.abs(flow) > .0000004) {
      liquid[i] -= flow / a
      liquid[j] += flow / b
      movement += Math.abs(flow)
    }
  }
  return movement
}

// Exchange between the two half columns at aligned clipmap vertices. Their
// areas differ by a factor of nine even along a straight edge.
function seam(g, i, j, k) {
  const parent = g.coarse
  const x = g.parentX + i / 3, z = g.parentZ + j / 3
  const q = z * parent.w + x, ratio = g.area[k] / (9 * parent.area[q])
  const soil = (g.offset[k] - parent.offset[q]) * .36
  const water = g.liquid ? (g.liquid[k] - parent.liquid[q]) * .36 : 0
  const movement = Math.abs(soil) + Math.abs(water)
  if (movement > .000001) {
    g.offset[k] -= soil
    parent.offset[q] += soil * ratio
    if (g.liquid) {
      g.liquid[k] -= water
      parent.liquid[q] += water * ratio
    }
    markTiles(parent, x, x, z, z, 2)
    return movement
  }
  return 0
}

function relax(bed, g) {
  const { step, n, m, w, tiles, awake } = g
  const threshold = bed.slope * step, mobility = bed.mobility
  let budget = bed.tileBudget
  for (let left = awake.length; left && budget; left--) {
    const t = g.cursor = (g.cursor + 1) % awake.length
    if (!awake[t]) continue
    awake[t]--
    budget--
    bed.stats.activeTiles++
    const i0 = (t % tiles) * tile, j0 = Math.floor(t / tiles) * tile
    const i1 = Math.min(n, i0 + tile - 1), j1 = Math.min(m, j0 + tile - 1)
    const pack = g.pack
    const snowfall = pack ? pack.snowfall - g.lastFall[t] : 0
    if (pack) {
      // Loose particles settle into interlocking grains. As the strength
      // recovers the small residual fluxes fall below the friction cone.
      g.age[t] = Math.min(42, g.age[t] + 1)
      g.bond = smooth(8, 42, g.age[t]) * (.72 + pack.cohesion * .8)
      g.lastFall[t] = pack.snowfall
    }
    let change = 0, wait = false, disturbed = false
    let x0 = n, z0 = m, x1 = 0, z1 = 0
    for (let j = j0; j <= j1; j++) for (let i = i0, k = j * w + i; i <= i1; i++, k++) {
      let moved = 0
      if (pack) {
        if (g.split[k]) {
          const result = releaseLip(g, i, j, k, pack.tick)
          if (result < 0) wait = true
          else if (result) {
            const u = (result - 1) % w, v = Math.floor((result - 1) / w)
            markTiles(g, u, u, v, v, 2)
            moved = 1
          }
        }
        if (snowfall > 0) moved += bury(g, i, j, k, snowfall, pack.speed)
        if (g.area[k] && (g.offset[k] || g.pressure[k] || g.damage[k])) disturbed = true
      }
      if (g.retained && g.area[k] && g.retained[k] > 0) {
        const left = g.retained[k]
        moved = left < .000001 ? left : left * bed.release
        g.retained[k] -= moved
        g.liquid[k] += moved
      }
      if (i < n) moved += exchange(g, k, k + 1, threshold, mobility)
      if (j < m) moved += exchange(g, k, k + w, threshold, mobility)
      if (g.granular && j < m) {
        // Include diagonal escape paths. A diagonal step has a longer
        // horizontal run, so use the same physical angle on every face.
        if (i < n) moved += exchange(g, k, k + w + 1, threshold * Math.SQRT2, mobility * .48)
        if (i) moved += exchange(g, k, k + w - 1, threshold * Math.SQRT2, mobility * .48)
      }
      if (g.coarse && (i === 0 || j === 0 || i === n || j === m) && i % 3 === 0 && j % 3 === 0)
        moved += seam(g, i, j, k)
      if (!moved) continue
      x0 = Math.min(x0, g.granular ? Math.max(0, i - 1) : i)
      z0 = Math.min(z0, j)
      x1 = Math.max(x1, i + 1)
      z1 = Math.max(z1, j + 1)
      change += moved
    }
    // A transfer can cross the edge of a sleeping tile. Keep only the
    // receiving neighbourhood awake and stop when flux falls below a micron.
    if (change) markTiles(g, x0, x1, z0, z1, 2)
    else if (wait || pack?.accumulation && disturbed) {
      awake[t] = 1
      g.schedule.active = true
    }
    else {
      awake[t] = 0
      if (pack && !disturbed) g.trail[t] = 0
    }
  }
  // If the budget ran out, the unvisited suffix may still hold work.
  if (!budget) g.schedule.active = true
}

// A change that the water table has not followed yet.
export function waterWaiting(bed) {
  for (let i = 0; i < bed.levels.length; i++) if (bed.levels[i].pendingPools) return true
  return false
}

export function poolBed(bed) {
  if (bed.pools && !(bed.waterDue > 1e-6)) {
    if (waterWaiting(bed)) bed.waterDue = bed.waterInterval
    settlePools(bed.pools, vertexHeight, markTiles, tile)
    refreshRims(bed.levels, markTiles)
  }
}

export function advanceBed(bed, seconds) {
  if (!(seconds >= 0 && Number.isFinite(seconds))) throw RangeError('Expected elapsed seconds')
  bed.stats.activeTiles = 0
  if (bed.pack && !bed.pack.active && !(bed.pack.accumulation && bed.pack.settled)) return
  bed.remainder += Math.min(.25, seconds)
  while (bed.remainder + 1e-10 >= 1 / 30) {
    bed.remainder -= 1 / 30
    if (bed.pack) {
      bed.pack.tick++
      bed.pack.snowfall += bed.pack.accumulation / 30
      if (!bed.pack.active) continue
    }
    // Each transfer, waiting fracture or exhausted level re-arms the
    // scheduler. No second walk over the awake arrays is necessary.
    bed.schedule.active = false
    for (let i = 0; i < bed.levels.length; i++) relax(bed, bed.levels[i])
    refreshRims(bed.levels, markTiles)
    poolBed(bed)
  }
}

export function containing(bed, x, z) {
  for (let i = 0; i < bed.levels.length; i++) {
    const g = bed.levels[i]
    if (x >= g.x && z >= g.z && x <= g.x + g.n * g.step && z <= g.z + g.m * g.step) return g
  }
  return null
}

// Exactly the surface sent to Three, including the fine-to-coarse blend.
// Queries can happen between stamping and upload, so compute the four
// neighbouring heights from the current columns rather than stale vertices.
export function vertexHeight(g, i, j, free, cached = false) {
  const { w, n, m, coarse, step, base, offset } = g
  const k = j * w + i, rim = Math.min(i, j, n - i, m - j)
  // A level pool is measured above the filtered *solid*. Filtering its
  // depth a second time would round the shoreline and bow the free plane.
  const film = free && !g.basin && g.liquid
  // The water is added last, so every sum rounds the same way in both cases.
  let y = base[k] + offset[k]
  if (film) y += film[k]
  if (rim > 0) {
    const a = k - w, b = k + w
    let left = base[k - 1] + offset[k - 1], right = base[k + 1] + offset[k + 1]
    let low = base[a] + offset[a], high = base[b] + offset[b]
    if (film) { left += film[k - 1]; right += film[k + 1]; low += film[a]; high += film[b] }
    const cross = left + right + low + high
    if (g.wideFilter && step < .009) {
      // Isotropic footprint over the steep walls. The four corners
      // reach between axial samples without widening the normal halo.
      let p = base[a - 1] + offset[a - 1], q = base[a + 1] + offset[a + 1]
      let r = base[b - 1] + offset[b - 1], s = base[b + 1] + offset[b + 1]
      if (film) { p += film[a - 1]; q += film[a + 1]; r += film[b - 1]; s += film[b + 1] }
      y = .25 * y + .125 * cross + .0625 * (p + q + r + s)
    } else y = .61 * y + .0975 * cross
  }
  if (g.basin && free) {
    // At a projected seam the shared head was solved over the stitched
    // solid. Blend that solid only once, then add the column's depth.
    if (coarse?.basin && rim < tile) {
      const h = bedHeight(coarse, g.x + i * step, g.z + j * step, false)
      return mix(h, y, smooth(0, tile, rim)) + g.liquid[k]
    }
    y += g.liquid[k]
  }
  if (!coarse || rim >= tile) return y
  const h = bedHeight(coarse, g.x + i * step, g.z + j * step, free, cached)
  return mix(h, y, smooth(0, tile, rim))
}

export function bedHeight(g, x, z, free = false, cached = false) {
  const { n, m, w, step } = g
  const u = clamp((x - g.x) / step, 0, n), v = clamp((z - g.z) / step, 0, m)
  const i = Math.min(n - 1, Math.floor(u)), j = Math.min(m - 1, Math.floor(v))
  const a = u - i, b = v - j, k = j * w + i
  // The mesh diagonal connects (i+1, j) to (i, j+1).
  const right = cached ? g.top[k + 1] : vertexHeight(g, i + 1, j, free)
  const lower = cached ? g.top[k + w] : vertexHeight(g, i, j + 1, free)
  if (a + b <= 1) {
    const start = cached ? g.top[k] : vertexHeight(g, i, j, free)
    return start * (1 - a - b) + right * a + lower * b
  }
  const end = cached ? g.top[k + w + 1] : vertexHeight(g, i + 1, j + 1, free)
  return end * (a + b - 1) + right * (1 - b) + lower * (1 - a)
}

function bilinear(field, k, row, u, v) {
  return mix(mix(field[k], field[k + 1], u), mix(field[k + row], field[k + row + 1], u), v)
}

// Normalized loose fraction of material freed by fracture or piled above
// rest. Pressure locks that fraction down. Both handoff paths use the
// same constitutive rule, independent of the host's shading model.
export function looseFraction(bed, change, pressure, damage) {
  const disturbed = Math.max(damage, clamp(change / (.42 * bed.sink)))
  const bond = bed.pack ? bed.pack.cohesion * (1 - damage) : 0
  return disturbed * (1 - pressure) * (1 - bond)
}

function contactSample(bed, point, change, crust, retained) {
  point.heightChange = change
  point.compaction = point.pressure
  point.exposedLayer = smooth(.79, 1.16, -change / bed.cover + crust * .32)
  point.poreWater = retained
  point.looseness = looseFraction(bed, change, point.pressure, point.damage)
}

// The optical map and crystals sample a finished mesh many times. Locate
// the triangle once. All four neighbouring height queries have identical
// barycentric weights in the interior, even on the opposite diagonal.
function published(bed, g, x, z, point) {
  const { w, step, top } = g
  const u = (x - g.x) / step, v = (z - g.z) / step
  const i = Math.floor(u), j = Math.floor(v)
  if (i < 1 || j < 1 || i + 1 >= g.n || j + 1 >= g.m) return false
  const a = u - i, b = v - j, k = j * w + i, lower = a + b > 1
  const t = lower ? k + w + 1 : k
  const wa = lower ? a + b - 1 : 1 - a - b, wb = lower ? 1 - b : a, wc = lower ? 1 - a : b
  const dx = (top[t - 1] - top[t + 1]) * wa + (top[k] - top[k + 2]) * wb +
    (top[k + w - 1] - top[k + w + 1]) * wc
  const dz = (top[t - w] - top[t + w]) * wa + (top[k + 1 - w] - top[k + 1 + w]) * wb +
    (top[k] - top[k + 2 * w]) * wc
  const inv = 1 / Math.sqrt(dx * dx + dz * dz + 4 * step * step)
  point.normal[0] = dx * inv
  point.normal[1] = 2 * step * inv
  point.normal[2] = dz * inv
  point.height = top[t] * wa + top[k + 1] * wb + top[k + w] * wc
  point.pressure = bilinear(g.pressure, k, w, a, b)
  point.damage = bilinear(g.damage, k, w, a, b)
  const change = bilinear(g.offset, k, w, a, b)
  point.sinkDepth = Math.max(0, -change)
  if (bed.external || point.heightChange !== undefined) contactSample(bed, point, change, bilinear(g.crust, k, w, a, b), 0)
  point.debris = g.clodShade ? clamp(bilinear(g.clodShade, k, w, a, b) / 39) : 0
  return true
}

export function readBed(bed, x, z, point) {
  const g = containing(bed, x, z)
  if (!g) return null
  const a = g.step, normal = point.normal, cached = !!bed.pack && bed.cached && !g.liquid
  if (!(cached && published(bed, g, x, z, point))) {
    const dx = bedHeight(g, x - a, z, false, cached) - bedHeight(g, x + a, z, false, cached)
    const dz = bedHeight(g, x, z - a, false, cached) - bedHeight(g, x, z + a, false, cached)
    const inv = 1 / Math.sqrt(dx * dx + dz * dz + 4 * a * a)
    normal[0] = dx * inv
    normal[1] = 2 * a * inv
    normal[2] = dz * inv
    point.height = bedHeight(g, x, z, false, cached)
    point.pressure = sample(g, g.pressure, x, z)
    point.damage = sample(g, g.damage, x, z)
    if (bed.pack) point.debris = g.clodShade ? clamp(sample(g, g.clodShade, x, z) / 39) : 0
    else if (point.debris !== undefined) point.debris = 0
    const change = sample(g, g.offset, x, z)
    point.sinkDepth = Math.max(0, -change)
    if (bed.external || point.heightChange !== undefined) contactSample(bed, point, change, sample(g, g.crust, x, z),
      g.retained ? sample(g, g.retained, x, z) : 0)
  }
  point.material = bed.kind
  point.hard = false
  point.waterDepth = g.liquid ? Math.max(0, bedHeight(g, x, z, true) - point.height) : 0
  point.wet = clamp(bed.wetness * (.68 + point.pressure * .32) + point.waterDepth * 100)
  point.cover = clamp(1 - point.sinkDepth / bed.cover)
  point.resistance = clamp(.15 + point.pressure * .45)
  point.slide = point.wet * .65
  point.grip = 1 - point.slide
  return point
}

export const createBed = (options, prepareGround) => complete(bedStages(options, prepareGround))

export function * bedStages({
  kind = 'snow', height = flat, seed = 41, detail = 1, wetness = kind === 'mud' ? .9 : kind === 'wetSand' ? .74 : 0,
  centre = [0, 0], resolution = 288, cell = 1 / 300, layout, levels = layout?.length ?? 4,
  snow, sink = soils[kind]?.sink, cover = sink * .94, repose = 32, tileBudget = 64, seepage = 0, poreWater = soils[kind]?.water,
  waterInterval = 0,
} = {}, prepareGround) {
  const baseSoil = soils[kind]
  if (baseSoil && (!Number.isFinite(poreWater) || poreWater < 0 || poreWater > 1 || !baseSoil.water && poreWater))
    throw RangeError('Expected a pore water fraction of 0 to 1 on mud or wet sand')
  const soil = baseSoil && poreWater !== baseSoil.water ? { ...baseSoil, water: poreWater } : baseSoil
  if (!(waterInterval >= 0 && waterInterval <= 1)) throw RangeError('Expected a water interval of 0 to 1 second')
  if (!Number.isFinite(seepage) || seepage < 0) throw RangeError('Expected a non-negative seepage half-life')
  if (!soil || !(sink > 0 && cover > 0 && cell > 0) || !Number.isFinite(sink + cover + cell + centre[0] + centre[1] + detail + seed + wetness) ||
    !Number.isInteger(levels) || levels < 1 || levels > 7 || !Number.isInteger(resolution) ||
    resolution < 48 || resolution % 48 || resolution > 960 || !(repose > 0 && repose < 90) ||
    !Number.isInteger(tileBudget) || tileBudget < 1 || typeof height !== 'function')
    throw RangeError('Invalid soil, dimensions, tile budget or height function')
  if (layout && layout.length !== levels) throw RangeError('Expected dimensions for each level')
  const sizes = layout ?? Array.from({ length: levels }, () => [resolution, resolution])
  for (let i = 0; i < levels; i++) {
    const [n, m] = sizes[i]
    if (!(n >= 48 && n <= 1152 && m >= 48 && m <= 1728 && n * m <= 1152 ** 2) || n % 48 || m % 48 ||
      i && (n - sizes[i - 1][0] / 3 < tile * 2 || m - sizes[i - 1][1] / 3 < tile * 2))
      throw RangeError('Expected nested grid dimensions in multiples of 48')
  }
  const bed = {
    kind, soil, seed, height, detail, resolution, cell, sink, cover, wetness: clamp(wetness), tileBudget,
    pack: snowPack(snow, kind),
    release: seepage ? -Math.expm1(-Math.LN2 / (seepage * 30)) : 0,
    slope: kind === 'sand' ? Math.tan(repose * Math.PI / 180) : soil.slope,
    mobility: soil.mobility * (kind === 'mud' ? .2 + .8 * clamp(wetness) : 1),
    rest: soil.water ? 180 : kind === 'sand' ? 45 : 12,
    levels: [], shape: shapeState(), hits: 0, ejecta: null, emitter: null, output: { cut: 0, bank: 0, compressed: 0, water: 0 },
    moved: 0, entrained: 0, receivers: 0,
    reindex: true, remainder: 0, waterInterval, waterDue: 0,
    stats: {
      pressedCells: 0, activeTiles: 0, changedTiles: 0, uploadBytes: 0,
      airborne: 0, sticking: 0, settled: 0, foldedLeaves: 0, brokenLeaves: 0, bentGrass: 0, tornGrass: 0,
    },
  }
  bed.schedule = bed.pack ?? { active: false }
  bed.schedule.mesh = false
  if (prepareGround) yield * prepareGround(bed)
  for (let i = levels - 1; i >= 0; i--)
    bed.levels.unshift(yield * createLevel(bed, cell * 3 ** i, bed.levels[0], centre[0], centre[1], sizes[i][0], sizes[i][1]))
  yield
  coverage(bed.levels)
  bed.pools = poolScratch(bed.levels)
  return bed
}
