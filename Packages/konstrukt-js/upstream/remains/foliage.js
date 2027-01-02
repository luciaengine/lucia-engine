import { CatmullRomCurve3, CubicBezierCurve3, ShapeUtils, Vector2 } from 'three'
import { acanthus, burial } from './acanthus.js'
import { random, tau, vec } from '../crossings/geometry.js'
import { heart, limestone, mix, pale, samples, shade } from './stone.js'

const polar = (a, r, h) => vec(Math.sin(a) * r, h, Math.cos(a) * r)
const tangent = a => vec(Math.cos(a), 0, -Math.sin(a))
const local = (f, p) => f.point(p.x, p.y, p.z)
const PI = Math.PI

// A carved ribbon winds in a plane. Its edge stands proud on both
// faces, leaving a continuous channel from the foot to the eye.
function ribbon(f, role, points, normal, width, thickness, section, color = limestone) {
  const rings = points.map((p, i) => {
    const along = points[Math.min(i + 1, points.length - 1)].clone().sub(points[Math.max(0, i - 1)]).normalize()
    const cross = normal.clone().cross(along).normalize()
    const front = along.clone().cross(cross)
    return section.map(([a, b, tone]) => shade(local(f,
      p.clone().addScaledVector(cross, width[i] * a).addScaledVector(front, thickness[i] * b)), tone))
  })
  f.add(role, color, c => {
    c.grid(rings, { loop: true })
    const cap = ShapeUtils.triangulateShape(section.map(([x, y])=>new Vector2(x, y)), [])
    for (const k of [0, -1]) {
      const rim = rings.at(k)
      for (const [i,j,l] of cap) c.triangle(rim[i], rim[k?j:l], rim[k?l:j])
    }
  })
}

function scroll(f, a, side) {
  const corner = !side, { density } = f
  const reach = corner ? .295 : .206, radius = corner ? 1.625 : .298
  const level = corner ? 1.733 : 1.748
  const plane = corner ? tangent(a) : polar(a, 1, 0)
  const at = (x, y, d) => corner ? polar(a, x, y) : polar(a, d, y).addScaledVector(tangent(a), side * x)
  const stem = corner ? [at(1.02, 1.08), at(1.19, 1.51), at(1.288, 1.692)] :
    [at(.44, 1.04, .847), at(.52, 1.44, 1.078), at(.531, 1.63, 1.185)]
  const arc = density(35, 24, 15), turns = 8.51
  const coil = samples(arc + 1, i => {
    const t = i / arc, theta = corner ? 2.674 - t * turns : .236 + t * turns
    const r = reach * (1 - .871 * t)
    return at(radius + Math.cos(theta) * r, level + r * Math.sin(theta), 1.229)
  })
  const foot = new CatmullRomCurve3([...stem, coil[0]]).getPoints(density(9, 6, 3)).slice(0, -1)
  const points = [...foot, ...coil], factor = corner ? 1 : .686
  const w = points.map((_, i) => factor * (i < foot.length ? mix(.12, .09, i / foot.length) :
    mix(.089, .031, (i - foot.length) / arc)))
  const depth = points.map((_, i) => (corner ? .172 : .11) * (1 - .26 * i / points.length))
  const section = density([[.776,0,.54],[1,.49,1.03],[.957,.878,.96],[.787,1,1.18],[.556,.921,.96],
    [.463,.616,.53],[0,.59,.56],[-.474,.631,.53],[-.646,.966,1.02],[-.887,.965,1.1],[-1,.61,.931]],
    [[.824,0,.67],[1,.71,.99],[.807,1,1.12],[0,.628,.52],[-.742,.978,1.07],[-1,.58,.86]],
    [[.935,0,.78],[.747,1,1.06],[0,.752,.62],[-.73,1,.94]])
  const profile = [...section, ...section.map(([x, y, t]) => [-x, -y, t])]
  ribbon(f, corner ? 'corner-volute' : 'helix', points, plane, w, depth, profile, pale)
}

function stalk(f, a, side) {
  const T = tangent(a), P = (x, y, d) => polar(a, d, y).addScaledVector(T, side * x)
  const pts = [P(.416,.72,.865), P(.493,1.02,.985), P(.587,1.26,1.063), P(.624,1.392,1.092)]
  const w = [.077,.091,.119,.137]
  const stem = new CatmullRomCurve3(pts), tiers = [.04,.21,.56,.816,.865,.909,.98,1]
  const n = f.density(24,16,8)
  const faceted = samples(n, i => {
    const a = i * tau / n, r = i % 2 ? .871 : 1
    return [r * Math.cos(a), r * Math.sin(a), i % 2 ? .76 : 1.02]
  })
  const radii = tiers.map((t, i) => mix(w[0], w[3], t) * [1,1,1,.988,1.14,1.18,1.16,.94][i])
  ribbon(f, 'cauliculus', tiers.map(t => stem.getPoint(t)), T, radii, radii, faceted)
  for (const [j, end] of [P(.474,1.604,1.176), P(.928,1.556,1.055)].entries()) {
    const line = new CubicBezierCurve3(pts[2], P(j ? .667 : .613,1.431,1.123),
      P(j ? .83 : .548,1.543,1.159), end)
    const guide = line.getPoints(f.density(10,6,4))
    const breadth = guide.map((_, i) => {
      const s = i / (guide.length - 1)
      return .081 - .061 * s + .051 * Math.sin(PI * s)
    })
    const profile = f.density(12,8,5)
    ribbon(f, 'calyx', guide, polar(a, 1, 0), breadth, breadth.map(w => w * .5),
      samples(profile, i => {
        const t = i * tau / profile
        return [Math.cos(t), Math.sin(t) * (i % 2 ? 1.142 : .86), i % 2 ? 1.02 : .68]
      }), heart)
  }
}

