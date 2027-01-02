// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { Color, Matrix4, Vector3 } from 'three'
import { checkSun } from './validation.js'

// The shading frame supports rigid motion and a single positive scale.
const warned = new WeakSet()
export function checkScale(group) {
  if (warned.has(group)) return
  for (let node = group; node; node = node.parent) {
    if (node.matrixAutoUpdate) {
      const { x, y, z } = node.scale
      if (x > 0 && Math.max(Math.abs(x - y), Math.abs(x - z)) <= x * 1e-6) continue
    } else {
      // A manually set matrix can leave .scale untouched. A rotated cube
      // with equal positive axes has signed volume equal to the longest axis cubed.
      const volume = node.matrix.getMaxScaleOnAxis() ** 3
      if (volume > 0 && Math.abs(node.matrix.determinant() - volume) <= volume * 1e-6) continue
    }
    console.warn('GroundsJS: use a positive uniform scale on the ground group and its parents.')
    warned.add(group)
    return
  }
}

export const groundFrame = '(mat3(modelViewMatrix)*(1./length(modelViewMatrix[0].xyz)))'

const limit = 8

// Follow scene order within each priority, as in the classic light list.
export function preferSun(light, key) {
  return light.isDirectionalLight && (!key || (light.castShadow && !key.castShadow))
}

function checkColour(value) {
  if ((typeof value === 'number' && !Number.isFinite(value)) ||
      (value?.isColor && (!Number.isFinite(value.r) || !Number.isFinite(value.g) || !Number.isFinite(value.b)))) {
    throw new RangeError('Expected a finite light colour')
  }
  if (Array.isArray(value) && (value.length !== 3 || !Number.isFinite(value[0]) ||
      !Number.isFinite(value[1]) || !Number.isFinite(value[2]))) {
    throw new RangeError('Expected three finite linear colour components')
  }
}

function lightColour(target, value) {
  if (Array.isArray(value)) target.fromArray(value)
  else target.set(value)
}

