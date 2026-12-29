import { BufferGeometry, Float32BufferAttribute, LatheGeometry, TubeGeometry, CatmullRomCurve3, CurvePath, LineCurve3,
  Vector2, Vector3 } from 'three'
import { sample, add, sub, mul, unit, cross, dot } from '../math.js'
import { slot, profileGrid, bend } from '../geometry.js'

export const tau=Math.PI*2
export const lerp=(a,b,t)=>a+(b-a)*t
export const smooth=(a,b,x)=>{
  const t=Math.max(0,Math.min(1,(x-a)/(b-a)))
  return t*t*(3-2*t)
}
export function mixHex(a,b,t) {
  const c=s=>Math.round(lerp((a>>s)&255,(b>>s)&255,t))
  return (c(16)<<16)|(c(8)<<8)|c(0)
}
// LatheGeometry convention: x = r·sinφ, z = r·cosφ, so φ = 0 faces +Z.
export const around=(r,phi,y)=>[r*Math.sin(phi),y,r*Math.cos(phi)]

// Each firing shifts the body from hard red to pale under-fired buff. The side
// that faced the flame is darker, lime salts bloom where water evaporates and
// soil splash collects at the heel. Ovality comes from drying on the rack.
export function kiln(plan,key,height) {
  const s=sample(plan.seed,key,'kiln'),face=sample(plan.seed,key,'flash')*tau
  const oval=.012*(sample(plan.seed,key,'oval')-.5),bloom=.35+.65*sample(plan.seed,key,'bloom')
  const side=(x,z)=>Math.cos(Math.atan2(x,z)-face)
  return {color:mixHex(0xa24c2e,0xc98a5e,s),scale:[1+oval,1,1-oval],
    shade:(x,y,z)=>{
      const flash=Math.max(0,side(x,z))**3,band=Math.exp(-(((y/height-.58)/.17)**2))
      return (1-.18*flash)*(1+.12*bloom*band*(1-flash))
    },
    dirt:(x,y,z)=>Math.min(1,.05+.68*(1-smooth(0,.03,y))+.22*Math.max(0,-side(x,z))*(1-smooth(0,height*.6,y))),
    wear:(x,y,z,ny)=>Math.min(1,.08+.55*smooth(height-.012,height,y)*Math.max(0,ny)+.45*(1-smooth(0,.003,y)))}
}

// Smooth seeded noise in about -1..1, periodic in φ, t across a band 0..1.
export function blotch(seed,key) {
  const a=[0,1,2,3].map(i=>sample(seed,key,'blotch'+i)*tau)
  return (phi,t)=>(Math.sin(3*phi+a[0]+4.1*t)+.7*Math.sin(7*phi+a[1]-6.3*t)+.45*Math.sin(12*phi+a[2]+9.7*t)
    +.3*Math.sin(19*phi+a[3]-13*t))/1.6
}

// Revolved clay body with the builder's lathe texel scale. Chips are spherical
// scoops [centre, radius] knocked out of fired edges: vertices inside a scoop
// are pushed onto its surface, into the body, so the edge is really broken.
export function revolve(profile,n,chips=[]) {
  const g=new LatheGeometry(profile.map(([r,y])=>new Vector2(r,y)),n)
  const p=g.attributes.position,uv=g.attributes.uv,np=profile.length,dist=[0]
  for (let i=1;i<np;i++) dist.push(dist[i-1]+Math.hypot(profile[i][0]-profile[i-1][0],profile[i][1]-profile[i-1][1]))
  const turn=tau*Math.max(...profile.map(q=>q[0]))/.64,u=turn>.76?Math.round(turn):turn
  for (let i=0;i<p.count;i++) {
    uv.setXY(i,uv.getX(i)*u,dist[i%np]/.64)
    let v=[p.getX(i),p.getY(i),p.getZ(i)]
    for (const [c,r] of chips) {
      const d=sub(v,c),l=Math.hypot(...d)
      if (l<r&&l>1e-9) v=add(c,mul(d,r/l))
    }
    p.setXYZ(i,...v)
  }
  if (chips.length) {
    g.computeVertexNormals()
    // Weld the seam normals so the recomputed body shows no line at φ = 0.
    const nr=g.attributes.normal
    for (let j=0;j<np;j++) {
      const a=j,b=n*np+j,s=unit([nr.getX(a)+nr.getX(b),nr.getY(a)+nr.getY(b),nr.getZ(a)+nr.getZ(b)])
      nr.setXYZ(a,...s)
      nr.setXYZ(b,...s)
    }
  }
  return g
}
// Distance-weighted presence of a chip scar, 1 on the broken face.
export const chipScar=(chips,x,y,z)=>chips.reduce((m,[c,r])=>Math.max(m,1-smooth(r-.0006,r+.0016,Math.hypot(x-c[0],y-c[1],z-c[2]))),0)

