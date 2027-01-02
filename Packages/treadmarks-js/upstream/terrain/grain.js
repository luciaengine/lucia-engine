import { DataTexture, LinearFilter, LinearMipmapLinearFilter, Matrix4, RepeatWrapping, Vector2, Vector4 } from 'three'
import { clamp, hash, smooth } from './profiles.js'
import { clayCrust } from './clay.js'
import { litterFrequency } from './litter.js'

// A periodic microsurface in physical units. RG stores the derivative of
// the same aggregate height that modulates B. A is the distance between the
// nearest two crust plates. Mips suppress subpixel grains at grazing angles.
export function aggregate(seed, edge = 256) {
  const size = edge * edge, out = new Uint8Array(size * 4)
  const heights = new Float32Array(size)
  const cells = 7
  for (let j = 0; j < edge; j++) for (let i = 0; i < edge; i++) {
    const k = j * edge + i
    const fleck = hash(i, j, seed)
    const x = (i + fleck * 1.12) * cells / edge
    const z = (j + hash(i, j, seed + 5) * 1.12) * cells / edge
    let d1 = 9, d2 = 9, mineral = 0
    for (let b = -1; b <= 1; b++) for (let a = -1; a <= 1; a++) {
      const col = Math.floor(x) + a, row = Math.floor(z) + b
      const u = (col + cells) % cells, v = (row + cells) % cells
      const dx = x - col - .12 - .76 * hash(u, v, seed + 13)
      const dz = z - row - .12 - .76 * hash(u, v, seed + 20)
      const d = dx * dx + dz * dz
      if (d < d1) {
        d2 = d1
        d1 = d
        mineral = hash(u, v, seed + 17)
      } else d2 = Math.min(d2, d)
    }
    const gap = Math.sqrt(d2) - Math.sqrt(d1)
    const facet = hash(i >> 1, j >> 1, seed + 6)
    const fx = i % 8 / 8, fy = j % 8 / 8, col = i >> 3, row = j >> 3, mask = edge / 8 - 1
    const a = hash(col, row, seed + 3) * (1 - fx) + hash((col + 1) & mask, row, seed + 3) * fx
    const b = hash(col, (row + 1) & mask, seed + 3) * (1 - fx) +
      hash((col + 1) & mask, (row + 1) & mask, seed + 3) * fx
    heights[k] = .55 * fleck + .22 * facet + .14 * mineral + .09 * (a + (b - a) * fy)
    out[k * 4 + 2] = clamp((heights[k] - .5) * 1.22 + .5) * 255
    out[k * 4 + 3] = 255 * (1 - smooth(.038, 0, gap) * smooth(.34, .86, mineral))
  }
  for (let j = 0; j < edge; j++) for (let i = 0; i < edge; i++) {
    const k = j * edge + i
    const x = heights[j * edge + (i + edge - 1) % edge] - heights[j * edge + (i + 1) % edge]
    const z = heights[(j + edge - 1) % edge * edge + i] - heights[(j + 1) % edge * edge + i]
    out[k * 4] = clamp(x * .74 + .5) * 255
    out[k * 4 + 1] = clamp(z * .74 + .5) * 255
  }
  const map = new DataTexture(out, edge, edge)
  map.name = 'Treadmarks aggregate'
  map.wrapS = map.wrapT = RepeatWrapping
  map.generateMipmaps = true
  map.magFilter = LinearFilter
  map.minFilter = LinearMipmapLinearFilter
  map.anisotropy = 8
  map.needsUpdate = true
  return map
}

// Linear RGB of compressed grains, host detail retained, grain slope,
// local contrast, fracture strength, polished roughness and sky reflection.
const response = {
  snow:    [[.52, .69, .86], .27, .31, .213, .187, .52, .0],
  mud:     [[.073, .045, .023], .21, .54, .773, .71, .369, .41],
  wetSand: [[.18, .105, .052], .37, .28, .36, .06, .37, .43],
  sand:    [[.536, .341, .173], .118, .51, .71, 0, .83, .0],
  earth:   [[.14, .075, .031], .55, .47, .42, .73, .67, .0],
  leaves:  [[.029, .015, .009], .095, .74, .41, 0, .836, 0],
  grass:   [[.119, .073, .027], .61, .38, .36, .31, .6, .08],
}

// A second, differently scaled projection resolves submillimetre
// inclusions with the same texture and sampler on all three axes.
const clay = { fine: 5.13, grit: 1.24 }

export function grainMaterial(bed) {
  const [cut, host, scale, contrast, fracture, rough, sky] = response[bed.kind]
  const leaves = bed.kind === 'leaves', sand = bed.kind === 'sand', snow = bed.kind === 'snow'
  const mud = bed.kind === 'mud' && clay
  const map = leaves ? bed.litter : mud ? clayCrust(bed.seed) : aggregate(bed.seed)
  bed.grainMap = map
  bed.grainBytes = map.image.data.byteLength + (bed.pileBytes ?? 0)
  const frequency = leaves ? litterFrequency : sand ? 12.35 : mud ? 1.94 : 5.37
  const second = mud ? clay.fine : snow ? 3.49 : 0
  // Keep the periodic texture and wave charts fixed when the floating
  // origin changes. Only small residues enter shader arithmetic.
  const phase = new Vector4(), warp = new Vector2()
  const transform = bed.occluder ? new Matrix4() : null
  const factor = leaves ? 4.71 : second
  bed.rephase = () => {
    const { x, z } = bed.origin
    const a = x * frequency, b = z * frequency
    phase.set(a % 1, b % 1, Math.trunc(a) * factor % 1, Math.trunc(b) * factor % 1)
    warp.set(z * (leaves ? 3.12 : 13.71) % (2 * Math.PI), x * (leaves ? 2.45 : 19.8) % (2 * Math.PI))
  }
  bed.rephase()
  function occluder() {
    const { x, z } = bed.origin
    if (!x && !z) return bed.occluder
    return transform.makeTranslation(x, 0, z).premultiply(bed.occluder)
  }
  return { phase, warp, occluder, cut, host, scale, contrast, fracture, rough, second, sky: sky * bed.wetness, moisture: bed.wetness,
    floor: snow ? .74 : sand ? .77 : leaves ? .87 : .21, frequency, map, leaves, sand, snow, mud }
}
