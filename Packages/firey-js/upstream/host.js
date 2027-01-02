// ModuleHost adapter. Effects keep their renderer and clocks;
// the host supplies only absolute time, weather signals, and view callbacks.

const finite = value => typeof value === 'number' && Number.isFinite(value)
const unit = value => Math.max(0, Math.min(1, value))
const metalworkPresets = new Set(['forge', 'forging', 'temper', 'weld', 'melt', 'cast'])

function readSignal(signals, key) {
  if (!signals) return undefined
  const value = typeof signals.get === 'function' ? signals.get(key) : signals[key]
  return value
}

function readFireWeatherInto(signals, out, windValue, includeWaterLevel) {
  const speed = readSignal(signals, 'windSpeed')
  const rawDirection = readSignal(signals, 'windDir') ?? readSignal(signals, 'windDirection')
  let dx, dz, hasDirection = false
  if (typeof rawDirection === 'number' && Number.isFinite(rawDirection)) {
    dx = Math.cos(rawDirection)
    dz = Math.sin(rawDirection)
    hasDirection = true
  } else if (Array.isArray(rawDirection) || ArrayBuffer.isView(rawDirection)) {
    dx = rawDirection[0]
    dz = rawDirection[2] ?? rawDirection[1]
    hasDirection = finite(dx) && finite(dz)
  } else if (rawDirection && typeof rawDirection === 'object') {
    dx = rawDirection.x
    dz = rawDirection.z ?? rawDirection.y
    hasDirection = finite(dx) && finite(dz)
  }
  const magnitude = finite(speed) ? Math.max(0, speed) : 1
  if (magnitude === 0) {
    // Calm is a reading of its own. Only missing data leaves wind unset.
    windValue[0] = windValue[1] = 0
    out.wind = windValue
  } else if (hasDirection) {
    const length = Math.hypot(dx, dz)
    if (length > 1e-8) {
      windValue[0] = dx / length * magnitude
      windValue[1] = dz / length * magnitude
    } else {
      windValue[0] = magnitude
      windValue[1] = 0
    }
    out.wind = windValue
  } else if (!hasDirection && finite(speed) && speed > 0) {
    windValue[0] = speed
    windValue[1] = 0
    out.wind = windValue
  } else out.wind = null

  const rain = readSignal(signals, 'rainIntensity') ?? readSignal(signals, 'rain')
  const wetness = readSignal(signals, 'wetness')
  const snow = readSignal(signals, 'snowIntensity') ?? readSignal(signals, 'snow')
  out.rain = finite(rain) ? unit(rain) : undefined
  out.wetness = finite(wetness) ? unit(wetness) : undefined
  out.snow = finite(snow) ? unit(snow) : undefined
  const waterLevel = includeWaterLevel ? readSignal(signals, 'waterLevel') : undefined
  out.waterLevel = finite(waterLevel) ? waterLevel : undefined
  return out
}

/**
 * Read the host weather signals in FireyJS coordinates.
 * `windDir` accepts a world vector (`x/z`, `x/y`, or array) or a radian angle.
 * Wind has unit magnitude when a direction is supplied without windSpeed.
 * Water level is omitted unless explicitly opted in because the engine's
 * built-in waterLevel starts at zero and is not a fire-water interaction.
 */
export function readFireWeather(signals, { includeWaterLevel = false } = {}) {
  const scratch = { wind: null, rain: undefined, wetness: undefined, snow: undefined, waterLevel: undefined }
  const weather = {}
  const wind = [0, 0]
  readFireWeatherInto(signals, scratch, wind, includeWaterLevel)
  // Calm carries no wind to apply here. The module adapter still sends it on.
  if (scratch.wind && (wind[0] || wind[1])) weather.wind = wind
  if (scratch.rain !== undefined) weather.rain = scratch.rain
  if (scratch.wetness !== undefined) weather.wetness = scratch.wetness
  if (scratch.snow !== undefined) weather.snow = scratch.snow
  if (scratch.waterLevel !== undefined) weather.waterLevel = scratch.waterLevel
  return weather
}

