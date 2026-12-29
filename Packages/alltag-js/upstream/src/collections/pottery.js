import { signs } from '../geometry.js'
import { Writer, TAU, mix, limit, smooth, rnd, path, curve } from '../skin.js'
import { planks, usage } from './pottery-parts.js'

const {sin,cos}=Math
// Work around the whole section from the recessed bottom to the inner floor.
// Chord length and monotone Hermite tangents preserve the flat foot and lip.
function contour(profile,pitch){
  const ds=profile.slice(1).map(([x,y],j)=>Math.hypot(x-profile[j][0],y-profile[j][1]))
  const tangent=profile.map((p,j)=>p.map((v,k)=>{
    const a=j?(v-profile[j-1][k])/ds[j-1]:0
    const b=j<ds.length?(profile[j+1][k]-v)/ds[j]:0
    return a*b>0?2*a*b/(a+b):0
  }))
  const rows=[[...profile[0],0]],last=profile.length-1
  let s=0
  for(let j=0;j<last;j++){
    const a=profile[j],b=profile[j+1],d=ds[j]
    const n=Math.max(1,Math.ceil(d/pitch))
    for(let i=1;i<=n;i++){
      const t=i/n,h=t*t*(3-2*t)
      const xy=a.map((v,k)=>mix(v,b[k],h)+t*(1-t)*d*((1-t)*tangent[j][k]-t*tangent[j+1][k]))
      rows.push([...xy,s+d*t])
    }
    s+=d
  }
  return rows
}
const urn=[
  [0,.003],[.055,.003],[.075,.0016],[.080,0],[.093,0],[.098,.004],
  [.101,.014],[.111,.036],[.137,.077],[.163,.126],[.183,.178],[.191,.226],
  [.190,.25],[.181,.289],[.168,.317],[.148,.345],[.121,.366],[.109,.381],
  [.108,.399],[.113,.415],[.123,.425],[.126,.432],[.123,.438],[.116,.44],
  [.109,.439],[.104,.435],[.099,.421],[.095,.399],[.094,.384],[.098,.37],
  [.114,.354],[.137,.336],[.156,.309],[.172,.271],[.176,.229],[.170,.181],
  [.148,.125],[.119,.072],[.099,.041],[.084,.028],[.060,.023],[.03,.021],[0,.021]]
const jug=[
  [0,.002],[.034,.002],[.042,0],[.052,0],[.056,.003],[.058,.012],[.064,.025],
  [.082,.061],[.091,.104],[.091,.138],[.085,.172],[.07,.201],[.052,.226],
  [.045,.243],[.044,.269],[.047,.286],[.053,.302],[.056,.311],[.054,.318],
  [.05,.32],[.046,.319],[.043,.314],[.039,.298],[.035,.274],[.036,.243],
  [.041,.225],[.062,.195],[.076,.166],[.082,.132],[.08,.089],[.072,.061],
  [.058,.033],[.043,.02],[.025,.016],[0,.016]]
const bowl=[
  [0,0],[.057,0],[.068,0],[.073,.003],[.074,.009],[.071,.013],[.069,.016],
  [.076,.022],[.093,.035],[.107,.052],[.117,.074],[.123,.096],[.125,.109],
  [.124,.116],[.119,.119],[.113,.118],[.109,.114],[.107,.104],[.105,.09],
  [.099,.072],[.092,.056],[.077,.041],[.059,.032],[.038,.026],[.016,.024],[0,.024]]
const peak=(v,w)=>Math.exp(-((v/w)**2))

