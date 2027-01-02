import { Color } from 'three'
import { signs } from '../geometry.js'
import { X, Y, Z, add, sub, mul, cross, unit } from '../math.js'
import { TAU, mix, curve, path, rnd, smooth } from '../skin.js'
import { beam, pole, cord, turned, tone, oak, iron } from '../craft.js'
import { linePoint, hooks, paperCentre } from './festival-plans.js'

const {sin,cos,abs,PI}=Math
export const red=0x9b3527,gold=0xd49b40,blue=0x275360,ivory=0xe6d6ad
const brass=0xb58039,bronze=0x755130,leather=0x603826
const warm=[0xb9402a,0xe6ab48,0xeecf8a,0x973329,0xeecf8a,0xe6ab48,0xb9402a]
const metal=(w,id,x,y,z,profile,color=brass,n=w.detail(24,14,8),o={})=>
  turned(w,id,w.b.far?'wood':'brass',color,profile,{at:[x,y,z],n,wear:.26,dirt:.06,...o})

// Wax and a wick mark the insert. Only its last few millimetres emit.
function candle(w,id,[x,y,z],floor,wide) {
  const b=w.b,r=wide?.014:.009
  if(b.far){
    turned(w,id+'.wax','wood',0xede0b7,[[r,floor-y-(wide?0:.005)],[r,-.022],[.0018,-.012],[0,-.01]],
      {at:[x,y,z],n:5,wear:0,dirt:0})
  } else {
    turned(w,id+'.wax','paper',0xede0b7,[[r,floor-y],[r,-.025],[.9*r,-.022],[0,-.024]],
      {at:[x,y,z],n:w.detail(16,10,6),wear:0,dirt:0})
    w.sweep(id+'.wick','cloth',0x322921,[[x,y-.025,z],[x,y-.012,z],[x+.002,y-.007,z]],
      .0016,{n:5,dirt:0,wear:0})
  }
  w.rig='lit'
  const columns=b.detail(12,8,6)
  w.skin(id+'.light','glow',0xffd77b,columns,b.detail(8,5,3),(u,v)=>{
    const a=TAU*u,t=(sin(PI*v)**.7)*(.0105-.006*v)
    return [x+t*sin(a)+.002*v*v,y+mix(-.014,.018,v),z+t*cos(a),u,v,1]
  },{poles:true,seam:true,wear:0,dirt:0})
  w.rig='fixed'
}

// Cut foliage for woven festoons and tied bunches. The lamina opens
// from the cut stem, folds along its midrib and curls at the tip.
export function leaf(w,id,p,reach,facing,width,key,large=false) {
  const b=w.b,side=unit(cross(facing,reach)),n=unit(cross(reach,side))
  const c=tone(w,key,[0x485d26,0x697426,0x456331,0x819039,0x57742e,0x395333])
  const curl=(rnd(w.seed,key+111)-.61)*width,roll=(rnd(w.seed,key+77)-.5)*.8
  const nu=b.far?1:large&&b.near?4:2,nv=b.detail(large?11:7,large?6:4,2)
  w.skin(id,'cloth',c,nu,nv,(u,v,i,j)=>{
    const a=2*u-1,f=sin(PI*v)**.84
    const lobe=large?.99+.13*sin(v*PI*7+.35*a):1
    const r=width*f*lobe*(1.12-.32*v)*(j%2&&large?.93:1)
    const z=curl*v*v*(large?.18:1)+r*(.26*(1-abs(a))+a*(roll+.23*v))
    const pt=add(add(p,mul(reach,v)),add(mul(side,a*r),mul(n,z)))
    return [...pt,u*.18,v*.34,.71+.31*v+(a===0?.19:0)+.07*sin(57*v+key)]
  },{reverse:true,wear:0,dirt:.04})
}

