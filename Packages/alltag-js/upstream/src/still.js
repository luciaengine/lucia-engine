import { BufferGeometry, Float32BufferAttribute, Color, Matrix4, Euler } from 'three'
import { TAU, mix, path, rnd, curve } from './skin.js'
import { crafted, tone } from './craft.js'

// Shared shapes for small personal things: bound books, folded cloth, stitched
// leather, spun metal and printed paper. Every helper writes through a skin Writer.
const {sin,cos,abs,sign,hypot,PI}=Math

/**
 * Crafted writer with finer finishes: felt and silk show a close weave, china and
 * lacquer keep a clean glaze without the chips of worn enamel or paint.
 */
export const dressed=b=>{
  const w=crafted(b)
  w.slots={...w.slots,felt:['cloth',1.7],china:['enamel',.004],lacquer:['paint',.004]}
  return w
}
/** Runs draw() with every skin seated by one rigid matrix. at in metres, rot as XYZ Euler angles. */
export function placed(w,at,rot,draw) {
  const {frame,floor}=w,m=new Matrix4().makeRotationFromEuler(new Euler(...rot)).setPosition(...at)
  w.frame=frame?frame.clone().multiply(m):m
  w.floor=-Infinity
  draw()
  w.frame=frame
  w.floor=floor
}
/** Arc points [x, y] around a centre, angles in radians from +X towards +Y. */
export const arc=(x,y,r,a0,a1,n)=>path(n,t=>{const a=mix(a0,a1,t);return [x+r*cos(a),y+r*sin(a)]})
/** Smooth [radius, height] profile through a few points at equal arc length. */
export const flow=(points,n)=>curve(points.map(([r,y])=>[r,y,0]),n).map(([r,y])=>[Math.max(0,r),y])

// Rows that turn by more than about 35° are doubled, so the edge stays crisp.
const sharp=(rows,key)=>rows.flatMap((row,i)=>{
  if (!i||i===rows.length-1) return [row]
  const [a,b,c]=[rows[i-1],row,rows[i+1]].map(key),u=[b[0]-a[0],b[1]-a[1]],v=[c[0]-b[0],c[1]-b[1]]
  return (u[0]*v[0]+u[1]*v[1])<.82*hypot(...u)*hypot(...v)?[row,row]:[row]
})

/** Turned part like craft.turned, but only real edges of the profile stay crisp. */
export function spun(w,id,name,color,profile,{at=[0,0,0],axis='y',n=w.detail(40,22,12),squash=1,light=()=>1,own,cuts,...o}={}) {
  if (cuts) n=cuts.length-1
  const rows=sharp(profile,p=>p),R=Math.max(...profile.map(p=>p[0]))
  let run=0
  const runs=rows.map((p,i)=>run+=i?hypot(p[0]-rows[i-1][0],p[1]-rows[i-1][1]):0)
  w.skin(id,name,color,n,rows.length-1,(t,_,i,j)=>{
    const u=cuts?cuts[i]:t,[r,y]=rows[j],a=u*TAU,p=[r*sin(a),y,r*cos(a)*squash]
    const q=axis==='y'?p:axis==='x'?[p[1],p[2],p[0]]:[p[2],p[0],p[1]]
    return [q[0]+at[0],q[1]+at[1],q[2]+at[2],u*TAU*R/.28,runs[j]/.28,light(u,r,y),0,own?.(u,r,y,i)]
  },{seam:true,...o})
}
/** Positions from 0 to 1 with doubled inner edges, so colours can change without a blend. */
export const crispCuts=(edges,sub=1)=>edges.slice(1).flatMap((e,i)=>path(sub,t=>mix(edges[i],e,t)))

/**
 * Loft through level rounded rectangles [y, half x, half z, corner radius,
 * centre x, centre z]. Rows may run up the outside and down the inside again.
 * caps closes the first row downwards and the last row upwards.
 */
