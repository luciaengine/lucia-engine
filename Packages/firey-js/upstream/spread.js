// A renderer-independent fire front on a bounded, row-major ground grid.
// Positions and elevations are in metres; heat, fuel, moisture, char and
// smoke are normalized to [0, 1]. This is a visual effect, not a fire model.

const FIXED_STEP = 1 / 60
const EPSILON = 1e-12
const MAX_CELLS = 1_000_000

const clamp = (value, min = 0, max = 1) => Math.min(max, Math.max(min, value))

function finite(value, name) {
  if (!Number.isFinite(value)) throw new TypeError(`${name} must be finite`)
  return value
}

function hash01(value) {
  value = Math.imul(value ^ (value >>> 16), 0x7feb352d)
  value = Math.imul(value ^ (value >>> 15), 0x846ca68b)
  return ((value ^ (value >>> 16)) >>> 0) / 4294967296
}

function fieldValue(source, fallback, i, x, z, name, maximum = 1) {
  if (source === undefined) return fallback
  const value = typeof source === 'function' ? source(x, z, i) : source[i]
  if (!Number.isFinite(value)) throw new TypeError(`${name} must contain finite values`)
  if (maximum !== null && (value < 0 || value > maximum)) {
    throw new RangeError(`${name} values must be in [0, ${maximum}]`)
  }
  return value
}

function bilinear(source, x, z, columns, rows) {
  const x0 = Math.floor(x), z0 = Math.floor(z)
  const tx = x - x0, tz = z - z0
  let value = 0
  if (x0 >= 0 && x0 < columns && z0 >= 0 && z0 < rows) {
    value += source[z0 * columns + x0] * (1 - tx) * (1 - tz)
  }
  if (x0 + 1 >= 0 && x0 + 1 < columns && z0 >= 0 && z0 < rows) {
    value += source[z0 * columns + x0 + 1] * tx * (1 - tz)
  }
  if (x0 >= 0 && x0 < columns && z0 + 1 >= 0 && z0 + 1 < rows) {
    value += source[(z0 + 1) * columns + x0] * (1 - tx) * tz
  }
  if (x0 + 1 >= 0 && x0 + 1 < columns && z0 + 1 >= 0 && z0 + 1 < rows) {
    value += source[(z0 + 1) * columns + x0 + 1] * tx * tz
  }
  return value
}

/**
 * Create a small, deterministic, renderer-independent fire propagation grid.
 * Cell centres are centred around the origin; row zero is the negative-Z edge.
 * Per-cell fuelRate scales ignition and burn pace (0–2, default 1). Optional
 * radiation preheats the two-cell outer ring. emberCapacity allocates a fixed
 * active spark pool; zero leaves that pool disabled and unallocated.
 * Supply charThreshold to capture the first crossing of a damage level
 * in simulation seconds, even when many substeps run in a single frame.
 * The simulation is tuned for interactive visual effects and does not model
 * real fire behaviour, risk, or spread rates.
 */
