import { Color, Matrix4, Euler, Ray, Vector3 } from 'three'
import { signs } from '../geometry.js'
import { Writer, TAU, mix, limit, rnd, path, curve, sheetThickness } from '../skin.js'
import { basket, coil } from './quay-plans.js'
import { usage } from './quay-parts.js'

const {pivotY,gripRise}=basket,{cordRadius}=coil
// Round and flattened rods in the writer's current finish.
const tube=(w,id,color,points,radius,{n=w.detail(8,6,4),axis=[0,1,0],loop=false,twist=0,light=1}={})=>
  w.sweep(id,w.base,color,points,radius,{n,normal:axis,closed:loop,lay:twist,
    light:typeof light==='function'?(t,u,p,s)=>light(t,u,s,p):light})

const postOffset=coil.post
const deck=.082,pin=.349,throat=.081

// Each face keeps a sharp border and lengthwise UVs. End sections follow
// the same chamfer polygon as the longitudinal arrises.
function beam(b,name,seed,centre,size,axis,cut,color,post=false){
  const u=(axis+1)%3,v=(axis+2)%3,L=size[axis],phase=TAU*rnd(seed,81)
  const half=size[u]/2,width=size[v]/2,n=b.detail(32,18,8)
  const corners=[[-1,-1],[1,-1],[1,-1],[1,1],[1,1],[-1,1],[-1,1],[-1,-1]]
  const weather=(t)=>post?Math.exp(-(((t*L+deck-.191)/.067)**4)):0
  function section(i,t){
    const j=i%8,[s,k]=corners[j],point=centre.slice()
    const c=cut*(.93+.065*Math.cos(21*t+phase+j)+.091*Math.sin(13*t+j))
    const flat=j===0||j===1||j===4||j===5
    const radius=Math.min(.29*Math.min(half,width),.0026*weather(t)+.00085*(1+Math.cos(29*t+phase+j))+.0025*(Math.abs(2*t-1)**14))
    point[axis]+=L*(t-.5)
    point[u]+=s*(half-(flat?c:0)-(name==='sole'?0:radius))
    point[v]+=k*(width-(flat?0:c)-radius)
    return point
  }
  for(let i=0;i<8;i++){
    const length=i%2?cut*1.41:i%4===0?2*half:2*width,w=rnd(seed,i)
    b.skin(name+'.face.'+i,b.base,color,i%2?1:b.detail(9,4,2),n,(f,t)=>{
      const p=section(i,t),q=section(i+1,t),y=mix(p[1],q[1],f)
      const abrasion=weather(t)*(.17+.088*Math.sin(131*t+3*f))
      const stain=.28*Math.exp(-y*14)+.13*Math.exp(-Math.abs(y-deck)*50)
      const light=.97+.06*Math.sin(23*t+f*7+phase)+.055*Math.cos(9*t+phase+i)-stain+abrasion
      return [...p.map((a,j)=>mix(a,q[j],f)),w+t*L/.49,w+f*length/.49+.012*Math.sin(6*t+phase),light]
    },{seam:false})
  }
  for(const end of [0,1]){
    const mid=centre.slice()
    mid[axis]+=L*(end-.5)
    b.skin(name+'.end.'+end,b.base,color,8,b.detail(28,14,4),(a,t,j)=>{
      const p=section(j,end).map((x,i)=>mix(mid[i],x,t))
      const ring=Math.cos(69*t+.6*Math.sin(a*TAU*2)+phase)
      return [...p,p[u]/.22,p[v]/.22,.81+.09*ring+.07*Math.sin(a*TAU*3)]
    },{centre:true,seam:true,reverse:end===1})
  }
}

