import { random } from '../random.js'
import { hangingPlant, hangingSettings, hangingArea } from './plants.js'
import { growClimb, stemPath } from './climb.js'
import { tileUV, rgb } from './texture.js'

const { min, max, abs, sin, cos, sqrt, hypot, floor, ceil, round, PI } = Math
const clamp = (x, a = 0, b = 1) => max(a, min(b, x))
const mix = (a, b, t) => a + (b - a) * t
const linear = (v) => (v / 255 <= 0.04045 ? v / 255 / 12.92 : ((v / 255 + 0.055) / 1.055) ** 2.4)

// Small vectors as arrays. The growth loop is short enough not to need a pool.
const add = (a, b, k = 1) => [a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k]
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const unit = (a, fallback = [0, 1, 0]) => {
  const l = hypot(a[0], a[1], a[2])
  return l > 1e-7 ? [a[0] / l, a[1] / l, a[2] / l] : fallback
}
const flat = (a, n) => add(a, n, -dot(a, n))
const up = [0, 1, 0]

// A spatial hash that counts items or finds neighbours in cubic cells.
function cells(size) {
  const map = new Map()
  const key = (x, y, z) => x * 73856093 + y * 19349663 + z * 83492791
  const at = (p) => p.map((v) => floor(v / size))
  return {
    count: (p) => map.get(key(floor(p[0] / size), floor(p[1] / size), floor(p[2] / size)))?.length ?? 0,
    push(p, item = p) {
      const k = key(...at(p))
      if (map.has(k)) map.get(k).push(item)
      else map.set(k, [item])
    },
    *around(p) {
      const [x, y, z] = at(p)
      for (let i = -1; i < 2; i++)
        for (let j = -1; j < 2; j++) for (let k = -1; k < 2; k++) yield* map.get(key(x + i, y + j, z + k)) ?? []
    },
  }
}

// Spread points over the painted discs, one per spacing, and drop each on the surface.
export function hangingSites(surface, dabs, spacing, rng) {
  const grid = cells(spacing),
    sites = []
  const wanted = dabs.reduce((n, d) => n + (PI * d[6] * d[6] * 9) / spacing ** 2, 0)
  const tries = min(150000, ceil(wanted))
  for (const [x, y, z, nx, ny, nz, r] of dabs) {
    const n = unit([nx, ny, nz]),
      a = unit(cross(n, abs(n[1]) > 0.9 ? [1, 0, 0] : up)),
      b = cross(n, a)
    const count = max(1, round((tries * PI * r * r * 9) / spacing ** 2 / wanted))
    for (let i = 0; i < count; i++) {
      const q = 2 * PI * rng(),
        d = r * sqrt(rng())
      const p = add(add([x, y, z], a, d * cos(q)), b, d * sin(q))
      const from = add(p, n, r * 0.5 + 0.02)
      let hit = surface.raycast(...from, -n[0], -n[1], -n[2], r + 0.04)
      hit ??= surface.nearest(...from, r * 0.5 + 0.04 + spacing * 0.5)
      if (!hit || hypot(hit.x - x, hit.y - y, hit.z - z) > r * 1.05) continue
      const at = [hit.x, hit.y, hit.z]
      let clear = true
      for (const other of grid.around(at))
        if (hypot(other.p[0] - at[0], other.p[1] - at[1], other.p[2] - at[2]) < spacing) {
          clear = false
          break
        }
      if (!clear) continue
      const site = { p: at, n: [hit.nx, hit.ny, hit.nz] }
      grid.push(at, site)
      sites.push(site)
    }
  }
  return sites
}

