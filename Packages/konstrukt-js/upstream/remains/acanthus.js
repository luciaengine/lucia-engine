import { CatmullRomCurve3 } from 'three'
import { random, vec, xyz } from '../crossings/geometry.js'
import { triangulate, fracture } from './fracture.js'
import { limestone, mix, pale, samples } from './stone.js'

// Height, distance from the axis and half the width of a leaf, for a
// bell whose neck has this radius.
const neck = .418
const courses = [
  [[.009,.371,.051],[.132,.439,.09],[.221,.481,.124],[.29,.555,.146],[.334,.629,.154],[.332,.675,.14],
    [.297,.705,.128],[.248,.692,.113]],
  [[.013,.367,.054],[.192,.421,.084],[.334,.464,.122],[.456,.534,.142],[.541,.603,.148],[.577,.68,.141],
    [.559,.753,.127],[.51,.778,.115],[.464,.759,.104]]
]
// Five broad fans at each side, three rounded points to a fan. The last
// stretch carries the full width over the return. Where two fans meet,
// an eye is drilled through the leaf.
const edge = [[0,.67,.18,.94],[.3,.915,.405,1.055],[.51,.94,.615,1.02],[.73,.83],[1,.67]]
const lip = [[-1/6,.891,0,1],[1/6,.891,1/3,.948],[.5,.841,2/3,.887],[5/6,.781,11/12,.812],[1,.745]]
const crown = [1,.976,.891,.922,.948,.925,.841,.853,.887,.863,.781,.809,.745]
const stops = [.012,.174,.293,.407,.507,.603], eyes = stops.slice(1)
const drill = 5 / 12, shoulder = .61
const crests = eyes.flatMap((to, l) => edge.slice(0,3).map(p => stops[l] + (to - stops[l]) * p[2]))
const clamp = t => Math.max(0, Math.min(1,t))
const smooth = t => (t = clamp(t), t * t * (3 - 2 * t))
const bell = t => Math.exp(-t * t)
function along(table, q) {
  q = Math.max(0, Math.min(table.length - 1,q))
  const i = Math.min(table.length - 2, Math.floor(q)), t = q - i
  const b = table[i], c = table[i+1], a = table[i-1] ?? 2*b - c, d = table[i+2] ?? 2*c - b
  return b + t * (c - a + t * (2*a - 5*b + 4*c - d + t * (3*(b - c) + d - a))) / 2
}
// Each point is a full round between two short cuts.
function rounds(table, v) {
  let i = 0
  while (i < table.length - 2 && v >= table[i+1][0]) i++
  const [from,low,at,high] = table[i], [to,next] = table[i+1], base = mix(low,next,smooth((v - from) / (to - from)))
  const s = v < at ? (at - v) / (at - from) : (v - at) / (to - at)
  return at === undefined ? base : base + (high - mix(low,next,.5)) * Math.max(0,1 - s * s) ** .72
}
const spine = order => new CatmullRomCurve3(courses[order ? 1 : 0].map(([y,r]) => vec(0,y,r)))
const tracks = [0,1].map(order => {
  const path = spine(order), points = path.getPoints(64), axes = points.map((_, i) => path.getTangent(i / 64))
  return { y: points.map(p => p.y), r: points.map(p => p.z), up: axes.map(p => p.y), out: axes.map(p => p.z),
    width: courses[order].map(p => p[2]) }
})

