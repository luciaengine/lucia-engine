import { shadeGeometry } from './shader/bake.js'
import { mountPoint } from './attachments.js'
import { sortLeafDraw } from './leaf-opacity.js'
import { leafWind, wispGrid } from './leaf-wind.js'
import { isOrgan, isPlacedCard, proceduralModel, reducedLeafWriter } from './leaf-transforms.js'
import * as T from 'three'
import { isFarmCrop, isPatchMesh, cardLayouts, plantKind } from './plants/catalog.js'
import { cardGeometry, lightCrop } from './grow.js'
import { seasonalRecipe } from './phenology.js'
import { isLandform } from './rocks/landforms/catalog.js'
import { landformGeometry } from './rocks/landforms/mesh.js'
import { canCluster, clusterCards, flowersApart, withLeafClusters } from './leaf-clusters.js'
import { createImpostor, impostorSystems } from './impostor.js'

// Crops keep solid stems and fruit until they are small on screen. Reduce a
// second mesh, whose leaves are cards, and leave the crossed pictures for last.
const lightGrids = new WeakMap()
function cropGrids(tree, factor) {
  if (
    factor < 0.011 ||
    !isFarmCrop(tree.recipe.species) ||
    !isPatchMesh(tree.recipe) ||
    !tree.stats.leaves
  )
    return null
  let grids = lightGrids.get(tree)
  if (!grids) {
    const { foliage } = lightCrop(seasonalRecipe(tree.recipe))
    grids = { patches: foliage.lodGrids, share: tree.stats.triangles / (foliage.index.count / 3) }
    foliage.dispose()
    lightGrids.set(tree, grids)
  }
  return grids
}

// A reduced twig can lose its arch, or disappear altogether on Mobile.
// Keep sprays and sparse shrub flowers attached to the surviving fork.
function shootAnchors(wood, crown) {
  const paths = []
  const p = wood.attributes.position
  const a = new T.Vector3(),
    b = new T.Vector3(),
    point = new T.Vector3()
  function ring(out, path, row) {
    const { start, rows, cols, h } = path
    const base = start + Math.round((row * rows) / h) * (cols + 1)
    out.setScalar(0)
    for (let k = 0; k < cols; k++) out.add(point.fromBufferAttribute(p, base + k))
    return out.divideScalar(cols)
  }
  function host(i) {
    let id = crown.rigLinks[2 * i],
      t = crown.rigLinks[2 * i + 1]
    // A side shoot of the leader hangs on another twig that is omitted too.
    while (id >= 0 && !paths[id]) {
      t = wood.rigLinks[id * 3 + 1]
      id = wood.rigLinks[id * 3]
    }
    return paths[id] && [paths[id], t]
  }
  function on(path, t) {
    const row = t * path.h
    return ring(a, path, Math.floor(row)).lerp(ring(b, path, Math.ceil(row)), row - Math.floor(row))
  }
  const at = (i) => {
    const site = host(i)
    return site && on(...site)
  }
  // The flowers in front of a shrub's cards stand clear of the wood. Keep that
  // distance, and move them and their card only as far as the branch moved.
  const shift = (i) => {
    const site = host(i)
    if (!site) return
    const [path, t] = site
    const before = on({ ...path, h: path.rows }, t).clone()
    return on(path, t).sub(before)
  }
  return { paths, at, shift }
}

// Simplify the actual root, including the flare and the taper. First lock
// the two ends and every point that carries another axis. Then fill the
// largest gaps in silhouette, using four opposite samples on each ring.
function rootRows(p, start, cols, pins, h) {
  const rows = [...new Set(pins)].sort((a, b) => a - b)
  const stride = 3 * (cols + 1)
  const first = 3 * start
  while (rows.length <= h) {
    let best = -1,
      pick,
      slot
    for (let j = 1; j < rows.length; j++) {
      const a = rows[j - 1],
        b = rows[j]
      for (let i = a + 1; i < b; i++) {
        const t = (i - a) / (b - a)
        for (let q = 0; q < cols; q += cols / 4) {
          let error = 0
          for (let k = first + 3 * q; k < first + 3 * q + 3; k++) {
            const v = p[k + stride * a]
            error += (p[k + stride * i] - v - t * (p[k + stride * b] - v)) ** 2
          }
          if (error > best) {
            best = error
            pick = i
            slot = j
          }
        }
      }
    }
    rows.splice(slot, 0, pick)
  }
  return rows
}

