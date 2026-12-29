import { bend, circle, signs, paintOf } from '../geometry.js'
import { add, mul } from '../math.js'
import { funnelRest, wormRest } from './cellar-plans.js'
import { tau, oak, oakDark, oakPale, beech, ash, iron, ironBright, tin, brassTone, wicker, wickerDark,
  leather, corkTone, staves, stave, hoop, strap, helix, boards, studs, grain } from './cellar-parts.js'

// A near plate grows by its bevel. Ground and bearing outlines start this much inside.
const skin=b=>b.near?.0008:0
const lerp=(a,b,t)=>a+(b-a)*t
const smooth=t=>{const k=Math.min(1,Math.max(0,t));return k*k*(3-2*k)}

// ---------------------------------------------------------------- cooperage

function wineBarrel(b,plan) {
  const m=plan.measures,R=m.bilge,half=m.length*.5,t=m.stave,cy=R
  const radius=z=>m.head+(R-m.head)*(1-(z/half)**2)
  const wall=(a,z,k=0)=>{const r=radius(z)-k*t;return [r*Math.cos(a),cy+r*Math.sin(a),z]}
  const count=b.detail(26,18,10),top=count/4-.5,span=tau/count
  const stains=(x,y,z)=>.1+(y>2*R-.08&&Math.abs(z)<.14?.5:0)+(y<.07?.38:0)
  b.rig='fixed'
  staves(b,plan,'stave',{count,stations:b.detail([0,.05,.13,.24,.37,.5,.63,.76,.87,.95,1],[0,.1,.28,.5,.72,.9,1],[0,.25,.5,.75,1]),
    at:(a,v,k)=>wall(a,(v-.5)*m.length,k),skip:i=>!b.far&&i===top,wear:.36,dirt:stains})
  if (!b.far) {
    // The bung stave is bored through: two full-width lengths and two cheeks around the hole.
    const rb=m.bungRadius,ha=span*.5-.0022,cuts=b.detail(8,4,4),run=b.detail([0,.2,.45,.7,.9,1],[0,.35,.75,1],[0,1])
    const bored={color:oakPale,wear:.42,dirt:stains}
    const zs=Array.from({length:cuts+1},(_,j)=>-rb*Math.cos(Math.PI*j/cuts))
    stave(b,'stave.bung.back',(u,v,k)=>wall(Math.PI/2+lerp(-ha,ha,u),lerp(-half,-rb,v),k),[0,.5,1],run,bored)
    stave(b,'stave.bung.front',(u,v,k)=>wall(Math.PI/2+lerp(-ha,ha,u),lerp(rb,half,v),k),[0,.5,1],run,bored)
    for (const s of signs) stave(b,'stave.bung.cheek.'+s,(u,z,k)=>{
      const c=Math.sqrt(Math.max(0,rb*rb-z*z))/R
      return wall(Math.PI/2+(s>0?lerp(c,ha,u):lerp(-ha,-c,u)),z,k)
    },[0,1],zs,bored)
  }
  // Heads of jointed boards sit in the croze behind the chime.
  const zc=half-m.headInset,thick=.024,rh=radius(zc)-t+.004,n=b.detail(5,3,1)
  boards(b,plan,'head.front',rh,rh,n,thick,{at:[0,cy,zc],
    hole:{board:(n-1)/2,points:circle(m.tapRadius,b.detail(16,10,8),0,m.tap[1]-cy)}})
  boards(b,plan,'head.back',rh,rh,n,thick,{at:[0,cy,-zc]})
  // Driving the tap pushes this cork into the cask.
  b.rod('tap.cork','wood',[0,m.tap[1],m.tap[2]-thick+.002],[0,m.tap[1],m.tap[2]-.004],m.tapRadius+.0005,{color:corkTone,n:b.detail(16,12,8),dirt:.3})
  const widths=[.035,.035,.04]
  for (const s of signs) m.hoopZ.forEach((z,i)=>{
    const z0=s*z-widths[i]*.5,z1=s*z+widths[i]*.5
    hoop(b,'hoop.'+['bilge','quarter','head'][i]+'.'+s,(a,q)=>wall(a,q),z0,z1,.003,{wear:.46,dirt:.24})
    if (b.near) studs(b,'hoop.rivet.'+i+'.'+s,[-.008,.008].map(dz=>{
      const a=Math.PI/2+.62*s,r=radius(s*z+dz)+.0034
      return [r*Math.cos(a),cy+r*Math.sin(a),s*z+dz]
    }),.0038)
  })
  // Loose oak wedges, cut to the tangent of the bilge.
  const [x0,x1,depth]=m.chock,e=skin(b),xt=(x0+x1)*.5-.016,f=Math.asin(xt/R)
  const rise=x=>R-R*Math.cos(f)+Math.tan(f)*(x-xt)-e
  for (const s of signs) b.plate('chock.'+s,'wood',[[s*(x0+e),e],[s*(x1-e),e],[s*(x1-e),rise(x1)],[s*(x0+e),rise(x0)]],depth,
    {color:oakDark,wear:.5,dirt:.34})
  // Tapered bung wrapped in a strip of linen.
  b.rig='bung'
  const by=m.bung[1],br=y=>m.bungRadius+(y-by)*.1
  b.lathe('bung.plug','wood',[[0,by-t-.006],[br(by-t-.006),by-t-.006],[br(by+.022),by+.022],[br(by+.022)-.003,by+.028],[0,by+.0295]],
    {color:beech,n:b.detail(24,12,8),wear:.6,dirt:.3})
  if (!b.far) b.lathe('bung.linen','cloth',[[br(by)+.0005,by-.004],[br(by)+.006,by+.0015],[br(by)+.0035,by+.006],[br(by+.006),by+.006]],
    {color:0xcbb99a,n:b.detail(24,12,8),dirt:.5})
}

