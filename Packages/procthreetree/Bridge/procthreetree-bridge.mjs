// Self-contained bridge exposing SamG-Coder/ProcThreeTree (MIT License) to Lucia Engine's
// native runtime (QuickJS-NG / JavaScriptCore) and Node.js tests.
// Built into Assets/Runtime/procthreetree.bundle.js by sync-upstream.py.

import * as T from 'three'
import {
  ThreeJSTreeGen,
  assetCatalog,
  assetKind,
  assetVariants,
  assetTags,
  assetTagGroups,
  countryCatalog,
  brazilBiomes,
  madagascarCollections,
  ecuadorCollections,
  findAssets,
  findSpecies,
  options,
  limits,
  plantLimits,
  presets,
  rules,
  variantRecipe,
  createTreeLODChain,
  createMeshLOD,
  createTreeColliders,
  createTreeRig,
  createHangingPlants,
  createSurface,
  hangingPlants,
  hangingStyles,
  hangingDefaults,
  hangingLimits,
  createGrassTile,
  generateGroundMaps,
  grassPresets,
  groundSettings,
  groundSoils,
  planForest as planForestUpstream,
  forestDefaults,
  shaderGraph,
  shaderStages,
  shaderNodes,
  shaderPresets,
  shaderGLSL,
  generateMaps,
  phenology,
  phenologyId,
  growthDefaults,
  growthLimits,
  epiphyteDefaults,
  epiphyteLimits,
  epiphyteOptions,
  deadStubDefaults,
  deadStubLimits,
  impostorDefaults,
  impostorLimits,
  siteLimits,
  propKinds,
  cardLayouts,
  isCard,
  isRock,
  isLandform,
  landformShapes,
  landformStones,
  landformStructures,
  rockLimits,
  planTreeLODs,
  lodSource,
  getLeafTransforms,
  studyReference,
  compareStudy,
  grow,
} from '../upstream/src/index.js'
import { rockLimit, landformLimits } from '../upstream/src/rocks/catalog.js'
import { produceLimits, produceCuts } from '../upstream/src/nature/produce-catalog.js'
import { barkColourLimits } from '../upstream/src/bark-colours.js'
import { cordLimits } from '../upstream/src/cords.js'
import {
  isPatchMesh,
  isTreeMesh,
  usesBranchCards,
  hasPatchMesh,
  hasPatchCards,
  shrubs,
  floweringShape,
  fruitShape,
} from '../upstream/src/plants/catalog.js'
import { hasBoughs } from '../upstream/src/plants/shrub-shoot.js'
import { resolveSpecies, regionalNames } from '../upstream/src/plants/names.js'
import { regions } from '../upstream/src/plants/regions.js'
import { palettes } from '../upstream/src/plants/field.js'
import { treeGroups } from '../upstream/src/plants/tree-records.js'
import { natureKinds, newGroups, isRigid } from '../upstream/src/nature/catalog.js'
import { isMineral, mineralLooks } from '../upstream/src/rocks/minerals/catalog.js'
import { supportsSurfaceRoots } from '../upstream/src/surface-roots.js'
import { cutEnds } from '../upstream/src/cut-wood.js'
import { supportsAutumn } from '../upstream/src/autumn.js'
import { coarse, crownLight, organShape, designerLimits, designerOptions } from '../upstream/src/designer.js'
import { leafWind } from '../upstream/src/leaf-wind.js'
import { treeFlower } from '../upstream/src/tree-flowers.js'
import { growthParameters } from '../upstream/src/growth.js'
import { impostorSettings } from '../upstream/src/impostor-settings.js'
import { groundControls } from '../upstream/src/ground.js'
import { collections, natureCollections, countryPalettes } from '../upstream/editor/catalog.js'
import { loadEncoder } from '../upstream/editor/tree-prompt/encoder.js'
import { describeTree as describeTreeRecipe } from '../upstream/editor/tree-prompt/recipe.js'
import upstreamPkg from '../upstream/package.json'

const CONDITION_LABELS = {
  old: 'Old growth',
  winter: 'Winter · leafless',
  dead: 'Dead and decaying',
  charred: 'Fire damaged',
  lightning: 'Lightning struck',
  storm: 'Storm damaged',
  snow: 'Snow covered',
  moss: 'Moss covered',
  pollarded: 'Pollarded',
  pruned: 'Pruned',
  uprooted: 'Uprooted',
}

const CARD_OPTIONS = [
  ['flat', 'Flat · 2 tris'],
  ['cross', 'X cross · 4 tris'],
  ['star', 'Star · 6 tris'],
  ['hash', 'Hash # · 8 tris'],
]

const SYSTEM_NAMES = [
  ['depth', 'Depth blend · hemi'],
  ['sphere', 'Full sphere · octa'],
  ['latitude', 'Latitude rows'],
  ['nearest', 'Nearest view'],
  ['ringBlend', '360° ring · blend'],
  ['ring', '360° ring'],
  ['billboard', 'Single billboard'],
  ['none', 'Mesh only'],
]

const titleCase = (tag) =>
  tag === 'usa' ? 'USA' : String(tag).replaceAll('-', ' ').replace(/\b\w/g, (c) => c.toUpperCase())

function parseJson(input, fallback = {}) {
  if (input == null || input === '') return fallback
  if (typeof input === 'string') return JSON.parse(input)
  return input
}

function serializeCatalogEntry(item) {
  return {
    id: item.id,
    name: item.name,
    alias: item.alias || '',
    botanicalName: item.botanicalName || '',
    kind: item.kind,
    type: item.type || '',
    isTree: Boolean(item.isTree),
    isCard: Boolean(isCard(item.name)),
    regions: item.regions || [],
    habitats: item.habitats || [],
    traits: item.traits || [],
    tags: item.tags || [],
    variants: item.variants || [],
  }
}

function buildCollectionsList() {
  const out = []
  const push = (id, label, group, names) => {
    out.push({ id, label, group, count: names.length })
  }
  push('', 'All categories', 'General', assetCatalog.map((a) => a.name))
  for (const [key, [label, , count]] of Object.entries(treeGroups)) {
    out.push({ id: key, label, group: 'Tree collections', count })
  }
  for (const [key, group] of Object.entries(newGroups)) {
    push(key, group.label, 'New collections', group.names || group.plants || [])
  }
  for (const [key, group] of Object.entries(natureCollections)) {
    push(key, group.label, 'Nature collections', group.names || group.plants || [])
  }
  for (const [key, label] of palettes) {
    const entry = collections[key]
    push(key, label, 'Field collections', entry ? Object.keys(entry) : [])
  }
  for (const [key, label] of regions) {
    const entry = collections[key]
    push(key, label, 'Regional palettes', entry ? Object.keys(entry) : [])
  }
  for (const [key, group] of Object.entries(brazilBiomes)) {
    push(key, group.label, 'Brazil biomes', group.names || group.plants || [])
  }
  for (const [key, group] of Object.entries(ecuadorCollections)) {
    push(key, group.label, 'Ecuador', group.names || group.plants || [])
  }
  for (const [key, group] of Object.entries(madagascarCollections)) {
    push(key, group.label, 'Madagascar', group.names || group.plants || [])
  }
  for (const [key, group] of Object.entries(countryPalettes)) {
    push(key, group.label, 'Country additions', group.names || group.plants || [])
  }
  for (const [key, group] of Object.entries(countryCatalog)) {
    push(key, group.label, 'Countries', group.plants || [])
    push(key + '-native', group.label + ' (native)', 'Native range', group.native || [])
  }
  for (const key of ['minerals', 'quartz', 'geodes', 'crystals', 'ores', 'nativeMetals']) {
    const entry = collections[key]
    if (entry) {
      push(key, titleCase(key), 'Minerals & ores', Object.keys(entry))
    }
  }
  for (const key of ['produce', 'fruits', 'vegetableFruits', 'rootsHeads']) {
    const entry = collections[key]
    if (entry) {
      push(key, titleCase(key), 'Fruit & vegetables', Object.keys(entry))
    }
  }
  for (const key of [
    'studyTaxa',
    'studyContext',
    'studyGaps',
    'bushes',
    'ferns',
    'crops',
    'formations',
    'landforms',
    'rocks',
    'boulders',
    'stones',
    'pebbles',
    'flora',
    'regions',
    'landscapes',
    'understorey',
    'woodlands',
    'habitats',
    'firstTrees',
    'originals',
    'firstShrubs',
    'firstGrasses',
    'firstFlowers',
    'century',
    'biomes',
    'canopy',
    'forest',
    'latest',
    'global',
    'michigan',
    'Broadleaf',
    'Conifer',
    'Flowering',
    'Fern',
    'Palm',
  ]) {
    const entry = collections[key]
    if (entry) {
      push(key, titleCase(key), 'Collections', Object.keys(entry))
    }
  }
  return out
}