// Neighbouring shoots gather into tongues of different lengths instead of an even fringe.
function tongues(sites, width, uneven, rng) {
  const grid = cells(width)
  for (const site of sites) {
    let best,
      reach = width
    for (const g of grid.around(site.p)) {
      const d = hypot(g.p[0] - site.p[0], g.p[1] - site.p[1], g.p[2] - site.p[2])
      if (d < reach) {
        reach = d
        best = g
      }
    }
    if (!best) {
      best = { p: site.p, long: mix(1, 0.3 + 0.8 * rng() ** 0.7, uneven), pull: 0.5 + rng(), hue: rng(), mixed: rng() }
      grid.push(best.p, best)
    }
    site.group = best
    site.off = reach < width ? reach / width : 0
  }
}

// Vertices of one leaf with its stalk, and of one flower.
const blades = (size) => (size > 0.075 ? 3 : size > 0.03 ? 2 : 1)
const leafCost = (kind, size) => 3 * (blades(size) + 1) + (hasStalk(kind, size) ? 8 : 0)
const hasStalk = (kind, size) => size > 0.045 && kind.petiole >= 0.3
const flowerCost = { bracts: 99, petals: 96, trumpet: 19, cup: 9, pinwheel: 45 }

// Grows the plants chosen in options over options.area, a list of painted discs. A planting
// that reaches the limit is grown again with fewer shoots, so that it still fills its area.
export function growHanging(options, surface, ground) {
  if (options.roots?.length) {
    const { area, stems } = growClimb(options, surface, ground)
    options = { ...options, area: [...(options.area ?? []), ...area], stems }
  }
  const first = attempt(options, surface, ground, 1)
  if (!first || first.reached > 0.8) return first
  return { ...attempt(options, surface, ground, 1 / sqrt(max(0.02, first.reached))), thinned: true }
}

