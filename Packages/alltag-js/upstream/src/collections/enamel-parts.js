// Shared construction for the enamel kitchen collection. Pressed sheet steel
// with an inside liner, rolled dark rims, riveted straps and hollow spouts.
import { BufferGeometry, Float32BufferAttribute } from 'three'
import { profileGrid, paintOf } from '../geometry.js'
import { add, sub, mul, dot, cross, unit, clamp, sample } from '../math.js'

export const tau=Math.PI*2
// Sheet plus both enamel coats.
export const SHEET=.0012
const UP=[0,1,0],ACROSS=[1,0,0]

export function palette(plan) {
  const coat=paintOf(plan)
  return {coat,liner:0xeee8da,rim:0x1f2833,ground:0x2e353c,rust:0x6a432c,
    steel:0x55564f,wire:0x7a7c73,wood:0x8f6439,knob:0x1f1d1b,mark:luma(coat)<.32?0xe9e3d3:0x1f2833}
}
function luma(c) {
  const v=typeof c==='string'?parseInt(c.slice(1),16):c
  return (.299*(v>>16&255)+.587*(v>>8&255)+.114*(v&255))/255
}

// Lightly clouded enamel: a low-frequency brightness field, never a hue shift.
export function mottle(plan,id,amount=.075) {
  const p=Array.from({length:5},(_,i)=>sample(plan.seed,id,'mottle',i)*tau)
  return (x,y,z)=>{
    const n=Math.sin(71*x+p[0])*Math.sin(67*z+p[1])+.7*Math.sin(113*y+43*x+p[2])+
      .6*Math.sin(151*(x-z)+p[3])*Math.sin(97*y+p[4])
    return 1-amount*clamp(.5+.21*n)
  }
}
// Abrasion at the rim and foot, soot under a stove pot.
export const rimWear=(top,base=.2)=>(x,y)=>y>top-.007?.78:y<.004?.7:base
export const soot=(k=.6)=>(x,y,z,ny)=>y<.012||ny<-.55?k:.08

// Outer radius and outward normal of a revolved profile at height y.
export function wallAt(profile,y) {
  for (let i=profile.length-1;i>0;i--) {
    const [r1,y1]=profile[i],[r0,y0]=profile[i-1]
    if (y1!==y0&&(y-y0)*(y-y1)<=0) {
      const k=(y-y0)/(y1-y0),dr=r1-r0,dy=y1-y0,d=Math.hypot(dr,dy),s=Math.sign(dy)
      return {r:r0+k*dr,nr:s*dy/d,ny:-s*dr/d}
    }
  }
  return {r:profile.at(-1)[0],nr:1,ny:0}
}
// Inner skin of a sheet profile, offset against the outward normal.
export function inset(profile,t,axis=true) {
  return profile.map((p,i)=>{
    const a=profile[Math.max(0,i-1)],c=profile[Math.min(profile.length-1,i+1)]
    const dx=c[0]-a[0],dy=c[1]-a[1],d=Math.hypot(dx,dy)||1
    const r=p[0]-t*dy/d
    return [axis?Math.max(0,r):r,p[1]+t*dx/d]
  })
}
// Spun or pressed surface. deform bends a lip or spout, oval squeezes Z,
// ring replaces the circle with any closed section such as a rounded oblong.
function section(r,y,a,o) {
  if (o.ring) return o.ring(r,y,a)
  const [rr,yy]=o.deform?o.deform(r,y,a):[r,y]
  return [rr*Math.cos(a),yy,rr*Math.sin(a)*(o.oval??1)]
}
export function revolve(b,id,slot,profile,o={}) {
  const n=o.n??b.detail(48,28,16)
  const rows=profile.map(([r,y])=>Array.from({length:n},(_,i)=>section(r,y,i*tau/n,o)))
  const {n:_n,oval,ring,deform,...rest}=o
  b.add(id,slot,profileGrid(rows,true,true),rest)
}
// Coloured outside, pale liner inside, joined under a rolled rim.
export function shell(b,id,outer,o={}) {
  const {coat,liner,t=SHEET,wear,dirt,shade,linerWear=.22,linerDirt=.12,...shape}=o
  const inner=inset(outer,t,!shape.ring).reverse()
  revolve(b,id+'.coat','enamel',outer,{...shape,color:coat,wear,dirt,shade})
  revolve(b,id+'.liner','enamel',inner,{...shape,color:liner,wear:linerWear,dirt:linerDirt,shade})
  return inner
}
// Rolled bead that follows the same section as its shell.
export function hoop(b,id,r,y,rt,o={}) {
  const n=o.n??b.detail(48,28,16),sides=o.sides??b.detail(8,8,4)
  const opts={color:o.color,wear:o.wear??.8,dirt:o.dirt??0}
  if (!o.deform&&!o.ring&&(o.oval??1)===1) return b.ring(id,'enamel',[0,y,0],r,rt,{...opts,n,sides})
  const path=Array.from({length:n},(_,i)=>section(r,y,i*tau/n,o))
  b.tube(id,'enamel',path,rt,{...opts,closed:true,steps:n*b.detail(2,1,1),sides})
}
// Bare iron where the foot ring rubs the stove plate, and a pressed base ring.
export function footWear(b,id,foot,o={}) {
  const n=b.detail(48,28,16),oval=o.oval??1
  if (oval===1) b.ring(id+'.foot.iron','steel',[0,.0006,0],foot,.0006,{n,sides:b.detail(8,8,4),color:0x34322e,wear:.9})
  else b.tube(id+'.foot.iron','steel',Array.from({length:n},(_,i)=>[foot*Math.cos(i*tau/n),.0006,foot*oval*Math.sin(i*tau/n)]),
    .0006,{closed:true,steps:n,sides:b.detail(8,8,4),color:0x34322e,wear:.9})
  if (!b.far) b.ring(id+'.base.stamp','steel',[0,.0036,0],foot*.55,.0008,
    {n:b.detail(40,20,8),sides:6,color:0x4b4a45,wear:.4,dirt:.5})
}

