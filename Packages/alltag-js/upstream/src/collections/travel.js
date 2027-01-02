import { stitches, quads, ring } from '../still.js'
import { signs } from '../geometry.js'
import { TAU, mix, path, curve, smooth } from '../skin.js'
import { crafted, beam, block, turned, wheel, tone, oak, iron } from '../craft.js'

const {sin,cos,abs}=Math,brass=0xb58f4a,cast=0x26322d,ink=0x1d1f1d,black=0x17191a
const hide=[0x5d3d28,0x6a4730,0x4c3324],cane=[0x6b4327,0x774c2d,0x5f3b23]
/** Rounded rectangle section: a in 0…1 runs round half widths x and z. */
const squircle=(a,x,z,e=.32)=>{
  const c=cos(a*TAU),s=sin(a*TAU)
  return [x*Math.sign(c)*abs(c)**e,z*Math.sign(s)*abs(s)**e]
}
const hoop=(r0,r1,z)=>[[r0,-z],[r1,-z],[r1,z],[r0,z],[r0,-z]]

/** Upright loft with a rounded section: rows of [y,half x,half z,light]. */
function pouch(w,id,name,color,rows,{e=.32,n=w.detail(44,28,18),...o}={}) {
  w.skin(id,name,color,n,rows.length-1,(u,v,i,j)=>{
    const [y,x,z,light=1]=rows[j],[p,q]=squircle(u,x,z,e)
    return [p,y,-q,u*2*(x+z)/.28,y/.28,light]
  },{seam:true,...o})
  for (const k of [0,1]) {
    const [y,x,z]=rows[k?rows.length-1:0]
    w.skin(id+(k?'.top':'.base'),name,color,n,1,(u,v)=>{const [p,q]=squircle(u,x*v,z*v,e);return [p,y,-q,p/.28,q/.28,.95]},{centre:true,seam:true,reverse:!!k,...o})
  }
}

const steels=w=>(id,points,r,o={})=>w.sweep(id,'steel',iron,points,r,{n:w.detail(8,6,4),...o})
/** Wheels, axles, springs, mudguards and steps shared by the four-wheeled cabs. */
function undercarriage(w,b,m,trim) {
  const [zr,zf]=m.axles,steel=steels(w)
  for (const [rig,R,z] of [['rear',m.rear,zr],['front',m.front,zf]]) {
    w.rig=rig
    for (const s of signs) wheel(w,rig+'.wheel.'+s,[s*m.track,0,0],R,{width:.045,spokes:rig==='rear'?14:12,key:R*100+s,hub:.10,color:trim})
    w.rig='fixed'
    b.rod(rig+'.axle','steel',[-m.track+.06,R,z],[m.track-.06,R,z],.021,{color:iron})
    // Pairs of leaf springs, open towards each other.
    for (const s of signs) for (const q of signs) for (let i=0;i<w.detail(3,2,1);i++) {
      const l=.34-i*.07,h=.085,y0=R+.115
      steel(rig+'.spring.'+s+'.'+q+'.'+i,path(w.detail(10,6,3),t=>{const x=2*t-1;return [s*.43,y0+q*(h*(1-x*x*(l/.34)**2)-.012*i),z+x*l]}),[.024,.005],{normal:[1,0,0]})
    }
  }
  steel('perch',curve([[0,.60,zr],[0,.44,-.35],[0,.40,.1],[0,.47,.50],[0,.58,zf]],w.detail(18,10,5)),[.026,.030])
  for (const s of signs) {
    // Mudguard over the rear wheel and a step before the entrance.
    w.sweep('guard.'+s,'cloth',black,curve([[s*m.track,.74,-1.345],[s*m.track,.92,-1.23],[s*m.track,1.06,-1.04],[s*m.track,1.12,-.78],[s*m.track,1.05,-.50],[s*m.track,.80,-.27],[s*m.track,.50,-.12],[s*m.track,.40,.02],[s*m.track,.40,.20]],w.detail(30,18,9)),[.085,.007],{normal:[1,0,0],n:w.detail(8,6,4)})
    steel('guard.stay.'+s,[[s*.48,.88,-.80],[s*.60,1.08,-.80],[s*m.track,1.118,-.80]],.009)
    block(w,'step.'+s,'steel',iron,[[m.step[1]-.014,.075,.12,s*(m.step[0]-.01),m.step[2]],[m.step[1],.075,.12,s*(m.step[0]-.01),m.step[2]]],{cut:.012})
    steel('step.bar.'+s,[[s*.42,.45,.06],[s*.56,.40,.06],[s*.66,m.step[1]-.01,.06]],.010)
  }
}
/** Coachman's seat with lamps and footboard, and the shafts for one horse. */
function coachBox(w,b,m,paint) {
  const zf=m.axles[1],steel=steels(w)
  // Coachman's box on irons with a sloping footboard.
  block(w,'box.boot','paint',paint,[[.56,.36,.24,0,.76],[.60,.40,.27,0,.76],[m.box-.115,.40,.25,0,.74]],{cut:.03,wear:.12})
  block(w,'box.seat','cloth',black,[[m.box-.112,.42,.23,0,.73],[m.box-.03,.44,.25,0,.73],[m.box-.006,.42,.23,0,.73],[m.box,.36,.17,0,.73]],{cut:.03,wear:.3})
  steel('box.rail',curve([[-.42,m.box-.06,.90],[-.43,m.box+.10,.62],[-.40,m.box+.15,.49],[0,m.box+.16,.47],[.40,m.box+.15,.49],[.43,m.box+.10,.62],[.42,m.box-.06,.90]],w.detail(26,14,8)),.011)
  beam(w,'footboard',[0,.655,1.00],[0,.70,1.26],[.78,.024],{side:[1,0,0],color:tone(w,24,oak),key:24,cut:.004})
  w.skin('dashboard','cloth',black,2,w.detail(8,5,3),(u,v)=>[mix(-.39,.39,u)*(1-.08*v*v),mix(.70,1.02,v),1.26+.11*v**1.5,u*2.8,v*1.2,1])
  steel('dashboard.rim',[[-.39,.70,1.262],[-.385,.86,1.30],[-.36,1.02,1.37],[.36,1.02,1.37],[.385,.86,1.30],[.39,.70,1.262]],.010)
  for (const s of signs) {
    steel('foot.iron.'+s,curve([[s*.34,.60,.84],[s*.35,.60,1.06],[s*.36,.68,1.28]],6),[.018,.010])
    // Carriage lamps with bevelled panes.
    const lx=s*.50,lz=.62,ly=.98
    steel('lamp.arm.'+s,[[s*.39,.93,.66],[lx,.93,lz],[lx,.97,lz]],.009)
    block(w,'lamp.'+s,'paint',black,[[ly-.02,.045,.045,lx,lz],[ly,.056,.056,lx,lz],[ly+.015,.056,.056,lx,lz]],{cut:.004})
    block(w,'lamp.pane.'+s,'window',0xe8dcb0,[[ly+.015,.047,.047,lx,lz],[ly+.145,.052,.052,lx,lz]],{cut:.004,wear:0,dirt:.1})
    for (const p of signs) for (const q of signs) b.rod('lamp.post.'+s+'.'+p+'.'+q,'brass',[lx+p*.049,ly+.01,lz+q*.049],[lx+p*.054,ly+.15,lz+q*.054],.006,{color:brass,n:w.detail(8,6,4)})
    block(w,'lamp.roof.'+s,'paint',black,[[ly+.145,.062,.062,lx,lz],[ly+.16,.062,.062,lx,lz],[ly+.20,.026,.026,lx,lz],[ly+.235,.022,.022,lx,lz],[ly+.24,.032,.032,lx,lz],[ly+.25,.032,.032,lx,lz]],{cut:.004})
  }
  // Shafts are hung on the front axle and rise to the level of a saddle.
  b.rod('splinter','wood',[-.46,.60,1.20],[.46,.60,1.20],.028,{color:tone(w,30,oak)})
  for (const s of signs) {
    steel('hound.'+s,[[s*.30,m.front+.03,zf],[s*.34,.50,1.04],[s*.36,.60,1.20]],[.022,.014])
    w.sweep('shaft.'+s,'wood',tone(w,31,cane),curve([[s*.38,.60,1.18],[s*.39,.70,1.55],[s*.37,.94,2.05],[s*.33,1.06,2.60],[s*.27,1.10,m.shaft]],w.detail(26,14,7)),t=>mix(.027,.019,t),{n:w.detail(10,7,5)})
    steel('tug.'+s,path(w.detail(10,6,4),t=>[s*(.347+.034*cos(TAU*t)),1.045+.034*sin(TAU*t),2.45]),.006)
    turned(w,'tip.'+s,'brass',brass,[[0,-.05],[.022,-.045],[.024,-.01],[.012,.006],[0,.008]],{at:[s*.27,1.10,m.shaft],axis:'z',n:w.detail(14,10,6)})
  }
}
/** Buttoned seat for two against the rear wall. */
function cushions(w,m,cloth,{back=-1.075,half=.445}={}) {
  // Buttoned cushions, one below and one behind.
  const button=(u,v,a,c)=>w.lod==='near'?.013*abs(sin(u*Math.PI*a))**.5*abs(sin(v*Math.PI*c))**.5:0
  w.skin('seat','cloth',cloth,w.detail(56,20,10),w.detail(28,12,6),(u,v)=>{const x=mix(-half,half,u),e=Math.min(1,Math.min(u,1-u)*14,Math.min(v,1-v)*9)**.5;return [x,m.seat-.085+.072*e+button(u,v,7,3),mix(-.42,-.96,v),x/.28,v*1.9,.82+.18*e]},{dirt:0})
  w.skin('seat.back','cloth',cloth,w.detail(56,20,10),w.detail(28,12,6),(u,v)=>{const x=mix(-half,half,u),e=Math.min(1,Math.min(u,1-u)*14,Math.min(v,1-v)*9)**.5;return [x,mix(m.seat-.03,1.10,v),back-.05*v+.085*e+button(u,v,7,2),x/.28,v*1.2,.82+.18*e]},{dirt:0})
}

