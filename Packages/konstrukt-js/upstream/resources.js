// Only catalogue defaults enter this pool. Materials supplied by a host are
// never adopted. A finished model continues to own its original leases even
// if a mesh is reparented or its material is replaced.
const defaults = new Map()
const leases = new WeakMap()
const owners = new WeakMap()

function keyOf(m) {
  // The compilers set these fields before handing the mesh to buildStructure.
  // Don't inherit a map, a custom shader or a viewer's wireframe toggle.
  if (!m.isMeshStandardMaterial || m.isMeshPhysicalMaterial || !m.visible || m.clippingPlanes ||
      m.map || m.bumpMap || m.normalMap || m.alphaMap || m.aoMap || m.lightMap || m.emissiveMap ||
      m.roughnessMap || m.metalnessMap || m.envMap || m.displacementMap || m.wireframe || m.flatShading ||
      m.polygonOffset || !m.colorWrite || !m.depthTest || m.stencilWrite ||
      Object.hasOwn(m, 'onBeforeCompile') || Object.hasOwn(m, 'customProgramCacheKey')) return null
  return [m.name, m.userData.finish, m.color.r, m.color.g, m.color.b, m.roughness, m.metalness,
    m.vertexColors, m.side, m.transparent, m.opacity, m.depthWrite, m.alphaTest, m.forceSinglePass,
    m.blending, m.toneMapped, m.fog, m.depthFunc,
    m.emissive.r, m.emissive.g, m.emissive.b, m.emissiveIntensity].join('|')
}

export function ownMaterial(mesh, owned) {
  const source = mesh.material
  if (Array.isArray(source)) {
    for (const m of source) owned.add(m)
    return
  }
  const key = keyOf(source)
  if (key !== null) {
    let material = defaults.get(key)
    if (!material || keyOf(material) !== key) {
      material = source
      defaults.set(key, material)
      leases.set(material, { key, users: 0 })
    } else if (material !== source) {
      mesh.material = material
      source.dispose()
    }
    if (!owned.has(material)) leases.get(material).users++
    owners.set(mesh, { owned })
  }
  owned.add(mesh.material)
}

// Placements of one prototype share edits at a given detail level, including
// placements created before the first finish was applied.
export function borrowMaterial(template, mesh) {
  const owner = owners.get(template)
  if (!owner || !leases.has(template.material)) return
  const views = owner.views ??= new Set([template])
  views.add(mesh)
  owners.set(mesh, owner)
  mesh.addEventListener('dispose', function detach() {
    views.delete(mesh)
    owners.delete(mesh)
    mesh.removeEventListener('dispose', detach)
  })
}

// Tinting is local to a model or prototype. A host clone without an owner
// gets its own material for the lifetime of the finish set.
export function finishMaterial(mesh, borrowed) {
  const source = mesh.material
  if (!leases.has(source)) return source
  const local = source.clone()
  const owner = owners.get(mesh)
  if (owner?.owned.has(source)) {
    owner.owned.add(local)
    if (owner.views) for (const view of owner.views) {
      if (view.material === source) view.material = local
    }
  } else borrowed.add(local)
  mesh.material = local
  return local
}

export function releaseMaterials(owned) {
  for (const m of owned) {
    const lease = leases.get(m)
    if (lease) {
      if (--lease.users) continue
      if (defaults.get(lease.key) === m) defaults.delete(lease.key)
      leases.delete(m)
    }
    m.dispose()
  }
  owned.clear()
}
