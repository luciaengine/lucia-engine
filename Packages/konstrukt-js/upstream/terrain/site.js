// Construction and locomotion share one Y-up datum. The height field always
// describes earth (including the riverbed). No water plane can become a footing.
function elevation(value, name) {
  if (!Number.isFinite(value) || Math.abs(value) > 1e5)
    throw new RangeError(name + ' must return a finite local elevation.')
  return value
}

export function readSite(input) {
  if (input === undefined) input = () => 0
  if (typeof input === 'function') input = { heightAt:input }
  if (typeof input?.heightAt !== 'function') throw new TypeError('Expected heightAt(x, z) or a terrain object with heightAt.')
  const { heightAt, waterAt, ceiling, meshes = [] } = input
  if (ceiling !== undefined) elevation(ceiling, 'ceiling')
  if (!Array.isArray(meshes) || meshes.some(mesh =>
    ['hitsAt','heightAt','lift'].some(key => typeof mesh?.[key] !== 'function')))
    throw new TypeError('Supply terrain colliders from createTerrainMesh in meshes.')
  if (waterAt !== undefined && typeof waterAt !== 'function') elevation(waterAt, 'waterAt')
  const soil = (x,z) => elevation(heightAt.call(input,x,z), 'heightAt')
  const water = waterAt === undefined ? undefined : (x,z) => {
    const y = typeof waterAt === 'function' ? waterAt.call(input,x,z) : waterAt
    return y === null ? null : elevation(y, 'waterAt')
  }
  const solids = meshes.slice()
  const ground = solids.length ? (x,z) => {
    let y = soil(x,z)
    for (const mesh of solids) {
      const rock = mesh.heightAt(x,z,ceiling)
      if (rock !== null) y = Math.max(y, elevation(rock,'mesh.heightAt'))
    }
    return y
  } : soil
  return { soil, ground, water, meshes:solids, ceiling }
}

export function distance(value, name) {
  if (!Number.isFinite(value) || value < 0 || value > 1e5)
    throw new RangeError('Use a finite non-negative distance in metres for ' + name + '.')
  return value
}

// Bridge planks are separated by intentional drainage joints. Connect their
// cross sections only on runs that explicitly identify a joint. A gap between
// two stepping stones or unrelated decks must remain open.
export function* panels(surfaces) {
  let prev
  for (const s of surfaces) {
    if (s.joint && prev && prev.points.length === 4 && s.points.length === 4)
      yield { role:s.role, id:s.id, a:prev.b, b:s.a, below:s.below,
        points:[prev.points[1],s.points[0],s.points[3],prev.points[2]] }
    yield s
    prev = s
  }
}

// A fixed-width walking prism keeps a route under a high overhang when it
// fits. If it hits a ledge, shift the whole grade and recheck other layers.
// The solver moves planned stations, never a finished mesh or a foundation.
export function deckClearance(site, surfaces, { headroom = 1.9, freeboard = .45, startY, endY }, below, bridge = false, groundReserve = below) {
  distance(headroom,'headroom')
  distance(freeboard,'freeboard')
  let lift = 0
  const strips = [...panels(surfaces)]
  if (bridge) {
    // Survey the centre as well as both rims. Use the actual plank chord,
    // including the sag between stations, to measure clearance.
    const length=strips.at(-1).b
    for (const {a:start,b:end,points:[a,b,c,d]} of strips) {
      const n = Math.max(2, 2 * Math.ceil(Math.hypot(d.x-a.x,d.z-a.z) / .5))
      const m = Math.max(2, 2 * Math.ceil(Math.hypot(b.x-a.x,b.z-a.z) / .24))
      for (let i=0; i<=m; i++) for (let j=0; j<=n; j++) {
        const u = i/m, v = j/n
        const at = k => (a[k]*(1-u)+b[k]*u)*(1-v)+(d[k]*(1-u)+c[k]*u)*v
        const x=at('x'), z=at('z'), y=at('y')
        const water = site.water?.(x,z) ?? null
        if (water !== null) lift = Math.max(lift, water + freeboard - y)
        // Ribs may enter the two abutments, but a hill between the banks
        // has to clear the entire underside, including transverse bearers.
        const station=start+(end-start)*u
        const run=Math.min(station,length-station)
        // A surveyed road can own the wearing course and embed the core.
        // Rock meshes below still test the complete structural depth.
        const reserve=Math.min(groundReserve,.06+run*.65)
        lift=Math.max(lift,site.soil(x,z)+reserve-y)
      }
    }
  }
  if (site.meshes.length) {
    for (let pass=0; pass<32; pass++) {
      let delta = 0
      for (const {points} of strips) {
        const raised = lift ? points.map(p => ({x:p.x,y:p.y+lift,z:p.z})) : points
        for (const mesh of site.meshes)
          delta = Math.max(delta, mesh.lift(raised, {below, above:headroom}))
      }
      if (!delta) break
      lift += delta
      if (pass === 31) throw new RangeError('No continuous clear deck found. Reroute the span.')
    }
  }
  if (lift > 1e-7 && bridge) {
    // A socket belongs to the host structure. Silently changing its elevation
    // would break the approach, even if the free end could be lifted.
    if (startY !== undefined || endY !== undefined)
      throw new RangeError('The fixed bridge landing conflicts with water or rock clearance. Raise the sockets or reroute the span.')
  }
  if (lift > 0 && strips.some(s=>s.points.some(p=>Math.abs(p.y+lift)>1e5)))
    throw new RangeError('The required deck clearance is outside local elevation limits.')
  return { lift:lift > 1e-7 ? lift : 0, headroom, freeboard }
}
