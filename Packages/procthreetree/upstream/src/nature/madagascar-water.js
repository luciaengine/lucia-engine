import { pi, turn, origin, up, polar, shift, mix } from './brush.js'
const { sin } = Math

// Cross veins and longitudinal ribs follow the same curved surface.
// The windows between them are empty space, including in the reduced mesh.
function lace({ m, base, accent, phase, random, stem, patch }) {
  for (let i = 0; i < m.count; i++) {
    const a = phase + turn * i,
      q = i / m.count
    const foot = polar(a, 0.19 * q, 0.161 + 0.127 * random())
    stem(origin, foot, 0.011, 0.006, base)
    const side = polar(a + pi / 2)
    const reach = 0.19 + 0.55 * q,
      rise = 0.815 - 0.71 * q + 0.124 * random()
    const surface = (x, t) => {
      const width = m.width * (0.015 + sin(pi * t) ** 0.762)
      return shift(foot, polar(a, reach * t, rise * t + 0.201 * sin(pi * t)), 1)
        .addScaledVector(side, x * width)
        .addScaledVector(up, width * (x * x * 0.29 + 0.18 * x * sin(7 * t)))
    }
    for (let k = -5; k <= 5; k++) {
      const half = k === 0 ? 0.039 : 0.014
      patch(26, 1, 1, (u, t) => [surface(0.2 * k + half * (2 * u - 1), t), k === 0 ? accent : base], {
        flutter: true,
        minRows: 18,
      })
    }
    for (let k = 1; k < 22; k++) {
      patch(1, 10, 1, (u, t) => [surface(2 * u - 1, k / 22 + 0.0047 * (t - 0.5)), base], {
        minCols: 9,
        flutter: true,
      })
    }
  }
}

function banks({ m, phase, base, accent, random, stem, sweep, blade, bead }) {
  const reed = m.form === 'mauritianus'
  for (let i = 0; i < m.count; i++) {
    const q = i / m.count,
      a = phase + turn * i
    const root = polar(a, q * (reed ? 0.521 : 0.196))
    const height = 0.942 - 0.41 * q + 0.071 * random()
    const end = shift(root, polar(a, q * (reed ? 0.152 : 0.298), height), 1)
    stem(root, end, reed ? 0.009 : 0.006, reed ? 0.005 : 0.004, base)
    if (!reed) {
      for (let j = 0; j < 17; j++) {
        const angle = a + turn * j
        blade(end, angle, m.width * (0.841 + 0.2 * random()), 0.038 + 0.097 * random(), 0.012, base, {
          power: 0.664,
          flare: -0.876,
          arch: 0.04,
          flutter: true,
        })
        if (j % 2) continue
        const tip = shift(end, polar(angle, 0.059, 0.053 + 0.021 * random()), 1)
        stem(end, tip, 0.002, 0.002, base)
        for (let s = 0; s < 4; s++)
          bead(shift(tip, polar(s * turn), 0.008), 0.0038, 0.014, accent, {
            axis: polar(s * turn, 1, 0.92).normalize(),
            rows: 3,
            cols: 4,
          })
      }
    } else {
      for (let j = 0; j < 9; j++) {
        const foot = mix(root, end, 0.152 + j * 0.084)
        blade(
          foot,
          a + j * pi + 0.366 * random(),
          m.width * (1 - 0.041 * j),
          0.018 + j * 0.014,
          0.021,
          base,
          { arch: 0.072, flutter: true, twist: 0.48 * random(), flare: -0.628 },
        )
      }
      const path = (t) => shift(end, polar(a, t * t * 0.123, t * 0.178), 1)
      sweep(path, (t) => 0.003 * (1 - t), accent, { rows: 9, cols: 4 })
      for (let j = 0; j < 34; j++) {
        const q = j / 34
        blade(path(q), a + j * turn, 0.061 * (1 - 0.57 * q), 0.058, 0.009, accent, {
          rows: 5,
          cols: 2,
          arch: 0.018,
          flutter: true,
          flare: 0.35,
          twist: 1.71 * random(),
        })
      }
    }
  }
}

export const wetlandForms = {
  lacePlant: lace,
  mauritianus: banks,
  umbrellaSedge: banks,
}