// Knocked-off enamel: dark ground coat with bare, rusting steel in the middle.
export function chipAt(b,plan,id,at,normal,size) {
  if (b.far) return
  const k=7,s=plan.seed
  const outline=Array.from({length:k},(_,i)=>{
    const a=i*tau/k,r=size*(.62+.48*sample(s,id,i))
    return [r*Math.cos(a),r*.74*Math.sin(a)]
  })
  const n=unit(normal),rot=[Math.atan2(-n[1],n[2]),Math.asin(clamp(n[0],-1,1)),sample(s,id,'spin')*tau]
  b.plate(id+'.ground','steel',outline,.00025,{at:add(at,mul(n,.00016)),rot,color:0x2e353c,bevel:0,wear:.2})
  b.plate(id+'.bare','steel',outline.map(p=>mul(p,.52)),.00025,{at:add(at,mul(n,.00034)),rot,color:0x6a432c,bevel:0,dirt:.4})
}
export function scatterChips(b,plan,id,outer,count,[y0,y1],o={}) {
  const k=b.detail(count,Math.ceil(count/2),0),oval=o.oval??1
  for (let i=0;i<k;i++) {
    const u=sample(plan.seed,id,i,'y'),a=tau*sample(plan.seed,id,i,'a')
    const y=y0+(y1-y0)*(o.rimBias?1-u*u:u),w=wallAt(outer,y)
    const c=Math.cos(a),s=Math.sin(a)
    chipAt(b,plan,id+'.'+i,[w.r*c,y,w.r*s*oval],[w.nr*c,w.ny,w.nr*s/oval],.0013+.0022*sample(plan.seed,id,i,'s'))
  }
}
// Domed rivet head; normal points out of the sheet it closes.
export function rivet(b,id,at,normal,r=.0026,color=0x4d4e48) {
  if (b.far) return
  b.ball(id,'steel',at,[r,r*.45,r],{axis:normal,n:b.detail(10,8,6),color,wear:.55,dirt:.2})
}

