import { Assembly, random, strand, vec, xyz } from './geometry.js'
import { face } from '../paths/strip.js'

const stone = 0xb5aa93, limestone = 0xc9bea8, brick = 0x865b43
const timber = 0x67452d, iron = 0x343a39
const finite = n => Number.isFinite(n) && Math.abs(n) <= 1e5
const clamp = (n, lo, hi) => Math.max(lo, Math.min(hi, n))

function number(options, key, initial, min, max) {
  const n = options[key] === undefined ? initial : options[key]
  if (!Number.isFinite(n)) throw new TypeError('Expected a finite ' + key + ' in metres.')
  if (n < min || n > max) throw new RangeError('Choose ' + key + ' between ' + min + ' and ' + max + ' m.')
  return n
}

function survey(kind, points, options, heightAt) {
  if (kind !== 'vault') throw new RangeError('Choose the vault generator.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Choose vault options as an object.')
  if (!Array.isArray(points) || points.length !== 2
      || !points.every(p => [p?.x, p?.z].every(n => Number.isFinite(n) && Math.abs(n) <= 1e5)))
    throw new TypeError('Give two finite points across the opening span.')
  if (typeof heightAt !== 'function') throw new TypeError('heightAt(x, z) must be a function.')
  const mode = options.mode ?? 'passage'
  if (!['passage', 'sluice'].includes(mode)) throw new RangeError('Choose passage or sluice mode.')
  const detail = options.detail ?? 'full'
  if (!['low', 'full'].includes(detail)) throw new RangeError('Choose low or full detail.')
  const allowed = new Set(['mode', 'detail', 'seed', 'width', 'springHeight', 'rise', 'wallThickness',
    'pierWidth', 'centerPierWidth', 'wingLength', 'parapetHeight', 'gateHeight', 'gateLift', 'gateLifts', 'stone'])
  if (Object.keys(options).some(key => !allowed.has(key)))
    throw new TypeError('Choose only mode, detail, seed, width, springHeight, rise, wallThickness, pierWidth, centerPierWidth, wingLength, parapetHeight, gateHeight, gateLift, gateLifts or stone.')
  const stoneType = options.stone ?? (mode === 'passage' ? 'limestone' : 'brick')
  if (!['limestone', 'sandstone', 'brick'].includes(stoneType)) throw new RangeError('Choose limestone, sandstone or brick.')
  const seed = options.seed ?? 1
  if (!Number.isInteger(seed) || !Number.isFinite(seed)) throw new TypeError('Choose an integer vault seed.')
  const [a, b] = points
  const length = Math.hypot(b.x - a.x, b.z - a.z)
  if (length < 2.8 - 1e-8 || length > 12 + 1e-8)
    throw new RangeError('Use two transverse endpoints 2.8 to 12 m apart.')
  const X = vec((b.x - a.x) / length, 0, (b.z - a.z) / length)
  const Z = vec(-X.z, 0, X.x)
  const center = vec((a.x + b.x) / 2, 0, (a.z + b.z) / 2)
  const width = number(options, 'width', mode === 'passage' ? 3.8 : 4.2, 2.8, 12)
  const springHeight = number(options, 'springHeight', 1.65, .65, 3.4)
  const rise = number(options, 'rise', mode === 'passage' ? .86 : .96, .3, 2.0)
  const wallThickness = number(options, 'wallThickness', .28, .18, .5)
  const pierWidth = number(options, 'pierWidth', .44, .32, .9)
  const centerPierWidth = mode === 'sluice' ? number(options, 'centerPierWidth', .56, .42, 1.1) : 0
  const wingLength = number(options, 'wingLength', mode === 'sluice' ? .85 : 0, 0, 2.2)
  const parapetHeight = number(options, 'parapetHeight', mode === 'sluice' ? .72 : 0, 0, 1.15)
  const span = mode === 'passage' ? length - 2 * pierWidth
    : (length - 2 * pierWidth - centerPierWidth) / 2
  if (span < .65) throw new RangeError('The endpoints leave less than 650 mm of clear arch opening.')
  if (mode === 'sluice' && centerPierWidth < 2 * wallThickness - 1e-8)
    throw new RangeError('Keep the center pier at least twice as wide as the arch wall thickness.')
  const gateHeight = mode === 'sluice' ? number(options, 'gateHeight', .9, .45, 2.0) : 0
  if (mode === 'passage' && (options.gateLift !== undefined || options.gateLifts !== undefined))
    throw new RangeError('gateLift is available only in sluice mode.')
  if (mode === 'passage' && options.gateHeight !== undefined)
    throw new RangeError('gateHeight is available only in sluice mode.')
  // Keep the advertised stroke reachable with decimal metre inputs.
  const stroke = Math.round((springHeight - gateHeight - .08) * 1e12) / 1e12
  if (mode === 'sluice' && stroke < 0)
    throw new RangeError('Keep the closed gate at least 80 mm below the spring line.')
  const maxGateLift = mode === 'sluice' ? clamp(stroke, 0, .6) : 0
  if (options.gateLifts !== undefined && options.gateLift !== undefined)
    throw new TypeError('Choose gateLift or a pair of gateLifts.')
  const lifts = options.gateLifts
  if (lifts !== undefined && (!Array.isArray(lifts) || lifts.length !== 2 ||
      !Number.isFinite(lifts[0]) || !Number.isFinite(lifts[1])))
    throw new TypeError('Supply two finite gateLifts in passage order.')
  const gateLifts = [0, 1].map(i => number(lifts ? {gateLift: lifts[i]} : options, 'gateLift', 0, 0, maxGateLift))
  if (mode === 'sluice' && wingLength > 0 && wingLength < .2)
    throw new RangeError('Use wing walls at least 0.2 m long or set wingLength to zero.')
  const openings = mode === 'passage'
    ? [{ id: 'passage-0', center: 0, clearSpan: span }]
    : [-1, 1].map((side, i) => ({ id: 'passage-' + i,
      center: side * (centerPierWidth / 2 + span / 2), clearSpan: span }))
  function at(s, t, y) { return center.clone().addScaledVector(X, s).addScaledVector(Z, t).setY(y) }
  const sampleGround = (s, t) => {
    const p = at(s, t, 0), y = heightAt(p.x, p.z)
    if (!finite(y)) throw new TypeError('heightAt(x, z) must return a finite local height in metres.')
    return y
  }
  let maxGround = -Infinity, minGround = Infinity
  const acrossN = Math.max(10, Math.ceil(length / .24)), depthN = Math.max(8, Math.ceil(width / .24))
  for (let i = 0; i <= acrossN; i++) for (let j = 0; j <= depthN; j++) {
    const s = -length / 2 + length * i / acrossN, t = -width / 2 + width * j / depthN
    const y = sampleGround(s, t)
    maxGround = Math.max(maxGround, y)
    minGround = Math.min(minGround, y)
  }
  const floorY = maxGround + .035
  const springY = floorY + springHeight
  const crownY = springY + rise
  const deckY = mode === 'sluice' ? crownY + wallThickness + .25 : undefined
  if (floorY - minGround > 3.5) throw new RangeError('Vault fill exceeds 3.5 m. Adjust its placement or terrain survey.')
  const arches = openings.map(opening => ({ ...opening, half: opening.clearSpan / 2,
    springY, crownY, floorY, rise, thickness: wallThickness }))
  const palettes = { limestone: [0xc6bba3, 0xb6a98f, 0xd1c4ab, 0x9d927d],
    sandstone: [0xc8ab82, 0xb99c75, 0xd0b48d, 0xa88d6c], brick: [0x885943, 0x9a6249, 0x704736, 0xa16a4e] }
  return { mode, detail, seed, stone: stoneType, palette: palettes[stoneType], points, length, width, span,
    springHeight, rise, wallThickness, pierWidth, centerPierWidth, wingLength, parapetHeight,
    gateHeight, gateLifts, maxGateLift, floorY, springY, crownY, deckY, X, Z, center, at, sampleGround, arches }
}

