import { windUniforms, windShader } from './wind.js'
import * as T from 'three'

// Bone metadata survives the GLB/glTF round trip as node extras. The same
// motion code drives both native rigs and a GLTFLoader scene in bind space.
function describe(model) {
  const meshes = []
  model.traverse((node) => {
    if (node.isSkinnedMesh) meshes.push(node)
  })
  const skeleton = meshes[0]?.skeleton
  if (!skeleton) throw Error('Supply a TreeGen skeletal model.')
  const joints = skeleton.bones.map((bone, id) => {
    const meta = bone.userData.treegen
    if (!meta) throw Error('Missing TreeGen bone metadata.')
    const parent = skeleton.bones.indexOf(bone.parent)
    if (parent >= id) throw Error('Expected parent bones first.')
    const pivot = new T.Vector3().setFromMatrixPosition(skeleton.boneInverses[id].clone().invert())
    const tip = new T.Vector3().fromArray(meta.tip)
    const axis = tip.clone().sub(pivot).normalize()
    return { name: bone.name, parent, pivot, tip, axis, flex: meta.flex, phase: 2.39996 * id }
  })
  return { meshes, joints }
}

const tau = 2 * Math.PI,
  period = 6
const upright = new T.Vector3(0, 1, 0)
const wind = new T.Vector3(),
  bend = new T.Vector3(),
  rotation = new T.Quaternion()
function pose(joint, phase, strength, force) {
  const { axis, flex, phase: offset } = joint
  const gust = 0.48 + 0.29 * Math.sin(phase) + 0.17 * Math.sin(phase * 3 - 0.8)
  const flutter = 0.15 * Math.sin(phase * 5 + offset) + 0.09 * Math.sin(phase * 8 + offset * 0.7)
  bend.crossVectors(axis, wind).multiplyScalar((gust + flutter) * strength * flex * 0.16)
  // Motion along a horizontal limb also twists it around its long axis.
  bend.addScaledVector(axis, Math.sin(phase * 4 + offset) * flex * strength * 0.028)
  if (force) bend.add(force)
  const angle = bend.length()
  if (angle < 1e-8) return rotation.identity()
  return rotation.setFromAxisAngle(bend.multiplyScalar(1 / angle), Math.min(angle, 0.68))
}
function settings(strength, speed, direction) {
  if (
    !Number.isFinite(strength) ||
    strength < 0 ||
    strength > 2 ||
    !Number.isFinite(speed) ||
    speed < 0.1 ||
    speed > 4 ||
    !Number.isFinite(direction)
  )
    throw RangeError('Use wind strength 0–2, speed 0.1–4 and a direction in degrees.')
  const angle = T.MathUtils.degToRad(direction)
  return new T.Vector3(Math.cos(angle), 0, Math.sin(angle))
}

// Sample one unrotated instance at 120 phases. Duplicate the first frame
// at the loop boundary so quaternion interpolation has no visible seam.
export function createWindClip(model, { strength = 0.7, speed = 1, direction = 0 } = {}) {
  const { joints } = describe(model)
  wind.copy(settings(strength, speed, direction))
  const steps = 120
  const times = Float32Array.from({ length: steps + 1 }, (_, i) => (i * period) / (steps * speed))
  const tracks = []
  for (const joint of joints) {
    if (!joint.flex) continue
    const values = new Float32Array(4 * (steps + 1))
    for (let i = 0; i < steps; i++) pose(joint, (tau * i) / steps, strength).toArray(values, i * 4)
    values.set(values.subarray(0, 4), 4 * steps)
    tracks.push(new T.QuaternionKeyframeTrack(joint.name + '.quaternion', times, values))
  }
  return new T.AnimationClip('Wind', times[steps], tracks)
}

export const growthEasings = {
  smooth: (x) => x * x * (3 - 2 * x),
  steady: (x) => x,
  early: (x) => 1 - (1 - x) ** 2.2,
  late: (x) => x ** 2.2,
}
export const growthDefaults = Object.freeze({
  duration: 10,
  fps: 30,
  hold: 0.1,
  start: 0.02,
  end: 1,
  branchTime: 0.85,
  trunkFirst: 0.25,
  variation: 0.15,
  easing: 'smooth',
  back: false,
  seed: 1,
})
const growthRanges = {
  duration: [1, 120],
  fps: [5, 60],
  hold: [0, 0.8],
  start: [0.001, 0.9],
  end: [0.1, 1],
  branchTime: [0.2, 1],
  trunkFirst: [0, 1],
  variation: [0, 1],
}
function growthSettings(input) {
  const o = { ...growthDefaults }
  for (const key of Object.keys(o)) if (input[key] !== undefined) o[key] = input[key]
  for (const [key, [low, high]] of Object.entries(growthRanges))
    if (!Number.isFinite(o[key]) || o[key] < low || o[key] > high)
      throw RangeError('Invalid growth clip: ' + key)
  if (o.start >= o.end) throw RangeError('Invalid growth clip: start')
  if (!Object.hasOwn(growthEasings, o.easing)) throw RangeError('Invalid growth clip: easing')
  return o
}

