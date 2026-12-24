import { countryPlans } from '../countries.js'
import { usa } from './usa.js'
import { canada } from './canada.js'
import { mexico } from './mexico.js'
import { australia } from './australia.js'
import { japan } from './japan.js'
import { china } from './china.js'
import { colombia } from './colombia.js'
import { india } from './india.js'
import { southAfricanTrees } from './south-african-trees.js'
import { southafrica } from './south-africa.js'
import { uk } from './uk.js'
import { brazil, brazilPhotos } from './brazil/index.js'
import { ecuador, ecuadorPhotos } from './ecuador/index.js'
import { madagascar, madagascarPhotos } from './madagascar/index.js'
import { chile, chilePhotos } from './chile.js'
import { czechia } from './czechia.js'
import { newZealand, newZealandPhotos } from './new-zealand/index.js'

const groups = {
  usa,
  canada,
  mexico,
  australia,
  japan,
  china,
  colombia,
  india,
  'south-africa': [...southafrica, ...southAfricanTrees],
  uk,
  brazil,
  madagascar,
  ecuador,
  chile,
  czechia,
  'new-zealand': newZealand,
}
export const countryPlants = Object.entries(groups)
  .flatMap(([key, list]) => list.map((p) => ({ ...p, country: key })))
  .sort((a, b) => a.id - b.id)

const select = (fn) =>
  Object.fromEntries(
    countryPlants.flatMap((plant) => {
      const value = fn(plant)
      return value ? [[plant.name, value]] : []
    }),
  )
// Standalone plant meshes use the nature generator and its own variants.
export const countryNature = countryPlants
  .filter((p) => p.natureKind)
  .map((p) => ({
    id: p.id,
    name: p.name,
    latin: p.latin,
    type: p.type,
    kind: p.natureKind,
    region: countryPlans[p.country][1] + ' ' + p.country,
    habitat: p.habitat,
    traits: p.traits,
    ...p.recipe,
  }))
export const countryTrees = select((p) => (p.crown || ['Palm', 'Fern'].includes(p.type)) && p.recipe)
export const countryFronds = select((p) => p.frond)
export const countryShrubs = select((p) => p.type === 'Shrub' && p.recipe)
export const countryFlowers = select((p) => (p.type === 'Flower' || p.draw) && p.recipe)
export const countryDraw = select((p) => p.draw)
export const countryGrasses = select((p) => p.type === 'Grass' && p.recipe)
export const countryLeaves = select((p) => p.profile)
export const countryCrowns = select((p) => p.crown)
export const countryRegular = countryPlants.filter((p) => !p.natureKind)
export const countryRows = countryRegular.map((p) => [
  p.name,
  p.latin,
  p.type,
  countryPlans[p.country][1] + ' ' + p.country,
  p.habitat,
  p.traits,
])

// Photo sources are kept separate from distribution and measurement evidence.
const photos = {
  'Velvet Mesquite': 'Neltuma_velutina',
  'Alaska Yellow Cedar': 'Callitropsis_nootkatensis',
  'Chinese Quince': 'Pseudocydonia_sinensis',
}
// The farm list includes cultivars and hybrids without a species-level
// category. A broader comparison is not an identification of the cultivar.
const photoCategories = new Map([
  ['Aria danubialis', 'Sorbus_danubialis'],
  ['Pulsatilla pratensis', 'Anemone_pratensis'],
  ['Pinus uncinata', 'Pinus_mugo_subsp._uncinata'],
  ['Cynara scolymus', 'Cynara_cardunculus_Scolymus_Group'],
  ["Helenium 'Sahin’s Early Flowerer'", 'Helenium'],
  ['Morus alba × rubra', 'Morus_alba'],
  ["Chrysanthemum 'Spartan Canary'", 'Chrysanthemum_×_morifolium'],
  ["Consolida 'Frosted Sky'", 'Consolida'],
  ['Scabiosa atropurpurea', 'Sixalix_atropurpurea'],
  ['Hylotelephium × mottramianum', "Hylotelephium_'Herbstfreude'"],
  ['× Sorbopyrus auricularis', '×_Sorbopyrus_irregularis'],
  ['Schedonorus pratensis', 'Lolium_pratense'],
  ['Poterium sanguisorba', 'Sanguisorba_minor'],
  ['Bromopsis erecta', 'Bromus_erectus'],
])
export const countryPhotos = select(({ name, latin, note, source }) => {
  if (source) return [source.startsWith('https://treesa.org/') ? 'Tree SA' : 'Flora of Zimbabwe', source, note]
  if (latin === 'Aria bohemica')
    return ['Pladias', 'https://pladias.cz/en/taxon/pictures/Sorbus%20bohemica', note]
  if (name === 'Fuji Cherry')
    return ['Cardiff Parks', 'https://www.cardiffparks.org.uk/trees/bute/prunus-incisa.php', note]
  if (name === 'Longstalk Holly')
    return ['NC State Extension', 'https://plants.ces.ncsu.edu/plants/ilex-pedunculosa/', note]
  if (ecuadorPhotos[latin]) return [...ecuadorPhotos[latin], note]
  if (madagascarPhotos[latin]) return [...madagascarPhotos[latin], note]
  if (newZealandPhotos[latin]) return [...newZealandPhotos[latin], note]
  if (brazilPhotos[latin]) return [...brazilPhotos[latin], note]
  if (latin === 'Stipa grandis')
    return ['IUCN · Marie Fischborn', 'https://www.flickr.com/photos/iucnweb/9469241399/', note]
  if (photos[name]) return ['Wikipedia', 'https://en.wikipedia.org/wiki/' + photos[name], note]
  return [
    'Wikimedia Commons',
    'https://commons.wikimedia.org/wiki/Category:' + (photoCategories.get(latin) ?? latin.replaceAll(' ', '_')),
    note,
  ]
})
// The Southern Chile palette also includes three earlier catalogue records.
Object.assign(countryPhotos, chilePhotos)
