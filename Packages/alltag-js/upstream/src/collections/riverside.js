import { Color, Matrix4 } from 'three'
import { signs, slot } from '../geometry.js'
import { X, Y, Z, add, sub, mul, unit, cross, point } from '../math.js'
import { TAU, path, mix, curve, smooth, rnd, noise } from '../skin.js'
import { crafted, beam, pole, cord, turned, tone, oak, pine, iron } from '../craft.js'
import { traps, fyke, creel, netting } from './riverside-parts.js'
import { netPoint, corkAt, leadAt, rackSeats, boardFrame, anchorBed } from './riverside-plans.js'
import { pairSweep, boatHook } from '../boat-tools.js'
import { wellBucket } from '../cooperage.js'

const {sin,cos,abs,PI,exp,sqrt}=Math
const black=new Color(0x171811),belly=new Color(0xc9c5aa),back=new Color(0x253631)
const fin=new Color(0xa34b2b),silver=new Color(0x959675),mark=new Color(0x293d35)

// Perch lying on its flank. Stations are fractions of total length
// [snout to tail, half depth, half breadth, offset of the lateral line].
const perchSections=[[0,0,0,.026],[.014,.028,.017,.024],[.054,.049,.032,.014],
  [.103,.073,.042,.005],[.176,.099,.056,0],[.24,.115,.064,-.004],[.342,.126,.069,-.01],
  [.455,.118,.064,-.007],[.56,.099,.05,.001],[.68,.077,.037,.008],
  [.766,.049,.025,.014],[.829,.035,.017,.018],[.858,.039,.013,.019],[.876,0,0,.02]]
function perch(w,id,L,place,seed) {
  const b=w.b,near=b.near,far=b.far,phase=rnd(w.seed,seed)*TAU
  const shape=x=>{
    const j=Math.max(1,perchSections.findIndex(([u])=>u>=x)),a=perchSections[j-1],d=perchSections[j]
    return a.map((v,k)=>mix(v,d[k],(x-a[0])/(d[0]-a[0])))
  }
  const bend=x=>.021*sin(x*5+phase)
  // The head and the thin peduncle settle lower than the full flank.
  const at=(x,y,z)=>place((x-.5)*L,(y-.027*smooth(.28,.025,x)-.038*smooth(.53,.945,x))*L,(z+bend(x))*L)
  const skin=(x,a,offset=0)=>{
    const [,h,r,z]=shape(x)
    return at(x,(r+offset)*cos(a),z+(h+offset)*sin(a))
  }
  const shade=(x,q)=>{
    const c=back.clone().lerp(silver,smooth(-.97,.2,q)).lerp(belly,smooth(.08,.84,q))
    if(x<.205)return c.lerp(new Color(0x87845d),.18+.16*sin(56*x+q*7))
    const v=(x-.182)*10.15+.1*sin(12*x+3*q+phase)+.17*q
    const stripe=(1-smooth(.067,.29,abs(v-Math.round(v))))*smooth(.61,-.58,q)
    return c.lerp(mark,.9*stripe)
  }
  const rows=w.detail(82,38,23)
  w.skin(id+'.flank',far?'wood':'lacquer',0xffffff,w.detail(28,16,8),rows,(u,v,i,j)=>{
    const a=TAU*u,x=.876*v,q=sin(a)
    const scales=near&&x>.21?.84+.25*rnd(w.seed,seed+i*194+j):1
    return [...skin(x,a),x*L/.28,u,scales*(.82+.2*cos(a)),0,shade(x,q)]
  },{poles:true,seam:true,wear:0,dirt:0})
  // Caudal rays fan out from the peduncle. Short central rays cut the fork.
  w.skin(id+'.tail','cloth',0xac6438,w.detail(20,12,6),w.detail(4,2,1),(u,v,i)=>{
    const q=2*u-1,x=mix(.833,.944+.063*abs(q)**1.44-.019*q**12,v)
    return [...at(x,-.009*v*v+.002*v*sin(q*30),.018+q*mix(.031,.094,v)),u*.22,v*.2,
      .58+.25*(i%2)+.16*v+.08*sin(q*12)]
  },{wear:0,dirt:0})
  // Two distinct dorsals, a dark distal blotch, reddish pelvic and anal fins.
  for(const [name,start,end,height,side,spines] of [
    ['spiny',.265,.535,.052,-1,14],['soft',.547,.717,.048,-1,12],
    ['anal',.58,.695,.05,1,7],['pelvic',.267,.32,.034,1,6]]){
    w.skin(id+'.'+name,'cloth',0xffffff,far?4:spines*2,near?4:1,(u,v,i)=>{
      const x=mix(start,end,u),[,h,,z]=shape(x),rays=far?1:.86+.14*(i%2)
      const reach=height*(.18+.82*sin(PI*u)**.52)*rays
      const color=side===1?fin:name==='spiny'&&u>.69&&u<.93&&v>.3?black:mark
      return [...at(x+v*(name==='pelvic'?.092:.037),-.02*v+.002*v*sin(u*PI*spines),z+side*(h-.012+v*(reach+.012))),
        u*.37,v*.1,.6+.22*(i%2)+.32*v,0,color]
    },{reverse:side===1,wear:0,dirt:0})
  }
  const amber=new Color(0xbe994c),sclera=new Color(0x484534)
  // Conform the iris to the head rather than perching an eyeball on it.
  const lens=(u,r)=>{
    const a=TAU*u,x=.112+r*.024*sin(a),[,h,,z]=shape(x)
    return skin(x,Math.asin((-.017+r*.023*cos(a)-z)/h),(far?-.003:.0014)+.007*(1-r*r))
  }
  w.skin(id+'.eye',far?'wood':'lacquer',0xffffff,w.detail(20,12,6),far?3:7,(u,v,i,j)=>{
    const color=far?(j<2?black:amber):j<4?black:j===4||j===5?amber:sclera
    return [...lens(u,v),u,v,.82+.2*cos(u*TAU),0,color]
  },{centre:true,seam:true,wear:0,dirt:0,reverse:true})
  if(far)return
  const stroke=(name,color,path,r)=>w.sweep(id+'.'+name,'lacquer',color,path,r,{n:5,cap:false,dirt:0,wear:0})
  if(near)b.ball(id+'.eye.glint','lacquer',lens(.63,.28),.0025*L,{color:0xe9f0e2,n:7,wear:0})
  const line=(f,n=w.detail(20,10,5))=>path(n,t=>skin(...f(t),.0014))
  stroke('gill',0x453e30,line(t=>[.176+.044*sin(PI*t)+.014*t,mix(-.83,1.34,t)]),.0021*L)
  stroke('gill.edge',0xb7af8c,line(t=>[.173+.038*sin(PI*t)+.013*t,mix(-.74,1.31,t)]),.0021*L)
  stroke('cheek',0x77734d,line(t=>[.172-.046*t+.008*sin(PI*t),.04+.78*t]),.0015*L)
  stroke('jaw',0x36382b,line(t=>[.005+.115*t,.09+.48*t+.16*sin(PI*t)]),.0022*L)
  stroke('lip',0xb7ad8a,line(t=>[.007+.089*t,.26+.47*t+.1*sin(PI*t)]),.0032*L)
  if(near)b.ball(id+'.nostril','lacquer',skin(.048,-.315),[.0029*L,.002*L,.004*L],{color:0x414332,n:6})
  if(near)stroke('lateral',0xb6b186,line(t=>[.238+.588*t,-.22+.2*t],40),.0011*L)
  w.skin(id+'.pectoral','cloth',0xa68043,w.detail(12,6,3),4,(u,v,i)=>{
    const x=.238+.178*v*(1-.45*(2*u-1)**2)
    return [...skin(x,.33-.21*v+.51*(u-.5)*(.4+.6*v),.001+.006*v),u*.12,v*.2,.74+.25*(i%2)]
  },{dirt:0,wear:0})
}