// The face is developed in q, from -1 to 1 across the leaf, and t along
// the midrib. One surface serves both faces, their normals and the eyes.
export function acanthus(f, order, a, seed, { broken = false, crush = 1 } = {}) {
  const { density } = f, row = order ? 1 : 0, track = tracks[row], lost = broken || crush < 1
  const chance = k => random(seed + k), vary = (k, d) => d * (2 * chance(k) - 1)
  const wear = Number(chance(3) > .5), hand = chance(5) > .5 ? 1 : -1
  const breadth = 1 + vary(7,.036), rise = (1 + vary(9,.011)) * (order === 2 ? .967 : 1), lean = vary(11,.026)
  const sin = Math.sin(a), cos = Math.cos(a)

  // A few points have been knocked off square, two at most to a leaf.
  const chips = samples(2, k => ({ side: chance(k+21) > .5 ? 1 : -1, fan: 1 + Math.floor(4 * chance(k+31)),
    at: .4 + .2 * Number(chance(k+41) > .5), depth: .13 + .06 * chance(k+51), slope: vary(k+61,.35) }))
    .filter(({ fan }, k) => chance(k+71) > .38 && (!lost || stops[fan+1] < (broken ? .62 : crush - .04)))
  function margin(side, t) {
    let l = 0
    while (l < 5 && t >= stops[l+1]) l++
    if (l === 5) return { x: mix(.67,1,smooth((t - stops[5]) / .11)) }
    const v = (t - stops[l]) / (stops[l+1] - stops[l])
    const x = rounds(edge,v) + (.047 * Math.sin(5 * l + wear) - .032 * wear) * Math.sin(Math.PI * v)
    for (const c of chips) if (c.side === side && c.fan === l && Math.abs(v - c.at) < .1) {
      const cut = rounds(edge,c.at) - c.depth + c.slope * (v - c.at)
      if (cut < x) return { x: cut, chip: true }
    }
    return { x }
  }
  // The outer fingers end earlier on the bend, so only the centre turns
  // fully underneath.
  function tip(q) {
    const x = Math.abs(q), nick = q * hand > 0 ? .027 * bell((x - (row || wear ? .34 : .67)) * 23) : 0
    return rounds(lip,Math.min(1,x)) - nick + .009 * Math.sign(q) * hand * Math.sin(13 * x + wear) * smooth(4 * x)
  }
  // A lost tip parts in one shallow bowl across the leaf. A crushed one
  // ends at the head of a point, so no thin tongue is left at the cut.
  const middle = broken ? .672 + vary(68,.01) : crests.reduce((a, b) => Math.abs(b - crush) < Math.abs(a - crush) ? b : a)
  const tilt = vary(47,.03), bowl = .02 + .02 * chance(19), off = vary(23,.25)
  const sever = q => middle + tilt * Math.sin(Math.PI * Math.max(-1, Math.min(1,q / .6))) -
    bowl * smooth(1 - Math.abs(q) / .6) * bell((q - off) * 2)

  function form(q, t) {
    const x = Math.abs(q), side = q < 0 ? -1 : 1
    let l = 0
    while (l < 5 && t >= stops[l+1]) l++
    const fan = l === 5 ? 0 : (.011 + .003 * l) * Math.sin(Math.PI * (t - stops[l]) / (stops[l+1] - stops[l])) ** 2
    // Sweep each fan towards the tip.
    const s = t + clamp(t / .16) * clamp((shoulder - t) / .2) * .077 * x * x
    // A runner from each eye converges on the foot. The midrib loses
    // both width and height as the surface turns into the light.
    let pipes = 0, dirt = 0
    const plain = lost ? .15 : 1, whole = lost ? .3 + .7 * smooth((sever(q) - t) / .1) : 1
    for (const stop of eyes) {
      const axis = drill * Math.min(1,t / stop) ** 1.16
      pipes += bell((x - axis) * 17) * smooth((stop + .023 - t) / .044) * clamp(t / .23) * whole
      dirt = Math.max(dirt, bell(Math.hypot((x - drill) / .125, (t - stop + .006) / (t < stop ? .034 : .022))))
    }
    const rib = bell(x / (.19 - .097 * t)), split = smooth((t - .49) / .19), flute = split * (1 - along(crown,12 * x)) * 4 * plain
    const arris = (1 - t) * (.02 + .013 * smooth(t / .24)) * rib + .008 * split * plain * bell((x - .33) * 11)
    // Dress both faces down towards the margin, following each point.
    const dress = 1 - smooth((l === 5 ? Math.min(1 - x,2.2 * (tip(q) - t)) : margin(side,t).x - x) / .24)
    const pillow = fan * smooth((x - .44) * 1.8) * (1 - .7 * dress)
    const relief = pillow + .009 * (1 - t) + arris - .012 * Math.min(1,pipes) - .013 * flute -
      .005 * dirt - .012 * x * x
    const thick = .026 - .008 * t + .003 * rib - (l === 5 ? .003 : .009) * dress
    // Leave stone under the midrib and at the margin. Hollow the
    // underside between them.
    const heel = .47 * arris + .006 * (1 - dress) + .005 * rib - .006 * bell((x - .5) * 4.2) * smooth(t / .3)
    return { q, x, t, s, front: relief + thick / 2, back: relief - thick / 2 - heel, dirt,
      tone: .97 + .07 * rib + 3 * pillow - .13 * Math.min(1,pipes) - .1 * flute - .36 * dirt }
  }
  function place({ q, x, t, s }, d) {
    const k = 64 * clamp(s), up = along(track.up,k), out = along(track.out,k), size = Math.hypot(up,out)
    const w = q * breadth * along(track.width,clamp(s) * (track.width.length - 1))
    // The foot runs down behind the astragal. Draw the tall crests in by
    // two hundredths, so none rises above the abacus at the steepest tilt.
    const h = along(track.y,k) - .032 * (1 - smooth(t / .13)) - .021 * x * x * clamp(t / .53) - d * out / size
    const r = (along(track.r,k) - .016 * row * smooth((t - .35) / .25) + d * up / size) / neck, u = (w - lean * h) / neck
    return f.point(r * sin + u * cos, rise * (h + lean * w) / neck, r * cos - u * sin)
  }

  const node = (q, t, data) => Object.assign([.125 * q, .8 * t], { q, t }, data)
  const fanned = density([0,.04,.09,.14,.19,.225,.265,.3,.33,.36,.385,.415,.44,.47,.5,.53,.56,.6,.64,.685,.73,.81,.9],
    [0,.06,.13,.2,.26,.3,.34,.4,.46,.5,.54,.6,.67,.73,.86], [0,.13,.27,.43,.62,.83])
  const sides = [...stops.slice(0,5).flatMap((from, l) => fanned.map(v => mix(from,stops[l+1],v))),
    ...density([.603,.625,.648,.67,.692,.713], [.603,.64,.68,.713], [.603,.7])]
  const half = side => {
    const top = lost ? sever(side) : Infinity
    const line = sides.filter(t => t < top - .012).map(t => {
      const { x, chip } = margin(side,t)
      return node(side * x,t,{ chip })
    })
    if (lost) line.push(node(side * margin(side,top).x,top,{ fresh: true }))
    return line
  }
  const right = half(1), left = half(-1).reverse(), from = lost ? right.at(-1).q : 1
  const count = lost ? density(26,12,6) : density(48,24,12), span = from - (lost ? left[0].q : -from)
  const brow = samples(lost ? count - 1 : count + 1, i => {
    const q = from - span * (lost ? i + 1 : i) / count
    return node(q, lost ? sever(q) : tip(q), { fresh: lost, open: lost ? Math.sin(Math.PI * (i + 1) / count) ** 2 : 0 })
  })
  const outline = [...right, ...brow, ...left], round = density(12,6,4)

  // Each eye is a drop, drawn out towards the foot by the runner.
  const drops = [1,-1].flatMap(side => eyes.filter(t => !lost || t < sever(side * drill) - .02).map(stop => samples(round, i => {
    const c = Math.cos(2 * Math.PI * i / round), s = -Math.sin(2 * Math.PI * i / round), low = s < 0 ? -s : 0
    return node(side * drill + .078 * c * (1 - .42 * low), stop + (low ? .026 : .013) * s)
  })))

  const marks = [], reach = lost ? sever : () => 1
  const lines = density([0,.027,.06,.105,.155,.21,.27,.33,.4,.47,.55,.64,.74,.86], [0,.08,.18,.3,.43,.57,.77], [0,.14,.38,.66])
  const flutes = density(samples(12, i => i / 12), [0,.167,.333,.5,.667,.833], [0,.333,.667])
  for (let t = .035; t < 1; t += t < shoulder ? density(.029,.055,.11) : density(.026,.06,.13))
    for (const x of t < .69 ? lines : flutes) for (const side of x ? [1,-1] : [1])
      if (t < reach(side * x) - .008) marks.push([.125 * side * x, .8 * t, density(.007,.012,.02)])
  // Support both faces just behind the hollow of a break.
  if (lost) for (const x of lines) for (const side of x ? [1,-1] : [1])
    marks.unshift([.125 * side * x, .8 * (sever(side * x) - density(.016,.024,.04)), density(.007,.012,.02)])
  const chart = triangulate([outline, ...drops], { field: fracture(seed,[]), step: Infinity }, marks)

  const n = chart.points.length, forms = chart.points.map(([x,y]) => form(x / .125,y / .8)), step = .002
  const points = [], normals = [], faces = []
  const vertex = (p, normal, tone, dirt = 0) => {
    p.tone = tone; p.wash = .85 * dirt; p.lichen = .3 * dirt
    normals.push(normal)
    return points.push(p) - 1
  }
  for (const back of [false,true]) for (const e of forms) {
    const d = back ? 'back' : 'front', p = place(e,e[d])
    const u = form(e.q + step,e.t), v = form(e.q,e.t + (e.t > .99 ? -step : step))
    const normal = place(u,u[d]).sub(p).cross(place(v,v[d]).sub(p)).normalize()
    if (back !== e.t > .99) normal.negate()
    vertex(p,normal,back ? .84 * e.tone : e.tone,e.dirt)
  }
  for (const [i,j,k] of chart.faces) faces.push([i,j,k],[n+i,n+k,n+j])

  // Turn the arris over in a full round between the two faces. Only the
  // bottom of a parting is too narrow for it.
  const bands = density(2,1,0), breaks = []
  let start = 0
  for (const ring of [outline, ...drops]) {
    const m = ring.length, eye = start > 0, rims = samples(m, j => [points[start+j],points[start+n+j]])
    const mids = rims.map(([p,q]) => p.clone().add(q).multiplyScalar(.5)), ab = vec(), ac = vec()
    const outward = mids.map((_, j) => {
      const axis = rims[j][0].clone().sub(rims[j][1])
      return mids[(j+1) % m].clone().sub(mids.at(j-1)).cross(axis).normalize()
    })
    // The largest circle which touches the edge here and stays inside the
    // cut. Half of the gap at most belongs to either wall.
    function clearance(j) {
      let best = Infinity
      for (let k = 0; k < m; k++) {
        ab.subVectors(mids[(k+1) % m],mids[k]); ac.subVectors(mids[k],mids[j])
        const near = clamp(-ac.dot(ab) / ab.lengthSq())
        for (let i = 0; i < 2; i++) {
          const ahead = ac.dot(outward[j])
          if (ahead > 1e-9) best = Math.min(best,ac.lengthSq() / (2 * ahead))
          ac.addScaledVector(ab,near)
        }
      }
      return best
    }
    // Towards the bottom of a cut the round dies out between both walls.
    const room = samples(m, clearance)
    const turns = room.map((_, j) => (eye || ring[j].fresh ? .2 : .5) * Math.min(...[-2,-1,0,1,2].map(k => room.at((j+k) % m))))
    const old = ring.map((node, j) => {
      const [p,q] = rims[j], axis = p.clone().sub(q).multiplyScalar(.5), h = axis.length()
      const bulge = bands ? Math.min(.62 * h,turns[j]) : 0
      const tone = eye ? .4 : node.chip ? 1.16 : 1.03
      const own = i => bands ? start + i : vertex(points[start+i].clone(),outward[j],tone,Number(eye))
      return [own(j), ...samples(bands, k => {
        const angle = Math.PI * (k+1) / (bands+1), c = Math.cos(angle), s = Math.sin(angle)
        return vertex(mids[j].clone().addScaledVector(axis,c).addScaledVector(outward[j],s * bulge),
          axis.clone().multiplyScalar(c / (h * h)).addScaledVector(outward[j],s / bulge).normalize(), tone * (.97 + .05 * c),Number(eye))
      }), own(n+j)]
    })
    // The break keeps its sharp lip. Its face is hollowed back into the
    // stone and never stands out beyond the line of the fracture.
    const face = []
    for (const [j, node] of ring.entries()) if (node.fresh) face.push(old[j].map((i, k) => {
      const p = points[i].clone(), t = k / (bands+1), open = Math.sin(Math.PI * t) * (node.open ?? 0)
      if (open) {
        const e = form(node.q,node.t - .02)
        p.copy(rims[j][0]).lerp(rims[j][1],t).addScaledVector(place(e,(e.front + e.back) / 2).sub(mids[j]).normalize(),
          f.scale * open * (.006 + .012 * bell((node.q - off) * 2.3) + .009 * bell((node.q + .6 * off + .3 * t) * 5)))
      }
      p.tone = (crush < 1 ? .87 : 1.15) - .1 * open
      return p
    }))
    if (face.length) breaks.push(samples(bands + 2, k => face.map(column => column[k])))
    for (let j = 0; j < m; j++) {
      const next = (j+1) % m
      if (!ring[j].fresh || !ring[next].fresh) for (let k = 1; k < old[j].length; k++) {
        const [p,q,r,s] = [old[j][k-1],old[j][k],old[next][k],old[next][k-1]]
        faces.push([p,q,r],[p,r,s])
      }
    }
    start += m
  }
  const leaf = f.add('acanthus', order ? limestone : pale, c => {
    c.skin(points,faces,normals)
    for (const rows of breaks) c.grid(rows,{ reverse: true })
  }, { row, angle: a, broken: lost, crushed: crush < 1, lobes: 11 })
  if (lost) {
    const e = form(0,sever(0))
    f.fragment.breaks.push({ id: leaf.id, age: crush < 1 ? 'old' : 'fresh', position: xyz(place(e,e.front)) })
  }
}

// Follow the centre of a leaf until it passes under the soil. Returns
// the station on the midrib, or one if the tip remains in the air.
export function burial(f, order, a) {
  const path = spine(order)
  for (let i = 12; i < 40; i++) {
    const { y, z } = path.getPoint(i / 40), p = f.point(z * Math.sin(a) / neck,y / neck,z * Math.cos(a) / neck)
    if (p.y < f.ground(p.x,p.z)) return i / 40
  }
  return 1
}
