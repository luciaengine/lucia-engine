import { profileGrid } from '../geometry.js'
import { add, sub, mul, unit, cross, sample } from '../math.js'

// Shared cooperage and metalwork helpers for the cellar collection.
// Angles on upright vessels run from +Z towards +X, so a loop that follows an
// increasing angle while its rows climb +Y faces outwards. The lying barrel
// uses the same rule with rows advancing along +Z.
export const tau=Math.PI*2
export const oak=0x8d6c47,oakDark=0x6c5137,oakPale=0xa58258,beech=0xb48d5c,ash=0xc0a070
export const iron=0x4c4841,ironBright=0x8a877c,tin=0xaeb0a6,copper=0xb4703f,brassTone=0xc39a4e
export const wicker=0xa27a45,wickerDark=0x7e5c35,leather=0x6a4630,corkTone=0xb99a6c

const mean=row=>row.reduce((s,p)=>add(s,mul(p,1/row.length)),[0,0,0])

/** Closed loft with flat end caps. Doubled end rows keep the arrises crisp. */
export function solid(rows,flip=false) {
  const first=rows[0],last=rows.at(-1),a=mean(first),z=mean(last)
  return profileGrid([first.map(()=>a),first,...rows,last,last.map(()=>z)],flip)
}

/** Deterministic board colour around a base tone, per seed and part. */
export function grain(plan,key,i,tones=[oak,oakDark,oakPale]) {
  const t=sample(plan.seed,key,i)
  return tones[t<.5?0:t<.78?1:2]
}

/**
 * Individually jointed staves. at(a,v,k,mid) returns the wall point at angle a
 * and station v, k=0 on the outside and k=1 on the inside. mid is the stave's
 * centre angle so a stave may carry its own top height.
 */
export function staves(b,plan,id,{count,at,stations,gap=.0022,skip,wear=.38,dirt=.12,tones,start=0}) {
  for (let i=0;i<count;i++) {
    if (skip?.(i)) continue
    const a0=start+tau*i/count+gap,a1=start+tau*(i+1)/count-gap,am=start+tau*(i+.5)/count
    stave(b,id+'.'+i,(a,v,k)=>at(a,v,k,am),[a0,am,a1],stations,{color:grain(plan,id,i,tones),wear,dirt})
  }
}

/**
 * One board lofted through its stations. at(u,v,k) is the wall point at the
 * across position u, k=0 outside and k=1 inside. Every arris stays sharp, and
 * the cut edges are real faces, so boards placed around a gap leave a true hole.
 */
export function stave(b,id,at,us,stations,o={}) {
  const back=us.slice().reverse()
  const rows=stations.map(v=>{
    const outer=us.map(u=>at(u,v,0)),inner=back.map(u=>at(u,v,1))
    return [...outer,outer.at(-1),inner[0],...inner,inner.at(-1),outer[0]]
  })
  b.add(id,'wood',solid(rows),o)
}

/**
 * Flat iron hoop drawn tight on a vessel wall. surf(a,s) is the wall point at
 * angle a and axial coordinate s, the hoop spans s0..s1 and stands proud by t.
 */
export function hoop(b,id,surf,s0,s1,t,o={}) {
  const n=o.n??b.detail(56,28,12),rows=[]
  for (let k=0;k<=n;k++) {
    const a=tau*(k%n)/n,lo=surf(a,s0),hi=surf(a,s1)
    const along=sub(surf(a+.01,s0),surf(a-.01,s0))
    const out=mul(unit(cross(along,sub(hi,lo))),t)
    const ot=add(hi,out),ob=add(lo,out)
    rows.push([hi,ot,ot,ob,ob,lo])
  }
  b.add(id,o.slot??'steel',profileGrid(rows,false,false),{color:o.color??iron,wear:o.wear??.5,dirt:o.dirt??.2})
}

/** Flat strap of leather or sheet along a path. side is the strap's width direction. */
export function strap(b,id,slot,path,width,thick,side,o={}) {
  const h=width*.5,q=thick*.5,s=unit(side)
  const rows=path.map((p,i)=>{
    const t=unit(sub(path[Math.min(path.length-1,i+1)],path[Math.max(0,i-1)]))
    const n=unit(cross(t,s)),w=unit(cross(n,t))
    const A=add(add(p,mul(w,h)),mul(n,-q)),B=add(add(p,mul(w,h)),mul(n,q))
    const C=add(add(p,mul(w,-h)),mul(n,q)),D=add(add(p,mul(w,-h)),mul(n,-q))
    return [A,B,B,C,C,D,D,A]
  })
  b.add(id,slot,solid(rows),o)
}

/** Points of a tapering helix around origin+s*axis, for worms and coarse threads. */
export function helix(origin,axis,side,length,turns,r0,r1,n,phase=0) {
  // Half turns sample a flat zigzag. Keep the centreline round even
  // when the tube uses few segments.
  n=Math.max(n,Math.ceil(4*Math.abs(turns)))
  const d=unit(axis),u=unit(side),w=cross(d,u),points=[]
  for (let i=0;i<=n;i++) {
    const t=i/n,a=phase+tau*turns*t,r=r0+(r1-r0)*t
    points.push(add(add(origin,mul(d,length*t)),add(mul(u,r*Math.cos(a)),mul(w,r*Math.sin(a)))))
  }
  return points
}

/**
 * Jointed boards cut from an ellipse, as a cask head or a tub floor. Outlines
 * lie in XY with the joints along Y. hole={board,points} bores one board.
 */
export function boards(b,plan,id,rx,ry,count,thick,o={}) {
  const {hole,tones,...rest}=o
  const arc=b.detail(40,20,10)
  for (let i=0;i<count;i++) {
    const f0=Math.acos(1-2*i/count),f1=Math.acos(1-2*(i+1)/count)
    const steps=Math.max(2,2*Math.round(arc*(f1-f0)/Math.PI/2))
    const lower=[],upper=[]
    for (let k=0;k<=steps;k++) {
      const f=f0+(f1-f0)*k/steps,x=-rx*Math.cos(f),y=ry*Math.sin(f)
      lower.push([x,-y])
      if (y>1e-7) upper.unshift([x,y])
    }
    // Hairline joints between boards without opening a visible slit.
    const shrink=count>1?.0006:0
    const outline=[...lower,...upper].map(([x,y])=>[x+(x<-rx*(1-2*(i+.5)/count)?shrink:-shrink),y])
    b.plate(id+'.'+i,'wood',outline,thick,{color:grain(plan,id,i,tones),bevel:.0006,wear:.34,dirt:.14,...rest,
      holes:hole&&hole.board===i?[hole.points]:[]})
  }
}

/** Domed rivet or nail heads at the listed points. */
export function studs(b,id,points,r,o={}) {
  points.forEach((p,i)=>b.ball(id+'.'+i,o.slot??'steel',p,o.flat?[r,r*.55,r]:r,{color:o.color??ironBright,n:b.detail(8,6,5),wear:.5}))
}
