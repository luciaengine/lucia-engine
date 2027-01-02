import { Color } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, curve } from '../skin.js'
import { crafted, beam, block, turned, tone, oak } from '../craft.js'
import { ebony, ebonySoft, shell, gilt, silver, moulded, twist, column, bun, border, scrolls, medallion, veined, candle, soft } from './cabinetry-parts.js'

const {sin,cos,abs,PI}=Math,black='lacquer'
const wine=0x7c1f2b,blue=0x24407e,cane=0xb99a62

/** Turned leg with square joints, spiral shafts between them and a bun foot. */
function leg(w,id,[x,z],y0,y1,r,{joints=[],foot=.07,color=ebony}={}) {
  bun(w,id+'.foot',black,color,[x,z],r*1.35,foot,y0)
  const stops=[y0+foot,...joints.flatMap(y=>[y-r*1.3,y+r*1.3]),y1]
  for (let i=0;i<stops.length;i+=2) {
    const [a,b]=[stops[i],stops[i+1]]
    if (b-a<.02) continue
    const n=w.detail(20,12,6),o={at:[x,0,z],n,wear:.08,dirt:.05},h=Math.min(.018,(b-a)*.2)
    turned(w,id+'.ring.a'+i,black,color,[[r*.75,a],[r*1.18,a+h*.4],[r*.8,a+h]],o)
    twist(w,id+'.shaft.'+i,black,color,[x,z],a+h*.9,b-h*.9,r)
    turned(w,id+'.ring.b'+i,black,color,[[r*.8,b-h],[r*1.18,b-h*.4],[r*.75,b]],o)
  }
  for (const [i,y] of joints.entries()) block(w,id+'.joint.'+i,black,color,[[y-r*1.3,r,r,x,z],[y-r*1.3,r*1.1,r*1.1,x,z],[y+r*1.3,r*1.1,r*1.1,x,z],[y+r*1.3,r,r,x,z]],{cut:.002,wear:.1,dirt:.05})
}
/** Spiral stretcher between two points on one level. */
function stretcher(w,id,a,b,r,color=ebony) {
  const L=Math.hypot(b[0]-a[0],b[2]-a[2]),n=w.lod==='far'?1:w.detail(Math.round(L/r*3.6),Math.round(L/r*2),1),t=[(b[0]-a[0])/L,(b[2]-a[2])/L]
  w.skin(id,black,color,w.detail(16,10,5),n,(u,v)=>{
    const f=u*TAU,q=w.lod==='far'?.5:.5+.5*cos(2*(f-v*L/(r*6.5)*TAU)),k=r*(1-.34*(1-q)),h=k*cos(f),y=k*sin(f)
    return [mix(a[0],b[0],v)-t[1]*h,a[1]+y,mix(a[2],b[2],v)+t[0]*h,f*r/.28,v*L/.28,.55+.5*q]
  },{seam:true,reverse:true,wear:.08,dirt:.05})
}
const board=(b,id,at,size,color=ebony,o={})=>b.box(id,black,at,size,{color,radius:.003,wear:.06,...o})


