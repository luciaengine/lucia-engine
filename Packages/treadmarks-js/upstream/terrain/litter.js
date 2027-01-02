import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping } from 'three'
import { clamp, grain, hash, smooth } from './profiles.js'
import { complete } from './stages.js'

// A metre of partly composted litter. This is the bound lower stratum. The
// loose blades above it have independent positions, folds and flight paths.
// RG stores the slope of the pile, B the value of the fibres, A the amount
// left of a blade, twig or needle. All channels filter through the same mips.
export const litterEdge = 1024
export const litterFrequency = 1.073
const samples = litterEdge / 4
export const litterMap = (seed, pile, colour) => complete(mapStages(seed, pile, colour))

function * mapStages(seed, pile, colour = true) {
  const size = litterEdge, mask = size - 1
  const pixels = colour ? new Uint8Array(size * size * 4) : null
  const relief = new Float32Array(size * size)
  function grit(j0) {
    for (let j = j0, k = j * size; j < j0 + 64; j++) for (let i = 0; i < size; i++, k++) {
      const grit = hash(i, j, seed) - .5
      relief[k] = .38 * grit
      if (pixels) pixels[4 * k + 2] = 81 + 87 * grit
    }
  }
  for (let j = 0; j < size; j += 64) { grit(j); yield }
  // Old broad leaves, torn pieces, stems, then shed needles. Each successive
  // layer contributes thickness, including the curled edge and the midrib.
  function piece(m) {
    const leaf = m < 1460, flake = m >= 492 && leaf, twig = !leaf && m < 1580
    const u = hash(m, 1, seed), v = hash(m, 2, seed)
    const length = flake ? 7 + 34 * u : leaf ? 49 + 51 * u : twig ? 12 + 42 * u : 7 + 23 * u
    const width = leaf ? length * (.148 + .204 * v) : twig ? 1.17 + 2.71 * v : .48 + .45 * v
    const angle = 6.283185 * hash(m, 3, seed)
    const dx = Math.cos(angle), dz = Math.sin(angle)
    const x = Math.floor(size * hash(m, 4, seed)), z = Math.floor(size * hash(m, 5, seed))
    const curve = (hash(m, 6, seed) - .5) * length * (leaf ? .17 : .33)
    const shade = .24 + hash(m, 7, seed) * (leaf ? .47 : .63)
    const rx = Math.ceil(Math.abs(dx) * length * .5 + Math.abs(dz) * (width + Math.abs(curve)) + 1)
    const rz = Math.ceil(Math.abs(dz) * length * .5 + Math.abs(dx) * (width + Math.abs(curve)) + 1)
    for (let j = -rz; j <= rz; j++) for (let i = -rx; i <= rx; i++) {
      const t = (i * dx + j * dz) / length + .5
      if (t <= 0 || t >= 1) continue
      const axis = j * dx - i * dz - curve * (t - t * t) * 4
      if (Math.abs(axis) > width + 1) continue
      const k = ((z + j) & mask) * size + ((x + i) & mask)
      const fibre = hash(i, j, m + seed)
      let thickness, value, matter
      if (leaf) {
        const rot = grain(i * .15, j * .15, m + seed)
        const edge = Math.sqrt(t * (1 - t)) * (2.12 - t * .45) * (.93 + .23 * rot + .064 * Math.sin(t * 61))
        const dist = Math.abs(axis) / width
        if (dist > edge || rot + .13 * fibre > .49 - dist * .19 ||
          flake && t < .27 + .34 * (axis / width) + .21 * rot) continue
        const line = t * 9.5 - dist * (1.43 - .41 * t)
        const vein = smooth(.125, .014, Math.abs(line - Math.round(line))) * (1 - dist)
        const rib = smooth(1.38, .11, Math.abs(axis))
        const curl = smooth(.66, 1, dist / edge)
        thickness = .29 + .34 * rib + .18 * vein + .44 * curl
        value = shade + .25 * rib + .16 * vein + .24 * rot - .19 * curl
        matter = .78 - .24 * rot
      } else {
        const r = Math.abs(axis) / (width * (1.04 - .35 * t))
        if (r > 1) continue
        thickness = (.14 + width * .4) * Math.sqrt(1 - r * r) * smooth(0, .27, t) * smooth(1, .84, t)
        value = shade * (1 - .5 * r) + (twig && t < .045 ? .42 : 0)
        matter = .82 + .16 * fibre
      }
      relief[k] = .58 * relief[k] + thickness + .21 * fibre
      if (pixels) pixels[4 * k + 2] = 255 * clamp(value + .23 * (fibre - .5))
      if (pixels) pixels[4 * k + 3] = 255 * matter
    }
  }
  for (let m = 0; m < 4120; m++) {
    piece(m)
    if (m % 12 === 0) yield
  }
  function slopes(j0) {
    for (let j = j0, k = j * size; j < j0 + 64; j++) for (let i = 0; i < size; i++, k++) {
      const sx = relief[j * size + ((i - 1) & mask)] - relief[j * size + ((i + 1) & mask)]
      const sz = relief[((j - 1) & mask) * size + i] - relief[((j + 1) & mask) * size + i]
      pixels[k * 4] = clamp(.5 + .43 * sx) * 255
      pixels[k * 4 + 1] = clamp(.5 + .43 * sz) * 255
    }
  }
  if (pixels) for (let j = 0; j < size; j += 64) { slopes(j); yield }
  // The finest mesh resolves millimetres. Keep one filtered height per
  // 4 × 4 texels so small stems can break a silhouette and cast a shadow.
  if (pile) for (let z = 0; z < samples; z++) for (let x = 0; x < samples; x++) {
    let mean = 0, peak = 0
    for (let j = 0; j < 4; j++) for (let i = 0; i < 4; i++) {
      const h = relief[(z * 4 + j) * size + x * 4 + i]
      mean += h / 16
      peak = Math.max(peak, h)
    }
    pile[z * samples + x] = clamp((mean * .68 + peak * .32) * 55, 0, 255)
  }
  yield
  if (!pixels) return null
  const map = new DataTexture(pixels, size, size)
  map.name = 'Treadmarks woodland litter'
  map.wrapS = map.wrapT = RepeatWrapping
  map.generateMipmaps = true
  map.magFilter = LinearFilter
  map.minFilter = LinearMipmapLinearFilter
  map.anisotropy = 8
  map.needsUpdate = true
  return map
}