function ringPoint(site, arch, angle, t, outer = false) {
  const r = arch.half + (outer ? arch.thickness : 0)
  const x = arch.center + r * Math.cos(angle)
  const y = arch.springY + (arch.rise + (outer ? arch.thickness : 0)) * Math.sin(angle)
  return site.at(x, t, y)
}

function quad(batch, points, tone = 1) {
  const [a, b, , d] = points
  face(batch, ...points, a.distanceTo(b), a.distanceTo(d), tone)
}

function box(model, site, role, material, color, s0, s1, t0, t1, baseY, topY, info = {}, options = {}) {
  const from = site.at(s0, (t0 + t1) / 2, typeof topY === 'function' ? topY(s0, (t0 + t1) / 2) : topY)
  const to = site.at(s1, (t0 + t1) / 2, typeof topY === 'function' ? topY(s1, (t0 + t1) / 2) : topY)
  const level = fn => typeof fn === 'function' ? fn : () => fn
  const bottom = level(baseY), top = level(topY)
  const footprint = [[s0, t0], [s1, t0], [s1, t1], [s0, t1]]
  const lo = footprint.map(([s, t]) => site.at(s, t, bottom(s, t)))
  const hi = footprint.map(([s, t]) => site.at(s, t, top(s, t)))
  const yLo = Math.min(...lo.map(p => p.y)), yHi = Math.max(...hi.map(p => p.y))
  const colorScale = 1 + (random(model.plan.seed ^ (model.plan.parts.length * 3137)) - .5) * .12
  const part = model.add(role, material, color, { from: xyz(from), to: xyz(to), bottomY: yLo, topY: yHi,
    width: s1 - s0, depth: t1 - t0, ...info }, batch => {
    const topRing = [hi[0], hi[3], hi[2], hi[1]]
    quad(batch, topRing, colorScale)
    quad(batch, [lo[0], lo[1], lo[2], lo[3]], .68 * colorScale)
    const bottomRing = [lo[0], lo[3], lo[2], lo[1]]
    for (let i = 0; i < 4; i++) {
      const j = (i + 1) % 4
      const side = [bottomRing[i], bottomRing[j], topRing[j], topRing[i]]
      // The first UV edge is the grain direction. A shutter is boarded
      // vertically, whereas the rails run along the span.
      if (role === 'gate-plank') side.push(side.shift())
      quad(batch, side, .88 * colorScale)
    }
  })
  if (options.footing) for (let i = 0; i < 4; i++) {
    const p = lo[i], ground = site.sampleGround(footprint[i][0], footprint[i][1])
    model.plan.footings.push({ id: part.id, position: { ...xyz(p), y: ground }, embed: Math.max(0, ground - p.y) })
  }
  if (options.surfaceRole) {
    const points = [hi[0], hi[3], hi[2], hi[1]].map(xyz)
    model.plan.surfaces.push({ id: part.id, role: options.surfaceRole, points, below: yHi - yLo })
    if (options.cover) model.plan.vault.cover.push({ points })
  }
  return part
}