function fishCrate(w,m) {
  const b=w.b,{width:W,depth:D,height:H,bedding}=m,x=W/2,z=D/2
  const wet=(x,y,z)=>.16+.8*smooth(.104,.025,y+.011*sin(23*x+38*z))
  const board=(id,a,c,size,key,side=Z)=>beam(w,id,a,c,size,
    {color:tone(w,key,oak),side,key,cut:.002,rough:.00042,dirt:wet,wear:.32})
  for(const s of signs){
    board('runner.'+s,[s*.223,.012,-z],[s*.223,.012,z],[.049,.024],s+2,X)
    for(const [i,y] of [.066,.124].entries())
      board('wale.'+s+'.'+i,[-x+.018,y,s*(z-.008)],[x-.018,y,s*(z-.008)],[.016,.052],s+9*i+5)
    b.plate('end.'+s,'wood',[[-z,.024],[z,.024],[z,.145],[z-.006,H],[-z+.006,H],[-z,.145]],.018,
      {holes:[slot(.134,.029,0,.112,b.detail(8,5,3))],bevel:.0014,rot:[0,PI/2,0],at:[s*(x-.009),0,0],
        color:tone(w,2+s,pine),wear:(x,y,z)=>.21+.58*smooth(.094,.052,abs(z))*smooth(.08,.115,y),dirt:wet})
    for(const e of signs) {
      const px=s*(x-.033),pz=e*(z-.031)
      board('post.'+s+'.'+e,[px,.04,pz],[px,H,pz],[.03,.03],s*2+e+18,X)
      if(!b.far)for(const y of [.062,.128]){
        b.rod('nail.'+s+'.'+e+'.'+y,'iron',[px,y,e*(z-.01)],[px,y,e*(z+.001)],.004,{n:8,color:iron})
        b.rod('nail.end.'+s+'.'+e+'.'+y,'iron',[s*(x-.01),y,pz],[s*(x+.001),y,pz],.004,{n:8,color:iron})
      }
    }
  }
  for(let i=0;i<5;i++){
    const v=(i-2)*.0785
    board('bottom.'+i,[-x+.018,.032,v],[x-.018,.032,v],[.074,.016],20+i)
  }
  const levels=[-.117,0,.116]
  const press=(x,z)=>exp(-((x/.199)**4))*levels.reduce((a,h)=>a+exp(-(((z-h)/.044)**2)),0)
  const top=(x,z)=>bedding+.005*cos(33*x+15*z)+.002*sin(103*z-9*x)-.006*press(x,z)
  // Stalks are pressed darker under the catch. The side of the bedding
  // is visible through the gaps between the boards.
  const mat=b.far?'wood':'hay'
  w.skin('straw',mat,0xaf8d55,w.detail(38,18,14),w.detail(24,12,9),(u,v)=>{
    const px=(u-.5)*.546,pz=(.5-v)*.354
    return [px,top(px,pz),pz,2*v+u*.36,2*u-v*.55,.82+.16*sin(12*u+5*v)-.53*press(px,pz)]
  },{wear:.02,dirt:.38})
  for(const e of signs)w.skin('straw.edge.'+e,mat,0x826439,8,1,(u,v)=>{
    const px=(u-.5)*.536,pz=e*.176
    return [px,mix(.039,top(px,pz),v),pz,u*2,v*.2,.8]
  },{reverse:e<0,dirt:.68})
  for(let i=0;i<w.detail(335,84,38);i++){
    const r=k=>rnd(w.seed,i*13+k),a=TAU*r(1),l=.02+.077*r(2),px=(r(3)-.5)*.51,pz=(r(4)-.5)*.32
    const stem=path(4,t=>{
      const x=Math.min(.25,Math.max(-.25,px+l*cos(a)*(t-.5))),z=Math.min(.172,Math.max(-.172,pz+l*sin(a+.45*t)*(t-.5)))
      return [x,top(x,z)-.003+.009*sin(2.2*t)+.002*r(5),z]
    })
    w.skin('stalk.'+i,b.far||i%4?'cloth':'lacquer',tone(w,i,[0x78623b,0x997946,0xbca463,0x937647]),1,4,(u,v,k,j)=>{
      const [x,y,z]=stem[j],e=(u-.5)*(b.far?.004:.003)
      return [x+sin(a)*e,y+e*.47,z-cos(a)*e,v*l/.28,u*.01,.76+.18*u-.33*press(x,z)]
    },{reverse:true,dirt:.41})
  }
  m.fish.forEach((L,i)=>{
    const a=[.035,PI-.038,.077][i],xx=[.035,-.03,-.061][i]
    perch(w,'perch.'+i,L,(u,v,d)=>[xx+u*cos(a)+d*sin(a),bedding+.046*L+v,levels[i]+d*cos(a)-u*sin(a)],55+i)
  })
}

