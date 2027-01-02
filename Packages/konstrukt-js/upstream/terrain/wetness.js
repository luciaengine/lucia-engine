import {
  Box3,
  DataTexture,
  Matrix4,
  LinearFilter,
  NoColorSpace,
  RGBAFormat,
  UnsignedByteType,
  Vector3
} from 'three'
import { surveyInverse, updateSurveyWorld } from '../rigid.js'

const DEFAULT_BAND = 0.23
const FIELD_STEP = 0.105
const MAX_FIELD_SAMPLES = 65536
const MAX_FIELD_SIDE = 512
const EMPTY_BYTES = new Uint8Array([0, 0, 0, 255])

function validateWaterAt(waterAt) {
  if (Number.isFinite(waterAt) || typeof waterAt === 'function') return
  throw new TypeError('waterAt must be a finite water level or an (x, z) function.')
}

function validateOptions(options) {
  if (options == null || typeof options !== 'object' || Array.isArray(options)) {
    throw new TypeError('options must be an object.')
  }
  const band = options.band ?? DEFAULT_BAND
  const strength = options.strength ?? 1
  if (!Number.isFinite(band) || band < 0) {
    throw new RangeError('band must be finite and non-negative.')
  }
  if (!Number.isFinite(strength) || strength < 0 || strength > 1) {
    throw new RangeError('strength must be between 0 and 1.')
  }
  return { band, strength }
}

function makeTexture(data, width, height, name) {
  const texture = new DataTexture(data, width, height, RGBAFormat, UnsignedByteType)
  texture.name = name
  texture.colorSpace = NoColorSpace
  texture.magFilter = LinearFilter
  texture.minFilter = LinearFilter
  texture.generateMipmaps = false
  texture.unpackAlignment = 1
  texture.needsUpdate = true
  return texture
}

function localBoundsFor(geometry) {
  const position = geometry?.getAttribute?.('position')
  const bounds = new Box3().makeEmpty()
  if (!position || position.count === 0) return bounds

  const point = new Vector3()
  for (let i = 0; i < position.count; i++) {
    point.set(position.getX(i), position.getY(i), position.getZ(i))
    bounds.expandByPoint(point)
  }
  return bounds
}

function validBounds(bounds) {
  return !bounds.isEmpty() && [
    bounds.min.x, bounds.min.y, bounds.min.z,
    bounds.max.x, bounds.max.y, bounds.max.z
  ].every(Number.isFinite)
}

// The boxes of the drawn geometries, each moved by its batch matrix. A batch has no public list of its live ids.
function batchBounds(mesh, matrix, bounds) {
  const box = new Box3(), batch = new Matrix4()
  for (let id = 0, left = mesh.instanceCount; left > 0 && id < mesh.maxInstanceCount; id++) {
    let geometry
    try { geometry = mesh.getGeometryIdAt(id) } catch { continue } // a deleted instance
    left--
    mesh.getMatrixAt(id, batch)
    if (mesh.getBoundingBoxAt(geometry, box)) bounds.union(box.applyMatrix4(batch.premultiply(matrix)))
  }
}

function surveyBoundsFor(mesh, localBounds, worldToLocal) {
  const bounds = new Box3().makeEmpty()
  const matrix = worldToLocal ? new Matrix4().multiplyMatrices(worldToLocal, mesh.matrixWorld) : mesh.matrixWorld
  if (mesh.isBatchedMesh) batchBounds(mesh, matrix, bounds)
  else if (validBounds(localBounds)) {
    if (mesh.isInstancedMesh && mesh.count > 0) {
      const instance = new Matrix4()
      const worldInstance = new Matrix4()
      for (let i = 0; i < mesh.count; i++) {
        mesh.getMatrixAt(i, instance)
        worldInstance.multiplyMatrices(matrix, instance)
        bounds.union(localBounds.clone().applyMatrix4(worldInstance))
      }
    } else {
      bounds.copy(localBounds).applyMatrix4(matrix)
    }
  }

  if (!validBounds(bounds)) {
    _worldPoint.setFromMatrixPosition(matrix)
    bounds.set(_worldPoint.clone().addScalar(-0.05), _worldPoint.clone().addScalar(0.05))
  }

  // Flat or line-like meshes still need a non-zero texture domain. A small
  // symmetric margin keeps the callback centred on the member.
  for (const axis of ['x', 'z']) {
    if (bounds.max[axis] - bounds.min[axis] < 1e-4) {
      bounds.min[axis] -= 0.05
      bounds.max[axis] += 0.05
    }
  }
  if (bounds.max.y - bounds.min.y < 1e-4) {
    bounds.min.y -= 0.05
    bounds.max.y += 0.05
  }
  return bounds
}

