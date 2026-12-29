import { BufferGeometry, Float32BufferAttribute } from 'three'
import { bend, circle, profileGrid } from '../geometry.js'
import { add, sub, mul, dot, cross, unit, sample } from '../math.js'

export const tau=Math.PI*2
export const lerp=(a,b,t)=>a+(b-a)*t
export const mix=(a,b,t)=>a.map((v,i)=>v+(b[i]-v)*t)
// Point on segment a-b at height y.
export const atY=(a,b,y)=>mix(a,b,(y-a[1])/(b[1]-a[1]))

// Counter-clockwise sections in (side, normal). Corner arcs give the
// radiused edges of planed or cast members; flat faces stay exact.
export function rect(w,h,r=0,k=2) {
  if (!(r>0)||k<1) return [[-w/2,-h/2],[w/2,-h/2],[w/2,h/2],[-w/2,h/2]]
  r=Math.min(r,w*.45,h*.45)
  const pts=[]
  for (const [cx,cy,a0] of [[w/2-r,-h/2+r,-Math.PI/2],[w/2-r,h/2-r,0],[-w/2+r,h/2-r,Math.PI/2],[-w/2+r,-h/2+r,Math.PI]]) {
    for (let i=0;i<=k;i++) {const a=a0+i*Math.PI/2/k; pts.push([cx+r*Math.cos(a),cy+r*Math.sin(a)])}
  }
  return pts
}

const pick=t=>unit(Math.abs(t[0])<.9?sub([1,0,0],mul(t,t[0])):sub([0,1,0],mul(t,t[1])))
// Parallel-transported frames unless a side vector (or function of index) is given.
function frames(path,side,closed) {
  const n=path.length,out=[]
  let prev=null
  for (let i=0;i<n;i++) {
    const a=path[closed?(i-1+n)%n:Math.max(i-1,0)],c=path[closed?(i+1)%n:Math.min(i+1,n-1)]
    let t=sub(c,a)
    t=Math.hypot(...t)<1e-12?prev?.t??[0,1,0]:unit(t)
    let s=side?(typeof side==='function'?side(i,path[i]):side):prev?prev.s:pick(t)
    s=sub(s,mul(t,dot(s,t)))
    s=Math.hypot(...s)<1e-6?pick(t):unit(s)
    out.push(prev={t,s,n:cross(t,s)})
  }
  return out
}

function cap(b,id,slot,pts,normal,o) {
  const m=pts.length,c=mul(pts.reduce(add,[0,0,0]),1/m)
  const u=unit(sub(pts[0],c)),w=cross(normal,u)
  const pos=[...c],nor=[...normal],uv=[0,0],idx=[]
  for (const p of pts) {
    const d=sub(p,c)
    pos.push(...p);nor.push(...normal);uv.push(dot(d,u)/.64,dot(d,w)/.64)
  }
  for (let i=0;i<m;i++) idx.push(0,1+i,1+(i+1)%m)
  const g=new BufferGeometry()
  g.setAttribute('position',new Float32BufferAttribute(pos,3))
  g.setAttribute('normal',new Float32BufferAttribute(nor,3))
  g.setAttribute('uv',new Float32BufferAttribute(uv,2))
  g.setIndex(idx)
  b.add(id,slot,g,o)
}

// Sweep a closed section along a path. Ends are capped unless the member
// disappears inside a joint or is closed into a ring.
export function sweep(b,id,slot,path,section,o={}) {
  const {side,closed=false,scale,caps=true,...rest}=o
  const f=frames(path,side,closed),last=path.length-1
  const rows=path.map((p,i)=>{
    const k=scale?scale(i/last):1
    return section.map(([u,v])=>add(p,add(mul(f[i].s,u*k),mul(f[i].n,v*k))))
  })
  if (closed) rows.push(rows[0])
  b.add(id,slot,profileGrid(rows),rest)
  if (!closed&&caps) {
    cap(b,id+'.cap.a',slot,rows[0].slice().reverse(),mul(f[0].t,-1),rest)
    cap(b,id+'.cap.b',slot,rows[last],f[last].t,rest)
  }
}

// Round steamed or drawn member through corner points with circular bends.
export function bar(b,id,slot,points,r,o={}) {
  const {radius=.04,n=b.detail(14,9,6),closed=false,...rest}=o
  const path=!closed&&points.length>2?bend(points,radius,b.detail(6,4,2)):points
  sweep(b,id,slot,path,circle(r,n),{closed,...rest})
}

export function loop(corners,radius,steps) {
  const n=corners.length,start=mix(corners[n-1],corners[0],.5)
  return bend([start,...corners,start],radius,steps).slice(0,-1)
}
export function arc(c,r,a0,a1,n,plane='xz') {
  return Array.from({length:n+1},(_,i)=>{
    const a=lerp(a0,a1,i/n),u=r*Math.cos(a),v=r*Math.sin(a)
    return plane==='xz'?[c[0]+u,c[1],c[2]+v]:plane==='zy'?[c[0],c[1]+v,c[2]+u]:[c[0]+u,c[1]+v,c[2]]
  })
}

