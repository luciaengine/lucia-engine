// Renderer-independent thermal state and scene-linear material colour.
// Heat and controls are artistic normalized values in [0, 1], not physical
// temperatures or process instructions. Time is measured in seconds.

const clamp01 = value => Math.min(1, Math.max(0, value))
const smooth = (a, b, value) => {
  const t = clamp01((value - a) / (b - a))
  return t * t * (3 - 2 * t)
}
const blend = (a, b, t) => a + (b - a) * t

const definitions = Object.freeze({
  wood: Object.freeze({
    heating: .82, passiveCooling: .055, activeCooling: .62,
    ignition: .47, charStart: .25, charEnd: .64, charRate: .48, burnRate: .19,
    glowStart: .77, meltStart: 1.1, meltEnd: 1.2, meltIn: 1, meltOut: 1
  }),
  wax: Object.freeze({
    heating: .55, passiveCooling: .05, activeCooling: .55,
    ignition: .53, charStart: 1.1, charEnd: 1.2, charRate: 0, burnRate: .17,
    glowStart: .67, meltStart: .16, meltEnd: .34, meltIn: 2, meltOut: 1.15
  }),
  steel: Object.freeze({
    heating: .43, passiveCooling: .035, activeCooling: .55,
    ignition: 1.1, charStart: 1.1, charEnd: 1.2, charRate: 0, burnRate: 0,
    glowStart: .54, meltStart: .77, meltEnd: .94, meltIn: 1.25, meltOut: .82,
    temperLow: .12, temperHigh: .51, temperRate: 1.25
  }),
  copper: Object.freeze({
    heating: .63, passiveCooling: .05, activeCooling: .73,
    ignition: 1.1, charStart: 1.1, charEnd: 1.2, charRate: 0, burnRate: 0,
    glowStart: .45, meltStart: .61, meltEnd: .82, meltIn: 1.45, meltOut: .94,
    temperLow: .09, temperHigh: .43, temperRate: 1.05
  }),
  basalt: Object.freeze({
    heating: .31, passiveCooling: .027, activeCooling: .32,
    ignition: 1.1, charStart: 1.1, charEnd: 1.2, charRate: 0, burnRate: 0,
    glowStart: .49, meltStart: .68, meltEnd: .89, meltIn: .62, meltOut: .28
  })
})

const combustible = material => material === 'wood' || material === 'wax'
const tempering = material => material === 'steel' || material === 'copper'

function normalized(value, name) {
  if (!Number.isFinite(value)) throw new TypeError(`${name} must be finite`)
  if (value < 0 || value > 1) throw new RangeError(`${name} must be in [0, 1]`)
  return value
}

function seedFactor(seed) {
  let value = seed | 0
  value = Math.imul(value ^ (value >>> 16), 0x7feb352d)
  value = Math.imul(value ^ (value >>> 15), 0x846ca68b)
  value = (value ^ (value >>> 16)) >>> 0
  return .96 + .08 * (value / 4294967296)
}

function phaseName(liquid, crust) {
  if (crust > .12) return liquid > .12 ? 'crusting' : 'cooled'
  if (liquid >= .82) return 'liquid'
  if (liquid > .035) return 'softening'
  return 'solid'
}

/**
 * Create a small deterministic thermal material body.
 *
 * `power`, `cooling`, and `oxygen` passed to step are normalized controls.
 * Wood and wax consume `fuel` when hot and oxygen is available. `temper` is
 * retained after cooling. Basalt's `crust` records liquid lava that has frozen.
 * `step` mutates and returns the same state object; reset restores its seed state.
 */
