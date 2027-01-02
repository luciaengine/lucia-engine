import { beam, up, xyz, tau } from '../crossings/geometry.js'
import { box, floats, frame, rotor } from '../workshop/mill-parts.js'
import { bar, collar, heart, iron, knee, oak, plank, timber, wear } from './parts.js'

const teeth = 48, staves = 8, ratio = teeth / staves, pitch = .84
const shaft = .25, journal = .104, center = 5.57
const spurTeeth = 60, spurStaves = 8, spurRatio = spurTeeth / spurStaves
const smallPitch = .08, throwX = smallPitch * (1 + spurRatio)
const ends = [.04, 9.14], bearings = [2.41, 8.94]

function pedestal(m, f, z, deck, axle) {
  const { at, u, v } = f, top = axle - journal, sill = deck + .156
  const side = frame(at(0, z), u, up, v)
  const sole = timber(m, 'bearing-sole', at(-1.04, z, deck + .078), at(1.04, z, deck + .078), .36, .156, v, heart)
  for (const sign of [-1, 1]) {
    const x = sign * .253, M = top - .24
    timber(m, 'bearing-post', at(x, z, sill), at(x, z, M), .17, .24, u, plank)
    knee(m, 'bearing-knee', side, [sign * .88, sill], [sign * .338, M - .095], .132, .18,
      sign < 0 ? [-1, -.338, sill, M] : [.338, 1, sill, M])
    if (m.full) {
      for (const d of [-1, 1]) {
        const a = z + d * .125
        beam(m, 'bearing-strap', 'metal', iron, at(x, a, M - .16), at(x, a, M + .172), .067, .01, { across: u })
        for (const y of [M - .098, M + .074])
          bar(m, 'bearing-bolt', at(x, a, y), at(x, a + .019 * d, y), .039)
      }
    }
  }
  timber(m, 'bearing-cap', at(-.47, z, top - .15), at(.47, z, top - .15), .24, .18, v, oak)
  const block = timber(m, 'bearing-block', at(-.247, z, top - .03), at(.247, z, top - .03), .225, .06, v, wear)
  for (const sign of [-1, 1]) {
    const x = sign * (journal + .061)
    timber(m, 'bearing-cheek', at(x, z, top), at(x, z, axle + .068), .104, .225, u, heart)
  }
  return { id: block.id, support: sole.id, center: xyz(at(0, z, axle)) }
}