// A large formation is a solid, so a lower level is meshed again with wider cells. Steps
// of a tenth keep the number of meshes small while searching for a triangle count.
const coarser = new WeakMap()
function landformLevel(tree, factor) {
  let levels = coarser.get(tree)
  if (!levels) coarser.set(tree, (levels = new Map()))
  const step = Math.max(-60, Math.round(Math.log(factor) * 10))
  if (!levels.has(step)) levels.set(step, landformGeometry(tree.recipe, Math.exp(step / 10)))
  return levels.get(step)
}

// Walk the growth grids twice. The planning pass counts exact triangles without
// allocating geometry. The second pass copies just the retained vertices.
function grids(tree, factor, emit, emitLeaf, clustered = tree.leafClusters) {
  let triangles = 0,
    vertices = 0,
    leaves = 0
  if (isLandform(tree.recipe.species)) {
    const triangles = landformLevel(tree, factor).index.count / 3
    return {
      bark: { triangles },
      leaf: { triangles: 0, vertices: 0 },
      clusters: 0,
      stats: { triangles, leaves: 0 },
    }
  }
  function grid(
    start,
    rows,
    cols,
    h,
    w,
    scale = 1,
    support,
    translation,
    cap,
    stations,
    tipFace,
    bloom,
  ) {
    emit?.(start, rows, cols, h, w, scale, support, translation, cap, stations, tipFace, bloom)
    vertices += (h + 1) * (w + 1)
    // Planar tip faces are duplicated after the side grids; keep them at LOD too.
    // Cut wood closes round a centre vertex.
    if (cap && tipFace != null) vertices += w + cap
    triangles += 2 * h * w + (cap ? (cap === 2 ? w : w - 2) : 0)
  }
  const woodGeometry = tree.children[0].geometry
  const {
    lodGrids: wood,
    rigLinks,
    userData,
    branchLayout,
    tipCaps,
    rootBuds,
    tipSources,
  } = woodGeometry
  let tipCursor = 0
  // Retain the exact path that carries each drawn joint, even when the
  // artist grafted to a fine twig normally omitted at distant LODs.
  const hosts = new Set()
  const strokes = branchLayout?.stems
  if (tree.recipe.branchSketch && strokes) {
    for (const grid of Object.keys(strokes)) {
      let parent = rigLinks[grid * 3]
      while (parent >= 0 && !hosts.has(parent)) {
        hosts.add(parent)
        parent = rigLinks[parent * 3]
      }
    }
  }
  const crown = tree.children[1].geometry
  const anchors =
    emit && (crown.userData?.coniferShoots || crown.userData?.anchorShoots) && crown.rigLinks
      ? shootAnchors(tree.children[0].geometry, crown)
      : null
  const supports = emit && crown.userData?.epiphytes ? [] : null
  const step = Math.sqrt(factor)
  const frondStrip = crown.userData?.frondStrip
  // Distant levels drop the fine shoots and simplify every fork. Do so branch by
  // branch in a narrow band, for the same reason as the folded blades below.
  const near = (factor - 0.029) * 1000
  const isDistant = (index) => near < 0 || (near < 1 && (index * 0.61803398875) % 1 >= near)
  // Crystal facets are ranked from 16 up. Thin out the smallest crystals, which
  // sit between larger neighbours, before touching any host or main crystal.
  const crystals = Math.min(1, 1.25 * factor ** 0.3) * 100
  const keepBranch = (index) => {
    const level = wood[index * 3 + 2]
    return level > 15 ? level - 16 <= crystals : level < 3 || !isDistant(index) || hosts.has(index)
  }
  // Two segments turn the crooked Polylepis forks into straight poles.
  const crooked = tree.recipe.species?.startsWith('Polylepis')
  let start = 0
  for (let i = 0; i < wood.length; i += 3) {
    const rows = wood[i],
      cols = wood[i + 1],
      level = wood[i + 2]
    // Fine shoots disappear first. Preserve the main branch skeleton and
    // continue walking the original grid offsets even for omitted twigs.
    const host = hosts.has(i / 3)
    // Site roots reuse the side rim. Only advance for duplicated tips, even
    // when their source grid is skipped in a distant level.
    let tipFace
    if (tipSources?.[tipCursor] === start + rows * (cols + 1)) {
      tipFace = woodGeometry.attributes.position.count - tipSources.length + tipCursor
      tipCursor += cols + tipCaps[i / 3]
    }
    if (keepBranch(i / 3)) {
      const distant = isDistant(i / 3)
      const minRows = [distant ? 5 : 9, crooked ? 6 : distant ? 2 : 3]
      const minSides = distant ? [5, 3] : [8, 5]
      // The six rock charts share edges even where a row meets a column.
      const stone = tree.recipe.asset === 'rock'
      let h = Math.min(rows, Math.max(stone ? 2 : (minRows[level] ?? 1), Math.round(rows * step)))
      if (host) h = rows
      else if (strokes?.[i / 3] || (!i && tree.recipe.branchSketch?.trunk))
        h = Math.min(rows, Math.max(h, Math.ceil(rows * 0.36), 7))
      let w = stone ? h : Math.min(cols, Math.max(minSides[level] ?? 3, Math.round(cols * step)))
      let stations
      if (userData?.rootSite && rigLinks[i] < 0) {
        // Keep every ring on props, especially the two sides of sharp
        // ledges. In open soil the ends and every fork still need a ring.
        const buds = rootBuds?.[i / 3]
        if (buds && !host && factor <= 0.12) {
          const minimum = level === 1 ? (distant ? 6 : 7) : 3
          h = Math.min(rows, Math.max(h, minimum, new Set(buds).size - 1))
          // The planning pass only needs the locked count.
          if (emit && h < rows)
            stations = rootRows(woodGeometry.attributes.position.array, start, cols, buds, h)
        } else h = rows
        w = Math.min(cols, Math.max(6, w - (w % 2)))
      } else if (tree.recipe.surfaceRoots && userData?.rootFocus && rigLinks[i] < 0) {
        // Preserve the ground seam, opposite crest and centre fork anchor.
        // Odd ring counts skip the fork on curved roots at low detail.
        h = level === 1 ? Math.max(6, h + (h % 2)) : Math.max(3, h)
        w = Math.max(4, w - (w % 2))
      }
      // The stalk of a frond card keeps the bends of the strip that it carries.
      if (frondStrip && level === 1) h = Math.min(rows, Math.max(h, 8))
      if (supports && level === 1) supports[i / 3] = { h, w }
      if (anchors) anchors.paths[i / 3] = { start, rows, cols, h }
      grid(start, rows, cols, h, w, 1, undefined, undefined, tipCaps?.[i / 3], stations, tipFace)
    }
    start += (rows + 1) * (cols + 1)
  }
  const bark = { triangles, vertices }
  vertices = triangles = 0
  const total =
    isPatchMesh(tree.recipe) && tree.stats.leaves ? cardLayouts[tree.recipe.planes] : tree.stats.leaves
  const crop = cropGrids(tree, factor)
  let clusters = 0
  function patchesAt(offset, first, end, translation, host, patches = crown.lodGrids, scale = step) {
    // Thin small details at mobile distances. Closed stems still need three sides,
    // and an arched blade or sphere needs a middle row to retain its silhouette.
    const sampling = factor < 0.009 ? 0.48 : factor < 0.065 ? 0.7 : 1
    for (let k = first; k < end; k += 3) {
      const rows = patches[k],
        cols = patches[k + 1],
        flags = patches[k + 2]
      if (flags & wispGrid) {
        // Too small to simplify, so hairs drop out evenly and the rest widen.
        const [keep, widen] =
          factor < 0.009
            ? [0.14, 1.5]
            : factor < 0.065
              ? [0.3, 1.38]
              : factor < 0.3
                ? [0.58, 1.16]
                : [1, 1]
        if (((k / 3) * 0.61803398875) % 1 < keep) {
          grid(
            offset,
            rows,
            cols,
            factor < 0.065 ? 1 : Math.min(rows, 2),
            cols,
            widen,
            undefined,
            translation,
          )
          if (host) leaves++
        }
      } else if (!(flags & 4096) || factor >= 0.065) {
        const minRows = Math.max(2, Math.round(((flags >> 6) & 63) * sampling))
        const minCols = Math.max(flags & 8192 ? 3 : 1, Math.floor((flags & 63) * sampling))
        const h = Math.min(rows, Math.max(minRows, Math.round(rows * scale)))
        const w = Math.min(cols, Math.max(minCols, Math.round(cols * scale)))
        grid(offset, rows, cols, h, w, 1, undefined, translation)
        if (host) leaves++
      }
      offset += (rows + 1) * (cols + 1)
    }
  }
  if (tree.recipe.asset === 'nature') {
    patchesAt(0, 0, crown.lodGrids.length, null, true)
  } else if (crop) {
    patchesAt(
      0,
      0,
      crop.patches.length,
      null,
      false,
      crop.patches,
      Math.sqrt(Math.min(1, factor * crop.share)),
    )
    leaves = tree.stats.leaves
  } else if (tree.recipe.planes) {
    // A single card is already two triangles. Retain the cross at range
    // before dropping to a single plane in the lowest mobile level.
    const keep = Math.min(total, factor < 0.009 ? 1 : factor < 0.09 ? 2 : total)
    for (let i = 0; i < keep; i++) grid(i * 4, 1, 1, 1, 1)
    leaves = keep
  } else if (total) {
    const stride = crown.userData.bladeStride ?? crown.attributes.position.count / total
    const cols = crown.userData.bladeCols ?? (stride === 294 ? 48 : stride === 873 ? 96 : 2)
    const rows = stride / (cols + 1) - 1
    const fan = cols > 2
    // A thin palm leaflet occupies a single rank along the frond. Keeping
    // more pairs avoids compensating with oversized, isolated blades.
    const paired = crown.userData.pairedLeaflets
    const cards = crown.userData.branchCards
    // A frond strip starts some way up its stalk. Snapping it to the foot would pull it off.
    const loose = cards && (frondStrip || plantKind[tree.recipe.species] === 'shrub')
    const faces = crown.index?.array
    // The Traveller’s Tree has one broad paddle at the end of each
    // stalk. Dropping blades here leaves a fan of bare petioles.
    const rosette = crown.userData.rosettes
    const keep =
      fan || crown.userData.keepBlades
        ? 1
        : Math.min(
            1,
            paired || cards
              ? factor ** 0.27 * 1.65
              : rosette
                ? factor ** 0.34 * 1.12
                : factor ** 0.65 * 1.3,
          )
    const h = Math.max(fan ? 2 : frondStrip ? 4 : 1, Math.round(rows * step))
    // The wings of a frond hang down from the stalk. Without its middle the strip would drop off it.
    const w = fan ? Math.max(6, Math.round(cols * step)) : factor > 0.348 || frondStrip ? 2 : 1
    // Flattening every folded blade at once would skip a third of the triangle
    // range. Change them one by one in a narrow band.
    const folded = fan || frondStrip ? 1 : (factor - 0.348) * 500
    // Compensate projected area as sprays are thinned. Limit enlargement
    // at the last two levels to keep individual cards inside the crown.
    const scale = Math.min(rosette ? 1.24 : 2.52, keep ** -0.43)
    const level = Math.min(0.75, 1.1 * (1 - keep))
    // With clusters, the same number of triangles shows every leaf instead of a few large ones.
    const grouped = clustered && keep < 0.45
    const flowers = grouped && flowersApart(crown)
    let spare = Math.round(total * keep * h * w)
    // Flowers grow less than single leaves would, so more of them stay.
    const blooms = Math.min(1, keep * Math.max(1, scale / 1.5) ** 2)
    for (let i = 0; i < total; i++) {
      // Nested subsets preserve both seed layout and atlas quadrant choices.
      const sample = paired || cards === 'crossed' ? Math.floor(i / 2) : i
      // Sampling at the same angle as the rosette spiral keeps just
      // one wedge of each tuft. Use an independent sequence instead.
      // A card placed by hand stands for a whole branch, so no level loses it.
      const placed = isPlacedCard(crown.leafFrames, i)
      if (!placed && grouped && !(flowers && isOrgan(crown.leafFrames, i))) continue
      if (!placed && (sample * (rosette ? 0.754877666 : 0.61803398875)) % 1 >= (grouped ? blooms : keep))
        continue
      const grow = placed ? 1 : grouped ? Math.min(1.5, scale) : scale
      const support = loose ? undefined : anchors?.at(i),
        shift = loose ? anchors?.shift(i) : undefined
      // Most flowers are wound the other way round, to face the way their light points.
      // In a thinned head the backs show too. Level their light, or they would go dark.
      const bloom = emit &&
        isOrgan(crown.leafFrames, i) && { flip: faces?.[i * 6 * rows * cols] === i * stride + 1, level }
      const width = w === 2 && folded < 1 && (i * 0.7548776662) % 1 >= folded ? 1 : w
      grid(i * stride, rows, cols, h, width, grow, support, shift, 0, undefined, undefined, bloom)
      emitLeaf?.(i, grow, support, shift)
      leaves++
      if (!placed) spare -= h * width
    }
    if (grouped) clusters = Math.max(1, spare)
    // Dogwood cymes follow the blade grids: stalk, then five pedicel/drupes.
    let offset = total * stride
    for (let i = 0; i < (crown.userData.fruitClusters ?? 0); i++) {
      grid(offset, 1, 4, 1, 3)
      offset += 10
      for (let j = 0; j < 5; j++) {
        grid(offset, 1, 4, 1, 3)
        grid(offset + 10, 4, 6, 3, 4)
        offset += 45
      }
    }
  }
  const seasonal = crown.userData?.seasonalClusters
  if (seasonal) {
    const { mounts, grids } = seasonal
    for (const [i, site] of mounts.entries()) {
      // Large fruit outlives the thin shoot that carried it.
      if (site.keep || keepBranch(site.branch))
        patchesAt(
          site.start,
          site.gridStart,
          mounts[i + 1]?.gridStart ?? grids.length,
          null,
          false,
          grids,
        )
    }
  }
  // Move each entire plant with its support when a branch loses bends.
  for (const site of crown.userData?.epiphytes ?? []) {
    const sampled = supports?.[site.branch],
      pos = tree.children[0].geometry.attributes.position
    const offset = sampled
      ? mountPoint(pos, site, sampled.h, sampled.w).sub(mountPoint(pos, site))
      : null
    patchesAt(site.first, site.gridStart, site.gridEnd, offset, false)
  }
  vertices += clusters * 4
  triangles += clusters * 2
  return {
    bark,
    leaf: { triangles, vertices },
    clusters,
    stats: {
      triangles: bark.triangles + triangles,
      leaves: leaves + clusters,
      ...(clusters && { clusters }),
      ...(crop && { solid: true }),
    },
  }
}