// The faces of cut cork are mottled. Its outer bark darkens towards
// the water. A continuous bore carries the headrope through each disc.
function float(w,id,centre,axis,r,length,bore,seed,loose=false) {
  const b=w.b,h=length/2,n=loose?w.detail(72,32,12):w.detail(16,12,8)
  const v=unit(cross(Z,axis)),z=cross(axis,v),color=tone(w,seed,[0xb5804c,0xa2663a,0xc09158,0xb17b48])
  const face=loose?path(w.detail(15,5,2),u=>[mix(bore+.0014,r-.003,u),-h]):
    [[bore+.002,-h],[r*.58,-h],[r-.004,-h]]
  const side=loose?path(w.detail(9,3,2),u=>[r,mix(-h+.003,h-.003,u)]):[[r,-h+.004],[r,0],[r,h-.004]]
  const radii=b.far&&!loose?[[0,-h],[r,-h],[r,h],[0,h]]:
    [[bore,-h+(loose?.001:0)],...face,...side,...face.map(([d])=>[d,h]).reverse(),
      [bore,h-(loose?.001:0)],[bore,-h+(loose?.001:0)]]
  const finish=loose?'clay':'wood'
  w.skin(id,finish,color,n,radii.length-1,(u,t,i,j)=>{
    const [d,x]=radii[j],edge=d>=r-.001,pit=rnd(w.seed,seed+i%n+73*j)
    const a=TAU*u,g=.023*cos(a*3+seed)+.015*sin(5*a+seed)
    // The cork is cut across the grain. Leave the bore round, with a
    // small bevel where the line has polished both lips.
    const nick=edge&&loose?.022*smooth(.71,.95,pit):0
    const q=d*(1+(g-nick)*(.5+.5*v[1]*cos(a))*smooth(bore,r-.003,d))
    const y=q*cos(a),l=q*sin(a),p=add(centre,add(mul(axis,x),add(mul(v,y),mul(z,l))))
    const grain=(d===bore?.38:edge?.72:1)*(.78+.36*pit)
    if(!loose)return [...p,u*.71,x/.16+d/.11,grain]
    const strip=noise(y+.35*x,l+.13*x,91,352,w.seed)
    const mottled=noise(y+.41*x,l-.31*x,80,74,w.seed+9)
    const bark=1-.49*smooth(r-.004,r,d+.0021*strip)
    const lip=1+.38*smooth(.012,bore+.001,d)
    return [...p,(y+.85*x)/.028,(l-.22*x)/.014,grain*bark*lip*(1+.65*strip+.36*mottled),.12*mottled]
  },{seam:true,wear:loose?(x,y,z)=>.16+.62*smooth(.011,.007,Math.hypot(y-r,z)):.17,
    dirt:(x,y)=>.17+.55*smooth(centre[1],centre[1]-r,y)})
  if(loose&&b.near)for(let i=0;i<212;i++) {
    // Split fibres on both cut faces, following the original bark.
    const rand=k=>rnd(w.seed,i*9+55+k),a=TAU*rand(0),d=Math.sqrt(mix(.011**2,(r-.007)**2,rand(1)))
    const width=.00011+.00033*rand(2),length=.00082+.0044*rand(3)**2,skew=rand(4)*.36-.18
    w.skin('pore.'+i,finish,i%4?0x775035:0x91683d,4,1,(t,f)=>{
      const s=t-.5,e=width*(2*f-1)*sin(PI*t)**.52
      return [(i%2?1:-1)*(h+.00004*sin(PI*t)),centre[1]+d*cos(a)+s*length,
        d*sin(a)+skew*s*length+e,t*.024,f*.004,.81+.54*t]
    },{reverse:i%2===0,wear:0,dirt:.17})
  }
}