// A horizontal spur on the upright countershaft drives the stone
// spindle. The two lantern heads straddle the full height of its teeth.
function secondStage(m, f, spindle, turn, lanternIds, bed, floor) {
  const { at, u, v } = f, h = spindle.y
  const drive = frame(spindle, u, v.clone().negate(), up)
  const { part, disc } = rotor(m, drive, -ratio * turn, lanternIds)
  const n = m.full ? spurTeeth : 12, half = Math.PI / n
  const inner = .45, outer = m.full ? .576 : .576 * Math.cos(half)
  const width = r => r * Math.tan(half)
  const rim = [[inner, -width(inner)], [outer, -width(outer)], [outer, width(outer)], [inner, width(inner)]]
  const tooth = [[.576, -.02], [.598, -.018], [.611, -.012], [.615, -.006],
    [.615, .006], [.611, .012], [.598, .018], [.576, .02]]
  part('spur-hub', 'wood', heart, disc(.123, 6), 0, .168, .288)
  for (let i = 0; i < 6; i++)
    part('spur-spoke', 'wood', plank, box(.123, inner, -.021, .021), i * tau / 6, .195, .279,
      { grain: i * tau / 6 - ratio * turn })
  for (let i = 0; i < n; i++) {
    const a = i * tau / n
    part('spur-rim', 'wood', oak, rim, a, .187, .285, { grain: a + Math.PI / 2 - ratio * turn })
    if (m.full) part('spur-cog', 'wood', wear, tooth, a, .193, .279, { grain: a - ratio * turn })
  }
  part('counter-journal', 'metal', iron, disc(.041, 10), 0, .288, bed - h)
  timber(m, 'counter-bearing', at(0, -.52, bed + .087), at(0, .36, bed + .087), .152, .174, u, heart)

  const pivot = at(-throwX, -.08, h), partIds = []
  const pin = rotor(m, { ...drive, o: pivot }, ratio * spurRatio * turn, partIds).part
  const shaft = disc(.034, 10)
  pin('stone-spindle', 'metal', iron, shaft, 0, floor + .146 - h, .123)
  pin('stone-spindle', 'metal', iron, shaft, 0, .346, bed + .34 - h)
  if (m.full) {
    pin('stone-spindle', 'metal', iron, shaft, 0, .164, .305)
    for (const y of [.123, .305]) pin('stone-nut-head', 'wood', oak, disc(.132, 12), 0, y, y + .041)
    const stave = disc(.0115, 6).map(([x, y]) => [x + smallPitch, y])
    for (let i = 0; i < spurStaves; i++)
      pin('stone-nut-stave', 'wood', wear, stave, tau * (i + .5) / spurStaves, .164, .305)
  } else pin('stone-nut', 'wood', plank, disc(.083, 8), 0, .123, .346)
  const sides = m.full ? 24 : 12
  collar(m, 'bedstone', 'stone', 0x9e8e73, frame(at(-throwX, -.08), v, u, up),
    disc(.582, sides), disc(.057, sides), bed + .186, bed + .34)
  pin('runner-stone', 'stone', 0xb5a68e, disc(.566, sides), 0, bed + .34 - h, bed + .488 - h)
  return { pivot: xyz(pivot), axis: xyz(up), teeth: spurTeeth, staves: spurStaves, ratio: spurRatio, partIds }
}

// The face cogs at twelve o'clock move against the near side of the
// first vertical lantern. Its shaft carries the horizontal spur wheel.
function gearing(m, f, axle, turn, floor, ids) {
  const { at, u, v } = f
  const { part, disc } = rotor(m, frame(at(0, 0, axle), u, up, v), turn, ids)
  const n = m.full ? 24 : 12, half = Math.PI / n
  const point = (r, a) => [r * Math.cos(a), r * Math.sin(a)]
  for (let i = 0; i < n; i++)
    part('crown-rim', 'wood', oak, [point(.739, -half), point(.923, -half), point(.923, half), point(.739, half)],
      2 * half * i, .126, .248, { grain: turn + 2 * half * i + Math.PI / 2 })
  for (let i = 0; i < 6; i++)
    part('crown-spoke', 'wood', plank, box(shaft, .739 * Math.cos(half), -.053, .053),
      i * tau / 6, .139, .236, { grain: turn + i * tau / 6 })
  if (m.full) for (let i = 0; i < teeth; i++)
    part('crown-cog', 'wood', wear, box(pitch - .053, pitch + .053, -.022, .022), tau * i / teeth, .027, .126)
  const spindle = at(0, -.08, axle + pitch), lanternIds = []
  const pinion = rotor(m, frame(spindle, v, u, up), -ratio * turn, lanternIds).part
  const bed = floor + 2.22
  timber(m, 'mill-bed', at(-throwX - .28, -.08, floor + .073), at(.28, -.08, floor + .073), .39, .146, v, heart)
  // The bearing ledgers sit against the two gable posts and are
  // braced from below. Neither joist takes load on the lime panels.
  for (const sign of [-1, 1]) {
    const x = sign * 2.9
    timber(m, 'stone-ledger', at(x - sign * .103, -1.02, bed - .081), at(x - sign * .103, 1.17, bed - .081),
      .206, .162, u, heart)
    for (const side of [-1, 1]) {
      const z = .2 + side * (3.28 - .14) / 6, plane = frame(at(0, z), u, up, v)
      knee(m, 'ledger-knee', plane, [x, bed - .492], [x - sign * .155, bed - .162], .084, .115,
        [Math.min(x, x - sign * .216), Math.max(x, x - sign * .216), bed - .63, bed - .162], oak)
      if (m.full) bar(m, 'ledger-pin', at(x - sign * .229, z, bed - .08), at(x + sign * .068, z, bed - .08), .036)
    }
  }
  for (const z of [-.61, .45]) timber(m, 'stone-joist', at(-2.885, z, bed + .093),
    at(2.885, z, bed + .093), .18, .186, v, oak)
  const h = spindle.y
  pinion('countershaft', 'metal', iron, disc(.044, 10), 0, floor + .146 - h, -.168)
  if (m.full) {
    pinion('countershaft', 'metal', iron, disc(.044, 10), 0, -.114, .114)
    for (const sign of [-1, 1]) pinion('lantern-head', 'wood', oak, disc(.18, 12), 0, sign * .141 - .027, sign * .141 + .027)
    for (let i = 0; i < staves; i++)
      pinion('lantern-stave', 'wood', wear, disc(.018, 6).map(([x, y]) => [x + pitch / ratio, y]),
        tau * (i + .5) / staves, -.114, .114)
  } else pinion('lantern', 'wood', plank, disc(.131, 8), 0, -.168, .168)
  const spur = secondStage(m, f, spindle, turn, lanternIds, bed, floor)
  return { pivot: xyz(spindle), axis: xyz(up), teeth, staves, ratio, partIds: lanternIds, spur, runnerRatio: ratio * spur.ratio }
}

