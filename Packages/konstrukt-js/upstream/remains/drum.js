import { shaft } from '../classical/moulding.js'
import { random, tau, xyz } from '../crossings/geometry.js'
import { fracture } from './fracture.js'
import { mortises } from './reuse.js'
import { boss, clampShape, limestone, mix, pierced, recess, rectangle, runnel, samples, settle, shade, survey } from './stone.js'

export const drumLimits = [4, 7]

// The upper bed is still true between the lifting bosses. Remove only
// the flakes struck from the rim. The fallen drum exposes a second,
// through-going fracture below the flutes.
function dress(f, height, standing) {
  const { seed, density } = f, divisions = density(10, 6, 4)
  const angle = .18 + .51 * random(seed + 13)
  const flakes = [
    [angle, .938, .182, .336, .173], [angle - .302, .96, .128, .163, .092],
    [angle + .418, .975, .116, .096, .075], [angle + 1.56, .959, .174, .259, .114],
    [angle + 3.024, .936, .163, .374, .194], [angle + 4.74, .968, .119, .216, .091],
    ...samples(16, i => {
      const t = i * tau / 16 + .247 * random(seed + 24 * i), r = .041 + .054 * random(seed + i)
      return [t, .977, r, r * 1.4, r * .48]
    })
  ]
  const upper = fracture(seed, flakes.map(([a, r, w, l, d]) =>
    [r * Math.sin(a), r * Math.cos(a), w, l, d, Math.PI / 2 - a]))
  const lower = fracture(seed + 53, [
    [-.72,.34,.482,.389,.128,-.63], [.37,.71,.582,.39,.188,.18],
    [.62,-.52,.451,.667,.125,.6], [-.24,-.81,.53,.327,.11,-.21],
    [-.1,.28,.24,.199,.071,-.79], [-.384,.84,.231,.244,.092]
  ], .031)
  const top = (x, z) => height - upper.loss(x, z) * Math.max(0, Math.min(1, (Math.hypot(x, z) - .74) * 20))
  const base = standing ? () => 0 : (x, z) =>
    .087 + .031 * x - .022 * z + .035 * Math.tanh(14 * (x + .19 * z - .209)) + lower.loss(x, z)
  const profile = shaft(1, height, { taper: .981 }).slice(2, 16)
  const probes = []
  const columns = samples(24 * divisions, i => {
    const a = i / divisions * tau / 24, t = i % divisions / divisions
    const light = Math.max(0, Math.sin(Math.PI * t) - .103) ** .68
    const x = Math.sin(a), z = Math.cos(a)
    const radius = r => r - .081 * light
    const lo = radius(profile[0][0]), hi = radius(profile.at(-1)[0])
    const lower = [lo * x, lo * z], upper = [hi * x, hi * z]
    const y0 = base(...lower), y1 = top(...upper)
    if (!t) {
      probes.push([lower[0], y0, lower[1]])
      if (!standing) probes.push([upper[0], y1, upper[1]])
    }
    return { x, z, lower, upper, y0, y1, light }
  })
  return { columns, probes, profile, top, base, upper, lower }
}

export function buildDrum(kind, points, o, heightAt) {
  const s = survey(kind, points, o, heightAt, drumLimits, 43)
  const pose = o.pose ?? 'standing', standing = pose === 'standing'
  if (!standing && pose !== 'fallen') throw new RangeError('Choose a standing or fallen drum.')
  const scale = s.length / 2, h = (standing ? 1.53 : 1.082) + .126 * random(s.seed + 17)
  const tilt = standing ? 0 : 79 + Math.floor(9 * random(s.seed + 91))
  const { columns, probes, profile, top, base, upper, lower } = dress(s, h, standing)
  const f = settle(s, tilt, scale, probes, (standing ? .24 : .223) * scale, standing ? 0 : -h * scale / 2)
  f.fragment.pose = pose
  const { point, density } = f
  const map = (x, z) => point(x, top(x, z), z), holes = []
  const drill = (kind, shape, d) => recess(f, holes, kind, map, shape, f.y.clone().multiplyScalar(-d))
  drill('dowel', rectangle(0, 0, .143, .143), .319)
  for (const sign of [-1, 1]) {
    drill('clamp', clampShape(-.134, sign * .565, .691), .092)
    const count = density(12, 8, 5)
    runnel(f, holes, map, f.y, samples(count, i => {
      const t = i / (count - 1)
      return [.05 + .42 * t, sign * (.566 + .019 * Math.sin(7.624 * t + sign) - .032 * t)]
    }), .011, .018)
  }
  const mount = mortises(f, holes, map, [standing ? .534 : .239, 0], [0, 1/scale],
    [(standing ? 1 : 1/f.x.y)/scale, 0], f.u, standing)
  const part = f.add('fluted-drum', limestone, c => {
    const stations = profile.map((_, i) => i)
      .filter(i => i === profile.length - 1 || i % density(1, 2, 5) === 0)
    // Each arris and hollow ends directly on the same cut as its bed.
    // The full flute section survives right up to that intersection.
    const grooves = stations.map(i => columns.map(({ x, z, y0, y1, light }) => {
      const t = i / (profile.length - 1), r = profile[i][0] - .081 * light
      const y = t === 1 ? y1 : mix(y0, y1, t)
      return shade(point(r * x, y, r * z), 1.08 - .263 * light + (t === 1 ? .052 : 0))
    }))
    c.grid(grooves, { loop: true })
    const step = density(.032, .055, .103)
    pierced(c, columns.map(p => p.upper), (x, z) => shade(map(x,z), top(x,z) < h - .002 ? .936 : 1),
      f.y, holes, .987, { field: upper, step, fine: (x, z) => Math.hypot(x,z) > .71,
        lichen: [[-.26,.642,.081], [-.153,.63,.033], [.358,-.466,.058]] })
    const back = f.y.clone().negate()
    pierced(c, columns.map(p => p.lower), (x, z) => point(x, base(x,z), z), back, [], standing ? .74 : .954,
      standing ? undefined : { field: lower, step })
  })
  const ribs = columns.filter((_, i) => i % (columns.length / 24) === 0)
  const chipped = ribs.reduce((a, b) => a.y1 < b.y1 ? a : b)
  const opposite = ribs.filter(p => p.x * chipped.x + p.z * chipped.z < 0)
  const old = opposite.reduce((a,b) => standing ? (a.y1 < b.y1 ? a : b) : (a.y0 > b.y0 ? a : b))
  f.fragment.breaks.push({ id: part.id, age: 'fresh', position: xyz(map(...chipped.upper)) },
    { id: part.id, age: 'old', position: xyz(standing ? map(...old.upper) : point(old.lower[0],old.y0,old.lower[1])) })
  for (const sign of [-1, 1]) boss(f, map, f.y, -.419, sign * .307, .22, .207, .173)
  mount?.(part)
  return f.compile()
}
