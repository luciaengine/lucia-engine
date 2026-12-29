import { Matrix4, Vector3 } from 'three'

const MAX_ELEVATION = 1e5
const MAX_LOCAL = 1e5
const MAX_ITERATIONS = 48
const vector = (value, name) => {
  if (!value || ![value.x, value.y, value.z].every(Number.isFinite))
    throw new TypeError('Expected finite XYZ coordinates for ' + name + '.')
  return new Vector3(value.x, value.y, value.z)
}

function radialElevation(value, radius, name) {
  if (!Number.isFinite(value))
    throw new TypeError(name + ' must return a finite radial elevation.')
  if (Math.abs(value) > MAX_ELEVATION || radius + value <= 0)
    throw new RangeError(name + ' is outside the positive radial surface.')
  return value
}

/** Adapt a radial height field to KonstruktJS's local Y-up terrain frame. */
export function createRadialSite({
  radius,
  center = { x: 0, y: 0, z: 0 },
  up,
  forward,
  heightAt,
  waterAt, waterMask
} = {}) {
  if (!Number.isFinite(radius) || radius <= 0)
    throw new RangeError('Choose a finite positive sphere radius in metres.')
  if (typeof heightAt !== 'function')
    throw new TypeError('Expected heightAt(normalizedDirection).')
  if (waterAt !== undefined && typeof waterAt !== 'function' && !Number.isFinite(waterAt))
    throw new TypeError('Expected waterAt to be a radial elevation or waterAt(normalizedDirection).')

  if (waterMask !== undefined && (waterAt === undefined || typeof waterMask !== 'function'))
    throw new TypeError('Supply a waterAt elevation or field and a waterMask(direction) function.')
  if (typeof waterAt === 'number') radialElevation(waterAt, radius, 'waterAt')

  const sphereCenter = vector(center, 'center')
  const radialUp = vector(up, 'up')
  if (!Number.isFinite(radialUp.lengthSq()) || radialUp.lengthSq() < 1e-16) throw new RangeError('The radial up vector must be non-zero.')
  radialUp.normalize()

  const localX = vector(forward, 'forward')
  localX.addScaledVector(radialUp, -localX.dot(radialUp))
  if (!Number.isFinite(localX.lengthSq()) || localX.lengthSq() < 1e-12)
    throw new RangeError('The forward vector must have a non-zero tangent component.')
  localX.normalize()
  const localZ = new Vector3().crossVectors(localX, radialUp).normalize()

  // The local origin is the tangent point on the base-radius sphere.
  const surfaceOrigin = sphereCenter.clone().addScaledVector(radialUp, radius)
  const localToWorld = new Matrix4().makeBasis(localX, radialUp, localZ).setPosition(surfaceOrigin)
  const worldToLocal = localToWorld.clone().invert()

  radialElevation(heightAt({x:radialUp.x, y:radialUp.y, z:radialUp.z}), radius, 'heightAt')

  function project(x, z, sample, name, mask) {
    if (!Number.isFinite(x) || !Number.isFinite(z) || Math.max(Math.abs(x), Math.abs(z)) > MAX_LOCAL)
      throw new TypeError('Use finite local x and z coordinates within 100 km of the origin.')

    const horizontalSq = x*x + z*z
    const directionAt = y => {
      const r = radius+y, length = Math.sqrt(horizontalSq+r*r)
      return {
        x:(localX.x*x + radialUp.x*r + localZ.x*z)/length,
        y:(localX.y*x + radialUp.y*r + localZ.y*z)/length,
        z:(localX.z*x + radialUp.z*r + localZ.z*z)/length
      }
    }
    function intersect(height) {
      const r = radius + radialElevation(height, radius, name)
      const sq = r*r-horizontalSq
      if (!(sq > 0) || !Number.isFinite(sq))
        throw new RangeError(name + ' has no upper-side radial intersection at this local point.')
      // Stable even on a large planet where the sag is only millimetres.
      return height-horizontalSq/(r+Math.sqrt(sq))
    }
    function finish(y) {
      if (!mask) return y
      const wet = mask(directionAt(y))
      if (typeof wet !== 'boolean') throw new TypeError('waterMask must return a boolean.')
      return wet ? y : null
    }
    // A lake at a constant radius needs only one analytic intersection.
    // Evaluate the bank mask at that intersection, never down on the bed.
    if (typeof sample === 'number') return finish(intersect(sample))

    let initial = sample(directionAt(0))
    if (initial === null && name === 'waterAt') {
      // A raised pool may extend beyond its projection at the reference
      // radius. A wet plot origin provides a second estimate of its level.
      initial = sample({x:radialUp.x, y:radialUp.y, z:radialUp.z})
      if (initial === null) return null
    }
    let y = intersect(initial), damping = .75, previousError = Infinity
    for (let iteration = 0; iteration < MAX_ITERATIONS; iteration++) {
      const value = sample(directionAt(y))
      if (value === null && name === 'waterAt') return null
      const projectedY = intersect(value)
      const error = projectedY-y
      if (Math.abs(error) <= 1e-7) return finish(projectedY)
      if (Math.abs(error) > previousError*1.1) damping = Math.max(.125,damping*.5)
      else if (Math.abs(error) < previousError*.8) damping = Math.min(.75,damping*1.15)
      y += error*damping
      previousError = Math.abs(error)
    }
    throw new RangeError(name + ' radial projection did not converge.')
  }

  const site = {
    localToWorld,
    heightAt: (x, z) => project(x, z, heightAt, 'heightAt'),
    toLocal(worldPoint) {
      return vector(worldPoint, 'worldPoint').applyMatrix4(worldToLocal)
    },
    toWorld(localPoint) {
      return vector(localPoint, 'localPoint').applyMatrix4(localToWorld)
    }
  }

  if (waterAt !== undefined) site.waterAt = (x, z) => project(x, z, waterAt, 'waterAt', waterMask)
  return site
}
