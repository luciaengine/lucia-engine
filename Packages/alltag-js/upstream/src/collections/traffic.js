import { signs } from '../geometry.js'
import { TAU, mix, path, rnd, smooth, sheetThickness } from '../skin.js'
import { crafted, block, turned } from '../craft.js'

const {sin,cos,PI,sqrt,min,max,abs,sign}=Math
const dark=0x15171a,pane=0x20282d,tyre=0x1b1b1c,alloy=0x9fa3a6,plateWhite=0xe9edf0,lamp=0x8fa0ab,tail=0x8f1414,amber=0xc9701a,trim=0x232527
const paints={
  cityCar:[0xd9dad7,0x34373b,0x8d9298,0x1c1e22,0x27476e,0x8a1c1f,0xb9b3a4],
  parcelVan:[0xe6e6e1,0xe6e6e1,0xb9bcbd,0x31536f],townBus:[0xe2e6e2]}
/** Interpolates rows [z, value…] smoothly along z. */
const along=(rows,k)=>z=>{
  let i=1;while (i<rows.length-1&&z>rows[i][0]) i++
  const [a,b]=[rows[i-1],rows[i]];return mix(a[k],b[k],smooth(a[0],b[0],z))
}
/** Point of a rounded section, u from the left lower edge over the top to the right one. */
const section=(hw,y0,y1,round,lean,u)=>{
  const a=PI*u,c=cos(a),s=sin(a),q=y0+(y1-y0)*s**round
  return [sign(c)*abs(c)**round*hw*(1-lean*s**round),q]
}
/** Lengthwise stations, dense where the wheel arches cut the lower edge. */
function stations(z0,z1,n,axles=[],R=0,k=8) {
  const list=path(n,t=>mix(z0,z1,t))
  for (const a of axles) list.push(...path(k,t=>a-R*cos(PI*t)),a-R-1e-3,a+R+1e-3)
  // Rounded noses need close rows.
  for (const t of [.01,.03,.07,.13,.2]) list.push(z0+t,z1-t)
  return [...new Set(list.map(z=>Math.round(z*1e4)/1e4))].filter(z=>z>=z0&&z<=z1).sort((a,b)=>a-b)
}
/** Shell over the length with closed ends. at(z,u) returns x,y. */
function shell(w,id,color,zs,at,{nu=w.detail(28,16,10),ends=true,name='lacquer'}={}) {
  const o={wear:.04,dirt:(x,y)=>.10+.22*Math.exp(-max(0,y-.2)/.25)}
  w.skin(id,name,color,nu,zs.length-1,(u,_,i,j)=>{const z=zs[j],[x,y]=at(z,u);return [x,y,z,u*9,z/.28,1]},o)
  if (ends) for (const e of [0,1]) {
    const z=zs[e?zs.length-1:0],low=at(z,0)[1]
    w.skin(id+(e?'.nose':'.back'),name,color,nu,1,(u,v)=>{const [x,y]=at(z,u);return [mix(x,0,v),mix(y,low,v),z,x/.28,y/.28,1]},{reverse:!e,...o})
  }
}
/** Piece of a shell lifted off its surface: glass, lamps, trim. */
function patch(w,id,color,at,[u0,u1],[z0,z1],{off=.004,nu=w.detail(10,6,3),nz=w.detail(10,6,3),name='lacquer',mid=1}={}) {
  w.skin(id,name,color,nu,nz,(a,b)=>{const z=mix(z0,z1,b),[x,y]=at(z,mix(u0,u1,a)),l=Math.hypot(x,y-mid)||1;return [x+off*x/l*1.4,y+off*(y-mid)/l*1.4,z,a,b,1]},{wear:.02,dirt:.05})
}
/** Flat panel on the front or back face, a rectangle with cut corners. */
function plate(w,id,name,color,[x,y,z],[a,b],s,{cut=.02,deep=.02}={}) {
  const c=min(cut,a*.4,b*.4),p=[[a,-b+c],[a,b-c],[a-c,b],[-a+c,b],[-a,b-c],[-a,-b+c],[-a+c,-b],[a-c,-b]]
  w.skin(id,name,color,8,2,(_,v,i,j)=>{const [q,r]=p[i%8],k=j===2?0:1;return [x+q*k,y+r*k,z+s*(j?deep:0),q,r,1]},{reverse:s<0,seam:true,wear:.02,dirt:.05})
}
/** Tyre and wheel about the X axis, centred on the origin of its rig. */
function wheel(w,id,R,wide,x,s,{rim=.66,spokes=5,color=alloy}={}) {
  const h=wide/2,n=w.detail(36,20,12),r=R*rim
  // Profiles are drawn once for the +X side and mirrored for the other.
  const out=list=>s>0?list:list.map(([q,a])=>[q,-a]).reverse()
  turned(w,id+'.tyre','rubber',tyre,[[r,-h*.9],[R*.93,-h],[R,-h*.72],[R,h*.72],[R*.93,h],[r,h*.9]],{at:[x,0,0],axis:'x',n})
  turned(w,id+'.dish','steel',0x2a2b2d,out([[r*1.01,h*.5],[r*.4,h*.3],[0,h*.3]]),{at:[x,0,0],axis:'x',n})
  turned(w,id+'.rim','steel',color,out([[r*1.02,h*.80],[r*1.0,h*.92],[r*.93,h*.86]]),{at:[x,0,0],axis:'x',n})
  for (let i=0;i<spokes;i++) {const a=i/spokes*TAU;w.sweep(id+'.spoke.'+i,'steel',color,[[x+s*h*.70,0,0],[x+s*h*.82,r*.5*cos(a),r*.5*sin(a)],[x+s*h*.84,r*.97*cos(a),r*.97*sin(a)]],[.012,r*.13],{normal:[1,0,0],n:w.detail(8,6,4)})}
  turned(w,id+'.cap','steel',color,out([[r*.2,h*.6],[r*.19,h*.9],[0,h*.94]]),{at:[x,0,0],axis:'x',n:w.detail(16,10,6)})
}
function wheels(w,m,o) {
  for (const s of signs) {w.rig='rear';wheel(w,'rear.'+s,m.radius,m.tread,s*m.track,s,o);w.rig='front.'+s;wheel(w,'front.'+s,m.radius,m.tread,0,s,o)}
  w.rig='fixed'
}
const arch=(m,z,sill)=>m.axles.reduce((y,a)=>{const R=m.radius+.055,d=abs(z-a);return d<R?max(y,m.radius+sqrt(R*R-d*d)):y},sill)
const paint=(w,plan)=>/^#/.test(plan.style.finish)?Number('0x'+plan.style.finish.slice(1)):paints[plan.kind][Math.floor(rnd(w.seed,7)*paints[plan.kind].length)]
/** Dark underside with open wheel wells. */
function floorpan(w,m,y=m.sill+.12) {
  const [z0,z1]=m.ends,[a,b]=m.axles,R=m.radius+.07,k=m.track-m.tread/2-.05,g=.30
  for (const [i,[p,q,h]] of [[z0+g,a-R,m.half-.20],[a-R,a+R,k],[a+R,b-R,m.half-.07],[b-R,b+R,k-.08],[b+R,z1-g,m.half-.27]].entries()) if (q-p>.05)
    block(w,'floor.'+i,'rubber',dark,[[m.sill+.01,h,(q-p)/2,0,(p+q)/2],[max(y,m.radius*2),h,(q-p)/2,0,(p+q)/2]],{cut:.01})
}
function mirrors(w,at,z,y,color,{size=[.045,.07,.10],arm=.10}={}) {
  for (const s of signs) {
    const x=abs(at)*s
    w.sweep('mirror.arm.'+s,'rubber',trim,[[x-s*.02,y-.05,z],[x+s*arm,y-.01,z]],.016,{n:w.detail(8,6,4)})
    block(w,'mirror.'+s,'lacquer',color,[[y-size[1],size[2]*.8,size[0]*.8,x+s*arm,z],[y-size[1]*.6,size[2],size[0],x+s*arm,z],[y+size[1]*.7,size[2],size[0],x+s*arm,z],[y+size[1],size[2]*.75,size[0]*.7,x+s*arm,z]],{cut:.02})
  }
}