function dryingFrame(w,m) {
  const {rail:y,posts:x}=m,b=w.b
  for(const s of signs) {
    const p=s*x
    beam(w,'sole.'+s,[p,.043,-.42],[p,.043,.42],[.112,.086],{side:X,key:s+13,color:tone(w,s+4,oak)})
    pole(w,'post.'+s,[p,.086,0],[p,1.94,0],[.048,.041],{color:tone(w,s+73,oak),bow:.0008,
      dirt:(x,y)=>.13+.66*smooth(.42,.05,y)})
    for(const k of signs){
      const name='knee.'+s+'.'+k
      pole(w,name,[p,.077,k*.331],[p,.556,k*.036],.026,{color:tone(w,94+s+k,oak),bow:0})
      if(!b.far)b.rod(name+'.peg','wood',[p-.058,.065,k*.32],[p+.058,.065,k*.32],.008,{color:0x5b4830,n:8})
    }
    // A round turn round both spars and frapping across the two outer legs.
    const wrap=[[-.05,-.042,.078],[-.05,0,.116],[-.05,.042,.078],[-.05,.045,0],
      [0,.045,-.048],[.05,.045,0],[.05,.042,.078],[.05,0,.116],[.05,-.042,.078],
      [.05,-.045,0],[0,-.045,-.048],[-.05,-.045,0],[-.05,-.042,.078]]
    for(const a of b.far?[1]:[1,1.23,1.46])
      cord(w,'knot.'+s+'.'+a,curve(wrap.map(([i,j,z])=>[p+a*i,y+a*j,z]),b.detail(40,22,12)),.0052,
        {closed:true,lay:0,n:b.detail(7,5,3),color:0x967446})
  }
  pole(w,'crossbar',[-1.715,y,.077],[1.715,y,.077],.036,{bow:.0004,key:82,color:tone(w,33,pine)})
  for(let i=0;i<=3;i++) {
    const [x,h,z]=netPoint(m,i/3,0)
    const wrap=[[x-.006,h,z],[x-.006,y,.119],[x,y+.042,.077],[x+.006,y,.035],[x+.006,h-.003,z-.006],[x-.006,h,z]]
    cord(w,'sling.'+i,curve(wrap,w.detail(28,14,6)),.0045,{n:w.detail(6,5,3),closed:true,lay:0,color:0x977448})
  }
}

function fishingNet(w,m) {
  const b=w.b,heap=!m.rail
  if(!heap)dryingFrame(w,m)
  const f=heap?.074:.045,g=heap?.947:.978
  const axis=(u,v)=>unit(sub(netPoint(m,u+.001,v),netPoint(m,u-.001,v)))
  const corks=Array.from({length:m.corks},(_,i)=>corkAt(m,i))
  const at=(u,v)=>{
    const p=netPoint(m,u,v,w.detail(1,.84,.19))
    if(heap&&v>0&&v<1){
      // A loose layer landing on an earlier pass rides over the disks.
      // Let the side ties slope down to the standing part of the rope.
      if(p[2]>.01)for(const c of corks){
        const d=Math.hypot(p[0]-c[0],p[2]-c[2])
        const rise=2*m.cork+w.detail(.007,.009,.012)-.87*Math.max(0,d-(b.far?.055:.031))
        p[1]=Math.max(p[1],rise*Math.min(1,70*v))
      }
      if(v>.72)p[1]=Math.max(p[1],.028*Math.min(1,25*(1-v)))
    }
    return p
  }
  // Keep the head and weighted foot round. At distance the narrow side
  // seams and lashings use the same two-sided strips as the mesh.
  const seam=(id,points,r,style)=>{
    if(!b.far)return cord(w,id,points,r,style)
    const n=points.length-1
    w.skin(id,'cloth',style.color,1,n,(u,v,i,j)=>{
      const step=sub(points[Math.min(n,j+1)],points[Math.max(0,j-1)])
      const across=unit(cross(heap?Y:Z,step))
      return [...add(points[j],mul(across,(2*u-1)*r*1.25)),u*.02,v*2,.7+.34*u]
    },{dirt:style.dirt,wear:style.wear})
  }
  const lacing=w.detail(60,36,24),rows=w.detail(24,16,10)
  netting(w,'linen',(u,v)=>{
    const slack=heap?sin(PI*u)*sin(PI*v):0
    return at(u+.008*slack*sin(37*u+12*v),mix(f,g,v+.018*slack*sin(31*u-14*v)))
  },lacing,rows,false,.00146,heap)
  const rope=(name,v,r,color)=>{
    const n=v===f||v===g?2*lacing:heap?w.detail(144,96,48):w.detail(72,48,v===0?48:24)
    const points=path(n,u=>{
      if(v!==0||!heap&&!b.far)return at(u,v)
      const index=Math.min(m.corks-1,Math.floor(m.corks*u)),centre=(index+.5)/m.corks
      const step=(u-centre)*n
      return abs(step)<1.001?add(corks[index],mul(axis(centre,v),.022*step)):at(u,v)
    })
    const style={n:w.detail(8,6,heap?4:3),lay:0,color,wear:.31,dirt:v>.9?.6:.18}
    if(v===f||v===g)seam(name,points,r,style)
    else cord(w,name,points,r,style)
  }
  rope('headrope',0,.0053,0x927348)
  rope('selvedge',f,.0033,0x675941)
  rope('foot.seam',g,.003,0x655339)
  rope('leadline',1,.0054,0x5c513b)
  for(const u of [0,1]) {
    const pts=path(rows*2,t=>at(u,mix(f,g,t)))
    seam('side.'+u,pts,.0041,{n:w.detail(6,5,3),color:0x76654a,lay:0})
  }
  // The lower edge is seized between sleeves. No mesh starts in the lead.
  for(let i=0;i<=m.leads;i++){
    const u=i/m.leads,t=2*lacing*u,j=Math.floor(t),p=at(j/(2*lacing),g)
    const start=j===t?p:add(p,mul(sub(at((j+1)/(2*lacing),g),p),t-j))
    const end=at(u,1),over=[mix(start[0],end[0],.94),.03,mix(start[2],end[2],.94)]
    const tie=!heap?[start,end]:b.far?[start,over,end]:curve([start,over,end],w.detail(6,4,2))
    seam('foot.tie.'+i,tie,.0026,
      {n:w.detail(6,4,3),color:0x675941,lay:0,cap:false,dirt:.5})
  }
  for(let i=0;i<=m.corks;i++){
    const u=i/m.corks
    seam('bridle.'+i,path(heap?5:1,t=>at(u,f*t)),.0025,{n:w.detail(5,4,3),color:0x857550,cap:false})
    if(i===m.corks)break
    float(w,'cork.'+i,corks[i],axis((i+.5)/m.corks,0),m.cork,.032,.006,i+32)
  }
  for(let i=0;i<m.leads;i++){
    const p=leadAt(m,i),d=axis((i+.5)/m.leads,1)
    w.sweep('lead.'+i,b.far?'cloth':'zinc',tone(w,i,[0x514f47,0x605e57,0x736e5f]),
      (b.far?[-.018,.018]:[-.018,-.012,0,.012,.018]).map(k=>add(p,mul(d,k))),
      t=>m.sinker*(b.far?1:.74+.26*sin(t*PI)**.54),{n:w.detail(10,6,4),wear:.41,dirt:.5})
  }
}

