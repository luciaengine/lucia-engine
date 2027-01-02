import { waveEncoding } from './spectrum.js'

// Optical transit between air, water and the receivers below (W03).
// CPU twin of the receiver-based sunlight in pass.js and immersion.js:
// metres, Y up, unit directions, linear radiance. Analytic estimates only;
// no GPU history or render target is ever read back.

export const waterIndex = 1.333
/** GLSL refract() ratio for air to water, identical to the shader constant. */
export const airToWater = .7501875
/** Angular radius of the solar disc in radians (penumbra of occluders). */
export const sunRadius = .0047
/** At most two host-declared sun occluders reach the shader. */
export const shadeLimit = 2
/** Same clamp on the steepness of a refracted sun ray as waBend. */
const steepest = .38
const smooth = (a, b, x) => { const t = Math.min(1, Math.max(0, (x - a) / (b - a))); return t * t * (3 - 2 * t) }

/** Unpolarised Fresnel reflectance; 1 beyond the critical angle. Same terms as waFresnel. */
export function reflectance(cosine, n1 = 1, n2 = waterIndex) {
  const c = Math.min(1, Math.abs(cosine)), eta = n1 / n2
  const s2 = eta * eta * (1 - c * c)
  if (s2 >= 1) return 1
  const t = Math.sqrt(1 - s2)
  const rs = (n1 * c - n2 * t) / (n1 * c + n2 * t)
  const rp = (n2 * c - n1 * t) / (n2 * c + n1 * t)
  return .5 * (rs * rs + rp * rp)
}

/** GLSL refract(i, n, eta) into out; false on total internal reflection. */
export function refract(ix, iy, iz, nx, ny, nz, eta, out) {
  const d = nx * ix + ny * iy + nz * iz
  const k = 1 - eta * eta * (1 - d * d)
  if (k < 0) { out.x = out.y = out.z = 0; return false }
  const s = eta * d + Math.sqrt(k)
  out.x = eta * ix - s * nx; out.y = eta * iy - s * ny; out.z = eta * iz - s * nz
  return true
}

/**
 * Horizontal travel per metre of depth of the sun refracted at a surface
 * normal (nx, ny, nz). sun points towards the sun. Same clamp as waBend.
 */
export function sunBend(sun, nx = 0, ny = 1, nz = 0, out = {}) {
  const l = Math.hypot(sun[0], sun[1], sun[2])
  const ray = refract(-sun[0] / l, -sun[1] / l, -sun[2] / l, nx, ny, nz, airToWater, out) ? out : { x: 0, y: -1, z: 0 }
  const down = Math.max(steepest, -ray.y)
  out.bx = ray.x / down
  out.bz = ray.z / down
  return out
}

/**
 * Validate and pack sun occluders: rectangles {centre, u, v} with half
 * axes u and v in metres. Returns null for none; at most shadeLimit.
 */
export function packShades(list) {
  if (list == null) return null
  if (!Array.isArray(list) || list.length > shadeLimit) throw new TypeError('Expected up to ' + shadeLimit + ' sun occluders')
  if (!list.length) return null
  return list.map(s => {
    const c = s?.centre, u = s?.u, v = s?.v
    if (![c, u, v].every(a => Array.isArray(a) && a.length === 3 && a.every(Number.isFinite))) throw new TypeError('Expected {centre, u, v} occluder vectors')
    const lu = Math.hypot(...u), lv = Math.hypot(...v)
    const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
    const ln = Math.hypot(...n)
    if (!(lu > 1e-4 && lv > 1e-4 && ln > 1e-8 * lu * lv)) throw new RangeError('Degenerate sun occluder')
    return Object.freeze({ c: c.slice(), u: u.slice(), v: v.slice(), lu, lv, n: n.map(k => k / ln) })
  })
}

/**
 * Fraction of the solar disc hidden by one packed occluder along
 * p + s t with lo < t < hi. The finite disc widens the edge with distance.
 */
export function shadeCover(px, py, pz, sx, sy, sz, shade, lo = .0005, hi = 80, blur = 0) {
  const { c, u, v, lu, lv, n } = shade
  const facing = sx * n[0] + sy * n[1] + sz * n[2]
  if (Math.abs(facing) < 1e-6) return 0
  const t = ((c[0] - px) * n[0] + (c[1] - py) * n[1] + (c[2] - pz) * n[2]) / facing
  if (!(t > lo && t < hi)) return 0
  const hx = px + sx * t - c[0], hy = py + sy * t - c[1], hz = pz + sz * t - c[2]
  const w = sunRadius * t / Math.max(.2, Math.abs(facing)) + blur + .0002
  const a = Math.abs(hx * u[0] + hy * u[1] + hz * u[2]) / lu
  const b = Math.abs(hx * v[0] + hy * v[1] + hz * v[2]) / lv
  return smooth(-w, w, lu - a) * smooth(-w, w, lv - b)
}