export function createThermalBody({
  material = 'wood', seed = 1, heat = 0, fuel, char = 0, temper = 0, crust = 0
} = {}) {
  if (!Object.hasOwn(definitions, material)) throw new RangeError(`Unknown thermal material: ${material}`)
  if (!Number.isInteger(seed)) throw new TypeError('seed must be an integer')
  heat = normalized(heat, 'heat')
  if (fuel !== undefined) fuel = normalized(fuel, 'fuel')
  if (char !== 0 && material !== 'wood') throw new RangeError('char is only available for wood')
  if (temper !== 0 && !tempering(material)) throw new RangeError('temper is only available for steel and copper')
  if (crust !== 0 && material !== 'basalt') throw new RangeError('crust is only available for basalt')
  char = normalized(char, 'char')
  temper = normalized(temper, 'temper')
  crust = normalized(crust, 'crust')

  const model = definitions[material]
  const variation = seedFactor(seed)
  const initialHeat = heat, initialChar = char, initialTemper = temper, initialCrust = crust
  const initialFuel = fuel === undefined ? (combustible(material) ? 1 : 0) : fuel
  if (!combustible(material) && initialFuel !== 0) throw new RangeError('fuel is only available for wood and wax')
  if (material !== 'wood' && initialChar !== 0) throw new RangeError('char is only available for wood')
  if (!tempering(material) && initialTemper !== 0) throw new RangeError('temper is only available for steel and copper')
  if (material !== 'basalt' && initialCrust !== 0) throw new RangeError('crust is only available for basalt')

  const initialLiquid = model.meltStart < 1
    ? smooth(model.meltStart, model.meltEnd, heat) : 0
  const state = {
    material, seed,
    heat,
    liquid: initialLiquid,
    crust,
    char,
    fuel: initialFuel,
    glow: smooth(model.glowStart, .99, heat),
    temper,
    flame: combustible(material) && heat > model.ignition
      ? smooth(model.ignition, Math.min(.99, model.ignition + .18), heat) * initialFuel : 0,
    phase: phaseName(initialLiquid, crust)
  }

  function reset() {
    state.heat = initialHeat
    state.liquid = initialLiquid
    state.crust = initialCrust
    state.char = initialChar
    state.fuel = initialFuel
    state.glow = smooth(model.glowStart, .99, initialHeat)
    state.temper = initialTemper
    state.flame = combustible(material) && initialHeat > model.ignition
      ? smooth(model.ignition, Math.min(.99, model.ignition + .18), initialHeat) * initialFuel : 0
    state.phase = phaseName(initialLiquid, initialCrust)
    return state
  }

  function step(dtSeconds, controls) {
    if (!Number.isFinite(dtSeconds) || dtSeconds < 0) {
      throw new RangeError('dtSeconds must be finite and non-negative')
    }
    const power = normalized(controls?.power ?? 0, 'power')
    const cooling = normalized(controls?.cooling ?? 0, 'cooling')
    const oxygen = normalized(controls?.oxygen ?? 1, 'oxygen')
    if (dtSeconds === 0) return state
    // Integrate phase changes, oxidation and combustion through the heat
    // ramp. The heat equation itself is exact inside each short interval.
    const pieces = Math.min(600, Math.max(1, Math.ceil(dtSeconds * 10)))
    const dt = dtSeconds / pieces
    const inputRate = model.heating * power
    const lossRate = model.passiveCooling + model.activeCooling * cooling
    const totalRate = inputRate + lossRate
    const equilibrium = inputRate / totalRate
    for (let piece = 0; piece < pieces; piece++) {
      const oldHeat = state.heat
      const decay = Math.exp(-totalRate * dt)
      const meanHeat = equilibrium + (oldHeat - equilibrium) * (1 - decay) / (totalRate * dt)
      state.heat = clamp01(equilibrium + (oldHeat - equilibrium) * decay)

      if (model.meltStart < 1) {
        const oldLiquid = state.liquid
        const liquidTarget = smooth(model.meltStart, model.meltEnd, meanHeat)
        const phaseRate = liquidTarget > oldLiquid ? model.meltIn : model.meltOut
        state.liquid = clamp01(oldLiquid + (liquidTarget - oldLiquid) * (1 - Math.exp(-phaseRate * dt)))
        if (material === 'basalt') {
          const change = state.liquid - oldLiquid
          if (change !== 0) state.crust = clamp01(state.crust - change)
        }
      }

      if (material === 'wood') {
        const charActivity = smooth(model.charStart, model.charEnd, meanHeat)
        if (charActivity > 0) {
          const rate = model.charRate * variation * charActivity * (.72 + .28 * oxygen)
          state.char = clamp01(1 - (1 - state.char) * Math.exp(-rate * dt))
        }
      }

      if (combustible(material) && state.fuel > 0) {
        const burnActivity = smooth(model.ignition, Math.min(.99, model.ignition + .22), meanHeat) * oxygen
        if (burnActivity > 0) {
          const burnRate = model.burnRate * variation * burnActivity * (material === 'wood' ? .85 + .15 * state.char : 1)
          state.fuel = clamp01(state.fuel * Math.exp(-burnRate * dt))
        }
      }

      if (tempering(material) && oxygen > 0) {
        const target = smooth(model.temperLow, model.temperHigh, meanHeat)
        const availability = smooth(model.temperLow - .09, model.temperLow + .04, meanHeat) *
          (.55 + .45 * smooth(model.temperHigh - .12, model.temperHigh + .04, meanHeat))
        if (target > state.temper && availability > 0) {
          const approach = 1 - Math.exp(-model.temperRate * variation * oxygen * availability * dt)
          state.temper = clamp01(state.temper + (target - state.temper) * approach)
        }
      }

      const glowTarget = smooth(model.glowStart, .99, state.heat)
      const glowRate = glowTarget > state.glow ? 7 : 3.5
      state.glow = clamp01(state.glow + (glowTarget - state.glow) * (1 - Math.exp(-glowRate * dt)))

      if (combustible(material)) {
        const flameTarget = smooth(model.ignition, Math.min(.99, model.ignition + .18), state.heat) *
          oxygen * Math.sqrt(state.fuel) * (material === 'wood' ? .78 + .22 * state.char : 1)
        const flameRate = flameTarget > state.flame ? 6.5 : 3.2
        state.flame = clamp01(state.flame + (flameTarget - state.flame) * (1 - Math.exp(-flameRate * dt)))
      } else state.flame = 0
    }
    state.phase = phaseName(state.liquid, state.crust)
    return state
  }

  return { state, step, reset }
}