const _worldPoint = new Vector3()

function gridSize(extent) {
  // Two end samples smear a shoreline across the entire face of a narrow
  // member. Preserve at least eight cells across a post or thin rail.
  return Math.min(MAX_FIELD_SIDE, Math.max(9, Math.ceil(extent / FIELD_STEP) + 1))
}

function sampleField(meshState, waterAt, band) {
  const { geometry } = meshState.mesh, position = geometry?.getAttribute?.('position'), version = position?.version ?? position?.data?.version
  if (meshState.boundsOf !== geometry || meshState.boundsVersion !== version) {
    meshState.localBounds = localBoundsFor(geometry)
    meshState.boundsOf = geometry
    meshState.boundsVersion = version
  }
  const bounds = surveyBoundsFor(meshState.mesh, meshState.localBounds, meshState.worldToLocal)
  let width = gridSize(bounds.max.x - bounds.min.x)
  let height = gridSize(bounds.max.z - bounds.min.z)
  if (width * height > MAX_FIELD_SAMPLES) {
    const scale = Math.sqrt(MAX_FIELD_SAMPLES / (width * height))
    width = Math.max(2, Math.floor(width * scale))
    height = Math.max(2, Math.floor(height * scale))
    while (width * height > MAX_FIELD_SAMPLES) {
      if (width >= height) width--
      else height--
    }
  }

  // Extend the encoded range past both dry and saturated limits so clamping
  // a far-away water value cannot turn a dry surface into a wet one (or vice
  // versa). The shader only needs exact heights within the damp band.
  const yPad = Math.max(0.1, band * 0.5)
  const minY = bounds.min.y - band - yPad
  const maxY = bounds.max.y + band + yPad
  const heightRange = maxY - minY
  const data = new Uint8Array(width * height * 4)

  for (let j = 0; j < height; j++) {
    const z = bounds.min.z + (bounds.max.z - bounds.min.z) * j / (height - 1)
    for (let i = 0; i < width; i++) {
      const x = bounds.min.x + (bounds.max.x - bounds.min.x) * i / (width - 1)
      const waterY = waterAt(x, z)
      if (waterY !== null && !Number.isFinite(waterY)) {
        throw new TypeError('waterAt must return a finite height or null.')
      }
      const valid = waterY !== null
      const clampedY = valid ? Math.min(maxY, Math.max(minY, waterY)) : minY
      const encoded = valid
        ? Math.round((clampedY - minY) / heightRange * 65535)
        : 0
      const offset = (j * width + i) * 4
      data[offset] = encoded >>> 8
      data[offset + 1] = encoded & 255
      data[offset + 2] = valid ? 255 : 0
      data[offset + 3] = 255
    }
  }

  return {
    data,
    width,
    height,
    bounds: new Float32Array([
      bounds.min.x,
      bounds.min.z,
      bounds.max.x - bounds.min.x,
      bounds.max.z - bounds.min.z
    ]),
    heightRange: new Float32Array([minY, maxY])
  }
}

function createEmptyTexture() {
  return makeTexture(EMPTY_BYTES, 1, 1, 'KonstruktJS wetness: empty field')
}

const vertexWetness = `
varying vec3 vKJSWetWorldPosition;
#ifdef KJS_WET_LOCAL
uniform mat4 uKJSWetModelToLocal;
#endif
`

