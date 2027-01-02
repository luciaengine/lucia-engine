import {
  Break, Continue, Fn, If, Loop, cameraViewMatrix, clamp, cos, diffuseColor, dot, float, floor,
  fwidth, ivec2, length, materialRoughness, max, mix, modelWorldMatrix, normalLocal,
  normalWorldGeometry, positionLocal, positionView, positionWorld, reference, smoothstep,
  texture, textureLoad, uniform, uniformArray, varyingProperty, vec2, vec3, vec4,
} from 'three/tsl'
import { mudLife, snowLife, waterLife } from '../imprints.js'
import { maxRings } from '../rings.js'
import { side, stride } from './field.js'

// Translation of applyImprintFilm. Keep the denominator safe on bare pixels,
// including backends that evaluate both operands of a select.
export function imprintFilmNode(colour, roughness, ink, seconds, surfaceWet, opacity) {
  const load = dot(ink.rgb, vec3(1))
  const age = clamp(ink.a.div(max(load, .006)).oneMinus().add(float(seconds).div(mudLife)), 0, 1)
  const scale = vec3(+(mudLife / waterLife).toFixed(6), 1, +(mudLife / snowLife).toFixed(6))
  const fade = max(vec3(0), scale.mul(age).oneMinus())
  const marks = ink.rgb.mul(fade).mul(load.greaterThan(.006).select(opacity, 0))
  const damp = max(float(surfaceWet), smoothstep(0, .32, age).oneMinus())
  const paste = marks.g.mul(marks.g.mul(-.72).add(1.72))
  const silt = mix(vec3(.132, .073, .028), vec3(.041, .019, .008), damp)
  const wet = vec3(colour).mul(marks.r.mul(.56).oneMinus())
  const dry = float(roughness)
  const polished = mix(dry, max(.105, dry.mul(.28)), marks.r)
  return {
    colour: mix(mix(wet, silt, paste), vec3(.601, .644, .649), marks.b.mul(.91)),
    roughness: mix(mix(polished, damp.mul(-.46).add(.81), paste), .77, marks.b),
    height: paste.mul(.0023).add(marks.b.mul(.0047)),
  }
}

// Zero samplers, two small padded uniform buffers and one live count.
// The host supplies the same borrowed records as impulseNormals.
export function contactWaveNode(uniforms, at, up, pixel) {
  const count = reference('value', 'int', uniforms.impactCount)
  const impacts = uniformArray(uniforms.impacts.value, 'vec4')
  const radii = uniformArray(uniforms.impactRadius.value, 'float')
  return Fn(() => {
    const result = vec4(0).toVar()
    const filter = smoothstep(.004, .035, pixel).oneMinus().toVar()
    Loop(maxRings, ({ i }) => {
      If(i.greaterThanEqual(count), () => { Break() })
      const hit = impacts.element(i)
      const delta = at.sub(hit.xyz)
      If(dot(delta, delta).greaterThan(.41), () => { Continue() })
      const tangent = delta.sub(up.mul(dot(delta, up)))
      const r = length(tangent), u = radii.element(i).sub(r)
      If(u.lessThan(-.043).or(u.greaterThan(.21)), () => { Continue() })
      const amp = hit.w.mul(filter)
      const phase = u.mul(90)
      const packet = smoothstep(-.043, -.004, u).mul(smoothstep(0, .21, u).oneMinus())
      const pulse = packet.mul(amp)
      const slope = tangent.mul(cos(phase).mul(pulse).mul(.196).div(max(.023, r)))
      result.addAssign(vec4(slope, pulse.mul(cos(phase.sub(1.6)).mul(.3).add(.31))))
    })
    return result
  })()
}

// Sample each page with its own clock, including the shared border texels.
// Explicit LOD works in both stages. A nearest load of the stamp time avoids
// filtering unrelated ages or interpolating across a carry between bytes.
export function sampleImprintNode(field, at) {
  const { x, z, rate, edge, texture: map, traceDuration } = field
  const { width, height } = map.image, span = width / 2
  const grid = at.sub(vec2(x, z)).mul(rate).add(.5)
  const inside = grid.x.greaterThanEqual(0).and(grid.y.greaterThanEqual(0))
    .and(grid.x.lessThanEqual(edge - 1)).and(grid.y.lessThanEqual(edge - 1))
  const bounded = clamp(grid, vec2(0), vec2(edge - 1))
  const page = floor(bounded.div(stride)).min(span / side - 1)
  const uv = bounded.add(page).add(.5).div(vec2(width, height))
  const atlas = texture(map)
  const mask = inside.select(1, 0)
  const dent = atlas.sample(uv).level(0).mul(mask)
  const ink = atlas.sample(uv.add(vec2(.5, 0))).level(0).mul(mask)
  const stamp = textureLoad(map, ivec2(page.add(vec2(0, span)))).mul(255).round()
  const clock = uniform(field.clock)
  const high = clock.x.sub(dot(stamp.rg, vec2(256, 1)))
  const low = clock.y.sub(dot(stamp.ba, vec2(1, 1 / 256)))
  const seconds = max(0, high.mul(256).add(low))
  const remaining = max(vec2(0), dent.ba.sub(dent.rg.mul(seconds.div(traceDuration))))
  return { ink, seconds, trough: remaining.x, lip: remaining.y }
}

