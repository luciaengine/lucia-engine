// Hydrostatic projection on connected cuts in permeable clay. The head
// can move through the compressed pore network below a tread rib. A dry,
// unpressed divide separates catchments even if their heights are similar.
// Other terrain and water outside a cut retain the local flux solver.

// Capillary fringe in metres above the standing water. An eight-bit
// sample resolves the distance to the water table to within 24 µm.
export const fringe = .012

export function poolScratch(levels) {
  let n = 0
  for (let l = 0; l < levels.length; l++) {
    const g = levels[l]
    if (!g.basin) break
    g.poolStart = n
    g.poolIndex = l
    n += g.base.length
  }
  return n ? { queue: new Int32Array(n), seen: new Uint8Array(n), epoch: 0, levels } : null
}

// At equilibrium sum(area * max(H - floor, 0)) equals the supplied
// volume. The mean elevation plus mean depth is an upper bound on H.
// Exclude the dry columns and solve again. No sort or water creation.
function level(work, count, mass, height) {
  const { queue, levels } = work
  let size = count
  while (size) {
    let bed = 0, surface = 0, wet = 0
    for (let i = 0; i < size; i++) {
      const col = queue[i], g = levels[col & 7], k = col >>> 3, y = g.weights[k]
      if (y >= height) continue
      const area = g.area[k] * g.step * g.step
      bed += area * y
      surface += area
      // Keep dry indices in the tail so the caller can drain them.
      queue[i] = queue[wet]
      queue[wet++] = col
    }
    if (wet === size || !wet) break
    size = wet
    height = (mass + bed) / surface
  }
  return height
}

// A cut can join an existing basin through an entirely dry rib. Seeds
// and neighbours must use the same permeability test.
export function connected(g, k) {
  return g.liquid[k] > 0 || g.pressure[k] > .035 && g.offset[k] < -.00045
}

// At most seven clip levels. Store the level in the low three bits so
// a single queue spans even a cut through several resolution changes.
function visit(work, g, k, count) {
  const slot = g.poolStart + k
  if (work.seen[slot] === work.epoch || !g.area[k]) return count
  if (!connected(g, k)) return count
  work.seen[slot] = work.epoch
  work.queue[count] = k << 3 | g.poolIndex
  return count + 1
}

function basin(work, source, start, floor, tile) {
  const { queue, levels } = work
  let count = visit(work, source, start, 0), mass = 0, height = 0, surface = 0
  for (let p = 0; p < count; p++) {
    const col = queue[p], g = levels[col & 7], k = col >>> 3
    const i = k % g.w, j = (k - i) / g.w, area = g.area[k] * g.step * g.step
    // Reuse deposition workspace only between contact sweeps.
    const y = g.weights[k] = Math.fround(floor(g, i, j, false))
    mass += area * g.liquid[k]
    height += area * y
    surface += area
    if (i) count = visit(work, g, k - 1, count)
    if (i < g.n) count = visit(work, g, k + 1, count)
    if (j) count = visit(work, g, k - g.w, count)
    if (j < g.m) count = visit(work, g, k + g.w, count)
    if (g.area[k] === 1) continue
    // Coincident half columns share a water table but each contributes
    // only its own dual area. Never visit the covered parent interior.
    if (!i || !j || i === g.n || j === g.m) {
      if (g.coarse?.basin && !(i % 3 || j % 3))
        count = visit(work, g.coarse, g.parentIndex + i / 3 + j / 3 * g.coarse.w, count)
    } else {
      const child = levels[g.poolIndex - 1]
      count = visit(work, child, (i - child.parentX + (j - child.parentZ) * child.w) * 3, count)
    }
  }
  // A dry component has no water table or wet fringe.
  const head = mass ? level(work, count, mass, (mass + height) / surface) : -Infinity
  for (let p = 0; p < count; p++) {
    const col = queue[p], g = levels[col & 7], k = col >>> 3
    const depth = Math.fround(Math.max(0, head - g.weights[k]))
    const wet = depth > 0 ? 255 : Math.max(0, 255 + Math.round((head - g.weights[k]) * (255 / fringe)))
    if (depth === g.liquid[k] && wet === g.fringe[k]) continue
    g.fringe[k] = wet
    g.liquid[k] = depth
    const i = k % g.w, j = (k - i) / g.w
    g.basin[Math.floor(j / tile) * g.tiles + Math.floor(i / tile)] |= 2
  }
}

// A change on a wet tile can move the far edge of the same pool. Only
// affected components are traversed. A sleeping, unrelated pool costs
// no vertex edits even if it is in the same detail level.
export function settlePools(work, floor, mark, tile) {
  const { levels, seen } = work
  let begin = 0
  while (begin < levels.length && !levels[begin].pendingPools) begin++
  if (begin === levels.length) return
  if (++work.epoch > 255) {
    seen.fill(0)
    work.epoch = 1
  }
  for (let l = begin; l < levels.length; l++) {
    const g = levels[l]
    if (!g.pendingPools) continue
    g.pendingPools = false
    const { basin: flags, tiles, w, area } = g
    for (let t = 0; t < flags.length; t++) {
      if (!(flags[t] & 1)) continue
      const x = t % tiles * tile, z = Math.floor(t / tiles) * tile
      const i1 = Math.min(g.n, x + tile - 1), j1 = Math.min(g.m, z + tile - 1)
      for (let j = z; j <= j1; j++) for (let k = j * w + x, end = j * w + i1; k <= end; k++) {
        if (area[k] && seen[g.poolStart + k] !== work.epoch && connected(g, k)) basin(work, g, k, floor, tile)
      }
    }
  }
  for (let l = 0; l < levels.length; l++) {
    const g = levels[l], flags = g.basin
    if (!flags) break
    for (let t = 0; t < flags.length; t++) {
      if (flags[t] & 2) {
        const x = t % g.tiles * tile, z = Math.floor(t / g.tiles) * tile
        mark(g, x, x + tile - 1, z, z + tile - 1, 0)
      }
      flags[t] = 0
    }
  }
}
