import {BufferAttribute,BufferGeometry,Vector3} from 'three'
import {clamp,TAU} from './frame.js'

export const vec=(x=0,y=0,z=0)=>new Vector3(x,y,z)
export const mix=(a,b,u)=>a+(b-a)*u
export const bell=(x,y)=>Math.exp(-x*x-y*y)
export const blend=(a,b,t)=>t<=0?a:t>=1?b:[a,1-t,b,t]

// Interpolate a measured section track without stopping at each station.
export function section(rows,t) {
  const end=rows.length-1,p=clamp(t)*end,i=Math.min(end-1,Math.floor(p)),s=p-i
  const a=rows[Math.max(0,i-1)],b=rows[i],c=rows[i+1],d=rows[Math.min(end,i+2)]
  return b.map((v,k)=>v+.5*s*(c[k]-a[k]+s*(2*a[k]-5*v+4*c[k]-d[k]+s*(3*(v-c[k])+d[k]-a[k]))))
}

// One indexed skin. The same edge loop is shared across each leg socket,
// the base of the neck and each change of cross-section resolution.
export class Skin {
  constructor(level) {
    this.level=level
    this.pos=[]
    this.bones=[]
    this.weights=[]
    this.indices=[]
    this.regions=[{start:0,name:'body'}]
    this.antler=[]
    this.pearls=[]
    this.alar=[]
    this.cornea=[]
    this.margins=[]
    this.ear=[]
    this.cannon=[]
    this.nape=[]
    this.collar=null
    // Coordinates before local adjustments to the skin. Keeping these
    // for the area sampler prevents a small fold from moving distant hairs.
    this.guide=[]
  }
  count(near,middle,low) {return this.level===0?near:this.level===1?middle:low}
  mark(name) {
    if(this.regions[this.regions.length-1].name!==name)this.regions.push({name,start:this.pos.length/3})
  }
  vertex(p,bind=0) {
    const id=this.pos.length/3
    this.pos.push(p.x,p.y,p.z)
    this.bind(id,bind)
    return id
  }
  bind(id,bind) {
    if(typeof bind==='number') {
      for(let j=0;j<4;j++){
        this.bones[4*id+j]=j?0:bind
        this.weights[4*id+j]=j?0:1
      }
    }else{
      for(let j=0;j<4;j++){
        this.bones[4*id+j]=bind[2*j]??0
        this.weights[4*id+j]=bind[2*j+1]??0
      }
    }
  }
  tri(a,b,c,flip=false) {
    if(flip)this.indices.push(a,c,b)
    else this.indices.push(a,b,c)
  }
  bridge(a,b,flip=false,closed=true) {
    const n=a.length-(closed?0:1),m=b.length-(closed?0:1)
    let i=0,j=0
    while(i<n||j<m){
      if((i+1)*m<=(j+1)*n){
        this.tri(a[i%a.length],a[(i+1)%a.length],b[j%b.length],flip)
        i++
      }else{
        this.tri(a[i%a.length],b[(j+1)%b.length],b[j%b.length],flip)
        j++
      }
    }
  }
  cap(ring,p,bind,flip) {
    const center=this.vertex(p,bind)
    for(let i=0;i<ring.length;i++)this.tri(ring[i],ring[(i+1)%ring.length],center,flip)
  }
  // Parallel transport keeps a swept cross section from spinning at a fork.
  tube(track,steps,sides,bind,shape) {
    const path=Array.from({length:steps+1},(_,i)=>section(track,i/steps))
    const u=vec(0,0,1),v=vec(),axis=vec(),p=vec()
    let last
    for(let i=0;i<=steps;i++){
      const row=path[i],t=i/steps,ring=[]
      axis.fromArray(path[Math.min(steps,i+1)]).sub(p.fromArray(path[Math.max(0,i-1)])).normalize()
      if(Math.abs(u.dot(axis))>.995)u.set(0,1,0)
      u.projectOnPlane(axis).normalize()
      v.crossVectors(axis,u)
      for(let j=0;j<sides;j++){
        const a=TAU*j/sides
        p.fromArray(row).addScaledVector(u,row[3]*Math.cos(a)).addScaledVector(v,(row[4]??row[3])*Math.sin(a))
        if(shape)shape(p,t,a,row)
        ring.push(this.vertex(p,bind))
      }
      if(last)this.bridge(last,ring)
      if(!i||i===steps)this.cap(ring,p.fromArray(row),bind,!i)
      last=ring
    }
  }
  finish(guide=[]){
    const geo=new BufferGeometry()
    geo.setIndex(this.indices)
    const position=new Float32Array(this.pos)
    for(const [index,value] of guide)position[index]=value
    geo.setAttribute('position',new BufferAttribute(position,3))
    geo.setAttribute('skinIndex',new BufferAttribute(new Uint8Array(this.bones),4))
    geo.setAttribute('skinWeight',new BufferAttribute(new Float32Array(this.weights),4))
    geo.computeVertexNormals()
    geo.computeBoundingSphere()
    return geo
  }
}