function archShell(model, site, arch, index, z0, z1) {
  const segments = site.detail === 'full' ? clamp(Math.ceil(Math.PI * arch.half / .19), 12, 48)
    : clamp(Math.ceil(Math.PI * arch.half / .38), 8, 28)
  const thetaN = 2 * Math.ceil(segments / 2)
  const depthN = Math.max(1, Math.ceil((z1 - z0) / (site.detail === 'full' ? .62 : 1.2)))
  const angles = Array.from({ length: thetaN + 1 }, (_, i) => Math.PI * i / thetaN)
  const depths = Array.from({ length: depthN + 1 }, (_, i) => z0 + (z1 - z0) * i / depthN)
  const tone = site.palette[0]
  const part = model.add('vault-barrel', 'stone', tone, { openingId: arch.id, clearSpan: arch.clearSpan,
    stationStart: z0, stationEnd: z1, springY: arch.springY, crownY: arch.crownY }, batch => {
    for (let i = 1; i < angles.length; i++) for (let j = 1; j < depths.length; j++) {
      const a = angles[i - 1], b = angles[i], t0 = depths[j - 1], t1 = depths[j]
      const inner = [ringPoint(site, arch, b, t0), ringPoint(site, arch, a, t0),
        ringPoint(site, arch, a, t1), ringPoint(site, arch, b, t1)]
      quad(batch, inner, .93)
      model.plan.vault.soffit.push(inner.map(xyz))
      const outer = [ringPoint(site, arch, a, t0, true), ringPoint(site, arch, b, t0, true),
        ringPoint(site, arch, b, t1, true), ringPoint(site, arch, a, t1, true)]
      quad(batch, outer, .82)
    }
    for (const t of [z0, z1]) for (let i = 1; i < angles.length; i++) {
      const a = angles[i - 1], b = angles[i]
      const q = [ringPoint(site, arch, a, t), ringPoint(site, arch, a, t, true),
        ringPoint(site, arch, b, t, true), ringPoint(site, arch, b, t)]
      quad(batch, t === z0 ? q.reverse() : q, .78)
    }
    for (const theta of [0, Math.PI]) {
      const inner0 = ringPoint(site, arch, theta, z0), inner1 = ringPoint(site, arch, theta, z1)
      const outer0 = ringPoint(site, arch, theta, z0, true), outer1 = ringPoint(site, arch, theta, z1, true)
      const q = [inner0, inner1, outer1, outer0]
      quad(batch, theta === 0 ? q.reverse() : q, .8)
    }
  })
  return { thetaN, angles, depths, part}
}