function caskStand(b,plan) {
  const m=plan.measures,[bw,bh,bt]=m.bearer,e=skin(b),Rs=m.saddleRadius+e
  const railY=m.railTop-m.rail[1]*.5,inner=m.cradleZ-bt*.5
  b.rig='fixed'
  // Each bearer is one plank on edge with a sawn saddle, relieved between its feet.
  const fa=Math.acos((m.axisY-bh+e)/Rs),n=b.detail(24,12,6),hw=bw*.5-e,fx=m.footX-.075
  const outline=[[-hw,e],[-fx,e],[-fx+.05,.045],[-.08,.062],[.08,.062],[fx-.05,.045],[fx,e],[hw,e],[hw,bh-e]]
  for (let k=0;k<=n;k++) {
    const f=fa-2*fa*k/n
    outline.push([Rs*Math.sin(f),m.axisY-Rs*Math.cos(f)])
  }
  outline.push([-hw,bh-e])
  const mortise=x=>[[x-.019,railY-.029],[x+.019,railY-.029],[x+.019,railY+.029],[x-.019,railY+.029]]
  for (const s of signs) {
    b.plate('bearer.'+s,'wood',outline,bt,{at:[0,0,s*m.cradleZ],holes:[mortise(-m.railX),mortise(m.railX)],
      color:grain(plan,'bearer',s,[oak,oakDark]),wear:(x,y)=>y>bh-.2&&Math.abs(x)<.28?.7:.3,dirt:(x,y)=>y<.05?.6:.16})
    b.box('rail.'+s,'wood',[s*m.railX,railY,0],[m.rail[0],m.rail[1],2*inner],{color:oak,radius:.004,wear:.34,dirt:.2})
    for (const f of signs) {
      // Through tenon, locked outside the bearer by a tapered tusk.
      const z0=f*inner,z1=f*m.rail[2]*.5
      b.box('rail.tenon.'+s+'.'+f,'wood',[s*m.railX,railY,(z0+z1)*.5],[.034,.054,Math.abs(z1-z0)],{color:oak,radius:.003,wear:.4})
      b.box('rail.tusk.'+s+'.'+f,'wood',[s*m.railX,railY+.004,f*(m.cradleZ+bt*.5+.012)],[.012,.118,.024],
        {color:oakDark,rot:[f*.1,0,0],radius:.002,wear:.5})
    }
  }
  // Wedge board, level with the underside of the cask.
  b.box('board','wood',[0,m.saddleY-m.board[1]*.5,0],m.board,{color:oakPale,radius:.003,wear:.44,dirt:.26})
  if (!b.far) studs(b,'board.nail',signs.flatMap(s=>signs.map(f=>[s*m.railX,m.saddleY+.0004,f*m.board[2]*.3])),.0045,{flat:true,color:iron})
}

function woodenTub(b,plan) {
  const m=plan.measures,H=m.height,[tx,tz]=m.top,[bx,bz]=m.bottom
  const wall=(a,y,k=0)=>{const v=y/H;return [(lerp(bx,tx,v)*.5-k*m.wall)*Math.sin(a),y,(lerp(bz,tz,v)*.5-k*m.wall)*Math.cos(a)]}
  b.rig='fixed'
  staves(b,plan,'stave',{count:b.detail(26,18,10),stations:b.detail([0,.25,.5,.75,1],[0,.5,1],[0,1]),
    at:(a,v,k)=>wall(a,v*H,k),wear:.4,dirt:(x,y)=>y<.09?.46:.16})
  // Two ear staves rise above the rim. A foot, two cheeks and a crown leave the hand slot open.
  const [gw,gh]=m.grip,r=gh*.5,rise=m.earRise,slotY=rise*.6,cuts=b.detail(6,4,2),us=b.detail([0,.25,.5,.75,1],[0,.5,1],[0,.5,1])
  const widthAt=y=>{const q=y/rise;return q<.55?lerp(.08,.077,q/.55):q<.86?lerp(.077,.062,(q-.55)/.31):lerp(.062,.032,(q-.86)/.14)}
  const slotAt=y=>gw*.5-r+Math.sqrt(Math.max(0,r*r-(y-slotY)**2))
  const ys=Array.from({length:cuts+1},(_,j)=>slotY-r*Math.cos(Math.PI*j/cuts))
  for (const s of signs) {
    const ear=(x,y,k)=>wall(s*Math.PI/2+x/(tz*.5),H+y,k),worn={color:oakPale,wear:.72,dirt:.14}
    const full=(u,y,k)=>ear(lerp(-widthAt(y),widthAt(y),u),y,k)
    stave(b,'ear.'+s+'.foot',full,us,[0,slotY-r],worn)
    stave(b,'ear.'+s+'.crown',full,us,[slotY+r,rise*.86,rise],worn)
    for (const f of signs) stave(b,'ear.'+s+'.cheek.'+f,(u,y,k)=>ear(f>0?lerp(slotAt(y),widthAt(y),u):lerp(-widthAt(y),-slotAt(y),u),y,k),[0,1],ys,worn)
  }
  const fy=m.floor-.011,v=fy/H
  boards(b,plan,'floor',lerp(bx,tx,v)*.5-m.wall+.004,lerp(bz,tz,v)*.5-m.wall+.004,b.detail(5,3,1),.022,
    {at:[0,fy,0],rot:[Math.PI/2,0,0],dirt:.42})
  ;[[.05,.085],[.185,.215],[.325,.36]].forEach(([y0,y1],i)=>{
    hoop(b,'hoop.'+i,(a,y)=>wall(a,y),y0,y1,.003,{dirt:.22})
    if (b.near) studs(b,'hoop.rivet.'+i,[-.012,.012].map(d=>add(wall(.5+d/.3,(y0+y1)*.5),[.0015,0,.003])),.0038)
  })
}