const emitters={
  spiralChair(w,b,m) {
    const X=m.width/2-.03,F=m.depth/2-.03,B=-F,r=.021,S=m.seat,flat={wear:.12,dirt:.06}
    for (const s of signs) {
      leg(w,'leg.front.'+s,[s*X,F],0,S-.035,r,{joints:[.15,S-.07]})
      leg(w,'leg.rear.'+s,[s*X,B],0,S-.035,r,{joints:[.15,S-.07]})
      // The back leans a little.
      const at=y=>B-.035*(y-S)/.5
      w.sweep('post.'+s,black,ebony,path(w.detail(88,36,2),t=>{const y=mix(S-.03,.88,t);return [s*X,y,at(y)]}),(t)=>w.lod==='far'?r*.9:r*(.82+.18*sin(t*TAU*11)),{n:w.detail(14,8,5),...flat})
      turned(w,'finial.'+s,black,ebony,[[r*.7,.875],[r*1.2,.885],[r*.6,.897],[r*1.05,.915],[r*.7,.935],[0,.95]],{at:[s*X,0,at(.9)],n:w.detail(18,10,6),...flat})
      stretcher(w,'stretcher.side.'+s,[s*X,.15,B+r],[s*X,.15,F-r],.015)
    }
    stretcher(w,'stretcher.front',[-X+r,.15,F],[X-r,.15,F],.015)
    stretcher(w,'stretcher.rear',[-X+r,.15,B],[X-r,.15,B],.015)
    // Seat frame with a caned panel.
    for (const s of signs) {
      beam(w,'rail.x.'+s,[-m.width/2,S-.022,s*(m.depth/2-.028)],[m.width/2,S-.022,s*(m.depth/2-.028)],[.056,.040],{color:ebony,name:black,key:s+3,rough:0,...flat})
      beam(w,'rail.z.'+s,[s*(m.width/2-.028),S-.022,-m.depth/2+.05],[s*(m.width/2-.028),S-.022,m.depth/2-.05],[.040,.056],{color:ebony,name:black,key:s+6,rough:0,side:[0,1,0],...flat})
    }
    const hx=m.width/2-.05,hz=m.depth/2-.05,n=w.detail(44,14,1),dip=(u,v)=>.010*sin(PI*u)*sin(PI*v)
    w.skin('cane','cloth',cane,n,n,(u,v,i,j)=>[mix(-hx,hx,u),S-.010-dip(u,v),mix(hz,-hz,v),u*4,v*4,w.lod==='near'?((i+j)%2?.62:1.1):.86],{wear:.2,dirt:.1})
    // Carved back: two rails with a row of small spindles between them.
    for (const [i,[y,h]] of [[.60,.060],[.83,.095]].entries()) {
      const z=B-.035*(y-S)/.5
      beam(w,'back.rail.'+i,[-X+r*.5,y,z],[X-r*.5,y,z],[h,.020],{side:[0,1,0],color:ebony,name:black,key:i+20,rough:0,cut:.004,...flat})
      if (w.lod!=='far') for (let k=0;k<7;k++) {
        const x=(k-3)*(2*X-.05)/7
        medallion(w,'rosette.'+i+'.'+k,[x,y,z+.0095],h*.30,{color:ebonySoft,name:black,beads:0})
      }
    }
    for (let k=0;k<6;k++) {
      const x=(k-2.5)*(2*X-.05)/6,z=B-.035*(.70-S)/.5
      turned(w,'spindle.'+k,black,ebony,[[.008,.62],[.013,.645],[.007,.66],[.015,.705],[.007,.75],[.013,.765],[.008,.79]],{at:[x,0,z],n:w.detail(12,8,4),...flat})
    }
  },
  marquetryCupboard(w,b,m) {
    const [bw,bd]=m.body,hx=bw/2,[y0,y1]=m.door,front=m.hinge[1],[px]=m.hinge,back=-bd/2-.03
    // Plinth, drawer base and stepped cornice.
    for (const x of signs) for (const z of signs) bun(w,'foot.'+x+'.'+z,black,ebony,[x*.62,z*.19],.055,.075)
    moulded(w,'plinth',black,ebony,[[.07,.03],[.12,.03],[.135,.012],[.15,0],[.36,0],[.372,.012],[.392,.022],[.405,.022],[.415,0]],[hx,bd/2])
    border(w,b,'plinth.panel',[0,.255,bd/2+.002],[hx-.04,.085],.012,.008)
    scrolls(w,'plinth.inlay.left',[-.34,.255,bd/2+.0025],[.26,.062],{rows:1})
    scrolls(w,'plinth.inlay.right',[.34,.255,bd/2+.0025],[.26,.062],{rows:1})
    medallion(w,'plinth.mask',[0,.255,bd/2],.062)
    for (const [i,[y,d]] of [[.128,.032],[.398,.024]].entries()) b.box('plinth.line.'+i,'brass',[0,y,bd/2+d-.004],[bw+2*d,.007,.010],{color:gilt,radius:.002})
    // Carcass with shelves. It is visible once the doors stand open.
    const H=y1-y0
    for (const s of signs) {
      board(b,'side.'+s,[s*(hx-.015),(y0+y1)/2,-.0125],[.03,H+.03,bd-.005])
    }
    b.box('back','wood',[0,(y0+y1)/2,back+.012],[bw-.02,H+.02,.018],{color:tone(w,2,oak)})
    for (const [i,y] of [y0+.012,...m.shelves].entries()) b.box('shelf.'+i,'wood',[0,y,-.02],[bw-.06,.022,bd-.05],{color:tone(w,i+4,oak)})
    moulded(w,'frieze',black,ebony,[[2.60,0],[2.612,.016],[2.632,.016],[2.64,.004],[2.79,.004],[2.80,.020],[2.83,.026],[2.86,.044],[2.91,.056],[2.93,.074],[2.975,.080],[2.985,.062],[3.03,.030],[3.05,.030]],[hx,bd/2])
    for (const [i,[y,d]] of [[2.622,.017],[2.815,.022],[2.952,.078]].entries()) b.box('frieze.line.'+i,'brass',[0,y,bd/2+d-.004],[bw+2*d,.012,.012],{color:gilt,radius:.003})
    for (const s of signs) scrolls(w,'frieze.inlay.'+s,[s*.38,2.715,bd/2+.0055],[.27,.058],{rows:1})
    medallion(w,'frieze.mask',[0,2.715,bd/2+.003],.066)
    // Doors, built in their own hinge frames: tortoiseshell ground, brass drawing, gilt mounts.
    for (const [rig,s] of [['left',1],['right',-1]]) {
      w.rig=rig
      const cx=s*(px-.002)/2,hw=(px-.004)/2,cy=(y0+y1)/2,hh=H/2-.006,z=.024
      b.box(rig+'.leaf',black,[cx,cy,.010],[2*hw,2*hh,.022],{rig,color:ebony,radius:.002})
      for (const [k,[y,h]] of [[y0+.235,.20],[y0+1.09,.60],[y1-.235,.20]].entries()) {
        b.box(rig+'.field.'+k,black,[cx,y,z-.0015],[2*hw-.13,2*h-.03,.004],{rig,color:tone(w,k+s+40,[shell,0x380f0a,0x47180d]),radius:0})
        border(w,b,rig+'.mount.'+k,[cx,y,z],[hw-.05,h],.020,.012)
        if (k===1) {
          scrolls(w,rig+'.inlay.top',[cx,y+.375,z+.001],[hw-.085,.185],{rows:2})
          scrolls(w,rig+'.inlay.low',[cx,y-.375,z+.001],[hw-.085,.185],{rows:2})
          medallion(w,rig+'.relief',[cx,y,z],.145,{beads:32})
        } else scrolls(w,rig+'.inlay.'+k,[cx,y,z+.001],[hw-.085,h-.035],{rows:1})
      }
      border(w,b,rig+'.edge',[cx,cy,z-.002],[hw-.008,hh-.008],.008,.006)
      // Corner mounts and key plate.
      const kx=s*(px-.030)
      turned(w,rig+'.plate','brass',gilt,[[.020,z-.002],[.018,z+.003],[.007,z+.004],[.005,z+.002],[0,z+.002]],{at:[kx,1.42,0],axis:'z',n:w.detail(18,10,6)})
      w.rig='fixed'
    }
  },
  drawerCabinet(w,b,m) {
    const T=m.stand,[bw,bd]=m.body,hx=bw/2,hz=bd/2,[dw,dh]=m.door,y0=T,y1=m.top,f=hz
    for (const x of signs) for (const z of signs) leg(w,'leg.'+x+'.'+z,[x*.46,z*.17],0,T-.11,.027,{joints:[.16],foot:.075})
    leg(w,'leg.mid.left',[-.17,.17],0,T-.11,.024,{joints:[.16],foot:.075});leg(w,'leg.mid.right',[.17,.17],0,T-.11,.024,{joints:[.16],foot:.075})
    for (const s of signs) stretcher(w,'stretcher.'+s,[s*.46,.16,-.14],[s*.46,.16,.14],.017)
    for (const [i,[p,q]] of [[-.43,-.20],[-.14,.14],[.20,.43]].entries()) stretcher(w,'stretcher.front.'+i,[p,.16,.17],[q,.16,.17],.017)
    stretcher(w,'stretcher.rear',[-.43,.16,-.17],[.43,.16,-.17],.017)
    moulded(w,'apron',black,ebony,[[T-.115,-.012],[T-.10,0],[T-.035,0],[T-.028,.010],[T-.012,.030],[T,.030]],[hx,hz])
    for (const s of [-1,0,1]) border(w,b,'apron.panel.'+s,[s*.345,T-.067,f],[.155,.024],.005,.004)
    // Body: a grid of drawers around the centre door.
    moulded(w,'body',black,ebony,[[y0,.012],[y0+.012,.012],[y0+.022,0],[y1-.022,0],[y1-.012,.010],[y1,.010]],[hx,hz])
    const rows=5,h=(y1-y0-.06)/rows,side=(hx-dw/2)-.03
    for (const s of signs) for (let i=0;i<rows;i++) {
      const id='drawer.'+s+'.'+i,x=s*(dw/2+.016+side/2),y=y0+.03+h*(i+.5)
      b.box(id,black,[x,y,f+.004],[side-.008,h-.010,.012],{color:tone(w,i+s*7+30,[shell,0x380f0a,0x47180d]),radius:.002})
      border(w,b,id+'.mount',[x,y,f+.011],[side/2-.006,h/2-.007],.007,.006)
      scrolls(w,id+'.inlay',[x-.067,y,f+.0105],[.048,h/2-.022],{rows:1,color:silver,name:'zinc'});scrolls(w,id+'.inlay.b',[x+.067,y,f+.0105],[.048,h/2-.022],{rows:1,color:silver,name:'zinc'})
      turned(w,id+'.knob','brass',gilt,[[.012,f+.010],[.010,f+.014],[.004,f+.018],[.009,f+.026],[.006,f+.032],[0,f+.033]],{at:[x,y,0],axis:'z',n:w.detail(14,8,5)})
    }
    // Centre: gilt columns, a small pediment and the door.
    b.box('recess','wood',[0,(y0+y1)/2,f+.0015],[dw+.006,dh+.006,.001],{color:0x3b1a12})
    for (const s of signs) column(w,'column.'+s,black,0x4d170e,[s*(dw/2+.004),f+.020],y0+.095,y1-.095,.013,{flutes:0})
    block(w,'pediment.base',black,ebony,[[y1-.095,dw/2+.028,.02,0,f+.016],[y1-.075,dw/2+.036,.024,0,f+.016]],{cut:.002})
    block(w,'pediment',black,ebony,[[y1-.075,dw/2+.02,.016,0,f+.014],[y1-.035,.05,.016,0,f+.014]],{cut:.002})
    block(w,'sill',black,ebony,[[y0+.075,dw/2+.036,.024,0,f+.016],[y0+.095,dw/2+.028,.02,0,f+.016]],{cut:.002})
    w.rig='door'
    const cx=dw/2,z=.014
    b.box('door.leaf',black,[cx,0,.006],[dw-.03,dh-.03,.014],{rig:'door',color:shell,radius:.002})
    border(w,b,'door.mount',[cx,0,z],[dw/2-.017,dh/2-.017],.012,.008)
    medallion(w,'door.relief',[cx,0,z-.002],.075)
    for (const s of signs) scrolls(w,'door.inlay.'+s,[cx,s*.130,z],[dw/2-.045,.040],{rows:1})
    turned(w,'door.knob','brass',gilt,[[.008,z],[.004,z+.006],[.009,z+.014],[0,z+.018]],{at:[dw-.030,0,0],axis:'z',n:w.detail(14,8,5)})
    w.rig='fixed'
    // Stepped top with a low gallery and flaming urns.
    moulded(w,'cornice',black,ebony,[[y1,.010],[y1+.012,.024],[y1+.026,.034],[y1+.036,.045],[y1+.052,.045],[y1+.056,.030],[y1+.062,-.08],[y1+.115,-.08],[y1+.12,-.07]],[hx,hz])
    b.box('cornice.line','brass',[0,y1+.044,f+.043],[bw+.09,.006,.006],{color:gilt,radius:.002})
    for (const x of signs) for (const z of signs) turned(w,'urn.'+x+'.'+z,'brass',gilt,[[.022,y1+.055],[.022,y1+.062],[.008,y1+.072],[.021,y1+.088],[.022,y1+.098],[.010,y1+.106],[0,y1+.12]],{at:[x*.50,0,z*.185],n:w.detail(18,10,6)})
  },
  casketStand(w,b,m) {
    const T=m.stand,[bw,bd]=m.body,hx=bw/2,hz=bd/2,R=m.rim,lacquer=0x17130f
    for (const x of signs) for (const z of signs) leg(w,'leg.'+x+'.'+z,[x*.41,z*.22],0,T-.10,.028,{joints:[.15],foot:.07})
    // Crossed stretchers with a gilt knop.
    for (const s of signs) stretcher(w,'cross.'+s,[-.385,.15+s*.0001,-s*.205],[.385,.15+s*.0001,s*.205],.016)
    turned(w,'knop','brass',gilt,[[.045,.16],[.045,.17],[.018,.18],[.034,.205],[.020,.235],[0,.25]],{at:[0,0,0],n:w.detail(24,14,8)})
    moulded(w,'apron',black,ebony,[[T-.11,-.012],[T-.10,.010],[T-.03,.010],[T-.022,.030],[T-.010,.060],[T,.060]],[hx+.01,hz-.01])
    b.box('apron.line','brass',[0,T-.008,hz+.048],[bw+.13,.007,.008],{color:gilt,radius:.002})
    // Casket with raised landscapes in gold on black.
    moulded(w,'body',black,lacquer,[[T,.022],[T+.022,.022],[T+.034,.004],[R-.026,.004],[R-.018,.012],[R-.003,.012]],[hx,hz])
    border(w,b,'front.mount',[0,(T+R)/2+.004,hz+.006],[hx-.004,(R-T)/2-.040],.012,.008)
    const hills=(id,at,W,H,name,scale=1)=>{
      if (w.lod==='far') return
      const n=w.detail(48,20,4)
      for (let k=0;k<3;k++) w.sweep(id+'.hill.'+k,'brass',tone(w,k+60,[gilt,0xb98235,0xe0b45e]),path(n,t=>{
        const x=mix(-W,W,t),y=-H*.75+k*H*.42+H*.30*sin(t*7+k*2.1)*sin(t*PI)+H*.12*sin(t*19+k)
        return at(x,y)
      }),[.0012,.0028*scale],{n:4,normal:name,cap:false,wear:.1,dirt:0})
      // Pagodas and pines, a few strokes each.
      for (const [k,x] of [-.68,-.22,.30,.74].entries()) for (let j=0;j<3;j++) {
        const q=(.17-.045*j)*H*1.1,y=-H*.42+(k%2)*H*.25+j*H*.24
        w.sweep(id+'.roof.'+k+'.'+j,'brass',gilt,[at(x*W-q,y),at(x*W,y+H*.10),at(x*W+q,y)],[.0014,.0034*scale],{n:4,normal:name,cap:false,wear:.1,dirt:0})
        if (k%2) w.sweep(id+'.post.'+k+'.'+j,'brass',gilt,[at(x*W,y-H*.14),at(x*W,y+H*.10)],[.0012,.0016*scale],{n:4,normal:name,cap:false,wear:.1,dirt:0})
      }
    }
    hills('front',(x,y)=>[x,(T+R)/2+.004+y,hz+.005],hx-.05,(R-T)/2-.065,[0,0,1])
    for (const s of signs) {
      hills('side.'+s,(x,y)=>[s*(hx+.005),(T+R)/2+.004+y,x],hz-.05,(R-T)/2-.065,[1,0,0])
      // Fixed drop handles on both ends.
      b.box('handle.plate.'+s,'brass',[s*(hx+.007),.80,0],[.006,.05,.14],{color:gilt,radius:.002})
      w.sweep('handle.'+s,'brass',gilt,path(w.detail(16,9,5),t=>[s*(hx+.018+.012*sin(PI*t)),.805-.055*sin(PI*t),mix(-.055,.055,t)]),.0055,{n:w.detail(8,6,4)})
      for (const z of signs) for (const y of [T+.055,R-.055]) b.box('corner.'+s+'.'+z+'.'+y,'brass',[s*(hx-.016),y,z*(hz-.016)],[.045,.05,.045],{color:gilt,radius:.004})
    }
    b.box('lock','brass',[0,R-.052,hz+.009],[.085,.075,.007],{color:gilt,radius:.002})
    // Domed lid in the hinge frame. Its rear lower edge is the axis.
    w.rig='lid'
    const n=w.detail(24,12,6),arch=t=>{const a=PI*t;return [.030+.158*sin(a)**.8,hz-(hz+.010)*cos(a)]}
    for (const s of signs) beam(w,'lid.rim.x.'+s,[-hx-.012,.015,hz+s*(hz-.002)],[hx+.012,.015,hz+s*(hz-.002)],[.028,.030],{name:black,color:ebony,rough:0,cut:.003})
    for (const s of signs) beam(w,'lid.rim.z.'+s,[s*(hx-.002),.015,.012],[s*(hx-.002),.015,2*hz-.012],[.028,.030],{name:black,color:ebony,rough:0,cut:.003,side:[1,0,0]})
    w.skin('lid.dome',black,lacquer,n,1,(u,v)=>{const [y,z]=arch(u);return [mix(-hx-.008,hx+.008,v),y,z,v*3,u*2,1]},{wear:.08,dirt:.04})
    for (const s of signs) w.skin('lid.end.'+s,black,lacquer,n,1,(u,v)=>{const [y,z]=arch(u);return [s*(hx+.008),mix(.030,y,v),z,z/.28,y/.28,.95]},{reverse:s>0,wear:.08,dirt:.04})
    w.skin('lid.lining','cloth',wine,n,1,(u,v)=>{const [y,z]=arch(mix(.02,.98,u));return [mix(-hx+.006,hx-.006,v),y-.010,mix(hz,z,.97),v*3,u*2,.8]},{reverse:true})
    for (const s of signs) w.skin('lid.lining.'+s,'cloth',wine,n,1,(u,v)=>{const [y,z]=arch(mix(.02,.98,u));return [s*(hx-.006),mix(.030,y-.010,v),mix(hz,z,.97),z/.28,y/.28,.75]},{reverse:s<0})
    for (const [i,x] of [-hx+.02,-.16,.16,hx-.02].entries()) w.sweep('lid.band.'+i,'brass',gilt,path(n,t=>{const [y,z]=arch(t);return [x,y+.0015*sin(PI*t),z-.002*cos(PI*t)]}),[.013,.0022],{normal:[1,0,0],n:w.detail(6,5,4)})
    hills('lid',(x,y)=>{const a=PI*mix(.62,.86,(y+.09)/.18),[Y,Z]=arch(a/PI);return [x,Y+.002,Z+.002]},hx-.05,.075,[0,.7,.7])
    b.box('hasp','brass',[0,.004,2*hz+.013],[.032,.075,.006],{rig:'lid',color:gilt,radius:.002})
    w.rig='fixed'
  },
  marbleCommode(w,b,m) {
    const [bw,bd]=m.body,hx=bw/2,hz=bd/2,[y0,y1]=m.door,S=m.top-m.slab,f=.235
    for (const x of signs) for (const z of signs) bun(w,'foot.'+x+'.'+z,'brass',gilt,[x*.66,z*.20],.040,.055)
    moulded(w,'plinth',black,ebony,[[.05,.020],[.095,.020],[.105,.008],[.118,0],[.128,0]],[hx,hz])
    moulded(w,'frieze',black,ebony,[[y1+.002,0],[S-.032,0],[S-.024,.012],[S-.008,.022],[S,.022]],[hx,hz])
    b.box('plinth.line','brass',[0,.10,hz+.013],[bw+.032,.006,.008],{color:gilt,radius:.002})
    b.box('frieze.line','brass',[0,S-.016,hz+.016],[bw+.036,.008,.010],{color:gilt,radius:.002})
    for (const s of signs) scrolls(w,'frieze.inlay.'+s,[s*.36,(y1+S)/2-.014,hz+.0008],[.27,.028],{rows:1})
    medallion(w,'frieze.mask',[0,(y1+S)/2-.014,hz-.001],.034)
    // Carcass, set back behind the corner columns.
    for (const s of signs) {
      board(b,'side.'+s,[s*.625,(y0+y1)/2,-.008],[.05,y1-y0+.004,bd-.06])
      border(w,b,'side.panel.'+s,[s*.625,(y0+y1)/2,hz-.036],[.022,(y1-y0)/2-.01],.004,.004)
      for (const z of signs) column(w,'column.'+s+'.'+z,black,ebony,[s*(hx-.036),z*(hz-.036)],.126,y1+.004,.030,{flutes:0})
    }
    b.box('back','wood',[0,(y0+y1)/2,-hz+.03],[1.24,y1-y0+.004,.016],{color:tone(w,2,oak)})
    b.box('shelf.0','wood',[0,y0+.006,-.012],[1.22,.018,.42],{color:tone(w,3,oak)})
    b.box('shelf.1','wood',[0,.45,-.012],[1.20,.020,.40],{color:tone(w,4,oak)})
    veined(w,'slab',[.80,.30],S,m.top,0x25302a,0x9fb39a)
    // Doors carry framed panels of flowers in coloured stone.
    for (const [rig,s] of [['left',1],['right',-1]]) {
      w.rig=rig
      const cx=s*.2985,cy=(y0+y1)/2,hh=(y1-y0)/2-.004,z=.022
      b.box(rig+'.leaf',black,[cx,cy,.010],[.595,2*hh,.022],{rig,color:ebony,radius:.002})
      border(w,b,rig+'.mount',[cx,cy,z],[.262,hh-.035],.016,.010)
      border(w,b,rig+'.mount.inner',[cx,cy,z-.001],[.225,hh-.072],.006,.006)
      spray(w,rig+'.flowers',[cx,cy-.02,z-.0005],[.19,hh-.10],s)
      turned(w,rig+'.plate','brass',gilt,[[.017,z],[.015,z+.004],[.006,z+.005],[0,z+.003]],{at:[s*.565,.46,0],axis:'z',n:w.detail(18,10,6)})
      w.rig='fixed'
    }
  },
  inlaidTable(w,b,m) {
    const Y=m.top,H=m.slab,[cx,cz]=m.columns,stone=[0x8a4433,0x34466b,0xc0a068,0x4a6349,0xcfc6b0,0x5c2f38,0x7b8583]
    veined(w,'plinth',[.65,.37],0,.075,0xc08f4a,0x7a4d24,{cut:.012})
    for (const x of signs) for (const z of signs) column(w,'column.'+x+'.'+z,black,ebony,[x*cx,z*cz],.074,Y-H-.055,m.radius*.86)
    moulded(w,'frame',black,ebony,[[Y-H-.06,-.02],[Y-H-.05,0],[Y-H-.012,0],[Y-H-.006,.012],[Y-H,.012]],[.68,.38])
    b.box('frame.line','brass',[0,Y-H-.030,.381],[1.34,.014,.004],{color:gilt,radius:.001})
    veined(w,'slab',[.75,.45],Y-H,Y-.0012,0x17171a,0x3a3a40,{cut:.010})
    if (w.lod==='far') { block(w,'field','lacquer',0x8f7a5c,[[Y-.0014,.62,.32],[Y,.62,.32]],{cut:.002,wear:0,dirt:0});return }
    // Cut stones, flush with the slab to the eye.
    const flat=(id,color,x,z,hx,hz,t=.0006)=>block(w,id,'lacquer',color,[[Y-.0016,hx,hz,x,z],[Y-.0012+t,hx,hz,x,z]],{cut:Math.min(hx,hz)*.35,wear:0,dirt:0})
    const disc=(id,color,x,z,r,t=.0008,n=w.detail(28,14,8))=>turned(w,id,'lacquer',color,[[r,Y-.0014],[r,Y-.0012+t],[0,Y-.0012+t]],{at:[x,0,z],n,wear:0,dirt:0})
    for (const [i,[x,z,d]] of [[.70,.40,.006],[.60,.30,.004],[.585,.285,.004]].entries()) for (const s of signs) {
      flat('line.x.'+i+'.'+s,stone[4],0,s*z,x,d);flat('line.z.'+i+'.'+s,stone[4],s*x,0,d,z)
    }
    for (let i=0;i<18;i++) for (const s of signs) { flat('border.x.'+i+'.'+s,tone(w,i*3+s+80,stone),-.60+i*.0706,s*.35,.027,.030);if (i%2) disc('dot.x.'+i+'.'+s,tone(w,i+s+120,stone),-.60+i*.0706,s*.35,.013,.0012,w.detail(14,8,6)) }
    for (let i=0;i<8;i++) for (const s of signs) flat('border.z.'+i+'.'+s,tone(w,i*5+s+150,stone),s*.65,-.262+i*.075,.027,.030)
    for (const [i,[r,k]] of [[.235,4],[.225,1],[.175,4],[.168,5],[.10,2],[.092,0],[.045,4]].entries()) disc('centre.'+i,stone[k],0,0,r,.0006+i*.0002,w.detail(48,28,12))
    for (let i=0;i<12;i++) { const a=i*TAU/12;disc('petal.'+i,stone[i%3===0?3:i%3],.200*cos(a),.200*sin(a),.017,.0016,w.detail(14,8,6)) }
    for (const s of signs) for (const [i,[r,k]] of [[.125,4],[.118,3],[.075,4],[.069,0],[.030,2]].entries()) disc('side.'+s+'.'+i,stone[k],s*.41,0,r,.0006+i*.0002,w.detail(36,20,10))
    for (const s of signs) for (const q of signs) for (const [i,[r,k]] of [[.042,4],[.036,1],[.016,2]].entries()) disc('corner.'+s+'.'+q+'.'+i,stone[k],s*.25,q*.225,r,.0006+i*.0002,w.detail(22,12,8))
  },
  branchCandelabrum(w,b,m) {
    const C=m.cup,R=m.branch,n=w.detail(36,20,10),o={n,wear:.06,dirt:(x,y)=>.06+.2*Math.exp(-y/.05)}
    for (let i=0;i<3;i++) {
      const a=i*TAU/3,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      w.sweep('foot.'+i,'brass',gilt,curve([at(.02,.235),at(.075,.215),at(.125,.150),at(.165,.070),at(.205,.030),at(.245,.032),at(.262,.052),at(.250,.070),at(.236,.060)],w.detail(30,16,8)),t=>[.022*(1-.55*t),.015*(1-.5*t)],{n:w.detail(12,8,5),normal:[0,1,0]})
      turned(w,'pad.'+i,'brass',gilt,[[.026,0],[.026,.006],[.017,.016],[.010,.026]],{at:at(.235,0),n:w.detail(16,10,6)})
    }
    turned(w,'shaft','brass',gilt,soft(w,[[.050,.195],[.072,.215],[.080,.235],[.060,.262],[.034,.280],[.030,.300],[.050,.330],[.058,.370],[.040,.420],[.026,.445],[.034,.455],[.034,.470],[.024,.482]]),{...o,crisp:false})
    column(w,'column',black,ebony,[0,0],.475,1.12,.032,{flutes:10})
    turned(w,'vase','brass',gilt,soft(w,[[.030,1.115],[.046,1.13],[.046,1.142],[.022,1.160],[.030,1.185],[.060,1.225],[.066,1.27],[.050,1.31],[.030,1.33],[.040,1.345],[.040,1.36],[.018,1.38],[.016,1.46],[.030,1.50],[.034,1.53],[.020,1.56],[.026,1.585],[.012,1.61],[.020,1.635],[0,1.68]]),{...o,crisp:false})
    for (let i=0;i<4;i++) {
      const a=i*TAU/4+PI/2,at=(r,y)=>[r*sin(a),y,r*cos(a)],id='branch.'+i
      w.sweep(id,'brass',gilt,curve([at(.012,1.40),at(.080,1.355),at(.150,1.365),at(.205,1.430),at(R-.004,1.500),at(R,C-.055)],w.detail(24,12,5)),t=>.011-.004*t,{n:w.detail(10,7,4)})
      if (w.lod!=='far') w.sweep(id+'.curl','brass',gilt,path(w.detail(22,12,6),t=>{const q=mix(.045,.010,t),f=-.4-t*TAU*1.15;return at(.125+q*cos(f),1.44+q*sin(f))}),t=>.006-.003*t,{n:w.detail(8,5,4)})
      turned(w,id+'.cup','brass',gilt,[[.008,C-.065],[.018,C-.055],[.012,C-.045],[.044,C-.034],[.047,C-.030],[.014,C-.024],[.022,C-.010],[.020,C],[.012,C]],{at:at(R,0),n:w.detail(22,14,8),wear:.05})
      candle(w,id+'.candle',[R*sin(a),R*cos(a)],C-.012,m.candle+.012,.0115,m.wick)
    }
  },
  pillarCandlestick(w,b,m) {
    const C=m.cup,o={n:w.detail(32,18,9),wear:.05,dirt:.05}
    turned(w,'base','brass',silver,[[.082,0],[.085,.008],[.080,.016],[.060,.024],[.056,.034],[.032,.046],[.018,.060],[.022,.072],[.016,.082]],o)
    column(w,'column','brass',silver,[0,0],.080,.285,.0135,{flutes:8,trim:silver})
    turned(w,'cup','brass',silver,[[.012,.283],[.024,.300],[.026,.315],[.014,.328],[.040,.336],[.043,.340],[.016,.346],[.021,.354],[.020,C],[.012,C]],o)
    candle(w,'candle',[0,0],C-.01,m.candle+.01,.0115,m.wick)
    if (w.lod==='near') for (let i=0;i<16;i++) { const a=i*TAU/16;turned(w,'gadroon.'+i,'brass',silver,[[.007,0],[.005,.005],[0,.007]],{at:[.068*sin(a),.019,.068*cos(a)],n:8}) }
  },
  coveredJar(w,b,m) {
    // Blue painting under a clear glaze: rows of open flowers on a winding stem, between banded borders.
    const step=(a,b,x)=>Math.max(0,Math.min(1,(x-a)/(b-a)))
    const flower=(dx,dy,r,q)=>{
      const d=Math.hypot(dx,dy)/r,t=Math.atan2(dy,dx),edge=.72+.26*abs(cos(t*q/2))
      return d>edge+.06?0:d>edge-.10?1:d<.20?1:d<.30?.15:.34+.45*step(.6,1,abs(sin(t*q/2)))
    }
    const paint=rows=>(u,r,y)=>{
      let k=0
      for (const [y0,h,count,shift,q] of rows) {
        const e=(y-y0)/h
        if (abs(e)>1.35) continue
        const c=((u*count+shift)%1+1)%1-.5,i=Math.floor(u*count+shift),W=TAU*r/count
        k=Math.max(k,flower(c*W,y-y0-.12*h*(i%2?1:-1),h*.78,q))
        // Stem and paired leaves between the flowers.
        const g=y-y0-.42*h*sin((u*count+shift)*TAU)
        k=Math.max(k,.85*(1-step(.035*h,.10*h,abs(g))))
        for (const z of signs) k=Math.max(k,.75*(1-step(.6,1,Math.hypot((abs(c)-.5+.02)*W*2.2/h,(y-y0-z*.62*h)*2.6/h-.25*z))))
      }
      for (const [a,b,n] of [[.030,.062,18],[.398,.434,16],[.450,.468,24]]) if (y>a&&y<b) {
        const t=(y-a)/(b-a);k=Math.max(k,t<.12||t>.88?.95:abs(sin(u*PI*n))<t*.75?.6:.05)
      }
      return base.clone().lerp(ink,Math.min(1,k)*.94)
    }
    const base=new Color(0xe9ece8),ink=new Color(blue),n=w.detail(192,48,16),o={n,crisp:false,wear:0,dirt:.03}
    const fine=(points,k)=>{
      const out=[]
      for (let i=0;i<points.length-1;i++) for (let j=0;j<k;j++) out.push([0,1].map(c=>mix(points[i][c],points[i+1][c],j/k)))
      return [...out,points.at(-1)]
    }
    const k=w.detail(9,2,1)
    turned(w,'body','lacquer',0xe9ece8,fine([[.088,0],[.092,.012],[.090,.035],[.098,.075],[.118,.140],[.142,.215],[.157,.285],[.160,.325],[.150,.365],[.126,.395],[.098,.412],[.086,.424],[.085,m.rim]],k),{...o,own:paint([[.135,.060,6,0,8],[.262,.072,6,.5,10],[.352,.026,9,0,6]])})
    turned(w,'cover','lacquer',0xe9ece8,fine([[.084,m.rim-.002],[.102,m.rim],[.104,.448],[.100,.462],[.086,.480],[.060,.497],[.030,.507],[.014,.512]],k),{...o,own:paint([[.487,.020,7,.3,6]])})
    turned(w,'knob','brass',gilt,[[.013,.508],[.018,.514],[.009,.522],[.017,.538],[.013,.552],[0,.56]],{n:w.detail(20,12,7)})
    turned(w,'mount','brass',gilt,[[.090,0],[.100,0],[.101,.010],[.096,.020],[.092,.026]],{n:w.detail(40,24,14)})
  },
  tripodTorchere(w,b,m) {
    const C=m.cup,o={n:w.detail(34,20,10),wear:.06,dirt:(x,y)=>.06+.2*Math.exp(-y/.05),crisp:false}
    for (let i=0;i<3;i++) {
      const a=i*TAU/3,at=(r,y)=>[r*sin(a),y,r*cos(a)]
      w.sweep('foot.'+i,'brass',gilt,curve([at(.02,.330),at(.075,.325),at(.120,.255),at(.110,.170),at(.140,.090),at(.200,.040),at(.240,.045),at(.250,.075),at(.232,.092),at(.218,.078)],w.detail(34,18,9)),t=>[.026*(1-.55*t),.018*(1-.5*t)],{n:w.detail(12,8,5),normal:[0,1,0]})
      turned(w,'pad.'+i,'brass',gilt,[[.028,0],[.028,.006],[.018,.018],[.010,.036]],{at:at(.212,0),n:w.detail(16,10,6)})
      if (w.lod!=='far') w.sweep('scroll.'+i,'brass',gilt,path(w.detail(22,12,6),t=>{const q=mix(.040,.008,t),f=1.2+t*TAU*1.15;return at(.085+q*cos(f),.395+q*sin(f))}),t=>.008-.004*t,{n:w.detail(8,5,4)})
    }
    turned(w,'boss','brass',gilt,soft(w,[[.03,.14],[.055,.175],[.030,.21],[.045,.26],[.070,.31],[.060,.35],[.034,.38],[.028,.42]]),o)
    turned(w,'shaft','brass',gilt,soft(w,[[.026,.41],[.045,.44],[.036,.48],[.062,.56],[.070,.64],[.044,.74],[.028,.80],[.040,.83],[.028,.86],[.034,.96],[.040,1.05],[.028,1.12],[.022,1.15]]),o)
    turned(w,'capital','brass',gilt,soft(w,[[.022,1.14],[.044,1.17],[.030,1.20],[.050,1.25],[.075,1.30],[.105,1.325]]),o)
    turned(w,'dish','brass',gilt,[[.105,1.322],[.115,1.332],[.115,1.342],[.100,1.338],[.030,1.334],[.018,1.350],[.026,1.375],[.016,1.395],[.024,1.410],[.022,C],[.013,C]],{...o,crisp:true})
    candle(w,'candle',[0,0],C-.012,m.candle+.012,.0125,m.wick)
  },
  flutedStand(w,b,m) {
    const T=m.top
    moulded(w,'base',black,ebony,[[0,.02],[.055,.02],[.070,.006],[.082,0],[.092,0]],[.15,.15])
    b.box('base.line','brass',[0,.060,0],[.336,.006,.336],{color:gilt,radius:.002})
    column(w,'column',black,ebony,[0,0],.090,T-.075,m.radius,{flutes:16})
    moulded(w,'cap',black,ebony,[[T-.080,-.02],[T-.062,0],[T-.040,.012],[T-.026,.020],[T-.004,.020],[T,.016]],[.15,.15])
    b.box('cap.line','brass',[0,T-.046,0],[.320,.006,.320],{color:gilt,radius:.002})
  },
  buttressTable(w,b,m) {
    const Y=m.top,H=m.slab,q=m.trestle,wood='wood',tan=k=>tone(w,k,oak),stone=[0x8a4433,0x34466b,0xc0a068,0x4a6349,0xcfc6b0,0x5c2f38,0x7b8583]
    // Sledge feet, scrolled buttresses and a waisted post at either end, joined by a heavy rail.
    for (const s of signs) {
      const x=s*q
      block(w,'sledge.'+s,wood,tan(s+2),[[0,.085,.50,x],[.050,.085,.52,x],[.075,.070,.50,x],[.095,.060,.46,x]],{cut:.012,wear:.2})
      block(w,'post.'+s,wood,tan(s+4),[[.09,.060,.115,x],[.20,.060,.100,x],[.40,.055,.080,x],[.54,.060,.105,x],[.64,.065,.22,x],[Y-H-.10,.070,.34,x]],{cut:.01,wear:.2})
      for (const z of signs) {
        const at=(d,y,k=0)=>[x+k,y,z*d]
        w.sweep('buttress.'+s+'.'+z,wood,tan(s+z+9),curve([at(.10,.44),at(.17,.36),at(.24,.24),at(.34,.155),at(.43,.155),at(.465,.205),at(.430,.245),at(.395,.215)],w.detail(34,18,8)),t=>[.050,.030*(1.25-.7*t)],{n:w.detail(12,8,5),normal:[1,0,0],wear:.2})
        w.sweep('bracket.'+s+'.'+z,wood,tan(s+z+14),curve([at(.09,.50),at(.20,.575),at(.33,.655),at(.45,.665),at(.485,.625),at(.450,.595),at(.420,.620)],w.detail(30,16,8)),t=>[.048,.026*(1.3-.7*t)],{n:w.detail(12,8,5),normal:[1,0,0],wear:.2})
      }
    }
    beam(w,'rail',[-q,.30,0],[q,.30,0],[.15,.060],{side:[0,1,0],color:tan(20),key:20,cut:.012})
    beam(w,'rail.top',[-q,Y-H-.15,0],[q,Y-H-.15,0],[.10,.070],{side:[0,1,0],color:tan(21),key:21,cut:.012})
    if (w.lod!=='far') for (const z of signs) for (let i=0;i<7;i++) turned(w,'rosette.'+z+'.'+i,wood,tan(i+30),z>0?[[.042,.029],[.034,.042],[.018,.036],[0,.046]]:[[0,-.046],[.018,-.036],[.034,-.042],[.042,-.029]],{at:[(i-3)*.165,.30,0],axis:'z',n:w.detail(16,10,6)})
    moulded(w,'frame',wood,tan(24),[[Y-H-.105,-.03],[Y-H-.085,0],[Y-H-.030,0],[Y-H-.018,.02],[Y-H,.035]],[1.32,.635],[0,0],{wear:.2})
    if (w.lod==='near') for (const z of signs) for (let i=0;i<34;i++) b.box('dentil.'+z+'.'+i,wood,[-1.28+i*.0776,Y-H-.056,z*.638],[.036,.040,.012],{color:tan(i%3+40),radius:.002})
    for (const x of signs) for (const z of signs) turned(w,'drop.'+x+'.'+z,wood,tan(26),[[0,Y-H-.20],[.022,Y-H-.185],[.034,Y-H-.155],[.018,Y-H-.130],[.038,Y-H-.105],[.038,Y-H-.090]],{at:[x*1.24,0,z*.55],n:w.detail(18,12,7)})
    veined(w,'slab',[1.37,.685],Y-H,Y-.0014,0xb9ac93,0x6f5a49,{cut:.014})
    if (w.lod==='far') { block(w,'field',black,0x5f4f45,[[Y-.0016,1.22,.55],[Y,1.22,.55]],{cut:.002,wear:0,dirt:0});return }
    const flat=(id,color,x,z,hx,hz,t)=>block(w,id,black,color,[[Y-.0018,hx,hz,x,z],[Y-.0014+t,hx,hz,x,z]],{cut:Math.min(hx,hz,.09)*.35,wear:0,dirt:0})
    const oval=(id,color,x,z,rx,rz,t,n=w.detail(36,18,8))=>w.skin(id,black,color,n,1,(u,v)=>{const a=u*TAU;return [x+rx*v*sin(a),Y-.0014+t,z+rz*v*cos(a),x+v*u,z+v,1]},{centre:true,seam:true,reverse:true,wear:0,dirt:0})
    flat('ground',0x3b2f2c,0,0,1.27,.585,.0002)
    // Arabesque border: opposed leaves with stones between them.
    const leafs=(n,f)=>{ for (let i=0;i<n;i++) f(i,(i+.5)/n) }
    for (const s of signs) {
      leafs(16,(i,t)=>{ const x=mix(-1.22,1.22,t);oval('leaf.x.'+s+'.'+i,stone[i%2?2:4],x,s*.51,.062,.030,.0005);oval('gem.x.'+s+'.'+i,stone[[0,1,3,5][i%4]],x,s*.51,.030,.016,.0008,w.detail(18,10,6)) })
      leafs(6,(i,t)=>{ const z=mix(-.44,.44,t);oval('leaf.z.'+s+'.'+i,stone[i%2?2:4],s*1.195,z,.030,.058,.0005);oval('gem.z.'+s+'.'+i,stone[[0,1,3,5][(i+1)%4]],s*1.195,z,.016,.028,.0008,w.detail(18,10,6)) })
    }
    for (const [i,[x,z]] of [[1.115,.435],[1.10,.42]].entries()) flat('inner.'+i,[stone[2],0x4d3a33][i],0,0,x,z,.0004+i*.0002)
    // Onyx oval among parterres of jasper.
    for (const [i,[rx,rz,k]] of [[.50,.335,4],[.485,.320,0],[.42,.265,2],[.405,.250,6],[.30,.170,4]].entries()) oval('centre.'+i,stone[k],0,0,rx,rz,.0008+i*.0002,w.detail(56,30,12))
    for (const s of signs) for (const z of signs) for (const [i,[r,k]] of [[.145,4],[.135,s*z>0?3:5],[.075,2],[.060,1]].entries()) oval('parterre.'+s+'.'+z+'.'+i,stone[k],s*.80,z*.215,r*1.45,r,.0008+i*.0002)
    for (const s of signs) for (const [i,[r,k]] of [[.055,4],[.045,0]].entries()) oval('eye.'+s+'.'+i,stone[k],s*1.03,0,r,r*1.6,.0008+i*.0002)
  },
  mountedVase(w,b,m) {
    const ivory=0xe6d9b8,R=m.radius,n=w.detail(96,32,14),o={n:w.detail(36,20,10),wear:.05,dirt:.05}
    turned(w,'foot','brass',gilt,[[.105,0],[.110,.012],[.100,.024],[.070,.036],[.040,.060],[.030,.080],[.050,.095],[.034,.110],[.060,.135],[.100,.160],[.104,.172],[R,.178]],o)
    // Low relief of rounded figures all round the drum.
    w.skin('drum','lacquer',ivory,n,w.detail(28,9,2),(u,v)=>{
      const a=u*TAU,y=mix(.176,.362,v),k=w.lod==='far'?0:sin(9*a+1.5*sin(v*7))*sin(v*PI)*(.55+.45*sin(v*19+a*4)),r=R*(1+.09*k)
      return [r*sin(a),y,r*cos(a),u*2,v,.72+.32*k]
    },{seam:true,wear:.03,dirt:.05})
    turned(w,'rim','brass',gilt,[[R,.360],[.104,.366],[.120,.380],[.120,.392],[.108,m.rim],[.100,.412],[.060,.440],[.036,.452],[.030,.468],[.046,.480],[.026,.496],[.020,.510]],o)
    turned(w,'knob','brass',gilt,soft(w,[[.020,.508],[.034,.525],[.026,.548],[.012,.560],[.006,.572],[0,.58]]),{...o,crisp:false})
    for (const s of signs) w.sweep('handle.'+s,'brass',gilt,curve([[s*.088,.190,0],[s*.112,.215,0],[s*.108,.275,0],[s*.114,.335,0],[s*.100,.368,0]],w.detail(18,10,5)),.006,{n:w.detail(8,6,4)})
  },
  longStool(w,b,m) {
    const Y=m.seat,G=m.rail,hx=.60,hz=.23
    for (const x of signs) for (const z of signs) leg(w,'leg.'+x+'.'+z,[x*.54,z*.17],0,G+.004,.026,{joints:[G-.045],foot:.06})
    for (const s of signs) stretcher(w,'stretcher.'+s,[s*.54,.10,-.145],[s*.54,.10,.145],.013)
    stretcher(w,'stretcher.mid',[-.53,.10,0],[.53,.10,0],.013)
    moulded(w,'rail',black,ebony,[[G,-.02],[G+.008,-.008],[G+.050,-.008]],[hx,hz])
    // Padded seat: box sides, rolled edge, slightly crowned top.
    const n=w.detail(40,20,6),k=w.detail(18,10,4),rise=(u,v)=>.045*(1-abs(2*u-1)**5)*(1-abs(2*v-1)**4)
    block(w,'pad','cloth',wine,[[G+.050,hx-.004,hz-.004],[G+.085,hx,hz],[Y-.055,hx,hz],[Y-.045,hx-.006,hz-.006]],{cut:.02,wear:.1})
    w.skin('seat','cloth',wine,n,k,(u,v)=>[mix(-hx+.006,hx-.006,u),Y-.045+rise(u,v),mix(hz-.006,-hz+.006,v),u*2*hx/.28,v*2*hz/.28,.9+.12*rise(u,v)/.045],{wear:.12})
    for (const s of signs) {
      w.sweep('piping.x.'+s,'cloth',gilt,[[-hx+.01,Y-.048,s*(hz-.004)],[0,Y-.048,s*(hz-.004)],[hx-.01,Y-.048,s*(hz-.004)]],.005,{n:w.detail(8,6,4)})
      w.sweep('piping.z.'+s,'cloth',gilt,[[s*(hx-.004),Y-.048,-hz+.01],[s*(hx-.004),Y-.048,0],[s*(hx-.004),Y-.048,hz-.01]],.005,{n:w.detail(8,6,4)})
      if (w.lod==='near') for (let i=0;i<30;i++) turned(w,'nail.'+s+'.'+i,'brass',gilt,[[.007,s*(hz+.0002)],[0,s*(hz+.004)]],{at:[-hx+.03+i*(2*hx-.06)/29,G+.066,0],axis:'z',n:8,wear:0,dirt:0,...(s<0?{reverse:true}:{})})
    }
  },
}