function relief(sample, wet, amount, depth, rim) {
  const film = imprintFilmNode(vec3(0), 0, sample.ink, sample.seconds, wet, amount)
  return sample.lip.mul(rim).sub(sample.trough.mul(depth)).add(film.height)
}

// Reconstruct the derivative in metres in the host's tangent plane. Retain
// its shading normal, even on a tilted chart or under a mirrored projection.
export function perturb(base, height) {
  const dx = positionView.dFdx(), dy = positionView.dFdy()
  const a = dy.cross(base), b = base.cross(dx), det = dot(dx, a)
  const grad = a.mul(height.dFdx()).add(b.mul(height.dFdy()))
  return base.sub(grad.mul(det.sign().div(max(det.abs(), 1e-12)))).normalize()
}

const attached = new WeakSet()

// Apply after the host has assembled diffuseColor and its PBR inputs. A
// GroundsJS surface may write to *properties* in setupDiffuseColor, so never
// replace these properties while the host is assigning its layer outputs.
export function attachImprints(material, {
  field, waves, chart, up = normalWorldGeometry, surfaceWet = 0, water = 0, opacity = 1,
  depth = .03, rim = .009, displace = true,
} = {}) {
  if (!material?.isNodeMaterial || material.vertexNode || !field || attached.has(material))
    throw TypeError('Expected an unattached node ground and an imprint field')
  const custom = material.fragmentNode
  if (!custom && !material.isMeshStandardNodeMaterial)
    throw TypeError('Expected a standard node ground or a custom radiance fragment')
  if (custom && waves) throw TypeError('Supply contactWaveNode within custom lighting')
  const amount = float(opacity).mul(float(water).oneMinus())
  const position = material.positionNode, roughness = material.roughnessNode
  const variants = material.setupVariants, normal = material.setupNormal
  const key = material.customProgramCacheKey
  const hooks = custom ? ['customProgramCacheKey'] : ['customProgramCacheKey', 'setupNormal', 'setupVariants']
  const own = hooks.map(name => Object.getOwnPropertyDescriptor(material, name))
  const move = displace && !custom
  let at = chart ?? positionWorld.xz
  if (move) {
    // Capture the chart BEFORE displacement. The same coordinates drive the
    // vertex and fragment even when the initial normal isn't vertical.
    at = varyingProperty('vec2')
    material.positionNode = Fn(() => {
      const base = position ?? positionLocal
      at.assign(chart ?? modelWorldMatrix.mul(vec4(base, 1)).xz)
      const sample = sampleImprintNode(field, at)
      return base.add(normalLocal.normalize().mul(relief(sample, surfaceWet, amount, depth, rim)))
    })()
  }
  const sample = sampleImprintNode(field, at)
  if (custom) {
    // A reactive bed already owns its height, normal, lighting and wetness.
    // Composite only transferred pigment into its linear radiance.
    const film = imprintFilmNode(custom.rgb, 1, sample.ink, sample.seconds, surfaceWet, amount)
    material.fragmentNode = vec4(film.colour, custom.a)
  } else {
    // With displacement off a plain standard host might expose no node
    // properties. Keep its default roughness node visible to Three's material
    // observer so it refreshes the clock and waves on an otherwise static mesh.
    if (!move && !roughness) material.roughnessNode = materialRoughness
    const tint = sample.trough.mul(.55).oneMinus().mul(sample.lip.mul(.25).add(1))
    const height = relief(sample, surfaceWet, amount, depth, rim)
    const ring = waves && contactWaveNode(waves, positionWorld, up, fwidth(at.x))
    material.setupVariants = function (builder) {
      const input = this.roughnessNode
      const film = imprintFilmNode(diffuseColor.rgb.mul(tint), input ?? materialRoughness,
        sample.ink, sample.seconds, surfaceWet, amount)
      diffuseColor.rgb.assign(film.colour)
      this.roughnessNode = film.roughness
      try { return variants.call(this, builder) }
      finally { this.roughnessNode = input }
    }
    material.setupNormal = function (builder) {
      const base = perturb(normal.call(this, builder), height)
      if (!ring) return base
      const slope = cameraViewMatrix.mul(vec4(ring.xyz, 0)).xyz
      return base.sub(slope.mul(float(water).mul(6))).normalize()
    }
  }
  material.customProgramCacheKey = function () {
    return key.call(this) + ':treadmarks:' + this.id + ':' + this.version
  }
  attached.add(material)
  material.needsUpdate = true
  let active = true
  return function detach() {
    if (!active) return
    active = false
    attached.delete(material)
    if (move) material.positionNode = position
    if (custom) material.fragmentNode = custom
    else if (!move && !roughness && material.roughnessNode === materialRoughness) material.roughnessNode = roughness
    for (let i = 0; i < hooks.length; ++i) {
      if (own[i]) Object.defineProperty(material, hooks[i], own[i])
      else delete material[hooks[i]]
    }
    material.needsUpdate = true
  }
}
