import { CatmullRomCurve3, MathUtils, Vector3 as V } from 'three'
import { branchHierarchy } from './branch-sketch.js'

const up = new V(0, 1, 0)
const front = new V(0, 0, 1)

// Sample by distance, so a pause or an especially dense part of the pencil
// stroke cannot pinch a limb or concentrate all the laterals in one bend.
export function strokeCurve(base, stroke, height, trunk = false) {
  const path = [base, ...stroke.points.map((xyz) => new V(...xyz).multiplyScalar(height).add(base))]
  const curve = new CatmullRomCurve3(path)
  const length = curve.getLength()
  const steps = trunk
    ? 36
    : MathUtils.clamp(Math.round((length / height) * 44 + path.length * 0.6), 8, 44)
  const points = curve.getSpacedPoints(steps)
  points[0] = base
  for (let i = 1; i <= steps; i++) points[i].y = Math.max(0.0001 * height, points[i].y)
  return { points, length }
}

export function growSketch(p, layout, links, axes, { limb, at, leaves, stream }) {
  const { trunk, branches } = p.branchSketch
  const h = layout.height
  const graph = branchHierarchy(links, layout)
  // Use the same branch, blade and collar writers as the species generator.
  // Each stroke has its own random streams. Editing a brush must never reseed
  // the trunk, subsequent strokes, or the leaves on their siblings.
  function sprout(line, radius, length, brush, random, tree = false) {
    const count = brush.shoots
    const fac = brush.foliage
    if (!count) {
      if (fac) leaves(line, fac, tree ? 0.79 : 0)
      return
    }
    const phase = random() * Math.PI * 2
    const point = (t) => at(line, MathUtils.clamp(t, 0, 1))
    for (let i = 0; i < count; i++) {
      const u = (i + 0.5 + (random() - 0.5) * 0.48) / count
      const t = (tree ? 0.31 : 0.19) + u * (tree ? 0.65 : 0.79)
      const base = point(t)
      const forward = point(t + 0.03)
        .sub(point(t - 0.03))
        .normalize()
      const normal = forward
        .clone()
        .cross(Math.abs(forward.y) > 0.93 ? front : up)
        .normalize()
        .applyAxisAngle(forward, phase + i * 2.39996 + (random() - 0.5) * 0.55)
      const reach =
        brush.reach * length * (tree ? 0.45 : 0.33) * (0.8 + random() * 0.37) * Math.sqrt(1 - 0.78 * u)
      const direction = normal
        .multiplyScalar(tree ? 1 : 0.86)
        .addScaledVector(forward, (tree ? 0.27 : 0.64) + 0.4 * u)
        .addScaledVector(up, 0.32 + random() * 0.19 - p.droop * 0.64)
        .normalize()
        .multiplyScalar(reach)
      direction.y = Math.max(-0.88 * base.y, direction.y)
      const size = radius * (tree ? 0.39 : 0.32) * (1 - 0.74 * u)
      const lateral = limb(base, direction, size, tree ? 9 : 6, tree ? 8 : 5, tree ? 1 : 2, 0.12, 0.1)
      const twigCount = tree ? 9 : MathUtils.clamp(Math.round((reach / h) * 37), 1, 5)
      for (let k = 0; k < twigCount; k++) {
        const q = 0.21 + (0.79 * (k + 0.81)) / twigCount
        const socket = at(lateral, q)
        const axis = direction.clone().normalize()
        const step = axis
          .clone()
          .cross(Math.abs(axis.y) > 0.88 ? front : up)
          .normalize()
          .applyAxisAngle(axis, phase + 2.4 * k + i)
          .addScaledVector(axis, 0.74 + random() * 0.59)
          .addScaledVector(up, 0.36 - p.droop)
          .normalize()
          .multiplyScalar(reach * (0.29 + random() * 0.31))
        step.y = Math.max(-0.85 * socket.y, step.y)
        const twig = limb(socket, step, size * 0.31 * (1 - 0.5 * q), 5, 5, tree ? 2 : 3, 0.08, 0.12)
        // Spread sprays over smaller, alternating side forks. Long boughs
        // carry a volume of foliage. A short stroke stays a fine twig.
        const forks = tree ? 7 : MathUtils.clamp(Math.floor((reach / h) * 29), 0, 4)
        const dir = step.clone().normalize()
        const cross = dir
          .clone()
          .cross(Math.abs(dir.y) > 0.9 ? front : up)
          .normalize()
        for (let j = 0; j < forks; j++) {
          const site = at(twig, 0.19 + (0.79 * (j + 0.74)) / forks)
          const offset = cross
            .clone()
            .applyAxisAngle(dir, phase + j * 2.4 + k)
            .addScaledVector(dir, 0.4 + random() * 0.91)
            .addScaledVector(up, 0.45 - p.droop * 0.89)
            .normalize()
            .multiplyScalar(Math.min(h * 0.08, step.length() * 0.78) * (0.61 + random() * 0.48))
          offset.y = Math.max(-0.86 * site.y, offset.y)
          const shoot = limb(site, offset, size * 0.089, 3, 3, 3, 0.09, 0.05)
          if (fac) leaves(shoot, fac)
        }
        if (fac) leaves(twig, fac * 1.1)
      }
      if (fac) leaves(lateral, fac * 0.91, 0.24)
    }
    if (fac) leaves(line, fac, tree ? 0.87 : 0.68)
  }
  if (trunk) {
    const { line, radius } = axes[0]
    sprout(line, radius, new CatmullRomCurve3(line).getLength(), trunk, stream(0, trunk.variation), true)
    graph.extend(links.length / 3)
  }
  for (const branch of branches) {
    const random = stream(branch.id, branch.variation)
    const host = axes[graph.resolve(branch)]
    const base = at(host.line, branch.t)
    const { points, length } = strokeCurve(base, branch, h)
    const support = host.radius * (1 - 0.92 * branch.t)
    const radius = branch.width * Math.max(h * 0.00065, Math.min(support * 0.59, length * 0.032))
    const sides = MathUtils.clamp(Math.round(7 + (radius / h) * 640), 7, 22)
    layout.stems[links.length / 3] = branch.id
    const line = limb(
      base,
      points.at(-1).clone().sub(base),
      radius,
      points.length - 1,
      sides,
      1,
      0,
      branch.taper,
      false,
      null,
      points,
    )
    sprout(line, radius, length, branch, random)
    graph.extend(links.length / 3)
  }
}