// Mirror the samples about the centre so reverse-oriented edges choose
// the same vertex at half-step ties.
function gridIndex(i, total, steps) {
  return i * 2 > steps
    ? total - Math.round(((steps - i) * total) / steps)
    : Math.round((i * total) / steps)
}
function writer(source, counts, stone = false) {
  const g = new T.BufferGeometry()
  const attr = Object.entries(source.attributes).map(([key, a]) => {
    const out = new a.array.constructor(counts.vertices * a.itemSize)
    g.setAttribute(key, new T.BufferAttribute(out, a.itemSize, a.normalized))
    return [a.array, out, a.itemSize]
  })
  const pos = g.attributes.position.array,
    src = source.attributes.position.array,
    normals = g.attributes.normal?.array
  const Index = counts.vertices < 65535 ? Uint16Array : Uint32Array
  const idx = new Index(counts.triangles * 3)
  g.setIndex(new T.BufferAttribute(idx, 1))
  let cursor = 0,
    vertex = 0
  function write(start, rows, cols, h, w, scale, support, translation, cap, stations, tipFace, bloom) {
    // The petiole meets the midrib, including on multi-column paddle grids.
    const anchor = (start + (cols >> 1)) * 3
    const folded = cols === 2 && w === 1 && !source.userData.coniferShoots
    for (let y = 0; y <= h; y++) {
      const sample = stations ? stations[y] : stone ? gridIndex(y, rows, h) : Math.round((y * rows) / h)
      const row = start + sample * (cols + 1)
      for (let x = 0; x <= w; x++) {
        const pick = row + (stone ? gridIndex(x, cols, w) : Math.round((x * cols) / w))
        const id = vertex++
        for (let j = 0; j < attr.length; j++) {
          const [input, output, n] = attr[j]
          for (let k = 0; k < n; k++) output[id * n + k] = input[pick * n + k]
        }
        if (scale !== 1 || support)
          for (let k = 0; k < 3; k++) {
            const base = src[anchor + k]
            // A single quad loses the crease vertex. Center the two raised
            // corners on that attachment while keeping their scaled span.
            const pivot = folded && !y ? (src[anchor + k - 3] + src[anchor + k + 3]) / 2 : base
            pos[id * 3 + k] = base + (pos[id * 3 + k] - pivot) * scale
            if (support) pos[id * 3 + k] += (support.getComponent(k) - base) * (1 - (0.35 * y) / h)
          }
        if (translation) for (let k = 0; k < 3; k++) pos[id * 3 + k] += translation.getComponent(k)
        if (bloom?.level) {
          const n = id * 3,
            y = normals[n + 1] * (1 - bloom.level)
          const size = Math.hypot(normals[n], y, normals[n + 2]) || 1
          normals[n] /= size
          normals[n + 1] = y / size
          normals[n + 2] /= size
        }
        if (x && y) {
          const a = id - w - 2
          const corners = bloom?.flip ? [a + 1, a, id - 1, id] : [a, a + 1, id, id - 1]
          for (const k of [0, 1, 2, 0, 2, 3]) idx[cursor++] = corners[k]
        }
      }
    }
    if (cap) {
      // Prefer duplicated planar tip faces when present; otherwise fan the side rim.
      if (tipFace != null) {
        for (let x = 0; x < w + cap; x++) {
          const pick = tipFace + (x > w ? cols + 1 : Math.round((x * cols) / w))
          const id = vertex++
          for (let j = 0; j < attr.length; j++) {
            const [input, output, n] = attr[j]
            for (let k = 0; k < n; k++) output[id * n + k] = input[pick * n + k]
          }
        }
      }
      const rim = vertex - (w + cap)
      const [hub, from, to] = cap === 2 ? [vertex - 1, 0, w] : [rim, 1, w - 1]
      for (let x = from; x < to; x++) {
        idx[cursor++] = hub
        idx[cursor++] = rim + x
        idx[cursor++] = rim + x + 1
      }
    }
  }
  // Cards with vertices of their own, four each, after all sampled grids.
  function append(arrays, cards) {
    for (const [key, { array }] of Object.entries(g.attributes)) {
      const size = array.length / counts.vertices
      array.set(arrays[key], vertex * size)
    }
    for (let i = 0; i < cards; i++, vertex += 4)
      for (const k of [0, 1, 3, 0, 3, 2]) idx[cursor++] = vertex + k
  }
  return { g, write, append, full: () => vertex === counts.vertices }
}

