const MAX_ITERATIONS = 24;

/**
 * Solve finite-depth linear-wave dispersion relative to a deep-water wave
 * number. With omega^2 = g * deepK and y = k * depth, the dimensional
 * relation reduces to y * tanh(y) = deepK * depth.
 */
export function solveShoaling(depth, deepK) {
  if (!Number.isFinite(depth) || depth <= 0 || !Number.isFinite(deepK) || deepK <= 0) {
    throw new RangeError('depth and deepK must be finite positive numbers');
  }

  const target = depth * deepK;
  if (!Number.isFinite(target) || target <= 0) {
    throw new RangeError('depth and deepK are outside the supported numeric range');
  }

  let y = target < 1 ? Math.sqrt(target) : target;
  for (let i = 0; i < MAX_ITERATIONS; i += 1) {
    const tanhY = Math.tanh(y);
    const derivative = tanhY + y * (1 - tanhY * tanhY);
    if (!(derivative > 0) || !Number.isFinite(derivative)) break;

    const next = y - (y * tanhY - target) / derivative;
    if (!(next > 0) || !Number.isFinite(next)) break;
    if (Math.abs(next - y) <= 2e-15 * Math.max(1, y)) {
      y = next;
      break;
    }
    y = next;
  }

  const k = y / depth;
  const tanhY = Math.tanh(y);
  const groupFactor = tanhY + y * (1 - tanhY * tanhY);
  if (!Number.isFinite(k) || !(groupFactor > 0) || !Number.isFinite(groupFactor)) {
    throw new RangeError('could not solve finite-depth wave dispersion');
  }

  return { k, gain: 1 / Math.sqrt(groupFactor) };
}