// Patchy deposit on a revolved surface: lime bloom, a water line or settled
// compost. point(φ,t,d) gives the surface point offset by d along the side the
// skin should face. Where mask(φ,t) is low the skin sinks under the surface,
// so only ragged patches show. Rows run in the lathe sense (t up the outside,
// down the inside, inward across a floor) to face the viewer.
export function crust(point,mask,cols,rows,proud=.0004,sink=.0008) {
  const grid=[]
  for (let j=0;j<=rows;j++) {
    const t=j/rows
    grid.push(Array.from({length:cols},(_,i)=>{
      const phi=i/cols*tau
      return point(phi,t,Math.max(-sink,Math.min(proud,2*proud*mask(phi,t))))
    }))
  }
  return profileGrid(grid,false,true)
}

// Small indexed mesh with explicit normals. Triangles are wound to face the
// supplied direction, so callers state intent instead of tracking winding.
export class MeshData {
  constructor() {this.p=[];this.n=[];this.t=[];this.i=[]}
  v(p,n,uv) {
    this.p.push(p[0],p[1],p[2]);this.n.push(n[0],n[1],n[2])
    this.t.push(uv?uv[0]:(p[0]+p[2])/.64,uv?uv[1]:p[1]/.64)
    return this.p.length/3-1
  }
  at(k) {return [this.p[3*k],this.p[3*k+1],this.p[3*k+2]]}
  tri(a,b,c,want) {
    const A=this.at(a),f=cross(sub(this.at(b),A),sub(this.at(c),A))
    const w=want??[0,1,2].map(i=>this.n[3*a+i]+this.n[3*b+i]+this.n[3*c+i])
    if (dot(f,w)<0) this.i.push(a,c,b)
    else this.i.push(a,b,c)
  }
  quad(a,b,c,d,want) {this.tri(a,b,c,want);this.tri(a,c,d,want)}
  geometry() {
    const g=new BufferGeometry()
    g.setAttribute('position',new Float32BufferAttribute(this.p,3))
    g.setAttribute('normal',new Float32BufferAttribute(this.n,3))
    g.setAttribute('uv',new Float32BufferAttribute(this.t,2))
    g.setIndex(this.i)
    return g
  }
}

// A revolved clay wall between y0 and y1 with real openings. Cells whose centre
// satisfies open(φ,y) are left out and their edges get a reveal through the wall
// thickness. Opening edges must fall on the cell grid at every detail level.
export function perforatedWall({outer,inner,y0,y1,cols,rows,open}) {
  const m=new MeshData(),ys=j=>y0+(y1-y0)*j/rows,ts=i=>i/cols*tau,e=1e-4
  const slope=(f,y)=>{const a=Math.max(y0,y-e),b=Math.min(y1,y+e);return (f(b)-f(a))/(b-a)}
  const shut=Array.from({length:rows},(_,j)=>Array.from({length:cols},(_,i)=>!open((i+.5)/cols*tau,ys(j+.5))))
  const isShut=(i,j)=>j<0||j>=rows||shut[j][(i+cols)%cols]
  const O=[],I=[]
  for (let j=0;j<=rows;j++) {
    const y=ys(j),ro=outer(y),ri=inner(y),so=slope(outer,y),si=slope(inner,y)
    O.push([]);I.push([])
    for (let i=0;i<=cols;i++) {
      const t=ts(i),s=Math.sin(t),c=Math.cos(t)
      O[j].push(m.v(around(ro,t,y),unit([s,-so,c]),[t*ro/.64,y/.64]))
      I[j].push(m.v(around(ri,t,y),unit([-s,si,-c]),[t*ri/.64,y/.64]))
    }
  }
  const reveal=(a0,a1,b0,b1,want)=>{
    const w=unit(want),k=[a0,a1,b1,b0].map(q=>m.v(m.at(q),w))
    m.quad(k[0],k[1],k[2],k[3],w)
  }
  for (let j=0;j<rows;j++) for (let i=0;i<cols;i++) {
    if (!shut[j][i]) continue
    const t=ts(i+.5),radial=[Math.sin(t),0,Math.cos(t)]
    m.quad(O[j][i],O[j][i+1],O[j+1][i+1],O[j+1][i],radial)
    m.quad(I[j][i],I[j][i+1],I[j+1][i+1],I[j+1][i],mul(radial,-1))
    const a=ts(i),b=ts(i+1)
    if (!isShut(i-1,j)) reveal(O[j][i],O[j+1][i],I[j][i],I[j+1][i],[-Math.cos(a),0,Math.sin(a)])
    if (!isShut(i+1,j)) reveal(O[j][i+1],O[j+1][i+1],I[j][i+1],I[j+1][i+1],[Math.cos(b),0,-Math.sin(b)])
    if (!isShut(i,j-1)) reveal(O[j][i],O[j][i+1],I[j][i],I[j][i+1],[0,-1,0])
    if (!isShut(i,j+1)) reveal(O[j+1][i],O[j+1][i+1],I[j+1][i],I[j+1][i+1],[0,1,0])
  }
  return m.geometry()
}