// A lobed boss grows out of the abacus at the head of the central
// stalk. Deep channels divide the petals around a turned button.
function flower(f, a) {
  const T = tangent(a), count = f.density(72, 40, 24)
  const at = (x, h, r) => local(f, polar(a, r, 2.101 + h).addScaledVector(T, x))
  const stalk = [[1.474,1.024],[1.592,1.128],[1.813,1.151],[1.92,1.245],[2.011,1.367]]
  const stem = stalk.map(([y, r]) => polar(a, r, y)), width = [.059,.045,.032,.049,.083]
  ribbon(f, 'flower-stem', stem, T, width, width,
    samples(f.density(12, 8, 5), (i) => {
      const t = i * tau / f.density(12, 8, 5)
      return [Math.cos(t), Math.sin(t), i % 2 ? .924 : .717]
    }))
  f.add('abacus-flower', pale, c => {
    const sections = [[.128,1.207,0,.68],[.147,1.333,.36,.71],[.186,1.384,1,.97],
      [.179,1.411,1,1.07],[.122,1.448,.776,.871],[.075,1.423,.49,.678],[.059,1.442,0,.776],
      [.064,1.479,0,1.031],[.043,1.504,0,1.127],[.024,1.491,0,.826],[0,1.495,0,.821]]
    const grid = sections.filter((_, i) => f.m.plan.detail !== 'low' || ![1,4,6,9].includes(i))
    c.grid(grid.map(([r, z, k, tone]) => samples(count, i => {
      const q = tau * i / count, t = q + .443 * r, lobe = Math.cos(8 * t) * .5 + .5
      const d = r * (1 - k * .36 * (1 - lobe ** .42))
      const face = z + k * (.047 * lobe ** .57 - .044 * lobe ** 7)
      return shade(at(d * Math.cos(q), d * Math.sin(q), face), tone * (1 - .48 * k * (1 - lobe)))
    })), { loop: true })
  })
}

// Pieces of the crushed tips lie in the lee of the stone. Each is a
// split wedge with its broad face down and a few millimetres in the soil.
function chips(f, leaves) {
  const n = f.density(9,7,5)
  leaves.slice(0,6).forEach(({ order, a, crush }, k) => {
    const key = f.seed + 613 * k, side = Math.sign(Math.cos(a)) || (k % 2 ? 1 : -1)
    const foot = f.point(1.32 * Math.sin(a), .9 + .5 * random(key + 4) + .2 * (order ? 1 : 0), side * (1.12 + .5 * random(key)))
    const size = f.scale * (.045 + .055 * random(key + 9)), turn = tau * random(key + 2)
    foot.y = f.ground(foot.x,foot.z)
    f.add('leaf-chip', pale, c => {
      const ring = (r, h, tone) => samples(n, i => {
        const t = i * tau / n, q = r * (.8 + .4 * random(key + 41 * i))
        const x = 1.5 * q * Math.cos(t), z = q * Math.sin(t)
        return shade(vec(foot.x + size * (x * Math.cos(turn) + z * Math.sin(turn)), foot.y + size * (h + .24 * x * (h > 0 ? 1 : 0)),
          foot.z + size * (z * Math.cos(turn) - x * Math.sin(turn))), tone)
      })
      const rows = [ring(.86,-.2,.6), ring(1,.12,.82), ring(.76,.46,1.06)]
      c.grid(rows, { loop: true, flat: true, reverse: true })
      for (const [row, h, up] of [[rows[0],-.2,-1],[rows[2],.5,1]]) {
        const centre = shade(vec(foot.x,foot.y + size * h,foot.z), 1.1)
        for (let i = 0; i < n; i++) c.triangle(centre,row[i],row[(i+1)%n],vec(0,up,0))
      }
    }, { crush })
  })
}

export function foliage(f) {
  const leaves = samples(16, k => {
    const order = k % 2 ? 1 + (k >> 1) % 2 : 0, a = ((k >> 1) + (order ? 0 : .5)) * PI / 4
    return { order, a, seed: f.seed + (k >> 1) * (order ? 919 : 311) + (order ? 199 : 0), reach: burial(f,order,a) }
  })
  // The buried tips have been crushed against the ground. Two or three
  // others have snapped off since then, never next to each other.
  const free = leaves.map((leaf, i) => [random(f.seed + 57 + 41 * i), leaf]).filter(([,p]) => p.reach === 1)
    .sort(([a],[b]) => a - b).map(([,p]) => p)
  const lost = []
  for (const leaf of free) {
    if (lost.length === 2 + Number(random(f.seed + 91) > .45)) break
    if (lost.every(p => Math.cos(p.a - leaf.a) < .75)) lost.push(leaf)
  }
  const crushed = []
  for (const leaf of leaves) {
    const { order, a, seed, reach } = leaf, crush = reach < 1 ? Math.max(.34, Math.min(.56, reach - .02)) : 1
    if (crush < 1) crushed.push({ order, a, crush })
    acanthus(f, order, a, seed, { broken: lost.includes(leaf), crush })
  }
  chips(f, crushed)
  for (let k = 0; k < 4; k++) {
    const a = k * PI / 2
    scroll(f, a + PI / 4, 0)
    for (const side of [-1, 1]) {
      scroll(f, a, side)
      stalk(f, a, side)
    }
    flower(f, a)
  }
}
