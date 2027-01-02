import { signs } from '../geometry.js'
import { TAU, mix, rnd, path, noise, limit } from '../skin.js'
import { crafted, beam, block, stone, turned, tone, oak, pine } from '../craft.js'

const {sin,cos,abs,PI}=Math,cast=0x5c5b57,black=0x3a3937,soot=0x0e0d0c,brass=0xb58f4a,nickel=0xa9a89f,china=0xf0ebdc,coal=0x1d1c1b

/** Convex outline in XY, counter-clockwise from the front, drawn through rows of [z, inset]. */
function plate(w,id,name,color,outline,rows,o={}) {
  const n=outline.length,cx=outline.reduce((s,p)=>s+p[0],0)/n,cy=outline.reduce((s,p)=>s+p[1],0)/n
  const at=(k,q)=>{const [x,y]=outline[k%n],d=Math.hypot(x-cx,y-cy);return [cx+(x-cx)*(1-q/d),cy+(y-cy)*(1-q/d)]}
  const crisp=rows.flatMap((r,i)=>i&&i<rows.length-1?[r,r]:[r])
  w.skin(id,name,color,2*n-1,crisp.length-1,(u,v,i,j)=>{const [z,q]=crisp[j],k=(i>>1)+(i&1),p=at(k,q);return [...p,z,k/n*6,z/.28,1-4*q]},o)
  for (const e of [0,1]) {
    const [z,q]=rows[e?rows.length-1:0]
    w.skin(id+(e?'.front':'.rear'),name,color,n,1,(u,v,i)=>{const p=at(i,q);return [mix(cx,p[0],v),mix(cy,p[1],v),z,p[0]*v/.28,p[1]*v/.28,1]},{centre:true,seam:true,reverse:e===1,...o})
  }
}
const oblong=(x0,y0,x1,y1,c=.012)=>[[x0+c,y0],[x1-c,y0],[x1,y0+c],[x1,y1-c],[x1-c,y1],[x0+c,y1],[x0,y1-c],[x0,y0+c]]
/** Straight round bar. */
const bar=(w,id,a,b,r,color,name='steel')=>w.sweep(id,name,color,[a,b],r,{n:w.detail(12,8,6)})
/** Cast door with a raised panel, two hinge straps and a coiled handle, lower left corner at the origin of its rig. */
function door(w,id,x0,y0,x1,y1,z,color=cast) {
  plate(w,id+'.leaf','steel',color,oblong(x0,y0,x1,y1),[[z,0],[z+.014,0],[z+.02,.008]])
  if (w.lod!=='far') plate(w,id+'.panel','steel',color,oblong(x0+.045,y0+.04,x1-.045,y1-.04),[[z+.02,0],[z+.026,.006]])
}