function bollard(b) {
  const {seed,lod}=b
  b.base='oak'
  beam(b,'sole',seed,[0,deck/2,0],[.512,deck,.28],0,.011,0x775436)
  beam(b,'post',seed+5,[0,(deck+.466)/2,0],[throat*2,.466-deck,throat*2],1,.018,0x876044,true)
  // The tenon enters the sole. The transverse belaying pin passes through the head.
  beam(b,'heel.tenon',seed+1,[0,.05,0],[.105,.068,.094],1,.003,0x80563b)
  beam(b,'crossbit',seed+2,[0,pin,0],[.446,.084,.093],0,.014,0x97704e)
  const peg=(id,x,y,z,r)=>{
    tube(b,id,0x57381f,[[x,y,-z],[x,y,z]],r,{n:b.detail(14,10,7)})
  }
  peg('lock.heel',0,.045,.145,.013)
  peg('lock.horn',0,pin,.085,.012)
  for(const s of signs){
    tube(b,'socket.'+s,0x50331e,[[s*.184,.005,0],[s*.184,deck+.00006,0]],.018,{n:13})
    // Split oak keys cross the exposed ends of the pegs.
    beam(b,'key.'+s,seed+s,[s*.184,deck+.0003,0],[.026,.0011,.0034],0,.0003,0xa7835b)
  }
  if(lod!=='far')for(let j=0;j<7;j++){
    const x=-.048+.097*rnd(seed,121+j),depth=.025+.045*rnd(seed,458+j),s=j%2?1:-1
    b.skin('end.check.'+j,b.base,0x3e291c,1,6,(a,t)=>[
      x+.002*Math.sin(5.5*t+j)+.0023*(a-.5)*(1-.9*t),.46606,s*(.075-t*depth),a*.002,t*.24,.89
    ],{seam:false,reverse:s<0})
  }
}

function lay(seed,lod,belayed){
  const samples=lod==='near'?580:lod==='mid'?348:174,turns=4.75,r=cordRadius
  const coil=path(samples,t=>{
    const a=TAU*turns*(t-1),R=.093+.18*t
    const drift=.0032*Math.sin(3*a+rnd(seed,8)*TAU)+.0017*Math.cos(5*a)
    return [(R+drift)*Math.sin(a),r,(R*.865+drift)*Math.cos(a)]
  })
  // Both ends leave on tangents. Keep a working tail in the eye.
  const [x,y,z]=coil[0]
  coil.unshift(...curve([[.005,r,.008],[.056,r,.038],[x-.003,r,.026],[x,y,z]],lod==='near'?17:9).slice(0,-1))
  const last=coil.at(-1),q=postOffset[0]
  if(!belayed){
    coil.push(...curve([last,[.087,r,last[2]+.003],[.206,r,.22],[.298,r,.167],[.336,r,.089]],
      lod==='near'?43:23).slice(1))
    return coil
  }
  // Two turns around the worn square throat. A superellipse brings the rope
  // flush to all four flats while bridging the hewn corners.
  const wrap=path(lod==='near'?174:lod==='mid'?116:64,t=>{
    const a=TAU*2*t,s=Math.sin(a),c=Math.cos(a)
    const radius=.09235/Math.pow(Math.abs(s)**7+Math.abs(c)**7,1/7)
    return [q+radius*s,.148+.065*t,radius*c]
  })
  coil.push(...curve([last,[.135,r,last[2]],[.326,.024,.185],[.478,.103,.123],
    [.585,.134,.097],[q-.065,.144,.093],wrap[0]],lod==='near'?80:45).slice(1))
  coil.push(...wrap.slice(1))
  coil.push(...curve([wrap.at(-1),[q+.075,.217,.0946],[q+.155,.191,.121],[q+.204,.137,.16],
    [q+.226,.042,.217],[q+.255,r,.259],[q+.345,r,.285],[q+.397,r,.269]],lod==='near'?66:39).slice(1))
  return coil
}

// Loose bast fibres lift from the upper flanks of the coil. Start each
// thread inside a crest and keep it inside the surveyed working envelope.
function fibres(b,seed,line){
  if(b.lod==='far')return
  const n=b.detail(88,26,0),count=b.detail(580,348,174),lay=b.parts[0]
  const section=lay.nu+1
  for(let i=0;i<n;i++){
    const d=j=>rnd(seed,6000+i*19+j)
    const j=23+Math.floor((count*.78-25)*d(1)),center=line[j]
    const v=line[j+1].map((p,k)=>p-line[j-1][k]),L=Math.hypot(...v)
    const axis=v.map(t=>t/L)
    const side=i%2?1:-1
    let best=-Infinity,delta
    for(let k=0;k<section-1;k++){
      const index=(j*section+k)*3
      const dv=center.map((a,t)=>lay.p[index+t]-a)
      const score=.47*dv[1]+side*(axis[0]*dv[2]-axis[2]*dv[0])
      if(score>best){best=score;delta=dv}
    }
    const length=.004+.011*d(2),curl=.0004+.0015*d(3),lift=.0005+.0014*d(4)
    const points=path(5,t=>{
      const a=length*t,offset=1-.075*(1-t)+.115*Math.sin(Math.PI*t)
      return [center[0]+delta[0]*offset+axis[0]*a-axis[2]*curl*t*t,
        Math.min(.025,center[1]+delta[1]*offset+lift*4*t*(1-t)),
        center[2]+delta[2]*offset+axis[2]*a+axis[0]*curl*t*t]
    })
    tube(b,'fibre.'+i,d(5)>.27?0xd4ae72:0x79502e,points,t=>(.00017+.00015*d(6))*(1-.65*t),{n:4})
  }
}

