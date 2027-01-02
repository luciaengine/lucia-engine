import { Color, Matrix4 } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, limit, smooth } from '../skin.js'
import { crafted, beam, block, turned, tone, oak, iron } from '../craft.js'

const {sin,cos,abs}=Math,brass=0xb58f4a,cast=0x222a28,walnut=[0x5c4030,0x664834,0x523829]
const lamp=0xffdf9e
/** Involute flanks with a common 20 degree pressure angle. The near
 * plate bevel grows outwards, so allow for it on both mating teeth. */
export function gear(N,module,steps=5) {
  const r=N*module/2,tip=r+module*.92,root=r-module*1.15,angle=Math.PI/9
  const base=r*cos(angle),involute=a=>Math.tan(a)-a
  const half=Math.PI/(2*N)-.023*module/r,points=[]
  for (let i=0;i<N;i++) {
    const c=i*TAU/N,side=s=>path(steps,t=>{
      const q=mix(root,tip,t),a=Math.acos(Math.min(1,base/q))
      return [q,c+s*(half+involute(angle)-involute(a))]
    })
    const up=side(-1),down=side(1).reverse()
    for (const [q,a] of [...up,...down]) points.push([q*cos(a),q*sin(a)])
  }
  return points
}
const sector=(a0,a1,r0,r1,n)=>[...path(n,t=>{const a=mix(a0,a1,t);return [r1*cos(a),r1*sin(a)]}),
  ...path(n,t=>{const a=mix(a1,a0,t),k=mix(1,.82,1);return [r0*cos((a-(a0+a1)/2)*k+(a0+a1)/2),r0*sin((a-(a0+a1)/2)*k+(a0+a1)/2)]})]