// Passage roofs follow the extrados while their solid side piers remain flat.
// The cover spans the complete footprint, so queries under the piers block
// while the matching soffit panels preserve clearance through the arch.
function passageCover(site, arch, angles) {
  const edge = site.width / 2, limit = site.length / 2
  const rows = angles.map(a => [-edge, edge].map(t => ringPoint(site, arch, a, t, true)))
  if (arch.half + arch.thickness < limit - 1e-8) {
    const flat = s => [-edge, edge].map(t => site.at(s, t, arch.springY))
    rows.unshift(flat(limit))
    rows.push(flat(-limit))
  }
  for (let i = 1; i < rows.length; i++) {
    const points = [rows[i][0], rows[i][1], rows[i - 1][1], rows[i - 1][0]].map(xyz)
    site.plan.vault.cover.push({ points })
  }
}

function archRings(model, site, arch, portal, nTheta) {
  const depth = Math.min(.25, site.width * .09), lip = .012
  const t0 = portal < 0 ? -site.width / 2 - lip : site.width / 2 - depth
  const t1 = portal < 0 ? -site.width / 2 + depth : site.width / 2 + lip
  // Use the barrel's exact radial cuts. A keystone straddles the apex.
  // Leave the opening clear through the entire portal, including the
  // centreline where a gap would make the walk query hit a wall.
  for (let i = 0; i < nTheta;) {
    const key = i === nTheta / 2 - 1
    const end = i + (key ? 2 : 1)
    const start = i
    const role = key ? 'keystone' : 'voussoir'
    const color = key ? limestone : site.palette[i % site.palette.length]
    model.add(role,'stone',color,{openingId:arch.id,keystone:key,
      angleStart:Math.PI*i/nTheta,angleEnd:Math.PI*end/nTheta,portal,clearSpan:arch.clearSpan},batch=>{
      for(let j=start;j<end;j++){
        const a = Math.PI*j/nTheta, b = Math.PI*(j+1)/nTheta
        const innerA0 = ringPoint(site, arch, a, t0), innerB0 = ringPoint(site, arch, b, t0)
        const outerA0 = ringPoint(site, arch, a, t0, true), outerB0 = ringPoint(site, arch, b, t0, true)
        const innerA1 = ringPoint(site, arch, a, t1), innerB1 = ringPoint(site, arch, b, t1)
        const outerA1 = ringPoint(site, arch, a, t1, true), outerB1 = ringPoint(site, arch, b, t1, true)
        const soffit=[innerB0,innerA0,innerA1,innerB1]
        quad(batch,soffit,.9)
        model.plan.vault.soffit.push(soffit.map(xyz))
        quad(batch,[outerA0,outerB0,outerB1,outerA1],1.02)
        quad(batch,[innerA0,innerB0,outerB0,outerA0],.94)
        quad(batch,[innerB1,innerA1,outerA1,outerB1],.94)
        if(j===start)quad(batch,[innerA0,outerA0,outerA1,innerA1],.8)
        if(j===end-1)quad(batch,[innerB0,innerB1,outerB1,outerB0],.8)
      }
    })
    i=end
  }
}

function archFloor(model, site, arch) {
  box(model, site, site.mode === 'sluice' ? 'channel-floor' : 'floor', 'stone', limestone,
    arch.center - arch.half, arch.center + arch.half, -site.width / 2, site.width / 2,
    (s, t) => site.sampleGround(s, t) - .14, site.floorY,
    { openingId: arch.id }, { surfaceRole: site.mode === 'sluice' ? 'channel-floor' : 'floor', footing: true })
}