function getBounds(key, recipe) {
  if (recipe.asset === 'rock') {
    const rl = rockLimit(recipe.species, key)
    if (rl) return rl
  }
  if (produceLimits[key]) return produceLimits[key]
  if (limits[key]) return limits[key]
  if (plantLimits[key]) return plantLimits[key]
  if (designerLimits[key]) return designerLimits[key]
  return [0, 1]
}

function sliderField(key, label, recipe, step = 0.01, unit = '', boundsOverride = null, scale = 1) {
  const bounds = boundsOverride || getBounds(key, recipe)
  const val = Number(recipe[key] ?? 0)
  return {
    type: step >= 1 ? 'int' : 'slider',
    key,
    label,
    value: val * scale,
    min: bounds[0] * scale,
    max: bounds[1] * scale,
    step,
    unit,
    scale,
  }
}

function choiceField(key, label, value, entries) {
  return {
    type: 'choice',
    key,
    label,
    value: String(value ?? ''),
    options: entries.map(([v, text]) => ({ value: String(v), label: String(text) })),
  }
}

function colorField(key, label, value) {
  return {
    type: 'color',
    key,
    label,
    value: String(value || '#808080'),
  }
}

function toggleField(key, label, value) {
  return {
    type: 'toggle',
    key,
    label,
    value: Boolean(value),
  }
}