const fragmentWetness = `
varying vec3 vKJSWetWorldPosition;
uniform float uKJSWetMode;
uniform float uKJSWetLevel;
uniform float uKJSWetBand;
uniform float uKJSWetStrength;
uniform sampler2D uKJSWetField;
uniform vec4 uKJSWetBounds;
uniform vec2 uKJSWetSize;
uniform vec2 uKJSWetHeightRange;

vec2 kjsWetFieldCell(vec3 worldPosition) {
  if (uKJSWetMode < 0.5) return vec2(uKJSWetLevel, 1.0);
  vec2 uv = clamp((worldPosition.xz - uKJSWetBounds.xy) / uKJSWetBounds.zw, 0.0, 1.0);
  // Invalid texels store zero in both bytes. Undo their bilinear weight
  // before decoding, so a dry cell never drags down its wet neighbour.
  vec2 at = (uv * (uKJSWetSize - 1.0) + 0.5) / uKJSWetSize;
  vec3 cell = texture2D(uKJSWetField, at).rgb;
  float height = (cell.r * 256.0 + cell.g) / (257.0 * max(cell.b, 0.000001));
  return vec2(mix(uKJSWetHeightRange.x, uKJSWetHeightRange.y, height), cell.b);
}

float kjsWetness(vec3 worldPosition) {
  vec2 water = kjsWetFieldCell(worldPosition);
  float distanceAboveWater = worldPosition.y - water.x;
  float transition = max(uKJSWetBand, 0.000001);
  float damp = 1.0 - smoothstep(0.0, transition, distanceAboveWater);
  return clamp(damp * water.y * uKJSWetStrength, 0.0, 1.0);
}
`

function replaceShaderChunk(source, chunk, replacement, label) {
  const index = source.indexOf(chunk)
  if (index < 0) throw new Error(`KonstruktJS wetness could not patch ${label}.`)
  return source.slice(0, index) + replacement + source.slice(index + chunk.length)
}

function patchMaterial(material, uniforms) {
  const local = !!uniforms.uKJSWetModelToLocal
  if (local) material.defines = { ...material.defines, KJS_WET_LOCAL: 1 }
  const previousCompile = material.onBeforeCompile
  // The Three.js default derives its key from this.onBeforeCompile. Capture
  // it before wrapping so two different host shaders cannot share a program.
  const previousCacheKey = material.customProgramCacheKey()
  material.onBeforeCompile = function (shader, renderer) {
    if (previousCompile) previousCompile.call(this, shader, renderer)
    shader.vertexShader = replaceShaderChunk(
      shader.vertexShader,
      '#include <common>',
      '#include <common>\n' + vertexWetness,
      'the vertex common chunk'
    )
    shader.vertexShader = replaceShaderChunk(
      shader.vertexShader,
      '#include <worldpos_vertex>',
      `#include <worldpos_vertex>
vec4 kjsWetWorldPosition = vec4(transformed, 1.0);
#ifdef USE_BATCHING
kjsWetWorldPosition = batchingMatrix * kjsWetWorldPosition;
#endif
#ifdef USE_INSTANCING
kjsWetWorldPosition = instanceMatrix * kjsWetWorldPosition;
#endif
#ifdef KJS_WET_LOCAL
kjsWetWorldPosition = uKJSWetModelToLocal * kjsWetWorldPosition;
#else
kjsWetWorldPosition = modelMatrix * kjsWetWorldPosition;
#endif
vKJSWetWorldPosition = kjsWetWorldPosition.xyz;`,
      'the world-position chunk'
    )
    shader.fragmentShader = replaceShaderChunk(
      shader.fragmentShader,
      '#include <common>',
      '#include <common>\n' + fragmentWetness,
      'the fragment common chunk'
    )
    shader.fragmentShader = replaceShaderChunk(
      shader.fragmentShader,
      '#include <color_fragment>',
      '#include <color_fragment>\nfloat kjsWetFactor = kjsWetness(vKJSWetWorldPosition);\ndiffuseColor.rgb *= 1.0 - 0.24 * kjsWetFactor;',
      'the color chunk'
    )
    shader.fragmentShader = replaceShaderChunk(
      shader.fragmentShader,
      '#include <roughnessmap_fragment>',
      '#include <roughnessmap_fragment>\nroughnessFactor = mix(roughnessFactor, max(0.14, roughnessFactor * 0.68), kjsWetFactor);',
      'the roughness chunk'
    )
    Object.assign(shader.uniforms, uniforms)
  }
  material.customProgramCacheKey = () => previousCacheKey + '|konstruktjs-wetness-v1' + (local ? '-local' : '')
  material.needsUpdate = true
  return material
}