function thrown(b,id,section,h,slot,color,base=0){
  const wet=slot==='slip',pour=id==='jug',phase=rnd(b.seed,13)*TAU
  const rows=contour(section,b.detail(wet?.0028:.0042,.0075,.013))
  const top=rows.findIndex(p=>p[1]===h),n=b.detail(72,44,28)
  const repeats=id==='urn'?5:3
  const wave=phi=>.45+.22*Math.sin(3*phi+phase)+.155*Math.cos(2*phi+phase)+.075*Math.sin(7*phi)
  const lowest=Math.min(...path(n,t=>wave(t*TAU)))
  b.skin(id+'.shell',slot,color,n,rows.length-1,(u,t,i,j)=>{
    const [r,y,s]=rows[j],inner=j>top,theta=u*TAU,a=Math.sin(theta),c=Math.cos(theta)
    const k=y/h,side=smooth(.008,.045,r),rise=smooth(.004,.054,y)
    const rim=smooth(.87,1,k),clay=side*rise
    const p=TAU*(y/(wet?.009:.0118))+.43*Math.cos(theta*2+phase)+1.02*Math.sin(35*y+phase)
    const ridges=Math.sin(p)+.36*Math.sin(1.63*p+.27*c)+.32*Math.sin(2.42*p+.3*a)
    const pressure=.72+.21*Math.sin(31*y+phase+1.1*c)+.11*Math.sin(93*y-.4*a)
    const turn=(wet?.00056:.000205)*ridges*clay*pressure*(1-.83*rim)*b.detail(1,.58,.11)
    const sway=.008*Math.sin(2*theta+phase+y*3)+.005*Math.sin(3*theta-y*5)+.0035*Math.sin(5*theta+phase)
    const burn=.42*Math.sin(theta+phase+2*k)+.28*Math.sin(3*theta+phase-4*k)+.22*Math.cos(5*theta+1.4*phase+8*k)
    const stain=peak(k-.27,.29)*smooth(-.19,.67,burn)
    const flash=peak(k-.64,.51)*smooth(-.04,.81,.56*Math.sin(2*theta+phase+3*k)+
      .24*Math.sin(5*theta-13*k)+.20*Math.cos(8*theta+6*k+phase)+.1*Math.sin(13*theta+32*k))
    const lip=pour?Math.pow((1-a)*.5,26)*rim:0
    const line=id==='urn'?peak(y-.314,.0022)+.82*peak(y-.322,.0021)+.67*peak(y-.358,.002):0
    const radius=r*(1+sway*clay)+turn+.012*lip-.00155*line*(inner?0:1)
    const dx=.00145*rise*Math.sin(k*4+phase)
    const dz=.0012*rise*Math.cos(k*5.2+phase)
    const edge=(wet?.0055:.0034)*(wave(theta)-lowest)*rim
    const height=base+y-edge+clay*(1-rim)*(.00065*Math.sin(3*theta+k*2)+.00042*Math.cos(5*theta-4*k))
    const grain=(wet?.044:.022)*ridges*clay*pressure
    const shadow=inner?mix(wet?.66:.31,.95,smooth(.0,.98,k)):.73+.27*smooth(0,.086,y)
    const smoke=side*(stain*.37+flash*(pour?.20:.47)+.19*(1-smooth(.015,.16,k)))
    const fire=wet?side*.05*burn:.119*burn*side-smoke
    const light=shadow*(1+fire+grain-.12*line+.06*rim+.053*Math.sin(73*y+phase)*side)
    return [dx+radius*a,height,dz+radius*c,u*repeats,s/.225,Math.max(.15,light),wet?.012:.044*burn*side-.38*smoke]
  },{seam:true,poles:true})
}

function pulledHandle(b,color){
  // Both ends flatten into pads within the wall thickness. A shallow finger
  // channel runs down the outer face of the strap.
  const pts=curve([
    [.042,.282,0],[.061,.288,.0008],[.083,.293,.002],[.106,.29,.003],
    [.127,.272,.004],[.137,.242,.004],[.136,.211,.003],[.125,.187,.002],
    [.105,.172,.001],[.09,.164,.0004],[.079,.157,0]],b.detail(47,30,17))
  b.sweep('jug.strap','clay',color,pts,t=>{
    const heel=peak(t-.95,.115),lip=peak(t-.05,.14)
    return [.013+.0085*heel+.0058*lip+.001*Math.sin(TAU*t),.0077+.0055*heel+.004*lip]
  },{n:b.detail(24,16,10),normal:[0,0,1],flute:.14,light:(t,u)=>.96+.07*Math.cos(4*TAU*u)-.20*(peak(t,.085)+peak(1-t,.07))})
}

function ceramic(b){
  if(b.plan.kind==='storageUrn')thrown(b,'urn',urn,.44,'clay',rnd(b.seed,66)>.47?0x804632:0x87523b)
  else {
    const color=rnd(b.seed,66)>.56?0xb17a52:0xb47953
    thrown(b,'jug',jug,.32,'clay',color)
    pulledHandle(b,color)
  }
}

