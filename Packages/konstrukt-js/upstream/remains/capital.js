import { abacus, bellRadius } from '../classical/orders.js'
import { moulding, shaft } from '../classical/moulding.js'
import { random, tau, xyz } from '../crossings/geometry.js'
import { measure } from '../river/parts.js'
import { noise3 } from '../ruin/index.js'
import { mortises } from './reuse.js'
import { fracture } from './fracture.js'
import { foliage } from './foliage.js'
import { boss, clampShape, heart, limestone, mix, pale, pierced, recess, rectangle, runnel, samples, settle, shade, survey } from './stone.js'

export const capitalLimits = [5, 7]

function neckCut(seed) {
  const field = fracture(seed, [
    [-.65,.679,.38,.42,.071], [-.481,-.636,.469,.358,.088,-.44],
    [.752,.312,.496,.352,.075,-.18], [.286,-.3,.24,.209,.045],
    [-.28,.157,.246,.32,.067,.34]
  ], .026)
  function height(x,z) {
    const cut = -.449 + .024 * x + .012 * Math.tanh(14 * (x - .37 * z + .34)) + field.loss(x,z)
    return mix(-.409, cut, Math.min(1, Math.max(0, 9 * (Math.hypot(x,z) - .136))))
  }
  return { field, height }
}

// The neck keeps the astragal of the standing order. Cut all the way
// up to the flutes, leaving a flat lead bed round the dowel.
function neck(f, cut) {
  const { point, density } = f, count = 24 * density(8, 4, 2)
  const flutes = samples(count, i => {
    const a = i * tau / count, flute = Math.abs(Math.sin(12 * a)) ** .63
    return [Math.sin(a), Math.cos(a), flute]
  })
  const ring = fn => flutes.map(([x,z,v]) => {
    const [r, h, tone] = fn(v)
    return shade(point(r * x, h, r * z), tone)
  })
  const rim = flutes.map(([x,z,v]) => [x * (.984 - .062 * v), z * (.984 - .062 * v)])
  const face = (x,z) => point(x,cut.height(x,z),z), holes = []
  recess(f, holes, 'dowel', face, rectangle(0,0,.166,.166), f.y.clone().multiplyScalar(.204 * f.scale))
  const part = f.add('broken-neck', limestone, c => {
    const toe = rim.map(([x,z]) => face(x,z))
    const shaftEnd = ring(v => [1 - .056 * v, -.278, 1 - .31 * v])
    c.grid([toe, shaftEnd, ring(v => [1, -.24, .81 + .16 * v])], { loop: true })
    const lip = shaft(1, 1.1, { taper: 1 }).slice(-9)
    const profile = lip.filter((_, i) => i < 3 || !(i % density(1, 2, 3)) || i === lip.length - 1)
    c.grid(profile.map(([r, y]) => ring(() => [r, y - 1.1, y === 1.1 ? .78 : 1])), { loop: true })
    const joint = ring(() => [1.04,0,.78]), center = point(0,0,0)
    for (let i=0; i<count; i++) c.triangle(center, joint[i], joint[(i+1)%count], f.y, .803)
    pierced(c, rim, face, f.y.clone().negate(), holes, .947, { field: cut.field, step: density(.041,.074,.16) })
  })
  f.fragment.breaks.push({ id: part.id, age: 'old', position: xyz(face(...rim[0])) })
}

function kalathos(f) {
  const { density, point } = f, n = density(88, 52, 28)
  const sections = [[.982, 0], [.98, .015], ...samples(density(13, 8, 4), i => {
    const h = .073 + 1.825 * i / (density(13, 8, 4) - 1)
    return [bellRadius(h / 2.3), h]
  }), [1.151,1.934], [1.167,1.968], [1.213,1.985], [1.215,2.0]]
  f.add('bell', heart, c => c.grid(sections.map(([r, h]) => samples(n, i => {
    const a = i * tau / n
    return shade(point(r * Math.sin(a), h, r * Math.cos(a)), .669 + .143 * Math.cos(a * 8 + .73 * h))
  })), { loop: true }))
}

// The cyma still follows the hollow of the order at the flowers.
// Above it the thick fascia spreads to a much straighter bearing edge.
const heel = 2.347, arris = 2.4, table = 2.43, bed = 2.395
function hollow(y) {
  const t = Math.max(0, Math.min(1, (y - 2.244) / .092))
  return .12 - .093 * t * t * (3 - 2 * t)
}