// Every joint starts when growth reaches it along the wood, and no joint starts before
// its parent. Sizes are relative to the finished tree. A bone scale multiplies down the
// chain, so each one is divided by the size that its parent already has.
function growthPlan(joints, options) {
  const o = growthSettings(options),
    ease = growthEasings[o.easing]
  const births = new Float64Array(joints.length)
  for (const [i, { parent, pivot }] of joints.entries()) {
    if (parent < 0) continue
    births[i] = births[parent] + joints[parent].pivot.distanceTo(pivot)
  }
  const longest = Math.max(...births) || 1
  for (const [i, { parent, name }] of joints.entries()) {
    births[i] /= longest
    if (parent < 0) continue
    const branch = !/^(?:Trunk|Stem|Root)/.test(name)
    if (branch) births[i] = births[i] * (1 - o.trunkFirst * 0.5) + o.trunkFirst * 0.5
    const noise =
      Math.imul(Math.imul(i + 1, 0x9e3779b1) ^ Math.imul(o.seed + 1, 0x85ebca6b), 0xc2b2ae35) >>> 8
    births[i] += (o.variation * 0.3 * noise) / 2 ** 24
  }
  // The last branch starts halfway, so the crown keeps up with the trunk.
  const last = Math.max(...births) || 1
  for (const [i, { parent }] of joints.entries())
    births[i] = parent < 0 ? 0 : Math.max(births[parent], (births[i] / last) * 0.5)
  const growing = (1 - o.hold) * (o.back ? 0.5 : 1)
  const sizes = new Float64Array(joints.length)
  return {
    options: o,
    // Size of every joint relative to its parent, and how far the whole tree is, at a time from 0 to 1.
    at(time, out) {
      let u = Math.min(1, Math.max(0, time) / growing)
      if (o.back && time > growing + o.hold) u = Math.max(0, (1 - time) / growing)
      for (const [i, { parent }] of joints.entries()) {
        const x = Math.min(1, Math.max(0, (u - births[i]) / (o.branchTime * (1 - births[i]))))
        sizes[i] = o.start + (o.end - o.start) * ease(x)
        out[i] = parent < 0 ? sizes[i] : sizes[i] / sizes[parent]
      }
      return u
    },
  }
}

/** A clip that grows the tree from a seedling to the finished model. With `wind`, it
 * sways more and more and ends at the first frame of the wind clip with the same settings. */
export function createGrowthClip(model, options = {}) {
  const { joints } = describe(model),
    plan = growthPlan(joints, options),
    { duration, fps } = plan.options
  const steps = Math.max(2, Math.round(duration * fps))
  const times = Float32Array.from({ length: steps + 1 }, (_, i) => (i * duration) / steps)
  const scales = joints.map(() => new Float32Array(3 * (steps + 1)))
  const sway = options.wind && { strength: 0.7, speed: 1, direction: 0, ...options.wind }
  const turns = sway ? joints.map(() => new Float32Array(4 * (steps + 1))) : []
  if (sway) wind.copy(settings(sway.strength, sway.speed, sway.direction))
  const now = new Float64Array(joints.length)
  for (let f = 0; f <= steps; f++) {
    const u = plan.at(f / steps, now)
    for (const [i, values] of scales.entries()) values.fill(now[i], f * 3, f * 3 + 3)
    if (!sway) continue
    const phase = (tau * (times[f] - duration) * sway.speed) / period
    for (const [i, joint] of joints.entries())
      pose(joint, f === steps ? 0 : phase, sway.strength * u * u * (3 - 2 * u)).toArray(turns[i], f * 4)
  }
  const tracks = []
  for (const [i, joint] of joints.entries()) {
    tracks.push(new T.VectorKeyframeTrack(joint.name + '.scale', times, scales[i]))
    if (sway && joint.flex)
      tracks.push(new T.QuaternionKeyframeTrack(joint.name + '.quaternion', times, turns[i]))
  }
  return new T.AnimationClip('Growth', duration, tracks)
}

