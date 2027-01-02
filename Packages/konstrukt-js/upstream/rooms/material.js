// Only the optional konstruktjs/webgpu entry imports this file.
import { MeshBasicNodeMaterial, TSL } from 'three/webgpu'
import { counts, measures } from '../limits.js'
import { instanceStep, roomKind, roomKinds } from './pane.js'
import { flames, furnitureBox, lamp, lampStyle, layers, size } from './panels.js'
import { roomPanels } from './texture.js'
import { paneFrame, roomRay } from './ray.js'

const { Fn, If, attribute, cameraWorldMatrix, cubeTexture, dFdx, dFdy, drawIndex, equirectUV, float, hash, instanceIndex, int,
  ivec2, materialEnvIntensity, materialEnvRotation, max, min, mix, pmremTexture, positionView, positionViewDirection,
  select, smoothstep, step, texture, textureLoad, uint, uniform, uv, varying, vec2, vec3, vec4 } = TSL

// Draw order changes as BatchedMesh culls/sorts. Look up the persistent
// instance number in the same indirection table as the vertex transform.
function instanceId(builder) {
  const { object } = builder
  if (!object.isBatchedMesh) return object.isInstancedMesh ? instanceIndex : uint(0)
  const table = object._indirectTexture, width = int(table.image.width)
  const slot = int(builder.getDrawIndex() === null ? instanceIndex : drawIndex)
  return textureLoad(table, ivec2(slot.mod(width), slot.div(width))).x
}

// Receivers and windows share the seed, lamp order and both lighting uniforms.
// A receiver can use a different geometry, including the street below a house.
function windowLight(builder, address, label, { seed, kind, daylight, litShare, light }) {
  const id = address.toUint().add(instanceId(builder).mul(uint(instanceStep))).bitAnd(uint(0xffffff)).add(uint(seed))
  const random = i => hash(id.add(uint(i * 92821))).min(.99999)
  const era = select(label.equal(0), float(kind), label.sub(1))
  const rank = random(9).mul(.98)
  const lit = smoothstep(rank, rank.add(.02), litShare).mul(daylight.oneMinus())
  const power = random(8).mul(.67).add(.64), offset = random(6), hue = offset.mul(.54).add(step(3, era).mul(.41))
  const warm = mix(vec3(1, .32, .077), vec3(1, .72, .414), hue.mul(flames[light].hue)).mul(lit.mul(power).mul(flames[light].power))
  return { random, era, warm, power, offset }
}

function spill(options) {
  return Fn(builder => {
    if (!builder.hasGeometryAttribute('roomSpill')) return vec3(0)
    const a = attribute('roomSpill', 'vec3')
    const { warm } = windowLight(builder, a.x, a.y, options)
    return varying(warm.mul(a.z).mul(options.exposure))
  })()
}

// One choice per aperture. Run in the vertex stage even for the cheap far view.
function choices(builder, tag, options) {
  const { daylight, glass, bars } = options
  const flat = x => varying(x).setInterpolation('flat')
  const label = select(tag.w.lessThan(0), tag.w.negate().sub(1), tag.w)
  const { random, era, warm, power, offset } = windowLight(builder, tag.z, label, options)
  const cloth = random(1), depth = random(2), tint = random(4), furnishing = random(5)
  const a = flat(vec4(cloth, depth, random(3), tint))
  const b = flat(vec4(furnishing, offset, era, step(0, tag.w)))
  const shop = era.equal(4), modern = era.equal(5)
  const ceiling = select(era.lessThan(2).or(shop), 0, select(modern, 2, 1)).add(layers.ceiling)
  const floor = select(shop.or(era.equal(0)), 1, 0).add(layers.floor)
  const fabric = step(.32, cloth).add(step(.53, cloth)).add(step(.69, cloth))
    .add(step(.89, cloth).mul(step(era, 4)))
  const sill = select(shop, 2, furnishing.mul(3).floor()).add(layers.sill)
  const paintings = flat(vec4(ceiling, floor, fabric, sill))
  const sun = daylight.mul(select(random(7).lessThan(.16), .055, power))
  const light = flat(vec4(warm, sun))
  const lead = bars ? float(Number(bars === 'lead')) : step(era, 1)
  const divided = bars ? float(Number(bars !== 'none')) : step(era, 4)
  const crown = glass ? float(Number(glass === 'crown')) : step(era, 1)
  const old = glass ? float(Number(glass !== 'clear')) : step(era, 4)
  const finish = flat(vec4(lead, divided, crown, old))
  // Linear window coordinates stay identical on both sides of the fade.
  const p = tag.xy.sub(.5).mul(6)
  const grid = mix(tag.xy.mul(vec2(2, 3)), vec2(p.x.add(p.y), p.x.sub(p.y)), lead).mul(divided)
  const coords = varying(vec4(tag.xy, grid))
  return { a, b, paintings, coords, lead: finish.x, divided: finish.y, crown: finish.z, old: finish.w,
    sun: light.w, warm: light.xyz, kind: b.z, glazed: b.w }
}