function attempt(options, surface, ground = () => -Infinity, sparse) {
  const settings = hangingSettings(options),
    dabs = hangingArea(options.area ?? [])
  const { style, length, density, size: scale, flowers, uneven, seed, plants } = settings
  const rng = random(seed * 7919 + 17),
    jitter = (k = 1) => (rng() - 0.5) * 2 * k
  const maxVertices = options.maxVertices ?? 240000
  let load = 0

  const kinds = plants.map((item, row) => {
    const p = hangingPlant.get(item.name)
    const habit = { Automatic: p.habit, Hang: 'hang', Climb: 'climb', 'Climb and hang': 'both' }[style]
    return { ...p, row, habit, amount: item.amount, size: p.size * scale, gap: p.gap * scale ** 0.8 }
  })
  const total = kinds.reduce((n, k) => n + k.amount, 0)
  const typical = kinds.reduce((n, k) => n + (k.size * k.amount) / total, 0)
  // Small leaves need more shoots to close the gaps than large ones.
  const spacing = (sparse * clamp(typical * 0.95, 0.03, 0.085)) / sqrt(density)

  const sites = hangingSites(surface, dabs, spacing, rng)
  if (!sites.length) return null
  tongues(sites, clamp(0.3 + 0.06 * length, 0.22, 0.6), uneven, rng)
  const inside = cells(spacing * 2.2)
  for (const s of sites) inside.push(s.p)
  const covered = (p) => {
    for (const q of inside.around(p)) if (hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]) < spacing * 1.7) return true
    return false
  }

  // Species also gather in drifts. A shoot may still belong to its neighbour's kind.
  const pick = (g) => {
    let t = clamp(g.mixed + jitter(kinds.length > 1 ? 0.16 : 0), 0, 0.9999) * total
    return kinds.find((k) => (t -= k.amount) < 0) ?? kinds.at(-1)
  }

  const leaves = [],
    blooms = [],
    shoots = []
  const crowd = cells(max(0.03, typical * 0.8))
  const quota = max(2, round(2.6 * density + 1))

  function leaf(kind, p, out, along, side, t, shoot, young) {
    if (load >= maxVertices || crowd.count(p) >= quota) return
    const size = kind.size * (0.72 + 0.5 * rng()) * mix(1, 0.42, young)
    const fan = kind.fingers ?? 1
    const stalk = kind.petiole * size * (0.7 + 0.6 * rng())
    const reach = unit(add(add(add(out, side, 0.75), along, -0.1), up, 0.12))
    const at = add(p, reach, stalk)
    // The blade shows its face to the light and lets the tip hang.
    const face = unit(add(add(add(out, up, 0.42 + jitter(0.25)), side, 0.28), [jitter(), jitter(), jitter()], 0.27))
    const fall = unit(add(add(add([0, -0.82, 0], side, 0.62 + jitter(0.35)), out, 0.18), along, 0.15))
    const tip = unit(flat(fall, face), along)
    const shade = 0.88 + 0.24 * rng()
    crowd.push(p)
    load += fan * leafCost(kind, size)
    for (let f = 0; f < fan; f++) {
      const turn = fan > 1 ? ((f - (fan - 1) / 2) / fan) * 3.7 : 0
      const across = cross(tip, face)
      const way = turn ? unit(add(tip.map((v) => v * cos(turn)), across, sin(turn))) : tip
      leaves.push({
        kind, at, way, face, out, p, reach, shade, young, shoot, t, swing: shoot.swing.at(-1),
        size: size * (fan > 1 ? 1 - 0.09 * abs(f - (fan - 1) / 2) ** 1.6 : 1),
        tile: rng() < 0.5 ? 0 : 1,
        first: f === 0,
      })
    }
  }

  function shootFrom(site, kind, climb, limit, depth = 0) {
    const { group } = site
    const clear = 0.006 + kind.stem * 2 + (climb ? 0 : 0.02 * rng())
    const h = clamp(kind.gap * 0.75, 0.016, 0.05)
    const shoot = { kind, points: [], out: [], swing: [], phase: rng(), radius: kind.stem * (climb ? 1.5 : 1.15) * (depth ? 0.7 : 1) }
    let p = site.start ?? add(site.p, site.n, clear),
      out = site.n,
      wander = rng() * 9
    let dir
    const steep = site.n[1] < 0.6
    if (climb) {
      const t = unit(flat([jitter(), 0.55 + jitter(0.75), jitter()], site.n), unit(cross(site.n, [1, 0, 0])))
      dir = t
    } else if (steep) dir = unit(add(add(site.n, up, 0.5 * rng() * (1.2 - kind.droop)), [jitter(), 0, jitter()], 0.35))
    else {
      // On a ledge or a planter, head for the nearest edge and spill over it.
      const edge = overEdge(p, limit * 0.8)
      dir = unit(add(add(edge ?? unit([jitter(), 0, jitter()], [1, 0, 0]), up, 0.25 + 0.4 * rng()), [jitter(), 0, jitter()], 0.25))
    }
    const rise = 0.02 + (1 - kind.droop) * 0.22 * rng()
    let loose = site.loose ?? 0,
      travelled = 0,
      since = rng() * kind.gap,
      hand = rng() < 0.5 ? 1 : -1,
      idle = 0
    const count = ceil(limit / h)
    for (let i = 0; i <= count; i++) {
      shoot.points.push(p)
      shoot.swing.push(loose)
      shoot.out.push(out)
      const t = i / max(1, count)
      if (i && since >= kind.gap) {
        since = 0
        const side = unit(cross(dir, out), [1, 0, 0])
        const young = clamp((t - 0.72) / 0.28) ** 1.5
        for (const s of kind.pair ? [1, -1] : [hand]) leaf(kind, p, out, dir, side.map((v) => v * s), t, shoot, young)
        if (kind.flower && flowers) {
          const chance = kind.bloom * flowers * (climb ? 0.6 : 1) * (kind.droop < 0.5 ? 0.45 + 0.8 * t : 1)
          if (rng() < chance * 0.55) {
            blooms.push({ kind, p, out, dir, side: side.map((v) => v * -hand), shoot, t, swing: shoot.swing.at(-1) })
            load += flowerCost[kind.flower.form]
          }
        }
        hand = -hand
      }
      // A full plant stops here. Stems without leaves would look dead.
      if (i === count || load >= maxVertices) break
      wander += 0.17
      const sway = [sin(wander * 1.7 + shoot.phase * 9), 0, cos(wander * 1.3 + shoot.phase * 17)]
      if (climb) {
        const across = unit(cross(up, out), [1, 0, 0])
        dir = unit(flat(add(add(dir, across, 0.22 * sin(wander + shoot.phase * 30)), up, 0.05), out), dir)
      } else {
        const arch = travelled < rise ? 0 : kind.droop
        dir = add(dir, [0, -1, 0], arch * h * 13)
        dir = add(dir, sway, 0.05)
        // Shoots lean together lower down, so a curtain breaks into tongues.
        const lean = [group.p[0] - p[0], 0, group.p[2] - p[2]]
        dir = add(dir, flat(lean, out), 0.32 * h * 10 * group.pull * min(1, travelled * 1.4))
        dir = unit(dir)
      }
      let next = add(p, dir, h)
      const hit = surface.raycast(...p, ...dir, h + clear)
      if (hit) {
        const n = [hit.nx, hit.ny, hit.nz]
        next = add([hit.x, hit.y, hit.z], n, clear)
        dir = unit(flat(dir, n), unit(cross(n, [1, 0, 0])))
        // Trail for a while where a shoot lands on something level.
        if (!climb && n[1] > 0.6 && ++idle > 10 + 14 * rng()) break
      }
      const near = surface.nearest(...next, climb ? 0.12 : 0.22)
      if (near) {
        const n = [near.nx, near.ny, near.nz]
        if (near.distance < clear || climb) next = add([near.x, near.y, near.z], n, clear)
        // The underside of a ledge must not turn the leaves of a curtain face down.
        if (climb) out = unit(add(out, n, 0.6))
        else if (n[1] > -0.3) out = unit(add(out, n, 0.35))
        if (!climb) {
          const into = dot(dir, n)
          if (into < 0 && near.distance < clear * 2) dir = unit(add(dir, n, -into))
        }
      } else if (climb) break
      else {
        // Away from any wall, leaves turn to the outside of their own tongue.
        const away = [next[0] - group.p[0], 0, next[2] - group.p[2]]
        const level = unit([site.n[0], 0, site.n[2]], [0, 0, 0])
        out = unit(add(out, unit(add(level, away, 5), out), 0.12))
      }
      if (next[1] < ground(next[0], next[2]) + clear) break
      if (climb && !covered(next)) {
        if (++idle > 2) break
        dir = unit(flat([site.p[0] - next[0], site.p[1] - next[1], site.p[2] - next[2]], out), dir)
      }
      const moved = hypot(next[0] - p[0], next[1] - p[1], next[2] - p[2])
      if (moved < h * 0.05) break
      travelled += moved
      since += moved
      // Wind only moves what hangs free. A shoot lying on the wall holds still.
      const free = climb || (near && near.distance < 0.02) ? 0 : near ? clamp((near.distance - 0.02) / 0.12) : 1
      loose = free ? loose + free * max(0, p[1] - next[1]) : loose * 0.6
      p = next
      if (!depth && !climb && t > 0.08 && t < 0.7 && rng() < h * 1.5)
        shootFrom({ ...site, n: out, start: p, loose }, kind, false, limit * (1 - t) * (0.35 + 0.4 * rng()), 1)
    }
    shoot.limit = travelled
    if (shoot.points.length < 3) return
    shoots.push(shoot)
    load += 2 * shoot.points.length
  }

  function overEdge(p, reach) {
    let best = null,
      near = max(0.15, reach)
    const turn = rng() * PI
    for (let k = 0; k < 12; k++) {
      const a = turn + (k * PI) / 6,
        way = [cos(a), 0, sin(a)]
      for (const d of [0.05, 0.1, 0.18, 0.3, 0.5, 0.8, 1.2]) {
        if (d >= near) break
        if (surface.raycast(p[0], p[1] + 0.05, p[2], ...way, d)) break
        const down = surface.raycast(p[0] + way[0] * d, p[1] + 0.05, p[2] + way[2] * d, 0, -1, 0, 0.3)
        if (down || ground(p[0] + way[0] * d, p[2] + way[2] * d) > p[1] - 0.25) continue
        near = d
        best = way
        break
      }
    }
    return best
  }

  // Shuffle, so a leaf budget thins the whole area evenly.
  for (let i = sites.length - 1; i > 0; i--) {
    const j = floor(rng() * (i + 1))
    ;[sites[i], sites[j]] = [sites[j], sites[i]]
  }
  let used = 0
  for (const site of sites) {
    if (load >= maxVertices) break
    used++
    const kind = pick(site.group)
    if (kind.habit !== 'hang') shootFrom(site, kind, true, 0.35 + 0.5 * rng())
    if (kind.habit === 'climb') continue
    // Climbers hang where they run out of wall. The rest fall from everywhere.
    const ledge = site.n[1] > 0.6 || !covered(add(site.p, [0, -1, 0], spacing * 3))
    if (kind.habit === 'both' && rng() > (ledge ? 0.95 : 0.3)) continue
    const strands = ledge || kind.habit === 'hang' ? 1 + (rng() < 0.7) : 1
    for (let i = 0; i < strands; i++) {
      // Most shoots stay short, so the curtain is dense above and ends in single strands.
      const long = length * site.group.long * (0.35 + 0.65 * rng() ** 0.8) * (1 - 0.3 * site.off * uneven)
      shootFrom(site, kind, false, max(0.08, long))
    }
  }
  if (!leaves.length) return null
  return { ...build({ leaves, blooms, shoots, plants, rng, typical, stems: options.stems ?? [] }), sites: sites.length, reached: used / sites.length }
}