export function createFireFront({
  columns = 32,
  rows = 24,
  cellSize = 1,
  seed = 1,
  wind = [0, 0],
  fuel,
  fuelRate,
  charThreshold,
  moisture,
  elevation,
  radiation = 0,
  emberCapacity = 0,
  emberRate = 1,
  emberRange = 4,
  emberLifetime = .8
} = {}) {
  if (!Number.isInteger(columns) || columns < 1 || !Number.isInteger(rows) || rows < 1 ||
    columns * rows > MAX_CELLS) {
    throw new RangeError(`columns and rows must be positive integers with at most ${MAX_CELLS} cells`)
  }
  if (!Number.isFinite(cellSize) || cellSize <= 0) throw new RangeError('cellSize must be positive metres')
  if (!Number.isInteger(seed)) throw new TypeError('seed must be an integer')
  if (!Array.isArray(wind) && !ArrayBuffer.isView(wind)) throw new TypeError('wind must be [x, z]')
  if (wind.length !== 2 || !Number.isFinite(wind[0]) || !Number.isFinite(wind[1])) {
    throw new TypeError('wind must contain two finite components')
  }
  for (const [source, name] of [[fuel, 'fuel'], [fuelRate, 'fuelRate'], [charThreshold, 'charThreshold'], [moisture, 'moisture'], [elevation, 'elevation']]) {
    if (source !== undefined && typeof source !== 'function' &&
      (!Array.isArray(source) && !ArrayBuffer.isView(source))) {
      throw new TypeError(`${name} must be arraylike or a (x, z, index) function`)
    }
    if (source !== undefined && typeof source !== 'function' && source.length !== columns * rows) {
      throw new RangeError(`${name} must have columns * rows values`)
    }
  }
  if (!Number.isFinite(radiation) || radiation < 0 || radiation > 1) {
    throw new RangeError('radiation must be in [0, 1]')
  }
  if (!Number.isInteger(emberCapacity) || emberCapacity < 0 || emberCapacity > 256) {
    throw new RangeError('emberCapacity must be an integer in [0, 256]')
  }
  if (!Number.isFinite(emberRate) || emberRate < 0 || emberRate > 120) {
    throw new RangeError('emberRate must be in [0, 120] per second per burning cell')
  }
  if (!Number.isFinite(emberRange) || emberRange < 1 || emberRange > 12) {
    throw new RangeError('emberRange must be in [1, 12] cells')
  }
  if (!Number.isFinite(emberLifetime) || emberLifetime < .05 || emberLifetime > 10) {
    throw new RangeError('emberLifetime must be in [.05, 10] seconds')
  }

  const count = columns * rows
  const width = columns * cellSize
  const depth = rows * cellSize
  const initialFuel = new Float32Array(count)
  const initialFuelRate = new Float32Array(count)
  const initialMoisture = new Float32Array(count)
  const initialElevation = new Float64Array(count)
  const variation = new Float32Array(count)
  const heat = new Float32Array(count)
  const workHeat = new Float32Array(count)
  const fuelNow = new Float32Array(count)
  const fuelRateNow = new Float32Array(count)
  const moistureNow = new Float32Array(count)
  const char = new Float32Array(count)
  const threshold = charThreshold === undefined ? null : new Float32Array(count)
  const charredAt = threshold && new Float32Array(count).fill(-1)
  const smoke = new Float32Array(count)
  const workSmoke = new Float32Array(count)

  for (let row = 0; row < rows; row++) {
    const z = (row + .5 - rows / 2) * cellSize
    for (let column = 0; column < columns; column++) {
      const i = row * columns + column
      const x = (column + .5 - columns / 2) * cellSize
      const f = fieldValue(fuel, .82, i, x, z, 'fuel', true)
      const rate = fieldValue(fuelRate, 1, i, x, z, 'fuelRate', 2)
      const m = fieldValue(moisture, 0, i, x, z, 'moisture', true)
      const y = fieldValue(elevation, 0, i, x, z, 'elevation', null)
      if (!Number.isFinite(y)) throw new TypeError('elevation must contain finite values')
      if (threshold) threshold[i] = fieldValue(charThreshold, 1, i, x, z, 'charThreshold')
      initialFuel[i] = f
      initialFuelRate[i] = rate
      initialMoisture[i] = m
      initialElevation[i] = y
      variation[i] = .92 + .16 * hash01((seed | 0) ^ Math.imul(i + 1, 0x9e3779b1))
    }
  }
  fuelNow.set(initialFuel)
  fuelRateNow.set(initialFuelRate)
  moistureNow.set(initialMoisture)

  const initialWindX = wind[0]
  const initialWindZ = wind[1]
  let windX = initialWindX
  let windZ = initialWindZ
  let accumulator = 0
  const stats = { time: 0, fixedSteps: 0, active: 0, burning: 0, fuelConsumed: 0, embers: 0 }
  // Spark endpoints are grid coordinates. Interpolate each endpoint pair by
  // progress, then convert the fractional cell coordinates to world metres.
  const embers = emberCapacity ? {
    capacity: emberCapacity,
    count: 0,
    fromColumn: new Int32Array(emberCapacity),
    fromRow: new Int32Array(emberCapacity),
    toColumn: new Int32Array(emberCapacity),
    toRow: new Int32Array(emberCapacity),
    progress: new Float32Array(emberCapacity),
    life: new Float32Array(emberCapacity),
    size: new Float32Array(emberCapacity),
    heat: new Float32Array(emberCapacity)
  } : null
  let radiationLevel = radiation

  function cellAt(x, z) {
    if (!Number.isFinite(x) || !Number.isFinite(z) ||
      x < -width / 2 || x >= width / 2 || z < -depth / 2 || z >= depth / 2) return -1
    const column = Math.floor(x / cellSize + columns / 2)
    const row = Math.floor(z / cellSize + rows / 2)
    return row * columns + column
  }

  function paint(x, z, radius, strength, quenching) {
    finite(x, 'x')
    finite(z, 'z')
    if (!Number.isFinite(radius) || radius < 0) throw new RangeError('radius must be non-negative metres')
    if (!Number.isFinite(strength) || strength < 0 || strength > 1) {
      throw new RangeError('strength must be in [0, 1]')
    }
    if (strength === 0) return 0
    if (radius === 0) {
      const i = cellAt(x, z)
      if (i < 0 || (!quenching && (fuelNow[i] <= 0 || fuelRateNow[i] <= 0))) return 0
      if (quenching) heat[i] *= 1 - strength
      else heat[i] = Math.max(heat[i], strength)
      return 1
    }

    const minColumn = Math.max(0, Math.floor((x - radius) / cellSize + columns / 2))
    const maxColumn = Math.min(columns - 1, Math.floor((x + radius) / cellSize + columns / 2))
    const minRow = Math.max(0, Math.floor((z - radius) / cellSize + rows / 2))
    const maxRow = Math.min(rows - 1, Math.floor((z + radius) / cellSize + rows / 2))
    if (minColumn > maxColumn || minRow > maxRow) return 0
    const radius2 = radius * radius
    let touched = 0
    for (let row = minRow; row <= maxRow; row++) {
      const centerZ = (row + .5 - rows / 2) * cellSize
      for (let column = minColumn; column <= maxColumn; column++) {
        const centerX = (column + .5 - columns / 2) * cellSize
        const dx = centerX - x, dz = centerZ - z
        const distance2 = dx * dx + dz * dz
        if (distance2 > radius2) continue
        const i = row * columns + column
        if (!quenching && (fuelNow[i] <= 0 || fuelRateNow[i] <= 0)) continue
        const falloff = Math.sqrt(distance2 / radius2)
        const weight = 1 - .45 * falloff * falloff
        if (quenching) heat[i] *= 1 - strength * weight
        else heat[i] = Math.max(heat[i], strength * weight)
        touched++
      }
    }
    return touched
  }

  function copyEmber(destination, source) {
    embers.fromColumn[destination] = embers.fromColumn[source]
    embers.fromRow[destination] = embers.fromRow[source]
    embers.toColumn[destination] = embers.toColumn[source]
    embers.toRow[destination] = embers.toRow[source]
    embers.progress[destination] = embers.progress[source]
    embers.life[destination] = embers.life[source]
    embers.size[destination] = embers.size[source]
    embers.heat[destination] = embers.heat[source]
  }

  function advanceEmbers() {
    if (!embers) return
    let i = 0
    while (i < embers.count) {
      const progress = embers.progress[i] + FIXED_STEP / embers.life[i]
      if (progress < 1) {
        embers.progress[i] = progress
        i++
        continue
      }
      const column = embers.toColumn[i]
      const row = embers.toRow[i]
      const target = row * columns + column
      if (fuelNow[target] > 1e-6 && fuelRateNow[target] > 0) {
        heat[target] = Math.max(heat[target], embers.heat[i])
      }
      const last = --embers.count
      if (i !== last) copyEmber(i, last)
    }
  }

  function emitEmber(source, consumed) {
    if (!embers || emberRate === 0 || embers.count >= embers.capacity) return
    const eventKey = (seed | 0) ^ Math.imul(stats.fixedSteps + 1, 0x9e3779b1) ^
      Math.imul(source + 1, 0x85ebca6b)
    const intensity = Math.min(1.25, consumed * 220) * fuelRateNow[source]
    const chance = 1 - Math.exp(-emberRate * FIXED_STEP * intensity)
    if (hash01(eventKey) >= chance) return

    const variationA = hash01(eventKey + 7)
    const variationB = hash01(eventKey + 11)
    const maxDistance = Math.max(1, Math.floor(emberRange))
    const minDistance = Math.max(1, Math.ceil(maxDistance * .5))
    const distance = minDistance + Math.floor(variationA * (maxDistance - minDistance + 1))
    const windLength = Math.sqrt(windX * windX + windZ * windZ)
    const angle = variationB * Math.PI * 2
    const directionX = windLength > 1e-6 ? windX / windLength : Math.cos(angle)
    const directionZ = windLength > 1e-6 ? windZ / windLength : Math.sin(angle)
    const side = (hash01(eventKey + 19) - .5) * distance * .8
    let dc = Math.round(directionX * distance - directionZ * side)
    let dr = Math.round(directionZ * distance + directionX * side)
    if (dc === 0 && dr === 0) {
      if (Math.abs(directionX) >= Math.abs(directionZ)) dc = directionX < 0 ? -1 : 1
      else dr = directionZ < 0 ? -1 : 1
    }

    const fromColumn = source % columns
    const fromRow = Math.floor(source / columns)
    const toColumn = fromColumn + dc
    const toRow = fromRow + dr
    if (toColumn < 0 || toColumn >= columns || toRow < 0 || toRow >= rows) return
    const target = toRow * columns + toColumn
    if (fuelNow[target] <= 1e-6 || fuelRateNow[target] <= 0) return

    const slot = embers.count++
    embers.fromColumn[slot] = fromColumn
    embers.fromRow[slot] = fromRow
    embers.toColumn[slot] = toColumn
    embers.toRow[slot] = toRow
    embers.progress[slot] = 0
    embers.life[slot] = emberLifetime * (.76 + .48 * hash01(eventKey + 23))
    embers.size[slot] = cellSize * (.045 + .075 * hash01(eventKey + 31))
    embers.heat[slot] = .68 + .28 * hash01(eventKey + 37)
  }

  function updateFixedStep() {
    advanceEmbers()
    const step = FIXED_STEP
    const windLength = Math.sqrt(windX * windX + windZ * windZ)
    const windStrength = Math.min(1, windLength / 6)
    const windDirX = windLength > 1e-8 ? windX / windLength : 0
    const windDirZ = windLength > 1e-8 ? windZ / windLength : 0
    const smokeShiftX = windX * .22 * step / cellSize
    const smokeShiftZ = windZ * .22 * step / cellSize
    let active = 0, burning = 0, changed = false

    for (let row = 0; row < rows; row++) {
      for (let column = 0; column < columns; column++) {
        const i = row * columns + column
        const oldHeat = heat[i]
        const oldMoisture = moistureNow[i]
        const hasFuel = fuelNow[i] > 1e-6 && fuelRateNow[i] > 0
        let nextHeat = oldHeat
        let consumed = 0

        if (hasFuel) {
          let exposure = 0
          for (let dz = -1; dz <= 1; dz++) {
            const neighborRow = row + dz
            if (neighborRow < 0 || neighborRow >= rows) continue
            for (let dx = -1; dx <= 1; dx++) {
              if (dx === 0 && dz === 0) continue
              const neighborColumn = column + dx
              if (neighborColumn < 0 || neighborColumn >= columns) continue
              const neighborIndex = neighborRow * columns + neighborColumn
              const neighborHeat = heat[neighborIndex]
              if (neighborHeat <= 0) continue
              const diagonal = dx !== 0 && dz !== 0 ? .7071067811865476 : 1
              const directionLength = diagonal === 1 ? 1 : 1.4142135623730951
              // The neighbour is the source. Positive alignment means the
              // target lies downwind from it, so the flame advances that way.
              const align = (-dx * windDirX - dz * windDirZ) / directionLength
              const windBias = 1 + .82 * windStrength * align
              const elevationSlope = (initialElevation[i] - initialElevation[neighborIndex]) /
                (cellSize * directionLength)
              const terrainBias = clamp(1 + .12 * elevationSlope, .72, 1.38)
              const value = neighborHeat * diagonal * windBias * terrainBias
              if (value > exposure) exposure = value
            }
          }

          let radiantExposure = 0
          if (radiationLevel > 0) {
            for (let dz = -2; dz <= 2; dz++) {
              const neighborRow = row + dz
              if (neighborRow < 0 || neighborRow >= rows) continue
              for (let dx = -2; dx <= 2; dx++) {
                const distance2 = dx * dx + dz * dz
                if (distance2 < 4 || distance2 > 8) continue
                const neighborColumn = column + dx
                if (neighborColumn < 0 || neighborColumn >= columns) continue
                const value = heat[neighborRow * columns + neighborColumn] / distance2
                if (value > radiantExposure) radiantExposure = value
              }
            }
          }

          const dry = clamp(1 - oldMoisture * .88, .12, 1)
          const cooling = .3 + oldMoisture * .58 + thisRain * 1.1
          const fuelResponse = Math.sqrt(fuelRateNow[i])
          const incoming = exposure * 1.05 + radiantExposure * radiationLevel * .9
          const warmed = oldHeat * Math.exp(-cooling * step) + incoming * dry * fuelResponse * step
          const ignitionThreshold = .18 + oldMoisture * .48
          if (warmed > ignitionThreshold) {
            const rate = .28 * dry * variation[i] * fuelRateNow[i]
            consumed = Math.min(fuelNow[i], (warmed - ignitionThreshold + .14) * rate * step)
          }
          nextHeat = clamp(warmed + consumed * 1.35, 0, 1)
        } else {
          nextHeat = oldHeat * Math.exp(-(.3 + thisRain * 1.1) * step)
        }

        const nextMoisture = clamp(oldMoisture + thisRain * .2 * step -
          oldHeat * .24 * step - consumed * .45, 0, 1)
        const smokeSource = bilinear(smoke, column - smokeShiftX, row - smokeShiftZ, columns, rows)
        const nextSmoke = clamp(smokeSource * Math.exp(-.62 * step) + consumed * 1.05, 0, 1)

        fuelNow[i] = Math.max(0, fuelNow[i] - consumed)
        moistureNow[i] = nextMoisture
        char[i] = clamp(char[i] + consumed, 0, 1)
        if (threshold && consumed > 0 && charredAt[i] < 0 && char[i] >= threshold[i]) {
          charredAt[i] = (stats.fixedSteps + 1) * FIXED_STEP
        }
        workHeat[i] = nextHeat
        workSmoke[i] = nextSmoke
        if (!changed && (oldHeat !== workHeat[i] || smoke[i] !== workSmoke[i] ||
          oldMoisture !== moistureNow[i] || consumed > 0)) changed = true
        if (nextHeat > .035) active++
        if (consumed > 0) burning++
        stats.fuelConsumed += consumed
        if (embers && consumed > 0) emitEmber(i, consumed)
      }
    }

    heat.set(workHeat)
    smoke.set(workSmoke)
    stats.active = active
    stats.burning = burning
    stats.embers = embers?.count ?? 0
    stats.fixedSteps++
    return changed || stats.embers>0
  }

  let thisRain = 0
  function step(dtSeconds, options = {}) {
    if (!Number.isFinite(dtSeconds) || dtSeconds < 0 || dtSeconds > 120) {
      throw new RangeError('dtSeconds must be finite and in [0, 120]')
    }
    if (options === null || typeof options !== 'object' || Array.isArray(options)) {
      throw new TypeError('step options must be an object')
    }
    if (options.wind !== undefined) {
      const nextWind = options.wind
      if ((!Array.isArray(nextWind) && !ArrayBuffer.isView(nextWind)) || nextWind.length !== 2 ||
        !Number.isFinite(nextWind[0]) || !Number.isFinite(nextWind[1])) {
        throw new TypeError('wind must be [x, z] with finite components')
      }
      windX = nextWind[0]
      windZ = nextWind[1]
    }
    if (options.rain !== undefined) {
      if (!Number.isFinite(options.rain) || options.rain < 0 || options.rain > 1) {
        throw new RangeError('rain must be in [0, 1]')
      }
      thisRain = options.rain
    } else {
      thisRain = 0
    }
    if (options.radiation !== undefined) {
      if (!Number.isFinite(options.radiation) || options.radiation < 0 || options.radiation > 1) {
        throw new RangeError('radiation must be in [0, 1]')
      }
      radiationLevel = options.radiation
    }
    stats.time += dtSeconds
    accumulator += dtSeconds
    let iterations = Math.floor((accumulator + EPSILON) / FIXED_STEP)
    if (iterations > 0) {
      accumulator -= iterations * FIXED_STEP
      if (accumulator < 0 && accumulator > -EPSILON * 10) accumulator = 0
      for (let i = 0; i < iterations; i++) {
        // With constant weather, identical stored fields and no flying
        // embers, later substeps cannot do any further work. Keep the
        // event clock in step with a host that advances frame by frame.
        if (!updateFixedStep()) {
          stats.fixedSteps += iterations - i - 1
          break
        }
      }
    }
    return stats
  }

  function sample(x, z, out = {}) {
    finite(x, 'x')
    finite(z, 'z')
    if (out === null || typeof out !== 'object' || Array.isArray(out)) {
      throw new TypeError('sample output must be an object')
    }
    const index = cellAt(x, z)
    out.inside = index >= 0
    out.index = index
    out.x = x
    out.z = z
    if (index < 0) {
      out.column = -1
      out.row = -1
      out.heat = out.fuel = out.fuelRate = out.moisture = out.char = out.smoke = out.elevation = 0
      return out
    }
    const row = Math.floor(index / columns)
    out.column = index - row * columns
    out.row = row
    out.heat = heat[index]
    out.fuel = fuelNow[index]
    out.fuelRate = fuelRateNow[index]
    out.moisture = moistureNow[index]
    out.char = char[index]
    out.smoke = smoke[index]
    out.elevation = initialElevation[index]
    return out
  }

  const api = {
    columns,
    rows,
    cellSize,
    seed,
    heat,
    fuel: fuelNow,
    fuelRate: fuelRateNow,
    moisture: moistureNow,
    char,
    charredAt,
    smoke,
    embers,
    elevation: initialElevation,
    stats,
    ignite(x, z, radius, strength = 1) { return paint(x, z, radius, strength, false) },
    quench(x, z, radius, strength = 1) { return paint(x, z, radius, strength, true) },
    step,
    sample,
    reset() {
      heat.fill(0)
      workHeat.fill(0)
      fuelNow.set(initialFuel)
      fuelRateNow.set(initialFuelRate)
      moistureNow.set(initialMoisture)
      char.fill(0)
      charredAt?.fill(-1)
      smoke.fill(0)
      workSmoke.fill(0)
      accumulator = 0
      windX = initialWindX
      windZ = initialWindZ
      thisRain = 0
      radiationLevel = radiation
      if (embers) embers.count = 0
      stats.time = 0
      stats.fixedSteps = 0
      stats.active = 0
      stats.burning = 0
      stats.fuelConsumed = 0
      stats.embers = 0
      return api
    }
  }
  return api
}
