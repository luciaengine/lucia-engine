import { Color, DynamicDrawUsage, Group, InstancedMesh, Matrix4, Quaternion, Vector3 } from 'three'
import { makeSkinGroup } from './skin.js'
import { birdWings } from './bird-wings.js'
import { waderSkin } from './bird-strike.js'
import { clamp, makeFrame, orient, TAU } from './frame.js'
import { flightTrace, wingMotion } from './insect-flight-tracks.js'
import { fieldLegWriter, legGeometry, legWriter, makeLimbTransform, probeGeometry } from './legs.js'

const X = new Vector3(1, 0, 0), Y = new Vector3(0, 1, 0), Z = new Vector3(0, 0, 1)

// Readable strokes at 30 Hz, with fore/hind phase lag in radians.
// These frequencies are visual time scales, not measurements of insects.
const strokes = {
  dragonfly: [7.85, 0.38, 1.68, 0.0],
  bumblebee: [9.7, 0.58, 0.21, 1.12],
  damselfly: [8.52, 0.49, 1.22, 0],
  caddisfly: [7.7, 0.54, 0.6, 0],
  hoverfly: [10.4, 0.42, 0, 0.12],
  'hawk-moth': [9.65, 0.59, 0.23, 0.28],
}
const defaultStroke = [8.4, 0.42, 0.34, 0.1]

function makeParts(root, lod, capacity, coarse) {
  const rows = [], owned = new Set(), membranes = new Map()
  function add(p, limit) {
    let material = p.mat
    // Keep host materials untouched. A transparent double-sided wing should
    // cost a single pass in WebGL just as in WebGPU.
    if (material.transparent && !material.forceSinglePass) {
      if (!membranes.has(material)) {
        const clone = material.clone()
        clone.forceSinglePass = true
        membranes.set(material, clone)
        owned.add(clone)
      }
      material = membranes.get(material)
    }
    const mesh = new InstancedMesh(p.geo, material, limit)
    mesh.name = lod.key + '/' + p.part + (coarse ? '/far' : '')
    mesh.instanceMatrix.setUsage(DynamicDrawUsage)
    mesh.count = 0
    mesh.visible = false
    mesh.frustumCulled = false
    mesh.receiveShadow = true
    root.add(mesh)
    const row = { ...p, mesh, coarse }
    rows.push(row)
    return row
  }
  for (const p of lod.parts) {
    if (lod.joints && p.limb != null) continue
    add(p, capacity*(p.copies??1))
  }
  if (!coarse && lod.anchors?.mouth && lod.anchors.proboscis && lod.anchors.landing) {
    const pivot=new Vector3().fromArray(lod.anchors.mouth)
    const geo=probeGeometry(pivot.y-lod.anchors.proboscis[1])
    owned.add(geo)
    add({geo,part:'probe',pivot,mat:rows.find(p=>p.part==='body').mat,
      triangles:geo.index.count/3},capacity)
  }
  if (lod.key === 'ground-beetle' || lod.joints) {
    const geo = legGeometry(coarse, lod.joints && new Color(lod.joints[0].color))
    owned.add(geo)
    add({ geo, part: 'articulated', mat: rows.find(p => p.part === 'body').mat,
      triangles: geo.index.count / 3, dynamicLegs: true }, 18 * capacity)
  }
  return { rows, owned }
}

