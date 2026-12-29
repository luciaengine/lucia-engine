export function batch(parts) {
  let n=0,m=0
  for(const p of parts) {n+=p.positions.length;m+=p.indices.length}
  const out={positions:new Float32Array(n),colors:new Float32Array(n),normals:new Float32Array(n),
    indices:n/3>65535?new Uint32Array(m):new Uint16Array(m),ranges:[]}
  if(parts.some(p=>p.rockPositions))out.rockPositions=new Float32Array(n)
  let v=0,f=0
  for(const p of parts) {
    for(const k of ['positions','normals','colors']) out[k].set(p[k],v)
    if(out.rockPositions)out.rockPositions.set(p.rockPositions??p.positions,v)
    for(let j=0;j<p.indices.length;j++) out.indices[f+j]=p.indices[j]+v/3
    out.ranges.push({id:p.id,material:p.material,start:f,count:p.indices.length,vertex:v/3,vertices:p.positions.length/3})
    v+=p.positions.length
    f+=p.indices.length
  }
  return out
}
