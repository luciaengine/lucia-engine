import { countryPlants } from '../src/plants/countries/index.js'
import { treeGroups } from '../src/plants/tree-records.js'
import { natureGroups, newGroups } from '../src/nature/catalog.js'
import { produceGroups } from '../src/nature/produce-catalog.js'
import { formations } from '../src/rocks/catalog.js'
import { landforms } from '../src/rocks/landforms/catalog.js'
import { palettes } from '../src/plants/field.js'
import { regions } from '../src/plants/regions.js'
import { studyReference } from '../src/studies/index.js'
import {
  assetCatalog,
  mineralCatalog,
  produceCatalog,
  countryCatalog,
  brazilBiomes,
  madagascarCollections,
  ecuadorCollections,
} from '../src/catalog.js'

// Keep existing gallery URLs usable after the new releases.
const collection = (first, last) =>
  Object.fromEntries(
    assetCatalog
      .slice(first, last)
      .map(({ name, botanicalName, type }) => [name, [botanicalName, type]]),
  )
export const catalog = collection(0)
export const globalCollection = collection(16, 26)
export const latestCollection = collection(26, 36)
export const forestCollection = collection(36, 56)
export const canopyCollection = collection(56, 66)
export const biomeCollection = collection(66, 86)
export const centuryCollection = collection(86, 100)
const byName = (names) => Object.fromEntries(names.map((name) => [name, catalog[name]]))
const minerals = (type) =>
  byName(mineralCatalog.filter((s) => !type || s.type === type).map((s) => s.name))
export const natureCollections = {
  ...natureGroups,
  outback: {
    label: 'Australian outback',
    names: [...natureGroups.outbackTrees.names, ...natureGroups.outbackFlora.names],
  },
  arid: {
    label: 'Cacti and succulents',
    names: [...natureGroups.cacti.names, ...natureGroups.succulents.names],
  },
  jungle: {
    label: 'Bamboo and tropical foliage',
    names: [...natureGroups.bamboos.names, ...natureGroups.tropicals.names],
  },
  forestFloor: {
    label: 'Wood, fungi and forest floor',
    names: ['fungi', 'deadwood', 'litter', 'mosses'].flatMap((k) => natureGroups[k].names),
  },
}
export const newCollections = Object.fromEntries(
  Object.entries(newGroups).map(([key, group]) => [key, byName(group.names)]),
)
const matches = assetCatalog.map(({ name }) => [name, studyReference(name).match])
const matched = (...types) =>
  byName(matches.filter(([, type]) => types.includes(type)).map(([name]) => name))
const regional = (region, habitat) =>
  byName(
    assetCatalog
      .filter((s) => s.regions.includes(region) && (!habitat || s.habitats.includes(habitat)))
      .map((s) => s.name),
  )