function oarRack(w,m) {
  const b=w.b
  const timber=(id,a,c,size,key,side=Z)=>beam(w,id,a,c,size,{key,side,color:tone(w,key,oak),rough:.0007})
  for(const s of signs) {
    const x=s*.562
    timber('foot.'+s,[x,.0385,-.51],[x,.0385,.51],[.107,.077],s+11,X)
    timber('upright.'+s,[x,.077,-.083],[x,1.93,-.083],[.086,.092],s+23)
    for(const k of signs){
      const a=[x,.076,k>0?.31:-.426],p=[x,.74,-.083+.038*k]
      timber('brace.'+s+'.'+k,a,p,[.055,.052],s+3*k+87,X)
      if(!b.far)b.rod('brace.pin.'+s+'.'+k,'wood',[x-.05,.715,p[2]],[x+.05,.715,p[2]],.01,{color:0x59432b,n:8})
    }
    b.rod('bolt.'+s,'steel',[x,m.rail,-.132],[x,m.rail,.048],.012,{color:iron,n:w.detail(12,8,6)})
    if(!b.far)b.ring('washer.'+s,'steel',[x,m.rail,.042],.017,.005,{axis:Z,color:iron,n:16,sides:5})
  }
  timber('rail',[-m.width/2,m.rail,0],[m.width/2,m.rail,0],[.08,.104],71)
  timber('sill',[-.633,.103,.443],[.633,.103,.443],[.134,.052],12)
  timber('toe',[-.62,.147,.497],[.62,.147,.497],[.025,.036],13)
  for(const {name,r,x,base,axis,front} of rackSeats(m)) {
    const sweep=name==='port'||name==='starboard',s=name==='port'?-1:1
    for(const k of signs) {
      // Paired horns on either side prevent a round shaft rolling off the rail.
      const px=x+k*(r+.016)
      pole(w,'peg.'+name+'.'+k,[px,m.rail,0],[px,m.rail+.018,.136],.011,
        {color:tone(w,Math.round((px+1)*32),pine),bow:0,wear:.58})
    }
    const length=sweep?1.8:1.45,y=sweep?.105:.092,z=sweep?s*.12:0
    const origin=sub(add(base,mul(axis,length)),add(mul(front,y),mul(X,z)))
    // The writer keeps all four implements in the same fixed material batches.
    w.frame=new Matrix4().fromArray([...axis,0,...front,0,...X,0,...origin,1])
    w.floor=-Infinity
    if(sweep)pairSweep(w,s,true)
    else if(name==='hook')boatHook(w,b,true)
    else {
      const end=m.pole-length
      pole(w,'punt.pole',[-length,y,0],[end-.112,y,0],[.024,.021],{color:0xb28b56,key:44,bow:.00045,
        wear:.41,dirt:(x)=>.1+.5*smooth(end-.69,end,x)})
      turned(w,'punt.socket','steel',iron,[[.021,end-.218],[.025,end-.216],[.024,end-.112],[.019,end-.094],[0,end-.094]],
        {axis:'x',at:[0,y,0],n:w.detail(16,10,6),wear:.38})
      for(const k of signs)w.sweep('punt.fork.'+k,'steel',iron,[[end-.101,y,k*.008],
        [end-.078,y,k*.011],[end-.039,y,k*.032],[end-.005,y,k*.037]],
        t=>[.011-.005*t,.009-.004*t],{n:w.detail(10,6,4),normal:Y,wear:.46,dirt:.6})
    }
    if(!b.far){
      const grip=sweep?.026:r
      for(const [i,d] of (sweep?[.956,1.039]:[.057,.115]).entries()){
        cord(w,'whipping.'+name+'.'+i,path(b.detail(42,19,8),t=>
          [-length+d+.022*t,y+(grip+.001)*cos(TAU*3*t),z+(grip+.001)*sin(TAU*3*t)]),
          .0038,{n:b.detail(6,4,3),color:0xb19462,lay:0,wear:.54})
      }
    }
    w.frame=null;w.floor=0
  }
}