function sluicePiers(model, site) {
  const half = site.length / 2, outer = site.pierWidth, center = site.centerPierWidth / 2
  const deckBase = site.deckY - .24, gap = .003
  const supports = [
    { id: 'left', s0: -half, s1: -half + outer, color: stone },
    { id: 'center', s0: -center, s1: center, color: limestone },
    { id: 'right', s0: half - outer, s1: half, color: stone }
  ]
  for (const support of supports) {
    const bottom = (s, t) => site.sampleGround(s, t) - .08
    const height = (s, t) => deckBase - bottom(s, t)
    for (let course = 0; course < 3; course++) {
      const base = (s, t) => bottom(s, t) + height(s, t) * course / 3 + (course ? gap : 0)
      const top = (s, t) => deckBase - (course === 2 ? .012 : 0) - height(s, t) * (2 - course) / 3 - (course < 2 ? gap : 0)
      box(model, site, 'pier', 'stone', support.color, support.s0, support.s1,
        -site.width / 2, site.width / 2, base, top,
        { pier: support.id, course }, { footing: course === 0 })
    }
    box(model, site, 'pier-core', 'stone', 0x918875, support.s0 + .006, support.s1 - .006,
      -site.width / 2 + .006, site.width / 2 - .006,
      (s, t) => bottom(s, t) + .004, deckBase - .124, { pier: support.id })
    box(model, site, 'pier-cap', 'stone', limestone, support.s0 - .04, support.s1 + .04,
      -site.width / 2 - .04, site.width / 2 + .04, deckBase - .12, deckBase - .002,
      { pier: support.id })
  }
}

function gate(model, site, arch, index) {
  const lift = site.gateLifts[index]
  const bottomY = site.floorY + lift, topY = bottomY + site.gateHeight
  const z = -site.width / 2 + .14, thick = .075
  const count = Math.max(7, Math.ceil(arch.clearSpan / (site.detail === 'full' ? .135 : .21)))
  const first = arch.center - arch.half, last = arch.center + arch.half
  const id = 'gate-' + index, fixed = { openingId: arch.id, gate: index }
  const moving = { ...fixed, parent: id }, partIds = [], planks = []
  // Boards butt edge to edge. Both stiffeners bear on the upstream face
  // and stop short of the two guide channels, even at maximum lift.
  const at = i => first + arch.clearSpan * i / count
  for (let i = 0; i < count; i++) {
    const p = box(model, site, 'gate-plank', 'wood', timber + (i % 3) * 0x030403,
      at(i), at(i + 1), z, z + thick, bottomY, topY, { ...moving, board: i })
    planks.push(p.id)
    partIds.push(p.id)
  }
  for (const [rail, y] of [['lower', bottomY + .075], ['upper', topY - .15]]) {
    partIds.push(box(model, site, 'gate-rail', 'wood', 0x523922, first + .055, last - .055,
      z - .05, z, y, y + .085, { ...moving, rail }).id)
  }
  // Opposed guide flanges hold the boards with 3 mm running clearance.
  // Fixed screws pass through sliding nuts on the upper rail. Both end
  // bearings stay on the guide, clear of the masonry and the moving leaves.
  const inset = .148
  for (const side of [-1, 1]) {
    const edge = side === -1 ? first : last, x = d => edge - side * d
    const pair = (a, b) => side === -1 ? [x(a), x(b)] : [x(b), x(a)]
    for (const [front, back] of [[-.056, -.003], [thick + .003, thick + .038]]) {
      box(model, site, 'gate-guide', 'metal', iron, ...pair(0, .048), z + front, z + back,
        site.floorY, arch.springY - .005, { ...fixed, side })
    }
    const lower = site.floorY + .046, upper = arch.springY - .071
    for (const base of [site.floorY, upper]) {
      box(model, site, 'gate-bearing', 'metal', iron, ...pair(0, inset), z - .126, z - .056,
        base, base + .046, { ...fixed, side })
    }
    const screw = y => site.at(x(.105), z - .092, y)
    strand(model, 'gate-spindle', 0x726857, [screw(lower), screw(upper)], .026,
      { material: 'metal', stripe: false, info: { ...fixed, side } })
    partIds.push(box(model, site, 'gate-lug', 'metal', 0x957649, ...pair(.074, .136),
      z - .121, z - .05, topY - .139, topY - .077, { ...moving, side }).id)
  }
  const blockingPlane = [site.at(first, z, bottomY), site.at(last, z, bottomY),
    site.at(last, z + thick, bottomY), site.at(first, z + thick, bottomY)].map(xyz)
  const soffitIndex = site.plan.vault.soffit.push(blockingPlane) - 1
  site.plan.vault.gates.push({ id, openingId: arch.id, lift, maxLift: site.maxGateLift,
    bottomY, topY, height: site.gateHeight, width: arch.clearSpan, clearWidth: arch.clearSpan - 2 * inset,
    z, planks, partIds, blockingPlane, soffitIndex })
}

