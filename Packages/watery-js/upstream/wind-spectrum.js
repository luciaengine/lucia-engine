// Angular frequency in rad/s for a free surface. The two terms are gravity
// and surface tension divided by fresh-water density (SI units).
const tau = 2 * Math.PI
export const tileLengths = Object.freeze([26.4,5.82,1.52])
export const angularFrequency = k => Math.sqrt(k * (9.81 + 7.3e-5 * k * k))

// A phase belongs to its signed Fourier mode. Adding bands, reversing the
// wind or changing resolution cannot move a wave into a different random slot.
function phaseAt(x, z, seed, stream) {
  // The maximum lattice spans [-128,127] in each direction. Pack it
  // bijectively so that opposite modes never share a random slot.
  const index = (x + 128) + 256 * (z + 128)
  let bits = Math.imul(index, 0x37b9b331) ^ stream ^ seed
  bits = Math.imul(bits ^ (bits >>> 15), 0x2c1b3c6d)
  bits = Math.imul(bits ^ (bits >>> 12), 0x297a2d39)
  return ((bits ^ (bits >>> 15)) >>> 0) * (tau / 4294967296)
}

// Distribute slope variance per octave of wavelength. The angular lobe
// broadens toward the short end. A separate capillary field avoids a
// phase-locked miniature of the gravity waves at the same UV coordinates.
const trains = [
  {heading:.48, concentration:1.55, width:.68, peak:1.48, rms:.091, stream:0x73616861},
  {heading:.34, concentration:1.19, width:.65, peak:.30, rms:.058, stream:0x706f6e64},
  {heading:.17, concentration:.86, width:.43, peak:.092, rms:.156, stream:0x77696e64}
]

export function windField(spec, seed, reverse, supplied) {
  const {n, period, length, band = 0} = spec
  const channel = band === 1 && spec.detail ? 2 : band
  const train = trains[channel]
  const field = new Float32Array(4 * n * n)
  const step = tau / length
  const referenceStep = tau / tileLengths[channel]
  const u = Math.sin(train.heading), v = Math.cos(train.heading)
  // Keep the energetic peak representable on reduced grids.
  const peak = Math.min(n / 4, tileLengths[channel] / train.peak)
  const direction = reverse ? -1 : 1
  let variance = 0
  for (let iz = 0, i = 0; iz < n; iz++) {
    const z = direction * (iz < n / 2 ? iz : iz - n)
    for (let ix = 0; ix < n; ix++, i += 4) {
      const x = direction * (ix < n / 2 ? ix : ix - n)
      const r = Math.sqrt(x*x + z*z)
      const k = r * step
      field[i+2] = Math.round(angularFrequency(k) * period / tau)
      if (supplied) {
        field[i] = supplied[i + 2 * band]
        field[i+1] = supplied[i + 2 * band + 1]
        continue
      }
      if (r === 0 || r >= n / 2) continue
      const logScale = Math.log(r / peak) / train.width
      const alignment = (x*u + z*v) / r
      const spread = train.concentration * (1.4 - .8 * r / (r + peak))
      // Fade the last octave smoothly to zero before the axial Nyquist limit.
      const edge = Math.max(0, 4*r/n - 1)
      const fade = 1 - edge*edge*(3 - 2*edge)
      // A ring of constant log width holds O(r²) cells. Divide the
      // amplitude by r for their density and by k to turn slope into height.
      const baseK = r * referenceStep
      const amplitude = fade * Math.exp(.5 * spread * (alignment - 1) - .25 * logScale*logScale) / (r*baseK)
      const phase = phaseAt(x,z,seed,train.stream)
      field[i] = amplitude * Math.cos(phase)
      field[i+1] = amplitude * Math.sin(phase)
      variance += .5 * (baseK*amplitude)**2
    }
  }
  if (!supplied) {
    // Resizing a periodic tile stretches wavelengths while keeping heights.
    // The target slope is specified at the preset tile length.
    const gain = train.rms / Math.sqrt(variance)
    for (let i=0; i<field.length; i+=4) {
      field[i] *= gain
      field[i+1] *= gain
    }
  }
  return field
}
