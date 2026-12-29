import { Color } from 'three'
import { TAU, mix, path, rnd, curve } from '../skin.js'
import { block, turned, beam } from '../craft.js'
import { signs } from '../geometry.js'

const {sin,cos,abs,min,max,PI}=Math
export const ebony=0x1b1613,ebonySoft=0x2a211c,shell=0x3f120b,gilt=0xd9a544,silver=0xd6cfb8

/** Rectangular moulding from [height, projection] pairs around a core of half sizes hx, hz. */
export function moulded(w,id,name,color,profile,[hx,hz],[cx,cz]=[0,0],o={}) {
  block(w,id,name,color,profile.flatMap(([y,d],i)=>{
    const r=[y,hx+d,hz+d,cx,cz]
    return i&&i<profile.length-1?[r,r]:[r]
  }),{cut:.0015,wear:.06,dirt:.04,...o})
}

/** Upright spiral member. starts strands wind round the core in the given turns. */
export function twist(w,id,name,color,[x,z],y0,y1,r,{turns=(y1-y0)/(r*6.5),starts=2,depth=.36,...o}={}) {
  const far=w.lod==='far'
  w.skin(id,name,color,far?6:w.detail(20,12,6),far?1:Math.ceil(turns*w.detail(24,14,1)),(u,v)=>{
    const a=u*TAU,q=far?.5:.5+.5*cos(starts*(a-turns*TAU*v)),k=r*(1-depth*(1-q))
    return [x+k*sin(a),mix(y0,y1,v),z+k*cos(a),u*TAU*r/.28,(y1-y0)*v/.28,.55+.5*q]
  },{seam:true,wear:.08,dirt:.05,...o})
}

/** Fluted or plain column with a gilt base and capital. */
export function column(w,id,name,color,[x,z],y0,y1,r,{flutes=12,trim=gilt}={}) {
  const n=w.detail(28,16,8),at=[x,0,z],h=min(r*1.5,(y1-y0)*.12),o={at,n,wear:.05,dirt:.03}
  turned(w,id+'.base','brass',trim,[[r*1.32,y0],[r*1.32,y0+h*.3],[r*1.12,y0+h*.4],[r*1.24,y0+h*.6],[r*1.2,y0+h*.8],[r,y0+h]],o)
  turned(w,id+'.capital','brass',trim,[[r*.92,y1-h*1.2],[r*1.02,y1-h*1.1],[r*.95,y1-h],[r*1.3,y1-h*.35],[r*1.36,y1-h*.25],[r*1.36,y1]],o)
  const m=flutes&&w.lod==='near'?flutes*4:n
  w.skin(id+'.shaft',name,color,m,w.detail(5,2,1),(u,v)=>{
    const a=u*TAU,k=flutes&&w.lod==='near'?.5-.5*cos(flutes*a):0,q=r*mix(1,.88,v*v)*(1-.09*k)
    return [x+q*sin(a),mix(y0+h*.95,y1-h*1.15,v),z+q*cos(a),u*TAU*r/.28,(y1-y0)*v/.28,1-.3*k]
  },{seam:true,wear:.05,dirt:.03})
}

/** Smooth turned profile through a few [radius, height] points. */
export const soft=(w,points)=>w.lod==='far'?points:curve(points.map(([r,y])=>[r,y,0]),w.detail(points.length*4,points.length*2,1)).map(([r,y])=>[Math.max(0,r),y])

/** Bun foot or knop. */
export const bun=(w,id,name,color,[x,z],r,h,y=0)=>turned(w,id,name,color,
  [[r*.55,y],[r*.9,y+h*.18],[r,y+h*.45],[r*.86,y+h*.74],[r*.5,y+h*.9],[r*.5,y+h]],{at:[x,0,z],crisp:false,n:w.detail(20,12,8),wear:.1})

/** Flat raised border on a front: outer half sizes, bar width, projection. */
export function border(w,b,id,[x,y,z],[hw,hh],bar,out,{name='brass',color=gilt,rig=w.rig}={}) {
  for (const s of signs) {
    b.box(id+'.h'+s,name,[x,y+s*(hh-bar/2),z],[2*hw,bar,out],{color,rig,radius:out*.3})
    b.box(id+'.v'+s,name,[x+s*(hw-bar/2),y,z],[bar,2*(hh-bar),out],{color,rig,radius:out*.3})
  }
}