// Flat strip with rounded edges along a path. Width lies along hint.
export function band(b,id,slot,path,width,thick,hint,o={}) {
  const k=o.sides??b.detail(16,8,8),last=path.length-1,rows=[]
  path.forEach((p,i)=>{
    const T=unit(sub(path[Math.min(last,i+1)],path[Math.max(0,i-1)]))
    const W=unit(sub(hint,mul(T,dot(hint,T)))),N=cross(T,W)
    const w=(typeof width==='function'?width(i/last):width)*.5,h=thick*.5
    rows.push(Array.from({length:k},(_,j)=>{
      const c=Math.cos(j*tau/k),s=Math.sin(j*tau/k)
      return add(p,add(mul(W,w*Math.sign(c)*Math.abs(c)**.3),mul(N,h*Math.sign(s)*Math.abs(s)**.3)))
    }))
  })
  rows.unshift(rows[0].map(()=>path[0].slice()))
  rows.push(rows.at(-1).map(()=>path[last].slice()))
  const {sides,...rest}=o
  b.add(id,slot,profileGrid(rows,false,true),rest)
}
// Round tapering tube. bore leaves the end open with a real inner wall.
export function pipe(b,id,slot,path,radius,o={}) {
  const k=o.sides??b.detail(18,10,6),last=path.length-1,R=typeof radius==='function'?radius:()=>radius
  const frames=[]
  let W=null
  path.forEach((p,i)=>{
    const T=unit(sub(path[Math.min(last,i+1)],path[Math.max(0,i-1)]))
    if (!W) {const h=o.hint??(Math.abs(T[1])<.9?UP:ACROSS);W=unit(cross(T,cross(h,T)))}
    else W=unit(sub(W,mul(T,dot(W,T))))
    frames.push({p,W,N:cross(T,W)})
  })
  const ring=(f,r)=>Array.from({length:k},(_,j)=>add(f.p,add(mul(f.W,r*Math.cos(j*tau/k)),mul(f.N,r*Math.sin(j*tau/k)))))
  const rows=frames.map((f,i)=>ring(f,R(i/last)))
  if (o.bore) for (let i=last;i>=Math.max(0,last-(o.boreRows??last));i--) rows.push(ring(frames[i],R(i/last)-o.bore))
  else rows.push(rows.at(-1).map(()=>path[last].slice()))
  if (o.capStart) rows.unshift(rows[0].map(()=>path[0].slice()))
  const {sides,hint,bore,boreRows,capStart,...rest}=o
  b.add(id,slot,profileGrid(rows,false,true),rest)
}
// Stamped sheet in the plane of u and v, with real holes. lift dishes it.
export function flat(b,id,slot,outline,thick,{origin,u,v},o={}) {
  const n=cross(u,v),{lift,...rest}=o
  b.plate(id,slot,outline,thick,{bevel:0,...rest,warp:(x,y,z)=>{
    const h=z+(lift?lift(x,y):0)
    return [0,1,2].map(i=>origin[i]+u[i]*x+v[i]*y+n[i]*h)
  }})
}
// Rounded tab outline: straight sides from y0 to y1, semicircular end.
export function tab(w,y0,y1,k=8) {
  const r=w/2,pts=[[-r,y0],[r,y0]]
  for (let i=0;i<=k;i++) {const a=Math.PI*i/k;pts.push([r*Math.cos(a),y1+r*Math.sin(a)])}
  return pts
}

// Perforated conical sheet in square cells. Pierced cells carry a round hole
// with a dark punched edge; both faces get analytic cone normals.
export function perforated(b,id,{r0,y0,r1,y1,cols,rows,hole,pierced,coat,liner,edge,t=SHEET,shade,wear,dirt}) {
  const k=b.detail(16,8,8),S=Math.hypot(r1-r0,y1-y0),nr=(y1-y0)/S,ny=-(r1-r0)/S
  const at=(a,s,h)=>{
    const f=s/S,r=r0+(r1-r0)*f+h*nr
    return [r*Math.cos(a),y0+(y1-y0)*f+h*ny,r*Math.sin(a)]
  }
  const faceNormal=a=>[nr*Math.cos(a),ny,nr*Math.sin(a)]
  const front=soup(),back=soup(),walls=soup()
  const da=tau/cols,ds=S/rows
  for (let c=0;c<cols;c++) for (let r=0;r<rows;r++) {
    const a0=c*da,s0=r*ds,open=pierced(c,r)
    const rm=r0+(r1-r0)*(s0+ds/2)/S
    const hu=hole/(da*rm/2),hv=hole/(ds/2)
    const cell=([u,v])=>[a0+da*(u+1)/2,s0+ds*(v+1)/2]
    const edgeP=[],holeP=[]
    for (let j=0;j<k;j++) {
      const p=j*tau/k,cu=Math.cos(p),sv=Math.sin(p),m=Math.max(Math.abs(cu),Math.abs(sv))
      edgeP.push(cell([cu/m,sv/m]))
      holeP.push(cell(open?[cu*hu,sv*hv]:[0,0]))
    }
    for (const [mesh,h,sign] of [[front,t/2,1],[back,-t/2,-1]]) for (let j=0;j<k;j++) {
      const e0=edgeP[j],e1=edgeP[(j+1)%k],i0=holeP[j],i1=holeP[(j+1)%k]
      const P=([a,s])=>at(a,s,h),N=([a])=>mul(faceNormal(a),sign)
      mesh.tri([P(e0),P(e1),P(i1)],[N(e0),N(e1),N(i1)],[e0,e1,i1],rm)
      if (open) mesh.tri([P(e0),P(i1),P(i0)],[N(e0),N(i1),N(i0)],[e0,i1,i0],rm)
    }
    if (open) {
      const centre=at(a0+da/2,s0+ds/2,0)
      for (let j=0;j<k;j++) {
        const i0=holeP[j],i1=holeP[(j+1)%k]
        const q=[at(...i0,t/2),at(...i1,t/2),at(...i1,-t/2),at(...i0,-t/2)]
        const toward=q.map(p=>unit(sub(centre,p).map((v,n)=>v-faceNormal(i0[0])[n]*dot(sub(centre,p),faceNormal(i0[0])))))
        walls.tri([q[0],q[1],q[2]],[toward[0],toward[1],toward[2]],[i0,i1,i1],rm)
        walls.tri([q[0],q[2],q[3]],[toward[0],toward[2],toward[3]],[i0,i1,i0],rm)
      }
    }
  }
  b.add(id+'.coat','enamel',front.geometry(),{color:coat,shade,wear,dirt})
  b.add(id+'.liner','enamel',back.geometry(),{color:liner,shade,wear:.25,dirt:.18})
  b.add(id+'.punched','enamel',walls.geometry(),{color:edge,wear:.7,dirt:.3})
}
function soup() {
  const p=[],n=[],uv=[]
  return {
    tri(P,N,param,rm) {
      const g=cross(sub(P[1],P[0]),sub(P[2],P[0]))
      const order=dot(g,add(add(N[0],N[1]),N[2]))<0?[0,2,1]:[0,1,2]
      for (const i of order) {p.push(...P[i]);n.push(...N[i]);uv.push(param[i][0]*rm/.64,param[i][1]/.64)}
    },
    geometry() {
      const g=new BufferGeometry()
      g.setAttribute('position',new Float32BufferAttribute(p,3))
      g.setAttribute('normal',new Float32BufferAttribute(n,3))
      g.setAttribute('uv',new Float32BufferAttribute(uv,2))
      return g
    }
  }
}

