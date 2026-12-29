// Turn a section around a local axis. The first coordinate is axial travel.
export function turn(s, mat, at, profile, segments) {
  const tau = 2 * Math.PI
  const p = ([d, r], i) => at(d, Math.cos(tau * i / segments) * r, Math.sin(tau * i / segments) * r)
  for (let k = 1; k < profile.length; k++) {
    const a = profile[k - 1], b = profile[k]
    for (let i = 0; i < segments; i++) {
      const t = i / segments, u = (i + 1) / segments
      const P = [p(a, i), p(a, i + 1), p(b, i + 1), p(b, i)]
      const uv = mat === 'door' ? P.map(([x, y, z]) => [x + z, y]) : [[t, a[0]], [u, a[0]], [u, b[0]], [t, b[0]]]
      s.quad(mat, P, uv)
    }
  }
}

export function battery(s, m, x, h, full) {
  const box = (mat, l, r, a, b, d, e) => s.box(mat, m, x + l, x + r, h + a, h + b, d, e)
  box('timber', -1.65, 1.65, -.02, .14, 4.3, 8.4)
  for (const sign of [-1, 1]) {
    const u = sign * .43
    box('timber', u - .12, u + .12, .48, .98, 4.52, 7.24)
    box('timber', u - .12, u + .12, .98, 1.32, 4.56, 6.05)
    if (full) for (const z of [4.92, 5.85, 6.78]) {
      box('iron', u - .136, u + .136, .46, z < 6 ? 1.33 : 1, z, z + .083)
      box('iron', u - .157, u + .157, .76, .84, z, z + .083)
    }
    if (!full) box('iron', u - .18, u + .18, .14, .48, 4.72, 7)
    if (full) for (const d of [4.85, 6.85]) {
      box('iron', -.84, .84, .45, .59, d - .07, d + .07)
      const wheel = (a, y, z) => m(x + u * 1.68 + a, h + .52 + y, d + z)
      turn(s, 'door', wheel, [[-.1, 0], [-.1, .37], [.1, .37], [.1, 0]], 12)
      turn(s, 'iron', wheel, [[-.11, .33], [-.11, .38], [.11, .38], [.11, .33]], 12)
      turn(s, 'iron', wheel, [[-.16, 0], [-.16, .131], [.16, .131], [.16, 0]], 8)
    }
  }
  box('iron', -.6, .6, 1.26, 1.43, 4.84, 5.02)
  if (full) {
    box('timber', -1.63, -.97, .14, .23, 6, 6.66)
    for (let k = 0; k < 3; k++) for (let i = 0; i < 3 - k; i++) for (let j = 0; j < 3 - k; j++) {
      const sphere = (d, u, v) => m(x - 1.5 + (i + k / 2) * .2 + u, h + .33 + k * .141 + v, 6.13 + (j + k / 2) * .2 + d)
      turn(s, 'iron', sphere, [[-.1, 0], [-.07, .07], [0, .1], [.07, .07], [.1, 0]], 7)
    }
  }
  const barrel = (d, u, y) => m(x + u, h + 1.41 + y + (5 - d) * .035, d)
  const profile = full ? [[1.82, .13], [1.32, .13], [1.32, .23], [1.42, .25], [1.68, .2],
    [3.64, .24], [3.65, .28], [3.76, .28], [3.78, .24], [5.36, .29], [5.38, .32], [5.48, .32],
    [5.5, .29], [5.73, .24], [5.88, .08], [6.04, .13], [6.16, 0]] : [[1.32, .2], [5.6, .3], [5.86, 0]]
  turn(s, 'iron', barrel, profile, full ? 12 : 7)
}