function rawBowl(b,face){
  thrown(b,'bowl',bowl,.119,'slip',0x825644,face)
  // Slip left at the heel after the wall was drawn up.
  b.skin('bowl.slip','slip',0x80503a,b.detail(88,48,24),5,(u,v)=>{
    const a=TAU*u,r=.066+v*(.02+.003*Math.sin(5*a)+.002*Math.cos(8*a))
    return [r*Math.sin(a),face+.00028+.0049*(1-v)**3,r*Math.cos(a),u*2,v*.1,.89+.12*Math.sin(v*TAU*1.6)]
  },{seam:true,reverse:true})
}

const tones=[0x885f42,0x866448,0x886141,0x987451,0x735239,0x957151]
const key=(id,s)=>{for(const c of id)s=Math.imul(s^c.charCodeAt(0),16777619);return s}
const tone=(b,id)=>tones[Math.floor(tones.length*rnd(key(id,b.seed)))]
const pegTone=0x6d4528

// A hewn beam has eight longitudinal planes and independent end grain. Stock
// dimensions include the shoulders. The end sections stay horizontal on splayed legs.
function timber(b,id,centre,size,axis,{bevel=.004,lean=[0,0,0],deck=false,color=tone(b,id),edge=0,taper=0}={}){
  const u=(axis+1)%3,v=(axis+2)%3,halfU=size[u]/2,halfV=size[v]/2
  const hash=key(id,b.seed),phase=rnd(hash)*TAU,cuts=b.detail(18,9,3)
  const ring=(i,t)=>{
    i%=8
    const su=[-1,1,1,1,1,-1,-1,-1][i],sv=[-1,-1,-1,1,1,1,1,-1][i]
    const chip=.88+.16*Math.sin(6*t+phase+i)+.18*Math.cos(23*t+i+phase)+.12*Math.sin(37*t+2*i)
    const cut=deck&&edge!==sv?.00125:bevel
    const r=Math.min(cut*chip,.43*halfU,.43*halfV)
    const horiz=i===0||i===1||i===4||i===5
    const a=halfU*(1-t*taper),d=halfV
    const p=centre.map((q,k)=>q+lean[k]*(t-.5))
    p[axis]+=size[axis]*(t-.5)
    p[u]+=su*(a-(horiz?r:0))
    p[v]+=sv*(d-(horiz?0:r))
    return p
  }
  for(let i=0;i<8;i++){
    const face=i%2===0,run=i%4===0?size[u]:size[v],width=face?run:bevel*1.41
    const start=rnd(hash,81+i),cross=rnd(hash,141+i)
    const lanes=face?b.detail(deck?9:5,3,1):1
    b.skin(id+'.face'+i,'timber',color,lanes,cuts,(f,t)=>{
      const a=ring(i,t),p=ring(i+1,t).map((q,k)=>mix(a[k],q,f))
      const nick=.045*Math.sin(18*t+phase+3*f)+.024*Math.sin(43*t+phase+f*7)
      const foot=axis===1&&centre[1]<.35?.43*Math.exp(-t*14):0
      const end=(Math.abs(t-.5)*2)**8
      const stain=deck?.18*Math.exp(-((p[0]-.21)**2+(p[2]+.08)**2)/.031)+.13*Math.exp(-((p[0]+.39)**2+(p[2]-.047)**2)/.009):0
      const uvU=start+t*size[axis]/.63
      const uvV=cross+f*width/.63+.006*Math.sin(7*t+phase)+.003*Math.cos(15*t+phase+i)
      return [...p,uvU,uvV,(face?1:1.04)+nick-foot-.08*end-stain]
    })
  }
  for(const end of [0,1]){
    const c=centre.map((x,k)=>x+lean[k]*(end-.5))
    c[axis]+=(end-.5)*size[axis]
    b.skin(id+'.end'+end,'cut',color,8,2,(_,r,i)=>{
      const p=ring(i,end).map((x,k)=>mix(c[k],x,r))
      return [...p,.46+(p[u]-c[u])/.29+.24*(rnd(hash,10)-.5),.62+(p[v]-c[v])/.29+.4*(rnd(hash,13)-.5),.94-.12*r]
    },{seam:true,centre:true,reverse:!!end})
  }
}

function peg(b,id,pos,axis,length,r,color=pegTone){
  const a=[...pos],c=[...pos];a[axis]-=length/2;c[axis]+=length/2
  b.sweep(id,'timber',color,[a,c],r,{n:b.detail(11,8,6)})
}