function hawser(b,belayed) {
  const {seed,lod}=b
  b.base='hemp'
  // The slack run seats on the quay after the descending strand loses tension.
  const line=lay(seed,lod,belayed).map(([x,y,z])=>[x,Math.max(cordRadius,y),z])
  tube(b,'three.lay',belayed?0xa17f53:[0x987548,0xb19261,0x8c704e][seed%3],line,cordRadius,{twist:.105,n:b.detail(21,15,9),
    light:(t,u,s,p)=>.92+.072*Math.sin(18*s)+.045*Math.cos(39*s)-.16*limit((.011-p.y)*73)})
  for(const e of [0,1]){
    const first=e?line.at(-1):line[0],next=e?line.at(-2):line[1]
    const dx=next[0]-first[0],dz=next[2]-first[2],d=Math.hypot(dx,dz)
    const nx=dx/d,nz=dz/d
    const whip=path(b.detail(108,60,30),t=>{
      const a=7*TAU*t,r=.01196,l=.003+.015*t
      return [first[0]+nx*l-nz*r*Math.sin(a),first[1]+r*Math.cos(a),first[2]+nz*l+nx*r*Math.sin(a)]
    })
    tube(b,'whipping.'+e,0x775237,whip,.00104,{n:b.detail(6,5,4)})
    if(lod==='near')for(let k=0;k<15;k++){
      const angle=k*2.39,dist=.0087*Math.sqrt((k+1)/15),a=Math.cos(angle)*dist,h=Math.sin(angle)*dist
      const len=.002+.003*rnd(seed,610+k)
      tube(b,'cut.'+e+'.'+k,0xc09863,[[first[0]-a*nz+.001*nx,first[1]+h,first[2]+a*nx+.001*nz],
        [first[0]-a*nz*1.06-len*nx,first[1]+h*1.06,first[2]+a*nx*1.06-len*nz]],.00088,{n:4})
    }
  }
  fibres(b,seed,line)
}

// Apples are freestanding rigid assemblies, each with a pivot inside the flesh.
// The skin rolls back into the stalk cup and the eye at its opposite pole.
const section=[[0,-.644],[.115,-.71],[.25,-.854],[.375,-.893],[.552,-.834],
  [.748,-.659],[.884,-.423],[.969,-.15],[1,.137],[.961,.427],[.839,.687],
  [.656,.853],[.484,.895],[.296,.827],[.15,.688],[.07,.614],[0,.599]]
const skins=[
  [0x991e19,0xcf923b,.82],[0xa82c1e,0xc2b844,.64],[0x918833,0xd9ba4e,.46],
  [0x78181a,0xc75125,.74],[0xab3421,0xdaaa4d,.76],[0xa7471e,0xb1a549,.49]]
