import { Color } from 'three'
import { capTriangles } from '../geometry.js'
import { TAU, mix, path, rnd } from '../skin.js'
import { block, turned as spin } from '../craft.js'
import { quads, lettering, measure } from '../still.js'
import { add, sub, mul, cross, dot, unit } from '../math.js'

// Joinery and ironwork shared by the fittings of a station hall: mitred
// mouldings, raised panels, riveted flat bars, chain and printed sheets.
const {sin,cos,abs,max,min,hypot,round,floor,PI}=Math
export const brass=0xb08a45,iron=0x4d4c48,cast=0x24272a,ink=0x2b2825
export const signs=[-1,1]

// Profile points that turn by more than about 25° are doubled, so arrises stay crisp.
const crisp=rows=>rows.flatMap((p,i)=>{
  if (!i||i===rows.length-1) return [p]
  const u=sub(p,rows[i-1]),v=sub(rows[i+1],p)
  return dot(u,v)<.9*hypot(...u)*hypot(...v)?[p,p]:[p]
})
/** Quarter-round, cove or ogee points between two profile corners. bulge is positive for a convex curve. */
export const swell=([a,b],[c,d],bulge,n)=>path(n,t=>{
  const L=hypot(c-a,d-b),k=bulge*sin(PI*t)
  return [mix(a,c,t)-(d-b)/L*k,mix(b,d,t)+(c-a)/L*k]
})
/** Double curve between two corners, convex first. */
export const ogee=([a,b],[c,d],bulge,n)=>path(n,t=>{
  const L=hypot(c-a,d-b),k=bulge*sin(TAU*t)
  return [mix(a,c,t)-(d-b)/L*k,mix(b,d,t)+(c-a)/L*k]
})

/** Turned part whose wood grain runs along the axis, as it does in every turned post. */
export const turned=(w,id,name,color,profile,o)=>{
  if (name!=='wood') return spin(w,id,name,color,profile,o)
  const seat={skin:(id,name,color,nu,nv,at,p)=>w.skin(id,name,color,nu,nv,(...q)=>{const r=at(...q);return [r[0],r[1],r[2],r[4],r[3],...r.slice(5)]},p),detail:(...q)=>w.detail(...q)}
  spin(seat,id,name,color,profile,o)
}
/** The base tone of one piece of furniture with a slight variation from board to board. */
export function tinge(w,k,color) {
  const f=.94+.12*rnd(w.seed,k+911)
  return [16,8,0].reduce((n,s)=>n|min(255,round((color>>s&255)*f))<<s,0)
}

/**
 * Moulding drawn along points that lie in a plane with normal N, mitred at every
 * corner. The profile lists [out, up] from the inner top edge round to the inner
 * lower edge. Out points to the right of the direction of travel seen against N.
 */
export function mould(w,id,name,color,profile,points,N,{closed=false,caps=true,...o}={}) {
  const reach=max(...profile.map(p=>p[0])),end=profile.length-1
  const line=w.lod==='far'?profile.filter((p,i)=>i===0||i===end||p[0]===reach):w.lod==='mid'?profile.filter((p,i)=>i===0||i===end||p[0]===reach||i%2===0):profile
  const last=line.length-1,rows=crisp(line),n=points.length,run=[0]
  for (let i=1;i<rows.length;i++) run.push(run[i-1]+hypot(...sub(rows[i],rows[i-1])))
  const segs=closed?n:n-1,dirs=Array.from({length:segs},(_,i)=>unit(sub(points[(i+1)%n],points[i]))),side=dirs.map(t=>cross(t,N))
  const at=i=>{
    const p=points[i%n],k=closed?i%segs:i,a=side[closed?(k+segs-1)%segs:max(0,k-1)],c=side[closed?k:min(segs-1,k)]
    const m=mul(add(a,c),1/(1+dot(a,c)))
    return ([q,h])=>add(add(p,mul(m,q)),mul(N,h))
  }
  let i=0,part=0
  while (i<segs) {
    let j=i+1
    while (j<segs&&dot(dirs[j-1],dirs[j])>.85) j++
    const stations=path(j-i,(_,k)=>at(i+k)),length=[0]
    for (let k=1;k<=j-i;k++) length.push(length[k-1]+hypot(...sub(points[(i+k)%n],points[(i+k-1)%n])))
    w.skin(id+'.'+part++,name,color,rows.length-1,j-i,(_,v,a,b)=>[...stations[b](rows[a]),length[b]/.28+part*.37,run[a]/.28,1],o)
    i=j
  }
  if (closed||!caps) return
  const lo=line[last][1],hi=line[0][1],root=min(line[0][0],line[last][0]),edge=[[root,hi],...line,[root,lo]]
  const cap=capTriangles(edge)
  for (const e of [0,1]) {
    const f=at(e?n-1:0)
    quads(w,id+(e?'.end':'.start'),name,color,cap.map(([i,j,k])=>{
      const [a,b,c]=e?[i,j,k]:[k,j,i]
      return [f(edge[a]),f(edge[b]),f(edge[c]),f(edge[c])]
    }))
  }
}