// One matrix texture for the whole batch. Mesh, shadow and point-light
// passes read the same instance row. A 4-column bone occupies 4 RGBA texels.
function skinShader(material, palette) {
  material.customProgramCacheKey = () => 'treegen-instanced-skin-v1'
  material.onBeforeCompile = (shader) => {
    shader.uniforms.treePose = { value: palette }
    shader.vertexShader = shader.vertexShader
      .replace(
        '#include <skinning_pars_vertex>',
        `
      uniform highp sampler2D treePose;
      attribute vec4 skinIndex;
      attribute vec4 skinWeight;
      mat4 jointMatrix(float index) {
        int x=4*int(index);
        return mat4(
          texelFetch(treePose,ivec2(x,gl_InstanceID),0),
          texelFetch(treePose,ivec2(x+1,gl_InstanceID),0),
          texelFetch(treePose,ivec2(x+2,gl_InstanceID),0),
          texelFetch(treePose,ivec2(x+3,gl_InstanceID),0)
        );
      }
    `,
      )
      .replace(
        '#include <skinbase_vertex>',
        `
      mat4 treeSkin=skinWeight.x*jointMatrix(skinIndex.x);
      if(skinWeight.y>0.) treeSkin+=skinWeight.y*jointMatrix(skinIndex.y);
      if(skinWeight.z>0.) treeSkin+=skinWeight.z*jointMatrix(skinIndex.z);
      if(skinWeight.w>0.) treeSkin+=skinWeight.w*jointMatrix(skinIndex.w);
    `,
      )
      .replace(
        '#include <skinnormal_vertex>',
        `
      objectNormal=mat3(treeSkin)*objectNormal;
      #ifdef USE_TANGENT
        objectTangent=mat3(treeSkin)*objectTangent;
      #endif
    `,
      )
      .replace('#include <skinning_vertex>', 'transformed=(treeSkin*vec4(transformed,1.)).xyz;')
  }
  return material
}