function createUniforms(band, strength, emptyTexture, initialWaterAt) {
  return {
    uKJSWetMode: { value: typeof initialWaterAt === 'function' ? 1 : 0 },
    uKJSWetLevel: { value: Number.isFinite(initialWaterAt) ? initialWaterAt : 0 },
    uKJSWetBand: { value: band },
    uKJSWetStrength: { value: strength },
    uKJSWetField: { value: emptyTexture },
    uKJSWetBounds: { value: new Float32Array([0, 0, 1, 1]) },
    uKJSWetSize: { value: new Float32Array([1, 1]) },
    uKJSWetHeightRange: { value: new Float32Array([0, 1]) }
  }
}

// Materials that already carry the shader part. Its uniforms fit once into a program.
const wetMaterials = new WeakSet()

/**
 * Darken standard-material surfaces near a water surface in the survey frame.
 * Numeric levels are uniform-only. Callback fields are sampled over each
 * mesh's transformed bounds and smoothly filtered per fragment.
 * A mesh takes one wetness at a time: update it, or dispose it before the next.
 */
export function createWetness(root, waterAt, options = {}) {
  return installWetness(root, waterAt, options, (source, uniforms, _listeners, toLocal) => {
    const clone = source.clone()
    // Three.js Material.copy omits function properties.
    clone.onBeforeCompile = source.onBeforeCompile
    clone.customProgramCacheKey = source.customProgramCacheKey
    const render = source.onBeforeRender
    clone.onBeforeRender = !toLocal ? render : function (renderer, scene, camera, geometry, object, group) {
      render.call(this, renderer, scene, camera, geometry, object, group)
      toLocal(object)
    }
    return patchMaterial(clone, uniforms)
  })
}

