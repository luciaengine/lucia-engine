import { build as crossings } from './crossings/index.js'
import { buildShoreRamp } from './crossings/shore-ramp.js'
import { buildRevetment } from './crossings/revetment.js'
import { buildCulvert } from './crossings/culvert.js'
import { buildTimberBridge } from './crossings/timber-bridge.js'
import { buildPlaza } from './paths/plaza.js'
import { buildVault } from './crossings/vault.js'
import { buildLabyrinth } from './stonecraft/labyrinth.js'
import { buildBondedWall } from './stonecraft/bonded-wall.js'
import { buildGazebo } from './workshop/gazebo.js'
import { buildStonePath } from './stonecraft/stone-path.js'
import { buildPlayFrame } from './workshop/play-frame.js'
import { buildShelter } from './workshop/shelter.js'
import { buildGreenhouse } from './workshop/greenhouse.js'
import { buildQuay } from './river/quay.js'
import { buildLandingStage } from './river/landing-stage.js'
import { buildWeir } from './river/weir.js'
import { buildFishWeir } from './river/fish-weir.js'
import { buildRuinBridge } from './river/ruin-bridge.js'
import { buildCapital } from './remains/capital.js'
import { buildDrum } from './remains/drum.js'
import { buildEntablature } from './remains/entablature.js'
import { buildHouseHoist } from './machines/house-hoist.js'
import { buildLineShaft } from './machines/line-shaft.js'
import { buildTreadwheel } from './machines/treadwheel.js'
import { buildSpringer } from './remains/springer.js'
import { buildShipMill } from './river/ship-mill.js'
import { buildWaterMill } from './workshop/water-mill.js'
import { build as wildwood } from './wildwood/index.js'
import { build as stonecraft } from './stonecraft/index.js'
import { bedEdge } from './workshop/yard.js'
import { build as vines } from './homestead/vines.js'
import { build as rotunda } from './stonecraft/rotunda.js'
import { buildBasin } from './stonecraft/basin.js'
import { buildRadialSteps } from './stonecraft/radial-steps.js'
import { build as terraceStairs } from './stonecraft/stairs.js'
import { build as portal } from './homestead/portal.js'
import { buildArborGate } from './homestead/arbor-gate.js'
import { build as estate } from './homestead/estate.js'
import { build as yardFence } from './homestead/fence.js'
import { Box3 } from 'three'
import { axes, build as workshop } from './workshop/index.js'
import { build as timber } from './timber/index.js'
import { build as fences } from './fences/index.js'
import { build as paths } from './paths/index.js'
import { buildRoad } from './paths/road.js'
import { buildJunction } from './paths/junction.js'
import { buildRoundabout } from './paths/roundabout.js'
import { buildDriveway } from './paths/driveway.js'
import { buildDrain } from './paths/drain.js'
import { build as stone } from './stone/index.js'
import { readSite } from './terrain/site.js'
import { compactAttributes, indexMembers } from './compact.js'
import { ownMaterial, releaseMaterials } from './resources.js'

