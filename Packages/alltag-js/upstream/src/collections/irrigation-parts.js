import { add, sub, mul, unit, cross } from '../math.js'
import { profileGrid } from '../geometry.js'

// Shared fittings of the irrigation collection: turned brass, knurled rings,
// barbed hose tails, cut hose stubs, clamps, pads and lofted sheet.
export const tau=Math.PI*2
export const smooth=(a,b,x)=>{
  const t=Math.max(0,Math.min(1,(x-a)/(b-a)))
  return t*t*(3-2*t)
}
export const tone={brass:0xc9a056,bright:0xdcb469,dull:0xa9864a,dark:0x7f6436,zinc:0xb3b6aa,pale:0xd4d5c8,
  steel:0x77796f,iron:0x55524a,hose:0x37603c,black:0x2b2b28,leather:0x6f4b2d,wood:0xb38754,seal:0x3c3020,bore:0x1d1a14}

// Two unit vectors square to an axis, then the axis itself.
export function square(axis) {
  const n=unit(axis), u=unit(cross(Math.abs(n[1])>.9?[1,0,0]:[0,1,0],n))
  return [u,cross(n,u),n]
}
// Counts divisible by four keep the lowest vertex of a lying part on the ground.
export const seg=(b,r=.02)=>r<.012?b.detail(16,12,8):r<.03?b.detail(24,16,12):b.detail(40,24,12)