function grapeHotte(b,plan) {
  const m=plan.measures,H=m.height,[tw,tf,tb]=m.top,[bw,bf,bb]=m.bottom,[sw,st]=m.strap,[y0,y1]=m.strapY
  // Rounded front, flat back. The exponent keeps the side tangent continuous.
  const wall=(a,y,k=0)=>{
    const v=y/H,w=lerp(bw,tw,v)*.5-k*m.wall,f=lerp(bf,tf,v)-k*m.wall,bk=lerp(bb,tb,v)-k*m.wall,c=Math.cos(a)
    return [w*Math.sin(a),y,c>=0?bk*(1-(1-c)**(f/bk)):f*c]
  }
  const topOf=a=>H+m.backRise*smooth((Math.cos(a)-.4)/.4)
  b.rig='fixed'
  staves(b,plan,'stave',{count:b.detail(22,14,10),stations:b.detail([0,.2,.4,.6,.8,1],[0,.5,1],[0,1]),
    at:(a,v,k,mid)=>wall(a,v*topOf(mid),k),tones:[oakPale,oak,beech],wear:.4,dirt:(x,y)=>y<.08?.5:.15})
  const n=b.detail(40,20,12),fy=m.floor-.007
  b.plate('floor','wood',Array.from({length:n},(_,i)=>{const p=wall(tau*i/n,fy,1);return [p[0]*1.012,p[2]*1.012]}),.014,
    {at:[0,fy,0],rot:[Math.PI/2,0,0],color:oak,bevel:0,dirt:.5})
  ;[[.04,.07],[.345,.37],[.64,.665]].forEach(([h0,h1],i)=>{
    hoop(b,'hoop.'+i,(a,y)=>wall(a,y),h0,h1,.0028,{dirt:.2})
    if (b.near) studs(b,'hoop.rivet.'+i,[-.01,.01].map(d=>add(wall(Math.PI+.4+d/.2,(h0+h1)*.5),[-.001,0,-.003])),.0035)
  })
  // Shoulder straps hang slack between riveted plates. A felt pad spares the back.
  const back=y=>lerp(bb,tb,y/H),lean=Math.atan2(tb-bb,H),mid=(y0+y1)*.5
  for (const s of signs) {
    const x=s*m.strapX,steps=b.detail(12,8,4),path=[]
    for (let i=0;i<=steps;i++) {
      const q=i/steps,y=lerp(y1,y0,q)
      path.push([x,y,back(y)+st*.5+.002+(m.strapSlack-st-.002)*Math.sin(Math.PI*q)**.8])
    }
    strap(b,'strap.'+s,'cloth',path,sw,st,[1,0,0],{color:leather,wear:.5,dirt:.2})
    for (const [name,y] of [['top',y1],['foot',y0]]) {
      b.box('strap.plate.'+name+'.'+s,'steel',[x,y,back(y)+.002],[sw+.012,.04,.008],{color:iron,rot:[lean,0,0],radius:.0015,wear:.5})
      if (!b.far) studs(b,'strap.rivet.'+name+'.'+s,[-.012,.012].map(d=>[x+d,y,back(y)+.0065]),.0032)
    }
    if (b.near) b.plate('strap.buckle.'+s,'steel',[[-.024,-.014],[.024,-.014],[.024,.014],[-.024,.014]],.003,
      {holes:[[[-.019,-.008],[.019,-.008],[.019,.008],[-.019,.008]]],at:path[Math.round(steps*.72)],rot:[.5,0,0],color:ironBright,wear:.5})
  }
  b.box('back.pad','cloth',[0,mid,back(mid)+.006],[2*m.strapX-sw-.03,y1-y0-.14,.012],{color:0x77705c,rot:[lean,0,0],radius:.005,dirt:.4})
}

function harvestHod(b,plan) {
  const m=plan.measures,H=m.height,rb=m.bottomRadius,rt=m.topRadius
  const wall=(a,y,k=0)=>{const r=lerp(rb,rt,y/H)-k*m.wall;return [r*Math.sin(a),y,r*Math.cos(a)]}
  b.rig='fixed'
  staves(b,plan,'stave',{count:b.detail(26,18,10),stations:b.detail([0,.33,.66,1],[0,.5,1],[0,1]),
    at:(a,v,k)=>wall(a,v*H,k),wear:.4,dirt:(x,y)=>y<.08?.48:.16})
  const fy=m.floor-.01,rf=lerp(rb,rt,fy/H)-m.wall+.004
  boards(b,plan,'floor',rf,rf,b.detail(4,2,1),.02,{at:[0,fy,0],rot:[Math.PI/2,0,0],dirt:.45})
  const band=.015
  ;[[.03,.065],[m.poleY-band,m.poleY+band],[H-.08,H-.05]].forEach(([y0,y1],i)=>
    hoop(b,'hoop.'+i,(a,y)=>wall(a,y),y0,y1,.003,{dirt:.22}))
  // Forged eyes stand off the middle hoop. Pins either side stop the poles sliding.
  const L=m.poleLength*.5,pr=m.poleRadius,eye=pr+.004,rh=lerp(rb,rt,m.poleY/H)+.003
  for (const f of signs) {
    b.lathe('pole.'+f,'wood',[[0,-L],[pr-.005,-L],[pr-.003,-L+.01],[pr-.003,-L+.16],[pr,-L+.22],[pr,L-.22],[pr-.003,L-.16],[pr-.003,L-.01],[pr-.005,L],[0,L]],
      {at:[0,m.poleY,f*m.poleZ],axis:[1,0,0],n:b.detail(16,12,8),color:ash,wear:(x)=>Math.abs(x)>L-.22?.8:.3,dirt:(x)=>Math.abs(x)>L-.22?.34:.1})
    for (const s of signs) {
      const x=s*m.lugX,z0=Math.sqrt(rh*rh-x*x)-.004,z1=m.poleZ-eye+.002
      b.ring('lug.eye.'+s+'.'+f,'steel',[x,m.poleY,f*m.poleZ],eye,.004,{axis:[1,0,0],color:iron,n:b.detail(24,16,12),wear:.6})
      b.box('lug.neck.'+s+'.'+f,'steel',[x,m.poleY,f*(z0+z1)*.5],[.026,.022,z1-z0],{color:iron,radius:.003,wear:.4})
      // Riveted foot plate, tangent to the hoop.
      const turn=Math.asin(m.lugX/rh),nx=s*Math.sin(turn),nz=f*Math.cos(turn)
      b.box('lug.foot.'+s+'.'+f,'steel',[rh*nx,m.poleY,rh*nz],[.07,.026,.007],{color:iron,rot:[0,f*s*turn,0],radius:.002,wear:.4})
      if (!b.far) {
        studs(b,'lug.rivet.'+s+'.'+f,[-.026,.026].map(d=>[rh*nx+d*nz+.004*nx,m.poleY,rh*nz-d*nx+.004*nz]),.0036)
        b.rod('pole.pin.'+s+'.'+f,'steel',[x+s*.022,m.poleY-pr-.004,f*m.poleZ],[x+s*.022,m.poleY+pr+.008,f*m.poleZ],.003,{color:ironBright,n:6})
      }
    }
  }
}