const emitters={
  cityCar(w,b,m) {
    const color=paint(w,b.plan),[z0,z1]=m.ends,H=m.half
    // Lower body: height of the shoulder and half width along the car.
    const line=[[z0,.62,.70],[z0+.10,.86,.80],[-1.5,.95,H],[.75,.93,H],[1.15,.90,H],[1.75,.78,.82],[z1-.09,.66,.72],[z1,.50,.62]],top=along(line,1),wide=along(line,2)
    const low=z=>arch(m,z,m.sill),body=(z,u)=>section(wide(z),low(z),max(top(z),low(z)+.02),.34,.035,u)
    shell(w,'body',color,stations(z0,z1,w.detail(26,16,10),m.axles,m.radius+.055,w.detail(12,8,6)),body)
    // Glasshouse from the bonnet over the roof to the tailgate.
    const roofs=[[-1.93,.90,.66],[-1.58,1.33,.755],[-1.25,1.42,.775],[-.55,m.roof-.012,.785],[.05,1.425,.785],[.32,1.35,.785],[1.02,.89,.74]],crown=along(roofs,1),span=along(roofs,2)
    // Straight screens read better than eased ones.
    const rise=z=>z>.22?mix(1.38,.88,(z-.22)/.80):z<-1.5?mix(.88,1.36,(z+1.93)/.43):crown(z),house=(z,u)=>section(span(z),.86,rise(z),.42,.21,u)
    const zs=stations(-1.93,1.02,w.detail(24,14,9))
    shell(w,'glass',pane,zs,house,{ends:false})
    patch(w,'roof',color,house,[.235,.765],[-1.52,.24],{nu:w.detail(16,9,6),nz:w.detail(16,9,5),off:.008})
    for (const s of signs) {
      const U=u=>s>0?u:1-u,strip=(id,u,p,q,r)=>w.sweep(id+'.'+s,'lacquer',color,path(w.detail(10,6,3),t=>{const z=mix(p,q,t),[x,y]=house(z,U(u));return [x,y,z]}),r,{n:w.detail(8,6,4),wear:.02})
      strip('pillar.a',.235,.99,.20,[.012,.032]);strip('rail',.225,.26,-1.55,[.012,.03])
      const post=(id,z,c,r)=>w.sweep(id+'.'+s,'lacquer',c,path(w.detail(8,5,3),t=>{const [x,y]=house(z-.10*t,U(.235*t));return [x,y,z-.10*t]}),r,{n:w.detail(8,6,4),normal:[0,0,1],wear:.02})
      post('pillar.b',-.27,trim,[.045,.010])
      patch(w,'pillar.c.'+s,color,house,s>0?[0,.24]:[.76,1],[-1.90,-1.36],{off:.009})
      // Seams of the doors, handles and a sill strip.
      for (const [i,z] of [.98,-.25,-1.05].entries()) if (w.lod!=='far') w.sweep('seam.'+i+'.'+s,'rubber',dark,path(6,t=>{const [x,y]=body(z,U(mix(.012,.20,t)));return [x,y,z]}),.004,{n:4,cap:false})
      if (w.lod!=='far') for (const [i,z] of [-.02,-.88].entries()) block(w,'handle.'+i+'.'+s,'lacquer',color,[[.80,.012,.075,s*(H-.006),z],[.825,.014,.08,s*(H-.006),z]],{cut:.006})
      block(w,'sill.'+s,'rubber',trim,[[m.sill,.02,.80,s*(H-.022),0],[m.sill+.07,.02,.80,s*(H-.004),0]],{cut:.01})
      // Lamps wrap around the corners.
      patch(w,'headlamp.'+s,lamp,body,s>0?[.17,.36]:[.64,.83],[z1-.30,z1-.05],{off:.014,mid:.5,nu:w.detail(14,8,4),nz:w.detail(14,8,4)});patch(w,'rearlamp.'+s,tail,body,s>0?[.10,.30]:[.70,.90],[z0+.015,z0+.17],{off:.006,mid:.5})
    }
    plate(w,'grille','rubber',dark,[0,.42,z1-.004],[.46,.075],1);plate(w,'number.front','lacquer',plateWhite,[0,.40,z1+.018],[.26,.055],1,{deep:.006,cut:.004})
    plate(w,'bumper.rear','rubber',trim,[0,.34,z0+.004],[.58,.09],-1);plate(w,'number.rear','lacquer',plateWhite,[0,.54,z0],[.26,.055],-1,{deep:.008,cut:.004})
    mirrors(w,.74,.70,.98,color,{arm:.17});floorpan(w,m);wheels(w,m)
  },
  parcelVan(w,b,m) {
    const color=paint(w,b.plan),[z0,z1]=m.ends,H=m.half
    const line=[[z0,1.96,.93],[z0+.06,m.roof-.05,.99],[-2.2,m.roof,H],[.6,m.roof,H],[1.05,2.28,.985],[1.35,2.04,.97]],crown=along(line,1),wide=along(line,2)
    const top=z=>z>1.20?z>2.12?mix(1.20,.80,((z-2.12)/(z1-2.12))**1.6):mix(2.19,1.20,(z-1.20)/.92):crown(z),half=z=>z>1.35?mix(.97,.80,((z-1.35)/(z1-1.35))**2):wide(z)
    const low=z=>arch(m,z,m.sill),body=(z,u)=>section(half(z),low(z),top(z),z>2.12?.36:mix(.24,.34,smooth(.6,2.12,z)),.05,u)
    shell(w,'body',color,stations(z0,z1,w.detail(30,18,11),m.axles,m.radius+.055,w.detail(12,8,6)),body)
    patch(w,'windscreen',pane,body,[.27,.73],[2.07,1.27].reverse(),{nu:w.detail(16,9,5),nz:w.detail(12,7,4),off:.010})
    for (const s of signs) {
            // Side window of the cab, narrowing towards the windscreen.
      w.skin('window.'+s,'lacquer',pane,w.detail(8,5,3),w.detail(8,5,3),(p,v)=>{
        const z=mix(.52,mix(1.86,1.36,p),v),y=mix(1.22,1.86,p);let a=0,c=.5
        for (let i=0;i<20;i++) {const k=(a+c)/2;if (body(z,k)[1]<y) a=k; else c=k}
        const [x]=body(z,a);return [s*(abs(x)+.006),y,z,p,v,1]
      },{reverse:s<0,wear:.02,dirt:.05})
      for (const [i,z] of [.42,-.95].entries()) if (w.lod!=='far') w.sweep('seam.'+i+'.'+s,'rubber',dark,path(8,t=>{const [x,y]=body(z,s>0?mix(.004,.20,t):1-mix(.004,.20,t));return [x,y,z]}),.005,{n:4,cap:false})
      block(w,'rub.'+s,'rubber',trim,[[.62,.014,.92,s*(H-.004),-.02],[.72,.014,.92,s*(H-.006),-.02]],{cut:.008})
      block(w,'handle.'+s,'rubber',trim,[[1.04,.014,.08,s*(H-.004),.62],[1.075,.014,.08,s*(H-.004),.62]],{cut:.006})
plate(w,'headlamp.'+s,'lacquer',lamp,[s*.62,.66,z1-.012],[.11,.075],1,{cut:.03})
      plate(w,'rearlamp.'+s,'lacquer',tail,[s*.80,.98,z0],[.07,.20],-1)
    }
    plate(w,'grille','rubber',dark,[0,.60,z1-.012],[.46,.11],1);plate(w,'number.front','lacquer',plateWhite,[0,.40,z1+.004],[.26,.055],1,{deep:.012,cut:.004})
    plate(w,'bumper.rear','rubber',trim,[0,.40,z0+.004],[.88,.10],-1);plate(w,'number.rear','lacquer',plateWhite,[0,.66,z0],[.26,.055],-1,{deep:.008,cut:.004})
    if (w.lod!=='far') plate(w,'gap.rear','rubber',dark,[0,1.30,z0+.012],[.006,.78],-1,{deep:.014,cut:.001})
    mirrors(w,.96,1.60,1.36,trim,{size:[.05,.16,.10],arm:.11});floorpan(w,m);wheels(w,m,{rim:.62,spokes:8,color:0x8a8d8f})
  },
  townBus(w,b,m) {
    const color=paint(w,b.plan),band=0x1f7f74,[z0,z1]=m.ends,H=m.half
    const edge=z=>{const d=min(z-z0,z1-z);return d<.22?1-.11*(1-d/.22)**2.2:1},low=z=>arch(m,z,m.sill)
    const body=(z,u)=>section(H*edge(z),low(z),m.roof-.12*(1-edge(z))/.11,.16,.015,u),zs=stations(z0,z1,w.detail(44,26,14),m.axles,m.radius+.055,w.detail(12,8,6))
    shell(w,'body',color,zs,body,{nu:w.detail(36,24,14)})
    const side=(id,s,[y0,y1],[a,c],tint,off)=>block(w,id,'lacquer',tint,[[y0,off,(c-a)/2,s*(H-.006),(a+c)/2],[y1,off,(c-a)/2,s*(H-.006),(a+c)/2]],{cut:.004,wear:.02,dirt:.05})
    const doors=[4.75,.55,-4.35],far=w.lod==='far'
    for (const s of signs) {
      // One ribbon of glass, divided by dark posts; doors only on the kerb side.
      side('glass.'+s,s,[m.belt,2.42],[z0+.28,z1-.24],pane,.010)
      if (!far) for (let i=0;i<8;i++) {const z=mix(z0+.28,z1-.24,(i+.5)/8);side('post.'+s+'.'+i,s,[m.belt,2.42],[z-.02,z+.02],dark,.014)}
      for (const [i,[p,q]] of [[z0+.25,m.axles[0]-.62],[m.axles[0]+.62,m.axles[1]-.62],[m.axles[1]+.62,z1-.25]].entries()) side('band.'+s+'.'+i,s,[.42,.60],[p,q],band,.008)
      if (s<0) for (const [i,z] of doors.entries()) {
        side('door.'+i,s,[.33,2.40],[z-.62,z+.62],pane,.016)
        for (const [j,d] of [-.62,0,.62].entries()) side('door.post.'+i+'.'+j,s,[.32,2.42],[z+d-.022,z+d+.022],trim,.020)
      }
      plate(w,'headlamp.'+s,'lacquer',lamp,[s*.86,.66,z1],[.17,.085],1,{cut:.04});plate(w,'blinker.'+s,'lacquer',amber,[s*.86,.53,z1],[.15,.02],1)
      plate(w,'rearlamp.'+s,'lacquer',tail,[s*.98,1.02,z0],[.07,.17],-1,{cut:.03})
    }
    plate(w,'windscreen','lacquer',pane,[0,1.62,z1],[1.06,.72],1,{cut:.10,deep:.018})
    plate(w,'sign.front','lacquer',dark,[0,2.60,z1],[.92,.13],1);plate(w,'sign.rear','lacquer',dark,[0,2.55,z0],[.30,.13],-1)
    if (!far) for (let i=0;i<9;i++) plate(w,'sign.letter.'+i,'lacquer',0xf0b13a,[-.62+i*.155,2.60,z1+.02],[.045,.06],1,{deep:.004,cut:.012})
    plate(w,'window.rear','lacquer',pane,[0,1.92,z0],[.95,.38],-1,{cut:.08});plate(w,'hatch.rear','rubber',trim,[0,.98,z0],[.80,.34],-1)
    plate(w,'bumper.front','rubber',trim,[0,.42,z1],[1.02,.09],1);plate(w,'number.front','lacquer',plateWhite,[0,.43,z1+.02],[.26,.055],1,{deep:.006,cut:.004});plate(w,'number.rear','lacquer',plateWhite,[0,.50,z0],[.26,.055],-1,{deep:.02,cut:.004})
    // Cooling and batteries on the roof.
    block(w,'pod.rear','lacquer',color,[[m.roof-.05,.86,1.35,0,-3.4],[m.roof+.07,.84,1.32,0,-3.4],[m.roof+.095,.78,1.24,0,-3.4]],{cut:.06})
    block(w,'pod.front','lacquer',color,[[m.roof-.05,.80,.95,0,1.6],[m.roof+.07,.78,.92,0,1.6],[m.roof+.095,.72,.85,0,1.6]],{cut:.06})
    mirrors(w,1.20,5.86,2.10,trim,{size:[.05,.18,.11],arm:.12});floorpan(w,m);wheels(w,m,{rim:.60,spokes:10,color:0x8a8d8f})
  },
  signalPost(w,b,m) {
    const n=w.detail(24,14,8),glass=[0x3a1414,0x33270f,0x12301d],shine=[0xff3524,0xffb01c,0x2fe08a],o={wear:.03,dirt:.12}
    turned(w,'base','steel',trim,[[.11,0],[.11,.03],[.075,.06],[.075,.34],[m.radius,.38]],{n})
    turned(w,'post','steel',trim,[[m.radius,.36],[m.radius,m.height-.02],[.03,m.height],[0,m.height]],{n})
    /** Head with round lenses, a hood over each one. */
    const head=(id,ys,r,z,rigs,colors,rig)=>{
      const mid=(ys[0]+ys[ys.length-1])/2,half=(ys[0]-ys[ys.length-1])/2+r*1.35,front=z+r*1.5
      w.rig=rig;block(w,id+'.case','lacquer',dark,[[mid-half,r*1.32,r*.75,0,z+r*.75],[mid+half,r*1.32,r*.75,0,z+r*.75]],{cut:r*.3,...o})
      for (const s of [0,1]) block(w,id+'.arm.'+s,'steel',trim,[[mid+(s?1:-1)*half*.72-.012,.02,z/2+.01,0,z/2],[mid+(s?1:-1)*half*.72+.012,.02,z/2+.01,0,z/2]],{cut:.004})
      for (const [k,y] of ys.entries()) {
        const disc=(name,color,d)=>turned(w,name,'lacquer',color,[[r*.94,d-.004],[r*.9,d+.006],[0,d+.012]],{at:[0,y,0],axis:'z',n,wear:0,dirt:0})
        w.rig=rig;disc(id+'.lens.'+k,colors[0][k],front+.004)
        for (const inside of [false,true]) w.skin(id+'.hood.'+k+(inside?'.inside':''),'lacquer',dark,n,1,(u,v)=>{
          const a=PI*mix(-.12,1.12,u),q=r*(1+.08*v),reach=r*1.25*(.35+.65*max(0,sin(a)))
          return [q*cos(a),y+q*sin(a),front+v*reach,u,v,1]
        },{reverse:inside,normalOffset:sheetThickness/2,wear:.02,dirt:.1})
        w.rig=rigs+k;disc(id+'.light.'+k,colors[1][k],front+.012)
      }
      w.rig='fixed'
    }
    head('main',m.lamps,m.lens,.07,'lamp.',[glass,shine],'fixed')
    head('repeater',m.repeater,.042,.06,'lamp.',[glass,shine],'fixed')
    // Standing and walking figure on square dark lenses, turned towards those who cross.
    const y=(m.figures[0]+m.figures[1])/2,z=.07
    w.rig='figures';block(w,'figures.case','lacquer',dark,[[y-.25,.13,.07,0,z+.07],[y+.25,.13,.07,0,z+.07]],{cut:.02,...o})
    for (const s of [0,1]) block(w,'figures.arm.'+s,'steel',trim,[[y+(s?.17:-.17)-.012,.02,z/2+.01,0,z/2],[y+(s?.17:-.17)+.012,.02,z/2+.01,0,z/2]],{cut:.004})
    for (const [k,cy] of m.figures.entries()) {
      const c=k?0x37e892:0xff4030,f=z+.1405
      w.rig='figures';block(w,'figures.lens.'+k,'lacquer',[0x2a1212,0x10261a][k],[[cy-.1,.1,.004,0,z+.141],[cy+.1,.1,.004,0,z+.141]],{cut:.002,wear:0,dirt:0})
      w.rig='figure.'+k;const F=f+.012
      turned(w,'figure.'+k+'.head','lacquer',c,[[.016,F-.004],[.016,F],[0,F+.001]],{at:[0,cy+.066,0],axis:'z',n:w.detail(12,8,6),wear:0,dirt:0})
      const bar=(id,p,q,r)=>{const l=Math.hypot(q[0]-p[0],q[1]-p[1]),a=[-(q[1]-p[1])/l*r,(q[0]-p[0])/l*r];w.skin('figure.'+k+'.'+id,'lacquer',c,1,1,(u,v)=>{const x=mix(p[0],q[0],v)+a[0]*(1-2*u),t=mix(p[1],q[1],v)+a[1]*(1-2*u);return [x,cy+t,F,u,v,1]},{wear:0,dirt:0})}
      bar('trunk',[0,-.012],[0,.046],.017)
      if (k) {bar('leg.0',[-.034,-.078],[0,-.008],.009);bar('leg.1',[.034,-.074],[0,-.008],.009);bar('arm.0',[-.036,.004],[0,.040],.007);bar('arm.1',[.036,.006],[0,.040],.007)}
      else {bar('leg.0',[-.010,-.080],[-.010,-.008],.008);bar('leg.1',[.010,-.080],[.010,-.008],.008);bar('arm.0',[-.025,-.014],[-.021,.042],.006);bar('arm.1',[.025,-.014],[.021,.042],.006)}
    }
    w.rig='fixed';block(w,'button','lacquer',0xc9a21a,[[.98,.045,.03,0,m.radius+.022],[1.12,.045,.03,0,m.radius+.022]],{cut:.01,...o})
  },
}
export function emit(b,plan) { emitters[plan.kind](crafted(b),b,plan.measures) }