/** Unblocked fraction of the sun along a segment, all occluders. */
export function sunOpen(px, py, pz, sx, sy, sz, shades, lo = .0005, hi = 80, blur = 0) {
  let open = 1
  if (shades) for (const s of shades) open *= 1 - shadeCover(px, py, pz, sx, sy, sz, s, lo, hi, blur)
  return open
}

/**
 * Entry of the direct sunlight that reaches receiver (rx, ry, rz) below a
 * mean plane at `level`. bend(x, z, out) writes out.bx/out.bz, the
 * horizontal travel per metre of depth of the sun refracted at (x, z).
 * Newton steps on F(e) = e + d B(e) − r with a central-difference Jacobian.
 * A nearly singular Jacobian (a caustic fold) stops the iteration and the
 * result reports converged = false. det is det(dr/de), the areal
 * magnification from entry to receiver plane; its inverse is the focus.
 */
const scratch = {}
export function sunEntry(rx, ry, rz, level, bend, out = {}, { iterations = 6, tolerance = 1e-5, step = .004 } = {}) {
  const d = Math.max(0, level - ry)
  const b = scratch
  bend(rx, rz, b)
  // Start at the plane solution for the bend above the receiver.
  let ex = rx - b.bx * d, ez = rz - b.bz * d
  let converged = d === 0, used = 0, residual = 0, det = 1, conditioned = true
  for (let i = 0; i < iterations && d > 0; i++) {
    bend(ex, ez, b)
    const fx = ex + d * b.bx - rx, fz = ez + d * b.bz - rz
    residual = Math.hypot(fx, fz)
    bend(ex + step, ez, b); const ax = b.bx, az = b.bz
    bend(ex - step, ez, b); const cx = b.bx, cz = b.bz
    bend(ex, ez + step, b); const gx = b.bx, gz = b.bz
    bend(ex, ez - step, b)
    const j11 = 1 + d * (ax - cx) / (2 * step), j21 = d * (az - cz) / (2 * step)
    const j12 = d * (gx - b.bx) / (2 * step), j22 = 1 + d * (gz - b.bz) / (2 * step)
    det = j11 * j22 - j12 * j21
    used = i + 1
    if (residual < tolerance) { converged = true; break }
    if (Math.abs(det) < .05) { conditioned = false; break }
    ex -= (j22 * fx - j12 * fz) / det
    ez -= (j11 * fz - j21 * fx) / det
  }
  bend(ex, ez, b)
  residual = d > 0 ? Math.hypot(ex + d * b.bx - rx, ez + d * b.bz - rz) : 0
  converged = converged || residual < tolerance
  out.x = ex
  out.z = ez
  out.depth = d
  out.leg = Math.hypot(rx - ex, d, rz - ez)
  out.det = det
  out.iterations = used
  out.residual = residual
  out.conditioned = conditioned
  out.converged = converged
  return out
}

/** Focus at a receiver from det(dr/de), regularised like waBundle by a finite source. */
export function sunFocus(det, softness = .09) {
  return Math.min(4.5, 1 / Math.sqrt(det * det + softness))
}

/** Per-channel extinction, 1/m. Same terms as waExtinction(). */
export function extinction(density, out = [0, 0, 0]) {
  out[0] = .32 + .82 * density
  out[1] = .107 + .5 * density
  out[2] = .079 + .49 * density
  return out
}