// Mortised end frames, drawbored shoulders, central stretcher with two removable keys.
function bench(b){
  const m=b.plan.measures
  const x=m.postX,z=m.postZ,h=m.shoulder,face=x-m.headWidth/2
  for(const sx of signs){
    const tag='frame.'+sx,xx=sx*x
    timber(b,tag+'.cap',[xx,(h+m.bed)/2,0],[m.headWidth,m.headHeight,m.headDepth],2,{bevel:.005})
    timber(b,tag+'.transom',[xx,m.sillY,0],[m.sillWidth,m.sillHeight,2*(m.postZ+(m.postTopZ-m.postZ)*(m.sillY-m.sillHeight/2)/h-m.postDepth/2)],2,{bevel:.004})
    for(const sz of signs){
      const id=tag+'.leg.'+sz,cz=sz*(z+m.postTopZ)*.5
      const color=tone(b,id)
      timber(b,id,[xx,h/2,cz],[m.postWidth,h,m.postDepth],1,{color,lean:[0,0,sz*(m.postTopZ-z)],bevel:.006})
      timber(b,id+'.tenon',[xx,h+.036,sz*m.postTopZ],[.049,.072,.054],1,{bevel:.001,color})
      peg(b,id+'.drawbore',[xx,h+.037,sz*m.postTopZ],0,m.headWidth+.004,.0105)
      const legAt=z+(m.postTopZ-z)*m.sillY/h
      const end=legAt+m.postDepth/2+.011,root=legAt-m.postDepth/2
      timber(b,id+'.through',[xx,m.sillY,sz*(end+root)/2],[.049,.052,end-root],2,{bevel:.0025,color:tone(b,tag+'.transom')})
      peg(b,id+'.pin',[xx,m.sillY,sz*legAt],0,m.postWidth+.004,.008)
    }
    const root=x-m.sillWidth/2,end=x+.127
    timber(b,tag+'.tongue',[sx*(root+end)/2,m.sillY,0],[end-root,.058,.068],0,{color:0x98633e,bevel:.003})
    const keyX=x+m.sillWidth/2+.016
    timber(b,tag+'.wedge',[sx*keyX,m.sillY+.018,0],[.033,.152,.04],1,
      {bevel:.0025,color:0x70472e,taper:.43,lean:[-sx*.007,0,0]})
    for(const sz of signs)peg(b,tag+'.rail.pin.'+sz,[xx,m.bed-.039,sz*.115],0,m.headWidth+.003,.0078)
  }
  timber(b,'spine',[0,m.sillY,0],[2*x-m.sillWidth,.085,.097],0,{bevel:.005,color:0x95623c})
  for(const s of signs){
    timber(b,'apron.'+s,[0,m.bed-.039,s*.115],[2*face,.078,.063],0,{bevel:.003})
    for(const side of signs)timber(b,'apron.'+s+'.tenon.'+side,[side*(face+.032),m.bed-.039,s*.115],[.064,.042,.034],0,{bevel:.0014})
  }
  for(let i=0;i<planks.length-1;i++){
    const za=planks[i],zb=planks[i+1],mid=(za+zb)*.5
    timber(b,'deck.'+i,[0,m.top-m.slab*.5,mid],[m.width,m.slab,zb-za],0,
      {deck:true,edge:i===0?-1:i===planks.length-2?1:0,bevel:.004,color:[0x967452,0x8f6847,0x9c7956,0x907051,0x8e6949][i]})
    // Flush pins clamp the board onto its supporting cap from above.
    for(const side of signs)peg(b,'deck.'+i+'.dowel.'+side,[side*(x-.006),m.top-.043+.00001,mid+.005*(i%2?-1:1)],1,.086,.0082,0x795133)
  }
  if(b.lod!=='far')for(let j=0;j<b.detail(17,8,0);j++){
    const s=j%2?1:-1,z0=-.298+.59*rnd(b.seed,600+j),len=.041+.131*rnd(b.seed,504+j)
    // Tapered checks at the ends. Their contrast fades into the grain.
    b.skin('deck.check.'+j,'timber',0x60432f,1,5,(u,v)=>{
      const x=s*(m.width*.5-v*len),z=z0+.002*Math.sin(v*6+j)+(.0002+.0011*(1-v))*(u-.5)
      return [x,m.top+.000012,z,x/.63,z/.63,.8+v*.78]
    },{reverse:s>0})
  }
}

