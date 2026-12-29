import { preparePath } from '../stone/path.js'
import { Assembly, up, vec } from './geometry.js'
import { bridge } from './bridges.js'
import { ropeRail } from './ropes.js'
import { steppingLogs } from './logs.js'
import { distance } from '../terrain/site.js'

const bridgeSettings = {
  width: [1.55, .8, 3], deckRise: [.28, .12, 1.6], plankWidth: [.18, .10, .32],
  gap: [.012, .006, .06], bay: [1.2, .75, 2.4], railingHeight: [.95, .65, 1.30]
}
const controls = {
  archBridge: { ...bridgeSettings, rise: [.88, .08, 1.65] },
  suspensionBridge: { ...bridgeSettings, width: [1.25, .8, 3], deckRise: [1.15, .55, 2.5],
    gap: [.032, .006, .06], bay: [.7, .4, 2.4], sag: [.48, .02, 1.4], towerHeight: [2.45, 1.8, 3.6] },
  steppingLogs: { diameter: [.38, .20, .75], spacing: [.56, .28, 1.2], height: [.27, .08, .85],
    heightVariation: [.09, 0, .35], scatter: [.48, 0, 1], sizeVariation: [.42, 0, 1] },
  ropeRail: { height: [1.05, .55, 1.65], diameter: [.16, .12, .32], bay: [1.6, .75, 2.4],
    sag: [.10, .02, .32], ropeDiameter: [.032, .018, .05], rows: [2, 2, 4] }
}

function settings(kind, input) {
  function choice(key, values) {
    const value = input[key] === undefined ? values[0] : input[key]
    if (!values.includes(value)) throw new RangeError('Choose ' + key + ' from ' + values.join(', ') + '.')
    return value
  }
  const options = { detail: choice('detail', ['full', 'low']), seed: input.seed ?? 7 }
  const masonryArch = kind === 'archBridge' && input.profile === 'masonry'
  for (const [key, [initial, min, max]] of Object.entries(controls[kind])) {
    if (masonryArch && key === 'deckRise') {
      // Masonry landings are surveyed dimensions, not timber UI control
      // values. Preserve the requested measurement exactly.
      if (input[key] !== undefined) {
        if (!Number.isFinite(input[key]) || Math.abs(input[key]) > 1e5)
          throw new TypeError('Expected a finite value for deckRise.')
        options[key] = input[key]
      }
      continue
    }
    const value = input[key] === undefined ? initial : input[key]
    if (!Number.isFinite(value)) throw new TypeError('Expected a finite value for ' + key + '.')
    if (masonryArch && key === 'width') {
      if (value < min || value > 6) throw new RangeError('Choose a masonry bridge width from 0.8 to 6 m.')
      options.width = value
    } else options[key] = Math.min(max, Math.max(min, value))
  }
  if (kind === 'archBridge') {
    options.profile = choice('profile', ['timber', 'masonry'])
    options.railing = choice('railing', ['both', 'left', 'right', 'none'])
    if (options.profile === 'masonry') {
      // Masonry landings stay close to bank level by default. `clearRise`
      // shapes the opening; it is not folded into this measured endpoint rise.
      if (input.deckRise === undefined) options.deckRise = .08
      options.clearRise = input.clearRise ?? .55
      if (!Number.isFinite(options.clearRise) || options.clearRise <= 0 || options.clearRise > 50)
        throw new RangeError('Use a positive clearRise in metres for a masonry arch.')
      if (input.clearSpan !== undefined) options.clearSpan = distance(input.clearSpan, 'clearSpan')
      options.paving = choice('paving', [true, false])
      options.parapet = choice('parapet', ['stone', 'balusters', 'none'])
      options.parapetHeight = input.parapetHeight ?? .52
      if (!Number.isFinite(options.parapetHeight) || options.parapetHeight < .25 || options.parapetHeight > 1.3)
        throw new RangeError('Choose a parapetHeight from 0.25 to 1.3 m.')
      if (options.parapet === 'balusters' && options.parapetHeight < .38)
        throw new RangeError('Choose a parapetHeight of at least 0.38 m for stone balusters.')
    }
  }
  if (options.width) for (const key of ['freeboard','headroom'])
    if (input[key] !== undefined) options[key] = distance(input[key],key)
  if (kind === 'ropeRail') {
    options.infill = choice('infill', ['net', 'rails'])
    options.rows = Math.round(options.rows)
  }
  const elevations = masonryArch ? ['startY', 'endY', 'springYStart', 'springYEnd'] : ['startY', 'endY']
  if (options.width) for (const key of elevations) {
    if (input[key] === undefined) continue
    if (!Number.isFinite(input[key]) || Math.abs(input[key]) > 1e5) {
      throw new TypeError('Expected an absolute local elevation for ' + key + '.')
    }
    options[key] = input[key]
  }
  return options
}

export function build(kind, points, options = {}, heightAt = () => 0, terrain) {
  if (!Object.hasOwn(controls, kind)) throw new RangeError('Unknown crossing kind.')
  const o = settings(kind, options)
  const width = o.width ?? o.diameter
  const path = preparePath(points, width)
  const { anchors, closed, length } = path
  const plan = { kind, width, length, anchors, closed, detail: o.detail, seed: o.seed,
    parts: [], connectors: [], surfaces: [], footings: [] }
  const model = new Assembly(plan)
  function ground({ x, z }) {
    const y = heightAt(x, z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt must return a finite height in metres.')
    return y
  }
  function frame(s) {
    const center = path.at(s), q = path.at(s, 1)
    const across = vec(q.x - center.x, 0, q.z - center.z).normalize()
    return { center, across, forward: up.clone().cross(across) }
  }
  const site = { ...path, ground, frame, terrain }
  if (kind === 'ropeRail') ropeRail(model, site, o)
  else if (kind === 'steppingLogs') steppingLogs(model, site, o)
  else bridge(model, site, o)
  return model.compile()
}