export function groundLighting(group, uniforms, mode, direction, direct, ambient) {
  if (mode !== undefined && mode !== 'daylight' && mode !== 'scene')
    throw new RangeError("light must be 'daylight' or 'scene'")
  const automatic = mode === 'scene'
  const sun = direction.clone().normalize(), daylight = sun.clone()
  const sunlight = new Color(...direct), skylight = new Color(...ambient)
  const inverse = new Matrix4(), position = new Vector3(), target = new Vector3(), colour = new Color()
  const world = direction.clone().normalize()
  const records = automatic ? new Float32Array(16 * limit) : null
  const fills = []
  let warned = false, manualSun = false, manualSky = false, manualDirection = false
  Object.assign(uniforms, {
    groundSun: { value: sun }, sunlight: { value: sunlight }, skylight: { value: skylight },
    sceneActive: { value: false },
  })
  if (automatic) Object.assign(uniforms, { groundLights: { value: records }, lightCount: { value: 0 } })

  function orient() {
    checkScale(group)
    group.updateWorldMatrix(true, false)
    inverse.copy(group.matrixWorld).invert()
    sun.copy(world).transformDirection(inverse)
  }
  function setSun(dir, light, sky) {
    if (dir) checkSun(dir)
    checkColour(light)
    checkColour(sky)
    manualDirection = !!dir
    world.copy(dir || daylight).normalize()
    orient()
    // A direction alone keeps the published daylight-mode colour overrides.
    if (automatic || !dir) {
      manualSun = manualSky = false
      sunlight.setRGB(...direct)
      skylight.setRGB(...ambient)
    }
    if (light !== undefined) { lightColour(sunlight, light); manualSun = true }
    if (sky !== undefined) { lightColour(skylight, sky); manualSky = true }
  }
  function towards(light) {
    return position.setFromMatrixPosition(light.matrixWorld)
      .sub(target.setFromMatrixPosition(light.target.matrixWorld)).transformDirection(inverse)
  }
  function irradiance(light) {
    return colour.copy(light.color).multiplyScalar(light.intensity / Math.PI)
  }
  let key, found, view
  // One visitor for every draw, so that rendering does not allocate.
  function visit(light) {
    if (!light.isLight || (view && !light.layers.test(view.layers))) return
    if (light.isAmbientLight) {
      if (!manualSky) skylight.add(irradiance(light))
    } else if (preferSun(light, key)) {
      if (key && fills.length < limit) fills.push(key)
      key = light
    } else if (light.isDirectionalLight || light.isHemisphereLight || light.isPointLight || light.isSpotLight) {
      if (fills.length < limit) fills.push(light)
    } else return
    found = true
  }
  function prepare(renderer, scene, camera) {
    orient()
    if (!automatic || !scene) return
    fills.length = 0
    key = undefined
    found = false
    view = camera
    if (!manualSky) skylight.setRGB(0, 0, 0)
    scene.traverseVisible(visit)
    uniforms.sceneActive.value = found
    uniforms.lightCount.value = manualSky ? 0 : fills.length
    if (!found) {
      if (!warned) console.warn('GroundsJS: no visible supported scene lights. Using built-in daylight.')
      warned = true
      if (!manualSun) sunlight.setRGB(...direct)
      if (!manualSky) skylight.setRGB(...ambient)
      return
    }
    if (!manualSun) {
      if (key) sunlight.copy(irradiance(key))
      else sunlight.setRGB(0, 0, 0)
    }
    if (key && !manualDirection) sun.copy(towards(key))
    for (let i = 0; i < uniforms.lightCount.value; i++) {
      const light = fills[i], k = i * 16
      const kind = light.isDirectionalLight ? 0 : light.isHemisphereLight ? 1 : light.isPointLight ? 2 : 3
      if (kind === 0) towards(light)
      else {
        position.setFromMatrixPosition(light.matrixWorld)
        if (kind === 1) position.transformDirection(inverse)
        else position.applyMatrix4(inverse)
      }
      position.toArray(records, k)
      records[k + 3] = kind
      irradiance(light).toArray(records, k + 4)
      records[k + 7] = light.decay ?? 0
      if (kind === 1) colour.copy(light.groundColor).multiplyScalar(light.intensity / Math.PI).toArray(records, k + 8)
      if (kind === 3) {
        towards(light).toArray(records, k + 8)
        records[k + 12] = Math.cos(light.angle)
        records[k + 13] = Math.cos(light.angle * (1 - light.penumbra))
      }
      records[k + 11] = light.distance ?? 0
    }
  }
  return { setSun, orient, prepare, defines: automatic ? { GROUND_SCENE: 1 } : {} }
}

export const LIGHTS = /* glsl */`
uniform vec3 groundSun, skylight, sunlight;
uniform bool sceneActive;
// At exact opposition the specular term vanishes.
vec3 groundHalf(vec3 h) {
  return h * inversesqrt(max(dot(h,h),1e-12));
}
vec3 groundEye(vec3 p) {
  float scale2 = dot(modelViewMatrix[0].xyz,modelViewMatrix[0].xyz);
  return normalize(-modelViewMatrix[3].xyz*mat3(modelViewMatrix)/scale2-p);
}
#ifdef GROUND_SCENE
uniform vec4 groundLights[${4 * limit}];
uniform int lightCount;
#endif
vec3 groundFill(vec3 p, vec3 n) {
  vec3 sum = skylight;
  #ifdef GROUND_SCENE
  for (int i=0; i<lightCount; i++) {
    vec4 source = groundLights[4*i], energy = groundLights[4*i+1];
    vec4 other = groundLights[4*i+2], cone = groundLights[4*i+3];
    if (source.w == 1.) {
      sum += mix(other.rgb, energy.rgb, .5+.5*dot(n,source.xyz));
    } else {
      vec3 dir = source.xyz;
      float att = 1.;
      if (source.w >= 2.) {
        vec3 delta = source.xyz-p;
        dir = delta/max(length(delta),.00001);
        float d = length(delta)*length(modelViewMatrix[0].xyz);
        if (d > 0.) att = 1./max(pow(d,energy.w),.01);
        if (other.w > 0.) att *= pow(max(0.,1.-pow(d/other.w,4.)),2.);
        if (source.w == 3.) {
          float angle = dot(dir,other.xyz);
          att *= smoothstep(cone.x,max(cone.x+.000001,cone.y),angle);
        }
      }
      sum += energy.rgb*att*max(0.,dot(n,dir));
    }
  }
  #endif
  return sum;
}`
