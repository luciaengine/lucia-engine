import { Color, Matrix4 } from 'three'
import { add, sub, mul, cross, dot, unit } from '../math.js'
import { TAU, mix, rnd, path } from '../skin.js'
import { tone, turned, oak, iron } from '../craft.js'

// Wheels, planks and straps of the carting collection.
// The grained finish without a weave stands for greased leather.
export const hide='rubber'
export const leather=[0x3d2a1c,0x4a3221,0x352418],worn=0x5b5046
const G=.28,tyre=new Color(worn),{sin,cos,hypot,PI}=Math

/** Sawn plank or squared bar with crisp arrises, eight triangles and its two ends. */
export function plank(w,id,a,b,[wide,thick],{side=[0,0,1],taper=1,name='wood',color=0x8d6c47,ends=true,...o}={}) {
  const d=sub(b,a),L=hypot(...d),t=unit(d),u=unit(sub(side,mul(t,dot(side,t)))),v=cross(t,u),off=rnd(w.seed,w.parts.length)
  const sign=[[1,1],[-1,1],[-1,-1],[1,-1]],shade=[1,.95,.88,.95]
  const at=(k,s)=>{const f=mix(1,taper,s)/2;return add(add(a,mul(d,s)),add(mul(u,sign[k][0]*wide*f),mul(v,sign[k][1]*thick*f)))}
  // The winding follows u × v = t.
  w.skin(id,name,color,7,1,(_,s,i)=>{
    const k=(i>>1)+(i&1)
    return [...at(k%4,s),off+s*L/G,off*3+(k*(wide+thick)/2)/G,shade[i>>1]]
  },o)
  if (ends) for (const s of [0,1]) w.skin(id+(s?'.end':'.start'),name,color,4,1,(_,r,i)=>{
    const m=add(a,mul(d,s)),p=at(i%4,s)
    return [...m.map((c,k)=>mix(c,p[k],r)),r*sign[i%4][0]*wide/2/G,r*sign[i%4][1]*thick/2/G,.80]
  },{centre:true,seam:true,reverse:s===1,...o})
}

const turn=new Matrix4().makeRotationY(PI/2)
/**
 * Spoked wheel whose axle runs along Z, dished like cart wheels: the felloes
 * stand further out than the spoke ends in the nave. out is the outer side. tip
 * lengthens the plain far nave by the axle arm it swallows.
 */
export function cartWheel(w,id,at,R,{out=1,width=.055,spokes=12,nave=.11,key=1,dish=.03,tip=0}={}) {
  const own=w.frame,ground=w.floor
  w.floor=-Infinity
  w.frame=turn.clone().setPosition(...at)
  // Local X is the axle and points to world -Z.
  const s=-out,c=tone(w,key,oak),far=w.lod==='far',near=w.lod==='near',h=width/2,x=s*dish/2,f=.10*Math.sqrt(R/.5),n=w.detail(36,20,12)
  const ring=[[R-f,x-h],[R-.0125,x-h],[R-.012,x-h],[R,x-h*.94],[R,x+h*.94],[R-.012,x+h],[R-.0125,x+h],[R-f,x+h],[R-f,x-h]]
  const rim=near?ring:[[R-f,x-h],[R,x-h],[R,x+h],[R-f,x+h],...far?[]:[[R-f,x-h]]]
  const joints=Math.round(spokes/2),grain=new Color(c)
  turned(w,id+'.felloe','wood',0xffffff,rim,{axis:'x',crisp:true,n,wear:.35,
    own:(u,r)=>r>R-.0122?tyre:grain,light:u=>near&&Math.abs((u*joints+.25)%1-.5)>.47?.6:.94+.08*rnd(w.seed,key*7+Math.floor(u*joints+.25))})
  const q=nave+(far?tip:0),hub=tone(w,key+3,oak),hoop=new Color(iron),wood=new Color(hub)
  const profile=near?[[0,-q],[.040,-q],[.050,-q*.86],[.056,-q*.62],[.066,-q*.3],[.066,q*.3],[.056,q*.62],[.050,q*.86],[.040,q],[0,q]]:[[0,-q],[.052,-q],[.052,q],[0,q]]
  turned(w,id+'.nave','wood',0xffffff,far?profile.slice(1):profile,{axis:'x',crisp:!near,n:w.detail(14,8,5),own:(u,r,y)=>near&&Math.abs(y)>q*.6&&Math.abs(y)<q*.9?hoop:wood})
  const thin=Math.min(1,.55+R*.9)
  const count=far?Math.ceil(spokes/2):spokes
  for (let i=0;i<count;i++) {
    const a=(i+.5)*TAU/count*(far?.5:1),d=[0,cos(a),sin(a)],o={side:[1,0,0],color:tone(w,key+i+7,oak),ends:false}
    if (far) plank(w,id+'.spoke.'+i,add([x,0,0],mul(d,-(R-f))),add([x,0,0],mul(d,R-f)),[.030*thin,.045*thin],o)
    else plank(w,id+'.spoke.'+i,mul(d,.055),add([x,0,0],mul(d,R-f+.008)),[.036*thin,.050*thin],{...o,taper:.74})
  }
  w.frame=own
  w.floor=ground
}
/** Axle arm with its linchpin on one side. */
export function linch(w,id,[x,y,z],out,nave=.11) {
  if (w.lod==='far') return
  turned(w,id+'.arm','steel',iron,[[.028,-.03],[.028,.028],[0,.028]].map(([r,d])=>[r,d*out]).sort((a,b)=>a[1]-b[1]),{at:[x,y,z+out*nave],axis:'z',n:w.detail(10,6,4)})
  if (w.lod==='near') plank(w,id+'.pin',[x,y+.055,z+out*(nave+.014)],[x,y-.055,z+out*(nave+.014)],[.012,.012],{side:[1,0,0],name:'steel',color:iron})
}
/** Flat strap along a path. normal points out of the broad face at the start. */
export function strap(w,id,points,wide,thick,{normal=[0,1,0],color=leather[0],closed=false,...o}={}) {
  w.sweep(id,hide,color,points,[thick/2,wide/2],{normal,closed,n:w.detail(8,4,3),wear:.25,dirt:.05,...o})
}
/** Small iron or brass ring around an axis given by two unit vectors. */
export function ring(w,id,at,r,wire,[a,b],{color=iron,name='steel',keep=false}={}) {
  if (w.lod==='far'&&!keep) return
  w.sweep(id,name,color,path(w.detail(12,6,4),t=>add(at,add(mul(a,r*cos(t*TAU)),mul(b,r*sin(t*TAU))))),wire,{n:w.detail(5,3,3),closed:true})
}
