import test from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import vm from 'node:vm'
import { resolve, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const bundlePath = resolve(here, '../Assets/Runtime/procthreetree.bundle.js')
const modelPath = resolve(here, '../Assets/Runtime/english.bin')

function loadBridge() {
  const code = readFileSync(bundlePath, 'utf8')
  const context = {
    console,
    Math,
    Date,
    Number,
    String,
    Boolean,
    Array,
    Object,
    Map,
    Set,
    WeakMap,
    WeakSet,
    Symbol,
    JSON,
    RegExp,
    Error,
    TypeError,
    RangeError,
    SyntaxError,
    Promise,
    Uint8Array,
    Uint8ClampedArray,
    Uint16Array,
    Uint32Array,
    Int8Array,
    Int16Array,
    Int32Array,
    Float32Array,
    Float64Array,
    ArrayBuffer,
    DataView,
    TextDecoder,
    TextEncoder,
    structuredClone,
  }
  context.globalThis = context
  vm.createContext(context)
  vm.runInContext(code, context, { filename: 'procthreetree.bundle.js' })
  assert.ok(context.__procThreeTreeBridge, 'Bridge must register on globalThis.__procThreeTreeBridge')
  return context.__procThreeTreeBridge
}

const bridge = loadBridge()

test('reports upstream version and full catalog >= 2237 models', () => {
  assert.equal(bridge.getVersion(), '2.27.0')
  const meta = bridge.getCatalogMeta()
  assert.ok(meta.total >= 2237, `expected >= 2237 catalog items, got ${meta.total}`)
  assert.ok(meta.kinds.includes('tree'))
  assert.ok(meta.kinds.includes('shrub'))
  assert.ok(meta.kinds.includes('rock'))
  assert.ok(meta.collections.length > 20)
  for (const colId of ['formations', 'minerals', 'quartz', 'geodes', 'crystals', 'ores', 'nativeMetals']) {
    assert.ok(meta.collections.some((c) => c.id === colId && c.count > 0), `missing collection ${colId}`)
  }
  assert.ok(meta.hangingPlants.includes('English Ivy'))
  assert.ok(!meta.hangingPlants.includes('0'))
  const filtered = bridge.filterCatalog({ search: 'English Oak' })
  assert.ok(filtered.total >= 1)
  assert.equal(filtered.items[0].name, 'English Oak')
})

test('builds complete inspector descriptors for tree, shrub, rock, grass, and nature', () => {
  for (const species of ['English Oak', 'Blue Spruce', 'Japanese Maple']) {
    const desc = bridge.getInspectorDescriptor({ species })
    assert.equal(desc.species, species)
    assert.equal(desc.tabs.length, 4)
    assert.ok(desc.tabs[0].sections.length >= 4)
    assert.ok(desc.tabs[1].sections.length >= 2)
  }
  const rockCat = bridge.filterCatalog({ kind: 'rock', limit: 1 })
  assert.equal(rockCat.items.length, 1)
  const rockDesc = bridge.getInspectorDescriptor({ species: rockCat.items[0].name })
  assert.equal(rockDesc.isRock, true)
  assert.equal(rockDesc.tabs.length, 4)

  const grassCat = bridge.filterCatalog({ kind: 'grass', limit: 1 })
  assert.equal(grassCat.items.length, 1)
  const grassDesc = bridge.getInspectorDescriptor({ species: grassCat.items[0].name })
  assert.equal(grassDesc.isCard, true)
})

test('generates wood, foliage, PBR maps with foliage mip chain, LODs, and colliders', () => {
  const asset = bridge.generateAsset(
    { species: 'English Oak', seed: 334, resolution: 128, detail: 'balanced' },
    { generateLODs: true, generateColliders: true, generateMaps: true },
  )
  assert.ok(asset.wood.vertexCount > 0)
  assert.ok(asset.wood.indexCount > 0)
  assert.ok(asset.foliage.vertexCount > 0)
  assert.ok(asset.foliage.indexCount > 0)
  assert.ok(asset.barkMaps?.albedo?.mips?.length >= 1)
  assert.ok(asset.barkMaps?.normal?.mips?.length >= 1)
  assert.ok(asset.barkMaps?.orm?.mips?.length >= 1)
  assert.ok(asset.leafMaps?.albedo?.mips?.length > 1, 'leaf albedo must include foliage mips')
  assert.ok(asset.colliders.length > 0, 'English Oak must produce trunk colliders')
  assert.ok(asset.stats.totalTriangles > 100)
})

test('describes a tree from English text using local BERT-Tiny model', () => {
  const modelBytes = new Uint8Array(readFileSync(modelPath))
  const res = bridge.describeTree('A 12 m English Oak with Silver Birch bark, seed 42', modelBytes)
  assert.ok(res.recipe)
  assert.equal(res.recipe.seed, 42)
  assert.ok(Math.abs(res.recipe.height - 12) < 0.5, `expected height ~12, got ${res.recipe.height}`)
  assert.equal(res.recipe.barkType, 'paper')
})

test('climbing vines start at the foot and respond to height and spread', () => {
  const grow = options => bridge.generateHangingPlant({ height: 6, seed: 42, climb: 4, ...options })
  const tall = grow({})
  assert.ok(tall.foliage.uvs.every(v => v >= 0 && v <= 1))
  assert.ok(tall.foliage.uvs.some(v => v > 0 && v < 1))
  assert.ok(tall.bounds.min[1] < 0.3)
  assert.ok(tall.bounds.max[1] > grow({ climb: 1 }).bounds.max[1] + 1)
  assert.notDeepEqual(tall.bounds, grow({ spread: 0.3 }).bounds)
  assert.deepEqual(tall.bounds, grow({}).bounds)
  assert.deepEqual(grow({ climb: 0 }).bounds, grow({ climb: undefined }).bounds)
})

test('generates hanging plants, grass tiles, forest plans, shader presets, and exports', () => {
  const hang = bridge.generateHangingPlant({ species: 'English Ivy', width: 4, height: 3, radius: 1.0 })
  assert.ok(hang && hang.foliage.vertexCount > 0 && hang.leafMaps?.albedo)

  const grass = bridge.generateGrassTile({ preset: 'meadow', size: 2, mapSize: 64 })
  assert.ok(grass.foliage.vertexCount > 0)
  assert.ok(grass.groundMaps?.albedo)

  const plan = bridge.planForest({ seed: 734, count: 16, speciesLimit: 4 })
  assert.ok(plan.placements.length > 0)

  const presets = bridge.getShaderPresets()
  assert.ok(presets.length > 0)

  const obj = bridge.exportAsset({ species: 'English Oak', resolution: 128, detail: 'balanced' }, 'obj')
  assert.ok(obj.text.includes('o Wood'))
  assert.ok(obj.text.includes('o Foliage'))
  assert.ok(obj.mtl.includes('newmtl bark'))

  const ply = bridge.exportAsset({ species: 'English Oak', resolution: 128, detail: 'balanced' }, 'ply')
  assert.ok(ply.text.startsWith('ply\n'))

  const stl = bridge.exportAsset({ species: 'English Oak', resolution: 128, detail: 'balanced' }, 'stl')
  assert.ok(stl.text.startsWith('solid TreeGen'))
})

test('supports v2.26.0 minerals and v2.25.0 recipe controls', () => {
  const crystal = bridge.filterCatalog({ category: 'crystals', limit: 1 }).items[0]
  assert.ok(crystal)
  const cDesc = bridge.getInspectorDescriptor({ species: crystal.name })
  assert.ok(cDesc.tabs[0].sections.some((s) => s.id === 'crystals'), 'crystal must expose Crystals section')
  const stoneFields = cDesc.tabs[1].sections.find((s) => s.id === 'stone')?.fields.map((f) => f.key) || []
  assert.ok(stoneFields.includes('accent'))
  assert.ok(stoneFields.includes('clarity'))
  assert.ok(stoneFields.includes('metal'))
  assert.ok(!stoneFields.includes('lichen'), 'minerals must omit lichen field')

  const cAsset = bridge.generateAsset(
    { species: crystal.name, resolution: 128 },
    { generateLODs: false, generateColliders: false, generateMaps: true },
  )
  assert.ok(cAsset.wood.vertexCount > 0)
  assert.equal(cAsset.materialParams.isMineral, true)
  assert.ok(cAsset.materialParams.mineralClarity >= 0)
  assert.equal(cAsset.materialParams.barkDepth, 0)
  assert.ok(cAsset.barkMaps?.albedo?.mips?.length >= 1)

  const oakDesc = bridge.getInspectorDescriptor({ species: 'English Oak' })
  const rootKeys = oakDesc.tabs[0].sections.find((s) => s.id === 'roots')?.fields.map((f) => f.key) || []
  const folKeys = oakDesc.tabs[0].sections.find((s) => s.id === 'foliage')?.fields.map((f) => f.key) || []
  assert.ok(rootKeys.includes('baseRoots'))
  assert.ok(folKeys.includes('leafRounding'))
  assert.ok(folKeys.includes('crownShade'))
})
