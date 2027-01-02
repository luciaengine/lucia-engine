import { Color, Float32BufferAttribute } from 'three'
import { add, sub, mul, cross, dot, unit } from '../math.js'
import { TAU, mix, limit, smooth, rnd, noise, path } from '../skin.js'
import { hemp } from '../craft.js'

// Hulls, planking, spars and rope of the watercraft collection. A hull is a
// surface at(u,v) → [x,y,z] of its starboard side (+Z), with u from the stern
// 0 to the bow 1 and v from the keel or chine 0 to the rail 1.
const {sin,cos,abs,hypot,max,min}=Math
export const tarred=0x2b241d,standing=0x2c2721,canvas=0xc6b893,tanned=0x7c4b33
const G=.28,ink=new Color(0x15110d),weed=new Color(0x3c4029),pale=new Color(0x9a8f7a)

/** Stations crowd towards both ends, where the lines bend most. Every level samples a subset. */
export const crowd=u=>mix(u,.5-.5*cos(Math.PI*u),.78)

export function hullOf(at) {
  const h=1e-3
  const normal=(u,v)=>{
    const a=sub(at(min(1,u+h),v),at(max(0,u-h),v)),b=sub(at(u,min(1,v+h)),at(u,max(0,v-h)))
    // Forward crossed with upward points to starboard, out of the hull.
    return unit(cross(a,b))
  }
  const solve=(f,y)=>{
    let lo=0,hi=1
    for (let i=0;i<26;i++) {const k=(lo+hi)/2;if (f(k)<y) lo=k;else hi=k}
    return (lo+hi)/2
  }
  const level=(u,y)=>solve(v=>at(u,v)[1],y)
  /** Surface coordinates of the plank at x and height y. */
  const find=(x,y)=>{
    let v=.6,u=.5
    for (let i=0;i<7;i++) {u=solve(k=>at(k,v)[0],x);v=level(u,y)}
    return [u,v]
  }
  const off=(u,v,d)=>add(at(u,v),mul(normal(u,v),d))
  return {at,normal,level,find,off,station:(x,v)=>solve(k=>at(k,v)[0],x)}
}

/**
 * Skin with given normals, so planks stay fair in every level. at(i,j) returns
 * {p,n,uv,light,color}. The winding follows the first normal it meets.
 */
export function shell(w,id,name,cols,rows,at,o={}) {
  const N=[],grid=[]
  for (let j=0;j<rows;j++) for (let i=0;i<cols;i++) grid.push(at(i,j))
  let turn=0
  for (let j=1;j<rows;j++) for (let i=1;i<cols;i++) {
    const k=j*cols+i,a=grid[k-cols-1]
    turn+=dot(cross(sub(grid[k-cols].p,a.p),sub(grid[k-1].p,a.p)),grid[k].n)
  }
  const own=w.patina
  w.patina=(part,g)=>g.setAttribute('normal',new Float32BufferAttribute(N,3))
  w.skin(id,name,0xffffff,cols-1,rows-1,(u,v,i,j)=>{
    const {p,n,uv,light=1,color}=grid[j*cols+i]
    N.push(...n)
    return [...p,uv[0]/G,uv[1]/G,light,0,color]
  },{reverse:turn<0,...o})
  w.patina=own
}

const tint=(hex,f)=>new Color(hex).multiplyScalar(f)
/** Lead paint dulls quickly in salt and sun. */
export const dull=hex=>new Color(hex).lerp(new Color(0x5b5548),.42).multiplyScalar(.82)
/** Paint, tar and weed by height. The lower hull is payed with tar up to its load line. */
export function coat(w,{line,side,band,from=2,to=2}) {
  const wood=new Color(side),pitch=new Color(tarred)
  const paint=band===undefined?wood:dull(band)
  return (p,v,k)=>{
    const streak=noise(p[0]*.21+9,p[1]*.6+5,23,17,w.seed&1023),plank=.90+.2*rnd(w.seed,k+40)
    const c=(v>from&&v<to?paint:wood).clone().multiplyScalar(plank*(1+.35*streak))
    c.lerp(pitch,smooth(line+.10,line+.02,p[1])*.88)
    c.lerp(weed,.6*limit(1-abs(p[1]-line+.10)/.16)*(.7+streak))
    c.lerp(pale,.16*limit(1-abs(p[1]-line-.10)/.12)*(.6+streak))
    return c
  }
}

/**
 * Both sides of a planked hull, outside and inside, with the plank edges on
 * view at the rail. lap > 0 lays clinker strakes: each lower edge stands proud
 * of the strake below and the inside steps the same way. The double rows at a
 * lap close the step between the planks.
 */
