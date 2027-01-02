// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
// Reject invalid samples at the boundary, before they can enter a uniform
// or a baked field. Keep clamping finite values in the individual controls.
export function finite(value, name) {
  if (!Number.isFinite(value)) throw new RangeError(name + ' must be finite')
  return value
}

export function checkArea(size, centre, cell) {
  if (size !== undefined && (!(size?.[0] > 0 && size[1] > 0) ||
      !Number.isFinite(size[0] * size[1]) || !Number.isFinite(size[0]) || !Number.isFinite(size[1])))
    throw new RangeError('Size must contain two positive finite distances')
  if (!Number.isFinite(centre?.[0]) || !Number.isFinite(centre[1]))
    throw new RangeError('Centre must contain two finite coordinates')
  if (cell != null && (!(cell > 0) || !Number.isFinite(cell)))
    throw new RangeError('Ground cell must be positive and finite')
}

export function checkSun(direction) {
  const { x, y, z } = direction
  const square = x*x + y*y + z*z
  if (!(square > 0 && Number.isFinite(square))) throw new RangeError('Sun direction must be finite and nonzero')
  return direction
}