// The caller retains the source model and its textures. Transforms are
// copied and should contain translation, rotation and positive uniform scale.
export function createSkinnedInstances(model, transforms) {
  const { meshes, joints } = describe(model)
  const count = transforms.length,
    bones = joints.length
  if (!Number.isInteger(count) || count < 1 || count > 2048)
    throw RangeError('Use 1–2048 transforms per batch.')
  const batch = new T.Group()
  const data = new Float32Array(16 * count * bones)
  const palette = new T.DataTexture(data, bones * 4, count, T.RGBAFormat, T.FloatType)
  batch.boneCount = bones
  batch.count = count
  batch.boneTexture = palette
  const matrices = transforms.map((m) => m.clone())
  const poseMatrices = joints.map(() => new T.Matrix4())
  const pushes = new Map()
  let clock = 0
  const world = new T.Matrix4(),
    local = new T.Matrix4(),
    shift = new T.Vector3()
  const a = new T.Vector3(),
    b = new T.Vector3(),
    closest = new T.Vector3()
  const line = new T.Line3(a, b)
  const leafMotion = windUniforms()
  for (const part of meshes) {
    const material = skinShader(part.material.clone(), palette)
    const draw = new T.InstancedMesh(part.geometry, material, count)
    draw.name = part.name
    draw.castShadow = draw.receiveShadow = true
    draw.customDepthMaterial = skinShader(
      new T.MeshDepthMaterial({ depthPacking: T.RGBADepthPacking }),
      palette,
    )
    draw.customDistanceMaterial = skinShader(new T.MeshDistanceMaterial(), palette)
    const attr = part.geometry.hasAttribute('wind')
      ? 'wind'
      : part.geometry.hasAttribute('_wind')
        ? '_wind'
        : null
    if (attr)
      for (const pass of [material, draw.customDepthMaterial, draw.customDistanceMaterial])
        windShader(pass, leafMotion, { value: 1 }, attr, false)
    matrices.forEach((m, i) => draw.setMatrixAt(i, m))
    batch.add(draw)
  }
  function instance(i) {
    if (!Number.isInteger(i) || i < 0 || i >= count) throw RangeError('Invalid instance')
    return matrices[i]
  }
  batch.setMatrixAt = (i, matrix) => {
    instance(i).copy(matrix)
    for (const mesh of batch.children) {
      mesh.setMatrixAt(i, matrix)
      mesh.instanceMatrix.needsUpdate = true
      mesh.boundingSphere = null
    }
  }
  function segment(i, j, start, end) {
    const { pivot, tip } = joints[j]
    local.fromArray(data, (bones * i + j) * 16).premultiply(world)
    start.copy(pivot).applyMatrix4(local)
    end.copy(tip).applyMatrix4(local)
  }
  batch.getSegmentAt = (i, j, start, end) => {
    if (!Number.isInteger(j) || j < 0 || j >= bones) throw RangeError('Invalid bone')
    batch.updateWorldMatrix(true, false)
    world.multiplyMatrices(batch.matrixWorld, instance(i))
    segment(i, j, start, end)
  }
  // Apply a world-space impulse only to branches close to the contact.
  // A damped sinusoid returns to rest independently of frame rate.
  batch.push = (i, point, impulse, radius) => {
    if (!Number.isFinite(point.lengthSq()) || !Number.isFinite(impulse.lengthSq()))
      throw RangeError('Expected finite contact vectors')
    if (!Number.isFinite(radius) || radius <= 0) throw RangeError('Expected a positive contact radius')
    batch.updateWorldMatrix(true, false)
    world.multiplyMatrices(batch.matrixWorld, instance(i))
    const force = impulse
      .clone()
      .transformDirection(world.clone().invert())
      .multiplyScalar(impulse.length())
    let hits = 0
    for (let j = 1; j < bones; j++) {
      const joint = joints[j]
      segment(i, j, a, b)
      if (a.distanceToSquared(b) < 1e-12) closest.copy(a)
      else line.closestPointToPoint(point, true, closest)
      const falloff = 1 - closest.distanceTo(point) / radius
      if (falloff <= 0 || !joint.flex) continue
      const id = i * bones + j
      const torque = new T.Vector3().crossVectors(joint.axis, force)
      if (torque.lengthSq() < 1e-8) torque.crossVectors(upright, force)
      torque.multiplyScalar(falloff * joint.flex)
      const prior = pushes.get(id)
      if (prior) torque.add(prior.offset)
      pushes.set(id, { time: clock, torque: torque.clampLength(0, 1), offset: torque.clone() })
      hits++
    }
    return hits
  }
  let growth = null
  const sizes = new Float64Array(bones).fill(1),
    grow = new T.Matrix4()
  // Show a moment of the growth clip, from 0 to 1. Without a time the trees are complete.
  batch.setGrowth = (time, options = {}) => {
    growth = time == null ? null : growthPlan(joints, options).at(time, sizes)
    if (growth === null) sizes.fill(1)
  }
  batch.updateWind = (seconds, strength = 0.7, { speed = 1, direction = 0, flutter = 1 } = {}) => {
    if (!Number.isFinite(seconds)) throw RangeError('Expected time in seconds')
    const breeze = settings(strength, speed, direction)
    if (growth !== null) strength *= growth * growth * (3 - 2 * growth)
    leafMotion.update(seconds, strength, { speed, direction, flutter })
    if (seconds < clock) pushes.clear()
    clock = seconds
    // Refresh after a group of setMatrixAt calls, retaining sway clearance.
    for (const mesh of batch.children)
      if (!mesh.boundingSphere) {
        mesh.computeBoundingSphere()
        mesh.boundingSphere.radius *= 1.35
      }
    batch.updateWorldMatrix(true, false)
    for (let i = 0; i < count; i++) {
      world.multiplyMatrices(batch.matrixWorld, matrices[i])
      const phase = (seconds * tau * speed) / period + i * 2.39996
      wind.copy(breeze).transformDirection(world.invert())
      for (let j = 0; j < bones; j++) {
        const joint = joints[j],
          id = i * bones + j
        let hit = pushes.get(id)
        if (hit) {
          const age = seconds - hit.time
          hit.offset.copy(hit.torque).multiplyScalar(Math.exp(-4 * age) * Math.cos(9 * age))
          if (age >= 2) {
            pushes.delete(id)
            hit = null
          }
        }
        const q = pose(joint, phase, strength, hit?.offset)
        const m = poseMatrices[j].makeRotationFromQuaternion(q)
        // Conjugate each local rotation by its bind-space pivot.
        if (growth !== null) m.multiply(grow.makeScale(sizes[j], sizes[j], sizes[j]))
        shift.copy(joint.pivot).multiplyScalar(sizes[j]).applyQuaternion(q).negate().add(joint.pivot)
        m.setPosition(shift)
        if (joint.parent >= 0) m.premultiply(poseMatrices[joint.parent])
        m.toArray(data, id * 16)
      }
    }
    palette.needsUpdate = true
  }
  batch.dispose = () => {
    palette.dispose()
    pushes.clear()
    for (const mesh of batch.children) {
      mesh.customDepthMaterial.dispose()
      mesh.customDistanceMaterial.dispose()
      mesh.material.dispose()
      mesh.dispose()
    }
    batch.clear()
  }
  batch.updateWind(0, 0)
  return batch
}