/** Bunch of flowers in coloured stones, laid flat on a front. */
function spray(w,id,[x,y,z],[hw,hh],s) {
  if (w.lod==='far') return
  const petal=[0x9c4a3a,0x41587f,0xcdb274,0xd8d0bd,0x764154],leaf=[0x3f6b41,0x5b7f45],o={normal:[0,0,1],cap:false,n:w.detail(6,4,4),wear:0,dirt:0}
  const spots=[[0,.72,.20],[-.55,.42,.17],[.56,.48,.16],[-.30,.05,.19],[.34,-.02,.18],[-.72,-.12,.12],[.74,.02,.12],[-.05,.36,.15],[.02,-.34,.14]]
  for (const [i,[u,v,r]] of spots.entries()) {
    const cx=x+s*u*hw,cy=y+v*hh,R=r*hw*1.15,q=5+i%3
    w.sweep(id+'.stem.'+i,'lacquer',leaf[i%2],[[x,y-hh*.92,z],[mix(x,cx,.35),mix(y-hh*.92,cy,.5),z],[cx,cy,z]],[.0012,.0022],o)
    const side=u<0?-1:1
    w.sweep(id+'.leaf.'+i,'lacquer',leaf[(i+1)%2],path(5,t=>[mix(x,cx,.45)+side*s*t*R*1.3,mix(y-hh*.92,cy,.62)+R*.9*sin(t*2),z+.0002]),t=>[.0012,R*.24*sin(PI*Math.min(1,.1+.9*t))+.0004],o)
    for (let k=0;k<q;k++) {
      const a=k*TAU/q+i
      turned(w,id+'.petal.'+i+'.'+k,'lacquer',petal[i%5],[[R*.40,z+.0004],[R*.34,z+.0016],[0,z+.0020]],{at:[cx+R*.58*cos(a),cy+R*.58*sin(a),0],axis:'z',n:w.detail(10,6,4),wear:0,dirt:0})
    }
    turned(w,id+'.heart.'+i,'lacquer',petal[(i+2)%5],[[R*.26,z+.0012],[0,z+.0028]],{at:[cx,cy,0],axis:'z',n:w.detail(10,6,4),wear:0,dirt:0})
  }
  // Two-handled vase of lapis blue.
  w.sweep(id+'.vase','lacquer',blue,[[x,y-hh*.98,z],[x,y-hh*.90,z],[x,y-hh*.78,z],[x,y-hh*.62,z],[x,y-hh*.55,z]],t=>[.0024,hw*(t<.2?.16:t<.45?.12:t<.8?.24:.17)],o)
}

export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