function getInspectorDescriptor(recipeJson) {
  const raw = parseJson(recipeJson, {})
  const recipe = rules(raw)
  const kind = assetKind[recipe.species] ?? 'tree'
  const card = isCard(recipe.species)
  const rock = kind === 'rock'
  const nature = recipe.asset === 'nature'

  const shapeSections = []
  const materialSections = []
  const lodSections = []
  const windSections = []

  // Shape tab: Variant / Growth form
  const variantFields = []
  if (kind !== 'tree') {
    variantFields.push(
      choiceField(
        'variant',
        rock ? 'Finish' : nature ? 'Form' : 'Growth variant',
        recipe.variant,
        (assetVariants[kind] || ['default']).map((v) => [v, CONDITION_LABELS[v] ?? titleCase(v)]),
      ),
    )
    if (card) {
      variantFields.push(choiceField('planes', 'Card layout', recipe.planes, CARD_OPTIONS))
    }
  } else {
    variantFields.push(
      choiceField(
        'habit',
        'Growth form',
        recipe.habit,
        (options.habit || ['natural']).map((v) => [v, CONDITION_LABELS[v] ?? titleCase(v)]),
      ),
    )
  }
  shapeSections.push({ id: 'variant', title: 'Form', open: true, fields: variantFields })

  // Mesh & textures
  const meshFields = [
    choiceField('detail', 'Mesh detail', recipe.detail, [
      ['balanced', hasPatchMesh(recipe.species) ? 'Balanced · cards' : 'Balanced'],
      ['closeup', hasPatchMesh(recipe.species) || kind === 'tree' ? 'Close-up · 3D' : 'Close-up'],
    ]),
    choiceField(
      'resolution',
      'Texture size',
      recipe.resolution,
      (options.resolution || [128, 256, 512, 1024, 2048, 4096]).map((v) => [v, `${v} × ${v}`]),
    ),
  ]
  if (!nature && !recipe.planes) {
    meshFields.push(sliderField('curveRes', 'Along curve', recipe, 0.05, '×'))
    meshFields.push(sliderField('ringRes', 'Ring profile', recipe, 0.05, '×'))
  }
  shapeSections.push({ id: 'mesh', title: 'Mesh & textures', open: false, fields: meshFields })

  if (nature) {
    const fields = [
      sliderField('height', 'Height', recipe, 0.01, 'm'),
      sliderField('spread', 'Spread', recipe, 0.01, '×'),
      sliderField('lean', 'Lean', recipe, 0.01, ''),
      sliderField('variation', 'Color variation', recipe, 0.01, ''),
    ]
    if (kind === 'produce') {
      if (recipe.produceCut !== undefined) {
        fields.push(
          choiceField(
            'produceCut',
            'Cut open',
            recipe.produceCut,
            produceCuts.map((c) => [c, c === 'half' ? 'Half, end to end' : c === 'across' ? 'Half, across' : titleCase(c)]),
          ),
        )
        if (recipe.produceCut !== 'whole') {
          fields.push(sliderField('cutAt', 'Cut position', recipe, 0.01, ''))
          fields.push(sliderField('cutSize', 'Cut size', recipe, 0.01, ''))
        }
      }
      for (const [k, label, step] of [
        ['length', 'Length', 0.01],
        ['girth', 'Thickness', 0.01],
        ['taper', 'Taper', 0.01],
        ['shoulder', 'Shoulders', 0.01],
        ['bow', 'Bend', 0.01],
        ['bumps', 'Unevenness', 0.01],
        ['stem', 'Stalk length', 0.01],
        ['hairs', 'Hair', 0.01],
        ['tail', 'Root tail', 0.01],
      ]) {
        if (recipe[k] !== undefined) fields.push(sliderField(k, label, recipe, step, '', produceLimits[k]))
      }
    }
    if (recipe.stemCount) {
      fields.push(sliderField('stemCount', 'Stems', recipe, 1, ''))
      fields.push(sliderField('stemThickness', 'Stem diameter', recipe, 0.002, 'm'))
      fields.push(sliderField('branchCount', 'Branches per stem', recipe, 1, ''))
      fields.push(sliderField('subBranches', 'Sub-branches', recipe, 1, ''))
      fields.push(sliderField('bladeScale', 'Leaf scale', recipe, 0.01, ''))
    }
    shapeSections.push({ id: 'dimensions', title: 'Dimensions and form', open: true, fields })
  } else if (rock) {
    shapeSections.push({
      id: 'dimensions',
      title: 'Dimensions',
      open: true,
      fields: [
        sliderField('height', 'Height', recipe, isLandform(recipe.species) ? 0.1 : 0.001, 'm'),
        sliderField('width', 'Width / height', recipe, 0.01, ''),
        sliderField('depth', 'Depth / height', recipe, 0.01, ''),
      ],
    })
    if (isLandform(recipe.species)) {
      shapeSections.push({
        id: 'formation',
        title: 'Formation',
        open: true,
        fields: [
          choiceField('formation', 'Base shape', recipe.formation, landformShapes.map((s) => [s, titleCase(s)])),
          choiceField('structure', 'Rock type', recipe.structure, landformStructures.map((s) => [s, titleCase(s)])),
          choiceField('stone', 'Stone', recipe.stone, landformStones.map((s) => [s, titleCase(s)])),
          sliderField('blockSize', 'Block size', recipe, 0.05, ''),
          sliderField('ledges', 'Ledges', recipe, 0.01, ''),
          sliderField('taper', 'Taper', recipe, 0.01, ''),
          sliderField('rubble', 'Rubble', recipe, 0.01, ''),
          sliderField('opening', 'Arch opening', recipe, 0.01, ''),
        ],
      })
    }
    const mineral = isMineral(recipe.species)
    const mineralLayout = mineral ? mineralLooks[recipe.species]?.layout : ''
    if (mineral && !['solid', 'nodule', 'twin'].includes(mineralLayout)) {
      shapeSections.push({
        id: 'crystals',
        title: 'Crystals',
        open: true,
        fields: [
          sliderField('crystalSize', 'Crystal size', recipe, 0.01, ''),
          sliderField('crystalCount', 'Crystal count', recipe, 0.01, ''),
        ],
      })
    }
    const hideErosion =
      mineral &&
      (['mass', 'rosette', 'nodule', 'geode', 'hopper'].includes(mineralLayout) ||
        recipe.pattern === 'nugget')
    if (!hideErosion) {
      shapeSections.push({
        id: 'erosion',
        title: 'Erosion',
        open: true,
        fields: [
          sliderField('roundness', 'Roundness', recipe, 0.01, ''),
          sliderField('fractures', 'Fractures', recipe, 0.01, ''),
          sliderField('layers', 'Layering', recipe, 0.01, ''),
          sliderField('pores', 'Porosity', recipe, 0.01, ''),
        ],
      })
    }
  } else if (card) {
    const fields = []
    if (hasPatchCards(recipe.species) && isPatchMesh(recipe)) {
      fields.push(
        choiceField(
          'patchCards',
          kind === 'fern' ? 'Frond cards' : 'Flower cards',
          recipe.patchCards || 'off',
          [
            ['off', 'Off'],
            ['on', 'On'],
          ],
        ),
      )
    }
    if (kind === 'fern') {
      fields.push(sliderField('unfurl', 'Unfurl', recipe, 0.01, ''))
      fields.push(sliderField('frondArch', 'Frond arch', recipe, 0.01, ''))
      fields.push(sliderField('frondWidth', 'Frond width', recipe, 0.01, ''))
    }
    fields.push(sliderField('height', 'Height', recipe, 0.01, 'm'))
    fields.push(sliderField('spread', 'Spread', recipe, 0.01, ''))
    fields.push(sliderField('lean', 'Lean', recipe, 0.01, ''))
    fields.push(sliderField('density', 'Density', recipe, 0.01, '', [0.15, 1.8]))
    fields.push(sliderField('variation', 'Variation', recipe, 0.01, ''))
    shapeSections.push({
      id: 'patch',
      title:
        kind === 'grass'
          ? 'Grass clump'
          : kind === 'crop'
            ? 'Crop'
            : kind === 'fern'
              ? 'Fern crown'
              : 'Flower patch',
      open: true,
      fields,
    })
  } else {
    // Trunk / Stems
    const trunkFields = [
      sliderField('height', 'Height', recipe, kind === 'shrub' ? 0.05 : 0.1, 'm'),
      choiceField('heightMode', 'Height mode', recipe.heightMode || 'natural', [
        ['natural', 'Natural growth'],
        ['legacy', 'Legacy scaling'],
      ]),
      sliderField('radius', 'Base radius', recipe, kind === 'shrub' ? 0.002 : 0.01, 'm'),
      sliderField('bend', 'Bend', recipe, 0.01, ''),
      sliderField('lean', 'Lean', recipe, 0.01, ''),
      sliderField('trunkNoise', 'Trunk noise', recipe, 0.01, ''),
      sliderField('trunkNoiseScale', 'Noise scale', recipe, 0.1, ''),
      sliderField('trunkSmooth', 'Path smooth', recipe, 0.01, ''),
    ]
    if (recipe.vigour != null) {
      trunkFields.push(sliderField('vigour', 'Rootstock vigor', recipe, 0.01, '×'))
      trunkFields.push(sliderField('heightCap', 'Height cap', recipe, 0.05, 'm'))
      trunkFields.push(sliderField('widthCap', 'Width cap', recipe, 0.05, 'm'))
      trunkFields.push(sliderField('depthCap', 'Depth cap', recipe, 0.05, 'm'))
    }
    shapeSections.push({
      id: 'trunk',
      title: kind === 'shrub' ? 'Stems' : 'Trunk',
      open: true,
      fields: trunkFields,
    })

    // Roots
    const rootFields = [sliderField('flare', 'Root flare', recipe, 0.01, '')]
    if (!recipe.rootSite && kind === 'tree' && supportsSurfaceRoots(recipe.species, recipe.habit)) {
      const baseRoots = recipe.baseRoots || 'on'
      rootFields.push(
        choiceField('baseRoots', 'Roots above ground', baseRoots, [
          ['on', 'On'],
          ['off', 'Off'],
        ]),
      )
      if (baseRoots !== 'off') {
        rootFields.push(sliderField('surfaceRoots', 'Surface roots', recipe, 0.01, ''))
      }
    }
    shapeSections.push({ id: 'roots', title: 'Roots', open: false, fields: rootFields })

    // Branches
    shapeSections.push({
      id: 'branches',
      title: 'Branches',
      open: false,
      fields: [
        sliderField('branches', 'Branches', recipe, 1, ''),
        sliderField('forks', 'Forks per branch', recipe, 1, ''),
        sliderField('start', 'Crown start', recipe, 0.01, ''),
        sliderField('spread', 'Spread', recipe, 0.01, ''),
        sliderField('lift', 'Upward growth', recipe, 0.01, ''),
        sliderField('twist', 'Twist', recipe, 0.01, ''),
        sliderField('irregularity', 'Irregularity', recipe, 0.01, ''),
        sliderField('tipRadius', 'Tip radius', recipe, 0.002, 'm'),
      ],
    })

    // Foliage
    const foliageFields = [
      sliderField('density', 'Density', recipe, 0.01, ''),
      sliderField('leafSize', 'Leaf scale', recipe, 0.01, ''),
      sliderField('droop', 'Droop', recipe, 0.01, ''),
    ]
    if (!recipe.asset && !recipe.planes) {
      foliageFields.push(
        sliderField(
          'leafRounding',
          'Rounded shading',
          { leafRounding: recipe.leafRounding ?? crownLight.leafRounding[2] },
          0.01,
          '',
          crownLight.leafRounding.slice(0, 2),
        ),
      )
      foliageFields.push(
        sliderField(
          'crownShade',
          'Inner shade',
          { crownShade: recipe.crownShade ?? crownLight.crownShade[2] },
          0.01,
          '',
          crownLight.crownShade.slice(0, 2),
        ),
      )
    }
    if (recipe.leafOpacity != null) {
      foliageFields.push(sliderField('leafOpacity', 'Leaf opacity', recipe, 0.01, ''))
    }
    if (usesBranchCards(recipe)) {
      const hasSplits = Object.hasOwn(recipe, 'cardSplits')
      const cardOpts = [
        ['off', 'Off'],
        ['single', 'Single'],
        ...(hasSplits ? [['crossed', 'Crossed']] : []),
      ]
      foliageFields.push(choiceField('branchCards', 'Branch cards', recipe.branchCards || 'single', cardOpts))
      if (recipe.branchCards !== 'off') {
        if (hasBoughs(recipe.species)) {
          foliageFields.push(
            choiceField('cardSpan', 'Each card holds', recipe.cardSpan || 'shoot', [
              ['shoot', 'One shoot'],
              ['branch', 'A whole branch'],
            ]),
          )
        }
        if (hasSplits) {
          foliageFields.push(sliderField('cardLeaves', 'Leaves per card', recipe, 1, ''))
          foliageFields.push(sliderField('cardFan', 'Fan width', recipe, 0.01, ''))
          foliageFields.push(sliderField('cardSplits', 'Branch splits', recipe, 1, ''))
        }
        foliageFields.push(sliderField('cardThickness', 'Stem thickness', recipe, 0.01, ''))
        foliageFields.push(sliderField('cardRelief', 'Normal strength', recipe, 0.01, ''))
        if (hasSplits) {
          foliageFields.push(sliderField('cardAlignment', 'Tip alignment', recipe, 0.01, ''))
          foliageFields.push(sliderField('cardVariation', 'Scale variation', recipe, 0.01, ''))
          foliageFields.push(sliderField('cardDistribution', 'Tip clustering', recipe, 0.01, ''))
          foliageFields.push(sliderField('cardDroop', 'Card droop', recipe, 0.01, ''))
        }
      }
    }
    shapeSections.push({ id: 'foliage', title: 'Foliage', open: false, fields: foliageFields })

    // Growth / Dead Stubs / Epiphytes sub-sections for trees
    if (kind === 'tree') {
      const growthOn = Boolean(recipe.growth)
      const g = recipe.growth || growthDefaults
      shapeSections.push({
        id: 'growth',
        title: 'Tree growth',
        open: growthOn,
        fields: [
          toggleField('growth._enabled', 'Enable growth simulation', growthOn),
          sliderField('growth.age', 'Age', { 'growth.age': g.age }, 1, 'yr', growthLimits.age),
          sliderField('growth.sunlight', 'Sunlight', { 'growth.sunlight': g.sunlight }, 1, '%', growthLimits.sunlight),
          sliderField('growth.water', 'Water', { 'growth.water': g.water }, 1, '', growthLimits.water),
        ],
      })
      const stubOn = Boolean(recipe.deadStubs)
      const s = typeof recipe.deadStubs === 'object' ? recipe.deadStubs : deadStubDefaults
      shapeSections.push({
        id: 'deadStubs',
        title: 'Dead stubs',
        open: stubOn,
        fields: [
          toggleField('deadStubs._enabled', 'Enable dead stubs', stubOn),
          sliderField('deadStubs.count', 'Count', { 'deadStubs.count': s.count }, 1, '', deadStubLimits.count),
          sliderField('deadStubs.length', 'Length', { 'deadStubs.length': s.length }, 0.05, '', deadStubLimits.length),
        ],
      })
      const epiOn = Boolean(recipe.epiphytes)
      const e = recipe.epiphytes || epiphyteDefaults
      shapeSections.push({
        id: 'epiphytes',
        title: 'Epiphytes',
        open: epiOn,
        fields: [
          toggleField('epiphytes._enabled', 'Enable epiphytes', epiOn),
          choiceField(
            'epiphytes.species',
            'Species',
            e.species,
            (epiphyteOptions.species || ['Mixed']).map((v) => [v, v]),
          ),
          sliderField('epiphytes.amount', 'Amount', { 'epiphytes.amount': e.amount }, 0.05, '', epiphyteLimits.amount),
        ],
      })
      const cordsOn = Boolean(recipe.cords)
      const c = recipe.cords || { depth: 0.6, twist: 1, count: 5 }
      shapeSections.push({
        id: 'cords',
        title: 'Twisted wood cords',
        open: cordsOn,
        fields: [
          toggleField('cords._enabled', 'Enable twisted cords', cordsOn),
          sliderField('cords.depth', 'Depth', { 'cords.depth': c.depth }, 0.02, '', cordLimits.depth),
          sliderField('cords.twist', 'Twist', { 'cords.twist': c.twist }, 0.05, '', cordLimits.twist),
          sliderField('cords.count', 'Count', { 'cords.count': c.count }, 1, '', cordLimits.count),
        ],
      })
    }
  }

  // Material tab
  if (nature) {
    const surfaceFields = [
      colorField('leaf', 'Base color', recipe.leaf),
      colorField('tips', 'Accent color', recipe.tips),
      sliderField('roughness', 'Roughness', recipe, 0.01, ''),
      sliderField('veins', 'Surface relief', recipe, 0.01, ''),
      sliderField('variation', 'Color variation', recipe, 0.01, ''),
    ]
    if (kind === 'cactus') {
      surfaceFields.push(sliderField('weathering', 'Weathering', recipe, 0.01, '', [0, 1]))
      surfaceFields.push(
        choiceField('spines', 'Spines', recipe.spines || 'mesh', [
          ['mesh', '3D spines'],
          ['texture', 'Painted spines'],
        ]),
      )
    }
    if (kind === 'produce') {
      surfaceFields.push(sliderField('ageing', 'Ageing', recipe, 0.01, '', produceLimits.ageing))
      surfaceFields.push(sliderField('dirt', 'Dirt', recipe, 0.01, '', produceLimits.dirt))
    }
    materialSections.push({
      id: 'surface',
      title: 'Surface',
      open: true,
      fields: surfaceFields,
    })
  } else if (rock) {
    const mineral = isMineral(recipe.species)
    const stoneFields = [
      colorField('matrix', 'Base color', recipe.matrix),
      colorField('mineral', 'Mineral color', recipe.mineral),
    ]
    if (mineral) {
      stoneFields.push(colorField('accent', 'Accent color', recipe.accent))
      stoneFields.push(sliderField('clarity', 'Clarity', recipe, 0.01, ''))
      stoneFields.push(sliderField('metal', 'Metallic', recipe, 0.01, ''))
    }
    stoneFields.push(sliderField('grain', 'Grain frequency', recipe, 0.05, ''))
    stoneFields.push(sliderField('relief', 'Surface relief', recipe, 0.01, ''))
    stoneFields.push(sliderField('roughness', 'Roughness', recipe, 0.01, ''))
    if (!mineral) {
      stoneFields.push(sliderField('lichen', 'Lichen', recipe, 0.01, ''))
    }
    materialSections.push({
      id: 'stone',
      title: 'Stone surface',
      open: true,
      fields: stoneFields,
    })
  } else if (card) {
    materialSections.push({
      id: 'cutout',
      title: 'Cutout surface',
      open: true,
      fields: [
        colorField('leaf', kind === 'grass' ? 'Blade color' : 'Leaf color', recipe.leaf),
        colorField('tips', kind === 'grass' ? 'Seed heads' : 'Accent color', recipe.tips),
        sliderField('roughness', 'Roughness', recipe, 0.01, ''),
        sliderField('variation', 'Variation', recipe, 0.01, ''),
      ],
    })
  } else {
    materialSections.push({
      id: 'bark',
      title: 'Bark',
      open: true,
      fields: [
        choiceField(
          'barkType',
          'Bark pattern',
          recipe.barkType,
          (options.barkType || ['furrowed']).map((v) => [v, titleCase(v)]),
        ),
        colorField('bark', 'Bark color', recipe.bark),
        sliderField('ridges', 'Relief depth', recipe, 0.01, ''),
        sliderField('barkScale', 'Pattern scale', recipe, 0.05, ''),
        sliderField('weathering', 'Weathering', recipe, 0.01, ''),
        sliderField('scars', 'Scars', recipe, 0.01, ''),
        sliderField('lichen', 'Lichen', recipe, 0.01, ''),
        sliderField('roughness', 'Roughness', recipe, 0.01, ''),
      ],
    })
    const bcOn = Boolean(recipe.barkColours)
    const bc = recipe.barkColours || { footHeight: 0.18, patches: 0.35, patchSize: 1, patchLength: 2.4 }
    materialSections.push({
      id: 'barkColours',
      title: 'Bark variation',
      open: bcOn,
      fields: [
        toggleField('barkColours._enabled', 'Enable bark variation', bcOn),
        sliderField('barkColours.footHeight', 'Foot height', { 'barkColours.footHeight': bc.footHeight }, 0.01, '', barkColourLimits.footHeight),
        sliderField('barkColours.patches', 'Shed patches', { 'barkColours.patches': bc.patches }, 0.01, '', barkColourLimits.patches),
        sliderField('barkColours.patchSize', 'Patch size', { 'barkColours.patchSize': bc.patchSize }, 0.05, '', barkColourLimits.patchSize),
        sliderField('barkColours.patchLength', 'Patch length', { 'barkColours.patchLength': bc.patchLength }, 0.1, '', barkColourLimits.patchLength),
      ],
    })
    const foliageMat = [
      choiceField(
        'shape',
        'Leaf shape',
        recipe.shape,
        (options.shape || ['oak']).map((v) => [v, titleCase(v)]),
      ),
      colorField('leaf', 'Leaf color', recipe.leaf),
      colorField('tips', 'Tip color', recipe.tips),
      sliderField('veins', 'Veins', recipe, 0.01, ''),
      sliderField('spots', 'Spots', recipe, 0.01, ''),
      sliderField('variation', 'Color variation', recipe, 0.01, ''),
    ]
    if (supportsAutumn(recipe.species)) {
      foliageMat.push(sliderField('autumn', 'Autumn tint', recipe, 0.01, '', [0, 1]))
    }
    materialSections.push({ id: 'leafMat', title: 'Foliage material', open: true, fields: foliageMat })
  }

  // LOD tab
  lodSections.push({
    id: 'lods',
    title: 'Level of detail',
    open: true,
    fields: [
      choiceField('detail', 'Base mesh detail', recipe.detail, [
        ['balanced', 'Balanced'],
        ['closeup', 'Close-up'],
      ]),
      choiceField('resolution', 'Texture resolution', recipe.resolution, (options.resolution || [128, 256, 512, 1024, 2048, 4096]).map((v) => [v, `${v} × ${v}`])),
      choiceField('_lodFoliage', 'Distant foliage', 'leaves', [
        ['leaves', 'Single leaves'],
        ['clusters', 'Leaf clusters'],
      ]),
    ],
  })
  lodSections.push({
    id: 'impostor',
    title: 'Impostor preset',
    open: false,
    fields: [
      choiceField('_impostorSystem', 'System', impostorDefaults.system, SYSTEM_NAMES),
      {
        type: 'info',
        key: '_impostorHint',
        label: 'Impostor grid',
        value: `${impostorDefaults.grid} × ${impostorDefaults.grid} · ${impostorDefaults.tile} px`,
      },
    ],
  })

  // Wind & Scene tab (host component wind fields are merged in C++ as well)
  windSections.push({
    id: 'windInfo',
    title: 'Asset summary',
    open: true,
    fields: [
      { type: 'info', key: '_species', label: 'Species', value: recipe.species },
      { type: 'info', key: '_kind', label: 'Asset type', value: titleCase(kind) },
      { type: 'info', key: '_seed', label: 'Seed', value: String(recipe.seed) },
      {
        type: 'info',
        key: '_rigid',
        label: 'Motion',
        value: isRigid(recipe) ? 'Rigid (no wind sway)' : 'Wind-enabled',
      },
    ],
  })

  const item = assetCatalog.find((a) => a.name === recipe.species)
  return {
    species: recipe.species,
    botanicalName: item?.botanicalName || '',
    kind,
    seed: recipe.seed,
    isCard: card,
    isRock: rock,
    isNature: nature,
    isRigid: Boolean(isRigid(recipe)),
    hasPhenology: Boolean(phenologyId(recipe.species)),
    hasCutWood: Boolean(cutEnds(recipe)),
    hasShaderGraph: Boolean(recipe.shader),
    recipe,
    tabs: [
      { id: 'shape', label: 'Shape', sections: shapeSections },
      { id: 'material', label: 'Material', sections: materialSections },
      { id: 'lods', label: 'LODs', sections: lodSections },
      { id: 'wind', label: 'Wind', sections: windSections },
    ],
  }
}

