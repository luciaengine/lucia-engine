import { X, Y, Z } from './math.js'
import { circle, signs } from './geometry.js'
import { Color } from 'three'
import { smooth, TAU, mix, rnd, path } from './skin.js'
import { beam, stone, turned, tone, wobble, oak } from './craft.js'

// A bucket can stand by the water or hang from a well hook.
export function wellBucket(b,m) {
  const rb=m.radius, rt=m.topRadius, h=m.lip, [,py]=m.pivot, R=m.bailRadius, wall=.016
  const at=y=>rb+(rt-rb)*y/h
  const oak={color:0x8f6a40,
    wear:(x,y,z)=>Math.min(1,.2+.5*smooth(h-.03,h,y)+.3*(1-smooth(0,.02,y))),
    // The inside stays dark from standing water, the chime from wet ground.
    dirt:(x,y,z)=>Math.hypot(x,z)<at(y)-wall*.6&&y>m.base-.002?.6:Math.min(1,.15+.5*(1-smooth(0,.06,y)))}
  b.lathe('staves','wood',[[0,m.base-.012],[rb-wall,m.base-.012],[rb-wall,0],[rb,0],[rt,h],[rt-wall,h],
    [at(m.base)-wall,m.base],[0,m.base]],{...oak,axis:Y,n:b.detail(48,32,16)})
  if (!b.far) for (let i=0;i<m.staves;i++) {
    const a=(i+.5)*TAU/m.staves, c=Math.cos(a), s=Math.sin(a)
    b.rod('stave.joint.'+i,'wood',[at(.004)*c,.004,at(.004)*s],[at(h-.002)*c,h-.002,at(h-.002)*s],.0011,{n:3,color:0x4d3824,dirt:.5})
  }
  const iron={color:0x55524a,wear:.45,dirt:.3}
  for (const y of [.06,.235]) {
    b.lathe('hoop.'+y,'steel',[[at(y-.011)+.0002,y-.011],[at(y-.011)+.0028,y-.011],[at(y+.011)+.0028,y+.011],
      [at(y+.011)+.0002,y+.011]],{...iron,axis:Y,n:b.detail(48,32,16)})
    if(!b.far)for(const k of signs){
      const d=-at(y)-.0026,r=.0035
      b.rod('hoop.rivet.'+y+'.'+k,'steel',[k*.012,y,d+r*.3],[k*.012,y,d-r*.55],r,{n:b.detail(8,6,6),end:r*.6,color:iron.color,wear:.4})
    }
  }
  for (const s of signs) {
    // Two staves run on above the rim as ears for the bail.
    b.plate('ear.'+s,'wood',[[-.025,h-.012],[.025,h-.012],[.025,py+.008],[.016,py+.02],[0,py+.024],[-.016,py+.02],[-.025,py+.008]],
      wall,{holes:[circle(.0065,b.detail(12,8,6),0,py)],rot:[0,-Math.PI/2,0],at:[s*(rt-wall*.5),0,0],color:0x8f6a40,wear:.5,dirt:.2})
    if (!b.far) b.ring('ear.eye.'+s,'steel',[s*(rt+.0006),py,0],.0085,.0018,{...iron,axis:X,n:b.detail(16,10,8),sides:4})
  }

  b.rig='bail'
  const arc=Array.from({length:21},(_,i)=>[R*Math.cos(i*Math.PI/20),py+R*Math.sin(i*Math.PI/20),0])
  b.tube('bail.wire','steel',arc,.004,{steps:b.detail(40,20,10),sides:b.detail(8,6,5),color:0x55524a,
    wear:(x,y)=>Math.min(1,.2+.6*smooth(py+R*.8,py+R,y)),dirt:.2})
  for (const s of signs) {
    b.rod('bail.hook.'+s,'steel',[s*R,py,0],[s*(rt-.022),py,0],.004,{...iron,n:b.detail(8,6,5)})
    b.ball('bail.peen.'+s,'steel',[s*(rt-.022),py,0],.006,{...iron,n:b.detail(10,8,6)})
  }
  b.ring('bail.eye','steel',[0,py+R+.009,0],.007,.003,{...iron,axis:Z,n:b.detail(16,12,8),sides:b.detail(6,5,4)})
  b.ring('bail.swivel','steel',[0,py+R+.021,0],.012,.003,{...iron,axis:X,n:b.detail(20,12,8),sides:b.detail(6,5,4)})
}

const {sin,cos,PI}=Math,forged=0x3d3a36,peat=0x3b2d21
export const seasoned=[0x86694a,0x755a3e,0x927654,0x6b543c]

