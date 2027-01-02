import { Vector3, Matrix4, Sphere, Frustum } from 'three'

const X = new Vector3(1, 0, 0)
const Z = new Vector3(0, 0, 1)
export const TAU = Math.PI * 2
export const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x))
export const mod = (x, n) => x - n * Math.floor(x / n)
export function smooth(a, b, x) {
  const u = clamp((x - a) / (b - a))
  return u * u * (3 - 2 * u)
}

// A host path may write into `out` or return a vector of its own.
export function followPath(path, seconds, out) {
  const result = path(seconds, out)
  if (result !== out && typeof result === 'object' && result) out.copy(result)
  return out
}

// Distance covered along a host path, for samplers given no pathDistance.
// Exact at a steady speed, including after a seek in either direction.
export function odometer() {
  let last, rate, total
  return (seconds, speed) => {
    total = seconds >= last ? total + (speed + rate) * 0.5 * (seconds - last) : speed * seconds
    last = seconds
    rate = speed
    return total
  }
}

export function makeFrame() {
  return { position: new Vector3(), up: new Vector3(0, 1, 0), forward: X.clone(), across: Z.clone() }
}

// +X is anterior, +Y dorsal. Rebuild the third axis after each rotation.
export function orient(out, up, forward, bank = 0, pitch = 0) {
  const y = out.up, x = out.forward, z = out.across
  if (!(up.lengthSq() > 1e-18)) throw new RangeError('Missing surface normal')
  y.copy(up).normalize()
  x.copy(forward).projectOnPlane(y)
  if (x.lengthSq() < 1e-12) x.copy(Math.abs(y.x) < 0.8 ? X : Z).projectOnPlane(y)
  x.normalize()
  z.crossVectors(x, y).normalize()
  if (pitch) {
    x.applyAxisAngle(z, pitch)
    y.crossVectors(z, x)
  }
  if (bank) {
    y.applyAxisAngle(x, bank)
    z.crossVectors(x, y)
  }
  return out
}

export function offset(out, frame, x, y, z) {
  return out.copy(frame.position).addScaledVector(frame.forward, x)
    .addScaledVector(frame.up, y).addScaledVector(frame.across, z)
}

// Local map in metres. On a sphere, the origin is a point on the base radius.
// The same projection and height function drive both the mesh and the feet.
export function makeSurface({ origin = new Vector3(), up = new Vector3(0, 1, 0),
  forward = X, radius = Infinity, height = null, epsilon = 0.00015 } = {}) {
  if (!(radius > 0) || !(epsilon > 0)) throw new RangeError('Invalid surface dimensions')
  const frame = orient(makeFrame(), up, forward)
  frame.position.copy(origin)
  const curved = Number.isFinite(radius)
  const center = curved ? origin.clone().addScaledVector(frame.up, -radius) : null
  const a = new Vector3(), b = new Vector3(), c = new Vector3()
  function point(x, z, t, out) {
    const h = height ? height(x, z, t) : 0
    if (!curved) return offset(out, frame, x, h, z)
    return out.copy(frame.up).multiplyScalar(radius)
      .addScaledVector(frame.forward, x).addScaledVector(frame.across, z)
      .setLength(radius + h).add(center)
  }
  function sample(x, z, t, out = makeFrame()) {
    point(x, z, t, out.position)
    if (!height) {
      if (curved) out.up.subVectors(out.position, center).normalize()
      else out.up.copy(frame.up)
      return orient(out, out.up, frame.forward)
    }
    point(x + epsilon, z, t, a).sub(point(x - epsilon, z, t, c))
    point(x, z + epsilon, t, b).sub(point(x, z - epsilon, t, c))
    out.up.crossVectors(b, a).normalize()
    return orient(out, out.up, a)
  }
  return { point, sample, center, radius, frame }
}

// One update per camera pass. A proper segment/sphere test also keeps a high
// flyer visible just beyond the horizon. World distances are centre distances.
export function makeInsectView({ maxDistance = 12, nearSpans = 19, closeSpans = 3.65, planet = null } = {}) {
  if (!(maxDistance > 0) || !(nearSpans >= 0) || !(closeSpans >= 0)) throw new RangeError('Invalid visibility settings')
  const eye = new Vector3(), delta = new Vector3(), toCenter = new Vector3()
  const sphere = new Sphere(), frustum = new Frustum(), vp = new Matrix4()
  let ready = false
  return {
    eye, maxDistance, nearSpans, closeSpans, planet,
    update(camera) {
      camera.updateWorldMatrix(true, false)
      eye.setFromMatrixPosition(camera.matrixWorld)
      vp.multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse)
      frustum.setFromProjectionMatrix(vp, camera.coordinateSystem, camera.reversedDepth)
      ready = true
      return this
    },
    visible(position, radius = 0) {
      if (!ready) throw new Error('Call view.update(camera) before culling')
      const d2 = delta.subVectors(position, eye).lengthSq()
      if (d2 > (this.maxDistance + radius) ** 2) return false
      if (!frustum.intersectsSphere(sphere.set(position, radius))) return false
      const p = this.planet
      if (!p || d2 < 1e-15 || p.radius <= radius) return true
      toCenter.subVectors(p.center, eye)
      const t = clamp(toCenter.dot(delta) / d2)
      return toCenter.addScaledVector(delta, -t).lengthSq() >= (p.radius - radius) ** 2
    },
  }
}