export function planking(w,id,h,{us,strakes,coarse=[strakes,4],thick,lap=0,gap=.05,split,color,inner=0x6d5640,from=()=>0}) {
  const near=w.lod==='near',real=lap&&w.lod!=='far',n=near||real?strakes:w.lod==='mid'?coarse[0]:coarse[1]
  // [v, strake, outward step, seam]
  const rows=[]
  for (let k=0;k<n;k++) {
    // The lowest strake has none below it and lies flat against the keel.
    const q=t=>(k+t)/n,step=k?lap:0
    if (near) rows.push([q(0),k,step,1],[q(gap),k,step*(1-gap),0],[q(1-gap),k,step*gap,0],[q(1),k,0,lap?0:1])
    else if (real||w.lod==='mid') rows.push([q(0),k,real?step:0,0],[q(1),k,0,0])
    else rows.push(...k?[]:[[0,0,0,0]],[q(1),k,0,0])
  }
  // A double row keeps the paint line sharp on the coarsest hull.
  if (w.lod==='far'&&split) rows.splice(n-1,1,[split-1e-4,0,0,0],[split+1e-4,0,0,0])
  for (const s of [-1,1]) {
    const flip=p=>[p[0],p[1],s*p[2]],put=(u,v,d)=>{
      const p=h.off(u,v,d)
      return flip([p[0],p[1],max(0,p[2])])
    }
    shell(w,id+'.out.'+s,'wood',us.length,rows.length,(i,j)=>{
      const [v,k,d,seam]=rows[j],u=us[i],p=put(u,v,d),n=flip(h.normal(u,v))
      const c=color(p,v,k)
      if (seam) c.lerp(ink,.62)
      return {p,n,uv:[p[0]+k*.37,v*3.1],color:c}
    },{wear:.14,dirt:.06})
    const tone=k=>tint(inner,.86+.26*rnd(w.seed,k+90))
    const levels=u=>max(0,from(u))
    if (lap&&real) shell(w,id+'.in.'+s,'wood',us.length,rows.length,(i,j)=>{
      const [v,k,d,seam]=rows[j],u=us[i],p=put(u,v,d-thick)
      return {p,n:mul(flip(h.normal(u,v)),-1),uv:[p[0]+k*.31,v*3.1],color:tone(k),light:seam?.55:.95}
    },{wear:.25,dirt:.12})
    else {
      const m=w.detail(4,2,1),r=near?path(m*2-1,(t,j)=>[(j+1>>1)/m,j>>1,j]):path(m,t=>[t,0,1])
      shell(w,id+'.in.'+s,'wood',us.length,r.length,(i,j)=>{
        const [t,k,edge]=r[j],u=us[i],v=mix(levels(u),1,t),p=put(u,v,-thick)
        return {p,n:mul(flip(h.normal(u,v)),-1),uv:[p[0]+k*.31,v*3.1],color:tone(k),light:near&&edge%2===0&&j?.7:.95}
      },{wear:.25,dirt:.1})
    }
  }
}

/**
 * Closed squared timber through [centre, half a, half b] stations. Rails,
 * keels and frames follow their hull, so every section carries its own axes.
 */
export function bar(w,id,stations,{name='wood',color=0x6d5640,ends=true,light=1,...o}={}) {
  const corner=([c,a,b],k)=>add(c,add(mul(a,k===0||k===3?1:-1),mul(b,k<2?1:-1)))
  const run=[0]
  for (let i=1;i<stations.length;i++) run.push(run[i-1]+hypot(...sub(stations[i][0],stations[i-1][0])))
  const [c0,a0,b0]=stations[0],along=sub(stations[1][0],c0),face=[a0,b0].map(v=>2*hypot(...v))
  const reverse=dot(cross(a0,b0),along)<0,off=rnd(w.seed,w.parts.length)
  const shade=[1,.94,.86,.94]
  w.skin(id,name,color,7,stations.length-1,(_,v,i,j)=>{
    const k=(i>>1)+(i&1)
    return [...corner(stations[j],k%4),off+run[j]/G,off*3+k*(face[0]+face[1])/2/G,shade[i>>1]*light*(.95+.1*rnd(w.seed,j*3+17))]
  },{reverse,...o})
  if (ends) for (const e of [0,stations.length-1]) w.skin(id+(e?'.end':'.start'),name,color,4,1,(_,r,i)=>{
    const p=corner(stations[e],i%4)
    return [...stations[e][0].map((x,k)=>mix(x,p[k],r)),r*(i%4>1)*face[0]/G,r*(i%4%3>0)*face[1]/G,.82*light]
  },{centre:true,seam:true,reverse:reverse!==(e>0),...o})
}
/** Straight squared timber, a and b half sizes along two axes. */
export const stick=(w,id,p,q,a,b,o)=>bar(w,id,[[p,a,b],[q,a,b]],o)
/** Upright box between two heights. */
export const chest=(w,id,[x0,x1],[y0,y1],[z0,z1],o)=>
  stick(w,id,[(x0+x1)/2,y0,(z0+z1)/2],[(x0+x1)/2,y1,(z0+z1)/2],[(x1-x0)/2,0,0],[0,0,(z1-z0)/2],o)

