import { gardenCard, isCard } from '../plants/catalog.js'
import * as T from 'three'
import { distanceBatch, distanceUpdates } from './distance.js'
import { bakeImpostor, createImpostor } from '../impostor.js'
import { planForest } from './plan.js'
import { createForestModel } from './model.js'

export const groundCoverOnly = (plan) => plan.models.every((m) => isCard(m.species))
function partition(plan, adaptive) {
  // Keep a bounded number of draws for small stands. A larger forest is
  // split into spatial cells so Three.js can cull distant groups together.
  const divisions = adaptive
    ? 1
    : Math.ceil(Math.sqrt(plan.instances.length / (groundCoverOnly(plan) ? 4096 : 160)))
  const cell = (value) =>
    Math.min(divisions - 1, Math.floor((value / plan.site.radius + 1) * 0.5 * divisions))
  const batches = new Map()
  for (const instance of plan.instances) {
    const key = instance.independent
      ? instance
      : adaptive
        ? instance.model
        : [instance.model, cell(instance.x), cell(instance.z)].join('/')
    if (!batches.has(key)) batches.set(key, [])
    batches.get(key).push(instance)
  }
  return batches.values()
}

function batchFor(tree, instances, atlas, options, garden) {
  const matrices = new Float32Array(instances.length * 16)
  const colours = new Float32Array(instances.length * 4)
  const matrix = new T.Matrix4(),
    scale = new T.Vector3(),
    rotation = new T.Euler()
  for (const [i, item] of instances.entries()) {
    if (item.rotation) matrix.makeRotationFromEuler(rotation.set(...item.rotation))
    else matrix.makeRotationY(item.yaw)
    if (item.lean) matrix.multiply(new T.Matrix4().makeRotationZ(item.lean))
    matrix
      .scale(scale.set(item.width, item.height, item.depth))
      .setPosition(item.x, item.y, item.z)
      .toArray(matrices, i * 16)
    colours.set(item.tint, 4 * i)
    colours[4 * i + 3] = 1
  }
  const data = { model: instances[0].model, matrices, colours }
  if (atlas?.plantCard) {
    if (garden) return { ...data, ...distanceBatch(tree, atlas, matrices, colours, { ...options, nearBudget: instances.length }), garden: true }
    const card = createImpostor(atlas, { matrices, castShadow: true })
    const tint = new T.Color()
    for (const [i, item] of instances.entries()) card.setColorAt(i, tint.fromArray(item.tint))
    card.computeBoundingBox()
    return { ...data, draws: [card] }
  }
  if (atlas) return { ...data, ...distanceBatch(tree, atlas, matrices, colours, options) }
  const draws = []
  for (const {
    geometry,
    material,
    name,
    customDepthMaterial,
    customDistanceMaterial,
  } of tree.children) {
    if (!geometry.index.count) continue
    const mesh = new T.InstancedMesh(geometry, material, instances.length)
    mesh.customDepthMaterial = customDepthMaterial
    mesh.customDistanceMaterial = customDistanceMaterial
    mesh.name = tree.name + ' ' + name
    mesh.castShadow = mesh.receiveShadow = true
    mesh.instanceMatrix.array = matrices
    if (name === 'leaf' || tree.recipe.asset === 'rock') {
      const tint = new T.Color()
      for (const [i, item] of instances.entries()) mesh.setColorAt(i, tint.fromArray(item.tint))
    }
    mesh.computeBoundingBox()
    draws.push(mesh)
  }
  return { ...data, draws }
}