const materialColors = Object.freeze({
  wood: Object.freeze([.31, .105, .031]),
  wax: Object.freeze([.72, .58, .34]),
  steel: Object.freeze([.42, .47, .54]),
  copper: Object.freeze([.61, .22, .074]),
  basalt: Object.freeze([.15, .108, .074])
})

const steelTemper = Object.freeze([
  Object.freeze([0, .42, .47, .54]),
  Object.freeze([.18, .92, .48, .16]),
  Object.freeze([.40, .65, .25, .26]),
  Object.freeze([.66, .22, .28, .56]),
  Object.freeze([.86, .10, .15, .27]),
  Object.freeze([1, .045, .055, .085])
])
const copperTemper = Object.freeze([
  Object.freeze([0, .61, .22, .074]),
  Object.freeze([.22, .54, .17, .08]),
  Object.freeze([.48, .31, .105, .09]),
  Object.freeze([.72, .11, .23, .18]),
  Object.freeze([1, .035, .065, .075])
])
const incandescence = Object.freeze([
  Object.freeze([0, 1, .012, .001]),
  Object.freeze([.31, 1, .045, .002]),
  Object.freeze([.58, 1, .21, .018]),
  Object.freeze([.82, 1, .68, .25]),
  Object.freeze([1, 1, .96, .82])
])

function rampChannel(stops, value, channel) {
  if (value <= stops[0][0]) return stops[0][channel]
  for (let i = 1; i < stops.length; i++) {
    const right = stops[i]
    if (value <= right[0]) {
      const left = stops[i - 1]
      const t = smooth(left[0], right[0], value)
      return blend(left[channel], right[channel], t)
    }
  }
  return stops[stops.length - 1][channel]
}

function writeThermalColor(material, heat, temper, char, crust, out) {
  const base = materialColors[material]
  if (!Object.hasOwn(materialColors, material)) throw new RangeError(`Unknown thermal material: ${material}`)
  normalized(heat, 'heat')
  normalized(temper, 'temper')
  if (temper > 0 && !tempering(material)) throw new RangeError('temper is only available for steel and copper')
  normalized(char, 'char')
  normalized(crust, 'crust')
  if (out == null || typeof out.length !== 'number' || out.length < 3) {
    throw new TypeError('out must be a writable three-component array')
  }
  const temperStops = material === 'steel' ? steelTemper : material === 'copper' ? copperTemper : null
  const temperAmount = temperStops ? smooth(0, .12, temper) : 0
  const glowStart = definitions[material].glowStart
  const glow = smooth(glowStart, .99, heat)
  // The result is scene-linear base reflectance plus HDR incandescence.
  // Values above one are expected and should feed an emissive/PBR material.
  const emissionStrength = glow * glow * (.32 + 5.2 * glow)
  const charAmount = material === 'wood' ? char : 0
  const crustAmount = material === 'basalt' ? crust : 0

  for (let channel = 0; channel < 3; channel++) {
    let surface = base[channel]
    if (temperStops) surface = blend(surface, rampChannel(temperStops, temper, channel + 1), temperAmount)
    if (charAmount > 0) {
      const charcoal = channel === 0 ? .013 : channel === 1 ? .009 : .007
      surface = blend(surface, charcoal, charAmount)
    }
    if (crustAmount > 0) {
      const cooledRock = channel === 0 ? .055 : channel === 1 ? .039 : .028
      surface = blend(surface, cooledRock, crustAmount * .82)
    }
    const crustTransmission = material === 'basalt' ? 1 - .92 * crustAmount : 1
    const emitted = rampChannel(incandescence, heat, channel + 1) * emissionStrength * crustTransmission
    out[channel] = surface + emitted
  }
  return out
}

