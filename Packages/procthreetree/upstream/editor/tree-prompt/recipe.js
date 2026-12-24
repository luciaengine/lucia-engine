import { assetCatalog } from '../../src/catalog.js'
import { rules, options } from '../../src/rules.js'
import { supportsAutumn } from '../../src/autumn.js'
import { supportsSurfaceRoots } from '../../src/surface-roots.js'
import { readSettings, displayKey } from './settings.js'
import { designTree } from './design.js'

// Use complete catalogue names before resolving short English family names.
// The encoder sees one token for a bound name. It learns which part that
// occurrence supplies without treating "Red" in "Red Maple" as a colour edit.
const shorthand = {
  oak: 'English Oak',
  pine: 'Scots Pine',
  birch: 'Silver Birch',
  maple: 'Sugar Maple',
  spruce: 'Norway Spruce',
  willow: 'Weeping Willow',
  fir: 'Douglas Fir',
  cedar: 'Atlas Cedar',
  palm: 'Coconut Palm',
  'coconut tree': 'Coconut Palm',
  cherry: 'Cherry Bloom',
  'cherry blossom': 'Cherry Bloom',
  sakura: 'Cherry Bloom',
  gum: 'River Red Gum',
  eucalyptus: 'River Red Gum',
  eucalypt: 'River Red Gum',
  acacia: 'Flat-top Acacia',
  sequoia: 'Giant Sequoia',
  redwood: 'Coast Redwood',
  baobab: 'African Baobab',
  larch: 'European Larch',
  olive: 'Mediterranean Olive',
  beech: 'European Beech',
  ash: 'Golden Ash',
  sycamore: 'American Sycamore',
  elm: 'American Elm',
  aspen: 'Quaking Aspen',
  poplar: 'White Poplar',
  cypress: 'Italian Cypress',
  banyan: 'Indian Banyan',
  fig: 'Moreton Bay Fig',
  mangrove: 'Red Mangrove',
  magnolia: 'Southern Magnolia',
  walnut: 'Black Walnut',
  apple: 'Apple Tree',
  chestnut: 'Horse Chestnut',
  'tree fern': 'Tasmanian Tree Fern',
}
const tokenize = (text) =>
  text
    .toLowerCase()
    .normalize('NFD')
    .replace(/[\p{M}'’]/gu, '')
    .match(/[a-z]+/g) ?? []
const trees = new Set(assetCatalog.filter((a) => a.isTree).map((a) => a.name))
let names
function resolveNames(text) {
  if (!names) {
    names = new Map(Object.entries(shorthand))
    for (const { name, botanicalName, alias, isTree } of assetCatalog) {
      for (const key of [name, botanicalName, alias].filter(Boolean)) {
        const id = tokenize(key).join(' ')
        if (!isTree && key !== name) continue
        if (isTree || !names.has(id)) names.set(id, isTree ? name : null)
      }
    }
  }
  const words = []
  const bound = new Map()
  const input = tokenize(
    text.replace(/\bcherry blossoms\b/gi, 'pink blossoms').replace(/\bexcept with\b/gi, 'with'),
  )
  for (let i = 0; i < input.length;) {
    let n = Math.min(9, input.length - i)
    let name
    for (; n > 0; n--) {
      name = names.get(input.slice(i, i + n).join(' '))
      if (name !== undefined) break
    }
    if (name === null) throw Error('Choose a tree from the library for each part.')
    if (name) {
      bound.set(words.length, name)
      words.push('species')
      i += n
    } else {
      words.push(input[i++])
    }
  }
  if (words.some((w) => w === 'sapling' || w === 'bonsai') && !bound.size && !words.includes('tree'))
    words.push('tree')
  return { words, bound }
}

const leafColours = {
  green: ['#417c33', '#acd956'],
  lime: ['#8cbf36', '#d2ee77'],
  dark: ['#204d2b', '#58924c'],
  gold: ['#d99b16', '#ffe46a'],
  red: ['#a31e21', '#f3452e'],
  orange: ['#d95c12', '#ffb32d'],
  pink: ['#e3759d', '#ffd0df'],
  purple: ['#673584', '#ce80e8'],
  blue: ['#3b7086', '#83bace'],
  white: ['#d6ddd2', '#fffdf6'],
  silver: ['#879d90', '#cee1c9'],
  brown: ['#854d2e', '#d69353'],
  black: ['#17191b', '#424146'],
}
const barkColours = {
  white: '#e3ddcf',
  dark: '#362e28',
  brown: '#78533b',
  red: '#994e34',
  grey: '#888581',
}

// Descriptive words map to inspector settings. These are sparse edits over
// the combined donors. They never replace the rest of the resolved preset.
const traits = {
  'height/tall': { height: 19 },
  'height/short': { height: 4.5 },
  'height/giant': { height: 27 },
  'width/wide': { spread: 0.74 },
  'width/narrow': { spread: 0.18 },
  'density/dense': { density: 1.62 },
  'density/sparse': { density: 0.42 },
  'radius/thick': { radius: 0.62, flare: 1.1 },
  'radius/thin': { radius: 0.15 },
  'bend/twisted': { bend: 0.95, twist: 0.94, irregularity: 0.84 },
  'bend/straight': { bend: 0.04, twist: 0.12, lean: 0 },
  'lean/left': { lean: -0.24 },
  'lean/right': { lean: 0.24 },
  'direction/down': { droop: 0.87, lift: 0.12 },
  'direction/up': { lift: 0.82, droop: 0.04 },
  'start/high': { start: 0.56 },
  'start/low': { start: 0.09 },
  'branches/many': { branches: 43 },
  'branches/few': { branches: 9 },
  'size/large': { leafSize: 0.34 },
  'size/small': { leafSize: 0.112 },
  'blade/thin': { leafWidth: 0.08 },
  'blade/thick': { leafWidth: 0.57 },
  'relief/heavy': { ridges: 1.7, roughness: 0.94 },
  'relief/light': { ridges: 0.28, roughness: 0.46 },
  'roots/exposed': { surfaceRoots: 0.86 },
  'season/autumn': { autumn: 0.81 },
  'curl/curled': { leafCurl: 0.34 },
  'fold/folded': { leafFold: 0.46 },
  'cup/cupped': { leafCup: 0.4 },
  'twist/twisted': { leafTwist: 0.76 },
  'finish/glossy': { leafRoughness: 0.18 },
  'finish/matte': { leafRoughness: 0.88 },
  'veins/strong': { veins: 1, veinWidth: 1.78 },
  'veins/faint': { veins: 0.27, veinWidth: 0.6 },
  'light/translucent': { transmission: 2.4 },
  'spacing/close': { leafSpacing: 0.64 },
  'spacing/wide': { leafSpacing: 1.58 },
  'damage/scars': { scars: 0.89 },
  'lichen/heavy': { lichen: 0.89 },
  'groove/deep': { grooveDepth: 1.8, ridges: 1.7 },
  'groove/shallow': { grooveDepth: 0.4, ridges: 0.48 },
  'peel/heavy': { peelAmount: 0.94, peelLift: 1.1 },
  'flare/large': { flare: 1.37 },
  'forks/many': { forks: 10 },
  'balance/irregular': { irregularity: 0.93 },
  'balance/regular': { irregularity: 0.08 },
}
const designer = [
  'habit',
  'barkType',
  'leafForm',
  'margin',
  'venation',
  'arrangement',
  'terminalLeaf',
  'organ',
]
const presets = {
  leaf: 'leaf tips leafSize leafRoughness underside undersideMix transmission veins spots variation autumn autumnColour',
  trunk: 'height radius bend lean flare twist',
  branches: 'branches start lift twist forks irregularity droop',
  crown: 'spread density start lift droop',
  roots: 'flare surfaceRoots',
}
function combine(sources) {
  const result = { species: sources.base }
  for (const [role, name] of Object.entries(sources)) {
    if (!trees.has(name)) throw Error('Choose a tree in the library.')
    if (role === 'bark') result.barkSource = name
    if (role === 'leaf') result.leafSource = name
    if (presets[role]) {
      const donor = rules({ species: name })
      for (const field of presets[role].split(' ')) result[field] = donor[field]
    }
  }
  return result
}

function edits(tags) {
  const patch = {}
  for (const [key, value] of tags) {
    if (key === 'leaf') [patch.leaf, patch.tips] = leafColours[value]
    else if (key === 'organColour') patch.organColour = leafColours[value][0]
    else if (key === 'bark') patch.bark = barkColours[value] ?? leafColours[value][0]
    else if (key === 'epiphytes') patch.epiphytes = { species: value }
    else if (key === 'soil') patch.growth = { soil: value }
    else if (designer.includes(key) && options[key].includes(value)) patch[key] = value
    else Object.assign(patch, traits[key + '/' + value])
  }
  if (patch.margin === 'serrate' || patch.margin === 'double') patch.leafTeeth = 18
  if (patch.barkType === 'smooth') Object.assign(patch, { ridges: 0.22, roughness: 0.58 })
  if (patch.barkType === 'furrowed') patch.ridges ??= 1.48
  if (patch.peelAmount && !patch.barkType) patch.barkType = 'paper'
  if (patch.grooveDepth && !patch.barkType) patch.barkType = 'furrowed'
  if (patch.autumn && patch.leaf) patch.autumnColour = patch.leaf
  return patch
}

const request = 'Describe one tree in English. Try “A tall pine with birch bark”.'
export function describeTree(input, predict) {
  if (input.length > 300) throw Error('Use up to 300 characters.')
  const { text, settings } = readSettings(input)
  const { words, bound } = resolveNames(text)
  if (
    (!bound.size && !words.some((w) => ['tree', 'conifer', 'evergreen'].includes(w))) ||
    /\b(?:delete|export|upload|download|code|script|poem|write|story about|joke|family tree|tree house|treehouse|binary tree|ignore previous)\b/.test(
      words.join(' '),
    )
  )
    throw Error(request)
  if (/\b(?:not|except|instead)\b/.test(words.join(' ')))
    throw Error('Describe the parts you want in positive terms.')
  const predictions = predict(words)
  if (!predictions) throw Error('Shorten the description to fit 46 word pieces.')
  const [intent, ...tokens] = predictions
  if (intent.tag !== 'make' || intent.score < 0.8) throw Error(request)
  const named = {}
  const tags = new Map()
  const matched = new Set()
  let generic = 'English Oak'
  for (const { index, tag, score, unknown } of tokens) {
    if (unknown || score < 0.68 || !tag.includes('/')) continue
    const [key, value] = tag.split('/')
    if (key === 'source' && bound.has(index)) {
      const name = bound.get(index)
      if (named[value] && named[value] !== name)
        throw Error('Name one tree per part, such as “oak shape, birch bark, maple leaves”.')
      named[value] = name
      matched.add(index)
    } else if (key === 'tree') {
      if (trees.has(value)) generic = value
    } else if (key !== 'design' && !bound.has(index)) tags.set(key, value)
  }
  if (matched.size !== bound.size)
    throw Error('Specify which tree supplies each part, such as “oak shape, birch bark, maple leaves”.')
  const modifiers = edits(tags)
  const design = designTree(tokens, named, combine(named), settings.surfaceRoots ?? modifiers.surfaceRoots)
  const sources = { base: generic, ...design.sources, ...named }
  const parts = combine(sources)
  const patch = { ...design.patch, ...modifiers }
  for (const key of ['growth', 'epiphytes']) {
    if (settings[key]) settings[key] = { ...patch[key], ...settings[key] }
  }
  Object.assign(patch, settings)
  const recipe = { ...parts, ...patch }
  const full = rules(recipe)
  for (const [key, value] of Object.entries(patch)) {
    if (typeof value !== 'object' && full[key] !== value)
      throw Error('Check ' + displayKey(key) + ' for this tree.')
  }
  if (patch.autumn && !supportsAutumn(full)) throw Error('Autumn needs a broadleaf profile.')
  if (patch.surfaceRoots && !supportsSurfaceRoots(full.species, full.habit))
    throw Error('This tree uses its own root system. Remove exposed roots or choose a different tree.')
  return { recipe, sources, patch }
}