const kinds = (plants) => plants.map((p) => hangingPlant.get(p.name))

function writer() {
  const data = { position: [], normal: [], uv: [], color: [], wind: [], hang: [], index: [] }
  let count = 0
  return {
    data,
    get count() {
      return count
    },
    vertex(p, n, uv, c, wind, hang) {
      data.position.push(p[0], p[1], p[2])
      data.normal.push(n[0], n[1], n[2])
      data.uv.push(uv[0], uv[1])
      data.color.push(c[0], c[1], c[2])
      data.wind.push(wind[0], wind[1], wind[2], wind[3])
      data.hang.push(hang[0], hang[1])
      return count++
    },
    grid(first, cols, rows) {
      for (let j = 0; j < rows; j++)
        for (let i = 0; i < cols; i++) {
          const a = first + j * (cols + 1) + i,
            b = a + 1,
            c = a + cols + 1,
            d = c + 1
          data.index.push(a, b, d, a, d, c)
        }
    },
  }
}

function build({ leaves, blooms, shoots, plants, rng, typical, stems }) {
  const w = writer(),
    n = plants.length
  // Leaves behind others receive less light. Count what covers each one from outside and above.
  const cell = max(0.045, typical * 0.9),
    grid = cells(cell)
  for (const l of leaves) grid.push(l.at)
  const light = (p, out) => {
    const ray = unit(add(out, up, 0.55))
    let covered = 0
    for (let i = 1; i < 5; i++) covered += grid.count(add(p, ray, cell * i)) / (1 + 0.25 * i)
    return 0.5 + 0.5 * Math.exp(-0.17 * covered)
  }
  // How far a strand hangs free, as a share of 4 m, and its own rhythm.
  const swing = (item) => [clamp(item.swing / 4), item.shoot.phase]

  const tint = [0, 0, 0]
  for (const l of leaves) {
    const { kind, way, face, size, out } = l
    const across = cross(way, face)
    const glow = light(l.at, out)
    const fresh = rgb(kind.young),
      base = rgb(kind.leaf),
      amount = 0.75 * l.young
    for (let c = 0; c < 3; c++) {
      const ratio = clamp(linear(fresh[c]) / max(0.01, linear(base[c])), 0.5, 2.4)
      tint[c] = clamp((l.shade * mix(1, ratio, amount) * glow) / 1.12, 0, 1)
    }
    // A slight fold along the midrib and a falling tip catch the light like a real blade.
    const fold = 0.13 + 0.1 * l.shade,
      curl = kind.fingers ? 0.12 : 0.2,
      rows = blades(size),
      first = w.count,
      sway = swing(l),
      phase = (l.shoot.phase * 7 + l.t * 5 + l.shade) % 1
    const half = kind.fingers ? 0.34 : 0.54
    for (let j = 0; j <= rows; j++)
      for (let i = 0; i < 3; i++) {
        const x = (i - 1) * half,
          y = j / rows
        const drop = -curl * y * y + fold * abs(x) - 0.12 * x * x
        const p = add(add(add(l.at, across, x * size), way, y * size * (1 - 0.1 * y)), face, drop * size)
        const lean = add(add(face, across, -Math.sign(x) * fold), way, 2 * curl * y)
        w.vertex(p, unit(add(add(unit(lean), out, 0.7), up, 0.2)), tileUV(kind.row, l.tile, x, y, n), tint, [y * 0.9 + 0.1, phase, 0.35 + 0.4 * l.shade, clamp(size * 2.4)], sway)
      }
    w.grid(first, 2, rows)
  }

  // Leaf stalks and stems use the pale last tile, tinted by vertex colour.
  function tube(path, radius, colour, sides, hangs, flex = 0) {
    let first = -1
    let side = null
    path.forEach((p, i) => {
      const a = path[max(0, i - 1)],
        b = path[min(path.length - 1, i + 1)],
        dir = unit([b[0] - a[0], b[1] - a[1], b[2] - a[2]])
      side = unit(flat(side ?? (abs(dir[1]) > 0.9 ? [1, 0, 0] : up), dir), unit(cross(dir, [0, 0, 1])))
      const other = cross(dir, side),
        start = w.count,
        t = i / max(1, path.length - 1)
      for (let k = 0; k <= sides; k++) {
        const q = (2 * PI * k) / sides,
          o = unit(add(side.map((v) => v * cos(q)), other, sin(q)))
        w.vertex(add(p, o, radius(t)), o, tileUV(colour.row, 3, k / sides - 0.5, (i * 0.13) % 1, n), colour.at(p), [flex * t, 0, 0.3, 0.1], hangs(i))
      }
      if (first >= 0)
        for (let k = 0; k < sides; k++) {
          const c = first + k,
            d = start + k
          w.data.index.push(c, c + 1, d + 1, c, d + 1, d)
        }
      first = start
    })
  }
  const tone = (hex, k = 1) => rgb(hex).map((v) => clamp(linear(v) * k * 1.5))
  for (const s of shoots) {
    const every = 2,
      path = s.points.filter((_, i) => i % every === 0 || i === s.points.length - 1)
    const old = tone(s.kind.bark, 0.8),
      green = tone(s.kind.leaf, 1.1)
    let i = 0
    tube(
      path,
      (t) => s.radius * (1 - 0.65 * t),
      {
        row: s.kind.row,
        at: (p) => {
          const t = i++ / (4 * path.length),
            g = light(p, s.out[0])
          return old.map((v, c) => mix(v, green[c], clamp(t * 1.4 - 0.3)) * g)
        },
      },
      3,
      (i) => [clamp(s.swing[min(2 * i, s.swing.length - 1)] / 4), s.phase],
    )
  }
  // Old wood of climbing vines, greener towards the tips.
  const woody = kinds(plants).find((k) => k.habit !== 'hang') ?? kinds(plants)[0]
  for (const s of stems) {
    const { path, radii } = stemPath(s)
    const wood = tone('#6a543e', 0.7),
      green = tone(woody.bark, 0.7)
    let i = 0
    tube(
      path,
      (t) => radii[round(t * (path.length - 1))],
      {
        row: plants.findIndex((p) => p.name === woody.name),
        at: (p) => {
          const k = i++ / ((s.radius > 0.005 ? 7 : 5) * path.length),
            g = light(p, s.normals[0])
          return wood.map((v, c) => mix(v, green[c], clamp(k * 1.3 - 0.5 + 0.2 * s.depth)) * g)
        },
      },
      s.radius > 0.005 ? 6 : 4,
      () => [0, 0],
    )
  }
  for (const l of leaves) {
    if (!l.first || !hasStalk(l.kind, l.size)) continue
    const c = tone(l.kind.bark, 0.85 * light(l.p, l.out))
    tube([l.p, l.at], () => 0.0007 + l.size * 0.006, { row: l.kind.row, at: () => c }, 3, () => swing(l))
  }

  let flowers = 0
  // A flower is a shallow dish with its centre pushed in, facing the light.
  function face(kind, at, normal, out, spin, size, dish, glow, sway) {
    const a = unit(flat([cos(spin), sin(spin), 0.31], normal), unit(cross(normal, up), [1, 0, 0])),
      b = cross(normal, a),
      first = w.count,
      tint = [glow, glow, glow]
    const phase = rng()
    for (let j = 0; j < 3; j++)
      for (let i = 0; i < 3; i++) {
        const x = (i - 1) / 2,
          y = (j - 1) / 2,
          r = hypot(x, y) * 2
        const p = add(add(add(at, a, x * size), b, y * size), normal, dish * size * (min(1, r) - 1))
        const lean = unit(add(add(add(add(normal, a, -x * dish * 1.6), b, -y * dish * 1.6), out, 0.5), up, 0.3))
        w.vertex(p, lean, tileUV(kind.row, 2, x, y + 0.5, n), tint, [0.5 + 0.3 * min(1, r), phase, 0.5, clamp(size * 2.5)], sway)
      }
    w.grid(first, 2, 2)
    flowers++
  }
  for (const b of blooms) {
    const { kind, out } = b,
      { form, count } = kind.flower
    const glow = light(add(b.p, out, 0.03), out)
    // Shoots flower where the sun reaches them.
    if (glow < 0.62 && rng() < 0.75) continue
    const size = kind.flower.size * (0.85 + 0.3 * rng()),
      sway = swing(b),
      bright = min(1, glow * 1.08)
    const aim = unit(add(add(add(out, up, 0.5), b.side, 0.35), [rng() - 0.5, rng() - 0.5, rng() - 0.5], 0.7))
    if (form === 'bracts') {
      // Three papery bracts stand around each tiny flower.
      for (let k = 0; k < 3; k++) {
        const at = add(add(add(b.p, aim, 0.02 + 0.025 * rng()), b.side, 0.03 * (rng() - 0.3)), b.dir, 0.03 * (k - 1) * (0.4 + rng()))
        const axis = unit(add(aim, [rng() - 0.5, rng() - 0.5, rng() - 0.5], 0.9))
        const a = unit(flat([0.3, 0.9, 0.2], axis), [1, 0, 0]),
          c = cross(axis, a),
          spin = rng() * 7
        for (let q = 0; q < 3; q++) {
          const turn = spin + (q * 2 * PI) / 3,
            side = unit(add(a.map((v) => v * cos(turn)), c, sin(turn))),
            way = unit(add(axis.map((v) => v * 0.75), side, 0.85)),
            front = unit(flat(axis.map((v) => v * 0.6).map((v, i) => v - side[i] * 0.75), way)),
            across = cross(way, front),
            first = w.count,
            tone = bright * (0.82 + 0.18 * rng())
          for (let j = 0; j < 2; j++)
            for (let i = 0; i < 3; i++) {
              const x = (i - 1) * 0.42,
                y = j
              const p = add(add(add(at, across, x * size), way, y * size), front, 0.35 * abs(x) * size)
              w.vertex(p, unit(add(add(add(front, across, -0.4 * Math.sign(x)), out, 0.9), up, 0.4)), tileUV(kind.row, 2, x, y, n), [tone, tone, tone], [0.4 + 0.6 * y, b.shoot.phase, 0.7, clamp(size * 3)], sway)
            }
          w.grid(first, 2, 1)
        }
        const heart = add(at, axis, size * 0.42),
          cream = [0.85 * bright, 0.8 * bright, 0.55 * bright]
        tube([at, heart, add(heart, axis, size * 0.03)], (t) => (t < 0.9 ? 0.0011 : 0.0028), { row: kind.row, at: () => cream }, 4, () => sway)
        flowers++
      }
    } else if (form === 'petals') {
      // A rounded head of florets on a long stalk.
      const head = add(add(b.p, aim, 0.055 + 0.04 * rng()), up, 0.02)
      tube([b.p, add(add(b.p, aim, 0.03), up, 0.018), head], () => 0.0013, { row: kind.row, at: () => tone(kind.bark, glow) }, 3, () => sway)
      for (let k = 0; k < count; k++) {
        const y = 1 - (1.25 * (k + 0.5)) / count,
          r = sqrt(max(0, 1 - y * y)),
          q = k * 2.4 + b.shoot.phase * 9
        const a = unit(cross(aim, abs(aim[1]) > 0.9 ? [1, 0, 0] : up)),
          c = cross(aim, a)
        const way = unit(add(add(aim.map((v) => v * y), a, r * cos(q)), c, r * sin(q)))
        face(kind, add(head, way, size * 0.72), way, out, q, size * 0.95, 0.14, bright * (0.85 + 0.15 * rng()), sway)
      }
    } else
      for (let k = 0; k < count; k++) {
        const spread = count > 1 ? [rng() - 0.5, rng() - 0.5, rng() - 0.5] : [0, 0, 0]
        const at = add(add(b.p, aim, form === 'cup' ? 0.012 : 0.03 + 0.02 * rng()), spread, size * 2.1)
        const way = unit(add(aim, spread, 1.1))
        if (form === 'trumpet')
          tube([add(b.p, out, 0.004), add(at, way, -size * 0.42)], (t) => 0.001 + 0.0045 * t, { row: kind.row, at: () => tone(kind.leaf, 1.2 * glow) }, 4, () => sway)
        face(kind, at, way, out, rng() * 7, size, form === 'trumpet' ? 0.3 : form === 'cup' ? 0.3 : 0.12, bright, sway)
      }
  }

  const { position, normal, uv, color, wind, hang, index } = w.data
  // Typed array callbacks are several times slower than a plain loop.
  const pack = (out, list, by) => {
    for (let i = 0; i < list.length; i++) out[i] = round(by * max(0, min(1, list[i])))
    return out
  }
  const snap = (list, by) => {
    const out = new Float32Array(list.length)
    for (let i = 0; i < list.length; i++) out[i] = round(list[i] * by) / by + 0
    return out
  }
  const four = new Uint8Array(w.count * 4),
    swingBytes = new Uint8Array(w.count * 4)
  for (let i = 0; i < w.count; i++) {
    for (let k = 0; k < 3; k++) four[4 * i + k] = round(255 * clamp(color[3 * i + k]))
    four[4 * i + 3] = 255
    swingBytes[4 * i] = round(255 * clamp(hang[2 * i]))
    swingBytes[4 * i + 1] = round(255 * clamp(hang[2 * i + 1]))
  }
  return {
    // An eighth of a millimetre. Rounded values pack well in a saved scene.
    position: snap(position, 8192),
    normal: snap(normal, 128),
    uv: pack(new Uint16Array(uv.length), uv, 65535),
    color: four,
    wind: pack(new Uint8Array(wind.length), wind, 255),
    hang: swingBytes,
    index: w.count > 65535 ? new Uint32Array(index) : new Uint16Array(index),
    leaves: leaves.length,
    flowers,
    shoots: shoots.length,
    triangles: index.length / 3,
  }
}
