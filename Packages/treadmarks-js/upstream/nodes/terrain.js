import { REVISION } from 'three'
import { MeshStandardNodeMaterial } from 'three/webgpu'
import {
  Fn, If, attribute, highpModelViewMatrix, cameraViewMatrix, clamp, cubeTexture, dFdx, dFdy, diffuseColor, dot, float, materialRoughness, max, mix,
  min, normalView, normalViewGeometry, normalWorldGeometry, positionViewDirection,
  positionLocal, reflect, smoothstep, texture, uniform, vec2, vec3, vec4,
} from 'three/tsl'
import { terrain, terrainStages, install } from '../terrain/tracks.js'
import { grainMaterial } from '../terrain/grain.js'
import { bindRegions } from './regions.js'
import { ringSlope } from './rings.js'

function attach(material, bed) {
  if (!material?.isMeshStandardNodeMaterial || material.fragmentNode || material.vertexNode)
    throw TypeError('Expected a standard node ground material')
  const variants = material.setupVariants, key = material.customProgramCacheKey
  const setup = material.setup, position = material.setupPositionView
  const normal = material.setupNormal, lighting = material.setupLighting
  const p = grainMaterial(bed)
  const state = attribute('tmBed', 'vec4'), press = state.x, depth = state.z
  const clay = bed.pools ? attribute('tmClay', 'vec2') : null
  const substrate = clay ? vec3(clay.x, 1, clay.y).normalize() : normalWorldGeometry
  const bedNormal = clay ? cameraViewMatrix.mul(vec4(substrate, 0)).xyz : normalViewGeometry
  const squared = substrate.mul(substrate)
  const wall = squared.y.oneMinus()
  const axis = squared.mul(squared).div(max(dot(squared, squared), .001))
  const source = p.mud ? positionLocal.sub(vec3(0, max(0, depth), 0)) : positionLocal
  const phase = uniform(p.phase), warp = uniform(p.warp)
  const point = source.mul(p.frequency).add(vec3(phase.x, 0, phase.y)), atlas = texture(p.map)
  const chart = p.leaves ? point.xz.add(positionLocal.zx.mul(vec2(3.12, 2.45)).add(warp).sin().mul(.026)) :
    p.sand ? point.xz.add(positionLocal.zx.mul(vec2(13.71, 19.8)).add(warp).sin().mul(.064)) : point.xz
  // Most of a trail is almost horizontal. Omit projections contributing
  // less than 0.2% combined. Compute gradients before non-uniform flow.
  const side = uv => Fn(() => {
    const dx = dFdx(uv).toVar(), dy = dFdy(uv).toVar()
    const value = vec4(.5).toVar()
    If(axis.y.lessThan(.998), () => { value.assign(atlas.sample(uv).grad(dx, dy)) })
    return value
  })()
  function project(p, top) {
    const x = side(p.zy), y = atlas.sample(top), z = side(p.xy)
    const value = x.mul(axis.x).add(y.mul(axis.y)).add(z.mul(axis.z))
    const gradient = vec3(0, x.g.sub(.5), x.r.sub(.5)).mul(axis.x)
      .add(vec3(y.r.sub(.5), 0, y.g.sub(.5)).mul(axis.y))
      .add(vec3(z.r.sub(.5), z.g.sub(.5), 0).mul(axis.z))
    return { value, gradient }
  }
  const { value: chip, gradient } = project(point, chart)
  let slope = gradient
  const moved = clamp(wall.add(state.y.abs().mul(2.1)), 0, 1)
  const water = p.mud ? smoothstep(.00004, .0046, depth) : depth
  let crack = chip.a.oneMinus().mul(max(0, moved.sub(press.mul(.85)))).mul(p.fracture).mul(water.oneMinus())
  let weight = wall.mul(.86).oneMinus().mul(p.host).mul(press.mul(.62).oneMinus())
  let moisture, band, seep, waterNormal
  const small = p.second ? point.mul(p.second).add(vec3(.34, .14, .71)).add(vec3(phase.z, 0, phase.w)) : null
  const pores = small && project(small, small.xz)
  const grit = pores?.value
  if (p.snow) {
    weight = weight.mul(smoothstep(.064, .46, wall).oneMinus())
    slope = slope.mul(wall.mul(-.39).add(.86)).add(pores.gradient.mul(wall.mul(.62).add(.64)))
  }
  if (p.mud) {
    band = bed.pools ? smoothstep(-.011, .0006, depth).mul(smoothstep(.046, .37, state.y)) : float(0)
    seep = smoothstep(-.19, .47, state.y).mul(wall.mul(.76).add(.24))
    moisture = clamp(press.mul(.4).add(.075).add(smoothstep(.04, .77, state.y).mul(.492))
      .add(band.mul(.36)).add(moved.mul(.054)).add(seep.mul(.357)).sub(wall.mul(.14)).mul(p.moisture).add(water.mul(.45)), 0, 1)
    const dry = smoothstep(.18, .75, moisture).oneMinus().mul(smoothstep(.07, .53, wall).oneMinus())
    const firm = press.mul(wall.oneMinus())
    const tear = chip.a.oneMinus().mul(smoothstep(.15, .83, wall)).mul(moisture.mul(.43).oneMinus())
    crack = chip.a.oneMinus().mul(.71).mul(dry).add(tear.mul(.73))
    weight = weight.mul(smoothstep(.09, .46, wall).oneMinus()).mul(dry)
    slope = slope.mul(dry.mul(.16).add(.86).sub(firm.mul(.31)).add(tear.mul(.44)))
      .add(pores.gradient.mul(wall.mul(.47).add(.64).sub(moisture.mul(.23))))
    const waves = ringSlope(bed.wake, depth)
    const up = cameraViewMatrix.mul(vec4(0, 1, 0, 0)).xyz
    waterNormal = cameraViewMatrix.mul(vec4(waves.x, 1, waves.y, 0)).xyz
      .add(bedNormal.sub(up).mul(smoothstep(.0006, .0023, depth).oneMinus().mul(.021))).normalize()
  }
  let micro = cameraViewMatrix.mul(vec4(slope, 0)).xyz
  const soil = p.leaves ? atlas.sample(point.xz.add(point.y.mul(.46)).mul(4.71).add(phase.zw)) : null
  if (p.leaves) micro = micro.mul(smoothstep(.08, .68, press).mul(.53).oneMinus())
    .add(cameraViewMatrix.mul(vec4(soil.r.sub(.5), 0, soil.g.sub(.5), 0)).xyz.mul(.49))
  const fine = micro.mul(p.scale).mul(water.mul(.94).oneMinus())
  let shade = chip.b.sub(.5).mul(p.contrast).mul(water.oneMinus()).add(1).mul(crack.oneMinus())
  let under = clamp(wall.mul(.27).add(press.mul(.565)).add(moved.mul(.3)), 0, .886)
  const packed = smoothstep(.016, .345, press)
  if (p.leaves) {
    shade = shade.mul(soil.b.mul(.83).add(.66)).mul(packed.mul(.19).oneMinus())
    under = clamp(packed.mul(.846).add(wall.mul(.117)).add(max(0, state.y).mul(.16)), 0, .947)
  }
  if (p.snow) {
    under = max(under, smoothstep(.096, .72, wall).mul(.879))
    shade = shade.mul(grit.b.sub(.5).mul(wall.mul(.272).add(.147)).add(1))
  }
  if (p.sand) under = wall.mul(.16).add(press.mul(.32)).add(moved.mul(.14))
  if (p.mud) {
    under = max(under, smoothstep(.096, .69, wall).mul(.926))
    const mineral = max(wall, press.mul(.88)).mul(.69).add(.31)
    const pores = smoothstep(.179, .38, grit.b).oneMinus()
    shade = shade.mul(grit.b.sub(.5).mul(p.mud.grit).sub(pores.mul(.28)).mul(mineral).add(1))
      .mul(moisture.mul(.52).oneMinus()).mul(seep.mul(.243).add(band.mul(.165)).oneMinus())
  }
  const crystal = smoothstep(.78, .97, chip.b).mul(wall.oneMinus()).mul(press.mul(.72).oneMinus())
  const ice = p.snow && smoothstep(.34, .82, press).mul(smoothstep(.26, .79, state.y))
    .mul(smoothstep(.26, .72, wall).oneMinus())
  const quartz = p.sand && smoothstep(.78, .955, chip.b).mul(wall.mul(.56).oneMinus())
  return install(material, {
    setup(builder) {
      if (position === MeshStandardNodeMaterial.prototype.setupPositionView)
        builder.context.modelViewMatrix ??= highpModelViewMatrix
      return setup.call(this, builder)
    },
    // The grain map is unique to this attachment, including its baked
    // constants and uniforms. The host material can outlive that map.
    customProgramCacheKey() { return key.call(this) + ':relief:' + bed.kind + ':' + p.map.id },
    setupVariants(builder) {
      // The host may compute its normal and roughness inside setupDiffuseColor.
      const input = this.roughnessNode
      if (p.leaves) {
        const litter = vec3(.039, .019, .011).add(vec3(.464, .242, .094).mul(chip.b).mul(chip.b))
        const left = chip.a.mul(.12).add(.863).mul(packed.mul(.76).oneMinus()).mul(wall.mul(.61).oneMinus())
        diffuseColor.rgb.assign(mix(diffuseColor.rgb, litter, left))
      }
      diffuseColor.rgb.assign(mix(diffuseColor.rgb, vec3(...p.cut), under).mul(state.w.mul(shade)))
      this.roughnessNode = mix(max(.21, mix(max(p.floor, input ?? materialRoughness), p.rough, moved)), .087, water)
      if (p.leaves) this.roughnessNode = mix(this.roughnessNode, .31,
        min(1, smoothstep(.71, .91, soil.b).mul(packed).mul(p.moisture * 2.7)))
      if (p.mud) {
        const bank = mix(.892, .431, moisture).add(wall.mul(.127).mul(moisture))
        this.roughnessNode = mix(bank, .584, water)
      }
      if (p.snow) {
        this.roughnessNode = mix(mix(this.roughnessNode, .267, ice), .185, crystal)
        diffuseColor.rgb.mulAssign(mix(vec3(1), vec3(.76, .895, 1), ice))
      }
      if (p.sand) this.roughnessNode = mix(this.roughnessNode, .21, quartz)
      try { return variants.call(this, builder) }
      finally { this.roughnessNode = input }
    },
    setupNormal(builder) {
      const base = normal.call(this, builder)
      const surface = mix(bedNormal, base, weight.mul(water.oneMinus())).add(fine).normalize()
      if (p.mud) return surface
      return mix(surface, cameraViewMatrix.mul(vec4(0, 1, 0, 0)).xyz, water.mul(.77)).normalize()
    },
    setupLighting(builder) {
      const outgoing = lighting.call(this, builder)
      if (p.snow) {
        const facet = clamp(dot(positionViewDirection, normalView.add(micro.mul(.75)).normalize()), 0, 1)
        const glint = min(outgoing, vec3(1)).mul(crystal).mul(facet.pow(8).mul(.76).add(.22))
        return outgoing.add(glint).add(vec3(.012, .036, .076).mul(smoothstep(.18, 1, state.y)).mul(state.w))
          .add(vec3(.023, .055, .092).mul(ice).mul(state.w))
      }
      if (p.sand) {
        const facet = clamp(dot(positionViewDirection, normalView.add(micro.mul(1.31)).normalize()), 0, 1)
        return outgoing.add(min(outgoing, vec3(1)).mul(quartz).mul(facet.pow(13).mul(.93).add(.14)))
      }
      if (!p.sky) return outgoing
      const view = positionViewDirection
      const r = reflect(view.negate(), bed.wake ? waterNormal : normalView).transformDirection(cameraViewMatrix.transpose())
      if (bed.wake) {
        const nv = clamp(dot(waterNormal, view), 0, 1)
        let sky
        if (bed.environment) {
          const t = vec3(r.y.negate(), r.x, 0).mul(.009), b = r.cross(t)
          const cube = cubeTexture(bed.environment)
          const light = dir => cube.sample(dir).rgb
          sky = light(r).mul(.32).add(light(r.add(t)).add(light(r.sub(t)))
            .add(light(r.add(b))).add(light(r.sub(b))).mul(.17))
        } else {
          const clear = mix(vec3(.86, .875, .896), vec3(.34, .459, .601), smoothstep(.03, .89, r.y))
          sky = mix(vec3(.096, .117, .086), clear, smoothstep(.012, .177, r.y))
        }
        const fresnel = nv.oneMinus().pow(5).mul(.97963).add(.02037)
        const shelter = mix(smoothstep(-.17, .54, dot(substrate, r)), 1, smoothstep(.001, .009, depth))
        const access = smoothstep(-.04, .18, r.y).mul(mix(.74, 1, state.w)).mul(shelter)
        const path = max(0, depth).div(nv.mul(nv).mul(.5625).add(.4375).sqrt())
        const through = path.mul(-68).exp()
        const grazing = clamp(dot(view, normalView), 0, 1).oneMinus()
        const coat = moisture.mul(water.oneMinus()).mul(state.w)
        const up = cameraViewMatrix.mul(vec4(0, 1, 0, 0)).xyz
        const facing = dot(reflect(view.negate(), normalView), up)
        const lobe = smoothstep(-.16, .71, facing)
        const glaze = vec3(.575, .594, .615).mul(grazing.pow(3).mul(.068).add(.019))
        const bank = outgoing.add(glaze.mul(coat).mul(mix(.26, 1, lobe))).add(diffuseColor.rgb.mul(moved.mul(.25)))
        const silt = vec3(.061, .036, .018).mul(state.w.mul(.54).add(.46))
        const body = mix(silt, bank, through)
        let neutral = mix(vec3(dot(sky, vec3(.2126, .7152, .0722))), sky, .14)
        if (bed.occluder) {
          const local = uniform(bed.occluder).onObjectUpdate(p.occluder)
          const eye = local.mul(vec4(positionLocal, 1)).xyz
          const ray = local.mul(vec4(r, 0)).xyz
          const range = max(0, dot(eye, ray).negate().div(max(.000001, dot(ray, ray))))
          const clear = eye.add(ray.mul(range)).length()
          const blur = min(1.7, range).mul(.23).add(.071)
          neutral = neutral.mul(smoothstep(blur.oneMinus(), blur.add(1), clear).mul(.867).add(.133))
        }
        return mix(body, neutral.mul(2.96), fresnel.mul(water).mul(access))
      }
      const fresnel = clamp(dot(normalView, view), 0, 1).oneMinus().pow(4).mul(.61).add(.035)
      const open = smoothstep(-.05, .39, r.y).mul(mix(.2, 1, state.w))
      const sky = mix(vec3(1.31, 1.08, .94), vec3(.43, .64, .91), max(0, r.y))
      return outgoing.add(sky.mul(fresnel).mul(open).mul(press.mul(.44).add(.33).mul(p.sky).add(water.mul(.99))))
    },
  })
}