// Pleated cockade. The tails share the end of the pin with the rosette.
export function rosette(w,id,p,n,r) {
  const b=w.b,x=cross(Y,n),at=(a,h,d)=>add(p,add(mul(x,r*a),[n[0]*r*d,r*h,n[2]*r*d]))
  for(const s of signs)w.skin(id+'.tail.'+s,'cloth',s<0?red:gold,b.detail(6,4,2),b.detail(10,5,2),(u,v)=>{
    const l=2*u-1,t=v*(2.08+.17*s+.24*abs(l))
    return [...at(l*.216+s*(.619*v+.085),-t,.07+.08*sin(v*7+s)+.083*v+.02*l*l),u*.19,v*.74,.98-.08*l*l]
  },{reverse:s>0,wear:.08,dirt:.05})
  for(const [k,size] of [1,.59].entries()){
    w.skin(id+'.pleat.'+k,'cloth',k?ivory:red,b.detail(56,28,k?6:14),b.detail(5,2,1),(u,v,i)=>{
      const a=TAU*u,t=(.126+.874*v)*size,f=i%2?1:-1
      return [...at(t*cos(a),t*sin(a),.21+.17*k+.133*t*f),u,v*.36,.82+.16*f+.15*v]
    },{seam:true,wear:.08,dirt:.058})
  }
  w.sweep(id+'.pin','wood',b.far?gold:iron,[add(p,mul(n,-.075)),at(0,0,.38)],.012,{n:b.detail(9,6,4)})
  if(!b.far)b.ball(id+'.stud','wood',at(0,0,.37),r*.202,{color:gold,n:b.detail(10,6,5),wear:.45})
}

export function festoon(w,id,a,d,n,drop,len) {
  const b=w.b,v=sub(d,a),run=unit(v)
  const at=t=>add(add(a,mul(v,t)),[n[0]*.026*sin(PI*t),-4*t*(1-t)*drop,n[2]*.026*sin(PI*t)])
  const count=Math.ceil(len*b.detail(22,16,10)),joints=path(count,at)
  cord(w,id+'.stems',joints,b.far?.033:.014,{n:w.detail(9,6,4),color:0x43532a,lay:.077})
  for(let i=1;i<count;i++) {
    const tangent=unit(sub(joints[i+1],joints[i-1])),left=unit(cross(tangent,n))
    for(const s of signs){
      const k=i*29+s,angle=.41+.55*rnd(w.seed,k+18)
      const reach=add(mul(tangent,.071+.038*rnd(w.seed,k)),add(mul(left,.071*s*angle),mul(n,.009+.019*rnd(w.seed,k+12))))
      leaf(w,id+'.leaf.'+i+'.'+s,joints[i],reach,n,.019+.009*rnd(w.seed,k+56),k)
    }
    if(!b.far){
      const k=i*47+119
      leaf(w,id+'.top.'+i,joints[i],add(mul(run,.061+.052*rnd(w.seed,k)),[n[0]*.032,-.026*sin(i*7),n[2]*.032]),n,.021,k)
    }
  }

}

// Mortised cross feet carry the full post. Face braces land on the two
// long arms in line with the pull of the cord.
export function standard(w,id,x,y,z) {
  const b=w.b,c=tone(w,x<0?8:9,oak)
  const foot=(label,a,d,side)=>beam(w,id+label,a,d,[.114,.09],{side,color:c,cut:.007})
  foot('.runner',[x-.42,.045,z],[x+.42,.045,z],Z)
  for(const s of signs) {
    foot('.toe.'+s,[x,.045,z+.054*s],[x,.045,z+.4*s],X)
    beam(w,id+'.brace.'+s,[x+.32*s,.083,z],[x+.038*s,.466,z],[.048,.052],
      {side:Z,color:tone(w,32+s,oak),key:32+s,cut:.004})
    if(!b.far)b.rod(id+'.peg.'+s,'wood',[x+.32*s,.057,z-.058],[x+.32*s,.057,z+.058],
      .009,{n:8,color:0x5c4230})
  }
  beam(w,id+'.upright',[x,.087,z],[x,y+.068,z],[.107,.107],{color:c,taper:.925,cut:.011,
    wear:(x,h)=>.17+.24*smooth(.28,.03,abs(h-y))})
  for(const k of [.111,.475,y-.047,y+.047])if(!b.far||k>1)
    beam(w,id+'.band.'+k,[x,k-.014,z],[x,k+.014,z],[k>1?.105:.112,k>1?.105:.112],
      {name:'wood',color:iron,cut:.011,rough:0})
  metal(w,id+'.cap',x,y,z,[[.064,.061],[.066,.068],[.053,.088],[.029,.095],[.042,.118],
    [.041,.138],[.015,.161],[0,.185]],brass,b.detail(16,10,6))
}

