import {
  BufferAttribute, DoubleSide, InstancedBufferAttribute, InstancedBufferGeometry, Mesh, NodeMaterial, StreamDrawUsage,
} from 'three/webgpu'
import {
  Fn, If, abs, attribute, cameraProjectionMatrix, clamp, cos, dot, float, fract, length, materialOpacity,
  max, min, mix, modelViewMatrix, positionGeometry, screenDPR, screenSize, sin, smoothstep, step,
  varying, vec2, vec3, vec4, viewportSize,
} from 'three/tsl'
import { particlePool } from '../particle-pool.js'

// WebGPU point primitives are one pixel. Expand the same point in clip space,
// including the classic projection factor for powder, chips, sand and slurry.
function particleMaterial() {
  const material = new NodeMaterial()
  material.transparent = true
  material.depthWrite = false
  // Clip-space winding does not flip with a mirrored parent.
  material.side = DoubleSide
  material.forceSinglePass = true
  const centre = attribute('centre', 'vec3')
  const mark = attribute('mark', 'vec4')
  const flow = modelViewMatrix.mul(vec4(attribute('sprayVelocity', 'vec3'), 0)).xy
  const velocity = varying(flow.mul(vec2(1, -1)))
  const coord = varying(positionGeometry.xy.mul(vec2(1, -1)))
  material.positionNode = centre // also place fog at the centre of the particle
  material.vertexNode = Fn(() => {
    const view = modelViewMatrix.mul(vec4(centre, 1))
    const clip = cameraProjectionMatrix.mul(view)
    const projection = mark.z.greaterThanEqual(4).select(cameraProjectionMatrix.element(1).y, 1)
    const scale = cameraProjectionMatrix.element(2).w.equal(-1).select(
      projection.mul(screenSize.y).mul(.5).div(max(.00001, view.z.negate())), screenDPR)
    const pixels = max(1, mark.x.mul(scale))
    const offset = positionGeometry.xy.mul(pixels).div(viewportSize).mul(clip.w)
    return clip.add(vec4(offset, 0, 0))
  })()

  material.fragmentNode = Fn(() => {
    const p = coord, m = varying(mark), shade = fract(m.w)
    const rgb = vec3(0).toVar(), alpha = float(1).toVar()
    // Rotate into the instantaneous projected flight direction. The projected
    // speed can be exactly zero at the apex or when looking along the flight.
    function streak(threshold, width) {
      const speed = length(velocity)
      const dir = speed.greaterThan(threshold).select(velocity.div(max(speed, threshold)), vec2(0, 1))
      return vec2(dot(p, vec2(dir.y, dir.x.negate())).mul(width), dot(p, dir))
    }
    If(m.z.greaterThan(6.5), () => {
      const q = streak(.01, length(velocity).mul(.23).add(1.22))
      const high = q.sub(vec2(.23, -.33))
      const hi = smoothstep(0, .061, dot(high, high)).oneMinus().mul(shade.mul(.82).add(.18))
      rgb.assign(mix(vec3(.067, .034, .016), vec3(.205, .12, .064), shade)
        .mul(q.y.mul(-.26).add(.81)).add(vec3(.32, .36, .41).mul(hi)))
      alpha.assign(smoothstep(.42, .91, dot(q, q)).oneMinus())
    }).ElseIf(m.z.greaterThan(5.5), () => {
      const r = dot(p, p)
      If(m.x.greaterThan(.052), () => {
        rgb.assign(mix(vec3(.29, .156, .064), vec3(.99, .74, .43), shade.mul(.45).add(.5).sub(p.y.mul(.17))))
        const falloff = smoothstep(.01, .97, r).oneMinus()
        alpha.assign(falloff.mul(falloff).mul(.29))
      }).Else(() => {
        rgb.assign(mix(vec3(.24, .14, .065), vec3(.86, .64, .34), shade))
        alpha.assign(smoothstep(.17, .95, r).oneMinus())
      })
    }).ElseIf(m.z.greaterThan(4.5), () => {
      const c = cos(m.w), s = sin(m.w)
      const x = c.mul(p.x).sub(s.mul(p.y))
      const y = s.mul(p.x).add(c.mul(p.y)).mul(shade.mul(.57).add(1))
      const d = max(abs(x.add(y.mul(.19))), max(abs(x.mul(.47).add(y)), abs(y.sub(x.mul(.61))).mul(.91)))
        .add(sin(x.mul(8).add(shade.mul(5))).mul(.09).mul(cos(y.mul(7))))
      const facet = step(.02, x.add(y.mul(.3)))
      const light = clamp(p.y.mul(-.41).add(.27).add(facet.mul(.28)).add(shade.mul(.16)), 0, 1)
      rgb.assign(mix(vec3(.12, .225, .4), vec3(.95, .97, 1), light))
      alpha.assign(smoothstep(.41, .84, d).oneMinus())
    }).ElseIf(m.z.greaterThan(3.5), () => {
      const shell = p.add(vec2(cos(p.y.mul(6).add(m.w)), sin(p.x.mul(6).add(m.w))).mul(.083))
      const opacity = smoothstep(.067, 1, dot(shell, shell)).oneMinus()
      alpha.assign(m.x.greaterThan(.082).select(opacity.mul(opacity).mul(.49), opacity))
      const sky = clamp(shade.mul(.54).add(.24).sub(p.y.mul(.33)), 0, 1)
      rgb.assign(mix(vec3(.14, .25, .44), vec3(.97, .99, 1), sky))
    }).ElseIf(m.z.greaterThan(2.5), () => {
      const dir = streak(.012, min(length(velocity), 3).mul(.4).add(1.12))
      const q = vec2(dir.x.mul(dir.y.mul(.17).add(1)), dir.y)
      const r = dot(q, q), high = q.sub(vec2(.17, -.37))
      const spec = smoothstep(.007, .106, dot(high, high)).oneMinus().mul(smoothstep(.04, .31, shade))
      const rim = smoothstep(.29, .83, r)
      const sky = smoothstep(-.52, .46, p.y.add(shade.sub(.5).mul(.13)))
      const tint = mix(vec3(.051, .045, .033), vec3(.23, .30, .39), sky)
      rgb.assign(tint.mul(shade.mul(.5).add(.64)).add(vec3(.71, .81, .93).mul(rim.mul(.158).add(spec.mul(.81)))))
      alpha.assign(smoothstep(.48, 1, r).oneMinus().mul(rim.mul(.3).add(.43).add(spec.mul(.25))))
    }).ElseIf(m.z.greaterThan(1.5), () => {
      const q = vec2(p.x.add(p.y.mul(shade.sub(.5)).mul(.49)).mul(1.04), p.y)
      const outline = dot(q, q).add(sin(p.y.mul(8).add(m.w)).mul(.11))
      alpha.assign(smoothstep(.42, 1, outline).oneMinus())
      rgb.assign(mix(vec3(.042, .023, .011), vec3(.24, .153, .083), shade).mul(p.y.mul(-.26).add(.81)))
    }).ElseIf(m.z.greaterThan(.5), () => {
      const c = cos(m.w), s = sin(m.w)
      const x = c.mul(p.x).add(s.mul(p.y)), y = c.mul(p.y).sub(s.mul(p.x))
      const width = x.mul(x).oneMinus().mul(abs(cos(m.w.mul(1.72))).mul(.24).add(.22))
        .mul(cos(x.mul(17)).mul(.08).add(.94).add(cos(x.mul(38).add(.3)).mul(.05)))
      alpha.assign(smoothstep(-.035, .045, min(abs(x).oneMinus(), width.sub(abs(y)))))
      const leaf = mix(vec3(.39, .115, .025), vec3(.78, .38, .09), sin(m.w.mul(.35)).mul(.5).add(.5))
      rgb.assign(leaf.mul(smoothstep(-.05, .05, y).mul(.25).add(.69)
        .add(smoothstep(0, .043, abs(y)).oneMinus().mul(.19)).add(s.mul(.11))))
    }).Else(() => {
      const x = p.x.add(sin(p.y.mul(4).add(m.w)).mul(.14))
      const y = p.y.mul(1.21).add(cos(x.mul(5).add(m.w)).mul(.11))
      const q = vec2(x, y)
      alpha.assign(smoothstep(0, 1, dot(q, q)).oneMinus()
        .mul(sin(x.mul(12).add(y.mul(7)).add(m.w)).mul(.042).add(.103)))
      rgb.assign(mix(vec3(.167, .095, .044), vec3(.431, .297, .171), shade))
    })
    alpha.mulAssign(m.y.mul(materialOpacity))
    alpha.lessThan(.007).discard()
    return vec4(rgb, alpha)
  })()
  return material
}