// The caller owns only the new geometry. All levels share source PBR textures,
// materials and wind uniforms, including the branch collar shader.
export function createMeshLOD(tree, factor) {
  tree = proceduralModel(tree)
  if (!(Number.isFinite(factor) && factor > 0 && factor < 1)) throw RangeError('Invalid mesh detail')
  const counts = grids(tree, factor)
  const solid = isLandform(tree.recipe.species) && {
    g: landformLevel(tree, factor).clone(),
    full: () => false,
  }
  const bark = solid || writer(tree.children[0].geometry, counts.bark, tree.recipe.asset === 'rock')
  // Detailed petals are not a regular card grid. Reconstruct the patch
  // from its seed and use the cutouts in the same material.
  const cards = isPatchMesh(tree.recipe)
    ? (cropGrids(tree, factor) ? lightCrop : cardGeometry)(seasonalRecipe(tree.recipe))
    : null
  if (cards && tree.recipe.shader) shadeGeometry(tree.recipe.shader, cards)
  if (cards) leafWind(cards.foliage, cards.leaves, tree.recipe)
  const leaf = writer(cards?.foliage ?? tree.children[1].geometry, counts.leaf)
  const frames = tree.children[1].geometry.leafFrames
  const emitLeaf =
    frames && !counts.clusters ? reducedLeafWriter(frames, leaf.g, counts.stats.leaves) : undefined
  if (!solid) grids(tree, factor, (...args) => (bark.full() ? leaf : bark).write(...args), emitLeaf)
  if (counts.clusters)
    leaf.append(
      clusterCards(tree.children[1].geometry, tree.leafClusters, counts.clusters),
      counts.clusters,
    )
  cards?.foliage.dispose()
  cards?.wood.dispose()
  const group = new T.Group()
  group.name = tree.name
  group.stats = counts.stats
  group.recipe = tree.recipe
  group.parameters = tree.parameters
  group.maps = tree.maps
  for (const [i, { g }] of [bark, leaf].entries()) {
    const copy = tree.children[i].clone(false)
    copy.geometry = g
    if (i === 1) sortLeafDraw(copy)
    copy.customDepthMaterial = tree.children[i].customDepthMaterial
    copy.customDistanceMaterial = tree.children[i].customDistanceMaterial
    group.add(copy)
  }
  group.dispose = () => {
    bark.g.dispose()
    leaf.g.dispose()
  }
  return group
}