// ------------------------------------------------------------------ vessels

function demijohn(b,plan) {
  const m=plan.measures,R=m.radius,y0=m.base,top=m.coverTop,off=.009,F=m.foot
  const glass=[[0,y0],[R*.56,y0],[R*.75,y0+.012],[R*.92,.08],[R,.17],[R,.21],[R*.955,.27],[R*.83,.32],[R*.61,top],
    [.065,.395],[.04,.415],[m.neck,.44],[m.neck,m.lip-.018],[m.neck+.005,m.lip-.013],[m.neck+.005,m.lip-.003],[m.neck+.002,m.lip]]
  const glassAt=y=>{
    let i=2
    while (i<glass.length-1&&glass[i][1]<y) i++
    const [r0,h0]=glass[i-1],[r1,h1]=glass[i]
    return lerp(r0,r1,Math.min(1,Math.max(0,(y-h0)/(h1-h0))))
  }
  b.rig='fixed'
  b.lathe('glass.balloon','glass',[...glass,[m.neck-.004,m.lip],[m.neck-.005,.44],[.03,.42]],{color:0x2d5136,n:b.detail(48,24,12),
    shade:(x,y,z)=>.7+.3*Math.max(0,Math.cos(Math.atan2(z,x)*2))})
  b.lathe('cork','wood',[[0,m.lip-.03],[m.neck-.0055,m.lip-.03],[m.neck-.0035,m.lip],[m.neck-.002,m.lip+.012],[m.neck-.004,m.lip+.015],[0,m.lip+.015]],
    {color:corkTone,n:b.detail(24,12,8),dirt:.3})
  // Coiled willow foot and a woven underside keep the glass off the floor.
  b.lathe('cover.foot','wood',[[F-.03,.006],[F-.022,0],[F,0],[F+.006,.008],[F+.004,.022],[glassAt(.03)+.006,.032]],
    {color:wickerDark,n:b.detail(48,24,12),wear:.5,dirt:.5})
  b.lathe('cover.base','wood',[[0,.006],[F-.03,.006]],{color:wickerDark,n:b.detail(24,12,8),dirt:.6})
  const rc=glassAt(top)+off
  if (b.far) {
    b.lathe('cover.shell','wood',[.03,.08,.17,.21,.27,.32,top].map(y=>[glassAt(y)+off+.0063,y]),{color:wicker,n:12,wear:.4,dirt:.2})
  } else {
    b.lathe('cover.liner','wood',[.03,.05,.08,.12,.17,.21,.24,.27,.295,.32,.345,top].map(y=>[glassAt(y)+.004,y]),
      {color:0x4a3824,n:b.detail(48,24,12),dirt:.4})
    const stakes=b.detail(32,16,0),ring=b.detail(64,32,0),courses=b.detail(30,14,0)
    for (let i=0;i<stakes;i++) {
      const a=tau*i/stakes,path=[]
      for (let j=0;j<=8;j++) {
        const y=lerp(.03,top,j/8),r=glassAt(y)+off
        path.push([r*Math.sin(a),y,r*Math.cos(a)])
      }
      b.tube('cover.stake.'+i,'wood',path,.0035,{color:i%3?wickerDark:wicker,steps:b.detail(14,8,6),sides:b.detail(5,4,4),wear:.4,dirt:.15})
    }
    // Each course passes in front of and behind alternate stakes, offset row by row.
    for (let row=0;row<courses;row++) {
      const y=lerp(.045,top-.012,row/(courses-1)),r=glassAt(y)+off,path=[]
      for (let i=0;i<ring;i++) {
        const a=tau*i/ring,q=r+.0035*Math.sin(a*stakes*.5+row*Math.PI)
        path.push([q*Math.sin(a),y,q*Math.cos(a)])
      }
      b.tube('cover.course.'+row,'wood',path,b.detail(.0028,.005,.005),{closed:true,color:grain(plan,'course',row,[wicker,wickerDark,0xb38a52]),
        steps:ring,sides:b.detail(6,4,4),wear:.45,dirt:.14})
    }
  }
  b.ring('cover.collar','wood',[0,top,0],rc,.007,{color:wickerDark,n:b.detail(48,24,12),wear:.5})
  // Twisted willow handles spring from the collar and tuck into the weave.
  const hy=m.handleY
  for (const s of signs) {
    const path=[[s*rc,top-.002,0],[s*(rc+.03),top+.008,0],[s*(R-.006),hy+.012,0],[s*(R-.003),hy-.02,0],[s*(glassAt(hy-.045)+off+.002),hy-.045,0]]
    if (b.near) for (const f of signs) b.tube('handle.'+s+'.strand.'+f,'wood',path.map(([x,y],i)=>[x,y,f*.0042*Math.cos(i*1.9)]),.0045,
      {color:wicker,steps:20,sides:6,wear:.7,dirt:.2})
    else b.tube('handle.'+s,'wood',path,.007,{color:wicker,steps:b.detail(20,10,5),sides:b.detail(6,5,4),wear:.7})
  }
}

// ---------------------------------------------------------------- mechanisms

// Spur wheel on an X axis. Cut teeth only near, a plain pitch disc beyond.
function gearWheel(b,id,at,pitch,teeth,phase,half) {
  const root=b.near?pitch-.0028:pitch+.0028,hub=.014
  const section=pitch<.03?[[.006,-half],[root,-half],[root,half],[.006,half]]:
    [[.006,-half-.003],[hub,-half-.003],[hub,-half*.5],[root-.009,-half*.5],[root-.009,-half],[root,-half],
      [root,half],[root-.009,half],[root-.009,half*.5],[hub,half*.5],[hub,half+.003],[.006,half+.003]]
  b.lathe(id+'.wheel','steel',section,{at,axis:[1,0,0],n:b.detail(36,20,12),color:iron,wear:.5,dirt:.3})
  if (b.near) for (let i=0;i<teeth;i++) {
    const a=phase+tau*i/teeth
    b.box(id+'.tooth.'+i,'steel',[at[0],at[1]+pitch*Math.cos(a),at[2]+pitch*Math.sin(a)],[2*half,.0058,pitch*tau/teeth*.46],
      {rot:[a,0,0],radius:0,color:ironBright,wear:.7})
  }
}