/** Outline of a rectangle, anticlockwise, shrunk by d. */
export const rect=(x0,y0,x1,y1)=>d=>[[x0+d,y0+d],[x1-d,y0+d],[x1-d,y1-d],[x0+d,y1-d]]
/** Outline of a round-headed opening, half width r, from y0 to the springing line. */
export const arched=(r,y0,spring,n)=>d=>[[-r+d,y0+d],[r-d,y0+d],...path(n,t=>[(r-d)*cos(PI*t),spring+(r-d)*sin(PI*t)])]

/**
 * Relief on a flat face: nested outlines at rows of [inset, height]. Panels,
 * sunk fields and glazing beads. map(x,y,z) seats it, z pointing at the viewer.
 */
export function relief(w,id,name,color,map,outline,rows,{fill=true,grain='y',light=()=>1,...o}={}) {
  const list=crisp(w.lod==='far'?[rows[0],rows[rows.length-1]]:rows),loops=list.map(([d,z])=>outline(d).map(p=>[...p,z]))
  const base=loops[0],n=base.length,put=(p,l=1)=>{const q=map(...p);return grain==='y'?[...q,p[1]/.28,p[0]/.28,l]:[...q,p[0]/.28,p[1]/.28,l]}
  const dir=i=>unit([...sub(base[(i+1)%n],base[i%n])])
  const corners=base.map((_,i)=>i).filter(i=>dot(dir(i+n-1),dir(i))<.85),starts=corners.length?corners:[0]
  starts.forEach((s,k)=>{
    const e=starts[(k+1)%starts.length],m=((e-s+n-1)%n)+1
    w.skin(id+'.side.'+k,name,color,m,list.length-1,(_,v,i,j)=>put(loops[j][(s+i)%n],light(list[j])),o)
  })
  if (!fill) return
  const top=loops[loops.length-1],c=top.reduce((a,p)=>a.map((v,i)=>v+p[i]/n),[0,0,0])
  w.skin(id+'.field',name,color,n,1,(_,v,i)=>put(c.map((x,k)=>mix(x,top[i%n][k],v)),light(list[list.length-1])),{centre:true,reverse:true,...o})
}
/** Raised and fielded panel held in a grooved frame whose face lies at z = 0. */
export const fielded=[[-.008,-.004],[0,-.0035],[0,0],[.003,-.0015],[.006,-.007],[.011,-.010],[.013,-.015],[.024,-.015],[.024,-.012],[.056,-.004],[.056,-.001],[.060,0]]