// Register the CPU-composed matrix in the builder context. Three then
// refreshes the per-object uniform when only the camera has moved.
class LocalInstances extends MeshStandardNodeMaterial {
  setup(builder) {
    builder.context.modelViewMatrix ??= highpModelViewMatrix
    return super.setup(builder)
  }
}

// r185 updates the InstancedMesh matrix view after the geometry upload.
// Keep the first view of an airborne fragment in step with the simulation.
// This only applies to our own material. Borrowed graphs stay untouched.
class SnowFragments185 extends LocalInstances {
  setupObserver(builder) {
    const observer = super.setupObserver(builder), refresh = observer.needsRefresh
    observer.needsRefresh = function (item, frame) {
      const matrix = item.object.instanceMatrix
      if (matrix) {
        const buffers = item.getVertexBuffers()
        for (let i = 0; i < buffers.length; i++) {
          const view = buffers[i]
          if (view === matrix || view.array !== matrix.array || view.version === matrix.version) continue
          view.clearUpdateRanges()
          for (let k = 0; k < matrix.updateRanges.length; k++) view.updateRanges.push(matrix.updateRanges[k])
          view.version = matrix.version
        }
      }
      return refresh.call(this, item, frame)
    }
    return observer
  }
}

export const createTerrainTracks = options => terrain(...entry(options))
// The same bed in short stages, for a host that keeps drawing meanwhile.
export const createTerrainStages = options => terrainStages(...entry(options))

function entry(options) {
  const upload = options?.upload ?? 'auto'
  if (upload !== 'auto' && upload !== 'ranges') throw RangeError('Expected auto or ranges for upload')
  const debris = REVISION === '185' && options?.snow ? SnowFragments185 : LocalInstances
  return [options, attach, debris, upload === 'auto' ? bindRegions : null]
}
