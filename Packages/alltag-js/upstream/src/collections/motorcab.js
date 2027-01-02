import { signs } from '../geometry.js'
import { TAU, mix, path, curve, limit } from '../skin.js'
import { crafted, beam, block, turned, tone, oak } from '../craft.js'

const {sin,cos,abs,PI,sqrt,max}=Math,brass=0xb8924c,black=0x17181a,iron=0x2b2c2c,tyre=0x9a958a
const paints=[0x4a1a1b,0x1f3326,0x1d2a42],lines=[0xc9a24e,0xb8342a,0xd8cfae],hides=[0x5a2f22,0x34352f,0x3e2a22]
/** Round brass lamp looking along +Z, or along -Z with d -1. */
function lamp(w,id,at,r,{d=1,depth,lens}) {
  const f=l=>d>0?l:l.map(([a,q])=>[a,-q]).reverse(),o={at,axis:'z',crisp:false,n:w.detail(28,18,10)}
  turned(w,id+'.bowl','brass',brass,f([[0,-depth],[r*.5,-depth*.9],[r*.92,-depth*.4],[r,0]]),{...o,wear:.05})
  turned(w,id+'.lens','enamel',lens,f([[r*.95,.010],[r*.6,.010+r*.12],[0,.010+r*.17]]),{...o,wear:0,dirt:.05,light:(u,q)=>.74+.26*(1-q/r)})
}
/** Interpolation through rows sorted by their first value. */
const along=(rows,x)=>{let i=1;while (i<rows.length-1&&x>rows[i][0]) i++;const a=rows[i-1],b=rows[i],t=limit((x-a[0])/(b[0]-a[0]||1));return a.map((q,k)=>mix(q,b[k],t))}

