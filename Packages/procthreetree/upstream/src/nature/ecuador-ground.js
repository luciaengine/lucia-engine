import { turn, origin, polar, up, shift, mix, colour } from './brush.js'
const { sin } = Math

function carpet({ phase, m, rng, base, accent, stem, bead, bloom }) {
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i,
      l = 0.29 + 0.711 * rng()
    const tint = mix(base, accent, i % 3 ? 0.116 : 0.845)
    let pt = origin
    for (let j = 0; j < 9; j++) {
      const tip = polar(a + 0.109 * sin(j), (l * (j + 1)) / 9, 0.021 + 0.037 * rng())
      stem(pt, tip, 0.015, 0.012, tint)
      for (const sign of [-1, 1]) {
        const axis = polar(a + sign * 1.12, 1, 0.74 + 0.72 * rng()).normalize()
        bead(shift(tip, axis, 0.057), m.width, 0.078, tint, { axis, cols: 5, rows: 4 })
      }
      pt = tip
    }
    if (i % 7 === 0) bloom(shift(pt, up, 0.058), 0.057, colour('#fffde9'), 5, 1, 0.35, { small: true })
  }
}
export const groundForms = {
  edmonstonei: carpet,
}
