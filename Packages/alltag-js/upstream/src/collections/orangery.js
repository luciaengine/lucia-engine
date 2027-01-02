import { signs } from '../geometry.js'
import { TAU, path } from '../skin.js'
import { crafted, beam, turned, tone, oak } from '../craft.js'
import { coopered, hoop, seasoned, treeTub } from '../cooperage.js'
import { swell } from './orangery-plans.js'

const {sin,cos}=Math
const emitters = {
  treeTub,
  rainBarrel(w,b,m) {
    const B=m.base,H=m.height,t=m.wall,out=y=>swell(m,y-B),rows=w.detail(12,8,4),count=22
    for (const s of signs) beam(w,'bearer.'+s,[s*.2,B/2,-.38],[s*.2,B/2,.38],[.12,B],{side:[1,0,0],color:tone(w,s+5,oak),key:s+20,cut:.012,rough:.0008})
    const outside=path(rows,k=>[out(B+k*H)-(k===1?.004:0),B+k*H,k>0&&k<1?'round':'']),inside=path(rows,k=>{const y=B+H-k*(H-m.floor);return [out(y)-t,y,k>0&&k<1?'round':'']})
    coopered(w,'stave',count,[[out(B)-t,B+m.floor],[out(B)-t,B],...outside,...inside],{wear:.3,dirt:(x,y)=>.16+.35*Math.exp(-(y-B)/.12)})
    w.skin('bottom','wood',tone(w,92,oak),w.detail(44,26,14),1,(u,v)=>{const q=(out(B+m.floor)-t+.002)*v,a=u*TAU;return [q*sin(a),B+m.floor,q*cos(a),q*sin(a)/.28,q*cos(a)/.28,.45]},{centre:true,seam:true,reverse:true})
    w.skin('underside','wood',tone(w,92,oak),w.detail(44,26,14),1,(u,v)=>{const q=(out(B)-t+.002)*v,a=u*TAU;return [q*sin(a),B+.025,q*cos(a),q*sin(a)/.28,q*cos(a)/.28,.5]},{centre:true,seam:true})
    for (const [i,[y,h]] of [[.03,.040],[.19,.034],[.33,.034],[.596,.034],[.736,.034],[.89,.040]].entries()) hoop(w,'hoop.'+i,count,out,B+y,h,1.3+i*.9)
    // Turned spigot with a cross key.
    const y=B+m.tap,z=out(y)
    turned(w,'spigot','wood',tone(w,31,oak),[[0,z-.03],[.017,z-.03],[.021,z+.004],[.021,z+.034],[.015,z+.042],[.015,z+.082],[0,z+.084]],{at:[0,y,0],axis:'z',n:w.detail(20,12,8)})
    turned(w,'spigot.key','wood',tone(w,32,seasoned),[[0,y-.026],[.009,y-.026],[.011,y+.03],[.007,y+.034],[.007,y+.044],[0,y+.046]],{at:[0,0,z+.060],n:w.detail(14,10,7)})
    beam(w,'spigot.grip',[-.032,y+.052,z+.060],[.032,y+.052,z+.060],[.012,.014],{side:[0,1,0],color:tone(w,33,seasoned),cut:.004,rough:0,key:34})
    const nu=w.detail(48,28,16),level=state=>B+m.floor+Math.max(.004,state.fill*(H-m.floor-.05)),edge=y=>out(y)-t+.002
    w.rig='water'
    w.skin('water','water',0x4d5a4e,nu,1,(u,v)=>{const y=level(w.plan.state),q=edge(y)*v,a=u*TAU;return [q*sin(a),y,q*cos(a),q*sin(a),q*cos(a),1]},{centre:true,reverse:true,wear:0,dirt:0})
    w.rig='fixed'
    let last
    b.bindings.set('water',mesh=>({state})=>{
      mesh.visible=state.fill>0
      if (state.fill===last) return
      last=state.fill
      const g=mesh.geometry,p=g.attributes.position,y=level(state),r=edge(y)
      for (let j=0,k=0;j<2;j++) for (let i=0;i<=nu;i++) {const a=i/nu*TAU;p.setXYZ(k++,r*j*sin(a),y,r*j*cos(a))}
      p.needsUpdate=true
      g.computeBoundingBox();g.computeBoundingSphere()
    })
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
