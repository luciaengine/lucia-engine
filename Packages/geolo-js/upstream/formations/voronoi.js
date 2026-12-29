// Bounded Voronoi cells by half-plane clipping. `outline` is convex and
// counterclockwise. Every edge remembers the neighbour that made it, with
// -1 on the outline. Small counts only, so the direct method is enough.
function clip(poly,nx,ny,d,id) {
  const out=[]
  for(let k=0;k<poly.length;k++) {
    const a=poly[k],b=poly[(k+1)%poly.length]
    const s=a.x*nx+a.y*ny-d,t=b.x*nx+b.y*ny-d
    if(s<=0)out.push(a)
    if(s<=0!==t<=0) {
      const f=s/(s-t)
      out.push({x:a.x+(b.x-a.x)*f,y:a.y+(b.y-a.y)*f,edge:s<=0?id:a.edge})
    }
  }
  return out
}

export function voronoi(sites,outline) {
  if(!sites.length)return []
  const xs=outline.map(p=>p[0]),ys=outline.map(p=>p[1])
  const x0=Math.min(...xs),y0=Math.min(...ys),w=Math.max(...xs)-x0,h=Math.max(...ys)-y0
  const step=Math.max(1e-9,Math.sqrt(w*h/sites.length)),bins=new Map()
  const at=(v,o)=>Math.floor((v-o)/step),last=Math.ceil(Math.max(w,h)/step)+1
  for(const [j,[x,y]] of sites.entries()) {
    const key=at(x,x0)+'/'+at(y,y0)
    if(!bins.has(key))bins.set(key,[])
    bins.get(key).push(j)
  }
  return sites.map(([x,y],i)=>{
    let poly=outline.map(([a,b])=>({x:a,y:b,edge:-1}))
    const X=at(x,x0),Y=at(y,y0)
    // Visit square shells of bins. A shell cannot cut the cell any more
    // once every bisector lies beyond the furthest remaining corner.
    for(let n=0;n<=last;n++) {
      let reach=0
      for(const p of poly)reach=Math.max(reach,(p.x-x)**2+(p.y-y)**2)
      if(n>1&&((n-1)*step)**2>4*reach)break
      const near=[]
      for(let u=-n;u<=n;u++)for(let v=-n;v<=n;v+=Math.abs(u)===n||!n?1:2*n)
        for(const j of bins.get((X+u)+'/'+(Y+v))??[])if(j!==i)near.push([(sites[j][0]-x)**2+(sites[j][1]-y)**2,j])
      near.sort((p,q)=>p[0]-q[0]||p[1]-q[1])
      for(const [d2,j] of near) {
        if(d2<1e-14)continue
        const [a,b]=sites[j],l=Math.sqrt(d2)
        const nx=(a-x)/l,ny=(b-y)/l
        poly=clip(poly,nx,ny,(nx*(a+x)+ny*(b+y))/2,j)
        if(poly.length<3)return []
      }
    }
    return poly
  })
}

export function area(poly) {
  let a=0
  for(let k=0;k<poly.length;k++) {
    const p=poly[k],q=poly[(k+1)%poly.length]
    a+=p.x*q.y-q.x*p.y
  }
  return a/2
}

export function centroid(poly) {
  let a=0,x=0,y=0
  for(let k=0;k<poly.length;k++) {
    const p=poly[k],q=poly[(k+1)%poly.length],w=p.x*q.y-q.x*p.y
    a+=w;x+=(p.x+q.x)*w;y+=(p.y+q.y)*w
  }
  return a?[x/(3*a),y/(3*a)]:[poly[0].x,poly[0].y]
}

export function convexInside(outline,x,y) {
  return outline.every(([a,b],k)=>{
    const [c,d]=outline[(k+1)%outline.length]
    return (c-a)*(y-b)-(d-b)*(x-a)>=0
  })
}