/** Rail, wale or rubbing strake that follows the hull at height v on both sides. */
export function strake(w,id,h,us,v,[out,high],{shift=0,lift=0,level=false,...o}={}) {
  for (const s of [-1,1]) bar(w,id+'.'+s,us.map(u=>{
    const n=h.normal(u,v),flat=level?unit([n[0],0,n[2]]):n,p=add(h.off(u,v,0),mul(flat,shift))
    const e=1e-3,t=unit(sub(h.at(min(1,u+e),v),h.at(max(0,u-e),v))),up=level?[0,1,0]:unit(cross(flat,t)).map(c=>-c)
    const q=add(p,mul(up,lift)),f=([x,y,z])=>[x,y,s*z]
    return [f(q),mul(f(flat),out/2),mul(f(up),high/2)]
  }),o)
}

/** Flat keel, stem or sternpost: a run of [x,y] points, thickness 2*half and depth 2*deep. */
export function backbone(w,id,points,half,deep,shift,o) {
  bar(w,id,points.map((p,i)=>{
    const a=points[max(0,i-1)],b=points[min(points.length-1,i+1)],L=hypot(b[0]-a[0],b[1]-a[1])
    const n=[(b[1]-a[1])/L,-(b[0]-a[0])/L]
    return [[p[0]+n[0]*shift,p[1]+n[1]*shift,0],[0,0,half],[n[0]*deep,n[1]*deep,0]]
  }),{color:tarred,...o})
}

/**
 * Straight deck planks cut to the hull. edge(u) is the half width, at(u,z)
 * the surface point. Mid and far levels merge planks but keep the outline.
 */
export function decking(w,id,us,count,edge,at,{color=0x8b7758,gap=.014,...o}={}) {
  const wide=max(...us.map(edge)),n=w.detail(count,Math.ceil(count/3),1),cols=[]
  for (let k=0;k<n;k++) {
    const a=(k/n*2-1)*wide,b=((k+1)/n*2-1)*wide,tone=.84+.28*rnd(w.seed,k+300)
    if (w.lod==='near') cols.push([a,.35],[a+gap,tone],[b,tone])
    else cols.push([a,tone],[b,tone])
  }
  const c=new Color(color)
  shell(w,id,'wood',cols.length,us.length,(i,j)=>{
    const e=edge(us[j]),z=max(-e,min(e,cols[i][0])),p=at(us[j],z)
    return {p,n:[0,1,0],uv:[p[0],z*1.7+cols[i][1]*5],color:c,light:cols[i][1]*(.93+.14*rnd(w.seed,(i/3|0)*7+(j>>2)))}
  },{wear:.3,dirt:.1,...o})
}

/** Round spar with a taper through three radii. */
export function spar(w,id,a,b,[r0,r1,r2],{color=0x8d7048,n=w.detail(12,8,4),steps=w.detail(6,2,1),...o}={}) {
  const k=t=>t<.4?mix(r0,r1,t/.4):mix(r1,r2,(t-.4)/.6)
  w.sweep(id,'wood',color,path(steps,t=>add(a,mul(sub(b,a),t))),t=>k(t),{n,wear:.2,dirt:.05,...o})
}
/** Taut or slightly slack rope. */
export function line(w,id,a,b,r=.014,{color=standing,name='cloth',sag=0,...o}={}) {
  w.sweep(id,name,color,path(sag?w.detail(8,4,2):1,t=>{
    const p=add(a,mul(sub(b,a),t))
    return [p[0],p[1]-4*sag*t*(1-t),p[2]]
  }),r,{n:w.detail(4,3,3),cap:false,wear:0,dirt:0,...o})
}
/** Rope laid down in flat turns. */
export function flake(w,id,[x,y,z],radius,r,turns=3) {
  if (w.lod==='far') return
  w.sweep(id,'cloth',hemp,path(turns*w.detail(14,6,5),t=>{
    const a=t*TAU*turns,q=radius*(1-.55*t)
    return [x+q*cos(a),y+r+(t>.98?0:.3*r*sin(a*2.3)),z+q*sin(a)]
  }),r,{n:w.detail(5,3,3)})
}
/** Furled sail between two points, lashed by gaskets. */
export function furl(w,id,a,b,r,{color=canvas,ties=6,squash=1,...o}={}) {
  const d=sub(b,a),N=w.detail(ties*4,ties,2)
  const body=t=>r*(.42+.58*sin(Math.PI*limit(t*.9+.05))**.5)*(1-.09*cos(t*ties*TAU)*(w.lod==='near'?1:0))
  w.sweep(id,'cloth',color,path(N,t=>{const p=add(a,mul(d,t));return [p[0],p[1],p[2]]}),t=>[body(t)*squash,body(t)],
    {n:w.detail(14,8,5),light:(t,u)=>.80+.2*cos(u*TAU*3+t*17)*(w.lod==='near'?1:.3)+.08*sin(t*61+u*9),wear:.05,dirt:.12,...o})
  if (w.lod==='near') for (let i=0;i<ties;i++) {
    const t=(i)/ties
    if (!i) continue
    const p=add(a,mul(d,t)),f=unit(d),s=[0,0,1],up=unit(cross(s,f)),q=body(t)+.006
    w.sweep(id+'.tie.'+i,'cloth',hemp,path(10,k=>add(p,add(mul(s,q*sin(k*TAU)),mul(up,q*squash*cos(k*TAU))))),.012,{n:4,closed:true})
  }
}
