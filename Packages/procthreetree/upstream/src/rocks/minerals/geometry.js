import { BufferAttribute, BufferGeometry, Quaternion, Vector3 } from 'three'
import { inset, project, stoneField } from '../field.js'
import { chart } from '../formations.js'
import { mineralLooks, mineralPresets } from './catalog.js'
import { crystal } from './crystal.js'
import {
  golden, page, hostField, moundField, nuggetField, outline, disc,
  random, clamp, sin, cos, sqrt, PI, max, min, abs,
} from './surface.js'

const UP = new Vector3(0, 1, 0)
const inTile = (tile, x, y, out, i) => {
  out[i] = ((tile % 3) + 0.5 + x * (0.5 - inset)) / 3
  out[i + 1] = (Math.floor(tile / 3) + 0.5 + y * (0.5 - inset)) / 2
}

// Collect square patches. Every patch keeps its grid size, so the shared LOD
// code can reduce it. Level 2 always stays, higher levels thin out with distance.
class Mesh {
  pos = []
  normal = []
  uv = []
  color = []
  index = []
  grids = []
  grid(n, place, level = 2) {
    const start = this.pos.length / 3
    const p = new Vector3()
    for (let row = 0; row <= n; row++)
      for (let col = 0; col <= n; col++) {
        const at = place((2 * col) / n - 1, (2 * row) / n - 1, p)
        this.pos.push(p.x, p.y, p.z)
        inTile(at.tile, at.x, at.y, this.uv, this.uv.length)
        this.color.push(at.shade, at.shade, at.shade)
        this.normal.push(0, 0, 0)
        if (row && col) {
          const id = start + row * (n + 1) + col,
            a = id - n - 2
          this.index.push(a, a + 1, id, a, id, id - 1)
        }
      }
    this.grids.push(n, n, level)
    return start
  }
  // Smooth normals for the patches from `start`, joined where they touch.
  smooth(start, first, weld = true) {
    const { pos, normal, index } = this
    for (let i = first; i < index.length; i += 3) {
      const [a, b, c] = [index[i] * 3, index[i + 1] * 3, index[i + 2] * 3]
      const ux = pos[b] - pos[a], uy = pos[b + 1] - pos[a + 1], uz = pos[b + 2] - pos[a + 2]
      const vx = pos[c] - pos[a], vy = pos[c + 1] - pos[a + 1], vz = pos[c + 2] - pos[a + 2]
      const x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx
      for (const k of [a, b, c]) {
        normal[k] += x
        normal[k + 1] += y
        normal[k + 2] += z
      }
    }
    const shared = new Map()
    if (weld)
      for (let i = start * 3; i < pos.length; i += 3) {
        const key = Math.round(pos[i] * 1e5) + ',' + Math.round(pos[i + 1] * 1e5) + ',' + Math.round(pos[i + 2] * 1e5)
        const sum = shared.get(key)
        if (sum) {
          sum[0] += normal[i]
          sum[1] += normal[i + 1]
          sum[2] += normal[i + 2]
          sum[3].push(i)
        } else shared.set(key, [normal[i], normal[i + 1], normal[i + 2], [i]])
      }
    for (const [x, y, z, ids] of shared.values())
      for (const i of ids) {
        normal[i] = x
        normal[i + 1] = y
        normal[i + 2] = z
      }
    for (let i = start * 3; i < pos.length; i += 3) {
      const k = 1 / (Math.hypot(normal[i], normal[i + 1], normal[i + 2]) || 1)
      if (k === 1 && !normal[i] && !normal[i + 1] && !normal[i + 2]) normal[i + 1] = 1
      normal[i] *= k
      normal[i + 1] *= k
      normal[i + 2] *= k
    }
  }
  // Six joined charts around one closed body.
  body(n, place, level) {
    const start = this.pos.length / 3,
      first = this.index.length
    const d = new Vector3()
    for (let face = 0; face < 6; face++)
      this.grid(n, (u, v, p) => place(project(face, u, v, d), p, face, u, v), level)
    this.smooth(start, first)
  }
  // Flat facets with hard edges. A face with more corners becomes a fan of quads.
  facets(faces, at, turn, size, look) {
    const { rng, tone, level, seat = 0.24, tile } = look
    const p = new Vector3(), n = new Vector3()
    let low = Infinity, high = -Infinity
    for (const f of faces)
      for (const [, y] of f.points) {
        low = min(low, y)
        high = max(high, y)
      }
    for (const face of faces) {
      if (face.tag === 'base') continue
      n.set(...face.normal).applyQuaternion(turn)
      const { points, tag, u, v } = face
      const side = tag === 'side',
        flat = tag === 'cube'
      // Slide each face over the painted page, so no two show the same marks.
      let uLow = Infinity, uHigh = -Infinity, vLow = Infinity, vHigh = -Infinity
      const local = points.map(([x, y, z]) => {
        const a = x * u[0] + y * u[1] + z * u[2],
          b = x * v[0] + y * v[1] + z * v[2]
        uLow = min(uLow, a); uHigh = max(uHigh, a); vLow = min(vLow, b); vHigh = max(vHigh, b)
        return [a, b, y]
      })
      const span = side ? min(0.92, (uHigh - uLow) * 0.3) : min(0.95, (uHigh - uLow) * 0.42),
        rise = min(0.95, (vHigh - vLow) * 0.42)
      const slideU = (rng() * 2 - 1) * (1 - span),
        slideV = (rng() * 2 - 1) * (1 - rise)
      const mirror = rng() < 0.5 ? -1 : 1
      const page0 = tile ?? (side || flat ? page.side : page.tip)
      const facet = tone * (0.93 + 0.07 * rng())
      const put = (k) => {
        const [x, y, z] = points[k], [a, b] = local[k]
        p.set(x, y, z).applyQuaternion(turn).multiplyScalar(size).add(at)
        this.pos.push(p.x, p.y, p.z)
        this.normal.push(n.x, n.y, n.z)
        const du = slideU + mirror * span * ((2 * (a - uLow)) / (uHigh - uLow || 1) - 1)
        const dv = side ? (2 * (y - low)) / (high - low || 1) - 1 : slideV + rise * ((2 * (b - vLow)) / (vHigh - vLow || 1) - 1)
        inTile(page0, du, dv, this.uv, this.uv.length)
        // Crystals darken toward the crowded foot of a cluster.
        const rooted = look.rooted ? 1 - 0.42 * clamp(1 - (y - low) / (high - low || 1) / seat) : 1
        this.color.push(facet * rooted, facet * rooted, facet * rooted)
      }
      const mid = (i, j) => {
        // Split one edge of a leftover triangle, so that no quad is degenerate.
        const s = this
        for (const [list, width] of [[s.pos, 3], [s.normal, 3], [s.color, 3], [s.uv, 2]])
          for (let c = 0; c < width; c++) list.push((list[i * width + c] + list[j * width + c]) / 2)
      }
      const corners = points.length
      for (let i = 1; i < corners - 1; i += 2) {
        const base = this.pos.length / 3
        // Row by row: first, second, fourth, third.
        put(0)
        put(i)
        if (i + 2 < corners) {
          put(i + 2)
          put(i + 1)
        } else {
          mid(base, base)
          put(i + 1)
          const m = base + 2
          for (const [list, width] of [[this.pos, 3], [this.normal, 3], [this.color, 3], [this.uv, 2]])
            for (let c = 0; c < width; c++)
              list[m * width + c] = (list[base * width + c] + list[(base + 3) * width + c]) / 2
        }
        this.index.push(base, base + 1, base + 3, base, base + 3, base + 2)
        this.grids.push(1, 1, level)
      }
    }
  }
  geometry() {
    const g = new BufferGeometry()
    g.setAttribute('position', new BufferAttribute(new Float32Array(this.pos), 3))
    g.setAttribute('normal', new BufferAttribute(new Float32Array(this.normal), 3))
    g.setAttribute('color', new BufferAttribute(new Float32Array(this.color), 3))
    g.setAttribute('uv', new BufferAttribute(new Float32Array(this.uv), 2))
    const Index = this.pos.length / 3 < 65535 ? Uint16Array : Uint32Array
    g.setIndex(new BufferAttribute(new Index(this.index), 1))
    g.lodGrids = Uint16Array.from(this.grids)
    return g
  }
}

