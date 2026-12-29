import { profileGrid, bend } from '../geometry.js'
import { add, mul, cross, unit, sample } from '../math.js'

export const tau=Math.PI*2
export const signs=[-1,1]

// Rigid local frame: p -> origin + x*ex + y*ey + z*ez. Columns stay
// orthonormal and right-handed so warped plates keep their outward faces.
export function frame(origin=[0,0,0],ex=[1,0,0],ey=[0,1,0]) {
  const ez=cross(ex,ey)
  const f=([x,y,z])=>[origin[0]+x*ex[0]+y*ey[0]+z*ez[0],origin[1]+x*ex[1]+y*ey[1]+z*ez[1],origin[2]+x*ex[2]+y*ey[2]+z*ez[2]]
  f.ex=ex;f.ey=ey;f.ez=ez;f.origin=origin
  return f
}
// Rotation about the local X axis through a pivot (y,z), as used by peg jaws.
export function aboutX(angle,py,pz) {
  const c=Math.cos(angle),s=Math.sin(angle)
  return ([x,y,z])=>[x,py+(y-py)*c-(z-pz)*s,pz+(y-py)*s+(z-pz)*c]
}

// Seeded tone variation for timber, cane and bristle in one family.
export function tone(plan,id,base,spread=.08) {
  const k=1+(sample(plan.seed,'tone',id)-.5)*2*spread
  const r=Math.min(255,((base>>16)&255)*k),g=Math.min(255,((base>>8)&255)*k),b=Math.min(255,(base&255)*k)
  return (Math.round(r)<<16)|(Math.round(g)<<8)|Math.round(b)
}

// Superellipse ring. p=2 is an ellipse, larger p squares the corners.
export function ring(a,c,y,n,p=2,phase=0) {
  return Array.from({length:n},(_,i)=>{
    const t=phase+tau*i/n,co=Math.cos(t),si=Math.sin(t),e=2/p
    return [a*Math.sign(co)*Math.abs(co)**e,y,c*Math.sign(si)*Math.abs(si)**e]
  })
}
// Thin sheet or glazed shell from a profile of [a,c,y] semi-axes. Profiles run
// up the outside, over the lip and down the inside, so the cavity stays open.
export function shell(b,id,slot,rows,o={}) {
  const n=o.n??b.detail(64,36,16)
  const geo=profileGrid(rows.map(([a,c,y])=>ring(a,c,y,n,o.p??2)),true)
  b.add(id,slot,geo,o)
}
// Bent wire path for a Catmull-Rom tube. Guide points a hair inside each end
// of every straight run hold the spline tangent on the run, so a floor wire
// cannot sag below its bend points however coarse the bend is.
export function wire(points,radius,steps,guard=.0015) {
  const path=bend(points,radius,Math.max(2,steps)),out=[path[0]]
  for (let i=1;i<path.length;i++) {
    const a=path[i-1],c=path[i],d=Math.hypot(c[0]-a[0],c[1]-a[1],c[2]-a[2])
    if (d>6*guard) for (const t of [guard/d,1-guard/d]) out.push(a.map((v,k)=>v+(c[k]-v)*t))
    out.push(c)
  }
  return out
}
export function loop(b,id,slot,a,c,y,r,o={}) {
  b.tube(id,slot,ring(a,c,y,o.points??48,o.p??2),r,{closed:true,steps:o.steps??b.detail(64,36,18),
    sides:o.sides??b.detail(8,6,4),...o})
}

// Helical thread around an axis. Used for clamp screws and pressure screws.
export function thread(b,id,slot,start,axis,length,radius,pitch,o={}) {
  const d=unit(axis),side=unit(Math.abs(d[1])<.9?cross(d,[0,1,0]):cross(d,[1,0,0])),other=cross(d,side)
  const turns=length/pitch,steps=Math.max(8,Math.round(turns*b.detail(10,6,4)))
  const path=Array.from({length:steps+1},(_,i)=>{
    const t=i/steps,a=t*turns*tau
    return add(add(start,mul(d,t*length)),add(mul(side,Math.cos(a)*radius),mul(other,Math.sin(a)*radius)))
  })
  b.tube(id,slot,path,o.wire??radius*.22,{steps:steps*b.detail(2,1,1),sides:b.detail(5,4,3),...o})
}