// Hooded planting pocket below an elliptical wall opening. Each section runs
// from the wall below the opening, out and up to a rounded lip and back to the
// wall, so the pocket floor is the jar wall and its mouth opens into the jar.
export function pocketGeometry({outer,phi,yc,half,height,reach,lip,thick,across,steps}) {
  const rows=[]
  for (let a=0;a<across;a++) {
    const u=-1+2*a/(across-1),s=Math.max(.08,Math.sqrt(1-u*u)),t=phi+u*half
    const ye=yc-height/2*s,d=reach*.6*s,p=reach*s,w=Math.min(thick,.45*p),rise=lip*s
    const loop=[]
    for (let i=0;i<=steps;i++) {
      const q=i/steps*Math.PI/2,y=ye-d*Math.cos(q)
      loop.push([outer(y)-.0015+(p+.0015)*Math.sin(q),y])
    }
    const r=outer(ye)+p
    loop.push([r+.0008*s,ye+rise*.7],[r-w*.3,ye+rise],[r-w*.8,ye+rise*.92])
    for (let i=steps;i>=0;i--) {
      const q=i/steps*Math.PI/2,y=ye-(d-w)*Math.cos(q)
      loop.push([outer(y)-.0015+(p-w+.0015)*Math.sin(q),y])
    }
    rows.push(loop.map(([rr,y])=>around(rr,t,y)))
  }
  return profileGrid(rows,true,true)
}

// Distance from the centre to a rounded rectangle along (sinφ, cosφ).
export function roundRectRadius(a,c,r,phi) {
  const sx=Math.abs(Math.sin(phi)),sz=Math.abs(Math.cos(phi))
  const t=Math.min(sx>1e-9?a/sx:Infinity,sz>1e-9?c/sz:Infinity)
  if (t*sx<=a-r+1e-12||t*sz<=c-r+1e-12) return t
  const cx=a-r,cz=c-r,bq=sx*cx+sz*cz,cq=cx*cx+cz*cz-r*r
  return bq+Math.sqrt(Math.max(0,bq*bq-cq))
}
// Rows [halfX, y, halfZ, corner] → a closed shell in the lathe convention
// (outer surface first, going up, then the inner surface going down).
export function squareShell(rows,n) {
  return profileGrid(rows.map(([a,y,c,r])=>Array.from({length:n},(_,i)=>{
    const p=i/n*tau,d=roundRectRadius(a,c,Math.min(r,a,c),p)
    return around(d,p,y)
  })),false,true)
}
export function roundRectOutline(a,c,r,n) {
  return Array.from({length:n},(_,i)=>{
    const p=i/n*tau,d=roundRectRadius(a,c,r,p)
    return [d*Math.sin(p),d*Math.cos(p)]
  })
}