export function loft(w,id,name,color,rows,{caps=[true,true],k=w.detail(6,3,1),light=()=>1,own,...o}={}) {
  const ring=([y,x,z,r=0,cx=0,cz=0])=>{
    const q=Math.min(r,x-1e-5,z-1e-5)
    return [[1,1],[-1,1],[-1,-1],[1,-1]].flatMap(([sx,sz],c)=>path(k,t=>{
      const a=(c+t)*PI/2
      return [cx+sx*(x-q)+q*cos(a),y,cz+sz*(z-q)+q*sin(a)]
    }))
  }
  const doubled=sharp(rows,([y,x,z])=>[x+z,2*y]),R=doubled.map(ring),n=R[0].length
  const wide=R.reduce((a,b)=>b[0][0]+b[0][2]>a[0][0]+a[0][2]?b:a),around=[0]
  for (let i=1;i<=n;i++) around.push(around[i-1]+hypot(wide[i%n][0]-wide[i-1][0],wide[i%n][2]-wide[i-1][2]))
  let run=0
  const runs=doubled.map((p,j)=>run+=j?hypot(p[0]-doubled[j-1][0],p[1]-doubled[j-1][1]):0)
  // The ring runs from +X to +Z, so the grid is reversed to face outwards.
  if (R.length>1) w.skin(id,name,color,n,R.length-1,(_,v,i,j)=>{
    const p=R[j][i%n]
    return [...p,around[i]/.28,runs[j]/.28,light(p),0,own?.(p)]
  },{seam:true,reverse:true,...o})
  for (const e of [0,1]) if (caps[e]) {
    const [y,,,,cx=0,cz=0]=rows[e?rows.length-1:0],r=R[e?R.length-1:0]
    w.skin(id+(e?'.top':'.base'),name,color,n,1,(_,v,i)=>{
      const p=[cx,y,cz].map((c,q)=>mix(c,r[i%n][q],v))
      return [...p,p[0]/.28,p[2]/.28,light(p),0,own?.(p)]
    },{centre:true,seam:true,reverse:e===0,...o})
  }
}
/** Flat board with rounded corners and eased edges between two heights. */
export const slab=(w,id,name,color,[x,z],[y0,y1],{r=.004,ease=.0015,at=[0,0],...o}={})=>{
  const e=Math.min(ease,(y1-y0)*.45),c=[r,at[0],at[1]],s=[Math.max(0,r-e),at[0],at[1]]
  loft(w,id,name,color,w.lod==='near'&&e>0?[[y0,x-e,z-e,...s],[y0+e,x,z,...c],[y1-e,x,z,...c],[y1,x-e,z-e,...s]]:
    [[y0,x,z,...c],[y1,x,z,...c]],o)
}

/** Stuffed or padded form, from an ellipsoid (edge 1) to a soft box (edge near .2). shape(p,u,v) may dent it. */
export function pad(w,id,name,color,at,[x,y,z],{edge=.5,flat=edge,n=w.detail(26,14,8),m=Math.max(4,Math.round(n*.6)),shape,light=()=>1,own,...o}={}) {
  const q=(v,e)=>sign(v)*abs(v)**e
  w.skin(id,name,color,n,m,(u,v)=>{
    const a=u*TAU,b=(v-.5)*PI,k=q(cos(b),flat)
    let p=[x*q(sin(a),edge)*k,y*q(sin(b),flat),z*q(cos(a),edge)*k]
    if (v<1e-9||v>1-1e-9) p=[0,sign(v-.5)*y,0]
    if (shape) p=shape(p,v===0||v===1?0:u,v)
    return [at[0]+p[0],at[1]+p[1],at[2]+p[2],(p[0]+.4*p[1])/.28,(p[2]+.6*p[1])/.28,light(p,u,v),0,own?.(p,u,v)]
  },{seam:true,poles:true,...o})
}

/**
 * Strip of real thickness: a centre line [x, y] drawn out along Z from z0 to z1.
 * Folds, rolls, straps and curved pages share it. warp([x,y,z],s,q) bends the result,
 * s runs along the line and q across it.
 */
