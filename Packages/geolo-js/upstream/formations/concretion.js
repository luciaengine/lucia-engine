import {stream} from '../geology.js'
import {createRockNoise,smin} from '../landscaping-field.js'
import {Shell,clamp,lerp,ramp} from './shell.js'
import {crackNetwork} from './voronoi.js'
import {weld,meshCells} from './network.js'

const unit=p=>{const l=Math.hypot(...p)||1;return p.map(v=>v/l)}
// Linear factors relative to the pale mudstone base color.
const tones={vein:[1.76,1.46,1.04],spar:[2.17,2,1.71],rim:[.6,.455,.32],mud:[.72,.64,.55],crust:[1.02,1,.95]}

// Spherical Voronoi from the hull of the sites. The counts stay below 80.
function sphereCells(n,random) {
  const sites=Array.from({length:n},(_,k)=>{
    const y=1-(k+.5)/n*2,a=k*2.39996+random()*.85,s=Math.sqrt(1-y*y)
    const j=.62/Math.sqrt(n)
    return unit([Math.cos(a)*s+(random()-.5)*j*2,y+(random()-.5)*j*2,Math.sin(a)*s+(random()-.5)*j*2])
  })
  const corners=sites.map(()=>[])
  for(let a=0;a<n;a++)for(let b=a+1;b<n;b++) {
    const A=sites[a],B=sites[b]
    if(A[0]*B[0]+A[1]*B[1]+A[2]*B[2]<-.2)continue
    for(let c=b+1;c<n;c++) {
      const C=sites[c],u=B.map((v,k)=>v-A[k]),v=C.map((x,k)=>x-A[k])
      let N=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]]
      if(Math.hypot(...N)<1e-9)continue
      N=unit(N)
      let d=N[0]*A[0]+N[1]*A[1]+N[2]*A[2]
      if(d<0){N=N.map(x=>-x);d=-d}
      let empty=true
      for(let k=0;k<n&&empty;k++)if(k!==a&&k!==b&&k!==c)
        empty=N[0]*sites[k][0]+N[1]*sites[k][1]+N[2]*sites[k][2]<d+1e-12
      if(empty)for(const s of [a,b,c])corners[s].push(N)
    }
  }
  return corners.map((list,k)=>{
    const s=sites[k],e=unit(Math.abs(s[1])<.9?[s[2],0,-s[0]]:[0,s[2],-s[1]])
    const f=[s[1]*e[2]-s[2]*e[1],s[2]*e[0]-s[0]*e[2],s[0]*e[1]-s[1]*e[0]]
    const angle=p=>Math.atan2(p[0]*f[0]+p[1]*f[1]+p[2]*f[2],p[0]*e[0]+p[1]*e[1]+p[2]*e[2])
    return list.sort((p,q)=>angle(p)-angle(q))
  })
}

function plates({seed,id,level,radii,shrinkage}) {
  const r=stream(seed,id,'concretion/plates'),noise=createRockNoise(Math.floor(r()*1e6)+3)
  const count=Math.round(clamp(28+radii[0]*13,26,54)*(level===2?.62:1))
  const network=weld(sphereCells(count,r),{tolerance:1e-6,merge:.3/Math.sqrt(count)})
  const p=[],color=[],faces=[]
  const w0=(.006+.03*shrinkage)*(.75+.5*r())
  const tint=network.loops.map(()=>.86+.28*r())
  const scale=Math.max(...radii)
  const lost=network.loops.map(()=>r()<.1+.16*shrinkage?.02+.022*r():0)
  const place=(d,depth,name,w,cell)=>{
    const relief=.042*noise.fbm3(d[0]*1.9,d[1]*1.9,d[2]*1.9,3)
    // The rind spalls from single plates and exposes a slightly smaller ball.
    const loss=name==='mid'||name==='core'||name==='shoulder'?lost[cell]:0
    const drop=name==='vein'?-w*.62-.001:name==='rim'?-w*.22:name==='shoulder'?-.0015:.0045
    const s=1+relief+drop-loss
    p.push(d[0]*radii[0]*s,d[1]*radii[1]*s,d[2]*radii[2]*s)
    const stain=.86+.24*(noise.fbm3(d[0]*3.1+7,d[1]*3.1,d[2]*3.1,3)+.4)
    const base=name==='vein'?tones.vein.map((v,k)=>lerp(tones.crust[k]*.42,v*.74,ramp(.25,.8,noise.fbm3(d[0]*4+2,d[1]*4,d[2]*4,2)*.8+.62))):
      name==='rim'?tones.rim.map(v=>v*1.25):tones.crust.map(v=>v*tint[cell]*(loss?.84:1))
    color.push(...base.map(v=>v*stain))
    return p.length/3-1
  }
  meshCells(network,{split:level===0?3:level===1?2:1,normalize:unit,
    wiggle:(q,a,b,key)=>{
      const f=stream(seed,id,'edge/'+key),j=dist(a,b)*.13
      return q.map(v=>v+(f()-.5)*j)
    },
    width:()=>w0,place,
    face:(a,b,c)=>faces.push(a,b,c),
    rows:[['rim',w=>w],['shoulder',w=>w*1.4+.02],...(level===0?[['mid',(w,d)=>d*.55]]:[])]
  })
  return {p,color,faces,scale}
}
const dist=(a,b)=>Math.hypot(...a.map((v,k)=>v-b[k]))

