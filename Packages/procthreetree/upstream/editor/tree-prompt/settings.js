import { limits, options } from '../../src/rules.js'
import { integers } from '../../src/designer.js'
import { growthLimits, soils, terrain } from '../../src/growth-settings.js'
import { epiphyteLimits, epiphyteOptions } from '../../src/epiphyte-settings.js'

const colours = ['leaf', 'tips', 'bark', 'youngBark', 'underside', 'organColour', 'autumnColour']
const site = { ...growthLimits, soil: Object.keys(soils), terrain: Object.keys(terrain) }
const mounts = { ...epiphyteLimits, species: epiphyteOptions }
const fields = new Map()
export const displayKey = (k) =>
  k
    .replace(/([a-z])([A-Z])/g, '$1 $2')
    .replaceAll('.', ' ')
    .toLowerCase()
for (const k of [
  ...Object.keys(limits),
  ...Object.keys(options),
  ...colours,
  ...Object.keys(site).map((key) => 'growth.' + key),
  ...Object.keys(mounts).map((key) => 'epiphytes.' + key),
]) {
  for (const alias of [k.toLowerCase(), displayKey(k)]) fields.set(alias, k)
}
for (const [name, key] of Object.entries({
  'trunk radius': 'radius',
  'branch count': 'branches',
  'leaf colour': 'leaf',
  'leaf color': 'leaf',
  'bark colour': 'bark',
  'bark color': 'bark',
  'groove depth': 'grooveDepth',
  'leaf density': 'density',
  'leaf opacity': 'leafOpacity',
  'vein count': 'leafRibs',
  teeth: 'leafTeeth',
  lobes: 'leafLobes',
  'bundle count': 'needleBundle',
  'bark relief': 'ridges',
  age: 'growth.age',
  soil: 'growth.soil',
  terrain: 'growth.terrain',
  wind: 'growth.wind',
  sunlight: 'growth.sunlight',
}))
  fields.set(name, key)

const names = [...fields.keys()]
  .sort((a, b) => b.length - a.length)
  .join('|')
  .replaceAll('.', '\\.')
const number = '[+-]?(?:\\d*\\.\\d+|\\d+)'
const unit = 'metres?|meters?|m|feet|ft|foot|cm'
const assignment = new RegExp(
  '\\b(' + names + ')\\s*[=:]\\s*(#[\\da-f]+|' + number + '%?|[a-z]+)(?!\\w|\\.\\d)',
  'gi',
)
const measurement = new RegExp(
  '(?<![\\w.])(' +
    number +
    ')\\s*[- ]?(' +
    unit +
    ')\\b(?:\\s*(?:in )?(?:trunk )?(radius|tall|high|height))?',
  'gi',
)
const numeric = new RegExp(
  '\\b(' + names + ')\\s+(?:(?:is|of|set to)\\s+)?(' + number + '%?)(?!\\w|\\.\\d)',
  'gi',
)
const count = new RegExp(
  '(?<![\\w.])(' + number + ')\\s+(branches|forks|lobes|teeth|years? old)\\b',
  'gi',
)

// Only read named, bounded fields from the recipe schema. Exact dimensions,
// hex colours and seeds should never be guessed by the language model.
export function readSettings(input) {
  const settings = {}
  const put = (name, raw) => {
    const key = fields.get(name.toLowerCase())
    const [section, subkey] = key.split('.')
    const obj = subkey ? (settings[section] ??= {}) : settings
    const limitsForKey =
      section === 'growth'
        ? growthLimits[subkey]
        : section === 'epiphytes'
          ? epiphyteLimits[subkey]
          : limits[key]
    let value = String(raw).toLowerCase()
    if (limitsForKey) {
      const [lo, hi] = limitsForKey
      if (value.endsWith('%') && lo === 0 && hi <= 2) value = Number(value.slice(0, -1)) / 100
      else if (value.endsWith('%') && hi === 100) value = Number(value.slice(0, -1))
      else value = Number(value)
      if (
        !Number.isFinite(value) ||
        value < lo ||
        value > hi ||
        ((integers.has(key) || section === 'growth') && !Number.isInteger(value))
      ) {
        throw Error('Use ' + displayKey(key) + ' between ' + lo + ' and ' + hi + '.')
      }
    } else if (colours.includes(key)) {
      if (!/^#[0-9a-f]{6}$/.test(value))
        throw Error('Use a six-digit hex colour for ' + displayKey(key) + '.')
    } else {
      const choices =
        section === 'growth' ? site[subkey] : section === 'epiphytes' ? mounts[subkey] : options[key]
      value = choices?.find((option) => String(option).toLowerCase() === value)
      if (value === undefined || ['planes', 'leafSource', 'barkSource'].includes(key))
        throw Error('Check ' + displayKey(key) + '. Describe donor trees in words.')
    }
    if (Object.hasOwn(obj, subkey ?? key) && obj[subkey ?? key] !== value)
      throw Error('Give one value for ' + displayKey(key) + '.')
    obj[subkey ?? key] = value
    return ' '
  }
  const text = input
    .replace(
      /\b(base|shape|bark|leaves|foliage|trunk|branches|roots|crown|canopy):\s*(?=[a-z])/gi,
      '$1 of ',
    )
    .replace(
      new RegExp('(?:\\b(height|(?:trunk )?radius)\\s*(?:[=:]|is|of)?\\s*)?' + measurement.source, 'gi'),
      (_, label, n, u, after) => {
        const scale = /^f/i.test(u) ? 0.3048 : /^cm$/i.test(u) ? 0.01 : 1
        return put(/radius/i.test(label || after) ? 'radius' : 'height', +(n * scale).toFixed(5))
      },
    )
    .replace(assignment, (_, name, value) => put(name, value))
    .replace(
      /(\d+(?:\.\d+)?%)\s+(leaf opacity|leaf density|surface roots|sunlight|wind|lichen|autumn|density)\b/gi,
      (_, n, key) => put(key, n),
    )
    .replace(count, (_, n, key) => put(/^year/i.test(key) ? 'age' : key, n))
    .replace(numeric, (_, name, value) => put(name, value))
  if (/[=]|#\w+|\d/.test(text))
    throw Error('Check the number or setting. Try “12 m”, “seed 42” or “leafCurl=0.2”.')
  return { text, settings }
}
