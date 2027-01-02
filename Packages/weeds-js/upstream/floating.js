// Seats for plants that lie on water. Every plant leaves a height map of its real leaves, so neighbours touch at their rims at most.
const RES=.008
const shareOf=v=>Number.isFinite(v)&&v>=0&&v<=1,metres=v=>Number.isFinite(v)&&v>=0

// Lowest and highest point of a shape over each cell of a small grid, in metres of the plant.
const maps=new WeakMap()
function relief(geometry){
  if(maps.has(geometry))return maps.get(geometry)
  const p=geometry?.attributes?.position,index=geometry?.index
  if(!p)throw new TypeError('A floating plant needs a geometry')
  const cells=new Map(),mark=(x,y,z)=>{
    const i=Math.round(x/RES),j=Math.round(z/RES),key=(i+2048)*4096+j+2048,c=cells.get(key)
    if(c){if(y<c[2])c[2]=y;if(y>c[3])c[3]=y}else cells.set(key,[i*RES,j*RES,y,y])
  }
  const n=index?index.count:p.count,at=i=>{const k=index?index.getX(i):i;return [p.getX(k),p.getY(k),p.getZ(k)]}
  for(let i=0;i<n;i+=3){
    const a=at(i),b=at(i+1),c=at(i+2),side=(u,v)=>Math.hypot(u[0]-v[0],u[2]-v[2]),s=Math.max(1,Math.ceil(Math.max(side(a,b),side(b,c),side(c,a))/RES*1.5))
    if(!Number.isFinite(s))throw new RangeError('A floating plant needs finite positions')
    for(let u=0;u<=s;u++)for(let v=0;v<=s-u;v++){const w=s-u-v;mark((a[0]*u+b[0]*v+c[0]*w)/s,(a[1]*u+b[1]*v+c[1]*w)/s,(a[2]*u+b[2]*v+c[2]*w)/s)}
  }
  const out=[...cells.values()];maps.set(geometry,out);return out
}

/**
 * A water surface that remembers what already floats on it. `add` takes a geometry, or all details of one plant in a list, and
 * a place `{at, turn, scale, tall}` as for `createGrove`. It returns the place, raised by the few millimetres that lay its rims
 * on those of its neighbours, or null where it would cover more than the share `overlap` of itself or need more than `lift` metres.
 */
export function createFloating({overlap=.12,lift=.02,gap=.0015}={}){
  if(!shareOf(overlap)||!metres(lift)||!metres(gap))throw new RangeError('overlap is a share from 0 to 1, lift and gap are metres')
  const top=new Map(),key=(i,j)=>i*0x200000+j,near=(x,z)=>{
    // The four cells round a point, so that no gap of the turned grid slips through.
    const i=Math.floor(x/RES),j=Math.floor(z/RES);let y=-Infinity
    for(let a=0;a<2;a++)for(let b=0;b<2;b++){const v=top.get(key(i+a,j+b));if(v>y)y=v}
    return y
  }
  return {
    add(geometry,place={},limits={}){
      const {at,turn=0,scale=1,tall=1}=place??{},most=limits?.lift??lift,share=limits?.overlap??overlap,c=Math.cos(turn)*scale,s=Math.sin(turn)*scale,h=scale*tall
      if(!at||at.length!==3||!Array.from(at).every(Number.isFinite)||!Number.isFinite(turn)||!(Number.isFinite(scale)&&scale>0)||!(Number.isFinite(tall)&&tall>0))throw new RangeError('A place needs a position and a positive size')
      if(!shareOf(share)||!metres(most))throw new RangeError('limits take overlap from 0 to 1 and lift in metres')
      const cells=[geometry].flat().flatMap(relief);let up=0,shared=0
      // A shape larger than its map needs finer steps to leave no holes, both when it looks and when it marks.
      const steps=Math.ceil(scale)
      for(const [x,z,lo] of cells)for(let a=0;a<steps;a++)for(let b=0;b<steps;b++){
        const u=x+a/steps*RES,v=z+b/steps*RES,y=near(at[0]+u*c+v*s,at[2]-u*s+v*c)
        if(y===-Infinity)continue
        if(++shared>share*cells.length*steps*steps)return null
        up=Math.max(up,y+gap-at[1]-lo*h);if(up>most)return null
      }
      for(const [x,z,,hi] of cells)for(let a=0;a<steps;a++)for(let b=0;b<steps;b++){
        const u=x+a/steps*RES,v=z+b/steps*RES,k=key(Math.round((at[0]+u*c+v*s)/RES),Math.round((at[2]-u*s+v*c)/RES)),y=at[1]+up+hi*h
        if(!(top.get(k)>=y))top.set(k,y)
      }
      return {...place,at:[at[0],at[1]+up,at[2]]}
    },
    /** Whether something floats at this point. */
    covered:(x,z)=>near(x,z)>-Infinity
  }
}