// Cut the closed ball at `offset` along the unit normal. Points close to
// the plane move onto it, which avoids slivers beside the broken rim.
function halve({p,color,faces,scale},normal,offset) {
  const n=p.length/3,side=new Float64Array(n),points=p.slice(),tone=color.slice(),kept=[],cuts=new Map()
  for(let k=0;k<n;k++) {
    side[k]=p[3*k]*normal[0]+p[3*k+1]*normal[1]+p[3*k+2]*normal[2]-offset
    if(Math.abs(side[k])<scale*.022) {
      for(let j=0;j<3;j++)points[3*k+j]-=side[k]*normal[j]
      side[k]=0
    }
  }
  const cross=(a,b)=>{
    const key=a<b?a+'/'+b:b+'/'+a
    if(!cuts.has(key)) {
      const t=side[a]/(side[a]-side[b])
      cuts.set(key,points.length/3)
      for(let j=0;j<3;j++){points.push(lerp(points[3*a+j],points[3*b+j],t));tone.push(lerp(tone[3*a+j],tone[3*b+j],t))}
    }
    return cuts.get(key)
  }
  for(let k=0;k<faces.length;k+=3) {
    const tri=[faces[k],faces[k+1],faces[k+2]]
    if(!tri.some(v=>side[v]<0))continue
    const poly=[]
    for(let j=0;j<3;j++) {
      const a=tri[j],b=tri[(j+1)%3]
      if(side[a]<=0)poly.push(a)
      if(side[a]*side[b]<0)poly.push(cross(a,b))
    }
    for(let j=2;j<poly.length;j++)kept.push(poly[0],poly[j-1],poly[j])
  }
  const open=new Map()
  for(let k=0;k<kept.length;k++) {
    const a=kept[k],b=kept[k%3===2?k-2:k+1]
    if(open.get(b)?.has(a))open.get(b).delete(a)
    else {if(!open.has(a))open.set(a,new Set());open.get(a).add(b)}
  }
  const next=new Map([...open].filter(([,s])=>s.size).map(([a,s])=>[a,[...s][0]]))
  const start=next.keys().next().value,rim=[start]
  for(let v=next.get(start);v!==start&&rim.length<=next.size;v=next.get(v))rim.push(v)
  return {points,tone,kept,rim}
}