export function suspension(w,m) {
  const b=w.b
  for(const s of signs){
    const x=s*m.span/2,y=m.height
    standard(w,'post.'+s,x,y,0)
    // The standing end crosses the lashing at the front of the upright.
    cord(w,'lash.'+s,path(b.detail(108,54,24),t=>{
      const a=3*TAU*t,r=.058/Math.max(abs(cos(a)),abs(sin(a)))
      return [x+r*sin(a),y+.053*(t-.5),r*cos(a)]
    }),.0093,{n:b.detail(9,6,3)})
    cord(w,'hitch.'+s,[[x+.018*s,y-.026,.058],[x+.022*s,y,.077],
      [x,y+.02,.074],[x-.025*s,y+.008,.075],[x-.034*s,y-.052,.066],
      [x-.03*s,y-.18,.064]],.008,{n:b.detail(8,5,3),lay:0})
  }
  cord(w,'line',path((m.count+1)*b.detail(9,4,1),t=>linePoint(m,t)),.0078,{n:b.detail(11,7,4)})
}

export function lanternString(w,m) {
  suspension(w,m)
  hooks(m).forEach((hook,i)=>{
    const [x,y,z]=hook
    if(!w.b.far)for(const s of signs)cord(w,'knot.'+i+'.'+s,path(w.detail(20,10,4),
      t=>[x+s*(.006+.015*t),y+.011*sin(2*TAU*t),z+.011*cos(2*TAU*t)]),
      .0041,{n:w.detail(6,4,3),color:0x7d5536,lay:0})
    shade(w,m,hook,i)
  })
  lightState(w.b)
}
export function lightState(b) {
  b.bindings.set('lit',mesh=>{
    mesh.castShadow=false
    return ({state})=>{mesh.visible=state.light>0}
  })
  // Tinted paper catches some light on its inside. Keep that colour change
  // on this copy, leaving the shared material and the dry tint untouched.
  b.bindings.set('shade',mesh=>{
    const a=mesh.geometry.attributes.color,base=a.array.slice()
    let last
    return ({state:{light}})=>{
      if(last===light)return
      last=light
      for(let i=0;i<base.length;i+=3){
        a.array[i]=base[i]*(1+.62*light)+.14*light
        a.array[i+1]=base[i+1]*(1+.7*light)+.046*light
        a.array[i+2]=base[i+2]+.012*light
      }
      a.needsUpdate=true
    }
  })
}