const factories = new Map()
for (const [factory, names] of [
  [workshop, axes],
  [rotunda, ['rotunda']],
  [buildBasin, ['basin']],
  [buildRadialSteps, ['radialSteps']],
  [terraceStairs, ['terraceStairs']],
  [portal, ['gardenPortal']],
  [buildArborGate, ['arborGate']],
  [estate, ['estateFence']],
  [yardFence, ['yardFence']],
  [vines, ['vineArbor','wireTrellis']],
  [bedEdge, ['bedEdge']],
  [stonecraft, ['arcade','vineyardWall','balustrade','terraceRail','dryStone','gabion','boulders','polygonal','courtWall']],
  [wildwood, ['deadHedge','wattle','hurdle','livingWillow','fascine']],
  [crossings, ['archBridge','suspensionBridge','steppingLogs','ropeRail']],
  [buildShoreRamp, ['shoreRamp']],
  [buildRevetment, ['revetment']],
  [buildCulvert, ['culvert']],
  [buildTimberBridge, ['timberBridge']],
  [buildPlaza, ['plaza']],
  [buildVault, ['vault']],
  [buildLabyrinth, ['labyrinth']],
  [buildBondedWall, ['bondedWall']],
  [buildGazebo, ['gazebo']],
  [buildStonePath, ['stonePath']],
  [buildPlayFrame, ['playFrame']],
  [buildShelter, ['shelter']],
  [buildGreenhouse, ['greenhouse']],
  [buildWaterMill, ['waterMill']],
  [timber, ['pergola','trellis','boardwalk','stairs']],
  [stone, ['wall','paving','stoneStairs','platform','ramp','hillside']],
  [paths, ['stepping','edging']],
  [buildRoad, ['road']],
  [buildJunction, ['roadJunction']],
  [buildRoundabout, ['roundabout']],
  [buildDriveway, ['driveway']],
  [buildDrain, ['drain']],
  [fences, ['worm','stake','post-rail','skigard','hybrid','chestnut','palisade',
    'picket','pointed','privacy','ranch','rope','cross','horizontal','hedge']],
  [buildShipMill, ['shipMill']],
  [buildRuinBridge, ['ruinBridge']],
  [buildQuay, ['quay']],
  [buildLandingStage, ['landingStage']],
  [buildWeir, ['weir']],
  [buildFishWeir, ['fishWeir']],
  [buildCapital, ['fallenCapital']],
  [buildDrum, ['columnDrum']],
  [buildEntablature, ['entablature']],
  [buildSpringer, ['archSpringer']],
  [buildTreadwheel, ['treadwheelCrane']],
  [buildLineShaft, ['lineShaft']],
  [buildHouseHoist, ['houseHoist']]
]) for (const name of names) factories.set(name, factory)
export const kinds = Object.freeze([...factories.keys()])

const threeLevels = new Set([buildCapital, buildDrum, buildEntablature, buildSpringer, buildTreadwheel, buildLineShaft, buildHouseHoist])
const standard = Object.freeze(['full', 'low'])
const extended = Object.freeze(['full', 'medium', 'low'])
export const detailLevels = kind => threeLevels.has(factories.get(kind)) ? extended : standard

function pathOf(points) {
  if (!Array.isArray(points) || points.length < 2 || points.length > 3000)
    throw new RangeError('Supply 2 to 3000 path points.')
  const path = []
  let length = 0
  for (const point of points) {
    const { x, z } = point ?? {}
    if (!Number.isFinite(x) || !Number.isFinite(z) || Math.max(Math.abs(x),Math.abs(z)) > 1e5)
      throw new TypeError('Use finite local x and z coordinates within 100 km of the origin.')
    if (path.length) {
      const prev = path.at(-1)
      const step = Math.hypot(x - prev.x, z - prev.z)
      if (step < 1e-5) continue
      length += step
    }
    path.push({x,z})
  }
  if (length < .5 - 1e-8 || length > 100.000001) throw new RangeError('Draw a path between 0.5 and 100 m long.')
  return {path, length}
}