// The pale sky above the street is separate from the reflected skyline.
// Steep views lift towards white even when looking along a row of houses.
export function reflectedSky({ max, mix, smoothstep, vec3 }, elevation, grazing) {
  const blue = mix(vec3(.94, 1.09, 1.27), vec3(.49, .69, .88), smoothstep(.06, .54, elevation))
  const lift = max(smoothstep(.46, .92, elevation), smoothstep(.27, .8, grazing))
  return mix(blue, vec3(1.02, 1.12, 1.19), lift)
}

// An inexpensive reflection for scenes without an environment. The angular
// skyline breaks across the tilted lights and falls away below the horizon.
function streetReflection(direction, daylight, roughness, grazing) {
  // Fold each quadrant onto a run of slates, chimneys and recessed windows.
  // Keep the horizon in the world frame as the eye moves past the pane.
  const scale = max(direction.x.abs(), direction.z.abs()).max(.35)
  const y = direction.y.div(scale).toVar()
  const sky = reflectedSky(TSL, direction.y, grazing)
  const lane = vec3(.079, .076, .073)
  const reflected = mix(lane, sky, step(0, y)).toVar()
  // Only a narrow band around the horizon needs architecture.
  If(y.abs().lessThan(.273), () => {
    const x = direction.x.add(direction.z).div(scale).mul(9.4)
    const run = x.mul(1 / 3), block = run.floor().mul(.763).fract()
    const h = y.sub(block.mul(.079).add(.085))
    const chimney = smoothstep(.033, .061, run.fract().sub(.435).abs()).oneMinus()
    const roof = chimney.mul(.043).add(.055)
    const at = vec2(x, h.mul(7.84)).fract()
    const p = at.sub(.5).abs(), blur = roughness.mul(.28).add(.036)
    const edge = max(p.x.sub(.22), p.y.sub(.301))
    const frame = smoothstep(0, blur.mul(2), edge.abs()).oneMinus()
    const glass = mix(vec3(.046, .044, .042), vec3(.158, .226, .298), at.y)
      .mul(smoothstep(0, blur, min(p.x, p.y)).mul(.48).add(.52))
    const wall = mix(vec3(.213, .197, .175), vec3(.54, .432, .303), block)
      .mul(h.add(.94)).add(frame.mul(.127)).add(smoothstep(.417, .49, p.y).mul(.044))
    const front = mix(glass, wall, smoothstep(blur.negate(), blur, edge))
      .mul(smoothstep(-.018, -.003, h).mul(-.69).add(1))
    const slate = mix(vec3(.068, .087, .122), vec3(.179, .116, .086), block)
      .mul(h.mul(8).add(.76))
    const houses = mix(front, slate, smoothstep(-.003, .005, h))
    const street = mix(lane, houses, smoothstep(-.16, -.079, y))
    reflected.assign(mix(street, sky, smoothstep(roof.sub(.007), roof.add(.007), h)))
  })
  return reflected.mul(daylight.mul(.964).add(.036))
}

