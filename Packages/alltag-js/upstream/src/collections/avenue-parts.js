import { mix, path, curve, TAU } from '../skin.js'
import { quads } from '../still.js'
import { add, mul, sub, cross, unit } from '../math.js'

// Shapes shared by the town square pieces: polygonal mouldings, raised panels,
// scrolls and the numerals of a clock dial.
const {sin,cos,tan,hypot,max,min,abs,PI}=Math
export const signs=[-1,1]

// Rows that turn by more than about 25° are doubled, so arrises stay crisp.
export const crisp=rows=>rows.flatMap((p,i)=>{
  if (!i||i===rows.length-1) return [p]
  const u=sub(p,rows[i-1]),v=sub(rows[i+1],p)
  return u.reduce((s,x,k)=>s+x*v[k],0)<.9*hypot(...u)*hypot(...v)?[p,p]:[p]
})
/** Bulged line between two profile corners. bulge is positive towards the left of the direction of travel. */
export const swell=([a,b],[c,d],bulge,n)=>path(n,t=>{
  const L=hypot(c-a,d-b),k=bulge*sin(PI*t)
  return [mix(a,c,t)-(d-b)/L*k,mix(b,d,t)+(c-a)/L*k]
})
/** Flat spiral in the plane of u and v around c, from radius r0 to r1. */
export const volute=(c,u,v,r0,r1,a0,turns,n)=>path(n,f=>{
  const a=a0+TAU*turns*f,r=mix(r0,r1,f**.85)
  return add(c,add(mul(u,r*cos(a)),mul(v,r*sin(a))))
})

/**
 * One side of a polygonal moulding, drawn in a facet frame whose wall lies in
 * the plane z. The profile lists [z, y] upwards on the outside, a is half the
 * facet angle, so neighbouring sides meet in a mitre. ends closes a cut run.
 */
export function girdle(w,id,name,color,profile,a,{ends=[false,false],base,...o}={}) {
  const rows=crisp(profile),k=tan(a),run=[0]
  for (let i=1;i<rows.length;i++) run.push(run[i-1]+hypot(...sub(rows[i],rows[i-1])))
  w.skin(id,name,color,1,rows.length-1,(u,_,i,j)=>{const [z,y]=rows[j],x=(2*u-1)*z*k;return [x,y,z,x/.28,run[j]/.28,1]},o)
  const root=base??min(...profile.map(p=>p[0])),low=profile[0][1],high=profile.at(-1)[1],hub=[root,(low+high)/2],edge=[[root,low],...profile,[root,high]]
  for (const e of [0,1]) if (ends[e]) quads(w,id+'.end.'+e,name,color,edge.slice(1).map((p,i)=>{
    const s=e?1:-1,at=([z,y])=>[s*z*k,y,z],[p0,p1]=e?[p,edge[i]]:[edge[i],p]
    return [at(hub),at(p0),at(p1),at(p1)]
  }).filter(q=>hypot(...cross(sub(q[1],q[0]),sub(q[2],q[0])))>1e-9))
}

/** Rectangular relief on a facet: rows of [inset, z] from the edge to the field. The grain runs upright unless lying. */
export function relief(w,id,name,color,[x0,y0,x1,y1],rows,{fill=true,lying=false,back=false,...o}={}) {
  const list=crisp(w.lod==='far'&&rows.length>2?[rows[0],rows.at(-1)]:rows),s=back?-1:1
  const at=([d,z],c)=>[s*(c===0||c===3?x0+d:x1-d),c<2?y0+d:y1-d,z]
  const put=p=>lying?[...p,p[0]/.28,p[1]/.28,1]:[...p,p[1]/.28,p[0]/.28,1]
  for (let c=0;c<4;c++) w.skin(id+'.side.'+c,name,color,1,list.length-1,(_,v,i,j)=>put(at(list[j],(c+i)%4)),o)
  if (!fill) return
  const q=[0,1,3,2].map(c=>at(rows.at(-1),c))
  w.skin(id+'.field',name,color,1,1,(_,v,i,j)=>put(q[2*j+i]),o)
}
/** Raised and fielded panel sunk behind a frame whose face lies at z. */
export const fielded=z=>[[-.005,z-.004],[0,z-.0004],[.004,z-.002],[.007,z-.008],[.012,z-.011],[.013,z-.016],[.026,z-.016],[.027,z-.013],[.062,z-.004],[.064,z-.001]]

/** Many sharp boxes as one part. Each entry is [x0, y0, z0, x1, y1, z1]. */
export const bricks=(w,id,name,color,list)=>quads(w,id,name,color,list.flatMap(([x,y,z,X,Y,Z])=>[
  [[x,y,Z],[X,y,Z],[X,Y,Z],[x,Y,Z]],[[X,y,z],[x,y,z],[x,Y,z],[X,Y,z]],[[X,y,Z],[X,y,z],[X,Y,z],[X,Y,Z]],
  [[x,y,z],[x,y,Z],[x,Y,Z],[x,Y,z]],[[x,Y,Z],[X,Y,Z],[X,Y,z],[x,Y,z]],[[x,y,z],[X,y,z],[X,y,Z],[x,y,Z]]]))

/** Tube whose radius thins from r0 to r1 along points. */
export const taper=(w,id,name,color,points,r0,r1,o={})=>w.sweep(id,name,color,points,t=>mix(r0,r1,t),{n:w.detail(12,8,5),normal:[0,0,1],...o})