export const prepareLitter = (bed, colour) => complete(litterStages(bed, colour))

export function * litterStages(bed, colour = true) {
  if (bed.kind !== 'leaves') return
  const pile = bed.detail ? new Uint8Array(samples * samples) : null
  if (colour || pile) bed.litter = yield * mapStages(bed.seed, pile, colour)
  bed.pileBytes = pile?.byteLength ?? 0
  if (!pile) return
  const { height, detail } = bed, mask = samples - 1
  bed.height = (x, z, step) => {
    const base = height(x, z, step)
    if (step >= .016) return base
    // Same warped, repeating world coordinates as the two shaders.
    const u = (x * litterFrequency + .026 * Math.sin(z * 3.12)) * samples - .5
    const v = (z * litterFrequency + .026 * Math.sin(x * 2.45)) * samples - .5
    const i = Math.floor(u), j = Math.floor(v), a = u - i, b = v - j
    const t = (j & mask) * samples, l = ((j + 1) & mask) * samples
    const p = i & mask, q = (i + 1) & mask
    const h = (1 - b) * (pile[t + p] * (1 - a) + pile[t + q] * a) +
      b * (pile[l + p] * (1 - a) + pile[l + q] * a)
    return base + detail * (h - 34) * .000036 * smooth(.016, .0028, step)
  }
}