function bottleWasher(b,plan) {
  const m=plan.measures,sy=m.spindleY,cy=m.crankY,[x0,x1,hz]=m.board,[by0,by1]=m.boardY,[b0,b1,br]=m.brush
  const [gr,gt]=m.gear,[pr,pt]=m.pinion,gx=m.gearX,e=skin(b),[p0,p1]=m.posts
  b.rig='fixed'
  for (const x of m.feetX) b.box('batten.'+(x<0?'brush':'crank'),'wood',[x,by0*.5,0],[.045,by0,2*hz-.012],{color:oakDark,radius:.003,dirt:.5})
  b.box('board','wood',[(x0+x1)*.5,(by0+by1)*.5,0],[x1-x0,by1-by0,2*hz],{color:beech,radius:.004,wear:.4,dirt:x=>x<m.tray[1]+.03?.4:.16})
  // Cast A-frames carry both shafts in bored and bushed bosses.
  const side=[[.05,by1+e],[.05,by1+.012],[.022,by1+.03],[.016,cy-.022],[.021,cy],[.016,cy+.022],[.014,sy-.022],[.02,sy],[.014,sy+.02-e]]
  const frame=[...side,...side.slice().reverse().map(([z,y])=>[-z,y])]
  const bore=y=>circle(.0078,b.detail(16,10,8),0,y)
  for (const [i,px] of m.posts.entries()) {
    b.plate('frame.'+i,'paint',frame,.012,{at:[px,0,0],rot:[0,Math.PI/2,0],holes:[bore(cy),bore(sy)],
      color:paintOf(plan),bevel:.0008,wear:.45,dirt:.2})
    if (!b.far) {
      for (const [name,y] of [['crank',cy],['spindle',sy]]) for (const f of signs) b.ring('frame.bush.'+name+'.'+i+'.'+f,'brass',
        [px+f*.0062,y,0],.0085,.0022,{axis:[1,0,0],color:brassTone,n:b.detail(20,12,8),sides:b.detail(6,4,4)})
      studs(b,'frame.bolt.'+i,signs.map(s=>[px,by1+.0125,s*.037]),.005,{flat:true,color:iron})
    }
  }
  b.rod('frame.tie','steel',[p0,.085,0],[p1,.085,0],.005,{color:iron})
  // Open zinc drip tray under the brush.
  const [t0,t1,tz]=m.tray,tc=(t0+t1)*.5
  b.box('tray.floor','zinc',[tc,by1+.0015,0],[t1-t0,.003,2*tz],{color:tin,radius:0,dirt:.5})
  for (const s of signs) {
    b.box('tray.side.'+s,'zinc',[tc,by1+.0125,s*(tz-.0015)],[t1-t0,.025,.003],{color:tin,radius:.001,wear:.4,dirt:.3})
    b.box('tray.end.'+s,'zinc',[tc+s*((t1-t0)*.5-.0015),by1+.0125,0],[.003,.025,2*tz-.006],{color:tin,radius:.001,wear:.4,dirt:.3})
  }
  // Brush spindle with its pinion. The twisted wire stem is held in a brass chuck.
  b.rig='brush'
  b.rod('spindle','steel',[p0-.05,sy,0],[gx+.01,sy,0],.0065,{color:ironBright,wear:.4})
  gearWheel(b,'pinion',[gx,sy,0],pr,pt,Math.PI+Math.PI/pt,.007)
  b.rod('brush.chuck','brass',[p0-.075,sy,0],[p0-.03,sy,0],.0095,{color:brassTone,wear:.5})
  b.rod('brush.stem','steel',[b0,sy,0],[p0-.07,sy,0],.003,{color:ironBright,n:6})
  b.lathe('brush.bristle','cloth',[[.004,b0-.012],[br*.7,b0-.01],[br,b0+.012],[br,b1-.012],[br*.55,b1],[.004,b1+.004]],
    {at:[0,sy,0],axis:[1,0,0],n:b.detail(24,12,8),color:0xcdb98f,dirt:.3})
  if (b.near) {
    b.rod('brush.chuck.screw','steel',[p0-.05,sy,.008],[p0-.05,sy,.019],.003,{color:iron,n:6})
    for (let i=0;i<54;i++) {
      const x=lerp(b0+.004,b1-.01,i/53),a=i*2.4,c=Math.cos(a),s=Math.sin(a)
      b.rod('brush.tuft.'+i,'cloth',[x,sy+.003*c,.003*s],[x,sy+(br+.002)*c,(br+.002)*s],.0014,{color:0xe0cfa6,n:4})
    }
  }
  // Crank shaft, driving wheel and handle turn as one.
  b.rig='crank'
  const ar=m.armRadius,[g0,g1]=m.gripX
  b.rod('crank.shaft','steel',[p0-.012,cy,0],[m.armX+.006,cy,0],.007,{color:ironBright,wear:.4})
  gearWheel(b,'gear',[gx,cy,0],gr,gt,0,.006)
  b.box('crank.arm','steel',[m.armX,cy+ar*.5,0],[.008,ar+.03,.022],{color:iron,radius:.004,wear:.5})
  b.rod('crank.pin','steel',[m.armX,cy+ar,0],[g1,cy+ar,0],.004,{color:ironBright,n:8})
  b.lathe('crank.grip','wood',[[.0042,g0],[.009,g0],[.0125,g0+.012],[.0115,g0+.04],[.013,g1-.012],[.009,g1-.001],[.0042,g1-.001]],
    {at:[0,cy+ar,0],axis:[1,0,0],n:b.detail(20,12,8),color:beech,wear:.75,dirt:.3})
  if (!b.far) b.ball('crank.boss','steel',[m.armX+.005,cy,0],[.004,.012,.012],{color:iron})
}

