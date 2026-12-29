import { counts, measures } from '../limits.js'
import { Vector3 } from 'three'

const tau = Math.PI * 2, mix = (a, b, t) => a + (b - a) * t, soft = t => t * t * (3 - 2 * t), clamp = t => Math.min(1, Math.max(0, t))
/** Even draws from 0 to 1 for whole numbers. */
export const draw = (a, b = 0) => { let h = Math.imul(a + 374761393, 668265263) ^ Math.imul(b + 982451653, 1274126177); h = Math.imul(h ^ h >>> 13, 1274126177); return ((h ^ h >>> 16) >>> 0) / 4294967296 }

/**
 * Curtain of heavy cloth between s0 and s1, from y0 up to y1: close pleats at the heading that open into deep, uneven folds.
 * `fullness` is the width of the cloth in widths of the opening. `border` is the width of a woven border, `edges` where it runs:
 * any of 'left', 'right' and 'hem'. `tie` = { y, width, side } holds the cloth at a height and draws it to one side.
 * `fringe` is the length of threads below the hem, on the zone `fringeZone`; `ruffle` the height of a gathered frill that stands above y1.
 * U and V count metres on the cloth, on the border across and along it. Cloth is a single sheet: use a material with two sides.
 */
export function drapery(mesh, frame, s0, s1, y0, y1, { folds = Math.max(2, Math.round((s1 - s0) / .16)), depth = .09, d = 0, fullness = 2.1, zone = 'drape', border = 0, borderZone = zone, edges = ['left', 'right', 'hem'], tie = null, fringe = 0, fringeZone = borderZone, ruffle = 0, ruffleZone = borderZone, seed = 1, rows = 12, detail = 10 } = {}) {
  counts({ folds, rows, detail }, 1, 1024)
  measures({ depth, d, fullness, border, fringe, ruffle })
  if (!(s1 > s0 && y1 > y0)) throw new RangeError('drapery needs a width and a height')
  if (!(folds >= 1 && rows >= 2 && detail >= 4)) throw new RangeError('drapery needs at least one fold, two rows and four steps a fold')
  const W = s1 - s0, H = y1 - y0, wide = W * fullness, has = e => border > 0 && edges.includes(e), bt = Math.min(.45, border / wide), bh = Math.min(.45, border / H)
  const fh = Math.min(.45, fringe / H)
  // Columns run along the cloth, rows up. The seams of the border get a line of their own.
  const lines = (n, cuts) => [...Array.from({ length: n + 1 }, (_, i) => i / n).filter(t => t === 0 || t === 1 || cuts.every(c => Math.abs(t - c) > .4 / n)), ...cuts].sort((a, b) => a - b)
  const us = lines(Math.round(folds * detail), [...has('left') ? [bt] : [], ...has('right') ? [1 - bt] : []]), vs = lines(rows, [...fh ? [fh] : [], ...has('hem') ? [fh + bh] : []])
  const lump = (x, k) => { const i = Math.floor(x), f = soft(x - i); return mix(draw(i, seed * 31 + k), draw(i + 1, seed * 31 + k), f) - .5 }
  const span = h => { // left and right edge at a height
    if (!tie) return [0, W]
    const t = clamp((tie.y - y0) / H), at = tie.side === 'right' ? W - tie.width : 0, k = h > t ? soft(clamp((h - t) / (1 - t))) ** .8 : .3 * soft(clamp((t - h) / Math.max(t, .01))), w = Math.min(W, tie.width)
    return [mix(at, 0, k), mix(at + w, W, k)]
  }
  const point = (u, h) => {
    const p = (u + .9 * lump(u * folds * .5, 1) / folds) * folds + lump(h * 1.7, 2) * .3, open = .4 + .6 * (1 - h) ** .7, [a, b] = span(h), tight = Math.min(1.5, W / (b - a)), size = .8 + .75 * lump(p + .5, 3)
    // The cloth swings back under itself, as wide folds do.
    const s = mix(a, b, clamp(u + .5 * open / tight ** 3 * Math.sin(2 * tau * p) / (2 * tau * folds) * Math.min(1, 6 * u, 6 * (1 - u))))
    const z = d + depth * (1 + open * Math.min(1.25, tight) * size * Math.cos(tau * p) * .86 + .18 * lump(u * 3 + h * 2, 4))
    return frame.at(s0 + s, y0 + H * h, z)
  }
  const grid = us.map(u => vs.map(h => point(u, h))), e1 = new Vector3(), e2 = new Vector3(), n = us.length - 1, m = vs.length - 1
  const normals = grid.map((c, i) => c.map((_, j) => e1.subVectors(grid[Math.min(n, i + 1)][j], grid[Math.max(0, i - 1)][j]).cross(e2.subVectors(grid[i][Math.min(m, j + 1)], grid[i][Math.max(0, j - 1)])).clone().normalize()))
  for (let i = 0; i < n; i++) for (let j = 0; j < m; j++) {
    const mu = (us[i] + us[i + 1]) / 2, mv = (vs[j] + vs[j + 1]) / 2, tail = mv < fh, left = !tail && has('left') && mu < bt, right = !tail && has('right') && mu > 1 - bt, hem = !tail && !left && !right && has('hem') && mv < fh + bh
    const uv = (a, b) => { const x = us[a] * wide, y = vs[b] * H; return left ? [x, y] : right ? [wide - x, y] : hem ? [y - fringe, x] : [x, y] }, q = [[i, j], [i + 1, j], [i + 1, j + 1], [i, j + 1]]
    for (const t of [[0, 1, 2], [0, 2, 3]]) mesh.tri(tail ? fringeZone : left || right || hem ? borderZone : zone, t.map(k => grid[q[k][0]][q[k][1]]), t.map(k => normals[q[k][0]][q[k][1]]), t.map(k => uv(...q[k])))
  }
  if (ruffle) { // small frills above the heading, three to a fold
    const k = Math.round(folds * 3 * 6), base = u => { const x = u * n, i = Math.min(n - 1, Math.floor(x)); return grid[i][m].clone().lerp(grid[i + 1][m], x - i) }
    const o = frame.at(0, 0, 1).sub(frame.at(0, 0, 0)), rings = Array.from({ length: k + 1 }, (_, i) => { const u = i / k, a = Math.cos(tau * u * folds * 3 + lump(u * folds * 2, 6)), b = base(u); return [[-.018, .12], [0, .2], [.4, .75], [1, 1.1]].map(([h, w]) => { const p = b.clone().addScaledVector(o, depth * .28 * (a * w + (h > 0 ? .3 : .55))); p.y = y0 + H + (h < 0 ? h : ruffle * h * (.9 + .25 * lump(u * folds * 3, 7))); return p }) })
    mesh.loft(rings, ruffleZone, { crease: 80 })
  }
  if (tie) { const [a, b] = span(clamp((tie.y - y0) / H)), h = tie.y, r = depth * 1.15; mesh.loft(Array.from({ length: 13 }, (_, i) => { const g = Math.PI * i / 12, s = s0 + mix(a, b, .5 - .56 * Math.cos(g)), z = d + depth * .9 + r * 1.35 * Math.sin(g); return [-.03, -.02, .02, .03].map((y, k) => frame.at(s, h + y + .03 * Math.sin(g), z + (k % 3 ? .008 : 0))) }), borderZone, { crease: 60 }) }
  return mesh
}