export function drive(m, f, house, outrigger, waterY, floor, angle) {
  const { at, u, v } = f, pivotY = house.deckY + 1.395
  const pivot = at(0, center, pivotY), ids = [], turn = angle * Math.PI / 180
  const seats = bearings.map((z, i) => pedestal(m, f, z, i ? outrigger.deckY : house.deckY, pivotY))
  const { part, disc } = rotor(m, frame(pivot, u, up, v), turn, ids)
  const spec = { wheelRadius: 2.5, wheelWidth: 5, paddles: 10, seed: m.plan.seed, detail: m.plan.detail }
  // Iron necks carry the shaft through the two bearing blocks. Collars
  // are integral end sections of the shaft, clear of the bearing cheeks.
  const cylinder = (role, a, b, r, sides, material, color, angle = 0) =>
    part(role, material, color, disc(r, sides), angle, a - center, b - center, { grain: 'n' })
  // Each spoke lands on a flat. The crown has six arms and the
  // outboard wheel ten, with an iron journal between the two timbers.
  for (const [a, b] of [[ends[0], 2.21], [2.61, 8.73]]) {
    cylinder('wheel-shaft', a, b - .084, shaft, a === ends[0] ? 12 : 10, 'wood', oak)
    cylinder('wheel-hoop', b - .084, b, shaft + .012, 16, 'metal', iron)
  }
  const neck = m.full ? 32 : 16, phase = Math.PI / neck
  for (const [a, b] of [[2.21, 2.61], [8.73, ends[1]]])
    cylinder('wheel-gudgeon', a, b, journal * Math.cos(phase), neck, 'metal', iron, phase - turn)
  floats(part, spec, shaft, turn, true)
  if (m.full) for (const d of [-2.36, 0, 2.36]) for (let i = 0; i < spec.paddles; i++) {
    for (const r of [2.083, 2.382])
      part('float-peg', 'wood', wear, box(r - .023, r + .023, .07, .088), i * tau / spec.paddles, d - .022, d + .022)
  }
  const gear = gearing(m, f, pivotY, turn, floor, ids)
  return { pivot: xyz(pivot), axis: xyz(v), angle, radius: spec.wheelRadius, width: spec.wheelWidth,
    paddles: spec.paddles, dip: waterY + spec.wheelRadius - pivotY, partIds: ids, gear, bearings: seats,
    shaft: { from: xyz(at(0, ends[0], pivotY)), to: xyz(at(0, ends[1], pivotY)), diameter: 2 * shaft, length: 9.1 } }
}