/** Many sharp boxes as one part. Each entry is [x0, y0, z0, x1, y1, z1]. */
export function bricks(w,id,name,color,list,light) {
  quads(w,id,name,color,list.flatMap(([x,y,z,X,Y,Z])=>[
    [[x,y,Z],[X,y,Z],[X,Y,Z],[x,Y,Z]],[[X,y,z],[x,y,z],[x,Y,z],[X,Y,z]],[[X,y,Z],[X,y,z],[X,Y,z],[X,Y,Z]],
    [[x,y,z],[x,y,Z],[x,Y,Z],[x,Y,z]],[[x,Y,Z],[X,Y,Z],[X,Y,z],[x,Y,z]],[[x,y,z],[X,y,z],[X,y,Z],[x,y,Z]]]),light?{light:q=>light(floor(q/6))}:{})
}
/** Flat bars as one part. Each entry is [from, to, face normal, width, thickness], the bar centred on its line. */
export function flats(w,id,name,color,list,light) {
  quads(w,id,name,color,list.flatMap(([a,b,n,W,T])=>{
    const s=mul(cross(n,unit(sub(b,a))),W/2),t=mul(n,T/2),p=(e,i,j)=>add(add(e,mul(s,i)),mul(t,j))
    return [[p(a,-1,1),p(b,-1,1),p(b,1,1),p(a,1,1)],[p(b,-1,-1),p(a,-1,-1),p(a,1,-1),p(b,1,-1)],
      [p(a,-1,-1),p(b,-1,-1),p(b,-1,1),p(a,-1,1)],[p(b,1,-1),p(a,1,-1),p(a,1,1),p(b,1,1)],
      [p(b,-1,1),p(b,-1,-1),p(b,1,-1),p(b,1,1)],[p(a,-1,-1),p(a,-1,1),p(a,1,1),p(a,1,-1)]]
  }),light?{light:q=>light(floor(q/6))}:{})
}
/** Rivet and nail heads as one part: list of [foot, normal]. Distant models leave them out. */
export function studs(w,id,name,color,list,r,h=r*.6) {
  if (w.lod!=='near'||!list.length) return
  const k=6
  quads(w,id,name,color,list.flatMap(([p,n])=>{
    const u=unit(cross(n,abs(n[1])<.8?[0,1,0]:[1,0,0])),v=cross(n,u)
    const at=(i,q,e)=>{const a=i*TAU/k;return add(add(p,mul(n,e)),add(mul(u,q*cos(a)),mul(v,q*sin(a))))}
    return [...Array.from({length:k},(_,i)=>[at(i,r,0),at(i+1,r,0),at(i+1,r*.62,h),at(i,r*.62,h)]),
      [at(0,r*.62,h),at(1,r*.62,h),at(2,r*.62,h),at(3,r*.62,h)],[at(0,r*.62,h),at(3,r*.62,h),at(4,r*.62,h),at(5,r*.62,h)]]
  }))
}

/**
 * Lattice of two layers of flat bars at 45° inside [x0,x1] × [y0,y1], riveted at
 * the crossings. map(x,y,z) seats the panel and N is its normal in that frame.
 */
export function lattice(w,id,color,map,[x0,x1],[y0,y1],N,{pitch=.15,bar=.018,thick=.003,rivets=true,name='lacquer'}={}) {
  const p=w.lod==='far'?pitch*2:pitch,list=[],heads=[],W=x1-x0,H=y1-y0
  // Lines x ± y = c, spaced along the lower edge.
  const n=max(1,round(W/p)),q=W/n,rows=Math.ceil((W+H)/q)
  for (const s of signs) for (let i=0;i<rows;i++) {
    const c=(i+.5)*q,from=max(0,c-H),to=min(W,c)
    if (to-from<.012) continue
    const at=x=>map(s>0?x0+x:x1-x,y0+c-x,s*thick*.5)
    list.push([at(from),at(to),N,bar,thick])
  }
  flats(w,id,name,color,list)
  if (rivets) {
    for (let i=0;i<rows;i++) for (let j=0;j<rows;j++) {
      // x + y = a meets (W - x) + y = b.
      const a=(i+.5)*q,b=(j+.5)*q,x=(a-b+W)/2,y=a-x
      if (x>.006&&x<W-.006&&y>.006&&y<H-.006) heads.push([map(x0+x,y0+y,thick),N])
    }
    studs(w,id+'.rivets',name,color,heads,bar*.36)
  }
}

/** Chain of welded oval links hanging taut from a to b. */
export function chain(w,id,name,color,a,b,{pitch=.036,wire=.0035,wide=.011}={}) {
  const d=sub(b,a),L=hypot(...d),t=unit(d),n=max(1,round(L/pitch)),p=L/n
  if (w.lod==='far') return w.sweep(id,name,color,[a,b],wire*1.6,{n:4})
  const s=unit(cross(t,abs(t[1])<.9?[0,1,0]:[1,0,0])),v=cross(t,s),k=w.detail(5,2,1),h=p/2+wire-wide
  for (let i=0;i<n;i++) {
    const c=add(a,mul(d,(i+.5)/n)),u=i%2?s:v,loop=[]
    for (const e of [1,-1]) for (const q of path(k,f=>f)) loop.push(add(c,add(mul(t,e*(h+wide*sin(PI*q))),mul(u,e*wide*cos(PI*q)))))
    loop.push(loop[0])
    w.sweep(id+'.'+i,name,color,loop,wire,{n:w.detail(6,3,3),closed:true,normal:i%2?v:s})
  }
}
/** Eye or hook ring that stands in the plane of the two given axes. */
export const loop=(w,id,name,color,at,u,v,r,wire,span=1,n=w.detail(18,9,5))=>
  w.sweep(id,name,color,path(n,f=>add(at,add(mul(u,r*cos(span*TAU*f)),mul(v,r*sin(span*TAU*f))))),wire,{n:w.detail(8,5,3),closed:span===1,normal:cross(u,v)})

