import { Color } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, smooth, rnd, noise } from '../skin.js'
import { tone, sheet } from '../craft.js'
import { quads, stitches, ring, arc, crispCuts, dressed, spun, pad, band, rod, wire, placed } from '../still.js'

const {sin,cos,abs,PI,exp}=Math,brass=0xb8934e
const hide=[0x6b3f22,0x774a27,0x4f3220,0x86592f,0x43281d],dark=0x3b2517
const plaids=[[0x3c4c3c,0x2a3048,0x9c4238],[0x6e5a42,0x3a3028,0xb58a50],[0x384a66,0x23293a,0xb9b29c]]
const leather={wear:(x,y,z)=>.16,dirt:.12}

/** Buckled strap end: tongue, frame, pin and keeper in the plane of right and up. */
function buckle(w,id,at,right,up,s=.022) {
  const n=[right[1]*up[2]-right[2]*up[1],right[2]*up[0]-right[0]*up[2],right[0]*up[1]-right[1]*up[0]]
  const p=(x,y,z)=>at.map((v,i)=>v+right[i]*x+up[i]*y+n[i]*z),h=s*.62
  w.sweep(id+'.frame','brass',brass,[[-h,-s*.5,.003],[h,-s*.5,.003],[h,s*.5,.003],[-h,s*.5,.003],[-h,-s*.5,.003]].flatMap((a,i,l)=>
    i<l.length-1?[a,a.map((v,k)=>mix(v,l[i+1][k],.5))]:[a]).map(a=>p(...a)),.0014,{closed:true,normal:n,n:w.detail(6,4,3)})
  w.sweep(id+'.pin','brass',brass,[p(-h*.9,0,.004),p(h*1.1,0,.005)],.0011,{n:w.detail(6,4,3)})
}