export function installWetness(root, waterAt, options, decorate) {
  if (!root?.isObject3D || typeof root.traverse !== 'function') {
    throw new TypeError('root must be a Three.js Object3D.')
  }
  validateWaterAt(waterAt)
  const { band, strength } = validateOptions(options)
  const worldToLocal = surveyInverse(options.localToWorld)

  updateSurveyWorld(root)
  const meshStates = []
  root.traverse(object => {
    if (!object.isMesh) return
    const originalMaterial = object.material
    const sourceMaterials = Array.isArray(originalMaterial) ? originalMaterial : [originalMaterial]
    if (!sourceMaterials.some(material => material?.isMeshStandardMaterial)) return
    meshStates.push({
      mesh: object,
      originalMaterial,
      sourceMaterials,
      localBounds: null, worldToLocal,
      uniforms: null,
      clones: [], sync: [],
      installedMaterial: null,
      fieldTexture: null
    })
  })
  if (meshStates.length === 0) {
    throw new TypeError('root must contain at least one MeshStandardMaterial or MeshPhysicalMaterial.')
  }

  const initialFields = typeof waterAt === 'function'
    ? meshStates.map(state => sampleField(state, waterAt, band))
    : null
  const emptyTexture = createEmptyTexture()
  const stagedTextures = []
  const installed = []
  let disposed = false

  try {
    for (let i = 0; i < meshStates.length; i++) {
      const state = meshStates[i]
      state.uniforms = createUniforms(band, strength, emptyTexture, waterAt)
      // Cancel the scene origin in double precision before the vertex shader.
      // A 6 cm member at planet radius can fit inside a single Float32 step.
      let toLocal
      if (worldToLocal) {
        const matrix = new Matrix4()
        toLocal = mesh => matrix.multiplyMatrices(worldToLocal, mesh.matrixWorld)
        state.uniforms.uKJSWetModelToLocal = { value: toLocal(state.mesh) }
      }
      if (initialFields) {
        const field = initialFields[i]
        const texture = makeTexture(field.data, field.width, field.height, 'KonstruktJS wetness: ' + state.mesh.name)
        state.fieldTexture = texture
        state.uniforms.uKJSWetField.value = texture
        state.uniforms.uKJSWetBounds.value.set(field.bounds)
        state.uniforms.uKJSWetSize.value.set([field.width, field.height])
        state.uniforms.uKJSWetHeightRange.value.set(field.heightRange)
        stagedTextures.push(texture)
      }
      const patchedMaterials = state.sourceMaterials.map(source => {
        if (!source?.isMeshStandardMaterial) return source
        // Both renderer paths refuse a second set on the same material.
        if (wetMaterials.has(source)) throw new Error('A mesh of root already has wetness. Update it, or dispose it first.')
        const clone = decorate(source, state.uniforms, state.sync, toLocal)
        wetMaterials.add(clone)
        state.clones.push(clone)
        return clone
      })
      state.installedMaterial = Array.isArray(state.originalMaterial) ? patchedMaterials : patchedMaterials[0]
      state.mesh.material = state.installedMaterial
      installed.push(state)
    }
  } catch (error) {
    for (const state of installed) state.mesh.material = state.originalMaterial
    for (const state of meshStates) for (const clone of state.clones) clone.dispose()
    for (const texture of stagedTextures) texture.dispose()
    emptyTexture.dispose()
    throw error
  }

  let currentWaterAt = waterAt

  function update(nextWaterAt) {
    if (disposed) throw new Error('Cannot update disposed wetness.')
    if (nextWaterAt === undefined) nextWaterAt = currentWaterAt
    validateWaterAt(nextWaterAt)

    if (typeof nextWaterAt === 'number') {
      for (const state of meshStates) {
        state.uniforms.uKJSWetMode.value = 0
        state.uniforms.uKJSWetLevel.value = nextWaterAt
        state.uniforms.uKJSWetField.value = emptyTexture
        for(const sync of state.sync)sync()
        if (state.fieldTexture) {
          state.fieldTexture.dispose()
          state.fieldTexture = null
        }
      }
      currentWaterAt = nextWaterAt
      return api
    }

    // Sample all callback fields before changing any uniforms, so invalid
    // callback output cannot leave a partially updated group.
    updateSurveyWorld(root)
    const fields = meshStates.map(state => sampleField(state, nextWaterAt, band))
    const stagedTextures = []
    const newTextures = []
    try {
      for (let i = 0; i < meshStates.length; i++) {
        const state = meshStates[i]
        const field = fields[i]
        const reusable = state.fieldTexture &&
          state.fieldTexture.image.width === field.width &&
          state.fieldTexture.image.height === field.height
        const texture = reusable
          ? state.fieldTexture
          : makeTexture(field.data, field.width, field.height, 'KonstruktJS wetness: ' + state.mesh.name)
        if (!reusable) newTextures.push(texture)
        stagedTextures.push({ state, field, texture, reusable })
      }
    } catch (error) {
      for (const texture of newTextures) texture.dispose()
      throw error
    }

    for (const { state, field, texture, reusable } of stagedTextures) {
      const previous = state.fieldTexture
      if (reusable) texture.image.data.set(field.data)
      texture.needsUpdate = true
      state.uniforms.uKJSWetMode.value = 1
      state.uniforms.uKJSWetField.value = texture
      state.uniforms.uKJSWetBounds.value.set(field.bounds)
      state.uniforms.uKJSWetSize.value.set([field.width, field.height])
      state.uniforms.uKJSWetHeightRange.value.set(field.heightRange)
      state.fieldTexture = texture
      for(const sync of state.sync)sync()
      if (previous && previous !== texture) previous.dispose()
    }
    currentWaterAt = nextWaterAt
    return api
  }

  function dispose() {
    if (disposed) return
    disposed = true
    for (const state of meshStates) {
      if (state.mesh.material === state.installedMaterial) state.mesh.material = state.originalMaterial
      for (const clone of state.clones) clone.dispose()
      state.clones.length = 0
      if (state.fieldTexture) {
        state.fieldTexture.dispose()
        state.fieldTexture = null
      }
    }
    emptyTexture.dispose()
  }

  const api = { update, dispose }
  return api
}