const getRadius=seed=>.0333+.00165*rnd(seed,26)
const appleSeed=(seed,i)=>(seed+Math.imul(i+1,87911))|0
function fruit(b,seed,tag='',seat) {
  const {lod}=b
  b.base='fruit'
  const r=getRadius(seed),phase=rnd(seed,13)*TAU
  const [red,gold,depth]=skins[Math.floor(rnd(seed,9)*skins.length)]
  const a=new Color(red),c=new Color(gold),color=new Color()
  const profile=curve(section.map(([x,y])=>[x,y,0]),b.detail(tag?13:28,tag?10:18,tag?7:10))
  // Retain both pole dimples, even on the coarse silhouette.
  const scaleY=.988+.059*rnd(seed,29)
  const sides=b.detail(tag?20:48,tag?14:28,tag?9:16)
  const peel=profile.map(([rad,y])=>path(sides,u=>{
    const angle=u*TAU
    const lobe=Math.sin(5*angle+phase+.3*y),s=Math.sin(angle),z=Math.cos(angle)
    const radius=r*rad*(1+(.007+.029*y*y)*lobe+.012*Math.sin(2*angle+phase))
    const yy=r*(scaleY*y+.037*rad*lobe*y**3)
    return [s*radius,yy,z*radius]
  }))
  if (seat) seat(peel)
  b.skin(tag+'peel',b.base,red,sides,profile.length-1,(u,t,i,j)=>{
    const [rad,y]=profile[j],angle=u*TAU,[x,yy,z]=peel[j][i]
    const blush=.22*Math.cos(angle+phase)+.084*Math.sin(6*angle+2*y)+.055*Math.cos(23*angle-1.6*y)
    const streak=.043*Math.sin(39*angle+phase+2.6*y)+.063*Math.sin(13*angle-y*2.7)
    const tint=limit(depth+.24*y+.085+rad*(blush+streak))
    color.copy(c).lerp(a,limit(1.34*tint-.21))
    const pore=.957+.038*Math.cos(34*angle+phase+yy*188)*Math.min(1,rad*2)
    return [x,yy,z,u,t,pore*(.53+.47*limit(rad*3.1)),0,color]
  },{poles:true,seam:true})
  const sy=r*scaleY*.59,dx=(rnd(seed,7)-.5)*.009
  const stem=[[0,sy-.002,0],[.0005,sy+.004,.0002],[dx*.29,sy+.01,.001],[dx,sy+.017,.002]]
  tube(b,tag+'stem',0x604025,stem,t=>.00165-.0007*t,{axis:[1,0,0],n:b.detail(9,7,5)})
  for(let i=0;i<5;i++){
    const th=TAU*i/5+phase
    tube(b,tag+'eye.'+i,0x52331c,[[0,-r*scaleY*.64,0],[.004*Math.sin(th),-r*scaleY*.73,.004*Math.cos(th)]],
      t=>.0012*(1-.82*t),{n:5})
  }
  if(rnd(seed,3)>.72&&lod!=='far'){
    const f=(t,v)=>{
      const w=.0044*Math.sin(Math.PI*t)*v
      return [dx+.022*t,sy+.016+.003*Math.sin(t*4.6)-.0018*Math.abs(v),.002+.006*t+w,t,v*.2,.75+.2*t]
    }
    // Even a basket with twenty leaves must fit the triangle budget.
    // One crease and two edges are enough for the smaller packed leaves.
    for(const s of signs)b.skin(tag+'leaf.'+s,b.base,s===1?0x667126:0x84834a,tag?2:4,tag?6:9,
      (v,t)=>f(.01+.98*t,2*v-1),{reverse:s===-1,normalOffset:sheetThickness/2})
    tube(b,tag+'midrib',0x999451,path(tag?3:9,t=>f(t,0).slice(0,3)),.00025,{n:tag?3:5})
  }
}