export function band(w,id,name,color,line,t,[z0,z1],{nz=1,cuts,warp=p=>p,light=()=>1,own,ends=true,...o}={}) {
  const last=line.length-1,across=cuts??path(nz,t=>t)
  nz=across.length-1
  let run=0
  const runs=line.map((p,i)=>run+=i?hypot(p[0]-line[i-1][0],p[1]-line[i-1][1]):0)
  const normal=line.map((_,i)=>{
    const a=line[Math.max(0,i-1)],b=line[Math.min(last,i+1)],d=hypot(b[0]-a[0],b[1]-a[1])||1
    return [-(b[1]-a[1])/d,(b[0]-a[0])/d]
  })
  // A warp or a swapped depth may mirror the strip, and with it every winding.
  const e=1e-3,mid=[line[last>>1][0],line[last>>1][1],mix(z0,z1,.5)],o0=warp(mid,.5,.5)
  const [A,B,C]=[0,1,2].map(k=>warp(mid.map((v,i)=>v+(i===k?e:0)),.5,.5).map((v,i)=>v-o0[i]))
  const mirrored=(A[0]*(B[1]*C[2]-B[2]*C[1])+A[1]*(B[2]*C[0]-B[0]*C[2])+A[2]*(B[0]*C[1]-B[1]*C[0]))*(z1-z0)<0
  const at=(i,side,q)=>warp([line[i][0]+normal[i][0]*side*t/2,line[i][1]+normal[i][1]*side*t/2,mix(z0,z1,q)],runs[i]/run,q)
  for (const side of [1,-1]) w.skin(id+(side>0?'.face':'.back'),name,color,last,nz,(_,q,i,j)=>{
    const v=across[j]
    return [...at(i,side,v),runs[i]/.28,mix(z0,z1,v)/.28,light(runs[i]/run,v,side),0,own?.(runs[i],mix(z0,z1,v),side,i,j)]
  },{reverse:side>0!==mirrored,...o})
  for (const e of [0,1]) w.skin(id+(e?'.front':'.rear'),name,color,last,1,(_,v,i)=>
    [...at(i,v*2-1,e),runs[i]/.28,v*t/.28,.9*light(runs[i]/run,e,0),0,own?.(runs[i],mix(z0,z1,e),0)],{reverse:e===0!==mirrored,...o})
  if (ends) for (const e of [0,1]) w.skin(id+(e?'.tail':'.head'),name,color,1,nz,(u,_,i,j)=>{
    const v=across[j]
    return [...at(e?last:0,u*2-1,v),u*t/.28,mix(z0,z1,v)/.28,.92,0,own?.(e?run:0,mix(z0,z1,v),0,e?last:0,j)]
  },{reverse:e===0!==mirrored,...o})
}
/** Centre line of cloth folded back and forth: layers of half width x, pitch p, starting at height y. */
export function pleat(x,y,p,layers,k=5) {
  const line=[]
  for (let i=0;i<layers;i++) {
    const s=i%2?-1:1,h=y+i*p
    line.push([-s*(i?x-p/2:x),h],[0,h],[s*(x-p/2),h])
    if (i<layers-1) line.push(...arc(s*(x-p/2),h+p/2,p/2,s>0?-PI/2:-PI/2,s>0?PI/2:-PI*1.5,k).slice(1,-1))
  }
  return line
}
/** Spiral centre line from radius r0 to r1 around [0, y]. It ends below, moving to +X. */
export const spiral=(y,r0,r1,turns,n)=>path(n,t=>{
  const a=-PI/2+TAU*turns*(t-1),r=mix(r0,r1,t)
  return [r*cos(a),y+r*sin(a)]
})

/** Loose flat quads as one part: print, stitches, scales. Corners run anticlockwise seen from the front. */
export function quads(w,id,name,color,list,{light=()=>1,normal}={}) {
  if (!list.length) return
  const p=[],n=[],uv=[],rgb=[],ix=[],c=new Color(color),[slot,scale]=w.slots[name]??[name,1]
  list.forEach((quad,q)=>{
    // The diagonals also give a normal for a triangular mark.
    const [a,b,e,d]=quad,u=e.map((v,i)=>v-a[i]),v=d.map((x,i)=>x-b[i])
    const m=normal??[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]]
    const L=hypot(...m)||1,k=light(q)
    for (const x of quad) {p.push(...x);n.push(m[0]/L,m[1]/L,m[2]/L);uv.push(x[0]/.28*scale,x[2]/.28*scale);rgb.push(c.r*k,c.g*k,c.b*k)}
    ix.push(4*q,4*q+1,4*q+2,4*q,4*q+2,4*q+3)
  })
  const g=new BufferGeometry()
  g.setAttribute('position',new Float32BufferAttribute(p,3))
  g.setAttribute('normal',new Float32BufferAttribute(n,3))
  g.setAttribute('uv',new Float32BufferAttribute(uv,2))
  g.setAttribute('color',new Float32BufferAttribute(rgb,3))
  g.setIndex(ix)
  if (w.frame) g.applyMatrix4(w.frame)
  w.b.add(id,slot,g,{rig:w.rig,offset:false,wear:0,dirt:0})
}

