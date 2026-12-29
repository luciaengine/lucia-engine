// A small visible set selected by the host's spatial index. Surface heights
// are relative to the global gauge and evaluated about each patch centre.
export const maxWaterBodies = 4

export function waterBodies(bodies) {
  if (bodies == null) return null
  if (!Array.isArray(bodies) || bodies.length > maxWaterBodies)
    throw new RangeError('Expected at most four visible water bodies')
  return bodies.map(({id,minX,minZ,maxX,maxZ,offset=0,slope=[0,0],shape='box',yaw=0,current=[0,0]},index)=>{
    if (![minX,minZ,maxX,maxZ,offset,yaw].every(Number.isFinite) || !(maxX>minX && maxZ>minZ) ||
        current?.length!==2 || !Array.from(current).every(Number.isFinite) ||
        slope?.length!==2 || !Array.from(slope).every(Number.isFinite) || Math.hypot(...slope)>0.5 ||
        !['box','ellipse'].includes(shape)) throw new RangeError('Invalid water body')
    const cx=minX+(maxX-minX)*0.5, cz=minZ+(maxZ-minZ)*0.5
    return {id:id??index,index,cx,cz,rx:2/(maxX-minX),rz:2/(maxZ-minZ),offset,sx:slope[0],sz:slope[1],
      ellipse:shape==='ellipse',cos:Math.cos(yaw),sin:Math.sin(yaw),vx:current[0],vz:current[1]}
  })
}

export function patchHeight(b,x,z,level=0) {
  const dx=x-b.cx, dz=z-b.cz
  const u=(b.cos*dx+b.sin*dz)*b.rx, v=(b.cos*dz-b.sin*dx)*b.rz
  if (b.ellipse ? u*u+v*v>1 : Math.max(Math.abs(u),Math.abs(v))>1) return -Infinity
  return level+b.offset+dx*b.sx+dz*b.sz
}

export function bodyAt(bodies,x,z,level) {
  if (!bodies) return level
  let height = -Infinity
  for (const b of bodies) height=Math.max(height,patchHeight(b,x,z,level))
  return height
}

// Accept the numeric state returned by AllWeatherJS update(). No import,
// shared mutable uniforms, duplicate sun model or second simulation clock.
export function waterWeather({wind,rain,sun,sunlight,tint,horizon}) {
  const rgb = c => [c.r,c.g,c.b]
  return {wind,rain,sun:[sun.x,sun.y,sun.z],intensity:sunlight,sunlight:rgb(tint),horizon:rgb(horizon)}
}