// Section in radius and height, always bottom centre → rim → top centre.
function disk(b,id,rings,colour,face=false){
  const n=b.detail(88,56,28)
  b.skin(id,'timber',colour,n,rings.length-1,(u,t,i,j)=>{
    const [r,y]=rings[j],x=Math.sin(u*TAU)*r,z=Math.cos(u*TAU)*r
    const onFace=face&&j>=rings.length-5
    const stain=onFace?.86+.055*Math.sin(417*r)+.045*Math.sin(146*r-.2*Math.cos(u*TAU)):.96
    return [x,y,z,.29+x/.57,.66+z/.57,stain]
  },{seam:true,poles:true})
}

function rotating(b){
  const m=b.plan.measures,d=m.face-m.disc,R=m.radius
  for(const s of signs)timber(b,'base.runner.'+s,[0,.009,s*m.footZ],[m.footLength,.018,m.footWidth],0,{bevel:.0025,color:0x795031})
  disk(b,'base.block',[[0,.018],[m.base-.009,.018],[m.base,.021],[m.base,.043],[m.base-.004,.048],[0,.048]],0x785036)
  disk(b,'base.spindle',[[0,.048],[.047,.048],[.048,.053],[.035,.059],[.035,.081],[0,.081]],0x553320)
  b.rig='wheel'
  disk(b,'bearing',[[0,.061],[.077,.061],[.08,.063],[.08,d],[0,d]],0x62422b)
  disk(b,'board',[[0,d],[R-.017,d],[R-.005,d+.004],[R,d+.009],[R,m.face-.008],
    [R-.002,m.face-.003],[R-.006,m.face],[.196,m.face],[.147,m.face],[.086,m.face],[0,m.face]],0x845d40,true)
  if(b.lod!=='far'){
    for(let i=0;i<5;i++){
      const radius=.094+i*.023+.004*rnd(b.seed,i),start=TAU*rnd(b.seed,335+i)
      const arc=1.5+3.45*rnd(b.seed,22+i)
      b.skin('slip.swirl.'+i,'clay',0x9c714e,b.detail(68,36,22),2,(u,v)=>{
        const a=start+arc*u,r=radius+.0017*Math.cos(a*2)+v*(.00012+.0048*Math.sin(u*Math.PI)**2*(.68+.46*Math.sin(a*7)))
        return [r*Math.sin(a),m.face+.0001,r*Math.cos(a),u,v*.013,.74+.21*Math.sin(a*3+i)**2]
      },{reverse:true})
    }
  }
  rawBowl(b,m.face)
  b.rig='fixed'
}

const reeds=[0xb17b43,0xc49759,0x96673b,0xad814d,0xc18c4f]
const fibre=(b,i)=>reeds[Math.floor(rnd(b.seed,i)*reeds.length)]

