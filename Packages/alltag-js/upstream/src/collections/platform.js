import { signs } from '../geometry.js'
import { TAU, mix, path } from '../skin.js'
import { crafted, beam, block, turned, tone, oak, iron } from '../craft.js'

const {sin,cos}=Math,brass=0xb58f4a,cast=0x26322d,ink=0x1d1f1d,hide=[0x5d3d28,0x6a4730,0x4c3324]
const slats=[0x7c5535,0x86603c,0x73502f]

/** Hoop with a square section around the Z axis, bezel or tyre. */
const hoop=(r0,r1,z)=>[[r0,-z],[r1,-z],[r1,z],[r0,z],[r0,-z]]

const emitters={
  platformBench(w,b,m) {
    const flat=[.018,.026],o={wear:.2}
    m.frames.forEach((x,i)=>{
      const f=(id,points,r=flat)=>w.sweep(id+'.'+i,'steel',cast,points,r,{n:w.detail(8,6,4),normal:[1,0,0],...o})
      for (const s of signs) {
        const at=([y,z])=>[x,y,s*z]
        // One bar from the foot along the seat and up the back.
        f('frame.'+s,[[.012,.43],[.10,.405],[.25,.40],[.37,.435],[.405,.44],[.413,.40],[.413,.27],[.413,.15],[.44,.105],[.60,.075],[.75,.05],[.865,.03]].map(at))
        f('leg.'+s,[[.413,.16],[.30,.16],[.15,.11],[.06,.02],[.05,0]].map(at))
        f('brace.'+s,[[.24,.385],[.20,.30],[.21,.20],[.24,.145]].map(at),[.011,.016])
        if (i!==1) f('arm.'+s,[[.42,.40],[.55,.425],[.635,.41],[.655,.34],[.645,.20],[.62,.09]].map(at),[.015,.022])
        block(w,'pad.'+i+'.'+s,'steel',cast,[[0,.045,.045,x,s*.43],[.012,.045,.045,x,s*.43],[.022,.028,.03,x,s*.43]],{cut:.006})
      }
    })
    for (const s of signs) {
      for (let i=0;i<5;i++) {
        const z=s*(.145+i*.078),k=i+(s>0?20:30)
        beam(w,'seat.'+s+'.'+i,[-1.10,m.seat-.012,z],[1.10,m.seat-.012,z],[.064,.024],{color:tone(w,k,slats),key:k,cut:.005,rough:.0006,wear:.3})
      }
      for (let i=0;i<4;i++) {
        const y=.54+i*.092,z=s*(mix(.115,.062,i/3)),k=i+(s>0?40:50)
        beam(w,'back.'+s+'.'+i,[-1.10,y,z],[1.10,y,z],[.068,.022],{side:[0,1,-s*.19],color:tone(w,k,slats),key:k,cut:.005,rough:.0006,wear:.25})
      }
    }
    beam(w,'cap',[-1.10,.883,0],[1.10,.883,0],[.13,.026],{color:tone(w,60,slats),key:60,cut:.008,rough:.0006,wear:.3})
  },
  postClock(w,b,m) {
    const o={dirt:(x,y)=>.10+.4*Math.exp(-y/.08),wear:.12,n:w.detail(36,24,14)},Y=m.axis,R=m.radius
    turned(w,'base','steel',cast,[[.26,0],[.26,.05],[.24,.07],[.24,.12],[.19,.17],[.165,.20],[.165,.24],[.15,.26],[.15,.52],[.165,.54],[.165,.57],[.11,.64],[.085,.68],[.085,.72],[.066,.74]],o)
    w.skin('column','steel',cast,w.detail(48,24,12),w.detail(6,3,2),(u,v)=>{
      const a=u*TAU,y=mix(.73,2.72,v),k=w.lod==='far'?0:.5-.5*cos(12*a),r=mix(.063,.046,v)*(1-.07*k)
      return [r*sin(a),y,r*cos(a),u*2,y/.28,1-.14*k]
    },{seam:true,wear:.1,dirt:.08})
    turned(w,'collar','steel',cast,[[.045,2.70],[.075,2.72],[.088,2.76],[.075,2.80],[.05,2.83],[.045,2.90],[.06,2.95],[.075,2.97],[.075,3.02]],o)
    for (const s of signs) w.sweep('scroll.'+s,'steel',cast,path(w.detail(26,16,9),t=>{
      const a=mix(-1.45,3.4,t),r=mix(.16,.035,t)
      return [s*(.19-r*cos(a)),2.88+r*sin(a)+.05*t,0]
    }),[.012,.017],{n:w.detail(8,6,4),normal:[0,0,1]})
    const n=w.detail(72,44,24),z={at:[0,Y,0],axis:'z',n}
    turned(w,'case','steel',cast,[[R,-m.face-.004],[R+.012,-m.face-.022],[R+.032,-m.face-.022],[R+.050,-m.face],[R+.050,m.face],[R+.032,m.face+.022],[R+.012,m.face+.022],[R,m.face+.004]],{...z,wear:.1})
    for (const [side,s] of [['front',1],['rear',-1]]) {
      const f=s*m.face
      turned(w,'dial.'+side,'enamel',0xf1ecdc,s>0?[[R+.006,f],[0,f]]:[[0,f],[R+.006,f]],{...z,wear:0,dirt:.05})
      turned(w,'track.'+side,'paint',ink,hoop(R*.925,R*.94,.0008),{at:[0,Y,f+s*.0012],axis:'z',n,wear:0,dirt:0})
      const ray=(a,r)=>[r*sin(a),Y+r*cos(a),f+s*.0016]
      for (let i=0;i<(w.lod==='near'?60:12);i++) {
        const hour=w.lod==='near'?i%5===0:true,quarter=hour&&(w.lod==='near'?i%15===0:i%3===0)
        const a=i*TAU/(w.lod==='near'?60:12)
        beam(w,'mark.'+side+'.'+i,ray(a,R*(quarter?.64:hour?.70:.955)),ray(a,R*(hour?.90:.99)),[quarter?.030:hour?.020:.004,.002],
          {name:'paint',color:ink,side:[cos(a),-sin(a),0],cut:0,rough:0,wear:0,dirt:0})
      }
      for (const [hand,L,q] of [['Hour',m.hour,.030],['Minute',m.minute,.020]]) {
        w.rig=side+hand
        beam(w,side+hand+'.hand',[0,-.07,0],[0,L,0],[q,.0024],{side:[1,0,0],name:'paint',color:ink,cut:.0005,rough:0,taper:.45,wear:0,dirt:0})
      }
      turned(w,side+'.boss','brass',brass,hoop(0,.020,.004),{axis:'z',n:w.detail(20,14,8)})
      w.rig='fixed'
    }
    // Small roof and finial over the case.
    turned(w,'finial','steel',cast,[[.09,Y+R+.030],[.09,Y+R+.055],[.05,Y+R+.075],[.022,Y+R+.10],[.034,Y+R+.13],[.034,Y+R+.15],[.012,Y+R+.18],[0,Y+R+.23]],{...o,n:w.detail(24,16,10)})
  },
  luggageTrolley(w,b,m) {
    const D=m.deck,[L,B]=m.bed,R=m.radius,[gx,gy]=m.grip,green=0x3f5647
    for (const s of signs) beam(w,'sill.'+s,[-L/2,D-.065,s*.25],[L/2,D-.065,s*.25],[.05,.07],{color:tone(w,s+4,oak),key:s+4,cut:.006})
    for (const s of signs) beam(w,'end.'+s,[s*(L/2-.02),D-.03,-B/2],[s*(L/2-.02),D-.03,B/2],[.05,.07],{side:[1,0,0],name:'paint',color:green,key:s+8,cut:.006,wear:.35})
    for (let i=0;i<6;i++) {
      const q=(B-.02)/6
      beam(w,'board.'+i,[-L/2+.01,D-.014,(i-2.5)*q],[L/2-.01,D-.014,(i-2.5)*q],[q-.006,.028],{color:tone(w,i+12,oak),key:i+12,cut:.003,wear:.35})
    }
    m.axles.forEach((x,i)=>{
      const rig=i?'front':'rear'
      b.rod(rig+'.axle','steel',[x,R,-.37],[x,R,.37],.013,{color:iron})
      for (const s of signs) {
        // Forged hangers carry each axle below the sills.
        for (const q of signs) w.sweep(rig+'.hanger.'+s+'.'+q,'steel',iron,[[x+q*.13,D-.095,s*.25],[x+q*.09,D-.13,s*.25],[x+q*.012,R+.01,s*.25],[x,R-.018,s*.25]],[.014,.007],{normal:[1,0,0],n:w.detail(8,6,4)})
        w.rig=rig
        const at=[0,0,s*m.track],n=w.detail(48,32,20)
        turned(w,rig+'.tyre.'+s,'steel',iron,hoop(R-.026,R,.022),{at,axis:'z',n,wear:.5})
        turned(w,rig+'.hub.'+s,'steel',iron,[[0,-.042],[.034,-.042],[.040,-.03],[.040,.03],[.034,.042],[0,.042]],{at,axis:'z',n:w.detail(20,14,8)})
        for (let k=0;k<6;k++) {
          const a=k*TAU/6
          b.rod(rig+'.spoke.'+s+'.'+k,'steel',[.034*cos(a),.034*sin(a),at[2]],[(R-.02)*cos(a),(R-.02)*sin(a),at[2]],.009,{rig,color:iron,n:w.detail(8,6,4)})
        }
        w.rig='fixed'
      }
    })
    // Bent tube at the rear, both handle and stop for the load.
    const tube=(id,points,r)=>w.sweep(id,'steel',cast,points,r,{n:w.detail(12,8,5),wear:.4})
    tube('handle',[[-L/2+.03,D-.05,-.27],[-L/2+.03,D+.15,-.27],[-L/2-.01,gy-.14,-.27],[gx+.03,gy-.03,-.25],[gx,gy,-.20],[gx,gy,0],[gx,gy,.20],[gx+.03,gy-.03,.25],[-L/2-.01,gy-.14,.27],[-L/2+.03,D+.15,.27],[-L/2+.03,D-.05,.27]],.016)
    tube('rail',[[-L/2+.02,D+.24,-.27],[-L/2+.02,D+.24,.27]],.011)
    for (const z of [-.13,0,.13]) tube('bar.'+z,[[-L/2+.03,D-.01,z],[-L/2+.02,D+.24,z]],.008)
    turned(w,'grip','wood',tone(w,30,oak),[[.017,-.16],[.021,-.155],[.022,0],[.021,.155],[.017,.16]],{at:[gx,gy,0],axis:'z',n:w.detail(18,12,8),wear:.5})
    b.rod('draw.plate','steel',[L/2-.04,D-.03,0],[L/2+.026,D-.03,0],.017,{color:cast})
    if (!b.far) for (const s of signs) {
      for (let i=0;i<6;i++) {
        const x=s*(L/2-.09),z=(i-2.5)*(B-.02)/6
        b.rod('bolt.'+s+i,'steel',[x,D-.004,z],[x,D+.002,z],.007,{color:iron})
      }
      turned(w,'grip.end.'+s,'brass',brass,hoop(.016,.022,.008),{axis:'z',at:[gx,gy,s*.153],n:16})
    }
    tube('eye',path(w.detail(18,12,8),t=>[L/2+.06+.04*cos(TAU*t),D-.03+.04*sin(TAU*t),0]),.009)
  },
  travelTrunk(w,b,m) {
    const X=.445,Z=.255,H=m.body,skin=tone(w,1,hide),n=w.detail(20,12,6),rise=.17
    const arch=(t,k=0)=>{const a=Math.PI*t;return [H+(rise+k)*sin(a)**.8,-(Z+k)*cos(a)]}
    block(w,'body','cloth',skin,[[.020,X,Z],[H,X,Z]],{cut:.006,wear:.3})
    w.skin('lid','cloth',skin,n,1,(u,v)=>{const [y,z]=arch(u);return [mix(-X,X,v),y,z,v*2*X/.28,u*1.2,1]},{wear:.35})
    for (const s of signs) w.skin('lid.end.'+s,'cloth',skin,n,1,(u,v)=>{const [y,z]=arch(u);return [s*X,mix(H,y,v),z,z/.28,y/.28,.95]},{reverse:s>0})
    b.box('seam','brass',[0,H,0],[2*X+.004,.008,2*Z+.004],{color:0x8d713c,radius:.001})
    // Lithographed luggage labels with a border and a two-tone sun motif.
    if (!b.far) for (const [i,[x,y,c]] of [[-.147,.23,0xa55738],[.14,.136,0x346569],[.177,.266,0xb38b42]].entries()) {
      const id='label.'+i
      b.box(id,'paper',[x,y,Z+.0006],[.127,.084,.0012],{color:0xe1cc9e,radius:.0005})
      b.box(id+'.inset','paper',[x,y,Z+.0014],[.117,.074,.0005],{color:c})
      b.rod(id+'.sun','paper',[x-.021,y+.008,Z+.0016],[x-.021,y+.008,Z+.002],.019,{color:0xf5d493,n:24})
      for (let j=0;j<3;j++) b.box(id+'.line.'+j,'paper',[x,y-.015-j*.006,Z+.002],[.095-.014*j,.002,.0005],{color:0xe1cc9e})
    }
    for (const s of signs) {
      b.box('hinge.'+s,'brass',[s*.19,H-.025,-Z-.003],[.066,.057,.006],{color:brass,radius:.002})
      b.rod('pin.'+s,'brass',[s*.19-.037,H,-Z-.006],[s*.19+.037,H,-Z-.006],.006,{color:brass})
    }
    // Ash slats run over the lid and around the body.
    for (const [i,x] of [-.30,0,.30].entries()) {
      w.sweep('slat.lid.'+i,'wood',tone(w,i+4,oak),path(n,t=>{const [y,z]=arch(t,.005);return [x,y,z]}),[.026,.008],{normal:[1,0,0],n:w.detail(8,6,4)})
      for (const s of signs) beam(w,'slat.'+i+'.'+s,[x,.024,s*(Z+.005)],[x,H-.004,s*(Z+.005)],[.052,.014],{side:[1,0,0],color:tone(w,i+4,oak),key:i+s*3+9,rough:0})
    }
    for (const s of signs) {
      beam(w,'skid.'+s,[-X+.01,.010,s*.21],[X-.01,.010,s*.21],[.05,.020],{color:tone(w,s+20,oak),key:s+20,rough:0})
      for (const z of signs) for (const y of [.052,H-.040]) b.box('corner.'+s+'.'+z+'.'+y,'brass',[s*(X-.022),y,z*(Z-.022)],[.052,.060,.052],{color:brass,radius:.006})
      w.sweep('handle.'+s,'cloth',hide[2],[[s*(X+.002),.25,-.085],[s*(X+.012),.245,-.05],[s*(X+.014),.235,0],[s*(X+.012),.245,.05],[s*(X+.002),.25,.085]],[.014,.005],{normal:[0,1,0],n:w.detail(8,6,4)})
      for (const z of signs) b.box('loop.'+s+'.'+z,'brass',[s*(X+.003),.25,z*.085],[.008,.040,.022],{color:brass,radius:.002})
    }
    b.box('lock','brass',[0,H-.03,Z+.013],[.075,.085,.006],{color:brass,radius:.002})
    b.rod('lock.hasp','brass',[0,H-.022,Z+.012],[0,H-.022,Z+.020],.012,{color:0x8d713c})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
