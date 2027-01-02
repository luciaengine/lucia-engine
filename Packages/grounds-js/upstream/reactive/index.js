// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import {
  Box2, DataTexture, FloatType, Group, LinearFilter, Mesh, RedFormat, RepeatWrapping, RGIntegerFormat,
  ShaderMaterial, UniformsLib, UniformsUtils, UnsignedIntType, Vector2, Vector3
} from 'three'
import { makeCrust } from './crust.js'
import { createField } from './field.js'
import { grainMap } from './grain.js'
import { reactiveMesh } from './mesh.js'
import { fragment, vertex } from './shaders.js'
import { groundLighting } from '../lighting.js'
import { checkSun } from '../validation.js'

export { createDeformation } from './field.js'

/** One displaced mesh around a group-space focus, including its far ground.
 * Move and advance independently. A render never advances simulation time. */
export function createReactiveGround(options = {}) {
  if (options.sun) checkSun(options.sun)
  const field = createField(options, true)
  const { api, near, far, stride, radius, fadeStart, fadeEnd } = field
  const bed = new DataTexture(field.pixels, near.size, near.size, RGIntegerFormat, UnsignedIntType)
  // A CPU-only source view on the same pixels. The renderer can copy
  // rectangles from it without creating an intermediate GPU texture.
  const source = new DataTexture(field.pixels, near.size, near.size, RGIntegerFormat, UnsignedIntType)
  const region = new Box2()
  const apron = new DataTexture(far.data, far.size, far.size, RedFormat, FloatType)
  const trail = new DataTexture(field.history.ink, near.size, near.size, RedFormat)
  trail.magFilter = trail.minFilter = LinearFilter
  trail.wrapS = trail.wrapT = RepeatWrapping
  const grains = grainMap(options.seed ?? 815)
  const uniforms = Object.assign(UniformsUtils.merge([UniformsLib.lights, UniformsLib.fog]), {
    bed: { value: bed }, apron: { value: apron }, grains: { value: grains }, trail: { value: trail },
    cell: { value: near.cell }, stride: { value: stride }, resolution: { value: near.size },
    anchor: { value: new Vector2() }, focus: { value: new Vector2() },
    fadeRange: { value: new Vector2(fadeStart, fadeEnd) }, thickness: { value: api.depth },
    soil: { value: ['snow', 'mud', 'sand', 'wetSand'].indexOf(api.material) },
    debugView: { value: 0 }
  })
  const group = new Group()
  const light = groundLighting(group, uniforms, options.light, new Vector3(-.65, .65, -.38),
    [1.13, 1.04, .91], [.26, .39, .58])
  const material = new ShaderMaterial({
    uniforms, defines: light.defines, lights: true, fog: true, vertexShader: vertex, fragmentShader: fragment
  })
  const mesh = new Mesh(reactiveMesh(radius, stride, far.size / 2 - 2), material)
  group.name = 'grounds-reactive'; mesh.name = 'grounds-' + api.material
  mesh.frustumCulled = false; mesh.receiveShadow = true; group.add(mesh)

  const crust = api.material === 'snow' || api.material === 'mud' ? makeCrust(field, material, options.seed ?? 815) : null
  if (crust) { group.add(crust.mesh); crust.mesh.onBeforeRender = beforeRender }
  let last = -1, outer = -1, history = -1, disposed = false, canvas = null
  let resident = null, version = -1
  function copy(x, y, endX, endY) {
    region.min.set(x, y); region.max.set(endX, endY)
    resident.copyTextureToTexture(source, bed, region, region.min)
  }
  function sync() {
    if (disposed || last === api.stats.revision) return
    last = api.stats.revision
    uniforms.focus.value.set(near.x, near.z)
    if (!resident) bed.needsUpdate = true
    crust?.update()
    if (history !== field.history.revision) {
      history = field.history.revision
      trail.needsUpdate = true
    }
    if (outer !== far.revision) {
      outer = far.revision
      uniforms.anchor.value.set(far.x * stride, far.z * stride)
      apron.needsUpdate = true
    }
  }
  const view = new Vector3()
  function update(camera) {
    light.orient()
    if (camera) {
      if (camera.getWorldPosition) camera.getWorldPosition(view)
      else view.copy(camera.position)
      group.worldToLocal(view)
      api.move(view.x, view.z)
    }
    sync()
  }
  const { setSun } = light
  if (options.sun) setSun(options.sun)
  function releaseBuffers() {
    // Drop the renderer bindings while they still belong to this context.
    // The CPU field, geometry arrays and grain pixels survive restoration.
    mesh.geometry.dispose(); crust?.dispose(); material.dispose()
    resident = null; version = -1
    bed.dispose(); source.dispose(); apron.dispose(); grains.dispose(); trail.dispose()
  }
  function beforeRender(renderer, scene, camera) {
    if (disposed) return
    light.prepare(renderer, scene, camera)
    const next = renderer?.domElement
    if (canvas !== next && next?.addEventListener) {
      canvas?.removeEventListener('webglcontextlost', releaseBuffers)
      canvas = next
      canvas.addEventListener('webglcontextlost', releaseBuffers)
    }
    sync()
    if (!renderer?.copyTextureToTexture) return
    // First draw, context restoration, or a switch to another renderer.
    if (resident !== renderer) { resident = renderer; bed.needsUpdate = true }
    if (version !== bed.version) field.dirty.clear()
    else if (!field.dirty.upload(copy)) bed.needsUpdate = true
    version = bed.version
  }
  mesh.onBeforeRender = beforeRender
  sync()
  const release = api.dispose
  function dispose() {
    if (disposed) return
    disposed = true; release()
    canvas?.removeEventListener('webglcontextlost', releaseBuffers)
    canvas = null
    group.removeFromParent(); group.clear()
    releaseBuffers()
  }
  return Object.assign(api, { group, mesh, uniforms, setSun, update, dispose })
}