function extractGeometry(geo, isFoliage) {
  if (!geo || !geo.attributes || !geo.attributes.position) {
    return {
      vertexCount: 0,
      indexCount: 0,
      positions: new Float32Array(0),
      normals: new Float32Array(0),
      uvs: new Float32Array(0),
      uv1: new Float32Array(0),
      colors: new Float32Array(0),
      indices: new Uint32Array(0),
      wind: new Float32Array(0),
      extraParams: new Float32Array(0),
    }
  }
  const posAttr = geo.attributes.position
  const count = posAttr.count
  const positions = new Float32Array(posAttr.array)
  const normals = geo.attributes.normal
    ? new Float32Array(geo.attributes.normal.array)
    : new Float32Array(count * 3)
  if (!geo.attributes.normal) {
    geo.computeVertexNormals()
    normals.set(geo.attributes.normal.array)
  }
  const uv = geo.attributes.uv
  const uvs = uv && !uv.normalized ? new Float32Array(uv.array) : new Float32Array(count * 2)
  // Hanging plants store atlas coordinates as normalized unsigned shorts.
  if (uv?.normalized) {
    for (let i = 0; i < count; i++) {
      uvs[i * 2] = uv.getX(i)
      uvs[i * 2 + 1] = uv.getY(i)
    }
  }

  // Pack UV1 and extraParams so native GLSL shaders match upstream attributes cleanly:
  // Wood: uv1 = joint.xy, extraParams = (joint.z, youngSkin, rootPin, 0)
  // Foliage: uv1 = _wind.xy, extraParams = (_wind.z, _wind.w, hangFreeLen, hangPhase)
  const uv1 = new Float32Array(count * 2)
  const extraParams = new Float32Array(count * 4)
  if (isFoliage) {
    const w = geo.attributes.wind || geo.attributes._wind
    const h = geo.attributes._hang
    if (w) {
      for (let i = 0; i < count; i++) {
        uv1[i * 2] = w.getX(i)
        uv1[i * 2 + 1] = w.getY(i)
        extraParams[i * 4] = w.getZ(i)
        extraParams[i * 4 + 1] = w.getW(i)
      }
    }
    if (h) {
      for (let i = 0; i < count; i++) {
        extraParams[i * 4 + 2] = h.getX(i)
        extraParams[i * 4 + 3] = h.getY(i)
      }
    }
  } else {
    const joint = geo.attributes.joint
    const young = geo.attributes.youngSkin
    const pin = geo.attributes.rootPin
    if (joint) {
      for (let i = 0; i < count; i++) {
        uv1[i * 2] = joint.getX(i)
        uv1[i * 2 + 1] = joint.getY(i)
        extraParams[i * 4] = joint.getZ(i)
      }
    }
    if (young) {
      for (let i = 0; i < count; i++) {
        extraParams[i * 4 + 1] = young.getX(i)
      }
    }
    if (pin) {
      for (let i = 0; i < count; i++) {
        extraParams[i * 4 + 2] = pin.getX(i)
      }
    }
  }

  let colors = new Float32Array(0)
  const colAttr = geo.attributes.color
  if (colAttr) {
    colors = new Float32Array(count * 4)
    const itemSize = colAttr.itemSize
    for (let i = 0; i < count; i++) {
      colors[i * 4] = colAttr.getX(i)
      colors[i * 4 + 1] = itemSize > 1 ? colAttr.getY(i) : colAttr.getX(i)
      colors[i * 4 + 2] = itemSize > 2 ? colAttr.getZ(i) : colAttr.getX(i)
      colors[i * 4 + 3] = itemSize > 3 ? colAttr.getW(i) : 1.0
    }
  }

  let indices
  if (geo.index) {
    indices = new Uint32Array(geo.index.array)
  } else {
    indices = new Uint32Array(count)
    for (let i = 0; i < count; i++) indices[i] = i
  }

  return {
    vertexCount: count,
    indexCount: indices.length,
    positions,
    normals,
    uvs,
    uv1,
    colors,
    indices,
    extraParams,
  }
}