export function poleLantern(w,m) {
  const b=w.b,H=m.height,S=H-m.head,R=m.radius,n=8
  const lathe=(id,profile,color,n,opts)=>metal(w,id,0,S,0,profile,color,n,opts)
  // The brass shoe closes the shaft. Two worn leather grips interrupt the paint.
  pole(w,'staff',[0,.03,0],[0,S+.075,0],[.02,.018],{name:'wood',color:0x783323,bow:0,key:17,
    n:w.detail(16,10,6),wear:(x,y)=>.17+.56*smooth(.17,.05,abs(y-.8))})
  metal(w,'shoe',0,0,0,[[0,0],[.021,0],[.022,.008],[.022,.069],[.018,.073]],bronze)
  for(const [i,y] of [.83,1.34].entries()){
    const r=.022-i*.001
    turned(w,'grip.'+i,b.far?'wood':'cloth',leather,[[r-.003,-.129],[r,-.128],[r,.128],[r-.003,.129]],
      {at:[0,y,0],n:b.detail(16,10,6),wear:.77,dirt:.14})
    for(const s of signs)metal(w,'ferrule.'+i+'.'+s,0,y+.126*s,0,[[r-.003,-.008],[r+.002,-.008],[r+.002,.008],[r-.003,.008]],brass,b.detail(16,10,6))
    if(b.near)w.sweep('seam.'+i,'cloth',0x4c3021,path(136,t=>[r*sin(9*TAU*t),y-.12+.24*t,r*cos(9*TAU*t)]),.00085,{n:4,wear:.46})
  }
  lathe('socket',[[.018,0],[.024,.005],[.024,.043],[.028,.046],[.025,.057],[.019,.063],
    [.019,.081],[.031,.083],[.034,.095],[.026,.108],[.023,.113]],brass)
  lathe('pan',[[.022,.104],[.039,.109],[.065,.128],[R+.004,.132],[R+.004,.142],
    [R-.005,.145],[.036,.145],[.03,.153],[.018,.153],[0,.153]],bronze,n)
  lathe('cup',[[.018,.148],[.021,.151],[.021,.175],[.024,.177],[.024,.182],[.014,.182]],brass)
  candle(w,'candle',m.flame,S+.17,true)
  const wall=(i,h,r=R)=>[r*sin(TAU*i/n),S+h,r*cos(TAU*i/n)]
  for(let i=0;i<n;i++) {
    w.sweep('mullion.'+i,'brass',brass,[wall(i,.14),wall(i,.374)],.0046,{n:w.detail(8,6,4),wear:.4})
    // Each clear pane ends inside the two vertical brass channels.
    w.skin('pane.'+i,'window',0xb7bf9c,1,1,(u,v)=>[...wall(i+u,.142+v*.229,R-.001),u,v,1],{dirt:.06,wear:0})
    if(!b.far) {
      const rail=(j,x,y)=>wall(j+x,y,(R+.0008)*cos(PI/n)/cos(TAU*(x-.5)/n))
      for(const s of signs) {
        const f=t=>rail(i,.5+s*.48*(1-t),.352-.044*t**.68)
        w.sweep('arch.'+i+'.'+s,'brass',brass,path(b.detail(7,4,2),f),.0025,{n:b.detail(6,4,3)})
        const g=t=>rail(i,.5+s*.48*t,.179-.033*t)
        w.sweep('guard.'+i+'.'+s,'brass',bronze,path(b.detail(7,4,2),g),.0022,{n:5})
      }
    }
  }
  lathe('hood',[[R-.004,.363],[R+.009,.369],[R+.009,.38],[.071,.383],[.058,.402],
    [.045,.432],[.045,.446],[.039,.452],[.036,.452]],brass,n)
  for(let i=0;i<n;i++)
    w.sweep('vent.'+i,'brass',bronze,[wall(i,.447,.038),wall(i,.49,.038)],.006,{n:w.detail(6,5,4)})
  lathe('cap',[[.036,.484],[.05,.488],[.052,.493],[.041,.499],[.025,.514],[.012,.52],[0,.522]],brass,n)
  lathe('finial',[[.01,.51],[.013,.522],[.009,.53],[.016,.537],[.016,.546],[.008,.556],[0,.57]],brass,b.detail(16,10,6))
  lightState(b)
}

