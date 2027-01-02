import { Group, MeshStandardMaterial } from 'three'
import { powderImpulse, readCrest, snowWeather } from './snow.js'
import { bedStages, focusBed, readBed, stampBed, advanceBed, poolBed, waterWaiting, containing, sample } from './soil.js'
import { createCover } from './cover.js'
import { volume } from './volume.js'
import { continuous } from './streams.js'
import { createEjecta } from './ejecta.js'
import { createReliefMesh } from './mesh.js'
import { wakes } from './clay.js'
import { litterStages } from './litter.js'
import { complete } from './stages.js'

function matchesEntry(material, instance) {
  return instance === MeshStandardMaterial
    ? material?.isMeshStandardMaterial && !material.isNodeMaterial
    : material?.isMeshStandardNodeMaterial
}

export const terrain = (...args) => complete(terrainStages(...args))

export function * terrainStages(options, attach, InstanceMaterial = MeshStandardMaterial, bind = null) {
  if (hosts.has(options?.material)) throw TypeError('The ground material is already attached')
  if (options?.materialMode === 'external' && !matchesEntry(options.material, InstanceMaterial))
    throw TypeError('Expected an external standard material matching this entry')
  if (options?.snow?.clumpMaterial !== undefined && !matchesEntry(options.snow.clumpMaterial, InstanceMaterial))
    throw TypeError('Expected a clump material matching this entry')
  const { material, kind, fragments = 2048, contacts = 256,
    foliage = kind === 'grass' ? { grass: 5200 } : kind === 'leaves' ? { leaves: 1800 } : null } = options
  if (foliage) {
    const { leaves = 0, grass = 0, recovery = 7, size = [4, 5], centre = [0, 0] } = foliage
    if (!Number.isInteger(leaves) || !Number.isInteger(grass) || leaves < 0 || grass < 0 ||
      Math.max(leaves, grass) > 65536 || !(recovery > 0) || !(size[0] > 0 && size[1] > 0) ||
      !Number.isFinite(centre[0] + centre[1] + size[0] + size[1] + recovery) || Math.max(...size) > 512)
      throw RangeError('Invalid leaf or grass settings')
  }
  if (!Number.isInteger(contacts) || contacts < 0 || contacts > 65536) throw RangeError('Invalid contact capacity')
  if (!Number.isInteger(fragments) || fragments < 0 || fragments > 65536) throw RangeError('Invalid fragment capacity')
  if (options.waterEnvironment != null && !options.waterEnvironment.isCubeTexture)
    throw TypeError('Expected a cube texture for waterEnvironment')
  if (options.waterOccluder != null && !options.waterOccluder.isMatrix4)
    throw TypeError('Expected a Matrix4 for waterOccluder')
  const { materialMode = 'standalone', onReliefChange } = options
  if (materialMode !== 'standalone' && materialMode !== 'external' || !material?.isMaterial)
    throw TypeError('Expected a ground material and standalone or external material mode')
  if (onReliefChange !== undefined && typeof onReliefChange !== 'function')
    throw TypeError('Expected a relief change callback')
  const group = new Group()
  let bed, detach, relief, debris, plants
  // Keep the handle even if a user height sampler throws inside createBed.
  function * prepare(b) {
    bed = b
    yield * litterStages(b, materialMode !== 'external')
  }
  function release() {
    bed?.batch?.dispose()
    relief?.mesh.geometry.dispose()
    debris?.dispose()
    plants?.dispose()
    detach?.()
    const map = bed?.grainMap ?? bed?.litter
    map?.dispose()
  }
  let built = false
  try {
    yield * bedStages(options, prepare)
    // The logical grids, callbacks and impulse coordinates stay in world
    // metres. Only the GPU-facing geometry follows the nearest 16 m cell.
    const inner = bed.levels[0]
    bed.origin = group.position.set(Math.round((inner.x + inner.n * inner.step * .5) / 16) * 16,
      0, Math.round((inner.z + inner.m * inner.step * .5) / 16) * 16)
    bed.InstanceMaterial = InstanceMaterial
    if (bed.kind === 'mud' && bed.wetness && bed.soil.water) {
      bed.wake = wakes(bed.origin)
      bed.environment = options.waterEnvironment
      bed.occluder = options.waterOccluder
    }
    bed.onReliefChange = onReliefChange
    bed.external = materialMode === 'external'
    if (!bed.external) detach = attach(material, bed)
    relief = yield * createReliefMesh(bed, material)
    group.add(relief.mesh)
    yield
    const chips = fragments && !(bed.kind === 'leaves' && foliage?.leaves)
    if (chips) debris = createEjecta(bed, group, fragments)
    if (foliage) plants = yield * createCover(bed, group,
      { ...foliage, centre: foliage.centre ?? options.centre }, fragments)
    plants?.flush()
    if (bed.levels[0].shade) yield * relief.publish()
    bed.schedule.mesh = false
    built = true
  } finally { if (!built) release() }
  const { mesh, sync, buffer, index, tileBytes } = relief
  const point = { normal: [0, 1, 0] }
  bed.cached = true
  let fresh = false, pending = false, support = false
  function stamp(mark, slot = 0, phased = false) {
    if (!stampBed(bed, mark, phased)) return false
    support = pending = fresh = true
    bed.cached = false
    bed.wake?.strike(bed.shape, slot)
    const { shape: s, pack } = bed
    if (pack && (debris || pack.onImpulse)) {
      const { crest } = pack
      const runner = s.type === 'sledge' && s.distance > 0
      const tip = runner ? s.half + Math.min(.029, s.r) : s.rolling ? .62 * s.half :
        s.striding ? (1.73 * s.phase - .83) * s.half : 0
      crest.x = s.x + s.dx * tip
      crest.z = s.z + s.dz * tip
      crest.radius = crest.side = crest.height = 0
      if (runner || pack.onImpulse) {
        const g = containing(bed, crest.x, crest.z) ?? bed.levels[bed.levels.length - 1]
        if (runner) readCrest(g, s, crest.x, crest.z)
        if (pack.onImpulse) crest.y = sample(g, g.base, crest.x, crest.z) +
          (runner ? Math.max(0, sample(g, g.offset, crest.x, crest.z)) : 0)
      }
    }
    debris?.stamp()
    plants?.stamp()
    if (pack?.onImpulse) powderImpulse(bed)
    return true
  }
  const stream = continuous(bed, contacts, stamp)
  const bytes = {
    contacts: stream.bytes, foliage: plants?.bytes ?? 0,
    geometry: buffer.array.byteLength + index.array.byteLength,
    simulation: 0, water: 0, tiles: tileBytes, debris: debris?.bytes ?? 0, grain: bed.grainBytes ?? bed.pileBytes ?? 0,
    staging: 0,
  }
  bind?.(mesh, buffer, bed, bytes)
  if (bed.pools) bytes.water += bed.pools.queue.byteLength + bed.pools.seen.byteLength
  for (const g of bed.levels) {
    bytes.simulation += g.base.byteLength * 6 + g.offset.byteLength + g.pressure.byteLength +
      g.damage.byteLength + (g.peds?.byteLength ?? 0)
    if (bed.pack) {
      bytes.simulation += g.fabric.byteLength + g.split.byteLength + g.imported.byteLength
      bytes.tiles += g.trail.byteLength + g.lastFall.byteLength + g.age.byteLength
    }
    bytes.water += (g.liquid?.byteLength ?? 0) + (g.retained?.byteLength ?? 0) + (g.fringe?.byteLength ?? 0)
    bytes.tiles += (g.basin?.byteLength ?? 0) + g.dirty.byteLength + g.awake.byteLength + g.recent.byteLength + g.bounds.byteLength
  }
  function inMotion() {
    return support || bed.stats.airborne > 0 || bed.stats.sticking > 0 || !!plants?.active
  }
  function burying() {
    return bed.pack?.settled > 0 && bed.pack.accumulation > 0
  }
  function advance(seconds) {
    if (!(seconds >= 0 && Number.isFinite(seconds))) throw RangeError('Expected elapsed seconds')
    const dt = Math.min(.25, seconds), fall = bed.pack?.snowfall
    bed.stats.activeTiles = 0
    bed.waterDue = Math.max(0, bed.waterDue - dt)
    if (bed.schedule.active || burying()) advanceBed(bed, dt)
    if (bed.stats.activeTiles) {
      support = true
      bed.cached = false
    }
    if (fresh || bed.waterInterval && waterWaiting(bed)) { poolBed(bed); fresh = false }
    if (bed.wake?.active) bed.wake.advance(dt)
    // True when the pools were levelled just now, the dearest part of a tick.
    const levelled = bed.waterInterval > 0 && bed.waterDue === bed.waterInterval
    // Keep an outstanding publication across skipped draws. A fractional
    // soil tick alone never schedules a new mesh or instance traversal.
    if (!inMotion() && bed.pack?.snowfall === fall) return levelled
    pending = true
    bed.stats.airborne = bed.stats.settled = bed.stats.sticking = 0
    debris?.update(dt)
    plants?.update(dt)
    if (support) {
      for (let i = 0; i < bed.levels.length; i++) bed.levels[i].recent.fill(0)
      support = false
    }
    return levelled
  }
  function flush() {
    // Do not change a stepped simulation when a renderer skips frames.
    if (fresh) { poolBed(bed); fresh = false }
    bed.stats.changedTiles = bed.stats.uploadBytes = 0
    if (!pending) return
    if (bed.schedule.mesh || bed.reindex) {
      sync()
      bed.schedule.mesh = false
    }
    pending = false
    bed.cached = true
    bed.stats.uploadBytes += (debris?.flush() ?? 0) + (plants?.flush() ?? 0)
  }
  // The whole mesh again in short stages, for a bed that is not on view yet.
  function * publish() {
    yield * relief.publish()
    bed.schedule.mesh = false
    flush()
  }
  // Blades leave and join the bed between two steps. Publish them with the
  // next flush and let the neighbours settle on the next advance.
  function changed(result) {
    if (result) support = pending = true
    return result
  }
  const loose = plants?.leaves
  let disposed = false
  function reset() {
    for (let i = 0; i < bed.levels.length; i++) {
      const g = bed.levels[i]
      g.offset.fill(0)
      g.pressure.fill(0)
      g.damage.fill(0)
      g.compression.fill(0)
      if (bed.pack) {
        g.split.fill(0)
        g.imported.fill(0)
        g.trail.fill(0)
        g.age.fill(0)
        g.lastFall.fill(0)
      }
      g.liquid?.fill(0)
      g.retained?.fill(0)
      g.basin?.fill(0)
      g.fringe?.fill(0)
      g.pendingPools = false
      g.awake.fill(0)
      g.dirty.fill(1)
      g.bounds.fill(0x7700)
      g.cursor = -1
    }
    fresh = false
    support = pending = bed.schedule.mesh = true
    bed.schedule.active = false
    bed.cached = false
    if (bed.pack) {
      bed.pack.tick = bed.pack.settled = bed.pack.snowfall = 0
      bed.pack.active = false
    }
    stream.reset()
    bed.wake?.reset()
    debris?.reset()
    plants?.reset()
    bed.remainder = bed.stats.pressedCells = 0
    advance(0)
    // Keep the first tick identical to construction, including support
    // sampled across grid boundaries after preloading a trail.
    for (let i = 0; i < bed.levels.length; i++) bed.levels[i].recent.fill(1)
    flush()
  }
  return {
    mesh, group, bytes, stats: bed.stats, sink: bed.sink, rings: bed.wake ?? null,
    surfaceAt(x, z, out = point) { return readBed(bed, x, z, out) },
    stamp, track: stream.track,
    setSnowWeather(windX = 0, windZ = 0, accumulation = 0) { snowWeather(bed, windX, windZ, accumulation) },
    get active() { return pending || bed.schedule.active || burying() || inMotion() || !!bed.wake?.active ||
      bed.waterInterval > 0 && waterWaiting(bed) },
    focus(x, z) {
      if (!focusBed(bed, x, z)) return false
      support = pending = true
      bed.cached = false
      if (bed.pools) { fresh = true; bed.waterDue = 0 }
      const g = bed.levels[0], pivot = bed.origin
      const cx = g.x + g.n * g.step * .5, cz = g.z + g.m * g.step * .5
      // Hysteresis avoids repeatedly rebasing a view at a cell edge.
      const rebase = Math.abs(cx - pivot.x) > 10 || Math.abs(cz - pivot.z) > 10
      if (rebase) {
        const ox = Math.round(cx / 16) * 16, oz = Math.round(cz / 16) * 16
        bed.wake?.shift(pivot.x - ox, pivot.z - oz)
        pivot.set(ox, 0, oz)
        bed.rephase?.()
        for (let l = 0; l < bed.levels.length; l++) {
          const grid = bed.levels[l]
          grid.dirty.fill(1)
          grid.bounds.fill(0x7700)
        }
      }
      debris?.refit(rebase)
      plants?.refit(rebase)
      return true
    },
    sweepLeaves(fromX, fromZ, x, z, width, visit) { return loose ? changed(loose.sweep(fromX, fromZ, x, z, width, visit)) : 0 },
    previewLeaf(id, x, z, yaw, load, out) { return loose ? loose.preview(id, x, z, yaw, load, out) : null },
    layLeaf(id, x, z, yaw, load = .05) { return !!loose && changed(loose.lay(id, x, z, yaw, load)) },
    returnLeaf(id) { return !!loose && changed(loose.giveBack(id)) },
    volume(out = bed.output) { return volume(bed, out) },
    advance, flush, publish, reset,
    update(seconds = 0) { advance(seconds); flush() },
    dispose() {
      if (disposed) return
      disposed = true
      group.removeFromParent()
      mesh.removeFromParent()
      release()
    },
  }
}

const hosts = new WeakSet()
export function install(material, hooks) {
  const names = Object.keys(hooks)
  const descriptors = names.map(k => Object.getOwnPropertyDescriptor(material, k))
  let live = true
  function detach() {
    if (!live) return
    live = false
    hosts.delete(material)
    for (let i = 0; i < names.length; i++) {
      if (descriptors[i]) Object.defineProperty(material, names[i], descriptors[i])
      else delete material[names[i]]
    }
    material.needsUpdate = true
  }
  hosts.add(material)
  try {
    Object.assign(material, hooks)
    material.needsUpdate = true
    return detach
  } catch (error) {
    detach()
    throw error
  }
}
