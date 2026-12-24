import { Color, Vector3 } from 'three'
import { surfaces } from './surfaces.js'

// Branch tips exist even before leaf-out and after abscission. Sample a bounded
// subset without consuming either the wood or foliage random stream.
export function seasonalClusters(batch, p, tips) {
  const s = p.season, id = s.woodyId
  const grids = [], mounts = []
  const { tube, bead, blade } = surfaces(batch, { height: 1 }, grids)
  const first = batch.count
  const up = new Vector3(0, 1, 0), twig = new Color('#75422a')
  const scale = Math.min(.26, p.height * .064)
  const spike = id === 1461
  const n = Math.min(tips.length, spike ? 48 : 160)
  for (let i = 0; i < n; i++) {
    const { base, branch } = tips[Math.floor(i * tips.length / n)]
    mounts.push({ branch, start: batch.count, gridStart: grids.length })
    // Witch-hazel can carry last year's capsules beside new ribbons.
    const bloom = s.flowerOpen && (!s.seedFrac || i % 4 !== 0)
    const colour = new Color(bloom ? (id === 1527 ? '#eeeae0' : s.flower) : s.fruit)
    const size = scale * (.8 + .2 * Math.cos(i))
    const ripe = id === 1525 && s.day >= 244 && s.day <= 304
    const rise = spike ? 1.45 : id === 1702 ? -.24 : bloom ? .83 : -.65
    const tip = base.clone().addScaledVector(up, rise * size)
    tube(base, tip, size * .035, size * .02, twig, 4)
    if (id === 1522 && bloom) {
      colour.set('#ffdf13').multiplyScalar(1.55)
      const ribbon = size * (.65 + .85 * s.flowerOpen)
      for (let j = 0; j < 8; j++) {
        const a = i + j * 2.4
        blade(tip, up, new Vector3(Math.sin(a), 0, Math.cos(a)), ribbon * .79, ribbon * .105,
          ribbon * Math.sin(j) * .35, .16 * ribbon, colour, { torsion: 1.7, cols: 2 })
      }
      continue
    }
    if (id === 1704 || id === 1720) {
      if (bloom) {
        const r = size * .145 * (.25 + .75 * s.flowerOpen)
        for (let j = 0; j < 5; j++) {
          const a = i + j * 2 * Math.PI / 5
          const petal = tip.clone().add(new Vector3(Math.cos(a) * r, r * .2, Math.sin(a) * r))
          bead(petal, up, r * .8, r * .23, colour, 6, 3)
        }
        bead(tip, up, r * .5, r * .43, new Color('#d9a642'), 6, 3)
      } else {
        const r = size * (id === 1704 ? .27 : .14) * (.6 + .4 * s.seedFrac)
        bead(tip, up, r, r * 1.21, colour, 9, 6, 'apple')
      }
      continue
    }
    if (id === 1702 || id === 1527 || id === 1528 || id === 1462 || id === 1741 || id === 1742) {
      for (let j = 0; j < 7; j++) {
        const q = base.clone().lerp(tip, (j + 1) / 7)
        const r = size * (id === 1702 ? (bloom ? .023 : .047) : id === 1527 ? .13 : id === 1741 ? .058 : .095)
        bead(q, up, r, r * 1.24, colour, 6, 4)
      }
      continue
    }
    const count = spike ? 25 : id === 1458 || ripe ? 13 : 6
    for (let j = 0; j < count; j++) {
      const a = i + j * 2.4, t = j / count
      const reach = size * (spike ? .23 * (1 - t) : .4 * Math.sqrt(t))
      const foot = spike ? base.clone().lerp(tip, t) : tip
      const q = foot.clone().add(new Vector3(Math.cos(a) * reach, size * .14 * (1 - t), Math.sin(a) * reach))
      tube(foot, q, size * .016, size * .009, twig, 3)
      const r = size * (spike ? .17 - .074 * t : bloom ? .145 : ripe ? .19 : .126)
      bead(q, up, r, r * (id === 1526 && bloom ? 3 : 1.1), colour, 5, 3)
    }
  }
  batch.uv.fill(.25, first * 2, batch.count * 2)
  return { first, grids, mounts }
}