function barrelTap(b,plan) {
  const m=plan.measures,[tailR,tailL]=m.tail,[mouthR,drop,reach]=m.mouth,[bodyR,bodyH]=m.body,[keyW,keyTop]=m.key
  const y0=-bodyH*.5-.001,y1=bodyH*.5-.001,neckR=.0155,n=b.detail(32,16,8)
  const shankAt=s=>lerp(tailR,neckR,(s+tailL)/(tailL-.016))
  // Authored level in the tap frame. The rig lays it on its tail and spout.
  b.rig='tap'
  const shank=[[0,-tailL+.03],[m.bore,-tailL+.03],[m.bore,-tailL],[tailR,-tailL]]
  for (let k=0;k<4;k++) {
    const s=-tailL+.014+k*.016
    shank.push([shankAt(s),s],[shankAt(s)+.0013,s+.0015])
  }
  shank.push([neckR,-.016],[neckR,0])
  b.lathe('shank','brass',shank,{axis:[0,0,1],n,color:brassTone,wear:.5,dirt:(x,y,z)=>z<-.04?.4:.1})
  b.lathe('body','brass',[[.009,y0],[bodyR-.003,y0],[bodyR,y0+.004],[bodyR,y1-.004],[bodyR-.003,y1],[.0095,y1]],{n,color:brassTone,wear:.45,dirt:.12})
  b.ring('body.collar','brass',[0,0,-bodyR+.002],neckR+.001,.002,{axis:[0,0,1],color:brassTone,n,sides:b.detail(6,4,4)})
  // Swan spout ending in a hollow mouth.
  b.tube('spout.neck','brass',[[0,0,bodyR-.006],[0,-.001,reach-.023],[0,-.012,reach-.007],[0,-drop+.025,reach],[0,-drop+.01,reach]],.0095,
    {color:brassTone,steps:b.detail(20,10,5),sides:b.detail(12,8,6),wear:.4})
  b.lathe('spout.mouth','brass',[[0,-drop+.012],[.007,-drop+.012],[.007,-drop],[mouthR,-drop],[mouthR-.0005,-drop+.016],[.0095,-drop+.021]],
    {at:[0,0,reach],n,color:brassTone,wear:.5})
  // Tapered plug, drawn tight by the nut underneath, turned by a pierced wing.
  b.rig='key'
  b.lathe('plug.nut','steel',[[0,y0-.011],[.004,y0-.011],[.004,y0-.007],[.0095,y0-.007],[.0095,y0+.0005]],{n:6,color:ironBright,wear:.4})
  b.lathe('plug.stem','brass',[[.0105,y1-.0005],[.0105,y1+.004],[.0065,y1+.008],[.0065,keyTop-.02]],{n:b.detail(16,12,8),color:brassTone,wear:.5})
  const kb=keyTop-.024,hw=keyW*.5,e=skin(b)
  const half=[[.007,kb],[.012,kb+.007],[hw-.004,kb+.004],[hw-e,kb+.012],[hw-e,keyTop-.006],[hw-.006,keyTop-e],[.012,keyTop-.005]]
  b.plate('key.wing','brass',[...half,[0,keyTop-.008],...half.slice().reverse().map(([x,y])=>[-x,y])],.008,
    {holes:signs.map(s=>circle(.005,b.detail(12,8,6),s*.024,kb+.013)),color:brassTone,bevel:.0008,wear:.7,dirt:.1})
}

function bungPuller(b,plan) {
  const m=plan.measures,[sx,sh,sz]=m.shoe,half=m.span*.5,[hubR,hubTop]=m.hub,[rodR,gripY]=m.spindle,[scR,scL]=m.screw
  const hx=half+.007,cr=m.crown,bore=rodR+.0008,y0=m.tip,hl=m.handle[0]*.5,hr=m.handle[1]
  b.rig='fixed'
  for (const s of signs) b.box('shoe.'+s,'steel',[s*half,sh*.5,0],[sx,sh,sz],{color:iron,radius:.002,wear:.6,dirt:.3})
  // Forged bridge in one piece, legs first and back over the crown.
  b.plate('bridge','steel',[[-hx,.006],[-hx+.014,.006],[-hx+.014,.082],[-.04,.1],[-.016,.11],[.016,.11],[.04,.1],[hx-.014,.082],
    [hx-.014,.006],[hx,.006],[hx,.085],[.05,.112],[.02,cr],[-.02,cr],[-.05,.112],[-hx,.085]],.02,{color:iron,bevel:.0015,wear:.45,dirt:.15})
  b.lathe('hub','steel',[[bore,cr-.019],[hubR-.002,cr-.019],[hubR,cr-.015],[hubR,hubTop-.003],[hubR-.002,hubTop],[bore,hubTop],[bore,cr-.019]],
    {n:b.detail(24,16,8),color:ironBright,wear:.5})
  // The spindle slides in the hub without turning while the nut draws it up.
  b.rig='spindle'
  b.rod('spindle.rod','steel',[0,y0+scL-.002,0],[0,gripY,0],rodR,{color:ironBright,wear:.4,n:b.detail(12,8,6)})
  b.lathe('screw.core','steel',[[0,y0],[.0012,y0+.001],[scR*.6,y0+scL*.8],[rodR,y0+scL]],{n:b.detail(16,12,8),color:iron,wear:.6})
  b.tube('screw.thread','steel',helix([0,y0+.003,0],[0,1,0],[1,0,0],scL-.006,3.5,.002,scR-.0016,b.detail(28,14,7)),.0016,
    {color:ironBright,steps:b.detail(56,28,14),sides:b.detail(5,4,3),wear:.7})
  if (b.near) b.tube('spindle.thread','steel',helix([0,cr-.03,0],[0,1,0],[1,0,0],.125,.125*m.turns/m.travel,rodR,rodR,200),.0009,
    {color:iron,steps:200,sides:3})
  b.lathe('handle','wood',[[0,-hl],[.008,-hl],[hr,-hl+.012],[hr,-.02],[hr-.002,-.008],[hr-.002,.008],[hr,.02],[hr,hl-.012],[.008,hl],[0,hl]],
    {at:[0,gripY,0],axis:[1,0,0],n:b.detail(24,16,8),color:beech,wear:.75,dirt:.3})
  b.ball('handle.peen','steel',[0,gripY+hr-.0012,0],[.005,.002,.005],{color:ironBright})
  if (!b.far) b.ring('handle.ferrule','steel',[0,gripY-hr+.0015,0],rodR+.0025,.002,{color:ironBright,n:12,sides:4})
  b.rig='nut'
  b.lathe('nut.boss','brass',[[bore,hubTop+.0005],[.011,hubTop+.0005],[.011,hubTop+.013],[bore,hubTop+.013],[bore,hubTop+.0005]],
    {n:b.detail(16,12,8),color:brassTone,wear:.6})
  for (const s of signs) b.box('nut.wing.'+s,'brass',[s*.019,hubTop+.011,0],[.018,.016,.004],{color:brassTone,radius:.0018,wear:.8})
}