// Intersect the actual parabolic hollow with the break, independently
// of the number of chords in a course. The diagonal coordinates u,d
// are measured along and normal to the missing corner respectively.
function slab(f) {
  const { density, seed, point } = f, count = density(24, 16, 8)
  const limit = 2.096 + random(seed + 12) * .145
  const depth = y => limit + .024 * Math.sin(17 * y + seed) + .032 * (noise3(y*13,1,seed) - .5)
  function course(r, y) {
    const h = hollow(y), k = h / .92 ** 2, t = (Math.sqrt(1 + 4*k*(depth(y)/r - 1 + h)) - 1) / (2*k)
    const ring = abacus(r, h, .16, count)
    for (let i=0; i<count/2; i++) {
      const x = t * (1 - 2*i/count), z = 1 - h + k*x*x
      ring[i] = [-r*x,r*z]
      ring[ring.length-1-i] = [-r*z,r*x]
    }
    return ring
  }
  const carved = moulding([1.418,2.0], ['reversa',1.46,2.073], [1.463,2.154],
    ['ovolo',1.507,2.225], [1.521,2.229], [1.521,2.25], [1.512,2.257],
    [1.529,2.325], [1.55,heel], [1.55,arris], [1.516,table],
    [1.429,table], [1.408,2.421], [1.389,bed])
  const profile = carved.filter((_, i) => i === 0 || i === 9 || i === 10 || i >= 16 || !(i % density(2, 4, 9)))
  const rings = profile.map(([r,y]) => course(r,y))
  const bruises = fracture(seed + 47, [
    [.117,1.493,.322,.127,.057,-.159], [.392,1.477,.19,.132,.029],
    [-1.491,-.54,.173,.299,.043,.304], [.924,-1.54,.213,.137,.054]
  ])
  const divisions = density(32, 18, 8)
  const field = fracture(seed + 12, [
    [-.18,2.038,.226,.194,.121,-.33], [.026,2.419,.202,.176,.088],
    [.203,2.205,.134,.211,.098,.39], [.087,2.012,.11,.128,.077]
  ], .032)
  const seam = rings.map((row,i) => [(row[0][0]+row[0][1])*Math.SQRT1_2, profile[i][1]])
  const throat = Math.min(...seam.map(([u]) => u))
  function corner(u, y) {
    const d = depth(y)*Math.SQRT1_2 - field.loss(u,y) * Math.max(0,Math.min(1, (throat - Math.abs(u))*9))
    return [(u-d)*Math.SQRT1_2, (u+d)*Math.SQRT1_2]
  }
  const ends = i => samples(divisions - 1, j => [(2*(j+1)/divisions-1)*seam.at(i)[0], seam.at(i)[1]])
  const fractureRim = [...ends(0), ...seam, ...ends(-1).reverse(), ...seam.map(([u,y]) => [-u,y]).reverse()]
  const cap = i => [...rings.at(i), ...ends(i).map(([u,y]) => corner(u,y))]
  const face = (x, z) => point(x, bed, z), holes = []
  const drill = (kind, shape, d) => recess(f, holes, kind, face, shape, f.y.clone().multiplyScalar(-d))
  drill('dowel', rectangle(0, 0, .185, .185), .276)
  for (const sign of [-1, 1]) {
    drill('clamp', clampShape(-.363, sign * .829), .11)
    const n = density(17, 12, 6)
    const run = samples(n, i => {
      const t = i / (n - 1)
      return [-.082 + (sign > 0 ? 1.117 : .86) * t, sign * (.859 + .043 * Math.sin(t * 3.32) +
        .024 * noise3(seed + sign, t * 9.11, 0))]
    })
    runnel(f, holes, face, f.y, run, .022, .026)
    boss(f, face, f.y, -.994, sign * .573, .326, .352, sign < 0 ? .233 : .143)
  }
  const mount = mortises(f, holes, face, [.225, 0], [0, 1/f.scale], [1/(f.scale * f.x.y), 0], f.u)
  const part = f.add('abacus', pale, c => {
    // Chips across the outer arris stop short of the recessed table
    // and the load-bearing edge in the ground.
    const band = rings.map((row, i) => row.map(([x,z]) => {
      const [r,y] = profile[i]
      const loss = y > heel && r > 1.43 ? bruises.loss(x,z) * (y-heel)/(table-heel) : 0
      return shade(point(x,y-loss,z), loss ? 1.081 : 1)
    }))
    for (let i = 1; i < band.length; i++) {
      const y = profile[i][1]
      const tone = y === bed ? .646 : i === 1 || y === 2.257 ? .762 : y === table || y === heel ? 1.045 : .942
      c.grid([band[i - 1], band[i]], { tone })
    }
    const torn = (u,y) => {
      const [x,z] = corner(u,y)
      return point(x,y,z)
    }
    pierced(c, fractureRim, torn, f.z.clone().sub(f.x), [], 1.046,
      { field, step: density(.038,.067,.129) })
    pierced(c, cap(-1), face, f.y, holes, .947, {
      field: fracture(seed, []), step: density(.079,.139,.24),
      lichen: [[.754,.931,.108],[.681,1.052,.051],[-.636,-1.231,.068]]
    })
    pierced(c, cap(0), (x, z) => point(x, 2, z), f.y.clone().negate(), [], .71,
      { field: fracture(seed, []), step: density(.19,.331,.542) })
  })
  mount?.(part)
  f.fragment.breaks.push({ id: part.id, age: 'fresh', position: xyz(face(...corner(0,bed))) })
}

export function buildCapital(kind, points, o, heightAt) {
  const s = survey(kind, points, o, heightAt, capitalLimits, 71)
  const tilt = measure(o.tilt, 'tilt', 55, 74, 65), rad = tilt * Math.PI / 180
  const top = arris * Math.cos(rad) + 1.55 * Math.sin(rad)
  const side = heel * Math.cos(rad) - 1.55 * Math.sin(rad)
  const scale = s.length / (top - side - .125), cut = neckCut(s.seed)
  const probes = samples(24, i => {
    const a = tau * i / 24, x = .984 * Math.sin(a), z = .984 * Math.cos(a)
    return [x, cut.height(x,z), z]
  })
  // Survey the centre as well as both wings, on both arrises and
  // the bevel. These witnesses are vertices at every resolution.
  for (const [r,y] of [[1.55,heel],[1.55,arris],[1.516,table]]) {
    for (const t of [-1,-.5,0,.5,1]) {
      const x = r * (1 - hollow(y) * (1 - t*t)), z = .92 * r * t
      probes.push([x,y,z,'abacus',.018])
    }
  }
  const foot = Math.min(...probes.map(([x, y]) => y * Math.cos(rad) - x * Math.sin(rad)))
  const f = settle(s, tilt, scale, probes, (top - foot) * scale - s.length, -.93 * scale)
  neck(f, cut)
  kalathos(f)
  foliage(f)
  slab(f)
  return f.compile()
}