/**
 * Return scene-linear RGB: ordinary surface reflectance plus HDR thermal
 * emission. Values may exceed one; the host should use a linear colour space
 * and tone mapping. Pass a reusable `out` array/Float32Array to avoid allocation.
 * `temper` is a retained steel/copper oxide colour position in [0, 1].
 */
export function sampleThermalColor(material, heat, temper = 0, out = [0, 0, 0]) {
  return writeThermalColor(material, heat, temper, 0, 0, out)
}

/** Sample a body's material colour, including retained wood char and basalt crust. */
export function sampleThermalStateColor(state, out = [0, 0, 0]) {
  if (!state || !Object.hasOwn(definitions, state.material)) throw new TypeError('Expected a thermal body state')
  return writeThermalColor(state.material, state.heat, state.temper, state.char, state.crust, out)
}

/**
 * A tiny deterministic 1D conduction field for localized blade or weld heat.
 * `power` and `cooling` may be scalars or array-like values with `cells` entries.
 * The returned Float32Array is stable and can be bound directly to a material.
 */
export function createThermalStrip({ material = 'steel', cells = 24, heat = 0, conductivity = .34 } = {}) {
  if (!Object.hasOwn(definitions, material)) throw new RangeError(`Unknown thermal material: ${material}`)
  if (!Number.isInteger(cells) || cells < 2 || cells > 256) throw new RangeError('cells must be an integer in [2, 256]')
  normalized(heat, 'heat')
  if (!Number.isFinite(conductivity) || conductivity < 0 || conductivity > 2) {
    throw new RangeError('conductivity must be in [0, 2]')
  }
  const model = definitions[material]
  const values = new Float32Array(cells)
  const scratch = new Float32Array(cells)
  values.fill(heat)

  function controlAt(control, index, name) {
    const value = typeof control === 'number' ? control : control?.[index]
    if (Number.isFinite(value) && value >= 0 && value <= 1) return value
    return normalized(value, `${name}[${index}]`)
  }

  function step(dtSeconds, power = 0, cooling = 0) {
    if (!Number.isFinite(dtSeconds) || dtSeconds < 0) {
      throw new RangeError('dtSeconds must be finite and non-negative')
    }
    if (dtSeconds === 0) return values
    if (typeof power !== 'number' && (!power || power.length !== cells)) {
      throw new RangeError('power must be a scalar or match the strip length')
    }
    if (typeof cooling !== 'number' && (!cooling || cooling.length !== cells)) {
      throw new RangeError('cooling must be a scalar or match the strip length')
    }
    // Beyond 300 seconds the slowest model has decayed below the useful
    // display precision. Bound a very large seek without breaking the
    // explicit diffusion stability bound on the inner time step.
    const duration = Math.min(300, dtSeconds)
    const pieces = Math.max(1, Math.ceil(duration * conductivity * 4))
    const dt = duration / pieces
    for (let piece = 0; piece < pieces; piece++) {
      for (let i = 0; i < cells; i++) {
        const input = model.heating * controlAt(power, i, 'power')
        const loss = model.passiveCooling + model.activeCooling * controlAt(cooling, i, 'cooling')
        const rate = input + loss
        const decay = Math.exp(-rate * dt)
        const equilibrium = input / rate
        const h = equilibrium + (values[i] - equilibrium) * decay
        const centre = values[i]
        const left = i === 0 ? 0 : values[i - 1] - centre
        const right = i === cells - 1 ? 0 : values[i + 1] - centre
        scratch[i] = clamp01(h + conductivity * dt * (left + right))
      }
      values.set(scratch)
    }
    return values
  }

  function reset(nextHeat = heat) {
    normalized(nextHeat, 'heat')
    values.fill(nextHeat)
    return values
  }

  return { material, heat: values, step, reset }
}