/** Stable, collision-free signal names for one wrapped effect. */
export function fireSignalKeys(id, prefix = 'fireyjs') {
  if (typeof id !== 'string' || id.length === 0) throw new TypeError('Fire module id must be a non-empty string')
  if (typeof prefix !== 'string' || prefix.length === 0) throw new TypeError('Fire signal prefix must be a non-empty string')
  return Object.freeze({ heat: `${prefix}.${id}.heat`, smoke: `${prefix}.${id}.smoke` })
}

function inferKind(effect) {
  const state = effect.state
  if (['fire', 'fixture', 'area', 'metalwork', 'thruster', 'ash', 'lava', 'generic'].includes(effect.kind)) return effect.kind
  if (effect.nozzle) return 'thruster'
  if (effect.front && state && 'active' in state) return 'area'
  if (effect.body?.state?.material === 'basalt' && state && 'crust' in state) return 'lava'
  if (effect.mount && state && 'thermal' in state) return 'fixture'
  if (state && 'cooling' in state && metalworkPresets.has(effect.preset)) return 'metalwork'
  if (effect.preset === 'ash') return 'ash'
  if (effect.profile && Number.isInteger(effect.capacity)) return 'fire'
  return 'generic'
}

function finiteMaximum(aValue, bValue, cValue) {
  const a = finite(aValue) ? unit(aValue) : 0
  const b = finite(bValue) ? unit(bValue) : 0
  const c = finite(cValue) ? unit(cValue) : 0
  return Math.max(a, b, c)
}

function meanField(values) {
  if (!values || typeof values.length !== 'number' || values.length === 0) return undefined
  let total = 0
  for (let i = 0; i < values.length; i++) if (finite(values[i])) total += unit(values[i])
  return total / values.length
}

function aggregateHeat(effect, kind, heatOf) {
  if (heatOf) {
    const value = heatOf(effect)
    return finite(value) ? unit(value) : 0
  }
  const state = effect.state ?? {}
  const thermal = state.thermal?.heat
  const bodyHeat = effect.body?.state?.heat
  const fieldHeat = kind === 'area' ? meanField(effect.front?.heat) : undefined
  if (finite(state.heat)) return unit(state.heat)
  if (kind === 'fixture' && finite(state.glow)) return unit(state.glow)
  if (finite(thermal)) return unit(thermal)
  if (finite(bodyHeat)) return unit(bodyHeat)
  if (finite(fieldHeat)) return unit(fieldHeat)
  return finiteMaximum(state.glow, state.power, effect.fire?.state?.power)
}

function aggregateSmoke(effect, kind, heat, smokeOf) {
  if (smokeOf) {
    const value = smokeOf(effect)
    return finite(value) ? unit(value) : 0
  }
  const state = effect.state ?? {}
  if (finite(state.smoke)) return unit(state.smoke)
  if (kind === 'area') {
    const field = meanField(effect.front?.smoke)
    if (field !== undefined) return field
  }
  const soot = finite(state.soot) ? state.soot : effect.fire?.state?.soot
  if (finite(soot)) return unit(soot) * heat
  if (kind === 'ash') return heat * (finite(state.progress) ? unit(state.progress) : 1)
  return 0
}

function contextOf(first, second, initialized) {
  if (second && typeof second === 'object' && second.signals) return second
  if (first && typeof first === 'object' && first.signals) return first
  if (second && typeof second === 'object' && (finite(second.time) || second.scene || second.engine)) return second
  if (first && typeof first === 'object') return first
  return initialized
}

function absoluteTime(first, second, context, signals, fallback) {
  if (finite(context?.time) && context.time >= 0) return context.time
  const signalTime = readSignal(signals, 'time')
  if (finite(signalTime) && signalTime >= 0) return signalTime
  if (finite(first) && first >= 0) return first
  // ModuleHost passes a frame index in the second slot, never seconds.
  if (finite(context?.dt) && context.dt >= 0) return fallback + context.dt
  if (finite(context?.delta) && context.delta >= 0) return fallback + context.delta
  return fallback
}

function addToScene(scene, effect) {
  const object = effect.object
  if (!scene || !object) return false
  if (typeof scene.add !== 'function') throw new TypeError('scene must provide add(object)')
  if (object.parent === scene) return false
  scene.add(object)
  return object.parent === scene
}