function glassFloat(w,m) {
  const b=w.b,r=m.radius,y=m.centre,k=m.cord,c=tone(w,23,[0x307866,0x32736c,0x347372]),tar=0x5e4930
  const globe=(a,h,R)=>[R*cos(h)*sin(a),y+R*sin(h),R*cos(h)*cos(a)]
  // Both transparent walls run up to the same solid plug. A slight
  // ripple in the drawn glass dies away at the lip of the neck.
  const neck=.011,wall=.0028,top=R=>Math.sqrt(R*R-neck*neck)
  for(const inside of [false,true]) {
    const R=inside?r-wall:r
    w.skin(inside?'lining':'glass','window',c,w.detail(40,24,12),w.detail(24,14,8),(u,v)=>{
      const a=TAU*u,h=mix(-PI/2,Math.acos(neck/R),v),s=cos(h)
      const p=globe(a,h,R+.00032*s*sin(3*a+5*h)*sin(PI*v))
      return [...p,u*.9,v*.6,.38+.77*s+.25*sin(2*h)+.07*sin(8*a+3*h)*s]
    },{centre:true,seam:true,reverse:inside,wear:0,dirt:.015})
  }
  turned(w,'seal','glass',0x284f43,[[0,y+top(r-wall)],[neck,y+top(r-wall)],[neck,y+top(r)],
    [.013,y+r+.0004],[.011,y+r+.0024],[.006,y+r+.003],[0,y+r+.002]],{n:w.detail(40,24,12),wear:.05,dirt:.02})
  if(b.near)for(let i=0;i<38;i++){
    const a=TAU*rnd(w.seed,4*i),h=2.3*rnd(w.seed,4*i+1)-1.15,d=.00039+.00073*rnd(w.seed,4*i+2)
    b.ball('seed.'+i,'glass',globe(a,h,r-.0015),[d,d*1.23,d],{n:6,color:0x639188,wear:0})
  }
  // Alternate half meshes from row to row. Each span follows a great circle
  // so its middle cannot disappear inside the blown globe.
  const R=r+k,N=8,rows=6,eye=.022
  const knot=(i,j)=>globe(TAU*(i+j*.5)/N,mix(-1.23,1.23,j/rows),R)
  for(const s of signs)for(let i=0;i<N;i++) {
    const n=w.detail(5,3,2),points=path(n*rows,(t,j)=>{
      const row=Math.min(rows-1,Math.floor(j/n)),a=i+(s<0?-row:0),p=knot(a,row),q=knot(a+(s<0?-1:0),row+1)
      const g=add(p,mul(sub(q,p),j/n-row))
      return add([0,y,0],mul(unit(sub(g,[0,y,0])),R))
    })
    cord(w,'hitch.'+s+'.'+i,points,k,{n:w.detail(6,5,3),color:tar,lay:0,cap:false,dirt:.26})
    if(s>0&&!b.far)for(let j=1;j<rows;j++)
      b.ball('knot.'+i+'.'+j,'cloth',knot(i,j),k*1.67,{n:b.detail(7,5,4),color:0x72583b,dirt:.29})
  }
  for(const s of signs) {
    const height=y+s*.062
    cord(w,'grommet.'+s,path(w.detail(36,20,12),t=>[eye*sin(TAU*t),height,eye*cos(TAU*t)]),.004,
      {n:w.detail(9,6,4),normal:Y,closed:true,lay:0,color:tar})
  }
  const pts=[[-eye,.128,0],[-.012,.134,0],[-.004,.145,0],[-.014,.174,0],[0,m.eye,0],
    [.014,.174,0],[.004,.145,0],[.012,.134,0],[eye,.128,0]]
  cord(w,'eye',curve(pts,w.detail(40,24,10)),.0038,{n:w.detail(9,6,4),color:0x806444,wear:.36})
  cord(w,'throat',path(w.detail(56,28,12),t=>[.009*cos(3*TAU*t),.139+.012*t,.006*sin(3*TAU*t)]),
    .0023,{n:w.detail(6,4,3),color:tar,lay:0})
}