// Sprung wooden clothes peg in its local frame: length along Z with the jaw
// at -Z, legs stacked in Y, width in X. The coil sits in matching notches.
export function pegOutline(b,leg,length,pivot,top=false) {
  const L=length/2,t=leg,pts=[]
  const arc=(cz,r,from,to,n)=>{
    for (let i=0;i<=n;i++) {
      const a=from+(to-from)*i/n
      pts.push([cz+r*Math.cos(a),t+r*Math.sin(a)])
    }
  }
  const n=b.detail(7,4,2)
  pts.push([L,.0007],[L-.0007,0],[-L+.0018,0],[-L,.0016],[-L,t],[-L+.005,t],[-L+.0085,t-.0003])
  arc(-L+.0165,.0032,Math.PI,2*Math.PI,n)
  pts.push([-.012,t-.0009],[pivot-.0042,t-.0009],[pivot-.0028,t])
  arc(pivot,.0026,Math.PI,2*Math.PI,n)
  // Short fulcrum flats; the handle face falls away so the legs can rock shut.
  pts.push([pivot+.0028,t-.0001],[pivot+.0062,t-.0009],[L-.001,t-.003],[L,t-.0034])
  return top?pts.map(([z,y])=>[z,2*t-y]).reverse():pts
}
export function peg(b,id,T,{angle=0,topRig,baseRig,leg=.0065,length=.073,width=.0095,pivot=.004,color=0xb89c72,plan}) {
  const tint=plan?tone(plan,id,color,.07):color
  const rot=aboutX(angle,leg,pivot)
  const warp=f=>(u,v,w)=>T(f([-w,v,u]))
  const wood={color:tint,bevel:.0003,wear:.35,dirt:.32}
  b.plate(id+'.leg.base','wood',pegOutline(b,leg,length,pivot),width,{...wood,rig:baseRig,warp:warp(p=>p)})
  b.plate(id+'.leg.top','wood',pegOutline(b,leg,length,pivot,true),width,{...wood,rig:topRig,warp:warp(rot)})
  // Coil, three turns, spring steel bright where the legs rub it.
  const coil=[],turns=3,steps=b.detail(36,20,10)
  for (let i=0;i<=steps;i++) {
    const a=i/steps*turns*tau
    coil.push(T([-.003+.006*i/steps,leg+.0021*Math.cos(a),pivot+.0021*Math.sin(a)]))
  }
  b.tube(id+'.coil','steel',coil,.00048,{rig:baseRig,steps,sides:b.detail(6,4,3),color:0x9c9d96,wear:.4,offset:false})
  const arm=[[.003,leg+.0021,pivot],[.0053,leg+.0034,pivot-.0006],[.0053,2*leg-.0016,pivot-.0022],
    [.0022,2*leg-.0005,pivot-.0046],[0,2*leg-.0005,pivot-.0095],[0,2*leg-.0005,-.0115],[0,2*leg-.0022,-.0132]]
  b.tube(id+'.arm.top','steel',arm.map(p=>T(rot(p))),.00048,{rig:topRig,steps:b.detail(18,10,6),sides:b.detail(6,4,3),color:0x8f918a})
  b.tube(id+'.arm.base','steel',arm.map(([x,y,z])=>T([-x,Math.max(.0005,2*leg-y),z])),.00048,
    {rig:baseRig,steps:b.detail(18,10,6),sides:b.detail(6,4,3),color:0x8f918a})
}

// Domed head of a slotted wood screw or round rivet, normal along axis.
export function screwHead(b,id,slot,at,axis,r,o={}) {
  b.ball(id,slot,at,[r,r*.42,r],{axis,n:o.n??b.detail(10,6,4),color:o.color??0x8a8679,wear:.4,...o})
  if (b.near&&o.slotted!==false) {
    const d=unit(axis),s=unit(Math.abs(d[1])<.9?cross(d,[0,1,0]):cross(d,[1,0,0]))
    const c=add(at,mul(d,r*.36))
    b.rod(id+'.slot',slot,add(c,mul(s,-r*.8)),add(c,mul(s,r*.8)),r*.13,{n:4,color:0x3c3a35})
  }
}