const emitters={
  openCab(w,b,m) {
    const paint=tone(w,3,[0x2b3a33,0x3a2126,0x27303f]),trim=tone(w,5,[0x6f1f1c,0x7a5a22,0x35543f]),cloth=tone(w,7,[0x5a4a33,0x4a2a2a,0x3d4436])
    undercarriage(w,b,m,trim)
    // Tub: a deep shell with a low entrance on either side.
    const X=.50,top=z=>mix(mix(1.05,.60,smooth(-.62,-.16,z)),.98,smooth(.12,.42,z))
    const low=z=>.40+.24*smooth(-.18,-.62,z)*0+.24*(1-smooth(-.66,-.26,z))+.10*smooth(.24,.46,z)
    const z0=-1.10,z1=.44,nz=w.detail(40,24,12)
    const wide=(z,t)=>(X-.045*(1-t)**2)*(1-.05*smooth(-.6,-1.1,z))
    for (const s of signs) {
      w.skin('side.'+s,'paint',paint,nz,w.detail(8,4,2),(u,v)=>{const z=mix(z0,z1,u),y=mix(low(z),top(z),v);return [s*wide(z,v),y,z,z/.28,y/.28,.94+.06*v]},{reverse:s>0,wear:.12})
      w.skin('lining.'+s,'cloth',cloth,nz,2,(u,v)=>{const z=mix(z0+.02,z1-.02,u),y=mix(low(z),top(z),v);return [s*(wide(z,v)-.030),y,z,z/.28,y/.28,.8]},{reverse:s<0})
      const rim=path(nz,t=>{const z=mix(z0,z1,t);return [s*(X-.015)*(1-.05*smooth(-.6,-1.1,z)),top(z),z]})
      w.sweep('rim.'+s,'paint',trim,rim,[.022,.012],{normal:[1,0,0],n:w.detail(8,6,4)})
      w.sweep('line.'+s,'paint',trim,path(nz,t=>{const z=mix(z0+.03,z1-.03,t);return [s*(wide(z,.18)+.001),mix(low(z),top(z),.18),z]}),[.004,.007],{normal:[1,0,0],n:4,wear:0,dirt:0})
    }
    for (const [id,z,c,o] of [['back',z0,paint,0],['dash',z1,black,0]]) w.skin(id,'paint',c,w.detail(12,8,4),2,(u,v)=>{const y=mix(low(z),top(z),v),x=mix(-1,1,u)*wide(z,v);return [x,y,z+(id==='dash'?.05*v:-.03*v)*(1-o),x/.28,y/.28,1]},{reverse:id==='back'})
    w.skin('back.lining','cloth',cloth,w.detail(12,8,4),2,(u,v)=>{const y=mix(low(z0),top(z0),v),x=mix(-1,1,u)*(wide(z0,v)-.01);return [x,y,z0+.012-.03*v,x/.28,y/.28,.8]})
    // The underside follows the same line as the sides.
    w.skin('belly','paint',black,2,nz,(u,v)=>{const z=mix(z0,z1,v);return [mix(-1,1,u)*wide(z,0),low(z),z,u*3,z/.28,.8]})
    b.box('floor','wood',[0,m.floor-.012,.02],[.86,.024,.46],{color:tone(w,20,oak)})
    b.box('seat.riser','cloth',[0,(.66+m.floor)/2,-.46],[.88,.68-m.floor+.02,.024],{color:cloth})
    cushions(w,m,cloth)
    coachBox(w,b,m,paint)
    // Hood: every shell turns about the same axle, so they nest when folded.
    const [f0,f1]=m.fold,nx=w.detail(40,24,14)
    for (let i=0;i<4;i++) {
      w.rig='bow'+i
      const r=m.bow-i*.012,H=X+.03-i*.006,arc=t=>{
        // Section across the hood: up one side, over the rounded shoulder and down the other.
        const l=r-.10,c=.14,q=c*Math.PI/2,a=l-c,k=H-c,all=2*(a+q+k);let d=abs(t*2-1)*all/2
        const s=t<.5?-1:1
        if (d<k) return [s*d,r]
        if (d<k+q) {const z=(d-k)/c;return [s*(k+c*sin(z)),r-c+c*cos(z)]}
        return [s*H,r-c-(d-k-q)]
      }
      const at=(t,f,g=0)=>{const [x,R]=arc(t),q=(R+g)/r;return [x*(1+g/H),r*q*sin(f),r*q*cos(f)]}
      const sag=(t,v)=>-.012*sin(v*Math.PI)*(1-abs(2*t-1))
      for (const [side,g] of [['out',0],['in',-.006]]) w.skin('hood.'+i+'.'+side,'cloth',side==='out'?black:cloth,nx,w.detail(6,4,2),(u,v)=>{const f=mix(f1,f0,v);return [...at(u,f,g+sag(u,v)),u*6,v*1.3,side==='out'?1:.7]},{reverse:side==='out',dirt:.1})
      w.sweep('bow.'+i,'wood',tone(w,40+i,oak),path(nx,t=>at(t,f0+.02,-.014)),[.012,.008],{n:w.detail(7,5,4),normal:[1,0,0]})
      if (!i) for (const s of signs) turned(w,'hood.boss.'+s,'brass',brass,[[0,-.012],[.030,-.012],[.030,.006],[.016,.014],[0,.016]].map(([p,q])=>[p,q]),{at:[s*(H+.006),0,0],axis:'x',n:w.detail(20,14,8),reverse:false})
    }
    w.rig='fixed'
  },
  closedCab(w,b,m) {
    const paint=tone(w,3,[0x1d2422,0x2a1a1d,0x1b2130]),trim=tone(w,5,[0x6f1f1c,0x7a5a22,0x35543f]),cloth=tone(w,7,[0x5a4a33,0x4a2a2a,0x3d4436])
    undercarriage(w,b,m,trim)
    const [z0,z1]=m.body,[d0,d1]=m.door,X=m.width,B=m.belt,T=m.roof,F=m.floor,r=.13
    const low=z=>.40+.24*(1-smooth(z0+.02,d0+.02,z))+.34*smooth(d1-.02,z1,z)
    // Half width: tucked in below the belt, a little narrower at the roof, round at the rear corners.
    const wide=(z,y)=>{
      const t=Math.min(1,Math.max(0,(y-.40)/(B-.40))),c=Math.max(0,z0+r-z)
      return X-.07*(1-t)**2-.03*Math.max(0,y-B)/(T-B)-r+Math.sqrt(Math.max(0,r*r-c*c))
    }
    const wall=(id,za,zb,ya,yb,s,{at=[0,0,0],name='paint',color=paint,inset=0,n=Math.max(1,Math.round((zb-za)*w.detail(22,12,6))),flip=false}={})=>
      w.skin(id,name,color,n,w.detail(6,3,2),(u,v)=>{
        const z=mix(za,zb,za<z0+r?u**1.7:u),y=mix(typeof ya==='function'?ya(z):ya,yb,v)
        return [s*(wide(z,y)-inset)-at[0],y-at[1],z-at[2],z/.28,y/.28,name==='cloth'?.8:1]
      },{reverse:(s>0)!==flip,wear:.10,dirt:name==='cloth'?0:undefined})
    const line=(id,points,q=[.007,.004],color=trim)=>w.sweep(id,'paint',color,points,q,{normal:[0,1,0],n:w.detail(6,4,4),wear:.05,dirt:0})
    for (const s of signs) {
      wall('rear.'+s,z0,d0,low,T,s)
      wall('front.'+s,d1,z1,low,T,s)
      wall('head.'+s,d0,d1,T-.075,T,s)
      for (const [id,a,c,y] of [['rear',z0+.03,d0,low],['front',d1,z1-.02,low],['head',d0,d1,T-.075]]) wall('lining.'+id+'.'+s,a,c,y,T-.01,s,{name:'cloth',color:cloth,inset:.028,flip:true})
      w.sweep('head.stop.'+s,'paint',black,[d0-.01,d1+.01].map(z=>[s*(wide(z,T-.09)-.036),T-.09,z]),[.016,.032],{normal:[1,0,0],n:w.detail(6,4,4)})
      line('belt.rear.'+s,path(w.detail(16,10,5),t=>{const z=mix(z0,d0,t**2);return [s*(wide(z,B)+.002),B,z]}))
      line('belt.front.'+s,path(3,t=>{const z=mix(d1,z1,t);return [s*(wide(z,B)+.002),B,z]}))
      line('sill.'+s,path(w.detail(28,16,8),t=>{const z=mix(z0+.02,z1,t),y=low(z)+.03;return [s*(wide(z,y)+.001),y,z]}),[.012,.006])
      // The door turns on its front post; the far one stays shut.
      const open=s>0,at=open?[X,F,d1]:[0,0,0],o={at},p=(z,y,k=0)=>[s*(wide(z,y)+k)-at[0],y-at[1],z-at[2]],id='door.'+s
      w.rig=open?'door':'fixed'
      const a=d0+.006,c=d1-.006,g=B+.05,h=T-.085,ya=z=>low(z)+.006
      wall(id+'.panel',a,c,ya,g,s,o)
      wall(id+'.back',a,c,ya,g,s,{...o,name:'cloth',color:cloth,inset:.030,flip:true})
      wall(id+'.top',a,c,h-.05,h,s,o)
      for (const [k,u0,u1] of [['lock',a,a+.05],['hinge',c-.05,c]]) wall(id+'.stile.'+k,u0,u1,g,h,s,o)
      for (const [k,q,y0,y1] of [['in.lock',a,F+.02,h],['in.hinge',c,F+.02,h]]) w.sweep(id+'.'+k,'paint',black,[p(q,y0,-.015),p(q,y1,-.015)],[.016,.012],{normal:[1,0,0],n:w.detail(6,4,4)})
      w.skin(id+'.glass','window',0xaebcbb,1,1,(u,v)=>{const z=mix(a+.045,c-.045,u),y=mix(g-.01,h-.045,v);return [...p(z,y,-.014),u,v,1]},{reverse:open,wear:0,dirt:.1})
      // Mouldings round the panel and the pane, handle and strap.
      const ring=(k,z2,z3,y2,y3,q,color)=>w.sweep(id+'.'+k,'paint',color,[p(z2,y2,.002),p(z3,y2,.002),p(z3,y3,.002),p(z2,y3,.002),p(z2,y2,.002)],q,{normal:[1,0,0],n:w.detail(6,4,4),wear:.05,dirt:0})
      ring('frame',a+.045,c-.045,g,h-.05,[.008,.010],black)
      ring('field',a+.05,c-.05,.60,B-.05,[.003,.005],trim)
      line(id+'.belt',[p(a,B,.002),p((a+c)/2,B,.002),p(c,B,.002)])
      w.sweep(id+'.handle','brass',brass,[p(a+.045,B-.075,.004),p(a+.045,B-.075,.034),p(a+.085,B-.075,.036),p(a+.145,B-.075,.034)],[.008,.006],{n:w.detail(8,6,4)})
      for (const y of [.66,B-.14]) w.sweep(id+'.hinge.'+y,'steel',iron,[p(c,y-.03,.008),p(c,y+.03,.008)],.010,{n:w.detail(8,6,4)})
      w.rig='fixed'
    }
    line('belt.back',[-1,0,1].map(k=>[k*(wide(z0,B)+.01),B,z0-.002]))
    // Rear wall with a small round light, front wall with a wide pane behind the box.
    const flat=y=>wide(z0,y),nb=w.detail(10,6,3)
    w.skin('back','paint',paint,nb,w.detail(6,3,2),(u,v)=>{const y=mix(low(z0),T,v);return [mix(-1,1,u)*flat(y),y,z0,u*3,y/.28,1]},{reverse:true,wear:.1})
    w.skin('back.lining','cloth',cloth,nb,2,(u,v)=>{const y=mix(low(z0),T-.01,v);return [mix(-1,1,u)*(wide(z0+.028,y)-.02),y,z0+.028,u*3,y/.28,.8]},{dirt:0})
    turned(w,'back.light','window',0x9fb0b0,[[0,-.004],[.12,-.004]],{at:[0,1.56,z0],axis:'z',n:w.detail(28,18,10),wear:0})
    turned(w,'back.ring','paint',trim,[[.112,-.012],[.132,-.012],[.132,.002]],{at:[0,1.56,z0],axis:'z',n:w.detail(28,18,10),wear:0,dirt:0})
    const wx=.35,wy=[B+.05,T-.12],full=y=>wide(z1,y)
    for (const [side,z,name,color,flip] of [['out',z1,'paint',paint,false],['in',z1-.026,'cloth',cloth,true]]) {
      const plate=(id,f)=>w.skin('front.'+side+'.'+id,name,color,w.detail(6,4,2),2,(u,v)=>{const [x,y]=f(u,v);return [x,y,z,x/.28,y/.28,name==='cloth'?.8:1]},{reverse:flip,wear:.1,dirt:0})
      plate('low',(u,v)=>{const y=mix(low(z1),wy[0],v);return [mix(-1,1,u)*full(y),y]})
      plate('high',(u,v)=>{const y=mix(wy[1],T,v);return [mix(-1,1,u)*full(y),y]})
      for (const s of signs) plate('post.'+s,(u,v)=>{const y=mix(wy[0],wy[1],v),e=full(y);return [s>0?mix(wx,e,u):mix(-e,-wx,u),y]})
    }
    w.skin('front.glass','window',0xaebcbb,1,1,(u,v)=>[mix(-wx,wx,u),mix(wy[0],wy[1],v),z1-.013,u,v,1],{wear:0,dirt:.1})
    w.sweep('front.frame','paint',black,[[-wx,wy[0],z1],[wx,wy[0],z1],[wx,wy[1],z1],[-wx,wy[1],z1],[-wx,wy[0],z1]],[.010,.010],{normal:[0,0,1],n:w.detail(6,4,4)})
    beam(w,'front.bar',[0,wy[0],z1-.01],[0,wy[1],z1-.01],[.018,.022],{side:[1,0,0],name:'paint',color:black,rough:0,cut:.003})
    // Leather roof with a gutter moulding all round.
    const over=.030,edge=u=>{
      // Clockwise plan of the body from the front left corner round the rear.
      const k=Math.min(u*4,3.99999),f=k%1,q=[mix(z1,z0+r,f),0,mix(z0+r,z1,f)]
      if (k<1) return [-(wide(q[0],T)+over),q[0]+(f===0?over:0)]
      if (k<3) {const a=(k-1)/2*Math.PI,c=wide(z1,T)-r;return [-(c*cos(a)+(r+over)*Math.sign(cos(a))*abs(cos(a))**.35),z0+r-(r+over)*sin(a)**.35]}
      return [wide(q[2],T)+over,q[2]+(k>=3.999?over:0)]
    }
    const nr=w.detail(64,40,24),ze=(z0+z1)/2
    w.skin('roof','cloth',black,nr,w.detail(8,5,3),(u,v)=>{const [x,z]=edge(u);return [x*v,T+.012+.085*(1-v**2.4),mix(ze,z,v),x*v/.28,z*v/.28,1]},{centre:true,wear:.15})
    w.skin('roof.front','cloth',black,w.detail(16,10,6),w.detail(8,5,3),(u,v)=>{const x=mix(-1,1,u)*(wide(z1,T)+over);return [x*v,T+.012+.085*(1-v**2.4),mix(ze,z1+over,v),x*v/.28,v,1]},{centre:true,reverse:true,wear:.15})
    w.sweep('gutter','paint',black,path(nr,t=>{const [x,z]=edge(Math.min(t,.9999));return [x,T+.004,z]}),[.012,.016],{n:w.detail(8,6,4)})
    w.sweep('gutter.front','paint',black,[[-(wide(z1,T)+over),T+.004,z1+over],[wide(z1,T)+over,T+.004,z1+over]],[.012,.016],{n:w.detail(8,6,4)})
    w.skin('ceiling','cloth',cloth,2,2,(u,v)=>[mix(-1,1,u)*(X-.06),T-.012,mix(z0+.04,z1-.02,v),u*3,v*5,.8],{dirt:0})
    w.skin('belly','paint',black,2,w.detail(30,18,9),(u,v)=>{const z=mix(z0,z1,v),y=low(z);return [mix(-1,1,u)*wide(z,y),y,z,u*3,z/.28,.8]})
    b.box('floor','wood',[0,F-.012,-.12],[.84,.024,.62],{color:tone(w,20,oak)})
    b.box('seat.riser','cloth',[0,(.70+F)/2,-.46],[.86,.70-F,.024],{color:cloth})
    cushions(w,m,cloth,{back:-1.02,half:.425})
    coachBox(w,b,m,paint)
  },
  suitcase(w,b,m) {
    const [L,H,B]=m.body,skin=m.cane?tone(w,1,[0xc39860,0xb28958]):tone(w,1,hide),d=B/2,n=w.detail(44,28,18)
    // The case stands on its long edge; the shell is a rounded slab lying along Z.
    const y0=.008,slab=(id,za,zb,g=0,color=skin,name='cloth')=>{
      const at=(u,z,k=1)=>{const [p,q]=squircle(u,L/2+g,H/2+g,.16);return [p*k,y0+H/2+q*k,z]}
      w.skin(id,name,color,n,1,(u,v)=>{const p=at(u,mix(za,zb,v));return [...p,u*2*(L+H)/.28,p[2]/.28,1]},{seam:true,wear:.4})
      for (const [e,z] of [[0,za],[1,zb]]) w.skin(id+'.face.'+e,name,color,n,w.detail(3,2,1),(u,v)=>{const p=at(u,z+(e?1:-1)*.007*(1-v**6),v);return [...p,p[0]/.28,p[1]/.28,1]},{centre:true,seam:true,reverse:!!e,wear:.35})
    }
    slab('body',-d+.007,.030)
    slab('lid',.032,d-.007)
    slab('seam',.026,.036,.0025,0x8d713c,'brass')
    for (const x of signs) for (const y of signs) for (const z of signs) {
      const cx=x*(L/2-.022),cy=y0+H/2+y*(H/2-.022)
      block(w,'corner.'+x+'.'+y+'.'+z,'cloth',hide[2],[[cy-.030,.026,.016,cx,z*(d-.014)],[cy+.030,.026,.016,cx,z*(d-.014)]],{cut:.012,wear:.6})
    }
    for (const s of signs) {
      // Straps run round the case and buckle on the front.
      w.sweep('strap.'+s,'cloth',hide[2],curve([[s*.18,y0-.002,0],[s*.18,y0-.002,d-.02],[s*.18,y0+.02,d+.004],[s*.18,y0+H/2,d+.004],[s*.18,y0+H-.02,d+.004],[s*.18,y0+H+.003,d-.02],[s*.18,y0+H+.003,-d+.02],[s*.18,y0+H-.02,-d-.004],[s*.18,y0+H/2,-d-.004],[s*.18,y0+.02,-d-.004],[s*.18,y0-.002,-d+.02],[s*.18,y0-.002,0]],w.detail(44,26,16)),[.015,.0022],{normal:[1,0,0],n:w.detail(6,4,4),closed:true,wear:.35})
      if (b.near) for (const j of signs) {
        const x=s*.18+j*.01
        quads(w,'stitch.'+s+j,'cloth',0xbd9866,stitches([[x,.052,d+.006],[x,H-.034,d+.006]],[0,0,1]))
      }
      for (const j of signs) b.ball('boss.'+s+j,'brass',[s*.18+j*.013,y0+H*.66,d+.011],[.003,.003,.0015],{color:0xe0c07b})
      b.box('buckle.'+s,'brass',[s*.18,y0+H*.66,d+.008],[.040,.030,.005],{color:brass,radius:.002})
      b.box('lock.'+s,'brass',[s*.25,y0+H-.030,.034+.02],[.034,.066,.050],{color:brass,radius:.002})
      b.box('stud.'+s,'brass',[s*.075,y0+H+.004,0],[.030,.010,.026],{color:brass,radius:.002})
    }
    w.sweep('handle','cloth',hide[2],curve([[-.076,y0+H+.004,0],[-.068,y0+H+.032,0],[-.035,m.handle-.002,0],[.035,m.handle-.002,0],[.068,y0+H+.032,0],[.076,y0+H+.004,0]],w.detail(20,12,7)),t=>mix(.007,.011,sin(t*Math.PI)),{n:w.detail(10,7,5),wear:.6})
    if (m.cane) {
      // Split cane over the two convex panels. Alternate the weft at each warp.
      if (!b.far) for (const s of signs) {
        const n=w.detail(72,36,16),rows=n*2/3
        w.skin('cane.'+s,'wood',skin,n*2,rows*2,(u,v,i,j)=>{
          const x=(u-.5)*.599,y=(v-.5)*.371
          const cross=cos(Math.PI*i/2)*cos(Math.PI*j/2),r=Math.max(Math.abs(x)*2/L,Math.abs(y)*2/H)
          return [x,y0+H/2+y,s*(d+.0015-.007*r**6+.0007*cross),u*2,v,.9+.2*cross-.14*(i%2)]
        },{reverse:s<0,wear:.28})
      }
      return
    }
    // Paste-on labels of past journeys.
    if (w.lod!=='far') for (const [i,[x,y,q,c]] of [[-.06,.30,.10,0xb9a878],[.085,.14,-.16,0x8a4a3c],[-.07,.13,.06,0x5a7277]].entries()) beam(w,'label.'+i,[x-.048*cos(q),y-.048*sin(q),d+.0015],[x+.048*cos(q),y+.048*sin(q),d+.0015],[.0024,.058],{name:'paper',color:c,rough:0,cut:0,wear:.5})
  },
  hatBox(w,b,m) {
    const R=m.radius,H=m.lid,colour=tone(w,1,[0x6c5a44,0x3f4d52,0x74423a,0x4a4a38]),strap=tone(w,2,hide),n=w.detail(48,30,18)
    turned(w,'box','cloth',colour,[[0,0],[R-.006,0],[R,.006],[R,H]],{n,wear:.3})
    turned(w,'lid','cloth',colour,[[R,H-.05],[R+.006,H-.05],[R+.006,H+.032],[R,H+.038],[R*.5,H+.041],[0,H+.042]],{n,wear:.4})
    for (const y of [.012,H-.048,H+.028]) turned(w,'band.'+y,'cloth',strap,hoop(R+.0002,R+(y<.05?.0035:.0085),.006).map(([r,z])=>[r,y+z]),{n,wear:.4})
    // A single strap crosses the lid and carries the box.
    const g=R+.0085
    w.sweep('strap','cloth',strap,curve([[-g,.01,0],[-g,H*.5,0],[-g-.001,H+.02,0],[-g+.012,H+.042,0],[-.10,H+.046,0],[.10,H+.046,0],[g-.012,H+.042,0],[g+.001,H+.02,0],[g,H*.5,0],[g,.01,0]],w.detail(36,22,14)),[.014,.0022],{normal:[0,0,1],n:w.detail(6,4,4),wear:.4})
    w.sweep('handle','cloth',strap,curve([[-.085,H+.046,0],[-.066,H+.082,0],[-.028,m.handle+.006,0],[.028,m.handle+.006,0],[.066,H+.082,0],[.085,H+.046,0]],w.detail(20,12,7)),t=>[mix(.012,.0085,sin(t*Math.PI)),mix(.0024,.0085,sin(t*Math.PI))],{normal:[0,0,1],n:w.detail(10,7,5),wear:.5})
    for (const s of signs) {
      b.box('tab.'+s,'cloth',[s*.084,H+.048,0],[.033,.006,.036],{color:strap,radius:.002})
      b.ball('rivet.'+s,'brass',[s*.093,H+.052,0],[.005,.002,.005],{color:brass})
    }
    if (b.near) for (const y of [.018,H-.059]) ring(w,'welt.'+y,'cloth',strap,[0,y,0],R,.0014,{n})
    b.box('buckle','brass',[R+.012,H*.5,0],[.005,.030,.038],{color:brass,radius:.002})
  },
  gladstoneBag(w,b,m) {
    const skin=tone(w,1,hide),T=m.frame,x=.215,z=.108
    const rows=path(w.detail(22,14,7),t=>{
      const y=mix(.006,T,t),fall=smooth(.42,1,t)
      return [y,x*(1+.045*sin(t*Math.PI))-.012*fall,z*(1+.10*sin(Math.min(1,t*1.5)*Math.PI))*(1-.80*fall),.86+.14*t]
    })
    pouch(w,'bag','cloth',skin,rows,{e:.42,wear:.45})
    // A stiff base stands on four studs.
    for (const s of signs) for (const q of signs) turned(w,'stud.'+s+'.'+q,'brass',brass,[[0,0],[.009,.001],[.011,.005],[.011,.010]],{at:[s*.16,0,q*.08],n:w.detail(12,8,6)})
    for (const q of signs) {
      b.box('jaw.'+q,'brass',[0,T+.006,q*.0085],[2*x-.02,.022,.014],{color:q>0?brass:0x8d713c,radius:.003})
      w.sweep('handle.'+q,'cloth',hide[2],curve([[-.082,T+.004,q*.020],[-.070,T+.050,q*.020],[-.034,m.handle+.006,q*.016],[.034,m.handle+.006,q*.016],[.070,T+.050,q*.020],[.082,T+.004,q*.020]],w.detail(20,12,7)),t=>mix(.006,.0095,sin(t*Math.PI)),{n:w.detail(10,7,5),wear:.6})
      for (const s of signs) w.sweep('ring.'+q+'.'+s,'brass',brass,path(w.detail(12,8,5),t=>[s*.082+.011*cos(TAU*t),T+.004+.011*sin(TAU*t),q*.021]),.003,{n:w.detail(6,4,3),closed:true})
    }
    b.box('lock','brass',[0,T-.008,.024],[.070,.046,.007],{color:brass,radius:.002})
    b.rod('lock.knob','brass',[0,T+.006,.026],[0,T+.006,.036],.008,{color:brass})
    for (const s of signs) b.box('clasp.'+s,'brass',[s*.14,T-.002,.020],[.026,.034,.008],{color:brass,radius:.002})
  },
  coinAutomat(w,b,m) {
    const paint=tone(w,1,[0x7a221d,0x24443a,0x2a3a5a]),gold=0xb8923f,n=w.detail(44,28,18)
    // Cast foot and fluted stem.
    block(w,'foot','steel',cast,[[0,.26,.18],[.03,.26,.18],[.045,.245,.165],[.075,.235,.155],[.11,.15,.13],[.14,.12,.11]],{cut:.03,wear:.2})
    turned(w,'stem','steel',cast,[[.105,.13],[.105,.155],[.085,.18],[.072,.21],[.066,.50],[.085,.54],[.105,.57],[.105,.60]],{n:w.detail(32,20,12),wear:.15})
    block(w,'bracket','steel',cast,[[.585,.12,.11],[.62,.21,.145],[.64,.235,.165],[.66,.235,.165]],{cut:.015,wear:.15})
    block(w,'case','paint',paint,[[.66,.215,.145],[1.62,.215,.145]],{cut:.008,wear:.25})
    block(w,'cornice','steel',cast,[[1.62,.225,.155],[1.64,.24,.172],[1.665,.24,.172],[1.685,.215,.15]],{cut:.010})
    // Arched crest, the same at front and back.
    const crest=u=>{const x=mix(-.21,.21,u);return [x,1.685+.112*Math.sqrt(Math.max(0,1-(x/.21)**2))]}
    for (const s of signs) w.skin('crest.'+s,'paint',paint,n,2,(u,v)=>{const [x,y]=crest(u);return [x,mix(1.684,y,v),s*.045,x/.28,y/.28,1]},{reverse:s<0})
    w.sweep('crest.rim','steel',cast,path(n,t=>[crest(t)[0],crest(t)[1],0]),[.054,.010],{normal:[0,0,1],n:w.detail(8,6,4)})
    turned(w,'crest.ball','brass',brass,[[0,1.785],[.014,1.788],[.020,1.803],[.014,1.817],[0,1.82]],{n:w.detail(16,10,7)})
    if (w.lod!=='far') w.sweep('crest.scroll','brass',gold,path(40,t=>{const a=t*TAU;return [.10*sin(a),1.735+.022*sin(2*a),.047]}),.0045,{n:5,wear:0})
    const f=.145
    // Frame around the wares window: columns of packets wait behind the glass.
    const [wx,wy,ww,wh]=[-.045,1.36,.23,.40]
    b.box('window.back','paint',[wx,wy,f+.001],[ww,wh,.002],{color:0x1a1714})
    const packs=[0xc9b98f,0x8a3a30,0x3f5a6b,0xb8863b,0x5f6d4c]
    for (let i=0;i<4;i++) for (let j=0;j<w.detail(12,12,4);j++) {const k=w.lod==='far'?3:1;b.box('pack.'+i+'.'+j,'paper',[wx+(i-1.5)*.054,wy-wh/2+.012+(j+.5)*.031*k,f+.007],[.046,.027*k,.010],{color:packs[(i+(w.seed>>1))%5],radius:0})}
    b.box('pane','window',[wx,wy,f+.0165],[ww,wh,.003],{radius:0})
    for (const s of signs) {
      b.box('frame.v.'+s,'brass',[wx+s*(ww/2+.008),wy,f+.012],[.020,wh+.036,.024],{color:brass,radius:.003})
      b.box('frame.h.'+s,'brass',[wx,wy+s*(wh/2+.008),f+.012],[ww+.036,.020,.024],{color:brass,radius:.003})
    }
    // Coin plate with slot and return cup.
    const [sx,sy]=m.slot
    b.box('coin.plate','brass',[sx+.029,sy,f+.006],[.075,.15,.012],{color:brass,radius:.003})
    b.box('coin.lip','brass',[sx+.029,sy+.03,f+.017],[.022,.056,.014],{color:brass,radius:.003})
    b.box('coin.slot','paint',[sx+.029,sy+.03,f+.0246],[.004,.036,.0014],{color:ink})
    turned(w,'coin.return','brass',brass,[[.010,-.006],[.022,-.002],[.024,.012],[.019,.012],[.016,.002],[0,.001]],{at:[sx+.029,sy-.045,f+.012],axis:'z',n:w.detail(20,14,8)})
    // Enamel plate and four drawers, the lowest one moves.
    b.box('plate','enamel',[0,1.612-.0,f+.004],[.36,.045,.008],{color:0xe9e2cd,radius:.003})
    if (w.lod!=='far') for (const y of [1.602,1.612,1.622]) b.box('plate.line.'+y,'paint',[0,y,f+.0084],[y===1.612?.28:.20,.003,.0008],{color:paint})
    for (let i=0;i<4;i++) {
      const y=m.drawer[1]+i*m.pitch
      w.rig=i?'fixed':'drawer'
      const at=i?[0,y,m.drawer[2]]:[0,0,0],q={rig:w.rig}
      b.box('drawer.'+i,'steel',[at[0],at[1],at[2]-.012],[.30,m.pitch-.014,.024],{...q,color:0x3a3f3c,radius:.004})
      b.box('drawer.rim.'+i,'brass',[at[0],at[1],at[2]+.001],[.26,m.pitch-.036,.003],{...q,color:0x8d713c,radius:.001})
      if (!i) b.box('drawer.tray','zinc',[0,-.004,-.075],[.27,m.pitch-.030,.110],{...q,color:0x8a8f8c})
      turned(w,'drawer.knob.'+i,'brass',brass,[[.007,0],[.007,.012],[.017,.018],[.017,.026],[.010,.031],[0,.032]],{at:[at[0],at[1],at[2]+.002],axis:'z',n:w.detail(18,12,8)})
      w.rig='fixed'
    }
    for (const s of signs) b.box('drawer.rail.'+s,'steel',[s*.172,m.drawer[1]+1.5*m.pitch,f+.012],[.024,4*m.pitch+.02,.024],{color:cast,radius:.004})
    for (const s of signs) beam(w,'line.'+s,[s*.205,.70,f+.0005],[s*.205,1.58,f+.0005],[.005,.0014],{side:[1,0,0],name:'brass',color:gold,cut:0,rough:0})
  },
  personScale(w,b,m) {
    const z=-.27,paint=tone(w,1,[0x24443a,0x7a221d,0x2a3440]),Y=m.axis,[px,py,pz]=m.platform,o={n:w.detail(36,24,14),wear:.15}
    block(w,'base','steel',cast,[[0,.26,.39],[.035,.26,.39],[.05,.245,.375],[.105,.235,.365],[.118,.225,.355]],{cut:.03,wear:.2})
    block(w,'plate','steel',0x5b5f5c,[[.112,m.plate[0]/2,m.plate[1]/2,px,pz],[py-.004,m.plate[0]/2,m.plate[1]/2,px,pz],[py,m.plate[0]/2-.006,m.plate[1]/2-.006,px,pz]],{cut:.012,wear:.6})
    if (w.lod==='near') for (let i=0;i<9;i++) for (let j=0;j<9;j++) if ((i+j)%2) b.box('grip.'+i+'.'+j,'steel',[(i-4)*.045,py-.0002,pz+(j-4)*.045],[.030,.0016,.006],{color:0x777b77})
    // Square plinth, turned column and round head.
    block(w,'plinth','steel',cast,[[.115,.12,.105,0,z],[.27,.11,.095,0,z],[.29,.125,.11,0,z],[.31,.125,.11,0,z],[.33,.085,.08,0,z]],{cut:.012})
    turned(w,'column','paint',paint,[[.078,.325],[.078,.36],[.060,.39],[.054,.44],[.050,1.02],[.060,1.06],[.078,1.09],[.078,1.12],[.056,1.15],[.056,1.25],[.09,1.29],[.09,1.31]],{at:[0,0,z],...o})
    const at=[0,Y,z],n=w.detail(64,40,24),R=.205,F=.105
    turned(w,'head','paint',paint,[[0,-.085],[R,-.085],[R+.025,-.06],[R+.025,F-.02],[R+.030,F-.008],[R+.030,F+.022],[R+.012,F+.028],[R,F+.024],[R,F]],{at,axis:'z',n,wear:.2})
    turned(w,'dial','enamel',0xf1ecdc,[[R+.002,F],[0,F]],{at,axis:'z',n,wear:0,dirt:.05})
    turned(w,'dial.ring','brass',brass,hoop(R-.002,R+.012,.006),{at:[0,Y,z+F+.024],axis:'z',n})
    const N=w.lod==='near'?60:24
    for (let i=0;i<N;i++) {
      const a=i*TAU/N,big=i%(N/12)===0,p=(r)=>[r*sin(a),Y+r*cos(a),z+F+.001]
      beam(w,'mark.'+i,p(R*(big?.80:.89)),p(R*.96),[big?.006:.0022,.0016],{side:[cos(a),-sin(a),0],name:'paint',color:ink,cut:0,rough:0,wear:0,dirt:0})
    }
    turned(w,'dial.rose','paint',paint,hoop(.052,.058,.0008),{at:[0,Y,z+F+.001],axis:'z',n:w.detail(32,20,12),wear:0,dirt:0})
    w.rig='hand'
    beam(w,'hand.blade',[0,-.045,0],[0,m.hand,0],[.013,.002],{side:[1,0,0],name:'paint',color:ink,cut:0,rough:0,taper:.2,wear:0,dirt:0})
    turned(w,'hand.boss','brass',brass,[[0,-.012],[.012,-.012],[.012,.004],[0,.007]],{axis:'z',n:w.detail(18,12,8)})
    w.rig='fixed'
    // Shell crest over the head and a rail to steady oneself.
    turned(w,'finial','brass',brass,[[.030,Y+R+.026],[.034,Y+R+.036],[.018,Y+R+.050],[.012,Y+R+.060],[.026,Y+R+.080],[.026,Y+R+.095],[.010,Y+R+.110],[0,Y+R+.115]],{at:[0,0,z],n:w.detail(20,14,8)})
    w.sweep('rail','brass',brass,curve([[-.05,1.105,z],[-.20,1.115,z+.02],[-.22,1.12,z+.10],[-.16,1.12,z+.17],[0,1.12,z+.17],[.16,1.12,z+.17],[.22,1.12,z+.10],[.20,1.115,z+.02],[.05,1.105,z]],w.detail(34,20,12)),.011,{n:w.detail(10,7,5),wear:.5})
    // Coin box on the column.
    b.box('coin.box','steel',[0,.92,z+.075],[.11,.15,.075],{color:cast,radius:.006})
    b.box('coin.plate','brass',[0,.95,z+.1145],[.070,.050,.004],{color:brass,radius:.001})
    b.box('coin.slot','paint',[0,.95,z+.1168],[.034,.004,.0014],{color:ink})
  },
  coatStand(w,b,m) {
    const wood=tone(w,1,cane),rod=(id,points,r,k=w.detail(30,18,9))=>w.sweep(id,'wood',wood,curve(points,k),r,{n:w.detail(12,8,5),wear:.35})
    turned(w,'post','wood',wood,[[0,.30],[.024,.302],[.026,.33],[.026,1.60],[.030,1.62],[.030,1.80],[.022,1.82],[.018,1.835],[.030,1.86],[.030,1.878],[.016,1.896],[0,1.90]],{n:w.detail(24,16,9),wear:.3})
    for (let i=0;i<4;i++) {
      const a=(i+.5)*TAU/4,d=(r,y)=>[r*sin(a),y,r*cos(a)]
      rod('leg.'+i,[d(.308,.008),d(.285,.022),d(.21,.12),d(.10,.26),d(.042,.42),d(.036,.62)],t=>mix(.013,.011,t))
    }
    // Ring for umbrellas with a zinc dish below.
    w.sweep('ring','wood',wood,path(w.detail(48,28,16),t=>[m.radius*sin(TAU*t),m.ring,m.radius*cos(TAU*t)]),.010,{n:w.detail(10,7,5),closed:true,wear:.4})
    for (let i=0;i<4;i++) {const a=i*TAU/4;rod('spoke.'+i,[[.030*sin(a),m.ring,.030*cos(a)],[.10*sin(a),m.ring+.012,.10*cos(a)],[m.radius*sin(a),m.ring,m.radius*cos(a)]],.007,w.detail(8,5,3))}
    turned(w,'dish','zinc',0x8f9490,[[0,.078],[.15,.078],[.178,.095],[.182,.112],[.178,.112],[.172,.098],[.148,.084],[0,.084]],{n:w.detail(40,26,16)})
    for (let i=0;i<m.hooks;i++) {
      const a=i*TAU/m.hooks,d=(r,y)=>[r*sin(a),y,r*cos(a)]
      rod('hook.'+i,[d(.036,1.70),d(.06,1.63),d(.14,1.60),d(.225,m.height-.03),d(.262,m.height+.045),d(.235,m.height+.10),d(.205,m.height+.085)],t=>mix(.012,.0085,t))
      rod('peg.'+i,[d(.030,1.76),d(.10,1.765),d(.20,1.80),d(.30,1.868)],t=>mix(.011,.0085,t),w.detail(16,10,5))
      turned(w,'knob.'+i,'wood',wood,[[0,-.012],[.012,-.010],[.0155,0],[.012,.010],[0,.012]],{at:d(.302,1.87),n:w.detail(12,8,6)})
    }
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
