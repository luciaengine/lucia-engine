import { Data3DTexture, LinearFilter, RepeatWrapping } from 'three'
import { mix, random, smooth } from './math.js'

// A periodic, band-limited flow texture. Trilinear sampling in the shader
// follows rising parcels in 3D. Channels are independent vector components.
// The seed moves the source through this field, so all fires share one map.
const size = 64
function buildFlow() {
  const data = new Uint8Array(size ** 3 * 4)
  const rand = random(0xca7e)
  const samples = new Float32Array(size ** 3)
  for (let channel = 0; channel < 4; channel++) {
    samples.fill(0)
    for (let octave = 0; octave < 3; octave++) {
      const n = 8 << octave, mask = n - 1
      const grid = Float32Array.from({ length: n ** 3 }, rand)
      const amp = [.61, .27, .12][octave]
      const f = Array.from({ length: size }, (_, i) => smooth(0, 1, (i*n/size) % 1))
      const id = Array.from({ length: size }, (_, i) => Math.floor(i*n/size))
      let p = 0
      for (let z = 0; z < size; z++) {
        const a = id[z] * n*n, b = ((id[z]+1) & mask) * n*n
        for (let y = 0; y < size; y++) {
          const c = id[y] * n, d = ((id[y]+1) & mask) * n
          for (let x = 0; x < size; x++) {
            const l = id[x], r = (l+1) & mask, u = f[x]
            const low = mix(mix(grid[a+c+l],grid[a+c+r],u), mix(grid[a+d+l],grid[a+d+r],u), f[y])
            const high = mix(mix(grid[b+c+l],grid[b+c+r],u), mix(grid[b+d+l],grid[b+d+r],u), f[y])
            samples[p++] += amp * mix(low, high, f[z])
          }
        }
      }
    }
    for (let i = 0; i < samples.length; i++) data[4*i + channel] = Math.round(samples[i] * 255)
  }
  const map = new Data3DTexture(data, size, size, size)
  map.wrapS = map.wrapT = map.wrapR = RepeatWrapping
  map.magFilter = map.minFilter = LinearFilter
  map.name = 'FireyJS • turbulence'
  map.needsUpdate = true
  return map
}
let cached, owners = 0
export function acquireFlow() {
  const map = cached ??= buildFlow()
  owners++
  let alive = true
  function release() {
    if (!alive) return
    alive = false
    if (!--owners) { map.dispose(); cached = undefined }
  }
  return { map, release }
}