/** Metal marquetry: mirrored scrolls along a stem, laid into the front at z. */
export function scrolls(w,id,[x,y,z],[hw,hh],{color=gilt,name='brass',rows=max(1,Math.round(hh/hw*.9)),line=min(hw,hh/rows)*.045}={}) {
  if (w.lod==='far') return
  const step=2*hh/rows,r=min(hw*.44,step*.40),o={n:w.detail(6,4,3),normal:[0,0,1],cap:false,wear:.02,dirt:0}
  const thin=[.0011,line]
  w.sweep(id+'.stem',name,color,[[x,y-hh,z],[x,y+hh,z]],thin,o)
  for (let i=0;i<rows;i++) for (const s of signs) {
    const cy=y-hh+step*(i+.52),flip=i%2?-1:1,from=[x,cy-flip*step*.46,z]
    // An S-curve leaves the stem and closes into a spiral.
    const spiral=t=>{
      const a=-PI/2+t*TAU*1.35,q=r*(1-.80*t)
      return [x+s*(hw*.50+q*cos(a)),cy+flip*q*sin(a),z]
    }
    const start=spiral(0)
    w.sweep(id+'.'+i+'.'+s,name,color,[from,[mix(from[0],start[0],.55),mix(from[1],start[1],.25),z],...path(w.detail(26,14,5),spiral)],
      t=>[thin[0],thin[1]*(1.5-t*.7)],o)
    const eye=spiral(1)
    turned(w,id+'.eye.'+i+'.'+s,name,color,[[line*2.1,z],[line*1.6,z+.0014],[0,z+.0014]],{at:[eye[0],eye[1],0],axis:'z',n:w.detail(10,6,4),wear:0,dirt:0})
    // Pointed leaves fill the outer corners.
    if (w.lod==='near') for (const [k,q] of [[1,.62],[-1,.5]]) {
      const p=[x+s*hw*.52,cy+k*r*1.05,z],e=[x+s*hw*.95,cy+k*step*.47,z]
      w.sweep(id+'.leaf.'+i+'.'+s+'.'+k,name,color,[p,[mix(p[0],e[0],.5),mix(p[1],e[1],.32),z],e],t=>[thin[0],line*2.4*q*sin(PI*min(1,.12+t*.88))+.0004],o)
    }
  }
}

/** Relief medallion with a beaded rim. */
export function medallion(w,id,[x,y,z],r,{color=gilt,name='brass',beads=20,petals=8}={}) {
  const m=w.detail(petals*8,petals*4,10),k=w.lod==='far'?0:1,flat={wear:.04,dirt:.04,seam:true}
  // Two rings of petals around a boss, inside a raised rim.
  const rows=w.lod==='far'?[1,.86,.4,0]:[1,1,.93,.86,.86,.80,.72,.62,.52,.44,.44,.36,.28,.20,.20,.12,0]
  w.skin(id,name,color,m,rows.length-1,(u,_,i,j)=>{
    const t=rows[j],a=u*TAU,q=abs(cos(petals*a/2)),q2=abs(sin(petals*a/2))
    let h=t>.85?.05+.10*sin(PI*min(1,(1-t)/.14)):t>.43?.04+k*.15*q**.7*sin(PI*min(1,(.86-t)/.42))+.04*(.86-t):t>.19?.10+k*.13*q2**.7*sin(PI*min(1,(.45-t)/.26)):.14+.14*cos(t/.2*PI/2)
    if (j===0) h=0
    const l=t>.85?1:t>.43?.45+.55*q:t>.19?.5+.5*q2:1
    return [x+r*t*sin(a),y+r*t*cos(a),z+r*h,sin(a)*t*r/.28,cos(a)*t*r/.28,k?l:.85]
  },{...flat,reverse:true})
  if (w.lod==='near') for (let i=0;i<beads;i++) {
    const a=i*TAU/beads
    turned(w,id+'.bead.'+i,name,color,[[r*.055,0],[r*.035,r*.05],[0,r*.06]],{at:[x+r*.93*cos(a),y+r*.93*sin(a),z+r*.10],axis:'z',n:6,wear:0,dirt:0})
  }
}

/** Polished stone slab with veins. Top face is a grid, so the veins live in the vertex colours. */
export function veined(w,id,[hx,hz],y0,y1,color,vein,{cut=.006}={}) {
  const a=new Color(color),v2=new Color(vein),n=w.detail(64,20,1),m=Math.max(1,Math.round(n*hz/hx)),out=new Color()
  block(w,id,'lacquer',color,[[y0,hx-cut,hz-cut],[y0+cut,hx,hz],[y0+cut,hx,hz],[y1-cut,hx,hz],[y1-cut,hx,hz],[y1-.0004,hx-cut*.6,hz-cut*.6]],{cut:.003,wear:.02,dirt:.02})
  w.skin(id+'.face','lacquer',color,n,m,(u,v)=>{
    const x=mix(-hx,hx,u)*(1-cut/hx),z=mix(hz,-hz,v)*(1-cut/hz),p=rnd(w.seed,71)*9
    const f=x*7+1.7*sin(z*9+p)+.8*sin(x*17-z*13+p),g=z*11-1.3*sin(x*8+p)+.6*sin(z*23+x*9)
    const k=max(0,1-7*abs(sin(f)))*.9+max(0,1-10*abs(sin(g*.8)))*.55+.16*(.5+.5*sin(f*.4+g*.5))
    return [x,y1,z,x/.28,z/.28,1,0,out.copy(a).lerp(v2,min(1,k)).clone()]
  },{wear:.02,dirt:.02})
}

/** Wax candle with a wick. The base sits in the cup at y. */
export function candle(w,id,[x,z],y,h,r,wick=.008) {
  turned(w,id,'paper',0xefe3c4,[[r,y],[r,y+h-.004],[r*.8,y+h],[r*.25,y+h-.0015],[0,y+h-.0015]],{at:[x,0,z],n:w.detail(16,10,6),wear:0,dirt:0,crisp:false})
  if (w.lod!=='far') beam(w,id+'.wick',[x,y+h-.003,z],[x,y+h+wick,z],[.0022,.0022],{name:'cloth',color:0x2a221b,cut:0,rough:0,wear:0,dirt:0})
  else turned(w,id+'.wick','cloth',0x2a221b,[[.0014,y+h-.003],[0,y+h+wick]],{at:[x,0,z],n:3,wear:0,dirt:0})
}