// Preserve previous palettes and their planting order. The new groups
// organise each country's additions by landscape for individual reviews.
export const countryPalettes = {}
for (const p of countryPlants) {
  const key =
    p.country +
    '-' +
    p.region
      .normalize('NFD')
      .replaceAll(/\p{M}/gu, '')
      .toLowerCase()
      .replaceAll(/[^a-z0-9]+/g, '-')
  const group = (countryPalettes[key] ??= {
    label: countryCatalog[p.country].label + ' / ' + p.region,
    names: [],
  })
  group.names.push(p.name)
}
export const collections = {
  ...Object.fromEntries(
    Object.entries({ ...brazilBiomes, ...madagascarCollections, ...ecuadorCollections }).map(
      ([key, { plants }]) => [key, byName(plants.map((p) => p.name))],
    ),
  ),
  ...Object.fromEntries(
    Object.entries(countryPalettes).map(([key, group]) => [key, byName(group.names)]),
  ),
  kutch: regional('kutch'),
  'southern-chile': byName([
    'Patagonian Cypress',
    'Coigüe',
    'Winter’s Bark',
    'Ulmo',
    'Chilean Hazelnut',
    'Tepa',
  ]),
  ...Object.fromEntries(
    Object.entries(countryCatalog).flatMap(([key, { plants, native }]) => [
      [key, byName(plants.map((s) => s.name))],
      [key + '-native', byName(native.map((s) => s.name))],
    ]),
  ),
  'colombia-forest': regional('colombia', 'mountain-forest'),
  'colombia-paramo': regional('colombia', 'paramo'),
  studyTaxa: matched('taxon'),
  studyContext: matched('managed', 'size', 'context'),
  studyGaps: matched('none'),
  bushes: collection(935, 975),
  aussieScrub: collection(935, 943),
  hedgeGarden: collection(943, 951),
  woodlandBushes: collection(951, 959),
  dryScrub: collection(959, 967),
  trailing: collection(967, 975),
  specimens: collection(640, 664),
  arboretum: collection(640, 935),
  ...Object.fromEntries(
    Object.entries(treeGroups).map(([key, [, offset, count]]) => [
      key,
      collection(664 + offset, 664 + offset + count),
    ]),
  ),
  expansion: collection(568, 640),
  ...newCollections,
  originals: collection(0, 16),
  firstTrees: collection(0, 101),
  firstShrubs: collection(101, 113),
  firstGrasses: collection(113, 121),
  firstFlowers: collection(121, 131),
  nature: collection(428, 568),
  ...Object.fromEntries(Object.entries(natureCollections).map(([k, { names }]) => [k, byName(names)])),
  ferns: { ...collection(412, 428), ...collection(1488, 1491) },
  featherFerns: collection(412, 416),
  colourFerns: collection(416, 420),
  dividedFerns: collection(420, 424),
  bladeFerns: collection(424, 428),
  crops: byName(assetCatalog.filter((s) => s.kind === 'crop').map((s) => s.name)),
  grains: collection(380, 388),
  pulses: collection(388, 396),
  fruiting: collection(396, 404),
  vegetables: { ...collection(404, 412), ...byName(countryPlants.filter((p) => p.type === 'Crop').map((p) => p.name)) },
  michigan: byName(assetCatalog.filter((s) => s.regions.includes('michigan')).map((s) => s.name)),
  flora: collection(280, 380),
  ...Object.fromEntries(palettes.map(([key], i) => [key, collection(280 + 10 * i, 290 + 10 * i)])),
  regions: collection(230, 280),
  ...Object.fromEntries(regions.map(([key], i) => [key, collection(230 + i * 5, 235 + i * 5)])),
  formations: byName(formations),
  landforms: byName(landforms),
  rocks: { ...collection(210, 230), ...byName(formations), ...byName(landforms) },
  minerals: minerals(),
  quartz: minerals('Quartz'),
  geodes: minerals('Geode'),
  crystals: minerals('Crystal'),
  ores: minerals('Ore'),
  nativeMetals: minerals('Native metal'),
  produce: byName(produceCatalog.map((s) => s.name)),
  ...Object.fromEntries(Object.entries(produceGroups).map(([k, { names }]) => [k, byName(names)])),
  boulders: collection(210, 218),
  stones: collection(218, 224),
  pebbles: collection(224, 230),
  riverbank: Object.fromEntries(
    ['Humboldt Willow', 'Red Sesbania', 'Water Paspalum', 'Conglomerate Boulder'].map((name) => [
      name,
      catalog[name],
    ]),
  ),
  landscapes: collection(186, 210),
  prairieMix: collection(186, 190),
  heathMix: collection(190, 194),
  duneMix: collection(194, 198),
  savannaMix: collection(198, 202),
  montaneMix: collection(202, 206),
  floodplainMix: collection(206, 210),
  understorey: collection(171, 186),
  woodlands: collection(156, 171),
  habitats: collection(131, 156),
  century: centuryCollection,
  biomes: biomeCollection,
  canopy: canopyCollection,
  global: globalCollection,
  latest: latestCollection,
  forest: forestCollection,
}
