/**
 * Optional zero-dependency adapter for `feldenengine/wasm` 2D Poisson-disk scatter
 * (compatible with both the WASM SIMD128 backend and its pure-JS twin).
 */

/**
 * Scatter 2D points across a field using any `feldenengine/wasm`-compatible
 * `{ poissonScatter2D }` kernel object.
 *
 * @param {object} kernels
 * @param {Function} kernels.poissonScatter2D
 * @param {object} [options]
 * @param {number} [options.width=10]
 * @param {number} [options.height=10]
 * @param {number} [options.minDist=1]
 * @param {number} [options.maxPoints=1024]
 * @param {number} [options.seed=1]
 * @param {number} [options.maxAttempts=30]
 * @returns {{ points: Float32Array, count: number }}
 */
export function scatterFieldPoisson2D(
  kernels,
  { width = 10, height = 10, minDist = 1, maxPoints = 1024, seed = 1, maxAttempts = 30 } = {}
) {
  if (!kernels || typeof kernels.poissonScatter2D !== 'function') {
    throw new TypeError('scatterFieldPoisson2D requires a kernels object with a poissonScatter2D function')
  }
  if (!Number.isFinite(width) || width <= 0 || !Number.isFinite(height) || height <= 0) {
    throw new RangeError('width and height must be positive finite numbers')
  }
  if (!Number.isFinite(minDist) || minDist <= 0) {
    throw new RangeError('minDist must be a positive finite number')
  }
  if (!Number.isSafeInteger(maxPoints) || maxPoints < 1) {
    throw new RangeError('maxPoints must be a positive integer')
  }
  if (!Number.isSafeInteger(maxAttempts) || maxAttempts < 1) {
    throw new RangeError('maxAttempts must be a positive integer')
  }
  if (!Number.isSafeInteger(seed)) {
    throw new RangeError('seed must be a safe integer')
  }

  const raw = kernels.poissonScatter2D({
    width,
    height,
    minDist,
    maxPoints,
    seed,
    maxAttempts
  })

  const points =
    raw instanceof Float32Array
      ? raw
      : raw?.points instanceof Float32Array
        ? raw.points
        : new Float32Array(raw?.points ?? raw ?? [])

  const maxCount = Math.floor(points.length / 2)
  const count =
    typeof raw?.count === 'number' && Number.isFinite(raw.count)
      ? Math.max(0, Math.min(maxCount, Math.trunc(raw.count)))
      : maxCount

  return { points, count }
}