function groundIron(w,m) {
  const b=w.b,big=!!m.stock,L=m.shank/2,R=m.ring,t=big?.008:.005,r=big?.024:.013
  const colour=0x48433a,rust=0x5b4534
  // Rig coordinates keep the ring, the crown and each bearing in the same frame.
  w.rig='iron'
  const finish=b.far?'steel':'iron'
  const rubbed={wear:.36,dirt:.25}
  w.patina=({name,id},g)=>{
    if(name!=='iron'&&name!=='steel')return
    const {position:p,color:c}=g.attributes,red=new Color(0x964825),dark=new Color(0x2d2723),base=new Color()
    for(let i=0;i<p.count;i++){
      const x=p.getX(i),y=p.getY(i),z=p.getZ(i),q=x+.3*y,f=z+.73*y
      const patch=noise(q,f,13,16,w.seed)+noise(q,f,90,90,w.seed+7)*.63
      const k=w.level*smooth(-.2,.36,patch)*(id==='ring'?.26:.86)
      base.fromBufferAttribute(c,i).lerp(dark,.25).lerp(red,k)
      c.setXYZ(i,base.r,base.g,base.b)
    }
  }
  w.sweep('shank',finish,colour,path(w.detail(22,10,3),t=>[mix(-L+r*.98,L,t),0,0]),
    t=>r*(.8+.24*(1-t)**5+.39*t**6),{n:w.detail(10,8,6),normal:Z,dirt:(x)=>.1+.63*smooth(0,L,x),
      light:(x,a)=>.87+.09*sin(a*22+x*7)})
  const ring=(id,slot,c,n,at,d,normal)=>w.sweep(id,slot,c,path(n,at),d,
    {normal,closed:true,n:w.detail(12,8,4),...rubbed})
  const eye=big?.0201:.014,{ringX}=anchorBed(m)
  ring('eye',finish,colour,w.detail(32,18,10),u=>[-L+eye*sin(TAU*u),eye*cos(TAU*u),0],big?.0095:.006,Z)
  ring('ring','steel',0x585347,w.detail(48,24,12),u=>[ringX+R*cos(TAU*u),0,R*sin(TAU*u)],t,Y)
  if(big){
    // Two tapered oak cheeks grip the shank, with paired hoops and a
    // through bolt at each end. The feathered palms project across the arm.
    const cx=-.371
    beam(w,'stock.centre',[cx,0,-.071],[cx,0,.071],[.088,.096],
      {side:X,cut:.003,color:oak[0],rough:0,dirt:.45})
    for(const s of signs) {
      beam(w,'stock.'+s,[cx,0,s*.071],[cx,0,s*m.stock/2],[.088,.096],
        {side:X,cut:.003,color:tone(w,s+12,oak),key:22+s,taper:.63,rough:.00035,dirt:.45})
      for(const d of [.134,.313]) {
        const f=1-.37*(d-.071)/(m.stock/2-.071)
        beam(w,'band.'+s+'.'+d,[cx,0,s*d-.013],[cx,0,s*d+.013],[.088*f+.006,.096*f+.006],
          {name:finish,color:rust,rough:0,cut:.005,side:X,wear:.28})
        if(!b.far)w.sweep('bolt.'+s+'.'+d,'steel',iron,[[cx-.044*f-.006,0,s*d],[cx+.044*f+.006,0,s*d]],
          .006,{n:8,wear:.59})
      }
    }
    // A continuous forging from bill to bill. Each section gives the arm
    // centre, half width, half thickness, turn and height of the raised rib.
    const sections=[[L,0,.027,.029,0,0],[.456,.023,.027,.029,.09,0],[.452,.046,.026,.028,.24,0],
      [.444,.069,.026,.027,.47,0],[.43,.092,.025,.026,.69,0],[.411,.112,.024,.025,.84,0],
      [.388,.13,.023,.023,.98,0],[.365,.143,.022,.021,1.10,0],[.34,.154,.021,.018,1.18,.002],
      [.32,.161,.021,.014,1.22,.006],[.303,.167,.026,.009,1.22,.012],
      [.296,.17,.069,.006,1.22,.014],[.287,.173,.07,.006,1.23,.013],
      [.254,.185,.049,.006,1.23,.009],[.216,.199,.025,.004,1.24,.003],
      [.187,.209,.008,.002,1.24,0],[.176,m.spread/2,0,0,1.24,0]]
    const arm=sections.filter((_,i)=>b.near||i%2===0||i===11||(!b.far&&i>=9)),k=arm.length-1
    w.skin('arms',finish,colour,w.detail(28,16,8),2*k,(u,v,i,j)=>{
      const [x,y,width,h,a,rib]=arm[abs(j-k)],c=cos(TAU*u)
      const d=h*c+rib*Math.max(0,c)**10
      return [x+cos(a)*d,Math.sign(j-k)*(y+sin(a)*d),width*sin(TAU*u),
        u*.54,v*2.7,.87+.08*c+.065*sin(6*TAU*u+v)]
    },{poles:true,reverse:true,seam:true,wear:x=>.21+.53*smooth(.28,.18,x),dirt:.36})
  } else {
    for(const a of signs)for(const e of signs) {
      const along=(x,d)=>[x,a*d/Math.SQRT2,e*d/Math.SQRT2]
      const path=[along(L,.001),along(.216,.062),along(.201,.115),along(.17,.158),
        along(.127,.191),along(.087,.211),along(.070,m.spread/2)]
      w.sweep('prong.'+a+'.'+e,finish,colour,b.far?path:curve(path,w.detail(21,12,6)),
        t=>[.013*(1-.95*t**5),.012*(1-.96*t**3)],{normal:[0,-e,a],n:w.detail(9,6,4),
          wear:.37,dirt:.34,light:(t,u)=>.81+.21*t+.1*sin(4*TAU*u)})
    }
    turned(w,'collar',finish,rust,[[.012,.169],[.017,.17],[.019,.203],[.015,.207]],
      {axis:'x',n:w.detail(20,12,8),wear:.25})
  }
  w.rig='fixed'
}