function spandrel(model,site,arch,angles){
  const deckBase=site.deckY-.24
  const left=arch.center-arch.half, right=arch.center+arch.half
  const z=site.width/2
  // The straight edges of the individual arch blocks determine the true
  // extrados. Sampling a second ellipse here leaves light leaks.
  for(let i=1;i<angles.length;i++){
    const cut=t=>({s:arch.center+(arch.half+arch.thickness)*Math.cos(t),
      y:arch.springY+(arch.rise+arch.thickness)*Math.sin(t)})
    const a=cut(angles[i]),b=cut(angles[i-1])
    const s0=Math.max(left,a.s),s1=Math.min(right,b.s)
    if(s1-s0<1e-7)continue
    const bearing=s=>a.y+(b.y-a.y)*(s-a.s)/(b.s-a.s)
    box(model,site,'brick-spandrel','stone',brick,s0,s1,-z,z,bearing,deckBase,{openingId:arch.id,course:i-1})
  }
}

function wingWalls(model, site) {
  if (site.mode !== 'sluice' || site.wingLength <= 0) return
  const half = site.length / 2, wing = site.wingLength
  for (const portal of [-1, 1]) for (const side of [-1, 1]) {
    const s0 = side < 0 ? -half - .23 : half
    const s1 = side < 0 ? -half : half + .23
    const t0 = portal < 0 ? -site.width / 2 - wing : site.width / 2 - .18
    const t1 = portal < 0 ? -site.width / 2 + .18 : site.width / 2 + wing
    const bankLevel = (s, t) => {
      const progress = clamp((Math.abs(t) - site.width / 2) / wing, 0, 1)
      const nearTop = site.deckY - .16
      const farTop = Math.max(site.floorY + .22, site.sampleGround(s, t) + .25)
      return nearTop + (farTop - nearTop) * progress
    }
    box(model, site, 'wing-wall', 'stone', stone, s0, s1, t0, t1,
      (s, t) => site.sampleGround(s, t) - .08, bankLevel, { side, portal }, { footing: true })
    box(model, site, 'wing-cap', 'stone', limestone, s0 - .035, s1 + .035, t0 - .035, t1 + .035,
      bankLevel, (s, t) => bankLevel(s, t) + .11, { side, portal })
  }
}

