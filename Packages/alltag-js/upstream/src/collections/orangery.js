import { Color } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, rnd, path } from '../skin.js'
import { crafted, beam, stone, turned, tone, wobble, oak } from '../craft.js'
import { swell } from './orangery-plans.js'

const {sin,cos,abs,PI}=Math,forged=0x3d3a36,seasoned=[0x86694a,0x755a3e,0x927654,0x6b543c],peat=0x3b2d21

/**
 * Staves round a profile of [radius, y] that runs up the outside, over the rim
 * and down the inside. Joints are grooves, every stave has its own tone.
 */
function coopered(w,id,count,profile,o={}) {
  const tones=path(count-1,(_,i)=>new Color(tone(w,i*7+3,seasoned))),cuts=[0,.045,.5,.955],n=w.lod==='far'?1:w.lod==='mid'?3:4
  const at=n===1?[0]:n===3?[0,.06,.94]:cuts,rows=profile.flatMap((p,i)=>i&&i<profile.length-1&&p[2]!=='round'?[p,p]:[p]),run=[0]
  for (let i=1;i<rows.length;i++) run.push(run[i-1]+Math.hypot(rows[i][0]-rows[i-1][0],rows[i][1]-rows[i-1][1]))
  const [low,high]=[Math.min(...profile.map(p=>p[1])),Math.max(...profile.map(p=>p[1]))]
  w.skin(id,'wood',tones[0],count*n,rows.length-1,(_,v,i,j)=>{
    const k=Math.floor(i/n),f=at[i%n],s=k%count,[r,y]=rows[j],joint=n>1&&i%n===0,q=r-(joint?.0035:0)+(joint||n===1?0:.0012*wobble(w.seed,s,y,2)),a=(k+f)/count*TAU
    // Rain bleaches the upper ends, the foot stays damp and dark.
    const t=(y-low)/(high-low),light=(joint?.5:1)*mix(.74,1.06,Math.min(1,t*3))*(.95+.07*rnd(w.seed,s+40))
    return [q*sin(a),y,q*cos(a),rnd(w.seed,s)*3+run[j]/.28,(s*.37+f*.3)*r*8,light,0,tones[s]]
  },{seam:true,...o})
}
/** Flat iron hoop round a radius that may grow with the height, closed by a lap and two rivets. */
function hoop(w,id,count,radius,y,h,lap) {
  const a=radius(y)-.001,b=radius(y+h)-.001,n=w.lod==='far'?count:count*3
  turned(w,id,'steel',forged,[[a,y],[a+.0045,y],[b+.0045,y+h],[b,y+h]],{n,wear:.5,dirt:.3,light:u=>.88+.12*wobble(w.seed,h*900+y*70,u,3)})
  if (w.lod!=='near') return
  for (const s of signs) {const t=lap+s*.045,r=radius(y+h/2)+.0035;stone(w,id+'.rivet.'+s,[r*sin(t),y+h/2,r*cos(t)],[.005,.005,.005],{name:'steel',color:forged,rough:0,edge:1,n:8})}
}

const emitters = {
  treeTub(w,b,m) {
    const H=m.height,r=y=>mix(m.foot,m.top,y/H),t=m.wall,count=20
    coopered(w,'stave',count,[[r(.03)-t,.03],[r(0)-t,0],[r(0),0],[r(H*.5),H*.5],[r(H)-.003,H-.004],[r(H)-.006,H],[r(H)-t+.004,H],[r(H)-t,H-.005],[r(m.soil)-t,m.soil-.03]],{wear:.35,dirt:(x,y)=>.14+.5*Math.exp(-y/.07)})
    w.skin('bottom','wood',tone(w,91,oak),w.detail(40,24,12),1,(u,v)=>{const q=(r(.03)-t+.002)*v,a=u*TAU;return [q*sin(a),.03,q*cos(a),q*sin(a)/.28,q*cos(a)/.28,.6]},{centre:true,seam:true})
    for (const [i,[y,h]] of [[.075,.034],[.40,.034],[.555,.038]].entries()) hoop(w,'hoop.'+i,count,r,y,h,2.2+i*.7)
    // Earth, a little higher round the root collar.
    const nu=w.detail(40,24,12),nv=w.detail(7,4,2),top=r(m.soil)-t+.003
    w.skin('soil','earth',peat,nu,nv,(u,v)=>{
      const q=top*v,a=u*TAU,x=q*sin(a),z=q*cos(a)
      return [x,m.soil+(.022*(1-v)-.012*v*v)+.006*sin(x*41+1)*cos(z*37)+(w.lod==='near'?.004*sin(x*117)*sin(z*131+2):0),z,x/.28,z/.28,.82+.2*sin(x*53+z*61)**2]
    },{centre:true,seam:true,reverse:true,wear:0,dirt:0})
    if (!b.far) for (let i=0;i<w.detail(26,9,0);i++) {
      const a=rnd(w.seed,i+200)*TAU,q=top*.92*Math.sqrt(rnd(w.seed,i+240)),s=.006+.011*rnd(w.seed,i+280)
      stone(w,'clod.'+i,[q*sin(a),m.soil+.012*(1-q/top),q*cos(a)],[s,s*.7,s*.85],{name:'earth',color:i%5?peat:0x7d776b,key:i,n:6})
    }
    // Rings hang in staples that are clenched through a strap under the middle hoop.
    for (const s of signs) {
      const R=r(m.ringY),x=s*(R+.013),n=w.detail(28,18,10)
      beam(w,'strap.'+s,[s*(R+.0035),.40,0],[s*(r(.56)+.0035),.56,0],[.045,.006],{side:[0,0,1],color:forged,name:'steel',cut:.001,rough:0,key:60})
      w.sweep('staple.'+s,'steel',forged,path(w.detail(10,6,4),k=>[s*(R+.004+.021*sin(PI*k)),m.ringY+.012,.017*cos(PI*k)]),.0055,{n:w.detail(8,6,4)})
      w.sweep('ring.'+s,'steel',forged,path(n,k=>[x+s*.008+s*.012*(1-cos(k*TAU))*.5,m.ringY+.012-m.ring+m.ring*cos(k*TAU),m.ring*sin(k*TAU)]),.0065,{n:w.detail(9,6,4),closed:true,wear:.6})
    }
  },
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
    b.bindings.set('water',mesh=>({state})=>{
      mesh.visible=state.fill>0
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