function extractTexture(tex, srgb) {
  if (!tex || !tex.image) return null
  const mips = []
  if (Array.isArray(tex.mipmaps) && tex.mipmaps.length > 0) {
    for (const mip of tex.mipmaps) {
      const bytes =
        mip.data instanceof Uint8Array
          ? mip.data
          : new Uint8Array(mip.data.buffer, mip.data.byteOffset, mip.data.byteLength)
      mips.push({ width: mip.width, height: mip.height, data: bytes })
    }
  } else {
    const d = tex.image.data
    const bytes = d instanceof Uint8Array ? d : new Uint8Array(d.buffer, d.byteOffset, d.byteLength)
    mips.push({ width: tex.image.width, height: tex.image.height, data: bytes })
  }
  return {
    name: tex.name || '',
    width: tex.image.width,
    height: tex.image.height,
    srgb: Boolean(srgb),
    repeat: tex.wrapS === T.RepeatWrapping,
    mips,
  }
}

function extractMaps(maps) {
  if (!maps) return null
  return {
    albedo: extractTexture(maps.albedo, true),
    normal: extractTexture(maps.normal, false),
    orm: extractTexture(maps.orm, false),
  }
}

function buildGeneratedAsset(recipeJson, optionsJson) {
  const input = parseJson(recipeJson, {})
  const opts = parseJson(optionsJson, {})
  const wantLODs = Boolean(opts.generateLODs)
  const wantColliders = opts.generateColliders !== false
  const wantMaps = opts.generateMaps !== false

  const tree = new ThreeJSTreeGen(input)
  const p = tree.parameters
  const kind = assetKind[p.species] ?? 'tree'
  const woodMesh = tree.children[0]
  const foliageMesh = tree.children[1]

  const wood = extractGeometry(woodMesh?.geometry, false)
  const foliage = extractGeometry(foliageMesh?.geometry, true)

  const box = tree.bounds || new T.Box3().setFromObject(tree)
  const bounds = {
    min: [box.min.x, box.min.y, box.min.z],
    max: [box.max.x, box.max.y, box.max.z],
  }

  let barkMaps = null
  let leafMaps = null
  let cutMaps = null
  if (wantMaps) {
    barkMaps = extractMaps(generateMaps(tree.recipe, p.asset === 'rock' ? 'stone' : 'bark'))
    leafMaps = extractMaps(generateMaps(tree.recipe, 'leaf'))
    const cut = generateMaps(tree.recipe, 'cut')
    if (cut) cutMaps = extractMaps(cut)
  }

  const lods = []
  let lodPlan = null
  if (wantLODs && (!isRock(p.species) || isLandform(p.species))) {
    try {
      const rawProfile = opts.lodProfile || 'full'
      const validProfile = rawProfile === 'game' || rawProfile === 'mobile' ? rawProfile : 'full'
      const lodOpts = {
        profile: validProfile,
        count: opts.lodCount ?? 3,
        system: 'none',
        foliage: opts.lodFoliage || 'leaves',
      }
      if (Array.isArray(opts.lodDetails) && opts.lodDetails.length > 0) {
        lodOpts.details = opts.lodDetails
      }
      const plan = planTreeLODs(tree, lodOpts)
      lodPlan = plan
      const base = lodSource(tree, plan)
      if (wantMaps && base !== tree && base.maps?.leaf) {
        leafMaps = extractMaps(base.maps.leaf)
      }
      for (const level of plan.levels) {
        if (level.level === 0) continue
        if (level.impostor) continue
        const child = createMeshLOD(base, level.factor)
        const lw = extractGeometry(child.children?.[0]?.geometry, false)
        const lf = extractGeometry(child.children?.[1]?.geometry, true)
        lods.push({
          level: level.level,
          factor: level.factor,
          clusters: Boolean(level.clusters),
          wood: lw,
          foliage: lf,
        })
      }
    } catch {
      // Some specialty nature/card models skip multi-level LOD chains.
    }
  }

  let colliders = []
  if (wantColliders) {
    try {
      const col = createTreeColliders(tree, opts.colliderMode || 'trunk')
      if (col && Array.isArray(col.capsules)) {
        colliders = col.capsules
      }
    } catch {
      colliders = []
    }
  }

  const under = new T.Color(p.underside ?? '#ffffff')
  const mineral = isMineral(p.species)
  const mLook = mineral ? mineralLooks[p.species] : null
  const mWhole = mLook ? (mLook.layout === 'solid' || mLook.layout === 'botryoid') : false
  const mRounded = mLook ? (mLook.layout === 'balls' || mLook.layout === 'nodule' || mLook.form === 'puff') : false
  const PETAL_SHAPES = new Set([
    'bloom', 'flame', 'magnolia', 'floss', 'redbud', 'raceme', 'brush', 'silk',
    'wattle', 'firebush', 'rhododendron', 'apple', 'citrus',
  ])
  const hasPetalTiles = p.organ !== 'none' && (
    PETAL_SHAPES.has(p.shape) ||
    Boolean(p.organ && p.organ !== 'native') ||
    Boolean(treeFlower(p))
  )
  const materialParams = {
    leafTransmission: p.transmission ?? (p.species === 'Bloodroot' && p.detail === 'closeup' ? 0 : 1),
    undersideMix: p.shader?.output?.unlit ? 0 : (p.undersideMix ?? 0),
    underColour: [under.r, under.g, under.b],
    petalUvMode: hasPetalTiles ? (p.detail === 'closeup' ? 2.0 : 1.0) : 0.0,
    barkDepth: p.asset ? 0.0 : (coarse.has(p.barkType) ? 0.022 : 0.011) * (p.ridges ?? 1),
    alphaCutoff: 0.43,
    leafOpacity: p.leafOpacity != null ? p.leafOpacity : 1.0,
    bothFaces: Boolean(
      (p.shape === 'needle' || p.shape === 'pine' || p.shape === 'scale' ||
        Boolean(foliageMesh?.geometry?.userData?.coniferShoots) ||
        (usesBranchCards(p) && kind === 'shrub')) &&
      !p.leafRounding
    ),
    isRock: p.asset === 'rock',
    isLandform: isLandform(p.species),
    isProduce: kind === 'produce',
    isNature: p.asset === 'nature',
    isRigid: Boolean(isRigid(p)),
    isCard: Boolean(isCard(p.species)),
    isMineral: mineral,
    mineralClarity: mineral ? (p.clarity ?? 0) : 0,
    mineralPages: mineral ? (mWhole ? 0 : 1) : 0,
    mineralFacets: mineral ? (mWhole || mRounded ? 0 : 1) : 0,
    disableLeafFlutter: Boolean(isCard(p.species) && p.planes),
    hasVertexColorsWood: wood.colors.length > 0,
    hasVertexColorsFoliage: foliage.colors.length > 0,
    hasCutWood: cutMaps != null,
    height: p.height ?? 10,
    unlit: Boolean(p.shader?.output?.unlit),
  }

  return {
    species: p.species,
    kind,
    recipe: tree.recipe,
    wood,
    foliage,
    bounds,
    barkMaps,
    leafMaps,
    cutMaps,
    lods,
    colliders,
    materialParams,
    lodPlan,
    stats: {
      leaves: tree.stats?.leaves ?? 0,
      woodVertices: wood.vertexCount,
      woodTriangles: Math.floor(wood.indexCount / 3),
      foliageVertices: foliage.vertexCount,
      foliageTriangles: Math.floor(foliage.indexCount / 3),
      totalTriangles: Math.floor((wood.indexCount + foliage.indexCount) / 3),
      lodCount: lods.length,
    },
  }
}