/**
 * Wrap an already-created FireyJS effect as a synchronous host module.
 * The effect receives absolute seconds from the host context's `time`, then
 * `signals.time` as fallback; no renderer or requestAnimationFrame loop is
 * created here. Supported weather writes are
 * selected by the inferred/explicit effect kind so unsupported options are
 * never forwarded. `disposeEffect` defaults to true.
 */
export function createFireModule({
  effect, scene, id = 'fireyjs', signalPrefix = 'fireyjs', kind,
  priority = 0, cadence = 1, weather = true, includeWaterLevel = false,
  disposeEffect = true, heatOf, smokeOf
} = {}) {
  if (!effect || typeof effect !== 'object' || typeof effect.update !== 'function') {
    throw new TypeError('createFireModule needs an already-created effect with update(seconds)')
  }
  if (typeof id !== 'string' || id.length === 0) throw new TypeError('Fire module id must be a non-empty string')
  if (!Number.isFinite(priority)) throw new TypeError('priority must be finite')
  if (!Number.isInteger(cadence) || cadence < 1) throw new RangeError('cadence must be a positive integer')
  if (typeof weather !== 'boolean') throw new TypeError('weather must be boolean')
  if (typeof includeWaterLevel !== 'boolean' || typeof disposeEffect !== 'boolean') {
    throw new TypeError('includeWaterLevel and disposeEffect must be boolean')
  }
  if (heatOf !== undefined && typeof heatOf !== 'function') throw new TypeError('heatOf must be a function')
  if (smokeOf !== undefined && typeof smokeOf !== 'function') throw new TypeError('smokeOf must be a function')
  const effectKind = kind ?? inferKind(effect)
  const keys = fireSignalKeys(id, signalPrefix)
  const weatherKinds = new Set(['fire', 'fixture', 'area', 'metalwork', 'thruster', 'ash', 'lava'])
  if (kind !== undefined && !weatherKinds.has(kind) && kind !== 'generic') {
    throw new RangeError(`Unknown fire effect kind: ${kind}`)
  }

  const state = {
    id, kind: effectKind, time: 0, heat: 0, smoke: 0,
    effect: effect.state ?? null,
    weather: { wind: null, rain: undefined, wetness: undefined, snow: undefined, waterLevel: undefined }
  }
  const weatherState = state.weather
  const windValue = [0, 0]
  let initializedContext = null
  let lastSignals = null
  let targetScene = scene ?? null
  let attachedByModule = false
  let disposed = false
  let mounted = false
  let lastTime = 0
  let lastWindX = NaN, lastWindZ = NaN
  let lastDamp = NaN
  // The effect's own cooling or rain, and what the weather last wrote over it.
  let baseDamp = 0, sentDamp = NaN
  const dampKey = effectKind === 'area' ? 'rain' : effectKind === 'lava' || effectKind === 'metalwork' ? 'cooling' : null
  const patch = {}

  function writeSignal(signals, key, value) {
    if (signals && typeof signals.set === 'function') signals.set(key, value)
    else if (signals) signals[key] = value
  }

  function updateWeather(signals) {
    readFireWeatherInto(signals, weatherState, windValue, includeWaterLevel)
    const nextWind = weatherState.wind
    if (!weather || typeof effect.set !== 'function') return

    let changed = false
    let nextLastWindX = lastWindX, nextLastWindZ = lastWindZ, nextLastDamp = lastDamp
    const windSupported = effectKind !== 'generic' &&
      (effectKind !== 'metalwork' || typeof effect.fire?.set === 'function')
    if (windSupported) {
      if (nextWind && (nextWind[0] !== lastWindX || nextWind[1] !== lastWindZ)) {
        patch.wind = windValue
        nextLastWindX = nextWind[0]
        nextLastWindZ = nextWind[1]
        changed = true
      } else if (!nextWind && finite(lastWindX)) {
        windValue[0] = windValue[1] = 0
        patch.wind = windValue
        nextLastWindX = nextLastWindZ = NaN
        changed = true
      }
    }

    const hasDampSignal = finite(weatherState.rain) || finite(weatherState.wetness) || finite(weatherState.snow)
    const damp = hasDampSignal
      ? Math.max(weatherState.rain ?? 0, weatherState.wetness ?? 0, weatherState.snow ?? 0)
      : undefined
    let nextBaseDamp = baseDamp, nextSentDamp = sentDamp
    if (dampKey) {
      // Effects which report the value let the weather add to it and give it
      // back. A value that differs from the last write was set by the host.
      const actual = effect[dampKey]
      const replaced = finite(actual) && actual !== sentDamp
      if (damp > 0 && damp !== lastDamp) {
        if (!finite(lastDamp) || replaced) nextBaseDamp = finite(actual) ? actual : 0
        patch[dampKey] = nextSentDamp = Math.max(nextBaseDamp, damp)
        nextLastDamp = damp
        changed = true
      } else if (!(damp > 0) && finite(lastDamp)) {
        patch[dampKey] = replaced ? actual : baseDamp
        nextLastDamp = nextSentDamp = NaN
        changed = true
      }
    }
    if (changed) {
      try {
        effect.set(patch)
        lastWindX = nextLastWindX
        lastWindZ = nextLastWindZ
        lastDamp = nextLastDamp
        baseDamp = nextBaseDamp
        sentDamp = nextSentDamp
      } finally {
        delete patch.wind
        delete patch.rain
        delete patch.cooling
      }
    }
  }

  function init(ctx = {}) {
    if (disposed) throw new Error('Cannot initialize a disposed FireyJS module')
    if (mounted) return
    ctx ??= {}
    initializedContext = ctx
    lastSignals = ctx.signals ?? lastSignals
    writeSignal(lastSignals, keys.heat, state.heat)
    writeSignal(lastSignals, keys.smoke, state.smoke)
    if (!targetScene) targetScene = ctx.scene ?? ctx.engine?.scene ?? null
    if (targetScene && effect.object) {
      if (typeof targetScene.add !== 'function' || typeof targetScene.remove !== 'function') {
        throw new TypeError('scene must provide add(object) and remove(object)')
      }
      attachedByModule = addToScene(targetScene, effect)
    }
    mounted = true
  }

  function prepareView(viewCtx) {
    if (disposed) return
    if (typeof effect.prepareView === 'function') effect.prepareView(viewCtx)
  }

  function update(first, second) {
    if (disposed) return state
    const ctx = contextOf(first, second, initializedContext)
    const signals = ctx?.signals ?? initializedContext?.signals
    if (signals) lastSignals = signals
    const time = absoluteTime(first, second, ctx, signals, lastTime)
    if (time < 0 || !Number.isFinite(time)) throw new RangeError('Fire module host time must be finite and non-negative')
    updateWeather(signals)
    effect.update(time)
    lastTime = state.time = time
    state.effect = effect.state ?? state.effect
    state.heat = unit(aggregateHeat(effect, effectKind, heatOf))
    state.smoke = unit(aggregateSmoke(effect, effectKind, state.heat, smokeOf))
    writeSignal(signals, keys.heat, state.heat)
    writeSignal(signals, keys.smoke, state.smoke)
    return state
  }

  function dispose() {
    if (disposed) return
    disposed = true
    const signals = lastSignals ?? initializedContext?.signals
    try {
      writeSignal(signals, keys.heat, 0)
      writeSignal(signals, keys.smoke, 0)
    } finally {
      try {
        if (disposeEffect && typeof effect.dispose === 'function') effect.dispose()
      } finally {
        if (targetScene && disposeEffect && effect.object?.parent === targetScene) targetScene.remove?.(effect.object)
        else if (targetScene && attachedByModule && effect.object?.parent === targetScene) targetScene.remove?.(effect.object)
        attachedByModule = false
      }
    }
  }

  return {
    id,
    version: '0.2.0',
    priority,
    cadence,
    writes: [keys.heat, keys.smoke],
    reads: ['time', 'windSpeed', 'windDir', 'rainIntensity', 'wetness', 'snowIntensity', ...(includeWaterLevel ? ['waterLevel'] : [])],
    effect,
    state,
    signalKeys: keys,
    init,
    use(ctx) { init(ctx); return this },
    prepareView,
    update,
    dispose
  }
}