// Slope (x, z) of one periodic atlas band at band time t, quadratic B-spline
// through three frames, bilinear in space. Same decoding as waSample.
function layerSlope(data, n, layer, x, z, out) {
  const i = Math.floor(x), j = Math.floor(z), mask = n - 1
  const fx = x - i, fz = z - j
  const a = layer * n * n + (j & mask) * n, b = layer * n * n + ((j + 1) & mask) * n
  const u = i & mask, v = (i + 1) & mask
  for (let c = 0; c < 2; c++) {
    const p = data[4 * (a + u) + c] + (data[4 * (a + v) + c] - data[4 * (a + u) + c]) * fx
    const q = data[4 * (b + u) + c] + (data[4 * (b + v) + c] - data[4 * (b + u) + c]) * fx
    out[c] = (p + (q - p) * fz - 128) / waveEncoding.slope
  }
  return out
}
const sa = [0, 0], sb = [0, 0], sc = [0, 0]
/** Slope of atlas band `index` at band time t and position (x, z). */
export function bandSlope(atlas, index, t, x, z, out = {}) {
  const { n, frames, period, length } = atlas.bands[index]
  const first = atlas.layout.starts[index], f = ((t % period + period) % period) * frames / period
  const i = Math.round(f), u = x * n / length - .5, v = z * n / length - .5
  layerSlope(atlas.data, n, first + (i - 1 + frames) % frames, u, v, sa)
  layerSlope(atlas.data, n, first + i % frames, u, v, sb)
  layerSlope(atlas.data, n, first + (i + 1) % frames, u, v, sc)
  const wa = .5 * (.5 - f + i) ** 2, wc = .5 * (.5 + f - i) ** 2
  out.x = sb[0] + (sa[0] - sb[0]) * wa + (sc[0] - sb[0]) * wc
  out.z = sb[1] + (sa[1] - sb[1]) * wa + (sc[1] - sb[1]) * wc
  return out
}

/**
 * CPU version of waBend for the light clock: the sun refracted through the
 * swell, the flow-advected ripples and the optional detail band. The
 * returned bend(x, z, out) reads `params` on every call, so one closure
 * serves every query: {sun, wind, rain, waves, current, light, flow, detail}
 * where light is the light-clock phase and flow(x, z, out) the surface
 * current in m/s. Mip filtering and the local GPU wave history are not
 * represented (accuracy 'analytic').
 */
export function lightBend(atlas, params) {
  const s = {}, r1 = {}, r2 = {}, v = {}, normal = {}, met={}, extra={}
  function slope(index,t,x,z,out,turn){
    if(!turn)return bandSlope(atlas,index,t,x,z,out)
    const u=turn[0]*x-turn[1]*z,w=turn[1]*x+turn[0]*z
    bandSlope(atlas,index,t,u,w,out)
    bandSlope(atlas,index,t,-w,u,extra)
    const gx=out.x*turn[2]+extra.z*turn[3],gz=out.z*turn[2]-extra.x*turn[3]
    out.x=turn[0]*gx+turn[1]*gz;out.z=turn[0]*gz-turn[1]*gx
    return out
  }
  return function bend(x, z, out) {
    const { sun, wind = 0, rain = 0, waves = 1, current = [0, 0], light = 0, flow, detail = atlas.bands.length > 2 } = params
    const dx = light * (current[0] + .016), dz = light * (current[1] + .009)
    const a = ((light % .81) / .81 + 1) % 1, b = (a + .5) % 1, mixAB = smooth(0, 1, Math.abs(2 * a - 1))
    if (flow) flow(x, z, v)
    else v.x = v.z = 0
    const px = x + (params.originXZ?.[0] ?? 0), pz = z + (params.originXZ?.[1] ?? 0)
    const speed = Math.hypot(v.x, v.z)
    const field=params.weatherField,w=field?.sample(px,pz,met)
    const agitation = (w?.short??wind) + (w?.rain??rain) * .34 + .47 * smooth(.22, 1.14, speed)
    slope(0, light, px - dx, pz - dz, s,field?.first)
    const strength=.26+.57*(w?.long??wind)
    let gx = s.x * strength, gz = s.z * strength
    slope(1, light, px - v.x * ((a - .5) * .81), pz - v.z * ((a - .5) * .81), r1,field?.second)
    slope(1, light, px - v.x * ((b - .5) * .81), pz - v.z * ((b - .5) * .81), r2,field?.second)
    const ripple = .49 + .76 * agitation
    gx += (r1.x + (r2.x - r1.x) * mixAB) * ripple
    gz += (r1.z + (r2.z - r1.z) * mixAB) * ripple
    if (detail) {
      bandSlope(atlas, 2, light, px + dx * .13, pz + dz * .13, s)
      gx += s.x * (.086 + .12 * agitation)
      gz += s.z * (.086 + .12 * agitation)
    }
    const l = Math.hypot(gx * waves, 1, gz * waves)
    normal.x = -gx * waves / l; normal.y = 1 / l; normal.z = -gz * waves / l
    sunBend(sun, normal.x, normal.y, normal.z, out)
    out.nx = normal.x; out.ny = normal.y; out.nz = normal.z
    return out
  }
}