const aim = (axis, spin, out = new Quaternion()) =>
  out.setFromUnitVectors(UP, axis).multiply(new Quaternion().setFromAxisAngle(UP, spin))
const direction = (rng, out = new Vector3()) => {
  const y = 2 * rng() - 1, a = rng() * 2 * PI, r = sqrt(1 - y * y)
  return out.set(cos(a) * r, y, sin(a) * r)
}
// Even points over the top of a sphere, down to `reach` (0 pole, 1 equator, 2 all).
const dome = (i, n, reach, rng, out = new Vector3()) => {
  const y = 1 - reach * ((i + 0.5) / n), a = i * golden + 0.5 * rng(), r = sqrt(max(0, 1 - y * y))
  return out.set(cos(a) * r, y, sin(a) * r)
}
// Later crystals carry a rank, so the smallest vanish first at a distance.
const rank = (i, n) => 16 + Math.round((100 * i) / max(1, n))

export function mineralGeometry(p) {
  const look = mineralLooks[p.species]
  const mesh = new Mesh(),
    rng = random(p.seed)
  const fine = p.detail === 'closeup' ? 2 : 1
  const count = max(1, Math.round(look.n * (look.n > 6 ? p.crystalCount : 1)))
  const grown = (t) => (look.s[0] + (look.s[1] - look.s[0]) * t) * p.crystalSize
  const long = () => look.l[0] + (look.l[1] - look.l[0]) * rng()
  const chipped = p.variant === 'fractured' ? 0.45 : p.variant === 'worn' ? 0.16 : 0.03
  const at = new Vector3(), axis = new Vector3(), v = new Vector3()
  function grow(place, up, size, i, { length = long(), spin = rng() * 2 * PI, turn, form = look.form, rooted = true, tile, centred } = {}) {
    const slender = ['needle', 'needle4', 'blade', 'epidote', 'stibnite'].includes(form)
    const faces = crystal(form, rng, length, !['needle', 'cube', 'rhomb'].includes(form) && rng() < chipped * (slender ? 0.6 : 1))
    if (centred) {
      // Hold the crystal by its middle instead of its foot.
      const ys = faces.flatMap((f) => f.points.map((q) => q[1]))
      place = place.clone().addScaledVector(v.set(0, 1, 0).applyQuaternion(turn), (-size * (max(...ys) + min(...ys))) / 2)
    }
    mesh.facets(faces, place, turn ?? aim(up, spin), size, {
      rng, rooted, tile, tone: 0.84 + 0.16 * rng(), level: i < 0 ? 2 : rank(i, count),
    })
  }
  // The host is painted on three mirrored pages, which keeps its corners joined.
  function host(squash = 0.5, scale = 1, offset = 0) {
    const field = hostField(p, squash)
    mesh.body(18 * fine, (d, out, face, x, y) => {
      field.at(d, out)
      out.multiplyScalar(scale).y += offset
      return { tile: page.host + (face >> 1), x: abs(x) * 2 - 1, y: abs(y) * 2 - 1, shade: 0.72 + 0.28 * clamp(0.6 + d.y) }
    })
    return (d, out) => {
      field.at(d, out)
      out.multiplyScalar(scale).y += offset
      return out
    }
  }
  const outward = (point, squash) => v.set(point.x, point.y / squash ** 2, point.z).normalize()

  const layouts = {
    // Crystals rise from a common base, tallest near the middle.
    cluster() {
      const surface = host(0.42, 0.92)
      for (let i = 0; i < count; i++) {
        const t = sqrt(i / count)
        const d = dome(i, count, 0.92, rng)
        surface(d, at)
        const reach = look.tight ? 0.55 : 1
        at.x *= reach
        at.z *= reach
        axis.copy(outward(at, 0.42)).lerp(UP, 0.42 - 0.2 * t).add(direction(rng).multiplyScalar(0.22)).normalize()
        const size = grown((1 - t) ** 1.3 * (0.55 + 0.45 * rng()))
        at.addScaledVector(axis, -size * (look.sunk ?? 0.6))
        grow(at, axis, size, i)
      }
    },
    // An even crust of short crystals over the whole upper surface.
    druse() {
      const surface = host(0.55)
      for (let i = 0; i < count; i++) {
        const d = dome(i, count, 1.16, rng)
        surface(d, at)
        axis.copy(outward(at, 0.55)).add(direction(rng).multiplyScalar(look.tumble ? 0.9 : 0.3)).normalize()
        const size = grown(rng() ** 1.7)
        at.addScaledVector(axis, -size * (look.sunk ?? 0.5))
        grow(at, axis, size, (i * 7919) % count)
      }
    },
    // One or a few fine crystals standing on rock, with small ones around them.
    perch() {
      const surface = host(0.5)
      const squat = look.l[1] < 1.2
      for (let i = 0; i < count; i++) {
        const major = i < look.main
        const a = major ? i * 2.2 + rng() * 0.7 + 0.5 : rng() * 2 * PI
        const r = major ? (look.main > 1 ? 0.36 : 0.05) + 0.06 * i : 0.3 + 0.6 * sqrt(rng())
        const d = v.set(cos(a) * r, sqrt(max(0.05, 1 - r * r)), sin(a) * r).normalize().clone()
        surface(d, at)
        axis.copy(outward(at, 0.5)).lerp(UP, major ? 0.55 : 0.1).add(direction(rng).multiplyScalar(major ? 0.16 : 0.42)).normalize()
        const size = major ? grown(1 - 0.24 * i) : grown(0.45 * rng() ** 1.6)
        const sunk = look.sunk ?? (squat ? 0.25 : 0.35)
        at.addScaledVector(axis, size * (look.flat || ['octahedron', 'rhomb'].includes(look.form) ? 0.62 - sunk : -sunk))
        const turn = look.flat || ['octahedron', 'rhomb'].includes(look.form)
          ? new Quaternion().setFromAxisAngle(direction(rng), look.flat ? 1.1 + 0.5 * rng() : PI * rng())
          : undefined
        grow(at, axis, size, major ? -1 : i, { turn, rooted: !turn })
        if (look.books && major) books(at, turn, size)
      }
      if (look.mica)
        for (let i = 0; i < 26; i++) {
          surface(dome(i, 26, 0.9, rng), at)
          grow(at, axis.copy(direction(rng)), 0.07 + 0.09 * rng(), i, { form: 'hexplate', length: 0.18, tile: page.second, rooted: false })
        }
    },
    // Well-formed crystals half buried in their mother rock.
    studs() {
      const surface = host(0.62)
      for (let i = 0; i < count; i++) {
        surface(dome(i, count, 1.3, rng), at)
        const size = grown(i % 5 ? rng() ** 1.4 * 0.7 : 0.7 + 0.3 * rng())
        at.addScaledVector(outward(at, 0.62), size * (0.55 - (look.sunk ?? 0.4)))
        grow(at, axis, size, i, { turn: new Quaternion().setFromAxisAngle(direction(rng), PI * rng()), rooted: false })
      }
    },
    solo() {
      for (let i = 0; i < count; i++) {
        const size = grown(1 - i / max(1, count)), length = long()
        if (look.form === 'rhomb') {
          // A cleaved block lies flat on one of its own faces.
          const down = new Quaternion().setFromUnitVectors(new Vector3(...crystal('rhomb', random(1), 1)[0].normal), UP)
          at.set([0, 1.15, -0.8][i], 0.8 * size, [0, 0.55, 0.85][i])
          grow(at, axis, size, -1, { turn: down.premultiply(new Quaternion().setFromAxisAngle(UP, i * 1.9 + 0.4)), rooted: false })
          continue
        }
        const lying = look.l[1] > 1.2
        axis.set(1, lying ? 0.12 * i : 0, 0.55 - 0.8 * i).normalize()
        if (look.form === 'quartz') axis.set(0.5 - 0.8 * i, 1, 0.1 + 0.3 * i).normalize()
        at.set(0.72 * i * size * (i % 2 ? 1 : -1), 0, 0.5 * i)
        grow(at, axis, size, -1, { length, rooted: false })
      }
      if (look.form === 'quartz') host(0.34, 0.6, -0.1)
    },
    // Intergrown crystals without a visible host.
    mass() {
      const inner = grown(0.4)
      mesh.body(8, (d, out, face, x, y) => {
        out.copy(d).multiply(v.set(0.8, 0.5, 0.68))
        return { tile: page.side, x: x * 0.9, y: y * 0.9, shade: 0.42 }
      })
      const common = new Quaternion().setFromAxisAngle(direction(rng), 0.5)
      for (let i = 0; i < count; i++) {
        dome(i, count, 1.72, rng, at).multiply(v.set(0.86, 0.6, 0.74))
        at.multiplyScalar(0.9 + 0.22 * rng())
        const size = grown(rng() ** 1.5)
        const turn = new Quaternion().setFromAxisAngle(direction(rng), PI * rng())
        if (look.align) turn.slerp(common, rng() < look.align ? 0.94 : 0)
        const slim = look.l[1] < 0.4
        if (slim) turn.setFromUnitVectors(new Vector3(0, 0, 1), axis.copy(at).normalize().add(direction(rng).multiplyScalar(0.7)).normalize())
        grow(at, axis, max(size, inner * 0.3), (i * 7919) % count, { turn, rooted: false })
        if (look.steps && size > grown(0.45)) hopperFace(at, turn, size)
      }
    },
    // Radiating needles or prisms from a common centre.
    ball() {
      if (look.half) host(0.5, 0.72, -0.2)
      const arms = look.half ? 0 : 1
      for (let i = 0; i < count; i++) {
        dome(i, count, look.half ? 1.04 : 1.98, rng, axis)
        axis.add(direction(rng).multiplyScalar(look.half ? 0.05 : 0.12)).normalize()
        const size = grown(rng())
        grow(at.set(0, 0, 0), axis, size, (i * 7919) % count, { rooted: false, length: long() * (arms ? 1 : 1 + 0.06 / size) })
      }
    },
    // Plates standing on edge like petals.
    rosette() {
      mesh.body(8, (d, out, face, x, y) => {
        out.copy(d).multiply(v.set(0.6, 0.38, 0.55))
        return { tile: look.host === 'clay' && !look.sand ? page.host + (face >> 1) : page.side, x: x * 0.9, y: y * 0.9, shade: 0.55 }
      })
      const face = new Vector3()
      for (let i = 0; i < count; i++) {
        dome(i, count, 1.5, rng, axis)
        const size = grown(rng() ** 1.2)
        at.copy(axis).multiply(v.set(0.66, 0.44, 0.6))
        // The plate contains the growth direction, turned by a random angle.
        face.copy(direction(rng)).cross(axis).normalize()
        const turn = new Quaternion().setFromUnitVectors(new Vector3(0, 0, 1), face)
        at.addScaledVector(axis, size * 0.34)
        grow(at, axis, size, (i * 7919) % count, { turn, rooted: false })
        if (look.books) books(at, turn, size)
      }
    },
    // Nearly parallel prisms, fanning a little.
    parallel() {
      host(0.4, 0.62)
      const lean = look.lean ?? 0.3
      for (let i = 0; i < count; i++) {
        const r = sqrt(i / count) * 0.52, a = i * golden
        at.set(cos(a) * r, -0.05, sin(a) * r)
        axis.set(cos(a) * r * lean * 1.7, 1, sin(a) * r * lean * 1.7).add(direction(rng).multiplyScalar(lean * 0.36)).normalize()
        grow(at, axis, grown((1 - i / count) ** 1.1 * (0.6 + 0.4 * rng())), i, { spin: look.stria ? rng() * 0.8 : 0 })
      }
    },
    // Loose crossing prisms.
    jackstraw() {
      const surface = host(0.5)
      for (let i = 0; i < count; i++) {
        surface(dome(i, count, 0.8, rng), at)
        at.multiplyScalar(0.8)
        axis.copy(direction(rng))
        axis.y = abs(axis.y) * 0.8 + 0.1
        axis.addScaledVector(at, 0.5).normalize()
        grow(at, axis, grown(rng() ** 1.4), i)
      }
    },
    // Fans of blades pinched at the waist.
    sheaves() {
      const surface = host(0.5)
      for (let i = 0; i < count; i++) {
        const size = 0.8 + 0.4 * rng()
        surface(dome(i, count, 0.6, rng), at)
        axis.copy(outward(at, 0.5)).lerp(UP, 0.3).add(direction(rng).multiplyScalar(0.3)).normalize()
        const across = direction(rng).cross(axis).normalize()
        for (let k = 0; k < 13; k++) {
          const fan = (k - 6) / 6
          const tilt = axis.clone().addScaledVector(across, fan * 0.62).normalize()
          const turn = new Quaternion().setFromUnitVectors(UP, tilt)
          const flat = new Vector3(1, 0, 0).applyQuaternion(turn)
          turn.premultiply(new Quaternion().setFromUnitVectors(flat, across.clone().projectOnPlane(tilt).normalize()))
          grow(at.clone().addScaledVector(across, fan * 0.05), tilt, grown(0.5 + 0.5 * rng()) * size, i, { turn, length: long() * (1 - 0.16 * fan * fan) })
        }
      }
    },
    // Separate rounded knobs crowded on a host.
    balls() {
      const surface = host(0.5)
      for (let i = 0; i < count; i++) {
        surface(dome(i, count, 1.02, rng), at)
        const r = grown((1 - i / count) * (0.4 + 0.6 * rng()))
        const phase = rng() * 9, tone = 0.88 + 0.12 * rng(), tile = i % 2
        const centre = at.clone().addScaledVector(outward(at, 0.5), r * 0.25)
        mesh.body(6 * fine, (d, out, face, x, y) => {
          const bump = 1 + 0.035 * sin(4 * d.x + phase) * sin(5 * d.z - phase) + 0.02 * sin(9 * d.y + phase)
          out.copy(d).multiplyScalar(r * bump).add(centre)
          return { tile, x: x * 0.5 + (((i * 0.37) % 1) - 0.5), y: y * 0.5 + (((i * 0.61) % 1) - 0.5), shade: tone * (0.62 + 0.38 * clamp(0.7 + d.y)) }
        }, 2)
      }
    },
    // Two staurolite prisms that grew through each other.
    twin() {
      host(0.34)
      const size = grown(1)
      const flat = new Quaternion().setFromAxisAngle(new Vector3(1, 0, 0), -0.75)
      at.set(0, 0.5, 0.1)
      for (const turn of [0, PI / 2])
        grow(at, axis, size, -1, { turn: flat.clone().multiply(new Quaternion().setFromAxisAngle(new Vector3(0, 0, 1), turn + 0.35)), rooted: false, centred: true })
    },
    // A wide head grown later over a slender stem.
    scepter() {
      layouts.cluster()
      axis.set(0.1, 1, 0.12).normalize()
      grow(at.set(0, 0, 0), axis, 0.15 * p.crystalSize, -1, { length: 8.4, spin: 0.2 })
      const head = 0.31 * p.crystalSize
      grow(at.set(0, 0, 0).addScaledVector(axis, 1.02 * p.crystalSize), axis, head, -1, { form: 'herkimer', length: 2.25, spin: 0.2, rooted: false, tile: page.tip })
    },
    // Tree-like native metal: a stem with side branches in one plane.
    dendrite() {
      host(0.36, 0.6)
      const branch = (from, dir, length, size, depth, plane) => {
        const steps = max(2, Math.round(length / (size * 0.95)))
        const point = from.clone(), way = dir.clone()
        for (let i = 0; i < steps; i++) {
          const thin = size * (1 - (0.5 * i) / steps) * (0.8 + 0.4 * rng())
          way.addScaledVector(direction(rng), look.fine ? 0.1 : 0.24).normalize()
          point.addScaledVector(way, size * (look.fine ? 0.8 : 0.95))
          grow(point, way, thin, min(count - 1, depth * 30 + i), { rooted: false, turn: new Quaternion().setFromAxisAngle(direction(rng), rng() * (look.fine ? 0.5 : PI)) })
          if (depth < (look.fine ? 1 : 2) && i && i % (look.fine ? 2 : 3) === 0)
            for (const s of look.fine ? [-1, 1] : [i % 2 ? 1 : -1]) {
              const side = way.clone().applyAxisAngle(plane, s * (look.fine ? 1.05 : 0.9 + 0.3 * rng()))
              branch(point, side, length * (0.42 - 0.2 * (i / steps)) * (0.7 + 0.5 * rng()), size * 0.74, depth + 1, plane)
            }
        }
      }
      const stems = look.fine ? 3 : 4
      for (let i = 0; i < stems; i++) {
        const a = i * golden + 0.4
        axis.set(cos(a) * 0.55, 1, sin(a) * 0.4).normalize()
        const plane = new Vector3(-sin(a) * 0.4, 0.1, 1).cross(axis).cross(axis).normalize()
        branch(at.set(cos(a) * 0.14, 0.05, sin(a) * 0.14), axis, (i ? 0.75 + 0.4 * rng() : 1.35) * sqrt(p.crystalCount), grown(0.75), 0, plane)
      }
    },
    // Stepped, hollow-faced bismuth.
    hopper() {
      for (let i = 0; i < count; i++) {
        const a = i * golden, r = 0.62 * sqrt(i / count), size = grown(1 - 0.75 * (i / count))
        at.set(cos(a) * r, size * 0.8 + 0.12 * i, sin(a) * r)
        const turn = new Quaternion().setFromAxisAngle(direction(rng), 0.5 * rng()).multiply(new Quaternion().setFromAxisAngle(UP, rng() * 1.5))
        hopperFace(at, turn, size, 5)
      }
    },
    geode() {
      const tall = look.tall ?? 1, wall = look.thick ?? 0.24
      const edge = outline(p, look.tall ? 0.45 : 1), { noise } = stoneField(p)
      const lean = new Quaternion().setFromAxisAngle(new Vector3(1, 0, 0), look.tall ? 1.42 : 0.72)
      const q = {}
      // The bowl opens along +y before it leans toward the viewer.
      const shell = (r, a, thickness, out) => {
        const polar = (r * PI) / 2, side = sin(polar) * edge(a) - (thickness ? thickness * sin(polar) : 0)
        const deep = cos(polar) * (0.86 - thickness)
        out.set(cos(a) * side, -deep, sin(a) * side)
        const rough = noise(out.x + 2, out.y, out.z, thickness ? 3.4 : 2.3) * (thickness ? 0.05 : 0.09) + (thickness ? 0 : 0.035 * noise(out.x, out.y, out.z, 8))
        const keep = 1 - r ** 6
        out.multiplyScalar(1 + rough * keep)
        out.z *= tall
        return out.applyQuaternion(lean)
      }
      const n = 26 * fine
      let start = mesh.pos.length / 3, first = mesh.index.length
      mesh.grid(n, (u, w, out) => {
        disc(-u, w, q)
        shell(q.r, q.a, 0, out)
        return { tile: page.host, x: u, y: w, shade: 0.86 }
      })
      mesh.smooth(start, first)
      start = mesh.pos.length / 3
      first = mesh.index.length
      mesh.grid(n, (u, w, out) => {
        disc(u, w, q)
        shell(q.r, q.a, wall, out)
        return { tile: page.host + 1, x: u, y: w, shade: 0.7 + 0.25 * q.r * q.r }
      })
      mesh.smooth(start, first)
      // The broken rim shows each layer between the rind and the crystals.
      start = mesh.pos.length / 3
      first = mesh.index.length
      for (let k = 0; k < 4; k++)
        mesh.grid(12 * fine, (u, w, out) => {
          const [x, y] = [[1, u], [-u, 1], [-1, -u], [u, -1]][k]
          disc(x, y, q)
          const t = (1 - w) / 2
          const a = shell(1, q.a, 0, new Vector3()), b = shell(1, q.a, wall, new Vector3())
          out.copy(a).lerp(b, t)
          const chip = 0.05 * wall * 4 * t * (1 - t) * noise(out.x * 2, out.y * 2, out.z, 5)
          out.addScaledVector(v.set(0, 1, 0).applyQuaternion(lean), chip * 4)
          return { tile: page.host + 2, x: u, y: 1 - 2 * t, shade: 0.97 }
        })
      mesh.smooth(start, first)
      const inside = new Vector3()
      for (let i = 0; i < count; i++) {
        const r = 0.985 * sqrt((i + 0.5) / count), a = i * golden
        const size = grown(rng() ** 1.4) * (1 - 0.35 * r ** 6)
        shell(r, a, wall, at)
        inside.set(0, -0.12, 0).applyQuaternion(lean)
        inside.z += tall > 1 ? 0.02 : 0
        if (tall > 1) inside.y = at.y * 0.82
        axis.copy(inside).sub(at).normalize().add(direction(rng).multiplyScalar(0.34)).normalize()
        const slot = (i * 7919) % count
        if (look.form === 'puff') puff(at.addScaledVector(axis, size * 0.6), size, slot)
        else grow(at.addScaledVector(axis, -size * 0.45), axis, size, slot)
      }
    },
    // A stone sawn in half and polished to show its pattern.
    nodule() {
      const edge = outline(p), { noise } = stoneField(p)
      const lean = new Quaternion().setFromAxisAngle(new Vector3(1, 0, 0), 0.86)
      const q = {}, n = 26 * fine
      let start = 0, first = 0
      mesh.grid(n, (u, w, out) => {
        disc(-u, w, q)
        const polar = (q.r * PI) / 2, side = sin(polar) * edge(q.a)
        out.set(cos(q.a) * side, -cos(polar) * 0.72, sin(q.a) * side)
        const lump = 0.1 * noise(out.x, out.y, out.z, 2.6) + 0.04 * noise(out.x, out.y, out.z, 7)
        out.multiplyScalar(1 + lump * (1 - q.r ** 6)).applyQuaternion(lean)
        return { tile: page.host, x: u, y: w, shade: 0.85 }
      })
      mesh.smooth(start, first)
      start = mesh.pos.length / 3
      first = mesh.index.length
      mesh.grid(n, (u, w, out) => {
        disc(u, w, q)
        const r = q.r * edge(q.a)
        out.set(cos(q.a) * r, 0, sin(q.a) * r)
        // The face fills the first two pages, wide enough for fine bands.
        const at = { tile: 0, x: 0, y: 0, shade: 1 }
        at.x = 0.5 / (0.5 - inset) + (out.x / 1.24) * 1.94
        at.y = (out.z / 1.24) * 0.98
        out.applyQuaternion(lean)
        return at
      })
      mesh.smooth(start, first)
    },
    botryoid: () => solid(moundField(p, count, look.s.map((s) => s * p.crystalSize)), 0.74, 1),
    solid() {
      if (look.form === 'nugget') return solid(nuggetField(p), 0.7, 1)
      const { sample } = stoneField(p), s = {}
      solid((x, y, z) => 0, 1, 0, (d) => (sample(d, s), s.radius))
    },
  }
  function solid(bump, core, weight, radius) {
    const s = {}
    mesh.body(p.detail === 'closeup' ? 96 : 44, (d, out, face, x, y) => {
      const r = radius ? radius(d) : core + weight * bump(d.x, d.y, d.z, s)
      out.copy(d).multiplyScalar(r)
      out.y *= radius ? 0.7 : 0.78
      if (radius) out.z *= 0.84
      return { tile: face, x, y, shade: (radius ? 1 : 0.66 + 0.34 * (s.crease ?? 1)) * (1 - 0.28 * clamp(-d.y * 1.4 - 0.4)) }
    })
  }
  // Pages of a mica book, each a little out of line.
  function books(centre, turn, size) {
    const normal = new Vector3(0, 0, 1).applyQuaternion(turn)
    for (let k = 1; k < 5; k++)
      grow(centre.clone().addScaledVector(normal, (k % 2 ? 1 : -1) * k * size * 0.055).addScaledVector(direction(rng), size * 0.05), normal, size * (1 - 0.06 * k), k * 4, {
        turn: turn.clone().multiply(new Quaternion().setFromAxisAngle(new Vector3(0, 0, 1), 0.12 * (rng() - 0.5))), rooted: false, length: 0.03,
      })
  }
  // A soft ball of hair-thin crystals.
  function puff(centre, r, slot) {
    const place = centre.clone(), phase = rng() * 9
    mesh.body(6 * fine, (d, out, face, x, y) => {
      out.copy(d).multiplyScalar(r * (1 + 0.03 * sin(7 * d.x + phase) * sin(6 * d.z))).add(place)
      return { tile: slot % 2, x, y, shade: 0.75 + 0.25 * clamp(0.6 + d.y) }
    }, 2)
  }
  // Square terraces that step inward on all six faces.
  function hopperFace(centre, turn, size, steps = 3) {
    const frames = steps > 3, drop = frames ? 0.085 : 0.07
    for (let axisId = 0; axisId < 6; axisId++) {
      const face = new Quaternion()
      if (axisId < 4) face.setFromAxisAngle(new Vector3(1, 0, 0), (axisId * PI) / 2)
      else face.setFromAxisAngle(new Vector3(0, 0, 1), axisId === 4 ? PI / 2 : -PI / 2)
      face.premultiply(turn)
      for (let k = 0; k < steps; k++) {
        const outer = 1 - k / (steps + 0.4), inner = 1 - (k + 1) / (steps + 0.4)
        const level = 1 - drop * k, below = level - drop
        ringOf(centre, face, size, outer, inner, level, below, k === steps - 1)
      }
    }
  }
  function ringOf(centre, face, size, outer, inner, level, below, last) {
    const square = (r, y) => [[-r, y, -r], [-r, y, r], [r, y, r], [r, y, -r]]
    const put = (points, normal, tile) => {
      const e = points[1].map((c, i) => c - points[0][i]), f = points[3].map((c, i) => c - points[0][i])
      const lengths = [Math.hypot(...e), Math.hypot(...f)]
      mesh.facets([{ normal, u: e.map((c) => c / lengths[0]), v: f.map((c) => c / lengths[1]), points, tag: 'cube' }], centre, face, size, {
        rng, tone: tile === page.tip ? 0.7 : 0.95, level: 2, tile,
      })
    }
    const a = square(outer, level), b = square(inner, level), c = square(inner, below)
    for (let i = 0; i < 4; i++) {
      const j = (i + 1) % 4
      put([a[i], a[j], b[j], b[i]], [0, 1, 0], page.side)
      const mid = [(b[i][0] + b[j][0]) / 2, 0, (b[i][2] + b[j][2]) / 2], k = -1 / Math.hypot(...mid)
      put([b[i], b[j], c[j], c[i]], mid.map((x) => x * k), page.tip)
    }
    if (last) put(c, [0, 1, 0], page.tip)
  }
  layouts[look.layout]()

  const g = mesh.geometry()
  g.computeBoundingBox()
  const size = g.boundingBox.getSize(new Vector3()), centre = g.boundingBox.getCenter(new Vector3())
  const preset = mineralPresets[p.species]
  // Width and depth stretch the specimen from its natural proportions, so the
  // angles between crystal faces stay true at the default settings.
  const k = p.height / size.y
  const scale = v.set((k * p.width) / preset.width, k, (k * p.depth) / preset.depth).clone()
  const { array } = g.attributes.position, normals = g.attributes.normal.array
  const low = g.boundingBox.min.y
  for (let i = 0; i < array.length; i += 3) {
    array[i] = (array[i] - centre.x) * scale.x
    array[i + 1] = max(0, (array[i + 1] - low) * k)
    array[i + 2] = (array[i + 2] - centre.z) * scale.z
    const x = normals[i] / scale.x, y = normals[i + 1] / k, z = normals[i + 2] / scale.z
    const m = 1 / Math.hypot(x, y, z)
    normals[i] = x * m
    normals[i + 1] = y * m
    normals[i + 2] = z * m
  }
  g.computeBoundingBox()
  g.userData.ratio = [size.x / size.y, size.z / size.y]
  return g
}