/** Flat spiral from the outer end inwards, as points in the plane of u and v around a centre. */
export const volute=(c,u,v,r0,r1,a0,turns,n)=>path(n,f=>{
  const a=a0+TAU*turns*f,r=mix(r0,r1,f**.8)
  return add(c,add(mul(u,r*cos(a)),mul(v,r*sin(a))))
})

/** Polished stone slab with an eased edge. The top is a grid, so the veins live in its vertex colours. */
export function marble(w,id,[hx,hz],y0,y1,color,vein,{at=[0,0],r=.02}={}) {
  const a=new Color(color),v2=new Color(vein),n=w.detail(110,34,1),m=max(1,round(n*hz/hx)),out=new Color(),h=y1-y0,p=rnd(w.seed,71)*9
  // Broad clouds sit in the vertex colours, fine veins wander over them as thin strips.
  const veins=(x,z)=>{
    const f=x*2.3+1.1*sin(z*4.1+p)+.6*sin(x*5.3-z*6.7+p),g=z*4.7-1.2*sin(x*3.1+p)+.5*sin(z*9+x*4)
    return min(1,max(0,1-2.6*abs(sin(f)))*.36+max(0,1-3.2*abs(sin(g)))*.24+.14*(.5+.5*sin(f*.7+g*.9)))
  }
  const own=p=>out.copy(a).lerp(v2,veins(p[0],p[2]+p[1])).clone()
  const ease=w.lod==='far'?[[y0,0],[y1,0]]:[[y0,h*.30],[y0+h*.10,h*.24],[y0+h*.34,h*.20],[y0+h*.40,0],[y0+h*.72,0],[y0+h*.88,h*.06],[y0+h*.97,h*.16],[y1,h*.32]]
  block(w,id,'china',color,ease.flatMap(([y,d],i)=>{const q=[y,hx-d,hz-d,...at];return i&&i<ease.length-1&&i<5?[q,q]:[q]}),{cut:r,wear:0,dirt:.01})
  const e=w.lod==='far'?0:h*.32+.0005,X=hx-e,Z=hz-e
  // The clipped corners of the slab are followed by the grid.
  w.skin(id+'.face','china',color,n,m,(u,v)=>{
    let x=mix(-X,X,u),z=mix(Z,-Z,v)
    const over=abs(x)+abs(z)-(X+Z-r);if (over>0) {x-=Math.sign(x)*over/2;z-=Math.sign(z)*over/2}
    return [at[0]+x,y1+.0002,at[1]+z,x/.28,z/.28,1,0,own([x,0,z])]
  },{wear:0,dirt:0})
  if (w.lod==='far') return
  const count=w.lod==='near'?round(9*hx+5):round(4*hx+2),strips=[]
  for (let i=0;i<count;i++) {
    const R=k=>rnd(w.seed,i*61+k+2000);let x=mix(-X,X,(i+R(0))/count),z=mix(-Z,Z,R(1)),turn=mix(.2,1.2,R(2))*(R(3)>.35?1:-1),size=mix(.0008,.0028,R(4)**2),last=null
    for (let k=0;k<26;k++) {
      turn+=(R(k+10)-.5)*.62;const q=mix(.012,.030,R(k+36)),nx=-sin(turn),nz=cos(turn),d=size*sin(PI*(k+.6)/26.2)*mix(.7,1.3,R(k+2)),row=[[x-nx*d,z-nz*d],[x+nx*d,z+nz*d]]
      if (row.some(([a,c])=>abs(a)>X-.006||abs(c)>Z-.006||abs(a)+abs(c)>X+Z-r-.006)) {if (last) break;x*=.9;z*=.9;continue}
      if (last) strips.push([last[0],last[1],row[1],row[0]].map(([a,c])=>[at[0]+a,y1+.0005,at[1]+c]))
      last=row;x+=cos(turn)*q;z+=sin(turn)*q
    }
  }
  // Every strip faces upwards, whichever way it ran.
  quads(w,id+'.veins','china',out.copy(a).lerp(v2,.62).getHex(),strips.map(q=>cross(sub(q[1],q[0]),sub(q[3],q[0]))[1]>0?q:[...q].reverse()))
}

