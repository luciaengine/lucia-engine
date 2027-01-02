import { stitches, quads } from '../still.js'
import { signs } from '../geometry.js'
import { TAU, mix, path, curve } from '../skin.js'
import { crafted, beam, block, turned, tone, oak } from '../craft.js'

const {sin,cos,PI}=Math,bronze=0x7d6238,marble=0xe2ddd0
const fired=[0xb88560,0xa8764f,0xc29169,0xb27a58]

/** Smooth profile through [radius, height] knots. */
const lathe=(w,knots,n)=>curve(knots.map(([r,y])=>[r,y,0]),w.detail(n,Math.round(n*.55),Math.round(n*.3))).map(([r,y])=>[Math.max(0,r),y])
const thrown=(w,k,x=0,z=0)=>({crisp:false,at:[x,0,z],n:w.detail(48,28,16),wear:.1,dirt:(a,y)=>.10+.3*Math.exp(-Math.max(0,y)/.25),
  light:(u,r,y)=>.95+.05*sin(y*(w.lod==='near'?260:9)+k)+.06*sin(u*TAU*2+k+y*5)})

/** Amphora with its toe at 9 cm above the floor. */
function amphora(w,id,x,k) {
  const c=tone(w,k,fired),o=thrown(w,k,x)
  turned(w,id+'.body','clay',c,lathe(w,[[0,.088],[.024,.09],[.030,.125],[.050,.19],[.100,.32],[.146,.48],[.165,.62],[.158,.72],[.110,.80],[.062,.86],[.050,.92],[.048,1.00],[.054,1.045]],46),o)
  turned(w,id+'.lip','clay',c,[[.050,1.035],[.066,1.045],[.068,1.085],[.060,1.10],[.047,1.10],[.042,1.08],[.040,1.00],[.030,.94],[0,.93]],{...o,crisp:true,light:(u,r,y)=>r<.05?.35:1})
  for (const s of signs) w.sweep(id+'.handle.'+s,'clay',c,curve([[x+s*.046,1.02,0],[x+s*.086,1.035,0],[x+s*.118,1.00,0],[x+s*.122,.92,0],[x+s*.118,.84,0],[x+s*.108,.785,0]],w.detail(22,12,6)),[.0115,.019],{n:w.detail(12,8,5),normal:[1,0,0],flute:.2})
}
const emitters={
  amphoraStand(w) {
    amphora(w,'amphora',0,2)
    if (w.lod!=='far') for (const [i,[y,r]] of [[.62,.165],[.631,.165],[.72,.158]].entries()) {
      w.sweep('slip.'+i,'clay',0x783c28,path(48,t=>[r*sin(TAU*t),y,r*cos(TAU*t)]),[.003,.0015],{closed:true,n:6})
    }
    const wood=tone(w,5,oak)
    turned(w,'ring','wood',wood,[[.108,.275],[.150,.275],[.158,.285],[.158,.312],[.150,.322],[.112,.322],[.104,.312],[.104,.285],[.108,.275]],{n:w.detail(40,24,16)})
    turned(w,'ring.low','wood',wood,[[.050,.11],[.085,.11],[.085,.135],[.050,.135],[.050,.11]],{n:w.detail(32,20,12)})
    for (let i=0;i<3;i++) {
      const a=i*TAU/3,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      w.sweep('leg.'+i,'wood',tone(w,i+8,oak),curve([at(.150,.30),at(.170,.20),at(.185,.10),at(.215,.03),at(.226,.007)],w.detail(18,10,5)),t=>mix(.019,.015,t),{n:w.detail(12,8,6)})
      beam(w,'brace.'+i,at(.07,.122),at(.18,.122),[.020,.018],{side:[cos(a),0,-sin(a)],key:i+12,color:wood})
    }
  },
  amphoraRack(w,b,m) {
    for (let i=0;i<4;i++) amphora(w,'amphora.'+i,(i-1.5)*m.pitch,i*3+2)
    for (const x of signs) {
      for (const z of signs) beam(w,'post.'+x+'.'+z,[x*.79,0,z*.22],[x*.79,.47,z*.22],[.07,.07],{side:[1,0,0],color:tone(w,x+z*2+5,oak),key:x+z*2+5,cut:.008})
      beam(w,'end.'+x,[x*.79,m.rail-.02,-.20],[x*.79,m.rail-.02,.20],[.05,.07],{side:[1,0,0],color:tone(w,x+14,oak),key:x+14})
      beam(w,'rail.'+x,[-.83,m.rail-.02,x*.222],[.83,m.rail-.02,x*.222],[.055,.08],{color:tone(w,x+18,oak),key:x+18,cut:.007})
      beam(w,'sole.'+x,[-.76,.055,x*.07],[.76,.055,x*.07],[.055,.08],{color:tone(w,x+22,oak),key:x+22})
      beam(w,'tie.'+x,[x*.79,.055,-.20],[x*.79,.055,.20],[.05,.07],{side:[1,0,0],color:tone(w,x+26,oak),key:x+26})
    }
    for (let i=0;i<3;i++) beam(w,'divider.'+i,[(i-1)*m.pitch,m.rail-.02,-.20],[(i-1)*m.pitch,m.rail-.02,.20],[.032,.05],{side:[1,0,0],color:tone(w,i+30,oak),key:i+30})
  },
  dolium(w,b,m) {
    const c=tone(w,1,fired),o={...thrown(w,3),n:w.detail(64,36,20)}
    turned(w,'body','clay',c,lathe(w,[[0,0],[.12,0],[.185,.004],[.225,.05],[.36,.24],[.50,.50],[.55,.74],[.49,.98],[.35,1.12],[.27,1.165]],44),o)
    turned(w,'rim','clay',c,[[.26,1.15],[.32,1.165],[.335,1.19],[.33,1.225],[.29,1.235],[.24,1.235],[.235,1.16]],{...o,crisp:true})
    turned(w,'lid','clay',0x8f887a,[[.27,1.232],[.31,1.236],[.31,1.266],[.29,1.276],[.05,1.284],[.05,1.284]],{n:w.detail(48,28,20),rough:0})
    turned(w,'lid.top','clay',0x8f887a,[[.055,1.282],[.050,1.300],[.035,1.31],[0,1.31]],{n:w.detail(20,14,8)})
    // Potter's bands pressed into the shoulder.
    for (const [i,y,r] of [[0,.90,.521],[1,.60,.529]]) turned(w,'band.'+i,'clay',c,[[r-.008,y-.022],[r+.006,y-.014],[r+.008,y],[r+.006,y+.014],[r-.012,y+.022]],{...o,crisp:false,light:u=>.93+.08*sin(u*TAU*46)})
  },
  lampStand(w,b,m) {
    const o={wear:.35,dirt:.12}
    for (let i=0;i<3;i++) {
      const a=i*TAU/3+PI/2,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      w.sweep('foot.'+i,'brass',bronze,curve([at(.018,.165),at(.07,.175),at(.125,.13),at(.155,.06),at(.180,.018),at(.215,.007)],w.detail(26,14,7)),t=>[mix(.017,.012,t),mix(.014,.013+.006*Math.max(0,t-.8)*5,t)],{n:w.detail(12,8,5),...o})
      w.sweep('leaf.'+i,'brass',bronze,curve([at(.06,.172),at(.085,.205),at(.115,.20)].map(p=>p),w.detail(10,6,3)),t=>mix(.012,.003,t),{n:w.detail(8,6,4),...o})
    }
    turned(w,'knot','brass',bronze,[[0,.135],[.030,.14],[.042,.16],[.040,.18],[.026,.20],[.020,.21]],{...o,n:w.detail(24,16,10)})
    w.skin('shaft','brass',bronze,w.detail(48,24,10),w.detail(8,4,2),(u,v)=>{
      const a=u*TAU,k=w.lod==='far'?0:.5-.5*cos(10*a),r=mix(.0165,.0115,v)*(1-.14*k)
      return [r*sin(a),mix(.205,1.12,v),r*cos(a),u,v*4,1-.2*k]
    },{seam:true,...o})
    turned(w,'capital','brass',bronze,[[.012,1.115],[.022,1.125],[.022,1.135],[.014,1.145],[.020,1.165],[.040,1.20],[.044,1.215],[.024,1.225],[.030,1.238],[m.dish-.01,1.245],[m.dish,1.258],[m.dish,1.266],[m.dish-.008,1.266],[m.dish-.014,1.257],[0,1.256]],{...o,n:w.detail(36,24,16)})
    // Oil lamp: flat round body, nozzle towards +X, ring handle behind.
    const clay=0xa9694a
    turned(w,'lamp','clay',clay,lathe(w,[[0,1.257],[.030,1.257],[.044,1.27],[.046,1.283],[.036,1.297],[.024,1.299],[.018,1.295],[.006,1.293],[0,1.290]],20),{at:[-.012,0,0],crisp:false,n:w.detail(28,18,10)})
    w.sweep('nozzle','clay',clay,[[.022,1.279,0],[.055,1.281,0],[.082,1.287,0],[.106,1.296,0]],t=>[mix(.016,.010,t),mix(.020,.013,t)],{n:w.detail(14,10,6)})
    w.sweep('wick','cloth',0x2b2420,[[.098,1.296,0],[.108,1.308,0],[.112,1.316,0]],.0035,{n:6})
    w.sweep('ring','clay',clay,path(w.detail(18,10,6),t=>[-.068+.017*cos(t*TAU),1.292+.018*sin(t*TAU),0]),.005,{closed:true,n:w.detail(8,6,4),normal:[0,0,1]})
  },
  curvedStool(w,b,m) {
    const o={n:w.detail(12,8,5),wear:.35,dirt:.1}
    for (const z of signs) {
      for (const s of signs) w.sweep('leg.'+z+'.'+s,'brass',bronze,curve([[s*.255,.46,0],[s*.235,.36,0],[s*.10,.27,0],[-s*.08,.19,0],[-s*.20,.10,0],[-s*.235,.016,0],[-s*.262,.005,0]].map(([x,y])=>[x,y,z*(.19+s*.010)]),w.detail(30,16,8)),t=>[mix(.013,.011,t),mix(.011,.010,t)],{...o,normal:[0,0,1]})
      turned(w,'pivot.'+z,'brass',bronze,[[0,-.026],[.013,-.024],[.016,-.018],[.016,.018],[.013,.024],[0,.026]],{at:[0,.23,z*.19],axis:'z',n:w.detail(20,12,8)})
    }
    for (const s of signs) {
      turned(w,'rail.'+s,'brass',bronze,[[0,-.222],[.014,-.220],[.017,-.210],[.012,-.200],[.012,.200],[.017,.210],[.014,.220],[0,.222]],{at:[s*.262,.467,0],axis:'z',n:w.detail(16,10,8)})
      b.rod('stretcher.'+s,'brass',[s*.205,.10,-.19],[s*.205,.10,.19],.006,{color:bronze})
    }
    // Leather seat, wrapped over the rails and sagging a little.
    const k=w.detail(24,14,8),hide=0x74452b,at=(u,v,d)=>[mix(-.262,.262,u),.480-.030*sin(u*PI)-d-(Math.abs(u-.5)>.46?.004:0),mix(-.175,.175,v),u*1.9,v*1.2,.92+.06*sin(u*PI)]
    w.skin('seat','cloth',hide,k,2,(u,v)=>at(u,1-v,0),{wear:.35})
    for (const s of signs) {
      const row=u=>at(u,s>0?1:0,0).slice(0,3)
      w.skin('hem.'+s,'cloth',0x56321f,k,1,(u,v)=>at(u,s>0?1:0,.005*v),{reverse:s>0})
      if (b.near) quads(w,'thread.'+s,'cloth',0xd1a977,stitches(path(k,u=>{
        const [x,y,z]=row(u)
        return [x,y+.0004,z-s*.007]
      }),[0,1,0]))
    }
    w.skin('seat.under','cloth',hide,k,2,(u,v)=>at(u,v,.005),{})
    for (const s of signs) w.skin('seat.wrap.'+s,'cloth',hide,w.detail(10,6,4),1,(u,v)=>{const a=mix(.5*PI,-.7*PI,u);return [s*(.262+.0165*cos(a)),.467+.0165*sin(a)-.001,mix(-.175,.175,v),u,v,1]},{reverse:s>0})
  },
  marbleBench(w,b,m) {
    const o={wear:.12,dirt:(x,y)=>.10+.5*Math.exp(-Math.max(0,y)/.08)},H=m.seat
    block(w,'slab','clay',marble,[[H-m.slab,.80,.205],[H-m.slab+.018,.815,.215],[H-.040,.845,.245],[H-.008,.85,.25],[H,.843,.243]],{cut:.006,...o})
    for (const x of signs) {
      const at=x*m.supportX
      block(w,'plinth.'+x,'clay',marble,[[0,.085,.21,at],[.045,.085,.21,at],[.060,.072,.195,at]],{cut:.005,...o})
      w.skin('support.'+x,'clay',marble,w.detail(56,28,12),w.detail(18,10,5),(u,v)=>{
        // Scrolled lion-foot silhouette: narrow waist, broad foot and head.
        const a=u*TAU,k=.145+.055*(2*v-1)**2+.012*cos(v*TAU*2),X=.052+.012*(2*v-1)**2,sx=sin(a),cz=cos(a),q=v=>Math.sign(v)*Math.abs(v)**.55
        const f=w.lod==='far'?0:.004*cos(cz*22)
        return [at+(X+f)*q(sx),mix(.055,H-m.slab+.002,v),k*q(cz),u*3,v*1.3,.96+f*9]
      },{seam:true,...o})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