// ---------------------------------------------------------------- hand tools

function cooperMallet(b,plan) {
  const m=plan.measures,[hx,hy,hz]=m.head,[bo,bw,bx]=m.band,[r,reach]=m.handle,ay=m.axisY,o=bo*.5,c=.007,q=hy*.5-.0004
  b.rig='fixed'
  b.box('head','wood',[0,ay,0],[hx,hy,hz],{color:beech,radius:.004,wear:x=>Math.abs(x)>hx*.5-.02?.9:.35,dirt:.2})
  // Shrunk-on iron bands stop the faces splitting. The mallet rests on them.
  const ring=[[-o+c,-o],[o-c,-o],[o,-o+c],[o,o-c],[o-c,o],[-o+c,o],[-o,o-c],[-o,-o+c]]
  for (const s of signs) {
    b.plate('band.'+s,'steel',ring,bw,{holes:[[[-q,-q],[q,-q],[q,q],[-q,q]]],at:[s*bx,ay,0],rot:[0,Math.PI/2,0],
      color:iron,bevel:0,wear:.6,dirt:.2})
    if (!b.far) studs(b,'band.nail.'+s,[[s*bx,ay+o,-.02],[s*bx,ay+o,.02],[s*bx,ay,o],[s*bx,ay-.02,-o]],.0035)
    b.box('face.'+s,'wood',[s*(hx*.5+.0006),ay,0],[.0016,hy-.016,hz-.016],{color:0x9a7448,radius:.0007,wear:1,dirt:.4})
  }
  // Ash handle through the head, spread by a steel wedge on the far side.
  b.lathe('handle','wood',[[0,-hz*.5-.006],[r-.002,-hz*.5-.006],[r,-hz*.5-.003],[r,.09],[r-.0015,.16],[r+.002,.27],[r+.0015,.33],
    [r+.004,reach-.012],[r+.002,reach],[0,reach]],{at:[0,ay,0],axis:[0,0,1],n:b.detail(24,16,8),color:ash,
    wear:(x,y,z)=>z>.2?.85:.3,dirt:(x,y,z)=>z>.2?.35:.1})
  b.box('handle.wedge','steel',[0,ay,-hz*.5-.0062],[.0035,2*r-.006,.0012],{color:ironBright,rot:[0,0,.5],radius:0})
}

function corkscrew(b,plan) {
  const m=plan.measures,[len,hr]=m.handle,[wl,coil,wire]=m.worm,{d,u,root,full}=wormRest(m),hl=len*.5
  const on=s=>add(root,mul(d,s)),start=m.reach-wl
  b.rig='fixed'
  b.lathe('handle','wood',[[0,-hl],[.007,-hl],[.011,-hl+.005],[.0125,-hl+.018],[hr,-hl+.034],[hr,-.012],[hr-.002,-.008],[hr-.002,.008],
    [hr,.012],[hr,hl-.034],[.0125,hl-.018],[.011,hl-.005],[.007,hl],[0,hl]],{at:root,axis:[1,0,0],n:b.detail(24,16,8),color:beech,wear:.8,dirt:.3})
  // The shank passes through the handle and is peened over a washer behind it.
  b.rod('ferrule','brass',on(hr-.004),on(hr+.006),.0048,{color:brassTone,n:b.detail(12,8,6),wear:.5})
  b.rod('shank','steel',on(-hr+.002),on(start-.004),.0024,{end:wire,color:ironBright,n:b.detail(10,8,6)})
  b.ball('peen','steel',on(-hr+.0005),.0034,{color:iron,n:b.detail(10,8,6)})
  // Open worm. Its last full coil bears on the ground before the point thins out.
  const steps=b.detail(40,20,20),path=[on(start-.008)],phase=-Math.PI/2-tau*m.coils*full
  for (let i=0;i<=steps;i++) {
    const t=i/steps,a=phase+tau*m.coils*t,r=coil*Math.min(1,t/.08)*(t>full?(1-t)/(1-full):1)
    path.push(add(on(start+wl*t),add(mul([1,0,0],r*Math.cos(a)),mul(u,r*Math.sin(a)))))
  }
  b.tube('worm','steel',path,wire,{steps:b.detail(160,80,40),sides:b.detail(8,6,5),color:ironBright,wear:.5})
  b.ball('worm.point','steel',on(m.reach),wire*.95,{color:ironBright,n:6})
}