// Jittered triangular lattice followed by a few Lloyd steps. Contraction
// cracks mature the same way: irregular at first, then nearly hexagonal.
export function crackNetwork(outline,pitch,random,{relax=2,jitter=.75,stretch=1,open=false}={}) {
  if(open)return openNetwork(outline,pitch,random,{relax,jitter,stretch})
  const xs=outline.map(p=>p[0]),ys=outline.map(p=>p[1])
  const x0=Math.min(...xs),x1=Math.max(...xs),y0=Math.min(...ys),y1=Math.max(...ys)
  const dx=pitch*stretch,dy=pitch*.866
  let sites=[]
  for(let row=0,y=y0+dy*.5;y<y1;y+=dy,row++)
    for(let x=x0+dx*(row%2?.25:.75);x<x1;x+=dx) {
      const a=x+(random()-.5)*dx*jitter,b=y+(random()-.5)*dy*jitter
      if(convexInside(outline,a,b))sites.push([a,b])
    }
  let cells=voronoi(sites,outline)
  for(let k=0;k<relax;k++) {
    sites=cells.map((cell,j)=>cell.length?centroid(cell):sites[j])
    cells=voronoi(sites,outline)
  }
  return {sites,cells}
}

// Crack a larger area and keep only whole cells. Free faces then follow the
// natural zigzag of the columns instead of a clipped outline.
function openNetwork(outline,pitch,random,options) {
  const n=outline.length,cx=outline.reduce((s,p)=>s+p[0]/n,0),cy=outline.reduce((s,p)=>s+p[1]/n,0)
  const pad=1.7*pitch*Math.max(1,options.stretch)
  const wide=outline.map(([x,y])=>{
    const l=Math.hypot(x-cx,y-cy),k=1+pad*1.45/l
    return [cx+(x-cx)*k,cy+(y-cy)*k]
  })
  const {sites,cells}=crackNetwork(wide,pitch,random,options)
  const kept=sites.map(([x,y],j)=>convexInside(outline,x,y)&&cells[j].length>2)
  return {sites,cells:cells.map((cell,j)=>kept[j]?cell.map(p=>kept[p.edge]?p:{...p,edge:-1}):[])}
}

// Remove corners closer than `eps`. For separate bodies only. Cells that
// share welded vertices must be cleaned as a network.
export function tidy(poly,eps) {
  const out=poly.slice()
  for(let k=0;k<out.length&&out.length>3;) {
    const p=out[k],q=out[(k+1)%out.length]
    if(Math.hypot(p.x-q.x,p.y-q.y)<eps) {
      out[k]={x:(p.x+q.x)/2,y:(p.y+q.y)/2,edge:q.edge}
      out.splice((k+1)%out.length,1)
      if(k)k--
    }else k++
  }
  return out
}

// Move every side inwards by its own width. Returns null once the cell has
// vanished. Input and output corners correspond one to one.
export function inset(poly,width) {
  const n=poly.length
  const side=poly.map((p,k)=>{
    const q=poly[(k+1)%n],l=Math.hypot(q.x-p.x,q.y-p.y)||1
    const nx=-(q.y-p.y)/l,ny=(q.x-p.x)/l
    return {nx,ny,d:nx*p.x+ny*p.y+(typeof width==='function'?width(p,q):width)}
  })
  const out=poly.map((p,k)=>{
    const a=side[(k+n-1)%n],b=side[k],det=a.nx*b.ny-a.ny*b.nx
    if(Math.abs(det)<.08)return {...p,x:p.x+b.nx*(b.d-b.nx*p.x-b.ny*p.y),y:p.y+b.ny*(b.d-b.nx*p.x-b.ny*p.y)}
    return {...p,x:(a.d*b.ny-b.d*a.ny)/det,y:(a.nx*b.d-b.nx*a.d)/det}
  })
  for(let k=0;k<n;k++) {
    const p=out[k],q=out[(k+1)%n],a=poly[k],b=poly[(k+1)%n]
    if((q.x-p.x)*(b.x-a.x)+(q.y-p.y)*(b.y-a.y)<=0)return null
  }
  return out
}