/**
 * Staves round a profile of [radius, y] that runs up the outside, over the rim
 * and down the inside. Joints are grooves, every stave has its own tone.
 */
export function coopered(w,id,count,profile,o={}) {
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
export function hoop(w,id,count,radius,y,h,lap) {
  const a=radius(y)-.001,b=radius(y+h)-.001,n=w.lod==='far'?count:count*3
  turned(w,id,'steel',forged,[[a,y],[a+.0045,y],[b+.0045,y+h],[b,y+h]],{n,wear:.5,dirt:.3,light:u=>.88+.12*wobble(w.seed,h*900+y*70,u,3)})
  if (w.lod!=='near') return
  const overlap=path(6,t=>lap+.14*(t-.5))
  w.skin(id+'.lap','steel',forged,6,1,(u,v,i)=>{
    const t=overlap[i],r=radius(y+h*v)+.005
    return [r*sin(t),y+h*v,r*cos(t),u,v,1.15]
  },{wear:.5})
  for (const s of signs) {const t=lap+s*.045,r=radius(y+h/2)+.0035;stone(w,id+'.rivet.'+s,[r*sin(t),y+h/2,r*cos(t)],[.005,.005,.005],{name:'steel',color:forged,rough:0,edge:1,n:8})}
}

export function treeTub(w,b,m) {
  const H=m.height,r=y=>mix(m.foot,m.top,y/H),t=m.wall,count=20
  coopered(w,'stave',count,[[r(.03)-t,.03],[r(0)-t,0],[r(0),0],[r(H*.5),H*.5],[r(H)-.003,H-.004],[r(H)-.006,H],[r(H)-t+.004,H],[r(H)-t,H-.005],[r(m.soil)-t,m.soil-.03]],{wear:.35,dirt:(x,y)=>.14+.5*Math.exp(-y/.07)})
  w.skin('bottom','wood',tone(w,91,oak),w.detail(40,24,12),1,(u,v)=>{const q=(r(.03)-t+.002)*v,a=u*TAU;return [q*sin(a),.03,q*cos(a),q*sin(a)/.28,q*cos(a)/.28,.6]},{centre:true,seam:true})
  for (const [i,[y,h]] of [[.075,.034],[.40,.034],[.555,.038]].entries()) hoop(w,'hoop.'+i,count,r,y,h,2.2+i*.7)
  // Earth, a little higher round the root collar.
  const nu=w.detail(40,24,12),nv=w.detail(7,4,2),top=r(m.soil)-t+.003
  const soil=(x,z,v)=>m.soil+(.022*(1-v)-.012*v*v)+.006*sin(x*41+1)*cos(z*37)+(w.lod==='near'?.004*sin(x*117)*sin(z*131+2):0)
  w.skin('soil','earth',peat,nu,nv,(u,v)=>{
    const q=top*v,a=u*TAU,x=q*sin(a),z=q*cos(a)
    return [x,soil(x,z,v),z,x/.28,z/.28,.82+.2*sin(x*53+z*61)**2]
  },{centre:true,seam:true,reverse:true,wear:0,dirt:0})
  if (!b.far) for (let i=0;i<w.detail(26,9,0);i++) {
    const a=rnd(w.seed,i+200)*TAU,q=top*.92*Math.sqrt(rnd(w.seed,i+240)),s=.006+.011*rnd(w.seed,i+280)
    const x=q*sin(a),z=q*cos(a),y=soil(x,z,q/top)
    stone(w,'clod.'+i,[x,y,z],[s,s*.7,s*.85],{name:'earth',color:i%5?peat:0x7d776b,key:i,n:6})
  }
  // Rings hang in staples that are clenched through a strap under the middle hoop.
  for (const s of signs) {
    const R=r(m.ringY),x=s*(R+.013),n=w.detail(28,18,10)
    beam(w,'strap.'+s,[s*(R+.0035),.40,0],[s*(r(.56)+.0035),.56,0],[.045,.006],{side:[0,0,1],color:forged,name:'steel',cut:.001,rough:0,key:60})
    w.sweep('staple.'+s,'steel',forged,path(w.detail(10,6,4),k=>[s*(R+.004+.021*sin(PI*k)),m.ringY+.012,.017*cos(PI*k)]),.0055,{n:w.detail(8,6,4)})
    w.sweep('ring.'+s,'steel',forged,path(n,k=>[x+s*.008+s*.012*(1-cos(k*TAU))*.5,m.ringY+.012-m.ring+m.ring*cos(k*TAU),m.ring*sin(k*TAU)]),.0065,{n:w.detail(9,6,4),closed:true,wear:.6})
  }
}