const basketTones=[0xc08d50,0x996232,0xaf7942,0xbc894d,0x915e34,0xae804e]
const cane=(seed,i)=>basketTones[Math.floor(rnd(seed,i)*basketTones.length)]
const wall=(theta,t,r=0)=>{
  const swell=.0017*Math.cos(theta*5+.71*t),flare=.61*t+.39*Math.sin(Math.PI*t/2)
  return [(.142+.037*flare+r+swell)*Math.sin(theta),.006+.155*t+.0013*t*Math.cos(theta*3),
    (.105+.032*flare+r+swell)*Math.cos(theta)]
}
const weavePitch=.011
function wicker(b) {
  const {seed,lod}=b,step=weavePitch
  b.base='willow'
  // Splints interlace through the entire floor and enter a heavier foot wale.
  for(const zRun of [false,true]){
    const L=zRun?.106:.143,W=zRun?.143:.106,k=Math.floor((W-.002)/step)
    for(let i=-k;i<=k;i++){
      const y=i*step,a=L*Math.sqrt(1-(y/W)**2),h=step/b.detail(2,1,1)
      const n=Math.floor((a-.0001)/h)
      const pt=x=>{
        const height=.0066+.00225*(zRun?1:-1)*Math.cos(Math.PI*(i+x/step))
        return zRun?[y,height,x]:[x,height,y]
      }
      tube(b,(zRun?'warp.':'weft.')+i,cane(seed,100+i+(zRun?43:0)),
        [pt(-a),...path(2*n,(_,j)=>pt((j-n)*h)),pt(a)],[.002,.00545],{n:b.detail(5,4,4)})
    }
  }
  const uprights=b.detail(40,32,24)
  for(let i=0;i<uprights;i++){
    const th=i*TAU/uprights
    tube(b,'stake.'+i,cane(seed,i),path(9,t=>wall(th+.02*Math.sin(t*3),t)),.00316,
      {axis:[Math.sin(th),0,Math.cos(th)],n:b.detail(7,6,4),light:t=>.77+.22*t})
  }
  for(let i=0;i<21;i++){
    const t=(i+1)/22
    const line=path(uprights*b.detail(3,2,2),u=>{
      const a=u*TAU+.02*Math.sin(t*3)
      return wall(a,t,.00475*Math.cos(u*TAU*uprights*.5+i*Math.PI))
    })
    tube(b,'course.'+i,cane(seed,200+i),line,[.00366,.00194],{loop:true,n:b.detail(5,5,4),
      light:(v,u)=>.90-.1*Math.cos(2*TAU*u)-.14*(1-t)**3+.04*Math.sin(v*TAU*6+i)})
  }
  tube(b,'foot',0x85552f,path(96,u=>wall(u*TAU,0)),.006,{loop:true,n:8})
  for(const s of signs){
    tube(b,'rim.'+s,0x9d6732,path(b.detail(180,132,96),u=>{
      const turn=u*TAU*24+s*Math.PI/2,p=wall(u*TAU,1,.003*Math.sin(turn))
      p[1]+=.003*Math.cos(turn)
      return p
    }),.0047,{loop:true,n:b.detail(8,6,4)})
    // The bow turns on a hardwood trunnion through the bound shoulder.
    for(const a of signs)tube(b,'ear.'+s+'.'+a,0x906039,curve([[s*.174,.108,a*.018],[s*.183,.154,a*.016],
      [s*.188,.18,a*.012],[s*.191,.19,0],[s*.188,.18,-a*.012],[s*.18,.143,-a*.015]],19),.004,{n:6})
    tube(b,'pin.'+s,0x754626,[[s*.169,pivotY,0],[s*.211,pivotY,0]],.006,{n:12})
    tube(b,'stop.'+s,0x6a462e,[[s*.208,pivotY,0],[s*.213,pivotY,0]],.011,{n:12})
    for(let i=0;i<4;i++)tube(b,'ear.whip.'+s+'.'+i,0xc99557,path(22,t=>{
      const a=t*TAU
      return [s*(.179+.0012*i+.009*Math.sin(a)),.141+.0041*i,.022*Math.cos(a)]
    }),.0021,{loop:true,n:6})
  }
  const bow=b
  b.rig='bail'
  const half=[[.2,0,0],[.202,.034,0],[.2,.079,.001],[.187,.135,.002],[.157,.183,.002],[.114,.208,0],[.061,gripRise,0]]
  const arch=curve([...half.map(([x,y,z])=>[-x,y,z]),[0,gripRise,0],...half.reverse()],b.detail(90,60,36))
  tube(bow,'bow',0x946035,arch,t=>.0098+.0017*Math.cos(Math.PI*2*t),{axis:[0,0,1],n:b.detail(12,9,7)})
  for(const s of signs){
    tube(bow,'knuckle.'+s,0x845431,path(30,t=>[s*.2,.012*Math.cos(TAU*t),.012*Math.sin(TAU*t)]),
      .0063,{loop:true,n:b.detail(9,7,5)})
    for(let i=0;i<3;i++)tube(bow,'bow.bind.'+s+'.'+i,0xbe8747,
      path(20,t=>[s*.202+.0114*Math.cos(TAU*t),.024+.004*i,.0114*Math.sin(TAU*t)]),.002,{loop:true,n:5})
  }
  if(lod!=='far')tube(bow,'grip.wrap',0xc08b4f,path(b.detail(250,150,100),t=>{
    const a=TAU*25*t,x=mix(-.056,.056,t)
    return [x,gripRise+.0092*Math.cos(a),.0092*Math.sin(a)]
  }),.00232,{n:b.detail(6,5,4)})
  else tube(bow,'grip',0xc08b4f,[[-.056,gripRise,0],[.056,gripRise,0]],.011)
  b.rig='fixed'
}

// Six resting on the mat, eight seated in the hollows, six on top.
const sites=[
  [0,-1],[-2,1],[2,1],[0,1],[-2,-1],[2,-1],
  [-1,0],[1,0],[-1,-2],[1,2],[-3,0],[3,0],[-1,2],[1,-2],
  [0,1],[-2,-1],[2,-1],[0,-1],[-2,1],[2,1]]
