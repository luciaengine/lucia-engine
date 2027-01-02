// Large rock formations. The base shape, the rock type and the stone are separate
// settings, so an arch can be built of sandstone beds, slate plates or basalt columns.
export const landformShapes = Object.freeze([
  'arch',
  'spire',
  'hoodoo',
  'butte',
  'table',
  'leaning',
  'cliff',
  'alcove',
  'stack',
  'fins',
  'outcrop',
  'crag',
])
export const landformStructures = Object.freeze(['beds', 'slate', 'columns', 'blocks', 'karst'])
// Texture, colours and roughness of each stone.
const stones = {
  'red-sandstone': ['sandstone', '#94604a', '#c79c7a', 0.88],
  'pale-sandstone': ['sandstone', '#b89a72', '#e3cfa6', 0.88],
  'alpine-granite': ['granite', '#77777a', '#c9c7c1', 0.82],
  'rose-granite': ['granite', '#93746a', '#d8bfae', 0.82],
  basalt: ['basalt', '#45484d', '#70737a', 0.84],
  limestone: ['limestone', '#a39c8c', '#d8d1c0', 0.86],
  chalk: ['limestone', '#cfccc2', '#f0ede4', 0.9],
  slate: ['slate', '#50575f', '#8b949a', 0.7],
}
export const landformStones = Object.freeze(Object.keys(stones))
export const stoneKind = (p) => stones[p.stone][0]
/** Colours and roughness that come with a stone. */
export function stoneLook(stone) {
  const [, matrix, mineral, roughness] = stones[stone]
  return { matrix, mineral, roughness }
}
// name, family, habitats, shape, structure, stone, height, width, depth, other settings
// prettier-ignore
const rows = [
  ['Natural Arch','Sedimentary','desert canyon cliffs','arch','beds','red-sandstone',9,1.9,.5,{opening:.72,rubble:.55}],
  ['Sandstone Spire','Sedimentary','desert canyon dry','spire','beds','red-sandstone',11,.38,.34,{rubble:.4,taper:.3}],
  ['Hoodoo','Sedimentary','desert canyon dry','hoodoo','beds','red-sandstone',6,.62,.56,{rubble:.35}],
  ['Sandstone Butte','Sedimentary','desert canyon dry','butte','beds','red-sandstone',8,1.05,.85,{rubble:.5}],
  ['Table Rock','Sedimentary','desert dry scrub','table','beds','pale-sandstone',3,2.9,2.1,{rubble:.45,ledges:.5}],
  ['Leaning Boulder','Sedimentary','desert canyon mountain','leaning','beds','red-sandstone',4.5,1.5,1.1,{rubble:.5,roundness:.35}],
  ['Canyon Wall','Sedimentary','cliffs canyon desert','cliff','beds','red-sandstone',12,1.9,.6,{rubble:.7}],
  ['Canyon Alcove','Sedimentary','cliffs canyon desert','alcove','beds','red-sandstone',10,2.1,1.15,{rubble:.6}],
  ['Basalt Column Cliff','Igneous','volcanic cliffs coastal','cliff','columns','basalt',9,1.9,.6,{rubble:.6,ledges:.7,blockSize:.9}],
  ['Slate Fins','Metamorphic','mountain alpine cliffs','fins','slate','slate',7,1.3,.75,{rubble:.5,ledges:.5,blockSize:.8}],
  ['Slate Crag','Metamorphic','mountain alpine cliffs','crag','slate','slate',8,.34,.3,{rubble:0,ledges:.6,taper:.6,blockSize:.7}],
  ['Granite Outcrop','Igneous','mountain alpine woodland','outcrop','blocks','alpine-granite',5,2.3,1.6,{rubble:.55,roundness:.45,lichen:.2}],
  ['Limestone Sea Stack','Sedimentary','coastal cliffs beach','stack','karst','limestone',13,.56,.5,{rubble:.6,pores:.5,lichen:.15}],
]
const seeds = [70411, 31, 71637, 72250, 72863, 73476, 74089, 74702, 75315, 75928, 12, 77154, 77767]
export const landforms = Object.freeze(rows.map((r) => r[0]))
export const isLandform = (name) => landforms.includes(name)
export const landformLimits = {
  blockSize: [0.4, 2.5],
  ledges: [0, 1],
  taper: [0, 1],
  rubble: [0, 1],
  opening: [0.3, 1],
}
/** Formations may be far taller than a boulder. */
export const landformHeight = [1, 60]
export const landformPresets = Object.freeze(
  Object.fromEntries(
    rows.map(([species, , , formation, structure, stone, height, width, depth, more], i) => [
      species,
      Object.freeze({
        species,
        asset: 'rock',
        seed: seeds[i],
        pattern: 'landform',
        variant: 'natural',
        formation,
        structure,
        stone,
        ...stoneLook(stone),
        height,
        width,
        depth,
        roundness: 0.2,
        fractures: 0.55,
        layers: 0.7,
        pores: 0.3,
        lichen: 0,
        grain: 1,
        relief: 1,
        blockSize: 1,
        ledges: 0.6,
        taper: 0.5,
        rubble: 0.5,
        opening: 0.7,
        ...more,
        detail: 'balanced',
        resolution: 1024,
      }),
    ]),
  ),
)
export function landformRecords(start, modelDates, variants) {
  return rows.map(([name, family, places, formation, structure, , height], i) => {
    const habitats = Object.freeze(places.split(' '))
    const traits = Object.freeze([
      family.toLowerCase(),
      structure === 'columns' ? 'columnar' : structure === 'blocks' ? 'blocky' : 'layered',
    ])
    return Object.freeze({
      id: start + i,
      name,
      createdAt: modelDates[name]?.[0],
      updatedAt: modelDates[name]?.[1],
      kind: 'rock',
      isTree: false,
      type: 'Formation',
      group: 'Landforms',
      botanicalName: family + ' · rock formation',
      family,
      regions: Object.freeze(['global']),
      habitats,
      traits,
      tags: Object.freeze([
        ...new Set(['global', 'rock', 'formation', 'landform', ...habitats, ...traits]),
      ]),
      height,
      variants,
      shape: formation,
      barkType: null,
    })
  })
}