const emitters={
  steamerRug(w,b,m) {
    const R=m.radius,[ground,line,accent]=plaids[Math.floor(rnd(w.seed,1)*3)].map(c=>new Color(c)),Q=.292
    const inner=w.detail(100,52,26),outer=w.detail(64,40,20),turns=4.2,r0=.012,r1=R-.004
    const at=t=>{const a=-PI/2+TAU*turns*(t-1),r=mix(r0,r1,t);return [r*cos(a),R+r*sin(a)]},cut=1-1.05/turns
    const core=path(inner,t=>at(cut*t)),roll=path(outer,t=>at(mix(cut,1,t)))
    // The free end lies flat on the ground beside the roll.
    const tail=roll.at(-1),full=[...roll,...path(3,t=>[tail[0]+(.004+.022*t),.0050+.0005*sin(9*t)]).slice(1)]
    const stripe=(v,p)=>{const a=((v/p)%1+1)%1;return a<.13?1:a>.30&&a<.36?2:a>.42&&a<.48?2:a>.62&&a<.66?3:0}
    const pick=k=>k===1?line:k===2?ground.clone().lerp(line,.6):k===3?accent:ground
    const far=ground.clone().lerp(line,.32)
    const bend=([x,y,z],s,q)=>[z+.0016*sin(9*s+5*q),y,-x],wool={wear:.05,dirt:.1,light:(s,q,e)=>e===0?.70+.2*sin(s*90)**2:.96+.05*sin(s*400)}
    band(w,'rug.core','cloth',far.getHex(),core,.0078,[-Q,Q],{...wool,warp:bend,own:()=>far})
    // Tartan sett with hard stripe edges along the roll.
    const sett=[0,.13,.30,.36,.42,.48,.62,.66],edges=[0]
    for (let z=-Q-.02;z<Q;z+=.088) for (const e of sett) if (z+e*.088>-Q+.001&&z+e*.088<Q-.001) edges.push((z+e*.088+Q)/(2*Q))
    edges.push(1)
    const cuts=w.lod==='far'?undefined:crispCuts(edges)
    band(w,'rug','cloth',ground.getHex(),full,.0078,[-Q,Q],{cuts,warp:bend,...wool,
      own:w.lod==='far'?()=>far:(s,z,e,i,j)=>pick(stripe(s,.088)).clone().lerp(pick(j===undefined?0:stripe(z+(j%2?-1:1)*.0004+Q+.02,.088)),.5)})
    // Twisted wool fringe along both cut ends of the cloth.
    if (w.lod==='near') for (let i=0;i<64;i++) {
      const x=mix(-Q+.004,Q-.004,i/63),z=-full.at(-1)[0],j=rnd(w.seed,i+30)
      w.sweep('fringe.'+i,'cloth',(i%7<2?line:ground).getHex(),[[x,.0045,z],[x+.004*(j-.5),.0035,z-.013],[x+.010*(j-.5),.0014,z-.022]],t=>.0011*(1-.4*t),{n:4,wear:0,dirt:.1})
    }
    const strap=tone(w,4,hide),r=R+.0018,cy=R
    for (const [i,x] of m.straps.entries()) {
      const wrap=path(w.detail(48,26,16),t=>{const a=t*TAU+.9;return [r*cos(a),Math.max(.0014,cy+r*sin(a))]})
      band(w,'strap.'+i,'paint',strap,[...wrap].reverse(),.0028,[x-.011,x+.011],{ends:false,warp:([p,y,z])=>[z,y,-p],...leather})
      const a=.55,n=[0,sin(a),cos(a)]
      buckle(w,'buckle.'+i,[x,cy+(r+.0012)*sin(a),(r+.0012)*cos(a)],[0,cos(a),-sin(a)],[1,0,0],.030)
      if (b.near) band(w,'strap.end.'+i,'paint',strap,path(8,t=>{const q=a-.15-t*.62,k=r+.0032+.0045*t*t;return [k*cos(q),cy+k*sin(q)]}).reverse(),.0024,[x-.0095,x+.0095],{warp:([p,y,z])=>[z,y,p],...leather})
      w.sweep('keeper.'+i,'paint',dark,[-.013,-.013,.013,.013,-.013].map((dx,k)=>[x+dx,cy+(r+(k===1||k===2?.0052:.0004))*sin(.25),(r+(k===1||k===2?.0052:.0004))*cos(.25)]),[.0042,.0010],{normal:[0,cos(.25),-sin(.25)],n:4,...leather})
    }
    // Leather bridge and handle above the roll.
    const [p,q]=m.straps,y=cy+r+.0022
    if (b.near) for (const s of signs) quads(w,'bridge.thread.'+s,'cloth',0xd1ad7c,
      stitches([[p,y+.0017,s*.007],[q,y+.0017,s*.007]],[0,1,0]))
    w.sweep('bridge','paint',strap,path(w.detail(8,4,2),t=>[mix(p-.012,q+.012,t),y,0]),[.011,.0017],{normal:[0,0,1],n:w.detail(8,6,4),...leather})
    wire(w,'handle','paint',strap,[[-.074,y+.002,0],[-.060,y+.022,0],[-.030,m.grip,0],[.030,m.grip,0],[.060,y+.022,0],[.074,y+.002,0]],t=>[mix(.0092,.0070,(2*abs(t-.5))**3),mix(.0075,.0030,(2*abs(t-.5))**3)],{normal:[0,0,1],steps:w.detail(26,14,8),n:w.detail(12,8,5),...leather})
    for (const s of signs) b.box('handle.plate.'+s,'brass',[s*.076,y+.003,0],[.020,.005,.018],{color:brass,radius:.0015})
  },
  clothBundle(w,b,m) {
    const K=m.knot,seed=w.seed,[ground,line]=[[0x9c4238,0xe0d4ba],[0x3f5876,0xdcd4c0],[0x67503a,0xc9ae7c]][Math.floor(rnd(seed,1)*3)].map(c=>new Color(c))
    const n=w.detail(144,56,22),v0=w.detail(52,22,10)
    // Checks follow the flat square of cloth that is gathered into the knot.
    const check=(x,z)=>{
      const f=v=>((v/.075)%1+1)%1<.42?1:0,k=f(x)+f(z)
      return w.lod==='far'?ground.clone().lerp(line,.4):ground.clone().lerp(line,k*.42)
    }
    const at=(u,t)=>{
      const a=u*TAU,g=smooth(.42,1,t),q=1+.055*sin(2*a+1.1)+.035*sin(3*a+seed)
      const prof=t<.12?mix(0,.150,(t/.12)**.7):t<.42?.150+.030*sin((t-.12)/.30*PI/2):mix(.180,.017,smooth(.42,1,t)**.85)
      const y=t<.12?0:t<.42?.118*((t-.12)/.30)**1.5:.118+(K-.018-.118)*((t-.42)/.58)**.80
      const pleats=(.020*sin(11*a+1.7*sin(2*a+seed))+.011*sin(23*a+seed+2.2*sin(3*a)))*g*(1-g*.55)
      const sag=.012*noise(u,t,9,6,seed)*sin(PI*t)
      const r=Math.max(.004,prof*q+pleats*prof/.09+sag)
      return [r*1.06*sin(a),y+(t>.12&&t<.5?.010*sin(4*a+seed)*sin(PI*(t-.12)/.38):0),r*cos(a)*.98,pleats]
    }
    w.skin('bundle','cloth',ground.getHex(),n,v0,(u,v)=>{
      const [x,y,z,p]=at(u,v),a=u*TAU,s=v*.40
      return [x,y,z,s*sin(a)/.28,s*cos(a)/.28,(1+9*p)*(1-.25*smooth(.85,1,v)),0,check(s*sin(a),s*cos(a))]
    },{seam:true,poles:false,centre:true,wear:.08,dirt:(x,y)=>.1+.5*exp(-y/.03)})
    // Two ends cross in the knot, four corners stand out.
    for (const s of signs) wire(w,'knot.'+s,'cloth',ground.getHex(),[[s*.034,K-.022,.012],[s*.030,K+.004,.022],[0,K+.016,.018*s],[-s*.030,K+.004,-.020],[-s*.034,K-.020,-.010]],t=>[.0145,.0115],{steps:w.detail(16,10,8),n:w.detail(12,8,8),light:(t,u)=>.86+.18*sin(u*TAU*3)})
    for (let i=0;i<4;i++) {
      const a=[.30,PI-.35,PI+.25,-.45][i]+.25*(rnd(seed,i+40)-.5),L=.115+.045*rnd(seed,i+50),droop=.03+.05*rnd(seed,i+60)
      sheet(w,'ear.'+i,ground.getHex(),w.detail(10,6,4),w.detail(14,8,6),(u,v)=>{
        const q=(u-.5),wd=.012+.115*v**.8*(1-smooth(.80,1.02,v)*.96),r=.018+L*v,lift=.045*sin(v*2.0)-droop*v*v*1.5
        const fold=.016*cos(q*TAU*1.5)*sin(PI*Math.min(1,v*1.1+.08))
        return [r*cos(a)-q*wd*sin(a),K+.004+lift+fold,-r*sin(a)-q*wd*cos(a)]
      },{size:[.1,.14],light:(u)=>.92+.12*cos((u-.5)*TAU*1.5),reverse:false,wear:.05,dirt:.05})
    }
  },
  rolledUmbrella(w,b,m) {
    const A=0,wood=tone(w,1,[0x6b4527,0x8a6236,0x4b2f1f]),silk=tone(w,2,[0x1d1e22,0x23262c,0x2b2320]),r=m.shaft,steel=0x8d9091
    // Tip, cover and crook bear on the ground, so the shaft slopes a little.
    placed(w,[-.0055,m.axis-.0047,0],[0,0,-.0335],()=>{
    // Malacca crook, turned down beside the shaft.
    const crook=[[-.300,0,0],[-.36,0,0],[-.415,-.001,.002],[-.449,-.007,.022],[-.457,-.015,.055],[-.440,-.0225,.088],[-.405,-.0226,.103],[-.372,-.0216,.096]]
    wire(w,'crook','wood',wood,crook,t=>.0092+.0009*sin(t*40)*(w.lod==='near'?1:0),{steps:w.detail(40,20,11),n:w.detail(14,8,5),wear:.3})
    spun(w,'collar','brass',brass,[[.0095,-.334],[.0102,-.333],[.0106,-.320],[.0102,-.307],[.0095,-.306]],{axis:'x',at:[0,A,0],n:w.detail(18,10,6)})
    rod(w,'shaft','steel',steel,[-.31,A,0],[.42,A,0],r)
    // Eight silk gores wound in one direction around the ribs.
    const L0=-.225,L1=.400,rad=s=>s<.10?mix(.0075,.0235,(s/.10)**.7):mix(.0245,.0070,((s-.10)/.90)**.92)
    w.skin('cover','cloth',silk,w.detail(64,32,12),w.detail(40,18,5),(u,v)=>{
      const k=8,f=((u*k+v*1.7)%1+1)%1,a=u*TAU,ridge=w.lod==='far'?.9:.80+.20*f**.6
      const q=rad(v)*ridge*(1+.03*sin(v*50+a*3)*(w.lod==='near'?1:0))
      return [mix(L0,L1,v),A+q*cos(a),-q*sin(a),v*2.2,u*.5,(w.lod==='far'?.95:.62+.55*f)]
    },{seam:true,reverse:true,wear:.1,dirt:.05})
    w.skin('cover.mouth','cloth',0x15161a,w.detail(24,12,8),1,(u,v)=>{const a=u*TAU,q=mix(.0055,rad(0)*.92,v);return [L0+.001,A+q*cos(a),-q*sin(a),u,v,.8]},{seam:true,reverse:true,wear:0})
    // Rib tips stand out of the hem.
    if (w.lod!=='far') for (let i=0;i<8;i++) {const a=(i+.5)/8*TAU;rod(w,'rib.'+i,'steel',steel,[L0-.010,A+.0078*cos(a),.0078*sin(a)],[L0+.012,A+.0086*cos(a),.0086*sin(a)],.0010,{n:4});pad(w,'rib.tip.'+i,'brass',brass,[L0-.011,A+.0078*cos(a),.0078*sin(a)],[.0019,.0019,.0019],{edge:1,n:6})}
    band(w,'tie','cloth',silk,path(w.detail(28,16,10),t=>{const a=-t*TAU+1;return [.0247*cos(a),.0247*sin(a)]}),.0010,[-.150,-.134],{warp:([p,y,z])=>[z,A+y,-p],wear:0,dirt:0})
    pad(w,'tie.button','rubber',0x101010,[-.142,A+.018,.0185],[.0045,.0045,.003],{edge:1,n:w.detail(10,6,5)})
    spun(w,'ferrule','brass',brass,[[.0072,.396],[.0080,.400],[.0062,.415],[.0050,.440],[.0052,.452],[.0040,m.tip],[0,m.tip]],{axis:'x',at:[0,A,0],n:w.detail(16,9,6)})
    })
  },
  walkingStick(w,b,m) {
    const T=m.tip,R=m.knob,cane=tone(w,1,[0x5a341d,0x7d5230,0x3a2519]),silver=0xc9c8c0
    const tilt=(R-.0058)/(2*T-R)
    placed(w,[0,R-tilt*(T-R)+.0021,0],[0,0,-tilt],()=>{
      w.sweep('cane','wood',cane,path(w.detail(46,18,4),t=>[mix(-T+.050,T-.028,t),0,0]),t=>mix(m.radius,.0075,t)*(1+(w.lod==='near'?.035*exp(-(((((t*6.3)%1)-.5)/.045)**2)):0)),{n:w.detail(16,9,6),wear:.25,light:(t)=>.92+.12*sin(t*31+1)**2})
      spun(w,'collar','brass',silver,[[.0108,-T+.056],[.0116,-T+.054],[.0110,-T+.046],[.0118,-T+.040],[.0100,-T+.034],[.0098,-T+.030]].reverse(),{axis:'x',n:w.detail(24,14,8),reverse:false,wear:.1})
      if (!b.far) for (const x of [.038,.043,.051]) ring(w,'inlay.'+x,'brass',brass,[-T+x,0,0],.011,.001,{axis:'x'})
      spun(w,'knob','brass',silver,[...arc(0,0,1,-PI/2,1.0,w.detail(14,8,5)).map(([r,y])=>[r*R,-T+R+y*R])],{axis:'x',n:w.detail(28,16,8),wear:.12})
      if (w.lod==='near') for (let i=0;i<14;i++) {const a=i/14*TAU;w.sweep('flute.'+i,'brass',0x9a998f,arc(0,0,1,-1.1,.75,8).map(([r,y])=>[-T+R+y*R*1.003,r*R*1.003*cos(a),r*R*1.003*sin(a)]),.0005,{n:4})}
      spun(w,'ferrule','brass',brass,[[.0078,T-.034],[.0084,T-.033],[.0066,T-.004],[.0058,T],[0,T]],{axis:'x',n:w.detail(16,9,6)})
    })
  },
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