function tray(b){
  const m=b.plan.measures,{rx,rz,rim,baseX:X,baseZ:Z,weave:d}=m
  // Each cross at integer reed positions is high on one axis and low on the other.
  for(const zRun of [false,true]){
    const len=zRun?Z:X,width=zRun?X:Z,lanes=Math.floor((width-.002)/d)
    for(let i=-lanes;i<=lanes;i++){
      const cross=i*d,reach=len*Math.sqrt(1-(cross/width)**2)+.001
      const step=d/b.detail(2,2,1),n=Math.floor((reach-.0003)/step)
      const row=t=>{
        const y=.0034+(zRun?-1:1)*.0018*Math.cos(Math.PI*(i+t/d))
        return zRun?[cross,y,t]:[t,y,cross]
      }
      const pts=[row(-reach),...path(2*n,(_,j)=>row((j-n)*step)),row(reach)]
      b.sweep('mat.'+(zRun?'warp.':'weft.')+i,'willow',fibre(b,(zRun?80:30)+i),pts,
        [.0016,.00525],{n:b.detail(6,4,4),grain:.18,light:(t,u)=>.92+.08*Math.cos(TAU*u)})
    }
  }
  const count=b.detail(48,40,32)
  function wall(a,v,offset=0){
    const t=.14*v+.86*Math.sin(v*Math.PI/2),r=.0015*Math.sin(3*a+.8)
    return [(mix(X,rx,t)+offset+r)*Math.cos(a),
      mix(.005,rim,v)+v*.0013*Math.sin(4*a),
      (mix(Z,rz,t)+offset+r)*Math.sin(a)]
  }
  for(let i=0;i<count;i++){
    const a=TAU*i/count
    b.sweep('stake.'+i,'willow',fibre(b,120+i),path(b.detail(14,9,6),v=>wall(a,v)),.00255,
      {normal:[-Math.sin(a),0,Math.cos(a)],n:b.detail(7,6,4),light:.92})
  }
  for(let j=0;j<10;j++){
    const v=(j+.55)/10.25
    const row=path(count*b.detail(3,2,2),u=>{
      const a=u*TAU
      return wall(a,v,.0041*Math.cos(a*count/2+j*Math.PI))
    })
    b.sweep('weaver.'+j,'willow',fibre(b,160+j),row,[.00425,.00145],
      {n:b.detail(7,6,4),closed:true,grain:.205,light:(t,u)=>.88+.12*Math.sin(TAU*u)})
  }
  for(const i of [0,1]){
    b.sweep(i?'rim':'sill','willow',i?0x9e6d3c:0x94613c,path(b.detail(112,80,48),t=>wall(t*TAU,i)),
      i?.0056:.00455,{closed:true,n:b.detail(10,8,6)})
  }
  if(b.lod!=='far')b.sweep('rim.lashing','cord',0xd1a665,path(b.detail(756,504,336),u=>{
    const a=u*TAU,l=84*a,p=wall(a,1,.00593*Math.cos(l))
    p[1]+=.00593*Math.sin(l)
    return p
  }),.00145,{closed:true,n:b.detail(5,4,3)})
}

function mallet(b,m){
  const {headLength:L,headRadius:R,headX:x,headZ:z}=m,h=L/2
  // Beetle cut from one billet, with burnished, shallowly crowned end grain.
  const rings=[[-h+.001,.036],[-h+.004,.040],[-h+.01,R],[-.045,.041],[-.018,R],[.022,R],[.044,.041],
    [h-.01,R],[h-.004,.040],[h-.001,.037]]
  const n=b.detail(40,24,16)
  b.skin('beetle.head','timber',0x976138,n,rings.length-1,(u,t,i,j)=>{
    const [dx,r]=rings[j],a=TAU*u
    return [x+dx,R+r*Math.cos(a),z+r*Math.sin(a),dx/.35,u,.92-.2*Math.abs(t-.5)]
  },{seam:true})
  for(const s of signs){
    const radius=rings[s===-1?0:rings.length-1][1]
    b.skin('beetle.poll.'+s,'cut',0xa6784b,n,6,(u,t)=>{
      const r=radius*t,a=TAU*u
      return [x+s*(h-.001*t*t),R+r*Math.cos(a),z+r*Math.sin(a),
        .46+r*Math.cos(a)/.24,.62+r*Math.sin(a)/.24,.75+.2*t]
    },{seam:true,reverse:s===1})
  }
  const haft=[[-.158,.042,.011],[-.151,.042,.014],[-.105,.042,.013],[-.067,.041,.0135],[-.057,.040,.016],
    [-.032,.039,.014],[.027,.033,.013],[.098,.023,.014],[.136,.0175,.0174],[.14,.0175,.0175],[.144,.0175,.0174],[.153,.018,.016],[.161,.0185,.012]]
  b.sweep('beetle.haft','timber',0xb48756,haft.map(([a,y])=>[x,y,a]),(t,i)=>[haft[i][2],haft[i][2]*.86],
    {n:b.detail(20,12,8),light:t=>.97-.16*Math.sin(t*Math.PI)**2})
  b.sweep('beetle.wedge','timber',0x593726,[[x-.008,.042,-.158],[x+.008,.042,-.158]],.00155,{n:5})
  for(let j=0;j<5;j++)b.sweep('haft.seizing.'+j,'cord',0x78512e,path(28,t=>{
    const a=t*TAU
    return [x+.0137*Math.sin(a),.04+.016*Math.cos(a),-.061+j*.00215]
  }),.0012,{n:5,closed:true})
}
function hank(b,x){
  // A hank of doubled cord, compressed under a binding at the waist.
  const rows=b.detail(12,10,8)
  for(let i=0;i<rows;i++){
    const layer=Math.floor(i/4),lane=i%4,dy=.0029+layer*.00565
    const reach=.096-.0046*lane+.0025*rnd(b.seed,i)
    const w=.038-.006*lane
    const loop=path(b.detail(80,48,32),u=>{
      const a=u*TAU,height=.00028*(1+Math.cos(a*6+i))
      return [x+w*Math.cos(a)*(.66+.56*Math.sin(a)**2)+.0032*Math.sin(3*a+.3*layer),
        dy+height+.003*layer*Math.sin(a)**2,reach*Math.sin(a)+.002*layer]
    })
    b.sweep('hank.loop.'+i,'cord',fibre(b,81+i),loop,.00285,{n:b.detail(8,6,4),closed:true,grain:.094})
  }
  const high=rows>8?.021:.016
  b.sweep('hank.tie','cord',0x916337,path(120,t=>{
    const a=TAU*5*t
    return [x+.0303*Math.cos(a),.0014+high*(.5+.5*Math.sin(a)),(t-.5)*.014]
  }),.0014,{n:b.detail(7,6,4)})
  b.sweep('hank.end','cord',0xa47c43,[[x+.027,.014,.006],[x+.036,.007,.01],[x+.039,.003,.035],
    [x+.054,.003,.063],[x+.058,.003,.058],[x+.061,.003,.032],[x+.055,.003,.018]],.00265,{n:7})
}
function tools(b){mallet(b,b.plan.measures);hank(b,b.plan.measures.cordX)}