function split(shell,options,center,normal,offset) {
  const {seed,id,level,shrinkage}=options
  const ball=plates(options),half=halve(ball,normal,offset)
  const r=stream(seed,id,'concretion/septaria'),noise=createRockNoise(Math.floor(r()*1e6)+11)
  const remap=new Map()
  const put=v=>{
    if(!remap.has(v)) {
      const q=half.points.slice(3*v,3*v+3)
      remap.set(v,shell.vertex(q.map((c,k)=>c+center[k]),half.tone.slice(3*v,3*v+3),q))
    }
    return remap.get(v)
  }
  // Orthonormal frame on the broken face.
  const e=unit(Math.abs(normal[1])<.9?[normal[2],0,-normal[0]]:[1,0,0])
  const f=[normal[1]*e[2]-normal[2]*e[1],normal[2]*e[0]-normal[0]*e[2],normal[0]*e[1]-normal[1]*e[0]]
  const flat=q=>[q[0]*e[0]+q[1]*e[1]+q[2]*e[2],q[0]*f[0]+q[1]*f[1]+q[2]*f[2]]
  const rim=half.rim.map(v=>({v,q:flat(half.points.slice(3*v,3*v+3))}))
  const m=rim.reduce((s,{q})=>[s[0]+q[0]/rim.length,s[1]+q[1]/rim.length],[0,0])
  const R=Math.min(...rim.map(({q})=>Math.hypot(q[0]-m[0],q[1]-m[1])))*.9
  const sides=[26,18,12][level]
  const outline=Array.from({length:sides},(_,k)=>[Math.cos(k/sides*2*Math.PI)*R,Math.sin(k/sides*2*Math.PI)*R])
  const {cells}=crackNetwork(outline,R*(level===2?.72:.5),r,{relax:1,jitter:1})
  const pinned=([x,y])=>Math.hypot(x,y)>R*(Math.cos(Math.PI/sides)-.002)
  const network=weld(cells.filter(c=>c.length>2).map(c=>c.map(p=>[p.x,p.y])),{tolerance:R*1e-6,merge:R*.075,pinned})
  const w0=R*(.018+.082*shrinkage)
  const width=([x,y])=>{
    const d=Math.hypot(x,y)/R
    // Shrinkage cracks gape at the centre and pinch out before the rind.
    const vein=noise.fbm2(x/R*2.3+4,y/R*2.3,2)
    return Math.max(R*.004,w0*Math.max(0,1-d**1.8)*clamp(.79+1.23*vein,.17,1.44))
  }
  const tint=network.loops.map(()=>.84+.32*r())
  const world=(x,y,z)=>e.map((v,k)=>(m[0]+x)*v+(m[1]+y)*f[k]+(offset+z)*normal[k])
  const place=([x,y],depth,name,w,cell)=>{
    const rough=R*.024*noise.fbm2(x/R*3,y/R*3,3)*ramp(1,.6,Math.hypot(x,y)/R)
    const z=name==='vein'?-w*1.15:name==='rim'?-w*.12:name==='shoulder'?R*.004:R*.008
    const wide=ramp(R*.02,R*.085,w)
    const margin=ramp(.9,.985,Math.hypot(x,y)/R)
    const tone=name==='vein'?tones.vein.map((v,k)=>lerp(lerp(v*.92,tones.spar[k],wide),tones.mud[k]*.86,margin)):
      name==='rim'?tones.rim.map((v,k)=>lerp(v,tones.mud[k]*.92,margin)):tones.mud.map(v=>v*tint[cell]*(name==='core'?1.12:1))
    const q=world(x,y,z+rough)
    const vertex=shell.vertex(q.map((c,k)=>c+center[k]),tone,q)
    shell.fresh.push(vertex)
    return vertex
  }
  shell.body(()=>{
    for(const v of half.kept)shell.indices.push(put(v))
    const cap=shell.indices.length
    const facing=(a,b,c)=>shell.face(a,b,c)
    meshCells(network,{split:[4,2,1][level],width,place,face:facing,
      wiggle:(q,a,b,key)=>{
        // Keep the outline fixed so that the zipper below has one margin.
        if(pinned(a)&&pinned(b))return q
        const s=stream(seed,id,'septum/'+key),j=dist(a,b)*.17
        return q.map(v=>v+(s()-.5)*j)
      },
      rows:[['rim',w=>w],['shoulder',w=>w*1.22+R*.022],...(level===0?[['mid',(w,d)=>d*.6]]:[])]
    })
    // Directed boundary of the network, found by cancelling interior edges.
    const open=new Map()
    for(let k=cap;k<shell.indices.length;k++) {
      const a=shell.indices[k],b=shell.indices[k%3===2?k-2:k+1]
      if(!open.delete(b+'/'+a))open.set(a+'/'+b,[a,b])
    }
    const edge=new Map(open.values()),inner=[edge.keys().next().value]
    for(let v=edge.get(inner[0]);v!==inner[0]&&inner.length<=edge.size;v=edge.get(v))inner.push(v)
    zip(shell,inner,rim.map(({v})=>put(v)),v=>{
      const q=flat([0,1,2].map(k=>shell.positions[3*v+k]-center[k]))
      return Math.atan2(q[1]-m[1],q[0]-m[0])
    },facing)
  })
}
// Triangulate the annulus between two loops around a common centre. Both
// keep their own vertex order. Angles only decide which side advances.
function zip(shell,inner,outer,angle,face) {
  const prepare=loop=>{
    const at=loop.map(angle),turn=(a,b)=>Math.atan2(Math.sin(b-a),Math.cos(b-a))
    const total=at.reduce((s,a,k)=>s+turn(a,at[(k+1)%at.length]),0)
    if(total<0){loop=loop.slice().reverse();at.reverse()}
    const start=at.indexOf(Math.min(...at)),n=loop.length
    const ids=[loop[start]],along=[at[start]]
    for(let k=1;k<=n;k++) {
      const p=(start+k-1)%n,q=(start+k)%n
      ids.push(loop[q]);along.push(along.at(-1)+turn(at[p],at[q]))
    }
    return {ids,along,n}
  }
  const a=prepare(inner),b=prepare(outer)
  let i=0,j=0
  while(i<a.n||j<b.n) {
    if(i<a.n&&(j>=b.n||a.along[i+1]<=b.along[j+1])){face(a.ids[i],b.ids[j],a.ids[i+1]);i++}
    else {face(a.ids[i],b.ids[j],b.ids[j+1]);j++}
  }
}