const profiles = { full: [1, null], game: [0.12, 0.012], mobile: [0.028, 0.003] }
export function validateLODOptions({
  profile = 'full',
  count = 3,
  system = 'depth',
  thresholds,
  hysteresis = 8,
  details,
  foliage = 'leaves',
} = {}) {
  if (!['leaves', 'clusters'].includes(foliage)) throw RangeError('Invalid foliage')
  if (!Number.isInteger(count) || count < 1 || count > 6) throw RangeError('Choose 1–6 mesh levels')
  if (system !== 'none' && !impostorSystems.includes(system)) throw RangeError('Invalid impostor system')
  if (!Number.isFinite(hysteresis) || hysteresis < 0 || hysteresis > 30)
    throw RangeError('Invalid hysteresis')
  if (typeof profile !== 'string' || !Object.hasOwn(profiles, profile))
    throw RangeError('Unknown LOD profile')
  if (details !== undefined) {
    if (!Array.isArray(details) || details.length > count)
      throw RangeError('Set at most one detail per mesh level')
    let last = Infinity
    for (const v of details) {
      if (v == null) continue
      if (!Number.isFinite(v) || v < 0.1 || v > 100 || v >= last)
        throw RangeError('Use descending triangle percentages from 100% to 0.1%')
      last = v
    }
  }
  if (thresholds === undefined) return
  const switches = count - 1 + Number(system !== 'none')
  if (
    !Array.isArray(thresholds) ||
    thresholds.length !== switches ||
    thresholds.some((v, i) => !Number.isFinite(v) || v < 1 || v > (i ? thresholds[i - 1] - 1 : 100))
  )
    throw RangeError('Use descending screen heights from 100% to 1%, at least 1% apart')
}

