// Dual area of a column, in units of step². A coarse column under a finer
// level is a cache, not a second store of matter. At shared boundaries the
// two half columns (or quarter and three quarters at corners) meet exactly.
export function coverage(levels) {
  for (let l = 0; l < levels.length; l++) {
    const g = levels[l], child = levels[l - 1]
    if (g.covered && !(child && (child.di || child.dj || g.di || g.dj))) continue
    const { n, m, w, area } = g
    if (!g.covered) {
      area.fill(1)
      for (let j = 0; j <= m; j++) {
        const end = j === 0 || j === m
        if (end) area.fill(.5, j * w, (j + 1) * w)
        area[j * w] = area[j * w + n] = end ? .25 : .5
      }
      g.covered = true
    } else {
      // Only the child coverage changes. It never reaches the outer border.
      for (let j = 0; j <= child.m / 3; j++) {
        const k = child.parentIndex + j * w
        area.fill(1, k, k + child.n / 3 + 1)
      }
    }
    if (child) {
      const a = Math.round((child.x - g.x) / g.step), b = Math.round((child.z - g.z) / g.step)
      const c = a + child.n / 3, d = b + child.m / 3
      g.hiddenX = a + 1
      g.hiddenZ = b + 1
      g.hiddenRight = c - 1
      g.hiddenBottom = d - 1
      for (let j = b; j <= d; j++) {
        const end = j === b || j === d
        area.fill(end ? .5 : 0, j * w + a + 1, j * w + c)
        area[j * w + a] = area[j * w + c] = end ? .75 : .5
      }
      child.parentIndex = b * w + a
      child.parentX = a
      child.parentZ = b
    }
  }
}

export function volume(bed, out) {
  let cut = 0, bank = 0, compressed = 0, water = 0, refilled = 0
  for (let l = 0; l < bed.levels.length; l++) {
    const g = bed.levels[l]
    for (let k = 0; k < g.offset.length; k++) {
      const scale = g.area[k] * g.step * g.step
      const h = g.offset[k] * scale
      if (h < 0) cut -= h
      else bank += h
      compressed += g.compression[k] * scale
      if (g.imported) refilled += g.imported[k] * scale
      if (g.liquid) water += (g.liquid[k] + (g.retained ? g.retained[k] : 0)) * scale
    }
  }
  out.cut = cut
  out.bank = bank
  out.compressed = compressed
  out.water = water
  if (bed.pack || out.refilled !== undefined) out.refilled = refilled
  return out
}

function restrictField(g, i, j, field) {
  let sum = 0
  for (let v = Math.max(0, j - 1); v <= Math.min(g.m, j + 1); v++) {
    for (let u = Math.max(0, i - 1); u <= Math.min(g.n, i + 1); u++) {
      const wt = (v === 0 || v === g.m ? .5 : 1) * (u === 0 || u === g.n ? .5 : 1)
      sum += field[v * g.w + u] * wt
    }
  }
  return sum / 9
}

// The eight-vertex seam reads three covered parent rows, plus one row
// for the height filter. These rows have no mass of their own. Refresh
// them from the fine grid before queries or uploads, fine to coarse.
export function refreshRims(levels, mark) {
  for (let l = 0; l + 1 < levels.length; l++) {
    const g = levels[l], p = g.coarse
    if (g.rimRight < 0) continue
    const l0 = Math.max(1, Math.ceil((g.rimLeft - 1) / 3))
    const r = Math.min(g.n / 3 - 1, Math.floor((g.rimRight + 1) / 3))
    const b = Math.max(1, Math.ceil((g.rimStart - 1) / 3))
    const t = Math.min(g.m / 3 - 1, Math.floor((g.rimEnd + 1) / 3))
    for (let j = b; j <= t; j++) {
      const strip = j <= 4 || j >= g.m / 3 - 4
      for (let i = l0; i <= r; i++) {
        if (!strip && i > 4 && i < g.n / 3 - 4) i = g.n / 3 - 4
        if (i > r) break
        const x = g.parentX + i, z = g.parentZ + j, k = z * p.w + x
        const before = p.offset[k], water = p.liquid?.[k]
        p.offset[k] = restrictField(g, i * 3, j * 3, g.offset)
        if (water !== undefined) p.liquid[k] = restrictField(g, i * 3, j * 3, g.liquid)
        if (p.offset[k] !== before || p.liquid?.[k] !== water)
          mark(p, x, x, z, z, 0)
      }
    }
    g.rimLeft = g.n
    g.rimStart = g.m
    g.rimRight = g.rimEnd = -1
  }
}

