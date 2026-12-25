import { Color, Vector3 } from 'three'
import { project, inset, clamp, stoneField } from '../field.js'
import { mineralLooks } from './catalog.js'
import { moundField, nuggetField, outline, random } from './surface.js'
const { abs, max, min, floor, sin, cos, sqrt, hypot, atan2, PI } = Math
const rgb = (hex) => new Color(hex).convertLinearToSRGB().toArray()
const mix = (a, b, t) => a + (b - a) * t
const blend = (a, b, t) => [mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t)]
const line = (x, k) => clamp(1 - abs(x) * k)
const smooth = (a, b, x) => {
  const t = clamp((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}
const ramp = (stops, t) => {
  const q = clamp(t) * (stops.length - 1), i = min(stops.length - 2, floor(q))
  return blend(stops[i], stops[i + 1], q - i)
}
const hexes = (...list) => list.map(rgb)
// Thin oxide films run through these colours as they thicken.
const FILM = hexes('#c79a4a', '#c0603f', '#a03a72', '#5a3fa8', '#2f62b8', '#2f9aa0', '#7fae5a', '#d0b54a')
const film = (t) => ramp(FILM, t - floor(t))
const PLAY = hexes('#2a49b8', '#1f8fc4', '#23b48a', '#7fc244', '#e0a02c', '#d0482f')

// Voronoi cells. Returns the edge distance and a steady value for each cell.
function cellular(lattice, x, y, z, f, out) {
  x *= f
  y *= f
  z *= f
  let first = 9, second = 9
  const i = floor(x), j = floor(y), k = floor(z)
  for (let n = 0; n < 27; n++) {
    const a = i - 1 + (n % 3), b = j - 1 + (floor(n / 3) % 3), c = k - 1 + floor(n / 9)
    const dx = x - a - 0.5 - 0.45 * lattice(a, b, c)
    const dy = y - b - 0.5 - 0.45 * lattice(a + 31, b, c)
    const dz = z - c - 0.5 - 0.45 * lattice(a, b - 11, c)
    const d = dx * dx + dy * dy + dz * dz
    if (d < first) {
      second = first
      first = d
      out.id = lattice(a + 7, b + 3, c)
      out.hue = lattice(a, b + 17, c + 5)
      out.dx = dx
      out.dy = dy
      out.dz = dz
    } else if (d < second) second = d
  }
  out.centre = sqrt(first)
  out.edge = sqrt(second) - sqrt(first)
  return out
}

export function paintMineral(p, _field, tint, buffers) {
  const look = mineralLooks[p.species]
  const solid = look.layout === 'solid' || look.layout === 'botryoid'
  const { n, albedo, orm, height } = buffers
  const { sample, noise, lattice } = stoneField(p)
  const main = rgb(p.mineral), second = rgb(p.accent), speck = rgb(look.speckle)
  const finish = p.variant === 'polished' ? 0.45 : p.variant === 'worn' ? 1.7 : 1
  const context = {
    p, look, noise, lattice, main, second, tint, speck, sample, cell: {},
    px: { colour: main, height: 0.5, rough: p.roughness, metal: 0, ao: 1 },
  }
  const face = solid ? solidPainter(context) : pagePainter(context)
  for (let j = 0, i = 0; j < n; j++)
    for (let k = 0; k < n; k++, i++) {
      const u = (3 * (k + 0.5)) / n, v = (2 * (j + 0.5)) / n
      const col = floor(u), row = floor(v)
      const px = context.px
      px.height = 0.5
      px.rough = p.roughness
      px.metal = 0
      px.ao = 1
      face(col + 3 * row, (u - col - 0.5) / (0.5 - inset), (v - row - 0.5) / (0.5 - inset), px)
      const l = 4 * i
      for (let c = 0; c < 3; c++) albedo[l + c] = 255 * px.colour[c]
      albedo[l + 3] = 255
      orm[l] = 255 * clamp(px.ao)
      orm[l + 1] = 255 * clamp(max(0.06, px.rough * finish))
      orm[l + 2] = 255 * clamp(px.metal)
      const h = clamp(0.5 + (px.height - 0.5) * p.relief)
      height[i] = h
      orm[l + 3] = 255 * h
    }
}

// Host stone shared by the crystal layouts, mirrored so its corners join up.
function hostStone({ noise, lattice, tint, speck, look, p, cell }) {
  const d = new Vector3()
  const f = look.scale * p.grain
  return (side, x, y, px) => {
    const u = (x + 1) / 2, v = (y + 1) / 2
    if (side === 0) d.set(1, v, u)
    else if (side === 1) d.set(u, 1, v)
    else d.set(u, v, 1)
    d.normalize().multiplyScalar(1.3)
    const macro = noise(d.x, d.y, d.z, 2.1), mid = noise(d.x + 3, d.y, d.z, 7 * f), grit = noise(d.x, d.y + 2, d.z, 24 * f), fine = noise(d.x, d.y, d.z + 5, 72)
    let mark = clamp((mid * 0.7 + grit * 0.9 + 0.1) * 1.8) * look.speckles
    let bump = 0
    if (look.host === 'schist') {
      // Wavy mica layers with a silky glint.
      const bed = noise(0.4, d.y * 1.6 + 0.24 * d.x + 0.1 * macro, 1.7, 30)
      mark = clamp(0.3 + bed) * look.speckles
      bump = 0.1 * bed
      px.metal = 0.25 * clamp(grit * 2)
    } else if (look.host === 'pegmatite' || look.host === 'marble' || look.host === 'feldspar' || look.host === 'quartz') {
      cellular(lattice, d.x + 0.03 * mid, d.y, d.z, 15 * f, cell)
      // Interlocking grains: mostly pale, a few of the darker mineral.
      const dark = look.host === 'pegmatite' ? smooth(0.45, 0.6, cell.id) * clamp(0.6 + mid) : 0
      mark = (0.5 * clamp(0.5 + 0.7 * cell.hue) + 0.8 * dark) * look.speckles
      bump = 0.05 * cell.id - 0.06 * line(cell.edge, 9)
    }
    const stain = clamp(0.2 + 0.9 * macro + 0.5 * mid)
    const shade = 0.97 - 0.16 * stain + 0.12 * mid + 0.1 * grit + 0.06 * fine
    const pit = clamp((-grit - 0.5) * 1.5) * clamp(0.5 - 2 * macro)
    px.colour = blend(tint, speck, mark).map((c, i) => c * shade * (1 - 0.35 * pit) * (1 - [0.02, 0.07, 0.15][i] * stain))
    if (look.sand) px.colour = px.colour.map((c) => c * (0.95 + 0.14 * fine))
    px.height = 0.5 + bump + 0.1 * mid + 0.09 * grit + 0.04 * fine - 0.12 * pit
    px.rough = 0.88 - 0.12 * clamp(mark)
    px.ao = 1 - 0.4 * pit
  }
}

function pagePainter(context) {
  const { p, look, noise, lattice, main, second, cell } = context
  const stone = hostStone(context)
  const rng = random(p.seed + 9)
  const metallic = p.metal > 0.5
  const white = [0.97, 0.97, 0.95]
  const needles = Array.from({ length: look.needles ? 170 : 0 }, () => [rng() * 2.2 - 1.1, rng() * 2.4 - 1.2, (rng() - 0.5) * (rng() < 0.7 ? 0.5 : 2.4), 0.15 + 0.6 * rng(), 0.004 + 0.007 * rng()])
  const accentAt = (v, u, patch) => {
    switch (look.zone) {
      case 'base': return 1 - smooth(0.02, 0.5, v + 0.09 * patch)
      case 'tip': return smooth(0.5, 0.72, v + 0.06 * patch)
      case 'bands': return clamp(0.35 + 0.8 * noise(0.3, v + 0.006 * patch, 4.2, 7)) * 0.6
      case 'edge': return clamp(0.5 - 0.8 * patch) * 0.55
      case 'perthite': return clamp(noise(u * 0.5 + 0.05 * patch, v * 7 + 0.3 * patch, 2.2, 7) * 2.6 - 0.35) * 0.8
      case 'none': return 0
      default: return clamp(0.22 + 0.7 * patch)
    }
  }
  function crystalFace(tile, x, y, px) {
    const v = (y + 1) / 2, u = x
    const z = tile * 5.3
    const patch = noise(u, y, z, 1.6), cloud = noise(u + 0.2 * patch, y, z + 2, 4), mid = noise(u, y, z + 7, 11), fine = noise(u, y, z, 46)
    const along = 0.6 * noise(u * 1.7, y * 0.05, z + 3, 17) + 0.6 * noise(u * 1.7, y * 0.03, z, 46)
    const across = 0.6 * noise(u * 0.05, y * 2.4, z + 3, 15) + 0.6 * noise(u * 0.03, y * 2.4, z + 1, 44)
    // Tips keep the colour of the growing end.
    const zone = accentAt(tile === 1 && look.zone !== 'patch' ? 0.93 : v, u, patch)
    let colour = blend(main, second, zone)
    const wisp = look.veil * (clamp(cloud * 1.7 + 0.5 * mid - 0.12) * 0.6 + 0.5 * line(noise(u + 0.3 * cloud, y, z + 5, 2.4) + 0.05 * fine, 16))
    if (!metallic) colour = blend(colour, white, clamp(wisp) * 0.55)
    let shade = 1 + 0.07 * patch + 0.06 * cloud + 0.03 * fine
    const strength = tile === 1 ? 0.2 : 1
    const groove = look.stria > 0 ? along * look.stria * strength : look.stria < 0 ? -across * look.stria * strength : 0
    shade += groove * (metallic ? 0.09 : 0.055)
    let bump = 0.045 * groove + 0.004 * fine + 0.01 * mid
    // Low growth hillocks seen on many crystal faces.
    bump += 0.03 * cloud
    px.rough = p.roughness * (1 + 0.35 * mid + 0.4 * abs(groove)) + 0.05 * clamp(-cloud)
    if (look.cleave) {
      const crack = line(noise(u * 0.4 + y * 0.7, 2.1, z, 5) + 0.02 * mid, 26) + line(noise(u * 0.8 - y * 0.5, 4.4, z, 4), 30)
      shade += (metallic ? -0.25 : 0.2) * crack
      bump -= 0.1 * crack
    }
    if (metallic) {
      px.metal = p.metal * (1 - 0.45 * zone * (look.zone === 'patch' ? 1 : 0))
      px.rough += 0.12 * clamp(patch) + 0.16 * zone
      if (look.tarnish) {
        const oxide = film(0.12 + (look.layout === 'hopper' ? 0.95 * (0.5 + 0.5 * noise(u, y, z, 1.1)) + 0.3 * tile : 0.7 * patch + 0.3 * cloud))
        colour = blend(colour, oxide, look.tarnish * (0.45 + 0.4 * clamp(0.5 + cloud)))
      }
    } else px.metal = p.metal * 0.8
    if (look.sheen) {
      px.metal = max(px.metal, 0.2 * look.sheen)
      const crease = line(noise(u, y, z, 3.4), 18)
      shade += 0.12 * crease
      bump -= 0.05 * crease
    }
    if (look.sand) {
      // Trapped desert sand gives the plates a sugary, matt skin.
      const grain = noise(u, y, z, 74), clump = noise(u, y, z + 4, 21)
      shade += 0.16 * grain + 0.12 * clump
      bump += 0.07 * grain + 0.06 * clump
      px.rough = 0.9
    }
    if (look.form === 'puff') {
      shade += 0.06 * noise(u, y, z, 60)
      bump += 0.12 * noise(u, y, z, 60)
    }
    if (look.form === 'satin') {
      // Velvety domes built from fibres that all face outward.
      shade += 0.05 * noise(u, y, z, 34)
      bump += 0.05 * noise(u, y, z, 34) + 0.03 * fine
    }
    if (needles.length && tile !== 1)
      for (const [a, b, slope, reach, width] of needles) {
        const t = y - b
        if (abs(t) > reach) continue
        const hit = clamp(1.4 - abs(u - a - slope * t * 0.35) / width)
        if (hit) {
          colour = blend(colour, second, hit * 0.92)
          px.metal = max(px.metal, 0.3 * hit)
        }
      }
    px.colour = colour.map((c) => clamp(c * shade))
    px.height = 0.5 + bump
  }
  // A second mineral that shares the specimen.
  const mica = rgb('#b9b3a0')
  function other(x, y, px) {
    const a = noise(x, y, 3.1, 5), b = noise(x, y, 8.4, 30)
    px.colour = mica.map((c) => c * (1 + 0.16 * a + 0.08 * b))
    px.metal = 0.25
    px.rough = 0.24 + 0.1 * b
  }

  if (look.layout === 'geode') return geodePainter(context, crystalFace)
  if (look.layout === 'nodule') return nodulePainter(context)
  return (tile, x, y, px) => {
    if (tile >= 3) stone(tile - 3, x, y, px)
    else if (tile === 2 && look.mica) other(x, y, px)
    else crystalFace(tile, x, y, px)
  }

  function geodePainter() {
    const rim = look.rim.map(rgb), layers = look.bands ?? 4
    return (tile, x, y, px) => {
      if (tile < 3) return crystalFace(tile, x, y, px)
      if (tile === 3) {
        // Weathered rind, knobbly and earthy.
        const r = hypot(x, y)
        const a = noise(x, y, 1.3, 2.6), b = noise(x, y, 4.1, 9), c = noise(x, y, 2.2, 30), d = noise(x, y, 6, 78)
        const pit = clamp((-b - 0.2) * 2)
        px.colour = blend(context.tint, context.speck, clamp(0.25 + 0.7 * a + 0.5 * c) * look.speckles).map((v) => v * (0.92 + 0.12 * b + 0.12 * c + 0.08 * d) * (1 - 0.35 * pit) * (0.94 + 0.06 * r))
        px.height = 0.5 + 0.16 * b + 0.1 * c + 0.04 * d - 0.1 * pit
        px.rough = 0.93
        px.ao = 1 - 0.4 * pit
        return
      }
      if (tile === 4) {
        // Cavity wall, mostly hidden under its crystals.
        crystalFace(0, x, -0.6, px)
        const a = noise(x, y, 1, 14)
        px.colour = px.colour.map((v) => v * (0.8 + 0.2 * a))
        px.height = 0.5 + 0.2 * a
        px.rough = 0.4
        return
      }
      // Tile 5 crosses the wall: rind at the top, crystals at the bottom.
      const u = x, t = (1 - y) / 2
      // Mirrored in u, so the four arcs of the rim meet without a step.
      const m = abs(u)
      const wave = 0.05 * noise(m, 0.4, 2, 3) + 0.02 * noise(m, y, 7, 15)
      const depth = clamp(t + wave), fine = noise(m, y, 3, 60), grit = noise(m, y, 9, 26)
      const rind = 1 - smooth(0.1, 0.19, depth)
      const q = clamp((depth - 0.14) / 0.6) * layers, i = floor(q)
      const pick = (k) => 0.5 + 0.5 * lattice(k, 5, 9)
      const shadeOf = (k) => ramp(rim, look.bands ? pick(k) : k / layers + 0.2 * (pick(k) - 0.5))
      let colour = blend(shadeOf(i), shadeOf(i + 1), smooth(0.55, 1, q - i))
      const spar = smooth(0.74, 0.86, depth)
      crystalFace(0, m * 0.9, -0.55 + 0.2 * fine, px)
      const inner = px.colour, comb = noise(m * 3, y * 0.4, 5, 22)
      colour = blend(colour, inner, spar)
      const crust = blend(context.tint, context.speck, clamp(0.3 + noise(m, y, 8, 22)) * look.speckles)
      px.colour = blend(colour, crust, rind).map((v) => clamp(v * (0.95 + 0.06 * fine + 0.08 * grit + 0.12 * comb * spar)))
      px.rough = mix(mix(0.58, 0.42, spar), 0.92, rind)
      px.height = 0.5 + 0.06 * fine + 0.06 * grit + 0.14 * comb * spar + 0.1 * rind * fine
      px.metal = 0
    }
  }

  function nodulePainter() {
    const edge = outline(p), bands = look.bandColours.map(rgb)
    const kind = look.form
    return (tile, x, y, px) => {
      if (tile >= 3) {
        const a = noise(x, y, 1.3, 2.6), b = noise(x, y, 4.1, 9), c = noise(x, y, 2.2, 32)
        px.colour = blend(context.tint, context.speck, clamp(0.25 + 0.6 * a + 0.6 * c) * look.speckles).map((v) => v * (0.9 + 0.14 * b + 0.14 * c))
        px.height = 0.5 + 0.16 * b + 0.1 * c
        px.rough = 0.92
        return
      }
      // The first two pages hold one continuous sawn face.
      const wide = x + (tile - 0.5) / (0.5 - inset)
      const gx = (wide / 1.94) * 1.24, gz = (y / 0.98) * 1.24
      const angle = atan2(gz, gx), r = hypot(gx, gz) / edge(angle)
      const slow = noise(gx, gz, 1.7, 1.5), mid = noise(gx, gz, 4.2, 4.5), fine = noise(gx, gz, 8, 42)
      const rind = smooth(0.93, 0.965, r + 0.012 * mid)
      let colour
      px.rough = p.roughness
      if (kind === 'agate') {
        // Fortification bands follow the wall and sharpen into corners inward.
        const corner = 0.09 * abs(sin(angle * 2.5 + slow * 1.4)) * (1 - r) * smooth(0.12, 0.5, r)
        const q = (r + corner + 0.1 * slow + 0.016 * mid) * 44, i = floor(q)
        const pick = (k) => 0.5 + 0.5 * lattice(k, 3, 2)
        const heart = smooth(0.4, 0.3, r + 0.09 * slow)
        const tone = (k) => ramp(bands.slice(0, 4), pick(k))
        colour = blend(tone(i), tone(i + 1), smooth(0.5, 0.95, q - i))
        const red = (k) => ramp(bands.slice(4), pick(k + 40))
        colour = blend(colour, blend(red(i), red(i + 1), smooth(0.4, 1, q - i)), heart)
        // The centre closes with coarse, colourless quartz.
        cellular(lattice, gx, gz, 0.2, 16, cell)
        const druse = smooth(0.2, 0.16, r + 0.1 * slow + 0.04 * mid)
        const spar = 0.62 + 0.24 * cell.hue + 0.3 * line(cell.edge, 7)
        colour = blend(colour, [0.86, 0.85, 0.86].map((c) => c * spar), druse)
        colour = blend(colour, bands[4], 0.75 * line(r - 0.86 + 0.02 * slow, 40))
        px.height = 0.5 + 0.004 * fine
      } else if (kind === 'thunderegg') {
        // A star of blue chalcedony inside brown, spotted rhyolite.
        const star = 0.42 + 0.17 * cos(5 * angle + 0.8 + 0.8 * slow) + 0.08 * mid + 0.05 * slow
        const inside = smooth(0.02, -0.01, r - star)
        const q = (r / star) * 9 + 0.5 * slow, i = floor(q)
        const pick = (k) => 0.5 + 0.5 * lattice(k, 7, 4)
        const core = blend(ramp(bands.slice(3), pick(i)), ramp(bands.slice(3), pick(i + 1)), smooth(0.5, 1, q - i))
        cellular(lattice, gx, gz, 0.3, 8, cell)
        const spot = smooth(0.42, 0.3, cell.centre)
        const shell = blend(bands[0], bands[1], clamp(0.35 + 0.8 * mid + 0.5 * spot * cell.id)).map((c) => c * (0.95 + 0.12 * fine))
        colour = blend(blend(shell, bands[2], 0.85 * line(r - star - 0.018, 34)), core, inside)
        px.rough = mix(0.5, p.roughness, inside)
        px.height = 0.5 + 0.02 * fine * (1 - inside)
      } else {
        // Mud cracks filled from both walls with brown, then yellow calcite.
        cellular(lattice, gx + 0.05 * mid, gz + 0.05 * slow, 0.4, 2.1, cell)
        const width = 0.34 * smooth(1, 0.35, r) + 0.05
        const vein = cell.edge / width + 0.12 * mid
        const mud = bands[0].map((c) => c * (0.92 + 0.12 * mid + 0.12 * fine))
        const filled = smooth(1.04, 0.96, vein)
        const calcite = blend(blend(bands[1], bands[2], smooth(0.9, 0.62, vein)), bands[3], smooth(0.34, 0.1, vein + 0.1 * fine))
        colour = blend(mud, calcite.map((c) => c * (0.96 + 0.1 * fine)), filled)
        px.rough = mix(0.62, 0.2, filled)
        px.height = 0.5 + 0.02 * fine
      }
      const crust = blend(context.tint, context.speck, clamp(0.4 + mid))
      px.colour = blend(colour, crust, rind).map((c) => clamp(c * (1 + 0.03 * slow)))
      px.rough = mix(px.rough, 0.9, rind)
    }
  }
}

// Massive minerals are painted through the same 3D field as their mesh, so
// veins and bands run on across every corner.
function solidPainter({ p, look, noise, lattice, main, second, tint, speck, sample, cell }) {
  const d = new Vector3(), s = {}, m = {}
  const mounds = look.layout === 'botryoid'
    ? moundField(p, max(1, Math.round(look.n * p.crystalCount)), look.s.map((v) => v * p.crystalSize))
    : look.form === 'nugget' ? nuggetField(p) : null
  const g = p.grain
  return (tile, a, b, px) => {
    if (tile > 5) return
    project(tile, a, b, d)
    let x, y, z, cut = 0, crack = 0
    if (mounds) {
      const r = 0.74 + mounds(d.x, d.y, d.z, m)
      x = d.x * r
      y = d.y * r
      z = d.z * r
    } else {
      sample(d, s)
      ;({ x, y, z, cut, crack } = s)
    }
    const slow = noise(x, y, z, 1.5), mid = noise(x + 0.2 * slow, y, z, 5), small = noise(x, y, z, 14 * g), fine = noise(x, y, z, 48 * g)
    const warp = 0.16 * slow + 0.05 * mid
    let colour = main, shade = 1, bump = 0.05 * mid + 0.04 * small + 0.015 * fine
    let rough = p.roughness, metal = 0, ao = 1 - 0.45 * crack
    switch (look.form) {
      case 'cloud': {
        // Glassy, with pale healed fractures and drifting milk.
        const heal = line(noise(x + warp, y, z, 2.3) + 0.03 * small, 26) + 0.8 * line(noise(x, y + warp, z + 4, 3.1) + 0.03 * mid, 32)
        colour = blend(main, second, clamp(0.2 + 0.8 * slow + 0.35 * mid) * 0.8)
        colour = blend(colour, [0.98, 0.96, 0.95], clamp(heal) * 0.5 * look.veil + 0.12 * clamp(small))
        shade = 1 + 0.05 * mid
        rough += 0.12 * clamp(small)
        break
      }
      case 'sparkle': {
        const flake = cellular(lattice, x, y, z, 26 * g, cell)
        const glint = clamp(flake.id * 3 - 1.9)
        colour = blend(main, second, clamp(0.3 + 0.6 * slow + 0.4 * small) * 0.6)
        shade = 0.96 + 0.1 * flake.hue + 0.45 * glint
        metal = 0.55 * glint
        rough -= 0.2 * glint
        bump += 0.05 * flake.hue
        break
      }
      case 'chatoyant': {
        // Parallel silky fibres, kinked in step, crossed by dark iron bands.
        const across = 0.78 * y + 0.5 * x + 0.05 * slow + 0.022 * noise(x, z, 0.3, 6)
        const band = noise(0.4, across, 1.9, 8.5) + 0.35 * noise(0.8, across, 4.1, 26)
        const sheen = 0.5 + 0.5 * sin(band * 5 + 3.5 * (0.6 * x - 0.4 * z) + 1.5 * slow)
        const fibre = noise(across * 1.4, x * 0.5 - y * 0.7, z * 0.3, 64)
        colour = ramp([main.map((c) => c * 0.42), main, blend(main, second, 0.6), second], clamp(0.5 + 0.75 * band) * 0.62 + 0.38 * sheen)
        shade = 0.96 + 0.13 * fibre
        bump = 0.01 * fibre
        metal = 0.22 * sheen
        break
      }
      case 'satin': {
        colour = blend(main, second, clamp(0.25 + 0.75 * slow + 0.4 * (m.q ?? 0) - 0.2))
        shade = 0.86 + 0.16 * m.crease + 0.03 * fine
        bump = 0.02 * fine + 0.02 * small
        ao = 0.55 + 0.45 * m.crease
        break
      }
      case 'glow': {
        const band = noise(0.4, 0.7 * x + 0.6 * y - 0.3 * z + 0.4 * warp, 2.2, 7)
        colour = blend(main, second, clamp(0.3 + 0.7 * slow + 0.45 * band) * 0.8)
        shade = 0.95 + 0.08 * mid + 0.03 * fine
        bump = 0.02 * small + 0.01 * fine
        break
      }
      case 'breccia': {
        cellular(lattice, x + 0.9 * warp + 0.08 * mid, y + 0.14 * mid, z + 0.5 * warp + 0.03 * small, 2.6 + 1.1 * slow, cell)
        const { id, hue, edge } = cell
        const vein = clamp((0.07 + 0.16 * mid + 0.05 * slow - edge) * 13)
        const lines = noise(0.4, edge + 0.4 * x * hue + 0.08 * small, id * 3, 12)
        colour = ramp([main.map((c) => c * 0.62), main, blend(main, [0.86, 0.52, 0.2], 0.55)], 0.5 + 0.42 * id + 0.24 * lines)
        colour = blend(colour, blend(second, [0.95, 0.93, 0.88], clamp(0.5 + small)), vein * 0.92)
        shade = 0.96 + 0.06 * small + 0.04 * fine
        bump = 0.03 * small - 0.04 * vein
        break
      }
      case 'rind': {
        // Apple-green chalcedony in a crust of brown laterite.
        const crust = smooth(0.22, 0.4, slow * 0.9 + 0.35 * mid + 0.3 * d.y - 0.03)
        colour = blend(main, second, clamp(0.3 + 1.1 * mid * 0.7 + 0.5 * noise(0.3, y + 0.6 * warp, 1, 9)) * 0.8)
        const earth = blend(tint, speck, clamp(0.5 + small)).map((c) => c * (0.9 + 0.2 * mid))
        colour = blend(colour, earth, crust)
        shade = 0.97 + 0.06 * fine
        rough = mix(rough, 0.9, crust)
        bump += crust * (0.1 + 0.08 * small)
        break
      }
      case 'opal': {
        // Play of colour in seams through brown ironstone.
        const seam = noise(x * 0.8 + 0.5 * warp, y * 1.5, z * 0.8, 2.4) + 0.12 * mid
        const open = smooth(0.0, 0.06, seam)
        cellular(lattice, x + 0.14 * mid + 0.03 * small, y + 0.08 * small, z, 7, cell)
        const flash = clamp(0.35 + 0.55 * cell.id + 0.5 * slow + 0.28 * mid)
        colour = blend(ramp(PLAY, flash * 0.86), main, 0.22 + 0.25 * clamp(-cell.hue))
        colour = blend(colour, second, 0.24 * clamp(cell.hue))
        const iron = blend(tint, speck, clamp(0.4 + 0.8 * small + 0.4 * noise(0.3, y + warp, 2, 22))).map((c) => c * (0.95 + 0.2 * mid))
        colour = blend(iron, colour, open)
        shade = 0.98 + 0.12 * line(cell.edge, 12) * open
        rough = mix(0.72, rough, open)
        bump = mix(0.08 * small + 0.05 * mid, 0.004 * fine, open)
        break
      }
      case 'labrador': {
        // Blue schiller on a grey body, broken by cleavage and dark laths.
        const plane = 0.62 * x + 0.5 * y - 0.35 * z
        const zone = noise(0.3, plane + 0.18 * warp, 2.2, 3.2) + 0.35 * noise(x, y, z, 3)
        const flash = smooth(-0.12, 0.3, zone)
        const lath = noise(0.6 * plane, x - z, y * 0.3, 26)
        const hue = ramp([rgb('#1c3f9c'), second, rgb('#35b7b4'), rgb('#c0a03c')], clamp(0.32 + 0.5 * slow + 0.45 * noise(x, y, z + 3, 2.6)))
        colour = blend(main.map((c) => c * (0.9 + 0.3 * mid)), hue, flash * 0.85)
        const crackle = line(noise(0.3, plane * 1.1 + 0.02 * mid, 6, 13), 13) + 0.7 * line(noise(2, x - 0.8 * z + 0.02 * small, 1, 9), 16)
        shade = 0.94 + 0.16 * lath - 0.34 * clamp(crackle)
        metal = 0.3 * flash
        bump = 0.02 * lath - 0.07 * crackle
        break
      }
      case 'lapis': {
        // Deep blue with white calcite and brassy pyrite flecks.
        const calcite = clamp((noise(x + warp, y * 1.4, z, 3.4) + 0.4 * mid + 0.2 * small - 0.52) * 2.6) + 0.6 * line(noise(x, y + warp, z, 2.7), 22) * clamp(mid * 3)
        const speckle = noise(x, y, z, 30), run = clamp(0.4 + 1.4 * noise(x * 0.7, y * 2 + warp, z, 3))
        const pyrite = clamp((speckle + 0.3 * small - 0.5 + 0.12 * run) * 9) * run
        colour = blend(main, main.map((c) => c * 0.5), clamp(0.4 - mid - 0.5 * small))
        colour = blend(colour, [0.82, 0.84, 0.88], clamp(calcite) * 0.62)
        colour = blend(colour, second, pyrite)
        shade = 0.98 + 0.1 * small + 0.08 * fine
        metal = 0.95 * pyrite
        rough = mix(rough, 0.24, pyrite)
        break
      }
      case 'web': {
        // Brown matrix veins run through the blue knobs.
        cellular(lattice, x + 0.3 * warp, y, z, 4.2, cell)
        const web = clamp((0.1 + 0.08 * mid - cell.edge) * 12) * clamp(0.6 + slow * 1.4)
        const earth = clamp(1 - m.crease * 1.7)
        colour = blend(main, second, clamp(0.3 + 0.6 * slow + 0.3 * small) * 0.7)
        colour = blend(colour, blend(tint, [0.16, 0.1, 0.07], 0.4), clamp(web * 0.85 + earth * 0.8))
        shade = 0.95 + 0.07 * small + 0.05 * fine
        ao = 0.6 + 0.4 * m.crease
        rough += 0.2 * web
        bump = 0.03 * small + 0.02 * fine - 0.05 * web
        break
      }
      case 'swirl': {
        // Interlocking fibrous swirls with black aegirine and pale cores.
        const ax = x + 0.34 * noise(x, y, z, 2.2), ay = y + 0.34 * noise(x + 5, y, z, 2.2)
        const bend = noise(ax, ay, z, 2.4)
        const fibre = noise(bend * 2.2, ax * 0.35, ay * 0.35, 24) + 0.5 * noise(bend * 2.4, z * 0.3, ax * 0.3, 62)
        colour = ramp([main.map((c) => c * 0.5), main, blend(main, second, 0.55), second], clamp(0.5 + 0.5 * fibre + 0.5 * bend))
        const dark = clamp((noise(x, y, z + 9, 6) + 0.4 * small - 0.42) * 5)
        colour = blend(colour, [0.1, 0.08, 0.1], dark * 0.85)
        metal = 0.12 * clamp(fibre)
        bump = 0.03 * fibre
        break
      }
      case 'kidney': {
        // Polished kidneys with a dark skin and earthy red creases.
        colour = blend(main, second, clamp(0.12 + 0.35 * slow + 0.8 * (1 - m.crease)))
        const ray = noise((m.x ?? 0) * 0.6, (m.z ?? 0) * 0.6, m.id * 3, 32)
        shade = 0.9 + 0.12 * m.crease + 0.05 * ray
        metal = p.metal * m.crease
        rough = mix(0.75, rough, m.crease) + 0.05 * small
        if (look.tarnish) colour = blend(colour, film(0.3 + slow + 0.3 * m.id), look.tarnish * clamp(0.3 + mid))
        bump = 0.012 * ray + 0.01 * fine
        ao = 0.5 + 0.5 * m.crease
        break
      }
      case 'malachite': {
        // Concentric light and dark layers wrap every dome.
        const depth = (1 - sqrt(max(0, 1 - (m.q ?? 0)))) * 9 + 0.5 * slow + 0.12 * mid + 5 * m.id
        const i = floor(depth), pick = (k) => 0.5 + 0.5 * lattice(k, 11, 6)
        const t = mix(pick(i), pick(i + 1), smooth(0.35, 0.9, depth - i))
        colour = ramp([main.map((c) => c * 0.5), main, blend(main, second, 0.55), second], t)
        shade = 0.9 + 0.1 * m.crease + 0.04 * fine
        ao = 0.6 + 0.4 * m.crease
        bump = 0.02 * (t - 0.5) + 0.01 * fine
        break
      }
      case 'tarnish': {
        // Peacock colours on fresh, uneven copper sulphide.
        const t = 0.35 + 0.62 * slow + 0.4 * mid + 0.16 * small
        colour = blend(main, film(t), 0.78 * p.metal)
        const gangue = clamp((noise(x + 7, y, z, 3.1) + 0.3 * small - 0.46) * 6)
        colour = blend(colour, blend(tint, speck, clamp(0.5 + small)), gangue)
        shade = 0.9 + 0.14 * small + 0.08 * fine
        metal = p.metal * (1 - gangue)
        rough += 0.14 * clamp(small) + 0.4 * gangue
        bump = 0.09 * mid + 0.09 * small + 0.03 * fine
        break
      }
      case 'banded': {
        // Steel hematite, red jasper and thin tiger-eye seams.
        const bed = y + 0.16 * x + 0.05 * z + 0.24 * warp + 0.018 * noise(x, y, z, 9)
        const q = bed * 11, i = floor(q), pick = (k) => 0.5 + 0.5 * lattice(k, 2, 13)
        const t = mix(pick(i), pick(i + 1), smooth(0.8, 0.98, q - i))
        const thin = noise(0.3, bed, 2, 60), iron = smooth(0.56, 0.42, t), gold = smooth(0.88, 0.93, t)
        colour = blend(second.map((c) => c * (1 + 0.22 * thin)), main.map((c) => c * (0.85 + 0.25 * thin)), iron)
        colour = blend(colour, [0.8, 0.55, 0.2], gold * 0.85)
        shade = 0.96 + 0.1 * small + 0.06 * fine
        metal = p.metal * iron
        rough = mix(0.5, rough, iron)
        bump = 0.05 * (iron - 0.5) + 0.03 * thin + 0.03 * small
        break
      }
      case 'cinnabar': {
        // Scarlet crusts through pale, sugary quartz.
        const vein = clamp((0.32 + 0.9 * noise(x + warp, y, z, 2.6) + 0.45 * mid + 0.3 * small) * 2)
        colour = blend(blend(second, tint, clamp(0.4 + small)), blend(main, main.map((c) => c * 0.5), clamp(0.25 - small - 0.4 * fine)), vein)
        shade = 0.96 + 0.1 * fine
        const spark = clamp((fine - 0.4) * 5) * vein
        metal = p.metal * vein + 0.4 * spark
        rough = mix(0.6, rough, vein) - 0.15 * spark
        bump = 0.08 * small + 0.05 * fine + 0.04 * vein
        break
      }
      case 'pisolite': {
        // Round, concentric pellets in earthy clay.
        cellular(lattice, x, y, z, 6.4 * g, cell)
        const r = 0.33 + 0.12 * cell.hue, inside = smooth(r + 0.03, r - 0.03, cell.centre)
        const ring = 0.5 + 0.5 * sin((cell.centre / r) * 9)
        const pellet = blend(main.map((c) => c * 0.72), second, clamp(0.4 + 0.5 * cell.id + 0.2 * ring))
        colour = blend(blend(main, second, clamp(0.35 + 0.6 * slow + 0.3 * small)), pellet, inside)
        shade = 0.95 + 0.1 * small + 0.1 * fine
        bump = inside * 0.32 * sqrt(max(0, 1 - (cell.centre / r) ** 2)) + 0.05 * small + 0.04 * fine
        ao *= 1 - 0.35 * line(cell.centre - r, 14)
        break
      }
      case 'nugget': {
        colour = blend(main, second, clamp(0.35 + 0.6 * mid + 0.4 * small))
        const dirt = clamp((0.34 - m.crease) * 2.2)
        colour = blend(colour, [0.24, 0.17, 0.1], dirt * 0.7)
        shade = 0.95 + 0.06 * small + 0.05 * fine
        metal = p.metal * (1 - 0.7 * dirt)
        rough += 0.12 * fine + 0.35 * dirt
        bump = 0.06 * small + 0.035 * fine - 0.1 * clamp(-small * 3 - 0.9)
        ao = 0.65 + 0.35 * m.crease
        break
      }
      case 'goldvein': {
        // Leaves and wires of gold along cracks in white quartz.
        const path = noise(x + warp, y, z, 2.1) + 0.12 * mid + 0.05 * small
        const vein = clamp((0.13 + 0.16 * mid + 0.16 * small - abs(path)) * 14) * clamp((0.75 + 1.4 * slow + mid) * 2)
        const rust = clamp(1 - abs(path) * 5) * clamp(0.4 + mid)
        colour = blend(main, [0.98, 0.97, 0.94], clamp(0.4 + slow + 0.4 * small) * 0.7)
        colour = blend(colour, [0.62, 0.42, 0.24], rust * 0.5)
        colour = blend(colour, second, clamp(vein))
        shade = 0.95 + 0.07 * small + 0.05 * fine
        metal = p.metal * clamp(vein)
        rough = mix(0.5, rough, clamp(vein))
        bump = 0.05 * small + 0.12 * clamp(vein) * (0.7 + fine)
        break
      }
    }
    const worn = 1 - 0.18 * cut
    px.colour = colour.map((c) => clamp(c * shade * worn * (1 - 0.35 * crack)))
    px.height = 0.5 + bump - 0.12 * crack
    px.rough = rough + 0.2 * crack
    px.metal = metal
    px.ao = ao
  }
}