function buildObj(asset, includeWood = true, includeFoliage = true) {
  const lines = ['# Exported by TreeGen Studio (ProcThreeTree) for Lucia Engine']
  lines.push('mtllib material.mtl')
  let vOffset = 1
  const writePart = (name, mat, geo) => {
    if (!geo || geo.vertexCount === 0 || geo.indexCount === 0) return
    lines.push(`o ${name}`)
    lines.push(`usemtl ${mat}`)
    for (let i = 0; i < geo.vertexCount; i++) {
      lines.push(
        `v ${geo.positions[i * 3].toFixed(5)} ${geo.positions[i * 3 + 1].toFixed(5)} ${geo.positions[i * 3 + 2].toFixed(5)}`,
      )
    }
    for (let i = 0; i < geo.vertexCount; i++) {
      lines.push(
        `vt ${geo.uvs[i * 2].toFixed(5)} ${geo.uvs[i * 2 + 1].toFixed(5)}`,
      )
    }
    for (let i = 0; i < geo.vertexCount; i++) {
      lines.push(
        `vn ${geo.normals[i * 3].toFixed(5)} ${geo.normals[i * 3 + 1].toFixed(5)} ${geo.normals[i * 3 + 2].toFixed(5)}`,
      )
    }
    for (let i = 0; i < geo.indexCount; i += 3) {
      const a = geo.indices[i] + vOffset
      const b = geo.indices[i + 1] + vOffset
      const c = geo.indices[i + 2] + vOffset
      lines.push(`f ${a}/${a}/${a} ${b}/${b}/${b} ${c}/${c}/${c}`)
    }
    vOffset += geo.vertexCount
  }
  if (includeWood) writePart('Wood', 'bark', asset.wood)
  if (includeFoliage) writePart('Foliage', 'leaf', asset.foliage)
  return lines.join('\n') + '\n'
}

