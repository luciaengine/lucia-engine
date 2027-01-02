import { chevron, treadHeight } from './tread.js'

// Distances in metres. Forward is the direction of travel, positive across
// points right. The sole chart is mirrored at the load-bearing outside edge.
export const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x))
export function smooth(a, b, x) {
  const t = clamp((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}
export function hash(x, y, seed) {
  let m = Math.imul(x, 1597334677) ^ Math.imul(y, 3812015801) ^ seed
  m = Math.imul(m ^ (m >>> 16), 0x7feb352d)
  m = Math.imul(m ^ (m >>> 15), 0x846ca68b)
  return ((m ^ (m >>> 16)) >>> 0) / 4294967296
}

export function grain(x, y, seed) {
  const i = Math.floor(x), j = Math.floor(y)
  const u = smooth(0, 1, x - i), v = smooth(0, 1, y - j)
  return (hash(i, j, seed) * (1 - u) + hash(i + 1, j, seed) * u) * (1 - v) +
    (hash(i, j + 1, seed) * (1 - u) + hash(i + 1, j + 1, seed) * u) * v - .5
}

// Cohesive topsoil breaks into tilted clods (peds). The distance to
// the second seed cuts a narrow seam between two faces. Interspersed
// ductile regions deform in a single piece. Bake once per new column.
export function fracturePlane(x, z, seed, warp, crust = false) {
  const ductile = grain(x * 3.71, z * 4.12, seed + 313)
  const fracture = crust ? 1 : smooth(-.29, .21, ductile + .16 * warp)
  if (fracture === 0) return 0
  const u = x * 12.32 + z * 4.87 + (crust ? .247 : .064) * warp
  const v = z * 8.86 - x * 3.55 + (crust ? .124 : .042) * warp
  let first = 5, second = 5, face = 0
  for (let b = -1; b <= 1; b++) for (let a = -1; a <= 1; a++) {
    const i = Math.floor(u) + a, j = Math.floor(v) + b
    const dx = u - i - .09 - .82 * hash(i, j, seed + 103)
    const dz = v - j - .09 - .82 * hash(i, j, seed + 156)
    const d = dx * dx + dz * dz
    if (d < first) {
      second = first
      first = d
      face = .38 + .93 * hash(i, j, seed + 113) - .81 * dx + .52 * dz
    } else second = Math.min(d, second)
  }
  const split = smooth(.013, .108, Math.sqrt(second) - Math.sqrt(first))
  return Math.round(127 * fracture * clamp(face * split - .73, -1, 1))
}

const defaults = {
  boot: [.115, .29], barefoot: [.104, .256], paw: [.082, .098], hoof: [.127, .138],
  tyre: [.275, .27], sledge: [.043, .31], body: [.42, .65],
}

export function shapeState() {
  return {
    type: 'boot', dragged: false, striding: false, granular: false, clay: false, snow: false, side: 1, ax: 0, az: 0, x: 0, z: 0, reverse: 1, dx: 0, dz: -1,
    distance: 0, phase: 1, run: 0, limp: 0, slope: 0, impact: 0, speed: 0, slip: 0,
    steer: 0, travel: 0, rollRate: 1, skew: 0, acrossScale: 1, load: 1, r: 0, half: 0, slide: 0, pitch: 0, rolling: false,
    tread: 'van', facingX: 0, facingZ: -1, depthScale: 1, slot: 0, border: 0,
    shoulder: 0, lateral: 0, relief: 0, weight: 0, firstLoad: 0, loadRate: 0, radius: 0, extent: 0,
  }
}

// One scratch record per bed. A borrowed contact never escapes stamp().
export function prepare(s, mark) {
  const { x, z, fromX = x, fromZ = z, dx = 0, dz = -1 } = mark
  const type = mark.kind === 'foot' || !mark.kind ? (mark.profile ?? 'boot') : mark.kind
  const size = defaults[type]
  if (!Array.isArray(size)) throw RangeError('Unknown contact profile')
  const pressure = mark.pressure ?? 1
  const width = mark.width ?? size[0], length = mark.length ?? size[1]
  if (pressure < 0 || !(width > 0 && length > 0)) return false
  const vx = x - fromX, vz = z - fromZ, distance = Math.sqrt(vx * vx + vz * vz)
  const norm = Math.sqrt(dx * dx + dz * dz)
  const facingX = norm > 1e-6 ? dx / norm : 0, facingZ = norm > 1e-6 ? dz / norm : -1
  if (!Number.isFinite(distance + width + length + pressure + norm)) return false
  s.type = type
  s.dragged = type === 'body' && !!mark.drag
  s.ax = fromX
  s.az = fromZ
  s.x = x
  s.z = z
  s.reverse = vx * facingX + vz * facingZ < 0 ? -1 : 1
  s.dx = distance > 1e-5 ? vx / distance : facingX
  s.dz = distance > 1e-5 ? vz / distance : facingZ
  s.distance = distance
  s.side = mark.side < 0 ? -1 : 1
  s.phase = clamp(mark.phase ?? 1)
  s.run = mark.gait === 'run' ? 1 : 0
  s.limp = mark.gait === 'limp' ? (mark.favour === s.side ? 1 : -1) : 0
  if (mark.gait === 'limp' && mark.favour == null) s.limp = s.side
  s.slope = clamp(mark.slope ?? 0, -.8, .8)
  s.impact = clamp(mark.impact ?? 0)
  s.speed = clamp(mark.speed ?? (type === 'tyre' ? 3 : 1.4), 0, 60)
  s.slip = clamp(mark.slip ?? 0, -2, 2)
  const turn = (facingZ * s.dx - facingX * s.dz) * s.reverse
  s.steer = clamp((mark.steer ?? 0) + turn, -1, 1)
  const tyre = type === 'tyre'
  s.rolling = tyre || type === 'sledge'
  s.travel = mark.travel ?? (mark.fromTravel ?? 0) + s.reverse * distance * (1 + s.slip)
  if (tyre) {
    const yaw = clamp(Math.asin(clamp(turn, -1, 1)) + (mark.steer ?? 0), -1.38, 1.38)
    s.skew = Math.tan(yaw)
    s.acrossScale = 1 / Math.cos(yaw)
    s.rollRate = mark.fromTravel != null && distance > 1e-5 ?
      (s.travel - mark.fromTravel) / distance : s.reverse * (1 + s.slip)
    if (!Number.isFinite(s.rollRate + s.skew)) return false
  }
  const scale = 1 + s.impact * .28 + s.run * .22 - s.limp * .25
  const last = clamp(pressure * scale * (1 + s.side * clamp(mark.transfer ?? 0, -.7, .7)), 0, 2)
  s.firstLoad = s.rolling && distance > 1e-5 ?
    clamp((mark.fromPressure ?? pressure) * scale *
      (1 + s.side * clamp(mark.fromTransfer ?? mark.transfer ?? 0, -.7, .7)), 0, 2) : last
  s.loadRate = distance > 1e-5 ? (last - s.firstLoad) / distance : 0
  s.load = Math.max(last, s.firstLoad)
  if (!(s.load > 0)) return false
  s.radius = width * .5
  s.extent = length * .5
  s.r = s.radius * (tyre ? .84 + .16 * s.load : 1)
  s.half = s.extent * (tyre ? .72 + .28 * s.load : 1)
  s.slide = clamp(mark.slide ?? (mark.drag ? .036 : .004 + s.run * .008 + Math.abs(s.slope) * .01), -.08, .08)
  s.pitch = Math.max(.018, mark.pitch ?? (tyre ? width * .36 : .032))
  s.tread = mark.tread ?? (width < .1 ? 'bike' : width < .24 ? 'van' : 'truck')
  s.facingX = facingX
  s.facingZ = facingZ
  s.depthScale = type === 'sledge' ? .53 : type === 'paw' ? .43 : type === 'barefoot' ? .77 :
    type === 'hoof' ? 1.12 : tyre ? 1.27 : 1
  return Number.isFinite(s.r + s.half + s.speed + s.load + s.travel + s.phase + s.steer + s.slip + s.slope + s.pitch + s.slide)
}

function oval(u, t, x, y, width, length) {
  const a = (u - x) / width, b = (t - y) / length
  return 1 - a * a - b * b
}
const toeX = [-.609, -.1, .274, .588, .821]
const toeY = [.916, .931, .91, .871, .831]
const toeWidth = [.303, .179, .156, .133, .116]
const digitX = [-.73, -.267, .227, .709]
const digitY = [.658, .803, .815, .663]
const ridge = t => Math.abs(t - Math.floor(t) - .5)

function pad(s, u, t) {
  // A three-lobed metacarpal pad and four offset, independently loaded digits.
  let f = Math.max(oval(u, t, -.34, .264, .415, .191),
    oval(u, t, .34, .249, .393, .194), oval(u, t, .01, .355, .465, .205))
  let p = f * .185
  for (let i = 0; i < 4; i++) {
    const x = digitX[i], y = digitY[i]
    p = Math.max(p, .13 * oval(u + (t - y) * x * .83, t, x, y, .234, .151))
  }
  s.relief = .63 + .28 * smooth(0, .13, p)
  return p * s.r
}

function hoof(s, u, t) {
  const y = (t - .47) * 2
  const d = Math.sqrt(u * u * (.93 + .22 * y) + y * y)
  const wall = smooth(.66, .84, d)
  const frog = smooth(.04, -.04, Math.abs(u) + .49 * t - .35) * smooth(.67, .38, t)
  s.relief = .44 + .55 * wall + .38 * frog
  return (1 - d - smooth(.35, .1, t) * smooth(.56, .12, Math.abs(u)) * .42) * s.r
}

// Signed clearance to a tread block with clipped corners. Distances
// stay in metres so changing the repeat does not scale the bevel.
function block(x, y, bevel) {
  return Math.min(x, y, .7071 * (x + y - bevel))
}

function sole(s, u, t, grit) {
  const bare = s.type === 'barefoot'
  const arch = smooth(.21, .415, t) * smooth(.634, .415, t)
  const ball = smooth(.42, .617, t) * smooth(.84, .66, t)
  const toe = smooth(.63, .949, t)
  const roll = smooth(0, .33, t) * smooth(.72, .24, t)
  const lean = s.limp * .08 + .1 * s.slope
  u -= .024 + roll * .07 - .102 * toe + lean * (t - .37)
  // The medial arch bites much deeper than the lateral waist. End caps are
  // elliptical and oblique, independent of the heel/ball pressure curve.
  const inside = smooth(.253, -.34, u)
  const waist = bare ? .41 : .206
  const radius = (bare ? .61 : .79) + (bare ? .29 : .141) * smooth(.22, .58, t)
    + .096 * ball - waist * arch - .046 * toe
  const a = (u - arch * (bare ? .342 : .098)) / radius
  const b = Math.max(0, (.139 - t) / .149,
    (t - (bare ? .669 : .812) + (bare ? .033 : .034) * u) / (bare ? .122 : .187))
  let border = (1 - Math.sqrt(a * a + b * b)) * radius * s.r
  let force = .69 + .219 * smooth(.32, .126, t) + .265 * ball -
    (bare ? .193 + .117 * inside : .082 + .075 * inside) * arch + .24 * toe
  force += (.42 * ball + .27 * toe - .37 * (1 - smooth(.18, .47, t))) * (s.run + s.slope * .51)
  force *= 1 + .14 * u * (1 - t * 1.8) + .09 * s.limp * u
  if (bare && s.granular && t > .57) {
    // On loose sand the disturbed forefoot is a single patch. Let grains
    // slide into the gaps instead of excavating and banking five tiny pits.
    const blend = smooth(.57, .706, t)
    const front = Math.max(0, t - .75 + .044 * u + .015 * u * u) / .273
    // The last pad lies almost on the outer edge. Leave enough loose
    // material beyond it for the wall to slump without filling it in.
    const width = .971 + .112 * smooth(.36, .86, u) * smooth(.708, .786, t)
    const outline = (1 - Math.sqrt(Math.sqrt((u / width) ** 4 + front ** 4))) * s.r
    border += blend * (outline - border)
    let lobe = 0
    for (let i = 0; i < 5; i++) {
      const x = toeX[i] + (i === 4 ? .029 : i === 3 ? -.018 : 0)
      const d = oval(u, t, x, toeY[i] - .018, toeWidth[i] * 1.12, i ? .082 - .006 * i : .099)
      // A low saddle between the toes stays connected to the metatarsals.
      // Let the largest pad carry the most weight, even after relaxation.
      const w = clamp(.97 * d + .11)
      lobe = Math.max(lobe, w * (1.51 - .51 * w) * (i ? .892 - .059 * i : .992))
    }
    const crease = .318 - .048 * u + .019 * grit
    const relief = (crease + lobe) * (1 + .21 * s.run + .26 * s.slope)
    force += smooth(.671 - .032 * u, .815 - .032 * u, t) * (relief - force)
    force *= .82 + .18 * smooth(0, .014, border)
  } else if (bare) {
    // Load the proximal phalanges lightly between the metatarsal heads
    // and toe pads. The crease is shallowest under the great toe. The
    // smaller toes fan outward from the ball under load.
    if (t > .63) for (let i = 0; i < 5; i++) {
      const w = toeWidth[i]
      const root = .698 - .033 * toeX[i]
      const reach = clamp((t - root) / (toeY[i] - root))
      const axis = toeX[i] * (.78 + .22 * reach)
      const v = oval(u, t, toeX[i], toeY[i], w, i ? .064 - .0032 * i : .088)
      const bridge = oval(u, t, axis, .5 * (root + toeY[i]), w * (i ? .84 : .91),
        .56 * (toeY[i] - root) + .019)
      const d = Math.max(v, bridge * .84) * w * s.r
      if (d > border) {
        border = d
        const pad = (i ? 1.048 - .071 * i : 1.115) * (.81 + .21 * clamp(v))
        const crease = (i ? .435 - .026 * i : .604) + .26 * (1 - smooth(0, .48, reach))
        force = (crease + (pad - crease) * smooth(.48, .9, reach)) * (1 + .25 * s.run + .38 * s.slope)
      }
    }
    force *= .74 + .26 * smooth(0, .014, border)
  } else if (s.clay) {
    // Chamfered centre blocks reverse rake at the instep. Side bars
    // straddle the joints. The clay left in each gap is still loaded
    // by the backing, so these edges stay attached to the floor.
    const edge = Math.abs(u)
    const heel = 1 - smooth(.27, .395, t)
    const pitch = t * (2 * s.half / s.pitch) + .094 * u + .026 * grit
    const centre = block(s.r * (.198 - Math.abs(edge - .264)),
      s.pitch * (.298 - ridge(pitch + (.497 - .77 * heel) * edge)), .0036)
    const flank = block(s.r * (.174 - Math.abs(edge - .698)),
      s.pitch * (.332 - ridge(pitch + .413 - .254 * edge)), .0031)
    const bite = smooth(-.00127, .00104, Math.max(centre, flank))
    const transfer = clamp(.941 + .43 * grit - .37 * Math.abs(s.slip) - .36 * arch)
    // The rolling toe closes the last channels first on the loaded
    // medial side. The final thrust leaves a shared shallow toe cut.
    const tip = smooth(.694, .931, t - .047 * u)
    s.slot = (1 - bite) * transfer * smooth(.0008, .006, border) * (1 - .9 * tip)
    force += .04 * bite * transfer + tip * (.12 - .064 * u) - .136 * s.slot - .082 * smooth(.057, .013, Math.abs(t - .326))
    force += .115 * smooth(.69, .86, t) * smooth(.914, .768, t)
  } else {
    // Broken heel bars, staggered perimeter blocks and a chevron under the
    // metatarsals. Soft spots and unloading leave parts of the tread unreadable.
    const edge = Math.abs(u)
    const tread = t * (2 * s.half / s.pitch) + Math.max(.03, t - .4) * .6
    const cross = ridge(tread + (-.29 + .76 * smooth(.292, .382, t)) * edge + .09 * u)
    const grooves = smooth(.21, .34, cross) * smooth(.88, .61, edge)
    const shoulder = smooth(.49, .69, edge) * smooth(.12, .219, ridge(tread - .34 * edge))
    const voids = Math.max(grooves, shoulder, smooth(.108, .023, Math.abs(edge - .48)))
    const transfer = smooth(-.29, .155, grit + .12 * s.load) * (1 - Math.abs(s.slip) * .34) *
      (s.snow ? smooth(.008, .023, border) : 1)
    s.slot = voids * (.66 + .34 * transfer) * (s.snow ? smooth(.007, .019, border) : smooth(.002, .009, border))
    force -= (.106 * voids + .091 * smooth(.061, .016, Math.abs(t - .326))) * transfer * smooth(.002, .015, border)
    if (s.snow) force -= .144 * s.slot * (.65 + .35 * transfer)
    force += .132 * smooth(.69, .86, t) * smooth(.914, .768, t)
  }
  s.relief = force
  return border
}

// Signed distance is positive under the sole. Output is written on s so that
// one million pressure evaluations need no hit or gradient allocations.
export function profile(s, x, y, grit, blur) {
  const along = clamp(y, 0, s.distance)
  const v = (y - along) * s.reverse
  let across = x * s.reverse
  let border, shoulder = 1
  s.slot = 0
  s.weight = s.firstLoad + s.loadRate * along
  if (s.rolling) {
    const tyre = s.type === 'tyre'
    const r = tyre ? s.radius * (.84 + .16 * s.weight) : s.r
    const half = tyre ? s.extent * (.72 + .28 * s.weight) : s.half
    const end = v / half
    across -= v * s.steer * .62 + s.slip * s.steer * r * .13
    const u = across / r, a = Math.abs(u)
    const arc = Math.sqrt(a * a + end * end)
    border = (1 - arc) * Math.min(r, half)
    shoulder = smooth(.96, .24, Math.abs(end)) * smooth(.38, .82, a) * (s.weight / s.load)
    if (tyre && s.clay && s.tread === 'truck') {
      // Intersect the axle with this column's travel line. Steering
      // changes both the crossing time and the coordinate along the axle.
      // Load changes how far it cuts, never the spacing of the rubber.
      const distance = s.travel + (y + x * s.skew - s.distance) * s.rollRate
      // Wet clay slumps against the lug as it lifts. A few millimetres of
      // rounding also keep each flank wider than one column of the grid.
      const mould = x * s.reverse * s.acrossScale / s.radius, turn = distance / s.pitch
      const rubber = (.5 * treadHeight(mould, turn) + .25 * treadHeight(mould, turn - .052) +
        .25 * treadHeight(mould, turn + .052)) / .0195
      const drift = Math.abs(s.slip)
      const print = smooth(.07, .88, s.weight) * (1 - smooth(.03, 1.2, drift))
      const crown = 1 - .63 * smooth(.58, 1.03, a)
      const bite = print * smooth(.968, .29, Math.abs(end)) * smooth(.983, .61, a)
      s.relief = (.566 + .081 * s.weight + .195 * drift + .113 * u * s.steer +
        rubber * bite * .359) * crown * (1 - .48 * end * end)
      s.slot = (1 - rubber) * bite
      // The travelling bow rolls forward. At rest it becomes two banks.
      const bow = smooth(.34, .94, end * s.reverse) * smooth(1.46, 1.06, end * s.reverse)
      shoulder += bow * .97 * smooth(.1, 1.55, s.speed) * smooth(1.07, .29, a)
    } else if (tyre) {
      // Trace a rolling coordinate through the entire sweep. The shoulder
      // sinks under load. A slipping wheel smears a lug in the travel direction.
      const distance = s.travel + (y - s.distance) * s.reverse * (1 + s.slip)
      const track = distance / s.pitch + u * s.steer * .49 + grit * (.072 + .16 * Math.abs(s.slip))
      const drift = Math.abs(s.slip)
      const lane = u > 0 ? .43 : .0
      const gap = s.tread === 'bike' ? ridge(track - a * .41 + lane) :
        s.tread === 'van' ? Math.min(ridge(track + a * .27 + lane), ridge(u * 2.45) * 1.73) :
        ridge(track - chevron(a, u))
      const edge = Math.min(.38, .077 + blur / s.pitch * .46 + .12 * drift)
      let rubber = smooth(.218 - edge, .23 + edge, gap)
      if (s.tread !== 'bike') rubber *= smooth(.014, .093, a) * (1 - .41 * smooth(.083, .016, Math.abs(a - .535)))
      const print = smooth(.07, .88, s.weight) * (1 - smooth(.03, 1.2, drift))
      const lug = print * smooth(.99, .682, arc)
      s.relief = (.782 + .094 * s.weight + .172 * drift + .134 * u * s.steer +
        (rubber - .43) * (.435 + grit * .24) * lug) * (1 - .577 * smooth(.49, 1.012, arc))
      s.slot = (1 - rubber) * lug
    } else s.relief = .91 - .346 * arc * arc
  } else if (s.type === 'body') {
    const radius = Math.sqrt((across / s.r) ** 2 + (v / s.half) ** 2)
    border = (1 - radius) * Math.min(s.r, s.half)
    // A round object sinks deepest under its centre. Ease the load
    // towards the shoulder so a wet impact cannot cut a vertical plug.
    s.relief = s.clay ? .85 * (1 - .89 * smooth(.14, 1, radius)) : .85
  } else {
    const u = across * s.side / s.r
    const t = .5 + (v - s.slide * smooth(-.35, .89, v / s.half) * s.phase) / (2 * s.half)
    if (s.type === 'paw') border = pad(s, u, t)
    else if (s.type === 'hoof') border = hoof(s, u, t)
    else border = sole(s, u, t, grit)
    const start = s.run ? .243 - .252 * t : .614 * t + .052 * s.limp
    const push = smooth(.76, 1, s.phase) * smooth(.685, .934, t)
    let stance = smooth(start - .022, start + .255, s.phase)
    if (s.striding) {
      // The centre of pressure leaves the heel, then the arch. The
      // softer snow between lugs cannot touch before the lugs do.
      const pivot = .39 + .49 * clamp(t)
      const release = smooth(pivot, pivot + .184, s.phase) * smooth(.86, .55, t)
      stance *= (1 - release) * smooth(0, .074, s.phase)
      s.slot *= stance
    }
    s.relief = s.relief * stance + (s.type === 'barefoot' && s.granular ? .029 : .257) * push
    shoulder = stance * (.64 + .096 * clamp(t) + push * .36)
    if (s.type === 'barefoot') {
      if (s.granular) shoulder *= 1 - .51 * smooth(.54, .82, t) * smooth(1.38, .68, Math.abs(u))
      else if (t > .656 && t < 1 && Math.abs(u) < 1) shoulder *= .087
    }
  }
  s.border = border
  s.shoulder = shoulder
  s.lateral = across
}
