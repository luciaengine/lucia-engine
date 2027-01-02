import { Float32BufferAttribute, Uint16BufferAttribute, Vector3 } from 'three'
import { aquaticSkin } from './aquatic-skin.js'

function readScenes(gltf) {
  if (!gltf?.scenes?.length) throw new TypeError('Expected gltf.scenes')
  const entries = new Map()
  for (const scene of gltf.scenes) {
    const { key, span, foot, head, kind, anchors = {} } = scene.userData
    if (!key || entries.has(key) || !Number.isFinite(span) || span <= 0 || !Number.isFinite(foot)) {
      throw new TypeError('Invalid or duplicate insect scene: ' + key)
    }
    const found = new Set()
    let radius = 0
    const parts = scene.children.map(mesh => {
      const { part, side, role, row, limb, paddle, copies=1 } = mesh.userData
      let geo = mesh.geometry
      const mat = mesh.material
      if (!mesh.isMesh || !part || found.has(part) || !Number.isSafeInteger(copies) || copies<1 || !geo?.hasAttribute('color') ||
        !geo.hasAttribute('position') || !mat?.isMaterial || mesh.scale.distanceToSquared(unit) > 1e-12 ||
        Math.abs(mesh.quaternion.w) < 0.999999 || (side != null && Math.abs(side) !== 1)) {
        throw new TypeError('Invalid local insect part: ' + key + '/' + part)
      }
      found.add(part)
      // WebGPU has no unorm16x3 vertex format. Preserve the source GLTF for
      // other consumers and leave RGBA membranes intact.
      const colors = geo.getAttribute('color')
      if (colors.itemSize === 3 && colors.array.BYTES_PER_ELEMENT < 4) {
        const rgb = new Float32BufferAttribute(new Float32Array(colors.count * 3), 3)
        for (let i = 0; i < colors.count; i++) rgb.setXYZ(i, colors.getX(i), colors.getY(i), colors.getZ(i))
        geo = geo.clone()
        geo.setAttribute('color', rgb)
      }
      if (anchors.skin) {
        const ids=geo.getAttribute('_bones'),weights=geo.getAttribute('_blend')
        const size=anchors.skin
        if (!ids || !weights || !Number.isInteger(size) || size<1 || size>256 ||
            ids.itemSize!==4 || weights.itemSize!==4 || ids.count!==colors.count || weights.count!==colors.count)
          throw new TypeError('Invalid skin: '+key)
        if(geo===mesh.geometry) geo=geo.clone()
        const joints=new Uint16BufferAttribute(new Uint16Array(ids.count*4),4)
        const blend=new Float32BufferAttribute(new Float32Array(ids.count*4),4)
        for(let i=0;i<ids.count;i++) {
          let sum=0
          for(let j=0;j<4;j++) {
            const id=ids.getComponent(i,j),w=weights.getComponent(i,j)
            if(!Number.isInteger(id)||id<0||id>=size||!(w>=0&&w<=1)) throw new TypeError('Invalid skin weight: '+key)
            joints.array[4*i+j]=id
            blend.array[4*i+j]=w
            sum+=w
          }
          if(Math.abs(sum-1)>0.001) throw new TypeError('Unnormalized skin: '+key)
        }
        geo.deleteAttribute('_bones').deleteAttribute('_blend')
        geo.setAttribute('skinIndex',joints).setAttribute('skinWeight',blend)
      }
      if (anchors.aquatic) aquaticSkin(mat,geo,scene.userData)
      if (!geo.boundingSphere) geo.computeBoundingSphere()
      const bound = geo.boundingSphere
      radius = Math.max(radius, mesh.position.length() + bound.center.length() + bound.radius)
      const triangles = (geo.index?.count ?? geo.getAttribute('position').count) / 3
      return { part, side, role, row, limb, paddle, copies, pivot: mesh.position.clone(), geo, mat, triangles }
    })
    if (!found.has('body')) throw new TypeError('Missing body: ' + key)
    const { fit, focus, feet, motion, joints } = scene.userData
    if (joints) {
      const point = v => Array.isArray(v) && v.length === 3 && v.every(Number.isFinite)
      const limbs = new Set(parts.filter(p => p.limb != null).map(p=>p.limb))
      if (joints.length !== 6 || feet?.length !== 6 || limbs.size !== 6 ||
        joints.some((joint,i) => !limbs.has(i) || !point(feet[i]) || !point(joint.knee) || !point(joint.ankle) ||
          !(joint.radius>0 && joint.girth>0) || ![0,1,2].includes(joint.row))) {
        throw new TypeError('Invalid joint anchors: ' + key)
      }
    }
    if (kind) radius=Math.max(radius,span*0.82)
    // Keep the baked level when the host only streams a distant GLB.
    const lod = scene.userData.lod === 1 ? 1 : 0
    entries.set(key, { key, span, foot, head, anchors, radius, parts, fit, focus, feet, motion, joints, kind, lod })
  }
  return entries
}
const unit = new Vector3(1, 1, 1)

/** Allows a host to pass its own preloaded and verified GLTFs. No I/O. */
export function insectLibrary(gltf, distant = null) {
  const models = readScenes(gltf)
  if (distant) {
    const coarse = readScenes(distant)
    if (models.size !== coarse.size) throw new TypeError('LOD catalogue size mismatch')
    for (const [key, model] of models) {
      const low = coarse.get(key)
      if (!low || low.span !== model.span || low.foot !== model.foot || model.parts.length !== low.parts.length ||
        model.anchors.skin !== low.anchors.skin || JSON.stringify(model.joints) !== JSON.stringify(low.joints) || JSON.stringify(model.feet) !== JSON.stringify(low.feet) ||
        model.parts.some(p => !low.parts.some(q => q.part === p.part && p.side === q.side &&
          p.role === q.role && p.row === q.row && p.limb === q.limb && p.paddle === q.paddle && p.copies === q.copies &&
          p.pivot.distanceToSquared(q.pivot) < 1e-14))) {
        throw new TypeError('Incompatible LOD: ' + key)
      }
      model.distant = low
      model.radius = Math.max(model.radius, low.radius)
    }
  }
  return models
}

/** Only the owner may release the shared GLB resources, once all groups are gone. */
export function disposeInsectLibrary(models) {
  const resources = new Set()
  for (const model of models.values()) {
    for (const lod of [model, model.distant, model.close]) {
      for (const part of lod?.parts ?? []) {
        resources.add(part.geo)
        resources.add(part.mat)
        // The GLB owns its pigment. Releasing a generated close material
        // separately decrements the reference count of shared coat tiles.
        if (lod!==model.close && part.mat.map) resources.add(part.mat.map)
        if (lod!==model.close && model.anchors?.aquatic && part.mat.normalMap) resources.add(part.mat.normalMap)
      }
    }
  }
  for (const resource of resources) resource.dispose()
  models.clear()
}