export function emit(b,plan) {
  const w=crafted(b),m=plan.measures,R=m.radius,H=m.half,T=m.roof,B=m.belt,F=m.floor,Q=m.rear,E=m.front
  const paint=tone(w,3,paints),trim=tone(w,5,lines),hide=tone(w,7,hides),varnish=tone(w,9,[0x7a4a28,0x6b3f22])
  const bar=(id,points,r,color=brass,name='brass',o={})=>w.sweep(id,name,color,points,r,{n:w.detail(8,6,4),wear:.15,...o})
  const put=(id,name,color,x0,y0,z0,x1,y1,z1,radius=.004)=>b.box(id,name,[(x0+x1)/2,(y0+y1)/2,(z0+z1)/2],[abs(x1-x0),abs(y1-y0),abs(z1-z0)],{color,radius})

  // Artillery wheels: pneumatic tyre, steel rim, twelve wooden spokes, brass hub cap.
  for (const [i,rig] of ['rear','front'].entries()) {
    w.rig=rig
    b.rod(rig+'.axle','steel',[-m.track+.05,0,0],[m.track-.05,0,0],i?.022:.034,{color:iron,rig})
    for (const s of signs) {
      const at=[s*m.track,0,0],n=w.detail(48,30,16),id=rig+'.wheel.'+s,k=l=>s>0?l:l.map(([r,q])=>[r,-q]).reverse(),W=.046
      turned(w,id+'.tyre','rubber',tyre,[[R-.085,-.028],[R-.070,-W+.006],[R-.040,-W],[R-.012,-W+.014],[R,-.014],[R,.014],[R-.012,W-.014],[R-.040,W],[R-.070,W-.006],[R-.085,.028]],{at,axis:'x',crisp:false,n,wear:.1,dirt:.25})
      turned(w,id+'.rim','lacquer',paint,[[R-.115,-.030],[R-.082,-.034],[R-.082,.034],[R-.115,.030],[R-.115,-.030]],{at,axis:'x',n})
      if (w.lod!=='far') for (const x of signs) turned(w,id+'.line.'+x,'lacquer',trim,x>0?[[R-.104,.0325],[R-.096,.0335]].reverse():[[R-.104,-.0325],[R-.096,-.0335]],{at,axis:'x',n,wear:0})
      for (let j=0;j<12;j++) {const a=(j+.5)*TAU/12,d=r=>[at[0],r*cos(a),r*sin(a)];beam(w,id+'.spoke.'+j,d(.05),d(R-.11),[.032,.040],{side:[1,0,0],name:'lacquer',color:paint,key:j,cut:.010,taper:.74,rough:0})}
      turned(w,id+'.hub','steel',iron,k([[0,-.06],[.10,-.05],[.10,.020],[.055,.026],[.052,.055]]),{at,axis:'x',n:w.detail(28,18,10)});turned(w,id+'.cap','brass',brass,k([[.046,.050],[.046,.090],[.030,.100],[0,.102]]),{at,axis:'x',n:w.detail(24,16,8)})
      if (!i) turned(w,id+'.drum','steel',iron,k([[0,-.085],[.13,-.085],[.13,-.04],[0,-.04]]),{at,axis:'x',n:w.detail(28,18,10)})
    }
    w.rig='fixed'
  }
  // Pressed frame, springs, running boards, mudguards.
  for (const s of signs) {
    const x=s*.40,g=s*m.track
    w.sweep('frame.'+s,'lacquer',black,curve([[x,.72,-1.72],[x,.72,-1.45],[x,.70,-1.0],[x,.60,-.75],[x,.59,.9],[x,.60,1.55],[x,.55,1.80],[x,.48,1.90]],w.detail(30,18,9)),[.045,.022],{normal:[0,1,0],n:w.detail(8,6,4)})
    for (const [i,z] of m.axles.entries()) for (let k=0;k<w.detail(5,3,1);k++) {const L=(i?.42:.52)-k*.075,y=R+(i?.035:.06);bar('leaf.'+i+'.'+s+'.'+k,path(w.detail(10,6,3),t=>{const u=2*t-1;return [s*(i?.40:.49),y+(i?.09:.10)*u*u*(L/.5)**2-k*.009,z+u*L]}),[.004,.024],iron,'steel',{n:4})}
    beam(w,'board.'+s,[g,m.board,-.66],[g,m.board,.92],[.23,.024],{side:[1,0,0],color:tone(w,21,oak),key:21});bar('board.edge.'+s,[[g+s*.118,m.board,-.66],[g+s*.118,m.board,.92]],[.016,.004])
    for (const z of [-.45,.75]) bar('board.iron.'+s+'.'+z,[[s*.40,.56,z],[s*.50,.44,z],[g,m.board-.018,z]],[.007,.018],iron,'steel')
    const half=.125,guard=(id,pts)=>{const l=curve(pts,w.detail(26,15,8)),up=j=>{const a=l[max(0,j-1)],c=l[Math.min(l.length-1,j+1)],q=Math.hypot(c[0]-a[0],c[1]-a[1]);return [-(c[1]-a[1])/q,(c[0]-a[0])/q]}
      for (const [k,d] of [['top',0],['under',-.008]]) w.skin(id+'.'+k,'lacquer',black,w.detail(6,4,2),l.length-1,(u,v,i,j)=>{const a=2*u-1,h=d-.022*a*a,[p,q]=up(j);return [g+a*half,l[j][1]+q*h,l[j][0]+p*h,u,v*4,1]},{reverse:k==='top',wear:.06,dirt:.2})
      for (const a of signs) w.sweep(id+'.edge.'+a,'lacquer',black,l.map(([z,y],j)=>{const [p,q]=up(j);return [g+a*half,y-q*.026,z-p*.026]}),.007,{n:w.detail(6,4,3)})}
    guard('guard.front.'+s,[[1.98,.72],[1.86,.86],[1.62,.95],[1.36,.955],[1.14,.88],[1.0,.70],[.93,.52],[.90,m.board+.02]]);guard('guard.rear.'+s,[[-.64,m.board+.02],[-.70,.56],[-.80,.76],[-.98,.90],[-1.24,.945],[-1.50,.90],[-1.70,.76],[-1.78,.64]])
    bar('guard.iron.f'+s,[[s*.40,.62,1.40],[s*.52,.90,1.45],[g,.94,1.46]],.009,iron,'steel');bar('guard.iron.r'+s,[[s*.44,.72,-1.55],[g,.86,-1.56]],.009,iron,'steel')
  }
  for (const [i,z] of [-1.68,-.72,.86,1.60].entries()) bar('cross.'+i,[[-.40,i?.60:.72,z],[.40,i?.60:.72,z]],[.03,.02],black,'lacquer')
  turned(w,'differential','steel',iron,[[0,-.17],[.10,-.12],[.145,0],[.10,.12],[0,.17]],{at:[0,R,m.axles[0]],axis:'x',crisp:false,n:w.detail(20,12,7)});b.rod('shaft','steel',[0,.52,.5],[0,R+.02,m.axles[0]+.12],.024,{color:iron})
  block(w,'gearbox','steel',iron,[[.40,.13,.20,0,.62],[.46,.17,.24,0,.62],[.64,.17,.24,0,.62]],{cut:.03});block(w,'sump','steel',iron,[[.40,.12,.26,0,1.22],[.48,.17,.33,0,1.22],[.66,.17,.33,0,1.22]],{cut:.03})

  // Plan of the closed body: straight sides, rounded rear corners. Rows hold height, rear edge and half width.
  const low=[[F-.06,-1.30,.555],[.76,-1.38,.575],[.92,-1.465,.60],[1.10,-1.51,.615],[B,m.back,H]]
  const top=[[B,m.back+.005,H-.004],[1.55,-1.515,.612],[1.75,-1.495,.60],[1.88,-1.45,.585],[1.96,-1.38,.56],[2.015,-1.27,.51],[2.05,-1.12,.40],[T,-.92,.22],[T+.008,Q-.02,.0]]
  const plan2=(u,z0,h,z1,r=.20)=>{ // u from the +X front edge round the rear to the -X front edge
    const c=Math.min(r,h),l=z1-z0-c,a=c*PI/2,g=2*(h-c),L=2*l+2*a+g;let d=u*L
    if (d<l) return [h,z1-d];d-=l;if (d<a) {const t=d/c;return [h-c+c*cos(t),z0+c-c*sin(t)]}d-=a;if (d<g) return [h-c-d,z0];d-=g
    if (d<a) {const t=d/c;return [-(h-c)-c*sin(t),z0+c-c*cos(t)]}return [-h,z0+c+(d-a)]
  }
  const nu=w.detail(56,34,18)
  const shell=(id,name,color,rows,nv,{inset=0,z1=Q,flip=false,...o}={})=>w.skin(id,name,color,nu,nv,(u,v)=>{const y=mix(rows[0][0],rows.at(-1)[0],v),[,z0,h]=along(rows,y),[x,z]=plan2(u,z0+inset,max(h-inset,0),z1);return [x,y,z,u*9,y/.28,name==='cloth'&&inset?.8:1]},{reverse:flip,...o})
  shell('tub','lacquer',paint,low,w.detail(8,5,3));shell('tub.lining','cloth',hide,low,w.detail(5,3,2),{inset:.03,flip:true})
  // Leather hood with a rounded crown; rows are taken one by one so that the crown keeps its shape.
  const dense=[top[0],...top.slice(1).flatMap((r,i)=>w.lod==='far'?[r]:[top[i].map((q,k)=>(q+r[k])/2),r])]
  for (const [id,d,flip,c] of [['hood',0,false,black],['hood.lining',.018,true,hide]]) w.skin(id,'cloth',c,nu,dense.length-1,(u,v,i,j)=>{const [y,z0,h]=dense[j],[x,z]=plan2(u,z0+d,max(h-d,.0005),Q,mix(.20,.34,limit((y-1.8)/.2)));return [x,y-d*(y>1.9?1:0),z,u*9,y/.28,d?.75:1]},{reverse:flip,wear:.14,dirt:.05})
  bar('hood.seam',path(nu,u=>{const [x,z]=plan2(u,m.back,H,Q);return [x,B+.004,z]}),[.013,.012],black,'cloth')
  const half=y=>along(top,y)[2],arch=path(w.detail(28,18,10),t=>{const i=(top.length-1)*(1-abs(2*t-1)),k=Math.min(top.length-2,Math.floor(i)),y=mix(top[k][0],top[k+1][0],i-k),h=mix(top[k][2],top[k+1][2],i-k);return [Math.sign(1-2*t)*h,y]})
  w.sweep('hood.front','lacquer',black,arch.map(([x,y])=>[x,y,Q]),[.016,.024],{normal:[0,0,1],n:w.detail(6,4,4)})
  // Rear light in the leather, bow lines and landau irons.
  put('rear.light','window',0x54605f,-.20,1.54,m.back-.002,.20,1.74,m.back+.022,.004);bar('rear.light.frame',[[-.21,1.53,m.back+.002],[.21,1.53,m.back+.002],[.21,1.75,m.back+.018],[-.21,1.75,m.back+.018],[-.21,1.53,m.back+.002]],.009,black,'cloth')
  for (const s of signs) {
    const q=s*(H+.012);bar('landau.'+s,curve([[q,1.36,-1.30],[q,1.52,-1.28],[q,1.66,-1.12],[q,1.62,-.94],[q-s*.004,1.72,-.80],[q-s*.012,1.88,-.74]],w.detail(24,14,7)),[.012,.008],black,'lacquer',{normal:[1,0,0]});for (const [y,z] of [[1.36,-1.30],[1.64,-1.03],[1.88,-.74]]) turned(w,'landau.boss.'+s+'.'+y,'brass',brass,s>0?[[.020,0],[.020,.012],[0,.018]]:[[0,-.018],[.020,-.012],[.020,0]],{at:[q,y,z],axis:'x',n:w.detail(16,10,6)})
  }
  // Rigid canopy from the hood to the dash.
  const fz=m.dash+.14,shelf=top.slice(4).map(([y,,h])=>[y,h]),roofAt=t=>{const i=(shelf.length-1)*(1-abs(2*t-1)),k=Math.min(shelf.length-2,Math.floor(i));return [Math.sign(1-2*t)*mix(shelf[k][1],shelf[k+1][1],i-k),mix(shelf[k][0],shelf[k+1][0],i-k)]},nt=2*(shelf.length-1)*w.detail(2,1,1)
  for (const [id,d,flip,c] of [['canopy',0,false,black],['canopy.under',.022,true,tone(w,12,[0xb99a68,0xa98a5a])]]) w.skin(id,d?'lacquer':'cloth',c,nt,w.detail(6,3,1),(u,v)=>{const [x,y]=roofAt(u);return [x,y-d,mix(Q,fz,v),x/.28,v*4,1]},{reverse:flip,wear:.1,dirt:.05})
  w.sweep('canopy.edge','lacquer',black,path(nt,t=>[...roofAt(t),fz]),[.020,.014],{normal:[0,1,0],n:w.detail(6,4,4)});for (const s of signs) {bar('gutter.'+s,[[s*.565,1.952,Q],[s*.565,1.952,fz]],[.014,.010],black,'lacquer');bar('canopy.post.'+s,[[s*.53,1.20,m.dash],[s*.545,1.95,fz-.05]],.012);bar('canopy.arm.'+s,curve([[s*.538,1.62,m.dash+.05],[s*.55,1.80,m.dash-.02],[s*.56,1.94,m.dash-.18]],w.detail(10,6,3)),.007)}
  put('canopy.tie','lacquer',black,-.56,1.935,fz-.03,.56,1.955,fz-.005)

  // Front wall behind the driver with two sliding panes.
  put('wall','lacquer',paint,-H+.02,F-.06,E-.02,H-.02,B,E+.005);put('wall.lining','cloth',hide,-H+.04,F,E-.034,H-.04,B,E-.021);put('wall.top','lacquer',paint,-.57,1.90,E-.02,.57,1.965,E+.005)
  for (const x of [-.585,0,.585]) beam(w,'wall.post.'+x,[x,B,E-.008],[x*.965,1.95,E-.008],[x?.05:.035,.030],{side:[1,0,0],name:'lacquer',color:paint,rough:0,cut:.005});for (const s of signs) put('wall.pane.'+s,'window',0xaebcbb,s*.018,B,E-.010,s*.56,1.90,E-.005,0);beam(w,'wall.rail',[-H+.02,B+.012,E],[H-.02,B+.012,E],[.03,.035],{side:[0,1,0],name:'wood',color:varnish,rough:0})
  // Doors: the near one turns, the other stays shut.
  for (const s of signs) {
    const live=s>0,id='door.'+s,at=live?[H,F,E-.02]:[0,0,0],pt=(z,y,k=0)=>[s*(along(y<B?low:top,y)[2]+k)-at[0],y-at[1],z-at[2]],a=Q+.012,c=E-.024
    w.rig=live?'door':'fixed'
    for (const [k,d,flip,col,name] of [['panel',0,false,paint,'lacquer'],['lining',-.028,true,hide,'cloth']]) w.skin(id+'.'+k,name,col,2,w.detail(6,4,2),(u,v)=>{const y=mix(F-.05,B+.02,v);return [...pt(mix(a,c,u),y,d),u*2,y/.28,d?.8:1]},{reverse:(s>0)!==flip,wear:.08})
    const stile=(k,z,y0,y1)=>w.sweep(id+'.'+k,'lacquer',paint,path(3,t=>pt(z,mix(y0,y1,t),-.014)),[.016,.020],{normal:[1,0,0],n:4});for (const [k,z] of [['lock',a+.018],['hinge',c-.018]]) stile(k,z,B,1.895)
    for (const [k,y,q] of [['foot',F-.042,.012],['belt',B+.010,.022],['head',1.885,.020]]) w.sweep(id+'.'+k,k==='belt'?'wood':'lacquer',k==='belt'?varnish:paint,[pt(a,y,-.012),pt(c,y,-.012)],[.016,q],{normal:[1,0,0],n:4})
    w.skin(id+'.pane','window',0xaebcbb,1,2,(u,v)=>[...pt(mix(a+.03,c-.03,u),mix(B+.02,1.87,v),-.016),u,v,1],{reverse:s>0,wear:0,dirt:.08})
    if (w.lod!=='far') w.sweep(id+'.line','lacquer',trim,[[a+.05,F+.03],[c-.05,F+.03],[c-.05,B-.05],[a+.05,B-.05],[a+.05,F+.03]].map(([z,y])=>pt(z,y,.006)),[.004,.004],{normal:[1,0,0],n:4,wear:0,dirt:0})
    bar(id+'.handle',[pt(a+.05,B-.10,0),pt(a+.05,B-.10,.032),pt(a+.09,B-.10,.036),pt(a+.15,B-.10,.032)],[.008,.007]);for (const y of [F+.08,B-.12]) bar(id+'.hinge.'+y,[pt(c+.004,y-.035,.008),pt(c+.004,y+.035,.008)],.010,black,'lacquer')
    w.rig='fixed'
  }
  if (w.lod!=='far') w.sweep('tub.line','lacquer',trim,path(nu,u=>{const [,z0,h]=along(low,B-.05),[x,z]=plan2(u,z0-.001,h+.001,Q-.03);return [x,B-.05,z]}),[.004,.002],{n:4,wear:0,dirt:0})
  put('floor','wood',tone(w,20,oak),-H+.05,F-.03,Q-.30,H-.05,F,m.dash);w.skin('belly','lacquer',black,nu,1,(u,v)=>{const [x,z]=plan2(u,low[0][1],low[0][2],Q);return [x*v,low[0][0],mix(-.9,z,v),x,z,.7]},{centre:true,wear:0})
  // Buttoned bench inside.
  block(w,'bench','cloth',hide,[[F,.53,.24,0,-1.10],[.96,.53,.24,0,-1.10],[1.06,.525,.25,0,-1.10],[m.bench,.50,.22,0,-1.10]],{cut:.04});w.skin('bench.back','cloth',hide,w.detail(20,12,4),w.detail(8,5,2),(u,v)=>[mix(-.52,.52,u),mix(1.04,1.66,v),mix(-1.31,-1.42,v)-.02*sin(u*PI*5)**2*sin(v*PI*2)**2,u*3.6,v*2,.9])

  // Driver's bench, dash, toe board, steering and levers. The driver sits on the right.
  block(w,'box','lacquer',paint,[[F-.04,.545,.225,0,.20],[.94,.555,.235,0,.20]],{cut:.01});block(w,'box.seat','cloth',hide,[[.94,.55,.24,0,.21],[1.02,.56,.25,0,.21],[m.seat,.53,.22,0,.21]],{cut:.05});w.skin('box.back','cloth',hide,w.detail(22,14,4),w.detail(6,4,2),(u,v)=>[mix(-.54,.54,u),mix(1.03,1.32,v),E+.10-.05*v+.012*sin(u*PI*6)**2,u*3.8,v,1])
  for (const s of signs) {w.sweep('box.arm.'+s,'lacquer',paint,curve([[s*.565,.98,.42],[s*.575,1.12,.34],[s*.58,1.20,.18],[s*.58,1.26,.02]],w.detail(14,8,4)),[.10,.012],{normal:[0,1,0],n:w.detail(8,6,4)})}
  beam(w,'dash',[0,F-.05,m.dash],[0,1.22,m.dash],[1.08,.028],{side:[1,0,0],color:varnish,rough:0});bar('dash.edge',[[-.54,F,m.dash],[-.54,1.225,m.dash],[.54,1.225,m.dash],[.54,F,m.dash]],[.010,.020],brass,'brass',{normal:[0,1,0]});beam(w,'toe',[0,F,.62],[0,.80,m.dash-.02],[1.04,.022],{side:[1,0,0],color:tone(w,24,oak),key:24})
  const c0=[-.28,1.30,.47],h=(a,k)=>[c0[0]+k*cos(a),c0[1]+k*sin(a)*sin(.62),c0[2]+k*sin(a)*cos(.62)],hub=[c0[0],c0[1],c0[2]];b.rod('column','brass',[-.28,.74,.86],hub,.017,{color:brass})
  w.sweep('helm','wood',varnish,path(w.detail(30,18,9),t=>h(t*TAU,.185)),.013,{closed:true,n:w.detail(8,6,4)});if (w.lod!=='far') for (let i=0;i<4;i++) w.sweep('helm.spoke.'+i,'brass',brass,[hub,h(i*PI/2+PI/4,.178)],[.010,.005],{n:5})
  for (const [i,z,y] of [[0,.50,1.20],[1,.42,1.14]]) {bar('lever.'+i,[[-.42,.56,z+.06],[-.58,.56,z+.06],[-.61,.66,z+.058],[-.61,.80,z+.05],[-.61,y,z]],[.006,.013],iron,'steel');turned(w,'lever.grip.'+i,'brass',brass,[[0,-.05],[.013,-.04],[.013,.04],[0,.05]],{at:[-.61,y+.04,z-.004],n:w.detail(12,8,5)})}
  // Bulb horn and side lamps on the dash.
  turned(w,'horn.bulb','rubber',black,[[0,-.055],[.032,-.04],[.040,0],[.030,.04],[0,.055]],{at:[-.60,1.24,.60],axis:'z',crisp:false,n:w.detail(16,10,6)});bar('horn.pipe',curve([[-.60,1.24,.65],[-.61,1.24,.78],[-.62,1.10,.90],[-.60,1.02,1.02]],w.detail(16,10,5)),.010);turned(w,'horn.bell','brass',brass,[[.012,-.10],[.018,-.02],[.034,.05],[.062,.09],[.058,.088],[.029,.050],[.013,-.018],[0,-.02]],{at:[-.60,1.02,1.10],axis:'z',crisp:false,n:w.detail(24,14,8)})
  for (const s of signs) {
    const x=s*.66,y=1.02,z=.84;bar('side.arm.'+s,[[s*.54,1.0,z],[x,1.0,z]],.010);block(w,'side.lamp.'+s,'brass',brass,[[y-.02,.05,.05,x,z],[y,.058,.058,x,z],[y+.02,.055,.055,x,z]],{cut:.006});block(w,'side.pane.'+s,'window',0xe8dcb0,[[y+.02,.048,.048,x,z],[y+.15,.050,.050,x,z]],{cut:.004,wear:0,dirt:.1});for (const p of signs) for (const q of signs) b.rod('side.post.'+s+'.'+p+'.'+q,'brass',[x+p*.049,y+.01,z+q*.049],[x+p*.051,y+.155,z+q*.051],.006,{color:brass,n:w.detail(8,6,4)})
    block(w,'side.roof.'+s,'brass',brass,[[y+.15,.06,.06,x,z],[y+.165,.06,.06,x,z],[y+.20,.028,.028,x,z],[y+.23,.024,.024,x,z],[y+.24,.032,.032,x,z],[y+.25,.030,.030,x,z]],{cut:.005})
    // Acetylene headlamps on forked irons.
    bar('head.iron.'+s,[[s*.40,.60,1.74],[s*.42,.72,1.78],[s*.42,.78,1.78]],.014,iron,'steel');lamp(w,'head.lamp.'+s,[s*.42,.90,1.80],.105,{depth:.15,lens:0xe6e8dc});turned(w,'head.bezel.'+s,'brass',brass,[[.104,-.01],[.118,0],[.112,.022],[.100,.022]],{at:[s*.42,.90,1.80],axis:'z',n:w.detail(28,18,10)});turned(w,'head.vent.'+s,'brass',brass,[[.035,.09],[.035,.125],[.045,.13],[.040,.15],[0,.155]],{at:[s*.42,.90,1.74],n:w.detail(16,10,6)})
  }
  // Bonnet with sloping shoulders, hinge lines and louvres.
  const hood=t=>{const p=[[.30,.62],[.305,.94],[.27,1.05],[.16,1.115],[0,1.13],[-.16,1.115],[-.27,1.05],[-.305,.94],[-.30,.62]],i=t*8,k=Math.min(7,Math.floor(i));return p[k].map((q,j)=>mix(q,p[k+1][j],i-k))}
  w.skin('bonnet','lacquer',paint,8*w.detail(2,2,1),w.detail(4,2,1),(u,v)=>{const [x,y]=hood(u),e=mix(1.03,1,v);return [x*e,.62+(y-.62)*e,mix(m.dash+.015,m.nose-.03,v),u*4,v*3,1]},{wear:.06});for (const [i,u] of [.25,.5,.75].entries()) w.sweep('bonnet.hinge.'+i,'brass',brass,[m.dash+.02,m.nose-.03].map((z,k)=>{const [x,y]=hood(u),e=mix(1.03,1,k);return [x*e,.62+(y-.62)*e+.002,z]}),.005,{n:5})
  if (w.lod==='near') for (const s of signs) {for (let i=0;i<9;i++) w.sweep('louvre.'+s+'.'+i,'lacquer',black,[[s*.306,.72,1.02+i*.055],[s*.306,.88,1.02+i*.055]],[.004,.010],{normal:[1,0,0],n:4});for (const z of [m.dash+.06,m.nose-.08]) w.sweep('strap.'+s+'.'+z,'brass',brass,[[s*.312,.66,z],[s*.312,.72,z]],[.008,.012],{normal:[1,0,0],n:5})}
  // Upright brass radiator: shell, dark core, tubes, filler.
  const Z=m.nose,N=16,edge=(k,g=0)=>{const [x,y]=hood(k);return [x*(1+g)*1.05,.60+(y-.60)*(1+g)*1.03]}
  w.skin('radiator.shell','brass',brass,N,3,(u,v,i,j)=>{const [x,y]=edge(u);return [x,y,[Z-.045,Z-.02,Z+.02,Z+.045][j],u*4,j*.3,1]},{wear:.08,dirt:.05});for (const [k,z,flip] of [['front',Z+.045,false],['rear',Z-.045,true]]) w.skin('radiator.rim.'+k,'brass',brass,N,1,(u,v)=>{const [x,y]=edge(u),[p,q]=edge(u,-.15);return [mix(p,x,v),mix(q+.03,y,v),z,x/.28,y/.28,1]},{reverse:!flip,wear:.08,dirt:.05})
  w.skin('radiator.core','steel',0x24221e,N,1,(u,v)=>{const [x,y]=edge(u,-.09);return [x*v,mix(.62,y+.02,v),Z+.030,x*v,y,1]},{centre:true,reverse:true,wear:0});put('radiator.foot','brass',brass,-.315,.585,Z-.045,.315,.625,Z+.045)
  const tubes=w.detail(19,11,0);for (let i=1;i<tubes;i++) {const x=mix(-.262,.262,i/tubes),y=.60+(along([[0,1.13],[.14,1.115],[.235,1.05],[.262,.95]],abs(x))[1]-.60)*.885+.02;w.sweep('radiator.tube.'+i,'brass',0x8f7444,[[x,.625,Z+.033],[x,y,Z+.033]],.0042,{n:4,cap:false})}
  turned(w,'filler','brass',brass,[[.035,1.14],[.035,1.18],[.046,1.185],[.046,1.205],[.020,1.215],[0,1.217]],{at:[0,0,Z],n:w.detail(20,12,7)});bar('crank',[[0,.52,Z+.04],[0,.52,Z+.20],[0,.40,Z+.21],[0,.40,Z+.30]],.013,iron,'steel');put('dumb.bar','steel',iron,-.42,.47,1.875,.42,.505,1.90)
  put('plate.front','lacquer',0xe6e2d4,-.17,.60,1.905,.17,.69,1.912);for (const s of signs) bar('plate.iron.'+s,[[s*.13,.49,1.895],[s*.13,.67,1.902]],.006,iron,'steel');put('plate.rear','lacquer',0xe6e2d4,-.17,.77,-1.735,.17,.90,-1.728);bar('plate.stem',[[0,.72,-1.70],[0,.86,-1.725]],.010,iron,'steel');lamp(w,'tail.lamp',[.24,.84,-1.72],.034,{d:-1,depth:.05,lens:0x8c1a14})
  // Taximeter with a flag on the near side of the driver's bench.
  const [tx,ty,tz]=m.meter;bar('meter.stem',[[tx+.09,1.10,.10],[tx+.08,1.30,tz],[tx,1.34,tz]],.010,iron,'steel');block(w,'meter','lacquer',black,[[ty-.075,.075,.05,tx,tz],[ty+.05,.075,.05,tx,tz],[ty+.075,.05,.035,tx,tz]],{cut:.012});for (const d of signs) {put('meter.face.'+d,'paper',0xe8e2cc,tx-.055,ty-.045,tz+d*.049,tx+.055,ty+.035,tz+d*.053,.001);put('meter.slot.'+d,'lacquer',black,tx-.040,ty-.012,tz+d*.052,tx+.040,ty+.014,tz+d*.055,.001)}
  w.rig='flag';bar('flag.stem',[[0,-.01,0],[0,.10,0]],.005);w.skin('flag.leaf','lacquer',tone(w,30,[0xb8322a,0xb8322a]),1,1,(u,v)=>[.004,mix(.05,.12,v),mix(-.07,.07,u),u,v,1],{reverse:true});w.skin('flag.back','lacquer',0xb8322a,1,1,(u,v)=>[-.004,mix(.05,.12,v),mix(-.07,.07,u),u,v,1]);w.rig='fixed'
}