// Icosphere for the merged, bulbous growth of cemented sand.
export function sphere(level) {
  const g=(1+Math.sqrt(5))/2
  let p=[[-1,g,0],[1,g,0],[-1,-g,0],[1,-g,0],[0,-1,g],[0,1,g],[0,-1,-g],[0,1,-g],[g,0,-1],[g,0,1],[-g,0,-1],[-g,0,1]].map(unit)
  let f=[0,11,5,0,5,1,0,1,7,0,7,10,0,10,11,1,5,9,5,11,4,11,10,2,10,7,6,7,1,8,3,9,4,3,4,2,3,2,6,3,6,8,3,8,9,4,9,5,2,4,11,6,2,10,8,6,7,9,8,1]
  for(let n=0;n<level;n++) {
    const mids=new Map(),out=[]
    const mid=(a,b)=>{
      const key=a<b?a+'/'+b:b+'/'+a
      if(!mids.has(key))mids.set(key,p.push(unit(p[a].map((v,k)=>v+p[b][k])))-1)
      return mids.get(key)
    }
    for(let k=0;k<f.length;k+=3) {
      const [a,b,c]=[f[k],f[k+1],f[k+2]],x=mid(a,b),y=mid(b,c),z=mid(c,a)
      out.push(a,x,z,b,y,x,c,z,y,x,y,z)
    }
    f=out
  }
  return {p,f}
}

function trovant(shell,{seed,id,level,size:[W,H,D],growth}) {
  const r=stream(seed,id,'trovant'),noise=createRockNoise(Math.floor(r()*1e6)+7)
  const balls=[[0,0,0,.56]]
  const count=1+Math.round(growth*5+r()*2)
  for(let k=0;k<count;k++) {
    const a=k*2.4+r()*1.1,s=.2+.23*r(),h=(r()-.42)*.78
    const d=.52+.1*r()
    balls.push([Math.cos(a)*d,h,Math.sin(a)*d,s])
  }
  const field=(x,y,z)=>{
    let d=1e3
    for(const [a,b,c,s] of balls)d=smin(d,Math.hypot(x-a,y-b,z-c)-s,.105)
    // Uneven cementation leaves a broken lip on the resistant side.
    const seam=noise.fbm3(x*2.7,y*12,z*2.7,2)
    return d-.016*seam-.034*noise.fbm3(x*2.6,y*2.6,z*2.6,3)
  }
  const {p,f}=sphere([4,3,2][level])
  shell.body(()=>{
    const ids=p.map(d=>{
      // Every ray leaves the central ball, so the last crossing is visible.
      let t=1.3
      for(let k=0;k<40;k++){const s=field(d[0]*t,d[1]*t,d[2]*t);t-=s*.7;if(s<4e-4)break}
      t=Math.max(t,.3)
      const q=[d[0]*t*W/1.7,d[1]*t*H/1.35,d[2]*t*D/1.7]
      const crease=clamp(1-field(d[0]*(t+.09),d[1]*(t+.09),d[2]*(t+.09))/.09)
      const tone=(1.05-.38*crease)*(.92+.2*noise.fbm3(d[0]*3,d[1]*9,d[2]*3,3))
      return shell.vertex(q,[tone*1.13,tone*1.02,tone*.86],q)
    })
    for(let k=0;k<f.length;k+=3)shell.face(ids[f[k]],ids[f[k+1]],ids[f[k+2]])
  })
}

export function concretion(options) {
  const shell=new Shell(),{form,seed,id,size:[W,H,D]}=options
  const radii=[W/2,H/2,D/2]
  if(form==='trovant')trovant(shell,options)
  else if(form==='split') {
    const r=stream(seed,id,'concretion/break')
    const pitch=.2+.22*r(),yaw=(r()-.5)*.3
    const normal=unit([Math.sin(yaw)*Math.cos(pitch),Math.sin(pitch),Math.cos(yaw)*Math.cos(pitch)])
    split(shell,{...options,radii},[0,0,0],normal,Math.min(...radii)*(.03+.12*r()))
  }else {
    const {p,color,faces}=plates({...options,radii})
    shell.body(()=>{
      for(let k=0;k<p.length;k+=3)shell.vertex(p.slice(k,k+3),color.slice(k,k+3))
      shell.indices.push(...faces)
    })
  }
  return shell
}