// Path resampling by arc length.
export function along(path) {
  const s=[0]
  for (let i=1;i<path.length;i++) s.push(s[i-1]+Math.hypot(...sub(path[i],path[i-1])))
  return {length:s.at(-1),at(d) {
    let i=1
    while (i<path.length-1&&s[i]<d) i++
    const a=path[i-1],b=path[i],k=(d-s[i-1])/Math.max(1e-9,s[i]-s[i-1])
    return {p:add(a,mul(sub(b,a),Math.max(0,Math.min(1,k)))),t:unit(sub(b,a))}
  }}
}

// Welded oval links at their inner-length pitch. Even links lie flat on the
// resting surface, odd links stand on edge through them and are lifted so that
// their lower wire also touches the surface. The far level keeps one cord on
// straight runs with round bends, its underside on the same resting surface.
export function chain(b,id,path,normal,{inner=[.017,.008],wire=.002,mat='zinc',...o}={}) {
  if (b.far) {
    const r=wire*1.4,pts=bend(path.map(p=>add(p,mul(unit(normal(p)),r-wire))),.008,3),line=new CurvePath()
    for (let i=1;i<pts.length;i++) line.add(new LineCurve3(new Vector3(...pts[i-1]),new Vector3(...pts[i])))
    b.add(id+'.cord',mat,new TubeGeometry(line,Math.max(6,path.length*2),r,4,false),o)
    return
  }
  const shape=slot(inner[0]+wire,inner[1]+wire,0,0,b.detail(5,3,2)),steps=b.detail(18,12,8),half=(inner[1]+wire)/2
  // The closed spline through the link outline bows out past its straight
  // sides. Standing links are raised by that bow so their wire still just
  // touches the surface instead of cutting into it.
  const bow=new CatmullRomCurve3(shape.map(([u,v])=>new Vector3(u,v,0)),true,'centripetal')
  const sag=Math.max(0,-half-Math.min(...bow.getSpacedPoints(steps).map(q=>q.y)))
  const run=along(path),count=Math.max(1,Math.round(run.length/inner[0]))
  for (let k=0;k<count;k++) {
    const {p,t:raw}=run.at((k+.5)*run.length/count),N=unit(normal(p))
    const t=unit(sub(raw,mul(N,dot(raw,N)))),flat=k%2===0
    const plane=flat?N:unit(cross(t,N)),side=unit(cross(plane,t))
    const c=flat?p:add(p,mul(N,half+sag))
    const loop=shape.map(([u,v])=>add(c,add(mul(t,u),mul(side,v))))
    b.tube(id+'.link.'+k,mat,loop,wire,{closed:true,steps,sides:b.detail(6,4,4),...o})
  }
}

// Open belt around two coplanar pulleys in the YZ plane at height x. Centres
// are [z,y]. The larger pulley wraps the side away from the smaller one.
export function beltLoop(a,ra,c,rc,x,n) {
  const d=[c[0]-a[0],c[1]-a[1]],L=Math.hypot(...d),base=Math.atan2(d[1],d[0]),alpha=Math.acos((ra-rc)/L)
  const pts=[]
  const arc=(o,r,from,to)=>{for (let i=0;i<=n;i++) {const q=lerp(from,to,i/n);pts.push([x,o[1]+r*Math.sin(q),o[0]+r*Math.cos(q)])}}
  const span=(p,q)=>{for (const k of [.33,.67]) pts.push(add(p,mul(sub(q,p),k)))}
  arc(a,ra,base+alpha,base+tau-alpha)
  const a1=pts.at(-1),c0=[x,c[1]+rc*Math.sin(base-alpha),c[0]+rc*Math.cos(base-alpha)]
  span(a1,c0)
  arc(c,rc,base-alpha,base+alpha)
  const c1=pts.at(-1),a0=pts[0]
  span(c1,a0)
  return pts
}

// Outline of a bent flat bar seen edge-on: offset a 2D centre line both ways.
export function stripOutline(points,half) {
  const left=[],right=[]
  points.forEach((p,i)=>{
    const a=points[Math.max(0,i-1)],c=points[Math.min(points.length-1,i+1)]
    const dx=c[0]-a[0],dy=c[1]-a[1],l=Math.hypot(dx,dy),nx=-dy/l*half,ny=dx/l*half
    left.push([p[0]+nx,p[1]+ny])
    right.push([p[0]-nx,p[1]-ny])
  })
  return [...left,...right.reverse()]
}