// Lathe a [radius, along] profile around an arbitrary axis through `at`.
export function turn(b,id,slot,at,axis,profile,o={}) {
  b.lathe(id,slot,profile,{n:seg(b,Math.max(...profile.map(p=>p[0]))),...o,axis,at})
}
// Knurled ring centred on `at`. The cuts are real grooves only at close range.
export function knurl(b,id,at,axis,r,len,o={}) {
  const {bore=r*.62,slot='brass',color=tone.brass,count=28,wear=.55,dirt=.12}=o
  const h=len*.5, e=Math.min(.0014,len*.2)
  turn(b,id,slot,at,axis,[[bore,-h],[r-e,-h],[r,e-h],[r,h-e],[r-e,h],[bore,h],[bore,-h]],{color,wear,dirt})
  if (!b.near) return
  const [u,v,n]=square(axis)
  for (let i=0;i<count;i++) {
    const a=(i+.5)*tau/count, p=add(at,add(mul(u,(r-.0002)*Math.cos(a)),mul(v,(r-.0002)*Math.sin(a))))
    b.rod(id+'.cut.'+i,slot,add(p,mul(n,e-h)),add(p,mul(n,h-e)),.00045,{n:3,color:tone.dark,dirt:.5})
  }
}
export function hex(b,id,at,axis,r,len,o={}) {
  const n=unit(axis)
  b.rod(id,o.slot??'brass',add(at,mul(n,-len*.5)),add(at,mul(n,len*.5)),r,{n:6,color:tone.dull,wear:.5,...o})
}
// Thread crests from `at` along the axis.
export function threads(b,id,at,axis,r,count,pitch,o={}) {
  if (b.far) return
  const n=unit(axis)
  for (let i=0;i<count;i++) b.ring(id+'.'+i,o.slot??'brass',add(at,mul(n,i*pitch)),r,.0007,
    {axis:n,n:b.detail(20,12,8),sides:4,color:tone.bright,wear:.4,...o})
}
// Barbed hose tail from `at` along the axis, with an open bore.
export function barb(b,id,at,axis,r,len,o={}) {
  const bore=o.bore??r*.6
  turn(b,id,o.slot??'brass',at,axis,[[r*.8,0],[r*.8,len*.3],[r,len*.32],[r*.84,len*.5],[r,len*.52],
    [r*.84,len*.7],[r,len*.72],[r*.84,len*.94],[r*.7,len],[bore,len],[bore,0]],{color:tone.dull,wear:.3,dirt:.2,...o})
}
// A cut length of garden hose. The last point is the open end.
export function stub(b,id,path,r=.012,o={}) {
  const end=path.at(-1), out=unit(sub(end,path.at(-2)))
  b.tube(id+'.skin','rubber',path,r,{steps:b.detail(14,8,4),sides:b.detail(12,8,6),color:o.color??tone.hose,
    wear:(x,y,z,ny)=>.7*Math.max(0,-ny)*(1-smooth(r*.8,r*2.4,y)),
    dirt:(x,y)=>Math.min(1,.16+.5*(1-smooth(r,r*3,y)))})
  // The cut shows the wall, the fabric ply and a dark bore.
  turn(b,id+'.cut','rubber',end,out,[[r,-.0005],[r,0],[r*.62,0],[r*.62,-r*1.6],[0,-r*1.6]],
    {color:0x51473a,n:b.detail(12,8,6),dirt:.4})
}
// Worm-drive band around a hose. `out` points at the screw housing.
export function clamp(b,id,at,axis,r,out=[0,1,0]) {
  turn(b,id+'.band','zinc',at,axis,[[r,-.0045],[r+.0011,-.0045],[r+.0011,.0045],[r,.0045]],{color:tone.pale,wear:.4,dirt:.2})
  if (b.far) return
  const p=add(at,mul(unit(out),r+.0032)), along=unit(cross(unit(axis),unit(out)))
  b.rod(id+'.screw','steel',add(p,mul(along,-.0065)),add(p,mul(along,.0065)),.0027,{n:6,color:tone.steel,wear:.4})
}
// Low pad under a leg. The flat underside lies exactly on the ground.
export function pad(b,id,at,r,h,o={}) {
  turn(b,id,o.slot??'zinc',[at[0],0,at[2]],[0,1,0],[[0,0],[r-.0015,0],[r,.0015],[r,h-.002],[r-.003,h],[0,h]],
    {color:tone.zinc,wear:.5,dirt:(x,y)=>.5+.4*(1-smooth(0,h,y)),...o})
}
// Plate cut from an [x,z] outline, lying flat with its mid plane at height y.
export function flat(b,id,slot,outline,thick,y,o={}) {
  const map=p=>[p[0],-p[1]]
  b.plate(id,slot,outline.map(map),thick,{...o,holes:(o.holes??[]).map(h=>h.map(map)),rot:[-Math.PI/2,0,0],at:[0,y,0]})
}
// Superellipse ring in the XZ plane, wound for an outward facing loft.
export function oval(a,c,y,n,power=2,k=1,at=[0,0]) {
  return Array.from({length:n},(_,i)=>{
    const t=i*tau/n, x=Math.cos(t), z=Math.sin(t)
    return [at[0]+k*a*Math.sign(x)*Math.abs(x)**(2/power),y,at[1]+k*c*Math.sign(z)*Math.abs(z)**(2/power)]
  })
}
// Rings ascend along the surface. `inside` turns the faces towards the cavity.
export function loft(b,id,slot,rings,o={}) { b.add(id,slot,profileGrid(rings,!o.inside),o) }
// Flat strap along a path. `side` is the direction of its width.
export function ribbon(b,id,slot,path,side,width,thick,o={}) {
  const s=unit(side), rows=path.map((p,i)=>{
    const t=unit(sub(path[Math.min(path.length-1,i+1)],path[Math.max(0,i-1)])), n=unit(cross(t,s))
    return [[1,1],[-1,1],[-1,-1],[1,-1]].map(([j,k])=>add(p,add(mul(s,j*width*.5),mul(n,k*thick*.5))))
  })
  b.add(id,slot,profileGrid(rows),o)
}
// Round rivet or bolt head sitting on a surface with normal `out`.
export function stud(b,id,at,out,r=.003,o={}) {
  if (b.far) return
  const n=unit(out)
  b.rod(id,o.slot??'steel',add(at,mul(n,-r*.3)),add(at,mul(n,r*.55)),r,{n:b.detail(8,6,6),end:r*.6,color:tone.steel,wear:.4,...o})
}
