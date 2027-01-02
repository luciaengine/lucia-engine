const finite=Number.isFinite
export const clamp=(n,lo=0,hi=1)=>Math.max(lo,Math.min(hi,n))
export const d2=(a,b)=>(a.x-b.x)**2+(a.z-b.z)**2
export const distance=(a,b)=>Math.sqrt(d2(a,b))
export const wrap=a=>Math.atan2(Math.sin(a),Math.cos(a))
export const point=(p,label)=>{
  if(!p||!finite(p.x)||!finite(p.z)||!finite(p.y??0)) throw new TypeError('Expected finite '+label+' coordinates')
  return p
}

// Host coordinates are local metres over a sampled surface. A flower's y
// is the landing height. An animal can be attached to a moving socket by
// updating its patch as the stem bends.
export function patchRecord(input,index) {
  const {kind,x,z,y=0,id='site-'+index,capacity=1,amount=capacity,regrowth=0.012,
    radius=0.076,cover=0.5,species=null}=point(input,'patch')
  if(!kind||typeof kind!=='string'||!Number.isFinite(capacity+amount+regrowth+radius+cover)||
    capacity<0||amount<0||amount>capacity||radius<0||regrowth<0||cover<0||cover>1)
    throw new RangeError('Invalid patch')
  return {id,kind,x,z,y,capacity,amount,regrowth,radius,cover,species}
}

// The public createMarginProfile() result from WeedsJS can be passed
// directly. Accept fixed plant roots too. No foliage geometry, import or
// network request crosses the boundary between the two libraries.
export function marginPatches(profile,roots,{prefix='margin',flowerHeight=0.29}={}) {
  if(typeof profile?.sample!=='function'||!Array.isArray(roots)||!(flowerHeight>=0))
    throw new TypeError('Expected a margin profile and fixed plant roots')
  const rows=[]
  for(let i=0;i<roots.length;i++) {
    const {x,z,scale=1,vigor=1}=point(roots[i],'root')
    const mix=profile.sample(x,z)
    const cover=clamp(profile.grass?.densityAt?.(x,z)??(1-mix.open))
    const stems=['poppy','cornflower','chamomile'].sort((a,b)=>(mix[b]??0)-(mix[a]??0))
    const species=roots[i].species??stems[0]
    const bloom=roots[i].bloom??clamp((mix[species]??0)*vigor)
    const id=prefix+'-'+i
    if(bloom>0.065) rows.push({id:id+'-flower',kind:'flower',x,z,y:roots[i].height??scale*flowerHeight,
      radius:0.024*scale,cover,species,capacity:Math.max(0.1,bloom),regrowth:0.019*bloom})
    if(cover>0.18) rows.push({id:id+'-grass',kind:'grass',x,z,cover,radius:0.07+cover*0.154})
    if(mix.damp>0.58) rows.push({id:id+'-soil',kind:'soil',x,z,cover,radius:0.074})
  }
  return rows
}

// Read the running conditions without the copy that `world.site` returns.
export const liveSite=Symbol('site')

// A persistent sparse grid. Rebuild occupied buckets in place. Small
// animals never scan a tile's complete bird, rodent or insect population.
export function spatialIndex(width=1.6) {
  const rows=new Map(),used=[]
  let kept=0
  function insert(item) {
    const x=Math.floor(item.x/width),z=Math.floor(item.z/width)
    let row=rows.get(x)
    if(!row) rows.set(x,row=new Map())
    let bucket=row.get(z)
    if(!bucket) {row.set(z,bucket=[]);kept++}
    if(!bucket.length) used.push(bucket)
    bucket.push(item)
  }
  function clear() {
    for(const entries of used) entries.length=0
    used.length=0
    // Do not retain buckets across indefinitely streamed worlds.
    if(kept>2048) {rows.clear();kept=0}
  }
  function visit(pos,r,fn) {
    const low=Math.floor((pos.z-r)/width),high=Math.floor((pos.z+r)/width)
    const last=Math.floor((pos.x+r)/width)
    for(let i=Math.floor((pos.x-r)/width);i<=last;i++) {
      const row=rows.get(i)
      if(!row) continue
      for(let j=low;j<=high;j++) {
        const bucket=row.get(j)
        if(!bucket) continue
        for(let k=0;k<bucket.length;k++) {
          const obj=bucket[k],d=d2(pos,obj)
          if(obj!==pos&&d<=r*r) fn(obj,d)
        }
      }
    }
  }
  return {clear,insert,visit}
}