const emitters={
  displayCase(w,b,m) {
    const D=m.deck,o={side:[1,0,0],cut:.004,rough:0},frame={name:'brass',color:brass,cut:.0015,rough:0,dirt:.05}
    for (const x of signs) {
      for (const z of signs) beam(w,'leg.'+x+'.'+z,[x*.555,0,z*.275],[x*.555,D-.09,z*.275],[.05,.05],{...o,color:tone(w,x+z*2+4,walnut),key:x+z*2+4})
      beam(w,'rail.x.'+x,[-.53,.16,x*.275],[.53,.16,x*.275],[.03,.03],{cut:.003,rough:0,color:tone(w,x+9,walnut),key:x+9})
      beam(w,'rail.z.'+x,[x*.555,.16,-.25],[x*.555,.16,.25],[.03,.03],{...o,color:tone(w,x+12,walnut),key:x+12})
    }
    block(w,'carcass','wood',walnut[0],[[D-.12,.60,.32],[D-.008,.60,.32]],{cut:.003})
    b.box('drawer','wood',[0,D-.066,.3206],[.52,.075,.002],{color:walnut[2],radius:.0008})
    for (const x of signs) b.ball('drawer.knob.'+x,'brass',[x*.15,D-.066,.331],.009,{color:brass})
    b.box('lining','cloth',[0,D-.005,0],[m.inside[0]+.04,.010,m.inside[1]+.04],{color:0x4b5b52,radius:0})
    // Fixed glass box, open above.
    const H=1.03,X=.592,Z=.312,y0=D-.008
    for (const x of signs) for (const z of signs) beam(w,'corner.'+x+'.'+z,[x*X,y0,z*Z],[x*X,H,z*Z],[.014,.014],{...frame,side:[1,0,0]})
    for (const s of signs) {
      beam(w,'sill.x.'+s,[-X,y0+.006,s*Z],[X,y0+.006,s*Z],[.014,.012],frame)
      beam(w,'sill.z.'+s,[s*X,y0+.006,-Z],[s*X,y0+.006,Z],[.014,.012],{...frame,side:[1,0,0]})
      beam(w,'head.x.'+s,[-X,H-.004,s*Z],[X,H-.004,s*Z],[.014,.008],frame)
      beam(w,'head.z.'+s,[s*X,H-.004,-Z],[s*X,H-.004,Z],[.014,.008],{...frame,side:[1,0,0]})
      b.box('pane.x.'+s,'window',[0,(y0+H)/2,s*Z],[2*X-.012,H-y0-.012,.004],{radius:0})
      b.box('pane.z.'+s,'window',[s*X,(y0+H)/2,0],[.004,H-y0-.012,2*Z-.012],{radius:0})
    }
    // Lid coordinates start at the hinge line.
    w.rig='lid'
    const y=.010,z0=.002,z1=.622
    for (const s of signs) beam(w,'lid.z.'+s,[s*X,y,z0],[s*X,y,z1],[.022,.016],{...frame,side:[1,0,0]})
    for (const z of [z0+.004,z1]) beam(w,'lid.x.'+z,[-X-.008,y,z],[X+.008,y,z],[.022,.016],frame)
    b.box('lid.pane','window',[0,y,(z0+z1)/2],[2*X-.02,.005,z1-z0-.02],{rig:'lid',radius:0})
    b.box('lid.catch','brass',[0,y,z1+.013],[.08,.010,.010],{rig:'lid',color:brass,radius:.002})
    w.rig='fixed'
    for (const s of signs) b.rod('hinge.'+s,'brass',[s*.40-.04,H+.006,-Z-.006],[s*.40+.04,H+.006,-Z-.006],.006,{color:brass})
  },
  modelTable(w,b,m) {
    const r=m.rim,[iw,id]=m.inside,ivory=0xe6e0d2
    b.box('kick','wood',[0,.030,0],[1.50,.060,.90],{color:0x2c2926,radius:.002})
    block(w,'plinth','paint',ivory,[[.060,.76,.46],[r-.10,.78,.48]],{cut:.03,dirt:.08,wear:.1})
    b.box('gap','wood',[0,r-.095,0],[1.50,.010,.90],{color:0x2c2926,radius:0})
    // Panel doors on both long faces, with a recessed centre joint.
    for (const s of signs) for (const t of signs) {
      const x=t*.36,z=s*.476,key=s+'.'+t
      b.box('door.'+key,'wood',[x,r/2-.018,z],[.714,r-.22,.028],{color:oak[1],radius:.006})
      b.box('field.'+key,'paint',[x,r/2-.018,z+s*.014],[.625,r-.31,.009],{color:0xc2b599,radius:.004,wear:.015})
      b.rod('pull.'+key,'brass',[t*.031,r-.23,z],[t*.031,r-.23,z+s*.049],.009,{wear:.42})
      b.ball('knob.'+key,'brass',[t*.031,r-.23,z+s*.045],.017,{color:brass})
    }
    for (const s of signs) {
      b.box('end.frame.'+s,'wood',[s*.774,r/2-.018,0],[.025,r-.22,.846],{color:oak[1],radius:.006})
      b.box('end.field.'+s,'paint',[s*.787,r/2-.018,0],[.01,r-.31,.75],{color:0xc2b599,radius:.004,wear:.015})
      for (const t of signs) for (const y of [.19,r-.23])
        b.rod('hinge.'+s+'.'+t+'.'+y,'brass',[t*.713,y-.034,s*.491],[t*.713,y+.034,s*.491],.008,{n:w.detail(12,8,6)})
    }
    // Mitred oak rim around a sunk felt bed.
    const X=.90,Z=.60,t=(2*X-iw)/2,h=.09
    for (const s of signs) {
      for (const [key,long,cross,inner] of [['x',X,Z,iw/2],['z',Z,X,id/2]]) {
        const at=(a,c,y)=>key==='x'?[a,y,s*c]:[s*c,y,a]
        const outline=[[cross,r-h],[cross,r-.004],[cross-.004,r],[cross-t+.003,r],[cross-t,r-.003],[cross-t,r-h]]
        const rows=[...outline,outline[0]].flatMap((p,i,l)=>i&&i<l.length-1?[p,p]:[p])
        w.skin('rim.'+key+'.'+s,'wood',tone(w,s+(key==='x'?3:6),oak),rows.length-1,1,(_,v,i)=>{
          const [c,y]=rows[i],e=long-(cross-c)
          return [...at((v*2-1)*e,c,y),v*2*long/.28,(c+y)/.28,1]
        },{reverse:(key==='x')===(s>0),wear:.2,dirt:.05})
      }
    }
    // Flush brass corner keys bridge the mitres without covering the felt.
    for (const i of signs) for (const j of signs) {
      const x=i*(X-t*.52),z=j*(Z-t*.52)
      b.box('key.'+i+'.'+j,'brass',[x,r-.001,z],[.064,.003,.013],
        {rot:[0,i*j*Math.PI/4,0],color:brass,radius:.001,wear:.58})
    }
    b.box('bed','cloth',[0,m.bed-.02,0],[iw+.02,.04,id+.02],{color:0x59645a,radius:0})
    for (const s of signs) {
      beam(w,'inlay.long.'+s,[-X+t,r-.001,s*(Z-t*.81)],[X-t,r-.001,s*(Z-t*.81)],
        [.005,.003],{name:'brass',color:brass,rough:0,cut:.001})
      beam(w,'inlay.short.'+s,[s*(X-t*.81),r-.001,-Z+t],[s*(X-t*.81),r-.001,Z-t],
        [.005,.003],{side:[1,0,0],name:'brass',color:brass,rough:0,cut:.001})
    }
    b.box('label','brass',[0,r-.045,Z+.001],[.20,.040,.003],{color:0xc7a866,radius:.0008})
    for (const s of signs) b.ball('label.pin.'+s,'steel',[s*.09,r-.045,Z+.0028],.003,{color:iron})
  },
  gearPair(w,b,m) {
    const [N,n]=m.teeth,q=m.module,h=m.face,[xw,xp]=m.axisX,Y=m.axisY,steps=b.detail(9,3,1)
    // Fine paint on sand castings. The pivots and collars are bare metal.
    const coating={color:cast,uvRepeat:.64/.026}
    w.slots={...w.slots,cast:['paint',.28/.026]}
    block(w,'board','wood',oak[1],[[0,.33,.12],[.022,.33,.12],[.030,.322,.112]],{cut:.01})
    for (const [id,x] of [['wheel',xw],['pinion',xp]]) for (const z of signs) {
      // Bearing standards in front and behind, swelling around the bush.
      const e=path(b.detail(18,12,7),t=>{const a=mix(-.35,Math.PI+.35,t);return [.030*cos(a),Y+.030*sin(a)]})
      if (z<0||id==='pinion') {
        const sides=b.detail(32,18,12)
        const bore=path(sides,t=>[.011*cos(t*TAU),Y+.011*sin(t*TAU)]).slice(0,-1)
        b.plate(id+'.standard.'+z,'paint',[[-.045,.028],[.045,.028],[.024,.060],...e,[-.024,.060]],.010,{...coating,at:[x,0,z*.045],holes:[bore],dirt:.2})
        b.box(id+'.foot.'+z,'paint',[x,.034,z*.045],[.12,.009,.040],{...coating,radius:.002})
        for (const s of signs) b.rod(id+'.bolt.'+z+'.'+s,'brass',[x+s*.048,.036,z*.045],[x+s*.048,.044,z*.045],.006,{color:brass,n:6})
        // The collars bear on the cheeks. The inner flats clear the
        // rotating 19 mm shaft, even on a coarser polygonal sleeve.
        const r=.0095/cos(Math.PI/sides)+.00002
        turned(w,id+'.bush.'+z,'brass',brass,[[r,-.008],[.017,-.008],[.017,-.005],[.0101,-.005],
          [.0101,.005],[.017,.005],[.017,.008],[r,.008],[r,-.008]],{at:[x,Y,z*.045],axis:'z',n:sides})
      }
    }
    const body=(id,N,phase,spokes,hub,color)=>{
      // Isolate the tooth walls and their bevels. A mask on the
      // triangulated face would bleed all the way across the spokes.
      const r=N*q/2,depth=(x,y)=>(Math.hypot(x,y)-r)/q
      const flank=(x,y,z)=>abs(z)<h/2-1e-6?smooth(-.94,-.44,depth(x,y)):0
      const o={rig:id,color,wear:(x,y,z)=>.08+.83*flank(x,y,z),
        shade:(x,y,z)=>1+.44*w.level*flank(x,y,z),
        dirt:(x,y,z)=>abs(z)<h/2-1e-6 ? smooth(-1.6,-1.15,depth(x,y))*smooth(-.7,-1.15,depth(x,y)) : 0}
      const holes=spokes?Array.from({length:spokes},(_,i)=>sector((i+.17)*TAU/spokes,(i+.83)*TAU/spokes,hub+.016,r-.030,b.detail(10,6,3))):[]
      b.plate(id+'.teeth','brass',gear(N,q,steps),h,{...o,rot:[0,0,phase],holes,bevel:q*.016})
      w.rig=id
      // Fine concentric finishing cuts on the machined land. The two
      // burnished edges catch a rim of light as the wheel turns.
      if (w.lod==='near') for (const side of signs) {
        const land=spokes?r-.022:r-.035
        const profile=[[.0011,-.00005],[.00092,.00005],[.00069,.000028],
          [.00052,.00001],[-.00008,.00001],[-.00022,.000062],[-.0005,-.000035]]
          .map(([d,z])=>[land+d,side*(h*.5+z)])
        turned(w,id+'.finish.'+side,'brass',color,side>0?profile:profile.reverse(),
          {axis:'z',n:spokes?160:92,light:(u,x)=>x>land+.00058?1.09:x>land-.0001?.76:1.04})
      }
      turned(w,id+'.hub','brass',color,[[0,-.024],[hub-.004,-.024],[hub,-.020],[hub,.020],[hub-.004,.024],[0,.024]],{axis:'z',n:w.detail(56,24,12)})
      turned(w,id+'.arbor','steel',0x8a877c,[[0,-.056],[.0085,-.056],[.0095,-.054],[.0095,id==='wheel'?.090:.054],[.0085,id==='wheel'?.092:.056],[0,id==='wheel'?.092:.056]],{axis:'z',n:w.detail(36,16,8),wear:.4})
      w.rig='fixed'
    }
    body('wheel',N,0,5,.030,brass)
    body('pinion',n,Math.PI+Math.PI/n,0,.034,0xa5803f)
    // Mark one tooth, so a visitor can count the turns.
    b.rod('pinion.mark','enamel',[.066,0,h/2-.001],[.066,0,h/2+.0012],.007,{rig:'pinion',color:0x9b3328,n:b.detail(18,12,8)})
    w.rig='wheel'
    beam(w,'crank.arm',[-.016,0,.080],[m.crank+.012,0,.080],[.018,.008],{side:[0,1,0],name:'cast',color:cast,cut:.002,rough:0})
    turned(w,'crank.grip','wood',0x6d3f26,[[0,.084],[.008,.084],[.013,.092],[.011,.108],[.014,.118],[.010,.120],[0,.120]],{at:[m.crank,0,0],axis:'z',crisp:false,n:w.detail(20,14,8)})
    w.rig='fixed'
  },
  plateStand(w,b,m) {
    const R=m.radius,t=m.lean
    // A frame of two hooked uprights and one rear prop.
    for (const s of signs) {
      w.sweep('hook.'+s,'steel',iron,[[s*.075,.045,.085],[s*.075,.026,.086],[s*.075,.020,.070],[s*.075,.0225,.040],[s*.075,.030,.020],[s*.060,.11,-.006],[s*.035,.21,-.036],[s*.006,.245,-.047]],.0038,{n:w.detail(10,7,5)})
      w.sweep('foot.'+s,'steel',iron,[[s*.075,.021,.055],[s*.075,.010,.064],[s*.075,.0026,.070]],.0038,{n:w.detail(10,7,5)})
    }
    w.sweep('prop','steel',iron,[[0,.246,-.047],[0,.13,-.082],[0,.0026,-.115]],.0038,{n:w.detail(10,7,5)})
    b.rod('brace','steel',[-.066,.08,.003],[.066,.08,.003],.003,{color:iron})
    b.ball('knot','brass',[0,.247,-.047],.008,{color:brass})
    // Cobalt brushwork on a cream glaze, painted per vertex.
    const cream=new Color(0xe9dfc6),blue=new Color(0x2d4f7c),rust=new Color(0xa3512c),c=new Color()
    const paint=(u,r)=>{
      const k=r/R,a=u*TAU,petal=k/.40-abs(cos(4*a))**.6,leaf=abs(sin(12*a))-(1-abs(k-.83)/.10)
      c.copy(cream).multiplyScalar(.96+.04*sin(9*a+20*k))
      if (k<.42&&petal<0) c.lerp(blue,.85)
      if (k<.10) c.lerp(rust,.9)
      if (abs(k-.50)<.012||abs(k-.66)<.008||abs(k-.955)<.03) c.lerp(blue,.8)
      // Far away the border blossoms merge into one soft tint.
      if (w.lod==='far') {if (k>.74&&k<.91) c.lerp(blue,.16).lerp(rust,.08)}
      else if (k>.72&&k<.93&&leaf<-.25) c.lerp(abs(sin(6*a))>.7?rust:blue,.8)
      return c.clone()
    }
    const rows=w.detail(44,26,18),front=q=>.016*smooth(.55,1,q)-.0
    w.frame=new Matrix4().makeRotationX(Math.PI/2-t).setPosition(0,m.ledge+R*cos(t)-.002,.026)
    const profile=[...path(6,k=>[R*k*.6,-.010]).slice(0,6),[R*.60,-.013],[R*.64,-.013],[R*.66,-.008],[R*.8,.002],[R*.99,.010],[R,.013],
      ...path(rows,k=>[R*(1-k)*.995,.0135*smooth(.52,1,1-k)-.003*(1-smooth(.4,.7,1-k))])]
    turned(w,'plate','enamel',0xe9dfc6,profile,{crisp:false,n:w.detail(120,72,48),wear:0,dirt:0,
      own:(u,r,y)=>y>-.0035?paint(u,r):new Color(0xb98a62)})
    w.frame=null
  },
  parkLantern(w,b,m) {
    const o={dirt:(x,y)=>.10+.4*Math.exp(-y/.08),wear:.12,n:w.detail(36,24,14)}
    turned(w,'base','steel',cast,[[.26,0],[.26,.05],[.245,.07],[.245,.11],[.20,.15],[.17,.20],[.155,.23],[.155,.40],[.135,.50],[.10,.56],[.085,.60],[.085,.63],[.066,.65]],o)
    // Twelve flutes run up the tapering column.
    const n=w.detail(48,24,12)
    w.skin('column','steel',cast,n,w.detail(8,4,2),(u,v)=>{
      const a=u*TAU,y=mix(.64,2.60,v),r=mix(.062,.046,v)*(1-(w.lod==='far'?0:.07*(.5-.5*cos(12*a))))
      return [r*sin(a),y,r*cos(a),u*2,y/.28,1-.14*(.5-.5*cos(12*a))]
    },{seam:true,wear:.1,dirt:.08})
    turned(w,'collar','steel',cast,[[.048,2.58],[.075,2.60],[.085,2.64],[.075,2.68],[.05,2.70],[.045,2.76],[.07,2.82],[.15,2.90],[.175,2.93],[.175,2.96],[.15,2.965]],o)
    turned(w,'glass','enamel',lamp,[[.145,2.96],[.185,3.02],[.215,3.12],[.23,3.24],[.23,3.32],[.215,3.44],[.195,3.52]],{n:o.n,crisp:false,wear:0,dirt:(x,y)=>.25*limit((3.05-y)/.1)})
    for (let i=0;i<4;i++) {
      const a=(i+.5)*TAU/4
      w.sweep('rib.'+i,'steel',cast,[[.155,2.955],[.198,3.03],[.228,3.13],[.241,3.25],[.240,3.33],[.225,3.45],[.204,3.53]].map(([r,y])=>[r*cos(a),y,r*sin(a)]),[.009,.005],{n:w.detail(8,6,4),normal:[-sin(a),0,cos(a)]})
    }
    turned(w,'roof','steel',cast,[[.19,3.515],[.255,3.525],[.26,3.545],[.245,3.565],[.17,3.63],[.12,3.70],[.10,3.74],[.10,3.76],[.065,3.78],[.05,3.82],[.055,3.86],[.03,3.90],[.012,3.93],[0,3.98]],o)
  },
  festoonLights(w,b,m) {
    const X=m.span/2,H=m.height
    const at=t=>[m.span*(t-.5),H-.05-4*m.sag*t*(1-t),0]
    for (const s of signs) {
      turned(w,'foot.'+s,'steel',cast,[[0,0],[m.foot-.004,0],[m.foot,.006],[m.foot,.040],[m.foot-.012,.052],[.045,.060],[.040,.11],[.028,.115]],{at:[s*X,0,0],n:w.detail(36,24,14)})
      turned(w,'pole.'+s,'wood',tone(w,s+2,oak),[[.026,.08],[.022,H-.01],[0,H]],{at:[s*X,0,0],n:w.detail(18,12,8)})
      turned(w,'knob.'+s,'brass',brass,[[.022,H-.015],[.032,H],[.034,H+.022],[.022,H+.048],[0,H+.058]],{at:[s*X,0,0],n:w.detail(20,14,8)})
      turned(w,'clamp.'+s,'steel',iron,[[.024,H-.065],[.028,H-.065],[.028,H-.035],[.024,H-.035]],{at:[s*X,0,0],n:w.detail(18,12,8)})
    }
    w.sweep('cable','rubber',0x1d1f1d,path(w.detail(72,36,24),at),.0055,{n:w.detail(8,6,4)})
    for (let i=0;i<m.bulbs;i++) {
      const p=at((i+1)/(m.bulbs+1)),[x,y]=p
      turned(w,'socket.'+i,'rubber',0x1d1f1d,[[0,y-.062],[.017,y-.062],[.019,y-.055],[.017,y-.012],[.010,y+.006],[0,y+.008]],{at:[x,0,0],n:w.detail(14,10,6),dirt:0})
      turned(w,'bulb.'+i,'enamel',lamp,[[0,y-.150],[.018,y-.147],[.033,y-.133],[.039,y-.113],[.036,y-.094],[.024,y-.075],[.015,y-.060]],{at:[x,0,0],crisp:false,n:w.detail(18,12,7),dirt:0,wear:0})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
