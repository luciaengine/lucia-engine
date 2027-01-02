import { moulding } from '../classical/moulding.js'
import { random, up, xyz } from '../crossings/geometry.js'
import { ashlar } from '../river/ashlar.js'
import { noise3 } from '../ruin/index.js'
import { box, frame } from '../workshop/mill-parts.js'
import { mortises } from './reuse.js'
import { fracture } from './fracture.js'
import { boss, clampShape, limestone, mix, pale, pierced, recess, rectangle, runnel, samples, settle, shade, survey } from './stone.js'

export const entablatureLimits = [6, 11]
const back = -.974, frieze = 1.016, dentilBed = 1.084

// The two pieces share the complete section, the line of fracture and
// the dentil pitch. Only the arrises have lost material independently.
function section(density) {
  const part = [[.9,0],[.946,.069],[.946,.493],[.979,.519],[.979,.779],[1.022,.804],[1.022,.942]]
  function band(profile, ...step) {
    const curve = moulding(part.at(-1), [profile, ...step])
    const stride = density(1, 2, 4)
    for (let i = stride; i < curve.length - 1; i += stride) part.push(curve[i])
    part.push(curve.at(-1))
  }
  band('torus', 1.029, 1.029, .046)
  part.push([1.059,1.034])
  band('reversa', 1.164, 1.16)
  part.push([1.178,1.166],[1.178,1.225],[frieze,1.238])
  const first = part.length - 1, n = density(11, 6, 3)
  for (let i = 1; i <= n; i++) part.push([frieze, 1.238 + .844 * i/n])
  const last = part.length - 1
  part.push([1.113,2.088],[1.113,2.159],[dentilBed,2.167],[dentilBed,2.407],[1.336,2.42],[1.336,2.462])
  band('ovolo', 1.429, 2.602)
  part.push([1.488,2.612],[1.488,2.74],[1.427,2.752])
  band('recta', 1.578, 2.948)
  part.push([1.584,2.958],[1.584,3.012],[1.553,3.035])
  const outline = [part[0]]
  for (let j = 1; j < part.length; j++) {
    const [z,y] = part[j-1], [Z,Y] = part[j]
    const divisions = Math.ceil((Y-y) / density(.106,.195,.38))
    for (let i=1; i<divisions; i++) outline.push([mix(z,Z,i/divisions),mix(y,Y,i/divisions)])
    outline.push(part[j])
  }
  return { part: outline, first: outline.indexOf(part[first]), last: outline.indexOf(part[last]) }
}