// Each parent centre owns a 3x3 group of finer columns. A centre on a
// clipping edge owns only half of that group, or a quarter at a corner.
// Preserve whole groups in the overlap, including unchanged half groups.
function retained(g, i, j, di, dj) {
  return (!di || i > 0 && i < g.n && i + di > 0 && i + di < g.n) &&
    (!dj || j > 0 && j < g.m && j + dj > 0 && j + dj < g.m)
}

// Return only departing groups to their parent. Never rescale a distant
// impression to make up for a local change of resolution.
export function restrict(g, markTiles, rest) {
  const p = g.coarse
  for (let j = 0; j <= g.m; j += 3) for (let i = 0; i <= g.n; i += 3) {
    if (retained(g, i, j, -g.di, -g.dj)) continue
    const x = g.parentX + i / 3, z = g.parentZ + j / 3
    const k = z * p.w + x, keep = p.area[k]
    const height = p.offset[k], pressure = p.pressure[k], damage = p.damage[k], water = p.liquid?.[k]
    const held = p.retained?.[k]
    p.offset[k] = height * keep + restrictField(g, i, j, g.offset)
    p.pressure[k] = pressure * keep + restrictField(g, i, j, g.pressure)
    p.damage[k] = damage * keep + restrictField(g, i, j, g.damage)
    p.compression[k] = p.compression[k] * keep + restrictField(g, i, j, g.compression)
    if (p.imported) p.imported[k] = p.imported[k] * keep + restrictField(g, i, j, g.imported)
    if (p.liquid) p.liquid[k] = water * keep + restrictField(g, i, j, g.liquid)
    if (p.retained) p.retained[k] = held * keep + restrictField(g, i, j, g.retained)
    // A cached bank may be numerically identical to the arriving
    // column. Transfer ownership of its solver and snowfall work too.
    if (!keep && (height || water) || p.offset[k] !== height ||
      p.pressure[k] !== pressure || p.damage[k] !== damage || p.liquid?.[k] !== water ||
      p.retained?.[k] !== held)
      markTiles(p, x, x, z, z, rest)
  }
}

// A limited linear reconstruction has zero mean deviation in a complete
// group. Suppress the gradient across a cut edge to preserve that identity
// for half groups too. Non-negative liquid and compression stay non-negative.
function gradient(left, centre, right) {
  const a = centre - left, b = right - centre
  return a * b <= 0 ? 0 : (Math.abs(a) < Math.abs(b) ? a : b) / 3
}

function refineField(g, i, j, fine, coarse, k) {
  const p = g.coarse, h = coarse[k]
  const dx = i && i < g.n ? gradient(coarse[k - 1], h, coarse[k + 1]) : 0
  const dz = j && j < g.m ? gradient(coarse[k - p.w], h, coarse[k + p.w]) : 0
  for (let v = Math.max(0, j - 1); v <= Math.min(g.m, j + 1); v++) {
    for (let u = Math.max(0, i - 1); u <= Math.min(g.n, i + 1); u++)
      fine[v * g.w + u] = h + (u - i) * dx + (v - j) * dz
  }
}

export function refine(g, markTiles, rest) {
  const p = g.coarse
  for (let j = 0; j <= g.m; j += 3) for (let i = 0; i <= g.n; i += 3) {
    if (retained(g, i, j, g.di, g.dj)) continue
    const k = g.parentIndex + j / 3 * p.w + i / 3
    refineField(g, i, j, g.offset, p.offset, k)
    refineField(g, i, j, g.pressure, p.pressure, k)
    refineField(g, i, j, g.damage, p.damage, k)
    refineField(g, i, j, g.compression, p.compression, k)
    if (p.imported) refineField(g, i, j, g.imported, p.imported, k)
    if (p.liquid) refineField(g, i, j, g.liquid, p.liquid, k)
    if (p.retained) refineField(g, i, j, g.retained, p.retained, k)
    if (p.offset[k] || p.liquid?.[k] || p.retained?.[k] || p.pack && (p.pressure[k] || p.damage[k]))
      markTiles(g, i - 1, i + 1, j - 1, j + 1, rest)
  }
}
