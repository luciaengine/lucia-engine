import { shadeGeometry } from './shader/bake.js'
import { seasonalClusters } from './plants/seasonal-clusters.js'
import { fruitRate, growFruit, treeFruit } from './plants/tree-fruit.js'
import { surfaces } from './plants/surfaces.js'
import { nativeLeaf } from './plants/native-leaves.js'
import { growThorns, peelBark } from './peeling.js'
import { shaftRadius, shaftTint } from './plants/countries/new-zealand/forest-models.js'
import { leafRecorder } from './leaf-transforms.js'
import { coarse, customOrgan, organShape } from './designer.js'
import { conditionShape, fracture, deposit, topple } from './conditions.js'
import { pieceFrame } from './branch-pieces.js'
import { cordShape, cordShare } from './cords.js'
import { barkPainter } from './bark-colours.js'
import { growSketch, strokeCurve } from './branch-growth.js'
import { attachPlants } from './attachments.js'
import { pruneVolume, nearCut } from './pruning.js'
import { growNature } from './nature/geometry.js'
import { growFern } from './plants/fern-geometry.js'
import { growTussock } from './plants/tussock.js'
import { growCrop } from './plants/crop-geometry.js'
import { rockGeometry } from './rocks/geometry.js'
import { isMineral } from './rocks/minerals/catalog.js'
import { isLandform } from './rocks/landforms/catalog.js'
import { landformGeometry } from './rocks/landforms/mesh.js'
import { mineralGeometry } from './rocks/minerals/geometry.js'
import { cutChart, cutEnds, cutLevel, lopped } from './cut-wood.js'
import { pickLeaves, saw } from './saw.js'
import { growthParameters } from './growth.js'
import { heightResponse } from './height.js'
import { fronds, featherFrond } from './plants/fronds.js'
import { cardRows, growFrondCard, isFan, isFrond } from './plants/frond-cards.js'
import { growTreeFern } from './plants/countries/new-zealand/tree-ferns.js'
import { countryTrees } from './plants/countries/index.js'
import { bendBlade, coastCrowns, coastShrubHabits } from './plants/countries/new-zealand/coast-models.js'
import { evergreenPresets } from './plants/evergreens.js'
import { broadleaves } from './plants/broadleaves.js'
import { branchCardTiles, placedCardTiles, gumSprayScale, sprayWidth } from './plants/gum-spray.js'
import { boughLength, bushBlade, shareStem, shootEdge, shrubBlade, wholeBranch } from './plants/shrub-shoot.js'
import {
  australianCrowns,
  boleRadius,
  eucalypts,
  gumBlossom,
  scaffold,
} from './plants/australian-trees.js'
import { branchReach, crownDome, crownShell, woodlandCrowns } from './plants/woodlands.js'
import { detailCanopy } from './canopy.js'
import { ropeRoots } from './plants/countries/new-zealand/giants-models.js'
import { flowerScale, treeFlower } from './tree-flowers.js'
import { flowerSpan } from './tree-flower-geometry.js'
import { seasonalRecipe } from './phenology.js'
import { autumnLeaves } from './autumn.js'
import { growFlowers } from './plants/flowers.js'
import { growCards, emptyBark } from './plants/cards.js'
import { cover, floweringShape, plantKind, shrubs, isCard, isPatchMesh, isTreeMesh, placesCards, usesBranchCards } from './plants/catalog.js'
import { cane } from './plants/woody-shoots.js'
import { woodyLeaves } from './plants/woody.js'
import { shrubStem } from './plants/shrub.js'
import * as T from 'three'
import { montereyBranch } from './monterey.js'
import { fitJunction, junction } from './junction.js'
import { noiseSource } from './noise.js'
import { barkField, barkSettings } from './bark.js'
import { supportsSurfaceRoots, surfaceRoots } from './surface-roots.js'
import { finAt, finColumn, skirtTrunk, spikeTrunk, swellings } from './trunk-base.js'
import { createRootSite } from './root-site.js'
import { growSiteRoots, seatCollar, seatSpecialRoot } from './root-growth.js'
import { foliageProfile } from './foliage.js'
import { roundNormals } from './leaf-rounding.js'
import { branchTiers, shootLayout, shootLength } from './shoot-layout.js'
import { presets, random, rules } from './rules.js'
const V = T.Vector3,
  up = new V(0, 1, 0),
  forward = new V(0, 0, 1),
  // Colour of a vertex that a later pass fills in.
  unset = new T.Color(0, 1, 0),
  { sin, cos, PI, pow, abs, max, min } = Math
const radial = (a) => new V(cos(a), 0, sin(a))
const samplePath = (points, t) => {
  const x = t * (points.length - 1),
    i = min(points.length - 2, Math.floor(x))
  return points[i].clone().lerp(points[i + 1], x - i)
}
// Generic limb taper used when capping child radii so tip forks never outgrow
// the parent at the attach point. Trunk bole specials are intentionally omitted.
function taperRadius(base, t, level, tip = 0.027) {
  const collar = level && level < 3 ? 1 + 0.28 * Math.exp(-t * 15) : 1
  const tipFloor = max(0, min(1, tip))
  return base * collar * (tipFloor + (1 - tipFloor) * pow(1 - t, level ? 0.86 : 0.76))
}
// Levels 1–2 mesh with collar 1.28 at t=0. Cap the child base argument so the
// first ring stays ≤ fraction of the parent's smooth radius at the attach.
function childOriginCap(parentAt, fraction = 0.9) {
  return (parentAt * fraction) / 1.28
}
// These loops visit every vertex. As small functions of their own they compile
// to tight code, which they do not inside the closure of a whole tree.
const voxels = 48,
  layer = voxels * voxels
