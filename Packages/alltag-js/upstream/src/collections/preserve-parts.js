import { bend, circle } from '../geometry.js'
import { sample } from '../math.js'

// Shared construction for the preserving collection. Profiles are [r,y] in
// metres. Lathe loops keep the material on the left of the outer surface so
// that three's lathe normals face outward and the inner wall faces the cavity.
export const TAU=Math.PI*2

// Offset an outer surface path inward by t and return one closed lathe loop
// with a rounded leading edge at the free end (rim) and a flat start cap.
export function sheet(path,t,round=true) {
  const n=path.length,inner=[]
  const normal=(p,q)=>{
    const dx=q[0]-p[0],dy=q[1]-p[1],l=Math.hypot(dx,dy)
    return l>1e-9?[-dy/l,dx/l]:null
  }
  for (let i=0;i<n;i++) {
    const a=i>0?normal(path[i-1],path[i]):null,c=i<n-1?normal(path[i],path[i+1]):null
    let nx=(a?.[0]??0)+(c?.[0]??0),ny=(a?.[1]??0)+(c?.[1]??0)
    const l=Math.hypot(nx,ny)||1
    nx/=l; ny/=l
    const ref=a??c,miter=1/Math.max(.6,nx*ref[0]+ny*ref[1])
    inner.push([Math.max(0,path[i][0]+nx*t*miter),path[i][1]+ny*t*miter])
  }
  const last=path[n-1],prev=path[n-2],e=normal(prev,last)
  const dx=last[0]-prev[0],dy=last[1]-prev[1],l=Math.hypot(dx,dy)
  const cap=round?[[last[0]+e[0]*t*.5+dx/l*t*.5,last[1]+e[1]*t*.5+dy/l*t*.5]]:[]
  return [...path,...cap,...inner.reverse(),path[0]]
}

// Closed 2D outline of a flat strap of thickness t that follows a polyline.
export function strip(path,t) {
  const left=[],right=[]
  for (let i=0;i<path.length;i++) {
    const p=path[Math.max(0,i-1)],q=path[Math.min(path.length-1,i+1)]
    const dx=q[0]-p[0],dy=q[1]-p[1],l=Math.hypot(dx,dy)
    const nx=-dy/l*t*.5,ny=dx/l*t*.5
    left.push([path[i][0]+nx,path[i][1]+ny])
    right.push([path[i][0]-nx,path[i][1]-ny])
  }
  return [...left,...right.reverse()]
}

// Spur gear outline on pitch radius r. Tooth centres start at `phase`.
export function gear(r,teeth,depth,phase=0) {
  const s=TAU/teeth,out=[]
  for (let k=0;k<teeth;k++) {
    const a=phase+k*s
    for (const [f,rr] of [[-.34,r-depth*.5],[-.15,r+depth*.5],[.15,r+depth*.5],[.34,r-depth*.5]]) {
      out.push([rr*Math.cos(a+f*s),rr*Math.sin(a+f*s)])
    }
  }
  return out
}

// Hexagonal perforation inside radius r for sieve discs and vent panels.
export function perforation(r,pitch,hole,sides=6) {
  const list=[],rows=Math.ceil(r/(pitch*.866))
  for (let j=-rows;j<=rows;j++) for (let i=-rows-1;i<=rows+1;i++) {
    const x=(i+(j&1)*.5)*pitch,y=j*pitch*.866
    if (Math.hypot(x,y)+hole<r) list.push(circle(hole,sides,x,y))
  }
  return list
}

// Rivet head or spot weld, by the plan's construction, seated on a surface.
export function fastener(b,plan,id,at,normal,r,o={}) {
  const welded=plan.style.construction==='welded'
  b.ball((welded?'weld.':'rivet.')+id,'steel',at,welded?[r*1.25,r*.2,r*1.25]:[r,r*.55,r],
    {axis:normal,n:b.detail(10,7,5),color:welded?0x6f6a5f:0x9c9b91,wear:.5,dirt:.2,...o})
}