// Vertical glide or pad: its flat underside is exactly on y=0 at every LOD.
export function glide(b,id,x,z,r,h,o={}) {
  b.rod(id,o.slot??'rubber',[x,0,z],[x,h,z],r,{color:0x2f2c27,dirt:.6,n:b.detail(16,10,8),...o})
}

// Screw or bolt head with a driver slot at close range only.
export function screw(b,id,at,normal,r=.0034,o={}) {
  if (b.far) return
  const n=unit(normal)
  b.ball(id,o.slot??'steel',at,[r,r*.42,r],{axis:n,n:b.detail(10,7,5),color:o.color??0x6f6a5c,wear:.4})
  if (b.near) {
    const side=Math.abs(n[1])>.9?[1,0,0]:[0,1,0]
    const s=unit(cross(n,side))
    b.rod(id+'.slot','steel',add(at,add(mul(s,-r*.8),mul(n,r*.3))),add(at,add(mul(s,r*.8),mul(n,r*.3))),r*.16,
      {n:4,color:0x2d2a24})
  }
}

// Cane panel: real hexagonal mesh openings near, a woven sheet further away.
export function cane(b,id,outline,thick,o={}) {
  const {pitch=.0165,margin=.007,...rest}=o
  const holes=[]
  if (b.near) {
    const xs=outline.map(p=>p[0]),ys=outline.map(p=>p[1]),hr=pitch*.31
    const inside=(x,y)=>{
      let c=false
      for (let i=0,j=outline.length-1;i<outline.length;j=i++) {
        const [xi,yi]=outline[i],[xj,yj]=outline[j]
        if ((yi>y)!==(yj>y)&&x<(xj-xi)*(y-yi)/(yj-yi)+xi) c=!c
      }
      return c
    }
    for (let row=0,y=Math.min(...ys)+margin;y<Math.max(...ys)-margin;row++,y+=pitch*.866) {
      for (let x=Math.min(...xs)+margin+(row%2)*pitch/2;x<Math.max(...xs)-margin;x+=pitch) {
        if (Array.from({length:6},(_,k)=>k*Math.PI/3).every(a=>inside(x+(hr+margin*.5)*Math.cos(a),y+(hr+margin*.5)*Math.sin(a)))) {
          holes.push(Array.from({length:6},(_,k)=>[x+hr*Math.cos(k*Math.PI/3+Math.PI/6),y+hr*Math.sin(k*Math.PI/3+Math.PI/6)]))
        }
      }
    }
  }
  b.plate(id,'cloth',outline,thick,{color:0xcfae6c,bevel:.0004,...rest,holes})
}

// Over-under strip weave on a parametric surface S(u,v). Both directions are
// real ribbons whose crossing heights alternate, so the pattern reads in relief.
export function weave(b,id,S,{u:[u0,u1],v:[v0,v1],pitch,thick=.0018,lift=.0011,colors,seed=0,...o}) {
  const p=pitch*b.detail(1,1.5,2.6),k=b.far?0:lift,e=1e-4
  const nu=Math.max(2,Math.round((u1-u0)/p)),nv=Math.max(2,Math.round((v1-v0)/p))
  const us=Array.from({length:nu},(_,i)=>u0+(i+.5)*(u1-u0)/nu),vs=Array.from({length:nv},(_,j)=>v0+(j+.5)*(v1-v0)/nv)
  const N=(u,v)=>unit(cross(sub(S(u+e,v),S(u-e,v)),sub(S(u,v+e),S(u,v-e))))
  const P=(u,v,h)=>add(S(u,v),mul(N(u,v),h))
  const width=Math.min((u1-u0)/nu,(v1-v0)/nv)*.84,sec=rect(width,thick)
  us.forEach((u,i)=>{
    const ps=[[u,v0,0],...vs.map((v,j)=>[u,v,(i+j)%2?k:-k]),[u,v1,0]]
    sweep(b,id+'.warp.'+i,'cloth',ps.map(q=>P(...q)),sec,{caps:false,
      side:j=>sub(S(u+e,ps[j][1]),S(u-e,ps[j][1])),color:colors[0](i),...o})
  })
  vs.forEach((v,j)=>{
    const ps=[[u0,v,0],...us.map((u,i)=>[u,v,(i+j)%2?-k:k]),[u1,v,0]]
    sweep(b,id+'.weft.'+j,'cloth',ps.map(q=>P(...q)),sec,{caps:false,
      side:i=>sub(S(ps[i][0],v-e),S(ps[i][0],v+e)),color:colors[1](j),...o})
  })
}

export const jitter=(plan,...keys)=>.9+.2*sample(plan.seed,...keys)