// Assemble borrowed models, allowing an application to cache geometry across
// many different layouts. Only the per-cell instances belong to the group.
export function assembleForest(plan, models, atlases, options = {}) {
  const forest = new T.Group()
  forest.name = 'Forest'
  forest.plan = plan
  forest.models = models
  forest.batches = []
  forest.bounds = new T.Box3()
  const stats = (forest.stats = {
    trees: plan.instances.length,
    triangles: 0,
    drawCalls: 0,
    meshlets: 0,
  })
  // Borrow the same card for the focus and ordinary batches. Keep the original
  // plan and export buffers intact, including closeups without a far sibling.
  const siblings = new Map()
  const siblingKey = (m) => `${m.species}:${m.seed}:${m.phenology?.day ?? ''}`
  if (plan.config?.nearDetail) atlases?.forEach((atlas, id) => {
    if (atlas?.plantCard) siblings.set(siblingKey(plan.models[id]), atlas)
  })
  let gardenBudget = 0
  for (const instances of partition(plan, atlases)) {
    const tree = models[instances[0].model]
    // Low-level callers may pass just instances, without planner metadata.
    const model = siblings.size ? plan.models[instances[0].model] : null
    const sibling = model && siblings.get(siblingKey(model))
    const atlas = sibling ?? atlases?.[instances[0].model]
    const batch = batchFor(tree, instances, atlas, options, sibling)
    if (sibling && model.detail === 'closeup') {
      batch.focus = true
      gardenBudget += instances.length
    }
    if (atlases && !tree.recipe.planes && !atlas && (!plan.config || needsForestAtlas(plan)))
      throw Error('Missing forest atlas')
    forest.batches.push(batch)
    for (const mesh of batch.draws) {
      forest.add(mesh)
      if (!mesh.visible) continue
      forest.bounds.union(mesh.boundingBox)
      stats.drawCalls++
      stats.triangles += (mesh.count * mesh.geometry.index.count) / 3
    }
    for (const part of tree.children)
      stats.meshlets += ((part.geometry.meshlets?.descriptors.length ?? 0) * instances.length) / 4
  }
  if (forest.batches.some((batch) => batch.far)) forest.updateLOD = distanceUpdates(forest, options, gardenBudget)
  // Compile hidden near-mesh programs behind a loading screen instead of
  // hitching the first frame the camera approaches a tree.
  forest.prewarm = (renderer, camera, targetScene = forest) => {
    const saved = []
    for (const batch of forest.batches) {
      for (const mesh of batch.near ?? []) {
        if (mesh.visible && mesh.count > 0) continue
        saved.push([mesh, mesh.visible, mesh.count])
        mesh.visible = true
        mesh.count = 1
      }
    }
    try {
      renderer.compile(forest, camera, targetScene)
    } finally {
      for (const [mesh, visible, count] of saved) {
        mesh.visible = visible
        mesh.count = count
      }
    }
  }
  forest.updateWind = (time, strength, options) =>
    models.forEach((tree) => tree?.updateWind(time, strength, options))
  forest.dispose = () => {
    for (const mesh of forest.children) mesh.dispose()
    forest.clear()
  }
  return forest
}

export const forestAtlasOptions = Object.freeze({ system: 'depth', grid: 5, tile: 128, supersample: 1 })
export const forestMeshLimit = 240
export const needsForestAtlas = (plan) => plan.config.count > forestMeshLimit && !groundCoverOnly(plan)
// A card and its promoted sibling share a seed and the same source mesh.
export const plantCard = (input, options) =>
  options.detail !== 1 && input.detail !== 'closeup' && gardenCard(input.species)
export function bakePlant(renderer, tree) {
  const milkweed = tree.recipe.species === 'Butterfly Milkweed'
  // Preserve gaps between fine stems and the pale terminal flower clusters.
  const fine = ['Purple Prairie Clover', 'Tall Coreopsis', 'Maryland Senna',
    "False Solomon's Seal", 'Heart-leaved Aster', 'Fragrant White Water Lily',
    'Prairie Dropseed', 'Little Bluestem', 'Indian Grass', 'Prairie Dock',
    "Culver's Root", 'Missouri Ironweed'].includes(tree.recipe.species)
  const atlas = bakeImpostor(renderer, tree, {
    ...forestAtlasOptions,
    system: 'nearest',
    grid: 3,
    tile: fine ? 352 : 176,
    supersample: fine ? 2 : 1,
    plantViews: true,
    cutoff: milkweed ? 0.51 : 0.31,
    brightness: milkweed ? 0.78 : 1,
    saturation: milkweed ? 0.86 : 1,
    backlight: 0.1,
  })
  atlas.plantCard = true
  atlas.floating = tree.recipe.species === 'Fragrant White Water Lily'
  return atlas
}
export function createForest(query = {}, options = {}) {
  const plan = planForest(query, options)
  const models = []
  const adaptive = options.renderer && needsForestAtlas(plan)
  const atlases =
    adaptive || (options.renderer && plan.models.some((m) => plantCard(m, options))) ? [] : null
  const release = () => {
    atlases?.forEach((atlas) => atlas.dispose())
    models.forEach((tree) => tree.dispose())
  }
  try {
    for (const id of new Set(plan.instances.map((item) => item.model))) {
      const input = plan.models[id]
      models[id] = createForestModel(
        atlases && plantCard(input, options) ? { ...input, detail: 'closeup' } : input,
        options,
      )
    }
    if (atlases)
      models.forEach((tree, id) => {
        if (plantCard(plan.models[id], options)) atlases[id] = bakePlant(options.renderer, tree)
        else if (adaptive && !tree.recipe.planes)
          atlases[id] = bakeImpostor(options.renderer, tree, forestAtlasOptions)
      })
    const forest = assembleForest(plan, models, atlases, options)
    const disposeInstances = forest.dispose
    forest.dispose = () => {
      disposeInstances()
      release()
    }
    return forest
  } catch (error) {
    release()
    throw error
  }
}