// Keep all traces in the existing rotating clay batch. No extra draw per
// drip and no projector that can slide off the working surface during a turn.
// Sample a pressure mark directly on a billet, grip, or vessel wall. The two
// triangles are the same ones emitted by Writer.skin. Only a few hundredths
// of a millimetre of relief are needed for a film of finger-transferred slip.
function localFace(w,id,reverse=false){
  const {p,nu,nv}=w.parts.find(item=>item.id===id),stride=nu+1
  const get=(u,v)=>{
    const a=nu*(u-Math.floor(u)),b=nv*limit(v)
    const i=Math.min(nu-1,Math.floor(a)),j=Math.min(nv-1,Math.floor(b))
    const s=a-i,t=b-j,pos=3*(j*stride+i)
    const point=k=>{
      const A=p[pos+k],B=p[pos+k+3],C=p[pos+k+3*stride],D=p[pos+k+3+3*stride]
      return s+t<=1?A+(B-A)*s+(C-A)*t:D+(C-D)*(1-s)+(B-D)*(1-t)
    }
    const dx=k=>p[pos+3+k]-p[pos+k],dy=k=>p[pos+3*stride+k]-p[pos+k]
    const x=dx(1)*dy(2)-dx(2)*dy(1),y=dx(2)*dy(0)-dx(0)*dy(2),z=dx(0)*dy(1)-dx(1)*dy(0)
    const r=(reverse?-.000063:.000063)/(Math.hypot(x,y,z)||1)
    return [point(0)+r*x,point(1)+r*y,point(2)+r*z]
  }
  function mark(tag,u,v,du,dv,c,angle){
    w.skin('trace.'+tag,'clay',c,w.detail(9,6,0),2,(f,t)=>{
      const a=TAU*f,r=t*(.84+.13*sin(3*a+angle)+.15*cos(5*a))
      const q=get(u+du*r*cos(a),v+dv*r*sin(a))
      return [...q,(q[0]+q[1]*.6)/.112,(q[2]-.51*q[1])/.112,.68+.31*r+.08*cos(4*a)]
    },{seam:true,centre:true,reverse:!reverse})
  }
  const station=y=>{
    for(let j=0;j<nv;j++)if(p[j*stride*3+1]>=y)return j/nv
    return .4
  }
  return {mark,station}
}
function hammer(w){
  const body=localFace(w,'beetle.head'),shaft=localFace(w,'beetle.haft')
  const ends=[localFace(w,'beetle.poll.-1'),localFace(w,'beetle.poll.1',true)]
  for(let i=0;i<w.detail(92,35,0);i++){
    const d=j=>rnd(w.seed,7983+i*11+j),k=i%2
    const c=[0xc4916b,0x966347,0xcba078,0x683f28,0xb87f58][i%5]
    if(i%4===0){
      const t=d(0)>.49?.20:.80
      body.mark('head.'+i,d(1),t+.17*(d(2)-.5),.004+.028*d(3),.011+.051*d(4),c,i)
    }else if(i%5===0){
      shaft.mark('hand.'+i,.7+d(0)*.32,.40+d(2)*.37,.004+.011*d(3),.006+.026*d(4),c,i)
    }else{
      ends[k].mark('end.'+i,d(1),.43+.44*d(2),.016+.048*d(3),.024+.084*d(4),c,i)
    }
  }
}

