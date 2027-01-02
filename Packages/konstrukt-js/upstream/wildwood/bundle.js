import { Vector3 } from 'three'
import { clamp, mix, point, random, support, tau } from './track.js'

const bark = [0x705237, 0x7d563b, 0x684d38, 0x896548, 0x75563c, 0x8c704f, 0x8a6544]

// A crossfall can touch the bottom of a bundle off-centre. Fit the lower
// semicircle to the highest constraint, then sink the first layer slightly.
function seat(track, s, radius) {
  let y = -Infinity
  for (let i = -4; i <= 4; i++) {
    const z = i * radius / 5
    y = Math.max(y, track.at(s, z).y + Math.sqrt(radius * radius - z * z))
  }
  return y - radius * .14
}

export function fascine(model, track, settings) {
  const { length, closed } = track
  const { diameter, spacing, layers, seed } = settings
  const radius = diameter * .5
  const cord = clamp(radius * .05, .005, .009)
  const rings = Math.round(diameter / .08)
  const twig = radius / (2 * rings + 1)
  const shift = Math.min(.13, length * .16)
  const count = Math.max(closed ? 4 : 1, Math.round((length - (closed ? 0 : 2 * shift)) / spacing))
  const ties = Array.from({length: closed ? count : count + 1}, (_, i) =>
    closed ? i * length / count : shift + i * (length - 2 * shift) / count)
  const stations = closed ? [...ties, length] : [0, ...ties, length]
  const sections = []
  for (let k = 1; k < stations.length; k++) {
    const a = stations[k - 1], b = stations[k]
    const n = Math.max(1, Math.ceil((b - a) / (model.low ? .34 : .18)))
    for (let j = 0; j < n; j++) {
      const s = mix(a, b, j / n)
      sections.push({ s, f: track.frame(s), base: seat(track, s, radius) })
    }
  }
  sections.push({ s: length, f: track.frame(length), base: seat(track, length, radius) })
  const rise = diameter + cord * 1.65
  const bundles = []
  for (let layer = 0; layer < layers; layer++) {
    const prefix = 'bundle-' + layer
    const bundle = { id: prefix, diameter, sticks: [], ties: [] }
    for (let ring = 0; ring <= rings; ring++) {
      // The visible outer stems, flared tips and pin seats stay in place.
      // Replace the buried rings with a single closed core at distance.
      if (model.low && ring > 0 && ring < rings) continue
      const core = model.low && ring === 0
      const slots = Math.max(1, 6 * ring)
      for (let j = 0; j < slots; j++) {
        const rng = random(seed + layer * 139 + ring * 31 + j)
        const angle = tau * (j + (ring % 2) * .5) / slots
        const hue = bark[Math.floor(rng() * bark.length)]
        const phase = rng(0, tau), r = twig * rng(.91, 1)
        const turns = Math.max(1, Math.round(length / 1.46))
        const leading = rng(-.058, .042), trailing = rng(-.042, .058)
        const line = sections.map(({s, f, base}, k) => {
          const t = s / length
          const edge = closed ? 0 : k === 0 ? leading : k === sections.length - 1 ? trailing : 0
          // The outermost sticks flare a little where the binding releases.
          const release = closed ? 0 : Math.max(0, 1 - Math.min(s, length - s) / shift)
          const wave = Math.sin(tau * t * turns + phase)
          const theta = angle + .027 * wave
          const orbit = ring * 2 * twig * (1 + release * .036 + .009 * wave)
          const normal = Math.cos(theta) * orbit
          const y = base + layer * rise + Math.sin(theta) * orbit
          return new Vector3(f.x + f.nx * normal + f.tx * edge, y, f.z + f.nz * normal + f.tz * edge)
        })
        const id = prefix + '-rod-' + ring + '-' + j
        model.rod(id, 'bundle-rod', line, t => core ? radius - 2 * twig : r * (closed ? 1 : mix(1, .91, t)),
          { color: hue, closed, sides: core ? 16 : 5, roughness: core ? 0 : .035, data: { bundle: prefix, ring } })
        bundle.sticks.push(id)
      }
    }
    for (const [j, s] of ties.entries()) {
      const f = track.frame(s)
      const center = new Vector3(f.x, seat(track, s, radius) + layer * rise, f.z)
      const around = (angle, along, d) => new Vector3(
        center.x + f.nx * Math.cos(angle) * d + f.tx * along,
        center.y + Math.sin(angle) * d,
        center.z + f.nz * Math.cos(angle) * d + f.tz * along)
      const lineCount = model.low ? 1 : 2
      const samples = model.low ? 12 : 24
      for (let h = 0; h < lineCount; h++) {
        const id = prefix + '-tie-' + j + '-' + h
        const side = model.low ? 0 : (h - .5) * cord * 2.16
        const line = Array.from({length: samples + 1}, (_, i) => {
          const a = tau * i / samples
          return around(a, side + cord * .55 * Math.cos(2 * a), radius + .42 * cord)
        })
        model.rod(id, 'tie', line, model.low ? cord * 1.6 : cord, {
          closed: true, material: 'binding', color: 0xcaa569, sides: 5,
          data: { bundle: prefix, center: point(center), station: s, radius: radius + .42 * cord }
        })
        bundle.ties.push(id)
        model.contacts.push({ member: id, support: prefix, type: 'wrap', overlap: cord * .58 })
      }
      if (!model.low) {
        const id = prefix + '-knot-' + j
        const line = [-1, -.36, .34, 1].map(t =>
          around(1.09 + t * .135, t * cord * 2, radius + cord * (1.55 - t * t)))
        model.rod(id, 'knot', line, .96 * cord, {
          sides: 5, material: 'binding', color: 0xb9965e, data: { bundle: prefix }
        })
        model.contacts.push({ member: id, support: bundle.ties.at(-1), type: 'wrap' })
      }
    }
    model.contacts.push({ member: prefix, support: layer ? bundles[layer - 1].id : 'ground',
      type: layer ? 'stack' : 'bed', overlap: layer ? .35 * cord : .14 * radius })
    bundles.push(bundle)
  }

  for (const [i, s] of ties.entries()) {
    // Alternate pins along the bank, with both ends trapped on two sides.
    const pair = !closed && (i === 0 || i === ties.length - 1)
    for (const sign of pair ? [-1, 1] : [i % 2 ? 1 : -1]) {
      const r = clamp(radius * .18, .018, .035)
      const seatInfo = support(track, s, sign * (radius + r + .9 * cord), r, .33)
      const id = 'pin-' + i + '-' + (sign > 0 ? 'right' : 'left')
      const top = seat(track, s, radius) + (layers - 1) * rise + radius + .07
      const {x, z, footY} = seatInfo
      model.rod(id, 'pin', [new Vector3(x, footY, z), new Vector3(x, top, z)], r,
        { sides: 8, color: 0x916d4d, data: { seat: seatInfo } })
      model.contacts.push({ member: id, support: 'ground', type: 'embedded', depth: seatInfo.embedM })
    }
  }
  return { bundles, tieStations: ties }
}