// Wire hoop of a swing bail in the XY plane at z=0. The ends turn inward
// through the lug eyes so the bail genuinely hangs on its pivot axis.
export function bailPath(width,y,rise,steps=14) {
  const pts=[[-width+.012,y,0],[-width,y,0]]
  for (let i=1;i<steps;i++) {
    const a=Math.PI-i*Math.PI/steps
    pts.push([width*Math.cos(a),y+rise*Math.sin(a)**.8,0])
  }
  pts.push([width,y,0],[width-.012,y,0])
  return pts
}

// Turned wooden grip along an arbitrary axis with a waisted centre.
export function woodGrip(b,id,center,axis,length,r,o={}) {
  const h=length*.5
  b.lathe(id,'wood',[[0,-h],[r*.78,-h],[r*.96,-h*.9],[r,-h*.55],[r*.92,0],[r,h*.55],[r*.96,h*.9],[r*.78,h],[0,h]],
    {at:center,axis,n:b.detail(20,12,7),color:0x8d6238,wear:.62,dirt:.12,...o})
}

// Lug ear: a small plate riveted to a wall with an eye for a pivot along X.
export function lugEar(b,plan,id,s,eye,wallX,o={}) {
  const [x,y,z]=eye,color=o.color??0x8f8f86
  b.plate(id+'.plate','steel',[[-.009,-.012],[.009,-.012],[.011,0],[.006,.012],[-.006,.012],[-.011,0]],.0016,
    {at:[wallX+s*.0009,y-.004,z],rot:[0,Math.PI/2,0],color,wear:.45})
  // The pressed tab runs out from the plate to the underside of the eye.
  b.rod(id+'.tab','steel',[wallX+s*.0012,y-.0042,z],[x,y-.0042,z],.0015,{color,n:b.detail(8,6,4)})
  b.ring(id+'.eye','steel',[x,y,z],.0042,.0014,{axis:[1,0,0],n:b.detail(16,10,6),sides:b.detail(6,4,4),color})
  fastener(b,plan,id,[wallX+s*.0017,y-.010,z],[s,0,0],.0026)
}

// Two half-moon weight stones laid as a disc with a shared lifting hole.
export function halfStones(b,id,r,t,gap,hole,notch,at,o={}) {
  const n=b.detail(40,24,14)
  for (const s of [-1,1]) {
    const outline=[]
    const w=notch/r
    for (let i=0;i<=n;i++) {
      const a=Math.PI*i/n,d=Math.abs(a-Math.PI/2)
      // A shallow finger notch interrupts the arc at its crown.
      const rr=r-(d<w?notch*.5*Math.cos(d/w*Math.PI/2):0)
      outline.push([rr*Math.cos(a),rr*Math.sin(a)])
    }
    const k=b.detail(12,8,5)
    for (let i=0;i<=k;i++) {
      const a=Math.PI*i/k
      outline.push([-hole*Math.cos(a),hole*Math.sin(a)])
    }
    // Plate local +y maps to world -z. Each half is mirrored by its sign.
    b.plate(id+'.'+(s>0?'front':'back'),'clay',outline.map(([x,y])=>[x,-s*y]),t,
      {at:[at[0],at[1]+t*.5,at[2]+s*gap*.5],rot:[-Math.PI/2,0,0],bevel:.0024,...o})
  }
}

// Seeded small jitter for hand-made irregularity, centred on zero.
export const jitter=(plan,key,i,k=1)=>(sample(plan.seed,key,i)-.5)*k

// Smooth wire along waypoints.
export function wire(b,id,points,r,o={}) {
  const path=bend(points,o.bend??.006,o.bendSteps??b.detail(4,3,2))
  b.tube(id,o.slot??'steel',path,r,{steps:o.steps??Math.max(8,path.length*b.detail(2,1,1)),
    sides:o.sides??b.detail(8,6,4),color:o.color??0x8c8d86,wear:o.wear??.4,dirt:o.dirt,rig:o.rig})
}