// Rings, blades and cards snap to whole rows, so the triangle count is not
// proportional to the factor. Search the counting pass for the closest match.
// It allocates no geometry, and a model never changes once it is built.
const solved = new WeakMap()
function detailFactor(tree, percent, clustered) {
  if (percent === 100) return 1
  let cache = solved.get(tree)
  if (!cache) solved.set(tree, (cache = new Map()))
  const key = percent + (clustered ? 'c' : '')
  if (cache.has(key)) return cache.get(key)
  const target = (tree.stats.triangles * percent) / 100
  let low = Math.log(1e-4),
    high = Math.log(0.999),
    best,
    error = Infinity
  for (let i = 0; i < 18 && error > 0.002; i++) {
    const mid = i ? (low + high) / 2 : Math.log(percent / 100)
    const factor = Math.exp(mid)
    const { triangles } = grids(tree, factor, undefined, undefined, clustered).stats
    const miss = Math.abs(Math.log(Math.max(1, triangles) / Math.max(1, target)))
    // On a plateau, such as a rock's simplest mesh, keep the first match.
    if (miss < error - 1e-9) {
      error = miss
      best = factor
    }
    if (triangles > target) high = mid
    else low = mid
  }
  cache.set(key, best)
  return best
}

// Levels without their own percentage follow the curve between their neighbours.
function levelFactors(tree, count, first, last, details = [], clustered) {
  const steps = Math.max(first === 1 ? 2 : 1, count - 1)
  const usual = Array.from({ length: count }, (_, i) =>
    i ? first * (last / first) ** (i / steps) : first,
  )
  if (!details.some((v) => v != null)) return usual
  const factors = Array.from({ length: count }, (_, i) =>
    details[i] == null ? null : detailFactor(tree, details[i], clustered),
  )
  // The first level keeps the preset unless a later one asks for more.
  if (factors[0] == null) {
    const next = factors.find((f) => f != null)
    factors[0] = next < first ? first : 1
  }
  for (let i = 1; i < count; i++) {
    if (factors[i] != null) continue
    const from = i - 1
    let to = i + 1
    while (to < count && factors[to] == null) to++
    const end = to < count ? factors[to] : Math.min(usual[count - 1], factors[from] * 0.5 ** (count - i))
    if (to === count) to = count - 1
    for (; i <= to; i++)
      factors[i] ??= factors[from] * (end / factors[from]) ** ((i - from) / (to - from))
  }
  return factors
}

