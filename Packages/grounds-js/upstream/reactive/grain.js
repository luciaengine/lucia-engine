// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping } from 'three'
import { grain, saturate, smooth } from './terrain.js'

// Grow a seamless bed of overlapping grains at startup. RG holds the
// gradient of their shared crust, B the exposed facets, A the height.
// Mipmaps filter all four together before distant crystals turn to speckle.
export function grainMap(seed) {
  const size = 256, mask = size - 1
  const bed = new Float32Array(size * size), pixels = new Uint8Array(size * size * 4)
  for (let scale = 32; scale >= 2; scale >>= 1) {
    const n = size / scale, gain = 0.19 * Math.pow(scale / 32, 0.27)
    for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) {
      const centreX = (x + grain(x, y, seed)) * scale, centreY = (y + grain(x, y, seed + 9)) * scale
      const radius = scale * (0.53 + 0.65 * grain(x, y, seed + 15)), height = gain * (0.54 + grain(x, y, seed + 26))
      const inv = 1 / (radius * radius)
      for (let j = Math.floor(centreY - radius); j <= centreY + radius; j++) for (let i = Math.floor(centreX - radius); i <= centreX + radius; i++) {
        const d = ((i - centreX) ** 2 + (j - centreY) ** 2) * inv
        if (d < 1) bed[(i & mask) + (j & mask) * size] += height * (1 - smooth(0, 1, d))
      }
    }
    seed += 43
  }
  for (let z = 0; z < size; z++) for (let x = 0; x < size; x++) {
    const k = z * size + x
    const a = bed[z * size + ((x + 1) & mask)] - bed[z * size + ((x - 1) & mask)]
    const b = bed[((z + 1) & mask) * size + x] - bed[((z - 1) & mask) * size + x]
    pixels[k * 4] = 255 * saturate(0.5 - a * 2.45)
    pixels[k * 4 + 1] = 255 * saturate(0.5 - b * 2.45)
    pixels[k * 4 + 2] = 255 * grain(x, z, seed + 67)
    pixels[k * 4 + 3] = 255 * saturate((bed[k] - 0.1) * 1.33)
  }
  const map = new DataTexture(pixels, size, size)
  map.wrapS = map.wrapT = RepeatWrapping
  map.magFilter = LinearFilter; map.minFilter = LinearMipmapLinearFilter
  // The bed is mostly seen at a low angle.
  map.anisotropy = 8; map.generateMipmaps = true; map.needsUpdate = true
  return map
}