function tastingCup(b,plan) {
  const m=plan.measures,R=m.radius,lip=m.lip,F=m.foot,pewter=0xa9aaa3
  b.rig='fixed'
  // One spun bowl with a raised centre, open above and hollow under the foot ring.
  b.lathe('bowl.open','zinc',[[0,m.base],[F-.005,m.base],[F-.004,0],[F,0],[F+.001,.002],[R-.013,.006],[R-.005,.014],[R-.001,.021],
    [R-.0003,lip-.0015],[R,lip],[R-.0015,lip],[R-.0027,.021],[R-.0065,.0145],[R-.0145,.0072],[.02,.0052],[.008,.0058],[0,.0075]],
    {color:pewter,n:b.detail(48,24,12),wear:.55,dirt:(x,y)=>y<.004?.5:.12})
  // Bosses throw the light through a thin sample of wine.
  const bosses=b.detail(12,12,0)
  for (let i=0;i<bosses;i++) {
    const a=tau*(i+.5)/bosses
    b.ball('boss.'+i,'zinc',[(R-.0085)*Math.cos(a),.0125,(R-.0085)*Math.sin(a)],[.0032,.0016,.0032],{color:0xc2c3bb,n:b.detail(8,6,5),wear:.8})
  }
  b.ring('handle.ring','zinc',[R+.009,.0135,0],.0095,.002,{axis:[0,0,1],color:pewter,n:b.detail(24,16,12),sides:b.detail(6,5,4),wear:.7})
  b.box('handle.thumb','zinc',[R+.0105,lip-.001,0],[.023,.002,.016],{color:pewter,radius:.0009,wear:.85})
  if (!b.far) b.ball('handle.solder','zinc',[R-.0005,.0135,0],[.003,.006,.005],{color:0x8f918a,n:8})
}

function wineThief(b,plan) {
  const m=plan.measures,L=m.length,half=L*.5,[R,s0,s1]=m.bulb,T=m.tube,w=.0015,nk=.009,[h0,h1,hx]=m.handle,c=m.collar,tone=0x9db9a5
  // Blown in one piece. Wine enters at the tip and is held by a thumb on the top hole.
  const outer=[[m.tip,0],[m.tip+.0006,.004],[T,.06],[T,s0-.05],[R*.75,s0-.02],[R,s0],[R,s1],[R*.78,s1+.022],[nk,s1+.06],[nk,L-.02],
    [c,L-.016],[c,L-.003],[c-.002,L]]
  const inner=[[m.bore,L],[m.bore,L-.012],[nk-w,L-.022],[nk-w,s1+.06],[R*.78-w,s1+.022],[R-w,s1],[R-w,s0],[R*.75-w,s0-.02],[T-w,s0-.05],
    [T-w,.06],[m.tip-.0018,0],[m.tip,0]]
  b.rig='fixed'
  b.lathe('tube.open','glass',[...outer,...inner],{at:[0,R,-half],axis:[0,0,1],n:b.detail(32,16,8),color:tone,
    shade:(x,y)=>.75+.25*Math.min(1,y/(2*R)),dirt:(x,y,z)=>z<.08-half?.35:.05})
  const z0=h0-half,z1=h1-half
  b.tube('handle.loop','glass',bend([[nk-.002,R,z0],[hx-.004,R,z0+.004],[hx-.004,R,z1-.004],[nk-.002,R,z1]],.012,b.detail(5,3,2)),.004,
    {color:tone,steps:b.detail(28,14,8),sides:b.detail(8,6,4)})
  // Hanging cord, wedged where the chamber narrows.
  const cz=s1+.05-half
  b.ring('cord','cloth',[0,R,cz],nk+.0022,.0016,{axis:[0,0,1],color:0x8a7a5c,n:b.detail(16,12,8),sides:4})
  if (!b.far) b.ball('cord.knot','cloth',[0,R+nk+.004,cz],[.0035,.003,.0035],{color:0x8a7a5c,n:8})
}

function fillingFunnel(b,plan) {
  const m=plan.measures,L=m.length,[r0,neck]=m.spout,TH=m.throat,RM=m.rim,[h0,h1,rise]=m.handle,{angle,d,u,tip}=funnelRest(m),w=.001
  const coneAt=s=>TH+(RM-TH)*(s-neck)/(L-neck),at=(s,h)=>add(add(tip,mul(d,s)),mul(u,h))
  b.rig='fixed'
  // Outside from the spout tip to the rim, then back down the inside. Both ends stay open.
  b.lathe('body.open','zinc',[[r0,0],[r0+.0015,neck*.5],[TH,neck],[TH+.004,neck+.006],[RM-.003,L-.006],[RM,L],[RM-.002,L+.0015],
    [RM-.0045,L-.004],[TH+.004-w,neck+.006],[TH-w,neck],[r0+.0015-w,neck*.5],[r0-w,0],[r0,0]],
    {at:tip,axis:d,n:b.detail(56,28,12),color:tin,wear:.5,dirt:(x,y)=>y<.03?.45:.14})
  // A soldered rib keeps an air gap in the bung hole so the cask can breathe.
  b.rod('spout.vent','zinc',at(.004,r0+.0008),at(neck,TH+.0008),.0016,{color:0x8e9088,n:6})
  const mid=(h0+h1)*.5
  const loop=[[h0,coneAt(h0)-.001],[h0+.012,coneAt(h0+.012)+rise*.7],[mid,coneAt(mid)+rise],[h1-.012,coneAt(h1-.012)+rise*.8],[h1,coneAt(h1)-.001]]
  strap(b,'handle','zinc',bend(loop.map(([s,h])=>at(s,h)),.012,b.detail(4,2,1)),.022,.0016,[1,0,0],{color:tin,wear:.75,dirt:.12})
  if (!b.far) {
    studs(b,'handle.rivet',[h0+.004,h1-.004].map(s=>at(s,coneAt(s)+.0012)),.003)
    // Brass strainer seated above the throat.
    const seat=neck+.014,holes=b.near?[[0,0],...Array.from({length:6},(_,i)=>[.011*Math.cos(i*tau/6),.011*Math.sin(i*tau/6)])]:[]
    b.plate('strainer','brass',circle(coneAt(seat)-.0015,b.detail(24,12,8)),.0008,{at:at(seat,0),rot:[-angle,0,0],bevel:0,
      color:brassTone,dirt:.4,holes:holes.map(([x,y])=>circle(.003,8,x,y))})
  }
}

const emitters={wineBarrel,caskStand,woodenTub,grapeHotte,harvestHod,demijohn,bottleWasher,barrelTap,cooperMallet,bungPuller,
  corkscrew,tastingCup,wineThief,fillingFunnel}

/** Emits one cellar kind into the builder that the family dispatcher passes in. */
export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown cellar object '+plan.kind)
  make(b,plan)
  b.rig='fixed'
}
