// Random stream of trees and shrubs. Free of Three.js, so workers can use it.
export const tau = 2 * Math.PI

export function stream(seed) {
  let a = seed >>> 0
  const next = () => {
    a = a + 0x6d2b79f5 | 0
    let t = Math.imul(a ^ a >>> 15, 1 | a)
    t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t
    return ((t ^ t >>> 14) >>> 0) / 4294967296
  }
  next.range = (a, b) => a + (b - a) * next()
  next.pick = list => list[Math.floor(next() * list.length)]
  return next
}