// No scene capture. Cube and equirectangular maps use a single explicit-LOD
// lookup. A prefiltered scene uses Three's own cube-UV convention. The host's
// own surroundings stay in its units, only the parts painted here follow the
// exposure of the material.
function reflection(builder, direction, roughness, day, grazing, { environment, exposure }) {
  if (typeof environment === 'function') return vec3(environment(direction, roughness)).div(exposure)
  const own = environment !== undefined
  const env = own ? environment?.isTexture ? environment.isCubeTexture ? cubeTexture(environment) : texture(environment) : environment
    : builder.environmentNode
  if (!env) return streetReflection(direction, day, roughness, grazing)
  const map = env.value
  let sample
  if (map?.isPMREMTexture || map?.mapping === 306) {
    sample = pmremTexture(map, direction, roughness)
  } else if (env.isTextureNode) {
    const at = env.isCubeTextureNode ? direction : equirectUV(own ? direction : materialEnvRotation.mul(direction).xyz)
    sample = env.sample(at).level(roughness.mul(7))
  } else {
    sample = env.context({ getUV: () => direction, getTextureLevel: () => roughness })
  }
  return (own ? sample.rgb : sample.rgb.mul(materialEnvIntensity)).div(exposure)
}

// The same bars survive both resolutions. Integrate their width over the
// pixel footprint, then let subpixel divisions settle into the pane colour.
function divisions(r, du, dv) {
  const q = r.coords.zw.fract().sub(.5).toVar(), edge = q.abs().negate().add(.5).toVar()
  const aa = du.abs().add(dv.abs()).mul(.5).max(.0001)
  const radius = mix(.019, .025, r.lead)
  const coverage = min(edge.sub(radius).div(aa).mul(-.5).add(.5).max(0), vec2(radius).div(aa).min(1))
  return { q, edge, cover: max(coverage.x, coverage.y).mul(r.divided).toVar() }
}

function glazing(builder, colour, frame, uv, pixel, r, bars, options) {
  const { daylight, contrast } = options
  const { right, up, normal, width, height } = frame
  const { old, crown, lead, divided } = r
  const p = uv.sub(.5).mul(vec2(width, height))
  const pitch = mix(vec2(width, height).div(vec2(2, 3)), vec2(.182), lead)
  const edges = bars.edge.mul(pitch)
  const joint = min(edges.x, edges.y)
  const margin = uv.sub(.5).abs().negate().add(.5).mul(vec2(width, height))
  const edge = min(min(margin.x, margin.y), mix(1, joint, divided))

  // The blown disc has concentric ripples. Cylinder glass has long streaks.
  const cell = r.coords.zw.floor()
  const phase = cell.dot(vec2(.3819, .5367)).add(r.a.w)
  const tilt = vec2(phase, cell.dot(vec2(.713, .399)).add(r.b.x)).fract().sub(.5)
  const centred = mix(uv.sub(.5), bars.q, divided).add(tilt.mul(.47))
  const ring = centred.length().mul(22).add(phase).sin().mul(centred)
  const streak = p.x.mul(53).add(p.y.mul(2)).add(phase).sin()
  const wave = mix(vec2(streak.mul(.5), streak.mul(.12)), ring, crown)
  const detail = smoothstep(.007, .054, pixel).oneMinus()
  const slope = tilt.mul(.029).add(wave.mul(.0053).mul(detail)).mul(old.mul(.94).add(.06))
  const n = normal.add(right.mul(slope.x)).add(up.mul(slope.y)).normalize()
  const direction = positionViewDirection.negate().reflect(n).transformDirection(cameraWorldMatrix).toVar()
  const grazing = positionViewDirection.dot(n).abs().clamp().oneMinus()
  const fresnel = grazing.pow(5).mul(.957).add(.043)
  const dust = smoothstep(0, .021, edge).oneMinus().mul(.27).mul(old.mul(.58).add(.42))
  const roughness = dust.mul(.44).add(old.mul(.05)).add(.036).add(detail.oneMinus().mul(.2))
  const sky = reflection(builder, direction, roughness, daylight, grazing, options)
  const outside = daylight.mul(.95).add(.05)
  const through = colour.mul(vec3(.89, .954, .91)).mul(tilt.x.mul(old).mul(.093).add(1))
  const glare = mix(fresnel, 1, contrast.mul(uv.y.mul(.245).add(.18)))
  const pane = mix(mix(through, sky, glare), vec3(.245, .218, .165).mul(outside), dust)
  const bead = smoothstep(0, mix(.014, .0045, lead), joint).mul(.65).add(.52)
  const bar = mix(vec3(.106, .068, .04), vec3(.052, .056, .055), lead).mul(bead).mul(outside)
  return mix(colour, mix(pane, bar, bars.cover), r.glazed)
}