function piece(f, sign, section, span, broken, fault, pitch, count) {
  const { density, m, seed, point } = f, { part, first, last } = section
  const side = sign < 0, n = density(28, 16, 8)
  const chips = fracture(seed + sign, [
    [.64,-.977,.147,.089,.057], [1.71,-.959,.239,.138,.093,.37],
    [3.034,-.78,.121,.254,.081], [3.013,1.53,.145,.263,.093,-.57],
    [2.632,1.46,.103,.124,.08], [1.815,1.069,.162,.126,.069,.29],
    [.338,.935,.172,.085,.064,-.36]
  ])
  const dressed = (y, z) => sign * (span - chips.loss(y, z))
  // Connect each end to the long faces along the very same perimeter.
  // The straight portions of the outer end all lie at +/- span.
  function end(surface) {
    const line = ([d, y]) => samples(n + 1, i => {
      const z = i === n ? d : mix(back, d, i/n)
      return [surface(y, z), y, z]
    })
    const front = part.map(([z,y]) => [surface(y,z), y, z])
    const rear = part.map(([,y]) => [surface(y,back), y, back])
    const base = line(part[0]), cap = line(part.at(-1))
    const rim = [...base, ...front.slice(1,-1), ...[...cap].reverse(), ...rear.slice(1,-1).reverse()]
    return { front, rear, base, cap, rim: rim.map(([,y,z]) => [y,z]) }
  }
  const open = end(broken), square = end(dressed)
  const [left, right] = side ? [square, open] : [open, square]
  const top = part.at(-1)[1], surface = (x, z) => point(x, top, z)
  const face = (x, y) => point(x, y, frieze), bedHoles = [], holes = []
  const middle = sign * span * .583
  recess(f, bedHoles, 'clamp', surface, clampShape(middle, .806, 1.83), up.clone().multiplyScalar(-.146))
  recess(f, bedHoles, 'dowel', surface, rectangle(middle, -.305, .319, .324), up.clone().multiplyScalar(-.246))
  const mount = side ? mortises(f, holes, face, [-span * .32,1.471], [-1,0], [0,1], f.v) : null
  const central = side ? -span + .422 : span - .386
  runnel(f, holes, face, f.v, samples(density(15,9,5), i => {
    const t = i / (density(15,9,5) - 1)
    return [central + .054 * Math.sin(4.2 * t + sign) + .022 * noise3(9*t, seed, 7), 2.044 - .786 * t]
  }), .033, .031)

  const body = f.add('entablature', limestone, c => {
    const normal = f.u.clone().multiplyScalar(sign)
    const step = density(.075,.131,.253)
    pierced(c, square.rim, (y,z) => point(dressed(y,z),y,z), normal, [], .989,
      { field: chips, step, fine: (y,z) => y > top - .38 || z < back + .28 || z > .77 })
    pierced(c, open.rim, (y,z) => point(broken(y,z),y,z), normal.negate(), [], side ? .836 : 1.029,
      { field: fault, step })
    const label = i => [left.front[i], right.front[i]]
    const faceRow = i => {
      const [a, b] = label(i), cols = density(25, 12, 4)
      const lip = part[i][0] > (part[i+1]?.[0] ?? 0)
      return samples(cols + 1, j => [j === cols ? b[0] : mix(a[0], b[0], j/cols), a[1], a[2], lip ? 1.068 : .984])
    }
    const row = i => faceRow(i).map(([x,y,z,k]) => shade(point(x,y,z),k))
    let prev = row(0)
    for (let i = 1; i < part.length; i++) {
      if (i > first && i < last) continue
      const next = row(i)
      if (i !== last) c.grid([prev, next], { tone: part[i][0] > part[i-1][0] + .047 ? .73 : 1 })
      prev = next
    }
    const edge = end => end.front.slice(first,last+1).map(([x,y]) => [x,y])
    const interior = i => faceRow(i).slice(1,-1)
    const ends = i => interior(i).map(([x,y]) => [x,y])
    const panel = [...edge(left), ...ends(last), ...edge(right).reverse(), ...ends(first).reverse()]
    const crust = [[central - .117,1.476,.119],[central - .194,1.59,.046]]
    pierced(c, panel, (x,y) => shade(face(x,y), 1 - .256 * Math.exp(-7 * (2.082-y))), f.v, holes, .947,
      { field: fracture(seed, []), step: density(.143,.265,.53), lichen: crust })
    c.grid(part.map((_, i) => [point(...left.rear[i]), point(...right.rear[i])]), { reverse: true })
    const rim = (key, i) => [...left[key], ...interior(i), ...[...right[key]].reverse()].map(([x,,z]) => [x,z])
    pierced(c, rim('base',0), (x,z) => point(x,0,z), up.clone().negate(), [])
    pierced(c, rim('cap',part.length-1), surface, up, bedHoles)
  })
  f.fragment.breaks.push({ id: body.id, age: side ? 'old' : 'fresh', position: xyz(point(...open.front[last])) })
  boss(f, face, f.v, side ? -.753 * span : middle, 1.714, .399, .327, .182)
  const plane = frame(point(0, 0, 0), f.u, up, f.v)
  for (let j = 0; j < count; j++) {
    const x = -span + (j + .5) * pitch
    if (sign * (x - broken(2.36, dentilBed)) < .71 * pitch || Math.abs(x) > span - .156) continue
    const w = .313 * pitch, k = random(seed + 11 * j)
    const y = k < .147 ? 2.267 : 2.185, reach = k < .147 ? .133 : .217
    ashlar(m, 'dentil', plane, box(x - w, x + w, y, 2.407), dentilBed, dentilBed + reach, {}, pale, .018)
  }
  mount?.(body)
}

export function buildEntablature(kind, points, o, heightAt) {
  const s = survey(kind, points, o, heightAt, entablatureLimits, 243)
  const span = s.length / 2, count = Math.round(s.length / .343), pitch = s.length / count
  const profile = section(s.density)
  const fault = fracture(s.seed, [
    [.215,.551,.581,.658,.171,-.54], [1.24,-.558,.537,.619,.208,.184],
    [1.821,1.031,.454,.526,.179,-.54], [2.71,-.823,.614,.291,.142,.7],
    [3.047,.782,.435,.521,.147,.158], [2.785,1.337,.189,.246,.144]
  ], .061)
  const split = (y, z) => span * .162 + .123 * (y - 1.63) + .062 * z +
    .071 * Math.tanh(7.5 * (y - 1.616 - .39 * z)) - fault.loss(y, z)
  const halves = [-1, 1].map(sign => {
    const broken = (y, z) => split(y, z) + sign * (.071 + .025 * noise3(6*y, 5*z, s.seed + sign))
    const probes = []
    for (let i = 0; i <= 5; i++) for (const z of [-.87, 0, .837])
      probes.push([mix(sign * (span - .168), broken(0, z) + sign * .17, i / 5), 0, z])
    const level = Math.max(...probes.map(([x,,z]) => {
      const p = s.at(x, z)
      return s.ground(p.x, p.z)
    }))
    return { sign, broken, probes, level }
  })
  // Preserve a common course datum across the crack even on crossfall.
  const bed = Math.min(...halves.map(h => h.level)) - .249
  for (const { sign, broken, probes, level } of halves)
    piece(settle(s, 0, 1, probes, level - bed), sign, profile, span, broken, fault, pitch, count)
  return s.compile()
}
