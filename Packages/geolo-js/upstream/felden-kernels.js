/**
 * Optional zero-dependency adapter for `feldenengine/wasm` heightfield kernels
 * (compatible with both the WASM SIMD128 backend and its pure-JS twin).
 */

/**
 * Create a terrain chunk heightfield/normal generator backed by any
 * `feldenengine/wasm`-compatible `{ generateHeightfield, computeHeightfieldNormals }`
 * kernel object.
 *
 * @param {object} kernels
 * @param {Function} kernels.generateHeightfield
 * @param {Function} kernels.computeHeightfieldNormals
 */
export function createHeightfieldKernelAdapter(kernels) {
  if (
    !kernels ||
    typeof kernels.generateHeightfield !== 'function' ||
    typeof kernels.computeHeightfieldNormals !== 'function'
  ) {
    throw new TypeError(
      'createHeightfieldKernelAdapter requires an object with generateHeightfield and computeHeightfieldNormals functions'
    )
  }

  return {
    /**
     * Generate height and normal Float32Arrays for a terrain chunk.
     *
     * @param {object} [options]
     * @param {number} [options.width=64]
     * @param {number} [options.height=64]
     * @param {number} [options.cellSize=1]
     * @returns {{ heights: Float32Array, normals: Float32Array, width: number, height: number }}
     */
    generateChunk(options = {}) {
      const width = options.width ?? 64
      const height = options.height ?? 64
      const cellSize = options.cellSize ?? 1

      if (!Number.isSafeInteger(width) || width < 2 || !Number.isSafeInteger(height) || height < 2) {
        throw new RangeError('width and height must be integers >= 2')
      }
      const samples=width*height
      if(!Number.isSafeInteger(samples)||samples>1500000)throw new RangeError('width*height must be at most 1500000 samples')
      if (!Number.isFinite(cellSize) || cellSize <= 0) {
        throw new RangeError('cellSize must be a positive finite number')
      }

      const rawHeights = kernels.generateHeightfield({ ...options, width, height, cellSize })
      const heightData = rawHeights instanceof Float32Array ? rawHeights : (rawHeights?.heights ?? rawHeights)
      if (!heightData || typeof heightData.length !== 'number' || heightData.length < samples) {
        throw new RangeError('generateHeightfield must return at least width*height samples')
      }
      const heights = heightData instanceof Float32Array ? heightData : new Float32Array(heightData)

      const rawNormals = kernels.computeHeightfieldNormals(heights, width, height, cellSize)
      const normalData = rawNormals instanceof Float32Array ? rawNormals : (rawNormals?.normals ?? rawNormals)
      if (!normalData || typeof normalData.length !== 'number' || normalData.length < samples * 3) {
        throw new RangeError('computeHeightfieldNormals must return at least width*height*3 components')
      }
      const normals = normalData instanceof Float32Array ? normalData : new Float32Array(normalData)

      return { heights, normals, width, height }
    },

    /**
     * Run optional hydraulic erosion on a heightfield Float32Array in place.
     *
     * @param {Float32Array} heights
     * @param {number} width
     * @param {number} height
     * @param {object} [opts]
     * @returns {Float32Array} heights
     */
    erode(heights, width, height, opts = {}) {
      if (typeof kernels.hydraulicErosion !== 'function') {
        throw new Error(
          'hydraulicErosion kernel is not available on the provided kernels object'
        )
      }
      if (!Number.isSafeInteger(width) || width < 2 || !Number.isSafeInteger(height) || height < 2) {
        throw new RangeError('width and height must be integers >= 2')
      }
      const samples = width * height
      if (!Number.isSafeInteger(samples) || samples > 1500000) {
        throw new RangeError('width*height must be at most 1500000 samples')
      }
      if (!(heights instanceof Float32Array) || heights.length < samples) {
        throw new RangeError('heights must be a Float32Array with at least width*height samples')
      }
      kernels.hydraulicErosion(heights, width, height, opts)
      return heights
    }
  }
}
