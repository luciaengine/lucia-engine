import { nativeLeaf } from './native-leaves.js'
const maxSeam = (angle) => Math.max(0, Math.cos(angle)) ** 64
import { Vector3, Color } from 'three'
const { PI, cos, sin, pow, abs } = Math
const up = new Vector3(0, 1, 0)
const shifted = (p, d, x) => p.clone().addScaledVector(d, x)
const tint = (colour, t) => colour.clone().multiplyScalar(t)
// Local units are fractions of the specimen height. Orient the flower's
// frame around its own axis so lateral florets open away from the stalk.
export function frame(axis) {
  const u = new Vector3().crossVectors(axis, abs(axis.x) < 0.9 ? new Vector3(1, 0, 0) : up).normalize()
  const v = new Vector3().crossVectors(axis, u)
  return (a) => u.clone().multiplyScalar(cos(a)).addScaledVector(v, sin(a))
}

export function surfaces(batch, p, grids) {
  function vertex(pos, panel, u, v, c) {
    if (!panel && nativeLeaf(p)?.herb) v *= 0.025
    batch.vertex(
      pos.multiplyScalar(p.height),
      up,
      0.5 + 0.25 * ((panel % 2) + 0.055 + 0.89 * u),
      0.5 + 0.25 * ((panel >> 1) + 0.055 + 0.89 * v),
      c,
    )
  }
  function stitch(i, w) {
    batch.quad(i - w - 2, i - w - 1, i, i - 1)
  }
  function tube(from, to, radius, tip, colour, sides = 6) {
    grids?.push(1, sides, 8192)
    const normal = to.clone().sub(from).normalize(),
      dir = frame(normal)
    for (let j = 0; j <= 1; j++)
      for (let i = 0; i <= sides; i++) {
        const pos = shifted(j ? to : from, dir((i * 2 * PI) / sides), j ? tip : radius)
        // Stay clear of the cross veins and keep one tone, so a stem built from
        // many short tubes does not turn into bamboo.
        vertex(pos, 0, i / sides, 0.03 * j, colour.clone())
        if (j && i) stitch(batch.count - 1, sides)
      }
  }
  function bead(center, axis, width, height, colour, sides = 7, rows = 4, fruit) {
    grids?.push(rows, sides, 8192)
    const dir = frame(axis)
    for (let j = 0; j <= rows; j++) {
      const a = PI * ((j + 0.016) / (rows + 0.032) - 0.5)
      const apple = fruit === 'apple'
      const z = sin(a)
      const base = shifted(center, axis, z * height * (apple ? 1 - 0.19 * z ** 10 : 1))
      for (let i = 0; i <= sides; i++) {
        const theta = (2 * PI * i) / sides
        let lobe = apple ? 1 - 0.089 * z + 0.026 * cos(5 * theta) * z * z : 1
        if (fruit === 'gooseberry') lobe = 1 + 0.049 * cos(6 * theta) * (1 - z * z)
        if (fruit === 'ribbed') lobe = 1 + 0.14 * cos(8 * theta) - 0.11 * z * z
        if (fruit === 'cone') lobe = 1 - 0.29 * z + 0.061 * cos(theta * 6 + 14 * a)
        if (fruit === 'persimmon') lobe = 1 + 0.042 * cos(4 * theta) - 0.09 * z
        if (fruit === 'pear') lobe = 1 + 0.36 * z - 0.109 * cos(z * 4)
        if (fruit === 'pear' || fruit === 'avocado') lobe *= 1 + 0.19 * z
        if (fruit === 'lemon') lobe = 1 - 0.115 * z * z + 0.032 * cos(9 * theta)
        if (fruit === 'peach' || fruit === 'apricot') lobe = 1 - 0.126 * maxSeam(theta)
        const scale = fruit === 'scaled' && (i % sides) % 2 === j % 2
        if (fruit === 'scaled') lobe = (1 - 0.1 * z) * (scale ? 1.07 : 0.93)
        if (fruit === 'almond') lobe = 0.87 + 0.1 * cos(2 * theta) - 0.16 * z * z
        const shade = tint(colour, 0.74 + (0.4 * j) / rows)
        if (apple)
          shade.lerp(
            new Color('#f3ae46'),
            0.16 * (1 - z) * (0.5 + 0.5 * cos(theta * 3 + sin(theta * 17))),
          )
        // A red cheek fades into the yellow side, with a dark line in the suture.
        if (fruit === 'peach') {
          shade.lerp(new Color('#f0b443'), 0.72 * (0.5 - 0.5 * cos(theta + 0.9)))
          shade.lerp(new Color('#a92820'), 0.62 * Math.max(0, cos(theta + 0.9 + 0.5 * z)) + 0.35 * maxSeam(theta))
        }
        if (fruit === 'scaled') shade.lerp(new Color('#4a3a20'), scale ? 0 : 0.62)
        vertex(shifted(base, dir(theta), width * cos(a) * lobe), 3, i / sides, j / rows, shade)
        const k = batch.count - 1
        if (i && j && scale) batch.quad(k - 1, k - sides - 2, k - sides - 1, k)
        else if (i && j) stitch(k, sides)
      }
    }
  }
  // Loft a folded ribbon along a curved midrib. The arch and endpoint
  // elevations are independent so e.g. iris falls can turn back down.
  function blade(
    base,
    axis,
    dir,
    length,
    width,
    rise,
    arch,
    colour,
    {
      panel = 0,
      notch = 0,
      teeth = 0,
      serration = 0,
      shape = 0.72,
      fold = 0.18,
      flare = 0,
      ripple = 0,
      rows = 8,
      cols = 4,
      phase = 0,
      torsion = 0,
      tipColour = null,
      margin = null,
    } = {},
  ) {
    grids?.push(rows, cols, 0)
    const across = dir.clone().cross(axis).normalize()
    for (let j = 0; j <= rows; j++) {
      const t = j / rows
      const edge = serration ? 1 - serration * (j % 2) : teeth ? 1 - 0.16 * (1 - ((teeth * t) % 1)) : 1
      const half =
        width * (0.022 + pow(Math.max(0, sin(PI * t)), shape) * (1 + flare * (t - 0.5))) * edge
      const mid = shifted(base, dir, length * t).addScaledVector(axis, rise * t + arch * 4 * t * (1 - t))
      for (let i = 0; i <= cols; i++) {
        let x = (i / cols) * 2 - 1
        // Move the inner columns out, so that a pale margin stays a narrow rim.
        if (margin && abs(x) === 0.5) x *= 1.36
        const lift =
          fold * x * x + ripple * (sin(12 * t + phase + 6 * x) + 0.41 * sin(27 * t + 13 * x)) * t
        const twist = torsion * t * t
        const pos = shifted(mid, across, x * half * cos(twist)).addScaledVector(
          axis,
          half * (lift + x * sin(twist)),
        )
        if (panel === 1 && p.species === 'Chinese Pink' && i % 2)
          pos.addScaledVector(dir, -length * 0.112 * t ** 6)
        if (notch) pos.addScaledVector(dir, -length * notch * t ** 6 * (1 - x * x))
        const light =
          (0.65 + 0.48 * Math.sqrt(t)) * (1 - 0.11 * abs(x) + 0.045 * sin(x * 12 + phase + t * 6))
        const shade = tint(colour, light)
        if (margin && abs(x) > 0.9) shade.lerp(margin, 0.92)
        if (tipColour) shade.lerp(tipColour, Math.min(1, t ** 1.4 * 1.3))
        if (panel === 1 && p.species === 'Chinese Pink' && t > 0.19 && t < 0.39 + 0.038 * cos(x * 12))
          shade.multiplyScalar(0.32)
        if (panel === 1 && p.species === 'Silk Floss Tree') {
          shade.lerp(new Color('#ffeab0'), Math.max(0, 1 - 1.76 * t))
          if (t < 0.45 && sin(57 * x + cos(19 * t)) > 0.75 && cos(48 * t + phase) > 0.35)
            shade.multiplyScalar(0.29)
        }
        if (panel === 1 && notch && t > 0.86 && abs(x) < 0.45) shade.multiplyScalar(0.46)
        if (panel === 1 && p.species === 'Blanketflower' && t < 0.68 + 0.045 * sin(6 * x))
          shade.setRGB(light * 0.63, light * 0.026, light * 0.008)
        if (panel === 1 && p.species === 'Flannel Flower' && t > 0.864)
          shade.multiply(new Color('#afbc77'))
        if (panel === 1 && p.species === 'Tidy Tips' && t > 0.71 + 0.043 * cos(5 * x))
          shade.setRGB(light, light, light * 0.94)
        if (panel === 1 && p.species === 'Royal Bluebell')
          shade.lerp(new Color('#d3d6ff'), 0.83 * (1 - t) ** 3)
        vertex(pos, panel, i / cols, t, shade)
        if (j && i) stitch(batch.count - 1, cols)
      }
    }
  }
  // A flat ribbon through the given points, for spikelets, awns and silky hairs.
  function strip(points, widths, across, colour) {
    grids?.push(points.length - 1, 1, 0)
    points.forEach((point, j) => {
      const t = j / (points.length - 1)
      for (let i = 0; i <= 1; i++) {
        vertex(shifted(point, across, (2 * i - 1) * widths[j]), 3, i, t, tint(colour, 0.94 + 0.12 * t))
        if (j && i) stitch(batch.count - 1, 1)
      }
    })
  }
  // One continuous pinnatifid sheet. Lobes sweep towards the tip on both
  // sides of a narrow, folded midrib; the deep cuts never sever the blade.
  function compassLeaf(base, dir, length, width, inclination, colour) {
    const across = dir.clone().cross(up).normalize()
    const spine = dir.clone().multiplyScalar(Math.sin(inclination)).addScaledVector(up, Math.cos(inclination))
    const normal = across.clone().cross(spine).normalize()
    const profile = [.04, .07, .12, .58, .69, .15, .88, .97, .17, 1, .94, .15, .86, .76, .13, .61, .49, .12, .32, .24, .01]
    for (let j = 0; j < profile.length; j++) {
      const t = j / (profile.length - 1)
      for (let i = 0; i <= 4; i++) {
        const x = i / 2 - 1, y = width * profile[j] * x
        const pos = shifted(base, spine, length * t + .31 * abs(y))
          .addScaledVector(across, y)
          .addScaledVector(normal, .17 * abs(y) + .04 * length * sin(PI * t))
        vertex(pos, 0, i / 4, t, tint(colour, i === 2 ? 1.19 : .88 + .18 * t))
        if (i && j) stitch(batch.count - 1, 4)
      }
    }
  }
  // A single sheet radiating from the petiole, with the notch along the back.
  function fanLeaf(origin, forward, colour, blood) {
    const side = forward.clone().cross(up)
    const steps = blood ? 112 : 64
    for (let j = 0; j <= 8; j++) {
      const t = j / 8
      for (let i = 0; i <= steps; i++) {
        const u = 2 * i / steps - 1
        const a = u * (blood ? 2.48 : 2.94)
        const lobe = cos(7 * PI * u)
        const r = t * (blood
          ? .091 * (1 - .32 * u * u) * (.98 - .37 * pow(.5 - .5 * lobe, 3) + .043 * cos(35 * PI * u))
          : (.051 + .019 * cos(a)) * (1 - .92 * pow(abs(u), 12)))
        const pos = shifted(origin, side, r * sin(a) * (blood ? .84 : 1.04))
        pos.addScaledVector(forward, r * (blood ? .26 * cos(a) + .72 * sin(a) ** 2 : cos(a)))
        pos.y += r * (blood ? .29 + .68 * cos(a) + .035 * lobe : .38 - .72 * t + .06 * cos(6 * a))
        // The geometry defines the lobes. Sample the solid centre, not the cutout edge.
        const uvRadius = blood ? .085 : .4
        vertex(pos, 0, .5 + uvRadius * t * sin(a), .5 + uvRadius * t * cos(a),
          tint(colour, blood ? .8 + .11 * lobe : .98 + .08 * cos(6 * a)))
        if (i && j) stitch(batch.count - 1, steps)
      }
    }
  }
  return { tube, bead, blade, strip, compassLeaf, fanLeaf }
}