// Capitals and figures as pen strokes on a grid six units high.
const glyphs={A:'0,0 2,6 4,0|.8,2.2 3.2,2.2',B:'0,0 0,6 2.6,6 3.4,5.4 3.4,3.8 2.6,3.2 0,3.2|2.6,3.2 3.8,2.4 3.8,.8 2.8,0 0,0',
  C:'4,1.2 3,0 1.2,0 0,1.4 0,4.6 1.2,6 3,6 4,4.8',D:'0,0 0,6 2.4,6 4,4.6 4,1.4 2.4,0 0,0',E:'3.6,0 0,0 0,6 3.6,6|0,3.2 2.8,3.2',
  F:'0,0 0,6 3.6,6|0,3.2 2.8,3.2',G:'4,4.8 3,6 1.2,6 0,4.6 0,1.4 1.2,0 3,0 4,1.2 4,2.8 2.4,2.8',H:'0,0 0,6|4,0 4,6|0,3.1 4,3.1',
  I:'0,0 0,6',J:'3,6 3,1.2 2,0 .8,0 0,1.2',K:'0,0 0,6|4,6 0,2.4|1.3,3.5 4,0',L:'0,6 0,0 3.4,0',M:'0,0 0,6 2.4,2 4.8,6 4.8,0',
  N:'0,0 0,6 4,0 4,6',O:'1.2,0 0,1.4 0,4.6 1.2,6 3,6 4.2,4.6 4.2,1.4 3,0 1.2,0',P:'0,0 0,6 2.8,6 3.8,5.2 3.8,3.6 2.8,2.8 0,2.8',
  Q:'1.2,0 0,1.4 0,4.6 1.2,6 3,6 4.2,4.6 4.2,1.4 3,0 1.2,0|2.6,1.6 4.4,-.4',R:'0,0 0,6 2.8,6 3.8,5.2 3.8,3.8 2.8,3 0,3|2.2,3 4,0',
  S:'0,1 1,0 2.8,0 3.8,1 3.8,2.2 2.8,3 1,3.2 .1,4 .1,5 1,6 2.8,6 3.7,5.1',T:'0,6 4,6|2,6 2,0',U:'0,6 0,1.4 1.1,0 2.9,0 4,1.4 4,6',
  V:'0,6 2,0 4,6',W:'0,6 1.3,0 2.6,4.6 3.9,0 5.2,6',X:'0,0 4,6|0,6 4,0',Y:'0,6 2,3 4,6|2,3 2,0',Z:'0,6 3.8,6 0,0 3.8,0',
  0:'1,0 0,1.3 0,4.7 1,6 2.4,6 3.4,4.7 3.4,1.3 2.4,0 1,0',1:'0,4.8 1.2,6 1.2,0',2:'0,4.8 1,6 2.6,6 3.5,5 3.5,3.9 0,0 3.6,0',
  3:'0,5.2 1,6 2.6,6 3.4,5.2 3.4,4 2.6,3.3 1.4,3.3|2.6,3.3 3.6,2.4 3.6,1 2.6,0 1,0 0,.9',4:'2.8,0 2.8,6 0,2 3.8,2',5:'3.3,6 .4,6 .1,3.3 2.4,3.6 3.5,2.6 3.5,1 2.4,0 .9,0 0,.8',
  6:'3.2,5.4 2.4,6 1.1,6 0,4.4 0,1.3 1,0 2.5,0 3.5,1.1 3.5,2.5 2.5,3.5 1,3.5 0,2.6',7:'0,6 3.6,6 1.4,0',8:'1,3.2 .1,4.1 .1,5.2 1,6 2.5,6 3.4,5.2 3.4,4.1 2.5,3.2 1,3.2 0,2.2 0,.9 1,0 2.5,0 3.5,.9 3.5,2.2 2.5,3.2',
  9:'3.5,3.4 2.5,2.5 1,2.5 0,3.5 0,4.9 1,6 2.5,6 3.5,4.7 3.5,1.6 2.4,0 1.1,0 .3,.6','.':'0,0 .1,.3','-':'0,2.8 2.2,2.8','/':'0,-.6 2.6,6.4','&':'4,0 .8,4.4 .8,5.4 1.6,6 2.4,5.4 2.4,4.5 .2,2.2 .2,.9 1.2,0 2.6,0 4,2.2'}