export function planTreeLODs(
  tree,
  {
    profile = 'full',
    count = 3,
    system = 'depth',
    thresholds,
    hysteresis = 8,
    details,
    foliage = 'leaves',
  } = {},
) {
  validateLODOptions({ profile, count, system, thresholds, hysteresis, details, foliage })
  tree = proceduralModel(tree)
  const clustered = foliage === 'clusters' && (!!tree.leafClusters || canCluster(tree))
  const [first, floor] = profiles[profile]
  const switches = count - 1 + Number(system !== 'none')
  const complexity = T.MathUtils.clamp((tree.stats.triangles / 100000) ** 0.22, 0.7, 1.35)
  if (thresholds === undefined) {
    const near = 58 * complexity,
      far = system === 'none' ? 9 : 6
    thresholds = Array.from({ length: switches }, (_, i) =>
      Math.round(
        switches === 1
          ? (count === 1 ? 13 : 35) * complexity
          : near * (far / near) ** (i / (switches - 1)),
      ),
    )
  }
  const last = floor ?? T.MathUtils.clamp(0.052 / complexity, 0.025, 0.09)
  const levels = levelFactors(tree, count, first, last, details, clustered).map((factor, i) => ({
    level: i,
    ...(i && { below: thresholds[i - 1] }),
    factor,
    ...(factor === 1 ? tree.stats : grids(tree, factor, undefined, undefined, clustered).stats),
  }))
  if (system !== 'none')
    levels.push({ level: count, below: thresholds.at(-1), impostor: system, triangles: 2 })
  return {
    count,
    profile,
    system,
    hysteresis,
    thresholds: [...thresholds],
    ...(details?.some((v) => v != null) && { details: [...details] }),
    ...(clustered && { foliage }),
    levels,
  }
}