// No room intersections or texture lookups beyond the fade. Keep a pool at
// lamp height, darker folds at the jambs, a sky gradient and the real bars.
function distant(uv, r, bars, daylight) {
  const p = uv.sub(vec2(mix(.387, .613, step(.5, r.a.x)), .337))
  const pool = float(.49).div(p.dot(p.mul(vec2(8, 15))).add(1))
  const hem = r.a.x.mul(.19).add(.075)
  const curtain = smoothstep(float(.5).sub(hem), .49, uv.x.sub(.5).abs())
  const folds = curtain.mul(-.53).add(1)
  const sky = vec3(.06, .081, .108).mul(uv.y.mul(1.38).add(.17)).mul(daylight.add(.054))
  const light = r.warm.mul(pool.add(.026)).mul(folds)
  const cloth = r.sun.mul(curtain).mul(.073)
  return sky.add(light).add(cloth).mul(bars.cover.mul(r.glazed).mul(-.94).add(1))
}

// Expensive layers behind the curtains. The exit and both lookups stay
// inside the light branch even on the WebGL 2 backend.
function chamber(r, pane, ray, { width, height, depth, sill }, daylight, read, flip, light) {
  const { a, b, kind, warm, paintings } = r
  const back = step(depth, ray.z), side = step(ray.side, ray.horizontal).mul(back.oneMinus())
  const flat = back.add(side).oneMinus()
  const hit = vec3(ray.x, ray.y, ray.z)
  const u = ray.x.div(width).add(.5), v = ray.y.div(height), along = ray.z.div(depth)
  const wallUV = vec2(flip(mix(u, mix(along, along.oneMinus(), step(0, ray.x)), side)), v)
  const surfaceUV = mix(wallUV, vec2(u, along), flat)
  const alt = step(.5, b.x)
  const wall = kind.add(mix(alt, alt.oneMinus(), side).mul(roomKinds.length))
  const face = mix(wall, mix(paintings.y, paintings.x, step(.5, v)), flat)
  const paint = read(face, surfaceUV, height.mul(.7)).rgb
  const tint = mix(vec3(1.06, .94, .81), vec3(.79, .955, 1.095), a.w)
  const seam = surfaceUV.sub(.5).abs()
  const contact = smoothstep(.405, .5, max(seam.x, seam.y)).mul(-.57).add(1)

  const furnitureZ = depth.mul(b.y.mul(.21).add(.33)), table = ray.at(furnitureZ)
  const source = vec3(flip(float(lamp[0] / size)).sub(.5).mul(width), height.mul(flames[light].y / size), furnitureZ)
  const outside = hit.xy.sub(vec2(0, sill.add(pane.y.mul(.4)))).abs().sub(pane.mul(.5)).max(0)
  const bounce = float(.86).div(ray.z.mul(ray.z).mul(.54).add(outside.dot(outside).mul(1.45)).add(1)).add(.041)
  // A shaded lamp produces a broad band on the wall and a smaller bright
  // pool on the tabletop. The fabric of the shade itself carries the peak.
  const delta = hit.sub(source)
  const pool = float(2.26).div(delta.dot(delta.mul(vec3(1.5, 2.7, .89))).add(.74)).add(.049)
  const floor = vec2(flip(u).sub(.44).mul(3.4), ray.z.sub(furnitureZ).mul(1.95))
  const shadow = smoothstep(.28, 1.5, floor.dot(floor).add(ray.y.mul(8))).mul(.51).add(.49)
  const lighting = warm.mul(pool).add(daylight.mul(bounce)).add(.004)
  const room = paint.mul(tint).mul(contact.mul(shadow)).mul(lighting)
  const [left, bottom, w, h] = furnitureBox
  const tableUV = vec2(flip(table.x.div(width).add(.5)), table.y.div(height))
    .mul(size).sub(vec2(left, bottom)).div(vec2(w, h))
  const view = room.toVar()
  // The pendant cord continues from the top texel to the ceiling.
  const below = tableUV.y.lessThan(1)
  const inReach = tableUV.x.sub(.5).abs().lessThan(.5).and(light === 'electric' ? below.or(kind.greaterThanEqual(4)) : below)
  If(ray.z.greaterThanEqual(furnitureZ).and(inReach), () => {
    const tableIndex = kind.mul(.5).floor().add(step(5, kind))
    const furniture = read(tableIndex.add(layers.furniture), tableUV, height.mul(h / size))
    const toLamp = vec2(table.x, table.y).sub(source.xy)
    const d2 = toLamp.dot(toLamp)
    const glow = float(.82).div(d2.add(.191)).add(.056)
    const fill = daylight.mul(float(.98).div(furnitureZ.mul(furnitureZ).mul(.59).add(1))).add(.005)
    const objects = furniture.rgb.mul(warm.mul(glow).add(fill))
    const haze = warm.mul(float(.0055).div(d2.add(.064)).sub(.018).max(0))
    view.assign(view.mul(furniture.a.oneMinus()).add(objects).add(haze))
  })

  return view
}