// Figures as pen lines on a grid four units wide and six high. '~' marks a smooth curve.
const figures={0:['~oval 1.95 3 1.65 3'],1:['.55,4.75 1.95,6 1.95,0'],2:['~.35,4.3 .75,5.5 2,6 3.25,5.35 3.35,4.05 2.3,2.35 .3,.12','.3,.12 3.7,.12'],
  3:['~.45,4.9 1.1,5.8 2.1,6 3.15,5.3 3,3.95 1.6,3.28','~1.6,3.28 3.1,2.85 3.5,1.55 2.7,.25 1.5,0 .3,.95'],4:['2.75,6 .1,1.65 3.9,1.65','2.75,6 2.75,0'],
  5:['3.3,5.88 .85,5.88 .65,3.15','~.65,3.15 1.7,3.72 3,3.3 3.5,1.95 2.8,.45 1.5,0 .3,.8'],6:['~3.1,5.85 1.75,5.35 .6,3.8 .35,1.95 .95,.4 1.95,0 3.1,.55 3.5,1.85 3,3.2 1.95,3.65 .85,3.1 .38,2.1'],
  7:['.25,5.88 3.65,5.88','~3.65,5.88 2.4,3.3 1.7,0'],8:['~oval 1.95 4.55 1.35 1.45','~oval 1.95 1.6 1.62 1.6'],9:['~.8,.15 2.15,.65 3.3,2.2 3.55,4.05 2.95,5.6 1.95,6 .8,5.45 .4,4.15 .9,2.8 1.95,2.35 3.05,2.9 3.52,3.9']}
const lines=(c,n)=>figures[c].map(s=>{
  if (s.startsWith('~oval')) {const [x,y,a,b]=s.split(' ').slice(1).map(Number);return path(2*n,t=>[x+a*sin(TAU*t),y+b*cos(TAU*t)])}
  const p=s.replace('~','').split(' ').map(q=>q.split(',').map(Number))
  return s[0]==='~'?curve(p.map(q=>[...q,0]),n).map(q=>[q[0],q[1]]):p.flatMap((q,i)=>i&&i<p.length-1?[q,null,q]:[q])
}).flatMap(l=>l.reduce((all,p)=>{if (p) all.at(-1).push(p);else all.push([]);return all},[[]]))
/** Figures as quads, with thick uprights and thin cross strokes. map(x,y) seats the block, centred on the origin, in metres. */
export function figure(text,size,map,{n=14,weight=.155,thin=.07}={}) {
  const k=size/6,wide=[...text].map(c=>c==='1'?2.9:3.9),gap=.95,W=wide.reduce((a,b)=>a+b+gap,-gap),out=[]
  let x=-W/2
  ;[...text].forEach((c,i)=>{
    for (const l of lines(c,n)) {
      const last=l.length-1,round=hypot(...sub(l[0],l[last]))<1e-6
      const rail=l.map((p,j)=>{
        const a=l[j?j-1:round?last-1:0],b=l[j<last?j+1:round?1:last],d=unit([...sub(b,a),0]),h=3*mix(thin,weight,abs(d[1])**1.3),e=round?0:j===0?-.12:j===last?.12:0
        return signs.map(s=>[x+p[0]+d[0]*e-s*d[1]*h,p[1]-3+d[1]*e+s*d[0]*h])
      })
      for (let j=1;j<=last;j++) out.push([rail[j-1][0],rail[j][0],rail[j][1],rail[j-1][1]].map(([a,b])=>map(a*k,b*k)))
    }
    x+=wide[i]+gap
  })
  return out
}
/** Roman hour as quads in a box: map(x,y) with y from 0 at the foot to 1 at the head, x in shares of the height. */
export function roman(hour,map,limit) {
  const text=['I','II','III','IIII','V','VI','VII','VIII','IX','X','XI','XII'][hour-1],step={I:.27,V:.62,X:.62},W=[...text].reduce((s,c)=>s+step[c],0),k=min(1,limit/W),out=[]
  const bar=(x0,y0,x1,y1,h)=>out.push([[x0-h,y0],[x0+h,y0],[x1+h,y1],[x1-h,y1]].map(([x,y])=>map(x*k,y)))
  const foot=(x,y,h)=>out.push([[x-h,y],[x+h,y],[x+h,y+.045],[x-h,y+.045]].map(([a,b])=>map(a*k,b)))
  let x=-W/2
  for (const c of text) {
    const m=x+step[c]/2,r=.19
    if (c==='I') {bar(m,.03,m,.97,.068);foot(m,0,.136);foot(m,.955,.136)}
    if (c==='V') {bar(m,.0,m-r,.97,.068);bar(m+.02,.02,m+r,.97,.026);foot(m-r,.955,.125);foot(m+r,.955,.09)}
    if (c==='X') {bar(m+r,.03,m-r,.97,.068);bar(m-r,.03,m+r,.97,.026);for (const s of signs) {foot(m+s*r,0,s>0?.125:.09);foot(m+s*r,.955,s<0?.125:.09)}}
    x+=step[c]
  }
  return out
}
/** Spade hand as a closed outline [x, y]: rounded tail, slim stem, leaf and long tip. */
export function spade(L,stem,leaf,at,n) {
  const tail=.17*L,side=curve([[stem,at,0],[leaf*.42,at-.030*L,0],[leaf*.86,at-.018*L,0],[leaf,at+.030*L,0],[leaf*.80,at+.088*L,0],[leaf*.42,at+.150*L,0],[stem*.95,at+.215*L,0],[stem*.60,at+.29*L,0],[stem*.30,L*.97,0]],n).map(p=>[p[0],p[1]])
  const half=[...path(max(3,n>>1),t=>[stem*2.1*sin(mix(.05,PI-.55,t)),-tail-stem*2.1*cos(mix(.05,PI-.55,t))]),...side,[stem*.12,L]]
  return [...half,...half.map(([x,y])=>[-x,y]).reverse()]
}