glyphs[',']='.7,.55 .55,-.25 0,-1'
glyphs[';']='.5,4.2 .5,4.55|.7,1.3 .55,.5 0,-.25'
const strokes=new Map()
const strokesOf=c=>{
  if (!strokes.has(c)) strokes.set(c,(glyphs[c]??'').split('|').filter(Boolean).map(s=>s.split(' ').map(p=>p.split(',').map(Number))))
  return strokes.get(c)
}
const wide=c=>c===' '?2.4:Math.max(0,...strokesOf(c).flat().map(p=>p[0]))
export const measure=(text,size,gap=1.3)=>([...text].reduce((s,c)=>s+wide(c)+gap,0)-gap)*size/6
/**
 * Capitals as quads. right and up span the writing plane, map(x,y) places a point given in metres.
 * split cuts each stroke for writing on curved ground. */
export function lettering(text,size,{map,at=[0,0,0],right=[1,0,0],up=[0,0,-1],weight=.12,gap=1.3,align=.5,slope=0,split=1}={}) {
  const put=map??((x,y)=>at.map((v,i)=>v+right[i]*x+up[i]*y)),k=size/6,out=[],h=weight*size/2
  let x=-align*measure(text,size,gap)
  for (const c of text) {
    for (const line of strokesOf(c)) for (let i=1;i<line.length;i++) {
      const [A,B]=[line[i-1],line[i]].map(([p,q])=>[x+(p+slope*q)*k,q*k]),cut=p=>[mix(A[0],B[0],p),mix(A[1],B[1],p)]
      for (let c=0;c<split;c++) {
        const a=cut(c/split),b=cut((c+1)/split),d=hypot(b[0]-a[0],b[1]-a[1])
      const e=[(b[0]-a[0])/d*h,(b[1]-a[1])/d*h],n=[-e[1],e[0]]
      out.push([[a[0]-e[0]*.8-n[0],a[1]-e[1]*.8-n[1]],[b[0]+e[0]*.8-n[0],b[1]+e[1]*.8-n[1]],
        [b[0]+e[0]*.8+n[0],b[1]+e[1]*.8+n[1]],[a[0]-e[0]*.8+n[0],a[1]-e[1]*.8+n[1]]].map(p=>put(...p)))
      }
    }
    x+=(wide(c)+gap)*k
  }
  return out
}
/** Body text set as dark word bars. map(x,y) places a point of the block, y runs down from 0. */
export function setText(w,key,[width,height],leading,map,{ink=.42,indent=5}={}) {
  const out=[],rows=Math.floor(height/leading)
  let k=key*997
  const r=()=>rnd(w.seed,k++)
  for (let j=0;j<rows;j++) {
    const y=-(j+.5)*leading,h=leading*ink/2,end=(j+1)%indent===0?width*(.35+.5*r()):width
    let x=j%indent===0&&j?leading*1.2:0
    while (x<end-leading*.6) {
      const s=Math.min(end-x,leading*(.9+3.2*r()))
      out.push([map(x,y-h),map(x+s,y-h),map(x+s,y+h),map(x,y+h)])
      x+=s+leading*.42
    }
  }
  return out
}
/** Handwriting: joined loops along ruled lines, as thin quads. */
export function script(w,key,[width,height],leading,map,{pen=.00035,step=w.detail(4,2,1),short=.7}={}) {
  const out=[],rows=Math.floor(height/leading)
  for (let j=0;j<rows;j++) {
    let x=j===0?0:width*.02*rnd(w.seed,key+j),last=null
    const end=width*(j===rows-1?short:.9+.1*rnd(w.seed,key+j+50)),y=-(j+.6)*leading
    let word=0,k=0
    while (x<end) {
      const f=rnd(w.seed,key*131+j*61+k++),tall=f>.8?1.9:f<.12?-1.1:.8
      if (word>2+5*rnd(w.seed,key+j*7+k)) {x+=leading*.45;word=0;last=null}
      const s=leading*(.17+.08*f)
      for (let i=0;i<step;i++) {
        const t=(i+1)/step,p=[x+s*t+.05*leading*sin(t*TAU)*tall,y+leading*.2*tall*sin(t*PI)]
        if (last) {
          const d=hypot(p[0]-last[0],p[1]-last[1])||1,n=[-(p[1]-last[1])/d*pen/2,(p[0]-last[0])/d*pen/2]
          out.push([map(last[0]-n[0],last[1]-n[1]),map(p[0]-n[0],p[1]-n[1]),map(p[0]+n[0],p[1]+n[1]),map(last[0]+n[0],last[1]+n[1])])
        }
        last=p
      }
      x+=s
      word++
    }
  }
  return out
}
/** Row of stitches along points with a facing normal, one quad each. */
export function stitches(points,normal,{pitch=.006,length=.6,width=.0011}={}) {
  const out=[]
  for (let i=1;i<points.length;i++) {
    const a=points[i-1],d=points[i].map((v,k)=>v-a[k]),L=hypot(...d),t=d.map(v=>v/L),n=Math.max(1,Math.round(L/pitch))
    const s=[normal[1]*t[2]-normal[2]*t[1],normal[2]*t[0]-normal[0]*t[2],normal[0]*t[1]-normal[1]*t[0]].map(v=>v*width/2)
    for (let k=0;k<n;k++) {
      const [p,q]=[k+.5-length/2,k+.5+length/2].map(f=>a.map((v,c)=>v+t[c]*L*f/n))
      out.push([p.map((v,c)=>v-s[c]),q.map((v,c)=>v-s[c]),q.map((v,c)=>v+s[c]),p.map((v,c)=>v+s[c])])
    }
  }
  return out
}
/** Filled disc or polygon in the plane of right and up, as quads around its first corner. */
export const fan=(outline,map)=>path(Math.ceil((outline.length-2)/2)-1,(_,i)=>
  [outline[0],outline[2*i+1],outline[2*i+2],outline[Math.min(2*i+3,outline.length-1)]].map(p=>map(...p)))
  .filter(q=>hypot(...q[1].map((v,k)=>v-q[2][k]))>1e-7)

/** Closed or cut rod through the writer. */
export const rod=(w,id,name,color,a,b,r,o={})=>w.sweep(id,name,color,[a,b],r,{n:w.detail(12,8,5),...o})
/** Wire or handle on a smooth curve through a few points. */
export const wire=(w,id,name,color,points,r,{steps=w.detail(20,11,6),...o}={})=>
  w.sweep(id,name,color,curve(points,steps),r,{n:w.detail(10,7,4),...o})
/** Closed ring around an axis, for bezels, rims and eyes. */
export const ring=(w,id,name,color,at,R,r,{axis='y',n=w.detail(32,18,10),sides=w.detail(8,6,4),...o}={})=>
  w.sweep(id,name,color,path(n,t=>{
    const c=R*cos(TAU*t),s=R*sin(TAU*t)
    return axis==='y'?[at[0]+c,at[1],at[2]+s]:axis==='x'?[at[0],at[1]+c,at[2]+s]:[at[0]+c,at[1]+s,at[2]]
  }),r,{n:sides,closed:true,normal:axis==='y'?[0,1,0]:axis==='x'?[1,0,0]:[0,0,1],...o})
export { Color, tone }
