import {BufferAttribute} from 'three'

// Straps and horns join a coat that may already carry the maps of its close
// level. The added vertices sample the plain corner of the shared tiles and
// pick their own gloss from the response ramp.
export function carryCoatMaps(out,geo,mass,roughness) {
  const count=geo.attributes.position.count
  for(const [name,source] of Object.entries(geo.attributes)) {
    if(out.attributes[name]) continue
    const copy=new BufferAttribute(new source.array.constructor(mass*source.itemSize),source.itemSize,source.normalized)
    for(let i=0;i<count;i++) for(let j=0;j<source.itemSize;j++) copy.setComponent(i,j,source.getComponent(i,j))
    if(name==='uv1') for(let i=count;i<mass;i++) copy.setXY(i,(.5+63*roughness)/64,.5)
    out.setAttribute(name,copy)
  }
}