function firedWare(w){
  const jug=w.plan.kind==='clayJug',id=jug?'jug':'urn',face=localFace(w,id+'.shell')
  const h=w.plan.measures.height
  const base=face.station(.031),lip=face.station(h-.010),belt=face.station(h*.735)
  for(let i=0;i<w.detail(91,37,0);i++){
    const d=j=>rnd(w.seed,4231+i*14+j),a=d(0),b=d(1)
    const t=i%3===0?lip+.004*(b-.5):i%3===1?base+.040*(b-.5):belt+.06*(b-.5)
    const r=jug?1.12:.9
    const c=i%4===1?0x5c3526:i%6===0?0xc19469:0xa77251
    face.mark('ware.'+i,a,t,r*(.0011+.0041*d(3)),.0008+.0023*d(2),c,i)
  }
  if(jug){
    // Residue stays under the negative-X pouring lip, opposite the strap.
    const bottom=face.station(.211),top=face.station(.314)
    for(let i=0;i<w.detail(26,12,0);i++){
      const t=i/26,off=(rnd(w.seed,i+311)-.5)*.0042
      face.mark('pour.'+i,.75+.007*sin(4*t)+off,mix(top,bottom,t),.0032-.0014*t,
        .0043+.002*rnd(w.seed,531+i),i%3?0xb68b64:0x885239,i)
    }
  }
}

function traces(w){
  if(w.lod==='far')return
  const k=w.plan.kind
  if(k==='potterTools')hammer(w)
  else if(k==='clayJug'||k==='storageUrn')firedWare(w)
  else if(k==='turningBoard')wheelSlip(w)
}

function wheelSlip(w){
  if(w.lod==='far'||w.plan.kind!=='turningBoard')return
  const y=w.plan.measures.face
  w.rig='wheel'
  const color=[0xbe825c,0x9e6648,0xc4926b,0x714734,0xe0b28b]
  for(let i=0;i<w.detail(106,45,0);i++){
    const d=j=>rnd(w.seed,3001+i*14+j)
    const a=d(1)*TAU,r=.083+.122*d(2),c=color[Math.floor(d(3)*color.length)]
    const layer=y+.000018+.000060*d(7)
    if(i%4===0){
      const arc=.31+d(4)*3.63,width=.0014+(i%12===0?.016:.007)*d(6)
      w.skin('trace.sweep.'+i,'clay',c,w.detail(37,18,0),2,(u,v)=>{
        const t=a+arc*u,smear=.64+.31*sin(t*9+i)+.04*sin(42*t)
        const R=r+.0017*sin(3*t)+v*width*smear*(.15+.85*sin(Math.PI*u))
        return [R*sin(t),layer,R*cos(t),R*sin(t)/.14,R*cos(t)/.14,.68+.31*smear]
      },{reverse:true})
    }else{
      const R=.001+.0048*d(5)**2
      w.skin('trace.drop.'+i,'clay',c,w.detail(9,6,0),1,(u,v)=>{
        const t=TAU*u,taper=.77+.21*cos(3*t+i)
        const x=r*sin(a)+R*v*(1.18*taper*cos(t)*cos(a)+.77*sin(t)*sin(a))
        const z=r*cos(a)+R*v*(-1.18*taper*cos(t)*sin(a)+.77*sin(t)*cos(a))
        return [x,layer,z,x/.12,z/.12,.83+.17*limit(taper)]
      },{centre:true,seam:true})
    }
  }
  w.rig='fixed'
}

const emitters={dryingBench:bench,storageUrn:ceramic,clayJug:ceramic,turningBoard:rotating,wickerTray:tray,potterTools:tools}
export function emit(b,plan) {
  const w=new Writer(b,{patina:usage,slots:{timber:['wood',1],cut:['wood',.6],clay:['clay',1],slip:['clay',1],
    willow:['wood',.45],cord:['cloth',.45]}})
  emitters[plan.kind](w)
  traces(w)
}