// Three clears updateRanges after upload. Reuse the range and accumulate it
// over simulation ticks between renders. DynamicDrawUsage would force a full
// write on the second draw even when neither positions nor spray changed.
class Channel extends InstancedBufferAttribute {
  constructor(count, size) {
    super(new Float32Array(count * size), size)
    this.setUsage(StreamDrawUsage)
    this.range = { start: 0, count: 0 }
    this.first = Infinity
    this.end = 0
  }
  setXYZ(i, x, y, z) {
    const a = this.array, offset = i * this.itemSize
    if (a[offset] !== Math.fround(x) || a[offset + 1] !== Math.fround(y) || a[offset + 2] !== Math.fround(z)) {
      super.setXYZ(i, x, y, z)
      this.first = Math.min(this.first, offset)
      this.end = Math.max(this.end, offset + 3)
    }
    return this
  }
  setXYZW(i, x, y, z, w) {
    const offset = i * 4
    if (this.array[offset + 3] !== Math.fround(w)) {
      this.array[offset + 3] = w
      this.first = Math.min(this.first, offset + 3)
      this.end = offset + 4
    }
    this.setXYZ(i, x, y, z)
    return this
  }
  publish() {
    if (this.first === Infinity) return
    const range = this.range
    if (this.updateRanges.length) {
      this.first = Math.min(this.first, range.start)
      this.end = Math.max(this.end, range.start + range.count)
    }
    range.start = this.first
    range.count = this.end - this.first
    this.updateRanges[0] = range
    this.needsUpdate = true
    this.first = Infinity
    this.end = 0
  }
}

function quads(capacity) {
  const geometry = new InstancedBufferGeometry()
  const positions = new Channel(capacity, 3), marks = new Channel(capacity, 4), velocities = new Channel(capacity, 3)
  geometry.setAttribute('position', new BufferAttribute(new Float32Array([
    -1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0,
  ]), 3))
  geometry.setIndex([0, 1, 2, 0, 2, 3])
  geometry.setAttribute('centre', positions)
  geometry.setAttribute('mark', marks)
  geometry.setAttribute('sprayVelocity', velocities)
  geometry.instanceCount = 0
  const cloud = new Mesh(geometry, particleMaterial())
  function draw(count) {
    geometry.instanceCount = count
    positions.publish()
    marks.publish()
    velocities.publish()
  }
  return { cloud, positions, marks, velocities, draw }
}

export function createGroundEffects(parent, options = {}) {
  return particlePool(parent, options, quads)
}
