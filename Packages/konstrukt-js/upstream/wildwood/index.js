import { prepareTrack } from './track.js'
import { assembly } from './sweep.js'
import { deadHedge } from './brush.js'
import { wattle, hurdle } from './woven.js'
import { livingWillow } from './willow.js'
import { fascine } from './bundle.js'

const planners = { deadHedge, wattle, hurdle, livingWillow, fascine }

function resolve(kind, source) {
  function range(key, fallback, min, max, integer = false) {
    const value = source[key] ?? fallback
    if (!Number.isFinite(value) || value < min || value > max || (integer && !Number.isInteger(value))) {
      throw new RangeError(key + ' must be ' + (integer ? 'an integer ' : '') + 'between ' + min + ' and ' + max + '.')
    }
    return value
  }
  function choice(key, fallback, values) {
    const value = source[key] ?? fallback
    if (!values.includes(value)) throw new RangeError('Choose ' + key + ' from ' + values.join(', ') + '.')
    return value
  }
  const seed = range('seed', 7, 0, 0xffffffff, true)
  const detail = choice('detail', 'full', ['full', 'low'])
  const rod = fallback => range('diameter', fallback, .016, .044)
  switch (kind) {
    case 'deadHedge': {
      const style = choice('style', 'brush', ['brush', 'prunings'])
      return {
        seed, detail, style,
        stakes: choice('stakes', style === 'brush' ? 'wood' : 'metal', ['wood', 'metal']),
        height: range('height', .96, .5, 1.6), width: range('width', .45, .25, .8),
        density: range('density', 1, .6, 1.4), spacing: range('spacing', 1, .6, 1.6)
      }
    }
    case 'wattle':
      return { seed, detail, height: range('height', .95, .4, 1.6),
        spacing: range('spacing', .38, .25, .65), diameter: rod(.026) }
    case 'hurdle':
      return { seed, detail, height: range('height', 1.12, .55, 1.8),
        bay: range('bay', 1.8, 1, 2.4), diameter: rod(.032) }
    case 'livingWillow':
      return { seed, detail, height: range('height', 1.55, .8, 2.4),
        spacing: range('spacing', .36, .24, .6), diameter: rod(.028),
        sprouts: choice('sprouts', true, [false, true]) }
    case 'fascine':
      return { seed, detail, diameter: range('diameter', .3, .16, .48),
        spacing: range('spacing', .7, .4, 1.2), layers: range('layers', 2, 1, 3, true) }
    default: throw new RangeError('Unknown Wildwood structure.')
  }
}

export function build(kind, points, options = {}, heightAt = () => 0) {
  const settings = resolve(kind, options)
  const width = kind === 'deadHedge' ? settings.width + .15 : kind === 'fascine' ? settings.diameter + .1 : .35
  const track = prepareTrack(points, width, heightAt)
  const model = assembly(kind, track, settings)
  const plan = planners[kind](model, track, settings)
  return model.finish(plan)
}