/** The model to build the levels of a plan from. Levels with leaf clusters need one
 * whose leaf texture also holds the clusters. */
export function lodSource(tree, plan) {
  return plan.levels.some((level) => level.clusters) ? withLeafClusters(proceduralModel(tree)) : tree
}

export function selectTreeLOD(plan, percent, previous = 0) {
  let i = previous
  while (i < plan.thresholds.length && percent < plan.thresholds[i]) i++
  while (i > 0 && percent >= plan.thresholds[i - 1] * (1 + plan.hysteresis / 100)) i--
  return i
}

// Screen-height selection uses view-space depth, so zoom and orthographic
// projections have the same semantics. Call after updating the camera.
export function createTreeLODChain(tree, atlas, options = {}) {
  const plan = planTreeLODs(tree, { system: atlas?.system ?? (atlas ? 'depth' : 'none'), ...options })
  if (plan.system !== 'none' && (!atlas || (atlas.system ?? 'depth') !== plan.system))
    throw Error('Bake a matching atlas for this LOD chain')
  const group = new T.Group()
  const centre = tree.bounds.getCenter(new T.Vector3()),
    view = new T.Vector3()
  const height = tree.bounds.max.y - tree.bounds.min.y
  const source = tree.visible
  group.plan = plan
  const base = lodSource(tree, plan)
  for (const level of plan.levels) {
    const mesh = level.impostor
      ? createImpostor(atlas, { castShadow: options.castShadow, receiveShadow: options.receiveShadow })
      : level.factor === 1
        ? tree
        : createMeshLOD(base, level.factor)
    mesh.visible = level.level === 0
    group.add(mesh)
  }
  if (group.children[0] !== tree) tree.visible = false
  group.currentLevel = 0
  group.showLevel = (i) => {
    if (!Number.isInteger(i) || !plan.levels[i]) throw RangeError('Invalid LOD level')
    group.children[group.currentLevel].visible = false
    group.children[i].visible = true
    group.currentLevel = i
    return i
  }
  group.update = (camera) => {
    group.updateWorldMatrix(true, false)
    camera.updateWorldMatrix(true, false)
    view.copy(centre).applyMatrix4(group.matrixWorld).applyMatrix4(camera.matrixWorldInverse)
    const scale = Math.hypot(...group.matrixWorld.elements.slice(4, 7))
    const depth = camera.isOrthographicCamera ? 1 : Math.max(0.0001, -view.z)
    const size = (height * scale * 50 * camera.projectionMatrix.elements[5]) / depth
    return group.showLevel(selectTreeLOD(plan, size, group.currentLevel))
  }
  group.dispose = () => {
    for (const child of group.children) if (child !== tree) child.dispose()
    group.clear()
    tree.visible = source
  }
  return group
}