const panelKinds = new Set(['picket','pointed','privacy','ranch','rope','cross','horizontal'])
function settingsFor(kind, options) {
  const settings = {...options}
  if(settings.detail!==undefined&&!detailLevels(kind).includes(settings.detail))
    throw new TypeError('Expected '+detailLevels(kind).join(' or ')+' detail.')
  for (const [key,value] of Object.entries(settings)) {
    if (value === undefined) continue
    if (typeof value === 'number' && !Number.isFinite(value))
      throw new TypeError('Expected a finite value for '+key+'.')
    if (kind==='estateFence' && key==='plinth' && !Number.isFinite(value)) throw new TypeError('Expected a number for plinth.')
    if (['columns','sill','wings','railBay','openingHeight','shallowDepth','copingWidth','progress','headroom','depth','radius','ribs','bays','fill','sag','startY','endY','stoneSize','meshSize','batter','towerHeight','ropeDiameter','heightVariation','wireDiameter','standOff','capOverhang','gateAt','secondAngle','width','height','bay','spacing','gap','plankWidth','targetRiser','postWidth','picketWidth',
      'blockLength','slabLength','gateWidth','diameter','courseHeight','rise','deckRise','plankGap',
      'openingWidth','lattice','plinthHeight','trellisHeight','rows','layers','railCount','steps','seed',
      'railingHeight','density','direction','transition','spread','gateAngle','sizeVariation','scatter','growth','trim'].includes(key)
      && !Number.isFinite(value)) throw new TypeError('Expected a number for '+key+'.')
  }
  if (settings.seed !== undefined && (!Number.isInteger(settings.seed)||settings.seed<0||settings.seed>0xffffffff))
    throw new RangeError('Use an unsigned 32-bit seed.')
  if(panelKinds.has(kind) && settings.gate && !settings.openings) {
    const angle=settings.gateAngle ?? 0
    settings.openings=[{widthM:settings.gateWidth??1.25,leafMode:angle===0?'closed':'open',swingDeg:angle}]
  }
  return settings
}

/** Coordinates are local metres, Y up. This entry point owns no scene, canvas or render loop. */
export function buildStructure(kind, points, options = {}, terrain) {
  if (!factories.has(kind)) throw new RangeError('Unknown structure kind. See kinds for the list.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Expected an options object.')
  const {path, length} = pathOf(points)
  const site = readSite(terrain)
  const settings = settingsFor(kind,options)
  const factory = factories.get(kind)
  const { group, plan:raw } = factory(kind, path, settings, terrain === undefined ? undefined : site.ground,
    typeof terrain === 'object' ? site : undefined)
  const plan = {...raw,kind}
  plan.parts = raw.parts.map((part,index) => {
    if (part.id && part.material) return part
    return {...part, id:part.id ?? part.name ?? part.role+'-'+index,
      material: part.material ?? (factories.get(kind)===stone||factories.get(kind)===paths?'stone':undefined)}
  })
  const geometries = new Set(), materials = new Set()
  let triangles = 0, vertices = 0, batches = 0
  group.traverse(mesh => {
    if (!mesh.isMesh) return
    const g = mesh.geometry
    if (!geometries.has(g)) {
      // The factory has finished applying wear, moisture and per-member tint.
      // Reposing a leaf must agree with rotating the original normals. The
      // surveyed masonry arch and coping also expose precise unit normals.
      const hinged = plan.gates?.some(gate => gate.leaves) && mesh.name !== 'stone'
      // The cover rig copies each slat's colour into a Float32 instance.
      if (mesh.name !== 'cover') compactAttributes(g, hinged || plan.arch || plan.copingStyle === 'flat')
      if (!g.index && mesh.name === 'metal' && (kind === 'gabion' || kind === 'rotunda'))
        indexMembers(g, plan.parts.filter(p => p.material === mesh.name))
      geometries.add(g)
    }
    ownMaterial(mesh, materials)
    triangles += (g.index?.count ?? g.attributes.position.count) / 3
    vertices += g.attributes.position.count
    batches++
  })
  let released = false
  function dispose() {
    if (released) return
    released = true
    group.removeFromParent()
    for (const g of geometries) g.dispose()
    releaseMaterials(materials)
  }
  const bounds = new Box3().setFromObject(group)
  if (!triangles || bounds.isEmpty() || ![...bounds.min,...bounds.max].every(Number.isFinite)) {
    dispose()
    throw new RangeError('The path produced no usable geometry. Check its length and dimensions.')
  }
  const stats = {triangles, vertices, batches, members:plan.parts?.length ?? 0, pathLength:length}
  if (!group.userData?.animated && !group.userData?.rig) {
    group.userData.staticSubtree = true
    group.userData.staticShadow = true
  }
  return {group, plan, stats, bounds, dispose}
}
