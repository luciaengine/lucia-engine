// Direct construction from bedding rings, columns and crack networks. Each
// body is closed when it is built, so no sampling lattice or reduction pass
// softens an edge that the geology put there.
export const lerp=(a,b,t)=>a+(b-a)*t
export const clamp=(v,a=0,b=1)=>Math.max(a,Math.min(b,v))
export const ramp=(a,b,v)=>{const t=clamp((v-a)/(b-a));return t*t*(3-2*t)}
export const TIERS=['near','mid','far']

export class Shell {
  positions=[]
  indices=[]
  pigment=[]
  source=[]
  fresh=[]
  parts=[]

  // `color` multiplies the base color of the rock. `source` is the point
  // before cooling, slumping or tilting moved the material.
  vertex([x,y,z],color=[1,1,1],[u,v,w]=[x,y,z]) {
    this.positions.push(x,y,z)
    this.pigment.push(color[0],color[1],color[2])
    this.source.push(u,v,w)
    return this.positions.length/3-1
  }
  face(a,b,c) {this.indices.push(a,b,c)}
  // Rings run counterclockwise seen from below, from the foot to the crown.
  loft(rings) {
    for(let j=1;j<rings.length;j++) {
      const low=rings[j-1],high=rings[j],n=low.length
      for(let k=0;k<n;k++) {
        const l=(k+1)%n
        // Split each quad on its shorter diagonal. Long thin facets on
        // twisted columns would otherwise shade as a zigzag.
        if(this.span(low[k],high[l])<this.span(high[k],low[l])) {
          this.face(low[k],high[k],high[l]);this.face(low[k],high[l],low[l])
        }else {
          this.face(low[k],high[k],low[l]);this.face(low[l],high[k],high[l])
        }
      }
    }
  }
  span(a,b) {
    const p=this.positions
    return (p[3*a]-p[3*b])**2+(p[3*a+1]-p[3*b+1])**2+(p[3*a+2]-p[3*b+2])**2
  }
  fan(ring,center,up) {
    for(let k=0;k<ring.length;k++) {
      const l=(k+1)%ring.length
      if(up)this.face(center,ring[l],ring[k])
      else this.face(center,ring[k],ring[l])
    }
  }
  // Build one closed body. A mapping can mirror space, so orient the
  // finished body by its enclosed volume.
  body(make) {
    const start=this.indices.length,first=this.positions.length/3
    make()
    const {indices:i,positions:p}=this
    let volume=0
    const o=3*i[start],ox=p[o],oy=p[o+1],oz=p[o+2]
    for(let k=start;k<i.length;k+=3) {
      const a=3*i[k],b=3*i[k+1],c=3*i[k+2]
      const ax=p[a]-ox,ay=p[a+1]-oy,az=p[a+2]-oz
      const bx=p[b]-ox,by=p[b+1]-oy,bz=p[b+2]-oz
      const cx=p[c]-ox,cy=p[c+1]-oy,cz=p[c+2]-oz
      volume+=ax*(by*cz-bz*cy)+ay*(bz*cx-bx*cz)+az*(bx*cy-by*cx)
    }
    if(volume<0)for(let k=start;k<i.length;k+=3)[i[k+1],i[k+2]]=[i[k+2],i[k+1]]
    this.parts.push({start,count:i.length-start,vertex:first,vertices:p.length/3-first})
  }
  build() {
    const positions=Float32Array.from(this.positions)
    const n=positions.length/3
    return {
      positions,indices:n>65535?Uint32Array.from(this.indices):Uint16Array.from(this.indices),
      ...(this.collisionBands?{collisionBands:this.collisionBands}:{}),
      pigment:Float32Array.from(this.pigment),rockPositions:Float32Array.from(this.source),
      ...(this.fresh.length?{fresh:Uint32Array.from(this.fresh)}:{}),parts:this.parts
    }
  }
}