function interior(frame, uv, pixel, r, options, map, distance) {
  const { a, b, sun, warm, paintings } = r
  const pane = vec2(frame.width, frame.height)
  const sill = float(.78), width = max(3.35, frame.width.add(1.75)).add(a.z.mul(.49))
  const height = max(2.64, frame.height.add(1.13))
  const depth = a.y.mul(.24).add(.88).mul(options.depth)
  const ray = roomRay(TSL, frame, positionViewDirection, uv, width, sill, height, depth)
  const read = (index, coord, metres) => map.sample(coord).depth(index).level(pixel.mul(size).div(metres).max(1).log2())
  const mirror = step(.5, a.x)
  const flip = x => mix(x, x.oneMinus(), mirror)
  const near = ray.at(.105), local = vec2(near.x, near.y.sub(sill)).toVar()
  const frontUV = local.div(pane).add(vec2(.5, 0))

  // Adapt to the exterior in sunlight. The lower part of nearby windows is
  // sheltered from the sky. Cloth at the glass gets full window light.
  const exposed = options.contrast
  const shade = smoothstep(2.8, 11, distance).max(uv.y)
  const daylight = sun.mul(exposed.oneMinus()).mul(float(1).sub(shade.mul(exposed).mul(.81)))
  // Below the visibility threshold keep the cloth and still life against
  // a dark interior. Give even a dim lamp enough weight to bring it back.
  const visible = daylight.add(warm.x.mul(12))
  const dark = vec3(.0017, .0018, .002)
  const view = dark.toVar()
  If(visible.greaterThanEqual(.032), () => {
    const room = chamber(r, pane, ray, { width, height, depth, sill }, daylight, read, flip, options.light)
    view.assign(mix(dark, room, smoothstep(.032, .051, visible)))
  })

  const fabric = paintings.z
  // The net uses an earlier mip. Its fine warp averages out while the broad
  // folds stay visible, even as the projected pane becomes narrow.
  const thick = step(.5, fabric.sub(3).abs())
  const cloth = read(fabric.add(layers.curtain), frontUV, min(frame.width, frame.height).mul(mix(.43, 1, thick)))
  const density = mix(.258, .966, thick)
  const dye = mix(vec3(.386, .18, .116), vec3(.164, .266, .255), b.y)
  const linen = mix(dye, vec3(1), max(step(2.5, fabric), step(.61, a.w)))
  const clothLight = vec3(options.daylight.mul(.39).add(sun.mul(.17)).add(.008)).add(warm.mul(.31)).add(view.mul(.25))
  const veiled = view.mul(cloth.a.mul(density).oneMinus()).add(cloth.rgb.mul(linen).mul(clothLight).mul(density))
  const potSize = min(.52, frame.width.mul(.58))
  const potUV = vec2(flip(frontUV.x).sub(.29).mul(frame.width), local.y).div(potSize).add(vec2(.5, 0))
  const border = potUV.sub(.5).abs()
  const furnished = veiled.toVar()
  If(a.z.greaterThanEqual(.38).and(max(border.x, border.y).lessThan(.5)), () => {
    const pot = read(paintings.w, potUV, potSize)
    const potLight = vec3(sun.mul(.64).add(.015)).add(warm.mul(.47))
    furnished.assign(furnished.mul(pot.a.oneMinus()).add(pot.rgb.mul(potLight)))
  })
  const margin = frontUV.sub(.5).abs().negate().add(.5).mul(pane)
  const inset = min(margin.x, margin.y)
  const lining = vec3(.25, .184, .11).mul(sun.mul(mix(.67, .17, step(0, local.y))).add(.01)).add(warm.mul(.073))
  // The aperture lies inside every room by at least .35 m. Clipping to
  // it also rejects every ray that hits a wall before the front layer.
  const aa = min(pixel, .1)
  return mix(lining, furnished, smoothstep(aa.negate(), aa, inset))
}

