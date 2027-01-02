// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
export const triangleLimit = 495000

/** relief: ray steps into the gravel height map. blades: view range in metres. density: blades per square metre. */
export const QUALITY = {
  high: { relief: 9, blades: 30, density: 2400, stones: true },
  medium: { relief: 0, blades: 18, density: 1500, stones: true },
  low: { relief: 0, blades: 9, density: 800, stones: false }
}

export function qualitySettings(name) {
  if (typeof name !== 'string' || !Object.hasOwn(QUALITY, name)) throw new RangeError(`Unknown quality "${String(name)}"`)
  return QUALITY[name]
}
