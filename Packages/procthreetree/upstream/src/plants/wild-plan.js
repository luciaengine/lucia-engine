import { Color, Vector3 } from 'three'
import { frame } from './surfaces.js'
import { offset, organs, outlines, ray, tint, turn } from './wild-organs.js'

const { PI, cos, sin, max, min, sqrt } = Math
const up = new Vector3(0, 1, 0)
const colours = new Map()
const paint = (hex) => (colours.has(hex) ? colours : colours.set(hex, new Color(hex))).get(hex)

// Draw a species from its plan: basal leaves, stem leaves, an inflorescence and
// one flower. Lengths are metres on a plant of the catalogue height `s.height`.
export function drawPlan(p, s, plan, batch, rng) {
  const H = s.height,
    scale = p.height / H
  // The Michigan calendar supplies a season; farm plants a named stage.
  const season = p.farmStage ? null : p.season
  const stage = p.farmStage ?? p.variant
  const inBud = season ? season.stage === 'bud' : stage === 'buds' || stage === 'young'
  const seed = season ? false : stage === 'dry' || stage === 'ripe'
  const flowering = !season || inBud || season.flowerOpen > 0
  // Before the buds form, the top leaf ends the shoot.
  const shoot = Math.max(0, ...(plan.leaves ?? []).map((l) => l.at ?? l.to))
  const climb = flowering ? 1 : 1 / (shoot || 1)
  const fade = season ? 0 : seed ? 0.8 : stage === 'faded' ? 0.45 : 0
  // Keep hair-thin stems connected on the distant cutouts.
  const line = batch.geometry ? 0 : (1.05 * H) / (p.resolution ?? 512)
  const organ = organs(batch, p, scale, line)
  const { curve, strip, plate, lathe, ball } = organ
  const green = new Color(p.leaf).lerp(paint('#b4924f'), fade)
  const petalColour = new Color(p.tips).lerp(paint('#d8b98a'), fade)
  const stemColour = (plan.stemColour ? new Color(plan.stemColour) : green.clone().lerp(paint('#a9bd6c'), 0.25))
    .lerp(paint('#a98a50'), fade)
  const wide = p.spread / s.spread
  const vary = (range = 0.3) => 1 + (rng() - 0.5) * range * (p.variation ?? 1)
  const density = p.density * (p.variant === 'sparse' ? 0.5 : p.variant === 'peak' ? 1.5 : 1)
  const count = density ? max(1, Math.round((plan.stems ?? 5) * density)) : 0
  if (!count) return { count }
  let focus,
    best = -Infinity

  function blade(base, a, spec, size, normal = up, dir = ray(a)) {
    const colour = tint(spec.colour ? new Color(spec.colour).lerp(paint('#b4924f'), fade) : green, vary(0.42))
    const length = spec.len * size
    const options = { ...spec, axis: normal, pitch: (spec.pitch ?? 0.4) + (rng() - 0.5) * (spec.stir ?? 0.3),
      droop: (spec.droop ?? 0.6) * vary(0.5), roll: (rng() - 0.5) * (spec.roll ?? 0.5) }
    if (spec.edge) options.edge = paint(spec.edge)
    if (spec.outline) plate(base, dir, length, outlines[spec.outline] ?? spec.outline, colour, options)
    else strip(base, dir, length, (spec.w ?? 0.01) * size, colour, options)
  }
  // Compound leaves hang flat leaflets from an arching rachis.
  function compound(base, a, spec, size) {
    const { pairs = 3, leaflet, rank = 1, ternate } = spec
    const length = spec.len * size,
      pitch = (spec.pitch ?? 0.6) + (rng() - 0.5) * 0.3,
      droop = (spec.droop ?? 0.7) * vary(0.4)
    const at = organ.plane(base, ray(a), up, length, pitch, droop, (rng() - 0.5) * (spec.roll ?? 0.4))
    const girth = (spec.girth ?? 0.0016) * sqrt(size)
    const rachis = spec.stalkColour ? paint(spec.stalkColour) : green.clone().lerp(paint('#a9bd6c'), 0.25)
    curve([at(0, 0), at(0, length * 0.35), at(0, length * 0.7), at(0, length)], girth, girth * 0.5, rachis,
      { sides: 4, steps: 5 })
    const pinna = (y, side, grow, r) => {
      const root = at(0, y),
        ahead = at(0, y + length * 0.02)
      const f = ahead.sub(root).normalize(),
        across = at(length * 0.02, y).sub(root).normalize()
      const angle = side * (spec.angle ?? 1.1)
      const dir = f.clone().multiplyScalar(cos(angle)).addScaledVector(across, sin(angle)).normalize()
      const normal = across.cross(f).normalize()
      if (r > 1) {
        const l = length * (spec.branch ?? 0.45) * grow
        const tip = offset(root, dir, l)
        curve([root, tip], girth * 0.6, girth * 0.3, rachis, { sides: 3 })
        const inner = spec.inner ?? 3
        const lateral = dir.clone().cross(normal).normalize()
        for (let j = 1; j <= inner; j++)
          for (const s of j === inner ? [0] : [-1, 1]) {
            const d = dir.clone().multiplyScalar(cos(s * 1)).addScaledVector(lateral, sin(s * 1)).normalize()
            blade(root.clone().lerp(tip, j / inner), 0, { pitch: 0, droop: 0.4, stir: 0.4, ...leaflet },
              size * grow * (s ? 0.8 : 1), normal, d)
          }
        return
      }
      const stalk = leaflet.stalk ? offset(root, dir, leaflet.stalk * size) : root
      if (leaflet.stalk) curve([root, stalk], girth * 0.6, girth * 0.4, rachis, { sides: 3 })
      blade(stalk, 0, { pitch: 0, droop: 0.4, stir: 0.3, roll: 0.3, ...leaflet }, size * grow, normal, dir)
    }
    if (!ternate) {
      const start = spec.start ?? 0.35
      for (let j = 0; j < pairs; j++) {
        const t = j / pairs
        for (const side of [-1, 1]) pinna(length * (start + (0.96 - start) * t), side,
          spec.even ? 1 : 0.62 + 0.55 * sin(PI * (0.18 + 0.72 * t)), rank)
      }
    } else for (const side of [-1, 1]) pinna(length * 0.995, side, 1, rank)
    pinna(length, 0, ternate ? 1.08 : 1, rank)
  }
  function leaf(base, a, spec, size = 1) {
    size *= vary(0.34)
    let root = base
    if (spec.petiole) {
      const l = spec.petiole * size * (spec.uneven ? vary(spec.uneven) : 1),
        rise = (spec.stand ?? 0.9) + (rng() - 0.5) * (spec.scatter ?? 0.5)
      const at = organ.plane(base, ray(a), up, l, rise + (spec.arch ?? 0.35), 2 * (spec.arch ?? 0.35))
      const girth = spec.girth ?? 0.0018
      root = curve([base, at(0, l * 0.5), at(0, l)], girth, girth * 0.7,
        spec.stalkColour ? paint(spec.stalkColour) : stemColour, { sides: 4, steps: 4 })
    }
    if (spec.fan) for (let k = 0; k < spec.fan; k++)
      blade(root, a + (k * 2 * PI) / spec.fan, { pitch: 0.3, droop: 0.5, stir: 0.3, ...spec.leaflet }, size * (0.82 + 0.18 * cos((k * 2 * PI) / spec.fan)))
    else if (spec.leaflet) compound(root, a, spec, size)
    else blade(root, a, spec, size)
  }

  function petals(base, axis, spin, r, spec, open) {
    const around = frame(axis),
      n = spec.n
    const colour = spec.colour ? new Color(spec.colour).lerp(paint('#d8b98a'), fade) : petalColour
    for (let i = 0; i < n; i++) {
      const a = spin + ((i + (spec.shift ?? 0)) * 2 * PI) / n
      const e0 = spec.e0 ?? 0.35,
        e1 = spec.e1 ?? 0.1
      strip(offset(base, around(a), r * (spec.from ?? 0.05)), around(a),
        r * (spec.len ?? 1) * vary(spec.ragged ?? 0.1), r * spec.w * (open ? 1 : 0.7),
        tint(colour, vary(0.22)), {
          axis, panel: 1, shape: 'obovate', rows: 6, cols: 4, fold: 0.1, ...spec, edge: undefined,
          pitch: open ? e0 + (rng() - 0.5) * (spec.stir ?? 0.12) : 1.5, droop: open ? e0 - e1 : -0.25,
          roll: spec.roll ?? 0,
        })
    }
  }
  function flower(base, axis, spin, size, f, open = true) {
    const r = f.r * size
    const around = frame(axis)
    if (f.draw && open && !seed) f.draw({ organ, base, axis, around, spin, r, colour: petalColour, green, stemColour, rng, vary, paint })
    if (f.calyx) {
      const c = f.calyx
      const colour = c.colour ? paint(c.colour) : stemColour
      if (c.rows) base = lathe(base, axis, c.rows.map(([y, q]) => [y * r, q * r]), colour,
        { sides: c.sides ?? 7, panel: c.panel ?? 0, lobes: c.lobes, flute: c.flute, shade: c.shade })
      if (c.n) petals(base, axis, spin + PI / c.n, r, { shape: 'tepal', rows: 3, cols: 2, panel: 0, colour: '#' + colour.getHexString(), ...c }, open || seed)
    }
    if (seed) {
      if (!f.calyx?.rows) ball(offset(base, axis, r * 0.12), axis, r * (f.fruit?.[0] ?? 0.22), r * (f.fruit?.[1] ?? 0.24),
        f.fruit?.[2] ? paint(f.fruit[2]) : stemColour, 7, 4)
      return base
    }
    if (!open) {
      const w = f.bud?.[0] ?? 0.22,
        h = f.bud?.[1] ?? 0.42
      lathe(base, axis, [[0, r * w * 0.5], [h * r, r * w], [1.3 * h * r, r * w * 0.8], [2 * h * r, r * 0.02]],
        f.bud?.[2] ? paint(f.bud[2]) : inBud ? stemColour : petalColour.clone().lerp(stemColour, 0.4),
        { sides: 7, shade: (c, t) => c.lerp(stemColour, max(0, 0.7 - 1.6 * t)) })
      return base
    }
    if (f.tube) base = lathe(base, axis, f.tube.map(([y, q]) => [y * r, q * r]),
      f.tubeColour ? paint(f.tubeColour) : petalColour, { sides: f.sides ?? 8, shade: f.tubeShade })
    for (const ring of f.petals ?? []) petals(base, axis, spin, r, ring, open)
    if (f.button) ball(offset(base, axis, r * f.button[1] * 0.5), axis, r * f.button[0], r * f.button[1], paint(f.button[2]), 5, 2)
    if (f.disc) {
      const [w, h, hex, n = 26] = f.disc
      const colour = paint(hex)
      const rows = f.discRows ?? [[0, w], [h * 0.55, w * 0.93], [h * 0.9, w * 0.62], [h, w * 0.02]]
      lathe(offset(base, axis, r * 0.02), axis, rows.map(([y, q]) => [y * r, q * r]), colour,
        { sides: 12, panel: 3, shade: (c, t) => c.multiplyScalar(0.72 + 0.4 * t) })
      for (let k = 0; k < n; k++) {
        const t = sqrt((k + 0.5) / n) * 0.95
        const at = offset(offset(base, around(k * turn), r * w * t), axis, r * (0.02 + h * sqrt(1 - t * t * 0.8)))
        ball(at, axis, r * w * 0.95 / sqrt(n) , r * w * (f.pile ?? 0.13), tint(colour, 0.85 + 0.45 * rng()), 4, 2)
      }
    }
    if (f.stamens) {
      const { n, len, spread = 0.35, colour: hex = '#e9e7b0', anther = '#f1c232', fat = 0.035, thin = 0.012 } = f.stamens
      for (let k = 0; k < n; k++) {
        const t = f.stamens.ring ? 1 : sqrt((k + 0.6) / n)
        const tip = offset(offset(base, axis, r * len * (1 - 0.25 * t) * vary(0.2)), around(k * turn), r * spread * t)
        curve([offset(base, around(k * turn), r * 0.05 * t), tip], r * thin, r * thin * 0.7, paint(hex), { sides: 3 })
        ball(tip, axis, r * fat, r * fat * (f.stamens.long ?? 1.5), paint(anther), 4, 2)
      }
    }
    if (f.pistil) {
      const [w, h, hex] = f.pistil
      ball(offset(base, axis, r * h * 0.5), axis, r * w, r * h * 0.6, paint(hex), 7, 4)
    }
    return base
  }
  function show(point, size, axis, bias = 0) {
    const score = point.y + 0.5 * point.z + 0.2 * axis.z * H - bias * H
    if (score <= best) return
    best = score
    const view = offset(axis, up, 0.25).addScaledVector(new Vector3(0.1, 0, 1), 0.5).normalize()
    focus = [...point.clone().multiplyScalar(scale), max(size, 0.02 * H) * scale, ...view]
  }

  const f = plan.flower
  let twig = stemColour
  // Bend a pedicel from its node to the flower. Nodding flowers hang from a crook.
  function pedicel(node, a, length, rise, size = 1, open = true, h = plan.head, tilt) {
    const nod = h.nod ?? 0,
      girth = (h.girth ?? 0.0011) * sqrt(size)
    const dir = ray(a)
    let tip, axis
    if (nod) {
      const l = length
      const crown = offset(offset(node, dir, l * 0.42), up, l * (0.8 + 0.2 * rise))
      tip = offset(offset(crown, dir, l * 0.42), up, -l * 0.3 * nod)
      curve([node, offset(offset(node, dir, l * 0.14), up, l * 0.52), crown, tip], girth, girth * 0.7, twig, { sides: 4, steps: 8 })
      axis = offset(dir.multiplyScalar(h.face ?? 0.35), up, -nod).normalize()
    } else {
      tip = offset(offset(node, dir, length * cos(rise)), up, length * sin(rise))
      if (length > 1e-5) curve([node, offset(node.clone().lerp(tip, 0.5), up, -0.09 * length), tip], girth, girth * 0.75, twig, length < 0.009 ? { sides: 3, steps: 1 } : { sides: 4, steps: 3 })
      axis = offset(dir.multiplyScalar(cos(tilt ?? h.tilt ?? rise)), up, sin(tilt ?? h.tilt ?? rise)).normalize()
    }
    const mouth = flower(tip, axis, a, size, f, open)
    show(mouth, f.r * size * (h.zoom ?? 1.6), axis, open ? 0 : 1)
    return tip
  }

  function umbel(node, axis, a, h, size) {
    const around = frame(axis),
      n = Math.round(h.n * (h.even ? 1 : vary(0.25)))
    if (h.hub) ball(node, axis, h.hub * size, h.hub * size, twig, 6, 3)
    if (h.bracts) petals(node, axis, a, h.bracts.r * size, { panel: 0, shape: 'lance', rows: 4, cols: 2, colour: '#' + green.getHexString(), ...h.bracts }, true)
    for (let k = 0; k < n; k++) {
      const t = (k + 0.5) / n
      const tilt = (h.low ?? 0.1) + (1 - (h.low ?? 0.1)) * (1 - t) ** (h.pack ?? 0.7)
      const e = tilt * PI * 0.5
      const dir = around(a + k * turn).multiplyScalar(cos(e)).addScaledVector(axis, sin(e)).normalize()
      const l = h.reach * size * vary(h.loose ?? 0.25)
      const tip = offset(node, dir, l)
      if (h.sag) tip.y -= h.sag * l * (1 - tilt)
      const face = h.sag ? offset(dir, up, -h.sag).normalize() : h.up ? offset(dir, axis, h.up).normalize() : dir
      if (h.rays !== false) curve([node, offset(node.clone().lerp(tip, 0.5), up, (h.sag ? 0.18 : -0.04) * l), tip], h.girth ?? 0.0009, (h.girth ?? 0.0009) * 0.7, twig, { sides: 3, steps: h.sag ? 4 : 2 })
      flower(tip, face, a + k, size * vary(0.2), f, !inBud && rng() > (h.closed ?? 0.12))
    }
    show(offset(node, axis, h.reach * 0.4 * size), h.reach * size * (h.zoom ?? 1.2) + f.r, offset(axis, ray(a), 0.4).normalize())
  }

  function stalked(node, a, length, h, size) {
    const tip = offset(offset(node, ray(a), length * 0.8), up, length * 0.62)
    curve([node, offset(offset(node, ray(a), length * 0.36), up, length * 0.46), tip], 0.0019, 0.0015, twig, { sides: 4, steps: 4 })
    umbel(tip, offset(ray(a).multiplyScalar(0.75), up, h.tilt ?? 0.65).normalize(), a, h, size)
  }

  function head(point, axis, a, size, h) {
    twig = h.stalk ? new Color(h.stalk).lerp(paint('#a98a50'), fade) : stemColour
    if (h.type === 'single') {
      let top = point(1)
      if (h.nod) {
        const l = h.crook ?? 0.03
        const crown = offset(offset(top, ray(a), l * 0.5), up, l * 0.7)
        const end = offset(offset(top, ray(a), l * 1.15), up, l * (0.7 - 0.7 * h.nod))
        curve([top, crown, end], (plan.girth ?? 0.002) * 0.7, (plan.girth ?? 0.002) * 0.55, h.colour ? paint(h.colour) : twig, { steps: 7 })
        top = end
        axis = offset(ray(a).multiplyScalar(h.face ?? 0.3), up, -h.nod).normalize()
      } else axis = offset(axis.clone().multiplyScalar(1), ray(a), (h.lean ?? 0.45) * vary(1.1)).normalize()
      const mouth = flower(top, axis, rng() * 6.28, size, f, !(inBud || (p.variant === 'buds')) )
      show(mouth, f.r * size * (h.zoom ?? 1.3), axis)
    } else if (h.type === 'umbel') umbel(point(1), axis, a, h, size)
    else if (h.type === 'raceme') {
      const n = Math.max(2, Math.round(h.n * (0.5 + 0.5 * size) * vary(0.15))),
        from = h.from ?? 0.6
      const w = h.whorl ?? 1
      for (let k = 0; k < n; k++) {
        const t = (w > 1 ? Math.floor(k / w) / Math.ceil(n / w) : k / n)
        const node = point(from + (1 - from) * (h.even ? t : t ** 0.88))
        const angle = h.oneSided ? a + (k % 2 ? 1 : -1) * h.oneSided * rng() : w > 1
          ? a + (k % w) * 2 * PI / w + Math.floor(k / w) * 0.7 + 0.25 * rng() : a + k * turn
        const bud = t > 1 - (h.buds ?? 0.2) || inBud
        const grow = size * (1 - (h.taper ?? 0.35) * t) * (bud ? 0.8 - 0.4 * max(0, t - 0.7) : 1)
        if (h.bract) blade(node, angle, h.bract, size * (1 - 0.6 * t))
        pedicel(node, angle, h.len * size * (1 - (h.shrink ?? 0.5) * t) * vary(0.3), bud ? (h.budRise ?? h.rise ?? 0.3) : (h.rise ?? 0.3), grow, !bud, h)
      }
    } else if (h.type === 'corymb') {
      // Unequal stalks that all reach the same flat or gently domed top.
      const top = point(1)
      for (let k = 0; k < h.arms; k++) {
        const t = sqrt((k + 0.4) / h.arms),
          angle = a + k * turn
        const node = point(1 - (h.depth ?? 0.08) * t)
        const hub = offset(offset(top, ray(angle), h.reach * size * t * vary(0.25)), up, h.reach * size * ((h.lift ?? 0.5) - (h.dome ?? 0.25) * t * t) * vary(0.12))
        curve([node, offset(offset(node, ray(angle), node.distanceTo(hub) * 0.42 * t), up, (hub.y - node.y) * 0.4), hub], h.girth ?? 0.0012, (h.girth ?? 0.0012) * 0.7, twig, { sides: 4, steps: 3 })
        for (let j = 0; j < h.n; j++) {
          const q = sqrt((j + 0.3) / h.n),
            b = angle + j * turn
          const tip = offset(offset(hub, ray(b), h.cluster * size * q), up, h.cluster * size * (0.75 - (h.bulge ?? 0.22) * (h.bulge ? q * q : q)) * vary(0.2))
          curve([hub, tip], (h.girth ?? 0.0012) * 0.55, (h.girth ?? 0.0012) * 0.4, twig, { sides: 3 })
          flower(tip, offset(ray(b).multiplyScalar((h.tilt ?? 0.3) * vary(1)), up, 1).normalize(), b, size * vary(0.2), f, !inBud && rng() > (h.closed ?? 0.06))
        }
      }
      show(offset(top, up, h.reach * 0.5 * size), h.reach * size * 1.1, offset(axis, ray(a), 0.4).normalize())
    } else if (h.type === 'double') {
      // Compound umbel: rays rise from one point and each carries a flat umbellet.
      const node = point(1),
        around = frame(axis),
        n = Math.max(3, Math.round(h.rays * (0.45 + 0.55 * size)))
      if (h.bracts) petals(node, axis, a, h.bracts.r, { panel: 0, shape: 'linear', rows: 3, cols: 1, colour: '#' + green.getHexString(), ...h.bracts }, true)
      for (let k = 0; k < n; k++) {
        const t = sqrt((k + 0.35) / n),
          tilt = t * (h.open ?? 0.95) * (inBud ? 0.5 : 1),
          d = around(a + k * turn)
        const dir = d.clone().multiplyScalar(sin(tilt)).addScaledVector(axis, cos(tilt))
        const tip = offset(node, dir, h.reach * size * (1 + (h.flat ?? 0.7) * (1 / cos(tilt) - 1)) * vary(0.1))
        curve([node, offset(node.clone().lerp(tip, 0.5), axis, -0.05 * h.reach * size), tip], h.girth ?? 0.0009, (h.girth ?? 0.0009) * 0.6, twig, { sides: 3, steps: 2 })
        const face = offset(axis, d, 0.35 * t).normalize(),
          ring = frame(face)
        const rim = t > 0.68 && h.radiate
        for (let j = 0; j < h.n; j++) {
          const q = sqrt((j + 0.2) / h.n),
            out = ring(j * turn + k)
          const at = offset(offset(tip, out, h.cluster * size * q), face, h.cluster * size * (0.55 - 0.25 * q * q))
          if (j % 2 === 0) curve([tip, at], (h.girth ?? 0.0009) * 0.45, (h.girth ?? 0.0009) * 0.35, twig, { sides: 3 })
          flower(at, offset(face, out, 0.35 * q).normalize(), j, size * vary(0.2), f, !inBud)
          // Enlarged, deeply cleft petals face out from the edge of the umbel.
          if (rim && !inBud && !seed && q > 0.55 && out.dot(d) > 0.25)
            strip(at, out, h.radiate * size * vary(0.2), h.radiate * size * (h.radiateWidth ?? 0.42), petalColour, { axis: face, panel: 1, shape: 'heart', notch: 0.45, pitch: 0.2, droop: 0.25, rows: 5, cols: 4 })
        }
      }
      show(offset(node, axis, h.reach * 0.8 * size), h.reach * size * 1.1, offset(axis, ray(a), 0.5).normalize())
    } else if (h.type === 'cyme') {
      // Forking pedicels: each flower may be carried in a small terminal group.
      const hub = point(1)
      const n = Math.max(1, Math.round(h.n * vary(0.3)))
      for (let k = 0; k < n; k++) {
        const angle = a + (k * 2 * PI) / n + rng() * 0.6
        pedicel(k ? point(1 - (h.stagger ?? 0.04) * k) : hub, angle, h.len * size * vary(0.5) * (k ? 1 : 0.7),
          (h.rise ?? 0.8) + (k ? 0 : 0.4), size * vary(0.15), !inBud && (k < 2 || rng() > (h.closed ?? 0.25)), h)
      }
    } else if (h.type === 'panicle') {
      const n = h.arms,
        from = h.from ?? 0.7
      for (let k = 0; k < n; k++) {
        const t = k / n,
          node = point(from + (1 - from) * (h.stir ? min(1, max(0, t + (h.stir * (rng() - 0.5)) / n)) : t)),
          angle = a + k * turn
        const l = h.reach * size * (1 - (h.taper ?? 0.6) * t) * vary(0.3)
        const e = (h.rise ?? 0.7) * (h.stir ? vary(h.stir) : 1)
        // `fall` bends an arm over, so that its flowers follow the arch.
        const bough = h.fall && ((q) => offset(offset(node, ray(angle), l * cos(e) * q), up, l * (sin(e) * q - h.fall * q * q * (1 - 0.8 * t))))
        const tip = bough ? bough(1) : offset(offset(node, ray(angle), l * cos(e)), up, l * sin(e))
        const arm = bough ? [node, bough(0.33), bough(0.67), tip] : [node, offset(node.clone().lerp(tip, 0.5), up, (h.sag ? 0.12 : -0.06) * l), tip]
        curve(arm, h.girth ?? 0.0012, (h.girth ?? 0.0012) * 0.6, twig, { sides: 4, steps: 4 })
        const m = max(1, Math.round(h.n * (1 - 0.4 * t)))
        for (let j = 0; j < m; j++) {
          const u = m === 1 ? 1 : (h.bare ?? 0.35) + (1 - (h.bare ?? 0.35)) * ((j + 1) / m)
          const q = bough ? bough(u) : node.clone().lerp(tip, u)
          pedicel(q, angle + (j === m - 1 ? 0 : j * 2.4), h.len * size * (j === m - 1 ? 0.3 : 1) * vary(0.4), h.lift ?? 0.8, size * vary(0.15),
            !inBud && rng() > (h.closed ?? 0.12), h)
        }
      }
    } else if (h.type === 'heads') h.draw({ organ, point, axis, a, size, plan, rng, vary, green, petalColour, stemColour, paint, inBud, seed, show, flower, f, umbel: stalked })
  }

  const phase = rng() * 2 * PI
  const root = (plan.root ?? 0.12) * s.spread * H * wide
  const splay = (plan.splay ?? 0.5) * s.spread * H * wide
  const drift = p.variant === 'windswept' ? 0.2 : 0
  const b = plan.basal
  if (b) for (const [k, set] of (Array.isArray(b) ? b : [b]).entries()) {
    const crowns = set.crowns ?? 1
    const n = max(1, Math.round(set.n * min(1.6, density)))
    for (let i = 0; i < n; i++) {
      const a = phase + k + i * turn + 0.25 * rng()
      const c = i % crowns
      const at = ray(phase + c * turn).multiplyScalar(crowns > 1 ? root * 1.6 * sqrt(c / crowns) : 0)
      // Outer leaves lie lower than the young ones at the heart of the crown.
      const age = 1 - i / n
      const spec = { ...set.leaf }
      if (spec.petiole) spec.stand = (spec.stand ?? 0.9) - (set.fan ?? 0.35) * (age - 0.5)
      else spec.pitch = (spec.pitch ?? 0.4) - (set.fan ?? 0.5) * (age - 0.5)
      leaf(offset(at, ray(a), (set.ring ?? 0.004) * age).setY(set.lift ?? 0.001 * H), a, spec, 0.72 + 0.34 * age)
    }
  }
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn + 0.3 * rng(),
      d = ray(a),
      q = sqrt((i + 0.3) / count)
    const start = d.clone().multiplyScalar(root * q)
    const height = H * (plan.stature ?? 0.9) * (i === 0 ? 1 : 1 - (plan.uneven ?? 0.32) * rng())
    const bow = (rng() - 0.5) * (plan.bow ?? 0.08) * height
    const side = ray(a + PI / 2),
      reach = splay * q * vary(0.3)
    const stem = (t) => {
      const point = offset(offset(start, d, reach * t ** (plan.curl ?? 1.3)), side, bow * sin(PI * t) + (plan.wave ?? 0) * height * sin(7 * t + i))
      const low = plan.creep ? (t < plan.creep ? 0.04 * t : (0.04 * plan.creep + (1 - 0.04 * plan.creep) * ((t - plan.creep) / (1 - plan.creep)) ** 1.5)) : t
      point.y = height * (plan.arch ? t * (1 + plan.arch - plan.arch * t) : low)
      point.x += p.lean * point.y + drift * H * t * t
      return point
    }
    const girth = plan.girth ?? 0.002
    const steps = plan.steps ?? 8
    if (flowering || shoot) curve(Array.from({ length: steps + 1 }, (_, j) => stem(j / steps)), girth, girth * (plan.fine ?? 0.5), stemColour, { steps, sides: plan.sides ?? 6 })
    const direction = (t) => stem(min(1, t + 0.02)).sub(stem(max(0, t - 0.02))).normalize()
    for (const [k, l] of (plan.leaves ?? []).entries()) {
      const w = l.whorl ?? 1
      for (let j = 0; j < l.n; j++) {
        const t = l.at ?? l.from + (l.to - l.from) * (j / max(1, l.n - 1)) * (l.jitter ? 1 - l.jitter * rng() : 1)
        const size = 1 - (l.taper ?? 0.45) * ((t - (l.from ?? t)) / max(0.01, 1 - (l.from ?? 0)))
        for (let m = 0; m < w; m++)
          leaf(stem(t * climb), a + (l.ranked ? (j % 2 ? 1 : -1) * l.ranked : k + j * (w === 2 ? PI / 2 : turn)) + (l.twist ?? 0) * j + (m * 2 * PI) / w + 0.2 * rng(), l.leaf, size)
      }
    }
    const tops = plan.head && flowering && (plan.sterile ? i % plan.sterile !== plan.sterile - 1 : true)
    if (!tops) continue
    const arms = plan.branches
    if (arms && tops) for (let j = 0; j < arms.n; j++) {
      const t = arms.from + (arms.to - arms.from) * (j / max(1, arms.n - 1)),
        node = stem(t),
        angle = a + j * (arms.pair ? PI : turn) + (arms.pair ? Math.floor(j / 2) * PI / 2 : 0) + 0.3 * rng()
      const l = arms.len * (1 - (arms.taper ?? 0.4) * (j / arms.n)) * vary(0.35)
      const e = arms.rise ?? 0.95
      const tip = offset(offset(node, ray(angle), l * cos(e)), up, l * sin(e))
      const mid = offset(offset(node, ray(angle), l * cos(e) * 0.62), up, l * sin(e) * 0.42)
      const pts = [node, mid, tip]
      curve(pts, girth * 0.62, girth * 0.4, stemColour, { sides: 5, steps: 5 })
      const arm = (u) => (u < 0.5 ? node.clone().lerp(mid, u * 2) : mid.clone().lerp(tip, u * 2 - 1))
      for (let k = 0; k < (arms.leaves ?? 0); k++) leaf(arm(0.2 + (0.6 * k) / arms.leaves), angle + 1.6 + k * PI, plan.leaves.at(-1).leaf, 0.5)
      if (arms.leaves) leaf(node, angle, plan.leaves.at(-1).leaf, 0.62)
      head(arm, offset(ray(angle).multiplyScalar(cos(e) * 0.6), up, sin(e)).normalize(), angle, arms.size ?? 0.85, plan.armHead ?? plan.head)
    }
    head(stem, direction(1), a, 1, plan.head)
  }
  return { count, bloomFocus: focus ?? [0, p.height * 0.8, 0, p.height * 0.2, 0, 0.4, 0.92] }
}