const voxel = (v, h, shift) => min(voxels - 1, max(0, Math.floor(((v / h + shift) * voxels) / 1.7)))
const voxelAt = (a, i, h) => voxel(a[i], h, 0.85) + voxels * voxel(a[i + 2], h, 0.85) + layer * voxel(a[i + 1], h, 0.08)
// `spread` can put the weight of a blade somewhere other than on its first vertex.
function canopyDensity(pos, end, stride, h, weight, spread) {
  const vox = new Float32Array(voxels ** 3)
  for (let i = 0; i < end; i += stride)
    if (!spread || !spread(vox, i)) vox[voxelAt(pos, i, h)] += weight
  for (let y = voxels - 2; y >= 0; y--)
    for (let z = 1; z < voxels - 1; z++)
      for (let x = 1; x < voxels - 1; x++) {
        const i = x + z * voxels + y * layer,
          j = i + layer
        vox[i] += 0.86 * (vox[j] * 0.4 + 0.15 * (vox[j - 1] + vox[j + 1] + vox[j - voxels] + vox[j + voxels]))
      }
  return vox
}
function shadeCanopy(pos, tint, end, vox, h, native, strength = 1) {
  for (let i = 0; i < end; i += 3) {
    const ao = 0.18 + 0.82 * Math.exp(-vox[voxelAt(pos, i, h)] * 1.28)
    const usual = native ? 0.48 + 0.52 * ao : ao
    const shade = strength === 1 ? usual : usual ** strength
    tint[i] *= shade
    tint[i + 1] *= shade
    tint[i + 2] *= shade
  }
}
// Write floats directly into resizable buffers, avoiding boxed JS arrays and
// the final double-to-float copy on dense canopies.
class Batch {
  count = 0
  triangles = 0
  constructor(capacity) {
    this.capacity = capacity
    this.pos = new Float32Array(capacity * 3)
    this.nor = new Float32Array(capacity * 3)
    this.tint = new Float32Array(capacity * 3)
    this.uv = new Float32Array(capacity * 2)
    this.idx = new Uint32Array(capacity * 6)
  }
  reserve(capacity) {
    if (capacity > this.capacity) {
      for (const key of ['pos', 'nor', 'tint', 'uv', 'idx']) {
        const old = this[key]
        this[key] = new old.constructor((old.length / this.capacity) * capacity)
        this[key].set(old)
      }
      this.capacity = capacity
    }
  }
  vertex(p, n, u, v, c) {
    if (this.count === this.capacity) this.reserve(this.capacity * 2)
    const i = this.count++
    const o = i * 3, { pos, nor, tint } = this
    pos[o] = p.x
    pos[o + 1] = p.y
    pos[o + 2] = p.z
    nor[o] = n.x
    nor[o + 1] = n.y
    nor[o + 2] = n.z
    tint[o] = c.r
    tint[o + 1] = c.g
    tint[o + 2] = c.b
    this.uv[i * 2] = u
    this.uv[i * 2 + 1] = v
  }
  quad(a, b, c, d) {
    let i = this.triangles * 3
    this.idx[i++] = a
    this.idx[i++] = b
    this.idx[i++] = c
    this.idx[i++] = a
    this.idx[i++] = c
    this.idx[i] = d
    this.triangles += 2
  }
  tri(a, b, c) {
    let i = this.triangles * 3
    this.idx[i++] = a
    this.idx[i++] = b
    this.idx[i] = c
    this.triangles += 1
  }
  geometry() {
    const g = new T.BufferGeometry()
    for (const [key, arr, n] of [
      ['position', this.pos, 3],
      ['normal', this.nor, 3],
      ['color', this.tint, 3],
      ['uv', this.uv, 2],
    ]) {
      g.setAttribute(key, new T.BufferAttribute(arr.slice(0, this.count * n), n))
    }
    const sub = this.idx.subarray(0, this.triangles * 3)
    g.setIndex(new T.BufferAttribute(this.count < 65535 ? new Uint16Array(sub) : sub.slice(), 1))
    if (this.triangles) g.computeBoundingSphere()
    return g
  }
}
function specimen(recipe) {
  const p = { ...recipe }
  if (p.habit === 'sapling') {
    p.height *= 0.63
    p.radius *= 0.38
    p.bend *= 0.48
    p.spread *= 0.68
    p.flare *= 0.4
    p.lift = Math.min(1, p.lift + 0.16)
    p.branches = Math.max(5, Math.round(p.branches * 0.58))
    p.forks = Math.max(3, p.forks - 2)
    p.leafSize *= 1.15
  } else if (p.habit === 'old') {
    p.radius *= 1.43
    p.spread *= 1.14
    p.bend *= 1.36
    p.twist *= 1.22
    p.flare *= 1.35
    p.density *= 0.78
    p.irregularity = Math.max(0.82, p.irregularity)
  } else if (p.habit === 'windswept') {
    if (p.species === 'Monterey Cypress') p.coastalExposure = Math.min(1, p.coastalExposure * 1.18)
    else p.lean += 0.23
    p.lift *= 0.68
    p.irregularity *= 1.3
  }
  if (!plantKind[p.species]) conditionShape(p)
  if (shrubs[p.species]) {
    if (p.variant === 'compact') p.height *= 0.79
    if (p.variant === 'spreading') p.height *= 0.84
    if (p.species === 'Bigleaf Hydrangea') p.leafSize *= 1.85
    if (p.species === 'King Protea') p.leafSize *= 1.42
  }
  return p
}
export function cardGeometry(recipe) {
  return growCards(recipe, new Batch(1), new Batch(16), random(recipe.seed))
}
export function lightCrop(recipe) {
  return { wood: emptyBark(new Batch(1)), ...growCrop(recipe, new Batch(8192), random(recipe.seed), true) }
}
const patchGrowers = { flower: growFlowers, crop: growCrop, fern: growFern, grass: growTussock }
export function grow(input = {}) {
  const recipe = seasonalRecipe(rules(input))
  const result = growBase(recipe)
  return recipe.shader ? shadeGeometry(recipe.shader, result) : result
}
function growBase(recipe) {
  if (recipe.asset === 'nature')
    return { wood: emptyBark(new Batch(1)), ...growNature(recipe, new Batch(8192), random(recipe.seed)) }
  if (recipe.asset === 'rock')
    return { wood: (isMineral(recipe.species) ? mineralGeometry : isLandform(recipe.species) ? landformGeometry : rockGeometry)(recipe), foliage: new Batch(1).geometry(), leaves: 0 }
  if (isPatchMesh(recipe)) {
    const draw = cover[recipe.species]?.tuft ? growFlowers : patchGrowers[plantKind[recipe.species]]
    return {
      wood: emptyBark(new Batch(1)),
      ...draw(recipe, new Batch(8192), random(recipe.seed)),
    }
  }
  if (isCard(recipe.species)) return cardGeometry(recipe)
  const p = specimen(growthParameters(recipe))
  if (p.vigour && p.vigour !== 1) {
    p.height *= p.vigour
    p.radius *= p.vigour
    p.leafSize /= Math.sqrt(p.vigour)
  }
  // The whole tree grows before it is cut, so the wood below stays the same.
  const cut = cutLevel(p)
  const clipped = p.heightCap || p.widthCap || p.depthCap
  const drawnTrunk = p.branchSketch?.trunk
  if (drawnTrunk) p.radius *= drawnTrunk.width
  const sketchAxes = p.branchSketch ? [] : null
  const cards = usesBranchCards(p) && p.density > 0 && p.season?.leafFrac !== 0
  const boughs = cards && wholeBranch(p)
  const form = p.habit === 'pollarded' ? null : australianCrowns[p.species]
  const gumCrown = !drawnTrunk && !!form?.adultLength
  const shedding = ['ribbon', 'spotted', 'smooth', 'satin', 'mottled', 'lace', 'scribbly'].includes(p.barkType)
  const gumRadius = (radius, t, level, endRatio = 0) => {
    const collar = level < 3 ? 1 + 0.28 * Math.exp(-t * 15) : 1
    const floor = max(0.01, min(0.5, p.tipRadius ?? 0.027))
    const taper = floor + (1 - floor) * pow(1 - t, level === 1 ? 1.12 : level === 2 ? 1.28 : 1.45)
    return radius * (endRatio + (1 - endRatio) * collar * taper)
  }
  const site = p.rootSite && createRootSite(p.rootSite)
  if (site) {
    site.extent = 0
    if (!site.props.length && !p.rootSite.ground) site.rootBuds = []
  }
  const grounded = !!site || supportsSurfaceRoots(p.species, p.habit)
  const babul = p.species === 'Babul'
  const jujube = p.species === 'Ber Tree'
  const hingot = p.species === 'Hingot'
  const zigzag = p.species === 'Ber' || p.species === 'Gugal' || coastShrubHabits[p.species]?.zigzag
  let rng = random(p.seed),
    leafRand = random(p.seed + 893)
  const r = () => rng() * 2 - 1,
    j = () => leafRand() * 2 - 1
  const h = p.height,
    wood = new Batch(32768),
    foliage = new Batch(min(262144, max(512, Math.ceil(p.branches * p.forks * p.density * 600)))),
    crownForm = woodlandCrowns[p.species],
    broadleaf = broadleaves[p.species]?.crown,
    spruce =
      crownForm?.spire ||
      [
        'Mexican Weeping Pine',
        'Siberian Fir',
        'Blue Spruce',
        'Norway Spruce',
        'Black Spruce',
        'Douglas Fir',
      ].includes(p.species),
    pine = p.shape === 'pine'
  const scale = h / 10,
    rows = p.detail === 'closeup' ? 3 : 2
  const bands = p.barkType === 'paper' || p.barkType === 'ringed'
  // Pores and torn sheets run around the stem. Limit the drift of the grain
  // here, as it folds these marks into chevrons.
  const girdled = bands || ['satin', 'lenticel', 'scroll'].includes(p.barkType) || p.species === 'Cavanillesia platanifolia'
  const surfaceNoise = noiseSource(p.seed + 13)
  const tight = new Set(['smooth', 'satin', 'lenticel', 'fine', 'mottled', 'lace', 'spotted', 'scribbly', 'paper'])
  const surfaceRecipe = barkSettings(p)
  const nativeSkin = evergreenPresets[surfaceRecipe.species]?.barkType === p.barkType
  const relief =
    coarse.has(surfaceRecipe.barkType) || nativeSkin
      ? barkField(surfaceRecipe.barkType, surfaceNoise, p.scars, surfaceRecipe)
      : null
  const young = new T.Color(p.youngBark)
  const old = new T.Color(p.bark)
  const paintBark = p.barkColours && barkPainter(p.barkColours, p.bark, p.seed, p.height)
  for (const c of ['r', 'g', 'b']) young[c] = Math.min(5, young[c] / Math.max(0.025, old[c]))
  const skin = []
  const grids = [],
    tipCaps = [],
    tipPending = [],
    tipSources = [],
    joints = []
  let parent
  let stubStart = Infinity
  const joins = []
  // Prop roots stand in the ground with one end.
  const landings = new Map()
  // Blunt ends of lopped, broken and sawn wood show its end grain.
  const ends = cutEnds(p)
  const nextChart = ends && cutChart(p, ends)
  const blunt = lopped.has(p.habit)
  // Keep the true attachment graph. Two crossing twigs can be closer to
  // one another than to their own parent, especially on a weeping canopy.
  const paths = new WeakMap()
  const origins = new WeakMap()
  const branches = [],
    blades = [],
    regions = []
  const placements = leafRecorder()
  // A twig drawn by a card has no wood. What grows on it hangs on the branch below.
  const carriers = new WeakMap()
  let carrier
  const lastLink = () => carrier ?? { id: grids.length / 3 - 1, t: 1 }
  // Leaves stay between two heights. The edge wanders from twig to twig, or it
  // would look clipped.
  const limited = p.leafLow > 0 || p.leafHigh < 1
  const inside = (y, id) => {
    const edge = 0.05 * (((id * 0.618034) % 1) - 0.5)
    return (p.leafLow <= 0 || y > h * (p.leafLow + edge)) && (p.leafHigh >= 1 || y < h * (p.leafHigh + edge))
  }
  // Without its card a twig needs wood after all.
  const unbuilt = new WeakMap()
  function bareTwig(line) {
    const twig = unbuilt.get(line)
    if (!twig) return
    unbuilt.delete(line)
    carriers.delete(line)
    if (cropTips?.at(-1)?.base === line.at(-1)) cropTips.pop()
    const saved = rng
    rng = random(p.seed + 719 * grids.length)
    limb(...twig, line)
    rng = saved
  }
  function attachBlade(base) {
    const link = origins.get(base)
    blades.push(link?.id ?? lastLink().id, link?.t ?? lastLink().t)
  }
  const attachments = new WeakMap()
  // Part of a shared stem. Its ends know where they are on the whole one.
  function partLink({ whole, 0: base, length, [length - 1]: end }, t) {
    const from = whole && origins.get(base)
    return from && { id: from.id, t: from.t + (origins.get(end).t - from.t) * t }
  }
  function at(path, t) {
    const point = samplePath(path, t)
    origins.set(point, carriers.get(path) ?? partLink(path, t) ?? { id: paths.get(path), t })
    if (path === parent?.axisPoints) attachments.set(point, t)
    return point
  }
  let leaves = 0,
    barkFocus,
    sawn
  const cropTips =
    p.organ === 'native' && p.season?.woodyId && (p.season.flowerOpen || p.season.seedFrac) ? [] : null
  const fruiting = treeFruit(p) && { tips: [], limbs: [], wood }
  // Transport the radial frame along each limb, including through vertical bends.
  function limb(
    origin,
    delta,
    radius,
    segments,
    sides,
    level,
    arch = 0,
    endRatio = 0,
    ivory = false,
    root,
    guide,
    landing,
  ) {
    const terminal = level === 'terminal'
    if (terminal) level = 3
    const curve = p.curveRes ?? 1,
      ring = p.ringRes ?? 1
    // Only thicken the sampling of exposed support limbs. Preserve the
    // path samples, small terminal shoots and the user's ring multiplier.
    if (level === 1 && radius > 0.006 * h) sides = max(sides, rows === 3 ? 32 : 16)
    if (level === 2 && rows === 3 && radius > 0.002 * h) sides = max(sides, 16)
    const cords = p.cords?.depth && level < 3 && cordShare(radius / h) > 0 && cordShape(p.cords, p.seed + grids.length)
    if (cords && level) sides = max(sides, rows === 3 ? 72 : 44)
    // Few people see the stems behind cards of this size.
    if (boughs) sides = max(3, Math.ceil(sides * (level ? 0.35 : 0.55)))
    const usualSides = sides
    sides = max(3, Math.round(sides * ring))
    let points = guide ?? [origin]
    const rough = p.twist * (level === 0 ? 0.017 : 0.075)
    const length = delta.length(),
      phase = r() * PI
    // A vertical stem has no lateral sway in the original seeded recipe.
    const lateral = delta.clone().cross(up).normalize()
    const pathSmooth = p.trunkSmooth ?? 1
    const noiseAmt = (p.trunkNoise ?? 0) * (level === 0 ? 1 : level === 1 ? 0.35 : 0)
    const noiseScale = p.trunkNoiseScale ?? 1
    for (let i = 1; !guide && i <= segments; i++) {
      const t = i / segments,
        pt = origin.clone().addScaledVector(delta, t)
      pt.y += length * arch * sin(t * PI)
      pt.addScaledVector(lateral, length * rough * (sin(5 * t + phase) - sin(phase)) * 0.65)
      if (level && i < segments && zigzag)
        pt.addScaledVector(lateral, length * rough * (i % 2 ? 1 : -1) * (level === 3 ? 0.68 : 1.2))
      if (!level) pt.addScaledVector(radial(phase + 6 * t), length * p.bend * 0.098 * t)
      const f = (level ? 1 : p.bend) * length * rough * 0.32
      pt.addScaledVector(new V(r(), r() * 0.6, r()), f)
      if (!level) pt.x += length * (sin(8 * t + phase) - sin(phase)) * 0.022 * p.bend
      if (noiseAmt) {
        // Deterministic crooks from the limb phase — no extra RNG draws.
        const crook = length * noiseAmt * 0.085
        const u = t * noiseScale
        pt.addScaledVector(radial(phase + 11 * u), crook * sin(7 * u + phase))
        pt.addScaledVector(lateral, crook * 0.72 * (sin(13 * u + phase * 1.7) - sin(phase * 1.7)))
        pt.y += crook * 0.28 * sin(9 * u + phase * 0.6)
      }
      if (form && !root && level < 3) {
        // Change direction between forks, keeping the ends on the same
        // attachment graph for wind, growth and the lower detail meshes.
        const sway = length * form.bend * (level ? p.twist : p.bend) * sin(PI * t)
        if (!level) pt.addScaledVector(radial(phase + 3.4 * t), sway * 0.057)
        else {
          pt.addScaledVector(lateral, sway * (0.067 * sin(8 * t + phase) + 0.055))
          pt.y += sway * 0.059 * cos(phase + 9 * t)
        }
      }
      if (quadrijuga && level <= 1) {
        // Crooked scaffolds turn in more than one plane between forks.
        const bend = length * sin(PI * t) * (level ? p.twist : p.bend)
        pt.addScaledVector(radial(phase + 8 * t), bend * (level ? 0.102 : 0.084))
        pt.y += bend * sin(phase + 10 * t) * 0.058
      }
      if (coast && level <= 2) {
        // A vertical start followed by a turn towards the lee, with separate
        // bends along each scaffold. Keep both attachment points fixed.
        const curve = length * p.coastalExposure * sin(PI * t)
        pt.addScaledVector(coast, -curve * (level ? 0.072 : 0.113))
        if (level) {
          pt.y += curve * (0.074 * sin(t * 7 + phase) + 0.047 * cos(phase))
          pt.addScaledVector(lateral, curve * 0.066 * sin(t * 8 + phase))
        }
      }
      if (level === 3 && willow) pt.x += sin(t * 10 + phase) * length * 0.015
      points.push(pt)
    }
    if (root) return root(points)
    // Grow the original centreline (and advance its RNG), but not the tube.
    // Drawn strokes can address these grids, so keep their supports intact.
    if (terminal && cards && !sketchAxes) {
      carrier = origins.get(origin)
      if (carrier) carriers.set(points, carrier)
      if (cropTips && carrier && points[segments].y > p.height * .34)
        cropTips.push({ base: points[segments], branch: carrier.id })
      if (bush || limited) unbuilt.set(points, [origin, delta, radius, segments, usualSides, 3, arch, endRatio, ivory, null])
      return points
    }
    carrier = null
    // Smooth the control polygon without moving either attachment.
    // pathSmooth 0 keeps the raw crooks; 1 matches the previous Laplacian.
    if (!guide && level < 3 && pathSmooth > 0) {
      const previous = points.map((q) => q.clone())
      for (let i = 1; i < segments; i++) {
        const smoothed = previous[i]
          .clone()
          .multiplyScalar(0.48)
          .addScaledVector(previous[i - 1], 0.26)
          .addScaledVector(previous[i + 1], 0.26)
        if (pathSmooth >= 1) points[i].copy(smoothed)
        else points[i].copy(previous[i]).lerp(smoothed, pathSmooth)
      }
    }
    if (site && landing) seatSpecialRoot(site, points, landing, radius)
    if (!level) {
      // Sample the same growth curve more densely for the furrowed silhouette.
      // A shrub's root collar is less than 3% of its height. Resample
      // after growth so reducing its tessellation never changes the seed.
      if (bush) {
        segments = rows === 3 ? 16 : 8
        sides = max(3, Math.round((rows === 3 ? 28 : 16) * ring))
      } else {
        segments *= rows === 3 ? 4 : 2
        sides = max(3, Math.round((rows === 3 ? 104 : 64) * ring))
      }
      let rings
      if (pathSmooth >= 1) {
        rings = new T.CatmullRomCurve3(points).getPoints(segments)
      } else {
        // Blend linear polyline samples with Catmull–Rom for a float continuum.
        const catmull = new T.CatmullRomCurve3(points).getPoints(segments)
        const linear = []
        let total = 0
        const spans = []
        for (let i = 1; i < points.length; i++) {
          const d = points[i].distanceTo(points[i - 1])
          spans.push(d)
          total += d
        }
        for (let i = 0; i <= segments; i++) {
          const target = total * (i / segments)
          let walked = 0,
            s = 0
          while (s < spans.length - 1 && walked + spans[s] < target) walked += spans[s++]
          const span = spans[s] || 1e-6
          const u = Math.min(1, Math.max(0, (target - walked) / span))
          linear.push(points[s].clone().lerp(points[s + 1], u))
        }
        if (pathSmooth <= 0) rings = linear
        else rings = linear.map((pt, i) => pt.lerp(catmull[i], pathSmooth))
      }
      points.splice(0, points.length, ...rings)
    }
    // Tessellate after growth. Forks, pencil strokes and leaves must keep
    // their original attachment points and random stream at every resolution.
    const axisPoints = points
    // A sawn trunk spends its rings below the cut.
    const reach = cut && !level && !bush ? sawReach(axisPoints) : 1
    const finer = curve * (reach < 1 ? min(1, max(1.5 * reach, 1 / 3)) : 1)
    let samples = finer === 1 ? segments : max(2, Math.round(segments * finer))
    if (cords && cordShare(radius / h) > 0.2) {
      // Steep cords cross the rings: every cord needs several rings per turn.
      let span = 0
      for (let i = 1; i < axisPoints.length; i++) span += axisPoints[i].distanceTo(axisPoints[i - 1])
      const turns = ((reach * span) / h) * abs(p.cords.twist) * (p.cords.count + 1)
      samples = max(samples, min(240, Math.round(turns * (rows === 3 ? 20 : 11) * min(1, curve))))
    }
    if (samples !== segments || reach < 1) {
      segments = samples
      points = Array.from({ length: samples + 1 }, (_, i) => samplePath(axisPoints, (reach * i) / samples))
    }
    let axis = new V(1, 0, 0),
      distance = 0
    // Whole turns meet at the seam. Keep the grain in proportion on thin twigs.
    const circumference = 2 * PI * radius
    // A swollen bottle trunk is wider than its nominal radius for most of its height.
    const swell = !level && crownForm?.bole ? max(1, (crownForm.bole[0] + crownForm.bole[1] + crownForm.bole[2]) / 3) : 1
    const loops = max(1, Math.round((circumference * swell) / (0.91 * p.barkScale)))
    const tileHeight =
      p.barkType === 'ringed'
        ? 2.8 * p.barkScale
        : min(1.14 * p.barkScale, max(0.15, circumference * 1.6)) * (gumCrown && shedding && !level && p.barkType !== 'scribbly' ? 1.8 : 1) * (!level && p.barkType === 'rainbow' ? 2.2 : 1)
    if (!level) parent = { path: points, axisPoints, sides, wood, loops, tileHeight, plank: 0, reach }
    const attachment = level === 1 && !palm && !(site && landing) && attachments.get(origin)
    const join = attachment && junction(parent, attachment, points, radius)
    const extra = join?.extra ?? 0
    const start = wood.count
    const id = grids.length / 3
    if (join) joins.push({ id, focus: join.focus })
    if (landing) landings.set(id, landing)
    const link = origins.get(origin)
    branches.push(site && landing ? -1 : (link?.id ?? 0), link?.t ?? 0, extra)
    if (sketchAxes) sketchAxes[id] = { line: axisPoints, radius }
    paths.set(axisPoints, id)
    origins.set(axisPoints.at(-1), { id, t: 1 })
    grids.push(segments + extra, sides, level)
    // Reserve the additional rows without altering the growth path or RNG.
    for (let j = 0; j < extra; j++) {
      for (let s = 0; s <= sides; s++) {
        const a = wood.count
        wood.vertex(origin, up, 0, 0, unset)
        if (s) wood.quad(a - 1, a, a + sides + 1, a + sides)
      }
    }
    // Branches/forks/shoots use tipRadius; trunk keeps the classic near-point tip.
    const tipFloor = level ? max(0.01, min(0.5, p.tipRadius ?? 0.027)) : 0.027
    const knee = site && bald && landing === 'up'
    const swelling = !level && swellings[p.species]
    const plank =
      !level && (kapok || fig || tualang ? 1 : +(crownForm?.buttress ?? (swelling ? swelling.flutes : 0)))
    if (plank) parent.plank = plank
    // The nine root lobes of a plain flare would only notch a trunk with fins.
    const lobes = palm ? 0.07 : (p.barkType === 'lace' ? 0.17 : grounded ? 0.35 : 0.56) * max(0, 1 - 3 * plank)
    // Keep the drift of the grain a gentle wander. On a slender stem the same
    // offset in tiles is a large part of the girth and folds it into chevrons.
    const wander = 0.78 * min(1, (1.35 * radius) / tileHeight)
    for (let i = 0; i <= segments; i++) {
      const t = (reach * i) / segments
      const dir = points[min(i + 1, segments)].clone().sub(points[max(0, i - 1)])
      if (dir.lengthSq() < 1e-12) dir.set(0, 1, 0)
      else dir.normalize()
      if (i) distance += points[i].distanceTo(points[i - 1])
      if (Math.abs(axis.dot(dir)) > 0.98) axis.copy(guide && Math.abs(dir.y) > 0.9 ? forward : up)
      axis.addScaledVector(dir, -axis.dot(dir))
      if (axis.lengthSq() < 1e-12) axis.set(1, 0, 0)
      else axis.normalize()
      const other = dir.clone().cross(axis)
      if (other.lengthSq() < 1e-12) other.set(0, 0, 1)
      else other.normalize()
      const collar = level && level < 3 ? 1 + 0.28 * Math.exp(-t * 15) : 1
      let rad =
        radius *
        collar *
        (palm && !level
          ? 0.93 - 0.29 * t + 0.13 * cos(t * 8) + 0.038 * sin(t * 80)
          : tipFloor + (1 - tipFloor) * pow(1 - t, level ? 0.86 : oak ? 0.89 : 0.76))
      if (form && !level) rad = radius * boleRadius(form, p.start, t)
      if (endRatio) rad = radius * endRatio + rad * (1 - endRatio)
      if (gumCrown && level && level <= 3 && !guide && !landing)
        rad = gumRadius(radius, t, level, endRatio)
      if (knee) {
        // A flared base and irregular shoulder round off a cypress knee
        // independently of the tip radius chosen for canopy branches.
        const shoulder = 0.48 + 0.17 * sin(phase)
        const crown = max(0, (t - 0.77) / 0.23)
        rad =
          radius *
          (shoulder + (1.5 - shoulder) * (1 - t) ** 2 + 0.083 * sin(11 * t + phase)) *
          Math.sqrt(max(0.035, 1 - crown ** 2))
      }
      if (!level && date) rad = radius * (1.07 - 0.23 * t + 0.35 * t ** 10 + 0.172 * (1 - t) ** 9)
      if (!level && desertDate) rad = radius * (0.924 - 0.13 * t + 0.147 * t ** 8 + 0.18 * (1 - t) ** 8)
      if (!level && fern)
        rad = radius * (0.91 + 0.36 * (1 - t) ** 5 + (silverFern ? 0.34 : 0.57) * t ** 8)
      if (!level && feather?.bole) rad = radius * feather.bole(t)
      if (!level && fanPalm && !windmill)
        rad = radius * (1.04 - 0.28 * t + 0.149 * t ** 7 + 0.18 * (1 - t) ** 8)
      if (!level && traveller) rad = radius * (0.98 - 0.16 * t + 0.35 * t ** 5)
      if (!level && p.species === 'Coconut Palm')
        rad = radius * (0.87 - 0.22 * t + 0.36 * (1 - t) ** 8 + 0.178 * t ** 9)
      if (!level && wine) rad = radius * (1.17 - 0.21 * t - 0.37 * t ** 5)
      if (!level && waxPalm) rad = radius * (1 - 0.34 * t + 0.14 * (1 - t) ** 9 + 0.12 * t ** 12)
      if (!level && bristle) rad = radius * (1 - 0.79 * t - 0.18 * t ** 5)
      if (!level && kauri) rad = radius * (1.28 - 0.17 * t) * (1 - t ** 9)
      if (!level && royal)
        rad =
          radius *
          (0.83 +
            0.24 * sin(1.23 * PI * t) +
            0.21 * (1 - t) ** 8 -
            0.168 * T.MathUtils.smoothstep(t, 0.74, 0.84))
      if (!level && feather?.shaft) rad = radius * shaftRadius(feather.shaft, t)
      if (!level && quiver) rad = radius * (1.18 - 0.62 * t + 0.23 * (1 - t) ** 5)
      if (!level && joshua) rad = radius * (1.02 - 0.58 * t + 0.18 * (1 - t) ** 5)
      if (!level && yew) rad = radius * (1.11 - 0.95 * t ** 0.81)
      // Bottle trunks have their own radial profile, separate from the crown.
      if (!level && crownForm?.bole)
        rad = radius * branchReach({ widths: crownForm.bole }, t) * (1 - 0.98 * t ** 16)
      if (!level && grandidier) rad = radius * (1.58 - 0.34 * t) * (1 - 0.97 * t ** 18)
      if (!level && windmill) rad = radius * (0.76 + 0.29 * t + 0.04 * cos(76 * t))
      if (!level && p.species === 'Australian Boab')
        rad = radius * (1.24 + 0.61 * sin(PI * t * 1.34)) * (1 - 0.98 * t ** 8)
      if (!level && baobab)
        rad = radius * (1.75 - 0.76 * t + 0.13 * sin(PI * t * 1.9)) * (1 - 0.98 * t ** 10)
      if (!level && floss) rad = radius * (1 + 0.54 * sin(PI * min(1, t * 1.8))) * (1 - pow(t, 1.56))
      if (!level && dragon) rad = radius * (1 - 0.39 * t) * (1 - 0.97 * t ** 12)
      // Sequoias retain a thick bole well above the lowest branches.
      if (!level && p.species === 'Giant Sequoia') rad = radius * (1 - 0.97 * t ** 1.9)
      if (!level && redwood) rad = radius * (1 - 0.97 * t ** 1.35)
      if (guide && !level) rad = radius * (drawnTrunk.taper + (1 - drawnTrunk.taper) * pow(1 - t, 0.84))
      if (swelling) rad *= 1 + swelling.girth * Math.exp(-((t / swelling.reach) ** 1.6))
      if (stilts && !level) {
        // The stem fades out inside its cone of roots and is widest halfway up.
        rad *= 0.3 + 0.7 * T.MathUtils.smoothstep(t, 0.01, 0.16)
        if (p.species === 'Iriartea deltoidea') rad *= 1 + 0.42 * Math.exp(-(((t - 0.56) / 0.17) ** 2))
      }
      // A prop root spreads into the soil where it lands.
      if (landing === 'base') rad *= 1 + 0.3 * Math.exp(-t * 15)
      const flare = level ? 0 : p.flare * (palm ? 0.6 : 1) * Math.exp(-t * (bald ? 11 : 20))
      // Frame a real ring below the crown, even for leaning and swollen trunks.
      if (!level && i === min(segments, Math.round((segments * min(0.16, max(0.085, p.start * 0.6))) / reach)))
        barkFocus = [...points[i], rad * (1 + flare)]
      const c = new T.Color(),
        n = new V(),
        ring = new V()
      for (let s = 0; s <= sides; s++) {
        let a = (s * 2 * PI) / sides
        if (plank && t < 0.29) a = finColumn(a, t)
        const ca = cos(a),
          sa = sin(a),
          swell5 = sin(5 * a + 3 * t)
        n.copy(axis).multiplyScalar(ca).addScaledVector(other, sa)
        const fluting = 0.029 * sin(13 * a + 5 * t + phase) + 0.019 * sin(9 * a - 6 * t + phase)
        const ripple = level
          ? 0
          : 0.012 * sin(23 * a + sin(9 * t + phase) * 2 + sin(41 * t)) +
            0.007 * sin(29 * a + t * 25 + phase) +
            0.003 * cos(a * 44 + 12 * t)
        let k =
          (!level && (olive || cork || bristle || andean || argan)
            ? 0.16 * sin(6 * a + 12 * t) + 0.083 * cos(4 * a - 7 * t)
            : 0) +
          (bands && !level ? 0.31 : 1) * (ripple + fluting) +
          1 +
          0.056 * swell5 +
          0.035 * cos(3 * a - 2 * t) +
          (flare ? flare * (1 + lobes * cos(9 * a + 2 * t)) : 0)
        if (plank && t < 0.29) {
          // Thin buttress fins blend into the trunk above the root flare.
          // A partial value gives low, rounded flutes instead of planks.
          const { wave, reach } = finAt(a, t, phase)
          const ridge = plank * reach * pow(wave, 3 + 8 * plank)
          k += ridge * (fig ? 2.6 : 1.6 + 2.25 * p.flare) * pow(1 - t / 0.29, 2.6)
        }
        if (!level && (p.species === 'Red Tingle' || p.species === 'Yellow Tingle')) {
          const ridge = (0.5 + 0.5 * cos(6 * a + 0.48 * sin(10 * t))) ** 3
          k += p.flare * (0.53 + ridge) * max(0, 1 - t * 3.5) ** 2
        }
        if (!level && (yew || coast || cypress))
          k += (yew ? 0.149 : 0.064) * sin(8 * a + 1.57 * t + 0.31 * sin(13 * t)) * (1 - 0.6 * t)
        // It parts into a few uneven ridges there, as its own roots take hold.
        if (landing === 'base') k += (0.24 * cos(3 * a + phase) + 0.15 * cos(5 * a - 2 * phase)) * Math.exp(-t * 9)
        const cord = cords && cords(a, distance / h, cordShare(rad / h))
        if (cord) k += cord.out
        const b = wood.count
        let u = (s / sides) * loops + phase
        // The grain follows the cords.
        if (cord) u += (p.cords.twist * loops * distance) / h
        let v = distance / tileHeight + phase
        if (landing === 'down' && p.barkType === 'ringed') v = 0.03 + distance / (tileHeight * 15)
        // The sheaths of a crownshaft show their long fibres and no leaf scars.
        if (!level && feather?.shaft && t > feather.shaft.from) v = Math.floor(v) + 0.5 + 0.1 * t
        let reliefOffset = 0
        let stain = 0
        if (!level) {
          // Drift the grain over successive tiles without opening the UV seam.
          const drift = surfaceNoise.noise(s / sides, t, 5, 11) - 0.5
          u += 0.12 * drift + 0.14 * sin(9 * t + phase)
          // Turn smooth gum bark a little with height, so that its patches do
          // not stack above each other as regular rings.
          if (gumCrown && shedding && p.barkType !== 'scribbly') u += (0.27 * distance) / tileHeight + 0.11 * sin(23 * t + 2 * phase)
          v += (girdled ? 0.055 : wander) * (0.16 * drift + 0.073 * cos(3 * a + 4 * t))
          if (relief) {
            const sample = relief(u, v)
            reliefOffset =
              min(0.019 * p.barkScale, rad * 0.065) * sample.relief * (p.barkDevelopment ?? 1)
          }
          stain = surfaceNoise.noise(s / sides, t, 8, 6) - 0.5
        }
        const upper =
          p.barkTransition < 1
            ? T.MathUtils.smoothstep(
                points[i].y / h + 0.062 * stain,
                p.barkTransition - 0.052,
                p.barkTransition + 0.074,
              )
            : 0
        const age = Math.max(upper, Math.min(1, (level + t) * 0.44) * p.twigSmooth)
        skin[b] = age
        reliefOffset *= 1 - age
        const split =
          !level && p.habit === 'lightning'
            ? max(
                0,
                1 -
                  Math.abs(
                    Math.atan2(
                      sin(a + 1.27 + 0.28 * sin(t * 13) + 0.13 * sin(t * 59)),
                      cos(a + 1.27 + 0.28 * sin(t * 13) + 0.13 * sin(t * 59)),
                    ),
                  ) /
                    0.24,
              )
            : 0
        ring.copy(points[i]).addScaledVector(n, (k - 0.42 * split) * rad + reliefOffset)
        // The foot of a leaning stem still sits level with the ground, and its
        // buttresses run out along it instead of tilting with the bole.
        if (!level && t < 0.29)
          ring.y -= n.y * rad * (max(0, k - 1) + min(k, 1) * (1 - T.MathUtils.smoothstep(t, 0, 0.12)))
        if (site && !level) seatCollar(site, ring, t, p.radius, h)
        else if (site && landing && i === (landing === 'down' ? segments : 0)) {
          // Seat the full footprint of an oblique root on a grade. Avoid
          // stretching a ring through the drop at an exposed cliff edge.
          const ground = site.height(ring.x, ring.z)
          ring.y = min(ring.y, max(ground - radius * 0.06, points[i].y - 1.6 * radius))
        } else if (grounded && !level && !i) ring.y = 0
        else if (!(site && landing) && p.habit !== 'uprooted') ring.y = Math.max(0, ring.y)
        // Measure weathering above the local surface. World Y may be
        // negative on a downhill root or positive at an uphill knee.
        const clearance =
          site && (landing || (!level && t < 0.4))
            ? max(0, ring.y - site.height(ring.x, ring.z))
            : ring.y
        // Swollen stems store water in dry, sunny places and stay clean.
        const damp = (crownForm?.bole ? 0.25 : 1) * p.weathering * max(0, 1 - clearance / (h * 0.21))
        const moss = damp ? damp * (0.6 + 0.4 * sin(a * 4 + phase + t * 15)) : 0
        const ao = (0.6 + 0.4 * min(1, t * 7)) * (0.68 + 0.32 * min(1, clearance / (0.06 * h)))
        const tint = ao * (1 + stain * 0.49) * (cord ? cord.light : 1)
        c.setRGB(tint * (1 - 0.52 * moss), tint * (1 + 0.09 * moss), tint * (1 - 0.45 * moss))
        // Prop roots are browner than the ringed stem that they carry.
        if (landing === 'down' && p.barkType === 'ringed') c.multiply(new T.Color(0.72, 0.56, 0.45))
        if (age > 0) {
          const share = upper > 0.001 ? 1 : 0.38
          c.r *= 1 + (young.r - 1) * age * share
          c.g *= 1 + (young.g - 1) * age * share
          c.b *= 1 + (young.b - 1) * age * share
        }
        if (paintBark) {
          // Patches run along each limb and wind with its cords.
          const turn = a + (cord ? (p.cords.twist * 2 * PI * distance) / h : 0)
          paintBark(c, ring, [cos(turn) * rad + 7.3 * phase, distance + 3.1 * phase, sin(turn) * rad])
        }
        if (split > 0.04) c.setRGB(1.64, 1.24, 0.56).multiplyScalar(split > 0.76 ? 0.096 : 1)
        if (ivory) c.setRGB(8.6, 9.1, 9).multiplyScalar(0.56 + 0.44 * t)
        if (p.habit === 'charred')
          c.multiplyScalar(0.59 + 0.31 * cos(a * 8 + t * 7) + 0.18 * sin(t * 93))
        if (royal && !level && t > 0.86) c.multiply(new T.Color(0.37, 0.73, 0.23))
        if (!level && feather?.shaft) shaftTint(c, feather.shaft, t, a)
        const slope =
          0.12 * swell5 +
          0.1 * cos(13 * a + 5 * t + phase) +
          (cord ? cord.slope : 0) +
          (flare ? flare * 0.39 * sin(9 * a + 2 * t) : 0)
        n.addScaledVector(axis, -slope * sa)
          .addScaledVector(other, slope * ca)
          .addScaledVector(dir, knee ? 0.12 + 2.5 * t ** 10 : level ? 0.05 : 0.065 + flare * 0.38)
          .normalize()
        wood.vertex(ring, n, u, v, c)
        if (i && s) {
          const a = b - sides - 2
          wood.quad(a, a + 1, b, b - 1)
        }
      }
    }
    // Reuse the last ring for the side strip. Tip caps are duplicated after
    // every grid so planar UVs do not stretch the final bark band.
    const open = !landing && !knee && (id >= stubStart || (level ? tipFloor > 0.1 || (blunt && level < 3 && endRatio > 0.45)
      : p.habit === 'pollarded' && !palm && !bush))
    if (open || (level && (knee || tipFloor > 0.027))) {
      tipCaps[id] = open ? 2 : 1
      const rim = start + (extra + segments) * (sides + 1)
      const tipDir = points[segments].clone().sub(points[max(0, segments - 1)])
      if (tipDir.lengthSq() < 1e-12) tipDir.set(0, 1, 0)
      else tipDir.normalize()
      let tipU = axis.clone().addScaledVector(tipDir, -axis.dot(tipDir))
      if (tipU.lengthSq() < 1e-12) {
        tipU.set(1, 0, 0).addScaledVector(tipDir, -tipDir.x)
        if (tipU.lengthSq() < 1e-12) tipU.set(0, 0, 1)
      }
      tipU.normalize()
      const tipV = tipDir.clone().cross(tipU)
      if (tipV.lengthSq() < 1e-12) tipV.set(0, 1, 0)
      else tipV.normalize()
      tipPending.push({
        id,
        rim,
        sides,
        tipDir,
        tipU,
        tipV,
        center: points[segments],
        phase,
        tileHeight,
        cut: open && (level ? 'limb' : 'trunk'),
      })
    }
    if (!level) skirtTrunk(parent, radius, 0.91 * p.barkScale, tileHeight, joints, tight.has(surfaceRecipe.barkType))
    if (join) fitJunction(join, start, sides, points, tileHeight, joints)
    if (cropTips && level >= 1 && axisPoints.at(-1).y > p.height * .34)
      cropTips.push({ base: axisPoints.at(-1), branch: id })
    if (fruiting && !landing && id < stubStart && !sawn) {
      if (level >= 2) fruiting.tips.push({ base: axisPoints.at(-1), branch: id })
      else fruiting.limbs.push({ branch: id, start: start + extra * (sides + 1), sides, segments, path: points })
    }
    return axisPoints
  }
  // A vertex of bare wood reads the atlas of cut ends in place of the bark.
  function endGrain(i, [u, v]) {
    wood.uv[2 * i] = u
    wood.uv[2 * i + 1] = v
    joints.push(i, u, v, -1)
    skin[i] = 0
  }
  // The last limb is a torn splinter. Its fibres are strips of the end grain
  // along the rings, where the grain runs lengthwise.
  function splinter() {
    const [rows, sides] = grids.slice(-3),
      chart = nextChart(false),
      first = wood.count - (rows + 1) * (sides + 1)
    for (let i = first; i < wood.count; i++) {
      const s = (i - first) % (sides + 1),
        along = (i - first - s) / (sides + 1) / rows
      endGrain(i, chart(0.8 * along, 0.5 + 0.3 * Math.abs((2 * s) / sides - 1)))
      wood.tint.fill(0.7 + 0.3 * along, 3 * i, 3 * i + 3)
    }
  }
  const bristle = p.species === 'Great Basin Bristlecone Pine',
    swiss = p.species === 'Swiss Stone Pine',
    rhodo = p.species === 'Himalayan Rhododendron',
    mountainBirch = p.species === 'Mountain Birch',
    quadrijuga = p.species === 'Polylepis' || p.species.startsWith('Polylepis '),
    andean = p.species === 'Andean Polylepis' || quadrijuga,
    waxPalm = p.species === 'Quindío Wax Palm',
    silverFern = p.species === 'Silver Tree Fern',
    wine = p.species === 'Chilean Wine Palm',
    traveller = p.species === 'Traveller’s Tree',
    seaGrape = p.species === 'Sea Grape',
    argan = p.species === 'Argan Tree',
    apple = p.species === 'Apple Tree',
    orange = p.species === 'Sweet Orange',
    ghaf = p.species === 'Ghaf Tree',
    patula = p.species === 'Mexican Weeping Pine'
  const royal = p.species === 'Cuban Royal Palm',
    doum = p.species === 'Doum Palm',
    acai = p.species === 'Açaí Palm',
    desertDate = p.species === 'Date Palm',
    fern = silverFern || p.species === 'Tasmanian Tree Fern',
    snow = p.species === 'Snow Gum',
    alder = p.species === 'Black Alder',
    tualang = p.species === 'Tualang',
    guanacaste = p.species === 'Guanacaste',
    brazil = p.species === 'Brazil Nut Tree',
    kauri = p.species === 'Kauri',
    quiver = p.species === 'Quiver Tree',
    jack = p.species === 'Jack Pine',
    loopRoot = p.species === 'Loop-root Mangrove',
    lenga = p.species === 'Lenga Beech',
    stilts = p.species === 'Walking Palm' || p.species === 'Iriartea deltoidea'
  const norfolk = p.species === 'Norfolk Island Pine',
    parana = p.species === 'Paraná Pine',
    grandidier = p.species === 'Grandidier’s Baobab',
    pohutukawa = p.species === 'Pōhutukawa',
    silverBirch = p.species === 'Silver Birch',
    paperBirch = p.species === 'Paper Birch',
    riverBirch = p.species === 'River Birch',
    himalayan = p.species === 'Himalayan Birch',
    birch = himalayan || paperBirch || riverBirch,
    palo = p.species === 'Blue Palo Verde',
    silk = p.species === 'Persian Silk Tree',
    windmill = p.species === 'Windmill Palm',
    fever = p.species === 'Fever Tree',
    tulip = p.species === 'American Tulip Tree'
  const date = p.species === 'Canary Island Date Palm',
    cabbage = p.species === 'Cabbage Tree',
    fig = p.species === 'Moreton Bay Fig',
    cork = p.species === 'Cork Oak',
    whitePine = p.species === 'Eastern White Pine',
    blackPine = p.species === 'Japanese Black Pine',
    deodar = p.species === 'Deodar Cedar',
    floss = p.species === 'Silk Floss Tree',
    marula = p.species === 'Marula',
    fanPalm =
      doum ||
      windmill ||
      countryTrees[p.species]?.shape === 'pleated' ||
      p.species === 'Bismarck Palm' ||
      p.species === 'California Fan Palm',
    stone = p.species === 'Italian Stone Pine',
    mangrove = loopRoot || p.species === 'Red Mangrove' || p.species === 'Rhizophora racemosa',
    kapok = p.species === 'Kapok',
    aspen = p.species === 'Quaking Aspen',
    larch = p.species === 'Tamarack' || p.species === 'European Larch' || p.species === 'Japanese Larch',
    dawn = p.species === 'Dawn Redwood',
    giant = p.species === 'Giant Sequoia',
    rainbow = p.species === 'Rainbow Eucalyptus',
    redbud = p.species === 'Eastern Redbud',
    chain = p.species === 'Golden Chain Tree',
    joshua = cabbage || p.species === 'Joshua Tree'
  const palm =
      waxPalm ||
      countryTrees[p.species]?.shape === 'frond' ||
      fronds[p.species]?.bole ||
      wine ||
      traveller ||
      royal ||
      acai ||
      desertDate ||
      fern ||
      date ||
      fanPalm ||
      p.species === 'Coconut Palm',
    umbrella = p.species === 'Flat-top Acacia',
    willow = ghaf || !!crownForm?.curtain || p.species === 'Weeping Willow'
  const cypress = p.species === 'Italian Cypress',
    feather = fronds[p.species],
    washingtonia = p.species === 'California Fan Palm',
    yew = p.species === 'English Yew',
    yellowwood = p.species === 'Outeniqua Yellowwood',
    cedar = p.species === 'Atlas Cedar',
    gum = snow || p.species === 'American Sycamore' || p.species === 'River Red Gum'
  const oak = p.species === 'English Oak' || p.species === 'Northern Red Oak',
    layered = whitePine || blackPine || deodar || cedar || p.species === 'Japanese Maple',
    swept = p.habit === 'windswept'
  const baobab = p.species === 'African Baobab',
    redwood = p.species === 'Coast Redwood',
    ginkgo = p.species === 'Ginkgo',
    olive = p.species === 'Mediterranean Olive',
    puzzle = p.species === 'Monkey Puzzle',
    dragon = p.species === "Dragon's Blood Tree" || crownForm?.rosette,
    banyan = p.species === 'Indian Banyan',
    poinciana = p.species === 'Royal Poinciana' || p.species === 'Golden Trumpet Tree',
    bald = p.species === 'Bald Cypress',
    beech = p.species === 'European Hornbeam' || p.species === 'European Beech'
  const bush = shrubs[p.species]
  const shoots = giant || dawn ? 6 : spruce || larch ? 4 : willow ? 5 : oak ? 9 : 6
  const response = heightResponse(recipe, { palm, bush, shoots })
  const lateralHeight = h * response.lateral
  const narrow = p.spread < 0.2
  // Needle shoots already have an absolute length in their species profile.
  // Broadleaf blades, fronds, flowers and fruit use the 10 m recipe convention.
  const shootSettings = { height: h, leafSize: p.leafSize, droop: p.droop }
  p.spread *= response.lateral
  p.leafSize *= response.blade
  const native = Object.hasOwn(woodyLeaves, p.species)
  const canes =
    native &&
    p.shape === 'bloom' &&
    (bush || p.species === 'Serviceberry' || p.species === 'Staghorn Sumac')
  const coast = p.species === 'Monterey Cypress' ? radial((p.windAngle * PI) / 180) : null
  // How far up the trunk its rings must go to clear the top edge of the cut.
  function sawReach(line) {
    const rings = line.length - 1
    const row = line.findIndex((q) => q.y > cut)
    if (row < 0) return 1
    const t = row / rings
    const fins = parent?.plank ?? 0
    const wide = p.radius * (2 + 3 * p.flare * Math.exp(-20 * t) + 6 * fins * max(0, 1 - t / 0.29) ** 2.6)
    const clear = cut + wide * (0.3 + Math.tan((p.cutAngle * PI) / 180))
    const top = line.findIndex((q) => q.y > clear)
    return top < 0 ? 1 : min(1, (top + 1) / rings)
  }
  let stemHeight = crownForm?.stem ?? 0.97
  if (grandidier) stemHeight = 0.804
  if (pohutukawa || silk || palo || fever) stemHeight = 0.68
  if (palm) stemHeight = 0.55 + p.start * 0.31
  if (waxPalm) stemHeight = 0.79 + 0.13 * p.start
  if (feather?.bole) stemHeight = feather.trunk
  if (traveller) stemHeight = 0.348
  if (royal) stemHeight = 0.698 + 0.133 * p.start
  if (date) stemHeight = 0.514 + 0.26 * p.start
  if (washingtonia) stemHeight = 0.727 + 0.11 * p.start
  if (yew) stemHeight = 0.689
  if (silverFern) stemHeight = 0.72
  if (mountainBirch || argan || seaGrape || andean) stemHeight = 0.61
  if (rhodo || apple || orange || ghaf) stemHeight = 0.68
  if (doum) stemHeight = 0.29 + 0.22 * p.start
  if (quiver) stemHeight = 0.406
  if (guanacaste || p.species === 'Desert Ironwood') stemHeight = 0.66
  if (kauri || brazil || tualang) stemHeight = 0.84
  if (cork || fig || marula) stemHeight = 0.67
  if (floss || blackPine) stemHeight = 0.79
  if (stone || kapok) stemHeight = 0.83
  if (mangrove || redbud || chain) stemHeight = 0.74
  if (joshua) stemHeight = 0.64
  if (umbrella) stemHeight = 0.78
  if (oak) stemHeight = 0.82
  if (baobab || olive || banyan) stemHeight = 0.68
  if (dragon) stemHeight = 0.53
  if (poinciana) stemHeight = 0.76
  if (coast) stemHeight = 0.9 - 0.29 * p.coastalExposure
  if (bush) stemHeight = bush.caudex ?? 0.028
  if (form) stemHeight = form.height
  if (!palm && p.habit === 'pollarded') stemHeight = 0.51
  if (p.habit === 'charred') stemHeight *= 0.85
  if (palm && response.lateral !== 1) {
    stemHeight = max(0.18, 1 - (1 - stemHeight) * response.lateral)
    if (p.shape === 'frond' || feather || waxPalm) p.density *= response.spacing
  }
  const leader = new V(h * p.lean * (bush ? 0.14 : 1), h * stemHeight, h * (p.leanZ ?? 0))
  if (coast) leader.addScaledVector(coast, h * 0.24 * p.coastalExposure)
  const base = new V()
  const trunk = limb(
    base,
    leader,
    p.radius,
    36,
    32,
    0,
    0,
    p.habit === 'pollarded' ? 0.62 : bush?.caudex ? 0.42 : 0,
    false,
    null,
    drawnTrunk && strokeCurve(base, drawnTrunk, h, true).points,
  )
  if (p.habit === 'uprooted') {
    const rootRng = random(p.seed + 719)
    for (let i = 0; i < 17; i++) {
      const a = i * 2.39996
      const size = h * (0.092 + 0.092 * rootRng())
      const dir = radial(a)
        .multiplyScalar(size)
        .addScaledVector(up, -size * (0.26 + 0.51 * rootRng()))
      const root = limb(
        at(trunk, 0.019),
        dir,
        p.radius * (0.19 + 0.24 * rootRng()),
        13,
        9,
        1,
        -0.04,
        0.11,
      )
      for (let q = 0; q < 5; q++) {
        const tip = radial(a + (q % 2 ? 1 : -1) * (0.38 + 0.91 * rootRng())).multiplyScalar(
          size * (0.21 + 0.45 * rootRng()),
        )
        tip.y = -size * rootRng() * 0.42
        limb(at(root, 0.42 + 0.13 * q), tip, p.radius * (0.084 - 0.011 * q), 6, 5, 2, -0.085)
      }
    }
  }
  // Retain the original anchor draws, including on a planted site. The
  // terrain solver has its own stream and cannot reseed the crown.
  const bearings = []
  const roots = site
    ? (points) => {
        const v = points.at(-1).clone().sub(points[0]).setY(0)
        bearings.push({ angle: Math.atan2(v.z, v.x), span: v.length() })
      }
    : p.baseRoots === 'off'
    ? () => {}
    : surfaceRoots(p, parent, grids, branches, joints) ??
      // Palms and cycads stand on a mat of fine roots, not on woody spurs.
      // Mangroves and swamp cypresses have their own stilts, loops and knees.
      // Keep the draws of the old spurs so that every crown stays as it was.
      ((palm || mangrove || bald) && p.habit !== 'uprooted' ? () => {} : undefined)
  const rootCount = canes ? 0 : palm ? 5 : 9
  const rootStart = grids.length
  for (let a = 0; a < rootCount; a++) {
    const d = ((a + 0.16 * r()) * PI * 2) / rootCount
    // Spread anchoring roots against the prevailing load on exposed sites.
    const anchor = p.growth ? 1 + 0.52 * p.exposure * max(0, -cos(d)) : 1
    limb(
      at(trunk, (waxPalm ? 0.002 : 0.015) + (waxPalm ? 0.004 : 0.026) * rng()),
      radial(d)
        .multiplyScalar(p.radius * anchor * (1.72 + p.flare + r() * 0.48))
        .addScaledVector(up, -p.radius * scale * 0.63),
      p.radius * (0.24 + p.flare * 0.21),
      8,
      10,
      1,
      -0.06,
      0,
      false,
      roots,
    )
  }
  // Swamp figs stand among pillar roots of every age, let down from the stem
  // and, further out, from the lower limbs. Old ones have fused in clusters.
  const props = random(p.seed + 6131)
  const pillared = p.species === 'Hippo Fig' && p.habit !== 'uprooted' && !site
  function pillar(top, foot, girth) {
    const kept = rng
    rng = props
    contactRoot('base', foot, top.clone().sub(foot), girth, 14, 10, 1, 0, 0.5)
    for (let q = Math.floor(3 * props()); q > 0; q--) {
      const side = foot.clone().addScaledVector(radial(6.3 * props()), girth * (0.9 + 1.4 * props()))
      const join = foot.clone().lerp(top, 0.45 + 0.5 * props())
      contactRoot('base', side, join.sub(side), girth * (0.3 + 0.4 * props()), 9, 7, 1, 0, 0.6)
    }
    rng = kept
  }
  if (pillared)
    for (let i = 0; i < 4; i++) {
      const top = at(trunk, 0.3 + 0.3 * props())
      const foot = radial(i * 1.7 + 0.9 * props()).multiplyScalar(p.radius * (2.6 + 1.8 * props()))
      pillar(top, foot, p.radius * (0.1 + 0.24 * props() ** 2))
    }
  const rootInfo = site && growSiteRoots(p, site, parent, grids, branches, joints, tipCaps, bearings)
  function contactRoot(role, origin, delta, radius, rows, sides, level, arch = 0, end = 0) {
    return limb(origin, delta, radius, rows, sides, level, arch, end, false, null, null, role)
  }
  // Root forks occupy extra mesh grids. Keep crown seeds independent of those grids.
  const rootForks = (grids.length - rootStart) / 3 - rootCount
  // Avicennia sends pencil roots up from buried lateral roots. Their
  // bases belong to the pinned root system, independent of crown motion.
  const greyMangrove = p.species === 'Grey Mangrove' || p.species === 'Black Mangrove'
  if (greyMangrove && p.habit !== 'uprooted') {
    for (let ray = 0; ray < 17; ray++) {
      const a = ray * 2.39996 + 0.17 * r()
      const reach = h * p.spread * (0.65 + 0.46 * rng())
      for (let i = 0; i < 10; i++) {
        const base = radial(a + 0.105 * r()).multiplyScalar(p.radius * 1.4 + (reach * (i + rng())) / 10)
        const height = h * (0.025 + 0.054 * rng())
        contactRoot(
          'up',
          base,
          new V(0.09 * r(), 1, 0.09 * r()).multiplyScalar(height),
          h * (0.0021 + 0.0011 * rng()),
          4,
          5,
          2,
          0,
          0.22,
        )
      }
    }
  }
  if (stilts) {
    const first = wood.count
    // Separate stilt roots fan out from progressively higher trunk nodes.
    for (let i = 0; i < 15; i++) {
      const from = at(trunk, 0.076 + (i % 5) * 0.044)
      const to = radial(i * 2.4).multiplyScalar(h * (0.052 + 0.036 * (i % 3)))
      to.y = -0.008 * h
      contactRoot('down', from, to.sub(from), p.radius * (0.41 + 0.05 * (i % 4)), 8, 6, 1, 0.036, 0.62)
    }
    // Close the cone with thinner roots. They have their own stream, so the
    // crown keeps the seed it had with the first fifteen.
    const kept = rng
    rng = random(p.seed + 6151)
    for (let i = 0; i < 17; i++) {
      const from = at(trunk, 0.09 + 0.2 * rng())
      const to = radial(i * 2.4 + 1.1 + 0.4 * r()).multiplyScalar(h * (0.034 + 0.075 * rng()))
      to.y = -0.008 * h
      contactRoot('down', from, to.sub(from), p.radius * (0.26 + 0.16 * rng()), 8, 6, 1, 0.03, 0.7)
    }
    rng = kept
    for (let i = first * 3; i < wood.count * 3; i += 3) {
      wood.tint[i] *= 0.5
      wood.tint[i + 1] *= 0.42
      wood.tint[i + 2] *= 0.38
    }
  }
  // Pin basal roots, including the extra root plate of an uprooted tree.
  for (let i = 3; i < branches.length; i += 3) branches[i] = -1
  if (mangrove) {
    // Stilt roots start well above ground and divide on the descending arc.
    for (let i = 0; i < 11; i++) {
      const top = at(trunk, loopRoot ? 0.09 + 0.24 * rng() : 0.17 + 0.35 * rng())
      const a = i * 2.39996 + 0.33 * r()
      const span = h * p.spread * (0.27 + 0.32 * rng())
      const primary = contactRoot(
        'down',
        top,
        radial(a)
          .multiplyScalar(span)
          .addScaledVector(up, -top.y - 0.04),
        p.radius * (0.31 + 0.15 * rng()),
        14,
        8,
        1,
        loopRoot ? 0.36 : 0.21,
        0.42,
      )
      for (const side of [-1, 1]) {
        const fork = at(primary, 0.4 + 0.31 * rng())
        const step = radial(a + side * (0.56 + 0.52 * rng())).multiplyScalar(span * (0.4 + 0.29 * rng()))
        step.y = -fork.y - 0.04
        contactRoot('down', fork, step, p.radius * 0.16, 9, 6, 2, 0.12, 0.4)
      }
    }
  }
  // A birch clump shares one root collar. Distribute the crown over all
  // three leaders without consuming the foliage stream.
  let firstLimb = grids.length / 3
  if (site) {
    // Reserve the root fans inside the isolation draw range. Their planar
    // vertices must still follow all grids for LOD and rig traversal.
    for (const tip of tipPending) {
      tip.indexStart = wood.triangles * 3
      wood.triangles += tip.sides - 2
    }
    rootInfo.indexCount = wood.triangles * 3
  }
  const leaders = [trunk]
  const stemAngles = []
  if (!drawnTrunk && crownForm?.stems && p.habit !== 'pollarded') {
    // Shrubs and thickets rise from the collar as several slender stems.
    // Lean the outer ones over the ground so the crown is full to its skirt.
    const turn = r() * PI
    for (let k = 1; k < crownForm.stems; k++) {
      const heading = turn + (k * 2 * PI) / (crownForm.stems - 1) + 0.3 * r()
      const step = radial(heading)
      stemAngles[k] = heading
      step.multiplyScalar(h * p.spread * (0.4 + 0.24 * rng()))
      step.y = h * stemHeight * (0.68 + 0.27 * rng())
      step.x += h * p.lean
      // Stems leave the ground a little apart instead of from a single point.
      const foot = at(trunk, 0.004)
      const link = origins.get(foot)
      const root = foot.clone().addScaledVector(step.clone().setY(0).normalize(), p.radius * (1.6 + 2.6 * rng()))
      root.y = -0.01 * h
      origins.set(root, link)
      leaders.push(limb(root, step, p.radius * (0.7 + 0.22 * rng()), 16, 12, 1, 0.1))
    }
  }
  if (!drawnTrunk && crownForm?.ropes) {
    // Roots of a tree that began as an epiphyte, fused round its bole.
    for (const { t, radius, points } of ropeRoots(p, crownForm.ropes, (t) => at(trunk, t))) {
      const foot = at(trunk, t).copy(points[0])
      points[0] = foot
      limb(foot, points.at(-1).clone().sub(foot), radius, points.length - 1, 9, 2, 0, 0.62, false, undefined, points)
    }
  }
  if (!drawnTrunk && greyMangrove) {
    const angle = r() * PI
    for (const a of [angle, angle + 2.87]) {
      const step = radial(a).multiplyScalar(h * p.spread * 0.45)
      step.y = h * (0.52 + 0.065 * r())
      leaders.push(limb(at(trunk, 0.115), step, p.radius * 0.71, 15, 12, 1, -0.12))
    }
  }
  // Clumping palms sucker below ground, so every stem rises on its own.
  function shootBase(step, spread) {
    if (site) return at(trunk, 0.01)
    return new V(step.x, 0, step.z).setLength(p.radius * spread)
  }
  if (!drawnTrunk && feather?.canes) {
    // Stagger the heights of the young shoots in clumping palms.
    for (let k = 1; k < feather.canes; k++) {
      const step = radial(k * 2.4 + 0.2 * r()).multiplyScalar(h * p.spread * (0.29 + 0.24 * rng()) * (feather.splay ?? 1))
      step.y = h * stemHeight * (1 - (0.53 * k) / feather.canes)
      leaders.push(limb(shootBase(step, 1.9 + 0.8 * k), step, p.radius * 0.84, 16, 9, 1, -0.11, 0.82))
    }
  }
  if (!drawnTrunk && (birch || alder || acai || andean || mountainBirch)) {
    for (const a of [0.27, 3.26]) {
      if (riverBirch || himalayan) {
        const side = radial(a + (riverBirch ? 0.56 : 0.29) * r())
        const branchHeight = riverBirch ? 0.04 : 0.021
        side.multiplyScalar(p.spread * h * (riverBirch ? 0.68 : 0.51))
        side.y = h * (0.62 + 0.19 * r())
        side.x += p.lean * h
        leaders.push(
          limb(at(trunk, branchHeight), side, p.radius * (riverBirch ? 0.69 : 0.79), 21, 14, 1, 0.082),
        )
        continue
      }
      const delta = radial(a + 0.34 * r()).multiplyScalar(h * p.spread * (0.42 + 0.08 * r()))
      delta.y =
        h * (acai ? 0.54 + 0.1 * r() : mountainBirch || andean ? 0.55 + 0.12 * r() : 0.81 + 0.09 * r())
      delta.x += h * p.lean
      if (quadrijuga) {
        // Unequal low forks keep the reddish stems visible below the crowns.
        delta.multiplyScalar(0.78 + 0.4 * rng())
        const foot = at(trunk, 0.095 + 0.22 * rng())
        // A stem that reaches the crown surface would turn there at a right
        // angle. End it inside, so its last bough can carry on upwards.
        if (crownDome(crownForm, p))
          crownShell(p, trunk, crownForm).trim(delta.add(foot), 0.7).sub(foot)
        leaders.push(limb(foot, delta, p.radius * 0.8, 22, 15, 1, -0.048))
      } else
        leaders.push(limb(acai ? shootBase(delta, 3.1) : at(trunk, 0.017), delta, p.radius * 0.79, 24, 16, 1, -0.038, acai ? 0.78 : 0))
    }
  }
  if (!drawnTrunk && doum) {
    // Two generations of forks carry independent fans.
    leaders.length = 0
    const angle = r() * PI
    for (const sign of [-1, 1]) {
      const arm = limb(
        at(trunk, 0.95),
        radial(angle)
          .multiplyScalar(h * p.spread * 0.42 * sign)
          .addScaledVector(up, h * (0.22 + 0.035 * r())),
        p.radius * 0.72,
        12,
        10,
        1,
        -0.075,
        0.78,
      )
      for (const side of [-1, 1]) {
        const step = radial(angle + side * 1.21).multiplyScalar(h * p.spread * 0.39 * sign)
        step.y = h * (0.203 + 0.073 * r())
        leaders.push(limb(at(arm, 0.97), step, p.radius * 0.53, 9, 8, 1, -0.06, 0.81))
      }
    }
  }
  if (bald) {
    // Tapered cypress knees emerge in small groups along surface roots.
    for (let i = 0; i < 14; i++) {
      const a = (2 * PI * i) / 14 + r() * 0.21
      const origin = radial(a).multiplyScalar(p.radius * (2.2 + 2.8 * rng()))
      const size = p.radius * (0.57 + 1.47 * rng())
      contactRoot('up', origin, new V(0.08 * r(), size, 0.08 * r()), p.radius * 0.24, 7, 8, 1)
    }
  }
  const leafColor = new T.Color(p.leaf),
    tipColor = new T.Color(p.tips)
  const pt = new V(),
    fold = new V(),
    smoothNormal = new V(),
    color = new T.Color(),
    end = new V(),
    axis = new V(),
    across = new V()
  const profile = foliageProfile(p)
  const adultGumLength =
    profile.adultLength && (profile.adultLength * shootSettings.leafSize) / presets[p.species].leafSize
  const leafHost = p.leafSource === 'native' ? p.species : p.leafSource
  const gumLeaves = eucalypts[leafHost] && !!profile.gumWax && p.leafForm === 'native'
  const conifer = profile.spruce ?? profile.pine ?? profile.branchlet
  const pineShoots = !!profile.pine
  const nativeBoughs = conifer && (p.leafSource === 'native' || p.leafSource === p.species)
  const sprig =
    conifer && p.arrangement === 'native' && shootLayout(shootSettings, profile, axis, across, j)
  const tiers =
    nativeBoughs &&
    (profile.spruce || spruce || larch || redwood || bald) &&
    !crownForm?.tiers &&
    branchTiers(p)
  // Conifers with one straight trunk narrow to its tip. Shorten the last limbs,
  // their twigs and their sprays together, so the crown closes in a point.
  const domed =
    crownForm?.domed || blackPine || stone || bristle || yew || cedar || coast || ['Scots Pine', 'Jack Pine'].includes(p.species)
  const spired = (nativeBoughs || crownForm?.pointed) && !bush && !drawnTrunk && !clipped && !domed && p.habit !== 'pollarded'
  const crownTop = spired ? trunk.at(-1).y : 0
  const taper = (y) => (spired ? min(1, 0.16 + (crownTop - y) / ((crownForm?.pointed ? 0.5 : profile.pine || narrow || deodar ? 0.27 : 0.2) * h)) : 1)
  const shootNormal = new V(),
    shootU = new V(),
    shootV = new V()
  const tipSpray = profile.tipSpray
  const width =
    profile.width ??
    {
      lance: 0.153,
      maple: 0.54,
      frond: 0.045,
      compound: 0.41,
      bloom: 0.51,
      oak: 0.345,
      needle: 0.42,
      pine: 0.4,
      oval: 0.33,
      fan: 0.59,
      palmate: 0.59,
      sword: 0.078,
      scale: 0.35,
      flame: 0.49,
      round: 0.42,
      redbud: 0.48,
      raceme: 0.52,
      pleated: 0.76,
      star: 0.55,
      magnolia: 0.36,
      floss: 0.6,
      tulip: 0.51,
      fern: 0.14,
      wattle: 0.16,
      firebush: 0.29,
      succulent: 0.129,
      citrus: 0.28,
      apple: 0.36,
      paddle: 0.179,
      seagrape: 0.51,
      rhododendron: 0.19,
      brush: 0.24,
      silk: 0.41,
    }[p.shape]
  const reproductive = p.development === undefined || p.development > 0.16
  const blossoms = treeFlower(p)
  const extra = !blossoms && customOrgan(p)
  const organ = blossoms ? '' : organShape(p)
  const placing = placesCards(p)
  const cardTiles = placing ? placedCardTiles(p, profile, organ) : usesBranchCards(p) && branchCardTiles(p, organ)
  const cardRand = cards && random(p.seed + 31847)
  const fruit = !extra && (organ === 'apple' || organ === 'citrus')
  const plumes =
    !blossoms &&
    p.organ === 'native' &&
    (p.shape === 'rhododendron' ||
      p.shape === 'wattle' ||
      p.shape === 'firebush' ||
      p.shape === 'silk' ||
      p.shape === 'brush')
  const mixedFlowers =
    extra ||
    (!blossoms &&
      p.organ === 'native' &&
      ((bush && p.shape === 'bloom') || fruit || p.shape === 'redbud' || p.shape === 'raceme'))
  // Large fan leaves need curved ribs even in Balanced mode. Sample the
  // pleated tile as a radial grid with a short petiole at its centre.
  const detail = isTreeMesh(p)
  const curvedFans = fanPalm && p.shape === 'pleated' && !extra
  const paddle = traveller && p.shape === 'paddle' && !extra && !cards
  // Long recurved straps need more rows than a flat leaf.
  const strip = cards && isFrond(p.species)
  const bladeRows = strip ? cardRows : paddle ? (rows === 3 ? 33 : 17) : (crownForm?.bladeRows?.[rows - 2] ?? rows)
  const bladeCols = paddle ? (rows === 3 ? 12 : 8) : 2
  const flatFans = cards && isFan(p.species)
  const ribs = flatFans ? 10 : rows === 3 ? 96 : 48
  const fanRows = flatFans ? 4 : rows === 3 ? 9 : 6
  function fanBlade(base, dir, side, size, shade, dry = false) {
    attachBlade(base)
    placements.add(base, dir, side, (dry ? 0.98 : 1.52) * size, 0.87 * size)
    const normal = side.clone().cross(dir).normalize()
    const variant = leaves % (detail ? 3 : 4)
    const tint = 1 + 0.22 * j() * p.variation
    for (let k = 0; k < fanRows; k++) {
      const t = 0.002 + (0.998 * k) / (fanRows - 1)
      for (let i = 0; i <= ribs; i++) {
        const a = 3.04 * (i / ribs - 0.5),
          x = sin(a),
          y = cos(a)
        const ridge = flatFans ? 0.5 * (i % 2) : sin(a * ((profile.fingers ?? 21) + variant))
        const fold = (detail ? 0.043 : 0.024) * ridge * ridge + 0.18 * x * x
        // Flexible tips curl independently beyond the species' split line.
        const split = profile.split ?? 0.3
        const flex = max(0, (t - 1 + split) / split) ** 2
        pt.copy(base)
          .addScaledVector(dir, size * t * (0.11 + y * 0.76))
          .addScaledVector(side, size * t * x * (dry ? 0.49 : 0.76))
          .addScaledVector(normal, size * t * fold)
        pt.y -=
          size *
          (t * t * (0.16 + p.droop * 0.28) +
            flex * (washingtonia ? 0.167 : windmill ? 0.045 : 0.073) * (1 + sin(19 * a + variant)))
        smoothNormal
          .copy(normal)
          .addScaledVector(up, 0.46 * t)
          .addScaledVector(side, 0.33 * x + 0.36 * sin(a * 2 * ((profile.fingers ?? 21) + variant)))
          .normalize()
        color.setScalar(shade * tint * (0.67 + t * 0.46))
        if (dry) color.setRGB(1.32, 0.57, 0.42).multiplyScalar(tint * (0.55 + 0.32 * t))
        foliage.vertex(
          pt,
          smoothNormal,
          ((variant % 2) + 0.5 + 0.495 * t * x) * 0.5,
          (Math.floor(variant / 2) + 0.18 + 0.758 * t * y) * 0.5,
          color,
        )
        if (k && i) {
          const q = foliage.count - 1
          foliage.quad(q - ribs - 2, q - ribs - 1, q, q - 1)
        }
      }
    }
    leaves++
  }
  const bloom = !blossoms && p.organ === 'native' && p.shape === 'bloom'
  const axillary = bloom && profile.axillary
  const ulmo = axillary === 'ulmo'
  const flowerShape = !blossoms && ['flame', 'magnolia', 'floss'].includes(p.shape)
  const organAtlas = mixedFlowers || plumes || bloom || flowerShape || !!profile.axillary || (blossoms && floweringShape(p.shape))
  const turn = autumnLeaves(p, surfaceNoise.noise, organAtlas && !extra)
  const organRand = random(p.seed + 4127)
  const gumFlowers = reproductive && p.organDensity > 0 && gumBlossom(p)
  const gumScale = gumSprayScale(p, profile)
  const sprayScale = !cards && gumScale
  const sprayRand = sprayScale && random(p.seed + 93133)
  const sprayFraction = profile.brush ? 1 : profile.sprig ? 0.86 : profile.twigs ? 0.62 : min(0.65, h / 45)
  const flowerRand = blossoms && random(p.seed + 7717)
  const bareRand = blossoms?.bare && reproductive && random(p.seed + 9973)
  const [bloomRate, bloomSize] = blossoms ? flowerScale(p) : [0, 0]
  const cymes = p.species === 'Pagoda Dogwood' && p.season?.seedFrac ? [] : null
  // Shrubs add their flowers after the last branch card, which keeps every
  // crossed pair together at even places.
  const petals = cards && bush ? [] : null
  const inOrder = (place) => petals ? (...args) => petals.push([place, args.map(hold)]) : place
  function hold(arg) {
    if (!arg?.isVector3) return arg
    const copy = arg.clone()
    origins.set(copy, origins.get(arg) ?? lastLink())
    return copy
  }
  function blade(
    base,
    dir,
    side,
    size,
    cluster,
    tint,
    w = width,
    blossom = false,
    flowerTile = leaves % 2,
  ) {
    if (p.farmFruit !== undefined && !blossom && !p.season.leafFrac) return
    if (p.season?.woodyId && (blossom || !p.season.leafFrac)) return
    if (blossom && (!reproductive || (!blossoms && p.organ !== 'native'))) return
    if (bareRand && !blossom && bareRand() < blossoms.bare) {
      // Use up the missing leaf's draws, so its neighbours stay in place.
      for (let i = 0; i < 3; i++) leafRand()
      return
    }
    // Eucalypt flower heads gather at shoot tips and face out or up.
    const chance = gumFlowers && base === sprayBase ? (origins.get(base).t > 0.58 ? 1.8 : 0.16) : 1
    if (extra && reproductive && organRand() < p.organDensity * chance) {
      blossom = true
      w = p.organ === 'cone' ? 0.294 : 0.5
      size *= p.organSize
      if (gumFlowers || p.organ !== 'flower') {
        // The cones of firs and true cedars stand up on the bough.
        const upright = gumFlowers || (p.organ === 'cone' && /^(?!Douglas).* Fir$|^(Atlas|Deodar) Cedar$|^Cedar of/.test(p.species))
        dir = dir
          .clone()
          .multiplyScalar(gumFlowers ? 0.84 : 0.31)
          .addScaledVector(up, upright ? 1 : -1)
          .normalize()
        side = side.clone().addScaledVector(dir, -side.dot(dir)).normalize()
      }
    }
    if (!blossom && profile.juvenile && profile.youth) {
      dir = dir
        .clone()
        .addScaledVector(up, -profile.youth * 1.38)
        .normalize()
      size *= 1 + 1.18 * profile.youth
    }
    attachBlade(base)
    end.copy(base).addScaledVector(dir, size * 0.58)
    const n = smoothNormal
    const twig = conifer && !blossom
    if (twig) {
      shootNormal.crossVectors(side, dir).normalize()
      n.copy(shootNormal)
        .multiplyScalar(0.43)
        .addScaledVector(up, 0.77)
        .addScaledVector(dir, 0.29)
        .normalize()
      // Shade the tufts of one bough together as a rounded cushion.
      // Facing each card on its own scatters bright flecks like broad leaves.
      if (conifer.burst) {
        fold.copy(end).sub(cluster).normalize()
        n.multiplyScalar(0.45).addScaledVector(fold, 0.5).addScaledVector(up, 0.3).normalize()
      }
    } else {
      n.copy(end)
        .sub(cluster)
        .normalize()
        .addScaledVector(up, 0.65)
        .addScaledVector(dir, 0.32)
        .normalize()
    }
    // Large soft leaves face out of the bush. Every so often one turns over
    // and shows its pale side.
    if (profile.turned && !blossom) {
      const facing = (side.y * dir.z - side.z * dir.y) * base.x + (side.x * dir.y - side.y * dir.x) * base.z + (side.z * dir.x - side.x * dir.z) * 0.08 * h
      if (facing < 0 !== (leaves % profile.turned === 2)) side = side.clone().negate()
    }
    // Adding a flower at a leaf base must not advance the shoot's RNG.
    const rand = blossoms && blossom ? flowerRand : axillary && blossom ? organRand : leafRand
    const shade = (0.945 + (rand() * 2 - 1) * (twig ? 0.074 : 0.22)) * tint,
      ratio = (twig ? 0.25 + rand() * 0.23 : rand() * 0.63 + 0.06) * p.variation
    color.copy(leafColor).lerp(tipColor, ratio)
    if (organAtlas) color.setScalar(shade * (1 + (ratio - 0.3) * 0.45))
    else {
      color.r = min(4.2, color.r / max(0.012, leafColor.r * 0.7 + tipColor.r * 0.3)) * shade
      color.g = min(4.2, color.g / max(0.012, leafColor.g * 0.7 + tipColor.g * 0.3)) * shade
      color.b = min(4.2, color.b / max(0.012, leafColor.b * 0.7 + tipColor.b * 0.3)) * shade
    }
    if (bush && blossom && bloom) {
      color.g *= 1.04
      color.b *= 1.14
    }
    if (twig && !organAtlas) {
      // Needles on one tree share a hue. Vary the brightness of a spray and
      // keep a trace of the tip colour, or blue conifers turn half brown.
      const mean = 0.2126 * color.r + 0.7152 * color.g + 0.0722 * color.b
      color.r = mean + (color.r - mean) * 0.22
      color.g = mean + (color.g - mean) * 0.22
      color.b = mean + (color.b - mean) * 0.22
    }
    const roll = rand()
    const curl = (roll * 2 - 1) * 0.12 + 0.085
    let variant =
      mixedFlowers || plumes || axillary || blossoms ? (blossom ? 2 + flowerTile : leaves % 2) : leaves % 4
    if (canes) variant = blossom ? 2 : leaves % 2
    if (bloom && !bush && !axillary && !canes) {
      // Size-changing blossoms must not reshuffle leaf sites when hidden.
      const chance = p.season && p.species === 'Pagoda Dogwood'
        ? 0.45 * Math.max(p.season.flowerOpen, p.season.seedFrac)
        : (profile.bloom ?? 0.7)
      const roll = profile.bloomScale ? organRand() : leafRand()
      const flower = reproductive && roll < chance
      variant = (flower ? 2 : 0) + (leaves % 2)
      if (flower) {
        w = 0.52
        size *= profile.bloomScale ?? 1
      }
      if (flower && cymes) {
        variant %= 2
        w = width
        if (leaves % 5 === 0) cymes.push({ foot: base.clone(), leaf: leaves })
      }
    }
    if (blossoms && blossom) color.setScalar(tint * (0.94 + 0.12 * roll))
    if (p.organ === 'native' && flowerShape) {
      // Blossoms concentrate on outer, sunlit shoots.
      const flower =
        leafRand() < (p.shape === 'magnolia' ? (tint > 1.03 ? 0.23 : 0.035) : tint > 1.02 ? 0.67 : 0.16)
      variant = (flower ? 2 : 0) + (leaves % 2)
      if (flower) size *= p.shape === 'magnolia' ? 1.23 : 0.83
    }
    if (!reproductive && (bloom || flowerShape)) variant %= 2
    if (p.organ === 'none') variant %= 2
    if (twig) variant = Math.floor(roll * (extra || blossoms || p.organ === 'none' ? 2 : detail ? 3 : 4))
    if (detail && variant === 3) variant = 2
    const spec = nativeLeaf(p)
    if (spec && !blossom) {
      variant = spec.leaflets ? 0 : spec.veins === 'trinerved' ? (leaves % 10 < 4 ? 0 : leaves % 10 < 7 ? 1 : 2) : leaves % 2
      w = spec.width
    }

    // Keep a single blade for inspection even on a very sparse crown.
    const sprayCard = sprayRand && !blossom && leaves > 0 && sprayRand() < sprayFraction
    if (sprayRand && !blossom) {
      variant = sprayCard ? 1 : 0
      if (sprayCard) {
        size *= sprayScale
        w = sprayWidth
      } else if (profile.sprig?.span) size *= profile.sprig.span / profile.twigs
    }
    // Leaves in the sun take the second tile.
    if (profile.sunTile && !blossom && variant < 2)
      variant = Number(base.y / h + 0.7 * Math.hypot(base.x, base.z) / (h * p.spread) + 0.3 * (roll - 0.5) > profile.sunTile)
    if (p.legacyBranchCards) {
      if (cards && variant === 1) variant = 0
    } else if (placing) {
      if (cardTiles.includes(variant)) variant = variant < 2 || cardTiles.includes(2) ? 0 : 2
    } else if (cardTiles) variant = variant < 2 || cardTiles.includes(2) ? 0 : cardTiles.includes(3) ? 2 : variant
    const organTile = variant >= 2 && (blossoms || (organAtlas && p.organ === 'native'))
    if (turn && !blossom && !organTile) turn(base, roll, color, shade)
    placements.add(
      base,
      dir,
      side,
      size * w * 2,
      size,
      blossom || organTile ? 'organ' : twig || sprayCard ? 'shoot' : 'leaf',
    )

    bladeGrid(base, dir, side, size, w, variant, twig, blossom, curl)
  }
  function bladeGrid(base, dir, side, size, w, variant, twig, blossom, curl) {
    const b = foliage.count, n = smoothNormal
    // The crease, rachis and leaf tip remain connected to the supporting twig.
    for (let row = 0; row < bladeRows; row++)
      for (let col = 0; col <= bladeCols; col++) {
        const y = row / (bladeRows - 1), x = 2 * col / bladeCols - 1
        pt.copy(base)
          .addScaledVector(dir, size * y)
          .addScaledVector(side, size * w * x)
        if (twig) {
          // Fold the two flanks about the shoot. Even the single-quad LOD
          // interpolates to the twig attachment at the centre of the base.
          const lift = w * y * (Math.abs(x) * (0.32 + p.leafFold + p.leafCup * y) + p.leafTwist * x)
          pt.addScaledVector(shootNormal, size * (lift - p.leafCurl * y * y))
        } else if (!blossom) {
          const lift =
            w * (p.leafFold * Math.abs(x) + p.leafCup * x * x * (0.5 + y) + p.leafTwist * x * y) -
            p.leafCurl * y * y
          pt.addScaledVector(n, lift * size)
        }
        if (paddle) {
          // Keep the central rib pinned. The outer lamina twists, corrugates
          // and hangs away from the central fan in long, torn strips.
          const wave = sin(y * 26 + variant * 1.71 + x * 3)
          pt.z += size * w * (0.16 * wave * x * x + x * y * 0.36)
          pt.y -= size * (0.14 * y ** 3 + 0.044 * x * x * y)
        }
        if (!twig)
          pt.y +=
            size * (Math.abs(x) * w * (0.21 + 0.1 * y) - y * curl + sin(PI * y) * (0.087 + curl * 0.22))
        fold
          .copy(n)
          .addScaledVector(
            side,
            x * ((twig ? 0.29 : 0.41) + p.leafFold + p.leafCup * y) + p.leafTwist * y,
          )
          .addScaledVector(dir, (y - 0.5) * 0.38)
          .normalize()
        foliage.vertex(
          pt,
          fold,
          ((variant % 2) + 0.5 + x * 0.495) * 0.5,
          (Math.floor(variant / 2) + 0.005 + y * 0.99) * 0.5,
          color,
        )
      }
    for (let r = 0; r < bladeRows - 1; r++) {
      for (let col = 0; col < bladeCols; col++) {
        const i = b + r * (bladeCols + 1) + col
        foliage.quad(i, i + 1, i + bladeCols + 2, i + bladeCols + 1)
      }
    }
    leaves++
  }
  // A flower card carries its own shading normal. `cup` lifts the margins
  // towards the viewer, and `round` turns the normals of the two flanks.
  function bloomCard(base, dir, side, size, w, tile, tint, normal, cup, round) {
    if (!reproductive || p.organ !== 'native' || p.season?.woodyId || (cardTiles && cardTiles.includes(tile))) return
    attachBlade(base)
    placements.add(base, dir, side, size * w * 2, size, 'organ')
    // Slightly offset the yellow cast of warm light on pale petals.
    tint *= 0.76
    color.setRGB(tint, tint * 1.02, tint * 1.07)
    const front = smoothNormal.crossVectors(side, dir).dot(normal) > 0
    const b = foliage.count
    for (let row = 0; row < bladeRows; row++)
      for (let col = 0; col <= bladeCols; col++) {
        const y = row / (bladeRows - 1), x = 2 * col / bladeCols - 1
        const edge = x * x + (bladeRows > 2 ? (2 * y - 1) ** 2 : 0)
        pt.copy(base).addScaledVector(dir, size * y).addScaledVector(side, size * w * x)
          .addScaledVector(normal, size * cup * edge)
        smoothNormal.copy(normal).addScaledVector(side, x * round)
        // A deep cup closes over a berry, so its light turns in both directions.
        if (cup < -0.4) smoothNormal.addScaledVector(dir, (2 * y - 1) * round)
        smoothNormal.normalize()
        foliage.vertex(pt, smoothNormal, ((tile % 2) + 0.5 + x * 0.495) * 0.5,
          (Math.floor(tile / 2) + 0.005 + y * 0.99) * 0.5, color)
      }
    for (let r = 0; r < bladeRows - 1; r++)
      for (let col = 0; col < bladeCols; col++) {
        const i = b + r * (bladeCols + 1) + col
        // The front must face the way the normal points, or the renderer
        // turns the normal round and lights the flower from behind.
        if (front) foliage.quad(i, i + 1, i + bladeCols + 2, i + bladeCols + 1)
        else foliage.quad(i + 1, i, i + bladeCols + 1, i + bladeCols + 2)
      }
    leaves++
  }
  // Usual number of leaves on a shoot.
  const sprayLeaves = (multiplier) =>
    (p.density / p.leafSpacing) *
      response.spacing *
      (nativeBoughs && (giant || dawn)
        ? 13
        : (nativeBoughs && (larch || redwood || bald)) || spruce
          ? 9
          : oak
            ? 19
            : 17) *
      multiplier *
      (profile.dense ?? 1)
  // The needles of a full crown shade each other. On a card they lie in one sheet.
  const cardTone = bush ? (p.branchCards === 'crossed' ? 1.2 : 1.06)
    : profile.spruce ? 0.66
    : profile.branchlet ? ({ fir: 0.71, awl: 0.72, ranks: 0.62, coastal: 0.66, alternate: 0.72, opposite: 0.76, lance: 1, sequoia: 0.9 }[conifer.layout] ?? 0.82)
    : profile.pine ? 0.95 : 1
  const cardViews = [], cardLengths = [], cardCrowd = new Map(), middle = new V(0, 0.3 * h, 0)
  const bladeScale = bush ? bushBlade(p.species) : 1
  // `crowd` is the multiplier of the shoot of leaves that the card stands for.
  function branchCard(line, tint, multiplier = 1, crowd = multiplier) {
    const base = line[0]
    const dir = line.at(-1).clone().sub(base)
    let length = dir.length()
    const density = p.density * multiplier * response.spacing / p.leafSpacing
    const roll = leafRand(), shade = cardTone * tint * (0.91 + leafRand() * 0.25)
    // Short stems get a full branch now and then, and nothing in between.
    if (boughs && !line.bough && length) {
      if (leafRand() > 0.3) return
      dir.setLength(length = boughLength * h * (0.8 + 0.3 * roll))
    }
    const bare = limited && !inside(base.y + 0.5 * dir.y, (origins.get(base) ?? lastLink()).id)
    if (!length || leafRand() >= density || bare) return bareTwig(line.whole ?? line)
    cardLengths.push(length)
    dir.divideScalar(length)
    if (p.cardAlignment) {
      const tangent = line.at(-1).clone().sub(line.at(-2)).normalize()
      dir.lerp(line.parentDirection ?? tangent, p.cardAlignment).normalize()
    }
    if (p.cardDroop || p.cardAlignment) {
      dir.y -= p.cardDroop
      if (dir.lengthSq() < 1e-8) dir.copy(up)
      dir.normalize()
    }
    const side = dir.clone().cross(Math.abs(dir.y) > 0.95 ? forward : up).normalize()
    side.applyAxisAngle(dir, PI * roll)
    const blade = adultGumLength ? adultGumLength * (gumScale || 1)
      : bush ? h * shrubBlade(p, profile) : scale * p.leafSize
    const size = (length + blade * (bush ? 0.94 + 0.3 * Math.max(0, Math.min(density, 3) - 1.2) : 1 + 0.4 * Math.min(density, 3))) *
      (1 + p.cardVariation * (2 * roll - 1))
    const w = bush ? shootEdge(p, profile) : Math.min(sprayWidth, (willow ? 0.04 : 0.11) + 1.45 * blade / size)
    const outward = bush && base.clone().addScaledVector(dir, size / 2).sub(middle).normalize()
    if (bush) {
      // Show the face of the card to someone who walks round the shrub.
      side.crossVectors(dir, outward)
      if (side.lengthSq() < 1e-3) side.crossVectors(dir, forward)
      side.normalize().applyAxisAngle(dir, 1.5 * (roll - 0.5))
    }
    const first = leaves
    const layout = Math.floor(cardRand() * cardTiles.length)
    for (let i = 0; i < (p.branchCards === 'crossed' ? 2 : 1); i++) {
      if (i) side.applyAxisAngle(dir, PI / 2)
      shootNormal.crossVectors(side, dir).normalize()
      // Files light a card by its front, so that one had better face outward.
      if (i && bush && shootNormal.dot(outward) < 0) {
        side.negate()
        shootNormal.negate()
      }
      if (!bush) cardCrowd.set(leaves, sprayLeaves(crowd) / (p.branchCards === 'crossed' ? 2 : 1))
      attachBlade(base)
      placements.add(base, dir, side, size * w * 2, size, 'shoot')
      smoothNormal.copy(shootNormal).multiplyScalar(bush ? 0.6 : 0.45).addScaledVector(up, bush ? 0.5 : 0.81)
        .addScaledVector(dir, 0.24)
      if (bush) smoothNormal.addScaledVector(outward, 0.4)
      smoothNormal.normalize()
      color.setScalar(shade)
      if (turn) turn(base, roll, color, shade)
      bladeGrid(base, dir, side, size, w, cardTiles[(layout + i) % cardTiles.length], true, false, 0)
      if (p.detail === 'closeup') {
        const center = base.clone().addScaledVector(dir, size * 0.5)
        const score = center.z + size * 0.5 + Math.abs(shootNormal.z) * h * 0.12
        const view = shootNormal.clone().multiplyScalar(shootNormal.z < 0 ? -1 : 1)
        cardViews.push({ score, leaf: first, focus: [...center, size * 0.66, ...view] })
      }
    }
  }
  // One card where it was put: from its stem along `reach`, turned about it.
  function placedCard(base, reach, { card, turn = 0, leafColour }) {
    if (!cardTiles?.length || curvedFans || !p.density) return
    const size = reach.length()
    const [dir, side] = pieceFrame(reach.toArray(), turn).map((v) => new V(...v))
    shootNormal.crossVectors(side, dir).normalize()
    attachBlade(base)
    placements.add(base, dir, side, size, size, 'card')
    smoothNormal.copy(shootNormal).multiplyScalar(shootNormal.y < 0 ? -0.45 : 0.45).addScaledVector(up, 0.75)
      .addScaledVector(dir, 0.2).normalize()
    color.setScalar(1)
    if (leafColour) {
      const to = new T.Color(leafColour)
      for (const c of ['r', 'g', 'b']) color[c] = min(4, to[c] / max(0.012, leafColor[c]))
    }
    bladeGrid(base, dir, side, size, 0.5, cardTiles[(card - 1) % cardTiles.length], true, false, 0)
  }
  // `reach` is the longest leaflet the strip stands for.
  function frondCard(line, { origin, tile, leaflets, ...shape }) {
    if (!p.density) return
    tile ??= 1 + Math.floor(cardRand() * 3)
    attachBlade(origin)
    const { width, size } = growFrondCard(foliage, p.species, line, { ...shape, tile, colour: color })
    const base = at(line, shape.start)
    const dir = line.at(-1).clone().sub(base).normalize()
    placements.add(base, dir, new V(-sin(shape.azimuth), 0, cos(shape.azimuth)), width, size, 'shoot')
    if (leaflets) cardCrowd.set(leaves, leaflets)
    leaves++
  }
  const sprayBase = new V(),
    tangent = new V()
  function spray(line, cluster, tint, multiplier = 1, start = 0, lateralBud = false, extent = 1) {
    if (!lateralBud && clipped && nearCut(p, line.at(-1))) {
      multiplier *= 1.55
      // Back buds break below the cut. Use their own streams so pruning
      // does not rotate the rest of the plant or depend on leaf density.
      const saved = [rng, leafRand]
      const seed = p.seed + 719 * grids.length
      rng = random(seed)
      leafRand = random(seed + 893)
      const origin = at(line, 0.66)
      const step = radial(rng() * 2 * PI).multiplyScalar(h * 0.045)
      step.y = h * 0.018
      const lateral = limb(origin, step, min(p.radius * 0.018, h * 0.001), 3, 3, 'terminal')
      if (cards) branchCard(lateral, tint)
      else spray(lateral, cluster, tint, 0.48, 0, true)
      ;[rng, leafRand] = saved
    }
    if (cards) return branchCard(line, tint, multiplier)
    const count = Math.round(sprayLeaves(multiplier) * (1 + j() * 0.25))
    const phase = leafRand() * 6.28
    const group =
      p.arrangement === 'opposite' ||
      (p.arrangement === 'native' &&
        gumLeaves &&
        (leafHost === 'Sydney Red Gum' || profile.gumJuvenile > 0.45))
        ? 2
        : p.arrangement === 'whorled'
          ? p.whorlSize
          : p.arrangement === 'native' && ginkgo && p.shape === 'fan'
            ? 4
            : 1
    const link = { id: paths.get(line), t: 0 }
    origins.set(sprayBase, link)
    tangent.copy(line.at(-1)).sub(line[0]).normalize()
    if (sprig) sprig.start(line, tangent, phase)
    else if (conifer) {
      shootU.crossVectors(tangent, Math.abs(tangent.y) > 0.95 ? forward : up).normalize()
      shootV.crossVectors(tangent, shootU)
    }
    const localTint = tint * (1 + j() * (conifer ? 0.09 : 0.21))
    const first = Math.max(
      start,
      tipSpray ? 0.86 : sprig && conifer.burst ? 0.5 - 0.35 * (conifer.weep ?? 0) : gumLeaves ? 0.18 : 0.045,
    )
    for (let i = 0; i < count; i++) {
      // Longleaf needles concentrate in terminal tufts, leaving the lower shoot bare.
      const along =
        group === 1 ? i + leafRand() : ((Math.floor(i / group) + 0.5) * count) / Math.ceil(count / group)
      const t = sprig && i === count - 1 ? 1 : first + ((1 - first) * along) / count
      const s = t * (line.length - 1),
        k = min(line.length - 2, Math.floor(s))
      link.t = t
      sprayBase.copy(line[k]).lerp(line[k + 1], s - k)
      if (sprig) {
        const size = sprig.place(k, i, t) * extent
        blade(
          sprayBase,
          axis,
          across,
          size,
          cluster,
          localTint * (0.91 + 0.16 * t),
          width * conifer.aspect,
        )
        continue
      }
      const a =
        group > 1
          ? phase + Math.floor(i / group) * PI * 0.5 + ((i % group) * 2 * PI) / group
          : (p.arrangement === 'alternate' || (p.arrangement === 'native' && (willow || gumLeaves))
              ? i * PI
              : i * 2.39996) +
            phase +
            j() * (p.arrangement === 'native' ? 0.45 : 0.072)
      if (conifer) {
        // Honour explicit spiral, opposite and whorled arrangements.
        axis
          .copy(tangent)
          .multiplyScalar(0.6 + 0.23 * j() + 0.45 * t)
          .addScaledVector(shootU, cos(a) * 0.8)
          .addScaledVector(shootV, sin(a) * 0.8)
        axis.y -= p.droop * (1 - t * 0.54)
        axis.normalize()
        across.copy(shootU).multiplyScalar(-sin(a)).addScaledVector(shootV, cos(a))
        across
          .addScaledVector(axis, -across.dot(axis))
          .normalize()
          .applyAxisAngle(axis, j() * 0.79)
        const size = shootLength(shootSettings, conifer) * (1 + j() * 0.14)
        blade(sprayBase, axis, across, size, cluster, localTint, width * conifer.aspect)
        continue
      }
      axis
        .set(cos(a), j() * 0.74 + 0.39 - p.droop, sin(a))
        .addScaledVector(tangent, willow ? 1.15 : 0.47)
        .addScaledVector(up, profile.upright ?? 0)
        .normalize()
      if (crownForm?.plates) axis.setY(axis.y * 0.45).normalize()
      across.set(-sin(a), 0, cos(a)).applyAxisAngle(axis, j() * (crownForm?.plates ? 0.6 : 0.97))
      if (gumLeaves) {
        // Adult gum leaves hang on angled petioles, with the blade often
        // close to vertical. Keep some outward lift on the youngest pair.
        axis.y -= (0.94 + 0.3 * p.droop - 0.34 * t) * (1 - 0.73 * (profile.gumJuvenile ?? 0))
        axis.normalize()
        across
          .crossVectors(axis, up)
          .normalize()
          .applyAxisAngle(axis, j() * 1.34)
      }
      const size =
        (adultGumLength ?? p.leafSize * scale) *
        (profile.lengthScale ?? 1) *
        bladeScale *
        (1 + j() * 0.31) *
        (spruce || pine ? 1.36 : 1)
      blade(sprayBase, axis, across, size, cluster, localTint)
      // Solitary axillary flowers or fruit share a node with the upper leaves.
      // Keep the leaf pair intact and sample only once per node.
      if (axillary && reproductive && i % group === 0 && t > 0.46 && organRand() < p.organDensity * (ulmo ? min(1, 1.7 * Math.hypot(sprayBase.x, sprayBase.z) / (h * p.spread) + max(0, sprayBase.y / h - 0.75)) : 1)) {
        const facing = axillary === 'longstalk'
          ? axis.clone().multiplyScalar(0.27).sub(up).normalize()
          : ulmo ? axis.clone().multiplyScalar(0.5).add(fold.set(sprayBase.x, 0, sprayBase.z).normalize()).addScaledVector(up, 0.6).normalize()
          : axis.clone().addScaledVector(tangent, 0.68).addScaledVector(up, 0.34).normalize()
        const side = across.clone().addScaledVector(facing, -across.dot(facing)).normalize()
        blade(sprayBase, facing, side, size * p.organSize * (ulmo ? 1.3 : 1), cluster, localTint * (ulmo ? 1.9 : 1), 0.5, true)
      }
    }
  }
  // Crossed sprays of long stamens sit above the leaves at the shoot tip.
  function plume(tip, cluster, tint) {
    if ((p.species === 'Coast Banksia' || p.species === 'Firewood Banksia') && p.shape === 'brush') {
      // One upright cylindrical spike per flowering shoot. Keep the
      // silhouette on crossed cards at distance, and a single close-up axis.
      if (leafRand() > p.density * 0.24) return
      const dir = radial(leafRand() * 2 * PI)
        .multiplyScalar(0.26)
        .add(up)
        .normalize()
      const size = scale * p.leafSize * (1.05 + 0.16 * j())
      const side = dir.clone().cross(radial(0)).normalize()
      for (let k = 0; k < (p.detail === 'closeup' ? 1 : 2); k++)
        blade(tip, dir, side.clone().applyAxisAngle(dir, (k * PI) / 2), size, cluster, tint, 0.29, true)
      return
    }
    const count = Math.round(
      p.density * (p.shape === 'silk' ? 3 : p.species === 'Chinese Fringetree' ? 8 : 5),
    )
    const phase = leafRand() * 2 * PI
    for (let k = 0; k < count; k++) {
      const a = phase + k * 2.4
      const dir = radial(a)
        .addScaledVector(up, 1.15 + 0.6 * j())
        .normalize()
      blade(
        tip,
        dir,
        radial(a + PI / 2),
        scale * p.leafSize * (1.03 + 0.2 * j()),
        cluster,
        tint,
        0.58,
        true,
      )
    }
  }
  // Whole inflorescences on their own stream. `count` heads stand along the
  // line, so changing them moves neither a leaf nor a branch.
  function inflorescences(line, count, from, to, cluster, radiusAt, share = 1) {
    if (!blossoms || !reproductive || cards || !p.density) return
    if (blossoms.outer && !radiusAt && !crownShoots.done) return crownShoots.push([line, count, from, to, cluster])
    count *= bloomRate * min(1.4, p.density) * share
    const { high, width: half } = flowerSpan(blossoms, p)
    const heads = Math.floor(count + flowerRand())
    for (let i = 0; i < heads; i++) {
      const t = min(1, from + (to - from) * (1 - (i + 0.7 * flowerRand()) / heads))
      const start = at(line, t)
      const a = flowerRand() * 2 * PI
      const around = radial(a)
      if (radiusAt) start.addScaledVector(around, radiusAt(t))
      const outward = start.clone().sub(cluster).setY(0)
      if (outward.lengthSq() < 1e-8) outward.copy(around)
      outward.normalize()
      const dir = new V()
      switch (blossoms.pose) {
        // Face the open sky from the outside of the crown.
        case 'sun': dir.set(start.x - trunk.at(-1).x * 0.6, 0, start.z - trunk.at(-1).z * 0.6).normalize().addScaledVector(up, 0.75).addScaledVector(around, 0.4); break
        case 'up': dir.copy(up).addScaledVector(around, 0.26).addScaledVector(outward, 0.12); break
        case 'down': dir.copy(up).negate().addScaledVector(around, 0.3); break
        case 'plumb': dir.copy(up).negate().addScaledVector(around, 0.05); break
        case 'hang': dir.copy(around).multiplyScalar(0.75).addScaledVector(outward, 0.4).addScaledVector(up, -0.75); break
        case 'droop': dir.copy(around).multiplyScalar(0.8).addScaledVector(outward, 0.35).addScaledVector(up, -0.35 + 0.5 * flowerRand()); break
        default: dir.copy(outward).multiplyScalar(radiusAt ? 0 : 0.62).addScaledVector(around, radiusAt ? 1 : 0.62).addScaledVector(up, radiusAt ? 0.1 : 0.62)
      }
      dir.normalize()
      const side = radial(a + PI / 2)
      side.addScaledVector(dir, -side.dot(dir)).normalize()
      const size = scale * p.leafSize * blossoms.size * bloomSize * (0.86 + 0.28 * flowerRand())
      // A detailed crown replaces each card by one solid head.
      for (let k = 0; k < (detail ? 1 : 2); k++)
        blade(start, dir, k ? side.clone().applyAxisAngle(dir, PI / 2) : side, size, cluster, detail ? 1.5 * (blossoms.light ?? 1) : 1.5, half, true, k)
    }
  }
  // Shoots wait here until the whole crown is known. Bloom then favours
  // those at its surface and keeps off sprouts on the bole.
  const crownShoots = []
  function openShoots() {
    crownShoots.done = true
    const middle = (line) => line[line.length >> 1]
    const bin = ({ x, y, z }) => 12 * Math.floor((10 * y) / h) + Math.floor((Math.atan2(z, x) / PI + 1) * 5.99)
    const widest = new Map()
    for (const [line] of crownShoots) {
      const q = middle(line)
      widest.set(bin(q), max(widest.get(bin(q)) ?? 0, Math.hypot(q.x, q.z)))
    }
    const stem = max(p.radius * (h / 10) * 1.6, 0.095 * h)
    // The few lowest shoots hang in front of the bole and stay leafy.
    const low = crownShoots.map(([line]) => middle(line).y).sort((a, b) => a - b)[Math.floor(crownShoots.length * 0.03)]
    const shares = crownShoots.map(([line]) => {
      const q = middle(line), reach = Math.hypot(q.x, q.z)
      if (q.y < low) return 0
      if (q.y < (p.start + 0.18) * h && Math.hypot(q.x - at(trunk, q.y / h).x, q.z - at(trunk, q.y / h).z) < stem) return 0
      return 1 - blossoms.outer * (1 - max(reach / max(0.01, widest.get(bin(q))), (q.y / h - 0.6) * 2.5) ** 2)
    })
    if (blossoms.crest) {
      // Bloom gathers on the sunlit top of each dome of the crown.
      const cell = ({ x, z }) => 400 * Math.round(x / (0.05 * h)) + Math.round(z / (0.05 * h))
      const roof = new Map()
      for (const [line] of crownShoots) roof.set(cell(middle(line)), max(roof.get(cell(middle(line))) ?? 0, middle(line).y))
      crownShoots.forEach(([line], i) => {
        const q = middle(line)
        shares[i] *= max(0, 1 - (roof.get(cell(q)) - q.y) / (blossoms.crest * h)) * min(1, max(0.1, (q.y / h - p.start) * 3))
      })
    }
    const mean = shares.reduce((a, b) => a + b, 0) / max(1, shares.length)
    crownShoots.forEach((shoot, i) => {
      if (shares[i] > 0) inflorescences(...shoot, undefined, shares[i] / mean)
    })
  }
  // Use the foliage RNG so changing blossom density cannot move a branch.
  function flowers(line, cluster, tint) {
    const pendant = p.shape === 'raceme'
    const direction = p.species === 'Brazilian Coral Tree' ? 1 : -1
    const count = Math.round(p.density * (pendant ? 2 : line.length * 1.43))
    for (let i = 0; i < count; i++) {
      const start = at(line, (i + leafRand()) / count)
      const a = leafRand() * 2 * PI
      const length = scale * p.leafSize * (2.1 + 0.56 * j()) * (0.77 + p.droop)
      const n = pendant ? 17 : 6
      for (let k = 0; k < n; k++) {
        const t = k / n,
          az = a + k * 2.4
        const base = pendant
          ? start
              .clone()
              .addScaledVector(up, direction * t * length)
              .addScaledVector(radial(a), t * t * length * 0.13)
          : start
        if (pendant) origins.set(base, origins.get(start))
        const dir = radial(az)
          .addScaledVector(up, pendant ? direction * (0.55 + t) : 0.93 * j())
          .normalize()
        const size = p.leafSize * scale * (pendant ? 0.55 - 0.23 * t : 0.46) * (1 + 0.19 * j())
        blade(
          base,
          dir,
          radial(az + PI / 2).applyAxisAngle(dir, j() * 0.85),
          size,
          cluster,
          tint,
          0.54,
          true,
        )
      }
    }
  }
  // Araucaria carries tightly overlapping leaves around the entire branch.
  function scales(line, tint) {
    if (cards) return branchCard(line, tint)
    const count = Math.round(p.density * response.spacing * (line.length - 1) * (puzzle ? 8 : 6))
    for (let m = 0; m < count; m++) {
      const t = (m + leafRand()) / count
      const base = at(line, t)
      const dir = at(line, min(1, t + 0.02))
        .sub(base)
        .normalize()
      const normal = dir
        .clone()
        .cross(Math.abs(dir.y) > 0.95 ? axis.set(1, 0, 0) : up)
        .normalize()
      normal.applyAxisAngle(dir, m * 2.4 + (puzzle ? 0.042 : 0.15) * j())
      const side = dir.clone().cross(normal)
      const size = p.leafSize * scale * (1.06 + 0.2 * j())
      blade(base, dir.addScaledVector(normal, 0.84).normalize(), side, size, line[0], tint)
    }
  }
  function whorl(i, u, offset) {
    const tier = Math.floor(i / 5)
    const t = (tier + 0.32) / Math.ceil(p.branches / 5)
    const a = offset + (i * 2 * PI) / 5 + tier * 0.54 + r() * p.irregularity * 0.24
    const base = at(trunk, p.start + (0.99 - p.start) * t)
    const reach = h * p.spread * (1 - t ** 2.37) * (0.98 + 0.134 * r())
    const delta = radial(a).multiplyScalar(reach)
    delta.y = reach * (p.lift - 0.49 + 0.35 * u - p.droop * 0.4)
    if (swept) delta.x += reach * 0.51
    const main = limb(base, delta, p.radius * (0.19 - 0.11 * u), 21, 8, 1, -0.22)
    scales(main, 0.93)
    for (let k = 0; k < p.forks; k++) {
      const start = at(main, 0.23 + (0.72 * k) / p.forks)
      const step = radial(a + (k % 2 ? -1 : 1) * (0.993 + 0.27 * r()))
        .addScaledVector(up, 0.42 + p.lift + 0.34 * r())
        .multiplyScalar(h * (0.044 + 0.068 * (1 - u)))
      const tip = limb(start, step, p.radius * 0.065, 8, 5, cards && !sketchAxes ? 'terminal' : 2, -0.19)
      scales(tip, 0.93 + 0.17 * rng())
    }
  }
  // Norfolk pines carry flat, regularly spaced sprays. Paraná pines leave
  // a long exposed trunk and bend their arms up into a shallow crown.
  function araucaria(i, offset) {
    const tier = Math.floor(i / 5)
    const t = (tier + 0.48 + r() * (parana ? 0.35 : 0.1)) / Math.ceil(p.branches / 5)
    const a = offset + (i * 2 * PI) / 5 + tier * 0.69 + r() * p.irregularity * 0.58
    const start = at(trunk, p.start + (0.995 - p.start) * t)
    const span = h * p.spread * (parana ? 1.13 - 0.85 * t : pow(1 - t, 0.74)) * (1 + 0.09 * r())
    const step = radial(a).multiplyScalar(span)
    step.y = parana
      ? (h * (0.831 + t * 0.1) - start.y) * (0.52 + p.lift)
      : span * (p.lift - 0.34 + 0.11 * r())
    if (swept) step.x += span * 0.45
    const arm = limb(
      start,
      step,
      p.radius * (parana ? 0.32 : 0.19) * (1 - 0.64 * t),
      15,
      8,
      1,
      parana ? -0.132 : -0.067,
    )
    for (let k = 0; k < p.forks; k++) {
      const f = (k + 0.72) / p.forks
      const origin = at(arm, parana ? 0.54 + 0.46 * f : f)
      for (const sign of [-1, 1]) {
        const reach = parana ? h * (0.04 + 0.092 * (1 - f)) : span * (0.31 - 0.21 * f) + h * 0.012
        const delta = radial(a + sign * (0.51 + 0.69 * (1 - f) + 0.12 * r())).multiplyScalar(reach)
        delta.y = parana
          ? h * (0.052 + t * 0.01 + 0.029 * r()) + (arm.at(-1).y - origin.y) * 0.59
          : reach * (0.13 - p.droop * 0.61 + 0.33 * r())
        const line = limb(
          origin,
          delta,
          p.radius * (parana ? 0.057 : 0.036),
          5,
          4,
          cards && !sketchAxes && !parana ? 'terminal' : 2,
          parana ? -0.12 : 0.085,
        )
        if (parana) {
          // The lower lengths of mature arms are bare. Carry the scale leaves
          // on spreading terminal shoots, with short upward-facing tips.
          for (const turn of [-1, 0, 1]) {
            const twig = radial(a + sign * 0.86 + turn * 1.17 + r() * 0.32).multiplyScalar(
              h * (0.041 + 0.016 * r()),
            )
            twig.y = h * (0.025 + 0.015 * r())
            const tip = limb(at(line, turn === 0 ? 1 : 0.7), twig, p.radius * 0.022, 3, 3, 'terminal', -0.095)
            if (conifer) spray(tip, tip[0], 0.82 + 0.36 * f)
            else scales(tip, 0.82 + 0.36 * f)
          }
        } else spray(line, origin, 0.78 + 0.32 * f, 1.15 - 0.4 * t)
      }
    }
  }
  // Repeated Y forks carry dense terminal rosettes on a domed crown.
  function dragonBranch(base, a, u) {
    const reach = h * p.spread * (1 - 0.794 * u) * (0.704 + 0.094 * r() * p.irregularity)
    // Cabbage trees carry a few large leaves on each upright branch end.
    const rise = crownForm?.rosette
      ? h * (0.58 + 0.22 * u) - base.y
      : h * (0.418 + 0.384 * u ** 0.913 + (p.lift - 0.5) * 0.24) - base.y
    const delta = radial(a).multiplyScalar(reach)
    delta.y = rise
    if (swept) delta.x += reach * 0.52
    function fork(origin, angle, depth, count, radius) {
      const dir = radial(angle).multiplyScalar(h * p.spread * (depth === 0 ? 0.21 : 0.095))
      dir.y = h * (0.057 + 0.016 * r() + 0.009 * u)
      const tip = limb(origin, dir, radius, 4, 6, 2, -0.065, 0.68).at(-1)
      if (count > 1) {
        const left = Math.floor(count / 2)
        fork(tip, angle - 0.99 + r() * 0.55, depth + 1, left, radius * 0.68)
        fork(tip, angle + 0.99 + r() * 0.55, depth + 1, count - left, radius * 0.68)
        return
      }
      const blades = Math.round((crownForm?.rosette ?? 38) * p.density)
      const phase = leafRand() * 2 * PI
      for (let k = 0; k < blades; k++) {
        const v = k / blades,
          az = k * 2.4 + phase
        const tilt = (1 - v) * 1.837 + p.droop + 0.16 * j()
        const direction = radial(az).multiplyScalar(sin(tilt)).addScaledVector(up, cos(tilt))
        blade(
          tip,
          direction,
          radial(az + PI / 2),
          scale * p.leafSize * (2.12 + 0.46 * j()),
          tip,
          0.72 + v * 0.54,
        )
      }
    }
    const stem = limb(base, delta, p.radius * (0.49 - 0.24 * u), 9, 10, 1, -0.084, 0.64)
    for (const sign of [-1, 1]) {
      fork(stem.at(-1), a + sign * 1.12, 0, p.forks, p.radius * 0.21)
    }
  }
  function rosette(origin, tilt, a) {
    const cabbage = p.species === 'Cabbage Tree' || !!crownForm?.tuft
    const amount = Math.round(p.density * (crownForm?.tuft ?? (quiver ? 68 : cabbage ? 142 : 172)))
    for (let k = 0; k < amount; k++) {
      const angle = k * 2.39996 + a
      const age = k / amount
      const polar =
        (quiver ? 1.42 : cabbage ? 1.85 : 1.72) * Math.sqrt(age) +
        p.droop * 0.39 +
        0.092 * sin(7 * angle)
      const dry = !quiver && age > (cabbage ? 0.91 : 0.87) && p.habit !== 'pruned'
      const side = radial(angle + PI / 2)
      const dir = radial(angle)
        .multiplyScalar(sin(polar))
        .addScaledVector(up, cos(polar))
        .addScaledVector(radial(a), tilt)
        .normalize()
      if (cabbage) dir.addScaledVector(up, -0.81 * age ** 1.7).normalize()
      if (dry) dir.addScaledVector(up, -1.04 - 1.7 * age).normalize()
      const first = foliage.count
      blade(
        origin,
        dir,
        side,
        scale * p.leafSize * ((quiver ? 1.98 : cabbage ? 3.51 : 2.15) + 0.42 * j()) * (dry ? (cabbage ? 1.11 : 0.8) : 1),
        origin,
        1.29 - (0.63 * k) / amount,
        width,
      )
      if (dry && !extra && p.shape === 'sword')
        for (let b = first; b < foliage.count; b++) {
          foliage.tint[3 * b] *= 1.86
          foliage.tint[3 * b + 1] *= 0.86
          foliage.tint[3 * b + 2] *= 0.66
        }
    }
  }
  function yuccaArm(base, a, u) {
    const span = h * p.spread * (1.15 - 0.82 * u) * (0.88 + 0.33 * r())
    const delta = radial(a).multiplyScalar(span)
    delta.y = h * ((cabbage ? 0.15 : 0.053) + p.lift * 0.19 + 0.089 * r())
    if (swept) delta.x += span * 0.43
    const arm = limb(
      base,
      delta,
      p.radius * (cabbage ? 0.497 : 0.655),
      9,
      9,
      1,
      cabbage ? -0.093 : -0.17,
      0.78,
    )
    const count = 1 + Math.floor(rng() * p.forks * 0.72)
    for (let k = 0; k < count; k++) {
      const start = at(arm, 1 - (k / count) * 0.73)
      const angle = a + k * 2.4
      const step = radial(angle).multiplyScalar(h * (0.044 + 0.1 * rng()))
      step.y = h * (0.098 + (cabbage ? 0.109 : 0.17) * rng())
      const tip = limb(start, step, p.radius * (cabbage ? 0.298 : 0.417), 6, 7, 2, -0.09, 0.77).at(-1)
      rosette(tip, 0.29, angle)
    }
  }
  // Split succulent arms in alternating planes. Bound the depth independently
  // of the number of leaves so the bare skeleton is identical.
  function aloeFork(start, a, span, radius, depth) {
    const step = radial(a).multiplyScalar(h * p.spread * span)
    step.y = h * (0.101 + 0.022 * r() + 0.07 * p.lift) * (0.814 + 0.16 * depth)
    const end = limb(start, step, radius, 5, 7, 1, -0.074, 0.67).at(-1)
    if (depth > 0) {
      for (const sign of [-1, 1])
        aloeFork(end, a + sign * (0.97 + 0.27 * r()), span * 0.612, radius * 0.72, depth - 1)
    } else rosette(end, 0.24, a)
  }
  const tuft = !drawnTrunk && crownForm?.tuft
  if (!drawnTrunk && (joshua || tuft)) rosette(at(trunk, 1), 0, 0)
  const bough =
    !drawnTrunk &&
    form &&
    scaffold(p, form, trunk, { at, limb, radial, r, gumRadius, crownRand: random(p.seed + 31543) })
  // Round off the outline of broadleaf crowns and rein in stray leaders.
  const dome = !palm && !bush && !swept && !coast ? seaGrape || ghaf ? (ghaf ? 0.85 : 0.5) : crownDome(crownForm, p) : 0
  const shell = dome ? crownShell(p, trunk, crownForm) : null
  const offset = r() * PI
  // A country crown may draw its own skeleton in place of the boughs.
  const drawn = !drawnTrunk && coastCrowns[crownForm?.draw]
  if (drawn)
    drawn({
      h, p, trunk, leaders, at, limb, blade, radial, rand: leafRand, up,
      // Boughs keep their place when the leaf density changes.
      bones: random(p.seed + 2073),
      bend: (size, dir, side, turn, fold) => bendBlade(foliage, bladeRows, width, size, dir, side, turn, fold),
      flower: (line) => inflorescences(line, 1, 1, 1, line[0]),
    })
  for (let i = 0; !drawnTrunk && !drawn && i < p.branches; i++) {
    // A different sequence from the whorl angle avoids removing a whole
    // sector on juvenile crowns.
    const rank = (i * 0.754877666) % 1
    // Independent streams keep existing limbs in place when new buds open.
    if (p.growth) {
      if (rank > 0.22 + p.development * 1.6) continue
      rng = random(p.seed + 104729 * (i + 1))
      leafRand = random(p.seed + 104729 * (i + 1) + 893)
    }
    const u = (i + 0.5 + r() * 0.32) / p.branches
    let a = tiers ? tiers[i].angle + offset + r() * 0.22 : i * 2.39996 + offset + r() * 0.44
    if (canes) {
      cane(p, trunk, i, a, { at, limb, blade: inOrder(blade), r, j, card: cards && branchCard, heads: !!bush })
      continue
    }
    const fork = bough && bough(i, a)
    if (fork) a = fork.direction
    if (!bush && !palm && p.habit === 'pollarded') {
      const start = at(trunk, 0.75 + 0.239 * u)
      const tip = limb(
        start,
        radial(a)
          .multiplyScalar(h * (0.12 + 0.147 * u))
          .addScaledVector(up, h * (0.14 + 0.07 * r())),
        p.radius * 0.51,
        9,
        12,
        1,
        -0.041,
        0.69,
      ).at(-1)
      for (let q = 0; q < 6; q++) {
        const delta = radial(a + q * 2.39996).multiplyScalar(h * (0.044 + 0.066 * rng()))
        delta.y = h * (0.132 + 0.164 * rng())
        const shoot = limb(tip, delta, p.radius * 0.13, 7, 6, 2, 0.045)
        spray(shoot, tip, 1.07, 2.44)
        for (let j = 0; j < 4; j++) {
          const twig = limb(
            at(shoot, 0.42 + j * 0.146),
            radial(j * 2.4 + a)
              .multiplyScalar(0.045 * h)
              .addScaledVector(up, 0.051 * h),
            0.037 * p.radius,
            4,
            4,
            'terminal',
          )
          spray(twig, tip, 1.05, 0.93)
        }
      }
      continue
    }
    if (palm && p.habit === 'pollarded' && i % 3 !== 0) continue
    if (palm && p.habit === 'pruned' && u < 0.28) continue
    if (!bush && fracture(p.habit, u, a, rank)) {
      const start = at(trunk, p.start + (1 - p.start) * u)
      const delta = radial(a).multiplyScalar(h * p.spread * (0.081 + 0.317 * rng()) * (1 - 0.59 * u))
      delta.y = h * (0.018 + 0.091 * rng())
      const radius = p.radius * (0.46 - 0.33 * u)
      const broken = limb(start, delta, radius, 8, 10, 1, 0.024, 0.49)
      for (let j = 0; j < 4; j++) {
        const shard = delta
          .clone()
          .normalize()
          .multiplyScalar(radius * (0.72 + 1.95 * rng()))
          .addScaledVector(radial(j * 1.57), radius * 0.41)
        limb(at(broken, 0.964), shard, radius * 0.168, 3, 4, 2)
        splinter()
      }
      continue
    }
    if (bush) {
      shrubStem(p, trunk, i, a, {
        at, limb, spray, blade: inOrder(blade), r, j, leafRand, bloomCard: inOrder(bloomCard), cards, tufted: tipSpray,
        bough: boughs && {
          card: (line, light) => branchCard(Object.assign(line, { bough: true }), light),
          path(origin, step, radius, rows, sides, level, arch = 0) {
            const line = Array.from({ length: rows + 1 }, (_, k) => {
              const t = k / rows, point = origin.clone().addScaledVector(step, t)
              point.y += 2 * arch * Math.hypot(step.x, step.z) * t * (1 - t)
              return point
            })
            // Whatever stands on it belongs to the wood that it starts from.
            const host = origins.get(origin)
            carriers.set(line, host)
            for (const point of line) origins.set(point, host)
            return line
          },
        },
      })
      continue
    }
    if (coast) {
      montereyBranch(p, trunk, coast, a, u, { at, limb, spray, r, rows })
      continue
    }
    if (traveller) {
      // Two opposing ranks of long petioles open like a fan. The blades
      // turn about the rachis, with irregular tears supplied by the atlas.
      const sign = i % 2 === 0 ? 1 : -1
      const angle = sign * (0.025 + 1.41 * u + 0.043 * r())
      const base = at(trunk, 0.992 - 0.083 * u)
      const dir = new V(sin(angle), cos(angle), r() * 0.14).normalize()
      const length = (h * (0.359 - 0.147 * u + 0.019 * r()) * p.spread) / 0.568
      const step = dir.clone().multiplyScalar(length)
      // Broad clasping sheaths narrow into a stalk that runs on as the midrib.
      const line = limb(base, step, p.radius * (0.47 - 0.12 * u), 10, 7, 1, 0.041, 0.2)
      const tip = line.at(-1)
      const bend = angle + sign * (u * p.droop + 0.15 * r())
      const bladeDir = new V(sin(bend), cos(bend), r() * 0.21).normalize()
      const side = new V(cos(bend), -sin(bend), 0.85 * r()).normalize()
      if (i < Math.round(p.branches * Math.min(1, p.density / 1.45)))
        blade(
          tip,
          bladeDir,
          side,
          scale * p.leafSize * (10.54 - 2.56 * u + 1.18 * j()),
          base,
          1.06 + 0.18 * j(),
        )
      continue
    }
    if (tuft) {
      // Old stems of a broad-leaved cabbage tree carry one or two offsets.
      if (i) yuccaArm(at(trunk, 0.62 + 0.2 * u), a, 0.7 * u)
      continue
    }
    if (quiver) {
      aloeFork(
        at(trunk, p.start + (1 - p.start) * u),
        a,
        0.503 * (1 - 0.75 * u),
        p.radius * (0.41 - 0.12 * u),
        p.forks >= 6 ? 3 : 2,
      )
      continue
    }
    if (norfolk || parana) {
      araucaria(i, offset)
      continue
    }
    if (joshua) {
      yuccaArm(at(trunk, p.start + (0.994 - p.start) * u), a, u)
      continue
    }
    if (fanPalm) {
      // Each Doum fork carries its own crown. Old fan leaves hang below
      // the younger blades until the tree is pruned.
      const leader = leaders[i % leaders.length]
      const rankSample = (i * 0.754877666) % 1
      const skirt = washingtonia ? 0.302 : windmill ? 0.129 : doum ? 0.217 : 0
      const dry = u < skirt && p.habit !== 'pruned'
      const rank = max(0, (u - skirt) / (1 - skirt))
      const start = at(leader, (doum ? 0.91 : 0.951) + (doum ? 0.089 : 0.048) * u)
      const tilt = dry
        ? -1.35 + (0.65 * u) / skirt + 0.087 * r()
        : (doum ? -1.12 : -0.81) +
          (doum ? 2.61 : 2.19) * rank +
          0.53 * (p.lift - 0.52) -
          0.44 * (p.droop - 0.26) +
          0.154 * r()
      const direction = radial(a).multiplyScalar(cos(tilt)).addScaledVector(up, sin(tilt))
      const stalk = direction
        .clone()
        .multiplyScalar(h * p.spread * (0.326 + 0.132 * rng()) * (doum ? 0.46 : 1))
      const tip = limb(
        start,
        stalk,
        p.radius * (doum ? 0.094 : 0.126),
        9,
        6,
        1,
        dry ? -0.028 : 0.086,
        0.44,
      ).at(-1)
      if (rankSample < p.density / 1.8) {
        const side = radial(a + PI / 2).applyAxisAngle(direction, 0.65 * j())
        const dir = direction
          .addScaledVector(up, dry ? -0.212 : 0.36 + 0.17 * rank - p.droop * 0.35)
          .normalize()
        side.addScaledVector(dir, -side.dot(dir)).normalize()
        const size = scale * p.leafSize * (doum ? 7.56 : 7.73) * (1 + 0.11 * j())
        if (curvedFans) fanBlade(tip, dir, side, size, 0.86 + rank * 0.32, dry)
        else blade(tip, dir, side, size, start, 0.84 + 0.31 * rank)
      }
      continue
    }
    if (puzzle) {
      whorl(i, u, offset)
      continue
    }
    if (dragon) {
      dragonBranch(at(trunk, p.start + (0.986 - p.start) * u), a, u)
      continue
    }
    if (waxPalm) {
      // The newest spear leaves rise at the centre. Older fronds arch
      // outwards from a tight crown and carry two ranks of hanging pinnae.
      const origin = at(trunk, 0.976 + 0.024 * u)
      const elevation = (u - 0.38) * 2.25 + (p.lift - 0.5) * 0.9 + r() * 0.12
      const reach = h * p.spread * (1.02 + 0.08 * r() - 0.18 * u)
      const step = radial(a).multiplyScalar(reach * cos(elevation))
      step.y = reach * sin(elevation)
      const rachis = limb(
        origin,
        step,
        p.radius * 0.24,
        strip ? 10 : 22,
        strip ? 4 : 7,
        1,
        (0.1 + 0.32 * p.droop) * (1 - 0.75 * u),
      )
      const pairs = Math.round(p.density * (42 + 3 * p.forks))
      if (strip) {
        frondCard(rachis, { azimuth: a, origin, leaflets: 2 * pairs, start: 0.105, reach: 3.3 * scale * p.leafSize, bank: (t) => u * 1.1 - 1.72 * p.droop - t * 0.3, light: 0.77 + 0.35 * u })
        continue
      }
      for (let m = 0; m < pairs; m++) {
        for (const side of [-1, 1]) {
          const t = 0.105 + (0.89 * (m + leafRand())) / pairs
          const dir = radial(a + side * (1.49 - 0.91 * t))
            .addScaledVector(up, u * 1.1 - 1.72 * p.droop - t * 0.3 + j() * 0.19)
            .normalize()
          const length = scale * p.leafSize * (0.63 + 2.67 * sin(PI * t) ** 0.63) * (1 + j() * 0.13)
          blade(
            at(rachis, t),
            dir,
            radial(a).addScaledVector(up, 0.19),
            length,
            origin,
            0.77 + 0.35 * u,
            width,
          )
        }
      }
      continue
    }
    if (feather?.bole) {
      growTreeFern(p, feather, i, { leaders, a, u, width, at, limb, blade, r, j, wood, foliage, card: strip && frondCard })
      continue
    }
    if (feather) {
      const origin = at(feather.canes ? leaders[i % leaders.length] : trunk, 0.96 + 0.039 * u)
      featherFrond(p, feather, origin, a, u, width, fern, { at, limb, blade, r, j, card: strip && frondCard })
      continue
    }
    if (palm) {
      const length = h * p.spread * (1.04 - 0.49 * u) * (0.89 + 0.17 * r())
      const origin = at(leaders[i % leaders.length], 0.914 + 0.086 * u)
      const step = radial(a)
        .multiplyScalar(length)
        .addScaledVector(up, lateralHeight * ((u - 0.54) * 0.44 + p.lift * 0.22 - p.droop * 0.16))
      const rachis = limb(origin, step, p.radius * 0.24, strip ? 9 : 18, strip ? 4 : 7, 1, 0.18 + 0.18 * p.droop)
      const pairs = Math.round(p.density * (26 + 2 * p.forks))
      if (strip) {
        frondCard(rachis, { azimuth: a, origin, leaflets: 2 * pairs, start: 0.105, reach: 3.78 * scale * p.leafSize, bank: (t) => 0.26 - p.droop * (1.3 - t), light: 0.78 + 0.35 * u })
        continue
      }
      for (let m = 0; m < pairs; m++)
        for (let side of [-1, 1]) {
          const t = 0.105 + (0.891 * (m + leafRand())) / pairs,
            base = at(rachis, t)
          const dir = radial(a + side * (1.22 - 0.88 * t))
            .addScaledVector(up, 0.26 - p.droop * (1.3 - t) + j() * 0.17)
            .normalize()
          const length = scale * p.leafSize * (0.98 + 2.8 * pow(sin(t * PI), 0.68)) * (1 + j() * 0.16)
          blade(base, dir, radial(a).addScaledVector(up, 0.16), length, origin, 0.78 + 0.35 * u, width)
        }
      continue
    }
    const tier = tiers
      ? tiers[i].t
      : crownForm?.tiers
        ? (Math.floor(u * crownForm.tiers) + 0.45 + 0.17 * r()) / crownForm.tiers
        : kapok
          ? (Math.floor(u * 4) + 0.4 + 0.15 * r()) / 4
          : layered
            ? (Math.floor(u * 6) + 0.46 + r() * 0.14) / 6
            : u
    // Keep lateral branches between whorls instead of stacking all
    // attachments at the same height and leaving bare rings of trunk.
    const level = nativeBoughs ? u + (tier - u) * (tiers ? 0.2 : 0.26) : tier
    // Each stem of a shrub ends in a bough of its own, so none finishes as a
    // bare spike. Outer stems clothe the side they lean to; the first fills the top.
    const stem = stemAngles.length ? i % leaders.length : -1
    const order = Math.floor(i / leaders.length)
    const highest = i + leaders.length >= p.branches
    const last = stem >= 0 && highest
    if (stem > 0) a = stemAngles[stem] + (order % 2 ? -1 : 1) * (last ? 0.25 : 0.7) + 0.35 * r()
    const spread = (stem * 0.618034 + order * 0.38) % 1
    // Rank of a side bough on its own stem, staggered between the stems.
    const rung = stem < 0 ? 0 : (order + spread) / Math.max(1, Math.floor((p.branches - 1) / leaders.length))
    const t = last || (highest && andean) ? 0.985 : stem >= 0
      ? max(p.start, 0.1) + (0.88 - max(p.start, 0.1)) * rung
      : grandidier
        ? 0.74 + 0.21 * p.start + u * (0.25 - 0.21 * p.start)
        : crownForm?.bole
          ? p.start + (0.986 - p.start) * (0.33 + 0.67 * level)
          : p.start + (0.986 - p.start) * level,
      base = fork ? fork.base : at(leaders[i % leaders.length], t)
    let profile = spruce ? pow(1 - u, 0.82) : pow(1 - u, oak ? 0.3 : 0.47) * (0.84 + 0.27 * sin(u * PI))
    if (grandidier) profile = 1 - 0.57 * u
    if (pohutukawa || palo || silk || fever) profile = 1.06 - 0.74 * u
    if (brazil || tualang) profile = 1.07 - 0.76 * u
    if (guanacaste) profile = 1.18 - 0.77 * u
    if (bristle) profile = (0.69 + 0.33 * sin(PI * u)) * (1 - 0.4 * u)
    if (swiss) profile = (0.87 + 0.26 * sin(PI * u)) * pow(1 - u, 0.52)
    if (patula) profile = (0.88 + 0.22 * sin(PI * u)) * pow(1 - u, 0.64) * (0.88 + 0.17 * sin(37 * u))
    if (mountainBirch || andean || argan) profile = 1.1 - 0.71 * u
    if (apple || rhodo) profile = (0.76 + 0.47 * sin(PI * u)) * (1 - 0.44 * u)
    if (orange) profile = 0.43 + 0.69 * pow(sin(PI * (0.062 + 0.934 * u)), 0.73)
    if (seaGrape || ghaf) profile = 1.16 - 0.76 * u
    if (alder) profile = 0.68 * pow(1 - u, 0.48)
    if (jack) profile = pow(1 - u, 0.42)
    if (birch) profile = pow(1 - u, 0.52) * (0.57 + 0.28 * sin(PI * u))
    if (silverBirch) profile = pow(1 - u, 0.47) * (0.68 + 0.45 * sin(PI * u))
    if (tulip) profile = pow(1 - u, 0.43) * (0.64 + 0.43 * sin(PI * u))
    if (oak) profile = pow(1 - u, 0.43) * (0.99 + 0.195 * sin(PI * u))
    if (cypress) profile = (0.966 + 0.079 * sin(PI * u)) * pow(1 - u, 0.31)
    if (yew) profile = (1.039 + 0.29 * sin(PI * u)) * pow(1 - u ** 2, 0.39)
    if (yellowwood) profile = 0.85 + 0.28 * sin(PI * u) - 0.43 * u
    if (kauri) profile = 0.91 + 0.23 * sin(PI * u) - 0.56 * u
    if (umbrella) profile = 1 - 0.47 * u
    if (willow && !ghaf) profile = 1 - 0.58 * u
    if (cedar) profile = pow(1 - u, 0.65)
    if (gum) profile = pow(1 - u, 0.31)
    if (baobab) profile = 0.86 - 0.54 * u
    if (olive) profile = 0.9 - 0.55 * u
    if (poinciana || banyan) profile = 1 - 0.74 * u
    if (redwood) profile = pow(1 - u, 0.59) * (0.81 + 0.29 * sin(PI * u))
    if (bald) profile = pow(1 - u, 0.58) * (0.79 + 0.33 * sin(PI * u))
    if (ginkgo) profile = (0.65 + 0.41 * sin(PI * u)) * pow(1 - u, 0.52)
    if (bald) profile = pow(1 - u, 0.7)
    if (p.species === 'Sweetgum') profile = pow(1 - u, 0.75)
    if (p.species === 'Southern Magnolia') profile = pow(1 - u, 0.5) * (0.99 + 0.15 * sin(PI * u))
    if (fig || cork || marula || floss) profile = 1.06 - 0.68 * u
    if (blackPine) profile = pow(1 - u, 0.29)
    if (whitePine) profile = pow(1 - u, 0.52)
    if (deodar) profile = pow(1 - u, 0.74)
    if (stone) profile = 1.04 - 0.71 * u
    if (rainbow) profile = pow(1 - u, 0.39) * (0.89 + 0.28 * sin(PI * u))
    if (aspen) profile = (0.88 + 0.55 * sin(PI * u)) * pow(1 - u, 0.43)
    if (kapok) profile = 1.17 - 0.91 * tier
    if (mangrove || redbud || chain) profile = 0.98 - 0.64 * u
    if (larch) profile = pow(1 - u, p.species === 'Tamarack' ? 0.79 : 0.67)
    if (beech) profile = 0.58 + 0.49 * sin(PI * (u + 0.05)) - 0.39 * u
    if (p.species === 'Mango') profile = (0.98 + 0.22 * sin(PI * u)) * (1 - 0.57 * u)
    if (p.species === 'Black Tupelo') profile = pow(1 - u, 0.61) * (0.79 + 0.41 * sin(PI * u))
    if (p.species === 'Tawa') profile = 0.37 + 0.67 * pow(sin(PI * (0.1 + 0.89 * u)), 0.68)
    if (crownForm) profile = branchReach(crownForm, u)
    // Unequal scaffolds leave windows between terminal sprays.
    if (p.species === 'Black Cherry') profile *= 0.94 + 0.32 * sin(3 * a + 7 * u)
    if (riverBirch) profile *= 0.76
    if (broadleaf) profile *= broadleaf.lower + (broadleaf.upper - broadleaf.lower) * u
    let reach = fork
      ? fork.reach
      : h * p.spread * profile * (0.87 + (0.11 + 0.28 * p.irregularity) * r())
    const tipScale = taper(base.y)
    if (spired) reach = min(reach, 0.006 * h + 0.5 * (crownTop - base.y))
    let rise =
      spruce || cedar
        ? h * (0.025 + (p.lift - 0.14) * 0.16 + 0.022 * r())
        : (h - base.y) * (p.lift * (0.71 + 0.27 * u) + 0.15 * u + 0.115 * r())
    if (grandidier) rise = (h * (0.88 + 0.053 * u) - base.y) * (0.7 + p.lift + 0.21 * r())
    if (pohutukawa || palo || fever) rise = (h - base.y) * (p.lift * (0.52 + 0.76 * u) + 0.15 * r())
    if (silk) rise = (h * (0.63 + u * 0.19) - base.y) * (0.51 + p.lift + 0.12 * r())
    if (kauri || brazil || tualang)
      rise = (h * (0.73 + 0.14 * u) - base.y) * (0.47 + p.lift) + h * r() * 0.05
    if (guanacaste) rise = (h * (0.58 + 0.21 * u) - base.y) * (0.46 + p.lift + 0.1 * r())
    if (swiss || patula) rise = h * (0.042 + p.lift * 0.22 + 0.02 * r())
    if (bristle) rise *= 0.67 + 0.52 * r()
    if (orange || apple || argan || rhodo || seaGrape)
      rise = (h * (0.73 + 0.26 * u) - base.y) * (0.26 + 0.5 * p.lift + 0.095 * r())
    if (orange) rise = h * (0.04 + 0.12 * u + 0.04 * r())
    if (ghaf) rise = (h * 0.9 - base.y) * (0.63 + p.lift * 0.53 + 0.09 * r())
    if (jack) rise *= 0.74 + 0.42 * r()
    if (oak) rise = (h - base.y) * (p.lift * (0.26 + 0.92 * u) + 0.1 * r())
    if (cypress) rise = h * (1 - u) * p.lift * 0.119
    if (yew) rise = h * (0.19 + p.lift * 0.29 + 0.39 * u) * (1 - 0.92 * u)
    if (yellowwood) rise = (h * (0.671 + 0.26 * u) - base.y) * (p.lift + 0.31) + 0.037 * h * r()
    if (umbrella) rise = (h * 0.886 - base.y) * (0.96 + 0.1 * r()) * p.lift * 1.85
    if (baobab || olive) rise = (h - base.y) * (p.lift * (0.51 + u * 0.78) + 0.2 * r())
    if (poinciana || banyan)
      rise = (h * ((banyan ? 0.44 : 0.62) + u * 0.29) - base.y) * (0.47 + p.lift + 0.09 * r())
    if (redwood || bald) rise = h * (0.021 + (p.lift - 0.23) * 0.19 + 0.02 * r() + 0.038 * u ** 18)
    if (fig || marula || cork || floss) rise = (h - base.y) * (p.lift * (0.52 + 0.72 * u) + 0.17 * r())
    if (cork || olive || palo || argan) {
      // Smaller trees fill the space above the first low fork unevenly.
      rise += (h - base.y) * (0.125 * (1 - u) + 0.068 * sin(a * 3.0))
    }
    if (layered && (whitePine || blackPine || deodar))
      rise = h * (0.026 + 0.18 * (p.lift - 0.31) + 0.043 * r())
    if (stone) rise = (h * (0.77 + u * 0.15) - base.y) * (p.lift + 0.46)
    if (kapok) rise = h * (0.05 + 0.08 * tier + 0.21 * (p.lift - 0.53) + 0.04 * r())
    if (larch) rise = h * (0.021 + 0.17 * (p.lift - 0.25) + 0.024 * r() + 0.026 * u)
    if (dawn) rise = h * (0.034 + 0.16 * (p.lift - 0.4) + 0.041 * u + 0.012 * r())
    if (giant) rise = h * (0.007 + 0.17 * (p.lift - 0.34) + 0.097 * u + 0.014 * r())
    if (mangrove || redbud || chain) rise = (h - base.y) * (p.lift * (0.66 + 0.51 * u) + 0.13 * r())
    if (babul) {
      // Form a rising dome. The outermost boughs finish below the central leader.
      rise = (h * (0.405 + 0.56 * u + r() * 0.043) - base.y) * (0.68 + p.lift)
    }
    if (jujube || hingot) rise = (h * (0.34 + 0.6 * u + r() * 0.087) - base.y) * (0.57 + p.lift)
    if (p.species === 'Andean Oak')
      rise = (h * (0.186 + 0.72 * u + 0.058 * r()) - base.y) * (0.43 + p.lift)
    if (silverBirch) rise = (h - base.y) * (p.lift * (0.54 + 0.36 * u) + 0.145 * r())
    if (birch) rise = (h - base.y) * (p.lift * (0.39 + 0.35 * u) + 0.077 * r())
    if (aspen) rise = (h - base.y) * (0.38 * p.lift + 0.22 * u + 0.086 * r())
    if (ginkgo) rise = (h - base.y) * (0.41 * p.lift + 0.047 * r() + 0.29 * u)
    if (quadrijuga) rise = (h * (0.64 + 0.29 * u + 0.105 * r()) - base.y) * (0.47 + p.lift)
    // Older lower limbs can descend while upper limbs still reach for light.
    if (crownForm?.lowerDrop) rise -= reach * crownForm.lowerDrop * (1 - u) ** 2
    if (dome) rise *= 1 - 0.52 * dome * (1 - u) ** 1.4
    if (fork) rise = fork.rise
    // The youngest boughs still point upwards beside the leader.
    if (spired) {
      // Stay below the leader, twigs included, or the top forks into a crown of equal tips.
      const room = crownTop - base.y
      rise = min(min(rise, 1.3 * room) + (1 - tipScale) * reach * (deodar ? 0.2 : 0.7), max(rise * tipScale, 0.8 * room))
    }
    // Preserve branch indices and random draws as the crown fills out. Stagger
    // expansion of the laterals instead of rerolling every fork each birthday.
    const expansion = p.growth ? 0.33 + 0.67 * min(1, max(0, p.development * 2.15 + 0.54 - rank)) : 1
    const length = Math.hypot(reach, rise * response.lateral) * expansion
    const minFork = lateralHeight * (redwood || bald || larch ? 0.009 + 0.047 * (1 - u) : 0.046)
    const d = radial(a)
      .multiplyScalar(reach * (umbrella ? 0.96 : 0.77))
      .addScaledVector(up, rise * (umbrella ? 0.97 : 0.83))
    if (mountainBirch || (andean && !quadrijuga) || bristle || seaGrape)
      d.x += reach * (mountainBirch ? 0.48 : 0.3)
    if (snow || lenga) d.x += reach * (snow ? 0.43 : 0.58)
    if (swept || blackPine) d.x += reach * (blackPine ? 0.36 : 0.56)
    if (p.growth) {
      const light = cos(a - (p.growth.sunAngle * PI) / 180)
      const bias = (1 - p.growth.sunlight / 100) * light * 0.32
      d.multiplyScalar(expansion * (1 + bias))
      d.x += reach * p.exposure * 0.2
    }
    if (shell && !fork) d.lerp(shell.limb(a, last ? (stem ? 0.5 + 0.34 * spread : 0.9) : stem > 0 ? 0.1 + 0.62 * rung : stem ? u : 0.5 + 0.38 * rung, reach / (h * p.spread * profile)).sub(base), dome)
    if (quadrijuga && highest) {
      // This bough carries its stem on, so it must not double back over the crown.
      const heading = leaders[i % leaders.length].at(-1).clone().sub(leaders[i % leaders.length].at(-4)).normalize()
      d.addScaledVector(heading, max(0, 0.75 * d.length() - d.dot(heading)))
    }
    if (shell && !fork) d.copy(shell.trim(d.add(base))).sub(base)
    const radius = fork
      ? p.radius * Math.sqrt(expansion) * fork.radius
      : p.radius *
        Math.sqrt(expansion) *
        (grandidier || crownForm?.bole ? 0.46 - 0.2 * u : 0.48 - 0.405 * u) *
        (spruce || redwood ? 0.44 : gum || oak ? 1.04 : 1)
    let arch
    if (fork?.gum) arch = 0.062 + 0.027 * r() - 0.021 * form.bend
    else if (fork) arch = form.bend * (0.112 * r() + (form.fill ? 0.073 : -0.026))
    else if (silverBirch) arch = 0.13 + 0.16 * (1 - u) * p.droop
    else if (ginkgo) arch = -0.093 * (1 - u)
    else if (crownForm) arch = crownForm.arch * (1 - 0.55 * u) + 0.027 * r()
    else if (stone || kapok || larch || patula) arch = -0.12
    else if (chain) arch = 0.18
    else if (spruce || redwood) arch = -0.09
    else if (willow) arch = ghaf ? 0.145 : 0.24
    else if (umbrella) arch = 0.11
    else arch = (oak ? 0.094 - 0.123 * u : 0) - 0.012 + 0.087 * r()
    const main = limb(base, d, radius, 12, rows === 3 ? 24 : 16, 1, arch)
    // Old or chronically stressed trees keep occasional bare lower scaffolds.
    if (p.dieback && (i * 0.414214 + 0.47) % 1 < p.dieback * (1 - u)) continue
    // Exposed snags leave the oldest windward limbs bare.
    if (bristle && (!p.growth || p.development > 0.5) && (i % 4 === 0 || (i % 3 === 0 && u > 0.64))) {
      const prong = radial(a - 0.6).multiplyScalar(h * 0.089)
      prong.y = h * (0.12 + 0.08 * r())
      limb(
        at(main, 0.68),
        prong,
        Math.min(radius * 0.38, childOriginCap(taperRadius(radius, 0.68, 1, p.tipRadius ?? 0.027))),
        7,
        6,
        2,
        -0.07,
      )
      continue
    }
    if (highest && (andean || !stem)) {
      // Leafy twigs clothe the tip of a stem, which would end as a bare spike.
      for (let k = andean ? 0 : 4; k < 9; k++) {
        const step = radial(k * 2.4 + 0.5 * r()).multiplyScalar(h * (0.045 + 0.02 * rng()))
        step.y = h * (0.02 + 0.022 * rng())
        const twig = limb(at(leaders[i % leaders.length], 0.8 + 0.022 * k), step, radius * 0.11, 3, 4, 'terminal')
        if (cards) branchCard(twig, 1)
        else spray(twig, base, 1, 1.3)
      }
    }
    if (organ === 'redbud') flowers(main, base, 1.19)
    if (blossoms?.wood) inflorescences(main, blossoms.wood, 0.16, 0.9, base, (t) => 0.9 * taperRadius(radius, t, 1))
    if (pillared && u < 0.5)
      for (let k = 0; k < 2; k++) {
        const top = at(main, 0.16 + 0.34 * (k + props()))
        const foot = radial(6.3 * props()).multiplyScalar(0.03 * h * props()).add(top)
        foot.y = 0
        pillar(top, foot, p.radius * (0.08 + 0.3 * props() ** 2))
      }
    if (banyan && u < 0.67) {
      // Separate pendant roots from mature props that have reached the ground.
      const anchor = at(main, 0.44 + 0.43 * rng())
      for (let k = 0; k < 4; k++) {
        const top = k === 0 ? anchor : at(main, 0.42 + 0.57 * rng())
        const drop = k === 0 ? top.y : top.y * (0.23 + rng() * 0.68)
        const foot = top.clone().add(new V(h * r() * 0.012, -drop, h * r() * 0.012))
        if (k === 0) {
          // Props thicken with age, and later roots fuse with the first one.
          const age = props()
          const girth = p.radius * (0.12 + 0.24 * age * age)
          contactRoot('base', foot, top.clone().sub(foot), girth, 10, 10, 1, 0, 0.55)
          const kept = rng
          rng = props
          for (let q = 0; q < 1 + 2 * age; q++) {
            const side = foot.clone().addScaledVector(radial(6.3 * props()), girth * (1 + 0.7 * props()))
            contactRoot('base', side, top.clone().sub(side), girth * (0.42 + 0.3 * props()), 10, 7, 1, 0, 0.5)
          }
          // Thin rootlets run out from the foot and slip under the soil.
          if (!site)
            for (let q = 0; q < 3; q++) {
              const way = radial(2.1 * q + 1.5 * props())
              const start = foot.clone().addScaledVector(way, 0.6 * girth)
              start.y = girth * (0.25 + 0.35 * props())
              const reach = way.multiplyScalar(girth * (1.5 + 1.9 * props())).setY(-1.1 * start.y)
              limb(start, reach, girth * (0.13 + 0.1 * props()), 5, 6, 2, -0.12, 0.3)
            }
          rng = kept
        }
        else limb(top, foot.sub(top), p.radius * 0.035, 10, 6, 1)
      }
    }
    const forks = fork?.gum ? Math.max(1, Math.round(p.forks * (0.69 + 0.12 * r()))) : p.forks
    for (let f = 0; f < forks; f++) {
      if (p.growth) {
        if ((f * 0.618034) % 1 > 0.18 + p.development * 1.55) continue
        const bud = p.seed + 104729 * (i + 1) + 4441 * (f + 1)
        rng = random(bud)
        leafRand = random(bud + 893)
      }
      const v = (f + 0.6 + r() * 0.31) / forks
      const begin =
        andean ||
        kauri ||
        brazil ||
        tualang ||
        guanacaste ||
        jack ||
        stone ||
        kapok ||
        grandidier ||
        silk ||
        fever
          ? 0.61
          : umbrella || willow || baobab || poinciana || blackPine
            ? 0.5
            : oak || gum || olive || banyan
              ? 0.35
              : 0.17
      const forkStart = fork?.gum ? (fork.last ? 0.04 : form.fill ? 0.3 : 0.36) : fork ? (form.fill ? 0.19 : 0.43)
        : p.species === 'Black Cherry' ? 0.66 : p.species === 'Sassafras' ? 0.57
          : crownForm?.forkStart ?? begin
      // The bough that ends a leaning polylepis stem is leafy from its base.
      const tAttach = andean && highest ? 0.08 + 0.92 * v : forkStart + (1 - forkStart) * v
      const anchor = at(main, tAttach)
      // The last fork continues the parent axis. The others grow out to either side.
      const phi =
        a +
        (f % 2 === 0 ? -1 : 1) *
          (fork?.gum
            ? f === forks - 1
              ? 0.18 + 0.22 * r()
              : 0.52 + (1 - v) * 0.9 + 0.37 * r()
            : nativeBoughs
              ? f === p.forks - 1
                ? r() * 0.12
                : 0.48 + (1 - v) * 0.82 + r() * 0.21
              : 0.32 + (1 - v) * 1.19 + r() * 0.35)
      let extension =
        (spruce
          ? lateralHeight * (0.012 + 0.096 * (1 - u))
          : fork
            ? max(lateralHeight * 0.057, length * (0.26 + 0.15 * (1 - v)))
            : cypress
              ? lateralHeight * (0.015 + 0.049 * (1 - u))
              : max(minFork, length * (0.21 + 0.17 * (1 - v)))) *
        tipScale *
        (0.98 + 0.28 * r())
      // The last fork of a short bough must not shoot far past its neighbours.
      if (spired && spruce && f === forks - 1) extension = min(extension, 0.5 * length)
      const forkDir = radial(phi).multiplyScalar(
        extension * (spruce ? 1 : narrow ? 0.42 : yew ? 0.66 : 0.87),
      )
      forkDir.y = extension * (spruce ? 0.1 + r() * 0.18 : 0.47 + p.lift * 0.55 + r() * 0.52)
      if (crownForm) forkDir.y *= crownForm.forkLift
      if (broadleaf) forkDir.y *= broadleaf.fork + (1 - broadleaf.fork) * u * v
      if (last && !stem) forkDir.y *= 0.5
      if (dome) forkDir.y *= crownForm?.flat ? 0.4 : 1 - 0.55 * dome * (1 - u)
      // Beeches hold their foliage in level plates with open air between them.
      if (crownForm?.plates) forkDir.y = extension * (crownForm.plates * (0.5 + r()) + 0.9 * u ** 5)
      if (silverBirch) forkDir.y *= 0.89 - 0.81 * v * p.droop
      if (aspen || birch) forkDir.y *= 0.69
      if (mountainBirch) {
        forkDir.x += extension * 0.32
        forkDir.y *= 0.57 + 0.36 * v
      }
      if (ginkgo) forkDir.y *= 0.37 + 0.71 * v
      if (yellowwood) forkDir.y *= 0.68 + 0.26 * v
      if (yew) forkDir.y = h * (0.714 - 0.344 * v + 0.242 * u + 0.045 * r()) - anchor.y
      if (nativeBoughs && spruce)
        forkDir.y += extension * (0.26 * v - 0.26 + 0.24 * sin(8 * f + a * 1.43))
      if (oak) forkDir.y = extension * (0.15 + 0.68 * u + 0.54 * r() * 0.95 + 0.17 * sin(v * PI))
      if (layered || redwood || bald || larch || swiss || patula) forkDir.y *= 0.29
      if (larch) forkDir.y += extension * (0.15 * u - 0.24 * p.droop * (1 - v))
      if (giant) forkDir.y += extension * (0.32 * v - 0.19 * (1 - u))
      if (silk) forkDir.y = h * (0.72 + u * 0.18 + 0.031 * r()) - anchor.y
      if (grandidier) forkDir.y = h * (0.916 + 0.046 * u + 0.031 * r()) - anchor.y
      if (kauri || brazil || tualang || guanacaste)
        forkDir.y =
          h * ((guanacaste ? 0.7 : 0.81) + u * (guanacaste ? 0.19 : 0.115) + 0.05 * r()) - anchor.y
      if (kauri) forkDir.y += h * (0.136 * u - 0.119 * v - 0.024)
      if (stone) forkDir.y = h * (0.83 + 0.13 * u + 0.032 * r()) - anchor.y
      if (kapok) forkDir.y = h * (0.072 + 0.041 * r())
      if (poinciana || banyan)
        forkDir.y = h * ((banyan ? 0.57 : 0.69) + u * 0.23 + 0.037 * r()) - anchor.y
      if (baobab) forkDir.y *= 1.37
      if (umbrella) forkDir.y = h * (0.93 + 0.026 * r()) - anchor.y
      if (willow) forkDir.y = extension * (0.33 + r() * 0.54)
      // Alternate forks arch over or sag below the limb, giving each leafy
      // cluster depth instead of a flat pad.
      if (fork?.gum) forkDir.y = extension * (0.3 + 0.6 * p.lift + 0.42 * r() + (f === forks - 1 ? 0.1 : f % 2 ? 0.42 : -0.5))
      else if (fork)
        forkDir.y = extension * (0.68 + 0.63 * p.lift + 0.65 * r() - fork.edge * (0.47 + 0.41 * v))
      if (swept) forkDir.x += extension * 0.64
      if (spired && forkDir.y > 0) forkDir.y *= 0.25 + 0.75 * tipScale
      // A steep fork outgrows its shoots and lifts a lone tuft over the crown.
      if (shell && !fork) forkDir.clampLength(0, 1.25 * extension)
      if (shell && !fork) forkDir.copy(shell.trim(anchor.clone().add(forkDir), seaGrape || stem >= 0 ? 0.84 : 0.95)).sub(anchor)
      // A rosette on a sagging twig would hang below the crown on its own.
      if (shell && crownForm?.parasol) forkDir.y = max(forkDir.y, 0.15 * extension)
      // Limit the collar without drawing an extra random number per fork.
      const forkWant = radius * (0.46 - 0.26 * v)
      const forkRad = fork?.gum
        ? childOriginCap(gumRadius(radius, tAttach, 1), f === forks - 1 ? 0.66 : 0.42)
        : Math.min(forkWant, childOriginCap(taperRadius(radius, tAttach, 1, p.tipRadius ?? 0.027)))
      const branch = limb(anchor, forkDir, forkRad, 6, 7, 2, willow ? 0.23 : -0.047 + r() * 0.13)
      if (babul || hingot || jujube) {
        // Babul has two pale stipular spines at each node. Hingot bears
        // solitary green spines and the jujube has short woody thorns.
        const len = h * (babul ? 0.009 : hingot ? 0.013 : 0.006)
        for (let n = 0; n < 3; n++) {
          const node = at(branch, 0.33 + n * 0.24)
          for (const sign of babul ? [-1, 1] : [1]) {
            const spine = radial(phi + sign * (1.15 + 0.16 * r()))
            spine.y = 0.3 + 0.5 * r()
            limb(node, spine.multiplyScalar(len), len * 0.052, 2, 4, 3, 0, 0, babul)
          }
        }
      }
      const cluster = at(branch, 0.59),
        light = 0.68 + 0.39 * rng() + 0.27 * u
      // Shoots stand far apart on the long outer forks of a tall conifer. Clothe
      // the thin wood between them, or the last sprays float beside the crown.
      if (spired && spruce && !cards && f >= forks - 2 && extension > 1.1 * shoots * shootLength(shootSettings, conifer)) {
        const saved = [rng, leafRand]
        rng = random(p.seed + 71993 * (i + 1) + 577 * f)
        leafRand = random(p.seed + 72911 * (i + 1) + 577 * f)
        spray(branch, cluster, light, 0.9, 0.04, false, 0.9 * tipScale)
        ;[rng, leafRand] = saved
      }
      // Fruit uses the same atlas layout but grows once per fruiting shoot.
      // A flower whorl here would scatter extra fruit images around each node.
      if (!cards && mixedFlowers && !fruit) flowers(branch, cluster, light + 0.18)
      // Append buds after all original shoots so their attachment paths
      // remain stable. Give additions their own streams: activating one
      // must not rotate any existing branches or consume their random draws.
      const seed = p.seed + 104729 * (i + 1) + 4441 * (f + 1)
      const extra = response.buds ? Math.floor(shoots * response.buds + random(seed ^ 0x52ca2b)()) : 0
      let savedWood, savedLeaves
      for (let m = 0; m < shoots + extra; m++) {
        const added = m >= shoots
        if (m === shoots) {
          savedWood = rng
          savedLeaves = leafRand
        }
        // The stride must be coprime with the 4, 5, 6 or 9 shoots on a fork.
        const slot = added ? ((m - shoots) * (shoots === 5 ? 2 : 5) + seed) % shoots : m
        if (added || p.growth) {
          if (p.growth && 1 - (slot + 1) / shoots > 0.2 + p.development * 1.6) continue
          const bud = seed + 199 * (m + 1)
          rng = random(bud)
          leafRand = random(bud + 893)
        }
        // Pine candles emerge together from buds near a year's end.
        // Keep a distinct tip and offset each lateral along the same node.
        const along = (slot + (added ? 0.39 : 0.88) + r() * 0.115) / shoots
        const location = fork?.gum
          ? 0.43 + 0.56 * along
          : nativeBoughs && pineShoots
            ? m === shoots - 1
              ? 1
              : 0.38 * along +
                (0.62 * (Math.floor(slot / 2) + (added ? 0.34 : 0.76))) / Math.ceil(shoots / 2)
            : along
        const q = cards ? location + p.cardDistribution * (1 - location) * 0.95 : location
        const origin = at(branch, q)
        const heading =
          phi +
          (m % 2 ? -1 : 1) *
            (nativeBoughs
              ? m === shoots - 1
                ? r() * 0.12
                : 0.62 + 0.46 * (1 - q) + r() * 0.25
              : 1.2 + r() * 0.95)
        const len = fork?.gum
          ? Math.min(0.3 + 0.032 * h, 0.16 + 0.42 * extension) * (0.82 + 0.33 * r())
          : (0.029 * lateralHeight + 0.28 * extension) *
            (1 + 0.42 * r()) *
            (spruce
              ? 0.18 + 0.69 * (1 - u)
              : cypress
                ? 0.44
                : redwood || bald || larch
                  ? 0.21 + 0.71 * (1 - u)
                  : tipScale)
        const step = radial(heading).multiplyScalar(len * (narrow ? 0.56 : 1))
        step.y = len * (0.48 + 0.8 * r() - p.droop * 1.8) * (layered || umbrella ? 0.38 : 1)
        if (nativeBoughs) {
          step.y *= 0.73
          step.y += len * (0.21 * q - (pineShoots ? 0 : 0.19))
        }
        if (nativeBoughs && p.species === 'Rimu') {
          step.multiplyScalar(0.62)
          step.y = -len * p.droop * (0.72 + 0.83 * q + 0.32 * v)
        }
        if (nativeBoughs && p.species === 'Western Redcedar')
          step.y -= len * p.droop * (0.87 - 0.54 * v)
        if (nativeBoughs && p.species === 'Alaska Yellow Cedar') {
          // Limp sprays hang from the boughs like a curtain.
          step.multiplyScalar(0.7)
          step.y = -len * (0.9 + 0.5 * v)
        }
        if (patula) step.y = -h * p.droop * (0.026 + 0.134 * rng()) * (1 - 0.77 * u)
        if (p.species === 'Norway Spruce') step.y -= len * (0.77 - 0.61 * v)
        if (deodar) step.y -= len * (0.36 + v * 0.47)
        if (blackPine) step.x += len * 0.51
        if (tualang || guanacaste || grandidier || silk || stone || kapok) step.y *= 0.47
        if (yew || kauri || yellowwood) step.y *= 0.44 + 0.37 * u
        if (cypress) {
          step.multiplyScalar(0.52)
          step.y += len * 0.435
        }
        if (larch) step.y = len * (0.31 - p.droop * (1.85 - 1.73 * v) + r() * 0.41)
        if (silverBirch) {
          step.multiplyScalar(0.68)
          step.y = len * (0.39 * u + 0.47 * r() - p.droop * (0.46 + 2.48 * v * q))
        }
        if (paperBirch || himalayan) step.y -= len * p.droop * 0.31 * v
        if (aspen) step.y -= len * 0.16
        if (mountainBirch) {
          step.x += len * 0.38
          step.y += len * 0.47 * q
        }
        if (broadleaf) step.y += len * broadleaf.tip * (0.38 + 0.62 * v) * (1 - 0.63 * u)
        if (fork?.gum) step.y = -len * (0.25 + 0.83 * p.droop + 0.29 * r())
        if (chain) step.y -= 0.3 * len
        if (crownForm?.plates) step.y = len * (crownForm.plates * (0.4 + 1.6 * r()) + 0.6 * u ** 5)
        if (bald || redwood) step.y -= len * (0.31 - 0.21 * q)
        if (dawn) step.y = len * (0.56 * q - 0.9 * p.droop + 0.17 * u + 0.68 * r())
        if (giant) step.y += len * (0.48 * q - 0.55 * (1 - u))
        if (oak) step.y += len * (u * 0.39 - 0.175)
        if (jujube || hingot)
          step.y -= Math.min(origin.y * 0.6, h * p.droop * (0.035 + rng() * 0.15) * (1 - u)) * (hingot ? 0.35 : 1)
        if (swept) step.x += len * 0.64
        if (willow) {
          step.y = -min(origin.y * 0.91, h * p.droop * (0.17 + 0.4 * rng()) * (0.5 + 0.52 * q))

          if (ghaf) step.y *= 0.28
          else if (crownForm?.curtain) step.y *= crownForm.curtain
          step.x *= 0.48
          step.z *= 0.48
        }
        if (shell && !fork && !willow) step.add(origin).copy(shell.trim(step, seaGrape || stem >= 0 ? 0.88 : 1)).sub(origin)
        if (shell && crownForm?.parasol) step.y = max(step.y, 0)
        // A branching shoot carries foliage right to its end.
        // Leave a woody tip instead of tapering this support to a point.
        const shootWant = max(conifer ? 0.009 * min(1, h / 13) : 0.0011 * scale, radius * 0.061)
        const shootRad = fork?.gum
          ? min(0.002 + 0.005 * min(1, len), gumRadius(forkRad, q, 2) * (added ? 0.24 : 0.36))
          : min(shootWant, childOriginCap(taperRadius(forkRad, q, 2, p.tipRadius ?? 0.027)))
        const shoot = limb(
          origin,
          step,
          shootRad,
          willow || silverBirch ? 8 : 3,
          3,
          'terminal',
          willow ? 0.024 : silverBirch ? 0.21 : nativeBoughs ? -0.055 : 0.16,
          conifer ? 0.49 : 0,
        )
        const crowd = (tipSpray ? 0.59 : willow ? 1.86 : p.shape === 'redbud' ? 0.32 : 1) * (0.4 + 0.6 * tipScale)
        if (cards) {
          if (p.cardAlignment) shoot.parentDirection = branch.at(-1).clone().sub(branch[0]).normalize()
          branchCard(shoot, light, clipped && nearCut(p, shoot.at(-1)) ? 1.55 : 1, fork?.gum ? 1.22 : crowd)
          continue
        }
        const parasol = crownForm?.parasol
        if (parasol && m < shoots - 2) continue
        if (parasol || (p.species === 'Trumpet Tree' && p.shape === 'maple' && p.organ === 'native')) {
          // Large peltate leaves radiate from the apex of each pioneer shoot.
          const point = shoot.at(-1)
          const phase = leafRand() * 2 * PI
          const count = Math.round((parasol ?? 6) * p.density * response.spacing)
          for (let n = 0; n < count; n++) {
            const a = phase + 2.4 * n
            const axis = radial(a)
              .addScaledVector(up, 0.73 - 0.24 * n + j() * 0.18 - (crownForm?.sag ?? 0))
              .normalize()
            const side = radial(a + PI / 2)
            blade(point, axis, side, scale * p.leafSize * (1.69 + 0.28 * j()), cluster, light)
          }
        } else if (fork?.gum) {
          // Flower heads share blade sites. Keep those sites in the terminal bloom zone.
          spray(shoot, cluster, light, 1.22, sprayScale && !gumFlowers ? 0.24 : 0.61)
        } else
          spray(
            shoot,
            cluster,
            light,
            crowd,
            0,
            false,
            tipScale,
          )
        if (
          fruit &&
          p.species !== 'Cannonball Tree' &&
          leafRand() < p.density * (fruitRate[p.species] ?? (p.shape === 'citrus' ? 0.26 : 0.19))
        ) {
          const top = at(shoot, 0.63 + 0.3 * leafRand())
          const size = p.leafSize * scale * (1.04 + 0.14 * j())
          const dir = new V(0.1 * j(), -1, 0.12 * j()).normalize()
          const az = leafRand() * PI
          for (const angle of [az, az + PI / 2])
            blade(top, dir, radial(angle), size, cluster, light + 0.42, 0.49, true)
        }
        if (blossoms) inflorescences(shoot, blossoms.per, ...(blossoms.along ?? [0.88, 1]), cluster)
        if (babul && p.shape === 'wattle' && plumes) {
          if (p.density && leafRand() < 0.38 * p.density) {
            const tip = shoot.at(-1)
            const size = h * response.blade * 0.0065 * (1 + 0.24 * j())
            const direction = radial(heading).addScaledVector(up, 0.75).normalize()
            for (let k = 0; k < (detail ? 1 : 2); k++)
              blade(
                tip,
                direction,
                radial(heading + PI / 2).applyAxisAngle(direction, (k * PI) / 2),
                size,
                cluster,
                light + 0.42,
                0.34,
                true,
              )
          }
        } else if (plumes && leafRand() < (p.shape === 'silk' ? 0.72 : 0.95))
          plume(shoot.at(-1), cluster, light + 0.42)
        if (organ === 'redbud' || (organ === 'raceme' && m % 2 === 0))
          flowers(shoot, cluster, light + 0.2)
      }
      if (extra) {
        rng = savedWood
        leafRand = savedLeaves
      }
    }
  }
  if (spired) {
    // One upright leader carries the crown to its point. Hemlocks, deodars
    // and redcedars let it nod. Its own streams leave the boughs untouched.
    const saved = [rng, leafRand]
    rng = random(p.seed + 60493)
    leafRand = random(p.seed + 61381)
    const lax = deodar || /Hemlock|Western Redcedar|Alaska Yellow/.test(p.species)
    const nod = p.species === 'Alaska Yellow Cedar' ? 0.95 : lax ? 0.42 : 0.06
    // Scale leaves clasp the shoot, so a thin leader would show as a pale bare
    // spike. Clothe these leaders in full sprays and keep them short.
    const scaly = ['fan', 'cypress', 'trimerous', 'awl', 'sequoia', 'lance'].includes(conifer?.layout)
    const size = h * (0.056 + 0.01 * rng()) * (scaly ? 0.7 : 1)
    const step = radial(rng() * 2 * PI).multiplyScalar(size * nod)
    step.y = size
    const line = limb(at(trunk, 0.97), step, max(p.radius * 0.025, 0.004), lax ? 7 : 4, 4, 'terminal', nod * 0.4, 0.3)
    if (cards) branchCard(line, 1.05)
    else {
      spray(line, trunk.at(-1), scaly ? 0.92 : 1.05, scaly ? 1.3 : 1.1, 0, false, scaly ? 0.72 : 0.36)
      // Short side shoots join the leader to the last whorl.
      const turn = rng() * 2 * PI
      for (let i = 0; i < 9; i++) {
        const t = i / 9
        const twig = radial(turn + i * 2.39996).multiplyScalar(size * (0.46 - 0.36 * t) * (0.9 + 0.2 * rng()))
        twig.y = size * (lax ? -0.08 : 0.12)
        const origin = i < 3 ? at(trunk, 0.955 + 0.014 * i) : at(line, t - 0.3)
        const lateral = limb(origin, twig, max(p.radius * 0.012, 0.002), 3, 3, 'terminal', lax ? 0.12 : 0, 0.3)
        spray(lateral, trunk.at(-1), scaly ? 0.9 : 1.02, 0.55, 0, false, scaly ? 0.85 - 0.3 * t : 0.42 - 0.18 * t)
      }
    }
    ;[rng, leafRand] = saved
  }
  if (crownShoots.length) openShoots()
  if (blossoms?.apex)
    for (const line of leaders.length ? leaders : [trunk])
      inflorescences(line, blossoms.apex, ...(blossoms.apexAt ?? [0.93, 0.965]), line[0], (t) => 0.8 * taperRadius(p.radius, t, 0))
  if (blossoms?.trunk)
    inflorescences(trunk, blossoms.trunk, 0.03, 0.62, trunk[0], (t) => 0.94 * taperRadius(p.radius, t, 0))
  if (!drawnTrunk && fruit && p.species === 'Cannonball Tree' && reproductive) {
    // The woody fruit stalks emerge directly from the main trunk.
    // Keep woody attachment points stable when the foliage density changes.
    const stalks = 30
    for (let i = 0; i < stalks; i++) {
      const angle = i * 2.4
      const foot = at(trunk, 0.15 + (0.49 * (i + 0.5)) / stalks)
      const offset = radial(angle).multiplyScalar(p.radius * (1.52 + 0.14 * (i % 3)))
      offset.y = -p.radius * (0.71 + 0.76 * (i % 4))
      const tip = limb(foot, offset, p.radius * 0.062, 6, 4, 1, 0.22, 0.76).at(-1)
      if ((i * 17) % stalks >= p.density * 24) continue
      for (let plane = 0; plane < (detail ? 1 : 2); plane++)
        blade(
          tip,
          new V(0, -1, 0),
          radial(angle + (plane * PI) / 2),
          p.radius * (0.692 + 0.118 * j()),
          foot,
          1.1,
          0.49,
          true,
        )
    }
  }
  const branchLayout = { first: firstLimb, end: grids.length / 3, stems: {}, height: h }
  if (p.branchSketch) {
    const originalVertices = wood.count + foliage.count
    growSketch(p, branchLayout, branches, sketchAxes, {
      limb,
      at,
      card: placedCard,
      stream(id, variation) {
        const seed = p.seed ^ Math.imul(id + 13, 104729) ^ Math.imul(variation + 37, 2654435761)
        rng = random(seed)
        leafRand = random(seed + 893)
        return random(seed + 1123)
      },
      leaves(line, multiplier, start, { leafSize = 1, leafColour } = {}) {
        if (leafSize === 1 && !leafColour) return this.shoot(line, multiplier, start)
        // One branch can carry larger, smaller or differently coloured leaves.
        const usual = p.leafSize,
          first = foliage.count
        p.leafSize *= leafSize
        try {
          this.shoot(line, multiplier, start, conifer ? leafSize : 1)
        } finally {
          p.leafSize = usual
        }
        if (!leafColour) return
        const to = new T.Color(leafColour)
        const shift = ['r', 'g', 'b'].map((c) => min(4, to[c] / max(0.012, leafColor[c])))
        for (let i = first * 3; i < foliage.count * 3; i++) foliage.tint[i] *= shift[i % 3]
      },
      shoot(line, multiplier, start, extent = 1) {
        if (wood.count + foliage.count - originalVertices > 1250000)
          throw Error('Too many drawn shoots. Reduce side shoots or foliage on long branches.')
        if (curvedFans) {
          if (!p.density) return
          const dir = line.at(-1).clone().sub(line[0]).normalize()
          const side = dir
            .clone()
            .cross(Math.abs(dir.y) > 0.94 ? forward : up)
            .normalize()
          fanBlade(at(line, 1), dir, side, h * response.blade * 0.073 * multiplier, 1)
        } else spray(line, line[Math.floor(line.length / 2)], 1.06, multiplier, start, false, extent)
      },
    })
    branchLayout.end = grids.length / 3
  }
  // Leaves are blades of one size until the detail passes. Drop some and bring
  // the lists that point at them into line.
  function keepLeaves(keep) {
    const places = pickLeaves({ foliage, blades, placements }, keep)
    leaves = blades.length / 2
    for (const list of [cymes, cardViews])
      if (list) follow(list, (item) => (item.leaf = places[item.leaf]) >= 0)
  }
  function follow(list, stays) {
    let next = 0
    for (const item of list) if (stays(item)) list[next++] = item
    list.length = next
  }
  function cutStems() {
    sawn = saw(
      { wood, grids, branches, tipCaps, tipPending, skin, joints, blades, placements, roots: rootInfo, height: h },
      {
        height: cut,
        lean: Math.tan((p.cutAngle * PI) / 180),
        stems: new Set(leaders.map((line) => paths.get(line))),
        everything: !!bush,
        clear: p.cutBranches === 'clear',
        landing: landings,
        stubs: stubStart,
        reach: parent.reach,
      },
    )
    const { ids } = sawn
    parent.reach = sawn.reach
    parent.path = parent.path.slice(0, grids[0] + 1)
    const remains = (end) => ids.subarray(0, end).filter((id) => id >= 0).length
    firstLimb = branchLayout.first = remains(firstLimb)
    branchLayout.end = remains(branchLayout.end)
    if (branchLayout.sprays != null) branchLayout.sprays = remains(branchLayout.sprays)
    stubStart = Infinity
    keepLeaves((i) => sawn.leaves[i])
    follow(joins, (join) => ids[join.id] >= 0)
    const moved = (tip) => (tip.branch = ids[tip.branch]) >= 0
    if (cropTips) follow(cropTips, moved)
    if (fruiting) {
      follow(fruiting.tips, moved)
      follow(fruiting.limbs, (limb) => moved(limb) && Object.assign(limb, sawn.limb(limb.branch, limb.path)))
    }
    if (barkFocus && barkFocus[1] > 0.7 * cut) {
      const { rows, cols, start } = sawn.limb(0, parent.path), row = Math.round(0.6 * rows)
      const edge = new V().fromArray(wood.pos, 3 * (start + row * (cols + 1)))
      barkFocus = [...parent.path[row], edge.distanceTo(parent.path[row])]
    }
    regrow(sawn.ends)
  }
  // New shoots break from the living bark just below a cut.
  function regrow(ends) {
    const years = p.regrowthYears
    if (!years || palm || ['dead', 'charred'].includes(p.habit)) return
    // Pairs of cards start at an even place.
    if (petals && leaves % 2) keepLeaves((i) => i < leaves - 1)
    rng = random(p.seed + 6007)
    leafRand = random(p.seed + 6899)
    const stool = cut < 0.6
    const age = 1 - Math.exp(-years * (stool ? 0.26 : 0.21))
    const reach = min(h * (stool ? 0.87 : 0.62) * age, years * 1.32)
    const stout = ends.filter((end) => end.radius > 0.35 * max(...ends.map((e) => e.radius)))
    const total = min(bush ? 30 : 20, max(6, p.branches, 2 * stout.length))
    const girth = stout.reduce((sum, end) => sum + end.radius, 0)
    // The length of the shoots that the cards show elsewhere on the plant.
    const usual = cards && (cardLengths.sort((a, b) => a - b)[cardLengths.length >> 1] || 0.1 * h)
    let count = 0
    for (const { id, start, rows, cols, collar, centre, radius: r0 } of stout) {
      const shoots = max(1, Math.round((total * r0) / girth))
      for (let i = 0; i < shoots; i++, count++) {
        const row = max(1, rows - 1 - Math.floor(rows * 0.25 * rng() ** 2))
        const ring = Array.from({ length: cols }, (_, s) =>
          new V().fromArray(wood.pos, 3 * (start + row * (cols + 1) + s)))
        const middle = ring.reduce((sum, v) => sum.add(v), new V()).divideScalar(cols)
        // The first shoot of a stem breaks on the side that faces out of the clump.
        const way = radial(Math.atan2(centre.z, centre.x) + 2.4 * i + 0.8 * (rng() - 0.5))
        const facing = (v) => v.clone().sub(middle).dot(way)
        const base = ring.reduce((best, v) => (facing(v) > facing(best) ? v : best))
        const out = base.clone().sub(middle).setY(0).normalize()
        // Some race for the light. The others lean out from the crowd and stay shorter.
        const aside = (count * 0.7549 + 0.21 * rng()) % 1
        const lean = 0.14 + (stool ? 0.62 : 0.86) * aside
        const length = reach * (1.05 - 0.4 * aside) * (0.8 + 0.3 * rng())
        const radius = min(r0 * 0.3, length * 0.013)
        base.addScaledVector(out, -0.6 * radius)
        origins.set(base, { id, t: max(0, row - collar) / (rows - collar) })
        // Break out sideways, then turn up.
        const rise = length / Math.hypot(1, lean), line = []
        for (let k = 0; k <= 10; k++) {
          const t = k / 10
          line.push(base.clone().addScaledVector(out, rise * lean * (1 - (1 - t) ** 1.9) + 1.4 * radius * min(1, 6 * t))
            .addScaledVector(up, rise * (0.74 * t + 0.26 * t * t)))
        }
        line[0] = base
        const shoot = limb(base, line.at(-1).clone().sub(base), radius, 10, 7, 2, 0, 0, false, null, line)
        for (const part of usual ? shareStem(shoot, usual, at, 0.42) : [shoot])
          spray(part, base, 1, 0.85, usual ? 0 : 0.42)
        const buds = Math.ceil(3 + age * (stool ? 9 : 12))
        for (let k = 0; k < buds; k++) {
          const t = 0.22 + (0.76 * k) / buds
          const delta = radial(1.7 * count + k * 2.4).multiplyScalar(length * (0.09 + 0.18 * rng()) * (1 - 0.58 * t))
          delta.y = length * (0.05 + 0.12 * rng())
          if (usual) delta.clampLength(0.55 * usual, 1.15 * usual)
          const twig = limb(at(shoot, t), delta, radius * 0.28, 4, 4, 'terminal')
          spray(twig, base, 1, 1.2)
        }
      }
    }
  }
  function limitLeaves() {
    const spot = new V()
    // Branch cards never grew outside, see branchCard. Conifer twigs are shoots as well.
    keepLeaves(
      (i) => (cards && placements.kind(i) === 'shoot') || inside(placements.at(i, spot).y, blades[2 * i]),
    )
    if (fruiting) follow(fruiting.tips, ({ base, branch }) => inside(base.y, branch))
    if (cropTips) follow(cropTips, ({ base, branch }) => inside(base.y, branch))
  }
  // Sparse broken stubs on the trunk. Height band is full-trunk (can sit above
  // crown start beside live branches) and never replaces crown laterals.
  // Append after the crown and sketch to keep existing host IDs stable.
  // Dedicated RNG so unseeded crowns keep their existing branch stream.
  const tip = p.tipRadius ?? 0.027
  const stubs = p.deadStubs
  if (!drawnTrunk && !bush && !palm && stubs) {
    const amount = max(0, min(1, stubs.amount ?? 0))
    const bandLo = max(0, min(1, stubs.low ?? 0))
    const bandHi = max(bandLo, min(1, stubs.high ?? 1))
    const { length: stubLength, thickness, taper: stubTaper, variation } = stubs
    if (amount > 0.001) {
      stubStart = grids.length / 3
      rng = random(p.seed + 7927)
      const stubRng = random(p.seed + 7919)
      const boleBot = max(0.03, bandLo * 0.98)
      const boleTop = max(boleBot + 0.01, min(0.98, bandHi * 0.98))
      // Mean of four trunk-ring verts — same sampling as junction().
      const trunkSurfaceRadius = (t) => {
        const fallback = taperRadius(p.radius, t, 0, tip)
        if (!parent?.wood || !parent.path?.length) return fallback
        const { path, sides, wood: trunkWood } = parent
        const row = (t / parent.reach) * (path.length - 1)
        const i = max(1, min(path.length - 2, Math.round(row)))
        const ring = (s) =>
          new V().fromArray(trunkWood.pos, 3 * (i * (sides + 1) + Math.round(s))).sub(path[i])
        const samples = [0, sides / 4, sides / 2, (3 * sides) / 4].map((s) => ring(s).length())
        const mean = samples.reduce((a, b) => a + b, 0) / 4
        return Number.isFinite(mean) && mean > 1e-6 ? mean : fallback
      }
      // Half strength generates 17 stubs, full strength 32.
      const count = Math.max(1, Math.round(2 + amount * 30))
      const segs = 12
      const ringSides = rows === 3 ? 24 : 16
      for (let s = 0; s < count; s++) {
        const along = boleBot + (boleTop - boleBot) * ((s + 0.15 + stubRng() * 0.7) / count)
        // Centerline origin so level-1 limb() can run the same junction collar as branches.
        const origin = at(trunk, along)
        const ang = offset + s * 2.39996 + stubRng() * 1.1
        const surfaceR = trunkSurfaceRadius(along)
        const heightFactor = 1 - stubTaper * along
        const jitter = 1 - variation * 0.5 + variation * stubRng()
        const want = surfaceR * thickness * heightFactor * jitter
        // Floor thin stubs above junction's 0.06·r gate; cap so the origin ring fits.
        const rad = Math.min(Math.max(want, surfaceR * 0.07), childOriginCap(surfaceR))
        // Rush in the trunk plane so junction's radial clearance always succeeds;
        // pitch only on the short outer stump past the bark.
        let tangent = up.clone()
        if (parent?.path?.length) {
          const { path } = parent
          const row = (along / parent.reach) * (path.length - 1)
          const i = max(1, min(path.length - 2, Math.round(row)))
          tangent = path[i + 1].clone().sub(path[i - 1])
          if (tangent.lengthSq() < 1e-12) tangent.copy(up)
          else tangent.normalize()
        }
        const horizontal = radial(ang)
        const radialDir = horizontal.addScaledVector(tangent, -horizontal.dot(tangent))
        if (radialDir.lengthSq() < 1e-12) {
          radialDir.set(1, 0, 0).addScaledVector(tangent, -tangent.x)
          if (radialDir.lengthSq() < 1e-12) radialDir.set(0, 0, 1)
        }
        radialDir.normalize()
        const pitch = stubRng() * 2 - 1
        const tipDir = radialDir.clone()
        tipDir.y +=
          pitch < -0.25
            ? -0.55 - 0.55 * stubRng()
            : pitch < 0.35
              ? -0.12 + 0.35 * stubRng()
              : 0.25 + 0.7 * stubRng()
        if (tipDir.lengthSq() < 1e-12) tipDir.copy(radialDir)
        else tipDir.normalize()
        const clear = surfaceR + 1.35 * rad
        const protrude = surfaceR * (0.12 + 0.9 * stubLength) * (0.75 + 0.5 * stubRng())
        const guide = []
        for (let i = 0; i <= segs; i++) {
          const t = i / segs
          if (t <= 0.4) {
            guide.push(origin.clone().addScaledVector(radialDir, (t / 0.4) * clear))
          } else {
            const u = (t - 0.4) / 0.6
            guide.push(
              origin
                .clone()
                .addScaledVector(radialDir, clear)
                .addScaledVector(tipDir, u * protrude),
            )
          }
        }
        const delta = guide[segs].clone().sub(origin)
        // Keep a blunt broken tip instead of tapering to a sausage point.
        const blunt = 0.48 + 0.18 * stubRng()
        limb(origin, delta, rad, segs, ringSides, 1, 0, blunt, false, null, guide)
      }
    }
  }
  if (petals) for (const [place, args] of petals) place(...args)
  if (cut) cutStems()
  if (limited) limitLeaves()
  // Append after all blades so their frame offsets and RNG stay unchanged.
  const bladeTriangles = foliage.triangles
  if (cymes) {
    const first = foliage.count
    const { tube, bead } = surfaces(foliage, { height: 1 })
    const red = new T.Color('#ff3622'), blue = new T.Color('#182752')
    const scale = p.season.seedFrac
    for (const { foot: base } of cymes) {
      const fork = base.clone().addScaledVector(up, .14 * scale)
      tube(base, fork, .005, .004, red, 4)
      for (let i = 0; i < 5; i++) {
        const tip = fork.clone().addScaledVector(radial(i * 2.4), .043 * scale)
          .addScaledVector(up, (.04 + .009 * i) * scale)
        tube(fork, tip, .004, .003, red, 4)
        bead(tip, up, .019 * scale, .021 * scale, blue, 6, 4)
      }
    }
    // Sample an opaque texel; tint comes from the geometry, not a fruit card.
    foliage.uv.fill(.25, first * 2, foliage.count * 2)
  }
  // Integrate canopy density in a coarse voxel field, then shade all vertices.
  const bladeStride = curvedFans ? 3 * (ribs + 1) * fanRows : 3 * (bladeCols + 1) * bladeRows
  const canopyLeafScale = adultGumLength ? adultGumLength / scale : p.leafSize
  const leafWeight = canopyLeafScale ** 2 * 0.48
  // A card stands for a whole shoot of leaves. Shade the crown as much as those
  // leaves would, all along the card. One leaf's worth lets the light through.
  const vox = canopyDensity(foliage.pos, foliage.count * 3, bladeStride, h, leafWeight, cardCrowd.size && ((density, i) => {
    const crowd = cardCrowd.get(i / bladeStride)
    if (!crowd) return false
    for (let row = 0; row < bladeRows; row++)
      density[voxelAt(foliage.pos, i + 3 * (row * (bladeCols + 1) + 1), h)] += (crowd * leafWeight) / bladeRows
    return true
  }))
  const detailData =
    detail && leaves ? detailCanopy(p, foliage, leaves, bladeStride / 3, Batch, regions, bladeTriangles, curvedFans ? ribs : bladeCols) : null
  const strips = peelBark(p, wood, grids, branches, parent.reach)
  growThorns(p, wood, grids, branches, parent.reach)
  spikeTrunk(p, parent, grids, branches)
  // Tip faces after every grid: planar UV / tip normals, side ring untouched.
  const tipFaceColor = new T.Color()
  // The widest cut or broken end, its girth and the way it faces.
  let cutFocus
  for (const tip of tipPending) {
    const tipStart = wood.count
    let girth = 0
    const chart = tip.cut && nextChart(tip.cut === 'trunk', tip.tipDir.y > 0.35)
    for (let s = 0; s <= tip.sides; s++) {
      const src = tip.rim + s
      const px = wood.pos[src * 3],
        py = wood.pos[src * 3 + 1],
        pz = wood.pos[src * 3 + 2]
      const ox = px - tip.center.x,
        oy = py - tip.center.y,
        oz = pz - tip.center.z
      girth += Math.hypot(ox, oy, oz) / (tip.sides + 1)
      const uLocal = ox * tip.tipU.x + oy * tip.tipU.y + oz * tip.tipU.z
      const vLocal = ox * tip.tipV.x + oy * tip.tipV.y + oz * tip.tipV.z
      if (chart) tipFaceColor.setRGB(1, 1, 1)
      else tipFaceColor.fromArray(wood.tint, src * 3)
      wood.vertex(
        new V(px, py, pz),
        tip.tipDir,
        tip.phase + uLocal / tip.tileHeight,
        tip.phase + vLocal / tip.tileHeight,
        tipFaceColor,
      )
      tipSources.push(src)
      if (chart) endGrain(wood.count - 1, chart(Math.atan2(vLocal, uLocal)))
      else skin[wood.count - 1] = skin[src]
    }
    if (chart) {
      // The rings close round a centre vertex, which moves with the rim.
      const centre = wood.count
      wood.vertex(tip.center, tip.tipDir, 0, 0, tipFaceColor)
      endGrain(centre, chart(0, 0))
      tipSources.push(tip.rim)
      for (let s = 0; s < tip.sides; s++) wood.tri(centre, tipStart + s, tipStart + s + 1)
      if (!(cutFocus?.[3] >= girth)) cutFocus = [...tip.center, girth, ...tip.tipDir]
      continue
    }
    for (let s = 1; s < tip.sides - 1; s++) {
      if (tip.indexStart == null) wood.tri(tipStart, tipStart + s, tipStart + s + 1)
      else wood.idx.set([tipStart, tipStart + s, tipStart + s + 1], tip.indexStart + 3 * (s - 1))
    }
  }
  for (const batch of [wood, foliage]) shadeCanopy(batch.pos, batch.tint, batch.count * 3, vox, h, native, p.crownShade)
  roundNormals(foliage, p.leafRounding)
  // Heartwood after AO so canopy shading does not crush the broken-wood tip.
  // Cut wood has its own colours and only needs some of the light back.
  const heart = [1.35, 1.05, 0.72]
  const woodBlend = 0.58
  let face = 3 * (wood.count - tipSources.length)
  for (const { sides, cut } of tipPending) {
    const end = face + 3 * (sides + (cut ? 2 : 1))
    for (let i = face; i < end; i++)
      wood.tint[i] = cut
        ? 0.45 + 0.55 * wood.tint[i]
        : wood.tint[i] * (1 - woodBlend) + heart[i % 3] * woodBlend
    face = end
  }
  const trunkMesh = wood.geometry()
  trunkMesh.branchLayout = branchLayout
  trunkMesh.lodGrids = Uint16Array.from(grids)
  if (tipCaps.length) trunkMesh.tipCaps = Uint8Array.from(tipCaps)
  if (tipSources.length) trunkMesh.tipSources = Uint32Array.from(tipSources)
  trunkMesh.rigLinks = Float32Array.from(branches)
  const joint = new T.BufferAttribute(new Float32Array(wood.count * 3), 3)
  for (let i = 0; i < joints.length; i += 4)
    joint.setXYZ(joints[i], joints[i + 1], joints[i + 2], joints[i + 3])
  trunkMesh.setAttribute('joint', joint)
  const age = new Float32Array(wood.count)
  for (let i = 0; i < skin.length; i++) age[i] = skin[i] ?? 0
  trunkMesh.setAttribute('youngSkin', new T.BufferAttribute(age, 1))
  if (strips) trunkMesh.userData.peelStrips = strips
  trunkMesh.userData.barkFocus = barkFocus
  if (cutFocus) trunkMesh.userData.cutFocus = cutFocus
  if (roots) trunkMesh.userData.rootFocus = [0, p.radius * 0.77, 0, site ? site.extent : parent.extent]
  if (site) {
    trunkMesh.userData.rootSite = rootInfo
    if (site.rootBuds) trunkMesh.rootBuds = site.rootBuds
    // Carry the support constraint through LOD sampling and shader wind.
    // Upright roots can sit well above y=0 on the uphill side.
    const pins = new Float32Array(wood.count)
    let offset = 0
    for (let k = 0; k < grids.length; k += 3) {
      const rows = grids[k],
        cols = grids[k + 1] + 1
      const end = offset + (rows + 1) * cols
      if (branches[k] < 0) pins.fill(1, offset, end)
      else if (!k)
        for (let row = 0; row <= rows; row++) {
          const pin = 1 - T.MathUtils.smoothstep((parent.reach * row) / rows, 0, 0.13)
          pins.fill(pin, row * cols, (row + 1) * cols)
        }
      offset = end
    }
    const tipStart = wood.count - tipSources.length
    tipSources.forEach((src, i) => (pins[tipStart + i] = pins[src]))
    trunkMesh.setAttribute('rootPin', new T.BufferAttribute(pins, 1))
    site.dispose()
  }
  if (joins.length) trunkMesh.userData.forkFocus = joins[0].focus
  const attached = p.epiphytes ? attachPlants(p, trunkMesh, foliage, Batch, rootForks) : null
  // Detail replacement assumes a uniform triangle count per leaf. Append solids last.
  const clusters = cropTips?.length ? seasonalClusters(foliage, p, cropTips) : fruiting && growFruit(foliage, p, fruiting)
  const crown = foliage.geometry()
  if (cymes) {
    crown.userData.fruitClusters = cymes.length
    crown.userData.bladeStride = bladeStride / 3
  }
  crown.leafFrames = placements.finish()
  crown.rigLinks = Float32Array.from(blades)
  if (regions.length) crown.rigDetails = Uint32Array.from(regions)
  const cardView = cardViews.length && cardViews.reduce((a, b) => (b.score > a.score ? b : a))
  if (detailData || cardView)
    crown.userData = detailData ?? {
      leafFocus: cardView.focus,
      leafRange: [cardView.leaf * 12 * (rows - 1), 12 * (rows - 1) * (p.branchCards === 'crossed' ? 2 : 1)],
    }
  if (clusters) {
    crown.userData.bladeStride = bladeStride / 3
    crown.userData.hostVertices = clusters.first
    crown.userData.seasonalClusters = clusters
  }
  if (attached) {
    crown.userData.bladeStride = bladeStride / 3
    crown.userData.hostVertices = attached.base
    crown.userData.epiphytes = attached.mounts
    crown.lodGrids = attached.grids
  }
  if (conifer) crown.userData.coniferShoots = true
  if (strip) crown.userData.frondStrip = true
  if (cards) crown.userData.branchCards = strip || flatFans ? 'single' : p.branchCards
  if (
    cards ||
    bush?.anchorShoots ||
    waxPalm ||
    feather ||
    traveller ||
    joshua ||
    dragon ||
    quiver ||
    puzzle ||
    kauri ||
    yellowwood ||
    quadrijuga ||
    p.species === 'Andean Oak'
  )
    crown.userData.anchorShoots = true
  if ((waxPalm || feather) && !strip) crown.userData.pairedLeaflets = true
  if (traveller || drawn || strip) crown.userData.keepBlades = true
  if (paddle) crown.userData.bladeCols = bladeCols
  if (flatFans) crown.userData.bladeCols = ribs
  if (joshua || dragon || quiver) crown.userData.rosettes = true
  deposit(p, trunkMesh, false)
  deposit(p, crown, true)
  if (clipped) pruneVolume(p, trunkMesh, crown)
  if (p.habit === 'uprooted') topple(p, trunkMesh, crown)
  return { wood: trunkMesh, foliage: crown, leaves }
}