function buildPly(asset) {
  const totalV = asset.wood.vertexCount + asset.foliage.vertexCount
  const totalF = Math.floor((asset.wood.indexCount + asset.foliage.indexCount) / 3)
  const lines = [
    'ply',
    'format ascii 1.0',
    `element vertex ${totalV}`,
    'property float x',
    'property float y',
    'property float z',
    'property float nx',
    'property float ny',
    'property float nz',
    'property uchar red',
    'property uchar green',
    'property uchar blue',
    `element face ${totalF}`,
    'property list uchar int vertex_indices',
    'end_header',
  ]
  const writeVerts = (geo, fallbackRgb) => {
    for (let i = 0; i < geo.vertexCount; i++) {
      const r = geo.colors.length ? Math.round(geo.colors[i * 4] * 255) : fallbackRgb[0]
      const g = geo.colors.length ? Math.round(geo.colors[i * 4 + 1] * 255) : fallbackRgb[1]
      const b = geo.colors.length ? Math.round(geo.colors[i * 4 + 2] * 255) : fallbackRgb[2]
      lines.push(
        `${geo.positions[i * 3].toFixed(5)} ${geo.positions[i * 3 + 1].toFixed(5)} ${geo.positions[i * 3 + 2].toFixed(5)} ` +
          `${geo.normals[i * 3].toFixed(4)} ${geo.normals[i * 3 + 1].toFixed(4)} ${geo.normals[i * 3 + 2].toFixed(4)} ${r} ${g} ${b}`,
      )
    }
  }
  writeVerts(asset.wood, [120, 96, 74])
  writeVerts(asset.foliage, [90, 140, 60])
  for (let i = 0; i < asset.wood.indexCount; i += 3) {
    lines.push(`3 ${asset.wood.indices[i]} ${asset.wood.indices[i + 1]} ${asset.wood.indices[i + 2]}`)
  }
  const base = asset.wood.vertexCount
  for (let i = 0; i < asset.foliage.indexCount; i += 3) {
    lines.push(
      `3 ${asset.foliage.indices[i] + base} ${asset.foliage.indices[i + 1] + base} ${asset.foliage.indices[i + 2] + base}`,
    )
  }
  return lines.join('\n') + '\n'
}

function buildStlAscii(asset) {
  const lines = ['solid TreeGen']
  const writePart = (geo) => {
    for (let i = 0; i < geo.indexCount; i += 3) {
      const i0 = geo.indices[i] * 3
      const i1 = geo.indices[i + 1] * 3
      const i2 = geo.indices[i + 2] * 3
      const nx = (geo.normals[i0] + geo.normals[i1] + geo.normals[i2]) / 3
      const ny = (geo.normals[i0 + 1] + geo.normals[i1 + 1] + geo.normals[i2 + 1]) / 3
      const nz = (geo.normals[i0 + 2] + geo.normals[i1 + 2] + geo.normals[i2 + 2]) / 3
      lines.push(`  facet normal ${nx.toFixed(5)} ${ny.toFixed(5)} ${nz.toFixed(5)}`)
      lines.push('    outer loop')
      lines.push(`      vertex ${geo.positions[i0].toFixed(5)} ${geo.positions[i0 + 1].toFixed(5)} ${geo.positions[i0 + 2].toFixed(5)}`)
      lines.push(`      vertex ${geo.positions[i1].toFixed(5)} ${geo.positions[i1 + 1].toFixed(5)} ${geo.positions[i1 + 2].toFixed(5)}`)
      lines.push(`      vertex ${geo.positions[i2].toFixed(5)} ${geo.positions[i2 + 1].toFixed(5)} ${geo.positions[i2 + 2].toFixed(5)}`)
      lines.push('    endloop')
      lines.push('  endfacet')
    }
  }
  writePart(asset.wood)
  writePart(asset.foliage)
  lines.push('endsolid TreeGen')
  return lines.join('\n') + '\n'
}

let cachedPredict = null