// Pressed lid that bears on a rolled rim and is centred by a short skirt.
// Returns the height of the knob top.
export function potLid(b,plan,id,{Rr,Yr,rt,dh,sd,knob=1,knobStyle='bakelite'},P) {
  const Yb=Yr+rt+.0002,Rs=Rr-rt-.003,Ro=Rr+.004,n=b.detail(48,28,16)
  const under=[[0,Yb+dh-.0028],[Rs*.55,Yb+dh*.72-.0026],[Rs*.88,Yb+dh*.3-.002],[Rs-.0012,Yb+.0004],
    [Rs-.0009,Yb-sd],[Rs+.0006,Yb-sd],[Rs+.0006,Yb],[Ro-.002,Yb]]
  const top=[[Ro-.002,Yb],[Ro,Yb+.0011],[Ro-.0004,Yb+.0029],[Ro-.005,Yb+.0034],
    [Rs*.88,Yb+dh*.3+.0006],[Rs*.55,Yb+dh*.72],[0,Yb+dh]]
  revolve(b,id+'.under','enamel',under,{n,color:P.liner,wear:.25,dirt:.2})
  revolve(b,id+'.top','enamel',top,{n,color:P.coat,shade:mottle(plan,id),
    wear:(x,y,z)=>Math.hypot(x,z)>Ro-.006?.82:.24,dirt:.1})
  b.ring(id+'.edge','enamel',[0,Yb+.0017,0],Ro-.0006,.0012,{n,sides:b.detail(8,6,4),color:P.rim,wear:.85})
  const y=Yb+dh-.0004,s=knob
  if (knobStyle==='bakelite') {
    revolve(b,id+'.knob','enamel',[[0,y],[.0085*s,y],[.008*s,y+.005*s],[.0075*s,y+.011*s],[.013*s,y+.014*s],
      [.0155*s,y+.018*s],[.014*s,y+.021*s],[.0075*s,y+.0228*s],[0,y+.023*s]],{n:b.detail(24,14,8),color:P.knob,wear:.3})
    b.ball(id+'.screw','steel',[0,Yb+dh-.0032,0],[.0045,.0018,.0045],{n:b.detail(10,8,6),color:0x5a5a52,wear:.4})
    return y+.023*s
  }
  // Pressed enamel knob, hollow underneath like the lid itself.
  revolve(b,id+'.knob','enamel',[[0,y],[.006*s,y],[.0055*s,y+.0045*s],[.009*s,y+.0075*s],[.0105*s,y+.0115*s],
    [.009*s,y+.0155*s],[.005*s,y+.0175*s],[0,y+.018*s]],{n:b.detail(24,14,8),color:P.coat,wear:.6})
  b.ring(id+'.knob.rim','enamel',[0,y+.0115*s,0],.0102*s,.0009,{n:b.detail(24,14,8),sides:b.detail(6,5,4),color:P.rim,wear:.8})
  return y+.018*s
}