// Two rounded flanks meet on a sloping plane. For a given slope the
// separation is the highest point below minus the lowest point above.
// Refine the slope towards the common tangent, using the actual lobes.
function seatHeight(lower,upper,dx,dz) {
  const gap=(a,c)=>{
    let high=-Infinity,low=Infinity
    for (const p of lower) high=Math.max(high,p.y+a*p.x+c*p.z)
    for (const p of upper) low=Math.min(low,p.y+a*p.x+c*p.z)
    return high-low
  }
  let a=dx/.05,c=dz/.05,y=gap(a,c)
  for (let h=.25;h>.002;h*=.5) {
    const x=a,z=c
    for (let i=-1;i<=1;i++) for (let j=-1;j<=1;j++) if (i||j) {
      const d=gap(x+i*h,z+j*h)
      if (d<y) {a=x+i*h;c=z+j*h;y=d}
    }
  }
  return y
}

// The interlaced splints have one high point at every crossing. A lobe
// often lies between two of them. Rest on the first actual crossing under
// a lower face, allowing a tenth of a millimetre for compression.
function onMat(points,stride,height) {
  const ray=new Ray(new Vector3(),new Vector3(0,1,0)),hit=new Vector3()
  let low=Infinity
  function face(a,b,c) {
    if (Math.min(a.y,b.y,c.y)>=low) return
    const x0=Math.ceil(Math.min(a.x,b.x,c.x)/weavePitch)
    const z0=Math.ceil(Math.min(a.z,b.z,c.z)/weavePitch)
    for (let x=x0;x*weavePitch<=Math.max(a.x,b.x,c.x);x++)
      for (let z=z0;z*weavePitch<=Math.max(a.z,b.z,c.z);z++) {
        ray.origin.set(x*weavePitch,-.05,z*weavePitch)
        if (ray.intersectTriangle(a,b,c,false,hit)) low=Math.min(low,hit.y)
      }
  }
  for (let i=stride+1;i<points.length;i++) if (i%stride) {
    face(points[i-stride-1],points[i-stride],points[i-1])
    face(points[i-stride],points[i],points[i-1])
  }
  return height-.00015-low
}

function filled(w,b) {
  const {seed}=w,cuts=[],placed=[]
  w.rig='apples'
  sites.forEach(([a,c],i)=>{
    const s=appleSeed(seed,i),j=t=>.00075*(rnd(s,t)-.5),x=a*.036+j(8),z=c*.036+j(7)
    w.frame=new Matrix4().makeRotationFromEuler(new Euler((rnd(s,8)-.5)*.11,rnd(s,71)*TAU,(rnd(s,67)-.5)*.11)).setPosition(x,0,z)
    w.fruitSeed=s
    fruit(w,s,'apple.'+i+'.',peel=>{
      const points=peel.flatMap(row=>row.map(p=>new Vector3(...p).applyMatrix4(w.frame)))
      let y=i<6?onMat(points,peel[0].length,b.plan.measures.floor):0
      for (const p of placed) {
        const dx=x-p.x,dz=z-p.z
        if (i>=6 && dx*dx+dz*dz<.070**2) y=Math.max(y,seatHeight(p.points,points,dx,dz)-.00004)
      }
      w.frame.setPosition(x,y,z)
      for (const p of points) p.y+=y
      placed.push({x,z,points})
    })
    cuts.push(b.batches.get('apples/paint').i.length)
  })
  w.frame=null
  w.rig='fixed'
  b.bindings.set('apples',mesh=>({count})=>{
    mesh.visible=count>0
    mesh.geometry.setDrawRange(0,count?cuts[count-1]:0)
  })
}
const emitters={
  appleBasket(w,b){wicker(w);filled(w,b)},
  apple(w){
    const r=getRadius(w.seed)
    // The two lowest lobes and the eye bear on the ground.
    w.frame=new Matrix4().makeTranslation(0,w.plan.measures.centre,0)
    w.fruitSeed=w.seed
    fruit(w,w.seed)
  },
  quayBollard:w=>bollard(w),
  hempCoil:w=>hawser(w,false),
  belayedLine(w){w.frame=new Matrix4().makeTranslation(-coil.shift,0,0);hawser(w,true)}
}
export function emit(b,plan) {
  const w=new Writer(b,{patina:usage,slots:{oak:['wood',.7],willow:['wood',.45],hemp:['cloth',.45],fruit:['paint',.2]}})
  emitters[plan.kind](w,b)
}
