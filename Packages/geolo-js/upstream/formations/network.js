// Turn independent cells into a welded crack network, then mesh every cell
// with its half of the surrounding veins. All shared vertices lie on the
// vein centreline, so neighbouring cells always close against each other.
export function weld(cells,{tolerance,merge,pinned=()=>false}) {
  const points=[],cells2=[]
  const at=p=>{
    for(let k=0;k<points.length;k++)if(dist(points[k],p)<tolerance)return k
    return points.push(p)-1
  }
  for(const cell of cells)cells2.push(cell.map(at))
  const parent=points.map((_,k)=>k)
  const root=k=>{while(parent[k]!==k)k=parent[k];return k}
  for(const loop of cells2)for(let k=0;k<loop.length;k++) {
    const a=root(loop[k]),b=root(loop[(k+1)%loop.length])
    if(a===b||dist(points[a],points[b])>merge)continue
    if(pinned(points[a])&&pinned(points[b]))continue
    if(pinned(points[b]))parent[a]=b
    else parent[b]=a
  }
  const loops=cells2.map(loop=>{
    const ids=loop.map(root)
    return ids.filter((v,k)=>v!==ids[(k+1)%ids.length])
  }).filter(loop=>loop.length>2)
  return {points,loops}
}
const dist=(a,b)=>Math.hypot(a[0]-b[0],a[1]-b[1],(a[2]??0)-(b[2]??0))

// `place(point,depth,tone)` creates a vertex. `width(point,key)` is half of
// the vein width. Rows run from the vein through its rim to the cell core.
export function meshCells({points,loops},{split,wiggle,normalize=p=>p,width,place,face,rows}) {
  const edges=new Map(),shared=new Map()
  function edge(a,b) {
    const key=a<b?a+'/'+b:b+'/'+a
    if(!edges.has(key)) {
      const [p,q]=a<b?[points[a],points[b]]:[points[b],points[a]]
      const list=[]
      for(let j=1;j<split;j++) {
        const t=j/split
        list.push(normalize(wiggle(p.map((v,k)=>v+(q[k]-v)*t),p,q,key+'/'+j)))
      }
      edges.set(key,list.map((p,j)=>({p,id:key+'/'+j})))
    }
    const list=edges.get(key)
    return a<b?list:list.slice().reverse()
  }
  const line=({p,id})=>{
    if(!shared.has(id))shared.set(id,place(p,0,'vein',width(p)))
    return shared.get(id)
  }
  for(const [c,loop] of loops.entries()) {
    const ring=[]
    for(let k=0;k<loop.length;k++) {
      ring.push({p:points[loop[k]],id:loop[k]},...edge(loop[k],loop[(k+1)%loop.length]))
    }
    const core=normalize(ring.reduce((s,{p})=>s.map((v,k)=>v+p[k]/ring.length),points[0].map(()=>0)))
    let previous=ring.map(line)
    for(const [name,at] of rows) {
      const next=ring.map(({p})=>{
        const d=dist(p,core),w=width(p)
        const t=Math.min(name==='rim'?.4:name==='shoulder'?.55:.9,at(w,d)/d)
        return place(normalize(p.map((v,k)=>v+(core[k]-v)*t)),t*d,name,w,c)
      })
      for(let k=0;k<ring.length;k++) {
        const l=(k+1)%ring.length
        face(previous[k],previous[l],next[k])
        face(next[k],previous[l],next[l])
      }
      previous=next
    }
    const center=place(core,1,'core',0,c)
    for(let k=0;k<ring.length;k++)face(previous[k],previous[(k+1)%ring.length],center)
  }
  return shared
}