const bridge = {
  getVersion() {
    return upstreamPkg.version || '2.34.0'
  },

  getCatalogMeta() {
    return {
      total: assetCatalog.length,
      kinds: Object.keys(assetVariants),
      variants: assetVariants,
      tagGroups: assetTagGroups,
      collections: buildCollectionsList(),
      natureKinds,
      hangingPlants: Array.isArray(hangingPlants)
        ? hangingPlants.map((p) => (typeof p === 'string' ? p : p.name))
        : Object.keys(hangingPlants || {}),
      grassPresets: Object.keys(grassPresets || {}),
      shaderPresets: Object.keys(shaderPresets || {}),
    }
  },

  filterCatalog(queryJson) {
    const q = parseJson(queryJson, {})
    const category = q.category || ''
    const favourites = new Set(Array.isArray(q.favourites) ? q.favourites : [])
    const search = String(q.search || '').trim()
    const kind = q.kind || ''
    const variant = q.variant || ''
    const tags = Array.isArray(q.tags) ? q.tags : []
    const sort = q.sort || 'default'

    let items = findAssets({
      kind: kind || undefined,
      variant: variant || undefined,
      tags: tags.length ? tags : undefined,
      search: search || undefined,
      sort,
    })
    if (category && collections[category]) {
      const allowed = new Set(Object.keys(collections[category]))
      items = items.filter((item) => allowed.has(item.name))
    }
    if (q.onlyFavourites) {
      items = items.filter((item) => favourites.has(item.name))
    }
    const offset = Math.max(0, q.offset | 0)
    const limit = q.limit > 0 ? q.limit | 0 : items.length
    return {
      total: items.length,
      items: items.slice(offset, offset + limit).map(serializeCatalogEntry),
    }
  },

  getCatalog() {
    return assetCatalog.map(serializeCatalogEntry)
  },

  getRecipeDefaults(species, overridesJson) {
    const overrides = parseJson(overridesJson, {})
    const resolved = species ? resolveSpecies(species) || species : 'English Oak'
    return rules({ species: resolved, ...overrides })
  },

  resolveRecipe(recipeJson) {
    return rules(parseJson(recipeJson, {}))
  },

  getInspectorDescriptor(recipeJson) {
    return getInspectorDescriptor(recipeJson)
  },

  generateAsset(recipeJson, optionsJson) {
    return buildGeneratedAsset(recipeJson, optionsJson)
  },

  describeTree(promptText, modelBytes) {
    if (!cachedPredict) {
      if (!modelBytes) throw Error('Model bytes (english.bin) are required on first describeTree call')
      const bytes =
        modelBytes instanceof Uint8Array
          ? modelBytes
          : new Uint8Array(modelBytes.buffer, modelBytes.byteOffset, modelBytes.byteLength)
      cachedPredict = loadEncoder(bytes)
    }
    const result = describeTreeRecipe(String(promptText || ''), cachedPredict)
    const resolved = rules(result.recipe)
    return {
      recipe: resolved,
      sources: result.sources || {},
      patch: result.patch || {},
      interpretation: Object.entries(result.sources || {}).map(([role, name]) => `${role}: ${name}`),
      species: resolved.species || 'English Oak',
    }
  },

  generateHangingPlant(configJson) {
    const cfg = parseJson(configJson, {})
    const width = Number(cfg.width ?? 4)
    const height = Number(cfg.height ?? 3)
    const halfW = width * 0.5
    // Vertical wall plane at Z = 0 facing +Z in RH space.
    const tris = new Float32Array([
      -halfW, 0, 0, halfW, 0, 0, halfW, height, 0,
      -halfW, 0, 0, halfW, height, 0, -halfW, height, 0,
    ])
    const surface = createSurface(tris)
    const climb = Number(cfg.climb ?? 0)
    const roots = cfg.roots ?? (climb > 0 ? [[0, 0.01, 0, 0, 0, 1, 1]] : [])
    const options = {
      seed: cfg.seed ?? 42,
      roots,
      climb: climb > 0 ? Math.min(15, Math.max(0.5, climb)) : 3,
      spread: Math.min(6, Math.max(0.3, Number(cfg.spread ?? 1.2))),
      area: cfg.area ?? (roots.length ? [] : [[0, height * 0.85, 0, 0, 0, 1, Number(cfg.radius ?? 1.2)]]),
      plants: [
        {
          name: cfg.species || 'English Ivy',
          amount: Number(cfg.amount ?? 1),
          colour: cfg.color || undefined,
        },
      ],
    }
    const mesh = createHangingPlants(options, surface, () => 0)
    if (!mesh) return null
    const foliage = extractGeometry(mesh.geometry, true)
    const maps = {
      albedo: extractTexture(mesh.material.map, true),
      normal: extractTexture(mesh.material.normalMap, false),
      orm: extractTexture(mesh.material.roughnessMap, false),
    }
    const stats = mesh.stats
    mesh.geometry.computeBoundingBox()
    const b = mesh.geometry.boundingBox
    mesh.dispose?.()
    return {
      foliage,
      leafMaps: maps,
      bounds: { min: [b.min.x, b.min.y, b.min.z], max: [b.max.x, b.max.y, b.max.z] },
      stats,
    }
  },

  generateGrassTile(configJson) {
    const cfg = parseJson(configJson, {})
    const presetName = cfg.preset && grassPresets[cfg.preset] ? cfg.preset : 'meadow'
    const mapSize = cfg.mapSize ?? 256
    const allowed = {}
    for (const [k, v] of Object.entries(cfg)) {
      if (Object.hasOwn(groundControls, k)) allowed[k] = v
    }
    const settings = groundSettings({ preset: presetName, ...allowed })
    const tile = createGrassTile(settings, mapSize)
    const soilMesh = tile.children[0]
    const grassMesh = tile.children[1]
    const ground = extractGeometry(soilMesh?.geometry, false)
    const foliage = extractGeometry(grassMesh?.geometry, true)
    const box = new T.Box3().setFromObject(tile)
    const groundMaps = extractMaps(tile.maps)
    const stats = {
      blades: tile.stats?.blades ?? 0,
      triangles: tile.stats?.triangles ?? Math.floor((ground.indexCount + foliage.indexCount) / 3),
    }
    tile.dispose?.()
    return {
      ground,
      foliage,
      groundMaps,
      bounds: { min: [box.min.x, box.min.y, box.min.z], max: [box.max.x, box.max.y, box.max.z] },
      stats,
    }
  },

  planForest(configJson) {
    const cfg = parseJson(configJson, {})
    const query = cfg.query || cfg.tags || {}
    const plan = planForestUpstream(query, cfg)
    const placements = (plan.instances || []).map((inst) => {
      const model = plan.models?.[inst.model] || {}
      return {
        species: model.species || 'English Oak',
        seed: inst.seed ?? model.seed ?? 0,
        variant: model.habit || model.variant || '',
        position: [inst.x ?? 0, inst.y ?? 0, inst.z ?? 0],
        rotationY: inst.rotation ?? inst.yaw ?? 0,
        scale: inst.scale ?? 1,
        recipe: model,
      }
    })
    return {
      seed: plan.config?.seed ?? cfg.seed ?? forestDefaults.seed,
      count: placements.length,
      models: plan.models || [],
      placements,
    }
  },

  getShaderPresets() {
    return Object.entries(shaderPresets).map(([id, preset]) => ({
      id,
      name: preset.name || titleCase(id),
      graph: preset,
    }))
  },

  compileShaderGraph(graphJson) {
    const graph = shaderGraph(parseJson(graphJson, {}))
    return {
      graph,
      glsl: shaderGLSL(graph),
    }
  },

  compareStudy(recipeJson) {
    const recipe = rules(parseJson(recipeJson, {}))
    const ref = studyReference(recipe.species)
    const tree = new ThreeJSTreeGen(recipe, { geometry: grow(recipe) })
    const comparison = compareStudy(tree)
    return { reference: ref, comparison }
  },

  exportAsset(recipeJson, format, optionsJson) {
    const fmt = String(format || 'json').toLowerCase()
    const recipe = rules(parseJson(recipeJson, {}))
    if (fmt === 'json') {
      return { format: 'json', text: JSON.stringify(recipe, null, 2) }
    }
    if (fmt === 'glsl') {
      const glsl = recipe.shader ? shaderGLSL(recipe.shader) : {}
      return { format: 'glsl', text: JSON.stringify(glsl, null, 2) }
    }
    if (fmt === 'leaftransforms') {
      const tree = new ThreeJSTreeGen(recipe)
      const transforms = getLeafTransforms(tree)
      return { format: 'leaftransforms', text: JSON.stringify(transforms) }
    }
    const asset = buildGeneratedAsset(recipe, {
      generateLODs: false,
      generateColliders: false,
      generateMaps: fmt === 'obj' || fmt === 'objmtl',
      ...parseJson(optionsJson, {}),
    })
    if (fmt === 'obj' || fmt === 'objmtl') {
      const mtl = [
        '# TreeGen Studio Material Library',
        'newmtl bark',
        'Kd 1.0 1.0 1.0',
        'map_Kd bark_albedo.png',
        'norm bark_normal.png',
        'newmtl leaf',
        'Kd 1.0 1.0 1.0',
        'map_Kd leaf_albedo.png',
        'norm leaf_normal.png',
      ].join('\n') + '\n'
      return {
        format: fmt,
        text: buildObj(asset, true, true),
        mtl,
        barkMaps: asset.barkMaps,
        leafMaps: asset.leafMaps,
      }
    }
    if (fmt === 'ply') {
      return { format: 'ply', text: buildPly(asset) }
    }
    if (fmt === 'stl') {
      return { format: 'stl', text: buildStlAscii(asset) }
    }
    throw RangeError('Unsupported export format: ' + format)
  },
}

globalThis.__procThreeTreeBridge = bridge
export default bridge