export function makeInsectGroup(parent, model, capacity, batchFar=false) {
  if (!parent?.isObject3D || !model?.parts || !Number.isSafeInteger(capacity) || capacity < 1) {
    throw new TypeError('Expected a parent, model and positive capacity')
  }
  if (model.anchors?.skin) return makeSkinGroup(parent,model,capacity,batchFar)
  const root = new Group()
  root.name = model.key
  root.visible = false
  const farOnly = model.lod === 1 && !model.distant
  const high = makeParts(root, model, capacity, farOnly)
  const low = model.distant ? makeParts(root, model.distant, capacity, true) : null
  const close = model.close ? makeParts(root,model.close,capacity,false) : null
  const parts = high.rows.concat(low?.rows ?? [], close?.rows ?? [])
  const wings = model.kind==='bird'&&!farOnly ? birdWings(root,model,capacity,high,close) : null
  let neck=null,neckFar=null
  const body = makeFrame(), inverse = new Matrix4(), basis = new Matrix4(), local = new Matrix4()
  const hinge = new Quaternion(), temp = new Quaternion(), size = new Vector3()
  const trace = flightTrace(model), foreWing = new Vector3(), hindWing = new Vector3()
  const writeLegs = model.joints ? fieldLegWriter(model) : model.key === 'ground-beetle' ? legWriter() : null
  const limb = !model.joints && model.feet?.length ? makeLimbTransform() : null
  const stats = { visible: 0, near: 0, close: 0, far: 0, culled: 0, triangles: 0, calls: 0 }
  const legacy = {}
  let view = null, disposed = false, open = false
  parent.add(root)

  function reset(nextView = null) {
    if (disposed) throw new Error('Disposed insect group')
    view = nextView
    stats.visible = stats.near = stats.close = stats.far = stats.culled = stats.triangles = stats.calls = 0
    root.visible = false
    root.updateWorldMatrix(true, false)
    if (!(root.matrixWorld.determinant() > 0)) throw new RangeError('Mirrored or singular parent')
    inverse.copy(root.matrixWorld).invert()
    for (const p of parts) p.mesh.count = 0
    wings?.reset()
    neck?.reset()
    neckFar?.reset()
    open = true
  }

  function place(pose, up, forward, seconds, phase = 0, flight = 1, stride = 0, bank = 0, pitch = 0, contact = null) {
    if (!open) throw new Error('Call reset() before place()')
    // Keep the positional form for existing hosts. The object form also
    // accepts six individual articulated contacts.
    if (pose?.isVector3) {
      legacy.position = pose
      legacy.up = up
      legacy.forward = forward
      legacy.seconds = seconds
      legacy.phase = phase
      legacy.flight = flight
      legacy.stride = stride
      legacy.bank = bank
      legacy.pitch = pitch
      legacy.contact = contact
      pose = legacy
    }
    if (!pose || pose.visible === false) return null
    if (view && !view.visible(pose.position, model.radius * (pose.scale ?? 1) * Math.max(1, pose.aspect ?? 1) + (pose.contact?.length() ?? 0))) {
      stats.culled++
      return null
    }
    if (stats.visible >= capacity) throw new RangeError(model.key + ' capacity exceeded')
    const { position, feet } = pose
    const t = pose.seconds ?? 0, phi = pose.phase ?? 0, f = clamp(pose.flight ?? 1)
    if (!Number.isFinite(t + phi + f + position.lengthSq() + pose.forward.lengthSq() +
      pose.up.lengthSq() + (pose.pitch ?? 0) + (pose.bank ?? 0))) throw new RangeError('Invalid insect pose')
    if (feet && feet.length !== (model.key === 'ground-beetle' ? 6 : model.feet?.length)) throw new TypeError('Mismatched foot targets')
    orient(body, pose.up, pose.forward, pose.bank, pose.pitch)
    body.position.copy(position)
    if (pose.contact) {
      body.position.addScaledVector(body.forward, -pose.contact.x)
        .addScaledVector(body.up, -pose.contact.y).addScaledVector(body.across, -pose.contact.z)
    }
    basis.makeBasis(body.forward, body.up, body.across).setPosition(body.position).premultiply(inverse)
    if(pose.scale!=null||pose.aspect!=null) {
      const height=pose.scale??1,length=height*(pose.aspect??1)
      if(!(height>0&&length>0&&Number.isFinite(height+length))) throw new RangeError('Invalid animal scale')
      basis.scale(size.set(length,height,height))
    }
    const d2=view?view.eye.distanceToSquared(body.position):0
    const far = low && view && d2 > (view.nearSpans * model.span) ** 2
    const fine = close && !far && (!view||d2<(view.closeSpans*model.span)**2)
    const rows = far ? low.rows : fine ? close.rows : high.rows
    if(fine) stats.close++
    const blended = wings && !far && wings.place(pose)
    const bend = pose.neckSkin && (far
      ? (neckFar??=waderSkin(root,model.distant,capacity,low))
      : (neck??=waderSkin(root,model,capacity,high)))?.place(pose)
    const [hz, arc, delay, fold] = pose.stroke ?? strokes[model.key] ?? defaultStroke
    const clock = t * TAU * hz + phi
    if (trace && f) {
      wingMotion(foreWing, trace, clock, false)
      wingMotion(hindWing, trace, clock, true, delay)
    }
    for (const p of rows) {
      if (blended && p.wing) continue
      if (bend && p.part==='neck') continue
      const transform=pose.transforms?.[p.part]
      if (transform===null) continue
      if (transform!==undefined) {
        const many=Array.isArray(transform)
        const n=many?transform.length:1
        if (n>(p.copies??1)) throw new RangeError('Too many instances of '+p.part)
        for(let i=0;i<n;i++) {
          const matrix=many?transform[i]:transform
          if (!matrix?.isMatrix4 || !(matrix.determinant()>0)) throw new RangeError('Invalid transform for '+p.part)
          p.mesh.setMatrixAt(p.mesh.count++,local.multiplyMatrices(basis,matrix))
        }
        continue
      }
      if (p.dynamicLegs) {
        if (model.joints) writeLegs(p, body, feet, basis)
        else if (feet) writeLegs(p, body, feet, inverse)
        continue
      }
      if (feet && p.row !== undefined) continue
      if (p.limb != null && feet) {
        limb(local, body, p.pivot, model.feet[p.limb], feet[p.limb].position)
      } else if (p.part==='probe') {
        local.makeRotationZ(-1.18*(1-clamp(pose.probe??0))).setPosition(p.pivot)
      } else if (p.paddle) {
        local.makeRotationY(p.paddle * (0.25 * Math.sin(15 * t + phi) - 0.08)).setPosition(p.pivot)
      } else if (p.side) {
        const hind = p.role === 'hind', beat = clock - (hind ? delay : 0)
        const guide = trace && f ? (hind ? hindWing : foreWing) : null
        const rise = guide ? guide.x : Math.sin(beat)
        const stroke = pose.stroke
          ? (pose.wingAngle ?? 0) + f * arc * rise
          : f * (0.13 + arc * rise) + (1 - f) * (fold ? 0.18 : -0.055)
        const closed = model.key === 'damselfly' || model.key === 'caddisfly'
        const sweep = f * ((guide ? guide.y : 0.073 * Math.cos(beat)) - (hind ? 0.06 : 0))
          - (1 - f) * fold
        hinge.setFromAxisAngle(X, -p.side * stroke)
        if (pose.stroke) {
          hinge.multiply(temp.setFromAxisAngle(Y, p.side * ((pose.wingSweep ?? 0) + sweep)))
          if (pose.wingRoll) hinge.multiply(temp.setFromAxisAngle(X, -p.side * pose.wingRoll))
        } else if (closed) {
          const opening = (model.key === 'damselfly' ? 1.53 : 1.38) - (p.role === 'hind' ? 0.16 : 0)
          const roll = model.key === 'caddisfly' ? 0.44 + f * 1.04 : f * 1.5
          hinge.multiply(temp.setFromAxisAngle(Y, p.side * (sweep + opening * f)))
            .multiply(temp.setFromAxisAngle(X, -p.side * roll))
        } else {
          const spread = model.key === 'hawk-moth' ? (p.role === 'hind' ? 0.18 : 0.56) * f : 0
          hinge.multiply(temp.setFromAxisAngle(Y, p.side * (sweep + spread)))
        }
        const twist = guide ? guide.z : (pose.stroke ? 0.09 : 0.17) * Math.cos(beat)
        hinge.multiply(temp.setFromAxisAngle(Z, f * twist))
        local.makeRotationFromQuaternion(hinge).setPosition(p.pivot)
      } else {
        local.makeTranslation(p.pivot.x, p.pivot.y, p.pivot.z)
        if (p.part === 'lantern' && pose.glow != null) {
          const pulse = 0.12 + 0.88 * pose.glow
          local.makeScale(pulse, pulse, pulse).setPosition(p.pivot)
        }
        if (p.row !== undefined && pose.stride) {
          const swim = model.key === 'whirligig-beetle'
          // Whirligig pairs row together. Walkers alternate the tripods.
          const a = t * (swim ? 34 : 16) + phi + (swim ? 0 : Math.PI * p.row)
          local.elements[12] += pose.stride * Math.cos(a)
          if (!swim) local.elements[13] += pose.stride * Math.max(0, Math.sin(a)) * 0.63
        }
      }
      p.mesh.setMatrixAt(p.mesh.count++, local.premultiply(basis))
    }
    stats.visible++
    if (far || farOnly) stats.far++
    else stats.near++
    return body.position
  }

  function finish() {
    if (!open) throw new Error('Call reset() before finish()')
    open = false
    for (const { mesh, triangles } of parts) {
      mesh.visible = mesh.count > 0
      if (!mesh.visible) continue
      mesh.instanceMatrix.clearUpdateRanges()
      mesh.instanceMatrix.addUpdateRange(0, mesh.count * 16)
      mesh.instanceMatrix.needsUpdate = true
      stats.calls++
      stats.triangles += triangles * mesh.count
    }
    wings?.finish(stats)
    neck?.finish(stats)
    neckFar?.finish(stats)
    root.visible = stats.visible > 0
    return stats
  }

  function dispose() {
    if (disposed) return
    disposed = true
    open = false
    root.removeFromParent()
    wings?.dispose()
    neck?.dispose()
    neckFar?.dispose()
    for (const p of parts) p.mesh.dispose()
    for (const lod of [high, low, close]) for (const resource of lod?.owned ?? []) resource.dispose()
    root.clear()
  }
  return { model, root, parts, stats, reset, place, finish, dispose }
}
