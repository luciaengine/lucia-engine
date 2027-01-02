import {
  clamp, diffuseColor, float, materialRoughness, max, mix, modelWorldMatrix, positionLocal, smoothstep, texture, uniform, varying, vec2, vec3, vec4,
} from 'three/tsl'
import { perturb } from './surface.js'

/**
 * Colour, roughness and height of a hard surface under its marks. `relief`
 * runs from 0 in a pore to 1 on top of a stone. Rubber and scratches stay on
 * the tops, soil and water fill the pores first.
 */
export function marksFilmNode(colour, roughness, marks, relief = 1) {
  const top = float(relief), pore = top.oneMinus()
  const rubber = smoothstep(.03, .62, marks.r.mul(1.24).sub(pore.mul(.86))).mul(.94)
  const soil = smoothstep(.04, .42, marks.g.mul(1.25).sub(top.mul(.2)))
  const water = smoothstep(.05, .26, marks.b.add(pore.mul(.1)).sub(.07))
  const cut = smoothstep(.08, .6, marks.a.mul(1.2).sub(pore.mul(.55)))
  // Dry silt is pale. The water it came with keeps it dark at first.
  const silt = mix(vec3(.245, .172, .104), vec3(.07, .041, .021), water)
  const dark = mix(vec3(colour), vec3(.0125, .0122, .0125), rubber)
  const open = mix(dark, vec3(.4, .395, .385), cut.mul(.88))
  const wet = mix(open, open.mul(open.add(.3)), water)
  return {
    colour: mix(wet, silt, soil),
    roughness: mix(mix(mix(float(roughness), .86, rubber), mix(.19, .05, pore), water), mix(.92, .42, water), soil),
    height: smoothstep(.1, .8, marks.g).mul(.0042).sub(cut.mul(.0011)),
    rubber, soil, water, cut,
  }
}

/**
 * The marks at a place on the receiver, in metres on the plane of the field.
 * Where the map ends, a coarser one in `far` takes over.
 */
export function sampleMarksNode(marks, at, far) {
  const uv = vec2(at.x.sub(marks.x - marks.width / 2).div(marks.width), at.y.div(marks.length))
  // A wandering map ends somewhere ahead. Old marks come up softly there.
  const span = uniform(marks.extent), soft = marks.loop ? 1.6 : .01
  const side = smoothstep(0, .004, uv.x).mul(smoothstep(1, .996, uv.x))
  const along = smoothstep(span.x, span.x.add(soft), at.y).mul(smoothstep(span.y, span.y.sub(.01), at.y))
  const seen = texture(marks.texture, uv).mul(side.mul(along))
  return far ? seen.add(sampleMarksNode(far, at).mul(along.oneMinus())) : seen
}

const attached = new WeakSet()

/**
 * Shows a field from `createSurfaceMarks` on any standard node material. A
 * `base` of the same four shares adds ground that is always wet or dirty.
 */
export function attachMarks(material, { marks, far, chart, relief = 1, bump = 1, base } = {}) {
  if (!material?.isMeshStandardNodeMaterial || !marks?.texture || far && !far.texture || attached.has(material))
    throw TypeError('Expected an unattached MeshStandardNodeMaterial and a field of marks')
  const at = chart ?? varying(modelWorldMatrix.mul(vec4(positionLocal, 1)).xz)
  const drawn = sampleMarksNode(marks, at, far), ink = base ? max(drawn, base) : drawn
  const hooks = ['setupVariants', 'setupNormal', 'customProgramCacheKey']
  const own = hooks.map(name => Object.getOwnPropertyDescriptor(material, name))
  const { setupVariants, setupNormal, customProgramCacheKey } = material
  material.setupVariants = function (builder) {
    const input = this.roughnessNode
    const film = marksFilmNode(diffuseColor.rgb, input ?? materialRoughness, ink, relief)
    diffuseColor.rgb.assign(film.colour)
    this.roughnessNode = clamp(film.roughness, .05, 1)
    try { return setupVariants.call(this, builder) } finally { this.roughnessNode = input }
  }
  material.setupNormal = function (builder) {
    const base = setupNormal.call(this, builder)
    return bump ? perturb(base, marksFilmNode(vec3(0), 1, ink, relief).height.mul(max(0, bump))) : base
  }
  material.customProgramCacheKey = function () { return customProgramCacheKey.call(this) + ':marks:' + this.id }
  attached.add(material)
  material.needsUpdate = true
  const detach = function () {
    if (!attached.delete(material)) return
    hooks.forEach((name, i) => own[i] ? Object.defineProperty(material, name, own[i]) : delete material[name])
    material.needsUpdate = true
  }
  detach.film = marksFilmNode(vec3(0), 1, ink, relief)
  return detach
}