const emitters={
  sectionalBoiler(w,b,m) {
    const W=m.width/2,back=-m.front,top=n=>path(n,t=>[W*cos(PI*t),m.shoulder+(m.top-m.shoulder)*sin(PI*t)]),shape=g=>[[-W-g,.14],[W+g,.14],...top(w.detail(16,12,8)).map(([x,y])=>[x*(1+g/W),y+g*.6])]
    block(w,'base','clay',0x6d665c,[[0,.44,.66],[.12,.44,.66],[.14,.43,.65]],{cut:.006})
    const rows=[]
    for (let i=0;i<m.sections;i++) {
      const z=back+i*m.pitch
      if (w.lod==='far') {if (!i) rows.push([z,0]);if (i===m.sections-1) rows.push([z+m.pitch,0])}
      else rows.push([z,.016],[z+.014,0],[z+m.pitch-.014,0],[z+m.pitch,.016])
    }
    plate(w,'sections','steel',cast,shape(0),rows)
    const z=m.front
    plate(w,'front','steel',black,shape(.025),[[z-.03,0],[z-.008,0],[z,.008]])
    plate(w,'rear','steel',black,shape(.02),[[back-.03,0],[back,0]])
    // Tie rods hold the sections together.
    for (const s of signs) for (const y of [.30,.92]) bar(w,'tie.'+s+'.'+y,[s*(W+.03),y,back-.05],[s*(W+.03),y,z+.03],.011,0x5b5750)
    const [dw,dh]=m.door,y=m.doorAt
    b.box('mouth','steel',[0,y,z+.004],[dw-.05,dh-.05,.012],{color:soot,radius:.002})
    if (w.lod!=='far') for (let i=0;i<9;i++) stone(w,'ember.'+i,[(i-4)*.030,y-.075+.012*(i%3),z+.010],[.022,.02,.010],{name:'clay',color:i%3?0x9c3a16:0x3a1a10,key:i,n:6,floor:0})
    door(w,'ash',-.21,.20,.21,.43,z)
    for (const s of signs) turned(w,'ash.knob.'+s,'brass',brass,[[0,0],[.012,0],[.012,.02],[.02,.03],[0,.04]],{at:[s*.12,.33,z+.02],axis:'z',n:w.detail(16,10,6)})
    w.rig='door'
    door(w,'fire',0,-dh/2,dw,dh/2,-.022)
    for (const q of signs) beam(w,'strap.'+q,[-.01,q*.08,.004],[dw*.72,q*.08,.004],[.028,.012],{side:[0,1,0],name:'steel',color:0x55524b,rough:0,cut:.002})
    w.sweep('grip','steel',0x77746b,[[dw-.03,-.045,.0],[dw-.03,-.04,.045],[dw-.03,.04,.045],[dw-.03,.045,0]],.008,{n:w.detail(10,7,5)})
    w.rig='fixed'
    // Flow above, returns at the side, flue behind.
    const o={n:w.detail(24,16,10)}
    w.sweep('header','steel',0x7d3b2c,[[0,1.42,-.52],[0,1.42,.34]],.062,{n:w.detail(20,14,10)})
    for (const at of [-.46,-.10,.26]) turned(w,'riser.'+at,'steel',cast,[[.07,1.24],[.07,1.32],[.045,1.33],[.045,1.40]],{at:[0,0,at],...o})
    turned(w,'flow','steel',0x7d3b2c,[[.055,1.42],[.055,1.62],[.095,1.62],[.095,1.66],[0,1.66]],{at:[0,0,-.30],...o})
    for (const s of signs) turned(w,'return.'+s,'steel',0x34506b,s>0?[[.05,.36],[.05,.42],[.075,.42],[.075,.45],[0,.45]]:[[0,-.45],[.075,-.45],[.075,-.42],[.05,-.42],[.05,-.36]],{at:[0,.28,-.44],axis:'x',...o})
    turned(w,'flue','steel',black,[[0,-.81],[.13,-.81],[.13,back-.02]],{at:[0,.62,0],axis:'z',n:w.detail(32,20,12)})
    // Thermometer and altitude gauge.
    for (const s of signs) {
      const at=[s*.15,1.08,z]
      turned(w,'gauge.'+s,'brass',brass,[[.066,0],[.066,.03],[.058,.036],[.054,.03]],{at,axis:'z',n:w.detail(32,20,12)})
      turned(w,'dial.'+s,'enamel',china,[[.056,.030],[0,.030]],{at,axis:'z',n:w.detail(32,20,12),wear:0,dirt:0})
      if (w.lod!=='far') {
        for (let i=0;i<11;i++) {const a=mix(-2.2,2.2,i/10),p=r=>[at[0]+r*sin(a),at[1]+r*cos(a),z+.0315];beam(w,'tick.'+s+'.'+i,p(.040),p(.050),[.003,.001],{side:[cos(a),-sin(a),0],name:'paint',color:black,rough:0,cut:0,wear:0,dirt:0})}
        const a=-.7*s;beam(w,'needle.'+s,[at[0]-.012*sin(a),at[1]-.012*cos(a),z+.033],[at[0]+.040*sin(a),at[1]+.040*cos(a),z+.033],[.006,.0015],{side:[cos(a),-sin(a),0],name:'paint',color:black,rough:0,cut:0,taper:.3,wear:0,dirt:0})
      }
    }
  },
  kitchenRange(w,b,m) {
    const L=m.length/2,D=m.depth/2,F=m.front,H=m.plate
    block(w,'plinth','steel',black,[[0,L-.05,D-.06],[.10,L-.05,D-.06]],{cut:.004})
    block(w,'body','lacquer',china,[[.10,L-.02,D-.01],[H-.05,L-.02,D-.01]],{cut:.012,wear:.12})
    block(w,'plate','steel',0x4a4946,[[H-.05,L,D+.02],[H-.006,L,D+.02],[H,L-.006,D+.014]],{cut:.02,wear:.35})
    for (const y of [.115,H-.075]) block(w,'band.'+y,'steel',cast,[[y-.015,L-.01,D],[y+.015,L-.01,D]],{cut:.012})
    // Lids with removable rings over the fire.
    for (const [i,[x,z,r]] of [[-.62,-.18,.16],[-.62,.20,.12],[-.10,-.16,.18],[-.10,.22,.13],[.32,-.16,.14],[.32,.20,.14]].entries()) for (const [j,q] of (w.lod==='far'?[1]:[1,.68,.36]).entries()) turned(w,'ring.'+i+'.'+j,'steel',j%2?0x2a2928:0x3f3d3a,[[r*q,H],[r*q-.004,H+.004+j*.0006],[0,H+.004+j*.0006]],{at:[x,0,z],n:w.detail(36,20,10),wear:.35})
    // Covered hot water cistern at the right end.
    block(w,'cistern','steel',0x8d5a3a,[[H,.17,.30,.80,0],[H+.012,.17,.30,.80,0],[H+.018,.16,.29,.80,0]],{cut:.02})
    b.box('cistern.grip','brass',[.80,H+.030,0],[.12,.012,.018],{color:brass,radius:.004})
    // Guard rail on every side.
    const rx=L+.085,rz=D+.085,ry=H-.03,corner=(x,z,a)=>path(w.detail(5,3,2),t=>[x+.06*sin(a+t*PI/2),ry,z+.06*cos(a+t*PI/2)]),loop=[...corner(rx-.06,rz-.06,0),...corner(rx-.06,-rz+.06,PI/2),...corner(-rx+.06,-rz+.06,PI),...corner(-rx+.06,rz-.06,PI*1.5)]
    w.sweep('rail','brass',brass,[...loop,loop[0]],.014,{closed:true,n:w.detail(12,8,6),wear:.3})
    for (const s of signs) {for (const [i,x] of [-.9,-.3,.3,.9].entries()) bar(w,'stay.'+s+'.'+i,[x,ry,s*(D+.01)],[x,ry,s*rz],.008,brass,'brass');bar(w,'stay.end.'+s,[s*(L-.01),ry,0],[s*rx,ry,0],.008,brass,'brass')}
    const [ow,oh]=m.oven,y0=m.sill
    const leaf=(id,x0,yy0,x1,y1,z)=>{door(w,id,x0,yy0,x1,y1,z,black);const c=(x0+x1)/2;w.sweep(id+'.grip','brass',brass,[[c-.09,y1-.055,z+.02],[c-.085,y1-.05,z+.055],[c+.085,y1-.05,z+.055],[c+.09,y1-.055,z+.02]],.008,{n:w.detail(10,7,5)})}
    b.box('oven.dark','steel',[m.ovens[0],y0+oh/2+.01,F-.006],[ow-.04,oh-.02,.014],{color:soot,radius:.001})
    leaf('oven.right',m.ovens[1]-ow/2,y0,m.ovens[1]+ow/2,y0+oh,F-.005)
    leaf('fire',-.20,.47,.20,y0+oh,F-.005); leaf('ash',-.20,y0,.20,.43,F-.005)
    w.rig='oven'; leaf('oven.left',-ow/2,-.01,ow/2,oh-.01,.002); w.rig='fixed'
  },
  rangeHood(w,b,m) {
    const [X,D]=m.rim,[nx,nz]=m.neck,S=m.skirt,H=m.shoulder,zinc=tone(w,1,[0x8d9190,0x9a9c97,0x83888a])
    // Concave sides run from the skirt to the neck; the lining follows on the inside.
    const n=w.detail(10,6,2),rows=g=>[[0,X-g,D-g],[S,X-g,D-g],...path(n,t=>{const q=1-(1-t)**1.7;return [mix(S,H,t),mix(X,nx,q)-g,mix(D,nz,q)-g]}).slice(1)]
    const wall=(id,color,list,flip,o={})=>w.skin(id,'zinc',color,7,2*list.length-3,(u,v,i,j)=>{const [y,x,z]=list[(j+1)>>1],k=(i+1)>>1,[p,q]=[[x,-z],[x,z],[-x,z],[-x,-z],[x,-z]][k];return [p,y,q,(k%2?p:q)/.28,y/.28,1]},{reverse:!flip,wear:.12,...o})
    wall('skin',zinc,rows(0),false);wall('lining',0x6c6e6b,rows(.006),true,{dirt:.35})
    // Flanged rim, riveted seams and a gutter for the condensate.
    const ring=(x,z,y)=>[[-x,y,-z],[x,y,-z],[x,y,z],[-x,y,z],[-x,y,-z]]
    for (const [id,y,r] of [['rim',.014,[.014,.010]],['seam',S,[.011,.007]]]) for (const [k,p] of ring(X,D,y).slice(0,4).entries()) beam(w,id+'.'+k,p,ring(X,D,y)[k+1],[2*r[0],2*r[1]],{side:[0,1,0],name:'steel',color:id==='rim'?cast:zinc,rough:0,cut:.003})
    for (const s of signs) {beam(w,'gutter.z'+s,[-X+.01,.018,s*(D-.030)],[X-.01,.018,s*(D-.030)],[.05,.006],{side:[0,0,1],name:'zinc',color:zinc,rough:0});beam(w,'gutter.x'+s,[s*(X-.030),.018,-D+.01],[s*(X-.030),.018,D-.01],[.05,.006],{side:[1,0,0],name:'zinc',color:zinc,rough:0})}
    if (w.lod==='near') for (const s of signs) for (let i=0;i<17;i++) turned(w,'rivet.'+s+'.'+i,'steel',cast,s>0?[[.008,.007],[.005,.012],[0,.013]]:[[0,-.013],[.005,-.012],[.008,-.007]],{at:[(i-8)*.145,S,s*D],axis:'z',n:6})
    for (const [k,sx] of [-.42,.42].entries()) for (const s of signs) {const l=rows(-.004).slice(1);w.sweep('rib.'+k+'.'+s,'steel',zinc,l.map(([y,x,z])=>[sx*mix(1,nx/X*1.2,limit((y-S)/(H-S))),y,s*z]),[.012,.006],{normal:[1,0,0],n:4})}
    // Each octant must end on a vertex so the crown meets all four corners.
    const count=w.detail(32,24,16)
    turned(w,'collar','steel',cast,[[m.pipe+.05,H-.004],[m.pipe+.05,H+.012],[m.pipe+.012,H+.020],[m.pipe+.012,H+.05],[m.pipe,H+.055]],{n:count})
    // Close the transition around the flue, leaving the throat open.
    w.skin('crown','zinc',zinc,count,1,(u,v)=>{
      const a=u*TAU,c=cos(a),s=sin(a),q=Math.max(abs(c),abs(s))
      const x=c*mix(m.pipe,nx/q,v),z=s*mix(m.pipe,nz/q,v)
      return [x,H,z,x/.28,z/.28,1]
    },{seam:true})
    turned(w,'pipe','zinc',zinc,[[m.pipe,H],[m.pipe,m.top],[m.pipe-.005,m.top],[m.pipe-.005,H]],{n:count})
    for (const y of [m.top-.02]) turned(w,'pipe.ring.'+y,'steel',cast,[[m.pipe,y-.018],[m.pipe+.012,y-.014],[m.pipe+.012,y+.014],[m.pipe,y+.018]],{n:count})
    // Rolled standing seams on the two short faces.
    for (const s of signs) for (const t of signs) {
      const pts=rows(-.004).slice(1).map(([y,x,z])=>[x*s,y,z*t*.58])
      w.sweep('fold.'+s+'.'+t,'steel',cast,pts,[.009,.006],{normal:[0,0,1],n:6})
    }
    // Removable inclined baffles over the grease trough.
    for (let i=-12;i<=12;i++) {
      const x=i*.094
      beam(w,'baffle.'+i,[x,.063,-D+.038],[x,.063,D-.038],[.084,.009],{
        side:[1,.46,0],name:'zinc',color:zinc,rough:0,cut:.003})
    }
    for (const s of signs) {
      beam(w,'support.'+s,[-X+.02,.034,s*.48],[X-.02,.034,s*.48],[.035,.023],
        {side:[0,0,1],name:'steel',color:cast,rough:0})
      // Riveted lifting handles on each side of the folded skirt.
      for (const t of signs) {
        const x=t*.75
        w.sweep('handle.'+s+'.'+t,'steel',cast,[[x-.10,.06,s*D],[x-.085,.06,s*(D+.009)],
          [x+.085,.06,s*(D+.009)],[x+.10,.06,s*D]],.004,{n:w.detail(10,8,5),wear:.55})
      }
    }
    // Damper key and the four hanging rods.
    bar(w,'damper.stem',[m.pipe-.01,m.top-.05,0],[m.pipe+.07,m.top-.05,0],.006,cast);b.box('damper.key','brass',[m.pipe+.075,m.top-.05,0],[.008,.024,.09],{color:brass,radius:.003})
    for (const i of signs) for (const j of signs) {const x=i*m.rods[0],z=j*m.rods[1],id=i+'.'+j,t=1-(1-limit(Math.min((X-m.rods[0])/(X-nx),(D-m.rods[1])/(D-nz))))**(1/1.7),y=mix(S,H,t);bar(w,'rod.'+id,[x,y-.01,z],[x,m.top,z],.007,cast);turned(w,'eye.'+id,'steel',cast,[[.03,y-.02],[.03,y+.012],[.010,y+.024]],{at:[x,0,z],n:w.detail(12,8,6)})}
  },
  stoneSink(w,b,m) {
    const L=m.length/2,D=m.depth/2,z=.03,R=m.rim,t=m.wall,stoneTone=0x9a948a,o={name:'clay',color:stoneTone,rough:.0012,cut:.012,wear:.3}
    for (const s of signs) for (let i=0;i<8;i++) {const y=i*.0775,split=i%2;for (const [j,[a,c]] of (split?[[-.20,.02],[.02,.24]]:[[-.20,-.08],[-.08,.14],[.14,.24]]).entries()) block(w,'brick.'+s+'.'+i+'.'+j,'clay',tone(w,i*7+j+(s>0?90:40),[0x8d4c38,0x7c4131,0x9a5a43]),[[y,.115,(c-a)/2-.004,s*.44,(a+c)/2],[y+.0715,.115,(c-a)/2-.004,s*.44,(a+c)/2]],{cut:.003});block(w,'joint.'+s+'.'+i,'clay',0x8f897d,[[y,.110,.212,s*.44,.02],[y+.0775,.110,.212,s*.44,.02]],{cut:0})}
    const y0=.62,floor=R-m.bowl
    block(w,'bed','clay',stoneTone,[[y0,L-.012,D-.012,0,z],[y0+.012,L,D,0,z],[floor,L,D,0,z]],{cut:.02})
    const y=(floor+R)/2,h=R-floor
    for (const s of signs) {
      beam(w,'long.'+s,[-L,y,z+s*(D-t/2)],[L,y,z+s*(D-t/2)],[t,h],{...o,key:s+3})
      beam(w,'short.'+s,[s*(L-t/2),y,z-D+t-.004],[s*(L-t/2),y,z+D-t+.004],[t,h],{...o,side:[1,0,0],key:s+7})
    }
    turned(w,'drain','brass',0x8a7446,[[.032,floor],[.030,floor+.003],[.012,floor+.001],[0,floor+.001]],{at:[.32,0,z],n:w.detail(24,16,8)})
    turned(w,'waste','steel',0x77756f,[[0,.10],[.026,.10],[.026,y0+.01]],{at:[.27,0,z],n:w.detail(16,10,6)})
    // Slab against the wall with the supply pipe and a cross-handled tap.
    beam(w,'slab',[-L,1.09,-.275],[L,1.09,-.275],[.05,.50],{...o,key:15})
    const [sx,sy,sz]=m.spout
    w.sweep('tap','brass',brass,[[sx,sy+.09,-.25],[sx,sy+.095,-.20],[sx,sy+.095,-.12],[sx,sy+.08,-.075],[sx,sy+.045,sz],[sx,sy,sz]],.015,{n:w.detail(14,9,6)})
    turned(w,'escutcheon','brass',brass,[[.036,-.25],[.036,-.243],[.016,-.232]],{at:[sx,sy+.09,0],axis:'z',n:w.detail(24,16,8)})
    turned(w,'spindle','brass',brass,[[.020,sy+.09],[.022,sy+.115],[.010,sy+.12],[.010,sy+.15],[0,sy+.152]],{at:[sx,0,-.18],n:w.detail(16,10,6)})
    for (const [i,d] of [[1,0],[0,1]].entries()) bar(w,'cross.'+i,[sx-d[0]*.04,sy+.142,-.18-d[1]*.04],[sx+d[0]*.04,sy+.142,-.18+d[1]*.04],.0065,brass,'brass')
  },
  beerFont(w,b,m) {
    const o={n:w.detail(40,24,14),wear:.15,dirt:.05},A=m.arm
    // Drip tray with a slotted grate.
    block(w,'tray','brass',nickel,[[0,.215,.115,0,.03],[.004,.22,.12,0,.03],[.026,.22,.12,0,.03],[.026,.21,.11,0,.03],[.012,.205,.105,0,.03]],{cut:.02,wear:.15})
    if (w.lod!=='far') for (let i=0;i<13;i++) beam(w,'slot.'+i,[-.20,.025,-.066+i*.0155],[.20,.025,-.066+i*.0155],[.007,.005],{name:'brass',color:nickel,rough:0,cut:.001,wear:.15})
    turned(w,'column','brass',nickel,[[.075,.026],[.075,.04],[.052,.055],[.040,.085],[.036,.16],[.040,.27],[.055,.33],[.066,.345],[.066,.375],[.050,.40],[.050,.47],[.066,.485],[.066,.505],[.045,.53],[.030,.56],[.014,.585],[.014,.60]],{at:[0,0,-.02],...o})
    turned(w,'collar','lacquer',china,[[.0415,.12],[.0425,.13],[.0435,.23],[.0425,.24]],{at:[0,0,-.02],...o,wear:0,dirt:0})
    turned(w,'finial','brass',brass,[[0,.592],[.018,.598],[.030,.615],[.034,.63],[.030,.648],[.016,.660],[0,.665]],{at:[0,0,-.02],...o,crisp:false})
    w.sweep('arm','brass',nickel,[[-.155,A,-.02],[.155,A,-.02]],.024,{n:w.detail(18,12,8),wear:.15,dirt:.05})
    for (const [i,x] of m.taps.entries()) {
      const s=i?1:-1,z=m.reach
      turned(w,'cap.'+i,'brass',brass,s>0?[[.029,.140],[.029,.158],[.018,.166],[0,.168]]:[[0,-.168],[.018,-.166],[.029,-.158],[.029,-.140]],{at:[0,A,-.02],axis:'x',...o})
      w.sweep('tap.'+i,'brass',nickel,[[x,A,-.02],[x,A,.05],[x,A-.004,z-.022],[x,A-.022,z-.004],[x,A-.05,z],[x,m.spout,z]],t=>mix(.018,.010,t),{n:w.detail(16,10,6),wear:.15,dirt:.05})
      turned(w,'plug.'+i,'brass',brass,[[.020,A-.02],[.022,A],[.018,A+.026],[0,A+.03]],{at:[x,0,z-.02],...o})
      if (i) w.rig='lever'
      const at=i?[0,0,0]:[x,A+.035,z-.02]
      turned(w,'lever.'+i,'brass',nickel,[[0,-.012],[.008,-.012],[.006,.05]],{at,n:w.detail(14,10,6)})
      turned(w,'grip.'+i,'enamel',0x20201f,[[.008,.045],[.014,.052],[.012,.075],[.016,.10],[.018,.125],[.012,.142],[0,.146]],{at,n:w.detail(20,14,8),crisp:false})
      w.rig='fixed'
    }
  },
  bottleRack(w,b,m) {
    const X=.62,D=m.depth/2,n=w.detail(14,9,6),glass=[0x26331f,0x2f3f24,0x3a2a18]
    for (const x of signs) for (const s of signs) beam(w,'post.'+x+'.'+s,[x*X,0,s*(D-.01)],[x*X,1.62,s*(D-.01)],[.05,.045],{side:[1,0,0],color:tone(w,x+s*3+9,oak),key:x+s*3+9})
    for (const x of signs) for (const y of [.09,1.585]) beam(w,'tie.'+x+'.'+y,[x*X,y,-D+.03],[x*X,y,D-.03],[.03,.05],{side:[1,0,0],color:tone(w,x+y*7+20,oak),key:x+20})
    for (let r=0;r<m.rows;r++) {
      const y=m.first+r*m.rise
      // Two rails carry each row at the shoulder and at the heel.
      for (const [k,z] of [[0,-.10],[1,.06]]) beam(w,'rail.'+r+'.'+k,[-X-.02,y-.048,z],[X+.02,y-.048,z],[.045,.022],{color:tone(w,r*2+k+30,pine),key:r*2+k+30,rough:.0005})
      for (let c=0;c<m.columns;c++) {
        const k=r*m.columns+c,x=(c-(m.columns-1)/2)*m.pitch,q=.004*(rnd(w.seed,k)-.5),e=.012*(rnd(w.seed,k+300)-.5)
        turned(w,'bottle.'+k,'glass',tone(w,k+60,glass),[[0,-.140],[.030,-.143],[.037,-.136],[.037,.030],[.030,.062],[.0155,.085],[.0140,.140],[.0162,.142],[.0162,.152],[0,.152]],{at:[x+q,y,e],axis:'z',n,crisp:false,wear:.05,dirt:.35})
        if (w.lod==='near') turned(w,'cork.'+k,'wood',k%5?0x7a2a22:0xb99a6c,[[.0172,.118],[.0172,.1545],[0,.1545]],{at:[x+q,y,e],axis:'z',n:10,wear:.05,dirt:.2})
      }
    }
    beam(w,'top',[-.65,1.609,0],[.65,1.609,0],[.36,.022],{color:tone(w,50,pine),key:50,wear:.3})
  },
  coalHeap(w,b,m) {
    const [A,B]=m.radius,H=m.height,S=m.lump
    // Height over the plan: a tipped cone with a soft crown and a ragged toe.
    const rim=a=>1+.05*sin(3*a+1)+.035*sin(7*a+2),lift=(q,a)=>{const h=1-limit(q);return H*(h<.75?h:.75+.25*(1-(1-(h-.75)/.25)**2)*.62)/.905*(1+.10*sin(2*a+1)*q)*(1-.10*limit(1-abs(q-.45)/.4))}
    const at=(q,a)=>[A*q*rim(a)*cos(a),lift(q,a),-B*q*rim(a)*sin(a)]
    w.skin('bed','earth',coal,w.detail(48,30,20),w.detail(18,11,7),(u,v)=>{const a=u*TAU,q=1-v,p=at(q,a);return [p[0],Math.max(0,p[1]-.02),p[2],p[0]/.28,p[2]/.28,.7+.5*noise(u*9,v*5,9,5,w.seed)]},{seam:true,wear:0,dirt:.1})
    const count=w.detail(900,420,170)
    for (let i=0;i<count;i++) {
      const e=k=>rnd(w.seed,i*7+k),edge=i<16,a=edge?i/16*TAU:e(0)*TAU,q=i===16?0:edge?.985:Math.sqrt(e(1))*.98,p=at(q,a),r=S*(edge?.9:i===16?.7:.42+.75*e(2)**2)*(w.lod==='far'?1.15:1)
      const y=edge?.03:Math.max(r*.45,p[1]+r*.15)
      stone(w,'lump.'+i,[p[0],y,p[2]],[r,r*(.62+.25*e(3)),r*(.7+.3*e(4))],{name:'earth',color:[0x161616,0x222120,0x2c2b2a][Math.floor(e(5)*3)],key:i%97,turn:e(6)*TAU,edge:.55,rough:.16,n:6,wear:0,dirt:.05})
    }
  },
  noticeStand(w,b,m) {
    const o={n:w.detail(28,18,10)},[fw,fh]=m.frame,[sw,sh]=m.sign,wood=[0x4a2f1e,0x54371f]
    turned(w,'base','steel',cast,[[.45,0],[.45,.05],[.42,.07],[.20,.12],[.11,.18],[.07,.30],[.05,.36],[.05,.40],[.036,.42]],{...o,n:w.detail(40,24,16)})
    turned(w,'post','steel',cast,[[.032,.41],[.032,2.30]],o)
    for (const y of [m.sill+.05,m.sill+fh-.05]) turned(w,'ring.'+y,'steel',cast,[[.032,y-.02],[.046,y-.016],[.046,y+.016],[.032,y+.02]],o)
    for (let i=0;i<4;i++) {
      const a=(i+.5)*PI/2,d=[sin(a),0,cos(a)],p=(r,y)=>[r*d[0],y,r*d[2]],r0=m.gap,r1=m.gap+fw,y0=m.sill,y1=m.sill+fh,k=i*4+1,f={side:[d[2],0,-d[0]],rough:.0004,cut:.004}
      for (const y of [y0,y1]) beam(w,'rail.'+i+'.'+y,p(r0,y+(y>y0?-.02:.02)),p(r1,y+(y>y0?-.02:.02)),[.032,.04],{...f,color:tone(w,k,wood),key:k})
      for (const r of [r0,r1]) beam(w,'stile.'+i+'.'+r,p(r+(r>r0?-.02:.02),y0+.04),p(r+(r>r0?-.02:.02),y1-.04),[.032,.04],{...f,color:tone(w,k+1,wood),key:k+1})
      for (const y of [m.sill+.05,m.sill+fh-.05]) bar(w,'arm.'+i+'.'+y,p(.03,y),p(r0+.01,y),.009,cast)
      const c=p((r0+r1)/2,(y0+y1)/2)
      b.box('sheet.'+i,'paper',c,[fw-.07,fh-.07,.010],{color:0xeee8d6,rot:[0,a-PI/2,0],radius:0})
    }
    b.box('sign','lacquer',[0,2.41,0],[sw-.05,sh-.05,.030],{color:china,radius:.002})
    for (const s of signs) {
      beam(w,'sign.rail.'+s,[-sw/2,2.41+s*(sh/2-.0175),0],[sw/2,2.41+s*(sh/2-.0175),0],[.045,.035],{color:tone(w,30+s,wood),key:30+s,rough:.0004})
      beam(w,'sign.stile.'+s,[s*(sw/2-.0175),2.41-sh/2+.034,0],[s*(sw/2-.0175),2.41+sh/2-.034,0],[.045,.035],{color:tone(w,35+s,wood),key:35+s,rough:.0004})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