function shade(w,m,hook,i) {
  const [x,y,z]=paperCentre(m,hook),b=w.b,near=b.near,far=b.far,r=m.radius,h=m.half
  const id='lantern.'+i,base=new Color(warm[i%warm.length]),ink=new Color(0x9d3e2a),straw=new Color(0xf6d797)
  const nr=b.detail(96,80,40),rows=b.detail(36,18,6),step=nr/8
  const radius=v=>r*(.46+.54*Math.max(0,sin(v*PI))**.61)
  const p=(a,v,q=0)=>[x+(radius(v)+q)*sin(a),y+(2*v-1)*h,z+(radius(v)+q)*cos(a)]
  // Printed bellows with an unpleated selvage glued into each bentwood rim.
  w.rig='shade'
  w.skin(id+'.paper','paper',base,nr,far?rows:rows+2,(u,v,k,j)=>{
    const print=j>rows/3&&j<=2*rows/3+1
    if(!far){
      j-=j>2*rows/3+1?2:print?1:0
      v=j/rows
    }
    const fold=near&&j%2?-.0045:0,margin=abs(v-.5)
    let dye=margin>.418?ink:base
    if(!far){
      // Lay the print edges into the pleats. Paired columns share a
      // position but can take ink of two different colours.
      const d=abs(j-rows/2)*36/rows,outer=d>6?.333:.4*(1-d/6),inner=d>6?.167:.203*Math.max(0,1-d/3)
      const l=k%step,c=abs(l-step/2)
      const du=c===step/2?.5:c===5?.25+.5*outer:c>=3?outer:c>=1?inner:0
      u=(Math.floor(k/step)+Math.sign(l-step/2)*du+.5)/8
      if(print&&c<=3)dye=c<2?ink:straw
    } else {
      // The simpler cut keeps all eight diamonds. At distance the last
      // row narrows to the eight corners of the rim.
      const l=k%step,d=abs(j-rows/2),spread=d===0?.4:0
      const offset=!l||d===rows/2?0:l<=2?.5-spread:.5+spread
      u=(Math.floor(k/step)+offset)/8
      if(d<=1&&l>=2&&l<=3)dye=base.g>.3?ink:straw
    }
    const a=TAU*u,q=.75+.21*sin(PI*v)+(near&&j%2?-.19:0)
    return [...p(a,v,fold),u*2,v*.8,q+.037*sin(5*a+v),0,dye]
  },{seam:true,wear:0,dirt:.035})
  w.rig='fixed'
  for(const s of signs){
    const y0=y+s*h,a=r*.46,bore=s<0?0:a-.005
    const profile=far?[[bore,-.009],[a+.006,-.009],[a+.006,.009],[bore,.009]]:
      [[a-.006,-.01],[a+.006,-.01],[a+.007,.006],[a+.005,.012],[a-.006,.012],[a-.006,-.01]]
    turned(w,id+'.rim.'+s,'wood',0x573321,profile,{at:[x,y0,z],n:b.detail(28,16,8),wear:.36})
    if(!far)turned(w,id+'.gilt.'+s,'brass',gold,[[a+.0074,-.002],[a+.0074,.002]],
      {at:[x,y0,z],n:b.detail(28,16,8)})
  }
  if(!far)for(let k=0;k<8;k++) {
    // Splints bind the outer ridges to both hoops.
    const a=k*TAU/8
    w.sweep(id+'.rib.'+k,'wood',0x87532e,path(b.detail(18,9,4),t=>p(a,t,.0011)),.00145,
      {n:4,cap:false,dirt:.13})
  }
  const baseY=y-h
  if(!far)turned(w,id+'.tray','wood',0x713925,[[0,-.007],[.055,-.007],[.055,.005],[0,.005]],
    {at:[x,baseY,z],n:b.detail(24,14,8)})
  if(!far)metal(w,id+'.cup',x,baseY,z,[[.019,.003],[.015,.009],[.015,.028],[.009,.028]],bronze,12)
  candle(w,id,[x,y,z],baseY+.014,false)
  const a=r*.466
  const top=hook[1]-.014
  if(!far)w.sweep(id+'.ring','steel',iron,path(b.detail(16,10,6),
    t=>[x,hook[1]-.004-.015*cos(t*TAU),z+.015*sin(t*TAU)]),.0026,{n:b.detail(6,4,3),closed:true,normal:X})
  const bail=[[x-a,y+h,z],[x-a,y+h+.038,z],[x-a*.62,top-.012,z],[x,far?hook[1]:top,z],
    [x+a*.62,top-.012,z],[x+a,y+h+.038,z],[x+a,y+h,z]]
  w.sweep(id+'.bail',far?'wood':'steel',iron,far?bail:curve(bail,b.detail(24,12,6)),.0025,{n:b.detail(7,5,3)})
  if(!far)for(const s of signs)
    b.ball(id+'.pin.'+s,'brass',[x+s*(a+.005),y+h,z],.005,{n:8,color:brass})
}

export function paperLantern(w,m) {
  const b=w.b,pts=[m.stick,[-.327,.266,0],[-.283,.823,0],[-.231,1.056,0],
    [-.14,1.163,0],[-.034,1.201,0],m.hook,[.156,1.212,0]]
  const stick=curve(pts,w.detail(66,36,16))
  w.sweep('stick','wood',0x926132,stick,t=>.016-.0085*t,{n:b.detail(12,8,6),wear:(x,y)=>.2+.63*smooth(.18,.05,abs(y-.27))})
  metal(w,'heel',m.stick[0],0,0,[[0,0],[.0175,0],[.0175,.028],[.015,.031]],bronze,12)
  for(const s of signs) {
    const y=.266+s*.097
    metal(w,'grip.'+s,-.345+.068*y,y,0,[[.014,-.008],[.017,-.008],[.017,.008],[.014,.008]],bronze,12)
  }
  const [x,y,z]=m.hook
  for(const s of signs)cord(w,'tie.'+s,path(b.detail(28,12,5),
    t=>[x+s*(.006+.014*t),y+.011*sin(t*TAU*2),z+.011*cos(t*TAU*2)]),
    .0036,{n:b.detail(6,4,3),color:red,lay:0})
  shade(w,m,m.hook,0)
  lightState(b)
}