// The low end projects over a landing. A scrubbed hollow follows the grain
// of one board. The underside is pitched on two different-height cleats.
function washingPlank(w,m) {
  const b=w.b,H=m.thick/2,W=m.width/2,L=m.length/2,frame=boardFrame(m)
  const washed=(x,z)=>exp(-((x/.137)**4)-((z+.067)/.31)**4)
  const tide=(x,z)=>smooth(-.23,-.44,z+.024*sin(37*x)+.013*sin(105*x+z*2))
  const dry=new Color(0x93724f),wet=new Color(0x3e3924),bleach=new Color(0xc8b48a)
  const surface=(x,z)=>H-.0028*washed(x,z)
  w.rig='plank'
  const nu=w.detail(46,20,8),nv=w.detail(62,23,9)
  const width=z=>W-.014*smooth(.456,.50,abs(z))
  const aged={wear:(x,y,z)=>.16+.77*washed(x,z),dirt:(x,y,z)=>.11+.78*tide(x,z)}
  const wood=b.far?'wood':'timber'
  for(const s of signs)w.skin(s===1?'board.face':'board.back',wood,0xffffff,nu,nv,(u,v)=>{
    const z=mix(-L,L,v),x=(2*u-1)*width(z)
    const c=dry.clone().lerp(bleach,.74*washed(x,z)).lerp(wet,.78*tide(x,z))
    const grain=.95+.08*sin(175*x+1.5*sin(5*z))+.06*noise(x,z,126,11,w.seed)
    return [x,s>0?surface(x,z):-H,z,v*1.76,u*2,grain,0,c]
  },{reverse:s>0,...aged})
  for(const s of signs){
    w.skin('board.edge.'+s,wood,0x886345,1,nv,(u,v)=>{
      const z=mix(-L,L,v),x=s*width(z)
      return [x,mix(-H,surface(x,z),u),z,v*1.76,u*.21,1-.34*tide(x,z)]
    },{reverse:s<0,...aged})
    w.skin('board.end.'+s,b.far?'wood':'endgrain',0x957353,nu,2,(u,v)=>{
      const z=s*L,x=(2*u-1)*width(z)
      return [x,mix(-H,surface(x,z),v),z,u,v*.16,.88-.36*tide(x,z)]
    },{reverse:s<0,...aged})
    // Flush pins over the ends of the cleats.
    for(const z of m.cleats) {
      const px=.142*s
      b.rod('peg.'+s+'.'+z,'wood',[px,-H-.018,z],[px,surface(px,z)+.0003,z],.007,
        {rig:'plank',color:0x5c3a21,dirt:.35,n:w.detail(14,9,5)})
    }
  }
  if(!b.far)for(let i=0;i<w.detail(67,21,0);i++){
    const x=(rnd(w.seed,i)-.5)*.291,z=mix(-.27,.23,rnd(w.seed,93+i)),len=.021+.082*rnd(w.seed,511+i)
    w.skin('scrub.'+i,'wood',i%3?0xb7a177:0x796044,1,6,(u,v)=>{
      const px=x+.0017*(u-.5)*sin(PI*v)+.0023*sin(v*4+i),pz=z+v*len
      return [px,surface(px,pz)+.00012,pz,v*.4,u*.02,.83]
    },{reverse:true,wear:.63,dirt:.24})
  }
  // Wooden carrying bow on driven feet leaves the full working face clear.
  w.sweep('bow','wood',0x67462c,[[-.112,.016,.413],[-.108,.048,.413],[-.097,.064,.413],
    [-.077,.066,.413],[.077,.066,.413],[.097,.064,.413],[.108,.048,.413],[.112,.016,.413]],
    t=>.012+.006*abs(2*t-1)**3,{n:w.detail(14,9,6),normal:Z,wear:.84,dirt:.18})
  for(const s of signs)if(!b.far)b.rod('bow.pin.'+s,'iron',[.111*s,.009,.413],[.111*s,-H-.001,.413],
    .005,{rig:'plank',color:iron,n:9})
  w.rig='fixed'
  for(const z of m.cleats){
    const [x,y,d]=point(frame,[0,-H,z])
    b.plate('cleat.'+z,'wood',[[-.187,y],[.187,y],[.183,.008],[.172,0],[-.172,0],[-.183,.008]],.068,
      {at:[x,0,d],color:tone(w,z>0?18:4,oak),dirt:(x,y)=>.26+.54*smooth(.06,0,y),bevel:0,
        warp:(x,q,z)=>[x,q>.009?q+z*Math.tan(m.slope):q,z]})
  }
  b.rig='pail'
  wellBucket(b,m)
  b.rig='fixed'
}

const emitters={eelTrap:traps,fykeNet:fyke,fishTrapStack:traps,fishBasket:creel,fishCrate,
  corkFloat:(w,m)=>float(w,'cork',[0,m.radius,0],X,m.radius,m.length,m.bore,0,true),
  dryingNet:fishingNet,heapedNet:fishingNet,oarRack,glassFloat,stockAnchor:groundIron,grapnel:groundIron,washingPlank}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),plan.measures)
}