/** Printed departure table on a sheet W × H. map(x,y,k) has the origin at the lower left, k lifts by layers. */
export function schedule(w,id,[W,H],key,map,{word,paper=0xe6dbbb,accent=0x7c2a22}) {
  const q=(x,y,X,Y,k=1)=>[map(x,y,k),map(X,y,k),map(X,Y,k),map(x,Y,k)],R=n=>rnd(w.seed,key*977+n)
  quads(w,id+'.paper','paper',paper,[q(0,0,W,H,0)])
  const g=W*.045,top=H*.865,name=W*.27,cols=9,cw=(W-2*g-name)/cols,rows=round((top-g-.05)/.0245),rh=(top-g-.05)/rows
  if (w.lod==='far') return quads(w,id+'.tone','paper',0xa39a83,[q(g+.01,g+.01,g+name*.8,top-.06),...Array.from({length:cols},(_,c)=>q(g+name+(c+.2)*cw,g+.01,g+name+(c+.8)*cw,top-.06))])
  const rule=[],print=[],bold=[],near=w.lod==='near',size=min(.052,.052*W*.72/measure(word,.052))
  for (const [y,t] of [[top,.0022],[top-.045,.0009],[g,.0022]]) rule.push(q(g,y,W-g,y+t))
  for (const x of [g,W-g-.0012]) rule.push(q(x,g,x+.0012,top))
  for (let c=0;c<cols;c++) rule.push(q(g+name+c*cw-.0003,g,g+name+c*cw+(c?.0003:.0012),top))
  quads(w,id+'.title','paper',accent,lettering(word,size,{map:(x,y)=>map(W/2+x,H*.905+y,1),weight:.16}))
  bold.push(q(W*.36,H*.882,W*.64,H*.8845))
  for (let c=0;c<cols;c++) {
    const x=g+name+(c+.5)*cw
    if (near) print.push(...lettering(String(100+floor(R(c+5)*800)),.0085,{map:(a,b)=>map(x+a,top-.019+b,1),weight:.15}))
    bold.push(q(x-cw*.3,top-.036,x+cw*(R(c+20)*.2+.1),top-.0325))
  }
  for (let r=0;r<rows;r++) {
    const y=top-.050-(r+.62)*rh,main=r===0||r===rows-1||R(r+40)>.80,h=main?.0042:.0028,into=main?bold:print
    let x=g+.007+(main?0:.008)
    const end=x+name*mix(.42,.86,R(r+90))
    // Names are only word shapes, dotted out to the first column.
    for (let k=0;x<end-.004&&k<4;k++) {const s=min(end-x,mix(.018,.06,R(r*5+k+140)));into.push(q(x,y,x+s,y+h));into.push(q(x,y+h,x+.0022,y+h*1.6));x+=s+.004}
    if (near) for (let d=x+.004;d<g+name-.006;d+=.0075) print.push(q(d,y,d+.0012,y+.0012))
    for (let c=0;c<cols;c++) {
      if (R(r*cols+c+300)>.86) {print.push(q(g+name+(c+.38)*cw,y+.0012,g+name+(c+.62)*cw,y+.002));continue}
      const x=g+name+(c+.5)*cw,b=R(c+800)>.72?bold:print
      if (near) {b.push(q(x-cw*.31,y,x-cw*.05,y+h));b.push(q(x+cw*.05,y,x+cw*.31,y+h))} else b.push(q(x-cw*.31,y,x+cw*.31,y+h))
    }
    if (r%5===4&&r<rows-1) rule.push(q(g,y-rh*.36,W-g,y-rh*.36+.0005))
  }
  quads(w,id+'.rules','paper',0x4a443b,rule);quads(w,id+'.print','paper',0x4c4740,print);quads(w,id+'.bold','paper',ink,bold)
}