export function buildVault(kind, points, options = {}, heightAt = () => 0, site) {
  const f = survey(kind, points, options, heightAt)
  const anchors = points.map(({ x, z }) => ({ x, z }))
  const plan = { kind, mode: f.mode, anchors, closed: false, width: f.width,
    detail: f.detail, seed: f.seed, parts: [], footings: [], surfaces: [], connectors: [],
    vault: { mode: f.mode, span: f.length, width: f.width, floorY: f.floorY,
      center: xyz(f.center.clone().setY(f.floorY)), xAxis: xyz(f.X), zAxis: xyz(f.Z),
      springY: f.springY, crownY: f.crownY, clearHeight: f.springHeight + f.rise,
      springHeight: f.springHeight, rise: f.rise, wallThickness: f.wallThickness,
      gateLift: f.gateLifts[0], gateHeight: f.gateHeight || undefined,
      soffit: [], cover: [], passages: [], gates: [] } }
  const model = new Assembly(plan)
  const modelSite = { ...f, plan, model }
  const ringDepth = Math.min(.25, f.width * .09)
  const coreStart = -f.width / 2 + ringDepth, coreEnd = f.width / 2 - ringDepth
  for (const arch of f.arches) {
    const portalPoints = [-f.width / 2, f.width / 2].map(t => xyz(f.at(arch.center, t, f.floorY)))
    const passage = { id: arch.id, center: xyz(f.at(arch.center, 0, f.floorY)),
      portalStations: [-f.width / 2, f.width / 2], portals: portalPoints, clearSpan: arch.clearSpan,
      floorY: f.floorY, springY: f.springY, crownY: f.crownY, clearHeight: f.springHeight + f.rise,
      depth: f.width }
    plan.vault.passages.push(passage)
    archFloor(model, modelSite, arch)
    const left = arch.center - arch.half, right = arch.center + arch.half
    if (f.mode === 'passage') {
      // These outside jambs leave the centre of the passage clear at floor level.
      box(model, modelSite, 'jamb', 'stone', stone, -f.length / 2, left, -f.width / 2, f.width / 2,
        (s, t) => f.sampleGround(s, t) - .08, f.springY, { side: -1 }, { footing: true })
      box(model, modelSite, 'jamb', 'stone', stone, right, f.length / 2, -f.width / 2, f.width / 2,
        (s, t) => f.sampleGround(s, t) - .08, f.springY, { side: 1 }, { footing: true })
    }
    const shell = archShell(model, modelSite, arch, plan.vault.passages.length - 1, coreStart, coreEnd)
    if (f.mode === 'passage') passageCover(modelSite, arch, shell.angles)
    for (const portal of [-1, 1]) archRings(model, modelSite, arch, portal, shell.thetaN)
    passage.shellPart = shell.part.id
    if (f.mode === 'sluice') {
      spandrel(model, modelSite, arch, shell.angles)
      gate(model, modelSite, arch, plan.vault.gates.length)
    }
    for (const portal of [-1, 1]) {
      const z = portal * f.width / 2
      const pos = xyz(f.at(arch.center, z, f.floorY))
      plan.connectors.push({ id: arch.id + (portal < 0 ? '-start' : '-end'),
        position: pos, direction: xyz(f.Z.clone().multiplyScalar(portal)), width: arch.clearSpan, passage: arch.id })
    }
  }
  if (f.mode === 'sluice') {
    const deckBase = f.deckY - .24
    sluicePiers(model, modelSite)
    box(model, modelSite, 'deck', 'stone', limestone, -f.length / 2, f.length / 2,
      -f.width / 2, f.width / 2, deckBase, f.deckY, { thickness: .24 },
      { surfaceRole: 'deck', cover: true })
    if (f.parapetHeight > 0) for (const side of [-1, 1]) {
      const t0 = side < 0 ? -f.width / 2 : f.width / 2 - .2, t1 = t0 + .2
      box(model, modelSite, 'parapet', 'stone', stone, -f.length / 2, f.length / 2,
        t0, t1, f.deckY, f.deckY + f.parapetHeight, { side })
      box(model, modelSite, 'parapet-cap', 'stone', limestone,
        -f.length / 2 - .035, f.length / 2 + .035, t0 - .035, t1 + .035,
        f.deckY + f.parapetHeight - .08, f.deckY + f.parapetHeight + .03, { side })
      for (const end of [-1, 1]) {
        const s0 = end < 0 ? -f.length / 2 : f.length / 2 - .32
        const s1 = end < 0 ? -f.length / 2 + .32 : f.length / 2
        box(model, modelSite, 'parapet-post', 'stone', limestone, s0, s1, t0 - .06, t1 + .06,
          f.deckY + f.parapetHeight, f.deckY + f.parapetHeight + .12, { side, end })
      }
    }
    wingWalls(model, modelSite)
    for (const portal of [-1, 1]) plan.connectors.push({ id: portal < 0 ? 'deck-start' : 'deck-end',
      position: xyz(f.at(portal * f.length / 2, 0, f.deckY)),
      direction: xyz(f.X.clone().multiplyScalar(portal)), width: f.width })
  }
  for (const mesh of site?.meshes ?? []) {
    for (const arch of f.arches) {
      const openingFootprint = [
        xyz(f.at(arch.center - arch.half, -f.width / 2, f.floorY)),
        xyz(f.at(arch.center + arch.half, -f.width / 2, f.floorY)),
        xyz(f.at(arch.center + arch.half, f.width / 2, f.floorY)),
        xyz(f.at(arch.center - arch.half, f.width / 2, f.floorY))
      ]
      if (mesh.lift(openingFootprint, { above: f.springHeight + f.rise }) > 0)
        throw new RangeError('A terrain solid enters the vault opening. Move the vault or clear its passage.')
    }
  }
  return model.compile()
}