function roomColour(options, panels) {
  const map = texture(panels)
  return Fn(builder => {
    const tag = builder.hasGeometryAttribute('roomPane') ? attribute('roomPane', 'vec4') : vec4(uv(), 0, 0)
    const r = choices(builder, tag, options)
    const colour = vec3(0).toVar('roomColour')
    const distance = positionView.length(), start = options.fadeDistance * .68
    // Derivatives stay in uniform control flow. Every texture sample in the
    // distance branch has an explicit level, including on the WebGL 2 backend.
    const dx = dFdx(positionView).toVar(), dy = dFdy(positionView).toVar()
    const du = dFdx(r.coords).toVar(), dv = dFdy(r.coords).toVar()
    const bars = divisions(r, du.zw, dv.zw)
    If(distance.greaterThan(start), () => {
      colour.assign(distant(r.coords.xy, r, bars, options.daylight))
    })
    If(distance.lessThan(options.fadeDistance), () => {
      const frame = paneFrame(TSL, dx, dy, du.xy, dv.xy)
      const pixel = max(dx.length(), dy.length()).max(.0001)
      const room = interior(frame, r.coords.xy, pixel, r, options, map, distance)
      const near = glazing(builder, room, frame, r.coords.xy, pixel, r, bars, options)
      colour.assign(mix(near, colour, smoothstep(start, options.fadeDistance, distance)))
    })
    return vec4(colour.mul(options.exposure), 1)
  })()
}

/** Opaque window for WebGPURenderer. A plain plane uses full-range UVs. */
export function createRoomMaterial({ kind = 'renaissance', seed = 1, depth = 3.8, fadeDistance = 48,
  daylight = 1, litShare = .3, dayExposure = 3.5, exposure = 1, glass, bars, lamp, year, environment, panels } = {}) {
  const index = roomKind(kind), light = lampStyle({ lamp, year })
  counts({ seed }, -2147483648, 4294967295)
  measures({ depth }, 1, 24)
  measures({ fadeDistance }, 1, 100000)
  if (glass !== undefined && !['crown', 'cylinder', 'clear'].includes(glass)) throw new RangeError('Choose crown, cylinder or clear glass.')
  if (bars !== undefined && !['lead', 'timber', 'none'].includes(bars)) throw new RangeError('Choose lead, timber or none for bars.')
  if (environment != null && typeof environment !== 'function' && !environment.isTexture && !environment.isNode)
    throw new TypeError('environment must be a texture, a node, a function of direction and roughness, or null for the painted street.')
  measures({ exposure }, 1e-4, 1e4)
  const material = new MeshBasicNodeMaterial({ name: 'Window rooms' })
  material.isRoomMaterial = true
  const day = uniform(1), share = uniform(0), contrast = uniform(0), gain = uniform(1)
  let stops = dayExposure
  material.setLighting = ({ daylight = day.value, litShare = share.value, dayExposure = stops, exposure = gain.value }) => {
    measures({ daylight, litShare }, 0, 1)
    measures({ exposure }, 1e-4, 1e4)
    measures({ dayExposure }, 0, 10)
    day.value = daylight
    share.value = litShare
    stops = dayExposure
    gain.value = exposure
    contrast.value = (1 - 2 ** -stops) * daylight * daylight
    return material
  }
  material.setLighting({ daylight, litShare, exposure })
  const options = { kind: index, seed: seed >>> 0, depth, fadeDistance, glass, bars, daylight: day, litShare: share, contrast,
    exposure: gain, light, environment }
  const set = roomPanels(material, light, panels)
  material.ready = set.ready
  material.fragmentNode = roomColour(options, set.map)
  material.spillNode = spill(options)
  return material
}
